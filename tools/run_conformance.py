#!/usr/bin/env python3
"""Run Layer 1 (Clang/GCC C++23) and Layer 2 (libc++ stdlib) black-box conformance suites."""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile

_TOOLS_DIR = str(pathlib.Path(__file__).resolve().parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from conformance_report import (  # noqa: E402
    build_failure_histograms,
    build_report,
    load_baseline,
    render_markdown,
    save_baseline,
)
from conformance_specs import (  # noqa: E402
    CCC_SYNTAX_TEMPLATES,
    CLANG_BOOKMARK_RE,
    CLANG_CPP23_ERR_RE,
    CLANG_CPP23_STDS,
    CLANG_CPP26_ONLY_STDS,
    CLANG_DIAG_DIRECTIVE_RE,
    CLANG_STD_RUN_RE,
    CPP_SOURCE_SUFFIXES,
    DIAG_LINE_RE,
    GCC_DG_DO_RE,
    GCC_DG_ERR_RE,
    GCC_OLD_ONLY_TARGET_RE,
    GCC_TARGET_CPP26_RE,
    LIBCXX_REQUIRES_CPP26_RE,
    LIBCXX_UNSUPPORTED_CPP23_RE,
    SPLIT_FILE_MODULE_RUN_RE,
    SPLIT_FILE_SECTION_RE,
    SYNTAX_ERR_KEYWORDS,
    Outcome,
    TestResult,
    TestSpec,
    _disable_core_dumps,
    _raise_stack_limit,
    classify_iso_purity,
    extract_clang_expected_errors,
    extract_gcc_expected_errors,
    map_libcxx_header_bucket,
    parse_clang_test,
    parse_gcc_test,
    parse_libcxx_test,
    parse_split_files,
    read_text_lossy,
)


def _is_ccc_syntax_diag(msg: str) -> bool:
    return any(msg.startswith(tmpl) for tmpl in CCC_SYNTAX_TEMPLATES)


def _parse_stderr_diags(stderr_text: str) -> list[tuple[str, int, str]]:
    diags: list[tuple[str, int, str]] = []
    for line in stderr_text.splitlines():
        m = DIAG_LINE_RE.match(line.strip())
        if not m:
            continue
        fname = pathlib.Path(m.group(1)).name
        lineno = int(m.group(2))
        msg = m.group(4).strip()
        lower = msg.lower()
        if lower.startswith("note:") or lower.startswith("warning:"):
            continue
        if lower.startswith("error: "):
            msg = msg[7:].strip()
        diags.append((fname, lineno, msg))
    return diags


def _classify_positive_compile_failure(stderr_text: str, mode: str) -> str:
    """Classify a failed compile invocation into a failure histogram category."""
    lower = stderr_text.lower()
    if mode != "ccc":
        if any(tok in lower for tok in ("undefined reference", "linker command failed", "ld:")):
            return "codegen_link_fail"
        if any(tok in lower for tok in ("error: expected", "syntax error", "stray '")):
            return "syntax_error"
        return "sema_reject"
    diags = _parse_stderr_diags(stderr_text)
    if diags and all(_is_ccc_syntax_diag(msg) for _, _, msg in diags):
        return "syntax_error"
    if any(msg.startswith(("Internal verifier", "ELF64")) or "link" in msg.lower() for _, _, msg in diags):
        return "codegen_link_fail"
    if diags:
        return "sema_reject"
    if any(tok in lower for tok in ("ld", "undefined reference", "elf64")):
        return "codegen_link_fail"
    return "sema_reject"


def _diags_are_all_syntax(diags: list[tuple[str, int, str]]) -> bool:
    return bool(diags) and all(_is_ccc_syntax_diag(msg) for _, _, msg in diags)


def _classify_negative_zero_rc(spec: TestSpec, stderr_text: str) -> Outcome:
    if spec.path.name.endswith(".verify.cpp") and stderr_text.strip():
        diags = _parse_stderr_diags(stderr_text)
        if diags and not _diags_are_all_syntax(diags):
            return Outcome("PASS", False, False, "expected warning diagnostic rc=0", iso_status="PASS")
    return Outcome("FAIL", False, False, "unexpected compile success", "missing_diag", iso_status="FAIL")


def _classify_negative_result(spec: TestSpec, compile_rc: int, stderr_text: str) -> Outcome:
    """Classify subprocess results for a negative (ill-formed) test."""
    if compile_rc == 0:
        return _classify_negative_zero_rc(spec, stderr_text)
    if compile_rc != 1:
        return Outcome("FAIL", False, False, f"non-diagnostic failure rc={compile_rc}", "crash", iso_status="FAIL")
    if not stderr_text.strip():
        return Outcome("PASS", False, False, "expected diagnostic rc=1", iso_status="PASS")
    diags = _parse_stderr_diags(stderr_text)
    if spec.mode == "ccc" and not spec.allows_syntax_error and _diags_are_all_syntax(diags):
        return Outcome("FAIL", False, False, "rejected by syntax/lexer error instead of semantic diagnostic", "syntax_error", iso_status="FAIL")
    if spec.expected_error_lines and not spec.allows_any_line:
        return _match_expected_diag_line(spec, diags)
    return Outcome("PASS", False, False, "expected diagnostic rc=1", iso_status="PASS")


def _match_expected_diag_line(spec: TestSpec, diags: list[tuple[str, int, str]]) -> Outcome:
    """Verify emitted diagnostics land within one line of an expected error."""
    target_name = spec.path.name
    for fname, _ in spec.split_files:
        if pathlib.PurePosixPath(fname).suffix in CPP_SOURCE_SUFFIXES:
            target_name = pathlib.PurePosixPath(fname).name
            break
    matched = [d for d in diags if d[0] == target_name] or diags
    valid_hit = any(
        any(abs(ln - exp) <= 1 for exp in spec.expected_error_lines)
        and not (spec.mode == "ccc" and not spec.allows_syntax_error and _is_ccc_syntax_diag(msg))
        for _, ln, msg in matched
    )
    if valid_hit:
        return Outcome("PASS", False, False, "expected diagnostic rc=1", iso_status="PASS")
    actual_lines = sorted({ln for _, ln, _ in matched})
    return Outcome("FAIL", False, False, f"diagnostic lines {actual_lines} missed expected {list(spec.expected_error_lines)}", "wrong_diag_line", iso_status="PASS")


def _classify_run_result(run_rc: int | None) -> Outcome:
    """Classify subprocess results for a positive_run executable invocation."""
    if run_rc is None:
        return Outcome("FAIL", False, False, "missing runtime exit code", "runtime_abort", iso_status="FAIL")
    if run_rc in {-6, 134}:
        return Outcome("FAIL", False, False, f"runtime assert abort rc={run_rc}", "runtime_abort", iso_status="FAIL")
    if run_rc < 0 or run_rc >= 128:
        return Outcome("FAIL", True, False, f"runtime crash rc={run_rc}", "runtime_crash", False, True, "FAIL")
    if run_rc != 0:
        return Outcome("FAIL", False, False, f"runtime exit rc={run_rc}", "runtime_abort", iso_status="FAIL")
    return Outcome("PASS", False, False, "run ok", iso_status="PASS")


def classify_process_result(  # clean-allow: CC-002
    spec: TestSpec, compile_rc: int | None, run_rc: int | None, timed_out: bool, output_exists: bool, stderr_text: str = ""
) -> Outcome:
    """Classify subprocess return codes, treating crashes and timeouts as FAIL."""
    if timed_out:
        return Outcome("FAIL", False, True, "timeout", "timeout", iso_status="FAIL")
    if compile_rc is None:
        return Outcome("FAIL", False, False, "missing compile exit code", "crash", iso_status="FAIL")
    if compile_rc < 0 or compile_rc >= 128:
        return Outcome("FAIL", True, False, f"compiler crash rc={compile_rc}", "compiler_ice", True, False, "FAIL")
    if spec.kind == "negative":
        return _classify_negative_result(spec, compile_rc, stderr_text)
    if compile_rc != 0 or not output_exists:
        return Outcome("FAIL", False, False, f"compile failed rc={compile_rc}", _classify_positive_compile_failure(stderr_text, spec.mode), iso_status="FAIL")
    if spec.kind == "positive_compile":
        return Outcome("PASS", False, False, "compile ok", iso_status="PASS")
    return _classify_run_result(run_rc)


_MOD_DECL_RE = re.compile(r"^\s*(?:export\s+)?module\s+([A-Za-z_][A-Za-z0-9_.:]*)\s*;", re.M)


def _make_test_result(spec: TestSpec, out: Outcome) -> TestResult:
    """Wrap a classified Outcome into a full TestResult record."""
    return TestResult(
        spec.test_id,
        spec.suite,
        spec.bucket,
        spec.kind,
        spec.mode,
        out.status,
        out.crash,
        out.timeout,
        out.detail,
        out.failure_category,
        out.compiler_crash,
        out.runtime_crash,
        spec.iso_pure,
        out.iso_status,
        spec.non_iso_reason,
    )


def _stage_split_files(spec: TestSpec, tmp_dir: pathlib.Path) -> tuple[list[tuple[pathlib.Path, str]], str | None]:
    """Write split-file entries into tmp_dir and return staged C++ units or an error."""
    tmp_resolved = tmp_dir.resolve()
    split_cpp_paths: list[tuple[pathlib.Path, str]] = []
    for rel_name, content in spec.split_files:
        dest = (tmp_dir / rel_name).resolve()
        if tmp_resolved not in dest.parents and dest != tmp_resolved:
            return [], "unsafe split-file path"
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(content, encoding="utf-8")
        if dest.suffix in CPP_SOURCE_SUFFIXES:
            split_cpp_paths.append((dest, content))
    if not split_cpp_paths:
        return [], "missing split-file translation unit"
    return split_cpp_paths, None


def _compile_split_modules(  # clean-allow: CC-002
    split_cpp_paths: list[tuple[pathlib.Path, str]],
    tmp_dir: pathlib.Path,
    ccc: pathlib.Path,
    stdlib_dir: pathlib.Path,
    timeout_s: float,
    mode: str,
) -> pathlib.Path:
    """Precompile module interface units in split files and return the entry source path."""
    units = [(p, _MOD_DECL_RE.search(c)) for p, c in split_cpp_paths[:-1]]
    if mode != "host-header-audit" and len(split_cpp_paths) > 1 and any(m is not None for _, m in units):
        for unit_path, mod_match in units:
            if mod_match is None:
                continue
            bmi_out = tmp_dir / (mod_match.group(1).replace(":", "-") + ".bmi")
            bmi_cmd = [
                str(ccc), "--mode=hosted", "--target=x86_64-unknown-linux-gnu", "-std=c++23",
                "--emit-bmi", f"-fmodule-path={tmp_dir}", "-I", str(tmp_dir),
                "-isystem", str(stdlib_dir), str(unit_path), "-o", str(bmi_out),
            ]
            try:
                subprocess.run(bmi_cmd, capture_output=True, encoding="utf-8", errors="replace", timeout=timeout_s, check=False, preexec_fn=_raise_stack_limit)
            except subprocess.TimeoutExpired as exc:
                _ = exc
        return split_cpp_paths[-1][0]
    return split_cpp_paths[0][0]


def _build_compile_cmd(  # clean-allow: CC-002
    spec: TestSpec,
    ccc: pathlib.Path,
    host_cxx: pathlib.Path,
    stdlib_dir: pathlib.Path,
    extra_include_dir: pathlib.Path,
    libcxx_support: pathlib.Path,
    source_path: pathlib.Path,
    out_path: pathlib.Path,
    is_compile_only: bool,
) -> list[str]:
    """Construct the host-audit or ccc compiler command line for a test."""
    if spec.mode == "host-header-audit":
        cmd = [str(host_cxx), "-std=c++23", "-nostdinc++", "-fvisibility=hidden", "-pthread", "-isystem", str(stdlib_dir), "-I", str(extra_include_dir), "-pedantic-errors"]
        if spec.split_files:
            cmd.extend(["-I", str(spec.path.parent)])
        if libcxx_support.exists():
            cmd.extend(["-I", str(libcxx_support)])
        if is_compile_only:
            cmd.append("-c")
        return [*cmd, str(source_path), "-o", str(out_path)]
    cmd = [
        str(ccc), "--mode=hosted", "--target=x86_64-unknown-linux-gnu", "-std=c++23",
        "-c" if is_compile_only else "--emit-exe", "-I", str(extra_include_dir), "-isystem", str(stdlib_dir),
    ]
    if spec.split_files:
        cmd.extend(["-I", str(spec.path.parent)])
    if spec.suite.startswith("libcxx-stdlib") and libcxx_support.exists():
        cmd.extend(["-I", str(libcxx_support)])
    return [*cmd, str(source_path), "-o", str(out_path)]


def _run_compiled_binary(out_path: pathlib.Path, tmp_dir: pathlib.Path, timeout_s: float) -> tuple[int | None, bool]:
    """Execute a compiled positive_run binary and return (exit_code, timed_out)."""
    try:
        proc = subprocess.run([str(out_path)], capture_output=True, encoding="utf-8", errors="replace", timeout=timeout_s, check=False, cwd=tmp_dir, preexec_fn=_disable_core_dumps)
        return proc.returncode, False
    except subprocess.TimeoutExpired:
        return None, True


def execute_single_test(  # clean-allow: CC-002
    spec: TestSpec,
    ccc: pathlib.Path,
    host_cxx: pathlib.Path,
    stdlib_dir: pathlib.Path,
    cache_dir: pathlib.Path,
    timeout_s: float,
) -> TestResult:
    """Execute one classified conformance test in an isolated temporary directory."""
    if spec.kind == "skip":
        return TestResult(spec.test_id, spec.suite, spec.bucket, spec.kind, spec.mode, "SKIP", False, False, "skipped")

    libcxx_support = cache_dir / "llvm-project" / "libcxx" / "test" / "support"
    with tempfile.TemporaryDirectory(prefix="ccc_conf_") as tmp:
        tmp_dir = pathlib.Path(tmp)
        is_compile_only = spec.kind in {"positive_compile", "negative"}
        out_path = tmp_dir / ("out.o" if is_compile_only else "out.exe")
        source_path = spec.path
        extra_include_dir = spec.path.parent
        if spec.split_files:
            split_units, err = _stage_split_files(spec, tmp_dir)
            if err is not None:
                return TestResult(spec.test_id, spec.suite, spec.bucket, spec.kind, spec.mode, "FAIL", False, False, err)
            source_path = _compile_split_modules(split_units, tmp_dir, ccc, stdlib_dir, timeout_s, spec.mode)
            extra_include_dir = tmp_dir

        cmd = _build_compile_cmd(spec, ccc, host_cxx, stdlib_dir, extra_include_dir, libcxx_support, source_path, out_path, is_compile_only)
        try:
            comp_proc = subprocess.run(cmd, capture_output=True, encoding="utf-8", errors="replace", timeout=timeout_s, check=False, preexec_fn=_raise_stack_limit)
        except subprocess.TimeoutExpired:
            return _make_test_result(spec, classify_process_result(spec, None, None, timed_out=True, output_exists=False))

        run_rc: int | None = None
        timed_out = False
        out_exists = out_path.exists()
        if spec.kind == "positive_run" and comp_proc.returncode == 0 and out_exists:
            run_rc, timed_out = _run_compiled_binary(out_path, tmp_dir, timeout_s)
        out = classify_process_result(spec, comp_proc.returncode, run_rc, timed_out=timed_out, output_exists=out_exists, stderr_text=comp_proc.stderr)
        return _make_test_result(spec, out)


def _record_spec_if_accepted(
    spec: TestSpec,
    specs: list[TestSpec],
    bucket_counts: dict[tuple[str, str], int],
    bucket_filter: str,
    max_tests_per_bucket: int,
) -> None:
    if bucket_filter and bucket_filter not in spec.bucket:
        return
    if max_tests_per_bucket > 0 and spec.kind != "skip":
        key = (spec.suite, spec.bucket)
        cnt = bucket_counts.get(key, 0)
        if cnt >= max_tests_per_bucket:
            return
        bucket_counts[key] = cnt + 1
    specs.append(spec)


def _discover_clang(cache_dir: pathlib.Path, accept: object) -> None:
    cxx_root = cache_dir / "llvm-project" / "clang" / "test" / "CXX"
    if not cxx_root.exists():
        return
    for path in sorted(cxx_root.rglob("*")):
        if not path.is_file() or path.suffix not in CPP_SOURCE_SUFFIXES:
            continue
        rel = path.relative_to(cxx_root).as_posix()
        bucket = rel.split("/")[0] if "/" in rel else "root"
        accept(parse_clang_test(path, test_id=f"clang-cxx::{rel}", bucket=bucket, mode="ccc"))


def _discover_gcc(cache_dir: pathlib.Path, gcc_subdirs: list[str], accept: object) -> None:
    dg_root = cache_dir / "gcc" / "gcc" / "testsuite" / "g++.dg"
    if not dg_root.exists():
        return
    for subdir in gcc_subdirs:
        sub_path = dg_root / subdir
        if not sub_path.exists():
            continue
        for path in sorted(sub_path.rglob("*")):
            if not path.is_file() or path.suffix not in CPP_SOURCE_SUFFIXES:
                continue
            rel = path.relative_to(dg_root).as_posix()
            accept(parse_gcc_test(path, test_id=f"gcc-cpp23::{rel}", bucket=subdir, mode="ccc"))


def _discover_libcxx(cache_dir: pathlib.Path, libcxx_mode: str, available_headers: set[str] | None, accept: object) -> None:
    std_root = cache_dir / "llvm-project" / "libcxx" / "test" / "std"
    if not std_root.exists():
        return
    modes = ["host-header-audit", "ccc"] if libcxx_mode == "both" else [libcxx_mode]
    for path in sorted(std_root.rglob("*.cpp")):
        if not path.is_file():
            continue
        rel = path.relative_to(std_root).as_posix()
        header_bucket = map_libcxx_header_bucket(rel, available_headers=available_headers)
        if header_bucket is None:
            continue
        for mode in modes:
            suite_name = f"libcxx-stdlib[{mode}]"
            accept(parse_libcxx_test(path, test_id=f"{suite_name}::{rel}", bucket=header_bucket, mode=mode))


def discover_tests(  # clean-allow: CC-002
    cache_dir: pathlib.Path,
    suites: set[str],
    gcc_subdirs: list[str],
    libcxx_mode: str,
    bucket_filter: str,
    max_tests_per_bucket: int,
    stdlib_dir: pathlib.Path | None = None,
) -> list[TestSpec]:
    """Discover and classify external conformance tests from the cache directory."""
    specs: list[TestSpec] = []
    bucket_counts: dict[tuple[str, str], int] = {}
    available_headers: set[str] | None = None
    if stdlib_dir is not None and stdlib_dir.is_dir():
        available_headers = {p.name for p in stdlib_dir.iterdir() if p.is_file()}

    def accept(spec: TestSpec) -> None:
        _record_spec_if_accepted(spec, specs, bucket_counts, bucket_filter, max_tests_per_bucket)

    if "clang-cxx" in suites:
        _discover_clang(cache_dir, accept)
    if "gcc-cpp23" in suites:
        _discover_gcc(cache_dir, gcc_subdirs, accept)
    if "libcxx-stdlib" in suites:
        _discover_libcxx(cache_dir, libcxx_mode, available_headers, accept)
    return specs


def parse_suites_arg(raw: str) -> set[str]:
    """Parse comma-separated runner suite names."""
    valid = {"clang-cxx", "gcc-cpp23", "libcxx-stdlib"}
    tokens = {tok.strip().lower() for tok in raw.split(",") if tok.strip()}
    if not tokens or "all" in tokens:
        return set(valid)
    unknown = tokens - valid
    if unknown:
        raise ValueError(f"Unknown suites: {', '.join(sorted(unknown))}")
    return tokens



def _build_conformance_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Run Layer 1 + Layer 2 C++23 conformance suites")
    parser.add_argument("--ccc", default="build/ccc", help="Path to ccc compiler binary")
    parser.add_argument("--cache-dir", default=".conformance-cache", help="External suite cache directory")
    parser.add_argument("--stdlib-dir", default="stdlib", help="Sovereign C++23 stdlib header directory")
    parser.add_argument("--suites", default="all", help="Comma-separated: clang-cxx,gcc-cpp23,libcxx-stdlib or all")
    parser.add_argument("--gcc-subdirs", default="cpp23,cpp2b,cpp2a,concepts,coroutines", help="Comma-separated subdirs under g++.dg/")
    parser.add_argument("--all-gcc-subdirs", action="store_true", help="Evaluate all fetched GCC subdirs (cpp23,cpp2a,cpp2b,concepts,coroutines)")
    parser.add_argument("--libcxx-mode", default="both", choices=["ccc", "host-header-audit", "both"], help="libc++ evaluation mode")
    parser.add_argument("--host-cxx", default="/usr/bin/clang++", help="Host C++ compiler for header audit")
    parser.add_argument("--baseline", default="tests/conformance/baseline.json", help="Baseline passing test manifest")
    parser.add_argument("--update-baseline", action="store_true", help="Overwrite baseline with current passing tests")
    parser.add_argument("--check-regressions", action="store_true", help="Exit 1 if any baselined passing test fails")
    parser.add_argument("--out-json", default="docs/dashboard/conformance.json", help="Output JSON scorecard path")
    parser.add_argument("--out-md", default="docs/dashboard/conformance_scorecard.md", help="Output Markdown scorecard path")
    parser.add_argument("--out-failures", default="docs/dashboard/conformance_failures.json", help="Output failure histogram JSON path")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="Parallel worker threads")
    parser.add_argument("--timeout", type=float, default=5.0, help="Subprocess timeout in seconds")
    parser.add_argument("--bucket", default="", help="Optional substring filter on clause/header bucket")
    parser.add_argument("--max-tests-per-bucket", type=int, default=0, help="Optional per-bucket cap (0 = unlimited)")
    return parser


