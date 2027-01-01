#!/usr/bin/env python3
"""Offline unit and integration tests for Layer 1 and Layer 2 conformance tooling."""

from __future__ import annotations

import json
import pathlib
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT_DIR = pathlib.Path(__file__).resolve().parent.parent.parent
TOOLS_DIR = ROOT_DIR / "tools"
CCC_BIN = ROOT_DIR / "build" / "ccc"


def import_runner():
    """Import tools/run_conformance.py dynamically."""
    if str(TOOLS_DIR) not in sys.path:
        sys.path.insert(0, str(TOOLS_DIR))
    import run_conformance  # type: ignore[import-not-found]

    return run_conformance


class CoroutineRuntimeTests(unittest.TestCase):
    """Run the coroutine state machine under Centurion. @verifies REQ-CPP23-9.5.4-02-L05"""

    def test_coroutine_runtime(self) -> None:
        rc = import_runner()
        for name in ("coro_control", "coro_frame", "coro_transform"):
            with self.subTest(name=name):
                path = pathlib.Path(__file__).resolve().with_name(name + ".cpp")
                spec = rc.TestSpec(test_id=name, suite="centurion", bucket="coroutines", path=path,
                                   kind="positive_run", mode="ccc")
                result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                               ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
                self.assertEqual(result.status, "PASS", result.detail)


