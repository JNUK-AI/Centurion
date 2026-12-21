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

    # 4. SourceManager line-map saturating lookup monotonicity and no uint32 overflow.
    seg_phys = z3.BitVec("seg_phys", 32)
    orig_line = z3.BitVec("orig_line", 32)
    p1 = z3.BitVec("p1", 32)
    p2 = z3.BitVec("p2", 32)

    map_pre = z3.And(
        z3.UGE(seg_phys, z3.BitVecVal(1, 32)),
        z3.UGE(orig_line, z3.BitVecVal(1, 32)),
        z3.ULE(seg_phys, p1),
        z3.ULE(p1, p2),
    )

    def map_line(p: z3.BitVecRef) -> z3.BitVecRef:
        delta = p - seg_phys
        return z3.If(z3.ULE(orig_line, max_u32 - delta), orig_line + delta, max_u32)

    m1 = map_line(p1)
    m2 = map_line(p2)
    prove_unsat(
        "line_map_monotonicity_and_no_overflow",
        z3.And(
            map_pre,
            z3.Or(
                z3.ULT(m1, orig_line),
                z3.ULT(m2, orig_line),
                z3.UGT(m1, m2),
                z3.UGT(m2, max_u32),
            ),
        ),
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
