/*
 * VMArena: address-ordered AVL tree of coalesced mappings.
 *
 * SPDX-License-Identifier: MIT
 */
#include "vm_index.h"

#include <stdint.h>
#include <stdlib.h>

typedef struct vma {
    vmi_mapping_t area;
    struct vma *left;
    struct vma *right;
    unsigned height;
    /* The largest gap strictly between mappings in [first,last). */
    vmi_addr_t first;
    vmi_addr_t last;
    vmi_addr_t max_gap;
} vma_t;

struct vmi_index {
    vmi_addr_t min_addr;
    vmi_addr_t max_addr;
    vma_t *root;
    size_t count;
};

static unsigned height(const vma_t *t)
{
    return t ? t->height : 0;
}

static vmi_addr_t larger(vmi_addr_t a, vmi_addr_t b)
{
    return a > b ? a : b;
}

static void refresh(vma_t *t)
{
    const vma_t *l = t->left, *r = t->right;
    unsigned lh = height(l), rh = height(r);
    t->height = 1 + (lh > rh ? lh : rh);
    t->first = l ? l->first : t->area.start;
    t->last = r ? r->last : t->area.end;
    t->max_gap = 0;
    if (l) {
        t->max_gap = larger(l->max_gap, t->area.start - l->last);
    }
    if (r) {
        vmi_addr_t gap = larger(r->max_gap, r->first - t->area.end);
        t->max_gap = larger(t->max_gap, gap);
    }
}

static vma_t *rotate_left(vma_t *t)
{
    vma_t *r = t->right;
    t->right = r->left;
    r->left = t;
    refresh(t);
    refresh(r);
    return r;
}

static vma_t *rotate_right(vma_t *t)
{
    vma_t *l = t->left;
    t->left = l->right;
    l->right = t;
    refresh(t);
    refresh(l);
    return l;
}

static vma_t *balance(vma_t *t)
{
    vma_t *l = t->left, *r = t->right;
    if (height(l) > height(r) + 1) {
        if (height(l->right) > height(l->left)) {
            t->left = rotate_left(l);
        }
        return rotate_right(t);
    }
    if (height(r) > height(l) + 1) {
        if (height(r->left) > height(r->right)) {
            t->right = rotate_right(r);
        }
        return rotate_left(t);
    }
    refresh(t);
    return t;
}

/* Join arbitrary heights by descending the taller tree to the pivot's level.
 * On the way back each child height has increased by at most one. */
static vma_t *join(vma_t *l, vma_t *pivot, vma_t *r)
{
    if (height(l) > height(r) + 1) {
        l->right = join(l->right, pivot, r);
        return balance(l);
    }
    if (height(r) > height(l) + 1) {
        r->left = join(l, pivot, r->left);
        return balance(r);
    }
    pivot->left = l;
    pivot->right = r;
    refresh(pivot);
    return pivot;
}

/* Partition by start address. The caller handles any straddling mapping. */
static void split(vma_t *t, vmi_addr_t key, vma_t **lo, vma_t **hi)
{
    vma_t *mid;
    if (!t || key <= t->first) {
        *lo = NULL;
        *hi = t;
    } else if (key >= t->last) {
        *lo = t;
        *hi = NULL;
    } else if (key <= t->area.start) {
        split(t->left, key, lo, &mid);
        *hi = join(mid, t, t->right);
    } else {
        split(t->right, key, &mid, hi);
        *lo = join(t->left, t, mid);
    }
}

static vma_t *pop_first(vma_t *t, vma_t **first)
{
    if (!t->left) {
        *first = t;
        return t->right;
    }
    t->left = pop_first(t->left, first);
    return balance(t);
}

static vma_t *concat(vma_t *l, vma_t *r)
{
    vma_t *pivot;
    if (!l || !r) {
        return l ? l : r;
    }
    r = pop_first(r, &pivot);
    return join(l, pivot, r);
}

static size_t release_tree(vma_t *t)
{
    size_t count;
    if (!t) {
        return 0;
    }
    count = 1 + release_tree(t->left) + release_tree(t->right);
    free(t);
    return count;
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
    vmi->root = NULL;
    return vmi;
}

