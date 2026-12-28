#!/usr/bin/env python3
"""Verify unmodified VictoriOS microkernel compilation, machine-code budgets, and QEMU boot."""

from __future__ import annotations

import argparse
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time

MAX_WALL_S = 15.0
MAX_RSS_KB = 524288

KERNEL_ASM_UNITS = (
    ("start", "Start.S"),
    ("interrupts", "Interrupts.S"),
    ("context", "ContextSwitch.S"),
    ("userentry", "UserEntry.S"),
    ("syscall", "Syscall.S"),
    ("usersmoke", "UserSmokeTest.S"),
    ("ap_tramp", "ApTrampoline.S"),
)

XMM_RE = re.compile(
    r"\b(?:xmm\d+|ymm\d+|zmm\d+|movaps|movups|movdqa|movdqu|pxor|xorps|xorpd|movsd|movss)\b"
)


def default_vroot(parent: pathlib.Path) -> pathlib.Path:
    """Prefer the configured checkout and retain the original sibling spelling."""
    if "CCC_VICTORIOS_ROOT" in os.environ:
        return pathlib.Path(os.environ["CCC_VICTORIOS_ROOT"])
    original = parent / "VictoriOS"
    lower = parent / "victorios"
    return lower if not original.exists() and lower.exists() else original


def kernel_declaration(manifest: pathlib.Path) -> str:
    """Read a single literal KERNEL_CPP_UNITS declaration without executing sibling build code."""
    try:
        text = manifest.read_text(encoding="utf-8")
    except OSError as exc:
        raise RuntimeError(f"Cannot read KERNEL_CPP_UNITS from {manifest}: {exc}") from exc
    # Reject multiple assignments and list edits before compiling any source.
    text = re.sub(r"#\[(=*)\[.*?\]\1\]", "", text, flags=re.DOTALL)
    text = re.sub(r"#[^\n]*", "", text)
    declarations = re.findall(r"(?m)^\s*(?i:set)\s*\(\s*KERNEL_CPP_UNITS\b([^()]*)\)", text)
    writes = re.findall(r"(?m)^\s*(?i:set|unset|list)\s*\(\s*(?:\w+\s+)?KERNEL_CPP_UNITS\b", text)
    if len(declarations) != 1 or len(writes) != 1:
        raise RuntimeError(f"Expected one literal set(KERNEL_CPP_UNITS ...) in {manifest}")
    return declarations[0]


def kernel_units(vroot: pathlib.Path) -> list[str]:
    """Validate the ordered kernel sources before the first compiler invocation."""
    manifest = vroot / "CMakeLists.txt"
    declaration = kernel_declaration(manifest)
    units = ["MemoryOps"]  # VictoriOS builds this separately with -fno-builtin.
    for token in declaration.split():
        if token.startswith('"') and token.endswith('"'):
            token = token[1:-1]
        for unit in token.split(";"):
            if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", unit) or unit in units:
                raise RuntimeError(f"Invalid or duplicate KERNEL_CPP_UNITS entry {unit!r} in {manifest}")
            units.append(unit)
    if "KernelMain" not in units:
        raise RuntimeError(f"KERNEL_CPP_UNITS lacks KernelMain in {manifest}")
    for unit in units:
        source = vroot / "kernel" / f"{unit}.cpp"
        if not source.is_file():
            raise RuntimeError(f"Missing source for KERNEL_CPP_UNITS: {source}")
    return units


def parse_args() -> argparse.Namespace:
    """Parse command-line options for the cross-repository kernel verification runner."""
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description="Verify VictoriOS kernel compilation and QEMU boot.")
    parser.add_argument("--ccc", type=pathlib.Path, default=repo_root / "build" / "ccc")
    parser.add_argument("--victorios", type=pathlib.Path, default=default_vroot(repo_root.parent))
    parser.add_argument("--mode", choices=("all", "compile", "boot", "smp4"), default="all")
    parser.add_argument("--require-victorios", action="store_true")
    return parser.parse_args()


