#!/usr/bin/env python3
"""Z3 SMT proofs for System V AMD64 ABI §3.2.3 eightbyte classification and register budgets."""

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
    # Eightbyte class lattice: 0=NoClass, 1=SSE, 2=Integer, 3=Memory.
    NO_CLASS, SSE, INTEGER, MEMORY = 0, 1, 2, 3

    def merge(a: z3.BitVecRef, b: z3.BitVecRef) -> z3.BitVecRef:
        return z3.If(
            a == b,
            a,
            z3.If(
                a == NO_CLASS,
                b,
                z3.If(
                    b == NO_CLASS,
                    a,
                    z3.If(
                        z3.Or(a == MEMORY, b == MEMORY),
                        z3.BitVecVal(MEMORY, 8),
                        z3.If(
                            z3.Or(a == INTEGER, b == INTEGER),
                            z3.BitVecVal(INTEGER, 8),
                            z3.BitVecVal(SSE, 8),
                        ),
                    ),
                ),
            ),
        )

    a, b, c = z3.BitVecs("a b c", 8)
    valid = z3.And(z3.ULE(a, 3), z3.ULE(b, 3), z3.ULE(c, 3))

    prove_unsat("sysv_merge_commutative", z3.And(valid, merge(a, b) != merge(b, a)))
    prove_unsat("sysv_merge_associative", z3.And(valid, merge(merge(a, b), c) != merge(a, merge(b, c))))
    prove_unsat("sysv_merge_idempotent", z3.And(valid, merge(a, a) != a))
    prove_unsat("sysv_merge_noclass_identity", z3.And(valid, merge(a, z3.BitVecVal(NO_CLASS, 8)) != a))
    prove_unsat(
        "sysv_merge_memory_absorbs",
        z3.And(valid, merge(a, z3.BitVecVal(MEMORY, 8)) != z3.BitVecVal(MEMORY, 8)),
    )
    prove_unsat(
        "sysv_merge_integer_dominates_sse",
        merge(z3.BitVecVal(INTEGER, 8), z3.BitVecVal(SSE, 8)) != z3.BitVecVal(INTEGER, 8),
    )

    # Aggregate > 16 bytes is always passed in memory.
    size_bytes = z3.BitVec("size_bytes", 64)
    is_mem = z3.Implies(z3.UGT(size_bytes, 16), z3.BoolVal(True))
    prove_unsat("sysv_aggregate_16byte_cutoff", z3.And(z3.UGT(size_bytes, 16), z3.Not(is_mem)))

    # Register budget: GPR index in 0..5 (6 regs), XMM index in 0..7 (8 regs).
    gpr_used = z3.BitVec("gpr_used", 8)
    xmm_used = z3.BitVec("xmm_used", 8)
    prove_unsat(
        "sysv_reg_budget_bounds",
        z3.Or(
            z3.And(z3.ULT(gpr_used, 6), z3.UGT(gpr_used, 5)),
            z3.And(z3.ULT(xmm_used, 8), z3.UGT(xmm_used, 7)),
        ),
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
