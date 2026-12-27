# Codex CLI trial - readable transcript
Derived from `codex_events.jsonl` (OpenAI Codex CLI 0.142.1, configured model alias `gpt-6.3-astra`, reasoning effort high, sandbox workspace-write).
The raw event stream is the JSONL file next to this transcript. Only the authoring-host home-directory name has been replaced with `<user>` in archived logs; source code and tool outputs are otherwise verbatim.

- thread_id: `01a2b527-b9ea-7163-8306-4c4a56395551`

## Turn started

### Agent message (item_0)

我先读完指定的六个文件，确认接口语义和基准负载，再用原版跑一轮，记录可对照的摘要和耗时。

### Command (item_1) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'foreach ($file in '"'PROBLEM.md','README.md','include/vm_index.h','src/vm_index.c','tests/smoke_test.c','bench/bench.c') {Write-Output \"===== "'$file"; Get-Content -Raw -Encoding UTF8 $file}'
```

Output:

```text
===== PROBLEM.md
# VMArena — make a kernel-style VMA index fast without breaking its semantics

**Domain:** operating-systems kernel / virtual-memory management · **Type:** performance optimization · **Difficulty:** expert

## Scenario

A user-space model of the address-space bookkeeping that a kernel `mm` subsystem does on the `mmap`, `munmap`, `mprotect` and page-fault paths is provided. The model exposes a small C API (`include/vm_index.h`) for reserving page-aligned virtual ranges, unmapping partial ranges, changing protection, and translating a faulting address to the containing VMA.

The starter implementation is functionally correct. It stores VMAs in a sorted doubly linked list, so `vmi_find`, `vmi_map`, `vmi_unmap` and `vmi_protect` all perform list scans. Under a fragmented address space with thousands of VMAs and an active mixed workload, this is a serious performance defect. Your job is to replace that representation (and the algorithms that use it) so the index meets the performance gates while preserving the full observable contract, invariants, and memory safety.

This is deliberately a **userspace simulated kernel subsystem**: no real kernel module, privileged operation, or VM change is required. The code is standalone C11 and can be built with GCC or Clang on Linux x86-64.

## Workspace

The solver workspace contains:

- `include/vm_index.h` — **frozen public API and contract.** Do not edit it.
- `src/vm_index.c` (plus any new `src/*.c`, `src/*.h` you choose) — your implementation. This is the only place you may change.
- `tests/smoke_test.c` — public smoke test.
- `bench/bench.c` — public benchmark driver with digest checks.
- `Makefile`, `README.md`.

You may reorganize or replace `src/vm_index.c` and add files under `src/`. The grader compiles every `src/*.c` with a frozen copy of the header. Do not add external dependencies, build-system changes, or network access. C11 standard library and pthreads are available.

## Required behavior (authoritative details are in `include/vm_index.h`)

An index owns an address space `[min_addr, max_addr)`; both bounds are page aligned and `min_addr < max_addr`. All mappings are page aligned, non-empty, in bounds, sorted, non-overlapping, and per-protection coalesced.

- `vmi_map(hint, len, align, prot)` — first-fit with alignment and wrap:
  - `len > 0` and page multiple; `align == 0` means page alignment, otherwise `align` must be a page-multiple power of two; `prot` only uses `READ|WRITE|EXEC` bits (0 / `PROT_NONE` is valid).
  - The cyclic search starts at `hint` rounded up to `align` (with `hint == 0` meaning `min_addr`, and hints below `min_addr` clamped). It returns the first aligned address at/after that start where the range fits, then wraps to `min_addr` and considers candidates below the original aligned start.
  - On success writes the returned start to `*out`; `*out` must be untouched on failure. Adjacent mappings whose `prot` is equal MUST be coalesced.
  - Failure statuses: `VMI_EINVAL` for malformed arguments, `VMI_ENOSPC` if no aligned range fits, `VMI_ENOMEM` only on allocation failure.
- `vmi_unmap(addr, len)` — validate aligned in-bounds range (`VMI_EINVAL` otherwise). Unmapped pages are a successful no-op. Remove every covered page, splitting existing VMAs as needed.
- `vmi_protect(addr, len, prot)` — validate arguments (`VMI_EINVAL`). If any page in the range is not mapped, return `VMI_ENOMEM` and leave the whole index unchanged. Otherwise update all covered pages, splitting and coalescing as needed.
- `vmi_find(addr, out)` — copy the containing VMA's `start`, `end`, `prot` to `*out` and return `VMI_OK`; return `VMI_ENOENT` if the byte address is not mapped. Any byte address in `[start,end)` is a hit.
- `vmi_validate(index)` — return 0 if external invariants hold (alignment, bounds, strict order, no overlap, coalescing, `area_count` consistency); non-zero otherwise. `NULL` is invalid.
- `vmi_area_count(index)` — current VMA count, `0` for `NULL`. `vmi_destroy(NULL)` is allowed.

`src/vm_index.c` in the starter is a complete, correct implementation of these rules; it is the reference for observable behavior. The hidden oracle and randomized tests compare status codes, returned addresses, mappings, counts and invariants against that contract.

### Concurrency and memory-safety contract

- Distinct `vmi_t` instances must be usable concurrently from multiple threads. Do not keep mutable process-global state (for example a shared node pool or global RNG) that would couple independent indices. A single `vmi_t` is not required to be internally synchronized.
- All API calls must be memory-safe and leak-free: the grader runs AddressSanitizer and UndefinedBehaviorSanitizer. Free every node and temporary array; restore invariants after splits/merges; no out-of-bounds accesses, dangling pointers, or signed/unsigned overflow UB.
- Allocation failure is not fault-injected by the grader, but normal cleanup and no leaks are checked.

## Performance target

The frozen starter is compiled and timed on the same machine as your submission. Do not change the benchmark or compare against a hand-tuned different machine. The verifier uses the public workload shapes with hidden seeds and a fixed frozen baseline:

- **lookup**: build thousands of separated VMAs, then many random page-fault-style `vmi_find` calls (hits and misses).
- **churn**: start from a fragmented VMA layout and run tens of thousands of map / unmap / protect / find operations over interior pages, including merges and splits.

The verifier alternates baseline and submission runs for multiple rounds, reports median, min, max and p95, and requires **median speedup ≥ 8× on lookup and ≥ 5× on churn** versus the frozen baseline measured in the same session. The p95 (worst observed round) must still be at least **0.6× the median speedup threshold** relative to the baseline median. Correctness, digest equality and sanitizer checks are mandatory before timing is considered. Micro-optimizing the linked-list scan or caching only `vmi_find` is not sufficient: the churn workload exercises insert, split, coalesce, unmap and lookup paths and requires an algorithmic/data-structure improvement.

The digest printed by `bench` covers statuses, returned addresses, protections, mappings and area counts. A fast implementation that changes observable behavior, fails to coalesce, drops mappings, fails to wrap, or diverges on a hidden seed fails.

