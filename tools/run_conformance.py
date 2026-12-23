#!/usr/bin/env python3
"""Run Layer 1 (Clang/GCC C++23) and Layer 2 (libc++ stdlib) black-box conformance suites."""

from __future__ import annotations

import argparse
import concurrent.futures
import dataclasses
import datetime
import json
import os
import pathlib
import re
import resource
import subprocess
import sys
import tempfile

def _disable_core_dumps() -> None:
    """Disable core dump generation so crashing tests do not trigger desktop crash handlers."""
    try:
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    except (ValueError, OSError):
        pass


def _raise_stack_limit() -> None:
    """Disable core dumps and raise subprocess stack limit to 64 MiB for deep self-hosted cc23 frames."""
    _disable_core_dumps()
    target = 64 * 1024 * 1024
    try:
        soft, hard = resource.getrlimit(resource.RLIMIT_STACK)
        desired = target if hard == resource.RLIM_INFINITY else min(target, hard)
        if soft != resource.RLIM_INFINITY and soft < desired:
            resource.setrlimit(resource.RLIMIT_STACK, (desired, hard))
    except (ValueError, OSError):
        pass


CPP_SOURCE_SUFFIXES = {".cpp", ".cc", ".cxx", ".C", ".c++"}

CLANG_CPP23_ERR_RE = re.compile(
    r"\b(?:expected|cxx23|since-cxx(?:11|14|17|20|23)|cxx20-23)-(?:error|warning-error)\b"
)
CLANG_STD_RUN_RE = re.compile(r"-std=(c\+\+[\w]+|gnu\+\+[\w]+)")
CLANG_CPP23_STDS = {"c++23", "c++2b", "gnu++23", "gnu++2b"}
CLANG_CPP26_ONLY_STDS = {"c++26", "c++2c", "gnu++26", "gnu++2c"}

GCC_DG_DO_RE = re.compile(r"\{\s*dg-do\s+(compile|run|link|assemble|preprocess)([^}]*)\}")
GCC_DG_ERR_RE = re.compile(r"\{\s*dg-error\b((?:[^{}]|\{[^{}]*\})*)\}")
GCC_TARGET_CPP26_RE = re.compile(r"\bc\+\+2[6c]\b")
GCC_OLD_ONLY_TARGET_RE = re.compile(
    r"\b(?:c\+\+(?:98|03|11|14|17)(?:_only|_down)?|c\+\+20(?:_only|_down))\b"
)

LIBCXX_UNSUPPORTED_CPP23_RE = re.compile(r"//\s*UNSUPPORTED:.*\bc\+\+23\b")
LIBCXX_REQUIRES_CPP26_RE = re.compile(r"//\s*REQUIRES:.*\bc\+\+2[6c]\b")

CLANG_DIAG_DIRECTIVE_RE = re.compile(
    r"(?:expected|cxx23|since-cxx(?:11|14|17|20|23)|cxx20-23)-error(?:-re)?(?P<loc>@[^\s{]+)?(?:\s*\d+)?(?:\s*\{\{(?P<msg>.*?)\}\})?"
)
CLANG_BOOKMARK_RE = re.compile(r"//\s*#([A-Za-z_][A-Za-z0-9_]*)\b")
SPLIT_FILE_SECTION_RE = re.compile(r"^//---\s+(.+?)\s*$")
SPLIT_FILE_MODULE_RUN_RE = re.compile(
    r"(?:-emit-module-interface|-emit-reduced-module-interface|-fmodule-file\b|-fprebuilt-module-path\b)"
)
DIAG_LINE_RE = re.compile(r"^([^:\n]+):(\d+):(\d+):\s*(.+)$")

CC23_SYNTAX_TEMPLATES = (
    "Input contains an unexpected character.",
    "Block comment has no closing delimiter.",
    "Parser requires the expected token.",
    "Parser requires a valid expression.",
    "Parser requires a valid type specifier.",
)

SYNTAX_ERR_KEYWORDS = (
    "expected",
    "syntax",
    "token",
    "parse",
    "character",
    "utf-8",
    "literal",
    "unterminated",
    "invalid suffix",
    "escape",
    "trigraph",
    "digraph",
    "preprocessing",
    "stray",
)


@dataclasses.dataclass(frozen=True)
class TestSpec:
    """Classified conformance test specification."""

    test_id: str
    suite: str
    bucket: str
    path: pathlib.Path
    kind: str  # positive_compile | positive_run | negative | skip
    mode: str  # cc23 | host-header-audit
    expected_error_lines: tuple[int, ...] = ()
    allows_syntax_error: bool = False
    allows_any_line: bool = False
    split_files: tuple[tuple[str, str], ...] = ()
    iso_pure: bool = True
    non_iso_reason: str = ""


@dataclasses.dataclass(frozen=True)
class Outcome:
    """Process result classification separating crashes and timeouts from diagnostics."""

    status: str  # PASS | FAIL
    crash: bool
    timeout: bool
    detail: str
    failure_category: str = ""
    compiler_crash: bool = False
    runtime_crash: bool = False
    iso_status: str = ""


@dataclasses.dataclass(frozen=True)
class TestResult:
    """Completed conformance test result."""

    test_id: str
    suite: str
    bucket: str
    kind: str
    mode: str
    status: str  # PASS | FAIL | SKIP
    crash: bool
    timeout: bool
    detail: str
    failure_category: str = ""
    compiler_crash: bool = False
    runtime_crash: bool = False
    iso_pure: bool = True
    iso_status: str = ""
    non_iso_reason: str = ""


def classify_iso_purity(suite: str, path: pathlib.Path, text: str, kind: str) -> tuple[bool, str]:
    """Classify whether a conformance test targets pure ISO/IEC 14882:2024 C++23."""
    if suite == "clang-cxx":
        if re.search(r"-std=gnu\+\+", text) and not re.search(r"-std=c\+\+2[3b]", text):
            return False, "gnu_std"
        if re.search(
            r"-(?:fms-extensions|fms-compatibility|fborland-extensions|fblocks|fobjc|fcuda|fsycl|fopenmp|fconcepts-ts|fcoroutines-ts)\b",
            text,
        ):
            return False, "vendor_flag"
        if re.search(
            r"\b(?:__extension__|__typeof__|__label__|__attribute__\s*\(\(|__int128|__float128|__ibm128|_Float128|__builtin_dump_struct)\b",
            text,
        ):
            return False, "vendor_extension"
        if "expected-warning" in text and not CLANG_CPP23_ERR_RE.search(text):
            return False, "warning_only"
        return True, ""

    if suite == "gcc-cpp23":
        if re.search(r"dg-options[^\n]*-std=gnu\+\+", text):
            return False, "gnu_std"
        if re.search(
            r"dg-options[^\n]*(?:-fgnu|-fms-|-fconcepts-ts|-fopenmp|-fplugin|-fabi-version|-fdump-)",
            text,
        ):
            return False, "vendor_flag"
        if re.search(
            r"\b(?:__extension__|__typeof__|__label__|__attribute__\s*\(\(|__int128|__float128|_Float128|__GXX_|__builtin_trap)\b",
            text,
        ):
            return False, "vendor_extension"
        if "dg-warning" in text and kind != "negative":
            return False, "warning_only"
        return True, ""

    if suite.startswith("libcxx-stdlib"):
        if (
            path.name.startswith("assert.")
            or "_LIBCPP_ASSERT_FAILURE" in text
            or "TEST_LIBCPP_ASSERT_FAILURE" in text
        ):
            return False, "libcxx_hardening"
        if re.search(r"//\s*REQUIRES:[^\n]*\b(?:stdlib=libc\+\+|libcpp-|has-unix-headers)\b", text):
            return False, "libcxx_specific"
        if re.search(r"\b(?:__int128|__uint128_t|__float128|_Float16|__bf16)\b", text):
            return False, "vendor_extension"
        if (
            path.name.endswith(".verify.cpp")
            and "expected-warning" in text
            and not CLANG_CPP23_ERR_RE.search(text)
        ):
            return False, "warning_only"
        return True, ""

    return True, ""


def read_text_lossy(path: pathlib.Path) -> str:
    """Read a test source file safely regardless of encoding quirks."""
    return path.read_text(encoding="utf-8", errors="replace")


def _msg_allows_syntax(msg: str) -> bool:
    lower = msg.lower()
    return any(kw in lower for kw in SYNTAX_ERR_KEYWORDS)


