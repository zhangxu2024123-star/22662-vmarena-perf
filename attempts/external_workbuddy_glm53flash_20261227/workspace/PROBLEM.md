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