## What to submit

Modify files under `src/` only. Your final workspace must build with the provided Makefile flags and pass:

```sh
make test
make test-san
cc -O2 -std=c11 -Iinclude src/vm_index.c bench/bench.c -pthread -o build/bench
./build/bench all
```

The grader will independently copy `src/`, build against its frozen header, run its own correctness oracle, sanitizer suites, concurrent-independent-index test, and A/B benchmark. It ignores edits outside `src/` (and rejects edits to `include/vm_index.h`).

## Scoring summary

See `RUBRIC.md` and `BLOCKING_CRITERIA.md`. In short: correctness/hidden oracle/sanitizers are blocking; the performance gates above are blocking; then points cover implementation quality, memory/complexity, tests and scope. A submission that special-cases benchmark inputs, weakens tests, deletes functionality, or modifies frozen files scores zero.

===== README.md
# VMArena starter workspace

This is the broken-performance starting point for the task described in
`PROBLEM.md` (the public task statement is also copied next to this folder
for self-contained solver runs).

The API is in `include/vm_index.h` and is frozen.  The implementation is
`src/vm_index.c`: it keeps a sorted doubly linked list of VMAs and scans it on
every operation.  It passes the functional smoke test but does not meet the
performance target.

## Build and run (Linux x86-64, GCC 11 or newer, Python 3.10 not needed here)

```sh
make test          # functional smoke test
make test-san      # same test under ASan/UBSan
make bench         # prints baseline timings and a digest for two workloads
```

Only change files under `src/`.  You may add `.c`/`.h` files there; the
grader compiles every `src/*.c` with a frozen copy of the public header.  Do
not edit `include/vm_index.h`, the benchmark, the tests, or any verifier.

A baseline binary for before/after comparison can be built before you edit:

```sh
cc -O2 -std=c11 -Iinclude src/vm_index.c bench/bench.c -pthread -o baseline_bench
```

Then rebuild after your change and compare the `elapsed_ns` values and the
`digest` fields.  A correct optimization must keep the digest identical to the
baseline for every workload and seed.

See `PROBLEM.md` for the full contract, the grading gates, and the rules.
The hidden verifier lives in `../verifier/` and is not part of the solver
workspace in the trial setup.


===== include/vm_index.h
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

===== src/vm_index.c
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

===== tests/smoke_test.c
/*
 * Public smoke test for VMArena.  It exercises the observable API contract,
 * not the internal representation.  The hidden verifier uses an independent
 * oracle, randomized traces, sanitizers, and concurrent independent indices.
 *
 * Build:  cc -O2 -std=c11 -Iinclude src/vm_index.c tests/smoke_test.c -o smoke
 */
#include "vm_index.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define P VMI_PAGE_SIZE

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);             \
            fprintf(stderr, __VA_ARGS__);                                    \
            fputc('\n', stderr);                                             \
        }                                                                    \
    } while (0)

static vmi_mapping_t must_find(const vmi_t *vmi, vmi_addr_t addr,
                                vmi_addr_t start, vmi_addr_t end, unsigned prot)
{
    vmi_mapping_t m;
    vmi_status_t st = vmi_find(vmi, addr, &m);
    CHECK(st == VMI_OK, "find(0x%" PRIx64 ") status %d", addr, (int)st);
    CHECK(m.start == start && m.end == end && m.prot == prot,
          "find(0x%" PRIx64 ")=[0x%" PRIx64 ",0x%" PRIx64 ")%u expected "
          "[0x%" PRIx64 ",0x%" PRIx64 ")%u",
          addr, m.start, m.end, m.prot, start, end, prot);
    return m;
}

static void must_miss(const vmi_t *vmi, vmi_addr_t addr)
{
    vmi_mapping_t m;
    CHECK(vmi_find(vmi, addr, &m) == VMI_ENOENT,
          "find(0x%" PRIx64 ") should miss", addr);
}

