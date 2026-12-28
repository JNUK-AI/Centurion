#!/usr/bin/env python3
"""Verify VictoriOS C++23 libc, libm, and dynamic loader with Centurion."""

from __future__ import annotations

import argparse
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
from dataclasses import dataclass

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_victorios_kernel as kver
import verify_victorios_ring3 as rver

ARCHIVE_NAMES = ("libc.a", "libm.a", "libc_pic.a")
PUBLIC_DYNSYMS = ("malloc", "printf", "poll", "dlopen")
C_OBJ_TARGETS = (
    "native_libc_smoke.elf",
    "hello_libc.elf",
    "xcu.elf",
    "hello_dynamic.elf",
    "hello_shared.elf",
    "libhello.so",
    "hello_dlfcn.elf",
)
PIE_LINK_FLAGS = (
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
    "--gc-sections",
    "-s",
)
DYN_EXE_FLAGS = (
    "-pie",
    "--dynamic-linker=/lib/ld-victorios.so.1",
    "-z",
    "max-page-size=0x1000",
    "-z",
    "separate-code",
    "-z",
    "relro",
    "-z",
    "now",
    "--gc-sections",
    "-s",
)
SHARED_LINK_FLAGS = (
    "-shared",
    "-z",
    "max-page-size=0x1000",
    "-z",
    "separate-code",
    "-z",
    "relro",
    "-z",
    "now",
    "--hash-style=sysv",
    "--gc-sections",
)
OBJ_NAME_RE = re.compile(r"[A-Za-z0-9_]+\.o")


@dataclass(frozen=True)
class SourceUnit:
    """One CMake-derived assembly, C, or C++23 source input."""

    obj_name: str
    src_rel: str
    extra_flags: tuple[str, ...]


@dataclass(frozen=True)
class LibcPlan:
    """Complete CMake-derived build and link plan for Stage 3."""

    asm_units: tuple[SourceUnit, ...]
    static_units: tuple[SourceUnit, ...]
    pic_units: tuple[SourceUnit, ...]
    c_units: tuple[SourceUnit, ...]
    archives: dict[str, tuple[str, ...]]
    links: dict[str, tuple[str, ...]]


def _extract_command_objs(args: list[str], label: str) -> tuple[str, ...]:
    """Return unique object or archive basenames referenced by a command."""
    names: list[str] = []
    for tok in args:
        if tok.endswith((".o", ".a", ".so")):
            names.append(pathlib.Path(tok).name)
    if not names:
        raise RuntimeError(f"No inputs found for {label}")
    if len(names) != len(set(names)):
        raise RuntimeError(f"Duplicate inputs found for {label}")
    return tuple(names)


def _extract_archive_inputs(commands: dict[str, list[str]], build: pathlib.Path, name: str) -> tuple[str, ...]:
    """Extract ordered archive members from a CMake ar rcs rule."""
    args = commands.get(str(build / "libc" / name), [])
    if "rcs" not in args:
        raise RuntimeError(f"Missing ar rcs command for {name}")
    start = args.index("rcs") + 2
    inputs = _extract_command_objs(args[start:], name)
    for item in inputs:
        if not OBJ_NAME_RE.fullmatch(item):
            raise RuntimeError(f"Invalid archive member for {name}: {item}")
    return inputs


def _extract_link_inputs(commands: dict[str, list[str]], build: pathlib.Path, name: str) -> tuple[str, ...]:
    """Extract ordered object and library inputs from a CMake link rule."""
    args = rver.output_command(commands, build / name)
    out_idx = args.index("-o") + 2
    return _extract_command_objs(args[out_idx:], name)


def _parse_c_extra_flags(args: list[str], vroot: pathlib.Path) -> tuple[str, ...]:
    """Preserve relevant C compilation flags from a CMake rule."""
    extras: list[str] = []
    idx = 0
    while idx < len(args):
        tok = args[idx]
        if tok in ("-fPIE", "-fPIC", "-Wno-unused-function") or tok.startswith("-Dmain="):
            extras.append(tok)
        elif (tok == "-I") and ((idx + 1) < len(args)):
            inc = pathlib.Path(args[idx + 1]).resolve()
            if inc.is_relative_to(vroot):
                extras.extend(("-I", inc.relative_to(vroot).as_posix()))
            idx += 1
        idx += 1
    return tuple(extras)


