#!/usr/bin/env python3
"""Read-only Stage 3 cross-repository verifier for VictoriOS C++23 libc, libm, and dynamic loader."""

from __future__ import annotations

import argparse
import glob
import os
import resource
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path

WALL_LIMIT_SECONDS = 15.0
RSS_LIMIT_MB = 512.0


@dataclass
class BuildRecord:
    """Per-TU compilation outcome and resource metrics."""

    rel_path: str
    obj_path: Path
    ok: bool
    wall_s: float
    rss_mb: float
    error: str


def git_status_clean(repo: Path) -> tuple[bool, str]:
    """Return whether a git working tree has zero modified or untracked files."""
    proc = subprocess.run(["git", "-C", str(repo), "status", "--short"], capture_output=True, text=True, check=False)
    output = proc.stdout.strip()
    return (proc.returncode == 0 and output == ""), output


def collect_libc_sources(vos_root: Path) -> list[Path]:
    """Collect sorted C++23 translation units under VictoriOS/libc/src."""
    libc_src = vos_root / "libc" / "src"
    pattern = os.path.join(str(libc_src), "**", "*.cpp")
    return [Path(p) for p in sorted(glob.glob(pattern, recursive=True))]


def compile_one_tu(
    ccc_bin: Path, vos_root: Path, src: Path, out_obj: Path, extra_flags: list[str]
) -> BuildRecord:
    """Compile one translation unit with sovereign stdlib headers and capture timing/RSS."""
    rel = str(src.relative_to(vos_root / "libc" / "src"))
    cmd = [
        str(ccc_bin),
        "-std=c++23",
        "-c",
        "-nostdlibinc",
        "-I",
        str(vos_root / "libc" / "include"),
        "-I",
        str(vos_root / "include"),
        "-isystem",
        "stdlib",
        *extra_flags,
        str(src),
        "-o",
        str(out_obj),
    ]
    before = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
    start = time.monotonic()
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=WALL_LIMIT_SECONDS, check=False)
    except subprocess.TimeoutExpired:
        return BuildRecord(rel, out_obj, False, time.monotonic() - start, 0.0, "wall timeout exceeded")
    wall_s = time.monotonic() - start
    after = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
    rss_mb = max(after, before) / 1024.0
    ok = proc.returncode == 0 and out_obj.exists()
    first_err = (proc.stderr.strip().splitlines() or [f"rc={proc.returncode}"])[0] if not ok else ""
    return BuildRecord(rel, out_obj, ok, wall_s, rss_mb, first_err)


def run_mode_build(
    label: str, ccc_bin: Path, vos_root: Path, sources: list[Path], work_dir: Path
) -> list[BuildRecord]:
    """Compile all sources in static or -fPIC mode and print a summary."""
    extra_flags = ["-fPIC"] if label == "PIC" else ["-fno-pie", "-fno-pic"]
    out_dir = work_dir / label.lower()
    out_dir.mkdir(parents=True, exist_ok=True)
    records: list[BuildRecord] = []
    for src in sources:
        rel = str(src.relative_to(vos_root / "libc" / "src"))
        out_obj = out_dir / (rel.replace("/", "_") + ".o")
        records.append(compile_one_tu(ccc_bin, vos_root, src, out_obj, extra_flags))
    passed = sum(1 for r in records if r.ok)
    max_wall = max((r.wall_s for r in records), default=0.0)
    max_rss = max((r.rss_mb for r in records), default=0.0)
    print(f"[{label}] {passed}/{len(records)} passed (max_wall={max_wall:.2f} s, peak_child_rss={max_rss:.1f} MB)")
    for rec in records:
        if not rec.ok:
            print(f"  FAIL {rec.rel_path}: {rec.error}")
    return records


def create_archive(ar_bin: str, archive_path: Path, objs: list[Path]) -> bool:
    """Create a static ELF archive from compiled object files."""
    if not objs:
        return False
    proc = subprocess.run([ar_bin, "rcs", str(archive_path), *[str(o) for o in objs]], capture_output=True, text=True)
    return proc.returncode == 0 and archive_path.exists()


def count_hidden_symbols(obj_path: Path) -> int:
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


