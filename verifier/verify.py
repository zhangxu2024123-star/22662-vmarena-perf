#!/usr/bin/env python3
"""VMArena verifier for order 22662.

Builds a candidate C11 submission against a frozen public header, runs an
independent correctness oracle (with ASan/UBSan and a fast pass), then runs an
A/B benchmark against the frozen starter on the same machine.  Writes a JSON
report when --json is supplied.  Linux x86-64 with cc/gcc is the supported
environment (the calibrated evidence was produced on Ubuntu 22.04, gcc 11).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import platform
import re
import secrets
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

HERE = Path(__file__).resolve().parent
TASK_ROOT = HERE.parent
BASELINE_DIR = HERE / "baseline"
TESTS_DIR = HERE / "tests"
BENCH_DIR = HERE / "bench"
MANIFEST_PATH = HERE / "frozen_manifest.json"

VERSION = "vmi-verifier-1.0"
DEFAULT_ROUNDS = 5
LOOKUP_THRESHOLD = 8.0
CHURN_THRESHOLD = 5.0
P95_GUARD_FACTOR = 0.6

# n and ops are arguments to the frozen bench driver.  They are intentionally
# in the verifier, not in a submission-editable file.
BENCH_CONFIG: Dict[str, Dict[str, Any]] = {
    "lookup": {
        "args": ["lookup", "--n", "8192", "--ops", "100000"],
        "threshold": LOOKUP_THRESHOLD,
    },
    "churn": {
        "args": ["churn", "--n", "8192", "--ops", "40000"],
        "threshold": CHURN_THRESHOLD,
    },
}

FROZEN_FILE_NAMES = [
    "include/vm_index.h",
    "Makefile",
    "bench/bench.c",
    "tests/smoke_test.c",
]


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def safe_text(value: Any, limit: int = 5000) -> str:
    if value is None:
        return ""
    s = value.decode("utf-8", "replace") if isinstance(value, bytes) else str(value)
    if len(s) > limit:
        return s[:limit] + f"\n...[truncated {len(s) - limit} chars]..."
    return s


def run_command(
    argv: List[str],
    cwd: Path,
    *,
    env: Optional[Dict[str, str]] = None,
    timeout: float = 300.0,
    affinity: Optional[int] = None,
) -> Dict[str, Any]:
    """Run one subprocess, capturing streams and timing.  Never raises for a
    non-zero exit or timeout; the caller decides how to interpret them."""
    e = os.environ.copy()
    if env:
        e.update(env)
    preexec = None
    if affinity is not None and hasattr(os, "sched_setaffinity"):
        def preexec() -> None:  # pragma: no cover - Linux only side effect
            try:
                os.sched_setaffinity(0, {affinity})
            except OSError:
                pass
    t0 = time.monotonic()
    timed_out = False
    try:
        p = subprocess.run(
            argv,
            cwd=str(cwd),
            env=e,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            errors="replace",
            timeout=timeout,
            preexec_fn=preexec,
        )
        rc = p.returncode
        out = p.stdout
        err = p.stderr
    except subprocess.TimeoutExpired as exc:
        timed_out = True
        rc = 124
        out = safe_text(exc.stdout)
        err = safe_text(exc.stderr) + f"\n[TIMEOUT after {timeout}s]"
    except FileNotFoundError as exc:
        rc = 127
        out = ""
        err = f"command not found: {exc}"
    duration = time.monotonic() - t0
    return {
        "argv": argv,
        "cwd": str(cwd),
        "exit_code": rc,
        "timed_out": timed_out,
        "duration_s": round(duration, 6),
        "stdout": out,
        "stderr": err,
    }


def command_summary(res: Dict[str, Any], include_stdout: bool = True) -> Dict[str, Any]:
    out: Dict[str, Any] = {
        "argv": res["argv"],
        "exit_code": res["exit_code"],
        "timed_out": res["timed_out"],
        "duration_s": res["duration_s"],
        "stderr_tail": safe_text(res["stderr"], 4000),
    }
    if include_stdout:
        out["stdout_tail"] = safe_text(res["stdout"], 4000)
    return out


def machine_info(cc: str) -> Dict[str, Any]:
    info: Dict[str, Any] = {
        "platform": platform.platform(),
        "system": platform.system(),
        "release": platform.release(),
        "machine": platform.machine(),
        "python": sys.version.split()[0],
        "cpu_count_logical": os.cpu_count(),
    }
    try:
        u = os.uname()
        info.update({"uname_sysname": u.sysname, "uname_release": u.release,
                     "uname_version": u.version, "uname_machine": u.machine})
    except (AttributeError, OSError):
        pass
    try:
        info["affinity_cpus"] = sorted(os.sched_getaffinity(0))
    except (AttributeError, OSError):
        info["affinity_cpus"] = None
    try:
        model = None
        for line in Path("/proc/cpuinfo").read_text(errors="replace").splitlines():
            if line.lower().startswith("model name"):
                model = line.split(":", 1)[1].strip()
                break
        info["cpu_model"] = model
    except OSError:
        info["cpu_model"] = platform.processor()
    try:
        for line in Path("/proc/meminfo").read_text().splitlines():
            if line.startswith("MemTotal:"):
                info["mem_total_kb"] = int(line.split()[1])
                break
    except (OSError, ValueError, IndexError):
        pass
    info["cc"] = cc
    ccr = run_command([cc, "--version"], HERE, timeout=15)
    info["cc_version"] = safe_text(ccr["stdout"] + "\n" + ccr["stderr"], 1000).strip()
    return info


def load_manifest() -> Dict[str, str]:
    if not MANIFEST_PATH.is_file():
        return {}
    try:
        data = json.loads(MANIFEST_PATH.read_text())
        return {str(k): str(v) for k, v in data.get("sha256", {}).items()}
    except (OSError, ValueError, AttributeError):
        return {}


def prepare_workspace(submission: Path, work: Path) -> Dict[str, Any]:
    """Validate and copy a submission into work/candidate.  Returns a scope
    report.  The candidate's src/ is copied recursively; the header and other
    build inputs always come from the verifier's frozen copies."""
    cand = work / "candidate"
    cand_src = cand / "src"
    cand_inc = cand / "include"
    cand_src.mkdir(parents=True, exist_ok=True)
    cand_inc.mkdir(parents=True, exist_ok=True)
    scope: Dict[str, Any] = {
        "submission": str(submission),
        "frozen_header_matches": False,
        "modified_frozen_files": [],
        "missing_frozen_files": [],
        "candidate_sources": [],
        "header_sha256": None,
        "frozen_manifest_used": bool(load_manifest()),
        "ok": True,
    }
    sub_inc = submission / "include" / "vm_index.h"
    frozen_inc = BASELINE_DIR / "include" / "vm_index.h"
    scope["header_sha256"] = sha256_file(sub_inc) if sub_inc.is_file() else None
    if sub_inc.is_file():
        scope["frozen_header_matches"] = sha256_file(sub_inc) == sha256_file(frozen_inc)
    else:
        scope["missing_frozen_files"].append("include/vm_index.h")
    if not scope["frozen_header_matches"]:
        scope["ok"] = False

    manifest = load_manifest()
    for rel in FROZEN_FILE_NAMES[1:]:
        p = submission / rel
        if not p.is_file():
            # A minimal submission containing only src/ + include/ is allowed;
            # if a frozen helper file is present it must be byte-identical.
            scope["missing_frozen_files"].append(rel)
            continue
        expected = manifest.get(rel)
        if expected is not None and sha256_file(p) != expected:
            scope["modified_frozen_files"].append(rel)
            scope["ok"] = False

    sub_src = submission / "src"
    if not sub_src.is_dir():
        scope["ok"] = False
        scope["error"] = "missing src/ directory"
        return scope
    files = sorted(p for p in sub_src.rglob("*") if p.is_file())
    for f in files:
        rel = f.relative_to(submission)
        dest = cand / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(f, dest)
    scope["candidate_sources"] = [
        {"path": str(p.relative_to(submission)), "bytes": p.stat().st_size,
         "sha256": sha256_file(p)}
        for p in files
    ]
    if not any(p.suffix == ".c" for p in files):
        scope["ok"] = False
        scope["error"] = "no .c files under src/"
    # Always use the verifier's frozen public header, never a submission copy.
    shutil.copy2(frozen_inc, cand_inc / "vm_index.h")
    return scope


