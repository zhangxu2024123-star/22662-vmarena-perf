# Benchmark driver

`bench.c` links directly against `src/*.c` and prints one JSON object per
scenario.  Default workloads:

- `lookup`: 8,192 one-page VMAs separated by one-page gaps, followed by
  200,000 random `vmi_find` calls (80% hits, 20% misses).
- `churn`: 8,192 two-page VMAs in fragmented slots, followed by 80,000 mix
  operations (map, unmap, protect, find), including splits and coalescing.

Each JSON object contains `setup_ns`, `work_ns`, `elapsed_ns`, `digest`,
`area_count` and `ok`.  `digest` is a function of observable operation results
(statuses, returned addresses, protections and area counts); a semantically
correct optimization must leave it equal to the frozen baseline's digest.

Examples:

```sh
./build/bench all
./build/bench lookup --n 8192 --ops 100000 --seed 12345
./build/bench churn  --n 8192 --ops 40000  --seed 12345
```

`verify.py` uses `lookup --ops 100000` and `churn --ops 40000`, a random seed
recorded in the report, alternating candidate/baseline rounds, and compares
medians and p95.  `bench` itself is not a pass/fail grader.