class DirectiveParserTests(unittest.TestCase):
    """Unit tests for Clang, GCC, and libc++ directive parsers."""

    def test_clang_directives(self) -> None:
        rc = import_runner()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)

            ok = tmp_dir / "ok.cpp"
            ok.write_text("// RUN: %clang_cc1 -std=c++23 -verify %s\n// expected-no-diagnostics\nint x = 1;\n", encoding="utf-8")
            self.assertEqual(rc.parse_clang_test(ok).kind, "positive_compile")

            err = tmp_dir / "err.cpp"
            err.write_text("// RUN: %clang_cc1 -std=c++23 -verify %s\nint x = missing; // expected-error {{undeclared}}\n", encoding="utf-8")
            self.assertEqual(rc.parse_clang_test(err).kind, "negative")

            cxx23_err = tmp_dir / "cxx23_err.cpp"
            cxx23_err.write_text("// RUN: %clang_cc1 -std=c++23 -verify=cxx23 %s\nint f(); // cxx23-error {{bad}}\n", encoding="utf-8")
            self.assertEqual(rc.parse_clang_test(cxx23_err).kind, "negative")

            since_cxx23 = tmp_dir / "since_cxx23.cpp"
            since_cxx23.write_text("// RUN: %clang_cc1 -std=c++23 -verify %s\nint g(); // since-cxx23-error {{bad}}\n", encoding="utf-8")
            self.assertEqual(rc.parse_clang_test(since_cxx23).kind, "negative")

            pre_cxx23 = tmp_dir / "pre_cxx23.cpp"
            pre_cxx23.write_text("// RUN: %clang_cc1 -std=c++17 -verify=cxx17 %s\n// RUN: %clang_cc1 -std=c++23 -verify=expected %s\n// expected-no-diagnostics\nint h(); // cxx17-error {{old}}\n", encoding="utf-8")
            self.assertEqual(rc.parse_clang_test(pre_cxx23).kind, "positive_compile")

            cpp26_only = tmp_dir / "cpp26.cpp"
            cpp26_only.write_text("// RUN: %clang_cc1 -std=c++26 -verify %s\nint z = 0;\n", encoding="utf-8")
            self.assertEqual(rc.parse_clang_test(cpp26_only).kind, "skip")

            unsup = tmp_dir / "unsup.cpp"
            unsup.write_text("// UNSUPPORTED: linux\n// expected-no-diagnostics\nint z = 0;\n", encoding="utf-8")
            self.assertEqual(rc.parse_clang_test(unsup).kind, "skip")

    def test_gcc_directives(self) -> None:
        rc = import_runner()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)

            comp = tmp_dir / "comp.C"
            comp.write_text("// { dg-do compile }\nint x = 1;\n", encoding="utf-8")
            self.assertEqual(rc.parse_gcc_test(comp).kind, "positive_compile")

            run = tmp_dir / "run.C"
            run.write_text("// { dg-do run }\nint main() { return 0; }\n", encoding="utf-8")
            self.assertEqual(rc.parse_gcc_test(run).kind, "positive_run")

            err = tmp_dir / "err.C"
            err.write_text("// { dg-do compile }\nint x = nope; // { dg-error \"undeclared\" }\n", encoding="utf-8")
            self.assertEqual(rc.parse_gcc_test(err).kind, "negative")

            cpp26 = tmp_dir / "cpp26.C"
            cpp26.write_text("// { dg-do compile { target c++26 } }\nint x = 1;\n", encoding="utf-8")
            self.assertEqual(rc.parse_gcc_test(cpp26).kind, "skip")

            add_src = tmp_dir / "multi.C"
            add_src.write_text("// { dg-do link }\n// { dg-additional-sources \"other.cc\" }\nint main() { return 0; }\n", encoding="utf-8")
            self.assertEqual(rc.parse_gcc_test(add_src).kind, "skip")

    def test_libcxx_directives(self) -> None:
        rc = import_runner()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)

            comp_pass = tmp_dir / "foo.compile.pass.cpp"
            comp_pass.write_text("int x = 1;\n", encoding="utf-8")
            self.assertEqual(rc.parse_libcxx_test(comp_pass).kind, "positive_compile")

            pass_test = tmp_dir / "foo.pass.cpp"
            pass_test.write_text("int main() { return 0; }\n", encoding="utf-8")
            self.assertEqual(rc.parse_libcxx_test(pass_test).kind, "positive_run")

            verify_test = tmp_dir / "foo.verify.cpp"
            verify_test.write_text("int x = nope; // expected-error {{undeclared}}\n", encoding="utf-8")
            self.assertEqual(rc.parse_libcxx_test(verify_test).kind, "negative")

            comp_fail = tmp_dir / "foo.compile.fail.cpp"
            comp_fail.write_text("int x = nope;\n", encoding="utf-8")
            self.assertEqual(rc.parse_libcxx_test(comp_fail).kind, "negative")

            sh_test = tmp_dir / "foo.sh.cpp"
            sh_test.write_text("// RUN: %{build}\nint main() { return 0; }\n", encoding="utf-8")
            self.assertEqual(rc.parse_libcxx_test(sh_test).kind, "skip")

            unsup = tmp_dir / "unsup.pass.cpp"
            unsup.write_text("// UNSUPPORTED: c++23\nint main() { return 0; }\n", encoding="utf-8")
            self.assertEqual(rc.parse_libcxx_test(unsup).kind, "skip")

    def test_expected_error_line_and_syntax_extraction(self) -> None:
        rc = import_runner()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)

            clang_f = tmp_dir / "clang_lines.cpp"
            clang_f.write_text(
                "// RUN: %clang_cc1 -std=c++23 -verify %s\n"
                "// expected-error@+1 {{undeclared identifier}}\n"
                "int a = nope;\n"
                "int b = bad; // #mark\n"
                "// expected-error@#mark {{undeclared}}\n"
                "int c = ok;\n"
                "// expected-error@-1 {{undeclared}}\n",
                encoding="utf-8",
            )
            spec = rc.parse_clang_test(clang_f, bucket="basic")
            self.assertEqual(spec.kind, "negative")
            self.assertEqual(spec.expected_error_lines, (3, 4, 6))
            self.assertFalse(spec.allows_syntax_error)
            self.assertFalse(spec.allows_any_line)

            clang_syn = tmp_dir / "clang_syn.cpp"
            clang_syn.write_text(
                "// RUN: %clang_cc1 -std=c++23 -verify %s\n"
                "int x = ; // expected-error {{expected expression}}\n",
                encoding="utf-8",
            )
            syn_spec = rc.parse_clang_test(clang_syn, bucket="expr")
            self.assertEqual(syn_spec.expected_error_lines, (2,))
            self.assertTrue(syn_spec.allows_syntax_error)

            gcc_f = tmp_dir / "gcc_lines.C"
            gcc_f.write_text(
                "// { dg-do compile }\n"
                "int a = bad;\n"
                "// { dg-error \"undeclared\" \"\" { target *-*-* } .-1 }\n"
                "// { dg-error \"type\" \"\" { target *-*-* } .+1 }\n"
                "int b = bad2;\n"
                "int c = bad3; // { dg-error \"invalid\" }\n",
                encoding="utf-8",
            )
            gcc_spec = rc.parse_gcc_test(gcc_f, bucket="cpp23")
            self.assertEqual(gcc_spec.kind, "negative")
            self.assertEqual(gcc_spec.expected_error_lines, (2, 5, 6))
            self.assertFalse(gcc_spec.allows_syntax_error)

            gcc_old = tmp_dir / "gcc_old_target.C"
            gcc_old.write_text(
                "// { dg-do compile { target c++11 } }\n"
                "constexpr int a = -42 << 1; // { dg-error \"negative\" \"\" { target c++17_down } }\n"
                "static_assert(a == -84);\n",
                encoding="utf-8",
            )
            gcc_old_spec = rc.parse_gcc_test(gcc_old, bucket="cpp2a")
            self.assertEqual(gcc_old_spec.kind, "positive_compile")

            libcxx_v = tmp_dir / "anyline.verify.cpp"
            libcxx_v.write_text(
                "// expected-error@*:* {{static assertion failed}}\n"
                "static_assert(false);\n",
                encoding="utf-8",
            )
            libcxx_spec = rc.parse_libcxx_test(libcxx_v, bucket="concepts")
            self.assertEqual(libcxx_spec.kind, "negative")
            self.assertTrue(libcxx_spec.allows_any_line)
            self.assertFalse(libcxx_spec.allows_syntax_error)

    def test_split_file_and_dynamic_stdlib_buckets(self) -> None:
        rc = import_runner()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)

            simple_split = tmp_dir / "simple_split.cpp"
            simple_split.write_text(
                "// RUN: split-file %s %t\n"
                "// RUN: %clang_cc1 -std=c++23 -fsyntax-only -verify %t/main.cpp\n"
                "// expected-no-diagnostics\n"
                "//--- inc.h\n"
                "inline int helper() { return 7; }\n"
                "//--- main.cpp\n"
                "#include \"inc.h\"\n"
                "int f() { return helper(); }\n",
                encoding="utf-8",
            )
            split_spec = rc.parse_clang_test(simple_split, bucket="basic")
            self.assertEqual(split_spec.kind, "positive_compile")
            self.assertEqual(len(split_spec.split_files), 2)
            self.assertEqual(split_spec.split_files[0][0], "inc.h")
            self.assertEqual(split_spec.split_files[1][0], "main.cpp")

            mod_split = tmp_dir / "mod_split.cpp"
            mod_split.write_text(
                "// RUN: split-file %s %t\n"
                "// RUN: %clang_cc1 -std=c++20 %t/M.cpp -emit-module-interface -o %t/M.pcm\n"
                "//--- M.cpp\n"
                "export module M;\n"
                "//--- use.cpp\n"
                "import M;\n",
                encoding="utf-8",
            )
            self.assertEqual(rc.parse_clang_test(mod_split, bucket="module").kind, "skip")

            self.assertIsNone(rc.map_libcxx_header_bucket("utilities/tuple/tuple.tuple/empty.pass.cpp"))
            self.assertEqual(
                rc.map_libcxx_header_bucket("utilities/tuple/tuple.tuple/empty.pass.cpp", available_headers={"tuple"}),
                "tuple",
            )

    def test_stage5_name_dispatch_buckets(self) -> None:
        rc = import_runner()
        cases = {
            "input.output/file.streams/c.files/cinttypes.pass.cpp": "cinttypes",
            "input.output/file.streams/c.files/cstdio.pass.cpp": "cstdio",
            "input.output/iostream.format/print.fun/print.pass.cpp": "print",
            "input.output/string.streams/span.streams/spanstream.pass.cpp": "spanstream",
            "input.output/syncstream/syncstream.pass.cpp": "syncstream",
            "language.support/support.initlist/support.initlist.cons/ctor.pass.cpp": "initializer_list",
            "language.support/support.limits/c.limits/cfloat.pass.cpp": "cfloat",
            "language.support/support.limits/c.limits/climits.pass.cpp": "climits",
            "language.support/support.limits/support.limits.general/vector.version.compile.pass.cpp": "version",
            "language.support/support.runtime/csetjmp.pass.cpp": "csetjmp",
            "language.support/support.runtime/csignal.pass.cpp": "csignal",
            "language.support/support.runtime/cstdarg.pass.cpp": "cstdarg",
            "language.support/support.runtime/ctime.pass.cpp": "ctime",
            "language.support/support.exception/stdexcept.pass.cpp": "stdexcept",
            "language.support/support.general/stdfloat.pass.cpp": "stdfloat",
            "numerics/cfenv/cfenv.pass.cpp": "cfenv",
            "localization/c.locales/clocale.pass.cpp": "clocale",
            "strings/c.strings/cctype.pass.cpp": "cctype",
            "strings/c.strings/cuchar.pass.cpp": "cuchar",
            "strings/c.strings/cwctype.pass.cpp": "cwctype",
            "strings/c.strings/cwchar.pass.cpp": "cwchar",
            "strings/c.strings/cstring.pass.cpp": "cstring",
            "thread/thread.stoptoken/stop_token.pass.cpp": "stop_token",
            "utilities/expol/execution.pass.cpp": "execution",
            "utilities/type.index/typeindex.pass.cpp": "typeindex",
            "utilities/utility/mem.res/memory_resource.pass.cpp": "memory_resource",
        }
        # Paths under name_dispatch-only prefixes stay unmapped when the header
        # file does not exist in stdlib/ (legacy prefix_map buckets are ungated
        # and therefore excluded from the negative assertions).
        gated_only = [p for p, h in cases.items() if p not in (
            "input.output/file.streams/c.files/cinttypes.pass.cpp",
            "input.output/file.streams/c.files/cstdio.pass.cpp",
            "language.support/support.runtime/csetjmp.pass.cpp",
            "language.support/support.runtime/csignal.pass.cpp",
            "language.support/support.runtime/cstdarg.pass.cpp",
            "language.support/support.runtime/ctime.pass.cpp",
            "language.support/support.exception/stdexcept.pass.cpp",
            "strings/c.strings/cstring.pass.cpp",
            "utilities/utility/mem.res/memory_resource.pass.cpp",
        )]
        for path in gated_only:
            with self.subTest(path=path):
                self.assertIsNone(rc.map_libcxx_header_bucket(path))
        for path, header in cases.items():
            with self.subTest(path=path):
                self.assertEqual(
                    rc.map_libcxx_header_bucket(path, available_headers={header}),
                    header,
                )
        # A different available header must not claim the bucket.
        self.assertIsNone(
            rc.map_libcxx_header_bucket("utilities/type.index/typeindex.pass.cpp", available_headers={"utility"})
        )


