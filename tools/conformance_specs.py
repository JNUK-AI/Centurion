#!/usr/bin/env python3
"""Test specification parsing, purity classification, and expectation extraction for C++23 conformance."""

from __future__ import annotations

import dataclasses
import pathlib
import re
import resource


def _disable_core_dumps() -> None:
    """Disable core dump generation so crashing tests do not trigger desktop crash handlers."""
    # Linux ignores zero for piped core handlers. One byte prevents handler dispatch.
    resource.setrlimit(resource.RLIMIT_CORE, (1, 1))


def _raise_stack_limit() -> None:
    """Disable core dumps and raise subprocess stack limit to 64 MB for deep self-hosted ccc frames."""
    _disable_core_dumps()
    target = 64 * 1024 * 1024
    try:
        soft, hard = resource.getrlimit(resource.RLIMIT_STACK)
        desired = target if hard == resource.RLIM_INFINITY else min(target, hard)
        if soft != resource.RLIM_INFINITY and soft < desired:
            resource.setrlimit(resource.RLIMIT_STACK, (desired, hard))
    except (ValueError, OSError) as exc:
        _ = exc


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

CCC_SYNTAX_TEMPLATES = (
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
    mode: str  # ccc | host-header-audit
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


_ISO_CLANG_FLAGS = re.compile(
    r"-(?:fms-extensions|fms-compatibility|fborland-extensions|fblocks|fobjc|fcuda|fsycl|fopenmp|fconcepts-ts|fcoroutines-ts)\b"
)
_ISO_CLANG_EXTS = re.compile(
    r"\b(?:__extension__|__typeof__|__label__|__attribute__\s*\(\(|__int128|__float128|__ibm128|_Float128|__builtin_dump_struct)\b"
)
_ISO_GCC_FLAGS = re.compile(r"dg-options[^\n]*(?:-fgnu|-fms-|-fconcepts-ts|-fopenmp|-fplugin|-fabi-version|-fdump-)")
_ISO_GCC_EXTS = re.compile(
    r"\b(?:__extension__|__typeof__|__label__|__attribute__\s*\(\(|__int128|__float128|_Float128|__GXX_|__builtin_trap)\b"
)
_ISO_LIBCXX_REQ = re.compile(r"//\s*REQUIRES:[^\n]*\b(?:stdlib=libc\+\+|libcpp-|has-unix-headers)\b")
_ISO_LIBCXX_EXTS = re.compile(r"\b(?:__int128|__uint128_t|__float128|_Float16|__bf16)\b")


def _check_clang_purity(text: str) -> tuple[bool, str]:
    """Check whether a Clang CXX test is pure ISO C++23."""
    if re.search(r"-std=gnu\+\+", text) and not re.search(r"-std=c\+\+2[3b]", text):
        return False, "gnu_std"
    if _ISO_CLANG_FLAGS.search(text):
        return False, "vendor_flag"
    if _ISO_CLANG_EXTS.search(text):
        return False, "vendor_extension"
    if "expected-warning" in text and not CLANG_CPP23_ERR_RE.search(text):
        return False, "warning_only"
    return True, ""


def _check_gcc_purity(text: str, kind: str) -> tuple[bool, str]:
    """Check whether a GCC g++.dg test is pure ISO C++23."""
    if re.search(r"dg-options[^\n]*-std=gnu\+\+", text):
        return False, "gnu_std"
    if _ISO_GCC_FLAGS.search(text):
        return False, "vendor_flag"
    if _ISO_GCC_EXTS.search(text):
        return False, "vendor_extension"
    if "dg-warning" in text and kind != "negative":
        return False, "warning_only"
    return True, ""


def _check_libcxx_purity(path: pathlib.Path, text: str) -> tuple[bool, str]:
    """Check whether a libc++ test is pure ISO C++23."""
    hardening = path.name.startswith("assert.") or "_LIBCPP_ASSERT_FAILURE" in text or "TEST_LIBCPP_ASSERT_FAILURE" in text
    if hardening:
        return False, "libcxx_hardening"
    if _ISO_LIBCXX_REQ.search(text):
        return False, "libcxx_specific"
    if _ISO_LIBCXX_EXTS.search(text):
        return False, "vendor_extension"
    if path.name.endswith(".verify.cpp") and "expected-warning" in text and not CLANG_CPP23_ERR_RE.search(text):
        return False, "warning_only"
    return True, ""


def classify_iso_purity(suite: str, path: pathlib.Path, text: str, kind: str) -> tuple[bool, str]:
    """Classify whether a conformance test targets pure ISO/IEC 14882:2024 C++23."""
    if suite == "clang-cxx":
        return _check_clang_purity(text)
    if suite == "gcc-cpp23":
        return _check_gcc_purity(text, kind)
    if suite.startswith("libcxx-stdlib"):
        return _check_libcxx_purity(path, text)
    return True, ""


def read_text_lossy(path: pathlib.Path) -> str:
    """Read a test source file safely regardless of encoding quirks."""
    return path.read_text(encoding="utf-8", errors="replace")


def _msg_allows_syntax(msg: str) -> bool:
    lower = msg.lower()
    return any(kw in lower for kw in SYNTAX_ERR_KEYWORDS)


def _resolve_clang_loc(loc_body: str, idx: int, bookmarks: dict[str, int]) -> tuple[int | None, bool]:
    """Resolve one Clang expected-error '@' location modifier."""
    if loc_body in {"*", "*:*"}:
        return None, True
    if loc_body.startswith("+") and loc_body[1:].isdigit():
        return idx + int(loc_body[1:]), False
    if loc_body.startswith("-") and loc_body[1:].isdigit():
        return max(1, idx - int(loc_body[1:])), False
    if loc_body.isdigit():
        return int(loc_body), False
    if loc_body.startswith("#") and loc_body[1:] in bookmarks:
        return bookmarks[loc_body[1:]], False
    return None, True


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
            allows_syntax_error = allows_syntax_error or _msg_allows_syntax(m.group("msg") or "")
            loc = (m.group("loc") or "").strip()
            if not loc:
                expected_lines.append(idx)
                continue
            target, any_flag = _resolve_clang_loc(loc[1:], idx, bookmarks)
            if target is not None:
                expected_lines.append(target)
            allows_any_line = allows_any_line or any_flag
    dedup_lines = tuple(sorted(set(expected_lines)))
    return dedup_lines, allows_syntax_error, (allows_any_line or not dedup_lines)


def _resolve_gcc_spec_tok(spec_tok: str, idx: int) -> tuple[int | None, bool]:
    """Resolve one GCC DejaGnu line offset token."""
    if spec_tok == "0":
        return None, True
    if spec_tok.startswith(".+"):
        return idx + int(spec_tok[2:]), False
    if spec_tok.startswith(".-"):
        return max(1, idx - int(spec_tok[2:])), False
    if spec_tok.isdigit():
        return int(spec_tok), False
    return idx, False


def _gcc_clause_inactive(clause: str) -> bool:
    """Return True when a GCC dg-error target clause excludes C++23."""
    if "c++23" in clause:
        return False
    return bool(GCC_OLD_ONLY_TARGET_RE.search(clause) or GCC_TARGET_CPP26_RE.search(clause))


def extract_gcc_expected_errors(text: str, bucket: str) -> tuple[tuple[int, ...], bool, bool]:
    """Extract active C++23 dg-error line numbers, syntax allowance, and wildcard-line flag from GCC tests."""
    expected_lines: list[int] = []
    allows_any_line = False
    allows_syntax_error = bucket in {"lex", "cpp"}
    for idx, line in enumerate(text.splitlines(), start=1):
        for m in GCC_DG_ERR_RE.finditer(line):
            clause = m.group(1)
            if _gcc_clause_inactive(clause):
                continue
            allows_syntax_error = allows_syntax_error or _msg_allows_syntax(clause)
            line_spec_match = re.search(r"(?:\}\s*|\"\s*)\s*(\.[+-]\d+|\d+)\s*$", clause.strip())
            if not line_spec_match:
                expected_lines.append(idx)
                continue
            target, any_flag = _resolve_gcc_spec_tok(line_spec_match.group(1), idx)
            if target is not None:
                expected_lines.append(target)
            allows_any_line = allows_any_line or any_flag
    dedup_lines = tuple(sorted(set(expected_lines)))
    return dedup_lines, allows_syntax_error, (allows_any_line or not dedup_lines)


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


def _scan_clang_run_lines(lines: list[str]) -> tuple[list[str], list[str], bool]:
    """Scan RUN and UNSUPPORTED directives in a Clang CXX test file."""
    run_stds: list[str] = []
    run_lines: list[str] = []
    for line in lines:
        stripped = line.strip()
        if stripped.startswith("//") and "UNSUPPORTED:" in stripped:
            lower = stripped.lower()
            if "linux" in lower or "c++23" in lower:
                return run_stds, run_lines, True
        if stripped.startswith("//") and "RUN:" in stripped:
            run_lines.append(stripped)
            run_stds.extend(m.group(1).lower() for m in CLANG_STD_RUN_RE.finditer(stripped))
    return run_stds, run_lines, False


def _extract_clang_split(text: str, run_lines: list[str]) -> tuple[tuple[tuple[str, str], ...], str, bool]:
    """Extract single-TU split-file sections when present in a Clang test."""
    if "split-file" not in text:
        return (), text, True
    if any(SPLIT_FILE_MODULE_RUN_RE.search(rl) for rl in run_lines):
        return (), text, False
    parsed = parse_split_files(text)
    if not parsed:
        return (), text, False
    tu_sections = [(fn, c) for fn, c in parsed if pathlib.PurePosixPath(fn).suffix in CPP_SOURCE_SUFFIXES]
    if len(tu_sections) != 1:
        return (), text, False
    return parsed, tu_sections[0][1], True


def parse_clang_test(path: pathlib.Path, test_id: str = "", bucket: str = "", mode: str = "ccc") -> TestSpec:
    """Classify a Clang CXX test file from its lit/verify directives."""
    tid, bkt = (test_id or f"clang-cxx::{path.name}"), (bucket or path.parent.name)
    if path.suffix not in CPP_SOURCE_SUFFIXES:
        return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)
    text = read_text_lossy(path)
    run_stds, run_lines, unsupported = _scan_clang_run_lines(text.splitlines())
    if unsupported or (run_stds and not any(s not in CLANG_CPP26_ONLY_STDS for s in run_stds)):
        return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)
    split_files, err_src, ok = _extract_clang_split(text, run_lines)
    if not ok:
        return TestSpec(tid, "clang-cxx", bkt, path, "skip", mode)
    if CLANG_CPP23_ERR_RE.search(text):
        exp_lines, allow_syn, allow_any = extract_clang_expected_errors(err_src, bkt)
        if err_src is not text and not CLANG_CPP23_ERR_RE.search(err_src):
            _, allow_syn, _ = extract_clang_expected_errors(text, bkt)
            exp_lines, allow_any = (), True
        iso_pure, reason = classify_iso_purity("clang-cxx", path, text, "negative")
        return TestSpec(tid, "clang-cxx", bkt, path, "negative", mode, exp_lines, allow_syn, allow_any, split_files, iso_pure, reason)
    iso_pure, reason = classify_iso_purity("clang-cxx", path, text, "positive_compile")
    return TestSpec(tid, "clang-cxx", bkt, path, "positive_compile", mode, split_files=split_files, iso_pure=iso_pure, non_iso_reason=reason)