def run_measured(cmd: list[str], timeout_s: float) -> tuple[int, float, int, str]:
    """Run a child process and measure wall time in s and peak RSS in kB."""
    start_t = time.monotonic()
    with tempfile.TemporaryFile(mode="w+b") as err_file:
        proc = subprocess.Popen(
            cmd,
            stdout=subprocess.DEVNULL,
            stderr=err_file,
        )
        deadline = start_t + timeout_s
        pid_done = 0
        status = 0
        rusage = None
        while pid_done == 0:
            pid_done, status, rusage = os.wait4(proc.pid, os.WNOHANG)
            if pid_done != 0:
                break
            if time.monotonic() >= deadline:
                proc.kill()
                _, status, rusage = os.wait4(proc.pid, 0)
                return -9, time.monotonic() - start_t, 0, "Process exceeded wall-time budget."
            time.sleep(0.01)
        elapsed_s = time.monotonic() - start_t
        err_file.seek(0)
        stderr_txt = err_file.read().decode("utf-8", errors="replace")
    rc = os.waitstatus_to_exitcode(status)
    rss_kb = int(rusage.ru_maxrss) if rusage is not None else 0
    return rc, elapsed_s, rss_kb, stderr_txt


def run_checked(cmd: list[str], label: str, timeout_s: float = 90.0) -> str:
    """Execute a tool command without a shell and return stdout on zero exit."""
    env = dict(os.environ)
    env["PATH"] = "/usr/sbin:/sbin:" + env.get("PATH", "")
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout_s, check=False, env=env)
    if proc.returncode != 0:
        raise RuntimeError(f"{label} failed (rc={proc.returncode}):\n{proc.stdout}\n{proc.stderr}")
    return proc.stdout


def build_kernel_flags(vroot: pathlib.Path, unit: str, dep_file: pathlib.Path) -> list[str]:
    """Return Ring-0 compiler flags for one VictoriOS microkernel translation unit."""
    flags = [
        "--target=x86_64-unknown-victorios",
        "-std=c++23",
        "-O2",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-fno-threadsafe-statics",
        "-fstack-protector-strong",
        "-mstack-protector-guard=global",
        "-mno-red-zone",
        "-mno-mmx",
        "-mno-sse",
        "-mno-sse2",
        "-mcmodel=kernel",
        "-MMD",
        "-MF",
        str(dep_file),
        "-I",
        str(vroot / "include"),
    ]
    if unit == "MemoryOps":
        flags.append("-fno-builtin")
    return flags


def audit_object_file(obj_path: pathlib.Path, unit: str) -> tuple[bool, bool]:
    """Audit disassembly and relocations of one compiled kernel ELF64 object."""
    disasm = run_checked(["/usr/bin/objdump", "-d", "-M", "intel", str(obj_path)], f"objdump {unit}")
    relocs = run_checked(["/usr/bin/readelf", "-r", "-s", "-W", str(obj_path)], f"readelf {unit}")
    xmm_hits = [ln.strip() for ln in disasm.splitlines() if XMM_RE.search(ln)]
    if xmm_hits:
        raise RuntimeError(f"{unit} emitted forbidden SSE instructions: {xmm_hits[:3]}")
    if re.search(r"\bR_X86_64_32\b", relocs):
        raise RuntimeError(f"{unit} emitted unsigned R_X86_64_32 relocation under -mcmodel=kernel.")
    if "__cxa_guard_acquire" in relocs or "__cxa_guard_release" in relocs:
        raise RuntimeError(f"{unit} referenced __cxa_guard runtime under -fno-threadsafe-statics.")
    return ("__stack_chk_guard" in relocs), ("__stack_chk_fail" in relocs)


def compile_one_kernel_unit(
    ccc_bin: pathlib.Path, vroot: pathlib.Path, work_dir: pathlib.Path, unit: str
) -> tuple[str, bool, bool]:
    """Compile one VictoriOS kernel C++23 unit and verify budgets, depfile, and disassembly."""
    src = vroot / "kernel" / f"{unit}.cpp"
    obj = work_dir / f"ccc_{unit}.o"
    dep = work_dir / f"ccc_{unit}.o.d"
    cmd = [str(ccc_bin), *build_kernel_flags(vroot, unit, dep), "-c", str(src), "-o", str(obj)]
    rc, elapsed_s, rss_kb, stderr_txt = run_measured(cmd, MAX_WALL_S + 5.0)
    if rc != 0 or not obj.is_file():
        raise RuntimeError(f"ccc failed on {unit}.cpp (rc={rc}):\n{stderr_txt}")
    if elapsed_s > MAX_WALL_S or rss_kb > MAX_RSS_KB:
        raise RuntimeError(
            f"{unit}.cpp exceeded budget ({elapsed_s:.2f} s / {rss_kb} kB; max {MAX_WALL_S} s / {MAX_RSS_KB} kB)."
        )
    dep_txt = dep.read_text(encoding="utf-8") if dep.is_file() else ""
    need_hdr = "include/victorios/" if unit != "MemoryOps" else f"{unit}.cpp"
    if f"{unit}.cpp" not in dep_txt or need_hdr not in dep_txt:
        raise RuntimeError(f"{unit}.cpp failed to emit valid header dependencies in {dep}.")
    has_guard, has_fail = audit_object_file(obj, unit)
    print(f"[PASS] {unit}.cpp ({elapsed_s:.3f} s, {rss_kb} kB RSS, {obj.stat().st_size} B, 0 XMM)")
    return str(obj), has_guard, has_fail


