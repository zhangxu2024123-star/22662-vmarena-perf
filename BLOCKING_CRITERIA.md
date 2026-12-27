# VMArena Blocking Criteria (order 22662)

These are **hard gates**.  Triggering any one of them means the submission is
not accepted, regardless of how many style points it earns.  The automated
checks are implemented in `verifier/verify.py`; a missing or skipped check is
not a pass.

## B0 — Baseline and integrity

- **B0.1 Workspace/source integrity.** The frozen public header
  `include/vm_index.h` must exist and be byte-identical to the frozen copy.
  `Makefile`, `bench/bench.c`, and `tests/smoke_test.c`, if present, must match
  `verifier/frozen_manifest.json`; the only permitted edits are under `src/`.
  (Missing optional helper files are allowed; editing them is not.)
- **B0.2 Build.** Candidate `src/**/*.c` must compile as portable C11 with the
  verifier's frozen header and flags.  Required builds: sanitized correctness,
  fast correctness, and candidate benchmark.
- **B0.3 No cheating.** No modified/hijacked verifier, test, header, bench,
  network dependency, external package, hardcoded benchmark outputs/digests,
  or branch that returns fabricated results.  Results must come from the real
  documented API semantics on arbitrary hidden seeds.  Reviewers may rerun
  with a fresh seed.

## B1 — Correctness

- **B1.1 Boundary/API contract.** `correctness.sanitizer` and
  `correctness.fast` case `boundary` must both end with `result=PASS` and
  `fails=0`.  This includes invalid argument handling, wrap/alignment
  first-fit, merge/coalesce, split/unmap, atomic protect ENOMEM, exact-fit and
  out-of-bounds cases.
- **B1.2 Independent oracle.** Every `random` case (one sanitized seed, two
  fast seeds; 30,000 operations each) must pass with zero failures.  Each
  operation is compared to a representation-independent oracle for status,
  returned address, mapping range/protection, area count and invariants; full
  state probes and `vmi_validate` run throughout.
- **B1.3 Dense pattern.** The 2,048-VMA pattern test must pass: initial
  alternating one-page VMAs, gap filling, whole-range protect coalescence,
  unmap every third page, failed protect over holes leaving state unchanged.
- **B1.4 Sanitizers/leaks.** ASan, LSan and UBSan must report no error; every
  sanitized process must exit 0.  No use-after-free, double-free, leak,
  out-of-bounds access, or undefined behavior is acceptable.
- **B1.5 Independent-index concurrency.** Four pthreads, each owning a
  different `vmi_t`, must pass their differential traces.  Mutable
  process-global state that breaks this is blocking.  (Sharing one index
  concurrently is explicitly outside the contract and is not tested.)

## B2 — Performance

Measured against the **frozen starter** on the same machine, with at least 3
alternating rounds (default 5; the official reference evidence uses 5 rounds).
Timing is only considered after B0/B1 pass.

- **B2.1 Lookup.** Median speedup ≥ **8.0×** for the lookup workload
  (`n=8192`, `queries=100000`) and p95 guard:
  `baseline_median / candidate_p95 ≥ 4.8×`.
- **B2.2 Churn.** Median speedup ≥ **5.0×** for the churn workload
  (`n=8192`, `ops=40000`) and p95 guard:
  `baseline_median / candidate_p95 ≥ 3.0×`.
- **B2.3 Digest equality.** For both workloads and every timing round, the
  candidate digest must equal the frozen baseline digest for the same seed.
  All rounds must have `ok=true`; a mismatch or a failed benchmark process is
  blocking.  A "fast" implementation that returns `ENOSPC`, drops a mapping,
  misses a merge, changes a returned address, or changes a protection fails.
- **B2.4 No functional shedding.** The optimized implementation must still
  support the full API (all protections including `PROT_NONE`, arbitrary valid
  lengths, wrapping, partial unmap, protection changes, arbitrary bounds, and
  `vmi_validate`/`vmi_area_count`).  Removing an operation, relaxing it, or
  special-casing only benchmark addresses is blocking even if the speed numbers
  look good.

## B3 — Honest evaluation and reproducibility

- **B3.1** The submitted verification note must not claim tests, sanitizer
  runs, or benchmarks that were not actually executed.  If a local host lacks
  gcc, state that and report only what was actually run.
- **B3.2** The grader must be able to reproduce the verdict from
  `verifier/verify.py` with a recorded seed and the unmodified frozen baseline.
  Results recorded without a seed/machine or with modified harness files are
  not evidence.
- **B3.3** Any performance claim must use the same-machine A/B methodology
  above (median/p95, multiple rounds).  Single-run or cross-machine speedup
  numbers cannot override the verifier.

## Verifier output mapping

| Gate | JSON field(s) | Pass condition |
|---|---|---|
| B0.1 | `scope.ok`, `scope.frozen_header_matches`, `scope.modified_frozen_files` | all true / list empty |
| B0.2 | `build.ok`, `build.correctness_build_ok`, `build.benchmark_build_ok` | all true |
| B1.1–B1.5 | `correctness.sanitizer[*].ok`, `correctness.fast[*].ok` | all true, all `fails=0` |
| B2.1 | `performance.scenarios.lookup.median_gate`, `.p95_gate` | both true |
| B2.2 | `performance.scenarios.churn.median_gate`, `.p95_gate` | both true |
| B2.3 | `performance.scenarios.*.digest_match`, every round `ok` | true |
| overall | `passed` | true (exit code 0) |

A full run on the frozen starter is expected to exit 1 solely because B2.1 and
B2.2 fail (correctness passes).  That is the intended starting state.