def _gcc_do_action(text: str) -> str | None:
    """Extract the effective DejaGnu dg-do action, or None to skip."""
    do_action = "compile"
    for m in GCC_DG_DO_RE.finditer(text):
        do_action, clause = m.group(1), m.group(2)
        if (GCC_TARGET_CPP26_RE.search(clause) and "c++23" not in clause) or do_action == "preprocess":
            return None
    return do_action


def parse_gcc_test(path: pathlib.Path, test_id: str = "", bucket: str = "", mode: str = "ccc") -> TestSpec:
    """Classify a GCC g++.dg test file from its DejaGnu directives."""
    tid, bkt = (test_id or f"gcc-cpp23::{path.name}"), (bucket or path.parent.name)
    if path.suffix not in CPP_SOURCE_SUFFIXES:
        return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)
    text = read_text_lossy(path)
    if "dg-additional-sources" in text or "dg-additional-files" in text:
        return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)
    if re.search(r"\{\s*target\s+[^}]*\b(?:powerpc|ppc_float128|aarch64|arm-|mips|s390|riscv|ia64|sparc)", text):
        return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)
    do_action = _gcc_do_action(text)
    if do_action is None:
        return TestSpec(tid, "gcc-cpp23", bkt, path, "skip", mode)
    has_err = any(not _gcc_clause_inactive(m.group(1)) for m in GCC_DG_ERR_RE.finditer(text))
    if has_err:
        exp_lines, allow_syn, allow_any = extract_gcc_expected_errors(text, bkt)
        iso_pure, reason = classify_iso_purity("gcc-cpp23", path, text, "negative")
        return TestSpec(tid, "gcc-cpp23", bkt, path, "negative", mode, exp_lines, allow_syn, allow_any, (), iso_pure, reason)
    kind = "positive_run" if do_action == "run" else "positive_compile"
    iso_pure, reason = classify_iso_purity("gcc-cpp23", path, text, kind)
    return TestSpec(tid, "gcc-cpp23", bkt, path, kind, mode, iso_pure=iso_pure, non_iso_reason=reason)


