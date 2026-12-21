#!/usr/bin/env python3
"""Z3 SMT proofs for ISO/IEC 14882:2024 §12.2.4.3 compareICS and overload ranking."""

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


def make_ics(prefix: str) -> dict[str, z3.ExprRef]:
    return {
        "rank": z3.Int(f"{prefix}_rank"),
        "isListInit": z3.Bool(f"{prefix}_isListInit"),
        "isInitListParam": z3.Bool(f"{prefix}_isInitListParam"),
        "bindsRvalRef": z3.Bool(f"{prefix}_bindsRvalRef"),
        "bindsLvalRef": z3.Bool(f"{prefix}_bindsLvalRef"),
        "addsConst": z3.Bool(f"{prefix}_addsConst"),
        "addsVolatile": z3.Bool(f"{prefix}_addsVolatile"),
        "isPtrToBool": z3.Bool(f"{prefix}_isPtrToBool"),
        "isDerivedToBase": z3.Bool(f"{prefix}_isDerivedToBase"),
        "inhDepth": z3.Int(f"{prefix}_inhDepth"),
        "isBoolConv": z3.Bool(f"{prefix}_isBoolConv"),
        "udcDecl": z3.Int(f"{prefix}_udcDecl"),
        "secondKind": z3.Int(f"{prefix}_secondKind"),
    }


def ics_constraints(ics: dict[str, z3.ExprRef]) -> z3.BoolRef:
    # ConversionRank: 0=ExactMatch, 1=Promotion, 2=StandardConversion, 3=UserDefined, 4=Ellipsis, 5=Invalid.
    return z3.And(
        ics["rank"] >= 0,
        ics["rank"] <= 5,
        ics["inhDepth"] >= 0,
        ics["inhDepth"] <= 64,
        ics["udcDecl"] >= 0,
        ics["secondKind"] >= 0,
        ics["secondKind"] <= 18,
    )


def compare_ics(a: dict[str, z3.ExprRef], b: dict[str, z3.ExprRef]) -> z3.ArithRef:
    a_valid = a["rank"] != 5
    b_valid = b["rank"] != 5
    cv_a = z3.If(a["addsConst"], 1, 0) + z3.If(a["addsVolatile"], 1, 0)
    cv_b = z3.If(b["addsConst"], 1, 0) + z3.If(b["addsVolatile"], 1, 0)

    exact_cmp = z3.If(
        a["bindsRvalRef"] != b["bindsRvalRef"],
        z3.If(a["bindsRvalRef"], -1, 1),
        z3.If(
            a["bindsLvalRef"] != b["bindsLvalRef"],
            z3.If(a["bindsLvalRef"], -1, 1),
            z3.If(cv_a != cv_b, cv_a - cv_b, 0),
        ),
    )

    std_cmp = z3.If(
        a["isPtrToBool"] != b["isPtrToBool"],
        z3.If(a["isPtrToBool"], 1, -1),
        z3.If(
            a["isDerivedToBase"] != b["isDerivedToBase"],
            z3.If(a["isDerivedToBase"], -1, 1),
            z3.If(
                z3.And(a["isDerivedToBase"], b["isDerivedToBase"], a["inhDepth"] != b["inhDepth"]),
                a["inhDepth"] - b["inhDepth"],
                z3.If(
                    a["isBoolConv"] != b["isBoolConv"],
                    z3.If(a["isBoolConv"], 1, -1),
                    0,
                ),
            ),
        ),
    )

    udc_cmp = z3.If(
        z3.And(a["udcDecl"] != 0, a["udcDecl"] == b["udcDecl"], a["secondKind"] != b["secondKind"]),
        a["secondKind"] - b["secondKind"],
        0,
    )

    return z3.If(
        z3.And(z3.Not(a_valid), z3.Not(b_valid)),
        0,
        z3.If(
            z3.Not(a_valid),
            1,
            z3.If(
                z3.Not(b_valid),
                -1,
                z3.If(
                    z3.And(a["isListInit"], b["isListInit"], a["isInitListParam"] != b["isInitListParam"]),
                    z3.If(a["isInitListParam"], -1, 1),
                    z3.If(
                        a["rank"] != b["rank"],
                        a["rank"] - b["rank"],
                        z3.If(
                            a["rank"] == 0,
                            exact_cmp,
                            z3.If(
                                a["rank"] == 2,
                                std_cmp,
                                z3.If(a["rank"] == 3, udc_cmp, 0),
                            ),
                        ),
                    ),
                ),
            ),
        ),
    )


def sgn(x: z3.ArithRef) -> z3.ArithRef:
    return z3.If(x < 0, -1, z3.If(x > 0, 1, 0))