def candidate_include_flags(cand: Path) -> List[str]:
    flags = ["-Iinclude", "-Isrc"]
    for parent in sorted({p.parent for p in (cand / "src").rglob("*.h")}):
        rel = parent.relative_to(cand).as_posix()
        flags.append("-I" + rel)
    return flags


def build_all(work: Path, cc: str, scope: Dict[str, Any]) -> Dict[str, Any]:
    cand = work / "candidate"
    srcs = [str(p.relative_to(cand)) for p in sorted((cand / "src").rglob("*.c"))]
    inc = candidate_include_flags(cand)
    builds: Dict[str, Any] = {}
    if not srcs:
        return {"ok": False, "error": "no candidate sources", "commands": builds}

    def do_build(name: str, argv: List[str], cwd: Path) -> bool:
        r = run_command(argv, cwd, timeout=180)
        ok = r["exit_code"] == 0 and not r["timed_out"]
        builds[name] = {
            "ok": ok,
            "command": argv,
            **command_summary(r, include_stdout=True),
        }
        return ok

    san_ok = do_build(
        "correctness_sanitizer",
        [cc, "-O1", "-g", "-std=c11", "-fsanitize=address,undefined",
         "-fno-omit-frame-pointer", "-fno-sanitize-recover=all", *inc,
         *srcs, str(TESTS_DIR / "test_correctness.c"), "-pthread",
         "-o", str(work / "correctness_san")],
        cand,
    )
    fast_ok = do_build(
        "correctness_fast",
        [cc, "-O2", "-std=c11", "-Wall", "-Wextra", "-Wpedantic", *inc,
         *srcs, str(TESTS_DIR / "test_correctness.c"), "-pthread",
         "-o", str(work / "correctness_fast")],
        cand,
    )
    # A warning check is informative, not a hard gate: the starter itself is
    # clean under these flags, and code-quality points are reviewed separately.
    warn_log = safe_text(builds["correctness_fast"].get("stderr_tail", ""), 6000)
    builds["candidate_warnings"] = sorted(set(re.findall(r"[^:\n]+:\d+:\d+: warning: [^\n]+", warn_log)))

    cand_bench_ok = do_build(
        "candidate_benchmark",
        [cc, "-O2", "-std=c11", "-pthread", *inc, *srcs,
         str(BENCH_DIR / "bench.c"), "-o", str(work / "candidate_bench")],
        cand,
    )
    base_bench_ok = do_build(
        "baseline_benchmark",
        [cc, "-O2", "-std=c11", "-pthread", "-Iinclude", "src/vm_index.c",
         str(BENCH_DIR / "bench.c"), "-o", str(work / "baseline_bench")],
        BASELINE_DIR,
    )
    return {
        "ok": bool(san_ok and fast_ok and cand_bench_ok and base_bench_ok),
        "correctness_build_ok": bool(san_ok and fast_ok),
        "benchmark_build_ok": bool(cand_bench_ok and base_bench_ok),
        "commands": builds,
    }