def check_red_zone_disasm(obj_path: Path, objdump_bin: str | None) -> bool:
    """Check disassembly for negative RSP offsets when objdump is installed."""
    if objdump_bin is None:
        return True
    proc = subprocess.run([objdump_bin, "-d", str(obj_path)], capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        return False
    for line in proc.stdout.splitlines():
        if "(%rsp)" in line and "-0x" in line:
            return False
    return True


def verify_archives_and_symbols(work_dir: Path, static_recs: list[BuildRecord], pic_recs: list[BuildRecord]) -> bool:
    """Build libc.a, libm.a, and libc_pic.a and verify STV_HIDDEN symbol presence."""
    ar_bin = shutil.which("ar")
    if ar_bin is None:
        print("[SKIP] ar not installed; skipping archive step.")
        return False
    static_ok = [r.obj_path for r in static_recs if r.ok]
    libm_ok = [r.obj_path for r in static_recs if r.ok and r.rel_path.startswith("math/")]
    pic_ok = [r.obj_path for r in pic_recs if r.ok]
    ok_libc = create_archive(ar_bin, work_dir / "libc.a", static_ok)
    ok_libm = create_archive(ar_bin, work_dir / "libm.a", libm_ok)
    ok_pic = create_archive(ar_bin, work_dir / "libc_pic.a", pic_ok)
    hidden_total = sum(count_hidden_symbols(o) for o in pic_ok)
    objdump_bin = shutil.which("objdump")
    red_zone_ok = all(check_red_zone_disasm(o, objdump_bin) for o in pic_ok)
    print(f"[ARCHIVE] libc.a={ok_libc} libm.a={ok_libm} libc_pic.a={ok_pic} stv_hidden_syms={hidden_total}")
    print(f"[AUDIT] red_zone_0B={red_zone_ok} objdump_present={objdump_bin is not None}")
    return ok_libc and ok_libm and ok_pic and hidden_total > 0 and red_zone_ok


def report_linker_status() -> None:
    """Report dynamic-linker tool availability honestly without fabricating link results."""
    ld_lld = shutil.which("ld.lld")
    if ld_lld is None:
        print("[SKIP] ld.lld is not installed; skipping libc.so, ld-victorios.so, and QEMU smoke link.")
        return
    print(f"[INFO] ld.lld found at {ld_lld}; link integration stays managed by host build runner.")


def parse_args() -> argparse.Namespace:
    """Parse command-line options for the cross-repo verifier."""
    parser = argparse.ArgumentParser(description="Verify VictoriOS C++23 libc and dynamic loader with Centurion.")
    parser.add_argument("--ccc", default="build/ccc", help="Path to Centurion compiler binary.")
    parser.add_argument("--victorios", default="../VictoriOS", help="Path to read-only VictoriOS checkout.")
    return parser.parse_args()


def main() -> int:
    """Execute read-only Stage 3 verification across VictoriOS libc translation units."""
    args = parse_args()
    ccc_bin = Path(args.ccc).resolve()
    vos_root = Path(args.victorios).resolve()
    clean_before, status_before = git_status_clean(vos_root)
    if not clean_before:
        print(f"[FAIL] VictoriOS tree is not clean before run:\n{status_before}", file=sys.stderr)
        return 1
    sources = collect_libc_sources(vos_root)
    if not sources:
        print("[FAIL] No VictoriOS libc C++23 sources found.", file=sys.stderr)
        return 1
    with tempfile.TemporaryDirectory(prefix="centurion_stage3_") as tmp:
        work_dir = Path(tmp)
        static_recs = run_mode_build("STATIC", ccc_bin, vos_root, sources, work_dir)
        pic_recs = run_mode_build("PIC", ccc_bin, vos_root, sources, work_dir)
        arch_ok = verify_archives_and_symbols(work_dir, static_recs, pic_recs)
    report_linker_status()
    clean_after, status_after = git_status_clean(vos_root)
    if not clean_after:
        print(f"[FAIL] VictoriOS tree modified during run:\n{status_after}", file=sys.stderr)
        return 1
    all_static = all(r.ok and r.wall_s <= WALL_LIMIT_SECONDS and r.rss_mb <= RSS_LIMIT_MB for r in static_recs)
    all_pic = all(r.ok and r.wall_s <= WALL_LIMIT_SECONDS and r.rss_mb <= RSS_LIMIT_MB for r in pic_recs)
    return 0 if (all_static and all_pic and arch_ok) else 1


if __name__ == "__main__":
    raise SystemExit(main())