class NestedBaseTests(unittest.TestCase):
    """Run nested base conversions under Centurion. @verifies REQ-CPP23-13.8-01-L06"""

    def test_nested_base(self) -> None:
        rc = import_runner()
        for name in ("nested_base", "list_emplace", "initial_suspend"):
            with self.subTest(name=name):
                path = pathlib.Path(__file__).resolve().with_name(name + ".cpp")
                spec = rc.TestSpec(test_id=name, suite="centurion", bucket="list", path=path,
                                   kind="positive_run", mode="ccc")
                result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                               ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
                self.assertEqual(result.status, "PASS", result.detail)


class CalendarTests(unittest.TestCase):
    """Compile and run calendar traits, casts and duration conversions under Centurion."""

    def test_calendar_traits(self) -> None:
        rc = import_runner()
        path = pathlib.Path(__file__).resolve().with_name("calendar_traits.cpp")
        spec = rc.TestSpec(test_id="calendar_traits", suite="centurion", bucket="chrono", path=path,
                           kind="positive_run", mode="ccc")
        result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                        ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
        self.assertEqual(result.status, "PASS", result.detail)


class StorageRuntimeTests(unittest.TestCase):
    """Run replacement operators and reference storage. @verifies REQ-CPP23-7.2-01-L10"""

    def test_storage_runtime(self) -> None:
        rc = import_runner()
        for name in ("reference_storage", "replace_storage", "aligned_storage",
                     "shared_storage", "locale_storage"):
            with self.subTest(name=name):
                path = pathlib.Path(__file__).resolve().with_name(name + ".cpp")
                spec = rc.TestSpec(test_id=name, suite="centurion", bucket="storage", path=path,
                                   kind="positive_run", mode="ccc")
                result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                               ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
                self.assertEqual(result.status, "PASS", result.detail)


class FutureRuntimeTests(unittest.TestCase):
    """Run the sovereign futures header under Centurion. @verifies REQ-CPP23-33-01-L06"""

    def test_future_runtime(self) -> None:
        rc = import_runner()
        for name in ("reference_promise", "packaged_task"):
            with self.subTest(name=name):
                path = pathlib.Path(__file__).resolve().with_name(name + ".cpp")
                spec = rc.TestSpec(test_id=name, suite="centurion", bucket="futures", path=path,
                                   kind="positive_run", mode="ccc")
                result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                               ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
                self.assertEqual(result.status, "PASS", result.detail)


class ArrayRangeTests(unittest.TestCase):
    """Check array size after deduction. @verifies REQ-CPP23-STDLIB-17B-L07"""

    def test_array_size(self) -> None:
        rc = import_runner()
        path = pathlib.Path(__file__).resolve().with_name("array_size.cpp")
        spec = rc.TestSpec(test_id="array_size", suite="centurion", bucket="ranges", path=path,
                           kind="positive_run", mode="ccc")
        result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                        ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
        self.assertEqual(result.status, "PASS", result.detail)


