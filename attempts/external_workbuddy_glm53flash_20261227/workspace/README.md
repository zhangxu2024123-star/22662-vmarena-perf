# VMArena — standalone solver package (order 22662)

This folder intentionally contains only the public task, the starter C11
workspace, the public smoke test, and the public benchmark driver. It does not
contain the hidden oracle, verifier, reference solution, expected outputs, or
scoring thresholds beyond the public task statement.

Read `PROBLEM.md` first. Modify only files under `src/`. Do not edit
`include/vm_index.h`, `tests/`, `bench/`, or `Makefile`; the grader uses frozen
copies. Build with GCC/Clang on Linux:

```sh
make test
make test-san
make bench
```

Return the complete modified workspace (or a unified diff against this
starter) plus a short note with the commands you ran and their results. The
package owner will run the hidden correctness oracle, sanitizer suite,
concurrent-index test, and same-machine A/B benchmark against the frozen
baseline. Public smoke test success alone is not sufficient.