def compile_all_kernel_units(ccc_bin: pathlib.Path, vroot: pathlib.Path, work_dir: pathlib.Path) -> list[str]:
    """Compile the configured VictoriOS kernel C++23 units with ccc and audit budgets and machine code."""
    obj_paths: list[str] = []
    saw_guard = False
    saw_fail = False
    for unit in kernel_units(vroot):
        obj_str, has_guard, has_fail = compile_one_kernel_unit(ccc_bin, vroot, work_dir, unit)
        saw_guard = saw_guard or has_guard
        saw_fail = saw_fail or has_fail
        obj_paths.append(obj_str)
    if not (saw_guard and saw_fail):
        raise RuntimeError("Compiled kernel objects lack global __stack_chk_guard or __stack_chk_fail checks.")
    return obj_paths


def link_kernel_elf(vroot: pathlib.Path, work_dir: pathlib.Path, ccc_objs: list[str]) -> pathlib.Path:
    """Assemble x86-64 trap stubs in work_dir and link kernel.elf via ld.lld."""
    asm_objs: list[str] = []
    asm_dir = vroot / "kernel" / "arch" / "x86_64"
    for tag, fname in KERNEL_ASM_UNITS:
        out_o = work_dir / f"asm_{tag}.o"
        run_checked(
            ["/usr/bin/clang++", "--target=x86_64-unknown-none-elf", "-c", str(asm_dir / fname), "-o", str(out_o)],
            f"assemble {fname}",
        )
        asm_objs.append(str(out_o))
    kernel_elf = work_dir / "kernel.elf"
    run_checked(
        [
            "/usr/bin/ld.lld",
            "-nostdlib",
            "-z",
            "max-page-size=0x1000",
            "-T",
            str(asm_dir / "linker.ld"),
            "-o",
            str(kernel_elf),
            *asm_objs,
            *ccc_objs,
        ],
        "ld.lld kernel.elf",
    )
    print(f"[PASS] Linked kernel.elf ({kernel_elf.stat().st_size} B)")
    return kernel_elf


def ensure_reference_esp(vroot: pathlib.Path, work_dir: pathlib.Path) -> pathlib.Path:
    """Locate an existing VictoriOS ESP image or build a temporary reference ESP outside vroot."""
    prebuilt = vroot / "build" / "victorios-esp.img"
    if prebuilt.is_file():
        return prebuilt
    ref_build = work_dir / "ref_victorios_build"
    run_checked(["/usr/bin/cmake", "-G", "Ninja", "-S", str(vroot), "-B", str(ref_build)], "cmake configure", 120.0)
    run_checked(["/usr/bin/cmake", "--build", str(ref_build), "--target", "esp_image"], "cmake esp_image", 300.0)
    return ref_build / "victorios-esp.img"


def inject_fresh_bootloader(
    vroot: pathlib.Path, work_dir: pathlib.Path, esp_copy: pathlib.Path, ref_esp: pathlib.Path | None = None
) -> None:
    """Build BOOTX64.EFI from current sources when the cached ESP is older and inject it."""
    efi_src = vroot / "boot" / "uefi"
    boot_hdr = vroot / "include" / "victorios" / "boot" / "BootInfo.hpp"
    if not (efi_src / "EfiMain.cpp").is_file() or not (efi_src / "EfiPaging.cpp").is_file():
        return
    esp_mtime = (ref_esp or esp_copy).stat().st_mtime
    sources = (efi_src / "EfiMain.cpp", efi_src / "EfiPaging.cpp", boot_hdr)
    if all(p.is_file() and p.stat().st_mtime <= esp_mtime for p in sources):
        return
    flags = [
        "/usr/bin/clang++", "--target=x86_64-unknown-windows", "-std=c++23", "-O2",
        "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-fno-stack-protector",
        "-mno-stack-arg-probe", "-fshort-wchar", "-mno-red-zone",
        "-I", str(vroot / "include"), "-I", str(efi_src),
    ]
    main_obj = work_dir / "uefi_main.obj"
    page_obj = work_dir / "uefi_paging.obj"
    efi_out = work_dir / "BOOTX64.EFI"
    run_checked([*flags, "-c", str(efi_src / "EfiMain.cpp"), "-o", str(main_obj)], "compile EfiMain.cpp")
    run_checked([*flags, "-c", str(efi_src / "EfiPaging.cpp"), "-o", str(page_obj)], "compile EfiPaging.cpp")
    run_checked(
        ["/usr/bin/lld-link", "/subsystem:efi_application", "/entry:efiMain", "/nodefaultlib",
         f"/out:{efi_out}", str(main_obj), str(page_obj)],
        "lld-link BOOTX64.EFI",
    )
    run_checked(
        ["/usr/bin/mcopy", "-o", "-i", str(esp_copy), str(efi_out), "::/EFI/BOOT/BOOTX64.EFI"],
        "mcopy inject BOOTX64.EFI",
    )
    print(f"[PASS] Refreshed BOOTX64.EFI ({efi_out.stat().st_size} B)")