class RandomRuntimeTests(unittest.TestCase):
    """Run engine and distribution tests. @verifies REQ-CPP23-27-02-L08"""

    def test_random_runtime(self) -> None:
        rc = import_runner()
        cases = (
            "random_bits", "random_canonical", "random_conversion", "random_carry", "random_defaults",
            "random_engines", "random_engine_stream", "random_extended", "random_stream",
            "random_generator", "random_parameters", "random_scalar", "random_seed",
            "random_types", "random_weights", "random_width",
        )
        for name in cases:
            with self.subTest(name=name):
                path = pathlib.Path(__file__).resolve().with_name(name + ".cpp")
                spec = rc.TestSpec(test_id=name, suite="centurion", bucket="random", path=path,
                                   kind="positive_run", mode="ccc")
                result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                               ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
                self.assertEqual(result.status, "PASS", result.detail)

    def test_random_stream_header(self) -> None:
        """Check stream round trips with the host header oracle. @verifies REQ-CPP23-STDLIB-17C-L14"""
        rc = import_runner()
        path = pathlib.Path(__file__).resolve().with_name("random_stream.cpp")
        spec = rc.TestSpec(test_id="random_stream", suite="centurion", bucket="random", path=path,
                           kind="positive_run", mode="host-header-audit")
        result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                        ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
        self.assertEqual(result.status, "PASS", result.detail)


class ThreadRuntimeTests(unittest.TestCase):
    """Run thread and unwind checks under Centurion. @verifies REQ-CPP23-33-01-L12"""

    def test_thread_runtime(self) -> None:
        rc = import_runner()
        for name in ("thread_arguments", "thread_exception"):
            with self.subTest(name=name):
                path = pathlib.Path(__file__).resolve().with_name(name + ".cpp")
                spec = rc.TestSpec(test_id=name, suite="centurion", bucket="thread", path=path,
                                   kind="positive_run", mode="ccc")
                result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                               ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
                self.assertEqual(result.status, "PASS", result.detail)


class AllocatorTests(unittest.TestCase):
    """Run raw allocation checks under Centurion. @verifies REQ-CPP23-20-01-L04"""

    def test_raw_allocation(self) -> None:
        rc = import_runner()
        name = "allocator_raw"
        path = pathlib.Path(__file__).resolve().with_name(name + ".cpp")
        spec = rc.TestSpec(test_id=name, suite="centurion", bucket="memory", path=path,
                           kind="positive_run", mode="ccc")
        result = rc.execute_single_test(spec, CCC_BIN, pathlib.Path("/usr/bin/clang++"),
                                       ROOT_DIR / "stdlib", ROOT_DIR, 15.0)
        self.assertEqual(result.status, "PASS", result.detail)


class CrashClassificationTests(unittest.TestCase):
    """Verify negative tests never pass when the compiler crashes or times out."""

    def test_crash_never_passes_negative_test(self) -> None:
        rc = import_runner()
        spec = rc.TestSpec(
            test_id="clang-cxx::basic/crash.cpp",
            suite="clang-cxx",
            bucket="basic",
            path=pathlib.Path("crash.cpp"),
            kind="negative",
            mode="ccc",
        )
        outcome_sigsegv = rc.classify_process_result(spec, compile_rc=-11, run_rc=None, timed_out=False, output_exists=False)
        self.assertEqual(outcome_sigsegv.status, "FAIL")
        self.assertTrue(outcome_sigsegv.crash)

        outcome_139 = rc.classify_process_result(spec, compile_rc=139, run_rc=None, timed_out=False, output_exists=False)
        self.assertEqual(outcome_139.status, "FAIL")
        self.assertTrue(outcome_139.crash)

        outcome_cli_err = rc.classify_process_result(spec, compile_rc=2, run_rc=None, timed_out=False, output_exists=False)
        self.assertEqual(outcome_cli_err.status, "FAIL")
        self.assertFalse(outcome_cli_err.crash)

        outcome_diag = rc.classify_process_result(spec, compile_rc=1, run_rc=None, timed_out=False, output_exists=False)
        self.assertEqual(outcome_diag.status, "PASS")
        self.assertFalse(outcome_diag.crash)

        outcome_timeout = rc.classify_process_result(spec, compile_rc=None, run_rc=None, timed_out=True, output_exists=False)
        self.assertEqual(outcome_timeout.status, "FAIL")
        self.assertTrue(outcome_timeout.timeout)

        run_spec = rc.TestSpec(
            test_id="libcxx-stdlib[host-header-audit]::utilities/optional/reset.pass.cpp",
            suite="libcxx-stdlib[host-header-audit]",
            bucket="optional",
            path=pathlib.Path("reset.pass.cpp"),
            kind="positive_run",
            mode="host-header-audit",
        )
        outcome_assert = rc.classify_process_result(run_spec, compile_rc=0, run_rc=134, timed_out=False, output_exists=True)
        self.assertEqual(outcome_assert.status, "FAIL")
        self.assertFalse(outcome_assert.crash)

        outcome_run_segv = rc.classify_process_result(run_spec, compile_rc=0, run_rc=-11, timed_out=False, output_exists=True)
        self.assertEqual(outcome_run_segv.status, "FAIL")
        self.assertTrue(outcome_run_segv.crash)

    def test_mocked_sigsegv_increments_crashes_in_runner(self) -> None:
        rc = import_runner()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)
            cache_dir = tmp_dir / "cache"
            clang_basic = cache_dir / "llvm-project" / "clang" / "test" / "CXX" / "basic"
            clang_basic.mkdir(parents=True)
            (clang_basic / "neg.cpp").write_text("// RUN: %clang_cc1 -std=c++23 -verify %s\nint a = bad; // expected-error {{x}}\n", encoding="utf-8")

            spec = rc.TestSpec(
                test_id="clang-cxx::basic/neg.cpp",
                suite="clang-cxx",
                bucket="basic",
                path=clang_basic / "neg.cpp",
                kind="negative",
                mode="ccc",
            )
            fake_completed = subprocess.CompletedProcess(args=["ccc"], returncode=-11, stdout="", stderr="segfault")
            with mock.patch("subprocess.run", return_value=fake_completed):
                res = rc.execute_single_test(
                    spec=spec,
                    ccc=CCC_BIN,
                    host_cxx=pathlib.Path("/usr/bin/clang++"),
                    stdlib_dir=ROOT_DIR / "stdlib",
                    cache_dir=cache_dir,
                    timeout_s=5.0,
                )
            self.assertEqual(res.status, "FAIL")
            self.assertTrue(res.crash)

    def test_disable_core_dumps_applied_to_compiler_and_run_children(self) -> None:
        rc = import_runner()
        proc = subprocess.run(
            [sys.executable, "-c", "import resource; print(resource.getrlimit(resource.RLIMIT_CORE))"],
            capture_output=True,
            text=True,
            check=True,
            preexec_fn=rc._disable_core_dumps,
        )
        # Linux skips piped core handlers only for the one-byte sentinel.
        self.assertEqual(proc.stdout.strip(), "(1, 1)")

        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)
            cache_dir = tmp_dir / "cache"
            test_dir = cache_dir / "llvm-project" / "libcxx" / "test" / "std" / "utilities"
            test_dir.mkdir(parents=True)
            src_path = test_dir / "abort.pass.cpp"
            src_path.write_text("int main() { return 0; }\n", encoding="utf-8")

            spec = rc.TestSpec(
                test_id="libcxx-stdlib[ccc]::utilities/abort.pass.cpp",
                suite="libcxx-stdlib[ccc]",
                bucket="utilities",
                path=src_path,
                kind="positive_run",
                mode="ccc",
            )
            recorded_preexec: list[tuple[list[str], object]] = []

            def fake_run(cmd, *args, **kwargs):
                recorded_preexec.append((list(cmd), kwargs.get("preexec_fn")))
                if "-o" in cmd:
                    out_file = pathlib.Path(cmd[cmd.index("-o") + 1])
                    out_file.write_bytes(b"\x7fELF")
                    return subprocess.CompletedProcess(args=cmd, returncode=0, stdout="", stderr="")
                return subprocess.CompletedProcess(args=cmd, returncode=-6, stdout="", stderr="aborted")

            with mock.patch("subprocess.run", side_effect=fake_run):
                res = rc.execute_single_test(
                    spec=spec,
                    ccc=CCC_BIN,
                    host_cxx=pathlib.Path("/usr/bin/clang++"),
                    stdlib_dir=ROOT_DIR / "stdlib",
                    cache_dir=cache_dir,
                    timeout_s=5.0,
                )

            self.assertEqual(len(recorded_preexec), 2)
            self.assertIs(recorded_preexec[0][1], rc._raise_stack_limit)
            self.assertIs(recorded_preexec[1][1], rc._disable_core_dumps)
            self.assertEqual(res.status, "FAIL")
            self.assertFalse(res.crash)
            self.assertEqual(res.failure_category, "runtime_abort")


