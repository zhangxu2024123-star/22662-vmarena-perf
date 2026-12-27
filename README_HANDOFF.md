# README / Handoff — VMArena, order 22662

**Order:** `[客户代发] B6 Performance Optimization·操作系统内核·专家·#13649` · order **22662** · budget **$113** · category backend.
**Delivery candidate:** version **v1.0**, built **2026-12-27**.
**Status:** complete local/VM benchmark deliverable, **not submitted by this
subagent**.  The main agent owns platform submission, buyer messaging, and any
further rework.  No ClawHunt/GitHub/Feishu calls, no token reads, no other
orders or memory files modified.

## TL;DR

- **Task:** optimize a correct but list-scanning user-space model of the kernel
  VMA (`mmap`/`munmap`/`mprotect`/page-fault) bookkeeping subsystem, preserving
  exact semantics, coalescing/splitting invariants, alignment/wraparound, atomic
  protect failure, leak-freedom, and independent-index concurrency.
- **Starter is a real performance defect:** sorted doubly-linked list; passes
  every correctness check but ~1× baseline.
- **Reference is an algorithmic rewrite:** two randomized treaps (VMAs and
  augmented free gaps); official verifier PASS at **56.32× lookup / 102.65×
  churn** median speedup (5 alternating rounds, same VM, seed 2026122701).
- **Verifier:** independent oracle + randomized 30k-op differential (multiple
  seeds) + dense 2,048-VMA pattern + 4-thread independent indices +
  ASan/UBSan/LSan + same-machine A/B benchmark with digests, medians, p95,
  variance, machine specs and JSON report.  Everything is executable.
- **Strong-model evidence:** a real independent **Codex CLI 0.142.1** run with
  the locally configured model alias **`gpt-6.3-astra`** also passes the
  verifier (73.46× lookup / 277.64× churn) and scores **100/100** by the rubric.
  This alias is not an independently verified public model version and is not
  claimed as one.  A separate external/user-side model trial may supplement it.
- **Clean solver-only package:** `../22662_solver_only/` and
  `../22662_solver_only_v1.zip` (16,359 B; sha256
  `9d8626cc057968b07fe24a90c99d2aec6cd397b075761ea616656726e07c7daa`) contain
  only public task + starter + public smoke/bench, **no verifier, oracle,
  reference, expected outputs, or answer**.

## File structure

```text
22662/
├── README_HANDOFF.md            ← this file
├── HANDOFF.md                   ← quick operator card
├── CHANGES.md                   ← v1.0 changelog and fixes
├── PROBLEM.md                   ← full task statement and contract
├── RUBRIC.md                    ← 100-point executable rubric
├── BLOCKING_CRITERIA.md         ← hard gates mapped to verifier fields
├── ENVIRONMENT.md               ← tested VM/container, commands, requirements
├── RIGHTS.md                    ← provenance + MIT license + trial disclosure
├── solution.patch               ← unified diff starter → reference src
├── starter/                     ← BROKEN-PERFORMANCE initial workspace
│   ├── Makefile, README.md
│   ├── include/vm_index.h       ← frozen API
│   ├── src/vm_index.c           ← correct linked-list implementation
│   ├── tests/smoke_test.c       ← 73 public checks
│   ├── bench/bench.c            ← public JSON digest benchmark
│   └── bench/README.md, tests/README.md
├── reference/                   ← full reference workspace (starter + optimized src)
│   ├── src/vm_index.c           ← two-treap reference optimization
│   ├── solution.patch, README.md
│   └── (same frozen files/tests/bench)
├── verifier/
│   ├── verify.py                ← executable correctness + performance verifier
│   ├── run_verifier.sh
│   ├── frozen_manifest.json     ← sha256 of frozen header/bench/smoke/Makefile
│   ├── baseline/include, baseline/src ← frozen starter
│   ├── tests/test_correctness.c ← independent oracle + 4 test suites
│   └── bench/bench.c            ← frozen benchmark driver
├── evidence/                    ← actual VM evidence (see below)
├── attempts/
│   └── codex_cli_0.142.1_gpt-6.3-astra/
│       ├── README.md, attempt_grade.json
│       ├── prompt.txt, final_message.md, transcript.md
│       ├── codex_events.jsonl, codex_stderr.log, trial_times.txt
│       ├── patch.diff, submission_snapshot/ (solver output only)
│       └── trial_verify_report.json, trial_verify.log
└── environment/Dockerfile       ← Ubuntu 22.04 + build-essential + python3
```