def extract_clang_expected_errors(text: str, bucket: str) -> tuple[tuple[int, ...], bool, bool]:
    """Extract expected error line numbers, syntax allowance, and wildcard-line flag from Clang/libc++ verify directives."""
    lines = text.splitlines()
    bookmarks: dict[str, int] = {}
    for idx, line in enumerate(lines, start=1):
        for bm in CLANG_BOOKMARK_RE.finditer(line):
            bookmarks.setdefault(bm.group(1), idx)

    expected_lines: list[int] = []
    allows_any_line = False
    allows_syntax_error = bucket in {"lex", "cpp"}

    for idx, line in enumerate(lines, start=1):
        for m in CLANG_DIAG_DIRECTIVE_RE.finditer(line):
            msg = m.group("msg") or ""
            if _msg_allows_syntax(msg):
                allows_syntax_error = True
            loc = (m.group("loc") or "").strip()
            if not loc:
                expected_lines.append(idx)
                continue
            loc_body = loc[1:]  # strip '@'
            if loc_body in {"*", "*:*"}:
                allows_any_line = True
            elif loc_body.startswith("+") and loc_body[1:].isdigit():
                expected_lines.append(idx + int(loc_body[1:]))
            elif loc_body.startswith("-") and loc_body[1:].isdigit():
                expected_lines.append(max(1, idx - int(loc_body[1:])))
            elif loc_body.isdigit():
                expected_lines.append(int(loc_body))
            elif loc_body.startswith("#"):
                bname = loc_body[1:]
                if bname in bookmarks:
                    expected_lines.append(bookmarks[bname])
                else:
                    allows_any_line = True
            elif ":" in loc_body:
                allows_any_line = True
            else:
                allows_any_line = True

    dedup_lines = tuple(sorted(set(expected_lines)))
    if not dedup_lines:
        allows_any_line = True
    return dedup_lines, allows_syntax_error, allows_any_line


def extract_gcc_expected_errors(text: str, bucket: str) -> tuple[tuple[int, ...], bool, bool]:
    """Extract active C++23 dg-error line numbers, syntax allowance, and wildcard-line flag from GCC tests."""
    expected_lines: list[int] = []
    allows_any_line = False
    allows_syntax_error = bucket in {"lex", "cpp"}

    for idx, line in enumerate(text.splitlines(), start=1):
        for m in GCC_DG_ERR_RE.finditer(line):
            clause = m.group(1)
            if GCC_OLD_ONLY_TARGET_RE.search(clause) and "c++23" not in clause:
                continue
            if GCC_TARGET_CPP26_RE.search(clause) and "c++23" not in clause:
                continue
            if _msg_allows_syntax(clause):
                allows_syntax_error = True

            # Check optional DejaGnu line specification after { target ... }
            line_spec_match = re.search(r"(?:\}\s*|\"\s*)\s*(\.[+-]\d+|\d+)\s*$", clause.strip())
            if not line_spec_match:
                expected_lines.append(idx)
                continue
            spec_tok = line_spec_match.group(1)
            if spec_tok == "0":
                allows_any_line = True
            elif spec_tok.startswith(".+"):
                expected_lines.append(idx + int(spec_tok[2:]))
            elif spec_tok.startswith(".-"):
                expected_lines.append(max(1, idx - int(spec_tok[2:])))
            elif spec_tok.isdigit():
                expected_lines.append(int(spec_tok))

    dedup_lines = tuple(sorted(set(expected_lines)))
    if not dedup_lines:
        allows_any_line = True
    return dedup_lines, allows_syntax_error, allows_any_line


def parse_split_files(text: str) -> tuple[tuple[str, str], ...]:
    """Parse llvm split-file '//--- <path>' sections into ordered (relpath, content) pairs."""
    sections: list[tuple[str, list[str]]] = []
    cur_name: str | None = None
    cur_lines: list[str] = []

    for line in text.splitlines(keepends=True):
        m = SPLIT_FILE_SECTION_RE.match(line.rstrip("\r\n"))
        if m:
            if cur_name is not None:
                sections.append((cur_name, cur_lines))
            cur_name = m.group(1).strip()
            cur_lines = []
        elif cur_name is not None:
            cur_lines.append(line)

    if cur_name is not None:
        sections.append((cur_name, cur_lines))

    result: list[tuple[str, str]] = []
    for name, lines in sections:
        rel = pathlib.PurePosixPath(name)
        if rel.is_absolute() or ".." in rel.parts or not name:
            return ()
        result.append((rel.as_posix(), "".join(lines)))
    return tuple(result)


def parse_clang_test(
    path: pathlib.Path,
    test_id: str = "",
    bucket: str = "",
    mode: str = "cc23",
) -> TestSpec:
    """Classify a Clang CXX test file from its lit/verify directives."""
    tid = test_id or f"clang-cxx::{path.name}"
    bkt = bucket or path.parent.name
    if path.suffix not in CPP_SOURCE_SUFFIXES:
        return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)

    text = read_text_lossy(path)
    lines = text.splitlines()

    run_stds: list[str] = []
    run_lines: list[str] = []
    for line in lines:
        stripped = line.strip()
        if stripped.startswith("//") and "UNSUPPORTED:" in stripped:
            lower = stripped.lower()
            if "linux" in lower or "c++23" in lower:
                return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)
        if stripped.startswith("//") and "RUN:" in stripped:
            run_lines.append(stripped)
            for m in CLANG_STD_RUN_RE.finditer(stripped):
                run_stds.append(m.group(1).lower())

    if run_stds:
        has_cpp23_or_earlier = any(std not in CLANG_CPP26_ONLY_STDS for std in run_stds)
        if not has_cpp23_or_earlier:
            return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)

    split_files: tuple[tuple[str, str], ...] = ()
    error_source_text = text
    if "split-file" in text:
        if any(SPLIT_FILE_MODULE_RUN_RE.search(rl) for rl in run_lines):
            return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)
        parsed_sections = parse_split_files(text)
        if not parsed_sections:
            return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)
        tu_sections = [
            (fname, content)
            for fname, content in parsed_sections
            if pathlib.PurePosixPath(fname).suffix in CPP_SOURCE_SUFFIXES
        ]
        if len(tu_sections) != 1:
            return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)
        split_files = parsed_sections
        error_source_text = tu_sections[0][1]

    if CLANG_CPP23_ERR_RE.search(text):
        exp_lines, allow_syn, allow_any = extract_clang_expected_errors(error_source_text, bkt)
        if error_source_text is not text and not CLANG_CPP23_ERR_RE.search(error_source_text):
            _, allow_syn, _ = extract_clang_expected_errors(text, bkt)
            exp_lines = ()
            allow_any = True
        iso_pure, non_iso_reason = classify_iso_purity("clang-cxx", path, text, "negative")
        return TestSpec(
            tid,
            "clang-cxx",
            bkt,
            path,
            "negative",
            mode,
            expected_error_lines=exp_lines,
            allows_syntax_error=allow_syn,
            allows_any_line=allow_any,
            split_files=split_files,
            iso_pure=iso_pure,
            non_iso_reason=non_iso_reason,
        )

    iso_pure, non_iso_reason = classify_iso_purity("clang-cxx", path, text, "positive_compile")
    return TestSpec(
        tid,
        "clang-cxx",
        bkt,
        path,
        "positive_compile",
        mode,
        split_files=split_files,
        iso_pure=iso_pure,
        non_iso_reason=non_iso_reason,
    )


def parse_gcc_test(
    path: pathlib.Path,
    test_id: str = "",
    bucket: str = "",
    mode: str = "cc23",
) -> TestSpec:
    """Classify a GCC g++.dg test file from its DejaGnu directives."""
    tid = test_id or f"gcc-cpp23::{path.name}"
    bkt = bucket or path.parent.name
    if path.suffix not in CPP_SOURCE_SUFFIXES:
        return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)

    text = read_text_lossy(path)
    if "dg-additional-sources" in text or "dg-additional-files" in text:
        return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)
    # Skip non-x86_64 target-specific GCC tests (e.g. powerpc IBM long double / _Float128).
    if re.search(r"\{\s*target\s+[^}]*\b(?:powerpc|ppc_float128|aarch64|arm-|mips|s390|riscv|ia64|sparc)", text):
        return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)

    do_action = "compile"
    for m in GCC_DG_DO_RE.finditer(text):
        do_action = m.group(1)
        clause = m.group(2)
        if GCC_TARGET_CPP26_RE.search(clause) and "c++23" not in clause:
            return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)
        if do_action == "preprocess":
            return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)

    has_active_dg_err = False
    for m in GCC_DG_ERR_RE.finditer(text):
        clause = m.group(1)
        if GCC_OLD_ONLY_TARGET_RE.search(clause) and "c++23" not in clause:
            continue
        if GCC_TARGET_CPP26_RE.search(clause) and "c++23" not in clause:
            continue
        has_active_dg_err = True
        break

    if has_active_dg_err:
        exp_lines, allow_syn, allow_any = extract_gcc_expected_errors(text, bkt)
        iso_pure, non_iso_reason = classify_iso_purity("gcc-cpp23", path, text, "negative")
        return TestSpec(
            tid,
            "gcc-cpp23",
            bkt,
            path,
            "negative",
            mode,
            expected_error_lines=exp_lines,
            allows_syntax_error=allow_syn,
            allows_any_line=allow_any,
            iso_pure=iso_pure,
            non_iso_reason=non_iso_reason,
        )

    kind = "positive_run" if do_action == "run" else "positive_compile"
    iso_pure, non_iso_reason = classify_iso_purity("gcc-cpp23", path, text, kind)
    return TestSpec(
        tid,
        "gcc-cpp23",
        bkt,
        path,
        kind,
        mode,
        iso_pure=iso_pure,
        non_iso_reason=non_iso_reason,
    )


