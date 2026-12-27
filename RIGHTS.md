# Source, license and compliance statement

Order: `22662` — _B6 Performance Optimization · operating-system kernel · expert · #13649_.
Package: **VMArena** (`b2_20261227/22662/`).

## Provenance

- **Original work.** All task text, starter code, reference optimization,
  oracle, benchmark, verifier, Rubric, Blocking Criteria, logs and helper
  scripts in this package were written from scratch for this order.  No source
  code was copied from Linux, BSD, another kernel, a book, a website, or any
  third-party repository.  The problem is *inspired by* general operating-system
  concepts (virtual memory areas, sorted interval indexes, split/coalesce on
  `mmap`/`munmap`/`mprotect`, page-fault lookup); those ideas are not
  copyrightable and no third-party expression is included.
- **No real kernel or VM changes.** VMArena is a normal user-space C11 library
  and benchmark.  It does not load a module, issue privileged syscalls, modify
  the host kernel, or need a VM snapshot.  The "kernel" aspect is the modelled
  subsystem and its invariants.
- **No external runtime dependencies.** Only C11, POSIX threads, libc, and the
  compiler's sanitizer runtime are used.  Python verification uses only the
  standard library.  The Dockerfile uses the public Ubuntu 22.04 base image and
  apt packages (`build-essential`, `python3`, `make`, `ca-certificates`) to pin
  the toolchain; those packages are not redistributed in this package.  Visual
  Studio 2022 was used only by the authoring host as a local build aid for one
  solver attempt; no Microsoft binaries or headers are shipped.
- **No third-party data or credentials.** There are no production data sets,
  credentials, API keys, tokens, private keys, personal records, or personal
  data in the package.  The machine specifications and timings are our own VM
  measurements.  Absolute paths/user names that appeared in authoring logs are
  redacted or are non-sensitive local operational paths; no secrets are
  included.
- **Benchmark inputs** are generated deterministically from documented seeds
  and PRNG code in `bench/bench.c` / `verifier/tests/test_correctness.c`; they
  are synthetic and original.  Hidden seeds are selected by the verifier at run
  time and written into the report so results are reproducible.

## License granted

To the extent permitted by applicable law, the author releases all original
material in this package under the **MIT License** below.  The buyer/order
owner may use, reproduce, modify, adapt, distribute, and use the material for
AI-model training and evaluation, subject to the order's terms.  This is a
non-exclusive, worldwide, royalty-free license; no warranty is given.

```text
MIT License

Copyright (c) 2026 Author of order 22662 deliverable (VMArena)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

The source files carry an `SPDX-License-Identifier: MIT` line where practical.

## Strong-model trial disclosure

The solver trial in `attempts/` was run with the locally installed **OpenAI
Codex CLI 0.142.1** using its configured model name **`gpt-6.3-astra`** and a
locally supplied provider route/catalog.  The name is recorded exactly as the
CLI reported it; the provider/model is a local alias configuration and was not
independently verified as a public model version or benchmark release.  No
network/platform submission (ClawHunt/GitHub/Feishu) was made from this
subagent.  The trial was told not to access paths outside its isolated solver
workspace; no reference solution existed on disk until after the trial was
started/completed.  The trial's outputs and grading are reported honestly,
including any failure or limitation.


## External GLM-5.3-Flash trial archive (2026-12-27 update)

`attempts/external_workbuddy_glm53flash_20261227/` holds the user-returned WorkBuddy / GLM-5.3-Flash modified C workspace, patch, zip and full original WorkBuddy transcript as evaluation evidence. Original VMArena task/reference/test code remains original under the MIT/broad grant stated above; third-party model output carries no extra license beyond applicable terms/law. Model identity comes from actual local WorkBuddy session metadata and transcript labels (`glm-5.3-flash`), not upstream vendor API signature. Earlier pending-external wording superseded.