Sibling (outside this folder): `b2_20261227/22662_solver_only/` and
`b2_20261227/22662_solver_only_v1.zip`.

## Tested environment

All formal evidence was run on one dedicated Ubuntu 22.04.3 x86-64 VM:
Linux 5.15.0-78-generic, **Intel Xeon E5-2673 v4 @ 2.30 GHz, 8 vCPU** (VMware
exposure, 1 thread/core), **15,988 MiB RAM**, gcc **11.4.0**, GNU Make 4.3,
Python 3.10.12.  Machine details: `evidence/MACHINE.txt`; the JSON reports also
embed them.  The authoring host is Windows and has no gcc; the provided
Dockerfile and VM instructions reproduce the official environment.  A Visual
Studio 2022 MSVC helper was used only for the local solver trial and is not
part of official verification.

Run commands:

```sh
# from this folder
python3 verifier/verify.py --submission reference --rounds 5 --seed 2026122701 \
  --json evidence/reference_verify.json
python3 verifier/verify.py --submission starter --rounds 5 --seed 2026122701 \
  --json evidence/starter_verify.json
# or verifier/run_verifier.sh starter|reference ...
```

A full run takes about a minute on the tested VM.  `--seed` reproduces the
random correctness/benchmark seed; each report records it.  Python stdlib only.
Exit 0 = PASSED=True; 1 = failed gate with partial report still written.

## Real measured results (not estimates)

### Official verifier: reference vs frozen starter, seed 2026122701, 5 rounds

| scenario | workload args | baseline median | reference median | median speedup | baseline median / reference p95 | gate |
|---|---:|---:|---:|---:|---:|---|
| lookup | n=8192, ops=100000 | 1483.64 ms | 26.34 ms | **56.32×** | **49.58×** | PASS |
| churn | n=8192, ops=40000 | 4871.90 ms | 47.46 ms | **102.65×** | **98.31×** | PASS |

Reference p95: 29.92 ms lookup, 49.56 ms churn. Reference CV: 7.73% and 4.36%.
Baseline CV: 20.71% (lookup; two slow outlier samples) and 2.76% (churn).  All
sample lists are preserved in `evidence/reference_verify.json` under
`performance.scenarios.*.baseline.samples_ns` / `candidate.samples_ns`.
The gate uses medians (robust to the VM outlier) and requires
`baseline_median/candidate_p95 ≥ 0.6× threshold` (lookup p95 guard 4.8×, churn
3.0×); both passed by wide margins, as did digest equality every round.
`starter_verify.json` shows the same-run baseline: correctness PASS,
performance **FAIL** with speedup 1.12× lookup / 0.98× churn (it is the same
list implementation as the frozen baseline), as intended.

### Correctness / safety (both starter and reference)

- ASan+UBSan+LeakSanitizer: boundary **255** checks; randomized differential
  **2,750,699** checks; dense pattern **88,098**; 4-thread independent-index
  **417,465**; all `fails=0`, no sanitizer markers, exit 0. (For the reference
  report; starter numbers differ only in random case check count.)
- Fast -O2 additional seeds: boundary 255; random 2,690,862 and 2,792,883;
  pattern 88,098; concurrency 416,058; all `fails=0`.
- Oracle is representation-independent (sorted array + explicit spec logic);
  it checks statuses, returned starts, exact ranges/protections, area counts,
  and full state periodically; `vmi_validate` runs after every random op.
- No compiler warnings (`candidate_warnings: []`); frozen header and manifest
  checks pass; only `src/` changed.
- Full detail: `evidence/reference_verify.json` and `evidence/README.md`.

### Direct default public-benchmark logs (separate from verifier)

`evidence/bench_baseline_default.jsonl` and `bench_reference_default.jsonl`
are raw JSON lines from `bench all` (default 200,000 lookup ops / 80,000 churn
ops, `taskset -c 0`, seed 2026122701 etc.):