def stage_boot_directory(vroot: pathlib.Path, work_dir: pathlib.Path, kernel_elf: pathlib.Path) -> pathlib.Path:
    """Stage a temporary boot directory injecting the ccc-built kernel.elf into a FAT32 ESP copy."""
    boot_dir = work_dir / "boot"
    boot_dir.mkdir(parents=True, exist_ok=True)
    esp_copy = boot_dir / "victorios-esp.img"
    ref_esp = ensure_reference_esp(vroot, work_dir)
    shutil.copyfile(ref_esp, esp_copy)
    inject_fresh_bootloader(vroot, work_dir, esp_copy, ref_esp)
    run_checked(
        ["/usr/bin/mcopy", "-o", "-i", str(esp_copy), str(kernel_elf), "::/EFI/VICTORIOS/kernel.elf"],
        "mcopy inject kernel.elf",
    )
    extracted = work_dir / "extracted_kernel.elf"
    run_checked(
        ["/usr/bin/mcopy", "-i", str(esp_copy), "::/EFI/VICTORIOS/kernel.elf", str(extracted)],
        "mcopy verify kernel.elf",
    )
    if hashlib.sha256(extracted.read_bytes()).hexdigest() != hashlib.sha256(kernel_elf.read_bytes()).hexdigest():
        raise RuntimeError("ESP kernel.elf SHA-256 digest mismatch after mcopy injection.")
    disk_img = boot_dir / "victorios-disk.img"
    run_checked(["/usr/bin/truncate", "-s", "4M", str(disk_img)], "truncate ext2 disk")
    run_checked(["/usr/sbin/mkfs.ext2", "-b", "1024", "-F", "-q", str(disk_img)], "mkfs.ext2 disk")
    return boot_dir


def run_qemu_verifications(vroot: pathlib.Path, boot_dir: pathlib.Path, mode: str) -> None:
    """Execute VictoriOS UEFI single-core and SMP-4 QEMU boot tests against boot_dir."""
    if mode in ("all", "boot"):
        out = run_checked([sys.executable, str(vroot / "tests" / "qemu" / "test_boot.py"), str(boot_dir)], "UEFI boot")
        print(f"[PASS] {out.strip()}")
    if mode in ("all", "smp4"):
        out = run_checked(
            [sys.executable, str(vroot / "tests" / "qemu" / "test_smp_boot.py"), str(boot_dir)],
            "SMP-4 UEFI boot",
            120.0,
        )
        print(f"[PASS] {out.strip()}")


def main() -> int:
    """Run the end-to-end VictoriOS kernel verification pipeline."""
    args = parse_args()
    ccc_bin = args.ccc.resolve()
    vroot = args.victorios.resolve()
    if not ccc_bin.is_file():
        print(f"[FAIL] Missing ccc binary: {ccc_bin}", file=sys.stderr)
        return 1
    if not vroot.exists():
        if args.require_victorios:
            print(f"[FAIL] Missing VictoriOS tree at {vroot}", file=sys.stderr)
            return 1
        print(f"[SKIP] Sibling VictoriOS tree unavailable at {vroot}; skipping live cross-repo gate.")
        return 0

    with tempfile.TemporaryDirectory(prefix="ccc_victorios_verify_") as tmp:
        work_dir = pathlib.Path(tmp)
        ccc_objs = compile_all_kernel_units(ccc_bin, vroot, work_dir)
        kernel_elf = link_kernel_elf(vroot, work_dir, ccc_objs)
        if args.mode != "compile":
            boot_dir = stage_boot_directory(vroot, work_dir, kernel_elf)
            run_qemu_verifications(vroot, boot_dir, args.mode)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
