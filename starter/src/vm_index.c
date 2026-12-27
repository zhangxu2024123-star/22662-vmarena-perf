/*
 * Starter implementation for VMArena.
 *
 * Correctness is intentionally complete; the representation is deliberately
 * simple: a sorted doubly linked list of virtual memory areas.  Every lookup,
 * extent reservation, unmap and protection change walks the list.  That is
 * the real performance defect the task asks you to remove.
 *
 * SPDX-License-Identifier: MIT
 */
#include "vm_index.h"

#include <stdint.h>
#include <stdlib.h>

typedef struct vma {
    vmi_addr_t start;
    vmi_addr_t end;
    unsigned prot;
    struct vma *prev;
    struct vma *next;
} vma_t;

struct vmi_index {
    vmi_addr_t min_addr;
    vmi_addr_t max_addr;
    vma_t *head;
    vma_t *tail;
    size_t count;
};

typedef struct vma_slice {
    vmi_addr_t start;
    vmi_addr_t end;
    unsigned prot;
} vma_slice_t;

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
    vma_t *cur;

    if (vmi == NULL) {
        return;
    }
    cur = vmi->head;
    while (cur != NULL) {
        vma_t *next = cur->next;
        free(cur);
        cur = next;
    }
    free(vmi);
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

/*
 * Insert an already-free interval [start,end).  The caller guarantees that it
 * overlaps no existing area.  Coalesce with left/right neighbours of equal
 * protection.
 */
