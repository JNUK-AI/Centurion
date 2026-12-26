#!/usr/bin/env python3
"""Verify unmodified VictoriOS Ring-0 kernel and Ring-3 PIE servers and run QEMU suites."""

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

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_victorios_kernel as kver

RED_ZONE_RE = re.compile(r"\[rsp\s*-\s*0x")

RING3_TUS: tuple[tuple[str, str, tuple[str, ...]], ...] = (
    ("user_memops.o", "userspace/lib/MemoryOps.cpp", ("-fno-builtin",)),
    ("user_init.o", "userspace/init/InitMain.cpp", ()),
    ("user_client.o", "tests/userland/ClientMain.cpp", ()),
    ("user_drv.o", "userspace/drv/DriverMain.cpp", ()),
    ("user_blk.o", "userspace/blk/BlkMain.cpp", ()),
    ("user_vfs.o", "userspace/vfs/VfsMain.cpp", ()),
    ("user_net.o", "userspace/net/NetMain.cpp", ()),
    ("user_posix_main.o", "userspace/posix/PosixMain.cpp", ()),
    ("user_posix_helpers.o", "userspace/posix/PosixHelpers.cpp", ()),
    ("user_posix_fd.o", "userspace/posix/PosixFdOps.cpp", ()),
    ("user_posix_fs.o", "userspace/posix/PosixFsOps.cpp", ()),
    ("user_posix_proc.o", "userspace/posix/PosixProcOps.cpp", ()),
    ("user_posix_pipe.o", "userspace/posix/PosixPipePtyOps.cpp", ()),
    ("user_posix_net.o", "userspace/posix/PosixNetOps.cpp", ()),
    ("user_posix_ipc.o", "userspace/posix/PosixIpcOps.cpp", ()),
    ("user_posix_procfs.o", "userspace/posix/PosixProcFsOps.cpp", ()),
    ("user_m5client.o", "tests/userland/M5ClientMain.cpp", ()),
)

POSIX_OBJS: tuple[str, ...] = (
    "user_posix_main.o",
    "user_posix_helpers.o",
    "user_posix_fd.o",
    "user_posix_fs.o",
    "user_posix_proc.o",
    "user_posix_pipe.o",
    "user_posix_net.o",
    "user_posix_ipc.o",
    "user_posix_procfs.o",
    "user_memops.o",
)

RING3_ELFS: tuple[tuple[str, str, tuple[str, ...]], ...] = (
    ("init.elf", "initServerEntry", ("user_init.o",)),
    ("client.elf", "ipcClientEntry", ("user_client.o",)),
    ("drv.elf", "driverServerEntry", ("user_drv.o", "user_memops.o")),
    ("blk.elf", "blkServerEntry", ("user_blk.o", "user_memops.o")),
    ("vfs.elf", "vfsServerEntry", ("user_vfs.o", "user_memops.o")),
    ("net.elf", "netServerEntry", ("user_net.o", "user_memops.o")),
    ("posix.elf", "posixServerEntry", POSIX_OBJS),
    ("m5client.elf", "m5ClientEntry", ("user_m5client.o", "user_memops.o")),
)


def parse_args() -> argparse.Namespace:
    """Parse command-line options for the combined Ring-0 and Ring-3 verifier."""
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    default_vroot = os.environ.get("CCC_VICTORIOS_ROOT", str(repo_root.parent / "VictoriOS"))
    parser = argparse.ArgumentParser(description="Verify VictoriOS Ring-0 and Ring-3 PIE servers.")
    parser.add_argument("--ccc", type=pathlib.Path, default=repo_root / "build" / "ccc")
    parser.add_argument("--victorios", type=pathlib.Path, default=pathlib.Path(default_vroot))
    parser.add_argument("--mode", choices=("all", "compile", "boot", "smp4", "xcu"), default="all")
    parser.add_argument("--require-victorios", action="store_true")
    return parser.parse_args()


def build_ring3_flags(vroot: pathlib.Path, extra: tuple[str, ...]) -> list[str]:
    """Return Ring-3 PIE compiler flags for one VictoriOS server translation unit."""
    return [
        "--target=x86_64-unknown-none-elf",
        "-std=c++23",
        "-O2",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-fstack-protector-strong",
        "-mno-red-zone",
        "-mno-mmx",
        "-mno-sse",
        "-mno-sse2",
        "-fPIE",
        "-I",
        str(vroot / "include"),
        "-I",
        str(vroot / "userspace" / "lib"),
        *extra,
    ]


