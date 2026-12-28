#!/usr/bin/env python3
"""Cross-compile Centurion for VictoriOS and run native ccc inside QEMU."""

from __future__ import annotations

import argparse
import concurrent.futures
import io
import os
import pathlib
import re
import select
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
from dataclasses import dataclass

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_victorios_kernel as kver
import verify_victorios_libc as lver
import verify_victorios_ring3 as rver

OVMF_CODE = pathlib.Path("/usr/share/edk2/ovmf/OVMF_CODE.fd")
OVMF_VARS_SRC = pathlib.Path("/usr/share/edk2/ovmf/OVMF_VARS.fd")
INIT_SCRIPT = (
    b"export PATH=/bin\n"
    b"export HOME=/root\n"
    b"export TERM=vt100\n"
    b"export PS1='victorios# '\n"
    b"exec /bin/sh -i\n"
)
TEST_NATIVE_CPP = """int gSeed = 7;
int gAcc;

constexpr int fib(int n) {
    int a = 0;
    int b = 1;
    for (int i = 0; i < n; ++i) {
        int next = a + b;
        a = b;
        b = next;
    }
    return a;
}

template <typename T>
struct Accum {
    T val;
    constexpr T sub(T x) const { return val - x; }
};

int main() {
    Accum<int> a{fib(10)};
    gAcc = a.sub(gSeed) - 6;
    return gAcc;
}
"""
TEST_BSS_ONLY_CPP = """int gOnlyBss;

int main() {
    gOnlyBss = 42;
    return gOnlyBss;
}
"""
TEST_HOSTED_CPP = """#include <cstdint>
#include <cstdio>
#include <vector>

struct Base {
    virtual ~Base() = default;
    virtual int value() const = 0;
};

struct Derived : Base {
    int val;
    explicit Derived(int v) : val(v) {}
    int value() const override { return val; }
};

constexpr int tri(int n) {
    int sum = 0;
    for (int i = 1; i <= n; ++i) {
        sum += i;
    }
    return sum;
}

int main() {
    std::vector<int> vals;
    vals.push_back(10);
    vals.push_back(20);
    Derived item(tri(6));
    Base* base = &item;
    Derived* cast = dynamic_cast<Derived*>(base);
    int bonus = (cast != nullptr) ? cast->value() : 0;
    std::printf("ok:%d\\n", vals[0] + vals[1] + bonus);
    return (vals[0] == 10 && vals[1] == 20 && bonus == 21) ? 0 : 1;
}
"""


@dataclass(frozen=True)
class CrossContext:
    """Paths required to cross-compile and link Centurion for VictoriOS."""

    ccc_bin: pathlib.Path
    repo_root: pathlib.Path
    vroot: pathlib.Path
    work_dir: pathlib.Path


@dataclass(frozen=True)
class NativeQemuConfig:
    """Staged image paths for one interactive native-ccc QEMU session."""

    repo_root: pathlib.Path
    esp_img: pathlib.Path
    disk_img: pathlib.Path
    ovmf_vars: pathlib.Path


def discover_centurion_sources(repo_root: pathlib.Path) -> tuple[pathlib.Path, ...]:
    """Return all Centurion compiler and runtime C++23 source paths in deterministic order."""
    compiler_dir = repo_root / "src" / "compiler"
    if not compiler_dir.is_dir():
        raise RuntimeError(f"Missing compiler source directory: {compiler_dir}")
    sources = sorted(compiler_dir.rglob("*.cpp"))
    if not sources:
        raise RuntimeError(f"No compiler sources found under: {compiler_dir}")
    runtime_src = repo_root / "runtime" / "cxxabi_runtime.cpp"
    if not runtime_src.is_file():
        raise RuntimeError(f"Missing runtime source: {runtime_src}")
    return (*sources, runtime_src)


