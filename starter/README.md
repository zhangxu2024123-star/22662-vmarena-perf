# VMArena starter workspace

This is the broken-performance starting point for the task described in
`../PROBLEM.md` (the public task statement is also copied next to this folder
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

See `../PROBLEM.md` for the full contract, the grading gates, and the rules.
The hidden verifier lives in `../verifier/` and is not part of the solver
workspace in the trial setup.