def audit_ring3_object(obj_path: pathlib.Path, label: str) -> None:
    """Reject SSE instructions and negative RSP accesses in one Ring-3 object."""
    disasm = kver.run_checked(["/usr/bin/objdump", "-d", "-M", "intel", str(obj_path)], f"objdump {label}")
    xmm_hits = [ln.strip() for ln in disasm.splitlines() if kver.XMM_RE.search(ln)]
    if xmm_hits:
        raise RuntimeError(f"{label} emitted forbidden SSE instructions: {xmm_hits[:3]}")
    rz_hits = [ln.strip() for ln in disasm.splitlines() if RED_ZONE_RE.search(ln)]
    if rz_hits:
        raise RuntimeError(f"{label} emitted forbidden red-zone access: {rz_hits[:3]}")


def compile_ring3_units(ccc_bin: pathlib.Path, vroot: pathlib.Path, work_dir: pathlib.Path) -> tuple[float, int]:
    """Compile all 17 Ring-3 server translation units and return maximum wall time in s and RSS in kB."""
    max_s = 0.0
    max_rss = 0
    for obj_name, src_rel, extra in RING3_TUS:
        obj = work_dir / obj_name
        cmd = [str(ccc_bin), *build_ring3_flags(vroot, extra), "-c", str(vroot / src_rel), "-o", str(obj)]
        rc, elapsed_s, rss_kb, stderr_txt = kver.run_measured(cmd, kver.MAX_WALL_S + 5.0)
        if rc != 0 or not obj.is_file():
            raise RuntimeError(f"ccc failed on {src_rel} (rc={rc}):\n{stderr_txt}")
        if elapsed_s > kver.MAX_WALL_S or rss_kb > kver.MAX_RSS_KB:
            raise RuntimeError(f"{src_rel} exceeded budget ({elapsed_s:.2f} s / {rss_kb} kB).")
        audit_ring3_object(obj, obj_name)
        max_s = max(max_s, elapsed_s)
        max_rss = max(max_rss, rss_kb)
        print(f"[PASS] {src_rel} ({elapsed_s:.3f} s, {rss_kb} kB RSS, {obj.stat().st_size} B)")
    return max_s, max_rss


def link_ring3_elfs(work_dir: pathlib.Path) -> list[pathlib.Path]:
    """Link all 8 freestanding Ring-3 PIE servers with ld.lld."""
    base_flags = [
        "/usr/bin/ld.lld",
        "-nostdlib",
        "-pie",
        "--no-dynamic-linker",
        "-Bsymbolic",
        "-z",
        "max-page-size=0x1000",
        "-z",
        "separate-code",
        "-z",
        "relro",
        "-z",
        "now",
    ]
    outputs: list[pathlib.Path] = []
    for elf_name, entry_sym, objs in RING3_ELFS:
        elf_path = work_dir / elf_name
        cmd = [*base_flags, "-e", entry_sym, "-o", str(elf_path), *[str(work_dir / o) for o in objs]]
        kver.run_checked(cmd, f"ld.lld {elf_name}")
        print(f"[PASS] Linked {elf_name} ({elf_path.stat().st_size} B)")
        outputs.append(elf_path)
    return outputs


def audit_linked_guard(elf_path: pathlib.Path) -> None:
    """Confirm initServerStackGuard stays out-of-line without canary calls and entry ELFs keep guards."""
    dis = kver.run_checked(["/usr/bin/objdump", "-d", str(elf_path)], f"objdump {elf_path.name}")
    guard_lines: list[str] = []
    in_guard = False
    for line in dis.splitlines():
        if "initServerStackGuard" in line and line.endswith(">:"):
            in_guard = True
            guard_lines.append(line)
        elif in_guard and line.endswith(">:"):
            break
        elif in_guard:
            guard_lines.append(line)
    if not guard_lines:
        raise RuntimeError(f"{elf_path.name} missing out-of-line initServerStackGuard.")
    if "__stack_chk_fail" in "\n".join(guard_lines):
        raise RuntimeError(f"{elf_path.name} emitted canary check inside initServerStackGuard.")
    if not any("call" in ln and "__stack_chk_fail" in ln for ln in dis.splitlines()):
        raise RuntimeError(f"{elf_path.name} lacks active __stack_chk_fail calls.")
    print(f"[PASS] Guard audit {elf_path.name}: 0 canary ops in initServerStackGuard, active guards present")


