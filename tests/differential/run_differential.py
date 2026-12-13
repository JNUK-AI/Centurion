#!/usr/bin/env python3
"""Differential oracle test suite comparing posixcc against clang++ and g++."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile


CASES: list[tuple[str, str]] = [
    ("const_return", "int main() { return 42; }\n"),
    ("precedence_neg", "int main() { return (10 + 5 * 4 - 6) / 3 + (-2); }\n"),
    ("signed_div_mod", "int main() { int a = -29 / 4; int b = 37 % 5; return (a + 20) * 10 + b; }\n"),
    ("bitwise_shifts", "int main() { int x = ((0x35 & 0x0F) | 0x40) ^ 0x12; return ((x << 1) >> 2) + (~(-5)); }\n"),
    ("cmp_logic", "int main() { int a = 7; int b = 9; bool ok = (a < b) == (!(b <= a)); if (ok) { return 19; } return 1; }\n"),
    ("locals_scoping", "int main() { int x = 10; { int x = 25; x = x + 5; } return x + 11; }\n"),
    ("if_else_nested", "int pick(int v) { if (v < 0) { return 1; } else if (v < 10) { return 22; } else { return 33; } }\nint main() { return pick(5) + pick(12); }\n"),
    ("six_arg_sysv", "int sum6(int a, int b, int c, int d, int e, int f) { return a + b*2 + c*3 + d*4 + e*5 + f*6; }\nint main() { return sum6(1, 2, 3, 4, 5, 6); }\n"),
    ("recursion_fact_fib", "int fact(int n) { if (n <= 1) { return 1; } return n * fact(n - 1); }\nint fib(int n) { if (n <= 1) { return n; } return fib(n - 1) + fib(n - 2); }\nint main() { return fact(5) + fib(10); }\n"),
    ("long_64bit", "long mul64(long a, long b) { return (a * b) >> 32; }\nint main() { return mul64(0x20000000, 0x20); }\n"),
    (
        "loops_break_continue",
        "int main() {\n"
        "  int acc = 0;\n"
        "  for (int i = 0; i < 12; ++i) {\n"
        "    if (i == 3 || i == 5) { continue; }\n"
        "    if (i == 9) { break; }\n"
        "    acc = acc + i;\n"
        "  }\n"
        "  int n = 4;\n"
        "  while (n > 0) { acc = acc + n; --n; }\n"
        "  return acc;\n"
        "}\n",
    ),
    (
        "short_circuit_ternary",
        "int bump(int* p) { *p = *p + 50; return 1; }\n"
        "int main() {\n"
        "  int side = 7;\n"
        "  bool a = (false && bump(&side) != 0);\n"
        "  bool b = (true || bump(&side) != 0);\n"
        "  int res = a ? 100 : (b ? side + 11 : 2);\n"
        "  return res;\n"
        "}\n",
    ),
    (
        "pointers_structs_methods",
        "struct Pair {\n"
        "  int x;\n"
        "  int y;\n"
        "  Pair(int a, int b) : x(a), y(b) {}\n"
        "  int weighted() const { return x * 3 + y * 5; }\n"
        "};\n"
        "int main() {\n"
        "  Pair p(4, 9);\n"
        "  int arr[4] = { 2, 5, 8, 11 };\n"
        "  int* ptr = arr;\n"
        "  return p.weighted() + *(ptr + 2) + static_cast<int>(sizeof(Pair));\n"
        "}\n",
    ),
    (
        "unsigned_arith_cmp",
        "int main() {\n"
        "  unsigned int a = 0xFFFFFFFCU;\n"
        "  unsigned int b = 2U;\n"
        "  unsigned int q = a / b;\n"
        "  unsigned int r = a % 7U;\n"
        "  unsigned int s = a >> 28;\n"
        "  bool high = (a > 100U);\n"
        "  unsigned long big = 0x8000000000000004UL;\n"
        "  unsigned long half = big >> 60;\n"
        "  return static_cast<int>((q & 0x0FU) + r + s + (high ? 10U : 0U) + static_cast<unsigned int>(half));\n"
        "}\n",
    ),
    (
        "globals_rodata_data_bss",
        "constexpr unsigned int kSeed = 13U;\n"
        "unsigned int gState = 5U;\n"
        "unsigned long gZeroBuf[3];\n"
        "unsigned char read_tag() {\n"
        "  const char* msg = \"PosixOS\";\n"
        "  return static_cast<unsigned char>(msg[2]);\n"
        "}\n"
        "int main() {\n"
        "  gState = gState + kSeed;\n"
        "  gZeroBuf[1] = 21UL;\n"
        "  return static_cast<int>(gState + static_cast<unsigned int>(gZeroBuf[1]) + static_cast<unsigned int>(read_tag()));\n"
        "}\n",
    ),
]

STDLIB_CASES: list[tuple[str, str]] = [
    (
        "stdlib_headers",
        "#include <cstdint>\n"
        "#include <cstddef>\n"
        "#include <type_traits>\n"
        "#include <bit>\n"
        "#include <span>\n"
        "static_assert(sizeof(std::uint64_t) == 8);\n"
        "static_assert(std::is_same_v<std::remove_const_t<const std::uint32_t>, std::uint32_t>);\n"
        "static_assert(std::endian::native == std::endian::little);\n"
        "int main() {\n"
        "  std::uint32_t arr[4] = { 10U, 20U, 30U, 40U };\n"
        "  std::span<std::uint32_t> sp(arr, 4);\n"
        "  std::uint32_t sum = 0U;\n"
        "  for (std::size_t i = 0; i < sp.size(); ++i) { sum += sp[i]; }\n"
        "  int bits = std::popcount(0xB5U) + std::countr_zero(8U);\n"
        "  int p2 = std::has_single_bit(16U) ? static_cast<int>(std::bit_ceil(19U)) : 0;\n"
        "  std::uint32_t rot = std::rotl(0x12345678U, 4) & 0x0FU;\n"
        "  return static_cast<int>(sum) + bits + p2 + static_cast<int>(rot);\n"
        "}\n",
    ),
]


def run_cmd(cmd: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, capture_output=True, text=True, check=False)


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: run_differential.py <posixcc_path>", file=sys.stderr)
        return 2

    posixcc = pathlib.Path(sys.argv[1])
    if not posixcc.exists():
        print(f"posixcc binary not found: {posixcc}", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = pathlib.Path(tmp)

        stdlib_dir = pathlib.Path(__file__).resolve().parents[2] / "stdlib"

        # 1. Compare executable outputs across posixcc, clang++, and g++.
        all_cases: list[tuple[str, str, list[str], list[str]]] = [
            (name, src, [], []) for name, src in CASES
        ] + [
            (
                name,
                src,
                ["-I", str(stdlib_dir)],
                ["-nostdinc++", "-I", str(stdlib_dir)],
            )
            for name, src in STDLIB_CASES
        ]

        for name, src, posix_flags, host_flags in all_cases:
            src_path = tmp_dir / f"{name}.cpp"
            src_path.write_text(src, encoding="utf-8")

            p_exe = tmp_dir / f"{name}.posix"
            c_exe = tmp_dir / f"{name}.clang"
            g_exe = tmp_dir / f"{name}.gcc"

            for tool_cmd in (
                [str(posixcc), "--mode=hosted", "--emit-exe", *posix_flags, str(src_path), "-o", str(p_exe)],
                ["/usr/bin/clang++", "-std=c++23", *host_flags, str(src_path), "-o", str(c_exe)],
                ["/usr/bin/g++", "-std=c++23", *host_flags, str(src_path), "-o", str(g_exe)],
            ):
                res = run_cmd(tool_cmd)
                if res.returncode != 0:
                    print(f"[{name}] compile failed ({tool_cmd[0]}): {res.stderr}", file=sys.stderr)
                    return 1

            p_rc = run_cmd([str(p_exe)]).returncode
            c_rc = run_cmd([str(c_exe)]).returncode
            g_rc = run_cmd([str(g_exe)]).returncode

            if not (p_rc == c_rc == g_rc):
                print(
                    f"[{name}] differential mismatch: posixcc={p_rc}, clang++={c_rc}, g++={g_rc}",
                    file=sys.stderr,
                )
                return 1
            print(f"[ORACLE PASS] {name}: exit={p_rc} (posixcc == clang++ == g++)")

        # 2. Audit ET_REL object, Itanium mangling, objdump disassembly, and cross-linking.
        lib_src = tmp_dir / "abi_lib.cpp"
        lib_src.write_text(
            "int add(int a, int b) { return a + b; }\n"
            "long sum6(long a, long b, long c, long d, long e, long f) {\n"
            "  return a + b + c + d + e + f;\n"
            "}\n",
            encoding="utf-8",
        )
        lib_obj = tmp_dir / "abi_lib.o"
        comp = run_cmd([str(posixcc), "--mode=hosted", "--emit-obj", str(lib_src), "-o", str(lib_obj)])
        if comp.returncode != 0:
            print(f"ET_REL compile failed: {comp.stderr}", file=sys.stderr)
            return 1

        readelf_res = run_cmd(["readelf", "-h", "-s", str(lib_obj)])
        if readelf_res.returncode != 0:
            print(f"readelf failed: {readelf_res.stderr}", file=sys.stderr)
            return 1
        for expected in ("ELF64", "REL (Relocatable file)", "Advanced Micro Devices X86-64", "_Z3addii", "_Z4sum6llllll"):
            if expected not in readelf_res.stdout:
                print(f"readelf missing '{expected}' in {lib_obj}", file=sys.stderr)
                return 1

        objdump_res = run_cmd(["objdump", "-d", "-M", "intel", str(lib_obj)])
        if objdump_res.returncode != 0 or "(bad)" in objdump_res.stdout:
            print(f"objdump disassembly check failed:\n{objdump_res.stdout}", file=sys.stderr)
            return 1

        harness_src = tmp_dir / "abi_harness.cpp"
        harness_src.write_text(
            "int add(int a, int b);\n"
            "long sum6(long a, long b, long c, long d, long e, long f);\n"
            "int main() {\n"
            "  return (add(17, 25) == 42 && sum6(1, 2, 3, 4, 5, 6) == 21) ? 0 : 1;\n"
            "}\n",
            encoding="utf-8",
        )
        linked_exe = tmp_dir / "abi_linked"
        link_res = run_cmd(["/usr/bin/clang++", "-std=c++23", str(harness_src), str(lib_obj), "-o", str(linked_exe)])
        if link_res.returncode != 0:
            print(f"Cross-link with clang++ failed: {link_res.stderr}", file=sys.stderr)
            return 1
        exec_res = run_cmd([str(linked_exe)])
        if exec_res.returncode != 0:
            print(f"Cross-linked ABI binary returned {exec_res.returncode}", file=sys.stderr)
            return 1
        print("[ORACLE PASS] ET_REL readelf + objdump + clang++ SysV/Itanium cross-link")

        # 3. Verify posixcc CLI negative argument & diagnostic paths.
        if run_cmd([str(posixcc)]).returncode != 2:
            print("Expected exit code 2 for missing input argument", file=sys.stderr)
            return 1
        if run_cmd([str(posixcc), "--bad-flag"]).returncode != 2:
            print("Expected exit code 2 for unknown CLI option", file=sys.stderr)
            return 1
        bad_src = tmp_dir / "bad_diag.cpp"
        bad_src.write_text("int main() { return nope; }\n", encoding="utf-8")
        if run_cmd([str(posixcc), str(bad_src), "-o", str(tmp_dir / "bad.out")]).returncode != 1:
            print("Expected exit code 1 for semantic diagnostic failure", file=sys.stderr)
            return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
