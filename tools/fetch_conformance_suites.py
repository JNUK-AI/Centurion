#!/usr/bin/env python3
"""Fetch pinned open-source C++23 conformance suites via git sparse checkout."""

from __future__ import annotations

import argparse
import datetime
import json
import pathlib
import shutil
import subprocess
import sys

LLVM_URL = "https://github.com/llvm/llvm-project.git"
GCC_URL = "https://github.com/gcc-mirror/gcc.git"

LIBCXX_SPARSE_PATHS: list[str] = [
    "libcxx/test/support",
    "libcxx/test/std/algorithms",
    "libcxx/test/std/atomics",
    "libcxx/test/std/concepts",
    "libcxx/test/std/containers/associative",
    "libcxx/test/std/containers/container.adaptors",
    "libcxx/test/std/containers/sequences/array",
    "libcxx/test/std/containers/sequences/deque",
    "libcxx/test/std/containers/sequences/forwardlist",
    "libcxx/test/std/containers/sequences/list",
    "libcxx/test/std/containers/sequences/vector",
    "libcxx/test/std/containers/unord",
    "libcxx/test/std/containers/views",
    "libcxx/test/std/diagnostics/assertions",
    "libcxx/test/std/diagnostics/stacktrace",
    "libcxx/test/std/diagnostics/syserr",
    "libcxx/test/std/input.output",
    "libcxx/test/std/iterators",
    "libcxx/test/std/language.support",
    "libcxx/test/std/localization",  # uk-compat: upstream libc++ path
    "libcxx/test/std/numerics/bit",
    "libcxx/test/std/numerics/c.math",
    "libcxx/test/std/numerics/cfenv",
    "libcxx/test/std/numerics/complex.number",
    "libcxx/test/std/numerics/numarray",
    "libcxx/test/std/numerics/numbers",
    "libcxx/test/std/numerics/numeric.ops",
    "libcxx/test/std/numerics/rand",
    "libcxx/test/std/ranges",
    "libcxx/test/std/re",
    "libcxx/test/std/strings/basic.string",
    "libcxx/test/std/strings/c.strings",
    "libcxx/test/std/strings/string.view",
    "libcxx/test/std/thread",
    "libcxx/test/std/time",
    "libcxx/test/std/utilities/allocator.adaptor",
    "libcxx/test/std/utilities/any",
    "libcxx/test/std/utilities/charconv",
    "libcxx/test/std/utilities/expected",
    "libcxx/test/std/utilities/expol",
    "libcxx/test/std/utilities/format",
    "libcxx/test/std/utilities/function.objects",
    "libcxx/test/std/utilities/memory",
    "libcxx/test/std/utilities/meta",
    "libcxx/test/std/utilities/optional",
    "libcxx/test/std/utilities/ratio",
    "libcxx/test/std/utilities/template.bitset",
    "libcxx/test/std/utilities/time",
    "libcxx/test/std/utilities/tuple",
    "libcxx/test/std/utilities/type.index",
    "libcxx/test/std/utilities/utility",
    "libcxx/test/std/utilities/variant",
]

GCC_SPARSE_PATHS: list[str] = [
    "gcc/testsuite/g++.dg/cpp23",
    "gcc/testsuite/g++.dg/cpp2a",
    "gcc/testsuite/g++.dg/cpp2b",
    "gcc/testsuite/g++.dg/concepts",
    "gcc/testsuite/g++.dg/coroutines",
]


def run_git(args: list[str], cwd: pathlib.Path | None = None) -> subprocess.CompletedProcess[str]:
    """Run a git command and capture output."""
    return subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True, check=False)


def parse_suites_arg(raw: str) -> set[str]:
    """Parse comma-separated suite names into a validated set."""
    valid = {"clang", "gcc", "libcxx"}
    tokens = {tok.strip().lower() for tok in raw.split(",") if tok.strip()}
    if not tokens or "all" in tokens:
        return set(valid)
    unknown = tokens - valid
    if unknown:
        raise ValueError(f"Unknown suite names: {', '.join(sorted(unknown))}")
    return tokens


