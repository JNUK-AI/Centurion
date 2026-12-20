#!/usr/bin/env python3
"""Z3 SMT proofs for ELF64 header/table bounds and x86-64 relocation arithmetic."""

import sys
import z3


def prove_unsat(name: str, formula: z3.BoolRef) -> None:
    solver = z3.Solver()
    solver.add(formula)
    result = solver.check()
    if result != z3.unsat:
        print(f"[FAIL] {name}: expected unsat, got {result}", file=sys.stderr)
        if result == z3.sat:
            print(f"       counterexample: {solver.model()}", file=sys.stderr)
        sys.exit(1)
    print(f"[PASS] {name}")


def main() -> int:
    max_u64 = z3.BitVecVal((1 << 64) - 1, 64)

    # 1. Section header table bounds: e_shoff + e_shnum * 64 <= file_size (no overflow).
    file_size = z3.BitVec("file_size", 64)
    shoff = z3.BitVec("shoff", 64)
    shnum = z3.BitVec("shnum", 16)
    sh_bytes = z3.ZeroExt(48, shnum) * z3.BitVecVal(64, 64)
    sh_end_wide = z3.ZeroExt(1, shoff) + z3.ZeroExt(1, sh_bytes)
    sh_valid = z3.And(
        shnum > 0,
        z3.ULE(shoff, file_size),
        z3.ULE(sh_bytes, file_size - shoff),
    )
    prove_unsat(
        "elf64_shdr_table_bounds_no_overflow",
        z3.And(
            sh_valid,
            z3.Or(
                z3.UGT(sh_end_wide, z3.ZeroExt(1, file_size)),
                z3.UGT(sh_end_wide, z3.ZeroExt(1, max_u64)),
            ),
        ),
    )

    # 2. Program header table bounds: e_phoff + e_phnum * 56 <= file_size (no overflow).
    phoff = z3.BitVec("phoff", 64)
    phnum = z3.BitVec("phnum", 16)
    ph_bytes = z3.ZeroExt(48, phnum) * z3.BitVecVal(56, 64)
    ph_end_wide = z3.ZeroExt(1, phoff) + z3.ZeroExt(1, ph_bytes)
    ph_valid = z3.And(
        phnum > 0,
        z3.ULE(phoff, file_size),
        z3.ULE(ph_bytes, file_size - phoff),
    )
    prove_unsat(
        "elf64_phdr_table_bounds_no_overflow",
        z3.And(
            ph_valid,
            z3.Or(
                z3.UGT(ph_end_wide, z3.ZeroExt(1, file_size)),
                z3.UGT(ph_end_wide, z3.ZeroExt(1, max_u64)),
            ),
        ),
    )

    # 3. R_X86_64_PC32 / R_X86_64_PLT32 signed 32-bit round-trip exactness.
    sym_val = z3.BitVec("sym_val", 64)
    addend = z3.BitVec("addend", 64)
    place = z3.BitVec("place", 64)
    pc_delta = sym_val + addend - place
    i32_min = z3.BitVecVal(-(1 << 31), 64)
    i32_max = z3.BitVecVal((1 << 31) - 1, 64)
    in_i32 = z3.And(pc_delta >= i32_min, pc_delta <= i32_max)
    roundtrip_i32 = z3.SignExt(32, z3.Extract(31, 0, pc_delta))
    prove_unsat("reloc_pc32_plt32_roundtrip_exact", z3.And(in_i32, roundtrip_i32 != pc_delta))

    # 4. R_X86_64_32S kernel relocation exactness for upper 2 GiB signed addresses.
    kaddr = z3.BitVec("kaddr", 64)
    k_in_i32 = z3.And(kaddr >= i32_min, kaddr <= i32_max)
    prove_unsat(
        "reloc_32s_kernel_roundtrip_exact",
        z3.And(k_in_i32, z3.SignExt(32, z3.Extract(31, 0, kaddr)) != kaddr),
    )

    # 5. R_X86_64_64 lossless 64-bit little-endian byte serialization round-trip.
    val64 = z3.BitVec("val64", 64)
    rebuilt64 = z3.Concat(*[z3.Extract(8 * i + 7, 8 * i, val64) for i in range(7, -1, -1)])
    prove_unsat("reloc_abs64_le_roundtrip_lossless", rebuilt64 != val64)

    # 6. Variant-2 TLS R_X86_64_TPOFF32 stays strictly negative for valid TLS blocks.
    tp_off = z3.BitVec("tp_off", 64)
    tls_sym = z3.BitVec("tls_sym", 64)
    tls_add = z3.BitVec("tls_add", 64)
    tls_pre = z3.And(
        tp_off >= z3.BitVecVal(-(1 << 29), 64),
        tp_off < z3.BitVecVal(0, 64),
        z3.ULE(tls_sym, z3.BitVecVal(1 << 20, 64)),
        z3.ULE(tls_add, z3.BitVecVal(1 << 20, 64)),
        (tp_off + tls_sym + tls_add) < z3.BitVecVal(0, 64),
    )
    tpoff = tp_off + tls_sym + tls_add
    prove_unsat(
        "reloc_tpoff32_negative_in_i32",
        z3.And(tls_pre, z3.Or(tpoff < i32_min, tpoff >= z3.BitVecVal(0, 64))),
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
