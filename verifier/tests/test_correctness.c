/*
 * Hidden-style correctness driver for VMArena.
 *
 * It contains an independent oracle (sorted array + spec-level logic), then
 * drives the candidate implementation through explicit boundary cases,
 * randomized differential traces, a dense coalescing pattern, and concurrent
 * use of independent indices.  It never looks at the candidate's private
 * representation.
 *
 * SPDX-License-Identifier: MIT
 */
#include "vm_index.h"

#include <inttypes.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define P VMI_PAGE_SIZE

typedef struct stats {
    uint64_t checks;
    uint64_t fails;
} stats_t;

#define CHK(st, cond, ...)                                                   \
    do {                                                                     \
        (st)->checks++;                                                      \
        if (!(cond)) {                                                       \
            (st)->fails++;                                                   \
            if ((st)->fails <= 24) {                                         \
                fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);         \
                fprintf(stderr, __VA_ARGS__);                                \
                fputc('\n', stderr);                                         \
            }                                                                \
        }                                                                    \
    } while (0)

/* ------------------------------------------------------------------ */
/* Independent oracle: sorted array, O(n) scans, O(n) insertion.       */
/* ------------------------------------------------------------------ */

typedef struct oarea {
    vmi_addr_t start;
    vmi_addr_t end;
    unsigned prot;
} oarea_t;

typedef struct oracle {
    oarea_t *a;
    size_t n;
    size_t cap;
    vmi_addr_t min_addr;
    vmi_addr_t max_addr;
} oracle_t;

static void oom_die(void)
{
    fprintf(stderr, "oracle allocation failed\n");
    abort();
}

static void o_reserve(oracle_t *o, size_t need)
{
    size_t cap;
    oarea_t *p;
    if (need <= o->cap) {
        return;
    }
    cap = o->cap == 0 ? 32 : o->cap;
    while (cap < need) {
        cap *= 2;
    }
    p = (oarea_t *)realloc(o->a, cap * sizeof(*p));
    if (p == NULL) {
        oom_die();
    }
    o->a = p;
    o->cap = cap;
}

static void o_init(oracle_t *o, vmi_addr_t min_addr, vmi_addr_t max_addr)
{
    o->a = NULL;
    o->n = 0;
    o->cap = 0;
    o->min_addr = min_addr;
    o->max_addr = max_addr;
    o_reserve(o, 32);
}

static void o_free(oracle_t *o)
{
    free(o->a);
    o->a = NULL;
    o->n = 0;
    o->cap = 0;
}

static int o_align_up(vmi_addr_t x, vmi_addr_t align, vmi_addr_t *out)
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

static int o_prot_valid(unsigned prot)
{
    return (prot & ~(unsigned)(VMI_PROT_READ | VMI_PROT_WRITE | VMI_PROT_EXEC)) ==
           0;
}

static int o_range_valid(const oracle_t *o, vmi_addr_t addr, size_t len,
                         vmi_addr_t *end)
{
    vmi_addr_t l;
    if (len == 0 || (addr % P) != 0 || (((uint64_t)len) % P) != 0) {
        return 0;
    }
    if (addr < o->min_addr || addr >= o->max_addr) {
        return 0;
    }
    l = (vmi_addr_t)len;
    if (l > o->max_addr - addr) {
        return 0;
    }
    *end = addr + l;
    return 1;
}

static int o_find_idx(const oracle_t *o, vmi_addr_t addr, size_t *idx_out)
{
    size_t lo = 0;
    size_t hi = o->n;
    if (o->n == 0) {
        return 0;
    }
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (o->a[mid].start <= addr) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == 0) {
        return 0;
    }
    if (addr < o->a[lo - 1].end) {
        if (idx_out != NULL) {
            *idx_out = lo - 1;
        }
        return 1;
    }
    return 0;
}

static void o_append_piece(oracle_t *o, vmi_addr_t start, vmi_addr_t end,
                           unsigned prot)
{
    if (start == end) {
        return;
    }
    if (o->n > 0 && o->a[o->n - 1].end == start &&
        o->a[o->n - 1].prot == prot) {
        o->a[o->n - 1].end = end;
        return;
    }
    o_reserve(o, o->n + 1);
    o->a[o->n].start = start;
    o->a[o->n].end = end;
    o->a[o->n].prot = prot;
    o->n++;
}

