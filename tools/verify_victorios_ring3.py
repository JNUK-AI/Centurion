#!/usr/bin/env python3
"""Verify unmodified VictoriOS Ring-0 kernel and Ring-3 PIE servers and run QEMU suites."""

from __future__ import annotations

import argparse
import hashlib
import json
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

Unit = tuple[str, str, tuple[str, ...]]
Link = tuple[str, str, tuple[str, ...]]


def custom_commands(vroot: pathlib.Path, build: pathlib.Path) -> dict[str, list[str]]:
    """Ask CMake to expand helper calls and lists without building any target."""
    trace = build / "commands.jsonl"
    kver.run_checked(
        ["/usr/bin/cmake", "-S", str(vroot), "-B", str(build), "-G", "Ninja",
         "--trace-expand", "--trace-format=json-v1", f"--trace-source={vroot / 'CMakeLists.txt'}",
         f"--trace-redirect={trace}"], "VictoriOS CMake configuration", 120.0)
    commands = {}
    with trace.open(encoding="utf-8") as records:
        for line in records:
            record = json.loads(line)
            if record.get("cmd", "").lower() != "add_custom_command":
                continue
            args = record["args"]
            if args[:1] != ["OUTPUT"] or len(args) < 3:
                continue
            output = args[1]
            if output in commands:
                raise RuntimeError(f"Duplicate CMake output: {output}")
            stop = args.index("DEPENDS") if "DEPENDS" in args else len(args)
            commands[output] = [part for arg in args[2:stop] for part in arg.split(";") if part]
    return commands


def boot_servers(commands: dict[str, list[str]], build: pathlib.Path) -> list[str]:
    """Select the user executables staged on the boot partition in CMake order."""
    args = commands.get(str(build / "victorios-esp.img"), [])
    servers = []
    for i, arg in enumerate(args):
        if not arg.startswith("::/EFI/VICTORIOS/") or not arg.endswith(".elf"):
            continue
        name = pathlib.Path(arg).name
        if not re.fullmatch(r"[A-Za-z0-9_]+\.elf", name) or args[i - 1] != str(build / name):
            raise RuntimeError(f"Invalid boot executable mapping: {arg}")
        if name != "kernel.elf":
            servers.append(name)
    if not {"init.elf", "posix.elf"} <= set(servers) or len(set(servers)) != len(servers):
        raise RuntimeError("Missing or duplicate Ring-3 boot executables")
    return servers


def output_command(commands: dict[str, list[str]], output: pathlib.Path) -> list[str]:
    """Require one producer and a matching output for each reachable artefact."""
    args = commands.get(str(output), [])
    if args.count("COMMAND") != 1 or args.count("-o") != 1:
        raise RuntimeError(f"Missing or ambiguous CMake command for {output.name}")
    if args[-1] == "-o" or args[args.index("-o") + 1] != str(output):
        raise RuntimeError(f"Incorrect output path for {output.name}")
    return args


def server_link(commands: dict[str, list[str]], build: pathlib.Path, name: str) -> Link:
    """Read an entry symbol and ordered object inputs from a PIE link."""
    args = output_command(commands, build / name)
    if args.count("-e") != 1 or args[-1] == "-e" or "-pie" not in args:
        raise RuntimeError(f"Missing PIE entry for {name}")
    entry = args[args.index("-e") + 1]
    objects = [arg for arg in args if arg.endswith(".o")]
    if not re.fullmatch(r"[A-Za-z_]\w*", entry) or not objects or len(objects) != len(set(objects)):
        raise RuntimeError(f"Invalid entry or duplicate objects for {name}")
    names = tuple(pathlib.Path(obj).name for obj in objects)
    for obj, filename in zip(objects, names):
        if not re.fullmatch(r"user_\w+\.o", filename) or obj != str(build / filename):
            raise RuntimeError(f"Unexpected object for {name}: {obj}")
    return name, entry, names


def server_unit(commands: dict[str, list[str]], obj: pathlib.Path, vroot: pathlib.Path) -> Unit:
    """Accept only existing C++ sources under the sibling userspace and test roots."""
    args = output_command(commands, obj)
    if args.count("-c") != 1 or args[-1] == "-c":
        raise RuntimeError(f"Expected one compilation for {obj.name}")
    source = pathlib.Path(args[args.index("-c") + 1]).resolve()
    allowed = (vroot / "userspace", vroot / "tests/userland")
    if source.suffix != ".cpp" or not source.is_file() or not any(source.is_relative_to(d) for d in allowed):
        raise RuntimeError(f"Invalid Ring-3 source: {source}")
    flags = ("-fno-builtin",) if "-fno-builtin" in args else ()
    return obj.name, source.relative_to(vroot).as_posix(), flags