def parse_libcxx_test(
    path: pathlib.Path,
    test_id: str = "",
    bucket: str = "",
    mode: str = "cc23",
) -> TestSpec:
    """Classify a libc++ test file from its filename convention and lit headers."""
    suite_name = f"libcxx-stdlib[{mode}]"
    tid = test_id or f"{suite_name}::{path.name}"
    bkt = bucket or path.parent.name
    name = path.name

    if name.endswith(".sh.cpp") or not name.endswith(".cpp"):
        return TestSpec(tid, suite_name, bkt, path, "skip", mode)

    text = read_text_lossy(path)
    if LIBCXX_UNSUPPORTED_CPP23_RE.search(text) or LIBCXX_REQUIRES_CPP26_RE.search(text):
        return TestSpec(tid, suite_name, bkt, path, "skip", mode)

    if name.endswith(".verify.cpp"):
        exp_lines, allow_syn, allow_any = extract_clang_expected_errors(text, bkt)
        iso_pure, non_iso_reason = classify_iso_purity(suite_name, path, text, "negative")
        return TestSpec(
            tid,
            suite_name,
            bkt,
            path,
            "negative",
            mode,
            expected_error_lines=exp_lines,
            allows_syntax_error=allow_syn,
            allows_any_line=allow_any,
            iso_pure=iso_pure,
            non_iso_reason=non_iso_reason,
        )
    if name.endswith(".compile.fail.cpp") or name.endswith(".fail.cpp"):
        if CLANG_CPP23_ERR_RE.search(text):
            exp_lines, allow_syn, allow_any = extract_clang_expected_errors(text, bkt)
        else:
            exp_lines, allow_syn, allow_any = (), False, True
        iso_pure, non_iso_reason = classify_iso_purity(suite_name, path, text, "negative")
        return TestSpec(
            tid,
            suite_name,
            bkt,
            path,
            "negative",
            mode,
            expected_error_lines=exp_lines,
            allows_syntax_error=allow_syn,
            allows_any_line=allow_any,
            iso_pure=iso_pure,
            non_iso_reason=non_iso_reason,
        )
    if name.endswith(".compile.pass.cpp") or name.endswith(".link.pass.cpp"):
        iso_pure, non_iso_reason = classify_iso_purity(suite_name, path, text, "positive_compile")
        return TestSpec(
            tid,
            suite_name,
            bkt,
            path,
            "positive_compile",
            mode,
            iso_pure=iso_pure,
            non_iso_reason=non_iso_reason,
        )
    if name.endswith(".pass.cpp") or name.endswith(".run.pass.cpp"):
        iso_pure, non_iso_reason = classify_iso_purity(suite_name, path, text, "positive_run")
        return TestSpec(
            tid,
            suite_name,
            bkt,
            path,
            "positive_run",
            mode,
            iso_pure=iso_pure,
            non_iso_reason=non_iso_reason,
        )

    return TestSpec(tid, suite_name, bkt, path, "skip", mode)


def map_libcxx_header_bucket(
    rel_under_std: str,
    available_headers: set[str] | None = None,
) -> str | None:
    """Map a libc++ test path under std/ to a stdlib/ header bucket, or None."""
    norm = rel_under_std.replace("\\", "/")

    # [Stage 5.0] Shared libc++ directories hold tests for many headers. Each entry
    # maps one directory prefix to (name needle, header bucket) pairs. The first
    # needle found in the path wins. Buckets stay gated on the header files that
    # exist in stdlib/, so a missing header never inflates the score.
    name_dispatch: list[tuple[str, list[tuple[str, str]]]] = [
        ("input.output/file.streams/c.files/", [("cinttypes", "cinttypes"), ("cstdio", "cstdio")]),
        ("input.output/iostream.format/print.fun/", [("print", "print")]),
        ("input.output/string.streams/span.streams/", [("spanstream", "spanstream")]),
        ("input.output/syncstream/", [("syncstream", "syncstream")]),
        ("language.support/support.initlist/", [("", "initializer_list")]),
        ("language.support/support.limits/c.limits/", [("cfloat", "cfloat"), ("climits", "climits")]),
        ("language.support/support.limits/support.limits.general/", [(".version.", "version")]),
        ("language.support/support.runtime/", [("csetjmp", "csetjmp"), ("csignal", "csignal"), ("cstdarg", "cstdarg"), ("ctime", "ctime")]),
        ("language.support/support.exception/", [("stdexcept", "stdexcept")]),
        ("language.support/support.general/", [("stdfloat", "stdfloat")]),
        ("numerics/cfenv/", [("cfenv", "cfenv")]),
        ("localization/c.locales/", [("clocale", "clocale")]),
        ("strings/c.strings/", [("cctype", "cctype"), ("cuchar", "cuchar"), ("cwctype", "cwctype"), ("cwchar", "cwchar"), ("cstring", "cstring")]),
        ("thread/thread.stoptoken/", [("stop_token", "stop_token")]),
        ("utilities/expol/", [("execution", "execution")]),
        ("utilities/type.index/", [("typeindex", "typeindex")]),
        ("utilities/utility/mem.res/", [("memory_resource", "memory_resource")]),
    ]

    for prefix, candidates in name_dispatch:
        if not norm.startswith(prefix):
            continue
        for needle, header in candidates:
            # An empty needle is a catch-all for a directory that holds tests
            # for exactly one header.
            if (not needle or needle in norm) and available_headers is not None and header in available_headers:
                return header

    prefix_map: list[tuple[str, str]] = [
        ("algorithms/", "algorithm"),
        ("concepts/", "concepts"),
        ("containers/sequences/array/", "array"),
        ("containers/sequences/vector/", "vector"),
        ("containers/views/views.span/", "span"),
        ("diagnostics/assertions/", "cassert"),
        ("iterators/", "iterator"),
        ("language.support/cmp/", "compare"),
        ("language.support/support.coroutines/", "coroutine"),
        ("language.support/support.dynamic/", "new"),
        ("language.support/support.exception/", "exception"),
        ("language.support/support.limits/limits/", "limits"),
        ("language.support/support.rtti/", "typeinfo"),
        ("language.support/support.types/", "cstddef"),
        ("language.support/cstdint/", "cstdint"),
        ("language.support/support.runtime/", "cstdlib"),
        ("language.support/support.start.term/", "cstdlib"),
        ("numerics/bit/", "bit"),
        ("numerics/c.math/", "cmath"),
        ("numerics/numeric.ops/", "numeric"),
        ("strings/basic.string/", "string"),
        ("strings/string.view/", "string_view"),
        ("utilities/expected/", "expected"),
        ("utilities/function.objects/", "functional"),
        ("utilities/memory/", "memory"),
        ("utilities/meta/", "type_traits"),
        ("utilities/optional/", "optional"),
        ("utilities/utility/", "utility"),
    ]
    for prefix, header in prefix_map:
        if norm.startswith(prefix):
            return header
    if norm.startswith("input.output/file.streams/c.files/"):
        if "cstdio" in norm:
            return "cstdio"
        return None
    if norm.startswith("strings/c.strings/"):
        if "cstring" in norm:
            return "cstring"
        return None

    if available_headers:
        extended_map: list[tuple[str, str]] = [
            ("atomics/", "atomic"),
            ("containers/associative/map/", "map"),
            ("containers/associative/set/", "set"),
            ("containers/container.adaptors/flat.map/", "flat_map"),
            ("containers/container.adaptors/flat.set/", "flat_set"),
            ("containers/container.adaptors/queue/", "queue"),
            ("containers/container.adaptors/stack/", "stack"),
            ("containers/sequences/deque/", "deque"),
            ("containers/sequences/forwardlist/", "forward_list"),
            ("containers/sequences/list/", "list"),
            ("containers/unord/unord.map/", "unordered_map"),
            ("containers/unord/unord.set/", "unordered_set"),
            ("containers/views/views.mdspan/", "mdspan"),
            ("diagnostics/stacktrace/", "stacktrace"),
            ("diagnostics/syserr/", "system_error"),
            ("input.output/file.streams/fstreams/", "fstream"),
            ("input.output/filesystems/", "filesystem"),
            ("input.output/iostream.format/", "iomanip"),
            ("input.output/iostream.objects/", "iostream"),
            ("input.output/iostreams.base/", "ios"),
            ("input.output/stream.buffers/", "streambuf"),
            ("input.output/string.streams/", "sstream"),
            ("language.support/support.srcloc/", "source_location"),
            ("localization/", "locale"),
            ("numerics/complex.number/", "complex"),
            ("numerics/numarray/", "valarray"),
            ("numerics/numbers/", "numbers"),
            ("numerics/rand/", "random"),
            ("ranges/", "ranges"),
            ("re/", "regex"),
            ("thread/futures/", "future"),
            ("thread/thread.barrier/", "barrier"),
            ("thread/thread.condition/", "condition_variable"),
            ("thread/thread.latch/", "latch"),
            ("thread/thread.mutex/", "mutex"),
            ("thread/thread.semaphore/", "semaphore"),
            ("thread/thread.threads/", "thread"),
            ("time/", "chrono"),
            ("utilities/allocator.adaptor/", "scoped_allocator"),
            ("utilities/any/", "any"),
            ("utilities/charconv/", "charconv"),
            ("utilities/format/", "format"),
            ("utilities/ratio/", "ratio"),
            ("utilities/time/", "chrono"),
            ("utilities/tuple/", "tuple"),
            ("utilities/variant/", "variant"),
            ("utilities/template.bitset/", "bitset"),
            ("utilities/bitset/", "bitset"),
        ]
        for prefix, header in extended_map:
            if norm.startswith(prefix) and header in available_headers:
                return header
    return None