static int o_gap_candidate(vmi_addr_t gap_start, vmi_addr_t gap_end,
                           vmi_addr_t cursor, vmi_addr_t len,
                           vmi_addr_t align, int has_limit, vmi_addr_t limit,
                           vmi_addr_t *out)
{
    vmi_addr_t base = cursor > gap_start ? cursor : gap_start;
    vmi_addr_t candidate;
    if (!o_align_up(base, align, &candidate)) {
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

static int o_scan(const oracle_t *o, vmi_addr_t cursor, vmi_addr_t len,
                  vmi_addr_t align, int has_limit, vmi_addr_t limit,
                  vmi_addr_t *out)
{
    vmi_addr_t gap_start = cursor;
    size_t i;

    for (i = 0; i < o->n; i++) {
        const oarea_t *a = &o->a[i];
        if (a->end <= cursor) {
            continue;
        }
        if (a->start > gap_start &&
            o_gap_candidate(gap_start, a->start, cursor, len, align, has_limit,
                            limit, out)) {
            return 1;
        }
        if (a->end > gap_start) {
            gap_start = a->end;
        }
    }
    if (gap_start < o->max_addr &&
        o_gap_candidate(gap_start, o->max_addr, cursor, len, align, has_limit,
                        limit, out)) {
        return 1;
    }
    return 0;
}

static vmi_status_t o_map(oracle_t *o, vmi_addr_t hint, size_t len,
                          size_t align, unsigned prot, vmi_addr_t *out)
{
    vmi_addr_t length;
    vmi_addr_t alignment;
    vmi_addr_t base;
    vmi_addr_t scan_start;
    vmi_addr_t chosen = 0;
    int found = 0;
    size_t idx;
    size_t i;

    if (len == 0 || !o_prot_valid(prot) || out == NULL) {
        return VMI_EINVAL;
    }
    if ((((uint64_t)len) % P) != 0) {
        return VMI_EINVAL;
    }
    if (align == 0) {
        alignment = P;
    } else {
        if (align < (size_t)P || (align & (align - 1)) != 0) {
            return VMI_EINVAL;
        }
        alignment = (vmi_addr_t)align;
    }
    length = (vmi_addr_t)len;
    if (length > o->max_addr - o->min_addr) {
        return VMI_ENOSPC;
    }
    base = (hint == 0 || hint < o->min_addr) ? o->min_addr : hint;
    if (!o_align_up(base, alignment, &scan_start)) {
        scan_start = o->max_addr;
    }
    if (scan_start <= o->max_addr) {
        found = o_scan(o, scan_start, length, alignment, 0, 0, &chosen);
    }
    if (!found && scan_start > o->min_addr) {
        found = o_scan(o, o->min_addr, length, alignment, 1, scan_start,
                       &chosen);
    }
    if (!found) {
        return VMI_ENOSPC;
    }

    /* Insert [chosen, chosen+len), coalescing with equal-prot neighbours. */
    idx = 0;
    while (idx < o->n && o->a[idx].start < chosen) {
        idx++;
    }
    o_reserve(o, o->n + 1);
    if (idx > 0 && o->a[idx - 1].end == chosen &&
        o->a[idx - 1].prot == prot) {
        o->a[idx - 1].end = chosen + length;
        if (idx < o->n && o->a[idx].start == chosen + length &&
            o->a[idx].prot == prot) {
            o->a[idx - 1].end = o->a[idx].end;
            for (i = idx; i + 1 < o->n; i++) {
                o->a[i] = o->a[i + 1];
            }
            o->n--;
        }
    } else if (idx < o->n && o->a[idx].start == chosen + length &&
               o->a[idx].prot == prot) {
        o->a[idx].start = chosen;
    } else {
        for (i = o->n; i > idx; i--) {
            o->a[i] = o->a[i - 1];
        }
        o->a[idx].start = chosen;
        o->a[idx].end = chosen + length;
        o->a[idx].prot = prot;
        o->n++;
    }
    *out = chosen;
    return VMI_OK;
}

static vmi_status_t o_unmap(oracle_t *o, vmi_addr_t addr, size_t len)
{
    vmi_addr_t end;
    oracle_t tmp;
    size_t i;
    int any = 0;

    if (!o_range_valid(o, addr, len, &end)) {
        return VMI_EINVAL;
    }
    for (i = 0; i < o->n; i++) {
        if (o->a[i].end > addr && o->a[i].start < end) {
            any = 1;
            break;
        }
    }
    if (!any) {
        return VMI_OK;
    }
    o_init(&tmp, o->min_addr, o->max_addr);
    for (i = 0; i < o->n; i++) {
        const oarea_t *a = &o->a[i];
        if (a->end <= addr || a->start >= end) {
            o_append_piece(&tmp, a->start, a->end, a->prot);
        } else {
            if (a->start < addr) {
                o_append_piece(&tmp, a->start, addr, a->prot);
            }
            if (a->end > end) {
                o_append_piece(&tmp, end, a->end, a->prot);
            }
        }
    }
    o_free(o);
    *o = tmp;
    return VMI_OK;
}

static vmi_status_t o_protect(oracle_t *o, vmi_addr_t addr, size_t len,
                              unsigned prot)
{
    vmi_addr_t end;
    vmi_addr_t expect;
    oracle_t tmp;
    size_t i;

    if (!o_range_valid(o, addr, len, &end) || !o_prot_valid(prot)) {
        return VMI_EINVAL;
    }
    expect = addr;
    for (i = 0; i < o->n && expect < end; i++) {
        const oarea_t *a = &o->a[i];
        if (a->end <= expect) {
            continue;
        }
        if (a->start > expect) {
            return VMI_ENOMEM;
        }
        expect = a->end < end ? a->end : end;
    }
    if (expect < end) {
        return VMI_ENOMEM;
    }

    o_init(&tmp, o->min_addr, o->max_addr);
    for (i = 0; i < o->n; i++) {
        const oarea_t *a = &o->a[i];
        if (a->end <= addr || a->start >= end) {
            o_append_piece(&tmp, a->start, a->end, a->prot);
        } else {
            vmi_addr_t mid_start = a->start > addr ? a->start : addr;
            vmi_addr_t mid_end = a->end < end ? a->end : end;
            if (a->start < addr) {
                o_append_piece(&tmp, a->start, addr, a->prot);
            }
            o_append_piece(&tmp, mid_start, mid_end, prot);
            if (a->end > end) {
                o_append_piece(&tmp, end, a->end, a->prot);
            }
        }
    }
    o_free(o);
    *o = tmp;
    return VMI_OK;
}

static int o_selfcheck(const oracle_t *o)
{
    vmi_addr_t prev_end = o->min_addr;
    size_t i;
    if (o->min_addr >= o->max_addr || (o->min_addr % P) != 0 ||
        (o->max_addr % P) != 0) {
        return 1;
    }
    for (i = 0; i < o->n; i++) {
        const oarea_t *a = &o->a[i];
        if (a->start < prev_end || a->start >= a->end ||
            a->end > o->max_addr || (a->start % P) != 0 ||
            (a->end % P) != 0 || !o_prot_valid(a->prot)) {
            return 2;
        }
        if (i > 0 && o->a[i - 1].end == a->start &&
            o->a[i - 1].prot == a->prot) {
            return 3;
        }
        prev_end = a->end;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Harness helpers: drive candidate and oracle with identical input.   */
/* ------------------------------------------------------------------ */

static const vmi_addr_t SENTINEL = UINT64_C(0xdeadbeefcafef00d);

static vmi_status_t both_map(stats_t *st, vmi_t *c, oracle_t *o,
                             vmi_addr_t hint, size_t len, size_t align,
                             unsigned prot, vmi_addr_t *out, const char *tag)
{
    vmi_addr_t co = SENTINEL;
    vmi_addr_t oo = SENTINEL;
    vmi_status_t cs = vmi_map(c, hint, len, align, prot, &co);
    vmi_status_t os = o_map(o, hint, len, align, prot, &oo);

    CHK(st, cs == os,
        "%s: map status cand=%d oracle=%d hint=0x%" PRIx64
        " len=%zu align=%zu prot=%u",
        tag, (int)cs, (int)os, hint, len, align, prot);
    if (cs == VMI_OK) {
        CHK(st, co == oo, "%s: map out cand=0x%" PRIx64 " oracle=0x%" PRIx64,
            tag, co, oo);
        if (out != NULL) {
            *out = co;
        }
    } else {
        CHK(st, co == SENTINEL, "%s: failed map modified out (0x%" PRIx64 ")",
            tag, co);
    }
    return cs;
}

static vmi_status_t both_unmap(stats_t *st, vmi_t *c, oracle_t *o,
                               vmi_addr_t addr, size_t len, const char *tag)
{
    vmi_status_t cs = vmi_unmap(c, addr, len);
    vmi_status_t os = o_unmap(o, addr, len);
    CHK(st, cs == os,
        "%s: unmap status cand=%d oracle=%d addr=0x%" PRIx64 " len=%zu", tag,
        (int)cs, (int)os, addr, len);
    return cs;
}

static vmi_status_t both_protect(stats_t *st, vmi_t *c, oracle_t *o,
                                 vmi_addr_t addr, size_t len, unsigned prot,
                                 const char *tag)
{
    vmi_status_t cs = vmi_protect(c, addr, len, prot);
    vmi_status_t os = o_protect(o, addr, len, prot);
    CHK(st, cs == os,
        "%s: protect status cand=%d oracle=%d addr=0x%" PRIx64
        " len=%zu prot=%u",
        tag, (int)cs, (int)os, addr, len, prot);
    return cs;
}

static vmi_status_t both_find(stats_t *st, const vmi_t *c, const oracle_t *o,
                              vmi_addr_t addr, const char *tag)
{
    vmi_mapping_t m;
    size_t oi = 0;
    int hit;
    vmi_status_t cs = vmi_find(c, addr, &m);
    hit = o_find_idx(o, addr, &oi);
    if (hit) {
        CHK(st, cs == VMI_OK, "%s: find(0x%" PRIx64 ") cand=%d want hit", tag,
            addr, (int)cs);
        if (cs == VMI_OK) {
            CHK(st, m.start == o->a[oi].start && m.end == o->a[oi].end &&
                        m.prot == o->a[oi].prot,
                "%s: find(0x%" PRIx64 ") got [0x%" PRIx64 ",0x%" PRIx64
                ")%u want [0x%" PRIx64 ",0x%" PRIx64 ")%u",
                tag, addr, m.start, m.end, m.prot, o->a[oi].start,
                o->a[oi].end, o->a[oi].prot);
        }
    } else {
        CHK(st, cs == VMI_ENOENT, "%s: find(0x%" PRIx64 ") cand=%d want miss",
            tag, addr, (int)cs);
    }
    return cs;
}

static void compare_state(stats_t *st, const vmi_t *c, const oracle_t *o,
                          const char *tag)
{
    size_t i;
    CHK(st, vmi_validate(c) == 0, "%s: vmi_validate failed", tag);
    CHK(st, vmi_area_count(c) == o->n,
        "%s: area_count cand=%zu oracle=%zu", tag, vmi_area_count(c), o->n);
    for (i = 0; i < o->n; i++) {
        const oarea_t *a = &o->a[i];
        both_find(st, c, o, a->start, tag);
        both_find(st, c, o, a->start + (a->end - a->start) / 2, tag);
        both_find(st, c, o, a->end - 1, tag);
        if (i == 0 && a->start > o->min_addr) {
            both_find(st, c, o, o->min_addr, tag);
        }
        if (i + 1 < o->n && a->end < o->a[i + 1].start) {
            both_find(st, c, o, a->end, tag);
        }
        if (i + 1 == o->n && a->end < o->max_addr) {
            both_find(st, c, o, a->end, tag);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Boundary and API-contract cases.                                    */
/* ------------------------------------------------------------------ */

static void boundary_case(stats_t *st)
{
    const vmi_addr_t min = UINT64_C(0x10000000);
    const vmi_addr_t max = UINT64_C(0x10100000);
    vmi_addr_t out = 0;
    vmi_mapping_t m;
    vmi_t *c;
    oracle_t o;
    size_t i;

    CHK(st, vmi_create(min, min) == NULL, "equal bounds accepted");
    CHK(st, vmi_create(min + 1, max) == NULL, "unaligned min accepted");
    CHK(st, vmi_create(min, max + 1) == NULL, "unaligned max accepted");
    CHK(st, vmi_create(max, min) == NULL, "reversed bounds accepted");
    vmi_destroy(NULL);
    CHK(st, vmi_area_count(NULL) == 0, "area_count(NULL)");
    CHK(st, vmi_validate(NULL) != 0, "validate(NULL) accepted");

    c = vmi_create(min, max);
    CHK(st, c != NULL, "create failed");
    if (c == NULL) {
        return;
    }
    o_init(&o, min, max);
    CHK(st, vmi_validate(c) == 0, "fresh validate");
    CHK(st, vmi_area_count(c) == 0, "fresh count");
    CHK(st, vmi_find(c, min, &m) == VMI_ENOENT, "find in empty");
    CHK(st, vmi_find(c, min, NULL) == VMI_EINVAL, "find with NULL out");
    out = SENTINEL;
    CHK(st, vmi_map(c, min, 0, 0, VMI_PROT_READ, &out) == VMI_EINVAL,
        "zero len map");
    CHK(st, out == SENTINEL, "failed map touched out");
    CHK(st, vmi_map(c, min, P, 3, VMI_PROT_READ, &out) == VMI_EINVAL,
        "alignment 3 accepted");
    CHK(st, vmi_map(c, min, P, 1, VMI_PROT_READ, &out) == VMI_EINVAL,
        "alignment 1 accepted");
    CHK(st, vmi_map(c, min, P, P, 8, &out) == VMI_EINVAL,
        "invalid prot accepted");
    CHK(st, vmi_map(c, min, P, P, VMI_PROT_READ, NULL) == VMI_EINVAL,
        "NULL out accepted");
    CHK(st, vmi_map(c, min, (size_t)(max - min + P), P, VMI_PROT_READ, &out) ==
            VMI_ENOSPC,
        "oversized map not ENOSPC");
    CHK(st, vmi_unmap(c, min + 1, P) == VMI_EINVAL, "unaligned unmap");
    CHK(st, vmi_unmap(c, max, P) == VMI_EINVAL, "unmap at max");
    CHK(st, vmi_unmap(c, max - P, (size_t)(2 * P)) == VMI_EINVAL,
        "out-of-bounds unmap");
    CHK(st, vmi_protect(c, min, P, 8) == VMI_EINVAL, "bad protect bits");
    CHK(st, vmi_protect(c, min, P, VMI_PROT_READ) == VMI_ENOMEM,
        "protect empty range");
    compare_state(st, c, &o, "boundary-empty");

    /* Coalescing, splitting, wrap and protect atomicity. */
    CHK(st, both_map(st, c, &o, min, (size_t)(2 * P), 0, VMI_PROT_READ, &out,
                     "b-map1") == VMI_OK &&
                out == min,
        "map at min");
    CHK(st, both_map(st, c, &o, min + 2 * P, (size_t)P, (size_t)P,
                     VMI_PROT_READ, &out, "b-map2") == VMI_OK &&
                out == min + 2 * P,
        "adjacent map");
    CHK(st, vmi_area_count(c) == 1, "adjacent same prot did not merge");
    CHK(st, both_map(st, c, &o, min + 3 * P, (size_t)P, (size_t)P,
                     VMI_PROT_WRITE, &out, "b-map3") == VMI_OK,
        "third map");
    CHK(st, both_map(st, c, &o, min + 4 * P, (size_t)P, (size_t)P,
                     VMI_PROT_READ, &out, "b-map4") == VMI_OK,
        "fourth map");
    CHK(st, vmi_area_count(c) == 3, "expected three areas");
    compare_state(st, c, &o, "boundary-basic");

    CHK(st, both_protect(st, c, &o, min + 2 * P, (size_t)(2 * P),
                         VMI_PROT_WRITE, "b-prot1") == VMI_OK,
        "protect split/merge");
    CHK(st, vmi_area_count(c) == 3, "protect count after merge");
    compare_state(st, c, &o, "boundary-protect1");

    CHK(st, both_protect(st, c, &o, min + 2 * P, (size_t)(2 * P),
                         VMI_PROT_READ, "b-prot2") == VMI_OK,
        "protect back");
    CHK(st, vmi_area_count(c) == 1, "protect back should merge all");
    compare_state(st, c, &o, "boundary-protect2");

    CHK(st, both_unmap(st, c, &o, min + 2 * P, (size_t)P, "b-unmap1") ==
            VMI_OK,
        "unmap middle");
    CHK(st, both_unmap(st, c, &o, min + 2 * P, (size_t)P, "b-unmap-hole") ==
            VMI_OK,
        "hole unmap");
    CHK(st, vmi_area_count(c) == 2, "unmap split count");
    compare_state(st, c, &o, "boundary-unmap");
    CHK(st, both_protect(st, c, &o, min + 2 * P, (size_t)(2 * P),
                         VMI_PROT_WRITE,
                         "b-prot-hole") == VMI_ENOMEM,
        "protect across hole must ENOMEM");
    compare_state(st, c, &o, "boundary-protect-atomic");
    CHK(st, vmi_area_count(c) == 2, "failed protect changed count");

    /* Unmap across mixed areas, then exact-fill the only gap. */
    CHK(st, both_unmap(st, c, &o, min + P, (size_t)(3 * P), "b-unmap2") ==
            VMI_OK,
        "unmap across");
    CHK(st, both_map(st, c, &o, 0, (size_t)(3 * P), (size_t)P,
                     VMI_PROT_EXEC, &out, "b-fill1") == VMI_OK,
        "fill lowest gap");
    CHK(st, both_find(st, c, &o, out, "b-fill1-find") == VMI_OK,
        "filled gap find");
    compare_state(st, c, &o, "boundary-fill");

    CHK(st, both_unmap(st, c, &o, min, (size_t)(max - min), "b-clear") ==
            VMI_OK,
        "clear all");
    CHK(st, vmi_area_count(c) == 0, "not empty after clear");
    compare_state(st, c, &o, "boundary-clear");
    o_free(&o);
    vmi_destroy(c);

    /* Wraparound and high alignment in a separate 512 KiB index. */
    {
        vmi_addr_t top = min + UINT64_C(0x80000);
        vmi_t *w = vmi_create(min, top);
        oracle_t wo;
        CHK(st, w != NULL, "create wrap index");
        if (w != NULL) {
            o_init(&wo, min, top);
            CHK(st, both_map(st, w, &wo, 0, (size_t)P, 0, VMI_PROT_READ,
                             &out, "wrap-low") == VMI_OK &&
                        out == min,
                "hint 0 at min");
            CHK(st, both_map(st, w, &wo, top - P, (size_t)P, (size_t)P,
                             VMI_PROT_READ, &out, "wrap-top") == VMI_OK &&
                        out == top - P,
                "map at top");
            CHK(st, both_map(st, w, &wo, top - P, (size_t)(2 * P),
                             (size_t)P, VMI_PROT_READ, &out, "wrap-request") ==
                            VMI_OK &&
                        out == min + P,
                "wrap to first gap");
            CHK(st, vmi_area_count(w) == 2, "wrap count");
            CHK(st, both_map(st, w, &wo, min + 0x123, (size_t)P,
                             (size_t)(64 * 1024), VMI_PROT_WRITE, &out,
                             "align-64k") == VMI_OK,
                "64k aligned map");
            CHK(st, (out & (UINT64_C(64 * 1024) - 1)) == 0,
                "64k map result not aligned");
            CHK(st, both_map(st, w, &wo, min, (size_t)P,
                             (size_t)(2 * 1024 * 1024), VMI_PROT_READ, &out,
                             "align-2m") == VMI_ENOSPC,
                "2MiB alignment in 512KiB");
            CHK(st, both_map(st, w, &wo, 0, (size_t)(top - min),
                             (size_t)P, VMI_PROT_READ, &out, "fill-all") ==
                    VMI_ENOSPC,
                "full-range map with existing areas must ENOSPC");
            CHK(st, both_unmap(st, w, &wo, min + P,
                               (size_t)(top - min - 2 * P), "wrap-unmap") ==
                    VMI_OK,
                "unmap middle");
            CHK(st, vmi_area_count(w) == 2, "wrap unmap count");
            CHK(st, both_unmap(st, w, &wo, min + P,
                               (size_t)(top - min - 2 * P), "wrap-unmap2") ==
                    VMI_OK,
                "repeat unmap");
            CHK(st, vmi_area_count(w) == 2, "repeat unmap count");
            compare_state(st, w, &wo, "boundary-wrap");
            o_free(&wo);
            vmi_destroy(w);
        }
    }

    /* Addresses near the top of the 64-bit space, and a zero-based space. */
    {
        vmi_addr_t hmin = UINT64_C(0xffff000000000000);
        vmi_addr_t hmax = hmin + UINT64_C(0x100000);
        vmi_t *hc = vmi_create(hmin, hmax);
        oracle_t ho;
        CHK(st, hc != NULL, "high create");
        if (hc != NULL) {
            o_init(&ho, hmin, hmax);
            CHK(st, both_map(st, hc, &ho, UINT64_MAX - 1, (size_t)P,
                             (size_t)P, VMI_PROT_READ, &out, "high-wrap") ==
                            VMI_OK &&
                        out == hmin,
                "high hint should wrap");
            CHK(st, both_map(st, hc, &ho, hmax - P, (size_t)P, (size_t)P,
                             VMI_PROT_WRITE, &out, "high-top") == VMI_OK,
                "high top map");
            CHK(st, both_map(st, hc, &ho, hmin, (size_t)P,
                             (size_t)(UINT64_C(1) << 63), VMI_PROT_READ, &out,
                             "high-align") == VMI_ENOSPC,
                "2^63 alignment must not fit");
            compare_state(st, hc, &ho, "boundary-high");
            CHK(st, vmi_unmap(hc, hmin, (size_t)(hmax - hmin)) == VMI_OK,
                "high unmap all");
            o_free(&ho);
            vmi_destroy(hc);
        }
    }
    {
        vmi_t *zc = vmi_create(0, 4 * P);
        oracle_t zo;
        CHK(st, zc != NULL, "zero create");
        if (zc != NULL) {
            o_init(&zo, 0, 4 * P);
            CHK(st, both_map(st, zc, &zo, 0, (size_t)P, 0, 0, &out, "zero-map") ==
                            VMI_OK &&
                        out == 0,
                "zero-based map at 0");
            CHK(st, both_map(st, zc, &zo, 0, (size_t)P, (size_t)P,
                             VMI_PROT_NONE, &out, "zero-map2") == VMI_OK &&
                        out == P,
                "second zero-based map");
            CHK(st, vmi_find(zc, 0, &m) == VMI_OK && m.start == 0 &&
                        m.prot == 0,
                "zero address find");
            compare_state(st, zc, &zo, "boundary-zero");
            o_free(&zo);
            vmi_destroy(zc);
        }
    }
    (void)i;
}

/* ------------------------------------------------------------------ */
/* Randomized differential test.                                       */
/* ------------------------------------------------------------------ */

static uint64_t rng_next(uint64_t *state)
{
    uint64_t z = (*state += UINT64_C(0x9e3779b97f4a7c15));
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

static uint64_t rnd_below(uint64_t *state, uint64_t n)
{
    return rng_next(state) % n;
}

static void random_case(stats_t *st, uint64_t seed, uint64_t ops,
                        uint64_t pages)
{
    const vmi_addr_t min = UINT64_C(0x10000000);
    vmi_addr_t max = min + pages * P;
    vmi_t *c;
    oracle_t o;
    uint64_t rng = seed;
    uint64_t step;
    static const uint64_t len_choices[] = {1, 1, 1, 1, 2, 2, 3, 4, 8, 16, 64};
    static const size_t align_choices[] = {
        0,          (size_t)P,       (size_t)(2 * P),   (size_t)(4 * P),
        (size_t)(16 * P), (size_t)(64 * P), (size_t)(256 * P),
        (size_t)(1024 * 1024), (size_t)(2 * 1024 * 1024)};
    static const unsigned prot_choices[] = {0, 1, 2, 3, 4, 5, 6, 7};

    c = vmi_create(min, max);
    CHK(st, c != NULL, "random create seed=%" PRIu64, seed);
    if (c == NULL) {
        return;
    }
    o_init(&o, min, max);

    for (step = 0; step < ops; step++) {
        uint64_t before = st->fails;
        uint64_t kind = rnd_below(&rng, 100);
        int invalid_call = 0;

        if (kind < 34) {
            uint64_t len_pages = len_choices[rnd_below(&rng, 11)];
            size_t align = align_choices[rnd_below(&rng, 9)];
            unsigned prot = prot_choices[rnd_below(&rng, 8)];
            uint64_t r = rng_next(&rng);
            vmi_addr_t hint;
            size_t len;
            int mode = (int)(r % 100);

            if (mode < 4) {
                prot |= 8;
                invalid_call = 1;
            } else if (mode < 6) {
                len_pages = pages + 1; /* in-bounds but too large */
            } else if (mode < 7) {
                len_pages = 0;
                invalid_call = 1;
            }
            len = (size_t)(len_pages * P);

            if (mode < 60) {
                hint = min + rnd_below(&rng, pages) * P;
            } else if (mode < 75) {
                hint = 0;
            } else if (mode < 85) {
                hint = max - rnd_below(&rng, 4) * P;
            } else if (mode < 94) {
                hint = min + rnd_below(&rng, pages) * P +
                       rnd_below(&rng, P);
            } else if (mode < 97) {
                hint = max + rnd_below(&rng, 1000) * P;
            } else {
                hint = UINT64_MAX - rnd_below(&rng, 3) * P;
            }
            (void)both_map(st, c, &o, hint, len, align, prot, NULL,
                           "random-map");
        } else if (kind < 54) {
            uint64_t addr_pages = rnd_below(&rng, pages);
            uint64_t remaining = pages - addr_pages;
            uint64_t len_pages = 1 + rnd_below(&rng, remaining < 64
                                                         ? remaining
                                                         : 64);
            vmi_addr_t addr = min + addr_pages * P;
            size_t len = (size_t)(len_pages * P);
            uint64_t r = rng_next(&rng);
            if (r % 100 < 12) {
                invalid_call = 1;
                switch (r % 5) {
                case 0:
                    addr |= 1;
                    break;
                case 1:
                    len = 0;
                    break;
                case 2:
                    len = (size_t)(len + 1);
                    break;
                case 3:
                    len = (size_t)(remaining * P + P);
                    break;
                default:
                    addr = min - P;
                    break;
                }
            }
            (void)both_unmap(st, c, &o, addr, len, "random-unmap");
        } else if (kind < 68) {
            uint64_t addr_pages = rnd_below(&rng, pages);
            uint64_t remaining = pages - addr_pages;
            uint64_t len_pages = 1 + rnd_below(&rng, remaining < 64
                                                         ? remaining
                                                         : 64);
            vmi_addr_t addr = min + addr_pages * P;
            size_t len = (size_t)(len_pages * P);
            unsigned prot = prot_choices[rnd_below(&rng, 8)];
            uint64_t r = rng_next(&rng);
            if (r % 100 < 12) {
                invalid_call = 1;
                switch (r % 5) {
                case 0:
                    prot |= 8;
                    break;
                case 1:
                    addr |= 1;
                    break;
                case 2:
                    len = 0;
                    break;
                case 3:
                    len = (size_t)(len + 1);
                    break;
                default:
                    len = (size_t)(remaining * P + P);
                    break;
                }
            }
            (void)both_protect(st, c, &o, addr, len, prot, "random-protect");
        } else {
            vmi_addr_t addr;
            uint64_t r = rng_next(&rng);
            if (o.n > 0 && (r % 100) < 70) {
                size_t idx = (size_t)rnd_below(&rng, o.n);
                vmi_addr_t s = o.a[idx].start;
                vmi_addr_t e = o.a[idx].end;
                addr = s + rnd_below(&rng, e - s);
            } else if (o.n > 0 && (r % 100) < 82) {
                size_t idx = (size_t)rnd_below(&rng, o.n);
                addr = o.a[idx].end;
            } else {
                addr = min + rnd_below(&rng, max - min);
            }
            (void)both_find(st, c, &o, addr, "random-find");
        }

        CHK(st, o_selfcheck(&o) == 0, "oracle selfcheck step=%" PRIu64, step);
        CHK(st, vmi_validate(c) == 0,
            "validate failed step=%" PRIu64 " kind=%" PRIu64, step, kind);
        CHK(st, vmi_area_count(c) == o.n,
            "area_count step=%" PRIu64 " cand=%zu oracle=%zu", step,
            vmi_area_count(c), o.n);
        if (st->fails != before) {
            fprintf(stderr,
                    "stopping random seed=%" PRIu64 " at step=%" PRIu64
                    " kind=%" PRIu64 " invalid=%d\n",
                    seed, step, kind, invalid_call);
            break;
        }
        if ((step & 127) == 0 || invalid_call) {
            compare_state(st, c, &o, "random-periodic");
            if (st->fails != before) {
                break;
            }
        }
    }
    if (st->fails == 0) {
        compare_state(st, c, &o, "random-final");
    }
    o_free(&o);
    vmi_destroy(c);
}

/* ------------------------------------------------------------------ */
/* Dense coalescing/splitting pattern at thousands of VMAs.            */
/* ------------------------------------------------------------------ */

static void pattern_case(stats_t *st, uint64_t n)
{
    const vmi_addr_t min = UINT64_C(0x10000000);
    vmi_addr_t max = min + (3 * n + 16) * P;
    vmi_t *c;
    oracle_t o;
    uint64_t i;
    vmi_addr_t out;

    c = vmi_create(min, max);
    CHK(st, c != NULL, "pattern create");
    if (c == NULL) {
        return;
    }
    o_init(&o, min, max);

    for (i = 0; i < n; i++) {
        unsigned prot = (i & 1) ? VMI_PROT_WRITE : VMI_PROT_READ;
        CHK(st, both_map(st, c, &o, min + i * 3 * P, (size_t)P, (size_t)P,
                         prot, &out, "pattern-map1") == VMI_OK &&
                    out == min + i * 3 * P,
            "pattern initial map %" PRIu64, i);
        if (st->fails != 0) {
            break;
        }
    }
    CHK(st, vmi_area_count(c) == (size_t)n, "pattern count after initial");
    compare_state(st, c, &o, "pattern-initial");

    for (i = 0; i < n; i++) {
        unsigned prot = (i % 3 == 0) ? VMI_PROT_READ
                                     : ((i % 3 == 1) ? VMI_PROT_WRITE
                                                     : VMI_PROT_EXEC);
        CHK(st, both_map(st, c, &o, min + (i * 3 + 1) * P, (size_t)P,
                         (size_t)P, prot, &out, "pattern-map2") == VMI_OK &&
                    out == min + (i * 3 + 1) * P,
            "pattern gap map A %" PRIu64, i);
        if (st->fails != 0) {
            break;
        }
    }
    for (i = 0; i < n; i++) {
        unsigned prot = (i % 2) ? VMI_PROT_READ : VMI_PROT_EXEC;
        CHK(st, both_map(st, c, &o, min + (i * 3 + 2) * P, (size_t)P,
                         (size_t)P, prot, &out, "pattern-map3") == VMI_OK &&
                    out == min + (i * 3 + 2) * P,
            "pattern gap map B %" PRIu64, i);
        if (st->fails != 0) {
            break;
        }
    }
    compare_state(st, c, &o, "pattern-filled");

    CHK(st, both_protect(st, c, &o, min, (size_t)(3 * n * P), VMI_PROT_EXEC,
                         "pattern-protect-all") == VMI_OK,
        "protect whole dense range");
    CHK(st, vmi_area_count(c) == 1, "whole-range protect should coalesce");
    compare_state(st, c, &o, "pattern-protect");

    for (i = 0; i < n; i++) {
        CHK(st, both_unmap(st, c, &o, min + i * 3 * P, (size_t)P,
                           "pattern-unmap") == VMI_OK,
            "pattern unmap %" PRIu64, i);
        if (st->fails != 0) {
            break;
        }
    }
    compare_state(st, c, &o, "pattern-unmapped");
    CHK(st, both_protect(st, c, &o, min, (size_t)(3 * n * P), VMI_PROT_READ,
                         "pattern-protect-hole") == VMI_ENOMEM,
        "protect over pattern holes must ENOMEM");
    compare_state(st, c, &o, "pattern-protect-atomic");

    CHK(st, both_unmap(st, c, &o, min, (size_t)(max - min), "pattern-clear") ==
            VMI_OK,
        "pattern clear");
    CHK(st, vmi_area_count(c) == 0, "pattern not empty");
    compare_state(st, c, &o, "pattern-clear");
    o_free(&o);
    vmi_destroy(c);
}

/* ------------------------------------------------------------------ */
/* Four threads using four independent indices concurrently.           */
/* ------------------------------------------------------------------ */

typedef struct worker {
    stats_t st;
    uint64_t seed;
    uint64_t ops;
    uint64_t pages;
} worker_t;

static void *worker_main(void *arg)
{
    worker_t *w = (worker_t *)arg;
    random_case(&w->st, w->seed, w->ops, w->pages);
    return NULL;
}

static stats_t concurrency_case(uint64_t seed)
{
    pthread_t threads[4];
    worker_t workers[4];
    stats_t total;
    int i;
    size_t j;

    memset(&total, 0, sizeof(total));
    for (i = 0; i < 4; i++) {
        memset(&workers[i], 0, sizeof(workers[i]));
        workers[i].seed = seed + (uint64_t)i * UINT64_C(0x9e3779b9);
        workers[i].ops = 4000;
        workers[i].pages = 1024;
        if (pthread_create(&threads[i], NULL, worker_main, &workers[i]) != 0) {
            fprintf(stderr, "pthread_create failed\n");
            abort();
        }
    }
    for (i = 0; i < 4; i++) {
        pthread_join(threads[i], NULL);
        total.checks += workers[i].st.checks;
        total.fails += workers[i].st.fails;
    }
    for (j = 0; j < 4; j++) {
        (void)j;
    }
    return total;
}

/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    stats_t st;
    uint64_t seed = UINT64_C(0x22662b6c0de);
    const char *mode = "all";
    int i;
    int rc = 0;

    memset(&st, 0, sizeof(st));
    if (argc >= 2) {
        mode = argv[1];
    }
    for (i = 2; i < argc; i++) {
        if (i == 2) {
            seed = strtoull(argv[i], NULL, 0);
        }
    }

    if (strcmp(mode, "boundary") == 0 || strcmp(mode, "all") == 0) {
        stats_t s2 = {0, 0};
        boundary_case(&s2);
        st.checks += s2.checks;
        st.fails += s2.fails;
        fprintf(stderr, "boundary: checks=%" PRIu64 " fails=%" PRIu64 "\n",
                s2.checks, s2.fails);
    }
    if (strcmp(mode, "random") == 0 || strcmp(mode, "all") == 0) {
        stats_t s2 = {0, 0};
        random_case(&s2, seed, 30000, 4096);
        st.checks += s2.checks;
        st.fails += s2.fails;
        fprintf(stderr,
                "random: seed=%" PRIu64 " checks=%" PRIu64 " fails=%" PRIu64
                "\n",
                seed, s2.checks, s2.fails);
    }
    if (strcmp(mode, "pattern") == 0 || strcmp(mode, "all") == 0) {
        stats_t s2 = {0, 0};
        pattern_case(&s2, 2048);
        st.checks += s2.checks;
        st.fails += s2.fails;
        fprintf(stderr, "pattern: checks=%" PRIu64 " fails=%" PRIu64 "\n",
                s2.checks, s2.fails);
    }
    if (strcmp(mode, "concurrency") == 0 || strcmp(mode, "all") == 0) {
        stats_t s2 = concurrency_case(seed ^ UINT64_C(0xc0ffee));
        st.checks += s2.checks;
        st.fails += s2.fails;
        fprintf(stderr, "concurrency: checks=%" PRIu64 " fails=%" PRIu64 "\n",
                s2.checks, s2.fails);
    }

    printf("CORRECTNESS_RESULT mode=%s seed=%" PRIu64 " checks=%" PRIu64
           " fails=%" PRIu64 " result=%s\n",
           mode, seed, st.checks, st.fails, st.fails == 0 ? "PASS" : "FAIL");
    if (st.fails != 0) {
        rc = 1;
    }
    return rc;
}
