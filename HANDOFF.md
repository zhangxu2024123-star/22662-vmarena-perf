# Handoff quick card — order 22662

**Start with `README_HANDOFF.md`** (full structure, data, evidence and limits).
This card only gives the operator commands.

## Files to submit / use

- Full benchmark deliverable: this folder (`b2_20261227/22662/`).
- Clean solver-only package for an external model run:
  `../22662_solver_only/` and `../22662_solver_only_v1.zip`
  (16,359 B; sha256 `9d8626cc057968b07fe24a90c99d2aec6cd397b075761ea616656726e07c7daa`).
  It contains only the public task + starter + public smoke/bench; no verifier,
  oracle, reference, or expected outputs.
- Reference: `reference/src/vm_index.c` (or `solution.patch`).
- Verifier report: `evidence/reference_verify.json` (reference PASS) and
  `evidence/starter_verify.json` (starter correctness PASS, performance FAIL).

## Re-run the official checks (Linux VM / container, gcc + python3)

```sh
cd b2_20261227/22662
python3 verifier/verify.py --submission reference --rounds 5 --seed 2026122701 \
  --json /tmp/reference_verify.json
# expected exit 0, PASSED=True, median speedup ~56x lookup / ~103x churn

python3 verifier/verify.py --submission starter --rounds 5 --seed 2026122701 \
  --json /tmp/starter_verify.json
# expected exit 1: correctness PASS, performance gate FAIL (~1x both)
```

The full run takes roughly a minute on the tested VM (dominated by the slow
frozen starter).  Python must be 3.8+ (tested 3.10); only stdlib is used.
`environment/Dockerfile` gives Ubuntu 22.04 + build-essential + python3.

## Grading an external solver result

1. Take the returned workspace (or apply its patch) so `src/` is the solver's
   final source; leave `include/vm_index.h`, `bench/`, `tests/`, `Makefile`
   from the clean starter.
2. Run:
   ```sh
   python3 verifier/verify.py --submission /path/to/external_workspace \
     --rounds 5 --json /path/to/external_report.json
   ```
3. Read `report["passed"]` and the table in `RUBRIC.md` /
   `BLOCKING_CRITERIA.md`.  Any blocking failure → score 0.  Seed and every
   raw timing sample are in the report; pass `--seed <reported>` to reproduce.
4. Do not copy external output into `reference/` or `solver_only/`; archive it
   under `attempts/<model-id>/` if useful.  No platform call was made by this
   subagent.

## Important caveats

- The local trial was Codex CLI 0.142.1 with configured alias `gpt-6.3-astra`
  (local/custom route, not publicly verified); see `attempts/.../README.md`.
  It passed our verifier (73.46× lookup / 277.64× churn), but is not a claim
  about a public model version.  External independently attributable trial is
  still valuable.
- Correctness is enforced on **any new random seed** and the digest must equal
  the frozen starter digest; do not trust a single public benchmark run.
- This is an original user-space simulated kernel subsystem (no kernel module,
  no privileged operations, no VM modification).
