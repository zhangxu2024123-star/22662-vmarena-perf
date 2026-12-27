# Evidence index — VMArena (order 22662)

All official evidence in this directory was produced on the **same Ubuntu
22.04 x86-64 VM** with gcc 11.4.0, Linux 5.15, 8 vCPU (Xeon E5-2673 v4),
15,988 MiB RAM.  Machine details are in `MACHINE.txt`; the JSON reports also
embed `environment`, `scope`, build commands, source hashes, all correctness
cases, and every raw timing sample.

## Official verifier runs

Invocation on the VM (package at `/tmp/vmi_pkg_22662/22662`):

```sh
python3 verifier/verify.py --submission starter   --rounds 5 --seed 2026122701 --json evidence/starter_verify.json
python3 verifier/verify.py --submission reference --rounds 5 --seed 2026122701 --json evidence/reference_verify.json
```

- `starter_verify.json` / `.log`: exit 1, **correctness passes, performance gate
  fails as intended**. Baseline/candidate are the same list implementation, so
  measured speedup ≈ 1×.
- `reference_verify.json` / `.log`: exit 0, **PASSED=True**, all blocking
  criteria pass. Same seed and rounds as the starter run.
- `summary_metrics.txt`: compact extraction of both JSON reports (generated
  from the reports; numbers below match).

### Official reference vs frozen baseline (5 alternating rounds, seed 2026122701)

| scenario | args (n, ops) | baseline median | reference median | median speedup | baseline median / reference p95 |
|---|---:|---:|---:|---:|---:|
| lookup | 8192, 100000 | 1483.64 ms | 26.34 ms | **56.32×** | **49.58×** |
| churn | 8192, 40000 | 4871.90 ms | 47.46 ms | **102.65×** | **98.31×** |

Variance:

| scenario | baseline min / median / max / CV | reference min / median / max / CV |
|---|---|---:|
| lookup | 1373.44 / 1483.64 / 2182.90 ms, 20.71% | 25.74 / 26.34 / 29.92 ms, 7.73% |
| churn | 4802.09 / 4871.90 / 5140.87 ms, 2.76% | 44.41 / 47.46 / 49.56 ms, 4.36% |

The starter run had baseline lookup 1489.57 ms median (samples included two
slow outliers, CV 23.37%) and churn 4873.91 ms median (CV 5.85%); its candidate
was the same implementation (speedup 1.12× lookup, 0.98× churn), so the
performance gates correctly fail.  `p95` is nearest-rank; with five samples it
equals the maximum sample.  Gates are:
`baseline_median/candidate_median ≥ 8× (lookup), ≥5× (churn)` and
`baseline_median/candidate_p95 ≥ 0.6× threshold`.

Correctness evidence in the reference report (same for starter, which is also
correct):

| suite | case | checks | fails |
|---|---|---:|---:|
| ASan+UBSan+LeakSan | boundary | 255 | 0 |
| ASan+UBSan+LeakSan | random (seed 1) | 2,750,699 | 0 |
| ASan+UBSan+LeakSan | pattern (2048 VMAs) | 88,098 | 0 |
| ASan+UBSan+LeakSan | concurrency (4 threads) | 417,465 | 0 |
| fast -O2 | boundary | 255 | 0 |
| fast -O2 | random (seed 2) | 2,690,862 | 0 |
| fast -O2 | random (seed 3) | 2,792,883 | 0 |
| fast -O2 | pattern | 88,098 | 0 |
| fast -O2 | concurrency | 416,058 | 0 |

No sanitizer markers, no compiler warnings (`candidate_warnings: []`), digest
matched baseline on every benchmark round, and the frozen header/manifest
check passed.

## Direct public-benchmark logs (default sizes, separate from verifier)

`bench_baseline_default.jsonl` and `bench_reference_default.jsonl` are raw
stdout JSON lines from the public `bench` driver, `taskset -c 0` on the VM:

- baseline (starter), seed 2026122701, default `lookup 200000 ops` and
  `churn 80000 ops`: lookup 3321.84 ms, churn 13501.55 ms (setup included).
- reference, three seeds (2026122701..03), same default sizes: lookup
  45.87–48.51 ms, churn 90.84–95.84 ms.  Baseline/reference digests match for
  each seed (see files).
- These default-size numbers correspond to roughly 69× lookup and 146× churn
  on the first seed; the official gate uses the shorter 100000/40000-op
  verifier configurations, where the same implementation still measures
  56×/103×.

The solver trial's own Windows/MSVC timings and its full grader run are kept in
`../attempts/codex_cli_0.142.1_gpt-6.3-astra/`; they are labelled separately
and are not used as the Linux official numbers.

## Logs not carrying the whole JSON

- `starter_smoke_and_san.log`, `reference_smoke_and_san.log`: `make test` and
  `make test-san` both print `smoke_test: PASS (73 checks)` for starter and
  reference (public smoke only; the formal oracle is in the JSON reports).
- `MACHINE.txt`: `date`, `uname`, OS, lscpu, memory, gcc/make/python versions,
  root disk.
- `*.log` beside the JSON are exact terminal text emitted by `verify.py`.

No log contains API tokens, credentials or production data.  The authoring
home-directory username was redacted as `<user>` in archived solver transcripts
only; tool/source output is otherwise verbatim.  The reference was not written
to disk until after the independent trial process exited.