class NegativeDiagnosticFidelityTests(unittest.TestCase):
    """Verify negative tests check diagnostic phase (syntax vs semantic) and line matching."""

    def test_rejects_syntax_error_on_semantic_negative_test(self) -> None:
        rc = import_runner()
        spec = rc.TestSpec(
            test_id="clang-cxx::temp/sem.cpp",
            suite="clang-cxx",
            bucket="temp",
            path=pathlib.Path("sem.cpp"),
            kind="negative",
            mode="ccc",
            expected_error_lines=(12,),
            allows_syntax_error=False,
            allows_any_line=False,
        )
        stderr_syntax = "sem.cpp:12:5: Parser requires the expected token. Detail: expected ';'.\n"
        out = rc.classify_process_result(
            spec, compile_rc=1, run_rc=None, timed_out=False, output_exists=False, stderr_text=stderr_syntax
        )
        self.assertEqual(out.status, "FAIL")
        self.assertFalse(out.crash)

    def test_rejects_wrong_line_and_accepts_matching_semantic_line(self) -> None:
        rc = import_runner()
        spec = rc.TestSpec(
            test_id="clang-cxx::basic/sem.cpp",
            suite="clang-cxx",
            bucket="basic",
            path=pathlib.Path("sem.cpp"),
            kind="negative",
            mode="ccc",
            expected_error_lines=(20,),
            allows_syntax_error=False,
            allows_any_line=False,
        )
        stderr_wrong_line = "sem.cpp:2:9: Identifier has no prior declaration in scope. Detail: nope.\n"
        out_wrong = rc.classify_process_result(
            spec, compile_rc=1, run_rc=None, timed_out=False, output_exists=False, stderr_text=stderr_wrong_line
        )
        self.assertEqual(out_wrong.status, "FAIL")

        stderr_right_line = "sem.cpp:21:9: Identifier has no prior declaration in scope. Detail: nope.\n"
        out_ok = rc.classify_process_result(
            spec, compile_rc=1, run_rc=None, timed_out=False, output_exists=False, stderr_text=stderr_right_line
        )
        self.assertEqual(out_ok.status, "PASS")

    def test_allows_syntax_error_and_any_line_when_flagged(self) -> None:
        rc = import_runner()
        syn_spec = rc.TestSpec(
            test_id="clang-cxx::lex/syn.cpp",
            suite="clang-cxx",
            bucket="lex",
            path=pathlib.Path("syn.cpp"),
            kind="negative",
            mode="ccc",
            expected_error_lines=(5,),
            allows_syntax_error=True,
            allows_any_line=False,
        )
        stderr_syn = "syn.cpp:5:1: Parser requires a valid expression.\n"
        out_syn = rc.classify_process_result(
            syn_spec, compile_rc=1, run_rc=None, timed_out=False, output_exists=False, stderr_text=stderr_syn
        )
        self.assertEqual(out_syn.status, "PASS")

        any_spec = rc.TestSpec(
            test_id="libcxx-stdlib[ccc]::concepts/c.verify.cpp",
            suite="libcxx-stdlib[ccc]",
            bucket="concepts",
            path=pathlib.Path("c.verify.cpp"),
            kind="negative",
            mode="ccc",
            expected_error_lines=(),
            allows_syntax_error=False,
            allows_any_line=True,
        )
        stderr_sem = "c.verify.cpp:99:3: Type mismatch. Detail: bad.\n"
        out_any = rc.classify_process_result(
            any_spec, compile_rc=1, run_rc=None, timed_out=False, output_exists=False, stderr_text=stderr_sem
        )
        self.assertEqual(out_any.status, "PASS")

    def test_failure_category_classification_and_histogram(self) -> None:
        rc = import_runner()
        pos_spec = rc.TestSpec(
            test_id="clang-cxx::expr/pos.cpp",
            suite="clang-cxx",
            bucket="expr",
            path=pathlib.Path("pos.cpp"),
            kind="positive_compile",
            mode="ccc",
        )
        out_syn = rc.classify_process_result(
            pos_spec,
            compile_rc=1,
            run_rc=None,
            timed_out=False,
            output_exists=False,
            stderr_text="pos.cpp:4:2: Parser requires the expected token. Detail: }.\n",
        )
        self.assertEqual(out_syn.failure_category, "syntax_error")

        out_sema = rc.classify_process_result(
            pos_spec,
            compile_rc=1,
            run_rc=None,
            timed_out=False,
            output_exists=False,
            stderr_text="pos.cpp:4:2: Identifier has no prior declaration in scope. Detail: x.\n",
        )
        self.assertEqual(out_sema.failure_category, "sema_reject")

        out_link = rc.classify_process_result(
            pos_spec,
            compile_rc=1,
            run_rc=None,
            timed_out=False,
            output_exists=False,
            stderr_text="pos.cpp:1:1: Internal verifier detected an invalid invariant. Detail: ELF64 emission failed.\n",
        )
        self.assertEqual(out_link.failure_category, "codegen_link_fail")

        neg_spec = rc.TestSpec(
            test_id="clang-cxx::basic/neg.cpp",
            suite="clang-cxx",
            bucket="basic",
            path=pathlib.Path("neg.cpp"),
            kind="negative",
            mode="ccc",
            expected_error_lines=(10,),
            allows_syntax_error=False,
            allows_any_line=False,
        )
        out_miss = rc.classify_process_result(
            neg_spec, compile_rc=0, run_rc=None, timed_out=False, output_exists=True, stderr_text=""
        )
        self.assertEqual(out_miss.failure_category, "missing_diag")

        out_line = rc.classify_process_result(
            neg_spec,
            compile_rc=1,
            run_rc=None,
            timed_out=False,
            output_exists=False,
            stderr_text="neg.cpp:2:1: Identifier has no prior declaration in scope. Detail: x.\n",
        )
        self.assertEqual(out_line.failure_category, "wrong_diag_line")

        hist = rc.build_failure_histograms(
            [
                rc.TestResult("t1", "clang-cxx", "expr", "positive_compile", "ccc", "FAIL", False, False, "compile failed", "syntax_error"),
                rc.TestResult("t2", "clang-cxx", "expr", "positive_compile", "ccc", "PASS", False, False, "ok", ""),
                rc.TestResult("t3", "clang-cxx", "basic", "negative", "ccc", "FAIL", False, False, "missed line", "wrong_diag_line"),
            ],
            pathlib.Path("build/ccc"),
            ROOT_DIR,
        )
        self.assertEqual(hist["total_failures"], 2)
        self.assertEqual(hist["totals_by_category"]["syntax_error"], 1)
        self.assertEqual(hist["totals_by_category"]["wrong_diag_line"], 1)
        self.assertEqual(hist["by_bucket"]["clang-cxx"]["expr"]["syntax_error"], 1)

    def test_ice_vs_runtime_crash_and_iso_compliance_reporting(self) -> None:
        rc = import_runner()
        neg_spec = rc.TestSpec(
            test_id="clang-cxx::temp/sem.cpp",
            suite="clang-cxx",
            bucket="temp",
            path=pathlib.Path("sem.cpp"),
            kind="negative",
            mode="ccc",
            expected_error_lines=(20,),
            allows_syntax_error=False,
            allows_any_line=False,
        )
        out_ice = rc.classify_process_result(
            neg_spec, compile_rc=-11, run_rc=None, timed_out=False, output_exists=False
        )
        self.assertEqual(out_ice.status, "FAIL")
        self.assertTrue(out_ice.crash)
        self.assertTrue(out_ice.compiler_crash)
        self.assertFalse(out_ice.runtime_crash)
        self.assertEqual(out_ice.failure_category, "compiler_ice")
        self.assertEqual(out_ice.iso_status, "FAIL")

        out_wrong_line = rc.classify_process_result(
            neg_spec,
            compile_rc=1,
            run_rc=None,
            timed_out=False,
            output_exists=False,
            stderr_text="sem.cpp:3:1: Identifier has no prior declaration in scope. Detail: x.\n",
        )
        self.assertEqual(out_wrong_line.status, "FAIL")
        self.assertEqual(out_wrong_line.failure_category, "wrong_diag_line")
        self.assertEqual(out_wrong_line.iso_status, "PASS")

        out_syntax_only = rc.classify_process_result(
            neg_spec,
            compile_rc=1,
            run_rc=None,
            timed_out=False,
            output_exists=False,
            stderr_text="sem.cpp:3:1: Parser requires the expected token. Detail: ';'.\n",
        )
        self.assertEqual(out_syntax_only.status, "FAIL")
        self.assertEqual(out_syntax_only.iso_status, "FAIL")

        out_missing = rc.classify_process_result(
            neg_spec, compile_rc=0, run_rc=None, timed_out=False, output_exists=True
        )
        self.assertEqual(out_missing.iso_status, "FAIL")

        run_spec = rc.TestSpec(
            test_id="gcc-cpp23::cpp23/run.C",
            suite="gcc-cpp23",
            bucket="cpp23",
            path=pathlib.Path("run.C"),
            kind="positive_run",
            mode="ccc",
        )
        out_run_crash = rc.classify_process_result(
            run_spec, compile_rc=0, run_rc=-11, timed_out=False, output_exists=True
        )
        self.assertEqual(out_run_crash.status, "FAIL")
        self.assertTrue(out_run_crash.crash)
        self.assertFalse(out_run_crash.compiler_crash)
        self.assertTrue(out_run_crash.runtime_crash)
        self.assertEqual(out_run_crash.failure_category, "runtime_crash")
        self.assertEqual(out_run_crash.iso_status, "FAIL")

        # ISO purity classification checks.
        self.assertEqual(
            rc.classify_iso_purity("clang-cxx", pathlib.Path("a.cpp"), "// RUN: -std=gnu++23\nint x;", "positive_compile"),
            (False, "gnu_std"),
        )
        self.assertEqual(
            rc.classify_iso_purity("clang-cxx", pathlib.Path("a.cpp"), "// expected-warning {{w}}\nint x;", "positive_compile"),
            (False, "warning_only"),
        )
        self.assertEqual(
            rc.classify_iso_purity("gcc-cpp23", pathlib.Path("a.C"), "__extension__ int x;", "positive_compile"),
            (False, "vendor_extension"),
        )
        self.assertEqual(
            rc.classify_iso_purity("libcxx-stdlib[ccc]", pathlib.Path("assert.foo.pass.cpp"), "int main(){}", "positive_run"),
            (False, "libcxx_hardening"),
        )
        self.assertEqual(
            rc.classify_iso_purity(
                "libcxx-stdlib[ccc]",
                pathlib.Path("portable.pass.cpp"),
                "// _LIBCPP_DISABLE_DEPRECATION_WARNINGS\nLIBCPP_ASSERT(true);\nint main(){}",
                "positive_run",
            ),
            (True, ""),
        )

        # Report aggregation checks.
        results = [
            rc.TestResult("c1", "clang-cxx", "temp", "negative", "ccc", "FAIL", False, False, "missed line", "wrong_diag_line", False, False, True, "PASS", ""),
            rc.TestResult("c2", "clang-cxx", "temp", "positive_compile", "ccc", "FAIL", True, False, "compiler crash rc=-11", "compiler_ice", True, False, True, "FAIL", ""),
            rc.TestResult("c3", "clang-cxx", "temp", "positive_compile", "ccc", "FAIL", False, False, "ext", "sema_reject", False, False, False, "FAIL", "vendor_extension"),
            rc.TestResult("g1", "gcc-cpp23", "cpp23", "positive_run", "ccc", "FAIL", True, False, "runtime crash rc=-11", "runtime_crash", False, True, True, "FAIL", ""),
            rc.TestResult("h1", "libcxx-stdlib[host-header-audit]", "bit", "positive_run", "host-header-audit", "PASS", False, False, "run ok", "", False, False, True, "PASS", ""),
        ]
        report = rc.build_report(results, {}, pathlib.Path("build/ccc"), pathlib.Path(".cache"), ROOT_DIR)
        self.assertEqual(report["totals"]["compiler_crashes"], 1)
        self.assertEqual(report["totals"]["runtime_crashes"], 1)
        self.assertEqual(report["totals"]["crashes"], 2)
        self.assertEqual(len(report["compiler_crashes"]), 1)
        self.assertEqual(len(report["runtime_crashes"]), 1)
        self.assertEqual(report["compiler_crashes"][0]["test_id"], "c2")
        self.assertEqual(report["runtime_crashes"][0]["test_id"], "g1")

        iso = report["iso_compliance"]
        self.assertEqual(iso["ccc_totals"]["evaluated"], 3)
        self.assertEqual(iso["ccc_totals"]["passed"], 1)
        self.assertEqual(iso["ccc_totals"]["negative_passed"], 1)
        self.assertEqual(iso["ccc_totals"]["compiler_crashes"], 1)
        self.assertEqual(iso["ccc_totals"]["runtime_crashes"], 1)
        self.assertEqual(iso["ccc_totals"]["excluded_non_iso"], 1)
        self.assertEqual(iso["ccc_totals"]["excluded_by_reason"]["vendor_extension"], 1)
        self.assertEqual(iso["totals"]["evaluated"], 4)
        self.assertEqual(iso["totals"]["passed"], 2)
        md = rc.render_markdown(report)
        self.assertIn("Pure ISO/IEC 14882:2024 (C++23) Compliance Scorecard", md)
        self.assertIn("## Compiler ICEs", md)