def parse_libcxx_test(path: pathlib.Path, test_id: str = "", bucket: str = "", mode: str = "ccc") -> TestSpec:
    """Classify a libc++ test file from its filename convention and lit headers."""
    suite_name = f"libcxx-stdlib[{mode}]"
    tid, bkt, name = (test_id or f"{suite_name}::{path.name}"), (bucket or path.parent.name), path.name
    if name.endswith(".sh.cpp") or not name.endswith(".cpp"):
        return TestSpec(tid, suite_name, bkt, path, "skip", mode)
    text = read_text_lossy(path)
    if LIBCXX_UNSUPPORTED_CPP23_RE.search(text) or LIBCXX_REQUIRES_CPP26_RE.search(text):
        return TestSpec(tid, suite_name, bkt, path, "skip", mode)
    if name.endswith((".verify.cpp", ".compile.fail.cpp", ".fail.cpp")):
        is_verify = name.endswith(".verify.cpp")
        exp, syn, any_ln = extract_clang_expected_errors(text, bkt) if (is_verify or CLANG_CPP23_ERR_RE.search(text)) else ((), False, True)
        iso_pure, reason = classify_iso_purity(suite_name, path, text, "negative")
        return TestSpec(tid, suite_name, bkt, path, "negative", mode, exp, syn, any_ln, (), iso_pure, reason)
    if name.endswith((".compile.pass.cpp", ".link.pass.cpp")):
        iso_pure, reason = classify_iso_purity(suite_name, path, text, "positive_compile")
        return TestSpec(tid, suite_name, bkt, path, "positive_compile", mode, iso_pure=iso_pure, non_iso_reason=reason)
    if name.endswith((".pass.cpp", ".run.pass.cpp")):
        iso_pure, reason = classify_iso_purity(suite_name, path, text, "positive_run")
        return TestSpec(tid, suite_name, bkt, path, "positive_run", mode, iso_pure=iso_pure, non_iso_reason=reason)
    return TestSpec(tid, suite_name, bkt, path, "skip", mode)


