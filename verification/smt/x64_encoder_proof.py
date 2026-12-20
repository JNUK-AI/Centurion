#!/usr/bin/env python3
"""Z3 SMT proofs for x86-64 REX, ModR/M, register split, and displacement mode encoding."""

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
    # 1. REX prefix byte 0100 W R X B round-trips (w, r, x, b) uniquely.
    w, r, x, b = z3.Bools("w r x b")
    rex = (
        z3.BitVecVal(0x40, 8)
        | z3.If(w, z3.BitVecVal(0x08, 8), z3.BitVecVal(0, 8))
        | z3.If(r, z3.BitVecVal(0x04, 8), z3.BitVecVal(0, 8))
        | z3.If(x, z3.BitVecVal(0x02, 8), z3.BitVecVal(0, 8))
        | z3.If(b, z3.BitVecVal(0x01, 8), z3.BitVecVal(0, 8))
    )
    prove_unsat(
        "rex_prefix_bijective_and_tag",
        z3.Or(
            (rex & z3.BitVecVal(0xF0, 8)) != z3.BitVecVal(0x40, 8),
            (((rex & z3.BitVecVal(0x08, 8)) != 0) != w),
            (((rex & z3.BitVecVal(0x04, 8)) != 0) != r),
            (((rex & z3.BitVecVal(0x02, 8)) != 0) != x),
            (((rex & z3.BitVecVal(0x01, 8)) != 0) != b),
        ),
    )

    # 2. ModR/M byte packs and unpacks (mod, reg, rm) losslessly.
    mod = z3.BitVec("mod", 8)
    reg = z3.BitVec("reg", 8)
    rm = z3.BitVec("rm", 8)
    modrm = ((mod & 3) << 6) | ((reg & 7) << 3) | (rm & 7)
    prove_unsat(
        "modrm_pack_unpack_lossless",
        z3.And(
            z3.ULE(mod, 3),
            z3.ULE(reg, 7),
            z3.ULE(rm, 7),
            z3.Or(
                z3.LShR(modrm, 6) != mod,
                (z3.LShR(modrm, 3) & 7) != reg,
                (modrm & 7) != rm,
            ),
        ),
    )

    # 3. Register split (regCode, isExt) reconstructs every 4-bit GPR/XMM index 0..15.
    ridx = z3.BitVec("ridx", 8)
    code3 = ridx & z3.BitVecVal(0x07, 8)
    is_ext = z3.UGE(ridx, z3.BitVecVal(8, 8))
    rebuilt = code3 | z3.If(is_ext, z3.BitVecVal(8, 8), z3.BitVecVal(0, 8))
    prove_unsat(
        "register_code_and_rex_bit_roundtrip",
        z3.And(z3.ULE(ridx, 15), rebuilt != ridx),
    )

    # 4. needsByteRex selects exactly SPL(4), BPL(5), SIL(6), DIL(7).
    needs_byte_rex = z3.And(z3.UGE(ridx, 4), z3.ULE(ridx, 7))
    prove_unsat(
        "needs_byte_rex_exact_set",
        z3.And(
            z3.ULE(ridx, 15),
            needs_byte_rex != z3.Or(ridx == 4, ridx == 5, ridx == 6, ridx == 7),
        ),
    )

    # 5. emitMemModRM displacement mode selection partitions all 64-bit displacements.
    disp = z3.BitVec("disp", 64)
    base3 = z3.BitVec("base3", 8)
    is_m0 = z3.And(disp == 0, base3 != 5)
    is_m1 = z3.And(z3.Not(is_m0), disp >= -128, disp <= 127)
    is_m2 = z3.And(z3.Not(is_m0), z3.Not(is_m1))
    prove_unsat(
        "mem_modrm_disp_mode_partition",
        z3.And(
            z3.ULE(base3, 7),
            z3.Or(
                z3.Not(z3.Or(is_m0, is_m1, is_m2)),
                z3.And(is_m0, is_m1),
                z3.And(is_m0, is_m2),
                z3.And(is_m1, is_m2),
                z3.And(base3 == 5, is_m0),
            ),
        ),
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