def ring3_plan(vroot: pathlib.Path) -> tuple[list[Unit], list[Link]]:
    """Resolve the complete boot graph before invoking Centurion."""
    vroot = vroot.resolve()
    with tempfile.TemporaryDirectory(prefix="ccc_ring3_config_") as tmp:
        build = pathlib.Path(tmp).resolve()
        commands = custom_commands(vroot, build)
        links = [server_link(commands, build, name) for name in boot_servers(commands, build)]
        objects = dict.fromkeys(obj for _, _, names in links for obj in names)
        units = [server_unit(commands, build / obj, vroot) for obj in objects]
        return units, links


def parse_args() -> argparse.Namespace:
    """Parse command-line options for the combined Ring-0 and Ring-3 verifier."""
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description="Verify VictoriOS Ring-0 and Ring-3 PIE servers.")
    parser.add_argument("--ccc", type=pathlib.Path, default=repo_root / "build" / "ccc")
    parser.add_argument("--victorios", type=pathlib.Path, default=kver.default_vroot(repo_root.parent))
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


def compile_ring3_units(
    ccc_bin: pathlib.Path, vroot: pathlib.Path, work_dir: pathlib.Path, units: list[Unit]
) -> tuple[float, int]:
    """Compile the configured Ring-3 server translation units and return maximum wall time in s and RSS in kB."""
    max_s = 0.0
    max_rss = 0
    for obj_name, src_rel, extra in units:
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


def link_ring3_elfs(work_dir: pathlib.Path, links: list[Link]) -> list[pathlib.Path]:
    """Link the configured freestanding Ring-3 PIE servers with ld.lld."""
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
    for elf_name, entry_sym, objs in links:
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
    """Stage a temporary boot directory with ccc-built kernel.elf, PIE ELFs, ramdisk, and ext2 disk."""
    boot_dir = work_dir / "boot"
    boot_dir.mkdir(parents=True, exist_ok=True)
    esp_copy = boot_dir / "victorios-esp.img"
    ref_esp = kver.ensure_reference_esp(vroot, work_dir)
    shutil.copyfile(ref_esp, esp_copy)
    kver.inject_fresh_bootloader(vroot, work_dir, esp_copy, ref_esp)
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


def sibling_state(vroot: pathlib.Path) -> str:
    """Fingerprint the checkout, including pending edits and untracked file contents."""
    git = ["/usr/bin/git", "--no-optional-locks", "-C", str(vroot)]
    digest = hashlib.sha256(subprocess.check_output([*git, "rev-parse", "HEAD"]))
    digest.update(subprocess.check_output([*git, "ls-files", "--stage", "-z"]))
    status = subprocess.check_output([*git, "status", "--porcelain", "-z", "--no-renames", "-uall"])
    digest.update(status)
    for item in status.split(b"\0"):
        if not item:
            continue
        path = vroot / os.fsdecode(item[3:])
        if path.is_symlink():
            digest.update(os.readlink(os.fsencode(path)))
        elif path.is_file():
            digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def verify_servers(ccc_bin: pathlib.Path, vroot: pathlib.Path, mode: str) -> None:
    """Build and check one snapshot of the kernel and Ring-3 graph."""
    units, links = ring3_plan(vroot)
    print(f"[INFO] Ring-3 plan: {len(units)} units, {len(links)} executables")
    with tempfile.TemporaryDirectory(prefix="ccc_victorios_ring3_") as tmp:
        work_dir = pathlib.Path(tmp)
        k_objs = kver.compile_all_kernel_units(ccc_bin, vroot, work_dir)
        kernel_elf = kver.link_kernel_elf(vroot, work_dir, k_objs)
        max_s, max_rss = compile_ring3_units(ccc_bin, vroot, work_dir, units)
        print(f"[PASS] Ring-3 budgets: max_wall={max_s:.3f} s, max_rss={max_rss} kB")
        elfs = link_ring3_elfs(work_dir, links)
        audit_linked_guard(work_dir / "init.elf")
        audit_linked_guard(work_dir / "posix.elf")
        if mode != "compile":
            boot_dir = stage_combined_boot_dir(vroot, work_dir, kernel_elf, elfs)
            run_qemu_suites(vroot, boot_dir, mode)


def main() -> int:
    """Execute the end-to-end VictoriOS Ring-0 and Ring-3 verification pipeline."""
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
        print(f"[SKIP] Sibling VictoriOS tree unavailable at {vroot}; skipping live Ring-3 gate.")
        return 0
    before = sibling_state(vroot)
    try:
        verify_servers(ccc_bin, vroot, args.mode)
    finally:
        if sibling_state(vroot) != before:
            raise RuntimeError("Sibling VictoriOS tree changed during verification")
    print("[PASS] Sibling VictoriOS working tree remains unchanged.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