_LIBCXX_NAME_DISPATCH: tuple[tuple[str, tuple[tuple[str, str], ...]], ...] = (
    ("input.output/file.streams/c.files/", (("cinttypes", "cinttypes"), ("cstdio", "cstdio"))),
    ("input.output/iostream.format/print.fun/", (("print", "print"),)),
    ("input.output/string.streams/span.streams/", (("spanstream", "spanstream"),)),
    ("input.output/syncstream/", (("syncstream", "syncstream"),)),
    ("language.support/support.initlist/", (("", "initializer_list"),)),
    ("language.support/support.limits/c.limits/", (("cfloat", "cfloat"), ("climits", "climits"))),
    ("language.support/support.limits/support.limits.general/", ((".version.", "version"),)),
    ("language.support/support.runtime/", (("csetjmp", "csetjmp"), ("csignal", "csignal"), ("cstdarg", "cstdarg"), ("ctime", "ctime"))),
    ("language.support/support.exception/", (("stdexcept", "stdexcept"),)),
    ("language.support/support.general/", (("stdfloat", "stdfloat"),)),
    ("numerics/cfenv/", (("cfenv", "cfenv"),)),
    ("localization/c.locales/", (("clocale", "clocale"),)),  # uk-compat: upstream libc++ path
    ("strings/c.strings/", (("cctype", "cctype"), ("cuchar", "cuchar"), ("cwctype", "cwctype"), ("cwchar", "cwchar"), ("cstring", "cstring"))),
    ("thread/thread.stoptoken/", (("stop_token", "stop_token"),)),
    ("utilities/expol/", (("execution", "execution"),)),
    ("utilities/type.index/", (("typeindex", "typeindex"),)),
    ("utilities/utility/mem.res/", (("memory_resource", "memory_resource"),)),
)
_LIBCXX_PREFIX_MAP: tuple[tuple[str, str], ...] = (
    ("algorithms/", "algorithm"), ("concepts/", "concepts"), ("containers/sequences/array/", "array"),
    ("containers/sequences/vector/", "vector"), ("containers/views/views.span/", "span"), ("diagnostics/assertions/", "cassert"),
    ("iterators/", "iterator"), ("language.support/cmp/", "compare"), ("language.support/support.coroutines/", "coroutine"),
    ("language.support/support.dynamic/", "new"), ("language.support/support.exception/", "exception"),
    ("language.support/support.limits/limits/", "limits"), ("language.support/support.rtti/", "typeinfo"),
    ("language.support/support.types/", "cstddef"), ("language.support/cstdint/", "cstdint"),
    ("language.support/support.runtime/", "cstdlib"), ("language.support/support.start.term/", "cstdlib"),
    ("numerics/bit/", "bit"), ("numerics/c.math/", "cmath"), ("numerics/numeric.ops/", "numeric"),
    ("strings/basic.string/", "string"), ("strings/string.view/", "string_view"), ("utilities/expected/", "expected"),
    ("utilities/function.objects/", "functional"), ("utilities/memory/", "memory"), ("utilities/meta/", "type_traits"),
    ("utilities/optional/", "optional"), ("utilities/utility/", "utility"),
)
_LIBCXX_EXTENDED_MAP: tuple[tuple[str, str], ...] = (
    ("atomics/", "atomic"), ("containers/associative/map/", "map"), ("containers/associative/set/", "set"),
    ("containers/container.adaptors/flat.map/", "flat_map"), ("containers/container.adaptors/flat.set/", "flat_set"),
    ("containers/container.adaptors/queue/", "queue"), ("containers/container.adaptors/stack/", "stack"),
    ("containers/sequences/deque/", "deque"), ("containers/sequences/forwardlist/", "forward_list"),
    ("containers/sequences/list/", "list"), ("containers/unord/unord.map/", "unordered_map"),
    ("containers/unord/unord.set/", "unordered_set"), ("containers/views/views.mdspan/", "mdspan"),
    ("diagnostics/stacktrace/", "stacktrace"), ("diagnostics/syserr/", "system_error"),
    ("input.output/file.streams/fstreams/", "fstream"), ("input.output/filesystems/", "filesystem"),
    ("input.output/iostream.format/", "iomanip"), ("input.output/iostream.objects/", "iostream"),
    ("input.output/iostreams.base/", "ios"), ("input.output/stream.buffers/", "streambuf"),
    ("input.output/string.streams/", "sstream"), ("language.support/support.srcloc/", "source_location"),
    ("localization/", "locale"),  # uk-compat: upstream libc++ path
    ("numerics/complex.number/", "complex"), ("numerics/numarray/", "valarray"), ("numerics/numbers/", "numbers"),
    ("numerics/rand/", "random"), ("ranges/", "ranges"), ("re/", "regex"), ("thread/futures/", "future"),
    ("thread/thread.barrier/", "barrier"), ("thread/thread.condition/", "condition_variable"),
    ("thread/thread.latch/", "latch"), ("thread/thread.mutex/", "mutex"), ("thread/thread.semaphore/", "semaphore"),
    ("thread/thread.threads/", "thread"), ("time/", "chrono"), ("utilities/allocator.adaptor/", "scoped_allocator"),
    ("utilities/any/", "any"), ("utilities/charconv/", "charconv"), ("utilities/format/", "format"),
    ("utilities/ratio/", "ratio"), ("utilities/time/", "chrono"), ("utilities/tuple/", "tuple"),
    ("utilities/variant/", "variant"), ("utilities/template.bitset/", "bitset"), ("utilities/bitset/", "bitset"),
)