def _is_cc23_syntax_diag(msg: str) -> bool:
    return any(msg.startswith(tmpl) for tmpl in CC23_SYNTAX_TEMPLATES)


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
    diags = _parse_stderr_diags(stderr_text)
    if mode == "cc23":
        if diags and all(_is_cc23_syntax_diag(msg) for _, _, msg in diags):
            return "syntax_error"
        for _, _, msg in diags:
            if msg.startswith("Internal verifier") or msg.startswith("ELF64") or "link" in msg.lower():
                return "codegen_link_fail"
        if diags:
            return "sema_reject"
        lower = stderr_text.lower()
        if "ld" in lower or "undefined reference" in lower or "elf64" in lower:
            return "codegen_link_fail"
        return "sema_reject"

    lower = stderr_text.lower()
    if "undefined reference" in lower or "linker command failed" in lower or "ld:" in lower:
        return "codegen_link_fail"
    if "error: expected" in lower or "syntax error" in lower or "stray '" in lower:
        return "syntax_error"
    return "sema_reject"


def classify_process_result(
    spec: TestSpec,
    compile_rc: int | None,
    run_rc: int | None,
    timed_out: bool,
    output_exists: bool,
    stderr_text: str = "",
) -> Outcome:
    """Classify subprocess return codes, treating crashes and timeouts as FAIL."""
    if timed_out:
        return Outcome("FAIL", crash=False, timeout=True, detail="timeout", failure_category="timeout", iso_status="FAIL")

    if compile_rc is None:
        return Outcome("FAIL", crash=False, timeout=False, detail="missing compile exit code", failure_category="crash", iso_status="FAIL")

    if compile_rc < 0 or compile_rc >= 128:
        return Outcome(
            "FAIL",
            crash=True,
            timeout=False,
            detail=f"compiler crash rc={compile_rc}",
            failure_category="compiler_ice",
            compiler_crash=True,
            runtime_crash=False,
            iso_status="FAIL",
        )

    if spec.kind == "negative":
        if compile_rc == 1:
            if stderr_text.strip():
                diags = _parse_stderr_diags(stderr_text)
                if spec.mode == "cc23" and not spec.allows_syntax_error:
                    if diags and all(_is_cc23_syntax_diag(msg) for _, _, msg in diags):
                        return Outcome(
                            "FAIL",
                            crash=False,
                            timeout=False,
                            detail="rejected by syntax/lexer error instead of semantic diagnostic",
                            failure_category="syntax_error",
                            iso_status="FAIL",
                        )
                if spec.expected_error_lines and not spec.allows_any_line:
                    target_name = spec.path.name
                    if spec.split_files:
                        for fname, _ in spec.split_files:
                            if pathlib.PurePosixPath(fname).suffix in CPP_SOURCE_SUFFIXES:
                                target_name = pathlib.PurePosixPath(fname).name
                                break
                    matched_diags = [(fn, ln, msg) for fn, ln, msg in diags if fn == target_name]
                    if not matched_diags:
                        matched_diags = diags
                    actual_lines = [ln for _, ln, _ in matched_diags]
                    valid_hit = False
                    for _, ln, msg in matched_diags:
                        if any(abs(ln - exp) <= 1 for exp in spec.expected_error_lines):
                            if spec.mode == "cc23" and not spec.allows_syntax_error and _is_cc23_syntax_diag(msg):
                                continue
                            valid_hit = True
                            break
                    if not valid_hit:
                        # [ISO/IEC 14882:2024 §4.1/2] Any non-syntax diagnostic satisfies an ill-formed test.
                        return Outcome(
                            "FAIL",
                            crash=False,
                            timeout=False,
                            detail=f"diagnostic lines {sorted(set(actual_lines))} missed expected {list(spec.expected_error_lines)}",
                            failure_category="wrong_diag_line",
                            iso_status="PASS",
                        )
            return Outcome("PASS", crash=False, timeout=False, detail="expected diagnostic rc=1", iso_status="PASS")
        if compile_rc == 0:
            # Accept [[nodiscard]] and other expected-warning diagnostics emitted with exit code 0 on *.verify.cpp.
            if spec.path.name.endswith(".verify.cpp") and stderr_text.strip():
                diags = _parse_stderr_diags(stderr_text)
                if diags and not all(_is_cc23_syntax_diag(msg) for _, _, msg in diags):
                    return Outcome("PASS", crash=False, timeout=False, detail="expected warning diagnostic rc=0", iso_status="PASS")
            return Outcome("FAIL", crash=False, timeout=False, detail="unexpected compile success", failure_category="missing_diag", iso_status="FAIL")
        return Outcome("FAIL", crash=False, timeout=False, detail=f"non-diagnostic failure rc={compile_rc}", failure_category="crash", iso_status="FAIL")

    if compile_rc != 0 or not output_exists:
        category = _classify_positive_compile_failure(stderr_text, spec.mode)
        return Outcome("FAIL", crash=False, timeout=False, detail=f"compile failed rc={compile_rc}", failure_category=category, iso_status="FAIL")

    if spec.kind == "positive_compile":
        return Outcome("PASS", crash=False, timeout=False, detail="compile ok", iso_status="PASS")

    if run_rc is None:
        return Outcome("FAIL", crash=False, timeout=False, detail="missing runtime exit code", failure_category="runtime_abort", iso_status="FAIL")
    if run_rc in {-6, 134}:
        return Outcome("FAIL", crash=False, timeout=False, detail=f"runtime assert abort rc={run_rc}", failure_category="runtime_abort", iso_status="FAIL")
    if run_rc < 0 or run_rc >= 128:
        return Outcome(
            "FAIL",
            crash=True,
            timeout=False,
            detail=f"runtime crash rc={run_rc}",
            failure_category="runtime_crash",
            compiler_crash=False,
            runtime_crash=True,
            iso_status="FAIL",
        )
    if run_rc != 0:
        return Outcome("FAIL", crash=False, timeout=False, detail=f"runtime exit rc={run_rc}", failure_category="runtime_abort", iso_status="FAIL")
    return Outcome("PASS", crash=False, timeout=False, detail="run ok", iso_status="PASS")


