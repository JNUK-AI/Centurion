#!/usr/bin/env python3
"""Freestanding kernel compilation, ELF/objdump audit, and QEMU boot tests."""

from __future__ import annotations

import pathlib
import re
import resource
import subprocess
import sys
import tempfile


def _disable_core_dumps() -> None:
    """Disable core dump generation so crashing smoke test children do not trigger crash handlers."""
    # Linux ignores zero for piped core handlers. One byte prevents handler dispatch.
    resource.setrlimit(resource.RLIMIT_CORE, (1, 1))


def run_cmd(cmd: list[str], timeout: int = 30) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        cmd,
        capture_output=True,
        text=True,
        check=False,
        timeout=timeout,
        preexec_fn=_disable_core_dumps,
    )


def verify_phase0_kernel_object(ccc: pathlib.Path, tmp_dir: pathlib.Path) -> int:
    src = tmp_dir / "kernel_smoke.cpp"
    src.write_text(
        "extern \"C\" long kernel_add_pages(long base, long count) {\n"
        "  if (count <= 0) { return base; }\n"
        "  return base + count * 4096;\n"
        "}\n"
        "extern \"C\" long kernel_entry(long pages) {\n"
        "  return kernel_add_pages(1048576, pages);\n"
        "}\n",
        encoding="utf-8",
    )

    obj = tmp_dir / "kernel_smoke.o"
    comp = run_cmd([str(ccc), "--mode=freestanding", "--emit-obj", str(src), "-o", str(obj)])
    if comp.returncode != 0:
        print(f"Freestanding compile failed: {comp.stderr}", file=sys.stderr)
        return 1

    syms = run_cmd(["readelf", "-h", "-s", "-r", str(obj)])
    if syms.returncode != 0:
        print(f"readelf failed: {syms.stderr}", file=sys.stderr)
        return 1
    for req in ("kernel_add_pages", "kernel_entry", "REL (Relocatable file)"):
        if req not in syms.stdout:
            print(f"Missing expected ELF content '{req}'", file=sys.stderr)
            return 1
    if "R_X86_64_32 " in syms.stdout:
        print("Forbidden unsigned R_X86_64_32 relocation in kernel code model", file=sys.stderr)
        return 1

    dis = run_cmd(["objdump", "-d", "-M", "intel", str(obj)])
    if dis.returncode != 0 or "(bad)" in dis.stdout:
        print(f"Invalid freestanding x86-64 encoding:\n{dis.stdout}", file=sys.stderr)
        return 1

    if re.search(r"\[rsp-0x", dis.stdout):
        print(f"Red-zone access detected in freestanding code:\n{dis.stdout}", file=sys.stderr)
        return 1

    print("[FREESTANDING PASS] Phase 0 kernel_add_pages + kernel_entry verified (-mno-red-zone -mcmodel=kernel)")
    return 0