def parse_correctness(res: Dict[str, Any]) -> Dict[str, Any]:
    text = res["stdout"] + "\n" + res["stderr"]
    m = re.findall(
        r"CORRECTNESS_RESULT mode=(\S+) seed=(\d+) checks=(\d+) fails=(\d+) result=(PASS|FAIL)",
        text,
    )
    ok = (
        res["exit_code"] == 0
        and not res["timed_out"]
        and bool(m)
        and m[-1][4] == "PASS"
        and int(m[-1][3]) == 0
    )
    sanitizer_errors = re.findall(
        r"(AddressSanitizer|LeakSanitizer|UndefinedBehaviorSanitizer|runtime error:|SUMMARY: AddressSanitizer)",
        res["stderr"],
    )
    if sanitizer_errors:
        ok = False
    return {
        "ok": ok,
        "exit_code": res["exit_code"],
        "timed_out": res["timed_out"],
        "duration_s": res["duration_s"],
        "summary": {
            "mode": m[-1][0] if m else None,
            "seed": int(m[-1][1]) if m else None,
            "checks": int(m[-1][2]) if m else None,
            "fails": int(m[-1][3]) if m else None,
            "result": m[-1][4] if m else None,
        },
        "sanitizer_markers": sorted(set(sanitizer_errors))[:10],
        "stdout_tail": safe_text(res["stdout"], 2500),
        "stderr_tail": safe_text(res["stderr"], 4000),
    }