def build_native_ccc_flags(repo_root: pathlib.Path, vroot: pathlib.Path) -> list[str]:
    """Return hosted x86_64-unknown-victorios flags for cross-compiling Centurion."""
    return [
        "--mode=hosted",
        "--target=x86_64-unknown-victorios",
        "-std=c++23",
        "-O2",
        "-mno-red-zone",
        "-fno-pie",
        "-fno-pic",
        "-ffunction-sections",
        "-fdata-sections",
        "-nostdlibinc",
        "-I",
        str(repo_root / "include"),
        "-isystem",
        str(repo_root / "stdlib"),
        "-isystem",
        str(vroot / "libc" / "include"),
    ]


def _validate_load_segment(data_len: int, seg: tuple[int, int, int, int, int]) -> tuple[int, int]:
    """Validate one PT_LOAD entry and return its 4096 B page-aligned virtual span."""
    p_flags, p_off, p_vaddr, p_filesz, p_memsz = seg
    if (p_flags & 2) != 0 and (p_flags & 1) != 0:
        raise RuntimeError(f"W^X violation on PT_LOAD flags={p_flags:#x}")
    if p_filesz > p_memsz:
        raise RuntimeError(f"PT_LOAD filesz {p_filesz:#x} exceeds memsz {p_memsz:#x}")
    if p_off > data_len or p_filesz > (data_len - p_off):
        raise RuntimeError(f"PT_LOAD range [{p_off:#x}, +{p_filesz:#x}) exceeds file size {data_len:#x}")
    if (p_off & 0xFFF) != (p_vaddr & 0xFFF):
        raise RuntimeError(f"PT_LOAD offset {p_off:#x} misaligned with vaddr {p_vaddr:#x}")
    start_page = p_vaddr & ~0xFFF
    end_page = (p_vaddr + p_memsz + 0xFFF) & ~0xFFF
    return start_page, end_page


def _parse_load_spans(data: bytes, name: str) -> list[tuple[int, int]]:
    """Extract and validate all non-empty PT_LOAD virtual page spans from ELF64 bytes."""
    phoff = struct.unpack_from("<Q", data, 32)[0]
    phentsize, phnum = struct.unpack_from("<HH", data, 54)
    if phentsize < 56 or phnum == 0:
        raise RuntimeError(f"Invalid program header table in {name}: {phentsize}/{phnum}")
    spans: list[tuple[int, int]] = []
    for idx in range(phnum):
        base = phoff + idx * phentsize
        if base + 56 > len(data):
            raise RuntimeError(f"Truncated program header {idx} in {name}")
        p_type, p_flags, p_off, p_va, _pa, p_fsz, p_msz = struct.unpack_from("<IIQQQQQ", data, base)
        if p_type == 1 and p_msz > 0:
            spans.append(_validate_load_segment(len(data), (p_flags, p_off, p_va, p_fsz, p_msz)))
    if not spans:
        raise RuntimeError(f"Missing PT_LOAD segments in {name}")
    return spans


def audit_static_elf_wx(elf_path: pathlib.Path, expected_type: int) -> None:
    """Verify ELF64 header, file bounds, strict W^X, and page-disjoint PT_LOAD segments."""
    data = elf_path.read_bytes()
    if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise RuntimeError(f"Invalid ELF64 header in {elf_path.name}")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != expected_type or e_machine != 62:
        raise RuntimeError(f"Unexpected ELF64 type/machine in {elf_path.name}: {e_type}/{e_machine}")
    spans = sorted(_parse_load_spans(data, elf_path.name))
    for (_, prev_end), (curr_start, _) in zip(spans, spans[1:]):
        if curr_start < prev_end:
            raise RuntimeError(f"Overlapping PT_LOAD virtual pages: {curr_start:#x} < {prev_end:#x}")


def audit_relocatable_elf(obj_path: pathlib.Path) -> None:
    """Verify one ELF64 ET_REL object has zero negative RSP red-zone accesses."""
    data = obj_path.read_bytes()
    if len(data) < 64 or data[:4] != b"\x7fELF":
        raise RuntimeError(f"Invalid ELF64 object: {obj_path.name}")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != 1 or e_machine != 62:
        raise RuntimeError(f"Unexpected ET_REL header in {obj_path.name}: {e_type}/{e_machine}")
    lver.audit_libc_object(obj_path, obj_path.name)