def _parse_source_unit(
    commands: dict[str, list[str]], obj_path: pathlib.Path, vroot: pathlib.Path, kind: str
) -> SourceUnit:
    """Validate one object producer command against allowed VictoriOS roots."""
    args = rver.output_command(commands, obj_path)
    if args.count("-c") != 1 or args[-1] == "-c":
        raise RuntimeError(f"Expected one -c compilation for {obj_path.name}")
    source = pathlib.Path(args[args.index("-c") + 1]).resolve()
    allowed_map = {
        "asm": ((vroot / "libc" / "arch" / "x86_64",), ".S"),
        "cxx": ((vroot / "libc" / "src",), ".cpp"),
        "c": ((vroot / "tests" / "userland", vroot / "ports" / "xcu"), ".c"),
    }
    roots, suffix = allowed_map[kind]
    if source.suffix != suffix or not source.is_file() or not any(source.is_relative_to(r) for r in roots):
        raise RuntimeError(f"Invalid {kind} source for {obj_path.name}: {source}")
    if kind == "cxx":
        extras: tuple[str, ...] = ("-fno-builtin",) if "-fno-builtin" in args else ()
    elif kind == "c":
        extras = _parse_c_extra_flags(args, vroot)
    else:
        extras = ()
    return SourceUnit(obj_path.name, source.relative_to(vroot).as_posix(), extras)


def _classify_obj(
    obj_name: str,
    commands: dict[str, list[str]],
    build: pathlib.Path,
    vroot: pathlib.Path,
) -> tuple[str, SourceUnit]:
    """Classify one object basename as assembly, C, static C++, or PIC C++."""
    obj_path = build / "libc" / obj_name
    args = rver.output_command(commands, obj_path)
    src = pathlib.Path(args[args.index("-c") + 1])
    if src.suffix == ".S":
        return "asm", _parse_source_unit(commands, obj_path, vroot, "asm")
    if src.suffix == ".c":
        return "c", _parse_source_unit(commands, obj_path, vroot, "c")
    bucket = "pic_cxx" if "-fPIC" in args else "static_cxx"
    return bucket, _parse_source_unit(commands, obj_path, vroot, "cxx")


def _collect_all_plan_units(
    commands: dict[str, list[str]],
    build: pathlib.Path,
    vroot: pathlib.Path,
    archives: dict[str, tuple[str, ...]],
    links: dict[str, tuple[str, ...]],
) -> tuple[tuple[SourceUnit, ...], tuple[SourceUnit, ...], tuple[SourceUnit, ...], tuple[SourceUnit, ...]]:
    """Collect ordered unique source units referenced by Stage 3 targets."""
    asm_map: dict[str, SourceUnit] = {}
    static_map: dict[str, SourceUnit] = {}
    pic_map: dict[str, SourceUnit] = {}
    c_map: dict[str, SourceUnit] = {}
    all_names = dict.fromkeys(
        item
        for group in (*archives.values(), *links.values())
        for item in group
        if item.endswith(".o")
    )
    for obj_name in all_names:
        bucket, unit = _classify_obj(obj_name, commands, build, vroot)
        if bucket == "asm":
            asm_map[obj_name] = unit
        elif bucket == "static_cxx":
            static_map[obj_name] = unit
        elif bucket == "pic_cxx":
            pic_map[obj_name] = unit
        else:
            c_map[obj_name] = unit
    return tuple(asm_map.values()), tuple(static_map.values()), tuple(pic_map.values()), tuple(c_map.values())


def libc_plan(vroot: pathlib.Path) -> LibcPlan:
    """Resolve the complete Stage 3 build and link graph from VictoriOS CMake."""
    vroot = vroot.resolve()
    with tempfile.TemporaryDirectory(prefix="ccc_libc_config_") as tmp:
        build = pathlib.Path(tmp).resolve()
        commands = rver.custom_commands(vroot, build)
        archives = {name: _extract_archive_inputs(commands, build, name) for name in ARCHIVE_NAMES}
        links = {
            name: _extract_link_inputs(commands, build, name)
            for name in ("libc.so", "ld-victorios.so", *C_OBJ_TARGETS)
        }
        asm_u, static_u, pic_u, c_u = _collect_all_plan_units(commands, build, vroot, archives, links)
    if not asm_u or not static_u or not pic_u:
        raise RuntimeError("Incomplete Stage 3 source plan derived from CMake")
    return LibcPlan(asm_u, static_u, pic_u, c_u, archives, links)


