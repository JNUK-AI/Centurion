"""Check the gate schedule in an isolated checkout with recording tools."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]


class BootstrapCacheTests(unittest.TestCase):
    def test_verified_ast_cache_settings(self):
        config = tomllib.loads((ROOT / "vanguard.toml").read_text())
        for gate in ("code_standards", "doxygen"):
            self.assertTrue(config[gate].get("cache"))
        self.assertEqual(config["format"].get("workers"), 4)
        self.assertEqual(config["proofs"]["workers"], 2)

    def test_coverage_always_executes_instrumented_compiler(self):
        sys.path.insert(0, str(ROOT / "tests/selfhost"))
        import test_three_stage_bootstrap as bootstrap
        with patch.dict(os.environ, CENTURION_BOOTSTRAP_CACHE="/tmp/example"):
            self.assertFalse(bootstrap.cache_enabled("stage2", True))
            self.assertTrue(bootstrap.cache_enabled("stage3", True))
            self.assertTrue(bootstrap.cache_enabled("stage2", False))
        with patch.dict(os.environ, CENTURION_BOOTSTRAP_CACHE=""):
            self.assertFalse(bootstrap.cache_enabled("stage3", False))


class GateSchedule(unittest.TestCase):
    def run_gates(self, profile="debian", jobs=None, fail="", args=(), parallel=False):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "tools").mkdir()
            shutil.copy(ROOT / "tools/check_gates.sh", root / "tools")
            shutil.copy(ROOT / "vanguard.toml", root)
            for name in ("cmake", "ctest", "python3"):
                tool = root / name
                tool.write_text(
                    '#!/bin/sh\n'
                    'echo "${CTEST_PARALLEL_LEVEL:-unset} ${0##*/} $*" >> calls\n'
                    'if [ "$(wc -l < calls)" = "$FAIL" ]; then exit 17; fi\n'
                    'if [ "$2" = "record-ctest" ]; then echo unique-receipt; fi\n'
                    'if [ -n "$FAIL" ] && [ "$2" = "$FAIL" ]; then exit 17; fi\n'
                )
                tool.chmod(0o755)
            (root / "build-cov").mkdir()
            env = dict(os.environ, PATH=f"{root}:{os.environ['PATH']}",
                       CENTURION_TOOLCHAIN=profile, FAIL=fail,
                       CENTURION_PARALLEL_GATES="1" if parallel else "0")
            env.pop("CTEST_PARALLEL_LEVEL", None)
            if jobs is not None:
                env["CTEST_PARALLEL_LEVEL"] = jobs
            result = subprocess.run(["bash", "tools/check_gates.sh", *args], cwd=root,
                                    env=env, capture_output=True, text=True)
            self.output = result.stdout
            calls = root / "calls"
            return result.returncode, calls.read_text().replace(str(root), "ROOT").splitlines() if calls.exists() else []

    def test_profiles(self):
        for profile, jobs in (("debian", None), ("fedora", "2")):
            with self.subTest(profile=profile):
                status, calls = self.run_gates(profile, jobs)
                self.assertEqual(status, 0)
                self.assertEqual(sum(" ctest " in c for c in calls), 1)
                self.assertEqual(sum(" record-ctest " in c for c in calls), 1)
                self.assertTrue(all(c.startswith((jobs or "4") + " ") for c in calls))
                matrix, = [c for c in calls if " test-matrix " in c]
                sysml, = [c for c in calls if " sysml-verify " in c]
                dashboard, = [c for c in calls if "generate_dashboard.py" in c]
                self.assertIn("--ctest-receipt unique-receipt", matrix)
                self.assertLess(calls.index(dashboard), calls.index(matrix))
                self.assertLess(calls.index(matrix), calls.index(sysml))
                self.assertIn("--reuse-verified-matrix", sysml)
                self.assertEqual(matrix.split("--config ")[1].split()[0],
                                 sysml.split("--config ")[1].split()[0])

    def test_invalid_limits_stop_before_build(self):
        for jobs in ("0", "9", "unlimited"):
            self.assertEqual(self.run_gates(jobs=jobs), (2, []))

    def test_failed_matrix_stops_verification(self):
        status, calls = self.run_gates(fail="test-matrix")
        self.assertEqual(status, 17)
        self.assertIn(" test-matrix ", calls[-1])

    def test_merge_schedule(self):
        expected = [" format ", " dag ", "clang++", "--build build", "g++",
                    "--build build-gcc", " record-ctest ", " doxygen ", " ste100 ",
                    " code-standards ", "ENABLE_COVERAGE=ON", "--build build-cov",
                    "ctest --test-dir build-cov ", "generate_dashboard.py", " test-matrix ",
                    " sysml-verify ", " sanitisers ", " commit-report "]
        for args in ((), ("full",), ("merge",)):
            status, calls = self.run_gates(args=args)
            self.assertEqual(status, 0)
            self.assertIn("ALL ENGINEERING GATES PASSED", self.output)
            for token, call in zip(expected, calls, strict=True):
                self.assertIn(token, call)
            self.assertFalse(any(" -L " in line or " -R " in line for line in calls))
        for index in range(1, len(expected) + 1):
            status, calls = self.run_gates(args=("merge",), fail=str(index))
            self.assertEqual((status, len(calls)), (17, index))
            self.assertNotIn("ALL ENGINEERING GATES PASSED", self.output)

    def test_parallel_branches(self):
        status, serial = self.run_gates()
        self.assertEqual(status, 0)
        status, concurrent = self.run_gates(parallel=True)
        self.assertEqual(status, 0)
        self.assertIn("gate-4-5", self.output)
        self.assertIn("gate-7-9", self.output)
        self.assertCountEqual(serial, concurrent)
        for fail in ("doxygen", "ste100", "code-standards"):
            status, calls = self.run_gates(fail=fail, parallel=True)
            self.assertEqual(status, 17)
            self.assertFalse(any(" test-matrix " in line for line in calls))
            self.assertNotIn("ALL ENGINEERING GATES PASSED", self.output)

    def test_tiers(self):
        for tier in ("quick", "dev", "integration"):
            status, calls = self.run_gates(args=(tier,))
            self.assertEqual(status, 0)
            ctest, = [c for c in calls if " ctest " in c]
            self.assertIn("--no-tests=error", ctest)
            self.assertFalse(any("record-ctest" in c or "--ctest-receipt" in c for c in calls))
            self.assertEqual("victorios_live_" in ctest, tier == "dev")
            self.assertEqual(any(" code-standards " in c for c in calls), tier == "integration")
            self.assertNotIn("ALL ENGINEERING GATES PASSED", self.output)
            self.assertIn("elapsed", self.output)
        status, calls = self.run_gates(args=("integration", "--header", "random"))
        self.assertEqual(status, 0)
        self.assertIn("--bucket random", calls[-1])
        self.assertIn("--out-json build/", calls[-1])

    def test_reject_filters(self):
        for args in (("full", "--changed"), ("merge", "dev"), ("unknown",),
                     ("dev", "--module"), ("quick", "--module", "../.."),
                     ("dev", "--changed", "--module", "lex"), ("integration", "--changed")):
            self.assertEqual(self.run_gates(args=args), (2, []))

    def test_bounded_workers(self):
        config = tomllib.loads((ROOT / "vanguard.toml").read_text())
        for section in ("coverage", "proofs", "sanitisers", "doxygen"):
            self.assertIn(config[section].get("workers"), range(2, 5))


class DependencySelection(unittest.TestCase):
    def setUp(self):
        sys.path.insert(0, str(ROOT / "tools"))
        self.addCleanup(sys.path.pop, 0)
        import select_gate_tests
        self.selector = select_gate_tests

    def test_transitive_and_shared_dependencies(self):
        graph = {"unit.parse": {"libcompiler_lex.a", "libcompiler_parse.a"},
                 "unit.lex": {"libcompiler_lex.a"}, "unit.ssa": {"libcompiler_ssa.a"}}
        self.assertEqual(self.selector.affected(graph, {"libcompiler_lex.a"}),
                         {"unit.parse", "unit.lex"})
        self.assertEqual(self.selector.affected(graph, {"libcompiler_parse.a", "libcompiler_ssa.a"}),
                         {"unit.parse", "unit.ssa"})
        for inputs in (set(), {"missing"}, {"libcompiler_parse.a", "missing"}):
            self.assertEqual(self.selector.affected(graph, inputs), set(graph))

    def test_header_consumers_and_stale_records(self):
        records = ("a.o: #deps 1, deps mtime 1 (VALID)\n    /src/a.hpp\n"
                   "b.o: #deps 1, deps mtime 2 (VALID)\n    /src/a.hpp\n")
        with patch.object(subprocess, "check_output", return_value=records):
            self.assertEqual(self.selector.header_objects(ROOT, {"/src/a.hpp"}), {"a.o", "b.o"})
        with patch.object(subprocess, "check_output", return_value=records.replace("VALID", "STALE")):
            self.assertEqual(self.selector.header_objects(ROOT, {"/src/a.hpp"}), {"/src/a.hpp"})

    def test_real_ctest_and_ninja_graph(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            build = root / "build"
            build.mkdir()
            (build / "build.ninja").write_text(
                "rule link\n  command = touch $out\n"
                f"build libcompiler_lex.a: link {root}/lex.cpp\n"
                "build parser: link libcompiler_lex.a\n"
                f"build other: link {root}/other.cpp\n")
            for name in ("parser", "other"):
                (build / name).touch(mode=0o755)
            (build / "CTestTestfile.cmake").write_text("".join(
                f'add_test(unit.{name} "{build}/{name}")\n'
                f'set_tests_properties(unit.{name} PROPERTIES LABELS "unit")\n'
                for name in ("parser", "other")))
            self.assertEqual(self.selector.exclusions(root, "lex"), r"^unit\.other$")
            with patch.object(self.selector, "changed_files", return_value={"other.cpp"}):
                self.assertEqual(self.selector.exclusions(root, ""), r"^unit\.parser$")

    @patch.dict(os.environ, {"PATH": os.environ["PATH"], "GIT_CONFIG_NOSYSTEM": "1",
                             "GIT_CONFIG_GLOBAL": os.devnull}, clear=True)
    def test_changed_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            def git(*args):
                subprocess.run(["git", *args], cwd=root, check=True, capture_output=True)
            git("init")
            for name in ("a", "b", "c"):
                (root / name).write_text("0")
            git("add", ".")
            git("-c", "user.name=test", "-c", "user.email=test@example.org",
                "commit", "--no-gpg-sign", "-m", "base")
            (root / "a").write_text("1")
            git("add", "a")
            (root / "b").unlink()
            (root / "c").write_text("2")
            (root / "new file").touch()
            self.assertEqual(self.selector.changed_files(root), {"a", "b", "c", "new file"})


if __name__ == "__main__":
    unittest.main()
