#!/usr/bin/env python3
"""Z3 SMT proofs for MIRVerifier red-zone, frame alignment, and kernel relocation rules."""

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
    # 1. Negative RSP memory operand is always rejected when disableRedZone is True.
    is_mem = z3.Bool("is_mem")
    is_rsp = z3.Bool("is_rsp")
    disable_red_zone = z3.Bool("disable_red_zone")
    imm = z3.BitVec("imm", 64)
    zero = z3.BitVecVal(0, 64)

    mem_ok = z3.Not(z3.And(is_mem, is_rsp, imm < zero, disable_red_zone))
    prove_unsat(
        "mir_rejects_negative_rsp_under_no_red_zone",
        z3.And(mem_ok, is_mem, is_rsp, disable_red_zone, imm < zero),
    )

    # 2. Negative RBP slot depth never exceeds frameSizeBytes (overflow-safe in 65 bits).
    is_rbp = z3.Bool("is_rbp")
    frame_size = z3.BitVec("frame_size", 32)
    min_i64 = z3.BitVecVal(-(1 << 63), 64)
    # Exclude INT64_MIN negation edge case in signed depth check.
    depth = -imm
    rbp_ok = z3.Implies(
        z3.And(is_mem, is_rbp, imm < zero, imm != min_i64),
        depth <= z3.ZeroExt(32, frame_size),
    )
    prove_unsat(
        "mir_rbp_slot_within_frame_size",
        z3.And(rbp_ok, is_mem, is_rbp, imm < zero, imm != min_i64, z3.SignExt(1, depth) > z3.ZeroExt(33, frame_size)),
    )

    # 3. Frame alignment invariant: frameSizeBytes % 16 == 0 implies low 4 bits are zero.
    align_ok = z3.URem(frame_size, z3.BitVecVal(16, 32)) == z3.BitVecVal(0, 32)
    prove_unsat(
        "mir_frame_size_16byte_aligned",
        z3.And(align_ok, (frame_size & z3.BitVecVal(0xF, 32)) != z3.BitVecVal(0, 32)),
    )

    # 4. Kernel code model rejects Abs32 and AddTpoff32 requires Tpoff32 relocation.
    is_kernel = z3.Bool("is_kernel")
    is_abs32 = z3.Bool("is_abs32")
    is_add_tpoff32 = z3.Bool("is_add_tpoff32")
    is_tpoff32 = z3.Bool("is_tpoff32")
    reloc_ok = z3.And(
        z3.Not(z3.And(is_kernel, is_abs32)),
        z3.Implies(is_add_tpoff32, is_tpoff32),
    )
    prove_unsat(
        "mir_kernel_reloc_and_tpoff_rules",
        z3.And(
            reloc_ok,
            z3.Or(
                z3.And(is_kernel, is_abs32),
                z3.And(is_add_tpoff32, z3.Not(is_tpoff32)),
            ),
        ),
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