def build_libc_cxx_flags(vroot: pathlib.Path, stdlib_dir: pathlib.Path, pic: bool) -> list[str]:
    """Return sovereign freestanding C++23 flags for VictoriOS libc compilation."""
    mode_flags = ["-fPIC"] if pic else ["-fno-pie", "-fno-pic"]
    return [
        "--target=x86_64-unknown-none-elf",
        "-std=c++23",
        "-O2",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-fstack-protector-strong",
        "-mno-red-zone",
        *mode_flags,
        "-ffunction-sections",
        "-fdata-sections",
        "-nostdlibinc",
        "-I",
        str(vroot / "libc" / "include"),
        "-I",
        str(vroot / "include"),
        "-isystem",
        str(stdlib_dir),
    ]


def count_hidden_symbols(obj_path: pathlib.Path) -> int:
    """Count ELF64 symbols encoded with STV_HIDDEN (st_other == 2)."""
    data = obj_path.read_bytes()
    if len(data) < 64 or data[:4] != b"\x7fELF":
        return 0
    shoff = struct.unpack_from("<Q", data, 40)[0]
    shentsize, shnum = struct.unpack_from("<HH", data, 58)
    hidden = 0
    for idx in range(shnum):
        base = shoff + idx * shentsize
        if base + 64 > len(data):
            break
        sh_type = struct.unpack_from("<I", data, base + 4)[0]
        sh_offset, sh_size = struct.unpack_from("<QQ", data, base + 24)
        sh_entsize = struct.unpack_from("<Q", data, base + 56)[0]
        if sh_type != 2 or sh_entsize < 24:
            continue
        for sym_i in range(sh_size // sh_entsize):
            sym_base = sh_offset + sym_i * sh_entsize
            if sym_base + 6 <= len(data) and data[sym_base + 5] == 2:
                hidden += 1
    return hidden


def audit_libc_object(obj_path: pathlib.Path, label: str) -> None:
    """Reject negative RSP red-zone accesses in one compiled libc object."""
    disasm = kver.run_checked(["/usr/bin/objdump", "-d", "-M", "intel", str(obj_path)], f"objdump {label}")
    rz_hits = [ln.strip() for ln in disasm.splitlines() if rver.RED_ZONE_RE.search(ln)]
    if rz_hits:
        raise RuntimeError(f"{label} emitted forbidden red-zone access: {rz_hits[:3]}")


def compile_cxx_group(
    label: str,
    ccc_bin: pathlib.Path,
    ctx: tuple[pathlib.Path, pathlib.Path, pathlib.Path],
    units: tuple[SourceUnit, ...],
) -> tuple[float, int, int]:
    """Compile a static or -fPIC C++23 unit group and audit budgets and visibility."""
    vroot, stdlib_dir, out_dir = ctx
    base_flags = build_libc_cxx_flags(vroot, stdlib_dir, label == "PIC")
    max_s = 0.0
    max_rss = 0
    hidden_total = 0
    for unit in units:
        obj = out_dir / unit.obj_name
        cmd = [str(ccc_bin), *base_flags, *unit.extra_flags, "-c", str(vroot / unit.src_rel), "-o", str(obj)]
        rc, elapsed_s, rss_kb, stderr_txt = kver.run_measured(cmd, kver.MAX_WALL_S + 5.0)
        if rc != 0 or not obj.is_file():
            raise RuntimeError(f"ccc failed on {unit.src_rel} ({label}, rc={rc}):\n{stderr_txt}")
        if elapsed_s > kver.MAX_WALL_S or rss_kb > kver.MAX_RSS_KB:
            raise RuntimeError(f"{unit.src_rel} exceeded budget ({elapsed_s:.2f} s / {rss_kb} kB).")
        audit_libc_object(obj, unit.obj_name)
        hidden_total += count_hidden_symbols(obj) if label == "PIC" else 0
        max_s = max(max_s, elapsed_s)
        max_rss = max(max_rss, rss_kb)
    print(
        f"[PASS] {label}: {len(units)}/{len(units)} units "
        f"(max_wall={max_s:.3f} s, max_rss={max_rss} kB, stv_hidden={hidden_total})"
    )
    return max_s, max_rss, hidden_total


def assemble_libc_stubs(vroot: pathlib.Path, out_dir: pathlib.Path, units: tuple[SourceUnit, ...]) -> None:
    """Assemble architecture-specific libc startup and signal stubs with clang."""
    for unit in units:
        out_obj = out_dir / unit.obj_name
        kver.run_checked(
            ["/usr/bin/clang", "--target=x86_64-unknown-none-elf", "-c", str(vroot / unit.src_rel), "-o", str(out_obj)],
            f"assemble {unit.src_rel}",
        )
    print(f"[PASS] Assembled {len(units)}/{len(units)} libc stubs")


def compile_c_support_units(vroot: pathlib.Path, out_dir: pathlib.Path, units: tuple[SourceUnit, ...]) -> None:
    """Compile C smoke and XCU utility objects using clang against VictoriOS libc headers."""
    res_dir = kver.run_checked(["/usr/bin/clang", "-print-resource-dir"], "clang resource dir").strip()
    base = [
        "/usr/bin/clang",
        "--target=x86_64-unknown-none-elf",
        "-mno-red-zone",
        "-fstack-protector-strong",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-nostdlibinc",
        "-isystem",
        str(vroot / "libc" / "include"),
        "-isystem",
        f"{res_dir}/include",
    ]
    for unit in units:
        flags = list(base)
        idx = 0
        while idx < len(unit.extra_flags):
            tok = unit.extra_flags[idx]
            if (tok == "-I") and ((idx + 1) < len(unit.extra_flags)):
                flags.extend(("-I", str(vroot / unit.extra_flags[idx + 1])))
                idx += 1
            else:
                flags.append(tok)
            idx += 1
        kver.run_checked([*flags, "-c", str(vroot / unit.src_rel), "-o", str(out_dir / unit.obj_name)], unit.src_rel)
    print(f"[PASS] Compiled {len(units)}/{len(units)} C smoke/XCU units")


def build_archives(out_dir: pathlib.Path, archives: dict[str, tuple[str, ...]]) -> None:
    """Archive static and PIC libc/libm objects via ar rcs."""
    for name in ARCHIVE_NAMES:
        dest = out_dir / name
        inputs = [str(out_dir / item) for item in archives[name]]
        kver.run_checked(["/usr/bin/ar", "rcs", str(dest), *inputs], f"ar {name}")
        print(f"[PASS] Archived {name} ({dest.stat().st_size} B)")


def _link_flags_for(name: str) -> list[str]:
    """Select ld.lld flags matching VictoriOS CMake rules for one target."""
    if name in ("libc.so", "libhello.so"):
        return [*SHARED_LINK_FLAGS, "-soname", name]
    if name in ("hello_dynamic.elf", "hello_shared.elf", "hello_dlfcn.elf"):
        return list(DYN_EXE_FLAGS)
    return list(PIE_LINK_FLAGS)


def link_stage3_artefacts(out_dir: pathlib.Path, links: dict[str, tuple[str, ...]]) -> None:
    """Link shared libraries, dynamic loader, smoke binaries, and xcu.elf via ld.lld."""
    order = ("libc.so", "ld-victorios.so", *C_OBJ_TARGETS)
    for name in order:
        dest = out_dir / name
        inputs = [str(out_dir / item) for item in links[name]]
        kver.run_checked(["/usr/bin/ld.lld", *_link_flags_for(name), "-o", str(dest), *inputs], f"ld.lld {name}")
        print(f"[PASS] Linked {name} ({dest.stat().st_size} B)")


def audit_libc_so_dynsym(libc_so: pathlib.Path) -> None:
    """Confirm public APIs stay DEFAULT and no HIDDEN symbols leak into .dynsym."""
    out = kver.run_checked(["/usr/bin/readelf", "-W", "--dyn-syms", str(libc_so)], "readelf libc.so")
    if "HIDDEN" in out:
        raise RuntimeError("libc.so leaked a HIDDEN symbol into .dynsym")
    for sym in PUBLIC_DYNSYMS:
        if not re.search(rf"\bDEFAULT\b.*\b{re.escape(sym)}\b", out):
            raise RuntimeError(f"libc.so missing DEFAULT dynamic export: {sym}")
    print(f"[PASS] Dynamic symbol audit libc.so: 0 HIDDEN leaks, {len(PUBLIC_DYNSYMS)}/{len(PUBLIC_DYNSYMS)} exports OK")


def build_stage3_ramdisk(vroot: pathlib.Path, out_dir: pathlib.Path, boot_dir: pathlib.Path) -> pathlib.Path:
    """Build ramdisk.tar from Stage 3 outputs using the VictoriOS packager."""
    ramdisk = boot_dir / "ramdisk.tar"
    kver.run_checked(
        [
            sys.executable,
            str(vroot / "tools" / "make_ramdisk.py"),
            str(ramdisk),
            "--hello",
            str(out_dir / "hello_libc.elf"),
            "--xcu",
            str(out_dir / "xcu.elf"),
            "--native-smoke",
            str(out_dir / "native_libc_smoke.elf"),
            "--man-dir",
            str(vroot / "docs" / "man" / "man1"),
            "--ld-so",
            str(out_dir / "ld-victorios.so"),
            "--hello-dynamic",
            str(out_dir / "hello_dynamic.elf"),
            "--libc-so",
            str(out_dir / "libc.so"),
            "--hello-shared",
            str(out_dir / "hello_shared.elf"),
            "--libhello-so",
            str(out_dir / "libhello.so"),
            "--hello-dlfcn",
            str(out_dir / "hello_dlfcn.elf"),
        ],
        "make_ramdisk.py",
    )
    return ramdisk


def run_stage3_qemu(ccc_bin: pathlib.Path, vroot: pathlib.Path, out_dir: pathlib.Path, mode: str) -> None:
    """Compile fresh kernel and Ring-3 servers, inject Stage 3 ramdisk, and run QEMU."""
    units, links = rver.ring3_plan(vroot)
    k_objs = kver.compile_all_kernel_units(ccc_bin, vroot, out_dir)
    kernel_elf = kver.link_kernel_elf(vroot, out_dir, k_objs)
    rver.compile_ring3_units(ccc_bin, vroot, out_dir, units)
    elfs = rver.link_ring3_elfs(out_dir, links)
    boot_dir = rver.stage_combined_boot_dir(vroot, out_dir, kernel_elf, elfs)
    ramdisk = build_stage3_ramdisk(vroot, out_dir, boot_dir)
    rver.inject_and_verify(boot_dir / "victorios-esp.img", ramdisk, out_dir)
    rver.run_qemu_suites(vroot, boot_dir, mode)


def verify_libc(ccc_bin: pathlib.Path, vroot: pathlib.Path, stdlib_dir: pathlib.Path, mode: str) -> None:
    """Execute full CMake-derived Stage 3 compile, link, audit, and QEMU verification."""
    plan = libc_plan(vroot)
    print(
        f"[INFO] Stage 3 plan: {len(plan.asm_units)} asm, {len(plan.static_units)} static C++, "
        f"{len(plan.pic_units)} PIC C++, {len(plan.c_units)} C units"
    )
    with tempfile.TemporaryDirectory(prefix="ccc_victorios_libc_") as tmp:
        out_dir = pathlib.Path(tmp)
        assemble_libc_stubs(vroot, out_dir, plan.asm_units)
        compile_cxx_group("STATIC", ccc_bin, (vroot, stdlib_dir, out_dir), plan.static_units)
        _, _, hidden_total = compile_cxx_group("PIC", ccc_bin, (vroot, stdlib_dir, out_dir), plan.pic_units)
        if hidden_total <= 0:
            raise RuntimeError("No STV_HIDDEN symbols detected in PIC libc objects")
        compile_c_support_units(vroot, out_dir, plan.c_units)
        build_archives(out_dir, plan.archives)
        link_stage3_artefacts(out_dir, plan.links)
        audit_libc_so_dynsym(out_dir / "libc.so")
        if mode != "compile":
            run_stage3_qemu(ccc_bin, vroot, out_dir, mode)


def parse_args() -> argparse.Namespace:
    """Parse command-line options for the Stage 3 cross-repository verifier."""
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description="Verify VictoriOS C++23 libc and dynamic loader.")
    parser.add_argument("--ccc", type=pathlib.Path, default=repo_root / "build" / "ccc")
    parser.add_argument("--victorios", type=pathlib.Path, default=kver.default_vroot(repo_root.parent))
    parser.add_argument("--mode", choices=("all", "compile", "boot", "smp4", "xcu"), default="all")
    parser.add_argument("--require-victorios", action="store_true")
    return parser.parse_args()


def main() -> int:
    """Run the read-only end-to-end Stage 3 verification pipeline."""
    args = parse_args()
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    ccc_bin = args.ccc.resolve()
    vroot = args.victorios.resolve()
    if not ccc_bin.is_file():
        print(f"[FAIL] Missing ccc binary: {ccc_bin}", file=sys.stderr)
        return 1
    if not vroot.exists():
        if args.require_victorios:
            print(f"[FAIL] Missing VictoriOS tree at {vroot}", file=sys.stderr)
            return 1
        print(f"[SKIP] Sibling VictoriOS tree unavailable at {vroot}; skipping live libc gate.")
        return 0
    before = rver.sibling_state(vroot)
    try:
        verify_libc(ccc_bin, vroot, repo_root / "stdlib", args.mode)
    finally:
        if rver.sibling_state(vroot) != before:
            raise RuntimeError("Sibling VictoriOS tree changed during verification")
    print("[PASS] Sibling VictoriOS working tree remains unchanged.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