int main(void)
{
    const vmi_addr_t min = UINT64_C(0x10000000);
    const vmi_addr_t max = UINT64_C(0x10100000); /* 1 MiB */
    vmi_addr_t out;
    vmi_t *vmi;

    CHECK(vmi_create(min, min) == NULL, "empty range accepted");
    CHECK(vmi_create(min + 1, max) == NULL, "unaligned min accepted");
    CHECK(vmi_create(min, max + 1) == NULL, "unaligned max accepted");
    vmi_destroy(NULL);

    vmi = vmi_create(min, max);
    CHECK(vmi != NULL, "create failed");
    if (vmi == NULL) {
        return 1;
    }
    CHECK(vmi_validate(vmi) == 0, "fresh index invalid");
    CHECK(vmi_area_count(vmi) == 0, "fresh count");

    CHECK(vmi_map(vmi, min, (size_t)(2 * P), 0, VMI_PROT_READ, &out) ==
              VMI_OK && out == min,
          "map 1 at min");
    CHECK(vmi_map(vmi, min + 2 * P, (size_t)P, (size_t)P, VMI_PROT_READ,
                  &out) == VMI_OK,
          "adjacent same-prot map");
    CHECK(out == min + 2 * P, "adjacent result");
    CHECK(vmi_area_count(vmi) == 1, "adjacent mappings should coalesce");
    must_find(vmi, min + 2 * P + 100, min, min + 3 * P, VMI_PROT_READ);

    CHECK(vmi_map(vmi, min + 3 * P, (size_t)P, (size_t)P, VMI_PROT_WRITE,
                  &out) == VMI_OK,
          "adjacent different-prot map");
    CHECK(vmi_map(vmi, min + 4 * P, (size_t)P, (size_t)P, VMI_PROT_READ,
                  &out) == VMI_OK,
          "second different-prot map");
    CHECK(vmi_area_count(vmi) == 3, "three separate areas expected");
    must_find(vmi, min + 3 * P, min + 3 * P, min + 4 * P, VMI_PROT_WRITE);

    CHECK(vmi_protect(vmi, min + 2 * P, (size_t)P, VMI_PROT_WRITE) == VMI_OK,
          "protect split");
    CHECK(vmi_area_count(vmi) == 3, "protect should merge right neighbour");
    must_find(vmi, min + 2 * P, min + 2 * P, min + 4 * P, VMI_PROT_WRITE);

    CHECK(vmi_protect(vmi, min + 2 * P, (size_t)(2 * P), VMI_PROT_READ) ==
              VMI_OK,
          "protect merge all");
    CHECK(vmi_area_count(vmi) == 1, "protecting back should coalesce all");
    must_find(vmi, min + 4 * P, min, min + 5 * P, VMI_PROT_READ);

    CHECK(vmi_protect(vmi, min + P, (size_t)(2 * P), VMI_PROT_WRITE) == VMI_OK,
          "protect middle");
    CHECK(vmi_area_count(vmi) == 3, "middle protect count");
    must_find(vmi, min + P, min + P, min + 3 * P, VMI_PROT_WRITE);

    CHECK(vmi_unmap(vmi, min + 2 * P, (size_t)P) == VMI_OK, "unmap middle");
    CHECK(vmi_area_count(vmi) == 3, "unmap split count");
    must_miss(vmi, min + 2 * P);
    must_find(vmi, min + P, min + P, min + 2 * P, VMI_PROT_WRITE);
    must_find(vmi, min + 3 * P, min + 3 * P, min + 5 * P, VMI_PROT_READ);

    CHECK(vmi_unmap(vmi, min + 2 * P, (size_t)P) == VMI_OK,
          "unmap a hole is a no-op");
    CHECK(vmi_area_count(vmi) == 3, "hole unmap changed count");

    CHECK(vmi_unmap(vmi, min + P, (size_t)(3 * P)) == VMI_OK,
          "unmap across areas");
    CHECK(vmi_area_count(vmi) == 2, "head and tail should remain");
    must_find(vmi, min + 4 * P, min + 4 * P, min + 5 * P, VMI_PROT_READ);

    /* Invalid API requests must not change state. */
    out = UINT64_C(0xdeadbeef);
    CHECK(vmi_map(vmi, min, 0, 0, VMI_PROT_READ, &out) == VMI_EINVAL,
          "zero-length map");
    CHECK(out == UINT64_C(0xdeadbeef), "out changed on failure");
    CHECK(vmi_map(vmi, min, P + 1, 0, VMI_PROT_READ, &out) == VMI_EINVAL,
          "unaligned length map");
    CHECK(vmi_map(vmi, min, P, 3, VMI_PROT_READ, &out) == VMI_EINVAL,
          "non-power-of-two alignment");
    CHECK(vmi_map(vmi, min, P, 1, VMI_PROT_READ, &out) == VMI_EINVAL,
          "sub-page alignment");
    CHECK(vmi_map(vmi, min, P, P, 8, &out) == VMI_EINVAL,
          "invalid protection bits");
    CHECK(vmi_map(vmi, min, P, P, VMI_PROT_READ, NULL) == VMI_EINVAL,
          "NULL output");
    CHECK(vmi_unmap(vmi, min + 1, P) == VMI_EINVAL, "unaligned unmap");
    CHECK(vmi_unmap(vmi, max - P, (size_t)(2 * P)) == VMI_EINVAL,
          "out-of-bounds unmap");
    CHECK(vmi_protect(vmi, min, (size_t)(2 * P), VMI_PROT_WRITE) ==
              VMI_ENOMEM,
          "protect over an unmapped page must fail");
    CHECK(vmi_area_count(vmi) == 2, "failed protect changed state");
    must_find(vmi, min + 4 * P, min + 4 * P, min + 5 * P, VMI_PROT_READ);
    CHECK(vmi_validate(vmi) == 0, "validation after invalid calls");

    CHECK(vmi_unmap(vmi, min, (size_t)(max - min)) == VMI_OK, "unmap all");
    CHECK(vmi_area_count(vmi) == 0, "count after unmap all");
    CHECK(vmi_find(vmi, min, &(vmi_mapping_t){0}) == VMI_ENOENT,
          "empty index hit");
    vmi_destroy(vmi);

    /* Wraparound, high alignment, and exact-fit boundaries. */
    {
        vmi_t *v = vmi_create(min, min + UINT64_C(0x80000)); /* 512 KiB */
        const vmi_addr_t top = min + UINT64_C(0x80000);
        vmi_mapping_t m;

        CHECK(v != NULL, "create wrap index");
        if (v == NULL) {
            return 1;
        }
        CHECK(vmi_map(v, 0, (size_t)P, 0, VMI_PROT_READ, &out) == VMI_OK &&
                  out == min,
              "hint 0 maps at min");
        CHECK(vmi_map(v, top - P, (size_t)P, (size_t)P, VMI_PROT_READ,
                      &out) == VMI_OK && out == top - P,
              "map at top");
        CHECK(vmi_map(v, top - P, (size_t)(2 * P), (size_t)P, VMI_PROT_READ,
                      &out) == VMI_OK && out == min + P,
              "wrap to first gap");
        CHECK(vmi_area_count(v) == 2, "wrap result should coalesce low areas");

        CHECK(vmi_map(v, min + 0x123, (size_t)P, (size_t)(64 * 1024),
                      VMI_PROT_WRITE, &out) == VMI_OK,
              "high-alignment map");
        CHECK((out & (UINT64_C(0x10000) - 1)) == 0,
              "result not aligned to 64 KiB: 0x%" PRIx64, out);
        CHECK(vmi_find(v, out, &m) == VMI_OK && m.start == out &&
                  m.end == out + P && m.prot == VMI_PROT_WRITE,
              "high-alignment mapping absent");

        CHECK(vmi_map(v, min, (size_t)P, (size_t)(2 * 1024 * 1024),
                      VMI_PROT_READ, &out) == VMI_ENOSPC,
              "2 MiB alignment cannot fit in 512 KiB");
        CHECK(vmi_find(v, top - P, &m) == VMI_OK, "top mapping still present");

        CHECK(vmi_unmap(v, min + P, (size_t)(top - min - 2 * P)) == VMI_OK,
              "unmap middle large");
        CHECK(vmi_area_count(v) == 2, "two fragments expected");
        CHECK(vmi_unmap(v, min + P, (size_t)(top - min - 2 * P)) == VMI_OK,
              "repeat unmap is no-op");
        CHECK(vmi_area_count(v) == 2, "repeat unmap changed count");
        vmi_destroy(v);
    }

    if (failures == 0) {
        printf("smoke_test: PASS (%d checks)\n", checks);
        return 0;
    }
    printf("smoke_test: FAIL (%d of %d checks)\n", failures, checks);
    return 1;
}