def _prepare_stage123(ctx: CrossContext) -> pathlib.Path:
    """Build fresh Stage 1 kernel, Stage 2 Ring-3 servers, and Stage 3 libc and loader."""
    plan = lver.libc_plan(ctx.vroot)
    lver.assemble_libc_stubs(ctx.vroot, ctx.work_dir, plan.asm_units)
    lver.compile_cxx_group("STATIC", ctx.ccc_bin, (ctx.vroot, ctx.repo_root / "stdlib", ctx.work_dir), plan.static_units)
    lver.compile_cxx_group("PIC", ctx.ccc_bin, (ctx.vroot, ctx.repo_root / "stdlib", ctx.work_dir), plan.pic_units)
    lver.compile_c_support_units(ctx.vroot, ctx.work_dir, plan.c_units)
    lver.build_archives(ctx.work_dir, plan.archives)
    lver.link_stage3_artefacts(ctx.work_dir, plan.links)
    lver.audit_libc_so_dynsym(ctx.work_dir / "libc.so")
    crt0_obj = ctx.work_dir / "crt0.o"
    if not crt0_obj.is_file():
        crt0_src = ctx.vroot / "libc" / "arch" / "x86_64" / "crt0.S"
        kver.run_checked(
            ["/usr/bin/clang", "--target=x86_64-unknown-none-elf", "-c", str(crt0_src), "-o", str(crt0_obj)],
            "assemble crt0.S",
        )
    units, links = rver.ring3_plan(ctx.vroot)
    k_objs = kver.compile_all_kernel_units(ctx.ccc_bin, ctx.vroot, ctx.work_dir)
    kernel_elf = kver.link_kernel_elf(ctx.vroot, ctx.work_dir, k_objs)
    rver.compile_ring3_units(ctx.ccc_bin, ctx.vroot, ctx.work_dir, units)
    elfs = rver.link_ring3_elfs(ctx.work_dir, links)
    boot_dir = rver.stage_combined_boot_dir(ctx.vroot, ctx.work_dir, kernel_elf, elfs)
    lver.build_stage3_ramdisk(ctx.vroot, ctx.work_dir, boot_dir)
    return boot_dir


def _compile_one_tu(
    ccc_bin: pathlib.Path, flags: list[str], src: pathlib.Path, obj: pathlib.Path
) -> tuple[str, pathlib.Path, float, int]:
    """Cross-compile one Centurion translation unit and audit red-zone safety."""
    cmd = [str(ccc_bin), *flags, "-c", str(src), "-o", str(obj)]
    rc, elapsed_s, rss_kb, stderr_txt = kver.run_measured(cmd, 120.0)
    if rc != 0 or not obj.is_file():
        raise RuntimeError(f"Cross-compile failed for {src.name} (rc={rc}):\n{stderr_txt}")
    lver.audit_libc_object(obj, obj.name)
    return src.name, obj, elapsed_s, rss_kb