def _resolve_repo_path(root: pathlib.Path, raw: str) -> pathlib.Path:
    p = pathlib.Path(raw)
    return p if p.is_absolute() else (root / p).resolve()


def _run_specs_parallel(specs: list[TestSpec], args: argparse.Namespace, ccc: pathlib.Path, stdlib_dir: pathlib.Path, cache_dir: pathlib.Path) -> list[TestResult]:
    host_cxx = pathlib.Path(args.host_cxx)
    skipped_results = [
        TestResult(s.test_id, s.suite, s.bucket, s.kind, s.mode, "SKIP", False, False, "skipped", "", False, False, s.iso_pure, "SKIP", s.non_iso_reason)
        for s in specs if s.kind == "skip"
    ]
    active_specs = [s for s in specs if s.kind != "skip"]
    exec_results: list[TestResult] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = [pool.submit(execute_single_test, spec, ccc, host_cxx, stdlib_dir, cache_dir, args.timeout) for spec in active_specs]
        for fut in concurrent.futures.as_completed(futures):
            exec_results.append(fut.result())
    all_results = skipped_results + exec_results
    all_results.sort(key=lambda r: r.test_id)
    return all_results


def _print_conformance_summary(report: dict) -> None:
    t = report["totals"]
    print(
        f"Conformance summary: {t['passed']}/{t['evaluated']} passed ({t['pass_pct']:.2f}%), "
        f"pos={t['positive_passed']}/{t['positive_evaluated']} ({t['positive_pass_pct']:.2f}%), "
        f"neg={t['negative_passed']}/{t['negative_evaluated']} ({t['negative_pass_pct']:.2f}%), "
        f"xfail={t['xfail']}, regressions={t['regressions']}, "
        f"ices={t['compiler_crashes']}, runtime_crashes={t['runtime_crashes']}, "
        f"crashes={t['crashes']}, skipped={t['skipped']}"
    )
    for sname, sobj in sorted(report["suites"].items()):
        print(
            f"  {sname:34s} | {sobj['passed']:4d}/{sobj['evaluated']:4d} ({sobj['pass_pct']:6.2f}%) "  # si-compat: Python string width format
            f"| pos={sobj['positive_passed']:3d}/{sobj['positive_evaluated']:4d} ({sobj['positive_pass_pct']:5.1f}%) "
            f"| neg={sobj['negative_passed']:3d}/{sobj['negative_evaluated']:3d} ({sobj['negative_pass_pct']:5.1f}%) "
            f"| xfail={sobj['xfail']:4d} | reg={sobj['regressions']} | ice={sobj['compiler_crashes']} | run_crash={sobj['runtime_crashes']}"
        )
    iso = report["iso_compliance"]
    ic = iso["ccc_totals"]
    print(
        f"Pure-ISO C++23 (ccc): {ic['passed']}/{ic['evaluated']} passed ({ic['pass_pct']:.2f}%), "
        f"pos={ic['positive_passed']}/{ic['positive_evaluated']} ({ic['positive_pass_pct']:.2f}%), "
        f"neg={ic['negative_passed']}/{ic['negative_evaluated']} ({ic['negative_pass_pct']:.2f}%), "
        f"ices={ic['compiler_crashes']}, runtime_crashes={ic['runtime_crashes']}, "
        f"excluded_non_iso={ic['excluded_non_iso']}"
    )
    for sname, iobj in sorted(iso["suites"].items()):
        print(
            f"  [ISO] {sname:28s} | {iobj['passed']:4d}/{iobj['evaluated']:4d} ({iobj['pass_pct']:6.2f}%) "  # si-compat: Python string width format
            f"| pos={iobj['positive_passed']:3d}/{iobj['positive_evaluated']:4d} ({iobj['positive_pass_pct']:5.1f}%) "
            f"| neg={iobj['negative_passed']:3d}/{iobj['negative_evaluated']:3d} ({iobj['negative_pass_pct']:5.1f}%) "
            f"| ice={iobj['compiler_crashes']} | run_crash={iobj['runtime_crashes']} | excl={iobj['excluded_non_iso']}"
        )