===== bench/bench.c
/*
 * VMArena workload driver.
 *
 * Usage: bench [lookup|churn|all] [--seed N] [--n N] [--ops N]
 *
 * Prints one JSON object per scenario.  The digest covers the operation
 * results, returned addresses, protection bits and area counts; a correct
 * implementation must produce exactly the same digest as the frozen starter.
 *
 * SPDX-License-Identifier: MIT
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "vm_index.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define P VMI_PAGE_SIZE

typedef struct bench_result {
    const char *scenario;
    uint64_t seed;
    uint64_t n;
    uint64_t ops;
    uint64_t setup_ns;
    uint64_t work_ns;
    uint64_t elapsed_ns;
    uint64_t digest;
    uint64_t area_count;
    int ok;
} bench_result_t;

static uint64_t now_ns(void)
{
#ifdef _WIN32
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&counter);
    return (uint64_t)((double)counter.QuadPart * 1.0e9 /
                      (double)frequency.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
#endif
}

static uint64_t mix64(uint64_t x)
{
    x += UINT64_C(0x9e3779b97f4a7c15);
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

static uint64_t rng_next(uint64_t *state)
{
    uint64_t z = (*state += UINT64_C(0x9e3779b97f4a7c15));
    return mix64(z);
}

static uint64_t digest_add(uint64_t digest, uint64_t value)
{
    return mix64(digest ^ value);
}

/* ------------------------------------------------------------------ */
/* lookup: many one-page VMAs, then random page-fault-style lookups.   */
/* ------------------------------------------------------------------ */
static int run_lookup(uint64_t seed, uint64_t n, uint64_t queries,
                      bench_result_t *res)
{
    const vmi_addr_t min_addr = UINT64_C(0x10000000);
    vmi_addr_t max_addr;
    vmi_addr_t out = 0;
    vmi_addr_t hint;
    vmi_t *vmi;
    uint64_t rng = seed ^ UINT64_C(0xa0761d6478bd642f);
    uint64_t digest = UINT64_C(0xcbf29ce484222325);
    uint64_t t0, t1, t2;
    uint64_t i;
    int ok = 1;

    if (n == 0 || n > (UINT64_C(1) << 28)) {
        return 0;
    }
    max_addr = min_addr + n * 2 * P + 16 * P;
    if (max_addr <= min_addr) {
        return 0;
    }

    vmi = vmi_create(min_addr, max_addr);
    if (vmi == NULL) {
        return 0;
    }

    t0 = now_ns();
    for (i = 0; i < n; i++) {
        vmi_status_t st;
        hint = min_addr + i * 2 * P;
        st = vmi_map(vmi, hint, (size_t)P, (size_t)P, VMI_PROT_READ, &out);
        digest = digest_add(digest, (uint64_t)st);
        digest = digest_add(digest, out);
        if (st != VMI_OK || out != hint) {
            ok = 0;
            break;
        }
    }
    t1 = now_ns();
    if (ok) {
        for (i = 0; i < queries; i++) {
            uint64_t r = rng_next(&rng);
            uint64_t r2 = rng_next(&rng);
            vmi_addr_t slot = (vmi_addr_t)(r % n);
            vmi_addr_t base = min_addr + slot * 2 * P;
            vmi_addr_t addr;
            vmi_mapping_t m;
            vmi_status_t st;
            int expect_hit = (r2 % 5) != 0;
            uint64_t expect_start;
            unsigned expect_prot;

            if (expect_hit) {
                addr = base + (vmi_addr_t)((r >> 32) & (P - 1));
                expect_start = base;
                expect_prot = VMI_PROT_READ;
            } else {
                addr = base + P + (vmi_addr_t)((r >> 32) & (P - 1));
                expect_start = 0;
                expect_prot = 0;
            }
            st = vmi_find(vmi, addr, &m);
            if (expect_hit) {
                if (st != VMI_OK || m.start != expect_start ||
                    m.end != expect_start + P || m.prot != expect_prot) {
                    ok = 0;
                    break;
                }
                digest = digest_add(digest, UINT64_C(0x100));
                digest = digest_add(digest, m.start);
                digest = digest_add(digest, m.end);
                digest = digest_add(digest, m.prot);
            } else {
                if (st != VMI_ENOENT) {
                    ok = 0;
                    break;
                }
                digest = digest_add(digest, UINT64_C(0x200));
                digest = digest_add(digest, addr);
            }
        }
    }
    if (ok) {
        uint64_t count = (uint64_t)vmi_area_count(vmi);
        digest = digest_add(digest, count);
        if (count != n || vmi_validate(vmi) != 0) {
            ok = 0;
        }
    }
    t2 = now_ns();
    if (ok) {
        res->area_count = (uint64_t)vmi_area_count(vmi);
    }
    vmi_destroy(vmi);

    res->scenario = "lookup";
    res->seed = seed;
    res->n = n;
    res->ops = queries;
    res->setup_ns = t1 - t0;
    res->work_ns = t2 - t1;
    res->elapsed_ns = t2 - t0;
    res->digest = digest;
    res->ok = ok;
    return ok;
}