def cross_compile_centurion(ctx: CrossContext, jobs: int) -> tuple[pathlib.Path, pathlib.Path]:
    """Cross-compile all Centurion TUs and link a stripped static native ccc.elf."""
    sources = discover_centurion_sources(ctx.repo_root)
    flags = build_native_ccc_flags(ctx.repo_root, ctx.vroot)
    obj_dir = ctx.work_dir / "ccc_objs"
    obj_dir.mkdir(parents=True, exist_ok=True)
    t0 = time.monotonic()
    objs: list[pathlib.Path] = []
    max_s = 0.0
    max_rss = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        futures = [
            pool.submit(_compile_one_tu, ctx.ccc_bin, flags, src, obj_dir / f"u{idx:03d}_{src.stem}.o")
            for idx, src in enumerate(sources)
        ]
        for fut in futures:
            _name, obj, elapsed_s, rss_kb = fut.result()
            objs.append(obj)
            max_s = max(max_s, elapsed_s)
            max_rss = max(max_rss, rss_kb)
    ccc_elf = ctx.work_dir / "ccc.elf"
    link_cmd = [
        "/usr/bin/ld.lld",
        "-z",
        "max-page-size=0x1000",
        "-z",
        "separate-code",
        "-z",
        "norelro",
        "--gc-sections",
        "-s",
        "-o",
        str(ccc_elf),
        str(ctx.work_dir / "crti.o"),
        str(ctx.work_dir / "crt0.o"),
        *[str(o) for o in objs],
        "--start-group",
        str(ctx.work_dir / "libc.a"),
        str(ctx.work_dir / "libm.a"),
        "--end-group",
        str(ctx.work_dir / "crtn.o"),
    ]
    kver.run_checked(link_cmd, "ld.lld ccc.elf")
    audit_static_elf_wx(ccc_elf, 2)
    wall_s = time.monotonic() - t0
    print(
        f"[PASS] Cross-compiled {len(objs)}/{len(sources)} TUs in {wall_s:.1f} s "
        f"(max_wall={max_s:.2f} s, max_rss={max_rss} kB, ccc.elf={ccc_elf.stat().st_size} B)"
    )
    return ccc_elf, objs[-1]


def _add_tar_bytes(archive: tarfile.TarFile, name: str, data: bytes, mode: int) -> None:
    """Append one in-memory regular file entry to a USTAR archive."""
    info = tarfile.TarInfo(name=name)
    info.size = len(data)
    info.mode = mode
    archive.addfile(info, io.BytesIO(data))


def _stage_native_images(ctx: CrossContext, boot_dir: pathlib.Path, ccc_elf: pathlib.Path) -> tuple[NativeQemuConfig, pathlib.Path]:
    """Create temporary ext2 disk and ESP images holding native ccc and C++23 sources."""
    stage_dir = ctx.work_dir / "qemu_stage"
    stage_dir.mkdir(parents=True, exist_ok=True)
    ext2_root = stage_dir / "ext2_root"
    shutil.copytree(ctx.repo_root / "stdlib", ext2_root / "stdlib")
    shutil.copytree(ctx.vroot / "libc" / "include", ext2_root / "libc_include")
    (ext2_root / "test_native.cpp").write_text(TEST_NATIVE_CPP, encoding="utf-8")
    (ext2_root / "test_bss.cpp").write_text(TEST_BSS_ONLY_CPP, encoding="utf-8")
    (ext2_root / "test_hosted.cpp").write_text(TEST_HOSTED_CPP, encoding="utf-8")

    disk_img = stage_dir / "victorios-disk.img"
    kver.run_checked(["/usr/bin/truncate", "-s", "16M", str(disk_img)], "truncate 16M ext2")
    kver.run_checked(
        ["/usr/sbin/mkfs.ext2", "-b", "1024", "-d", str(ext2_root), "-F", "-q", str(disk_img)],
        "mkfs.ext2 stage5",
    )

    ramdisk = stage_dir / "ramdisk.tar"
    skip = ("etc/init.sh", "etc/interactive", "etc/skip_selftests", "bin/ccc")
    buf = io.BytesIO()
    with tarfile.open(boot_dir / "ramdisk.tar", "r:*") as zin, tarfile.open(
        fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT, bufsize=512
    ) as zout:
        for member in zin.getmembers():
            if member.name.lstrip("./") in skip:
                continue
            payload = zin.extractfile(member) if member.isfile() else None
            zout.addfile(member, payload)
        _add_tar_bytes(zout, "etc/init.sh", INIT_SCRIPT, 0o755)
        _add_tar_bytes(zout, "etc/interactive", b"\n", 0o644)
        _add_tar_bytes(zout, "etc/skip_selftests", b"\n", 0o644)
        _add_tar_bytes(zout, "bin/ccc", ccc_elf.read_bytes(), 0o755)
    ramdisk.write_bytes(buf.getvalue())

    esp_img = stage_dir / "victorios-esp.img"
    ovmf_vars = stage_dir / "OVMF_VARS.fd"
    shutil.copyfile(boot_dir / "victorios-esp.img", esp_img)
    shutil.copyfile(OVMF_VARS_SRC, ovmf_vars)
    kver.run_checked(
        ["/usr/bin/mcopy", "-o", "-i", str(esp_img), str(ramdisk), "::/EFI/VICTORIOS/ramdisk.tar"],
        "mcopy stage5 ramdisk.tar",
    )
    return NativeQemuConfig(ctx.repo_root, esp_img, disk_img, ovmf_vars), ext2_root


