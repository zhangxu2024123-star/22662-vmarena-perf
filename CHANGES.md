# Changes and revision log — order 22662 / VMArena

## v1.0 — 2026-12-27 (initial delivery candidate)

Created from scratch for order `22662` (`B6 Performance Optimization ·
operating-system kernel · expert · #13649`).  No platform submission or buyer
message was made by this subagent; the main agent owns final submission.

### Delivered

- **Task and contract:** `PROBLEM.md`, frozen public header
  `starter/include/vm_index.h`, API-level boundary rules.
- **Starter workspace (`starter/`):** correct sorted doubly-linked VMA index
  plus public 73-check smoke test and JSON-digest benchmark driver.
- **Reference (`reference/`):** two-treap implementation (VMA treap + augmented
  free-gap treap) and `solution.patch`; official verifier PASS.
- **Verifier (`verifier/verify.py` + supporting files):**
  - frozen-interface/manifest check;
  - independent sorted-array oracle with boundary, 30,000-op randomized
    differential (three seeds), 2,048-VMA dense pattern and 4-thread
    independent-index suites;
  - ASan/UBSan/LeakSanitizer and fast builds;
  - same-machine alternating A/B benchmark with digest equality, median/p95,
    thresholds and a machine-readable report.
- **Evaluation documents:** `RUBRIC.md` (100 points across correctness,
  performance, code quality, scope, test quality, presentation),
  `BLOCKING_CRITERIA.md`, `ENVIRONMENT.md`, `RIGHTS.md`, this log and handoff.
- **Evidence (`evidence/`):** official starter/reference reports with raw
  samples, VM machine specs, smoke/sanitizer logs, direct before/after default
  benchmark logs and an evidence index.
- **Independent attempt (`attempts/codex_cli_0.142.1_gpt-6.3-astra/`):** real
  Codex CLI 0.142.1 run on the solver-only workspace, configured model string
  `gpt-6.3-astra`, with prompt, transcript, raw event stream, final message,
  patch, submission snapshot, verifier report and rubric grade.  Caveat: the
  model name is a local alias and is not claimed to be an independently
  verified public model version.  The external user-side trial is separate and
  is not claimed by this folder.
- **Solver-only hand-off (outside this folder):**
  `../22662_solver_only/` and `../22662_solver_only_v1.zip` (16,359 bytes,
  sha256 `9d8626cc057968b07fe24a90c99d2aec6cd397b075761ea616656726e07c7daa`).
  Contains only the public task, README, starter, public smoke test and public
  benchmark driver.  No verifier/oracle/reference/expected outputs.

### Fixes made while building/calibrating (all recorded in this version)

1. Corrected expected area counts in the public smoke test for partial unmap
   scenarios (the implementation was right; the hand-written expectation
   mistakenly counted a fully removed tail).
2. Corrected the churn benchmark's miss-query generation so a find on an
   unmapped selected page queries that page (not its neighbour); re-ran
   starter/reference and confirmed the recalibrated digest is identical for
   both.
3. Corrected the hidden boundary test's protect-over-hole address so the tested
   range actually contains a hole; the dense pattern test no longer falsely
   asserts that mixed protections coalesce to one VMA before the whole-range
   protect.
4. Set verifier churn workload to 40,000 ops (public default stays 80,000) to
   keep the full alternating run practical; gates/thresholds were fixed before
   the independent trial and not tuned to its result.
5. Trial harness: the first launch was stopped before any solver edit because
   the initial prompt said no compiler; added a trial-only MSVC helper
   (`trial_build.cmd`) and relaunched.  The completed second run is the
   archived attempt.  The aborted run is not counted as a model result.
6. Converted Windows PowerShell UTF-16 logs to UTF-8 for portability and
   replaced the authoring home-directory username with `<user>` in archived
   trial logs; no code or tool result was otherwise changed.  No tokens,
   credentials, private keys or production data are in the package.

### Verification facts at v1.0

- Official seed `2026122701`, 5 alternating rounds:
  - starter: correctness PASS, performance gate FAIL (speedup 1.12× lookup,
    0.98× churn) → overall FAIL, expected.
  - reference: overall PASS; median speedup 56.32× lookup, 102.65× churn;
    p95 guard 49.58× / 98.31×; all correctness suites 0 failures.
- Independent solver attempt (different algorithm: augmented AVL):
  overall PASS at verifier seed `5446729367772030022`, median speedup 73.46×
  lookup / 277.64× churn; rubric 100/100 by the author's application.
- Default public benchmark direct logs: baseline lookup 3321.84 ms, churn
  13501.55 ms; reference across three seeds lookup 45.87–48.51 ms, churn
  90.84–95.84 ms (default 200000/80000 ops).

### Not done / open

- No buyer rework has been requested; this is the initial submission.
- The user/lead may run a further external strong-model trial; if it returns a
  workspace, grade it by copying its `src/` over a fresh starter copy and
  running the same `verifier/verify.py` command.  Do not merge external solver
  output into `reference/` or the solver-only package.
- No real kernel module or VM modification is involved (intentional, per
  order's allowance for a user-space simulated kernel subsystem).


## 2026-12-27 11:32 +08 — External WorkBuddy / GLM-5.3-Flash trial returned; official VM PASS

- User returned `22662_vmarena_solver_submission.zip` (19,441B, sha256 9b08aabc…), `vm_index.patch` (26,548B, sha256 168f5fda…), `src/vm_index.c` (24,931B, sha256 045b1793…), and full solver workspace from WorkBuddy session `839511a0-…` with local session model `glm-5.3-flash`, completed/high/craft; original transcript 890,654B/134lines sha256 142378ac… archived unchanged under `attempts/external_workbuddy_glm53flash_20261227/`.
- Solver honestly reported no local C compiler; only changed `src/vm_index.c` (tiered/blocked sorted arrays, binary search dir+block, split/merge, no global state) and did Python simulation. Main Agent independently compiled/ran official Linux VM VMArena verifier (gcc11.4, Ubuntu22.04): exit0, passed=True, scope/frozen/build/build_ok, ASan/UBSan/LSan + concurrency all fails=0, digest_match=True, lookup 114.96× (13.221ms vs 1519.960ms), churn 337.35× (14.950ms vs 5043.384ms), p95 guards True. Raw `verify_report.json`/console under external archive unchanged. No fabricated numbers; GLM estimates were not taken as real results. This real external Flash-tier trial supplies the strong-model output+official score; internal Codex alias stays supplementary. Updated README_HANDOFF/README/RIGHTS/attempts README.
