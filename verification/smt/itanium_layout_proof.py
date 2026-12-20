#!/usr/bin/env python3
"""Z3 SMT proofs for Itanium C++ ABI §2.4/§2.5 alignment and struct layout invariants."""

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


def align_up(offset: z3.BitVecRef, align: z3.BitVecRef) -> z3.BitVecRef:
    mask = align - 1
    return (offset + mask) & ~mask


def is_pow2(v: z3.BitVecRef) -> z3.BoolRef:
    return z3.And(v != 0, (v & (v - 1)) == 0)


def main() -> int:
    offset = z3.BitVec("offset", 64)
    align = z3.BitVec("align", 64)
    pre = z3.And(
        is_pow2(align),
        z3.ULE(align, 4096),
        z3.ULE(offset, z3.BitVecVal(1 << 40, 64)),
    )
    aligned = align_up(offset, align)

    prove_unsat(
        "itanium_alignup_monotone_aligned_minimal",
        z3.And(
            pre,
            z3.Or(
                z3.ULT(aligned, offset),
                z3.URem(aligned, align) != 0,
                z3.UGE(aligned, offset + align),
            ),
        ),
    )

    # Sequential field placement yields disjoint non-overlapping subobjects.
    sz0, al0, sz1, al1 = z3.BitVecs("sz0 al0 sz1 al1", 64)
    is_poly = z3.Bool("is_poly")
    base_off = z3.If(is_poly, z3.BitVecVal(8, 64), z3.BitVecVal(0, 64))
    max_align = z3.If(
        is_poly,
        z3.If(z3.UGT(al0, 8), al0, z3.BitVecVal(8, 64)),
        al0,
    )
    max_align = z3.If(z3.UGT(al1, max_align), al1, max_align)

    field_pre = z3.And(
        is_pow2(al0),
        is_pow2(al1),
        z3.ULE(al0, 4096),
        z3.ULE(al1, 4096),
        z3.ULE(sz0, 1 << 20),
        z3.ULE(sz1, 1 << 20),
    )
    off0 = align_up(base_off, al0)
    end0 = off0 + sz0
    off1 = align_up(end0, al1)
    end1 = off1 + sz1
    raw_sz = z3.If(end1 == 0, z3.BitVecVal(1, 64), end1)
    final_sz = align_up(raw_sz, max_align)

    prove_unsat(
        "itanium_layout_disjoint_poly_empty_aligned",
        z3.And(
            field_pre,
            z3.Or(
                z3.ULT(off0, base_off),
                z3.ULT(off1, end0),
                z3.And(is_poly, z3.ULT(final_sz, 8)),
                z3.ULT(final_sz, 1),
                z3.URem(final_sz, max_align) != 0,
            ),
        ),
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