def _read_until(proc: subprocess.Popen[bytes], marker: bytes, timeout_s: float) -> str:
    """Read QEMU serial stdout until marker appears or timeout expires."""
    assert proc.stdout is not None
    fd = proc.stdout.fileno()
    buf = bytearray()
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        ready, _, _ = select.select([fd], [], [], 0.05)
        if fd in ready:
            chunk = os.read(fd, 4096)
            if not chunk:
                break
            buf.extend(chunk)
            if marker in buf:
                return buf.decode("utf-8", errors="replace")
        elif proc.poll() is not None:
            break
    tail = buf[-1000:].decode("utf-8", errors="replace")
    raise RuntimeError(f"Timeout waiting for {marker!r}; tail={tail}")


def _run_shell_cmd(proc: subprocess.Popen[bytes], cmd: str, expect_rc: int, timeout_s: float) -> str:
    """Execute one command in the VictoriOS shell and assert its exact exit code."""
    assert proc.stdin is not None
    proc.stdin.write(f"{cmd}; echo __RC__=$?\n".encode("utf-8"))
    proc.stdin.flush()
    out = _read_until(proc, b"victorios# ", timeout_s)
    if re.search(rf"(?m)^__RC__={expect_rc}\r?$", out) is None:
        raise RuntimeError(f"Command {cmd!r} expected exact __RC__={expect_rc}, got:\n{out}")
    return out


def _build_qemu_cmd(cfg: NativeQemuConfig) -> list[str]:
    """Assemble the QEMU command line for the interactive native-ccc session."""
    return [
        "qemu-system-x86_64",
        "-machine",
        "q35",
        "-cpu",
        "Haswell",
        "-m",
        "512M",
        "-nographic",
        "-no-reboot",
        "-netdev",
        "user,id=net0",
        "-device",
        "e1000,netdev=net0",
        "-drive",
        f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
        "-drive",
        f"if=pflash,format=raw,file={cfg.ovmf_vars}",
        "-drive",
        f"format=raw,file={cfg.esp_img}",
        "-drive",
        f"if=none,id=disk0,format=raw,file={cfg.disk_img}",
        "-device",
        "ide-hd,drive=disk0,bus=ide.1",
        "-device",
        "isa-debug-exit,iobase=0xf4,iosize=0x04",
    ]


def _run_native_commands(proc: subprocess.Popen[bytes]) -> None:
    """Run freestanding and hosted C++23 compilations inside the booted VictoriOS shell."""
    _read_until(proc, b"victorios# ", 45.0)
    help_out = _run_shell_cmd(proc, "/bin/ccc --help", 0, 30.0)
    if "Usage: ccc" not in help_out:
        raise RuntimeError(f"Missing CLI usage banner:\n{help_out}")
    free_flags = "--target=x86_64-unknown-victorios -std=c++23 -O2 -ffreestanding -fno-exceptions -fno-rtti -mno-red-zone"
    _run_shell_cmd(proc, f"/bin/ccc {free_flags} -c /mnt/test_native.cpp -o /mnt/test_native.o", 0, 60.0)
    _run_shell_cmd(proc, f"/bin/ccc {free_flags} --emit-exe /mnt/test_native.cpp -o /tmp/test_native.elf", 0, 60.0)
    _run_shell_cmd(proc, "/tmp/test_native.elf", 42, 30.0)
    _run_shell_cmd(proc, f"/bin/ccc {free_flags} --emit-exe /mnt/test_bss.cpp -o /tmp/test_bss.elf", 0, 60.0)
    _run_shell_cmd(proc, "/tmp/test_bss.elf", 42, 30.0)
    hosted_cmd = (
        "/bin/ccc --mode=hosted --target=x86_64-unknown-victorios -std=c++23 -O2 "
        "-mno-red-zone -fno-pie -fno-pic -nostdlibinc "
        "-isystem /mnt/stdlib -isystem /mnt/libc_include "
        "-c /mnt/test_hosted.cpp -o /mnt/test_hosted.o"
    )
    t0 = time.monotonic()
    _run_shell_cmd(proc, hosted_cmd, 0, 180.0)
    print(f"[PASS] Native hosted <vector>+RTTI compile inside VictoriOS succeeded in {time.monotonic() - t0:.1f} s")


