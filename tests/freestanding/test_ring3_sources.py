"""Exercise the Ring-3 source and link graph with a small CMake project."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import verify_victorios_ring3 as runner


PROJECT = """
cmake_minimum_required(VERSION 3.25)
project(smoke NONE)
set(b "${CMAKE_BINARY_DIR}")
set(u "${CMAKE_SOURCE_DIR}/userspace")
function(unit obj src)
    add_custom_command(OUTPUT "${b}/${obj}.o"
        COMMAND clang++ ${ARGN} -c "${u}/${src}.cpp" -o "${b}/${obj}.o"
        DEPENDS "${u}/ignored.hpp")
endfunction()
unit(user_init InitMain)
unit(user_memops MemoryOps -fno-builtin)
unit(user_p Main)
unit(user_extra Added)
unit(unused Other)
add_custom_command(OUTPUT "${b}/init.elf"
    COMMAND ld.lld -pie -e startInit -o "${b}/init.elf" "${b}/user_init.o" DEPENDS "${b}/user_init.o")
set(parts "${b}/user_p.o" "${b}/user_extra.o")
add_custom_command(OUTPUT "${b}/posix.elf"
    COMMAND ld.lld -pie -e startPosix -o "${b}/posix.elf" ${parts} "${b}/user_memops.o"
    DEPENDS ${parts} "${b}/user_memops.o")
add_custom_command(OUTPUT "${b}/victorios-esp.img"
    COMMAND mcopy -i disk "${b}/kernel.elf" ::/EFI/VICTORIOS/kernel.elf
    COMMAND mcopy -i disk "${b}/init.elf" ::/EFI/VICTORIOS/init.elf
    COMMAND mcopy -i disk "${b}/posix.elf" ::/EFI/VICTORIOS/posix.elf
    DEPENDS "${b}/init.elf" "${b}/posix.elf")
"""


class Ring3Sources(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "source tree"
        (self.root / "userspace").mkdir(parents=True)
        for name in ("InitMain", "MemoryOps", "Main", "Added"):
            (self.root / "userspace" / f"{name}.cpp").touch()

    def discover(self, project):
        (self.root / "CMakeLists.txt").write_text(project)
        return runner.ring3_plan(self.root)

    def test_expanded_order_and_membership(self):
        units, links = self.discover(PROJECT)
        self.assertEqual([row[0] for row in units], ["user_init.o", "user_p.o", "user_extra.o", "user_memops.o"])
        self.assertEqual(units[-1], ("user_memops.o", "userspace/MemoryOps.cpp", ("-fno-builtin",)))
        self.assertEqual(links[0], ("init.elf", "startInit", ("user_init.o",)))
        self.assertEqual(links[1], ("posix.elf", "startPosix", ("user_p.o", "user_extra.o", "user_memops.o")))
        units, _ = self.discover(PROJECT.replace(' "${b}/user_extra.o"', ''))
        self.assertNotIn("user_extra.o", [row[0] for row in units])

    def test_extra_server_reuses_shared_object(self):
        project = PROJECT.replace("    DEPENDS \"${b}/init.elf\" \"${b}/posix.elf\"", """
    COMMAND mcopy -i disk "${b}/extra.elf" ::/EFI/VICTORIOS/extra.elf
    DEPENDS "${b}/init.elf" "${b}/posix.elf" "${b}/extra.elf" """)
        project += """
add_custom_command(OUTPUT "${b}/extra.elf"
    COMMAND ld.lld -pie -e extraEntry -o "${b}/extra.elf" "${b}/user_extra.o" "${b}/user_memops.o"
    DEPENDS "${b}/user_extra.o" "${b}/user_memops.o")
"""
        units, links = self.discover(project)
        self.assertEqual(len(units), 4)
        self.assertEqual(links[-1], ("extra.elf", "extraEntry", ("user_extra.o", "user_memops.o")))

    def test_pending_edit_fingerprint(self):
        def git(*args):
            subprocess.run(["git", "-C", self.root, *args], check=True, capture_output=True)
        git("init", "-q")
        git("add", "userspace")
        git("-c", "user.name=Fixture", "-c", "user.email=test@example.invalid", "commit", "-qm", "fixture")
        source = self.root / "userspace/Main.cpp"
        source.write_text("pending")
        before = runner.sibling_state(self.root)
        self.assertEqual(runner.sibling_state(self.root), before)
        source.write_text("changed")
        self.assertNotEqual(runner.sibling_state(self.root), before)

    def test_reject_incomplete_graph(self):
        cases = [
            ("unit(user_extra Added)", "", "Missing or ambiguous CMake command"),
            ("user_extra Added", "user_extra Missing", "Invalid Ring-3 source"),
            ("startPosix", "bad-entry", "Invalid entry or duplicate objects"),
            ("user_extra.o", "user_p.o", "Invalid entry or duplicate objects"),
            ("::/EFI/VICTORIOS/posix.elf", "::/EFI/VICTORIOS/wrong.elf", "Invalid boot executable mapping"),
        ]
        for old, new, diagnostic in cases:
            with self.subTest(new=new), self.assertRaisesRegex(RuntimeError, diagnostic):
                self.discover(PROJECT.replace(old, new))


if __name__ == "__main__":
    unittest.main()