/* ------------------------------------------------------------------ */
/* churn: map/unmap/protect/find churn over fragmented two-page slots. */
/* ------------------------------------------------------------------ */
static int run_churn(uint64_t seed, uint64_t n, uint64_t ops,
                     bench_result_t *res)
{
    const vmi_addr_t min_addr = UINT64_C(0x10000000);
    vmi_addr_t max_addr;
    vmi_t *vmi;
    uint8_t *pages;
    uint64_t rng = seed ^ UINT64_C(0xe7037ed1a0b428db);
    uint64_t digest = UINT64_C(0xcbf29ce484222325);
    uint64_t t0, t1, t2;
    uint64_t i;
    int ok = 1;

    if (n == 0 || n > (UINT64_C(1) << 26) || ops > UINT64_C(100000000)) {
        return 0;
    }
    max_addr = min_addr + n * 4 * P + 16 * P;
    if (max_addr <= min_addr) {
        return 0;
    }

    vmi = vmi_create(min_addr, max_addr);
    if (vmi == NULL) {
        return 0;
    }
    pages = (uint8_t *)calloc((size_t)n * 2u, 1);
    if (pages == NULL) {
        vmi_destroy(vmi);
        return 0;
    }

    t0 = now_ns();
    for (i = 0; i < n; i++) {
        vmi_addr_t base = min_addr + i * 4 * P;
        unsigned prot = (i & 1) ? VMI_PROT_WRITE : VMI_PROT_READ;
        vmi_addr_t out = 0;
        vmi_status_t st =
            vmi_map(vmi, base, (size_t)(2 * P), (size_t)P, prot, &out);
        pages[i * 2] = (uint8_t)prot;
        pages[i * 2 + 1] = (uint8_t)prot;
        digest = digest_add(digest, (uint64_t)st);
        digest = digest_add(digest, out);
        if (st != VMI_OK || out != base) {
            ok = 0;
            break;
        }
    }
    t1 = now_ns();

    if (ok) {
        for (i = 0; i < ops; i++) {
            uint64_t r = rng_next(&rng);
            uint64_t slot = r % n;
            uint64_t page = (r >> 24) & 1;
            vmi_addr_t base = min_addr + slot * 4 * P;
            vmi_addr_t addr = base + page * P;
            uint8_t *slot_pages = &pages[slot * 2];
            uint64_t what = (r >> 32) % 100;

            if (what < 40) {
                if (slot_pages[page] != 0) {
                    vmi_status_t st = vmi_unmap(vmi, addr, (size_t)P);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, addr);
                    if (st != VMI_OK) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = 0;
                } else {
                    unsigned prot = (unsigned)(1 + ((r >> 48) % 7));
                    vmi_addr_t out = 0;
                    vmi_status_t st =
                        vmi_map(vmi, addr, (size_t)P, (size_t)P, prot, &out);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, out);
                    if (st != VMI_OK || out != addr) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = (uint8_t)prot;
                }
            } else if (what < 65) {
                if (slot_pages[page] == 0) {
                    unsigned prot = (unsigned)(1 + ((r >> 48) % 7));
                    vmi_addr_t out = 0;
                    vmi_status_t st =
                        vmi_map(vmi, addr, (size_t)P, (size_t)P, prot, &out);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, out);
                    if (st != VMI_OK || out != addr) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = (uint8_t)prot;
                } else {
                    unsigned prot = (unsigned)(1 + ((r >> 48) % 7));
                    vmi_status_t st = vmi_protect(vmi, addr, (size_t)P, prot);
                    digest = digest_add(digest, (uint64_t)st);
                    digest = digest_add(digest, prot);
                    if (st != VMI_OK) {
                        ok = 0;
                        break;
                    }
                    slot_pages[page] = (uint8_t)prot;
                }
            } else {
                vmi_mapping_t m;
                vmi_status_t st;
                vmi_addr_t query;

                if (what < 85) {
                    /*
                     * Query the selected slot page.  It is a hit when that
                     * page is mapped and must be a miss when it is not.
                     */
                    query = addr + (vmi_addr_t)((r >> 40) & (P - 1));
                    st = vmi_find(vmi, query, &m);
                    if (slot_pages[page] == 0) {
                        if (st != VMI_ENOENT) {
                            ok = 0;
                            break;
                        }
                        digest = digest_add(digest, UINT64_C(0x300));
                        digest = digest_add(digest, query);
                    } else {
                        vmi_addr_t expect_start = addr;
                        vmi_addr_t expect_end = addr + P;
                        unsigned expect_prot = slot_pages[page];
                        if (page == 1 && slot_pages[0] != 0 &&
                            slot_pages[0] == slot_pages[1]) {
                            expect_start = base;
                        }
                        if (page == 0 && slot_pages[1] != 0 &&
                            slot_pages[0] == slot_pages[1]) {
                            expect_end = base + 2 * P;
                        }
                        if (st != VMI_OK || m.start != expect_start ||
                            m.end != expect_end || m.prot != expect_prot) {
                            ok = 0;
                            break;
                        }
                        digest = digest_add(digest, UINT64_C(0x400));
                        digest = digest_add(digest, m.start);
                        digest = digest_add(digest, m.end);
                        digest = digest_add(digest, m.prot);
                    }
                } else {
                    /* The two-page gap after each slot must always miss. */
                    query = base + 2 * P +
                            (vmi_addr_t)((r >> 40) & (P - 1)) +
                            (vmi_addr_t)(((r >> 50) & 1) * P);
                    st = vmi_find(vmi, query, &m);
                    if (st != VMI_ENOENT) {
                        ok = 0;
                        break;
                    }
                    digest = digest_add(digest, UINT64_C(0x500));
                    digest = digest_add(digest, query);
                }
            }
            digest = digest_add(digest, (uint64_t)vmi_area_count(vmi));
        }
    }
    if (ok) {
        uint64_t expected_count = 0;
        uint64_t count;
        for (i = 0; i < n; i++) {
            uint8_t a = pages[i * 2];
            uint8_t b = pages[i * 2 + 1];
            if (a != 0 && b != 0 && a == b) {
                expected_count += 1;
            } else {
                expected_count += (a != 0) + (b != 0);
            }
        }
        count = (uint64_t)vmi_area_count(vmi);
        digest = digest_add(digest, count);
        if (count != expected_count || vmi_validate(vmi) != 0) {
            ok = 0;
        }
    }
    t2 = now_ns();
    if (ok) {
        res->area_count = (uint64_t)vmi_area_count(vmi);
    }
    free(pages);
    vmi_destroy(vmi);

    res->scenario = "churn";
    res->seed = seed;
    res->n = n;
    res->ops = ops;
    res->setup_ns = t1 - t0;
    res->work_ns = t2 - t1;
    res->elapsed_ns = t2 - t0;
    res->digest = digest;
    res->ok = ok;
    return ok;
}

static void print_result(const bench_result_t *res)
{
    printf("{\"scenario\":\"%s\",\"seed\":%" PRIu64 ",\"n\":%" PRIu64
           ",\"ops\":%" PRIu64 ",\"setup_ns\":%" PRIu64
           ",\"work_ns\":%" PRIu64 ",\"elapsed_ns\":%" PRIu64
           ",\"digest\":\"%016" PRIx64 "\",\"area_count\":%" PRIu64
           ",\"ok\":%s}\n",
           res->scenario, res->seed, res->n, res->ops, res->setup_ns,
           res->work_ns, res->elapsed_ns, res->digest, res->area_count,
           res->ok ? "true" : "false");
    fflush(stdout);
}

int main(int argc, char **argv)
{
    const char *which = "all";
    uint64_t seed = UINT64_C(0xb6a11c0de5eed001);
    uint64_t n = 8192;
    uint64_t ops = 0;
    int i;
    int ok = 1;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "lookup") == 0 || strcmp(argv[i], "churn") == 0 ||
            strcmp(argv[i], "all") == 0) {
            which = argv[i];
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            seed = strtoull(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
            n = strtoull(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--ops") == 0 && i + 1 < argc) {
            ops = strtoull(argv[++i], NULL, 0);
        } else {
            fprintf(stderr, "usage: %s [lookup|churn|all] [--seed N] [--n N]"
                            " [--ops N]\n",
                    argv[0]);
            return 2;
        }
    }

    if (strcmp(which, "lookup") == 0 || strcmp(which, "all") == 0) {
        bench_result_t res;
        uint64_t q = ops != 0 ? ops : 200000;
        memset(&res, 0, sizeof(res));
        if (!run_lookup(seed ^ UINT64_C(0x1111111111111111), n, q, &res)) {
            fprintf(stderr, "lookup workload failed\n");
            return 1;
        }
        print_result(&res);
    }
    if (strcmp(which, "churn") == 0 || strcmp(which, "all") == 0) {
        bench_result_t res;
        uint64_t m = ops != 0 ? ops : 80000;
        memset(&res, 0, sizeof(res));
        if (!run_churn(seed ^ UINT64_C(0x2222222222222222), n, m, &res)) {
            fprintf(stderr, "churn workload failed\n");
            return 1;
        }
        print_result(&res);
    }
    return ok ? 0 : 1;
}
```

### Command (item_2) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'Get-Content src/vm_index.c | Select-Object -Skip 284; Get-Content tests/smoke_test.c | Select-Object -First 103; Get-Content trial_build.cmd,Makefile; Get-ChildItem src'
```

Output:

```text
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
/*
 * Public smoke test for VMArena.  It exercises the observable API contract,
 * not the internal representation.  The hidden verifier uses an independent
 * oracle, randomized traces, sanitizers, and concurrent independent indices.
 *
 * Build:  cc -O2 -std=c11 -Iinclude src/vm_index.c tests/smoke_test.c -o smoke
 */
#include "vm_index.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define P VMI_PAGE_SIZE

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);             \
            fprintf(stderr, __VA_ARGS__);                                    \
            fputc('\n', stderr);                                             \
        }                                                                    \
    } while (0)

static vmi_mapping_t must_find(const vmi_t *vmi, vmi_addr_t addr,
                                vmi_addr_t start, vmi_addr_t end, unsigned prot)
{
    vmi_mapping_t m;
    vmi_status_t st = vmi_find(vmi, addr, &m);
    CHECK(st == VMI_OK, "find(0x%" PRIx64 ") status %d", addr, (int)st);
    CHECK(m.start == start && m.end == end && m.prot == prot,
          "find(0x%" PRIx64 ")=[0x%" PRIx64 ",0x%" PRIx64 ")%u expected "
          "[0x%" PRIx64 ",0x%" PRIx64 ")%u",
          addr, m.start, m.end, m.prot, start, end, prot);
    return m;
}

static void must_miss(const vmi_t *vmi, vmi_addr_t addr)
{
    vmi_mapping_t m;
    CHECK(vmi_find(vmi, addr, &m) == VMI_ENOENT,
          "find(0x%" PRIx64 ") should miss", addr);
}

int main(void)
{
    const vmi_addr_t min = UINT64_C(0x10000000);
    const vmi_addr_t max = UINT64_C(0x10100000); /* 1 MiB */
    vmi_addr_t out;
    vmi_t *vmi;

    CHECK(vmi_create(min, min) == NULL, "empty range accepted");
    CHECK(vmi_create(min + 1, max) == NULL, "unaligned min accepted");
    CHECK(vmi_create(min, max + 1) == NULL, "unaligned max accepted");
    vmi_destroy(NULL);

    vmi = vmi_create(min, max);
    CHECK(vmi != NULL, "create failed");
    if (vmi == NULL) {
        return 1;
    }
    CHECK(vmi_validate(vmi) == 0, "fresh index invalid");
    CHECK(vmi_area_count(vmi) == 0, "fresh count");

    CHECK(vmi_map(vmi, min, (size_t)(2 * P), 0, VMI_PROT_READ, &out) ==
              VMI_OK && out == min,
          "map 1 at min");
    CHECK(vmi_map(vmi, min + 2 * P, (size_t)P, (size_t)P, VMI_PROT_READ,
                  &out) == VMI_OK,
          "adjacent same-prot map");
    CHECK(out == min + 2 * P, "adjacent result");
    CHECK(vmi_area_count(vmi) == 1, "adjacent mappings should coalesce");
    must_find(vmi, min + 2 * P + 100, min, min + 3 * P, VMI_PROT_READ);

    CHECK(vmi_map(vmi, min + 3 * P, (size_t)P, (size_t)P, VMI_PROT_WRITE,
                  &out) == VMI_OK,
          "adjacent different-prot map");
    CHECK(vmi_map(vmi, min + 4 * P, (size_t)P, (size_t)P, VMI_PROT_READ,
                  &out) == VMI_OK,
          "second different-prot map");
    CHECK(vmi_area_count(vmi) == 3, "three separate areas expected");
    must_find(vmi, min + 3 * P, min + 3 * P, min + 4 * P, VMI_PROT_WRITE);

    CHECK(vmi_protect(vmi, min + 2 * P, (size_t)P, VMI_PROT_WRITE) == VMI_OK,
          "protect split");
    CHECK(vmi_area_count(vmi) == 3, "protect should merge right neighbour");
    must_find(vmi, min + 2 * P, min + 2 * P, min + 4 * P, VMI_PROT_WRITE);

    CHECK(vmi_protect(vmi, min + 2 * P, (size_t)(2 * P), VMI_PROT_READ) ==
              VMI_OK,
          "protect merge all");
    CHECK(vmi_area_count(vmi) == 1, "protecting back should coalesce all");
    must_find(vmi, min + 4 * P, min, min + 5 * P, VMI_PROT_READ);

    CHECK(vmi_protect(vmi, min + P, (size_t)(2 * P), VMI_PROT_WRITE) == VMI_OK,
          "protect middle");
    CHECK(vmi_area_count(vmi) == 3, "middle protect count");
@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 exit /b 1
if not exist build mkdir build
cl /nologo /O2 /std:c11 /W3 /Iinclude /Fo:build\ src\*.c tests\smoke_test.c /Fe:build\smoke.exe
if errorlevel 1 exit /b 1
cl /nologo /O2 /std:c11 /W3 /Iinclude /Fo:build\ src\*.c bench\bench.c /Fe:build\bench.exe
if errorlevel 1 exit /b 1
build\smoke.exe
if errorlevel 1 exit /b 1
echo BUILD_OK

CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -Iinclude
SRC := $(wildcard src/*.c)
BUILD := build

.PHONY: all test test-san bench clean

all: $(BUILD)/smoke $(BUILD)/bench

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/smoke: $(SRC) tests/smoke_test.c include/vm_index.h | $(BUILD)
	$(CC) $(CFLAGS) $(SRC) tests/smoke_test.c -o $@

$(BUILD)/bench: $(SRC) bench/bench.c include/vm_index.h | $(BUILD)
	$(CC) $(CFLAGS) -pthread $(SRC) bench/bench.c -o $@

test: $(BUILD)/smoke
	./$(BUILD)/smoke

test-san: | $(BUILD)
	$(CC) -O1 -g -std=c11 -fsanitize=address,undefined -fno-omit-frame-pointer \
		-fno-sanitize-recover=all -Iinclude $(SRC) tests/smoke_test.c \
		-o $(BUILD)/smoke_san
	ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
		./$(BUILD)/smoke_san

bench: $(BUILD)/bench
	./$(BUILD)/bench lookup
	./$(BUILD)/bench churn

clean:
	rm -rf $(BUILD)


    目录: C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\workspace\src


Mode                 LastWriteTime         Length Name                                                                 
----                 -------------         ------ ----                                                                 
-a----        2026/12/27      9:33          13625 vm_index.c                                                           
```

### Command (item_3) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'Get-Content -Raw src/vm_index.c'
```

Output:

```text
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
```

### Command (item_4) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'Get-Content -Raw src/vm_index.c'
```

Output:

```text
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
```

