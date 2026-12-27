/*
 * VMArena implementation: two-level blocked sorted array ("tiered list").
 *
 * The starter implementation kept the VMAs in a sorted doubly linked list,
 * so every operation was an O(n) pointer-chasing scan.  This replacement
 * keeps the exact same observable semantics but stores the sorted VMA
 * sequence in a directory of fixed-capacity blocks:
 *
 *   - `dir` is an ordered array of block pointers; concatenated block
 *     contents form one strictly increasing sequence of VMAs.
 *   - Locating a VMA (or the insertion point for one) is a binary search
 *     over the directory followed by a binary search inside one block:
 *     O(log n) with only a handful of cache-line touches.
 *   - Insertion/removal inside a block is a memmove of at most BLK_CAP
 *     entries; blocks split when full and are merged/redistributed with a
 *     neighbour when they fall below BLK_MIN, keeping memory proportional
 *     to the live VMA count.
 *
 * There is no process-global state: every vmi_t owns all of its memory, so
 * independent indices are fully concurrent and ASan/UBSan/leak clean.
 *
 * The public-API logic (argument validation, cyclic first-fit search,
 * detach-then-reinsert for unmap/protect, full-coverage check for protect)
 * is kept line-for-line equivalent to the starter, so status codes, chosen
 * addresses, splitting and coalescing behaviour are unchanged.
 *
 * SPDX-License-Identifier: MIT
 */
#include "vm_index.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Max entries per block.  512 * 24 bytes ~= 12 KiB of payload. */
#define BLK_CAP ((uint32_t)512)
/* Rebalance threshold: blocks below this are merged/redistributed. */
#define BLK_MIN (BLK_CAP / 4u)

typedef struct vmi_ent {
    vmi_addr_t start;   /* inclusive, page aligned */
    vmi_addr_t end;     /* exclusive, page aligned */
    unsigned prot;
} vmi_ent_t;

typedef struct vmi_blk {
    uint32_t n;             /* number of live entries, 1..BLK_CAP */
    vmi_ent_t e[BLK_CAP];   /* sorted by start, strictly increasing */
} vmi_blk_t;

/* Position of one entry: dir[dp] is the block, idx the slot inside it.
 * The one-past-end position is represented by dp == nblocks (idx == 0). */
typedef struct vmi_pos {
    size_t dp;
    uint32_t idx;
} vmi_pos_t;

struct vmi_index {
    vmi_addr_t min_addr;
    vmi_addr_t max_addr;
    vmi_blk_t **dir;        /* ordered blocks, each non-empty, sorted */
    size_t nblocks;
    size_t dircap;
    size_t count;           /* total number of live entries */
};

static int is_power_of_two(size_t x)
{
    return x != 0 && (x & (x - 1)) == 0;
}

/* Round x up to a power-of-two alignment.  Return 0 on uint64 overflow. */
static int align_up_u64(vmi_addr_t x, vmi_addr_t align, vmi_addr_t *out)
{
    vmi_addr_t rem = x & (align - 1);
    if (rem == 0) {
        *out = x;
        return 1;
    }
    if (x > UINT64_MAX - (align - rem)) {
        return 0;
    }
    *out = x + (align - rem);
    return 1;
}

static int prot_is_valid(unsigned prot)
{
    return (prot & ~(unsigned)(VMI_PROT_READ | VMI_PROT_WRITE | VMI_PROT_EXEC)) == 0;
}

