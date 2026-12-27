# Reproducible environment

## Tested environment (all evidence in `evidence/`)

| Item | Value |
|---|---|
| Execution host | dedicated Ubuntu 22.04 x86-64 VM, reached from the authoring Windows host |
| Kernel | Linux 5.15.0-78-generic |
| CPU exposed to VM | Intel(R) Xeon(R) CPU E5-2673 v4 @ 2.30 GHz, 8 logical CPUs (VMware, 1 thread/core, 1 core/socket × 8 sockets as exposed) |
| Memory | 15,988 MiB RAM; 4,095 MiB swap (no swap needed) |
| Compilers | gcc (Ubuntu 11.4.0-1ubuntu1~22.04.5) 11.4.0; Sanitizer runtime present |
| Other tools | GNU Make 4.3, Python 3.10.12, git 2.42, bash |
| Build flags | `-O2 -std=c11 -pthread` (bench); `-O1 -g -std=c11 -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all -pthread` (correctness) |
| CPU affinity | verifier pins each benchmark child to the lowest CPU in the process affinity mask when `os.sched_setaffinity` is available |

The host CPU is a virtualized shared Xeon; absolute timings vary between runs and
hosts.  That is why the grader uses the **frozen starter compiled and timed on
the same machine**, alternates baseline/candidate order over multiple rounds,
and reports min/median/max/p95/CV for every sample list.  Do not compare
absolute nanoseconds here with timings from a different machine.

## One-command verification (on Linux x86-64)

From the package root:

```sh
python3 verifier/verify.py --submission starter --json evidence_report.json
python3 verifier/verify.py --submission reference --json evidence_reference.json
```

or

```sh
bash verifier/run_verifier.sh starter --json /tmp/starter_report.json
bash verifier/run_verifier.sh reference --json /tmp/reference_report.json
```

`verifier/verify.py` needs no third-party Python packages.  It uses a fresh
random 63-bit scenario seed by default and records it in the report; pass
`--seed N` to reproduce a run.  Minimum Python is 3.8; the evidence host used
3.10.  `--rounds` is 5 by default (minimum 2).  A full run takes about a
minute on the tested VM, dominated by the slow frozen baseline.

On success the script exits 0 and prints `PASSED=True`; a failed correctness,
digest, compile, or performance gate exits 1 and still writes the partial JSON
report.

### What exactly the verifier runs

1. **Frozen-interface check.** `include/vm_index.h` must be byte-identical to
   the frozen copy in `verifier/baseline/include`.  `Makefile`, `bench/bench.c`
   and `tests/smoke_test.c`, if present, must match `verifier/frozen_manifest.json`.
   The solver is only allowed to modify `src/`.
2. **Sanitizer correctness build and run.** All `src/**/*.c` are compiled with
   GCC ASan+UBSan, linked with `verifier/tests/test_correctness.c`, and run for
   `boundary`, `random`, `pattern`, and `concurrency` with leak detection.
3. **Fast correctness build and run.** The same tests with `-O2` across two
   additional random seeds, the dense 2,048-VMA pattern, and four concurrent
   independent indices.
4. **Candidate benchmark build and frozen-baseline benchmark build**, both at
   `-O2 -std=c11 -pthread`, from identical `verifier/bench/bench.c`.
5. **A/B timing.** For each of `lookup` and `churn`, `--rounds` alternating
   rounds run baseline/candidate and candidate/baseline.  The JSON digest of
   every run must equal the frozen baseline digest.  The verifier records all
   `elapsed_ns` samples and computes median, p95 (nearest-rank), min, max,
   standard deviation and CV.
   - lookup: `n=8192`, `ops=100000`
   - churn: `n=8192`, `ops=40000`
   - median speedup gate: lookup ≥ 8×, churn ≥ 5×
   - p95 gate: `baseline_median / candidate_p95` ≥ 0.6 × median threshold

6. JSON report written with machine info, compiler version, source hashes,
   every case result, sample lists, sample statistics, gates and pass/fail.

## CPU / memory safety specifics

- The correctness oracle is independent of the starter representation: a sorted
  array + linear scans + explicit split/coalesce logic.
- `vmi_validate` is called after **every** randomized operation, and a full
  candidate-vs-oracle state comparison (every VMA at start/mid/end-1 plus gap
  probes) is done periodically and at the end.
- Sanitizers: AddressSanitizer including LeakSanitizer, and
  UndefinedBehaviorSanitizer with recover disabled.  Any sanitizer marker or
  non-zero exit fails the run.
- Concurrency: four pthreads each own an independent `vmi_t` and run
  differential traces with distinct seeds.  Sharing one index across threads is
  **not** part of the contract and is not tested.

## Minimal container recipe

`environment/Dockerfile` builds an Ubuntu 22.04 image with `build-essential`,
`python3`, `make`, and `ca-certificates`.  From the package root:

```sh
docker build -f environment/Dockerfile -t vmi-22662 .
docker run --rm -v "$PWD:/work" -w /work vmi-22662 \
  python3 verifier/verify.py --submission reference --json /work/report.json
```

The container is optional; it simply pins the Ubuntu/gcc toolchain.  For a
local Windows host without gcc, use the provided VM/WSL/Docker.  A Visual
Studio 2022 `cl.exe` build is adequate for smoke/harness development only; it
is not used for official timing or sanitizer evidence.

## Quick development loop (inside `starter/`)

```sh
make test                       # 73-check smoke test
make test-san                   # same under ASan/UBSan
make bench                      # public default workloads
cc -O2 -std=c11 -Iinclude src/vm_index.c bench/bench.c -pthread -o build/bench
```

Keep a copy of the baseline bench binary before editing `src/`; compare
`elapsed_ns` and require identical `digest` values.