- baseline: lookup **3321.84 ms**, churn **13501.55 ms**;
- reference over 3 seeds: lookup **45.87–48.51 ms**, churn **90.84–95.84 ms**
  (first seed ≈ 69× lookup, ≈146× churn);
- digests and area counts match baseline for each seed; `ok:true`.

Starter/reference smoke and sanitizer logs
(`evidence/*_smoke_and_san.log`) both show `smoke_test: PASS (73 checks)`.

## Rubric / scoring

`RUBRIC.md` defines **100 points** after all blocking gates pass:
A correctness/safety 25, B performance 30, C code quality/algorithm 20,
D scope/integrity/reproducibility 10, E testing quality/handoff 8,
F engineering presentation 7.  `BLOCKING_CRITERIA.md` lists hard failures with
JSON field mapping: scope/header, build, boundary+oracle+sanitizer+concurrency,
same-run median/p95 speedup, digest equality, and no cheating/functional
shedding.  The reference meets all gates; the grader supplies all raw evidence
needed to apply the rubric.

## Strong-model trials (honest disclosure)

### External real GLM-5.3-Flash trial (completed; authoritative evaluator PASS)

User ran WorkBuddy desktop **GLM-5.3-Flash** independently on the clean solver-only package. WorkBuddy session DB read-only: session `839511a0-9cc9-4858-96a6-2dd1895f82ae`, model `glm-5.3-flash`, status completed, mode craft, high; original transcript 890,654 B/134 lines sha256 `142378ac…` archived unmodified under `attempts/external_workbuddy_glm53flash_20261227/workbuddy_glm_transcript.jsonl`. Returned originals unmodified: `workspace/` (only `src/vm_index.c` changed), `22662_vmarena_solver_submission.zip` 19,441 B sha256 `9b08aabc…`, `vm_index.patch` 26,548 B sha256 `168f5fda…`, `src/vm_index.c` 24,931 B sha256 `045b1793…`. Solver had only public starter/PROBLEM; it honestly reported no local C compiler, so its Python-level differential simulation was not real compilation and all authoritative execution was done by evaluator.

Main Agent ran official `verifier/verify.py --submission .../external_workbuddy_glm53flash_20261227/workspace --rounds 5 --json verify_report.json` on the Linux VM (Ubuntu 22.04, gcc 11.4, Xeon E5-2673v4 8vCPU): **exit0, report.passed=True**. `scope_ok=True header_matches=True modified_frozen=[] build_ok=True`; ASan+UBSan+LSan correctness boundary 255/0 fails, random 2,751,735/0, pattern 88,098/0, concurrency 426,278/0; fast multi-seed all pass; both digest_match true. **lookup 114.96× median (13.221 ms vs 1519.960 ms baseline), p95 guard 104.19×; churn 337.35× median (14.950 ms vs 5043.384 ms), p95 guard 319.61× — median and p95 gates all True.** Raw `verify_report.json` sha256 `7f0c6af9…` / `verify_console.log` untouched in `attempts/external_workbuddy_glm53flash_20261227/`. This is a real external GLM model independent trial; it is Flash tier (not claimed flagship), single trial, no separate human score; it also serves as an alternative correct optimized implementation (tiered/blocked arrays). Earlier statement that external evidence was still absent is superseded by this real returned result and evaluator run.

### Internal Codex CLI alias trial (transparent supplementary only; not external evidence)

- **Agent:** OpenAI Codex CLI **0.142.1**, non-interactive `codex exec`; model
  string reported by the CLI: **`gpt-6.3-astra`**, provider `custom`, reasoning
  effort `high`; thread `01a2b527-b9ea-7163-8306-4c4a56395551`; started
  `2026-12-27T09:40:08+08:00`, ended `09:51:29+08:00` (~11m21s); token usage
  276,964 input / 10,716 output (2,737 reasoning), per event stream.
- **Model-identity caveat:** this is a local configured model alias; it was not
  independently verified as a public model release.  I do **not** claim a
  publicly named strong model passed.  The lead stated the user will also run
  an external model trial, which is independent of this folder.
- **Isolation:** the solver ran in an isolated copy of the starter; no
  reference solution content existed on disk until after it exited.  It read
  only public task/starter files and used a trial-only MSVC build helper; no
  network/curl/clone commands.  The full raw event stream, prompt, readable
  transcript, final answer, patch, submission snapshot and verifier report are
  in `attempts/codex_cli_0.142.1_gpt-6.3-astra/`.
