/*
 * VMArena reference optimization.
 *
 * Two augmented treaps index the address space:
 *   - an address-ordered treap of VMAs (predecessor lookup, successor scans,
 *     split/merge for map/unmap/protect); and
 *   - an address-ordered treap of maximal free gaps, augmented with the
 *     maximum gap length and maximum end address in each subtree, which lets
 *     first-fit/aligned gap search skip whole subtrees.
 *
 * All mutable state (including the treap priority PRNG) lives in vmi_t, so
 * independent indices can be used from different threads.
 *
 * SPDX-License-Identifier: MIT
 */
#include "vm_index.h"

#include <stdint.h>
#include <stdlib.h>

typedef struct vma_node {
    vmi_addr_t start;
    vmi_addr_t end;
    unsigned prot;
    uint32_t prio;
    struct vma_node *left;
    struct vma_node *right;
} vma_node_t;

typedef struct gap_node {
    vmi_addr_t start;
    vmi_addr_t end;
    uint32_t prio;
    vmi_addr_t max_len;
    vmi_addr_t max_end;
    struct gap_node *left;
    struct gap_node *right;
} gap_node_t;

struct vmi_index {
    vmi_addr_t min_addr;
    vmi_addr_t max_addr;
    uint64_t rng_state;
    vma_node_t *vroot;
    gap_node_t *groot;
    size_t vcount;
};

typedef struct slice {
    vmi_addr_t start;
    vmi_addr_t end;
    unsigned prot;
} slice_t;

typedef struct slice_vec {
    slice_t *items;
    size_t n;
    size_t cap;
} slice_vec_t;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static int is_power_of_two(size_t x)
{
    return x != 0 && (x & (x - 1)) == 0;
}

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

