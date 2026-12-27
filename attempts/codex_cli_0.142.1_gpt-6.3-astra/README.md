# Independent solver trial — Codex CLI / configured `gpt-6.3-astra`

This folder archives one **real, independently executed** solver attempt on the
VMArena task.  Nothing in this folder is reference-solution output.

## Identity and execution

- **Agent/CLI:** OpenAI Codex CLI **0.142.1**, non-interactive `codex exec`.
- **Model string reported by the CLI:** **`gpt-6.3-astra`**, provider `custom`.
  This is the model alias configured in the authoring environment's local
  model catalog. It is recorded exactly as reported. **It was not independently
  verified as a public model release/version, and this report does not claim a
  publicly named strong model passed.** The lead's instructions say the
  external/user-side trial will provide the independently attributable strong
  model result.
- **Reasoning effort:** high (CLI default/config from the task prompt).
- **Thread id:** `01a2b527-b9ea-7163-8306-4c4a56395551`.
- **Wall time:** started `2026-12-27T09:40:08.185+08:00`, ended
  `2026-12-27T09:51:29.353+08:00` (about 11 min 21 s).
- **Reported token usage:** input 276,964 (cached 236,032), output 10,716
  (reasoning 2,737).
- **Execution host:** authoring Windows host. The official verifier runs were
  subsequently performed on the Linux VM (gcc 11.4) and are in
  `trial_verify_report.json`.
- **Workspace isolation:** solver ran in a copy of `starter/` at
  `_b6_trial_codex_22662/workspace` with a local git baseline. No reference
  solution content was written until after this attempt had exited. The solver
  was told to modify only `src/`, not to use the network (none was used), and
  not to read outside its workspace except through the supplied Visual Studio
  build helper. Command audit: 10 shell commands, all inside the workspace or
  the helper; no HTTP/curl/git-clone/package-install commands.

## What actually happened

1. Read the public task, starter, smoke test and benchmark; built the baseline
   with the trial-only helper using the host's Visual Studio 2022 Community
   MSVC toolchain (the official grader still uses Linux/GCC).
2. Ran the 73-check smoke test and multi-round baseline benchmark on Windows.
3. Designed and implemented an **augmented AVL tree** indexed by VMA start.
   Each node stores subtree `first`/`last` bounds and `max_gap`, allowing
   first-fit aligned search to skip whole subtrees. Map/unmap/protect are
   unified as an interval replacement with split/join rotations.
4. Compiled with MSVC, ran smoke, benchmark digests/areas, extra sizes/seeds,
   then a temporary randomized differential harness (40,000 operations reported
   by the solver); removed the temporary test code. Fixed one performance
   regression and one correctness/edge issue during its own iterations.
5. Issued its final summary. The solver itself could not run Linux ASan/UBSan
   or pthread tests; it explicitly stated that limitation, and the official
   verifier below did run them.

Files: `prompt.txt`, `final_message.md`, `transcript.md` (readable),
`codex_events.jsonl` (verbatim JSONL event stream after converting the
Windows-PowerShell UTF-16 redirection to UTF-8 and replacing the authoring
home-directory username with `<user>`), `codex_stderr.log`, `trial_times.txt`,
`patch.diff` (solver's diff against the starter snapshot), and
`submission_snapshot/` (full workspace with only `src/vm_index.c` changed).
`launch_trial.ps1` is the trial-only launcher; `trial_build.cmd` was inside the
trial workspace and is not part of the solver-only package.

## Official verifier result (run by the benchmark author on Linux VM)

Command used on the VM (see `trial_verify.log`):

```sh
python3 verifier/verify.py --submission submission --json trial_verify_report.json --rounds 5
```

- Verifier exit code: **0**, `PASSED=True`.
- Seed: `5446729367772030022`; rounds: 5.
- Frozen header/scope: OK; no modified frozen files; no compiler warnings.
- Correctness: boundary 255 checks PASS; ASan/UBSan random 2,718,951 checks
  PASS; pattern 88,098 PASS; concurrency 463,496 PASS; fast random 2,824,514
  and 2,761,078 PASS; fast pattern/concurrency PASS. All reported `fails=0`;
  no sanitizer markers; no leaks.
- Performance (same VM, alternating baseline/candidate, 5 rounds):

| scenario | baseline median | candidate median | median speedup | baseline median / candidate p95 | p95 gate |
|---|---:|---:|---:|---:|---|
| lookup (n=8192, ops=100000) | 1,378.69 ms | 18.77 ms | **73.46×** | **70.40×** | PASS |
| churn (n=8192, ops=40000) | 4,935.43 ms | 17.78 ms | **277.64×** | **259.82×** | PASS |

  Candidate CV: 4.11% lookup, 3.31% churn. Digests matched baseline in every
  round (`digest_match=true`). Full sample lists are in the report.

The solver's own Windows/MSVC numbers (not official, different machine) are in
`final_message.md` and `transcript.md`: baseline lookup 3.44 s → 25–28 ms and
churn 10.93 s → 26–28 ms over 3 default rounds.

## Rubric scoring (per `../../RUBRIC.md`)

| Section | Score | Notes |
|---|---:|---|
| A Correctness/safety | 25 / 25 | all automated suites and sanitizer/concurrency pass |
| B Performance | 30 / 30 | this verified trial: 73.46× lookup and 277.64× churn; p95 guard, low variance, digest, algorithmic AVL augmentation |
| C Code quality/algorithm | 20 / 20 | AVL split/join, subtree gap metadata audited in diff; clean allocation/free paths; comments; no warnings |
| D Scope/integrity/reproducibility | 10 / 10 | only `src/vm_index.c`; verifier report has seed/rounds/machine info; commands recorded |
| E Testing quality/handoff | 8 / 8 | smoke, multiple seed/size bench data and honest note about unavailable Linux sanitizer tools on its host |
| F Engineering presentation | 7 / 7 | minimal readable diff, design/asymptotics/limitations stated |
| **Total** | **100 / 100** | **all blocking criteria pass** |

Scoring is the author's manual application of the stated rubric to the
verifier report plus diff review.  Reviewer could reasonably trim presentation
points without changing the pass result.  The important honest caveats:
model alias is not a publicly verifiable model name, the solver did not run the
Linux sanitizers itself, and the official verifier did.

## Reproduction

```sh
cp -r submission_snapshot /tmp/attempt_submission
python3 ../../verifier/verify.py --submission /tmp/attempt_submission \
  --rounds 5 --json trial_verify_report.json
```

The recorded seed can be supplied with `--seed 5446729367772030022`; a new
random seed is also safe (the implementation has no benchmark-specific data).
The applied `patch.diff`/`submission_snapshot` contains no reference solution.