def inject_and_verify(esp_copy: pathlib.Path, artefact: pathlib.Path, work_dir: pathlib.Path) -> None:
    """Inject one ELF file into the copied ESP image and verify its SHA-256 digest."""
    remote = f"::/EFI/VICTORIOS/{artefact.name}"
    kver.run_checked(["/usr/bin/mcopy", "-o", "-i", str(esp_copy), str(artefact), remote], f"mcopy {artefact.name}")
    back = work_dir / f"chk_{artefact.name}"
    kver.run_checked(["/usr/bin/mcopy", "-i", str(esp_copy), remote, str(back)], f"mcopy check {artefact.name}")
    src_hash = hashlib.sha256(artefact.read_bytes()).hexdigest()
    if hashlib.sha256(back.read_bytes()).hexdigest() != src_hash:
        raise RuntimeError(f"ESP digest mismatch for {artefact.name}.")


def stage_combined_boot_dir(
    vroot: pathlib.Path, work_dir: pathlib.Path, kernel_elf: pathlib.Path, elfs: list[pathlib.Path]
) -> pathlib.Path:
    """Stage a temporary boot directory with ccc-built kernel.elf, 8 PIE ELFs, ramdisk, and ext2 disk."""
    boot_dir = work_dir / "boot"
    boot_dir.mkdir(parents=True, exist_ok=True)
    esp_copy = boot_dir / "victorios-esp.img"
    shutil.copyfile(kver.ensure_reference_esp(vroot, work_dir), esp_copy)
    kver.run_checked(
        ["/usr/bin/mcopy", "-i", str(esp_copy), "::/EFI/VICTORIOS/ramdisk.tar", str(boot_dir / "ramdisk.tar")],
        "extract ramdisk.tar",
    )
    inject_and_verify(esp_copy, kernel_elf, work_dir)
    for elf_path in elfs:
        inject_and_verify(esp_copy, elf_path, work_dir)
    disk_img = boot_dir / "victorios-disk.img"
    kver.run_checked(["/usr/bin/truncate", "-s", "4M", str(disk_img)], "truncate ext2 disk")
    kver.run_checked(["/usr/sbin/mkfs.ext2", "-b", "1024", "-F", "-q", str(disk_img)], "mkfs.ext2 disk")
    return boot_dir


def run_qemu_suites(vroot: pathlib.Path, boot_dir: pathlib.Path, mode: str) -> None:
    """Run UEFI boot, SMP-4 boot, and XCU utility suites against the staged boot directory."""
    qemu_dir = vroot / "tests" / "qemu"
    if mode in ("all", "boot", "smp4"):
        kver.run_qemu_verifications(vroot, boot_dir, "all" if mode == "all" else mode)
    if mode in ("all", "xcu"):
        out = kver.run_checked(
            [sys.executable, str(qemu_dir / "test_xcu_utilities.py"), str(boot_dir)],
            "XCU utilities QEMU",
            240.0,
        )
        print(f"[PASS] {out.strip()}")


def verify_victorios_clean(vroot: pathlib.Path) -> None:
    """Fail if any file inside the sibling VictoriOS tree changed."""
    status = kver.run_checked(["/usr/bin/git", "-C", str(vroot), "status", "--short"], "git status VictoriOS")
    if status.strip():
        raise RuntimeError(f"Sibling VictoriOS tree was modified:\n{status}")
    print("[PASS] Sibling VictoriOS working tree remains clean.")


def main() -> int:
    """Execute the end-to-end VictoriOS Ring-0 and Ring-3 verification pipeline."""
    args = parse_args()
    ccc_bin = args.ccc.resolve()
    vroot = args.victorios.resolve()
    if not ccc_bin.is_file():
        print(f"[FAIL] Missing ccc binary: {ccc_bin}", file=sys.stderr)
        return 1
    if not (vroot / "userspace" / "init" / "InitMain.cpp").is_file():
        if args.require_victorios:
            print(f"[FAIL] Missing VictoriOS tree at {vroot}", file=sys.stderr)
            return 1
        print(f"[SKIP] Sibling VictoriOS tree unavailable at {vroot}; skipping live Ring-3 gate.")
        return 0
    with tempfile.TemporaryDirectory(prefix="ccc_victorios_ring3_") as tmp:
        work_dir = pathlib.Path(tmp)
        k_objs = kver.compile_all_kernel_units(ccc_bin, vroot, work_dir)
        kernel_elf = kver.link_kernel_elf(vroot, work_dir, k_objs)
        max_s, max_rss = compile_ring3_units(ccc_bin, vroot, work_dir)
        print(f"[PASS] Ring-3 budgets: max_wall={max_s:.3f} s, max_rss={max_rss} kB")
        elfs = link_ring3_elfs(work_dir)
        audit_linked_guard(work_dir / "init.elf")
        audit_linked_guard(work_dir / "posix.elf")
        if args.mode != "compile":
            boot_dir = stage_combined_boot_dir(vroot, work_dir, kernel_elf, elfs)
            run_qemu_suites(vroot, boot_dir, args.mode)
    verify_victorios_clean(vroot)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