def _execute_in_qemu(cfg: NativeQemuConfig) -> None:
    """Boot VictoriOS in QEMU and execute native freestanding and hosted compilations."""
    proc = subprocess.Popen(
        _build_qemu_cmd(cfg),
        cwd=str(cfg.repo_root),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    try:
        _run_native_commands(proc)
        assert proc.stdin is not None
        proc.stdin.write(b"exit\n")
        proc.stdin.flush()
        proc.wait(timeout=20.0)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def _normalised_disasm(obj_path: pathlib.Path) -> str:
    """Return objdump -d output with the file path header line removed for parity checks."""
    text = kver.run_checked(["/usr/bin/objdump", "-d", "-M", "intel", str(obj_path)], f"objdump {obj_path.name}")
    lines = text.splitlines()
    return "\n".join(line for line in lines if "file format elf64-x86-64" not in line)


def _verify_disasm_parity(
    ctx: CrossContext, src_path: pathlib.Path, native_obj: pathlib.Path, hosted: bool
) -> None:
    """Compile one test source on the host and assert identical disassembly to VictoriOS output."""
    host_obj = ctx.work_dir / f"host_{native_obj.name}"
    if hosted:
        mode_flags = [
            "--mode=hosted",
            "-fno-pie",
            "-fno-pic",
            "-nostdlibinc",
            "-isystem",
            str(ctx.repo_root / "stdlib"),
            "-isystem",
            str(ctx.vroot / "libc" / "include"),
        ]
    else:
        mode_flags = ["-ffreestanding", "-fno-exceptions", "-fno-rtti"]
    cmd = [
        str(ctx.ccc_bin),
        "--target=x86_64-unknown-victorios",
        "-std=c++23",
        "-O2",
        "-mno-red-zone",
        *mode_flags,
        "-c",
        str(src_path),
        "-o",
        str(host_obj),
    ]
    kver.run_checked(cmd, f"host {src_path.name}")
    if _normalised_disasm(host_obj) != _normalised_disasm(native_obj):
        raise RuntimeError(f"Host vs native VictoriOS disassembly mismatch for {native_obj.name}")


def _link_and_audit_hosted(ctx: CrossContext, nat_hosted: pathlib.Path, cxxabi_obj: pathlib.Path) -> None:
    """Link the VictoriOS-compiled hosted object against libc.a and verify zero undefined symbols."""
    linked_elf = ctx.work_dir / "nat_test_hosted.elf"
    kver.run_checked(
        [
            "/usr/bin/ld.lld",
            "-z",
            "max-page-size=0x1000",
            "-z",
            "separate-code",
            "-z",
            "norelro",
            "--gc-sections",
            "-o",
            str(linked_elf),
            str(ctx.work_dir / "crti.o"),
            str(ctx.work_dir / "crt0.o"),
            str(nat_hosted),
            str(cxxabi_obj),
            "--start-group",
            str(ctx.work_dir / "libc.a"),
            str(ctx.work_dir / "libm.a"),
            "--end-group",
            str(ctx.work_dir / "crtn.o"),
        ],
        "link native test_hosted.o",
    )
    audit_static_elf_wx(linked_elf, 2)
    sym_out = kver.run_checked(["/usr/bin/nm", str(linked_elf)], "nm nat_test_hosted.elf")
    if re.search(r"(?m)\b[Tt]\s+main$", sym_out) is None:
        raise RuntimeError("Missing defined main symbol in unstripped nat_test_hosted.elf")
    undef_out = kver.run_checked(["/usr/bin/nm", "-u", str(linked_elf)], "nm -u nat_test_hosted.elf")
    if undef_out.strip():
        raise RuntimeError(f"Undefined symbols in linked native output:\n{undef_out}")


def _audit_extracted_outputs(
    ctx: CrossContext, disk_img: pathlib.Path, ext2_root: pathlib.Path, cxxabi_obj: pathlib.Path
) -> None:
    """Verify ext2 integrity, host-versus-native disassembly parity, and libc linking."""
    kver.run_checked(["/usr/sbin/e2fsck", "-fn", str(disk_img)], "e2fsck stage5")
    nat_free = ctx.work_dir / "nat_test_native.o"
    nat_hosted = ctx.work_dir / "nat_test_hosted.o"
    kver.run_checked(["/usr/sbin/debugfs", "-R", f"dump test_native.o {nat_free}", str(disk_img)], "dump native .o")
    kver.run_checked(["/usr/sbin/debugfs", "-R", f"dump test_hosted.o {nat_hosted}", str(disk_img)], "dump hosted .o")
    audit_relocatable_elf(nat_free)
    audit_relocatable_elf(nat_hosted)
    _verify_disasm_parity(ctx, ext2_root / "test_native.cpp", nat_free, False)
    _verify_disasm_parity(ctx, ext2_root / "test_hosted.cpp", nat_hosted, True)
    _link_and_audit_hosted(ctx, nat_hosted, cxxabi_obj)
    print(f"[PASS] Parity verified: test_native.o ({nat_free.stat().st_size} B), test_hosted.o ({nat_hosted.stat().st_size} B)")


def verify_native_ccc(ccc_bin: pathlib.Path, vroot: pathlib.Path, mode: str, jobs: int) -> None:
    """Run the full Stage 5 cross-compilation and optional QEMU execution pipeline."""
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="ccc_victorios_native_") as tmp:
        ctx = CrossContext(ccc_bin, repo_root, vroot, pathlib.Path(tmp))
        boot_dir = _prepare_stage123(ctx)
        ccc_elf, cxxabi_obj = cross_compile_centurion(ctx, jobs)
        if mode != "cross":
            cfg, ext2_root = _stage_native_images(ctx, boot_dir, ccc_elf)
            _execute_in_qemu(cfg)
            _audit_extracted_outputs(ctx, cfg.disk_img, ext2_root, cxxabi_obj)


def parse_args() -> argparse.Namespace:
    """Parse command-line options for the Stage 5 native compiler verifier."""
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description="Verify native Centurion hosting inside VictoriOS.")
    parser.add_argument("--ccc", type=pathlib.Path, default=repo_root / "build" / "ccc")
    parser.add_argument("--victorios", type=pathlib.Path, default=kver.default_vroot(repo_root.parent))
    parser.add_argument("--mode", choices=("all", "cross"), default="all")
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--require-victorios", action="store_true")
    return parser.parse_args()


def main() -> int:
    """Execute the read-only Stage 5 native VictoriOS hosting verifier."""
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
        print(f"[SKIP] Sibling VictoriOS tree unavailable at {vroot}; skipping native ccc gate.")
        return 0
    before = rver.sibling_state(vroot)
    try:
        verify_native_ccc(ccc_bin, vroot, args.mode, args.jobs)
    finally:
        if rver.sibling_state(vroot) != before:
            raise RuntimeError("Sibling VictoriOS tree changed during Stage 5 verification")
    print("[PASS] Sibling VictoriOS working tree remains unchanged.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
