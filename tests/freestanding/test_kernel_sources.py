"""Exercise VictoriOS kernel discovery without a sibling project or a compiler."""

import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import verify_victorios_kernel as runner


class KernelSources(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "victorios"
        kernel = self.root / "kernel"
        kernel.mkdir(parents=True)
        for unit in ("MemoryOps", "KernelMain", "NewUnit", "Unlisted"):
            (kernel / f"{unit}.cpp").touch()
        self.manifest = self.root / "CMakeLists.txt"

    def test_compile_order_and_refresh(self):
        self.manifest.write_text(
            "# set(KERNEL_CPP_UNITS Unlisted)\n"
            'SET (KERNEL_CPP_UNITS\n  "NewUnit" # )\n  KernelMain\n)\n'
        )
        with patch.object(runner, "compile_one_kernel_unit", return_value=("obj", True, True)) as compile_one:
            runner.compile_all_kernel_units(Path("ccc"), self.root, self.root)
            self.assertEqual([c.args[-1] for c in compile_one.call_args_list], ["MemoryOps", "NewUnit", "KernelMain"])
        self.manifest.write_text('set(KERNEL_CPP_UNITS "KernelMain;NewUnit")')
        self.assertEqual(runner.kernel_units(self.root), ["MemoryOps", "KernelMain", "NewUnit"])
        self.manifest.write_text("#[=[\nset(KERNEL_CPP_UNITS Unlisted)\n]=]\nset(KERNEL_CPP_UNITS KernelMain)")
        self.assertEqual(runner.kernel_units(self.root), ["MemoryOps", "KernelMain"])

    def test_absent_manifest_and_special_unit(self):
        with self.assertRaisesRegex(RuntimeError, "KERNEL_CPP_UNITS"):
            runner.kernel_units(self.root)
        self.manifest.write_text("set(KERNEL_CPP_UNITS KernelMain)")
        (self.root / "kernel" / "MemoryOps.cpp").unlink()
        with self.assertRaisesRegex(RuntimeError, "MemoryOps"):
            runner.kernel_units(self.root)

    def test_bad_manifest_stops_before_compilation(self):
        for text in ("", "set(KERNEL_CPP_UNITS)", "set(KERNEL_CPP_UNITS KernelMain",
                     "set(KERNEL_CPP_UNITS KernelMain MemoryOps)", "set(KERNEL_CPP_UNITS KernelMain KernelMain)",
                     "set(KERNEL_CPP_UNITS KernelMain ../escape)", "set(KERNEL_CPP_UNITS KernelMain ${extra})",
                     "set(KERNEL_CPP_UNITS KernelMain Missing)", "set(KERNEL_CPP_UNITS NewUnit)",
                     "set(KERNEL_CPP_UNITS KernelMain)\nset(KERNEL_CPP_UNITS NewUnit)",
                     "set(KERNEL_CPP_UNITS KernelMain)\nlist(APPEND KERNEL_CPP_UNITS NewUnit)"):
            self.manifest.write_text(text)
            with self.subTest(text=text), patch.object(runner, "compile_one_kernel_unit") as compile_one:
                with self.assertRaisesRegex(RuntimeError, "KERNEL_CPP_UNITS"):
                    runner.compile_all_kernel_units(Path("ccc"), self.root, self.root)
                compile_one.assert_not_called()

    def test_root_selection(self):
        parent = self.root.parent
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(runner.default_vroot(parent), self.root)
            (parent / "VictoriOS").mkdir()
            self.assertEqual(runner.default_vroot(parent), parent / "VictoriOS")
            os.environ["CCC_VICTORIOS_ROOT"] = "/explicit"
            self.assertEqual(runner.default_vroot(parent), Path("/explicit"))
            with patch.object(sys, "argv", ["runner", "--victorios", "/manual"]):
                self.assertEqual(runner.parse_args().victorios, Path("/manual"))


if __name__ == "__main__":
    unittest.main()
