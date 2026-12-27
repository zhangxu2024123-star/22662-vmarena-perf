# Public smoke test

`smoke_test.c` contains 73 deterministic checks of the observable API:
constructor validation, coalescing, split, protection changes, wraparound,
alignment, invalid calls, and boundary addresses.  It prints
`smoke_test: PASS (73 checks)` and exits 0 on success.

It is deliberately not the grader.  The hidden verifier is an independent
oracle with randomized 30,000-operation differential traces, a dense 2,048-VMA
pattern, ASan/UBSan/leak checks, and four concurrent independent indices.  Do
not edit this test or assume that passing it alone is enough.

```sh
make test
make test-san
```