def sync_sparse_repo(
    url: str,
    ref: str,
    dest: pathlib.Path,
    sparse_paths: list[str],
    force: bool,
) -> dict:
    """Clone or update a sparse git checkout at a pinned branch or tag."""
    if force and dest.exists():
        shutil.rmtree(dest)

    if not (dest / ".git").exists():
        dest.parent.mkdir(parents=True, exist_ok=True)
        clone_res = run_git(
            [
                "clone",
                "--filter=blob:none",
                "--no-checkout",
                "--depth",
                "1",
                "--branch",
                ref,
                url,
                str(dest),
            ]
        )
        if clone_res.returncode != 0:
            raise RuntimeError(f"git clone failed for {url} ({ref}):\n{clone_res.stderr.strip()}")

        init_res = run_git(["-C", str(dest), "sparse-checkout", "init", "--cone"])
        if init_res.returncode != 0:
            raise RuntimeError(f"git sparse-checkout init failed for {dest}:\n{init_res.stderr.strip()}")
    else:
        existing_paths = run_git(["-C", str(dest), "sparse-checkout", "list"])
        if existing_paths.returncode == 0:
            merged = sorted(set(existing_paths.stdout.splitlines()) | set(sparse_paths))
            sparse_paths = merged

    set_res = run_git(["-C", str(dest), "sparse-checkout", "set", *sparse_paths])
    if set_res.returncode != 0:
        raise RuntimeError(f"git sparse-checkout set failed for {dest}:\n{set_res.stderr.strip()}")

    co_res = run_git(["-C", str(dest), "checkout"])
    if co_res.returncode != 0:
        raise RuntimeError(f"git checkout failed for {dest}:\n{co_res.stderr.strip()}")

    sha_res = run_git(["-C", str(dest), "rev-parse", "HEAD"])
    if sha_res.returncode != 0:
        raise RuntimeError(f"git rev-parse HEAD failed for {dest}:\n{sha_res.stderr.strip()}")

    return {
        "url": url,
        "ref": ref,
        "commit": sha_res.stdout.strip(),
        "sparse_paths": sparse_paths,
        "updated_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC"),
    }


def print_status(cache_dir: pathlib.Path) -> int:
    """Print cached conformance suite status and manifest without network calls."""
    manifest_path = cache_dir / "manifest.json"
    print(f"Cache directory: {cache_dir}")
    if not manifest_path.exists():
        print("Manifest: not found (run fetch_conformance_suites.py to populate cache)")
        return 0

    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    print(json.dumps(data, indent=2))
    for repo_name in ("llvm-project", "gcc"):
        repo_dir = cache_dir / repo_name
        present = (repo_dir / ".git").exists()
        print(f"Repo {repo_name}: {'present' if present else 'missing'}")
    return 0


def _build_parser() -> argparse.ArgumentParser:
    """Create the CLI argument parser for conformance suite fetching."""
    parser = argparse.ArgumentParser(description="Fetch external open-source C++23 conformance suites")
    parser.add_argument("--cache-dir", default=".conformance-cache", help="Target cache directory (git-ignored)")
    parser.add_argument("--suites", default="all", help="Comma-separated suites to fetch: clang,gcc,libcxx or all")
    parser.add_argument("--llvm-ref", default="llvmorg-20.1.0", help="LLVM git tag or branch")
    parser.add_argument("--gcc-ref", default="releases/gcc-15.2.0", help="GCC git tag or branch")
    parser.add_argument("--force", action="store_true", help="Remove and re-clone selected repositories")
    parser.add_argument("--status", action="store_true", help="Show cache status and manifest without fetching")
    return parser


def _load_manifest(manifest_path: pathlib.Path) -> dict:
    """Load an existing manifest JSON dictionary or return an empty dict."""
    if not manifest_path.exists():
        return {}
    try:
        return json.loads(manifest_path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return {}


def _sync_requested_suites(args: argparse.Namespace, suites: set[str], cache_dir: pathlib.Path, manifest: dict) -> None:
    """Fetch requested LLVM and GCC sparse repositories into cache_dir."""
    llvm_paths: list[str] = []
    if "clang" in suites:
        llvm_paths.append("clang/test/CXX")
    if "libcxx" in suites:
        llvm_paths.extend(LIBCXX_SPARSE_PATHS)
    if llvm_paths:
        print(f"Fetching LLVM sparse paths ({args.llvm_ref})...")
        manifest["llvm"] = sync_sparse_repo(
            url=LLVM_URL, ref=args.llvm_ref, dest=cache_dir / "llvm-project", sparse_paths=llvm_paths, force=args.force
        )
        print(f"  LLVM commit: {manifest['llvm']['commit']}")
    if "gcc" in suites:
        print(f"Fetching GCC sparse paths ({args.gcc_ref})...")
        manifest["gcc"] = sync_sparse_repo(
            url=GCC_URL, ref=args.gcc_ref, dest=cache_dir / "gcc", sparse_paths=GCC_SPARSE_PATHS, force=args.force
        )
        print(f"  GCC commit:  {manifest['gcc']['commit']}")


def main() -> int:
    """Parse CLI arguments and fetch or inspect external conformance suites."""
    args = _build_parser().parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    raw_cache = pathlib.Path(args.cache_dir)
    cache_dir = raw_cache if raw_cache.is_absolute() else (root / raw_cache).resolve()
    if args.status:
        return print_status(cache_dir)
    try:
        suites = parse_suites_arg(args.suites)
    except ValueError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 2
    cache_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = cache_dir / "manifest.json"
    manifest = _load_manifest(manifest_path)
    try:
        _sync_requested_suites(args, suites, cache_dir, manifest)
    except RuntimeError as exc:
        print(f"Fetch failed: {exc}", file=sys.stderr)
        return 1
    manifest["suites_requested"] = sorted(suites)
    manifest["generated_utc"] = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote manifest: {manifest_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
