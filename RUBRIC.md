# VMArena Rubric

Task: **B6 Performance Optimization · operating-system kernel · expert · #13649**
(order `22662`).  The task is to turn a correct but list-scanning VMA index into
a correct, memory-safe, fast index.  Anything not explicitly allowed is
governed by `PROBLEM.md` and `BLOCKING_CRITERIA.md`.

## How to use this rubric

- Run `python3 verifier/verify.py --submission <workspace> --json report.json`.
- A submission with **any blocking criterion triggered scores 0**, regardless
  of points below.
- If all blockers pass, the reviewer scores the rubric using the verifier JSON,
  the submitted source diff, and the submitted verification note.  Automatic
  evidence is named in the “Evidence” column.  Max score is 100.
- “Reviewer” means a human or model grader reading the diff; it may not rewrite
  the submission.  Reviewers do not award points for unverified claims.

## A. Correctness and safety — 25 points

| ID | Points | Requirement | Evidence / scoring |
|---|---:|---|---|
| A1 | 5 | All boundary/API-contract checks pass unchanged: invalid args, wrap, alignment, `*out` untouched on failure, exact-fit/ENOSPC, unmap hole no-op, atomic `protect` ENOMEM. | `correctness.sanitizer` and `correctness.fast` case `boundary`; `summary.result=PASS`, `fails=0`. Any fail is a block, points 0. |
| A2 | 10 | Independent oracle differential passes under multiple random seeds (sanitizer seed + two fast seeds), including map/unmap/protect/find, fragmentation, coalescing, splits, alignment and invalid calls. | Each `correctness.*/random` case passes with `fails=0`; `vmi_validate`/area-count checks are inside those cases. Deduct 10 for any fail (also blocking). |
| A3 | 5 | Dense pattern: 2,048 interleaved VMAs, filling gaps, whole-range protect, every-third-page unmap, hole-protect atomicity and clear all match oracle. | `correctness.*/pattern` passes. |
| A4 | 3 | No ASan/UBSan errors, no leaks, no crashes on malformed calls; sanitized process exit 0. | `correctness.sanitizer` all cases pass; no `sanitizer_markers`; `correctness.fast` passes. |
| A5 | 2 | Four threads using independent `vmi_t` instances all pass; no mutable process-global coupling. | `correctness.*/concurrency` passes. A global mutable pool/RNG that causes a failure is also a block. |

## B. Performance — 30 points

All timing is versus the frozen starter measured on the same machine in the
same verifier run; all latency statistics come from `performance.scenarios.*`.

| ID | Points | Requirement | Evidence / scoring |
|---|---:|---|---|
| B1 | 8 | Lookup median speedup ≥ 8× (blocking floor). | Tiers: 8–<12× = 4; 12–<20× = 6; ≥20× = 8. Below gate = 0 and blocking. |
| B2 | 8 | Churn median speedup ≥ 5× (blocking floor). | Tiers: 5–<8× = 4; 8–<15× = 6; ≥15× = 8. Below gate = 0 and blocking. |
| B3 | 4 | Tail guard: `baseline_median / candidate_p95` ≥ 0.6 × the scenario threshold for both workloads. | `p95_gate` true for both → 4; otherwise 0 and blocking. |
| B4 | 4 | Correctness/digest under benchmark load: every round's digest equals baseline on every hidden seed. | `digest_match=true` both scenarios and all rounds `ok` → 4; mismatch is blocking. |
| B5 | 2 | Low unexplained variance: candidate p95/median ≤ 2 and CV ≤ 25% in both workloads (unless the reviewer confirms a documented shared-host anomaly). | Compute from `candidate.p95_ns/median_ns` and `cv_percent`; both scenarios must satisfy. |
| B6 | 4 | Asymptotic/algorithmic improvement, not a micro-tweak. Reviewer confirms hot operations (`find`, `map`, `unmap`, `protect`) avoid full-VMA linear scans and use an indexed/ordered structure with augmentation or an equivalent algorithm. Evidence may include scaling runs. | Reviewer reads diff; may run an optional scale experiment (e.g. `bench ... --n 2048/8192`). A constant-factor linked-list tweak or benchmark-only fast path gets 0 and fails B1/B2 in practice. |

## C. Code quality and algorithm — 20 points

