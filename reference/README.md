# Reference optimization

Only `src/vm_index.c` differs from `starter/`.  Apply `solution.patch` from the
package root to the starter workspace, or copy `reference/src/vm_index.c` over
starter `src/vm_index.c`.  On Windows `git apply` may normalize line endings;
the file content after CRLF normalization is identical.

## Design

The reference replaces the sorted linked list with **two address-ordered
treaps** inside each `vmi_t`:

1. **VMA treap** (keyed by `start`, random implied-heap priority): predecessor
   lookup for `vmi_find`, lower-bound/successor scans for overlap collection,
   split/merge by removing nodes and reinserting the residual pieces.
   Equal-protection neighbours are coalesced in `vma_add_piece`.
2. **Free-gap treap** (keyed by `start`), augmented per subtree with
   `max_len` (largest gap) and `max_end` (largest end address).  The recursive
   `gap_find` uses these two aggregates to skip entire subtrees and finds the
   first aligned candidate in address order, including the cyclic wraparound
   pass.  On successful map the selected gap is removed and its left/right
   remainders are reinserted with adjacent-gap coalescing.

All mutable state, including the splitmix64 priority generator, is a field of
`vmi_t`.  There are no mutable globals; separate indices are independent for
concurrent use.  Every insertion/deletion updates the gap treap's subtree
aggregates on the way back up. `vmi_unmap` and `vmi_protect` remove all
overlapping VMAs into a temporary array, then reinsert leftovers/protected
pieces; `protect` validates full coverage before touching the tree, preserving
atomic ENOMEM semantics.

Complexity (expected, randomized treap):

- `vmi_find`: O(log n)
- `vmi_map`: O(log n) expected for page alignment; special large alignments can
  inspect extra candidate gaps, worst-case O(n)
- `vmi_unmap` / `vmi_protect`: O(log n + k log n) where k is the number of
  overlapping VMAs (k is usually 1)
- `vmi_validate`: O(n); `vmi_area_count`: O(1); space O(n)

## Measured result

Official verifier on Ubuntu 22.04, gcc 11.4, seed 2026122701, 5 alternating
rounds (`../evidence/reference_verify.json`):

| workload | baseline median | reference median | median speedup | baseline median / reference p95 |
|---|---:|---:|---:|---:|
| lookup (n=8192, ops=100000) | 1483.64 ms | 26.34 ms | 56.32× | 49.58× |
| churn (n=8192, ops=40000) | 4871.90 ms | 47.46 ms | 102.65× | 98.31× |

All correctness suites (boundary, 30,000-op randomized oracle differential
with multiple seeds, dense 2048-VMA pattern, 4-thread independent indices,
ASan/UBSan/leak detection) pass with zero failures and no warnings.  Digests
equal the frozen baseline in every round.  See `../evidence/README.md`.

## Reproduce

```sh
# from the package root, in a Linux VM / container with gcc + python3
cp -r starter /tmp/vma_reference_run
cp reference/src/vm_index.c /tmp/vma_reference_run/src/vm_index.c
python3 verifier/verify.py --submission /tmp/vma_reference_run \
  --rounds 5 --seed 2026122701 --json /tmp/reference_report.json
```

or simply `python3 verifier/verify.py --submission reference --rounds 5`.

An independent solver attempt (augmented AVL, written without seeing this
reference) also passes the same verifier; see `../attempts/`.
