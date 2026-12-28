"""Exercise Stage 5 native VictoriOS compiler plan and W^X ELF64 audit helpers."""

from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import verify_victorios_native_ccc as runner


def _make_fake_elf(
    e_type: int, phdrs: list[tuple[int, int, int, int, int]], pad_to: int = 0x2000
) -> bytes:
    """Build a minimal ELF64 header and PT_LOAD table for audit tests."""
    ident = b"\x7fELF\x02\x01\x01" + b"\x00" * 9
    ehdr = ident + struct.pack(
        "<HHIQQQIHHHHHH",
        e_type,
        62,
        1,
        0x4000C0,
        64,
        0,
        0,
        64,
        56,
        len(phdrs),
        0,
        0,
        0,
    )
    body = bytearray(ehdr)
    for p_flags, p_off, p_vaddr, p_filesz, p_memsz in phdrs:
        body.extend(struct.pack("<IIQQQQQQ", 1, p_flags, p_off, p_vaddr, p_vaddr, p_filesz, p_memsz, 0x1000))
    if len(body) < pad_to:
        body.extend(b"\x00" * (pad_to - len(body)))
    return bytes(body)


class NativeCccPlanTests(unittest.TestCase):
    """Validate source discovery, cross-compile flags, and W^X ELF64 auditing."""

    def test_discover_sources_and_flags(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src_a = root / "src" / "compiler" / "diag" / "A.cpp"
            rt = root / "runtime" / "cxxabi_runtime.cpp"
            src_a.parent.mkdir(parents=True)
            rt.parent.mkdir(parents=True)
            src_a.write_text("", encoding="utf-8")
            rt.write_text("", encoding="utf-8")
            sources = runner.discover_centurion_sources(root)
            self.assertEqual(sources, (src_a, rt))
            flags = runner.build_native_ccc_flags(root, root / "vos")
            self.assertIn("--mode=hosted", flags)
            self.assertIn("--target=x86_64-unknown-victorios", flags)
            self.assertIn("-mno-red-zone", flags)
            self.assertNotIn("-fno-exceptions", flags)
            self.assertNotIn("-fno-rtti", flags)

    def test_discover_sources_rejects_missing_runtime(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src_a = root / "src" / "compiler" / "diag" / "A.cpp"
            src_a.parent.mkdir(parents=True)
            src_a.write_text("", encoding="utf-8")
            with self.assertRaisesRegex(RuntimeError, "Missing runtime source"):
                runner.discover_centurion_sources(root)

    def test_audit_static_elf_wx_accepts_disjoint_and_bss_only(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            elf = Path(tmp) / "ok.elf"
            elf.write_bytes(_make_fake_elf(2, [(5, 0, 0x400000, 0x200, 0x200), (6, 0x1000, 0x401000, 0x20, 0x40)]))
            runner.audit_static_elf_wx(elf, 2)

            bss = Path(tmp) / "bss.elf"
            bss.write_bytes(
                _make_fake_elf(2, [(5, 0, 0x400000, 0x118, 0x118), (6, 0, 0x401000, 0, 4)], pad_to=0x118)
            )
            runner.audit_static_elf_wx(bss, 2)

    def test_audit_static_elf_wx_rejects_invalid_segments(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            rwx = Path(tmp) / "rwx.elf"
            rwx.write_bytes(_make_fake_elf(2, [(7, 0, 0x400000, 0x200, 0x200)]))
            with self.assertRaisesRegex(RuntimeError, "W\\^X violation"):
                runner.audit_static_elf_wx(rwx, 2)

            same_page = Path(tmp) / "same_page.elf"
            same_page.write_bytes(_make_fake_elf(2, [(5, 0, 0x400000, 0x148, 0x148), (6, 0x200, 0x400200, 0x20, 0x20)]))
            with self.assertRaisesRegex(RuntimeError, "Overlapping PT_LOAD virtual pages"):
                runner.audit_static_elf_wx(same_page, 2)

            oob_off = Path(tmp) / "oob.elf"
            oob_off.write_bytes(
                _make_fake_elf(2, [(5, 0, 0x400000, 0x118, 0x118), (6, 0x1000, 0x401000, 0, 4)], pad_to=0x118)
            )
            with self.assertRaisesRegex(RuntimeError, "exceeds file size"):
                runner.audit_static_elf_wx(oob_off, 2)

            bad_sz = Path(tmp) / "bad_sz.elf"
            bad_sz.write_bytes(_make_fake_elf(2, [(5, 0, 0x400000, 0x300, 0x200)]))
            with self.assertRaisesRegex(RuntimeError, "exceeds memsz"):
                runner.audit_static_elf_wx(bad_sz, 2)

            empty = Path(tmp) / "empty.elf"
            empty.write_bytes(_make_fake_elf(2, [], pad_to=0x100))
            with self.assertRaisesRegex(RuntimeError, "Invalid program header table"):
                runner.audit_static_elf_wx(empty, 2)


if __name__ == "__main__":
    unittest.main()