static uint64_t rng_next(vmi_t *vmi)
{
    uint64_t z = (vmi->rng_state += UINT64_C(0x9e3779b97f4a7c15));
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

static uint32_t next_priority(vmi_t *vmi)
{
    return (uint32_t)(rng_next(vmi) >> 32);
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
/* VMA treap (keyed by start, no augmentation besides the BST order)   */
/* ------------------------------------------------------------------ */

static vma_node_t *v_rotate_left(vma_node_t *x)
{
    vma_node_t *y = x->right;
    x->right = y->left;
    y->left = x;
    return y;
}

static vma_node_t *v_rotate_right(vma_node_t *y)
{
    vma_node_t *x = y->left;
    y->left = x->right;
    x->right = y;
    return x;
}

static vma_node_t *v_insert(vma_node_t *root, vma_node_t *node)
{
    if (root == NULL) {
        node->left = NULL;
        node->right = NULL;
        return node;
    }
    if (node->start < root->start) {
        root->left = v_insert(root->left, node);
        if (root->left->prio > root->prio) {
            root = v_rotate_right(root);
        }
    } else {
        root->right = v_insert(root->right, node);
        if (root->right->prio > root->prio) {
            root = v_rotate_left(root);
        }
    }
    return root;
}

static vma_node_t *v_erase(vma_node_t *root, vmi_addr_t key,
                           vma_node_t **removed)
{
    if (root == NULL) {
        return NULL;
    }
    if (key == root->start) {
        if (root->left == NULL || root->right == NULL) {
            vma_node_t *child = root->left != NULL ? root->left : root->right;
            if (removed != NULL) {
                *removed = root;
            }
            return child;
        }
        if (root->left->prio > root->right->prio) {
            root = v_rotate_right(root);
            root->right = v_erase(root->right, key, removed);
        } else {
            root = v_rotate_left(root);
            root->left = v_erase(root->left, key, removed);
        }
        return root;
    }
    if (key < root->start) {
        root->left = v_erase(root->left, key, removed);
    } else {
        root->right = v_erase(root->right, key, removed);
    }
    return root;
}

static vma_node_t *v_prev_le(vma_node_t *root, vmi_addr_t key)
{
    vma_node_t *result = NULL;
    while (root != NULL) {
        if (root->start <= key) {
            result = root;
            root = root->right;
        } else {
            root = root->left;
        }
    }
    return result;
}

static vma_node_t *v_prev_lt(vma_node_t *root, vmi_addr_t key)
{
    vma_node_t *result = NULL;
    while (root != NULL) {
        if (root->start < key) {
            result = root;
            root = root->right;
        } else {
            root = root->left;
        }
    }
    return result;
}

static vma_node_t *v_ge(vma_node_t *root, vmi_addr_t key)
{
    vma_node_t *result = NULL;
    while (root != NULL) {
        if (root->start >= key) {
            result = root;
            root = root->left;
        } else {
            root = root->right;
        }
    }
    return result;
}

/*
 * Add [start,end) where no existing VMA overlaps it.  Merge equal-protection
 * neighbours.  The VMA treap itself has no subtree metadata to update, so
 * extending an existing key is free once order is preserved (the left
 * neighbour is strictly before start; the right one is the lower bound).
 */
static vmi_status_t vma_add_piece(vmi_t *vmi, vmi_addr_t start,
                                  vmi_addr_t end, unsigned prot)
{
    vma_node_t *left = v_prev_lt(vmi->vroot, start);
    vma_node_t *right = v_ge(vmi->vroot, start);
    vma_node_t *node;

    if (left != NULL && left->end == start && left->prot == prot) {
        if (right != NULL && right->start == end && right->prot == prot) {
            vma_node_t *dead = NULL;
            vmi->vroot = v_erase(vmi->vroot, right->start, &dead);
            if (dead != NULL) {
                left->end = dead->end;
                free(dead);
                vmi->vcount--;
            }
        } else {
            left->end = end;
        }
        return VMI_OK;
    }
    if (right != NULL && right->start == end && right->prot == prot) {
        /* Extending right downwards preserves BST order: there is no VMA
         * with a start in [start,end). */
        right->start = start;
        return VMI_OK;
    }

    node = (vma_node_t *)malloc(sizeof(*node));
    if (node == NULL) {
        return VMI_ENOMEM;
    }
    node->start = start;
    node->end = end;
    node->prot = prot;
    node->prio = next_priority(vmi);
    node->left = NULL;
    node->right = NULL;
    vmi->vroot = v_insert(vmi->vroot, node);
    vmi->vcount++;
    return VMI_OK;
}

static int slice_push(slice_vec_t *vec, vmi_addr_t start, vmi_addr_t end,
                      unsigned prot)
{
    if (vec->n == vec->cap) {
        size_t new_cap = vec->cap == 0 ? 8 : vec->cap * 2;
        slice_t *p = (slice_t *)realloc(vec->items, new_cap * sizeof(*p));
        if (p == NULL) {
            return 0;
        }
        vec->items = p;
        vec->cap = new_cap;
    }
    vec->items[vec->n].start = start;
    vec->items[vec->n].end = end;
    vec->items[vec->n].prot = prot;
    vec->n++;
    return 1;
}

/* Remove all VMAs overlapping [addr,end), returning copies in address order. */
static vmi_status_t vma_remove_overlaps(vmi_t *vmi, vmi_addr_t addr,
                                        vmi_addr_t end, slice_vec_t *out)
{
    vma_node_t *node = v_prev_le(vmi->vroot, addr);

    if (node == NULL || node->end <= addr) {
        node = v_ge(vmi->vroot, addr);
    }
    while (node != NULL && node->start < end) {
        vmi_addr_t start = node->start;
        vmi_addr_t stop = node->end;
        unsigned prot = node->prot;
        vma_node_t *next = v_ge(vmi->vroot, start + 1);
        vma_node_t *dead = NULL;

        if (!slice_push(out, start, stop, prot)) {
            return VMI_ENOMEM;
        }
        vmi->vroot = v_erase(vmi->vroot, start, &dead);
        if (dead != NULL) {
            free(dead);
            vmi->vcount--;
        }
        node = next;
    }
    return VMI_OK;
}

/* ------------------------------------------------------------------ */
/* Free-gap treap, augmented with max gap length and max end address   */
/* ------------------------------------------------------------------ */

static void g_update(gap_node_t *n)
{
    vmi_addr_t max_len;
    vmi_addr_t max_end;

    if (n == NULL) {
        return;
    }
    max_len = n->end - n->start;
    max_end = n->end;
    if (n->left != NULL) {
        if (n->left->max_len > max_len) {
            max_len = n->left->max_len;
        }
        if (n->left->max_end > max_end) {
            max_end = n->left->max_end;
        }
    }
    if (n->right != NULL) {
        if (n->right->max_len > max_len) {
            max_len = n->right->max_len;
        }
        if (n->right->max_end > max_end) {
            max_end = n->right->max_end;
        }
    }
    n->max_len = max_len;
    n->max_end = max_end;
}

static gap_node_t *g_rotate_left(gap_node_t *x)
{
    gap_node_t *y = x->right;
    x->right = y->left;
    y->left = x;
    g_update(x);
    g_update(y);
    return y;
}

static gap_node_t *g_rotate_right(gap_node_t *y)
{
    gap_node_t *x = y->left;
    y->left = x->right;
    x->right = y;
    g_update(y);
    g_update(x);
    return x;
}

static gap_node_t *g_insert(gap_node_t *root, gap_node_t *node)
{
    if (root == NULL) {
        node->left = NULL;
        node->right = NULL;
        g_update(node);
        return node;
    }
    if (node->start < root->start) {
        root->left = g_insert(root->left, node);
        if (root->left->prio > root->prio) {
            root = g_rotate_right(root);
        }
    } else {
        root->right = g_insert(root->right, node);
        if (root->right->prio > root->prio) {
            root = g_rotate_left(root);
        }
    }
    g_update(root);
    return root;
}

static gap_node_t *g_erase(gap_node_t *root, vmi_addr_t key,
                           gap_node_t **removed)
{
    if (root == NULL) {
        return NULL;
    }
    if (key == root->start) {
        if (root->left == NULL || root->right == NULL) {
            gap_node_t *child = root->left != NULL ? root->left : root->right;
            if (removed != NULL) {
                *removed = root;
            }
            return child;
        }
        if (root->left->prio > root->right->prio) {
            root = g_rotate_right(root);
            root->right = g_erase(root->right, key, removed);
        } else {
            root = g_rotate_left(root);
            root->left = g_erase(root->left, key, removed);
        }
    } else if (key < root->start) {
        root->left = g_erase(root->left, key, removed);
    } else {
        root->right = g_erase(root->right, key, removed);
    }
    g_update(root);
    return root;
}

static gap_node_t *g_prev_lt(gap_node_t *root, vmi_addr_t key)
{
    gap_node_t *result = NULL;
    while (root != NULL) {
        if (root->start < key) {
            result = root;
            root = root->right;
        } else {
            root = root->left;
        }
    }
    return result;
}

static gap_node_t *g_ge(gap_node_t *root, vmi_addr_t key)
{
    gap_node_t *result = NULL;
    while (root != NULL) {
        if (root->start >= key) {
            result = root;
            root = root->left;
        } else {
            root = root->right;
        }
    }
    return result;
}

static gap_node_t *g_new(vmi_t *vmi, vmi_addr_t start, vmi_addr_t end)
{
    gap_node_t *n = (gap_node_t *)malloc(sizeof(*n));
    if (n == NULL) {
        return NULL;
    }
    n->start = start;
    n->end = end;
    n->prio = next_priority(vmi);
    n->left = NULL;
    n->right = NULL;
    n->max_len = end - start;
    n->max_end = end;
    return n;
}

/*
 * Add a free interval [start,end).  Existing gaps are maximal and disjoint,
 * so only the immediate left/right gap can touch the new interval.  Allocate
 * the replacement node before deleting anything.
 */
static vmi_status_t gap_add(vmi_t *vmi, vmi_addr_t start, vmi_addr_t end)
{
    gap_node_t *left;
    gap_node_t *right;
    gap_node_t *node;
    gap_node_t *dead = NULL;
    vmi_addr_t new_start = start;
    vmi_addr_t new_end = end;
    int merge_left;
    int merge_right;
    vmi_addr_t right_key = 0;

    if (start >= end) {
        return VMI_OK;
    }
    left = g_prev_lt(vmi->groot, start);
    right = g_ge(vmi->groot, start);
    merge_left = left != NULL && left->end == start;
    merge_right = right != NULL && right->start == end;
    if (merge_left) {
        new_start = left->start;
    }
    if (merge_right) {
        new_end = right->end;
        right_key = right->start;
    }

    node = g_new(vmi, new_start, new_end);
    if (node == NULL) {
        return VMI_ENOMEM;
    }
    if (merge_left) {
        vmi->groot = g_erase(vmi->groot, left->start, &dead);
        free(dead);
    }
    if (merge_right) {
        dead = NULL;
        vmi->groot = g_erase(vmi->groot, right_key, &dead);
        free(dead);
    }
    vmi->groot = g_insert(vmi->groot, node);
    return VMI_OK;
}

static gap_node_t *gap_find(gap_node_t *n, vmi_addr_t pos, vmi_addr_t len,
                            vmi_addr_t align, int has_limit, vmi_addr_t limit,
                            vmi_addr_t *out)
{
    gap_node_t *result;

    if (n == NULL || n->max_len < len) {
        return NULL;
    }
    /* All gaps in the left subtree end at or before n->start. */
    if (n->left != NULL && n->left->max_end > pos) {
        result = gap_find(n->left, pos, len, align, has_limit, limit, out);
        if (result != NULL) {
            return result;
        }
    }
    if (n->end > pos) {
        vmi_addr_t base = n->start > pos ? n->start : pos;
        vmi_addr_t candidate;
        if (align_up_u64(base, align, &candidate) && candidate <= n->end &&
            len <= n->end - candidate &&
            (!has_limit || candidate < limit)) {
            *out = candidate;
            return n;
        }
    }
    if (!has_limit || n->start < limit) {
        result = gap_find(n->right, pos, len, align, has_limit, limit, out);
        if (result != NULL) {
            return result;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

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
    vmi->rng_state = (min_addr ^ (max_addr << 1)) ^
                     UINT64_C(0xd1b54a32d192ed03);
    vmi->vroot = NULL;
    vmi->groot = NULL;
    vmi->vcount = 0;
    if (gap_add(vmi, min_addr, max_addr) != VMI_OK) {
        free(vmi);
        return NULL;
    }
    return vmi;
}

void vmi_destroy(vmi_t *vmi)
{
    vma_node_t *vnode;
    gap_node_t *gnode;

    if (vmi == NULL) {
        return;
    }
    vnode = vmi->vroot;
    while (vnode != NULL) {
        if (vnode->left != NULL) {
            vma_node_t *left = vnode->left;
            vnode->left = left->right;
            left->right = vnode;
            vnode = left;
        } else {
            vma_node_t *right = vnode->right;
            free(vnode);
            vnode = right;
        }
    }
    gnode = vmi->groot;
    while (gnode != NULL) {
        if (gnode->left != NULL) {
            gap_node_t *left = gnode->left;
            gnode->left = left->right;
            left->right = gnode;
            gnode = left;
        } else {
            gap_node_t *right = gnode->right;
            free(gnode);
            gnode = right;
        }
    }
    free(vmi);
}

vmi_status_t vmi_map(vmi_t *vmi, vmi_addr_t hint, size_t len, size_t align,
                     unsigned prot, vmi_addr_t *out)
{
    vmi_addr_t length;
    vmi_addr_t alignment;
    vmi_addr_t base;
    vmi_addr_t scan_start;
    vmi_addr_t chosen = 0;
    gap_node_t *gap = NULL;
    gap_node_t *dead = NULL;
    vmi_addr_t gap_start;
    vmi_addr_t gap_end;
    vmi_status_t status;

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
        gap = gap_find(vmi->groot, scan_start, length, alignment, 0, 0,
                       &chosen);
    }
    if (gap == NULL && scan_start > vmi->min_addr) {
        gap = gap_find(vmi->groot, vmi->min_addr, length, alignment, 1,
                       scan_start, &chosen);
    }
    if (gap == NULL) {
        return VMI_ENOSPC;
    }

    gap_start = gap->start;
    gap_end = gap->end;
    vmi->groot = g_erase(vmi->groot, gap_start, &dead);
    free(dead);
    if (gap_start < chosen) {
        status = gap_add(vmi, gap_start, chosen);
        if (status != VMI_OK) {
            return status;
        }
    }
    if (chosen + length < gap_end) {
        status = gap_add(vmi, chosen + length, gap_end);
        if (status != VMI_OK) {
            return status;
        }
    }
    status = vma_add_piece(vmi, chosen, chosen + length, prot);
    if (status != VMI_OK) {
        return status;
    }
    *out = chosen;
    return VMI_OK;
}

vmi_status_t vmi_unmap(vmi_t *vmi, vmi_addr_t addr, size_t len)
{
    vmi_addr_t end;
    slice_vec_t slices = {NULL, 0, 0};
    size_t i;
    vmi_status_t status;

    if (!range_is_valid(vmi, addr, len, &end)) {
        return VMI_EINVAL;
    }
    status = vma_remove_overlaps(vmi, addr, end, &slices);
    if (status != VMI_OK) {
        free(slices.items);
        return status;
    }
    for (i = 0; i < slices.n; i++) {
        slice_t *s = &slices.items[i];
        vmi_addr_t free_start = s->start > addr ? s->start : addr;
        vmi_addr_t free_end = s->end < end ? s->end : end;
        if (s->start < addr) {
            status = vma_add_piece(vmi, s->start, addr, s->prot);
            if (status != VMI_OK) {
                free(slices.items);
                return status;
            }
        }
        if (s->end > end) {
            status = vma_add_piece(vmi, end, s->end, s->prot);
            if (status != VMI_OK) {
                free(slices.items);
                return status;
            }
        }
        if (free_start < free_end) {
            status = gap_add(vmi, free_start, free_end);
            if (status != VMI_OK) {
                free(slices.items);
                return status;
            }
        }
    }
    free(slices.items);
    return VMI_OK;
}

/* Is every page of [addr,end) covered by some VMA (no holes)? */
static int range_is_covered(const vmi_t *vmi, vmi_addr_t addr,
                            vmi_addr_t end)
{
    vma_node_t *node = v_prev_le(vmi->vroot, addr);
    vmi_addr_t expect = addr;

    if (node == NULL || node->end <= addr) {
        node = v_ge(vmi->vroot, addr);
    }
    while (expect < end) {
        if (node == NULL || node->start > expect) {
            return 0;
        }
        if (node->end > expect) {
            expect = node->end < end ? node->end : end;
        }
        if (expect >= end) {
            break;
        }
        node = v_ge(vmi->vroot, node->start + 1);
    }
    return 1;
}

vmi_status_t vmi_protect(vmi_t *vmi, vmi_addr_t addr, size_t len,
                         unsigned prot)
{
    vmi_addr_t end;
    slice_vec_t slices = {NULL, 0, 0};
    size_t i;
    vmi_status_t status;

    if (!range_is_valid(vmi, addr, len, &end) || !prot_is_valid(prot)) {
        return VMI_EINVAL;
    }
    if (!range_is_covered(vmi, addr, end)) {
        return VMI_ENOMEM;
    }
    status = vma_remove_overlaps(vmi, addr, end, &slices);
    if (status != VMI_OK) {
        free(slices.items);
        return status;
    }
    for (i = 0; i < slices.n; i++) {
        slice_t *s = &slices.items[i];
        vmi_addr_t mid_start = s->start > addr ? s->start : addr;
        vmi_addr_t mid_end = s->end < end ? s->end : end;
        if (s->start < addr) {
            status = vma_add_piece(vmi, s->start, addr, s->prot);
            if (status != VMI_OK) {
                free(slices.items);
                return status;
            }
        }
        if (mid_start < mid_end) {
            status = vma_add_piece(vmi, mid_start, mid_end, prot);
            if (status != VMI_OK) {
                free(slices.items);
                return status;
            }
        }
        if (s->end > end) {
            status = vma_add_piece(vmi, end, s->end, s->prot);
            if (status != VMI_OK) {
                free(slices.items);
                return status;
            }
        }
    }
    free(slices.items);
    return VMI_OK;
}

vmi_status_t vmi_find(const vmi_t *vmi, vmi_addr_t addr, vmi_mapping_t *out)
{
    vma_node_t *node;

    if (vmi == NULL || out == NULL) {
        return VMI_EINVAL;
    }
    node = v_prev_le(vmi->vroot, addr);
    if (node != NULL && addr < node->end) {
        out->start = node->start;
        out->end = node->end;
        out->prot = node->prot;
        return VMI_OK;
    }
    return VMI_ENOENT;
}

static int validate_vma_tree(const vmi_t *vmi, vma_node_t *node,
                             vma_node_t **prev, vmi_addr_t *prev_end,
                             size_t *count)
{
    int rc;

    if (node == NULL) {
        return 0;
    }
    rc = validate_vma_tree(vmi, node->left, prev, prev_end, count);
    if (rc != 0) {
        return rc;
    }
    if ((node->start % VMI_PAGE_SIZE) != 0 ||
        (node->end % VMI_PAGE_SIZE) != 0) {
        return 5;
    }
    if (node->start < vmi->min_addr || node->end > vmi->max_addr ||
        node->start >= node->end) {
        return 6;
    }
    if (node->start < *prev_end) {
        return 7;
    }
    if (!prot_is_valid(node->prot)) {
        return 8;
    }
    if (*prev != NULL && (*prev)->end == node->start &&
        (*prev)->prot == node->prot) {
        return 9;
    }
    *prev = node;
    *prev_end = node->end;
    (*count)++;
    return validate_vma_tree(vmi, node->right, prev, prev_end, count);
}

int vmi_validate(const vmi_t *vmi)
{
    vma_node_t *prev = NULL;
    vmi_addr_t prev_end;
    size_t count = 0;

    if (vmi == NULL) {
        return 1;
    }
    if (vmi->min_addr >= vmi->max_addr ||
        (vmi->min_addr % VMI_PAGE_SIZE) != 0 ||
        (vmi->max_addr % VMI_PAGE_SIZE) != 0) {
        return 2;
    }
    prev_end = vmi->min_addr;
    if (validate_vma_tree(vmi, vmi->vroot, &prev, &prev_end, &count) != 0) {
        return 3;
    }
    if (count != vmi->vcount) {
        return 11;
    }
    return 0;
}

size_t vmi_area_count(const vmi_t *vmi)
{
    return vmi == NULL ? 0 : vmi->vcount;
}