static vmi_status_t insert_piece(vmi_t *vmi, vmi_addr_t start, vmi_addr_t end,
                                 unsigned prot)
{
    vma_t *prev = NULL;
    vma_t *cur = vmi->head;
    int merge_left;
    int merge_right;
    vma_t *node;

    while (cur != NULL && cur->start < start) {
        prev = cur;
        cur = cur->next;
    }

    merge_left = prev != NULL && prev->end == start && prev->prot == prot;
    merge_right = cur != NULL && cur->start == end && cur->prot == prot;

    if (merge_left && merge_right) {
        prev->end = cur->end;
        prev->next = cur->next;
        if (cur->next != NULL) {
            cur->next->prev = prev;
        } else {
            vmi->tail = prev;
        }
        free(cur);
        vmi->count--;
        return VMI_OK;
    }
    if (merge_left) {
        prev->end = end;
        return VMI_OK;
    }
    if (merge_right) {
        cur->start = start;
        return VMI_OK;
    }

    node = (vma_t *)malloc(sizeof(*node));
    if (node == NULL) {
        return VMI_ENOMEM;
    }
    node->start = start;
    node->end = end;
    node->prot = prot;
    node->prev = prev;
    node->next = cur;
    if (prev != NULL) {
        prev->next = node;
    } else {
        vmi->head = node;
    }
    if (cur != NULL) {
        cur->prev = node;
    } else {
        vmi->tail = node;
    }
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
    vma_t *area;
    vmi_addr_t gap_start;

    area = vmi->head;
    while (area != NULL && area->end <= cursor) {
        area = area->next;
    }
    gap_start = cursor;
    while (area != NULL) {
        if (gap_start < area->start) {
            if (gap_candidate(gap_start, area->start, cursor, len, align,
                              has_limit, limit, out)) {
                return 1;
            }
        }
        if (area->end > gap_start) {
            gap_start = area->end;
        }
        area = area->next;
    }
    if (gap_start < vmi->max_addr) {
        if (gap_candidate(gap_start, vmi->max_addr, cursor, len, align,
                          has_limit, limit, out)) {
            return 1;
        }
    }
    return 0;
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
 * Remove every area overlapping [addr,end), copying the old descriptors to a
 * freshly allocated array.  The caller has already validated the range.
 */
static vmi_status_t detach_overlaps(vmi_t *vmi, vmi_addr_t addr,
                                    vmi_addr_t end, vma_slice_t **slices_out,
                                    size_t *n_out)
{
    vma_t *area;
    vma_slice_t *slices;
    size_t n = 0;
    size_t i = 0;

    for (area = vmi->head; area != NULL; area = area->next) {
        if (area->end > addr && area->start < end) {
            n++;
        }
    }
    *slices_out = NULL;
    *n_out = 0;
    if (n == 0) {
        return VMI_OK;
    }

    slices = (vma_slice_t *)malloc(n * sizeof(*slices));
    if (slices == NULL) {
        return VMI_ENOMEM;
    }

    area = vmi->head;
    while (area != NULL) {
        vma_t *next = area->next;
        if (area->end > addr && area->start < end) {
            slices[i].start = area->start;
            slices[i].end = area->end;
            slices[i].prot = area->prot;
            i++;

            if (area->prev != NULL) {
                area->prev->next = area->next;
            } else {
                vmi->head = area->next;
            }
            if (area->next != NULL) {
                area->next->prev = area->prev;
            } else {
                vmi->tail = area->prev;
            }
            vmi->count--;
            free(area);
        }
        area = next;
    }

    *slices_out = slices;
    *n_out = i;
    return VMI_OK;
}

vmi_status_t vmi_unmap(vmi_t *vmi, vmi_addr_t addr, size_t len)
{
    vmi_addr_t end;
    vma_slice_t *slices = NULL;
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
    vma_t *area;

    for (area = vmi->head; area != NULL && expect < end; area = area->next) {
        if (area->end <= expect) {
            continue;
        }
        if (area->start > expect) {
            return 0;
        }
        expect = area->end < end ? area->end : end;
    }
    return expect >= end;
}

vmi_status_t vmi_protect(vmi_t *vmi, vmi_addr_t addr, size_t len,
                         unsigned prot)
{
    vmi_addr_t end;
    vma_slice_t *slices = NULL;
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
    vma_t *area;

    if (vmi == NULL || out == NULL) {
        return VMI_EINVAL;
    }
    for (area = vmi->head; area != NULL; area = area->next) {
        if (addr < area->start) {
            break;
        }
        if (addr < area->end) {
            out->start = area->start;
            out->end = area->end;
            out->prot = area->prot;
            return VMI_OK;
        }
    }
    return VMI_ENOENT;
}

int vmi_validate(const vmi_t *vmi)
{
    vma_t *area;
    vma_t *prev = NULL;
    vmi_addr_t prev_end;
    size_t n = 0;

    if (vmi == NULL) {
        return 1;
    }
    if (vmi->min_addr >= vmi->max_addr ||
        (vmi->min_addr % VMI_PAGE_SIZE) != 0 ||
        (vmi->max_addr % VMI_PAGE_SIZE) != 0) {
        return 2;
    }
    if (vmi->head == NULL && vmi->tail != NULL) {
        return 3;
    }
    prev_end = vmi->min_addr;
    for (area = vmi->head; area != NULL; area = area->next) {
        if (area->prev != prev) {
            return 4;
        }
        if ((area->start % VMI_PAGE_SIZE) != 0 ||
            (area->end % VMI_PAGE_SIZE) != 0) {
            return 5;
        }
        if (area->start < vmi->min_addr || area->end > vmi->max_addr ||
            area->start >= area->end) {
            return 6;
        }
        if (area->start < prev_end) {
            return 7;
        }
        if (!prot_is_valid(area->prot)) {
            return 8;
        }
        if (prev != NULL && prev->prot == area->prot &&
            prev->end == area->start) {
            return 9;
        }
        prev = area;
        prev_end = area->end;
        n++;
    }
    if (vmi->tail != prev) {
        return 10;
    }
    if (n != vmi->count) {
        return 11;
    }
    return 0;
}

size_t vmi_area_count(const vmi_t *vmi)
{
    return vmi == NULL ? 0 : vmi->count;
}