def correctness_suite(work: Path, builds: Dict[str, Any], seed: int) -> Dict[str, Any]:
    out: Dict[str, Any] = {"ok": False, "sanitizer": [], "fast": []}
    if not builds.get("correctness_build_ok"):
        out["error"] = "correctness build failed"
        return out
    asan_env = {
        "ASAN_OPTIONS": "detect_leaks=1:halt_on_error=1:abort_on_error=0",
        "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1",
        "LSAN_OPTIONS": "detect_leaks=1",
        "LC_ALL": "C",
    }
    fast_env = {"LC_ALL": "C"}

    def run_suite(label: str, binary: Path, cases: List[Tuple[str, int]],
                  env: Dict[str, str], timeout: float) -> bool:
        all_ok = True
        for mode, s in cases:
            argv = [str(binary), mode]
            if mode != "boundary" and mode != "pattern":
                argv.append(str(s))
            r = run_command(argv, work, env=env, timeout=timeout)
            rec = parse_correctness(r)
            rec["case"] = mode
            rec["seed_arg"] = s if mode in ("random", "concurrency") else None
            (out["sanitizer"] if label == "sanitizer" else out["fast"]).append(rec)
            if not rec["ok"]:
                all_ok = False
                # Keep going in the other suite but stop this suite on failure
                # to avoid long cascades.
                break
        return all_ok

    seed1 = (seed ^ 0x9E3779B97F4A7C15) & 0xFFFFFFFFFFFFFFFF
    seed2 = (seed ^ 0xD1B54A32D192ED03) & 0xFFFFFFFFFFFFFFFF
    seed3 = (seed ^ 0x94D049BB133111EB) & 0xFFFFFFFFFFFFFFFF
    san_ok = run_suite(
        "sanitizer",
        work / "correctness_san",
        [("boundary", 0), ("random", seed1), ("pattern", 0),
         ("concurrency", seed1)],
        asan_env,
        600.0,
    )
    fast_ok = run_suite(
        "fast",
        work / "correctness_fast",
        [("boundary", 0), ("random", seed2), ("random", seed3),
         ("pattern", 0), ("concurrency", seed2)],
        fast_env,
        300.0,
    )
    out["ok"] = bool(san_ok and fast_ok)
    return out


def parse_bench_output(stdout: str) -> Optional[Dict[str, Any]]:
    obj = None
    for line in stdout.splitlines():
        line = line.strip()
        if not line.startswith("{"):
            continue
        try:
            cand = json.loads(line)
        except ValueError:
            continue
        if isinstance(cand, dict) and "scenario" in cand:
            obj = cand
    return obj


def percentile_nearest_rank(values: List[float], q: float) -> float:
    if not values:
        raise ValueError("empty sample set")
    s = sorted(values)
    idx = max(0, min(len(s) - 1, math.ceil(q * len(s)) - 1))
    return s[idx]


def stats_of(samples_ns: List[int]) -> Dict[str, Any]:
    f = [float(x) for x in samples_ns]
    return {
        "samples_ns": samples_ns,
        "n": len(f),
        "median_ns": statistics.median(f),
        "mean_ns": statistics.mean(f),
        "min_ns": min(f),
        "max_ns": max(f),
        "p95_ns": percentile_nearest_rank(f, 0.95),
        "stdev_ns": statistics.stdev(f) if len(f) > 1 else 0.0,
        "cv_percent": (100.0 * statistics.stdev(f) / statistics.mean(f))
        if len(f) > 1 and statistics.mean(f) > 0 else 0.0,
    }