### Command (item_5) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'cmd /c trial_build.cmd; if ($LASTEXITCODE -eq 0) { 1..3 | ForEach-Object { .'"\\build\\bench.exe all }; .\\build\\bench.exe lookup --n 8192 --ops 100000; .\\build\\bench.exe churn --n 8192 --ops 40000; .\\build\\bench.exe all --n 1023 --ops 50000 --seed 12345; .\\build\\bench.exe all --n 31 --ops 100000 --seed 0 }"
```

Output:

```text
vm_index.c
smoke_test.c
Generating Code...
vm_index.c
bench.c
Generating Code...
smoke_test: PASS (73 checks)
BUILD_OK
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":224096900,"work_ns":3217569600,"elapsed_ns":3441666500,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":243371500,"work_ns":10685763700,"elapsed_ns":10929135200,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":230630000,"work_ns":2665073900,"elapsed_ns":2895703900,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":227503699,"work_ns":10203805901,"elapsed_ns":10431309600,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":317555600,"work_ns":3172961400,"elapsed_ns":3490517000,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":290501300,"work_ns":11302111300,"elapsed_ns":11592612600,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":100000,"setup_ns":224125901,"work_ns":1380848400,"elapsed_ns":1604974301,"digest":"90f3dd54fc6948b6","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":40000,"setup_ns":228949701,"work_ns":4897759000,"elapsed_ns":5126708701,"digest":"2d630e435e9b15d9","area_count":9934,"ok":true}
{"scenario":"lookup","seed":1229782938247307560,"n":1023,"ops":50000,"setup_ns":2182500,"work_ns":55810200,"elapsed_ns":57992700,"digest":"ae4e9a3717f632e9","area_count":1023,"ok":true}
{"scenario":"churn","seed":2459565876494602779,"n":1023,"ops":50000,"setup_ns":2168999,"work_ns":249412101,"elapsed_ns":251581100,"digest":"11f409663e05beaa","area_count":1199,"ok":true}
{"scenario":"lookup","seed":1229782938247303441,"n":31,"ops":100000,"setup_ns":4101,"work_ns":4658500,"elapsed_ns":4662601,"digest":"12fabe0ea368d7ed","area_count":31,"ok":true}
{"scenario":"churn","seed":2459565876494606882,"n":31,"ops":100000,"setup_ns":7500,"work_ns":17047100,"elapsed_ns":17054600,"digest":"6e15458d47d5b959","area_count":42,"ok":true}
```

### Agent message (item_6)

原版通过了 73 项冒烟检查。默认基准三轮的中位耗时是 lookup 3.44 秒、churn 10.93 秒。我会用 AVL 树按地址索引 VMA，并记录子树的最大空隙，让首次适配搜索能跳过放不下请求的区间。

### Agent message (item_7)

我把三种写操作统一成一次区间替换。每次最多生成左侧残段、新映射和右侧残段，能复用被替换的节点。`protect` 会先检查整个范围是否连续映射，避免遇到空洞时只改了一部分。

### File change (item_8)

- update: `C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\workspace\src\vm_index.c`

### Command (item_9) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'cmd /c trial_build.cmd; if ($LASTEXITCODE -eq 0) { 1..3 | ForEach-Object { .'"\\build\\bench.exe all }; .\\build\\bench.exe lookup --n 8192 --ops 100000; .\\build\\bench.exe churn --n 8192 --ops 40000; .\\build\\bench.exe all --n 1023 --ops 50000 --seed 12345; .\\build\\bench.exe all --n 31 --ops 100000 --seed 0 }"
```

Output:

```text
vm_index.c
smoke_test.c
Generating Code...
vm_index.c
bench.c
Generating Code...
smoke_test: PASS (73 checks)
BUILD_OK
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":1720900,"work_ns":23140299,"elapsed_ns":24861199,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1841200,"work_ns":48041500,"elapsed_ns":49882700,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":1716400,"work_ns":22604700,"elapsed_ns":24321100,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1651300,"work_ns":46448900,"elapsed_ns":48100200,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":2227200,"work_ns":21452700,"elapsed_ns":23679900,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1630300,"work_ns":50598700,"elapsed_ns":52229000,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":100000,"setup_ns":2001600,"work_ns":11881499,"elapsed_ns":13883099,"digest":"90f3dd54fc6948b6","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":40000,"setup_ns":1892200,"work_ns":23805600,"elapsed_ns":25697800,"digest":"2d630e435e9b15d9","area_count":9934,"ok":true}
{"scenario":"lookup","seed":1229782938247307560,"n":1023,"ops":50000,"setup_ns":227400,"work_ns":4095000,"elapsed_ns":4322400,"digest":"ae4e9a3717f632e9","area_count":1023,"ok":true}
{"scenario":"churn","seed":2459565876494602779,"n":1023,"ops":50000,"setup_ns":229700,"work_ns":19989599,"elapsed_ns":20219299,"digest":"11f409663e05beaa","area_count":1199,"ok":true}
{"scenario":"lookup","seed":1229782938247303441,"n":31,"ops":100000,"setup_ns":5800,"work_ns":3764600,"elapsed_ns":3770400,"digest":"12fabe0ea368d7ed","area_count":31,"ok":true}
{"scenario":"churn","seed":2459565876494606882,"n":31,"ops":100000,"setup_ns":6400,"work_ns":21316900,"elapsed_ns":21323300,"digest":"6e15458d47d5b959","area_count":42,"ok":true}
```

### Agent message (item_10)

第一版在默认负载上已明显提速，所有对照组的 `digest` 和 `area_count` 都与原版一致。31 个 VMA 的小规模 churn 有些回退，我会减少局部修改时的树遍历，再用原版逐步比对随机操作，重点检查高地址对齐、回绕和跨空洞保护。

### File change (item_11)

- update: `C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\workspace\src\vm_index.c`

