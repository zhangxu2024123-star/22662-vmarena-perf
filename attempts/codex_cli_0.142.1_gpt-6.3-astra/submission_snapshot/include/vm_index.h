/*
 * vmi.h - virtual-memory-area index interface for the VMArena benchmark.
 *
 * This is a userspace model of the address-space bookkeeping that a kernel
 * mm subsystem performs on mmap / munmap / mprotect / page-fault paths.
 * The interface is deliberately small and is frozen for the task.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef VMI_H
#define VMI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VMI_PAGE_SIZE ((uint64_t)4096)

typedef uint64_t vmi_addr_t;

typedef enum vmi_status {
    VMI_OK      = 0,
    VMI_EINVAL  = 1,
    VMI_ENOMEM  = 2,
    VMI_ENOSPC  = 3,
    VMI_ENOENT  = 4
} vmi_status_t;

/* Bit mask.  VMI_PROT_NONE (0) is a valid, reserved mapping. */
enum {
    VMI_PROT_NONE  = 0,
    VMI_PROT_READ  = 1,
    VMI_PROT_WRITE = 2,
    VMI_PROT_EXEC  = 4
};

typedef struct vmi_mapping {
    vmi_addr_t start;   /* inclusive, page aligned */
    vmi_addr_t end;     /* exclusive, page aligned */
    unsigned prot;      /* VMI_PROT_* bits */
} vmi_mapping_t;

/* Opaque: the implementation chooses its own representation. */
typedef struct vmi_index vmi_t;

/*
 * Create an empty address space [min_addr, max_addr).
 * Both bounds must be page aligned and min_addr < max_addr.
 * Returns NULL on invalid bounds or allocation failure.
 */
vmi_t *vmi_create(vmi_addr_t min_addr, vmi_addr_t max_addr);

/* Release all memory owned by the index.  NULL is accepted. */
void vmi_destroy(vmi_t *vmi);

/*
 * Reserve a contiguous, non-overlapping range.  On success write its start
 * to *out and return VMI_OK; *out is untouched on failure.
 *
 * len must be a positive multiple of VMI_PAGE_SIZE.
 * align is 0 (meaning VMI_PAGE_SIZE) or a power-of-two multiple of a page.
 * prot is a combination of the VMI_PROT_* bits.
 * hint == 0 starts the first-fit search at min_addr.  Otherwise the search
 * starts at hint rounded up to align (and clamped to min_addr).  If no range
 * fits from there to max_addr, the search wraps to min_addr and considers
 * candidates below the original aligned start.  The returned address is the
 * first aligned address, in that cyclic order, where [start,start+len) fits.
 *
 * Adjacent mappings with the same prot MUST be coalesced.
 */
vmi_status_t vmi_map(vmi_t *vmi, vmi_addr_t hint, size_t len, size_t align,
                     unsigned prot, vmi_addr_t *out);

/*
 * Make [addr,addr+len) unmapped.  addr/len must be page aligned and the
 * range must lie inside the address space.  Holes are allowed and are a
 * successful no-op.  Partial overlap splits an existing mapping.  Returns
 * VMI_EINVAL for malformed or out-of-bounds requests.
 */
vmi_status_t vmi_unmap(vmi_t *vmi, vmi_addr_t addr, size_t len);

/*
 * Change protection for every page in [addr,addr+len).  The range must lie
 * inside the address space and every page in it must already be mapped;
 * otherwise return VMI_ENOMEM and leave the index unchanged.  Malformed
 * requests return VMI_EINVAL.  Splits and coalesces as needed.
 */
vmi_status_t vmi_protect(vmi_t *vmi, vmi_addr_t addr, size_t len, unsigned prot);

/*
 * Look up the mapping containing addr.  Any byte address in [start,end) is
 * a hit.  Fill *out and return VMI_OK, or return VMI_ENOENT.
 */
vmi_status_t vmi_find(const vmi_t *vmi, vmi_addr_t addr, vmi_mapping_t *out);

/*
 * Self-check: return 0 when the index satisfies the external invariants
 * (page alignment, in-bounds, strictly increasing non-overlapping mappings,
 * no adjacent equal-prot mappings, matching vmi_area_count()).  Return
 * non-zero if an invariant is violated.  NULL is invalid.
 */
int vmi_validate(const vmi_t *vmi);

/* Number of current mappings.  Returns 0 for NULL. */
size_t vmi_area_count(const vmi_t *vmi);

#ifdef __cplusplus
}
#endif

#endif /* VMI_H */