def execute_single_test(
    spec: TestSpec,
    cc23: pathlib.Path,
    host_cxx: pathlib.Path,
    stdlib_dir: pathlib.Path,
    cache_dir: pathlib.Path,
    timeout_s: float,
) -> TestResult:
    """Execute one classified conformance test in an isolated temporary directory."""
    if spec.kind == "skip":
        return TestResult(spec.test_id, spec.suite, spec.bucket, spec.kind, spec.mode, "SKIP", False, False, "skipped")

    libcxx_support = cache_dir / "llvm-project" / "libcxx" / "test" / "support"

    with tempfile.TemporaryDirectory(prefix="cc23_conf_") as tmp:
        tmp_dir = pathlib.Path(tmp)
        is_compile_only = spec.kind in {"positive_compile", "negative"}
        out_path = tmp_dir / ("out.o" if is_compile_only else "out.exe")

        source_path = spec.path
        extra_include_dir = spec.path.parent
        if spec.split_files:
            primary_path: pathlib.Path | None = None
            split_cpp_paths: list[tuple[Path, str]] = []
            for rel_name, content in spec.split_files:
                dest = (tmp_dir / rel_name).resolve()
                if tmp_dir.resolve() not in dest.parents and dest != tmp_dir.resolve():
                    return TestResult(
                        spec.test_id,
                        spec.suite,
                        spec.bucket,
                        spec.kind,
                        spec.mode,
                        "FAIL",
                        False,
                        False,
                        "unsafe split-file path",
                    )
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_text(content, encoding="utf-8")
                if dest.suffix in CPP_SOURCE_SUFFIXES:
                    split_cpp_paths.append((dest, content))
                    if primary_path is None:
                        primary_path = dest
            if primary_path is None:
                return TestResult(
                    spec.test_id,
                    spec.suite,
                    spec.bucket,
                    spec.kind,
                    spec.mode,
                    "FAIL",
                    False,
                    False,
                    "missing split-file translation unit",
                )
            source_path = primary_path
            extra_include_dir = tmp_dir
            mod_decl_re = re.compile(r"^\s*(?:export\s+)?module\s+([A-Za-z_][A-Za-z0-9_.:]*)\s*;", re.M)
            split_module_units = [
                (p, mod_decl_re.search(c))
                for p, c in split_cpp_paths[:-1]
            ]
            if spec.mode != "host-header-audit" and len(split_cpp_paths) > 1 and any(m is not None for _, m in split_module_units):
                for unit_path, mod_match in split_module_units:
                    if mod_match is None:
                        continue
                    mod_name = mod_match.group(1)
                    bmi_out = tmp_dir / (mod_name.replace(":", "-") + ".bmi")
                    bmi_cmd = [
                        str(cc23),
                        "--mode=hosted",
                        "--target=x86_64-unknown-linux-gnu",
                        "-std=c++23",
                        "--emit-bmi",
                        f"-fmodule-path={tmp_dir}",
                        "-I",
                        str(tmp_dir),
                        "-isystem",
                        str(stdlib_dir),
                        str(unit_path),
                        "-o",
                        str(bmi_out),
                    ]
                    try:
                        subprocess.run(
                            bmi_cmd,
                            capture_output=True,
                            encoding="utf-8",
                            errors="replace",
                            timeout=timeout_s,
                            check=False,
                            preexec_fn=_raise_stack_limit,
                        )
                    except subprocess.TimeoutExpired:
                        pass
                source_path = split_cpp_paths[-1][0]

        if spec.mode == "host-header-audit":
            cmd: list[str] = [
                str(host_cxx),
                "-std=c++23",
                "-nostdinc++",
                "-fvisibility=hidden",
                "-pthread",
                "-isystem",
                str(stdlib_dir),
                "-I",
                str(extra_include_dir),
                "-pedantic-errors",
            ]
            if spec.split_files:
                cmd.extend(["-I", str(spec.path.parent)])
            if libcxx_support.exists():
                cmd.extend(["-I", str(libcxx_support)])
            if is_compile_only:
                cmd.append("-c")
            cmd.extend([str(source_path), "-o", str(out_path)])
        else:
            cmd = [
                str(cc23),
                "--mode=hosted",
                "--target=x86_64-unknown-linux-gnu",
                "-std=c++23",
                "-c" if is_compile_only else "--emit-exe",
                "-I",
                str(extra_include_dir),
                "-isystem",
                str(stdlib_dir),
            ]
            if spec.split_files:
                cmd.extend(["-I", str(spec.path.parent)])
            if spec.suite.startswith("libcxx-stdlib") and libcxx_support.exists():
                cmd.extend(["-I", str(libcxx_support)])
            cmd.extend([str(source_path), "-o", str(out_path)])

        try:
            comp_proc = subprocess.run(
                cmd,
                capture_output=True,
                encoding="utf-8",
                errors="replace",
                timeout=timeout_s,
                check=False,
                preexec_fn=_raise_stack_limit,
            )
        except subprocess.TimeoutExpired:
            out = classify_process_result(spec, None, None, timed_out=True, output_exists=False)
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

        run_rc: int | None = None
        timed_out = False
        out_exists = out_path.exists()
        if spec.kind == "positive_run" and comp_proc.returncode == 0 and out_exists:
            try:
                run_proc = subprocess.run(
                    [str(out_path)],
                    capture_output=True,
                    encoding="utf-8",
                    errors="replace",
                    timeout=timeout_s,
                    check=False,
                    cwd=tmp_dir,
                    preexec_fn=_disable_core_dumps,
                )
                run_rc = run_proc.returncode
            except subprocess.TimeoutExpired:
                timed_out = True

        out = classify_process_result(
            spec,
            comp_proc.returncode,
            run_rc,
            timed_out=timed_out,
            output_exists=out_exists,
            stderr_text=comp_proc.stderr,
        )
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