def performance_suite(work: Path, builds: Dict[str, Any], seed: int,
                      rounds: int, timeout: float = 300.0) -> Dict[str, Any]:
    out: Dict[str, Any] = {
        "ok": False,
        "seed": seed,
        "rounds": rounds,
        "p95_guard_factor": P95_GUARD_FACTOR,
        "scenarios": {},
    }
    if not builds.get("benchmark_build_ok"):
        out["error"] = "benchmark build failed"
        return out
    base_bin = work / "baseline_bench"
    cand_bin = work / "candidate_bench"
    affinity = None
    try:
        aff = sorted(os.sched_getaffinity(0))
        if len(aff) >= 1:
            affinity = aff[0]
    except (AttributeError, OSError):
        pass
    out["pinned_cpu"] = affinity

    all_ok = True
    for scenario, cfg in BENCH_CONFIG.items():
        threshold = float(cfg["threshold"])
        args = list(cfg["args"])
        rec: Dict[str, Any] = {
            "scenario": scenario,
            "bench_args": args,
            "median_speedup_threshold": threshold,
            "p95_speedup_threshold": threshold * P95_GUARD_FACTOR,
            "rounds": [],
            "base_samples": [],
            "candidate_samples": [],
        }
        out["scenarios"][scenario] = rec
        for r in range(rounds):
            order = [("baseline", base_bin), ("candidate", cand_bin)]
            if r % 2 == 1:
                order.reverse()
            round_rec: Dict[str, Any] = {"round": r, "order": [x[0] for x in order]}
            rec["rounds"].append(round_rec)
            for label, binary in order:
                argv = [str(binary), *args, "--seed", str(seed)]
                rr = run_command(argv, work, env={"LC_ALL": "C"},
                                 timeout=timeout, affinity=affinity)
                parsed = parse_bench_output(rr["stdout"])
                ok = rr["exit_code"] == 0 and not rr["timed_out"] and \
                    parsed is not None and parsed.get("ok") is True
                round_rec[label] = {
                    "ok": ok,
                    "exit_code": rr["exit_code"],
                    "timed_out": rr["timed_out"],
                    "duration_s": rr["duration_s"],
                    "elapsed_ns": parsed.get("elapsed_ns") if parsed else None,
                    "setup_ns": parsed.get("setup_ns") if parsed else None,
                    "work_ns": parsed.get("work_ns") if parsed else None,
                    "digest": parsed.get("digest") if parsed else None,
                    "stderr_tail": safe_text(rr["stderr"], 2000),
                }
                if parsed is not None and parsed.get("ok") is True:
                    if label == "baseline":
                        rec["base_samples"].append(int(parsed["elapsed_ns"]))
                    else:
                        rec["candidate_samples"].append(int(parsed["elapsed_ns"]))
                else:
                    rec["failed"] = True
            # Digest equality is required for every pair of successful runs;
            # compare the accumulated sets at the end as well.
        digests_base = {x["baseline"].get("digest") for x in rec["rounds"]
                        if "baseline" in x}
        digests_cand = {x["candidate"].get("digest") for x in rec["rounds"]
                        if "candidate" in x}
        rec["baseline_digests"] = sorted(x for x in digests_base if x)
        rec["candidate_digests"] = sorted(x for x in digests_cand if x)
        digest_ok = bool(digests_base) and digests_base == digests_cand and \
            None not in digests_base and len(digests_base) == 1
        rec["digest_match"] = digest_ok
        sample_ok = len(rec["base_samples"]) == rounds and \
            len(rec["candidate_samples"]) == rounds
        rec["sample_ok"] = sample_ok

        if sample_ok:
            bs = stats_of(rec["base_samples"])
            cs = stats_of(rec["candidate_samples"])
            rec["baseline"] = bs
            rec["candidate"] = cs
            rec["speedup_median"] = bs["median_ns"] / cs["median_ns"] \
                if cs["median_ns"] > 0 else None
            rec["speedup_p95"] = bs["median_ns"] / cs["p95_ns"] \
                if cs["p95_ns"] > 0 else None
            rec["median_gate"] = bool(rec["speedup_median"] is not None
                                      and rec["speedup_median"] >= threshold)
            rec["p95_gate"] = bool(rec["speedup_p95"] is not None
                                   and rec["speedup_p95"] >= threshold * P95_GUARD_FACTOR)
        else:
            rec["median_gate"] = False
            rec["p95_gate"] = False
            rec["speedup_median"] = None
            rec["speedup_p95"] = None
        rec["ok"] = bool(rec.get("sample_ok") and digest_ok
                         and rec.get("median_gate") and rec.get("p95_gate")
                         and not rec.get("failed"))
        if not rec["ok"]:
            all_ok = False
    out["ok"] = all_ok
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description="VMArena verifier (order 22662)")
    ap.add_argument("--submission", required=True,
                    help="path to workspace containing include/ and src/")
    ap.add_argument("--json", default=None, help="write full JSON report here")
    ap.add_argument("--rounds", type=int, default=DEFAULT_ROUNDS)
    ap.add_argument("--seed", type=int, default=None,
                    help="64-bit scenario seed; random by default")
    ap.add_argument("--cc", default=os.environ.get("CC", "cc"))
    ap.add_argument("--work", default=None,
                    help="working directory (default: a fresh temp dir)")
    ap.add_argument("--keep-work", action="store_true")
    ap.add_argument("--skip-correctness", action="store_true")
    ap.add_argument("--skip-performance", action="store_true")
    args = ap.parse_args()

    started = utc_now()
    submission = Path(args.submission).resolve()
    seed = args.seed if args.seed is not None else secrets.randbits(63)
    if args.rounds < 2:
        print("--rounds must be >= 2 for median/p95", file=sys.stderr)
        return 2
    work_arg = Path(args.work).resolve() if args.work else None
    if work_arg is not None:
        if work_arg.exists():
            shutil.rmtree(work_arg)
        work_arg.mkdir(parents=True, exist_ok=True)
        work = work_arg
    else:
        work = Path(tempfile.mkdtemp(prefix="vma_verify_"))

    report: Dict[str, Any] = {
        "task": "VMArena (order 22662) performance optimization in OS kernel domain",
        "verifier_version": VERSION,
        "started_at": started,
        "finished_at": None,
        "submission": str(submission),
        "seed": seed,
        "rounds_requested": args.rounds,
        "thresholds": {
            "lookup_median_speedup": LOOKUP_THRESHOLD,
            "churn_median_speedup": CHURN_THRESHOLD,
            "p95_speedup": ">= 0.6 * median threshold relative to baseline median",
        },
        "bench_config": BENCH_CONFIG,
        "environment": machine_info(args.cc),
        "scope": None,
        "build": None,
        "correctness": None,
        "performance": None,
        "passed": False,
        "work_dir": str(work) if args.keep_work else None,
    }

    try:
        report["scope"] = prepare_workspace(submission, work)
        if not report["scope"].get("ok") and not (report["scope"].get("candidate_sources")):
            raise RuntimeError("submission has no usable source files")
        report["build"] = build_all(work, args.cc, report["scope"])
        if not report["build"].get("ok"):
            raise RuntimeError("required build failed")
        if not args.skip_correctness:
            report["correctness"] = correctness_suite(work, report["build"], seed)
            if not report["correctness"].get("ok"):
                raise RuntimeError("correctness suite failed")
        if not args.skip_performance:
            report["performance"] = performance_suite(work, report["build"], seed,
                                                      args.rounds)
            if not report["performance"].get("ok"):
                raise RuntimeError("performance gate failed")
        passed = bool(report["scope"].get("ok")
                      and report["build"].get("ok")
                      and (args.skip_correctness or report["correctness"].get("ok"))
                      and (args.skip_performance or report["performance"].get("ok")))
        report["passed"] = passed
        report["finished_at"] = utc_now()
    except Exception as exc:  # report partial evidence and fail cleanly
        report["error"] = str(exc)
        report["finished_at"] = utc_now()
        report["passed"] = False
    finally:
        if not args.keep_work:
            shutil.rmtree(work, ignore_errors=True)

    if args.json:
        out = Path(args.json).resolve()
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n",
                       encoding="utf-8")
        print(f"report: {out}")

    print("=" * 72)
    print(f"VMArena verifier {VERSION}  submission={submission}")
    print(f"seed={seed} rounds={args.rounds}")
    scope = report.get("scope") or {}
    print(f"scope_ok={scope.get('ok')} header_matches={scope.get('frozen_header_matches')} "
          f"modified_frozen={scope.get('modified_frozen_files')}")
    build = report.get("build") or {}
    print(f"build_ok={build.get('ok')}")
    corr = report.get("correctness") or {}
    if corr:
        for suite_name in ("sanitizer", "fast"):
            for rec in corr.get(suite_name, []):
                s = rec.get("summary", {})
                print(f"correctness/{suite_name}/{rec.get('case')}: ok={rec.get('ok')} "
                      f"checks={s.get('checks')} fails={s.get('fails')} "
                      f"duration={rec.get('duration_s')}s")
    perf = report.get("performance") or {}
    if perf:
        for name, rec in perf.get("scenarios", {}).items():
            print(f"perf/{name}: ok={rec.get('ok')} digest={rec.get('digest_match')} "
                  f"median_speedup={rec.get('speedup_median')} "
                  f"p95_speedup={rec.get('speedup_p95')} "
                  f"median_gate={rec.get('median_gate')} p95_gate={rec.get('p95_gate')}")
            if rec.get("baseline") and rec.get("candidate"):
                print(f"  baseline median={rec['baseline']['median_ns']:.0f}ns "
                      f"p95={rec['baseline']['p95_ns']:.0f}ns cv={rec['baseline']['cv_percent']:.2f}%")
                print(f"  candidate median={rec['candidate']['median_ns']:.0f}ns "
                      f"p95={rec['candidate']['p95_ns']:.0f}ns cv={rec['candidate']['cv_percent']:.2f}%")
    if report.get("error"):
        print(f"ERROR: {report['error']}")
    print(f"PASSED={report.get('passed')}")
    return 0 if report.get("passed") else 1


if __name__ == "__main__":
    raise SystemExit(main())