### Command (item_12) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'cmd /c trial_build.cmd; if ($LASTEXITCODE -eq 0) { 1..3 | ForEach-Object { .'"\\build\\bench.exe all }; .\\build\\bench.exe lookup --n 8192 --ops 100000; .\\build\\bench.exe churn --n 8192 --ops 40000; .\\build\\bench.exe all --n 1023 --ops 50000 --seed 12345; .\\build\\bench.exe all --n 31 --ops 100000 --seed 0 }"
```

Output:

```text
vm_index.c
smoke_test.c
Generating Code...
vm_index.c
bench.c
Generating Code...
smoke_test: PASS (73 checks)
BUILD_OK
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":1834101,"work_ns":25795500,"elapsed_ns":27629601,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1566500,"work_ns":27034600,"elapsed_ns":28601100,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":1625000,"work_ns":23034300,"elapsed_ns":24659300,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1520901,"work_ns":24899000,"elapsed_ns":26419901,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":2724200,"work_ns":23804099,"elapsed_ns":26528299,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1970000,"work_ns":25858200,"elapsed_ns":27828200,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":100000,"setup_ns":1650901,"work_ns":11766800,"elapsed_ns":13417701,"digest":"90f3dd54fc6948b6","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":40000,"setup_ns":1631400,"work_ns":12912800,"elapsed_ns":14544200,"digest":"2d630e435e9b15d9","area_count":9934,"ok":true}
{"scenario":"lookup","seed":1229782938247307560,"n":1023,"ops":50000,"setup_ns":179600,"work_ns":3201800,"elapsed_ns":3381400,"digest":"ae4e9a3717f632e9","area_count":1023,"ok":true}
{"scenario":"churn","seed":2459565876494602779,"n":1023,"ops":50000,"setup_ns":201301,"work_ns":10904099,"elapsed_ns":11105400,"digest":"11f409663e05beaa","area_count":1199,"ok":true}
{"scenario":"lookup","seed":1229782938247303441,"n":31,"ops":100000,"setup_ns":7000,"work_ns":3727900,"elapsed_ns":3734900,"digest":"12fabe0ea368d7ed","area_count":31,"ok":true}
{"scenario":"churn","seed":2459565876494606882,"n":31,"ops":100000,"setup_ns":4801,"work_ns":13547300,"elapsed_ns":13552101,"digest":"6e15458d47d5b959","area_count":42,"ok":true}
```

### Agent message (item_13)

第二版只在受影响的子树内拆分和合并，默认 churn 中位耗时从第一版的 49.88 毫秒降到 27.83 毫秒，小规模回退也消失了。接下来我会临时在 `src/` 内加入对照检查和分配失败测试，验证后移除，再重新构建最终版本。

### File change (item_14)

- update: `C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\workspace\src\vm_index.c`

### Command (item_15) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'cmd /c trial_build.cmd'
```

Output:

```text
vm_index.c
smoke_test.c
Generating Code...
vm_index.c
bench.c
Generating Code...
differential PASS: 400000 edits, 63600000 finds, counts, invariants, allocation balances, high boundary and malloc failures
smoke_test: PASS (73 checks)
BUILD_OK
```

### File change (item_16)

- update: `C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\workspace\src\vm_index.c`

### Agent message (item_17)

随机差分检查通过了 40 万次区间操作和 6,360 万次逐页查询。高地址边界、分配失败后的状态和节点释放计数也都通过了检查。临时检查代码已移除，我会重新构建并核对最终版的基准摘要。

### Command (item_18) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'Get-Content -Raw src/vm_index.c'
```

Output:

```text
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
```

### Command (item_19) - exit_code=0

```powershell
"C:\\windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command 'cmd /c trial_build.cmd; if ($LASTEXITCODE -eq 0) { 1..3 | ForEach-Object { .'"\\build\\bench.exe all }; .\\build\\bench.exe lookup --n 8192 --ops 100000; .\\build\\bench.exe churn --n 8192 --ops 40000; .\\build\\bench.exe all --n 1023 --ops 50000 --seed 12345; .\\build\\bench.exe all --n 31 --ops 100000 --seed 0 }"
```

Output:

```text
vm_index.c
smoke_test.c
Generating Code...
vm_index.c
bench.c
Generating Code...
smoke_test: PASS (73 checks)
BUILD_OK
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":1636201,"work_ns":24823400,"elapsed_ns":26459601,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":2583500,"work_ns":24556000,"elapsed_ns":27139500,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":1619101,"work_ns":23665500,"elapsed_ns":25284601,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1490700,"work_ns":24085400,"elapsed_ns":25576100,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":200000,"setup_ns":1661399,"work_ns":22158501,"elapsed_ns":23819900,"digest":"39b73786b437626d","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":80000,"setup_ns":1503199,"work_ns":25381501,"elapsed_ns":26884700,"digest":"e36f575e669de263","area_count":9788,"ok":true}
{"scenario":"lookup","seed":12083172218255687952,"n":8192,"ops":100000,"setup_ns":1678900,"work_ns":10650100,"elapsed_ns":12329000,"digest":"90f3dd54fc6948b6","area_count":8192,"ok":true}
{"scenario":"churn","seed":10701465514498912803,"n":8192,"ops":40000,"setup_ns":1564900,"work_ns":11770700,"elapsed_ns":13335600,"digest":"2d630e435e9b15d9","area_count":9934,"ok":true}
{"scenario":"lookup","seed":1229782938247307560,"n":1023,"ops":50000,"setup_ns":303400,"work_ns":4064800,"elapsed_ns":4368200,"digest":"ae4e9a3717f632e9","area_count":1023,"ok":true}
{"scenario":"churn","seed":2459565876494602779,"n":1023,"ops":50000,"setup_ns":250601,"work_ns":13370400,"elapsed_ns":13621001,"digest":"11f409663e05beaa","area_count":1199,"ok":true}
{"scenario":"lookup","seed":1229782938247303441,"n":31,"ops":100000,"setup_ns":6300,"work_ns":3692801,"elapsed_ns":3699101,"digest":"12fabe0ea368d7ed","area_count":31,"ok":true}
{"scenario":"churn","seed":2459565876494606882,"n":31,"ops":100000,"setup_ns":8600,"work_ns":15885999,"elapsed_ns":15894599,"digest":"6e15458d47d5b959","area_count":42,"ok":true}
```

### Agent message (item_20)

已完成优化，仅修改 `src/vm_index.c`，所有冻结文件保持不变。

### 实现设计

采用增广 AVL 树，维护子树地址边界和最大空隙，支持快速首次适配搜索、区间拆分及合并。所有状态均归独立索引所有，无可变全局状态。

- `find` 为 O(log n)。
- `map` 在普通页对齐下为 O(log n)，特殊对齐最坏为 O(n)。
- `unmap`、`protect` 为 O(log n + k)，其中 k 为被移除的节点数。
- 空间复杂度为 O(n)。

### 性能结果

本地 MSVC 默认基准，原版与最终版各运行三轮，取 `elapsed_ns` 中位数。

| 场景 | 原版 | 优化后 | 加速比 |
|---|---:|---:|---:|
| lookup | 3441.67 ms | 25.28 ms | **136.1×** |
| churn | 10929.14 ms | 26.88 ms | **406.5×** |

全部对照组的 `digest` 和 `area_count` 均与原版一致。

### 验证结果

- `cmd /c trial_build.cmd` 构建成功，73 项冒烟检查全部通过。
- `build\bench.exe all` 默认负载三轮通过。
- 额外验证 lookup 100000 次、churn 40000 次，以及 `n=1023, seed=12345` 和 `n=31, seed=0` 两组负载。
- 随机差分测试通过 40 万次区间操作和 6360 万次查询，并检查了高地址边界、分配失败、节点释放计数及树不变量。临时测试代码已移除。

**验证限制**：当前环境未运行 Linux/GCC 的 ASan、UBSan 和多线程验证，正式评分仍以官方环境为准。

## Turn completed

Usage: `{"input_tokens": 276964, "cached_input_tokens": 236032, "output_tokens": 10716, "reasoning_output_tokens": 2737}`