def discover_tests(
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

    def accept_spec(spec: TestSpec) -> None:
        if bucket_filter and bucket_filter not in spec.bucket:
            return
        if max_tests_per_bucket > 0 and spec.kind != "skip":
            key = (spec.suite, spec.bucket)
            cnt = bucket_counts.get(key, 0)
            if cnt >= max_tests_per_bucket:
                return
            bucket_counts[key] = cnt + 1
        specs.append(spec)

    if "clang-cxx" in suites:
        cxx_root = cache_dir / "llvm-project" / "clang" / "test" / "CXX"
        if cxx_root.exists():
            for path in sorted(cxx_root.rglob("*")):
                if not path.is_file() or path.suffix not in CPP_SOURCE_SUFFIXES:
                    continue
                rel = path.relative_to(cxx_root).as_posix()
                bucket = rel.split("/")[0] if "/" in rel else "root"
                accept_spec(parse_clang_test(path, test_id=f"clang-cxx::{rel}", bucket=bucket, mode="cc23"))

    if "gcc-cpp23" in suites:
        dg_root = cache_dir / "gcc" / "gcc" / "testsuite" / "g++.dg"
        if dg_root.exists():
            for subdir in gcc_subdirs:
                sub_path = dg_root / subdir
                if not sub_path.exists():
                    continue
                for path in sorted(sub_path.rglob("*")):
                    if not path.is_file() or path.suffix not in CPP_SOURCE_SUFFIXES:
                        continue
                    rel = path.relative_to(dg_root).as_posix()
                    accept_spec(parse_gcc_test(path, test_id=f"gcc-cpp23::{rel}", bucket=subdir, mode="cc23"))

    if "libcxx-stdlib" in suites:
        std_root = cache_dir / "llvm-project" / "libcxx" / "test" / "std"
        if std_root.exists():
            modes = ["host-header-audit", "cc23"] if libcxx_mode == "both" else [libcxx_mode]
            for path in sorted(std_root.rglob("*.cpp")):
                if not path.is_file():
                    continue
                rel = path.relative_to(std_root).as_posix()
                header_bucket = map_libcxx_header_bucket(rel, available_headers=available_headers)
                if header_bucket is None:
                    continue
                for mode in modes:
                    suite_name = f"libcxx-stdlib[{mode}]"
                    accept_spec(
                        parse_libcxx_test(
                            path,
                            test_id=f"{suite_name}::{rel}",
                            bucket=header_bucket,
                            mode=mode,
                        )
                    )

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


def build_report(
    results: list[TestResult],
    baseline_passing: dict[str, set[str]],
    cc23: pathlib.Path,
    cache_dir: pathlib.Path,
    root: pathlib.Path,
) -> dict:
    """Aggregate test outcomes against the baseline ratchet into a JSON report."""
    git_res = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=root, capture_output=True, text=True, check=False)
    git_sha = git_res.stdout.strip() if git_res.returncode == 0 else "unknown"
    generated_utc = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")

    manifest_path = cache_dir / "manifest.json"
    manifest: dict = {}
    if manifest_path.exists():
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        except json.JSONDecodeError:
            manifest = {}

    suites_acc: dict[str, dict] = {}
    regressions: list[dict] = []
    progressions: list[str] = []
    crashes: list[dict] = []
    compiler_crash_list: list[dict] = []
    runtime_crash_list: list[dict] = []
    iso_suites_acc: dict[str, dict] = {}
    suite_modes: dict[str, str] = {}

    def _empty_kind_stats() -> dict:
        return {
            "evaluated": 0,
            "passed": 0,
            "xfail": 0,
            "regressions": 0,
            "progressions": 0,
            "crashes": 0,
            "compiler_crashes": 0,
            "runtime_crashes": 0,
            "timeouts": 0,
            "pass_pct": 0.0,
        }

    def _empty_acc() -> dict:
        return {
            "evaluated": 0,
            "passed": 0,
            "xfail": 0,
            "regressions": 0,
            "progressions": 0,
            "crashes": 0,
            "compiler_crashes": 0,
            "runtime_crashes": 0,
            "timeouts": 0,
            "skipped": 0,
            "pass_pct": 0.0,
            "positive_evaluated": 0,
            "positive_passed": 0,
            "positive_pass_pct": 0.0,
            "negative_evaluated": 0,
            "negative_passed": 0,
            "negative_pass_pct": 0.0,
            "by_kind": {
                "positive_compile": _empty_kind_stats(),
                "positive_run": _empty_kind_stats(),
                "negative": _empty_kind_stats(),
            },
        }

    def _empty_iso_acc() -> dict:
        return {
            "evaluated": 0,
            "passed": 0,
            "pass_pct": 0.0,
            "positive_evaluated": 0,
            "positive_passed": 0,
            "positive_pass_pct": 0.0,
            "negative_evaluated": 0,
            "negative_passed": 0,
            "negative_pass_pct": 0.0,
            "compiler_crashes": 0,
            "runtime_crashes": 0,
            "excluded_non_iso": 0,
            "excluded_by_reason": {},
        }

    def ensure_bucket(suite_obj: dict, bucket: str) -> dict:
        buckets = suite_obj["buckets"]
        if bucket not in buckets:
            buckets[bucket] = _empty_acc()
        return buckets[bucket]

    for r in results:
        if r.suite not in suites_acc:
            s_entry = _empty_acc()
            s_entry["buckets"] = {}
            suites_acc[r.suite] = s_entry
            iso_suites_acc[r.suite] = _empty_iso_acc()
            suite_modes[r.suite] = r.mode
        s_obj = suites_acc[r.suite]
        iso_obj = iso_suites_acc[r.suite]
        b_obj = ensure_bucket(s_obj, r.bucket)

        if r.status == "SKIP":
            s_obj["skipped"] += 1
            b_obj["skipped"] += 1
            continue

        s_obj["evaluated"] += 1
        b_obj["evaluated"] += 1
        kind_key = r.kind if r.kind in s_obj["by_kind"] else "positive_compile"
        s_kind = s_obj["by_kind"][kind_key]
        b_kind = b_obj["by_kind"][kind_key]
        s_kind["evaluated"] += 1
        b_kind["evaluated"] += 1
        base_set = baseline_passing.get(r.suite, set())

        if not r.iso_pure:
            iso_obj["excluded_non_iso"] += 1
            reason = r.non_iso_reason or "other"
            iso_obj["excluded_by_reason"][reason] = iso_obj["excluded_by_reason"].get(reason, 0) + 1
        else:
            iso_obj["evaluated"] += 1
            eff_iso_status = r.iso_status or r.status
            if r.kind == "negative":
                iso_obj["negative_evaluated"] += 1
                if eff_iso_status == "PASS":
                    iso_obj["passed"] += 1
                    iso_obj["negative_passed"] += 1
            else:
                iso_obj["positive_evaluated"] += 1
                if eff_iso_status == "PASS":
                    iso_obj["passed"] += 1
                    iso_obj["positive_passed"] += 1
            if r.compiler_crash:
                iso_obj["compiler_crashes"] += 1
            if r.runtime_crash:
                iso_obj["runtime_crashes"] += 1

        if r.status == "PASS":
            s_obj["passed"] += 1
            b_obj["passed"] += 1
            s_kind["passed"] += 1
            b_kind["passed"] += 1
            if baseline_passing and r.test_id not in base_set:
                s_obj["progressions"] += 1
                b_obj["progressions"] += 1
                s_kind["progressions"] += 1
                b_kind["progressions"] += 1
                if len(progressions) < 50:
                    progressions.append(r.test_id)
        else:
            if r.crash:
                s_obj["crashes"] += 1
                b_obj["crashes"] += 1
                s_kind["crashes"] += 1
                b_kind["crashes"] += 1
                if len(crashes) < 50:
                    crashes.append({"test_id": r.test_id, "detail": r.detail})
            if r.compiler_crash:
                s_obj["compiler_crashes"] += 1
                b_obj["compiler_crashes"] += 1
                s_kind["compiler_crashes"] += 1
                b_kind["compiler_crashes"] += 1
                # Keep compiler ICE list uncapped so no ICE is hidden.
                compiler_crash_list.append({"test_id": r.test_id, "detail": r.detail})
            if r.runtime_crash:
                s_obj["runtime_crashes"] += 1
                b_obj["runtime_crashes"] += 1
                s_kind["runtime_crashes"] += 1
                b_kind["runtime_crashes"] += 1
                if len(runtime_crash_list) < 50:
                    runtime_crash_list.append({"test_id": r.test_id, "detail": r.detail})
            if r.timeout:
                s_obj["timeouts"] += 1
                b_obj["timeouts"] += 1
                s_kind["timeouts"] += 1
                b_kind["timeouts"] += 1
            if r.test_id in base_set:
                s_obj["regressions"] += 1
                b_obj["regressions"] += 1
                s_kind["regressions"] += 1
                b_kind["regressions"] += 1
                if len(regressions) < 50:
                    regressions.append({"test_id": r.test_id, "detail": r.detail})
            else:
                s_obj["xfail"] += 1
                b_obj["xfail"] += 1
                s_kind["xfail"] += 1
                b_kind["xfail"] += 1

    def _finalize_acc(acc: dict) -> None:
        ev = acc["evaluated"]
        acc["pass_pct"] = round((acc["passed"] / ev) * 100.0, 2) if ev else 0.0
        for k_obj in acc["by_kind"].values():
            kev = k_obj["evaluated"]
            k_obj["pass_pct"] = round((k_obj["passed"] / kev) * 100.0, 2) if kev else 0.0
        pos_ev = acc["by_kind"]["positive_compile"]["evaluated"] + acc["by_kind"]["positive_run"]["evaluated"]
        pos_pa = acc["by_kind"]["positive_compile"]["passed"] + acc["by_kind"]["positive_run"]["passed"]
        neg_ev = acc["by_kind"]["negative"]["evaluated"]
        neg_pa = acc["by_kind"]["negative"]["passed"]
        acc["positive_evaluated"] = pos_ev
        acc["positive_passed"] = pos_pa
        acc["positive_pass_pct"] = round((pos_pa / pos_ev) * 100.0, 2) if pos_ev else 0.0
        acc["negative_evaluated"] = neg_ev
        acc["negative_passed"] = neg_pa
        acc["negative_pass_pct"] = round((neg_pa / neg_ev) * 100.0, 2) if neg_ev else 0.0

    def _finalize_iso(acc: dict) -> None:
        ev = acc["evaluated"]
        acc["pass_pct"] = round((acc["passed"] / ev) * 100.0, 2) if ev else 0.0
        pos_ev = acc["positive_evaluated"]
        neg_ev = acc["negative_evaluated"]
        acc["positive_pass_pct"] = round((acc["positive_passed"] / pos_ev) * 100.0, 2) if pos_ev else 0.0
        acc["negative_pass_pct"] = round((acc["negative_passed"] / neg_ev) * 100.0, 2) if neg_ev else 0.0
        acc["excluded_by_reason"] = dict(sorted(acc["excluded_by_reason"].items()))

    def _add_iso_into(dst: dict, src: dict) -> None:
        for k in (
            "evaluated",
            "passed",
            "positive_evaluated",
            "positive_passed",
            "negative_evaluated",
            "negative_passed",
            "compiler_crashes",
            "runtime_crashes",
            "excluded_non_iso",
        ):
            dst[k] += src[k]
        for rk, rv in src["excluded_by_reason"].items():
            dst["excluded_by_reason"][rk] = dst["excluded_by_reason"].get(rk, 0) + rv

    totals = _empty_acc()
    iso_totals = _empty_iso_acc()
    iso_cc23_totals = _empty_iso_acc()
    for sname, s_obj in suites_acc.items():
        _finalize_acc(s_obj)
        for b_obj in s_obj["buckets"].values():
            _finalize_acc(b_obj)
        for k in (
            "evaluated",
            "passed",
            "xfail",
            "regressions",
            "progressions",
            "crashes",
            "compiler_crashes",
            "runtime_crashes",
            "timeouts",
            "skipped",
        ):
            totals[k] += s_obj[k]
        for kname in ("positive_compile", "positive_run", "negative"):
            for k in (
                "evaluated",
                "passed",
                "xfail",
                "regressions",
                "progressions",
                "crashes",
                "compiler_crashes",
                "runtime_crashes",
                "timeouts",
            ):
                totals["by_kind"][kname][k] += s_obj["by_kind"][kname][k]
        iso_obj = iso_suites_acc[sname]
        _finalize_iso(iso_obj)
        _add_iso_into(iso_totals, iso_obj)
        if suite_modes.get(sname) != "host-header-audit":
            _add_iso_into(iso_cc23_totals, iso_obj)

    _finalize_acc(totals)
    _finalize_iso(iso_totals)
    _finalize_iso(iso_cc23_totals)

    return {
        "generated_utc": generated_utc,
        "cc23": str(cc23),
        "git_sha": git_sha,
        "manifest": manifest,
        "totals": totals,
        "suites": suites_acc,
        "iso_compliance": {
            "totals": iso_totals,
            "cc23_totals": iso_cc23_totals,
            "suites": dict(sorted(iso_suites_acc.items())),
        },
        "regressions": regressions,
        "progressions": progressions,
        "crashes": crashes,
        "compiler_crashes": compiler_crash_list,
        "runtime_crashes": runtime_crash_list,
    }