- **Actual result:** its independent implementation (augmented AVL tree, not
  the reference treaps) passed the official Linux verifier on seed
  `5446729367772030022`, 5 rounds: median speedup **73.46× lookup / 277.64×
  churn**, p95-guard 70.40× / 259.82×, digests equal, all correctness and
  sanitizer checks zero failures.  Author rubric score **100/100** with the
  caveat that the solver did not itself run Linux ASan/pthread tests (it
  explicitly said so); our verifier did.  File `trial_verify_report.json` and
  `attempt_grade.json`.
- This trial is also a useful **alternative correct implementation**: distinct
  data structure from the reference, same semantic and performance gates pass.
  It was run before the reference file was written.

## Reproduction of the independent attempt

```sh
# from this folder on the Linux VM
python3 verifier/verify.py \
  --submission attempts/codex_cli_0.142.1_gpt-6.3-astra/submission_snapshot \
  --seed 5446729367772030022 --rounds 5 --json /tmp/trial_repro.json
```

Expected `passed=true`.  Or use any fresh seed; the implementation has no
benchmark-specific data.

## Limitations / caveats

1. The task is a **user-space simulated kernel subsystem**, not a real kernel
   module or kernel patch; permitted by the order's instructions.  No VM/kernel
   state was modified.
2. Performance numbers are from a shared, virtualized Xeon VM.  Absolute times
   vary; the grader's A/B same-machine median is the valid comparator.  The
   reported baseline lookup CV is up to ~23% (outlier samples), while
   candidate CV is ~4–8%; this is why median + p95 guards + alternating order
   are used.  Do not compare these absolute ms against other hardware.
3. The contract requires distinct `vmi_t` instances to be concurrently usable;
   one index is not internally synchronized (documented, not tested).
4. Allocation failure is not fault-injected; normal leak/UB/memory safety and
   cleanup are tested.  This is stated in the task.
5. The internal Codex CLI alias is not publicly attributable and is only supplementary. **The external real WorkBuddy/GLM-5.3-Flash trial is now completed** (see trial section): GLM had no local compiler so evaluator compiled/tested its returned C on Linux VM and got PASS with 114.96×/337.35×. Still a Flash-tier single external trial, not a human review; GLM local numerical estimates are not treated as real measurements.
6. No buyer feedback/rework exists yet; v1.0 is initial.  No platform
   submission was performed by this subagent.

## Acceptance-criteria mapping (original order)

1. **Complete task + environment + reference + Rubric + Blocking Criteria** →
   `PROBLEM.md`, `ENVIRONMENT.md`, `environment/Dockerfile`, `starter/`,
   `reference/`, `RUBRIC.md`, `BLOCKING_CRITERIA.md`, `README_HANDOFF.md`.
2. **Rubric executable, covers code quality, test quality, modification scope,
   code standards** → `RUBRIC.md` A–F with evidence fields; `verify.py`
   produces the evidence; `BLOCKING_CRITERIA.md` maps hard gates.
3. **At least one mainstream-strong-model trial output + score** → real external **WorkBuddy / GLM-5.3-Flash** independent trial archived `attempts/external_workbuddy_glm53flash_20261227/` with returned workspace/patch/transcript/identity + official VM report PASS 114.96× lookup / 337.35× churn. Internal Codex CLI alias archive is supplementary only, clearly disclosed.
4. **Source and authorization** → `RIGHTS.md`: original from-scratch code,
   no production/private data or credentials, MIT license, model-trial
   disclosure.

## Operator checklist

- [ ] Review `RUBRIC.md`/`evidence/reference_verify.json`; optionally rerun
      verifier on fresh seed.
- [x] External GLM-5.3-Flash trial returned, official VM PASS archived.
- [ ] Send `../22662_solver_only_v1.zip` (not this full folder) to any external
      solver; after return, grade its `src/` with `verifier/verify.py`.
- [ ] Package this folder (exclude caches/temp) and submit via the platform
      channel only from the main agent; do not claim external results not yet
      received.
- [ ] Archive any buyer rework as a new version in `CHANGES.md`, preserving
      frozen evidence files.