static int range_is_valid(const vmi_t *vmi, vmi_addr_t addr, size_t len,
                          vmi_addr_t *end_out)
{
    vmi_addr_t length;

    if (vmi == NULL || len == 0) {
        return 0;
    }
    if ((addr % VMI_PAGE_SIZE) != 0 || (((uint64_t)len) % VMI_PAGE_SIZE) != 0) {
        return 0;
    }
    if (addr < vmi->min_addr || addr >= vmi->max_addr) {
        return 0;
    }
    length = (vmi_addr_t)len;
    if (length > vmi->max_addr - addr) {
        return 0;
    }
    *end_out = addr + length;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Position helpers over the directory of blocks.                     */
/* ------------------------------------------------------------------ */

static int pos_valid(const vmi_t *vmi, vmi_pos_t p)
{
    return p.dp < vmi->nblocks && p.idx < vmi->dir[p.dp]->n;
}

/* p must be valid. */
static const vmi_ent_t *pos_ent(const vmi_t *vmi, vmi_pos_t p)
{
    return &vmi->dir[p.dp]->e[p.idx];
}

/* p must be valid; moves to the next entry or the one-past-end marker. */
static void pos_advance(const vmi_t *vmi, vmi_pos_t *p)
{
    p->idx++;
    if (p->idx >= vmi->dir[p->dp]->n) {
        p->dp++;
        p->idx = 0;
    }
}

/*
 * Lower bound: first entry (in global order) with start >= key.
 * On absence, *out is set to the one-past-end marker (dp == nblocks).
 */
static void lower_bound(const vmi_t *vmi, vmi_addr_t key, vmi_pos_t *out)
{
    size_t lo = 0;
    size_t hi = vmi->nblocks;

    if (vmi->nblocks == 0) {
        out->dp = 0;
        out->idx = 0;
        return;
    }
    /* First block whose first entry starts above key. */
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (vmi->dir[mid]->e[0].start <= key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == 0) {
        out->dp = 0;
        out->idx = 0;
        return;
    }
    {
        vmi_blk_t *b = vmi->dir[lo - 1];
        uint32_t lo2 = 0;
        uint32_t hi2 = b->n;
        while (lo2 < hi2) {
            uint32_t mid = lo2 + (hi2 - lo2) / 2;
            if (b->e[mid].start >= key) {
                hi2 = mid;
            } else {
                lo2 = mid + 1;
            }
        }
        if (lo2 < b->n) {
            out->dp = lo - 1;
            out->idx = lo2;
            return;
        }
    }
    if (lo < vmi->nblocks) {
        out->dp = lo;
        out->idx = 0;
        return;
    }
    out->dp = vmi->nblocks;
    out->idx = 0;
}

/*
 * First entry with end > cursor (equivalent to the starter's "skip areas
 * with end <= cursor" walk).  Returns 0 when no such entry exists.
 */
static int first_end_gt(const vmi_t *vmi, vmi_addr_t cursor, vmi_pos_t *out)
{
    vmi_pos_t p;
    vmi_pos_t pred = {0, 0};
    int have_pred = 0;

    lower_bound(vmi, cursor, &p);
    if (p.idx > 0) {
        pred = p;
        pred.idx--;
        have_pred = 1;
    } else if (p.dp > 0) {
        pred.dp = p.dp - 1;
        pred.idx = vmi->dir[pred.dp]->n - 1;
        have_pred = 1;
    }
    if (have_pred && vmi->dir[pred.dp]->e[pred.idx].end > cursor) {
        *out = pred;
        return 1;
    }
    if (pos_valid(vmi, p)) {
        *out = p;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Directory / block structural maintenance.                          */
/* ------------------------------------------------------------------ */

static int dir_reserve(vmi_t *vmi, size_t need)
{
    size_t cap;
    vmi_blk_t **nd;

    if (need <= vmi->dircap) {
        return 1;
    }
    cap = vmi->dircap ? vmi->dircap : 16;
    while (cap < need) {
        cap *= 2;
    }
    nd = (vmi_blk_t **)realloc(vmi->dir, cap * sizeof(*nd));
    if (nd == NULL) {
        return 0;
    }
    vmi->dir = nd;
    vmi->dircap = cap;
    return 1;
}

static void dir_remove_at(vmi_t *vmi, size_t dp)
{
    memmove(vmi->dir + dp, vmi->dir + dp + 1,
            (vmi->nblocks - dp - 1) * sizeof(*vmi->dir));
    vmi->nblocks--;
}

/* Split the full block at dp into two half-full adjacent blocks. */
static vmi_status_t split_block(vmi_t *vmi, size_t dp)
{
    vmi_blk_t *b = vmi->dir[dp];
    vmi_blk_t *nb;
    uint32_t mid = b->n / 2;

    if (!dir_reserve(vmi, vmi->nblocks + 1)) {
        return VMI_ENOMEM;
    }
    nb = (vmi_blk_t *)malloc(sizeof(*nb));
    if (nb == NULL) {
        return VMI_ENOMEM;
    }
    nb->n = b->n - mid;
    memcpy(nb->e, b->e + mid, (size_t)nb->n * sizeof(nb->e[0]));
    b->n = mid;
    memmove(vmi->dir + dp + 2, vmi->dir + dp + 1,
            (vmi->nblocks - dp - 1) * sizeof(*vmi->dir));
    vmi->dir[dp + 1] = nb;
    vmi->nblocks++;
    return VMI_OK;
}

/*
 * Merge/redistribute the (under-full) block at dp with its larger
 * neighbour.  If fix is non-NULL it is a live position of an entry that
 * lives inside the block at dp and must be remapped across the change.
 */
static void rebalance_at(vmi_t *vmi, size_t dp, vmi_pos_t *fix)
{
    vmi_blk_t *b = vmi->dir[dp];
    vmi_blk_t *prev = dp > 0 ? vmi->dir[dp - 1] : NULL;
    vmi_blk_t *next = dp + 1 < vmi->nblocks ? vmi->dir[dp + 1] : NULL;
    vmi_blk_t *c;
    int c_is_next;
    size_t total;

    if (prev == NULL && next == NULL) {
        return;
    }
    if (prev == NULL) {
        c = next;
        c_is_next = 1;
    } else if (next == NULL) {
        c = prev;
        c_is_next = 0;
    } else if (next->n >= prev->n) {
        c = next;
        c_is_next = 1;
    } else {
        c = prev;
        c_is_next = 0;
    }

    total = (size_t)b->n + (size_t)c->n;
    if (total <= (size_t)BLK_CAP) {
        /* Merge: all entries of b followed by (or after) all of c. */
        if (c_is_next) {
            memcpy(b->e + b->n, c->e, (size_t)c->n * sizeof(c->e[0]));
            b->n += c->n;
            dir_remove_at(vmi, dp + 1);
            free(c);
            /* fix stays valid: entries before it are untouched. */
        } else {
            size_t bn = b->n;
            memcpy(c->e + c->n, b->e, (size_t)b->n * sizeof(b->e[0]));
            c->n += b->n;
            dir_remove_at(vmi, dp);
            free(b);
            if (fix != NULL) {
                fix->dp = dp - 1;
                fix->idx += (uint32_t)bn;
            }
        }
    } else {
        /* Redistribute to ~half/half, preserving order. */
        size_t target = total / 2;
        if (c_is_next) {
            size_t d = (size_t)c->n - target;
            memcpy(b->e + b->n, c->e, d * sizeof(c->e[0]));
            memmove(c->e, c->e + d, ((size_t)c->n - d) * sizeof(c->e[0]));
            b->n += (uint32_t)d;
            c->n -= (uint32_t)d;
            /* fix stays valid: entries before it are untouched. */
        } else {
            size_t d = (size_t)prev->n - target;
            memmove(b->e + d, b->e, (size_t)b->n * sizeof(b->e[0]));
            memcpy(b->e, prev->e + prev->n - d, d * sizeof(prev->e[0]));
            prev->n -= (uint32_t)d;
            b->n += (uint32_t)d;
            if (fix != NULL) {
                fix->idx += (uint32_t)d;
            }
        }
    }
}

/*
 * Remove the entry at the valid position p.  Keeps the structural
 * invariants: no empty blocks, no blocks below BLK_MIN (unless it is the
 * only block).
 */
static void remove_entry_at(vmi_t *vmi, vmi_pos_t p)
{
    vmi_blk_t *b = vmi->dir[p.dp];

    memmove(b->e + p.idx, b->e + p.idx + 1,
            (size_t)(b->n - p.idx - 1) * sizeof(b->e[0]));
    b->n--;
    vmi->count--;
    if (b->n == 0) {
        free(b);
        dir_remove_at(vmi, p.dp);
    } else if (b->n < BLK_MIN && vmi->nblocks > 1) {
        rebalance_at(vmi, p.dp, NULL);
    }
}

/* ------------------------------------------------------------------ */
/* Core VMA operations (semantics identical to the starter).          */
/* ------------------------------------------------------------------ */

/*
 * Insert an already-free interval [start,end).  The caller guarantees that
 * it overlaps no existing area.  Coalesce with left/right neighbours of
 * equal protection.
 */
static vmi_status_t insert_piece(vmi_t *vmi, vmi_addr_t start, vmi_addr_t end,
                                 unsigned prot)
{
    vmi_pos_t p;
    vmi_pos_t pred = {0, 0};
    vmi_ent_t *pr;
    vmi_ent_t *cur;
    int have_pred;
    int merge_left;
    int merge_right;
    vmi_blk_t *b;

    lower_bound(vmi, start, &p);

    /* pred = last entry with start < start_new (may be absent). */
    have_pred = 0;
    if (p.idx > 0) {
        pred = p;
        pred.idx--;
        have_pred = 1;
    } else if (p.dp > 0) {
        pred.dp = p.dp - 1;
        pred.idx = vmi->dir[pred.dp]->n - 1;
        have_pred = 1;
    }
    pr = have_pred ? &vmi->dir[pred.dp]->e[pred.idx] : NULL;
    cur = pos_valid(vmi, p) ? &vmi->dir[p.dp]->e[p.idx] : NULL;

    merge_left = (pr != NULL && pr->end == start && pr->prot == prot);
    merge_right = (cur != NULL && cur->start == end && cur->prot == prot);

    if (merge_left && merge_right) {
        pr->end = cur->end;
        remove_entry_at(vmi, p);
        return VMI_OK;
    }
    if (merge_left) {
        pr->end = end;
        return VMI_OK;
    }
    if (merge_right) {
        cur->start = start;
        return VMI_OK;
    }

    /* Plain insertion at p. */
    if (vmi->nblocks == 0) {
        vmi_blk_t *nb;
        if (!dir_reserve(vmi, 1)) {
            return VMI_ENOMEM;
        }
        nb = (vmi_blk_t *)malloc(sizeof(*nb));
        if (nb == NULL) {
            return VMI_ENOMEM;
        }
        nb->n = 1;
        nb->e[0].start = start;
        nb->e[0].end = end;
        nb->e[0].prot = prot;
        vmi->dir[0] = nb;
        vmi->nblocks = 1;
        vmi->count = 1;
        return VMI_OK;
    }
    if (p.dp == vmi->nblocks) {
        p.dp = vmi->nblocks - 1;
        p.idx = vmi->dir[p.dp]->n;
    }
    b = vmi->dir[p.dp];
    if (b->n == BLK_CAP) {
        vmi_status_t st = split_block(vmi, p.dp);
        if (st != VMI_OK) {
            return st;
        }
        lower_bound(vmi, start, &p);
        if (p.dp == vmi->nblocks) {
            p.dp = vmi->nblocks - 1;
            p.idx = vmi->dir[p.dp]->n;
        }
        b = vmi->dir[p.dp];
    }
    memmove(b->e + p.idx + 1, b->e + p.idx,
            (size_t)(b->n - p.idx) * sizeof(b->e[0]));
    b->e[p.idx].start = start;
    b->e[p.idx].end = end;
    b->e[p.idx].prot = prot;
    b->n++;
    vmi->count++;
    return VMI_OK;
}

static int gap_candidate(vmi_addr_t gap_start, vmi_addr_t gap_end,
                         vmi_addr_t cursor, vmi_addr_t len, vmi_addr_t align,
                         int has_limit, vmi_addr_t limit, vmi_addr_t *out)
{
    vmi_addr_t base = cursor > gap_start ? cursor : gap_start;
    vmi_addr_t candidate;

    if (!align_up_u64(base, align, &candidate)) {
        return 0;
    }
    if (has_limit && candidate >= limit) {
        return 0;
    }
    if (candidate < gap_start || candidate > gap_end) {
        return 0;
    }
    if (len > gap_end - candidate) {
        return 0;
    }
    *out = candidate;
    return 1;
}

/* First fit in gaps whose aligned candidate is >= cursor (and < limit). */
static int scan_gaps(const vmi_t *vmi, vmi_addr_t cursor, vmi_addr_t len,
                     vmi_addr_t align, int has_limit, vmi_addr_t limit,
                     vmi_addr_t *out)
{
    vmi_pos_t p;
    vmi_addr_t gap_start = cursor;
    int found = 0;

    if (first_end_gt(vmi, cursor, &p)) {
        while (pos_valid(vmi, p)) {
            const vmi_ent_t *e = pos_ent(vmi, p);
            if (gap_start < e->start) {
                if (gap_candidate(gap_start, e->start, cursor, len, align,
                                  has_limit, limit, out)) {
                    found = 1;
                    break;
                }
            }
            if (e->end > gap_start) {
                gap_start = e->end;
            }
            pos_advance(vmi, &p);
        }
    }
    if (!found && gap_start < vmi->max_addr) {
        if (gap_candidate(gap_start, vmi->max_addr, cursor, len, align,
                          has_limit, limit, out)) {
            found = 1;
        }
    }
    return found;
}

vmi_status_t vmi_map(vmi_t *vmi, vmi_addr_t hint, size_t len, size_t align,
                     unsigned prot, vmi_addr_t *out)
{
    vmi_addr_t length;
    vmi_addr_t alignment;
    vmi_addr_t base;
    vmi_addr_t scan_start;
    vmi_addr_t chosen = 0;
    int found = 0;

    if (vmi == NULL || out == NULL || len == 0 || !prot_is_valid(prot)) {
        return VMI_EINVAL;
    }
    if ((((uint64_t)len) % VMI_PAGE_SIZE) != 0) {
        return VMI_EINVAL;
    }
    if (align == 0) {
        alignment = VMI_PAGE_SIZE;
    } else {
        if (!is_power_of_two(align) || align < (size_t)VMI_PAGE_SIZE) {
            return VMI_EINVAL;
        }
        alignment = (vmi_addr_t)align;
    }

    length = (vmi_addr_t)len;
    if (length > vmi->max_addr - vmi->min_addr) {
        return VMI_ENOSPC;
    }

    base = (hint == 0 || hint < vmi->min_addr) ? vmi->min_addr : hint;
    if (!align_up_u64(base, alignment, &scan_start)) {
        scan_start = vmi->max_addr;
    }

    if (scan_start <= vmi->max_addr) {
        found = scan_gaps(vmi, scan_start, length, alignment, 0, 0, &chosen);
    }
    if (!found && scan_start > vmi->min_addr) {
        found = scan_gaps(vmi, vmi->min_addr, length, alignment, 1,
                          scan_start, &chosen);
    }
    if (!found) {
        return VMI_ENOSPC;
    }

    {
        vmi_status_t st = insert_piece(vmi, chosen, chosen + length, prot);
        if (st != VMI_OK) {
            return st;
        }
    }
    *out = chosen;
    return VMI_OK;
}

/*
 * Remove every area overlapping [addr,end), copying the old descriptors to
 * a freshly allocated array.  The caller has already validated the range.
 * The overlapping entries form one contiguous run of the sorted sequence,
 * so they are located with a single lower-bound and removed in place.
 */
static vmi_status_t detach_overlaps(vmi_t *vmi, vmi_addr_t addr,
                                    vmi_addr_t end, vmi_ent_t **slices_out,
                                    size_t *n_out)
{
    vmi_pos_t p;
    size_t n = 0;
    size_t i = 0;
    vmi_ent_t *slices;

    *slices_out = NULL;
    *n_out = 0;

    if (!first_end_gt(vmi, addr, &p)) {
        return VMI_OK;
    }
    {
        vmi_pos_t q = p;
        while (pos_valid(vmi, q) && pos_ent(vmi, q)->start < end) {
            n++;
            pos_advance(vmi, &q);
        }
    }
    if (n == 0) {
        return VMI_OK;
    }

    slices = (vmi_ent_t *)malloc(n * sizeof(*slices));
    if (slices == NULL) {
        return VMI_ENOMEM;
    }

    while (pos_valid(vmi, p) && pos_ent(vmi, p)->start < end) {
        vmi_blk_t *b = vmi->dir[p.dp];
        slices[i] = *pos_ent(vmi, p);
        i++;
        memmove(b->e + p.idx, b->e + p.idx + 1,
                (size_t)(b->n - p.idx - 1) * sizeof(b->e[0]));
        b->n--;
        vmi->count--;
        if (b->n == 0) {
            free(b);
            dir_remove_at(vmi, p.dp);
            /* dp now points at what used to be the next block. */
        } else if (p.idx == b->n) {
            p.dp++;
            p.idx = 0;
        }
    }

    /* Restore the "no under-full block" invariant after bulk removal. */
    {
        size_t dp;
        for (dp = 0; dp < vmi->nblocks; dp++) {
            while (vmi->dir[dp]->n < BLK_MIN && vmi->nblocks > 1) {
                rebalance_at(vmi, dp, NULL);
            }
        }
    }

    *slices_out = slices;
    *n_out = i;
    return VMI_OK;
}

vmi_status_t vmi_unmap(vmi_t *vmi, vmi_addr_t addr, size_t len)
{
    vmi_addr_t end;
    vmi_ent_t *slices = NULL;
    size_t n = 0;
    size_t i;
    vmi_status_t st;

    if (!range_is_valid(vmi, addr, len, &end)) {
        return VMI_EINVAL;
    }
    st = detach_overlaps(vmi, addr, end, &slices, &n);
    if (st != VMI_OK) {
        return st;
    }
    for (i = 0; i < n; i++) {
        if (slices[i].start < addr) {
            st = insert_piece(vmi, slices[i].start, addr, slices[i].prot);
            if (st != VMI_OK) {
                free(slices);
                return st;
            }
        }
        if (slices[i].end > end) {
            st = insert_piece(vmi, end, slices[i].end, slices[i].prot);
            if (st != VMI_OK) {
                free(slices);
                return st;
            }
        }
    }
    free(slices);
    return VMI_OK;
}

/* Check that every page in [addr,end) is covered, without mutating. */
static int range_is_fully_mapped(const vmi_t *vmi, vmi_addr_t addr,
                                 vmi_addr_t end)
{
    vmi_addr_t expect = addr;
    vmi_pos_t p;

    if (!first_end_gt(vmi, addr, &p)) {
        return 0;
    }
    while (expect < end) {
        const vmi_ent_t *e;
        if (!pos_valid(vmi, p)) {
            return 0;
        }
        e = pos_ent(vmi, p);
        if (e->end <= expect) {
            pos_advance(vmi, &p);
            continue;
        }
        if (e->start > expect) {
            return 0;
        }
        expect = e->end < end ? e->end : end;
        pos_advance(vmi, &p);
    }
    return expect >= end;
}

vmi_status_t vmi_protect(vmi_t *vmi, vmi_addr_t addr, size_t len,
                         unsigned prot)
{
    vmi_addr_t end;
    vmi_ent_t *slices = NULL;
    size_t n = 0;
    size_t i;
    vmi_status_t st;

    if (!range_is_valid(vmi, addr, len, &end) || !prot_is_valid(prot)) {
        return VMI_EINVAL;
    }
    if (!range_is_fully_mapped(vmi, addr, end)) {
        return VMI_ENOMEM;
    }
    st = detach_overlaps(vmi, addr, end, &slices, &n);
    if (st != VMI_OK) {
        return st;
    }

    for (i = 0; i < n; i++) {
        vmi_addr_t s = slices[i].start;
        vmi_addr_t e = slices[i].end;
        vmi_addr_t left_end = e < addr ? e : addr;
        vmi_addr_t mid_start = s > addr ? s : addr;
        vmi_addr_t mid_end = e < end ? e : end;
        vmi_addr_t right_start = s > end ? s : end;

        if (s < left_end) {
            st = insert_piece(vmi, s, left_end, slices[i].prot);
            if (st != VMI_OK) {
                free(slices);
                return st;
            }
        }
        if (mid_start < mid_end) {
            st = insert_piece(vmi, mid_start, mid_end, prot);
            if (st != VMI_OK) {
                free(slices);
                return st;
            }
        }
        if (right_start < e) {
            st = insert_piece(vmi, right_start, e, slices[i].prot);
            if (st != VMI_OK) {
                free(slices);
                return st;
            }
        }
    }
    free(slices);
    return VMI_OK;
}

vmi_status_t vmi_find(const vmi_t *vmi, vmi_addr_t addr, vmi_mapping_t *out)
{
    vmi_pos_t p;
    const vmi_ent_t *e;

    if (vmi == NULL || out == NULL) {
        return VMI_EINVAL;
    }
    lower_bound(vmi, addr, &p);
    /* Predecessor: last entry with start <= addr when p.idx == 0 handled
     * below; otherwise the entry just before the lower bound. */
    if (p.idx > 0) {
        e = &vmi->dir[p.dp]->e[p.idx - 1];
    } else if (p.dp > 0) {
        e = &vmi->dir[p.dp - 1]->e[vmi->dir[p.dp - 1]->n - 1];
    } else {
        e = NULL;
    }
    if (e != NULL && addr < e->end) {
        out->start = e->start;
        out->end = e->end;
        out->prot = e->prot;
        return VMI_OK;
    }
    if (pos_valid(vmi, p) && vmi->dir[p.dp]->e[p.idx].start == addr) {
        out->start = vmi->dir[p.dp]->e[p.idx].start;
        out->end = vmi->dir[p.dp]->e[p.idx].end;
        out->prot = vmi->dir[p.dp]->e[p.idx].prot;
        return VMI_OK;
    }
    return VMI_ENOENT;
}

int vmi_validate(const vmi_t *vmi)
{
    const vmi_ent_t *prev = NULL;
    vmi_addr_t prev_end;
    size_t n = 0;
    size_t dp;

    if (vmi == NULL) {
        return 1;
    }
    if (vmi->min_addr >= vmi->max_addr ||
        (vmi->min_addr % VMI_PAGE_SIZE) != 0 ||
        (vmi->max_addr % VMI_PAGE_SIZE) != 0) {
        return 2;
    }
    prev_end = vmi->min_addr;
    for (dp = 0; dp < vmi->nblocks; dp++) {
        const vmi_blk_t *b = vmi->dir[dp];
        uint32_t idx;

        if (b == NULL || b->n == 0 || b->n > BLK_CAP) {
            return 3;
        }
        for (idx = 0; idx < b->n; idx++) {
            const vmi_ent_t *e = &b->e[idx];

            if ((e->start % VMI_PAGE_SIZE) != 0 ||
                (e->end % VMI_PAGE_SIZE) != 0) {
                return 4;
            }
            if (e->start < vmi->min_addr || e->end > vmi->max_addr ||
                e->start >= e->end) {
                return 5;
            }
            if (e->start < prev_end) {
                return 6;
            }
            if (!prot_is_valid(e->prot)) {
                return 7;
            }
            if (prev != NULL && prev->prot == e->prot &&
                prev->end == e->start) {
                return 8;
            }
            prev = e;
            prev_end = e->end;
            n++;
        }
    }
    if (n != vmi->count) {
        return 9;
    }
    return 0;
}

size_t vmi_area_count(const vmi_t *vmi)
{
    return vmi == NULL ? 0 : vmi->count;
}

vmi_t *vmi_create(vmi_addr_t min_addr, vmi_addr_t max_addr)
{
    vmi_t *vmi;

    if (min_addr >= max_addr) {
        return NULL;
    }
    if ((min_addr % VMI_PAGE_SIZE) != 0 || (max_addr % VMI_PAGE_SIZE) != 0) {
        return NULL;
    }

    vmi = (vmi_t *)calloc(1, sizeof(*vmi));
    if (vmi == NULL) {
        return NULL;
    }
    vmi->min_addr = min_addr;
    vmi->max_addr = max_addr;
    return vmi;
}

void vmi_destroy(vmi_t *vmi)
{
    size_t dp;

    if (vmi == NULL) {
        return;
    }
    for (dp = 0; dp < vmi->nblocks; dp++) {
        free(vmi->dir[dp]);
    }
    free(vmi->dir);
    free(vmi);
}
