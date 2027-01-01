#!/usr/bin/env python3
"""Deterministic 3-stage self-hosting bootstrap verification for Centurion (ccc).

Stage 1: Prebuilt host-compiled ccc binary passed via --stage1.
Stage 2: Stage 1 compiles all Centurion C++23 translation units at -O2 and links ccc-stage2.
Stage 3: Stage 2 compiles the identical source list and flags at -O2 and links ccc-stage3.
Fixed-point proof: Assert SHA-256(ccc-stage2) == SHA-256(ccc-stage3) and run a C++23 smoke test.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import glob
import hashlib
import os
import platform
import pathlib
import resource
import subprocess
import sys
import tempfile
import time


ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "vanguard"))
from vanguard.object_evidence import ObjectEvidence


def cache_enabled(label: str, coverage: bool) -> bool:
    """Always collect coverage from every stage-one compilation."""
    return bool(os.environ.get("CENTURION_BOOTSTRAP_CACHE")) and not (coverage and label == "stage2")


def input_files(root: pathlib.Path) -> list[pathlib.Path]:
    """Include full search trees to detect header additions and removals."""
    return [p for name in ("src", "include", "stdlib", "runtime")
            for p in (root / name).rglob("*") if p.is_file()]


def parse_args() -> argparse.Namespace:
    repo_root = pathlib.Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description="Verify deterministic 3-stage ccc self-hosting.")
    parser.add_argument(
        "--stage1",
        type=pathlib.Path,
        default=repo_root / "build" / "ccc",
        help="Path to the Stage-1 ccc compiler executable.",
    )
    parser.add_argument(
        "--work-dir",
        type=pathlib.Path,
        default=None,
        help="Directory for Stage-2/Stage-3 objects and binaries (uses a temporary directory if omitted).",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=4,
        help="Maximum number of parallel compile workers.",
    )
    parser.add_argument("--coverage", action="store_true", help="Require fresh stage-one coverage.")
    return parser.parse_args()


def collect_sources(repo_root: pathlib.Path) -> list[pathlib.Path]:
    srcs = [pathlib.Path(p) for p in glob.glob(str(repo_root / "src" / "compiler" / "*" / "*.cpp"))]
    runtime_src = repo_root / "runtime" / "cxxabi_runtime.cpp"
    srcs.append(runtime_src)
    return sorted(srcs)


def _disable_core_dumps() -> None:
    """Disable core dump generation so crashing bootstrap children do not trigger crash handlers."""
    # Linux ignores zero for piped core handlers. One byte prevents handler dispatch.
    resource.setrlimit(resource.RLIMIT_CORE, (1, 1))


def _raise_stack_limit() -> None:
    """Disable core dumps and raise subprocess stack limit to 64 MiB for deep recursive Sema frames."""
    _disable_core_dumps()
    target = 64 * 1024 * 1024
    try:
        soft, hard = resource.getrlimit(resource.RLIMIT_STACK)
        desired = target if hard == resource.RLIM_INFINITY else min(target, hard)
        if soft != resource.RLIM_INFINITY and soft < desired:
            resource.setrlimit(resource.RLIMIT_STACK, (desired, hard))
    except (ValueError, OSError):
        pass


def sha256_file(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


def compile_stage(
    cc: pathlib.Path,
    repo_root: pathlib.Path,
    runtime_obj: pathlib.Path,
    srcs: list[pathlib.Path],
    out_dir: pathlib.Path,
    jobs: int,
    label: str,
    coverage: bool,
    pending: list,
) -> list[pathlib.Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    t0 = time.monotonic()

    flags = [
        "--mode=hosted", "--target=x86_64-unknown-linux-gnu", "-std=c++23", "-O2",
        f'-DCOMPILER_SOURCE_DIR="{repo_root}"', f'-DCOMPILER_RUNTIME_OBJ_PATH="{runtime_obj}"',
        "-I", str(repo_root / "include"), "-isystem", str(repo_root / "stdlib"), "-c",
    ]
    evidence = None
    if cache_enabled(label, coverage):
        identity = [label, platform.machine(), platform.release(), sha256_file(cc), sha256_file(runtime_obj),
                    sha256_file(pathlib.Path(__file__)), *flags]
        evidence = ObjectEvidence(pathlib.Path(os.environ["CENTURION_BOOTSTRAP_CACHE"]), identity, input_files(repo_root))
    hits = set()

    def compile_one(src: pathlib.Path) -> tuple[pathlib.Path, pathlib.Path, int, str, bool]:
        rel = src.relative_to(repo_root).as_posix().replace("/", "_")
        obj = out_dir / (rel[:-4] + ".o")
        if evidence and evidence.restore(src, obj):
            return src, obj, 0, "", True
        cmd = [str(cc), *flags, str(src), "-o", str(obj)]
        if evidence:
            cmd.extend(["-MD", "-MF", str(obj.with_suffix(".d"))])
        res = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            errors="replace",
            timeout=240,
            check=False,
            preexec_fn=_raise_stack_limit,
        )
        return (src, obj, res.returncode, res.stderr, False)

    objs: list[pathlib.Path] = []
    fails: list[tuple[pathlib.Path, int, str]] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as ex:
        for src, obj, rc, err, reused in ex.map(compile_one, srcs):
            if reused:
                hits.add(src)
            if rc != 0:
                fails.append((src, rc, err))
            else:
                objs.append(obj)

    elapsed = time.monotonic() - t0
    print(f"[{label}] processed {len(objs)}/{len(srcs)} TUs in {elapsed:.1f}s (fails={len(fails)})", flush=True)
    if fails:
        for src, rc, err in fails[:10]:
            print(f"  FAIL ({rc}) {src}:\n{err[:1000]}", file=sys.stderr)
        raise RuntimeError(f"{label} failed to compile {len(fails)} translation unit(s)")
    print(f"[{label}] reused {len(hits)}/{len(srcs)} objects", flush=True)
    if evidence:
        pending.append((evidence, [(src, obj) for src, obj in zip(srcs, objs) if src not in hits]))
    return sorted(objs)


def link_compiler(objs: list[pathlib.Path], out_bin: pathlib.Path, label: str) -> str:
    cmd = [
        "/usr/bin/clang++",
        "-nostdlib++",
        "-pthread",
        *[str(o) for o in objs],
        "-lc",
        "-lm",
        "-lpthread",
        "-lgcc_s",
        "-o",
        str(out_bin),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=120, check=False)
    if res.returncode != 0:
        print(f"[{label}] LINK FAIL ({res.returncode}):\n{res.stderr[:2000]}", file=sys.stderr)
        raise RuntimeError(f"{label} failed to link")
    digest = sha256_file(out_bin)
    print(f"[{label}] linked {out_bin} size={out_bin.stat().st_size} sha256={digest}", flush=True)
    return digest


def run_smoke_test(cc: pathlib.Path, repo_root: pathlib.Path, work_dir: pathlib.Path, label: str) -> None:
    src = work_dir / "stage3_smoke.cpp"
    obj = work_dir / "stage3_smoke.o"
    exe = work_dir / "stage3_smoke"
    src.write_text(
        "#include <memory>\n"
        "#include <string>\n"
        "#include <vector>\n"
        "static int sum_vec(const std::vector<int>& v) {\n"
        "    int total = 0;\n"
        "    for (int x : v) total += x;\n"
        "    return total;\n"
        "}\n"
        "int main() {\n"
        "    auto s = std::make_unique<std::string>(\"centurion\");\n"
        "    std::vector<int> v{10, 12, 20};\n"
        "    return (s->size() == 9u && sum_vec(v) == 42) ? 0 : 1;\n"
        "}\n",
        encoding="utf-8",
    )
    comp = subprocess.run(
        [
            str(cc),
            "--mode=hosted",
            "--target=x86_64-unknown-linux-gnu",
            "-std=c++23",
            "-O2",
            "-I",
            str(repo_root / "include"),
            "-isystem",
            str(repo_root / "stdlib"),
            "-c",
            str(src),
            "-o",
            str(obj),
        ],
        capture_output=True,
        text=True,
        errors="replace",
        timeout=60,
        check=False,
        preexec_fn=_raise_stack_limit,
    )
    if comp.returncode != 0:
        raise RuntimeError(f"{label} smoke compile failed:\n{comp.stderr}")
    runtime_obj = repo_root / "build" / "ccc_cxxabi.o"
    link = subprocess.run(
        [
            "/usr/bin/clang++",
            "-nostdlib++",
            str(obj),
            str(runtime_obj),
            "-lc",
            "-lm",
            "-lpthread",
            "-lgcc_s",
            "-o",
            str(exe),
        ],
        capture_output=True,
        text=True,
        errors="replace",
        timeout=60,
        check=False,
    )
    if link.returncode != 0:
        raise RuntimeError(f"{label} smoke link failed:\n{link.stderr}")
    run = subprocess.run(
        [str(exe)],
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
        preexec_fn=_disable_core_dumps,
    )
    if run.returncode != 0:
        raise RuntimeError(f"{label} smoke binary exited with code {run.returncode}")
    print(f"[{label}] C++23 smoke test passed (rc=0)", flush=True)


def run_bootstrap(stage1: pathlib.Path, work_dir: pathlib.Path, jobs: int, coverage: bool = False) -> int:
    repo_root = pathlib.Path(__file__).resolve().parents[2]
    stage1 = stage1.resolve()
    work_dir = work_dir.resolve()
    runtime_obj = stage1.parent / "ccc_cxxabi.o"
    if not runtime_obj.exists():
        runtime_obj = repo_root / "build" / "ccc_cxxabi.o"

    if not stage1.exists():
        print(f"Stage-1 compiler not found: {stage1}", file=sys.stderr)
        return 1

    srcs = collect_sources(repo_root)
    print(f"Discovered {len(srcs)} Centurion C++23 translation units", flush=True)

    pending = []
    s2_objs = compile_stage(stage1, repo_root, runtime_obj, srcs, work_dir / "stage2_objs", jobs, "stage2", coverage, pending)
    s2_bin = work_dir / "ccc-stage2"
    s2_hash = link_compiler(s2_objs, s2_bin, "stage2")

    usage_res = subprocess.run(
        [str(s2_bin)],
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
        check=False,
        preexec_fn=_disable_core_dumps,
    )
    if usage_res.returncode != 2:
        print(
            f"[stage2 usage] expected rc=2, got rc={usage_res.returncode}:\n{usage_res.stderr[:1000]}",
            file=sys.stderr,
        )
        return 2
    print("[stage2 usage] passed (rc=2, clean CompileOptions teardown)", flush=True)
    run_smoke_test(s2_bin, repo_root, work_dir, "stage2")

    s3_objs = compile_stage(s2_bin, repo_root, runtime_obj, srcs, work_dir / "stage3_objs", jobs, "stage3", coverage, pending)
    s3_bin = work_dir / "ccc-stage3"
    s3_hash = link_compiler(s3_objs, s3_bin, "stage3")

    if s2_hash != s3_hash:
        print(f"MISMATCH: stage2={s2_hash} stage3={s3_hash}", file=sys.stderr)
        for o2, o3 in zip(s2_objs, s3_objs):
            if o2.read_bytes() != o3.read_bytes():
                print(
                    f"FIRST DIFF: {o2.name} size2={o2.stat().st_size} size3={o3.stat().st_size}",
                    file=sys.stderr,
                )
                break
        return 3

    print(f"[FIXED-POINT PASS] SHA-256(ccc-stage2) == SHA-256(ccc-stage3) == {s2_hash}", flush=True)
    run_smoke_test(s3_bin, repo_root, work_dir, "stage3")
    # Publish only after the fixed point and both smoke tests pass.
    for evidence, entries in pending:
        current = {str(p): sha256_file(p) for p in input_files(repo_root)}
        if current != evidence.inputs:
            raise RuntimeError("Bootstrap inputs changed during verification")
        for src, obj in entries:
            evidence.store(src, obj, obj.with_suffix(".d"))
    return 0


def main() -> int:
    _disable_core_dumps()
    args = parse_args()
    if args.work_dir is not None:
        args.work_dir.mkdir(parents=True, exist_ok=True)
        return run_bootstrap(args.stage1, args.work_dir, args.jobs, args.coverage)
    with tempfile.TemporaryDirectory(prefix="ccc_3stage_") as tmp:
        return run_bootstrap(args.stage1, pathlib.Path(tmp), args.jobs, args.coverage)


if __name__ == "__main__":
    raise SystemExit(main())