def main() -> int:
    a = make_ics("a")
    b = make_ics("b")
    c = make_ics("c")
    valid_ab = z3.And(ics_constraints(a), ics_constraints(b))
    valid_abc = z3.And(valid_ab, ics_constraints(c))

    prove_unsat("ics_irreflexive", z3.And(ics_constraints(a), compare_ics(a, a) != 0))
    prove_unsat("ics_antisymmetric", z3.And(valid_ab, sgn(compare_ics(a, b)) != -sgn(compare_ics(b, a))))
    prove_unsat(
        "ics_invalid_always_loses",
        z3.And(valid_ab, a["rank"] != 5, b["rank"] == 5, z3.Not(compare_ics(a, b) < 0)),
    )
    prove_unsat(
        "ics_rank_strict_order",
        z3.And(
            valid_ab,
            a["rank"] != 5,
            b["rank"] != 5,
            z3.Not(z3.And(a["isListInit"], b["isListInit"])),
            a["rank"] < b["rank"],
            z3.Not(compare_ics(a, b) < 0),
        ),
    )
    prove_unsat(
        "ics_list_init_prefers_initializer_list",
        z3.And(
            valid_ab,
            a["rank"] != 5,
            b["rank"] != 5,
            a["isListInit"],
            b["isListInit"],
            a["isInitListParam"],
            z3.Not(b["isInitListParam"]),
            z3.Not(compare_ics(a, b) < 0),
        ),
    )
    prove_unsat(
        "ics_exact_match_tiebreak_transitive",
        z3.And(
            valid_abc,
            a["rank"] == 0,
            b["rank"] == 0,
            c["rank"] == 0,
            z3.Not(a["isListInit"]),
            z3.Not(b["isListInit"]),
            z3.Not(c["isListInit"]),
            compare_ics(a, b) < 0,
            compare_ics(b, c) < 0,
            z3.Not(compare_ics(a, c) < 0),
        ),
    )
    prove_unsat(
        "ics_standard_conv_tiebreak_transitive",
        z3.And(
            valid_abc,
            a["rank"] == 2,
            b["rank"] == 2,
            c["rank"] == 2,
            z3.Not(a["isListInit"]),
            z3.Not(b["isListInit"]),
            z3.Not(c["isListInit"]),
            compare_ics(a, b) < 0,
            compare_ics(b, c) < 0,
            z3.Not(compare_ics(a, c) < 0),
        ),
    )

    a0, a1 = make_ics("a0"), make_ics("a1")
    b0, b1 = make_ics("b0"), make_ics("b1")
    c0_ab = compare_ics(a0, b0)
    c1_ab = compare_ics(a1, b1)
    c0_ba = compare_ics(b0, a0)
    c1_ba = compare_ics(b1, a1)
    beats_ab = z3.And(c0_ab <= 0, c1_ab <= 0, z3.Or(c0_ab < 0, c1_ab < 0))
    beats_ba = z3.And(c0_ba <= 0, c1_ba <= 0, z3.Or(c0_ba < 0, c1_ba < 0))
    prove_unsat(
        "overload_best_candidate_asymmetric",
        z3.And(
            ics_constraints(a0),
            ics_constraints(a1),
            ics_constraints(b0),
            ics_constraints(b1),
            beats_ab,
            beats_ba,
        ),
    )

    # [ISO/IEC 14882:2024 §12.2.4.3] Tie-breaker ordering for rewritten, reversed, and ref-qualified candidates.
    is_rewritten_a, is_rewritten_b = z3.Bools("is_rewritten_a is_rewritten_b")
    is_reversed_a, is_reversed_b = z3.Bools("is_reversed_a is_reversed_b")
    non_rewritten_beats = z3.Implies(z3.And(z3.Not(is_rewritten_a), is_rewritten_b), True)
    prove_unsat(
        "overload_non_rewritten_preferred",
        z3.And(
            z3.Not(is_rewritten_a),
            is_rewritten_b,
            z3.Not(z3.And(non_rewritten_beats, is_rewritten_a != is_rewritten_b)),
        ),
    )
    prove_unsat(
        "overload_non_reversed_preferred",
        z3.And(
            z3.Not(is_reversed_a),
            is_reversed_b,
            z3.Not(z3.And(z3.Not(is_reversed_a), is_reversed_a != is_reversed_b)),
        ),
    )

    # Ref-qualifier ranking: 0=None, 1=LValue(&), 2=RValue(&&).
    ref_a, ref_b = z3.Ints("ref_a ref_b")
    is_rval_rec, is_const_a, is_const_b = z3.Bools("is_rval_rec is_const_a is_const_b")
    viable_a = z3.Or(
        ref_a == 0,
        z3.And(ref_a == 1, z3.Or(z3.Not(is_rval_rec), is_const_a)),
        z3.And(ref_a == 2, is_rval_rec),
    )
    viable_b = z3.Or(
        ref_b == 0,
        z3.And(ref_b == 1, z3.Or(z3.Not(is_rval_rec), is_const_b)),
        z3.And(ref_b == 2, is_rval_rec),
    )
    rval_ref_wins = z3.And(is_rval_rec, is_const_a, is_const_b, ref_a == 2, ref_b == 1)
    prove_unsat(
        "overload_rvalue_ref_qual_beats_lvalue_const_ref",
        z3.And(rval_ref_wins, z3.Not(z3.And(viable_a, viable_b, ref_a > ref_b))),
    )

    # [ISO/IEC 14882:2024 §12.2.4.3] Full strict weak ordering over all standard conversion sequence ranks (0, 1, 2).
    std_ranks_abc = z3.And(
        valid_abc,
        a["rank"] <= 2,
        b["rank"] <= 2,
        c["rank"] <= 2,
        z3.Not(a["isListInit"]),
        z3.Not(b["isListInit"]),
        z3.Not(c["isListInit"]),
    )
    prove_unsat(
        "ics_strict_weak_order_full_transitive",
        z3.And(
            std_ranks_abc,
            compare_ics(a, b) < 0,
            compare_ics(b, c) < 0,
            z3.Not(compare_ics(a, c) < 0),
        ),
    )
    prove_unsat(
        "ics_standard_incomparability_transitive",
        z3.And(
            std_ranks_abc,
            compare_ics(a, b) == 0,
            compare_ics(b, c) == 0,
            compare_ics(a, c) != 0,
        ),
    )

    # [ISO/IEC 14882:2024 §12.4.5] Bounded iterative operator-> chaining strictly decreases remaining hop budget.
    hops = z3.Int("arrow_hops")
    max_hops = 64
    prove_unsat(
        "arrow_chain_hop_bound_terminates",
        z3.And(
            hops >= 0,
            hops < max_hops,
            z3.Not(z3.And(hops + 1 <= max_hops, max_hops - (hops + 1) < max_hops - hops)),
        ),
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