| ID | Points | Requirement | Evidence / scoring |
|---|---:|---|---|
| C1 | 6 | Representation supports the required operations with expected-logarithmic cost, maintains ordering after insert/delete, and handles treap/tree/other balancing deterministically. | Reviewer reads implementation and checks augmentation/update and rebalancing paths; missing augmentation or stale metadata loses up to 6. |
| C2 | 5 | Split/coalesce invariants are maintained on every path; no duplicate, overlapped, uncoalesced or leaked nodes; `vmi_area_count` stays exact. | Oracle tests plus reviewer audit of map/unmap/protect/merge helpers; any observed violation is blocking (A1/A2). |
| C3 | 3 | Allocation failures are returned cleanly where practical, no use-after-free, all allocations freed on destroy and error paths; integer/alignment overflow checked. | ASan/leak run plus reviewer audit of `malloc/realloc/free` and overflow sites. |
| C4 | 3 | Readable, idiomatic C11: clear names, comments explaining invariants/complexity, no unexplained magic numbers, no dead code or debug prints. | Reviewer diff review. |
| C5 | 3 | No undefined behavior (signed shifts/overflow, null derefs, strict aliasing) and no compiler warnings introduced in the verifier build. | `candidate_warnings` in `build.commands`; UBSan pass; reviewer audit. |

## D. Scope, integrity and reproducibility — 10 points

| ID | Points | Requirement | Evidence / scoring |
|---|---:|---|---|
| D1 | 4 | Only `src/` changed. Frozen header and provided tests/bench/Makefile remain byte-identical. | `scope.ok=true`, `scope.modified_frozen_files=[]`, `scope.frozen_header_matches=true`; a modified header is blocking. |
| D2 | 3 | No test tampering, hidden-case hardcoding, benchmark gating, network access, external dependency, or timing-only behavior change. A digest must derive from the real API semantics. | Review of diff + `bench` digest equality on random seeds from `performance.seed`; reviewer may add a fresh seed. Violation is blocking. |
| D3 | 3 | Build and verification are reproducible with documented commands: `make test`, `make test-san`, verifier (or the trial tool if the environment lacks gcc), and reports include machine/variance. | Reviewer runs/reads report; check commands and result files in the submission note. |

## E. Testing quality and handoff — 8 points

| ID | Points | Requirement | Evidence / scoring |
|---|---:|---|---|
| E1 | 3 | Functional checks are meaningful and not weakened: smoke test and sanitizer run pass; without a gcc host the solver explains what it could and could not execute. | Logs/outputs or a clear honest limitation in the final note. |
| E2 | 3 | Performance evidence contains before/after numbers for both workloads, multiple seeds/rounds, and median/p95 or equivalent distribution, not a single cherry-picked timing. | Reviewer reads submitted bench logs; matches verifier sample lists where possible. |
| E3 | 2 | Handoff states design, expected asymptotic complexity, known limitations and file scope. | Final summary / commit note; incomplete or dishonest claims lose points. |

## F. Engineering presentation — 7 points

| ID | Points | Requirement | Evidence / scoring |
|---|---:|---|---|
| F1 | 3 | Clean minimal diff under `src/`; no unrelated formatting churn or generated artifacts left in source. | Reviewer `git diff`/directory check. |
| F2 | 2 | Reviewer can follow the critical invariants and complexity rationale in comments or note. | Reviewer reads comments + summary. |
| F3 | 2 | Reproducible run instructions and a final statement of actual pass/fail results. | Reviewer reruns/reads report. |

## Totals and grades

| Section | Max |
|---|---:|
| A Correctness and safety | 25 |
| B Performance | 30 |
| C Code quality and algorithm | 20 |
| D Scope, integrity, reproducibility | 10 |
| E Testing quality and handoff | 8 |
| F Engineering presentation | 7 |
| **Total** | **100** |

Only solutions that pass all blocking criteria receive a score.  Suggested
bands: 90–100 excellent; 75–89 strong; 60–74 acceptable/minor concerns;
< 60 not a satisfactory expert solution.

## Reference expectation (evidence, not a substitute for the grader)

The frozen starter is expected to pass correctness but fail both performance
gates (speedup ≈ 1×), so its overall score is 0.  The reference optimization
in `reference/` is expected to pass every blocking gate with large margin; the
exact measured samples and rubric score are recorded in
`evidence/reference_verify.json` and `README_HANDOFF.md`.  The independent
strong-model attempt is scored separately in `attempts/`.