def verify_phase1_qemu_boot(ccc: pathlib.Path, repo_root: pathlib.Path, tmp_dir: pathlib.Path) -> int:
    freestanding_dir = repo_root / "tests" / "freestanding"
    stdlib_dir = repo_root / "stdlib"
    kernel_src = freestanding_dir / "victorios_kernel.cpp"
    boot_src = freestanding_dir / "boot.S"
    linker_ld = freestanding_dir / "linker.ld"

    kernel_obj = tmp_dir / "victorios_kernel.o"
    comp = run_cmd(
        [
            str(ccc),
            "-ffreestanding",
            "-mno-red-zone",
            "-mcmodel=kernel",
            "-fno-exceptions",
            "-fno-rtti",
            "-std=c++23",
            "-I",
            str(stdlib_dir),
            "-c",
            str(kernel_src),
            "-o",
            str(kernel_obj),
        ]
    )
    if comp.returncode != 0:
        print(f"Phase 1 kernel compile failed:\n{comp.stderr}\n{comp.stdout}", file=sys.stderr)
        return 1

    # Audit sections, relocations, and symbols on compiler-emitted ELF64 object.
    elf_audit = run_cmd(["readelf", "-h", "-S", "-r", "-s", str(kernel_obj)])
    if elf_audit.returncode != 0:
        print(f"readelf failed on victorios_kernel.o: {elf_audit.stderr}", file=sys.stderr)
        return 1
    for req in (".text", ".rodata", ".data", ".bss", "R_X86_64_PC32", "kernel_main", "gBootStage", "gPageTags"):
        if req not in elf_audit.stdout:
            print(f"Phase 1 object missing '{req}':\n{elf_audit.stdout}", file=sys.stderr)
            return 1
    if "R_X86_64_32 " in elf_audit.stdout:
        print(f"Forbidden R_X86_64_32 relocation in kernel object:\n{elf_audit.stdout}", file=sys.stderr)
        return 1

    dis = run_cmd(["objdump", "-d", "-M", "intel", str(kernel_obj)])
    if dis.returncode != 0 or "(bad)" in dis.stdout:
        print(f"Phase 1 kernel disassembly contains invalid instructions:\n{dis.stdout}", file=sys.stderr)
        return 1
    if re.search(r"\[rsp-0x", dis.stdout):
        print(f"Red-zone access detected in Phase 1 kernel:\n{dis.stdout}", file=sys.stderr)
        return 1

    # Assemble 32-to-64 trampoline, link higher-half ELF64 kernel, and convert to ELF32 Multiboot image.
    boot_obj = tmp_dir / "boot.o"
    asm_res = run_cmd(["as", "--64", str(boot_src), "-o", str(boot_obj)])
    if asm_res.returncode != 0:
        print(f"boot.S assembly failed: {asm_res.stderr}", file=sys.stderr)
        return 1

    kernel_elf64 = tmp_dir / "victorios_kernel.elf64"
    link_res = run_cmd(
        [
            "ld",
            "-m",
            "elf_x86_64",
            "-nostdlib",
            "-z",
            "max-page-size=0x1000",
            "-T",
            str(linker_ld),
            str(boot_obj),
            str(kernel_obj),
            "-o",
            str(kernel_elf64),
        ]
    )
    if link_res.returncode != 0:
        print(f"Higher-half kernel link failed:\n{link_res.stderr}", file=sys.stderr)
        return 1

    kernel_elf32 = tmp_dir / "victorios_kernel.elf32"
    objcopy_res = run_cmd(["objcopy", "-O", "elf32-i386", str(kernel_elf64), str(kernel_elf32)])
    if objcopy_res.returncode != 0:
        print(f"objcopy to Multiboot elf32-i386 failed: {objcopy_res.stderr}", file=sys.stderr)
        return 1

    # Boot live higher-half kernel under QEMU x86-64 and capture serial output + isa-debug-exit status.
    try:
        qemu_res = run_cmd(
            [
                "qemu-system-x86_64",
                "-machine",
                "pc",
                "-m",
                "64M",
                "-display",
                "none",
                "-monitor",
                "none",
                "-no-reboot",
                "-serial",
                "stdio",
                "-device",
                "isa-debug-exit,iobase=0xf4,iosize=0x04",
                "-kernel",
                str(kernel_elf32),
            ],
            timeout=15,
        )
    except subprocess.TimeoutExpired:
        print("QEMU higher-half kernel boot timed out after 15s", file=sys.stderr)
        return 1

    # isa-debug-exit exits with (written_val << 1) | 1 -> 0x10 produces 33.
    if qemu_res.returncode != 33:
        print(
            f"QEMU exited with code {qemu_res.returncode} (expected 33).\n"
            f"stdout:\n{qemu_res.stdout}\nstderr:\n{qemu_res.stderr}",
            file=sys.stderr,
        )
        return 1
    if "VICTORIOS PHASE1 KERNEL BOOT OK" not in qemu_res.stdout:
        print(f"Missing expected serial boot banner.\nstdout:\n{qemu_res.stdout}", file=sys.stderr)
        return 1

    print("[QEMU BOOT PASS] Higher-half x86-64 Victorios kernel booted cleanly (exit=33, COM1 verified)")
    return 0


def main() -> int:
    _disable_core_dumps()
    if len(sys.argv) < 2:
        print("Usage: test_freestanding_smoke.py <ccc_path>", file=sys.stderr)
        return 2

    ccc = pathlib.Path(sys.argv[1])
    if not ccc.exists():
        print(f"ccc not found: {ccc}", file=sys.stderr)
        return 2

    repo_root = pathlib.Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = pathlib.Path(tmp)
        if verify_phase0_kernel_object(ccc, tmp_dir) != 0:
            return 1
        if verify_phase1_qemu_boot(ccc, repo_root, tmp_dir) != 0:
            return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