def _lookup_libcxx_dispatch(norm: str, available_headers: set[str] | None) -> str | None:
    if available_headers is None:
        return None
    for prefix, candidates in _LIBCXX_NAME_DISPATCH:
        if not norm.startswith(prefix):
            continue
        for needle, header in candidates:
            if (not needle or needle in norm) and header in available_headers:
                return header
    return None


def _lookup_libcxx_prefix(norm: str, available_headers: set[str] | None) -> str | None:
    for prefix, header in _LIBCXX_PREFIX_MAP:
        if norm.startswith(prefix):
            return header
    if norm.startswith("input.output/file.streams/c.files/"):
        return "cstdio" if "cstdio" in norm else None
    if norm.startswith("strings/c.strings/"):
        return "cstring" if "cstring" in norm else None
    if not available_headers:
        return None
    for prefix, header in _LIBCXX_EXTENDED_MAP:
        if norm.startswith(prefix) and header in available_headers:
            return header
    return None


def map_libcxx_header_bucket(rel_under_std: str, available_headers: set[str] | None = None) -> str | None:
    """Map a libc++ test path under std/ to a stdlib/ header bucket, or None."""
    norm = rel_under_std.replace("\\", "/")
    hit = _lookup_libcxx_dispatch(norm, available_headers)
    if hit is not None:
        return hit
    return _lookup_libcxx_prefix(norm, available_headers)