def build_failure_histograms(
    results: list[TestResult],
    cc23: pathlib.Path,
    root: pathlib.Path,
) -> dict:
    """Aggregate categorized failure histograms across suites and buckets."""
    git_res = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=root, capture_output=True, text=True, check=False)
    git_sha = git_res.stdout.strip() if git_res.returncode == 0 else "unknown"
    generated_utc = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")

    totals: dict[str, int] = {}
    by_suite: dict[str, dict[str, int]] = {}
    by_bucket: dict[str, dict[str, dict[str, int]]] = {}
    samples: dict[str, list[dict[str, str]]] = {}

    for r in results:
        if r.status != "FAIL":
            continue
        cat = r.failure_category or "sema_reject"
        totals[cat] = totals.get(cat, 0) + 1

        s_hist = by_suite.setdefault(r.suite, {})
        s_hist[cat] = s_hist.get(cat, 0) + 1

        sb_hist = by_bucket.setdefault(r.suite, {}).setdefault(r.bucket, {})
        sb_hist[cat] = sb_hist.get(cat, 0) + 1

        cat_samples = samples.setdefault(cat, [])
        if len(cat_samples) < 25:
            cat_samples.append({"test_id": r.test_id, "detail": r.detail})

    return {
        "generated_utc": generated_utc,
        "cc23": str(cc23),
        "git_sha": git_sha,
        "total_failures": sum(totals.values()),
        "totals_by_category": dict(sorted(totals.items(), key=lambda kv: (-kv[1], kv[0]))),
        "by_suite": {
            suite: dict(sorted(hist.items(), key=lambda kv: (-kv[1], kv[0])))
            for suite, hist in sorted(by_suite.items())
        },
        "by_bucket": {
            suite: {
                bucket: dict(sorted(hist.items(), key=lambda kv: (-kv[1], kv[0])))
                for bucket, hist in sorted(buckets.items())
            }
            for suite, buckets in sorted(by_bucket.items())
        },
        "samples_by_category": dict(sorted(samples.items())),
    }


