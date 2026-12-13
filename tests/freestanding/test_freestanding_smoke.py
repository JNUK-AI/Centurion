#!/usr/bin/env python3
"""Freestanding kernel-mode (-mno-red-zone, -mcmodel=kernel) smoke test."""

from __future__ import annotations

import pathlib
import re
import subprocess
import sys
import tempfile


KERNEL_SOURCE = """\
extern "C" long kernel_add_pages(long base, long offset) {
    long aligned = base + offset;
    if (aligned < 0) {
        return 0;
    }
    return aligned;
}

extern "C" int kernel_entry(long magic) {
    long addr = kernel_add_pages(0x1000, 0x2000);
    if (magic == 0x2BADB002) {
        return addr >> 12;
    }
    return 1;
}
"""


def run_cmd(cmd: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, capture_output=True, text=True, check=False)


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: test_freestanding_smoke.py <posixcc_path>", file=sys.stderr)
        return 2

    posixcc = pathlib.Path(sys.argv[1])
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = pathlib.Path(tmp)
        ksrc = tmp_dir / "kernel_smoke.cpp"
        kobj = tmp_dir / "kernel_smoke.o"
        ksrc.write_text(KERNEL_SOURCE, encoding="utf-8")

        res = run_cmd([str(posixcc), "--mode=kernel", "--emit-obj", str(ksrc), "-o", str(kobj)])
        if res.returncode != 0:
            print(f"Kernel compile failed: {res.stderr}", file=sys.stderr)
            return 1

        sym_res = run_cmd(["readelf", "-s", str(kobj)])
        if sym_res.returncode != 0:
            print(f"readelf -s failed: {sym_res.stderr}", file=sys.stderr)
            return 1
        for expected in ("kernel_add_pages", "kernel_entry"):
            if expected not in sym_res.stdout:
                print(f"Missing kernel symbol '{expected}'", file=sys.stderr)
                return 1
        for forbidden in ("printf", "malloc", "__cxa_", "_Unwind_"):
            if forbidden in sym_res.stdout:
                print(f"Unexpected hosted runtime symbol '{forbidden}'", file=sys.stderr)
                return 1

        dis_res = run_cmd(["objdump", "-d", "-M", "intel", str(kobj)])
        if dis_res.returncode != 0 or "(bad)" in dis_res.stdout:
            print(f"objdump disassembly check failed:\n{dis_res.stdout}", file=sys.stderr)
            return 1
        if re.search(r"\[rsp\s*-", dis_res.stdout, re.IGNORECASE):
            print(f"Red-zone violation detected in disassembly:\n{dis_res.stdout}", file=sys.stderr)
            return 1

        print("[FREESTANDING PASS] kernel_smoke.o verified with readelf and objdump")

    return 0


if __name__ == "__main__":
    sys.exit(main())