def main() -> int:
    """Parse CLI arguments, execute conformance suites, and emit scorecards."""
    args = _build_conformance_parser().parse_args()
    _disable_core_dumps()
    root = pathlib.Path(__file__).resolve().parent.parent
    ccc = _resolve_repo_path(root, args.ccc)
    cache_dir = _resolve_repo_path(root, args.cache_dir)
    stdlib_dir = _resolve_repo_path(root, args.stdlib_dir)
    baseline_path = _resolve_repo_path(root, args.baseline)
    out_json = _resolve_repo_path(root, args.out_json)
    out_md = _resolve_repo_path(root, args.out_md)
    out_failures = _resolve_repo_path(root, args.out_failures)
    if not ccc.exists():
        print(f"Error: ccc binary not found at {ccc}", file=sys.stderr)
        return 2
    try:
        suites = parse_suites_arg(args.suites)
    except ValueError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 2
    gcc_subdirs = ["cpp23", "cpp2a", "cpp2b", "concepts", "coroutines"] if args.all_gcc_subdirs else [s.strip() for s in args.gcc_subdirs.split(",") if s.strip()]
    specs = discover_tests(cache_dir=cache_dir, suites=suites, gcc_subdirs=gcc_subdirs, libcxx_mode=args.libcxx_mode, bucket_filter=args.bucket, max_tests_per_bucket=args.max_tests_per_bucket, stdlib_dir=stdlib_dir)
    if not specs:
        print(f"Error: No conformance tests discovered in {cache_dir}. Run tools/fetch_conformance_suites.py first.", file=sys.stderr)
        return 2
    all_results = _run_specs_parallel(specs, args, ccc, stdlib_dir, cache_dir)
    if args.update_baseline:
        save_baseline(baseline_path, all_results, cache_dir)
    baseline_passing = load_baseline(baseline_path)
    report = build_report(all_results, baseline_passing, ccc, cache_dir, root)
    failures_report = build_failure_histograms(all_results, ccc, root)
    out_json.parent.mkdir(parents=True, exist_ok=True)
    out_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    out_md.parent.mkdir(parents=True, exist_ok=True)
    out_md.write_text(render_markdown(report), encoding="utf-8")
    out_failures.parent.mkdir(parents=True, exist_ok=True)
    out_failures.write_text(json.dumps(failures_report, indent=2) + "\n", encoding="utf-8")
    _print_conformance_summary(report)
    if args.check_regressions and report["totals"]["regressions"] > 0:
        print(f"ERROR: {report['totals']['regressions']} regression(s) detected against {baseline_path}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