def render_markdown(report: dict) -> str:
    """Format a concise Markdown conformance scorecard."""
    t = report["totals"]
    comp_ices = t.get("compiler_crashes", 0)
    run_crashes = t.get("runtime_crashes", 0)
    lines: list[str] = [
        "# Open-Source C++23 Conformance Scorecard (Layer 1 + Layer 2)",
        "",
        f"- **Generated (UTC):** {report['generated_utc']}",
        f"- **Git SHA:** `{report['git_sha']}`",
        f"- **Compiler:** `{report['cc23']}`",
        f"- **Overall Evaluated:** {t['passed']} / {t['evaluated']} ({t['pass_pct']:.2f}%) | Positive Pass: {t['positive_passed']} / {t['positive_evaluated']} ({t['positive_pass_pct']:.2f}%) | Negative Pass: {t['negative_passed']} / {t['negative_evaluated']} ({t['negative_pass_pct']:.2f}%) | XFAIL: {t['xfail']} | Regressions: {t['regressions']} | ICEs: {comp_ices} | Runtime Crashes: {run_crashes} (Total Crashes: {t['crashes']}) | Skipped: {t['skipped']}",
        "",
    ]

    iso = report.get("iso_compliance")
    if iso:
        ic = iso["cc23_totals"]
        it = iso["totals"]
        lines.extend(
            [
                "## Pure ISO/IEC 14882:2024 (C++23) Compliance Scorecard",
                "",
                f"- **Centurion (`cc23`) Pure-ISO Summary:** {ic['passed']} / {ic['evaluated']} ({ic['pass_pct']:.2f}%) | Positive Pass: {ic['positive_passed']} / {ic['positive_evaluated']} ({ic['positive_pass_pct']:.2f}%) | Negative Pass (ISO §4.1/2): {ic['negative_passed']} / {ic['negative_evaluated']} ({ic['negative_pass_pct']:.2f}%) | ICEs: {ic['compiler_crashes']} | Runtime Crashes: {ic['runtime_crashes']} | Excluded Non-ISO: {ic['excluded_non_iso']}",
                f"- **All Suites Pure-ISO Summary:** {it['passed']} / {it['evaluated']} ({it['pass_pct']:.2f}%) | Positive Pass: {it['positive_passed']} / {it['positive_evaluated']} ({it['positive_pass_pct']:.2f}%) | Negative Pass (ISO §4.1/2): {it['negative_passed']} / {it['negative_evaluated']} ({it['negative_pass_pct']:.2f}%) | ICEs: {it['compiler_crashes']} | Runtime Crashes: {it['runtime_crashes']} | Excluded Non-ISO: {it['excluded_non_iso']}",
                "",
                "| Suite | Pure-ISO Eval | Passed | Pass % | Positive Pass | Negative Pass (ISO §4.1/2) | ICEs | Runtime Crashes | Excluded Non-ISO |",
                "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
            ]
        )
        for suite_name, s in sorted(iso["suites"].items()):
            pos_str = f"{s['positive_passed']}/{s['positive_evaluated']} ({s['positive_pass_pct']:.2f}%)"
            neg_str = f"{s['negative_passed']}/{s['negative_evaluated']} ({s['negative_pass_pct']:.2f}%)"
            lines.append(
                f"| `{suite_name}` | {s['evaluated']} | {s['passed']} | {s['pass_pct']:.2f}% | "
                f"{pos_str} | {neg_str} | {s['compiler_crashes']} | {s['runtime_crashes']} | {s['excluded_non_iso']} |"
            )
        lines.append("")

    lines.extend(
        [
            "## Suite Summary",
            "",
            "| Suite | Evaluated | Passed | Pass % | Positive Pass | Negative Pass | XFAIL | Regressions | ICEs | Runtime Crashes | Timeouts | Skipped |",
            "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]
    )
    for suite_name, s in sorted(report["suites"].items()):
        pos_str = f"{s['positive_passed']}/{s['positive_evaluated']} ({s['positive_pass_pct']:.2f}%)"
        neg_str = f"{s['negative_passed']}/{s['negative_evaluated']} ({s['negative_pass_pct']:.2f}%)"
        lines.append(
            f"| `{suite_name}` | {s['evaluated']} | {s['passed']} | {s['pass_pct']:.2f}% | "
            f"{pos_str} | {neg_str} | {s['xfail']} | {s['regressions']} | {s.get('compiler_crashes', 0)} | {s.get('runtime_crashes', 0)} | {s['timeouts']} | {s['skipped']} |"
        )

    for suite_name, s in sorted(report["suites"].items()):
        lines.extend(
            [
                "",
                f"## Breakdown: `{suite_name}`",
                "",
                "| Bucket (Clause / Header) | Evaluated | Passed | Pass % | Positive Pass | Negative Pass | XFAIL | Crashes | Skipped |",
                "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
            ]
        )
        for bname, b in sorted(s["buckets"].items()):
            bpos = f"{b['positive_passed']}/{b['positive_evaluated']} ({b['positive_pass_pct']:.2f}%)"
            bneg = f"{b['negative_passed']}/{b['negative_evaluated']} ({b['negative_pass_pct']:.2f}%)"
            lines.append(
                f"| `{bname}` | {b['evaluated']} | {b['passed']} | {b['pass_pct']:.2f}% | "
                f"{bpos} | {bneg} | {b['xfail']} | {b['crashes']} | {b['skipped']} |"
            )

    if report.get("compiler_crashes"):
        lines.extend(["", "## Compiler ICEs", ""])
        for item in report["compiler_crashes"]:
            lines.append(f"- `{item['test_id']}` ({item['detail']})")

    if report["regressions"]:
        lines.extend(["", "## Regressions (Sample)", ""])
        for item in report["regressions"]:
            lines.append(f"- `{item['test_id']}` ({item['detail']})")

    return "\n".join(lines) + "\n"


def load_baseline(path: pathlib.Path) -> dict[str, set[str]]:
    """Load baseline passing test IDs per suite."""
    if not path.exists():
        return {}
    data = json.loads(path.read_text(encoding="utf-8"))
    raw_map = data.get("passing_tests", {})
    return {suite: set(ids) for suite, ids in raw_map.items()}


def save_baseline(path: pathlib.Path, results: list[TestResult], cache_dir: pathlib.Path) -> None:
    """Save current passing test IDs per suite to the baseline file."""
    manifest_refs: dict = {}
    manifest_path = cache_dir / "manifest.json"
    if manifest_path.exists():
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            for repo in ("llvm", "gcc"):
                if repo in manifest:
                    manifest_refs[repo] = {
                        "ref": manifest[repo].get("ref"),
                        "commit": manifest[repo].get("commit"),
                    }
        except json.JSONDecodeError:
            pass

    passing_map: dict[str, list[str]] = {}
    for r in results:
        if r.status == "PASS":
            passing_map.setdefault(r.suite, []).append(r.test_id)
    for suite in passing_map:
        passing_map[suite].sort()

    payload = {
        "version": 1,
        "generated_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC"),
        "manifest_refs": manifest_refs,
        "passing_tests": passing_map,
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")


def main() -> int:
    """Parse CLI arguments, execute conformance suites, and emit scorecards."""
    parser = argparse.ArgumentParser(description="Run Layer 1 + Layer 2 C++23 conformance suites")
    parser.add_argument("--cc23", default="build/cc23", help="Path to cc23 compiler binary")
    parser.add_argument("--cache-dir", default=".conformance-cache", help="External suite cache directory")
    parser.add_argument("--stdlib-dir", default="stdlib", help="Sovereign C++23 stdlib header directory")
    parser.add_argument("--suites", default="all", help="Comma-separated: clang-cxx,gcc-cpp23,libcxx-stdlib or all")
    parser.add_argument("--gcc-subdirs", default="cpp23,cpp2b,cpp2a,concepts,coroutines", help="Comma-separated subdirs under g++.dg/")
    parser.add_argument("--all-gcc-subdirs", action="store_true", help="Evaluate all fetched GCC subdirs (cpp23,cpp2a,cpp2b,concepts,coroutines)")
    parser.add_argument("--libcxx-mode", default="both", choices=["cc23", "host-header-audit", "both"], help="libc++ evaluation mode")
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
    args = parser.parse_args()
    _disable_core_dumps()

    root = pathlib.Path(__file__).resolve().parent.parent

    def resolve_path(raw: str) -> pathlib.Path:
        p = pathlib.Path(raw)
        return p if p.is_absolute() else (root / p).resolve()

    cc23 = resolve_path(args.cc23)
    cache_dir = resolve_path(args.cache_dir)
    stdlib_dir = resolve_path(args.stdlib_dir)
    host_cxx = pathlib.Path(args.host_cxx)
    baseline_path = resolve_path(args.baseline)
    out_json = resolve_path(args.out_json)
    out_md = resolve_path(args.out_md)
    out_failures = resolve_path(args.out_failures)

    if not cc23.exists():
        print(f"Error: cc23 binary not found at {cc23}", file=sys.stderr)
        return 2

    try:
        suites = parse_suites_arg(args.suites)
    except ValueError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 2

    if args.all_gcc_subdirs:
        gcc_subdirs = ["cpp23", "cpp2a", "cpp2b", "concepts", "coroutines"]
    else:
        gcc_subdirs = [s.strip() for s in args.gcc_subdirs.split(",") if s.strip()]
    specs = discover_tests(
        cache_dir=cache_dir,
        suites=suites,
        gcc_subdirs=gcc_subdirs,
        libcxx_mode=args.libcxx_mode,
        bucket_filter=args.bucket,
        max_tests_per_bucket=args.max_tests_per_bucket,
        stdlib_dir=stdlib_dir,
    )

    if not specs:
        print(f"Error: No conformance tests discovered in {cache_dir}. Run tools/fetch_conformance_suites.py first.", file=sys.stderr)
        return 2

    active_specs = [s for s in specs if s.kind != "skip"]
    skipped_results = [
        TestResult(
            s.test_id,
            s.suite,
            s.bucket,
            s.kind,
            s.mode,
            "SKIP",
            False,
            False,
            "skipped",
            "",
            False,
            False,
            s.iso_pure,
            "SKIP",
            s.non_iso_reason,
        )
        for s in specs
        if s.kind == "skip"
    ]

    exec_results: list[TestResult] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = [
            pool.submit(execute_single_test, spec, cc23, host_cxx, stdlib_dir, cache_dir, args.timeout)
            for spec in active_specs
        ]
        for fut in concurrent.futures.as_completed(futures):
            exec_results.append(fut.result())

    all_results = skipped_results + exec_results
    all_results.sort(key=lambda r: r.test_id)

    if args.update_baseline:
        save_baseline(baseline_path, all_results, cache_dir)
        baseline_passing = load_baseline(baseline_path)
    else:
        baseline_passing = load_baseline(baseline_path)

    report = build_report(all_results, baseline_passing, cc23, cache_dir, root)
    failures_report = build_failure_histograms(all_results, cc23, root)

    out_json.parent.mkdir(parents=True, exist_ok=True)
    out_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    out_md.parent.mkdir(parents=True, exist_ok=True)
    out_md.write_text(render_markdown(report), encoding="utf-8")
    out_failures.parent.mkdir(parents=True, exist_ok=True)
    out_failures.write_text(json.dumps(failures_report, indent=2) + "\n", encoding="utf-8")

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
            f"  {sname:34s} | {sobj['passed']:4d}/{sobj['evaluated']:4d} ({sobj['pass_pct']:6.2f}%) "
            f"| pos={sobj['positive_passed']:3d}/{sobj['positive_evaluated']:4d} ({sobj['positive_pass_pct']:5.1f}%) "
            f"| neg={sobj['negative_passed']:3d}/{sobj['negative_evaluated']:3d} ({sobj['negative_pass_pct']:5.1f}%) "
            f"| xfail={sobj['xfail']:4d} | reg={sobj['regressions']} | ice={sobj['compiler_crashes']} | run_crash={sobj['runtime_crashes']}"
        )
    iso = report["iso_compliance"]
    ic = iso["cc23_totals"]
    print(
        f"Pure-ISO C++23 (cc23): {ic['passed']}/{ic['evaluated']} passed ({ic['pass_pct']:.2f}%), "
        f"pos={ic['positive_passed']}/{ic['positive_evaluated']} ({ic['positive_pass_pct']:.2f}%), "
        f"neg={ic['negative_passed']}/{ic['negative_evaluated']} ({ic['negative_pass_pct']:.2f}%), "
        f"ices={ic['compiler_crashes']}, runtime_crashes={ic['runtime_crashes']}, "
        f"excluded_non_iso={ic['excluded_non_iso']}"
    )
    for sname, iobj in sorted(iso["suites"].items()):
        print(
            f"  [ISO] {sname:28s} | {iobj['passed']:4d}/{iobj['evaluated']:4d} ({iobj['pass_pct']:6.2f}%) "
            f"| pos={iobj['positive_passed']:3d}/{iobj['positive_evaluated']:4d} ({iobj['positive_pass_pct']:5.1f}%) "
            f"| neg={iobj['negative_passed']:3d}/{iobj['negative_evaluated']:3d} ({iobj['negative_pass_pct']:5.1f}%) "
            f"| ice={iobj['compiler_crashes']} | run_crash={iobj['runtime_crashes']} | excl={iobj['excluded_non_iso']}"
        )

    if args.check_regressions and t["regressions"] > 0:
        print(f"ERROR: {t['regressions']} regression(s) detected against {baseline_path}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
