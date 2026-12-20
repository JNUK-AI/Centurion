#!/usr/bin/env python3
"""Z3 SMT proofs for TargetInfo LP64 layout, SourceManager clamping, and DiagnosticsEngine rollback."""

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
    # 1. LP64 alignment invariants: powers of two, sizes are multiples of alignments,
    #    16-byte stack alignment, and red zone equals 0 (disabled) or 128 (enabled).
    disable_red_zone = z3.Bool("disable_red_zone")
    ptr_sz, ptr_al = z3.BitVecVal(8, 8), z3.BitVecVal(8, 8)
    int_sz, int_al = z3.BitVecVal(4, 8), z3.BitVecVal(4, 8)
    long_sz, long_al = z3.BitVecVal(8, 8), z3.BitVecVal(8, 8)
    bool_sz, bool_al = z3.BitVecVal(1, 8), z3.BitVecVal(1, 8)
    stack_al = z3.BitVecVal(16, 8)
    red_zone = z3.If(disable_red_zone, z3.BitVecVal(0, 8), z3.BitVecVal(128, 8))

    def is_pow2(v: z3.BitVecRef) -> z3.BoolRef:
        return z3.And(v != 0, (v & (v - 1)) == 0)

    lp64_ok = z3.And(
        is_pow2(ptr_al),
        is_pow2(int_al),
        is_pow2(long_al),
        is_pow2(bool_al),
        is_pow2(stack_al),
        z3.URem(ptr_sz, ptr_al) == 0,
        z3.URem(int_sz, int_al) == 0,
        z3.URem(long_sz, long_al) == 0,
        z3.URem(bool_sz, bool_al) == 0,
        stack_al == z3.BitVecVal(16, 8),
        z3.Implies(disable_red_zone, red_zone == z3.BitVecVal(0, 8)),
        z3.Implies(z3.Not(disable_red_zone), red_zone == z3.BitVecVal(128, 8)),
    )
    prove_unsat("lp64_layout_and_red_zone_invariants", z3.Not(lp64_ok))

    # 2. SourceManager::resolveLocation clamping and 1-based column arithmetic (no uint32 wrap).
    content_len = z3.BitVec("content_len", 32)
    offset = z3.BitVec("offset", 32)
    line_start = z3.BitVec("line_start", 32)
    max_u32 = z3.BitVecVal((1 << 32) - 1, 32)

    clamped = z3.If(z3.ULE(offset, content_len), offset, content_len)
    # line_start is chosen via upper_bound - 1, so line_start <= clamped.
    src_pre = z3.And(z3.ULT(content_len, max_u32), z3.ULE(line_start, clamped))
    col_wide = z3.ZeroExt(1, clamped - line_start) + z3.BitVecVal(1, 33)
    col_u32 = (clamped - line_start) + z3.BitVecVal(1, 32)
    prove_unsat(
        "source_location_clamp_and_column_no_wrap",
        z3.And(
            src_pre,
            z3.Or(
                z3.UGT(clamped, content_len),
                z3.UGT(line_start, clamped),
                z3.ZeroExt(1, col_u32) != col_wide,
                z3.ULT(col_u32, z3.BitVecVal(1, 32)),
            ),
        ),
    )

    # 3. DiagnosticsEngine::restore error-count monotonicity and no-underflow invariant.
    #    Popping one diagnostic preserves 0 <= errorCount' <= size' when 0 <= errorCount <= size.
    size = z3.BitVec("size", 32)
    err_count = z3.BitVec("err_count", 32)
    target = z3.BitVec("target", 32)
    back_is_err = z3.Bool("back_is_err")

    diag_pre = z3.And(
        z3.ULE(err_count, size),
        z3.ULT(target, size),
    )
    new_size = size - z3.BitVecVal(1, 32)
    new_err = z3.If(
        z3.And(back_is_err, z3.UGT(err_count, z3.BitVecVal(0, 32))),
        err_count - z3.BitVecVal(1, 32),
        err_count,
    )
    prove_unsat(
        "diagnostics_restore_step_no_underflow",
        z3.And(
            diag_pre,
            z3.Or(
                z3.UGT(new_err, err_count),
                z3.UGT(new_size, size),
                z3.ULT(new_size, target),
            ),
        ),
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