class SyntheticSuiteIntegrationTests(unittest.TestCase):
    """End-to-end integration tests running tools/run_conformance.py against real ccc."""

    def _build_synthetic_cache(self, cache_dir: pathlib.Path) -> pathlib.Path:
        clang_basic = cache_dir / "llvm-project" / "clang" / "test" / "CXX" / "basic"
        clang_basic.mkdir(parents=True)
        (clang_basic / "ok.cpp").write_text(
            "// RUN: %clang_cc1 -std=c++23 -verify %s\n// expected-no-diagnostics\nint answer() { return 42; }\n",
            encoding="utf-8",
        )
        (clang_basic / "err.cpp").write_text(
            "// RUN: %clang_cc1 -std=c++23 -verify %s\nint bad() { return missing_sym; } // expected-error {{undeclared}}\n",
            encoding="utf-8",
        )
        (clang_basic / "cpp26.cpp").write_text(
            "// RUN: %clang_cc1 -std=c++26 -verify %s\nint future = 1;\n",
            encoding="utf-8",
        )
        (clang_basic / "split_ok.cpp").write_text(
            "// RUN: split-file %s %t\n"
            "// RUN: %clang_cc1 -std=c++23 -fsyntax-only -verify %t/tu.cpp\n"
            "// expected-no-diagnostics\n"
            "//--- defs.h\n"
            "inline int add_one(int v) { return v + 1; }\n"
            "//--- tu.cpp\n"
            "#include \"defs.h\"\n"
            "int call_it() { return add_one(41); }\n",
            encoding="utf-8",
        )

        gcc_cpp23 = cache_dir / "gcc" / "gcc" / "testsuite" / "g++.dg" / "cpp23"
        gcc_cpp23.mkdir(parents=True)
        (gcc_cpp23 / "run_ok.C").write_text(
            "// { dg-do run }\nint main() { return 0; }\n",
            encoding="utf-8",
        )
        bad_gap = gcc_cpp23 / "bad_gap.C"
        bad_gap.write_text(
            "// { dg-do compile }\nint x = missing_gcc_symbol;\n",
            encoding="utf-8",
        )

        libcxx_support = cache_dir / "llvm-project" / "libcxx" / "test" / "support"
        libcxx_support.mkdir(parents=True)
        (libcxx_support / "test_macros.h").write_text("#pragma once\n", encoding="utf-8")

        bit_dir = cache_dir / "llvm-project" / "libcxx" / "test" / "std" / "numerics" / "bit" / "bit.pow.two"
        bit_dir.mkdir(parents=True)
        (bit_dir / "bit_ceil.pass.cpp").write_text(
            "#include <bit>\nint main() { return std::has_single_bit(8u) ? 0 : 1; }\n",
            encoding="utf-8",
        )

        manifest = {
            "llvm": {"ref": "synthetic", "commit": "0000000"},
            "gcc": {"ref": "synthetic", "commit": "0000000"},
        }
        (cache_dir / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
        return clang_basic / "ok.cpp"

    def test_end_to_end_baseline_and_regression_check(self) -> None:
        self.assertTrue(CCC_BIN.exists(), f"Missing ccc binary at {CCC_BIN}")
        runner_script = TOOLS_DIR / "run_conformance.py"

        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = pathlib.Path(tmp)
            cache_dir = tmp_dir / "cache"
            ok_file = self._build_synthetic_cache(cache_dir)
            baseline_file = tmp_dir / "baseline.json"
            out_json = tmp_dir / "conformance.json"
            out_md = tmp_dir / "conformance_scorecard.md"
            out_failures = tmp_dir / "conformance_failures.json"

            cmd = [
                sys.executable,
                str(runner_script),
                "--ccc",
                str(CCC_BIN),
                "--cache-dir",
                str(cache_dir),
                "--stdlib-dir",
                str(ROOT_DIR / "stdlib"),
                "--suites",
                "all",
                "--gcc-subdirs",
                "cpp23",
                "--libcxx-mode",
                "both",
                "--baseline",
                str(baseline_file),
                "--update-baseline",
                "--out-json",
                str(out_json),
                "--out-md",
                str(out_md),
                "--out-failures",
                str(out_failures),
                "--jobs",
                "2",
            ]
            proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
            self.assertEqual(proc.returncode, 0, f"Runner failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}")

            self.assertTrue(baseline_file.exists())
            self.assertTrue(out_json.exists())
            self.assertTrue(out_md.exists())
            self.assertTrue(out_failures.exists())
            failures_data = json.loads(out_failures.read_text(encoding="utf-8"))
            self.assertIn("totals_by_category", failures_data)
            self.assertIn("by_suite", failures_data)
            self.assertIn("by_bucket", failures_data)

            baseline = json.loads(baseline_file.read_text(encoding="utf-8"))
            self.assertEqual(baseline["version"], 1)
            self.assertIn("clang-cxx::basic/ok.cpp", baseline["passing_tests"]["clang-cxx"])
            self.assertIn("clang-cxx::basic/split_ok.cpp", baseline["passing_tests"]["clang-cxx"])
            self.assertIn("clang-cxx::basic/err.cpp", baseline["passing_tests"]["clang-cxx"])
            self.assertIn("gcc-cpp23::cpp23/run_ok.C", baseline["passing_tests"]["gcc-cpp23"])
            self.assertNotIn("gcc-cpp23::cpp23/bad_gap.C", baseline["passing_tests"]["gcc-cpp23"])
            self.assertIn(
                "libcxx-stdlib[ccc]::numerics/bit/bit.pow.two/bit_ceil.pass.cpp",
                baseline["passing_tests"]["libcxx-stdlib[ccc]"],
            )
            self.assertIn(
                "libcxx-stdlib[host-header-audit]::numerics/bit/bit.pow.two/bit_ceil.pass.cpp",
                baseline["passing_tests"]["libcxx-stdlib[host-header-audit]"],
            )

            report = json.loads(out_json.read_text(encoding="utf-8"))
            for key in ("generated_utc", "ccc", "git_sha", "manifest", "totals", "suites"):
                self.assertIn(key, report)
            self.assertEqual(report["totals"]["crashes"], 0)
            self.assertEqual(report["totals"]["regressions"], 0)
            self.assertGreaterEqual(report["totals"]["skipped"], 1)
            self.assertGreaterEqual(report["totals"]["xfail"], 1)
            self.assertGreaterEqual(report["totals"]["passed"], 6)
            for field in (
                "positive_evaluated",
                "positive_passed",
                "positive_pass_pct",
                "negative_evaluated",
                "negative_passed",
                "negative_pass_pct",
                "by_kind",
            ):
                self.assertIn(field, report["totals"])
                self.assertIn(field, report["suites"]["clang-cxx"])
                self.assertIn(field, report["suites"]["clang-cxx"]["buckets"]["basic"])

            md_text = out_md.read_text(encoding="utf-8")
            self.assertIn("clang-cxx", md_text)
            self.assertIn("gcc-cpp23", md_text)
            self.assertIn("libcxx-stdlib", md_text)
            self.assertIn("Positive Pass", md_text)
            self.assertIn("Negative Pass", md_text)

            # Check regressions passes when unchanged
            check_cmd = [
                sys.executable,
                str(runner_script),
                "--ccc",
                str(CCC_BIN),
                "--cache-dir",
                str(cache_dir),
                "--stdlib-dir",
                str(ROOT_DIR / "stdlib"),
                "--suites",
                "all",
                "--gcc-subdirs",
                "cpp23",
                "--libcxx-mode",
                "both",
                "--baseline",
                str(baseline_file),
                "--check-regressions",
                "--out-json",
                str(out_json),
                "--out-md",
                str(out_md),
                "--out-failures",
                str(out_failures),
                "--jobs",
                "2",
            ]
            check_ok = subprocess.run(check_cmd, capture_output=True, text=True, check=False)
            self.assertEqual(check_ok.returncode, 0, f"Unexpected regression:\n{check_ok.stdout}\n{check_ok.stderr}")

            # Introduce regression into a baselined passing test
            ok_file.write_text("// expected-no-diagnostics\nint broken( { return ;\n", encoding="utf-8")
            check_fail = subprocess.run(check_cmd, capture_output=True, text=True, check=False)
            self.assertEqual(check_fail.returncode, 1, "Expected --check-regressions to exit 1 on regression")
            reg_report = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(reg_report["totals"]["regressions"], 1)


if __name__ == "__main__":
    if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
        CCC_BIN = pathlib.Path(sys.argv.pop(1)).resolve()
    unittest.main()