void vmi_destroy(vmi_t *vmi)
{
    if (vmi) {
        release_tree(vmi->root);
        free(vmi);
    }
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

static int prot_is_valid(unsigned prot)
{
    return (prot & ~(unsigned)(VMI_PROT_READ | VMI_PROT_WRITE | VMI_PROT_EXEC)) == 0;
}

static const vmi_mapping_t *lookup(const vma_t *t, vmi_addr_t addr)
{
    while (t) {
        if (addr < t->area.start) {
            t = t->left;
        } else if (addr >= t->area.end) {
            t = t->right;
        } else {
            return &t->area;
        }
    }
    return NULL;
}

vmi_status_t vmi_find(const vmi_t *vmi, vmi_addr_t addr, vmi_mapping_t *out)
{
    const vmi_mapping_t *area;
    if (!vmi || !out) {
        return VMI_EINVAL;
    }
    area = lookup(vmi->root, addr);
    if (!area) {
        return VMI_ENOENT;
    }
    *out = *area;
    return VMI_OK;
}

/* The root intersects the edit or is an equal-protection neighbour.
 * Keep at most two residual pieces. Fold matching neighbours into the
 * replacement by extending the cut points to their outer boundaries. */
static vmi_status_t replace_middle(vmi_t *vmi, vma_t **link, vmi_addr_t start,
                                   vmi_addr_t end, int mapped, unsigned prot)
{
    vma_t *t = *link;
    const vmi_mapping_t *left = start > vmi->min_addr
                              ? lookup(t, start - 1) : NULL;
    const vmi_mapping_t *right = lookup(t, end);
    vmi_addr_t lo = start, hi = end;
    vmi_mapping_t pieces[3];
    vma_t *nodes[3], *before, *after, *discard;
    unsigned n = 0, i;

    if (left && mapped && left->prot == prot) {
        lo = start = left->start;
    } else if (left && left->end > start) {
        lo = left->start;
        pieces[n++] = (vmi_mapping_t){lo, start, left->prot};
    }
    if (right && mapped && right->prot == prot) {
        hi = end = right->end;
    }
    if (mapped) {
        pieces[n++] = (vmi_mapping_t){start, end, prot};
    }
    if (right && right->end > end && right->start < end) {
        hi = right->end;
        pieces[n++] = (vmi_mapping_t){end, hi, right->prot};
    }

    /* Reuse the root and reserve any extra nodes before changing the tree. */
    nodes[0] = t;
    for (i = 1; i < n; ++i) {
        nodes[i] = malloc(sizeof(*nodes[i]));
        if (!nodes[i]) {
            while (i > 1) {
                free(nodes[--i]);
            }
            return VMI_ENOMEM;
        }
    }

    split(t->left, lo, &before, &discard);
    vmi->count -= release_tree(discard);
    split(t->right, hi, &discard, &after);
    vmi->count -= release_tree(discard);
    if (!n) {
        free(t);
        --vmi->count;
        *link = concat(before, after);
    } else {
        vmi->count += n - 1;
        for (i = 0; i < n; ++i) {
            nodes[i]->area = pieces[i];
            before = join(before, nodes[i], i + 1 == n ? after : NULL);
        }
        *link = before;
    }
    return VMI_OK;
}

/* Descend once past unaffected ancestors. A large deletion can shrink a
 * child by several levels, so rebuild with join rather than one rotation. */
static vmi_status_t replace_range(vmi_t *vmi, vma_t **link, vmi_addr_t start,
                                  vmi_addr_t end, int mapped, unsigned prot)
{
    vma_t *t = *link;
    vma_t **child;
    vmi_status_t status;
    int matches;

    if (!t) {
        if (mapped) {
            t = malloc(sizeof(*t));
            if (!t) {
                return VMI_ENOMEM;
            }
            t->area = (vmi_mapping_t){start, end, prot};
            *link = join(NULL, t, NULL);
            ++vmi->count;
        }
        return VMI_OK;
    }
    matches = mapped && t->area.prot == prot;
    if (end < t->area.start || (end == t->area.start && !matches)) {
        child = &t->left;
    } else if (start > t->area.end || (start == t->area.end && !matches)) {
        child = &t->right;
    } else if (matches && start >= t->area.start && end <= t->area.end) {
        return VMI_OK;
    } else {
        return replace_middle(vmi, link, start, end, mapped, prot);
    }
    status = replace_range(vmi, child, start, end, mapped, prot);
    if (status == VMI_OK) {
        *link = join(t->left, t, t->right);
    }
    return status;
}

/* Search [lo,hi) in address order. The outer gaps are bounded by the
 * caller, while max_gap covers only the inner gaps. Check padding against
 * remaining space before rounding, even for hints near UINT64_MAX. */
static int first_fit(const vma_t *t, vmi_addr_t lo, vmi_addr_t hi,
                     vmi_addr_t len, vmi_addr_t align, vmi_addr_t *out)
{
    vmi_addr_t pad = (0 - lo) & (align - 1);
    if (lo >= hi || hi - lo < len || pad > hi - lo - len) {
        return 0;
    }
    lo += pad;
    if (!t || lo >= t->last || (lo < t->first && len <= t->first - lo)) {
        *out = lo;
        return 1;
    }
    if (t->max_gap < len) {
        return first_fit(NULL, t->last, hi, len, align, out);
    }
    if (lo < t->area.start &&
        first_fit(t->left, lo, t->area.start, len, align, out)) {
        return 1;
    }
    return first_fit(t->right, larger(lo, t->area.end), hi, len, align, out);
}

vmi_status_t vmi_map(vmi_t *vmi, vmi_addr_t hint, size_t len, size_t align,
                     unsigned prot, vmi_addr_t *out)
{
    vmi_addr_t base, chosen;
    vmi_status_t status;
    if (!vmi || !out || !len || len % VMI_PAGE_SIZE || !prot_is_valid(prot)) {
        return VMI_EINVAL;
    }
    if (!align) {
        align = (size_t)VMI_PAGE_SIZE;
    } else if (align < VMI_PAGE_SIZE || (align & (align - 1))) {
        return VMI_EINVAL;
    }
    base = larger(hint, vmi->min_addr);
    /* A failed first pass rules out all starts >= base. On wrap a valid
     * mapping may start below base and extend past it. */
    if (!first_fit(vmi->root, base, vmi->max_addr, len, align, &chosen) &&
        (base == vmi->min_addr ||
         !first_fit(vmi->root, vmi->min_addr, vmi->max_addr, len, align, &chosen))) {
        return VMI_ENOSPC;
    }
    status = replace_range(vmi, &vmi->root, chosen, chosen + len, 1, prot);
    if (status == VMI_OK) {
        *out = chosen;
    }
    return status;
}

vmi_status_t vmi_unmap(vmi_t *vmi, vmi_addr_t addr, size_t len)
{
    vmi_addr_t end;
    if (!range_is_valid(vmi, addr, len, &end)) {
        return VMI_EINVAL;
    }
    return replace_range(vmi, &vmi->root, addr, end, 0, 0);
}

/* An entire subtree is covered iff it has no internal gap. Only partial
 * subtrees along the two boundary paths need further inspection. */
static int covered(const vma_t *t, vmi_addr_t start, vmi_addr_t end)
{
    if (!t || start < t->first || end > t->last) {
        return 0;
    }
    if (!t->max_gap) {
        return 1;
    }
    if (start == t->first && end == t->last) {
        return 0;
    }
    if (start < t->area.start &&
        !covered(t->left, start, end < t->area.start ? end : t->area.start)) {
        return 0;
    }
    return end <= t->area.end ||
           covered(t->right, larger(start, t->area.end), end);
}

vmi_status_t vmi_protect(vmi_t *vmi, vmi_addr_t addr, size_t len, unsigned prot)
{
    vmi_addr_t end;
    if (!range_is_valid(vmi, addr, len, &end) || !prot_is_valid(prot)) {
        return VMI_EINVAL;
    }
    if (!covered(vmi->root, addr, end)) {
        return VMI_ENOMEM;
    }
    return replace_range(vmi, &vmi->root, addr, end, 1, prot);
}

static int validate_tree(const vma_t *t, vmi_addr_t lo, vmi_addr_t hi,
                         const vmi_mapping_t **prev, size_t *count)
{
    const vmi_mapping_t *a;
    unsigned lh, rh;
    vma_t check;
    if (!t) {
        return 0;
    }
    a = &t->area;
    if (a->start < lo || a->end > hi || a->start >= a->end ||
        a->start % VMI_PAGE_SIZE || a->end % VMI_PAGE_SIZE ||
        !prot_is_valid(a->prot)) {
        return 1;
    }
    if (validate_tree(t->left, lo, a->start, prev, count)) {
        return 1;
    }
    if (*prev && (*prev)->end == a->start && (*prev)->prot == a->prot) {
        return 1;
    }
    *prev = a;
    ++*count;
    if (validate_tree(t->right, a->end, hi, prev, count)) {
        return 1;
    }
    lh = height(t->left);
    rh = height(t->right);
    check = *t;
    refresh(&check);
    return lh > rh + 1 || rh > lh + 1 || t->height != check.height ||
           t->first != check.first || t->last != check.last ||
           t->max_gap != check.max_gap;
}

int vmi_validate(const vmi_t *vmi)
{
    const vmi_mapping_t *prev = NULL;
    size_t count = 0;
    if (!vmi || vmi->min_addr >= vmi->max_addr ||
        vmi->min_addr % VMI_PAGE_SIZE || vmi->max_addr % VMI_PAGE_SIZE) {
        return 1;
    }
    return validate_tree(vmi->root, vmi->min_addr, vmi->max_addr, &prev, &count)
           || count != vmi->count;
}

size_t vmi_area_count(const vmi_t *vmi)
{
    return vmi == NULL ? 0 : vmi->count;
}
