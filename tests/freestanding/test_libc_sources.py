"""Exercise Stage 3 libc source and link discovery with a small CMake fixture."""

from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import verify_victorios_libc as runner

PROJECT = """
cmake_minimum_required(VERSION 3.25)
project(libc_smoke NONE)
set(b "${CMAKE_BINARY_DIR}/libc")
set(r "${CMAKE_SOURCE_DIR}")

function(mk_obj out src)
    add_custom_command(OUTPUT "${b}/${out}"
        COMMAND clang++ ${ARGN} -c "${r}/${src}" -o "${b}/${out}"
        DEPENDS "${r}/${src}")
endfunction()

mk_obj(crt0.o libc/arch/x86_64/crt0.S)
mk_obj(string.o libc/src/string/String.cpp -fno-builtin)
mk_obj(math.o libc/src/math/Math.cpp)
mk_obj(pic_String.o libc/src/string/String.cpp -fPIC -fno-builtin)
mk_obj(pic_Math.o libc/src/math/Math.cpp -fPIC)
mk_obj(pic_LoaderCore.o libc/src/loader/LoaderCore.cpp -fPIC)
mk_obj(smoke.o tests/userland/smoke.c -fPIE)
mk_obj(xcu_main.o ports/xcu/xcu_main.c -fPIE -Wno-unused-function -I "${r}/ports/xcu")

add_custom_command(OUTPUT "${b}/libc.a"
    COMMAND cmake -E remove -f "${b}/libc.a"
    COMMAND ar rcs "${b}/libc.a" "${b}/string.o")
add_custom_command(OUTPUT "${b}/libm.a"
    COMMAND cmake -E remove -f "${b}/libm.a"
    COMMAND ar rcs "${b}/libm.a" "${b}/math.o")
add_custom_command(OUTPUT "${b}/libc_pic.a"
    COMMAND cmake -E remove -f "${b}/libc_pic.a"
    COMMAND ar rcs "${b}/libc_pic.a" "${b}/pic_String.o" "${b}/pic_Math.o" "${b}/pic_LoaderCore.o")

add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/libc.so"
    COMMAND ld.lld -shared -o "${CMAKE_BINARY_DIR}/libc.so" "${b}/pic_String.o" "${b}/pic_Math.o")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/ld-victorios.so"
    COMMAND ld.lld -pie -o "${CMAKE_BINARY_DIR}/ld-victorios.so" "${b}/pic_LoaderCore.o" "${b}/libc_pic.a")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/native_libc_smoke.elf"
    COMMAND ld.lld -pie -o "${CMAKE_BINARY_DIR}/native_libc_smoke.elf" "${b}/crt0.o" "${b}/smoke.o" "${b}/libc_pic.a")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/hello_libc.elf"
    COMMAND ld.lld -pie -o "${CMAKE_BINARY_DIR}/hello_libc.elf" "${b}/crt0.o" "${b}/smoke.o" "${b}/libc_pic.a")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/xcu.elf"
    COMMAND ld.lld -pie -o "${CMAKE_BINARY_DIR}/xcu.elf" "${b}/crt0.o" "${b}/xcu_main.o" "${b}/libc_pic.a")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/hello_dynamic.elf"
    COMMAND ld.lld -pie -o "${CMAKE_BINARY_DIR}/hello_dynamic.elf" "${b}/smoke.o" "${b}/libc_pic.a" "${b}/libm.a")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/hello_shared.elf"
    COMMAND ld.lld -pie -o "${CMAKE_BINARY_DIR}/hello_shared.elf" "${b}/smoke.o" "${CMAKE_BINARY_DIR}/libc.so")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/libhello.so"
    COMMAND ld.lld -shared -o "${CMAKE_BINARY_DIR}/libhello.so" "${b}/smoke.o")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/hello_dlfcn.elf"
    COMMAND ld.lld -pie -o "${CMAKE_BINARY_DIR}/hello_dlfcn.elf" "${b}/smoke.o" "${CMAKE_BINARY_DIR}/libc.so")
"""


class LibcSources(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "vos"
        for rel in (
            "libc/arch/x86_64/crt0.S",
            "libc/src/string/String.cpp",
            "libc/src/math/Math.cpp",
            "libc/src/loader/LoaderCore.cpp",
            "tests/userland/smoke.c",
            "ports/xcu/xcu_main.c",
        ):
            target = self.root / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.touch()

    def discover(self, project: str):
        (self.root / "CMakeLists.txt").write_text(project, encoding="utf-8")
        return runner.libc_plan(self.root)

    def test_extracts_units_archives_and_flags(self):
        plan = self.discover(PROJECT)
        self.assertEqual([u.obj_name for u in plan.asm_units], ["crt0.o"])
        self.assertEqual([u.obj_name for u in plan.static_units], ["string.o", "math.o"])
        self.assertEqual(plan.static_units[0].extra_flags, ("-fno-builtin",))
        self.assertEqual([u.obj_name for u in plan.pic_units], ["pic_String.o", "pic_Math.o", "pic_LoaderCore.o"])
        self.assertEqual(plan.pic_units[0].extra_flags, ("-fno-builtin",))
        xcu = [u for u in plan.c_units if u.obj_name == "xcu_main.o"][0]
        self.assertEqual(xcu.extra_flags, ("-fPIE", "-Wno-unused-function", "-I", "ports/xcu"))
        self.assertEqual(plan.archives["libm.a"], ("math.o",))

    def test_rejects_invalid_or_missing_sources(self):
        cases = (
            ("mk_obj(math.o libc/src/math/Math.cpp)", "", "Missing or ambiguous CMake command"),
            ("libc/src/math/Math.cpp", "libc/src/math/Missing.cpp", "Invalid cxx source"),
            ('"${b}/math.o"', '"${b}/math.o" "${b}/math.o"', "Duplicate inputs found"),
            ("COMMAND ar rcs", "COMMAND ar cr", "Missing ar rcs command"),
        )
        for old, new, msg in cases:
            with self.subTest(new=new), self.assertRaisesRegex(RuntimeError, msg):
                self.discover(PROJECT.replace(old, new, 1))


if __name__ == "__main__":
    unittest.main()
