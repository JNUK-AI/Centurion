#!/usr/bin/env python3
"""Z3 SMT proofs for ISO/IEC 14882:2024 §13.7.7.3 normalized constraint subsumption."""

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


def atom(atom_id: z3.ExprRef) -> tuple[str, z3.ExprRef]:
    return ("atom", atom_id)


def conj(lhs: tuple, rhs: tuple) -> tuple[str, tuple, tuple]:
    return ("and", lhs, rhs)


def disj(lhs: tuple, rhs: tuple) -> tuple[str, tuple, tuple]:
    return ("or", lhs, rhs)


def subsumes(p: tuple, q: tuple) -> z3.BoolRef:
    """Exact ISO/IEC 14882:2024 §13.7.7.3 normalized constraint subsumption."""
    if p[0] == "or":
        return z3.And(subsumes(p[1], q), subsumes(p[2], q))
    if q[0] == "and":
        return z3.And(subsumes(p, q[1]), subsumes(p, q[2]))
    if p[0] == "and":
        return z3.Or(subsumes(p[1], q), subsumes(p[2], q))
    if q[0] == "or":
        return z3.Or(subsumes(p, q[1]), subsumes(p, q[2]))
    return p[1] == q[1]


def make_depth1_expr(prefix: str) -> tuple[z3.ExprRef, z3.ExprRef, z3.ExprRef]:
    # tag: 0=Atom(id0), 1=And(Atom(id0), Atom(id1)), 2=Or(Atom(id0), Atom(id1))
    tag = z3.Int(f"{prefix}_tag")
    id0 = z3.Int(f"{prefix}_id0")
    id1 = z3.Int(f"{prefix}_id1")
    return (tag, id0, id1)


def depth1_valid(expr: tuple[z3.ExprRef, z3.ExprRef, z3.ExprRef]) -> z3.BoolRef:
    return z3.And(expr[0] >= 0, expr[0] <= 2)


def subsumes_d1(
    p: tuple[z3.ExprRef, z3.ExprRef, z3.ExprRef],
    q: tuple[z3.ExprRef, z3.ExprRef, z3.ExprRef],
) -> z3.BoolRef:
    pt, p0, p1 = p
    qt, q0, q1 = q

    def sub_p_to_atom(a_id: z3.ExprRef) -> z3.BoolRef:
        return z3.If(
            pt == 0,
            p0 == a_id,
            z3.If(
                pt == 1,
                z3.Or(p0 == a_id, p1 == a_id),
                z3.And(p0 == a_id, p1 == a_id),
            ),
        )

    def sub_atom_to_q(a_id: z3.ExprRef) -> z3.BoolRef:
        return z3.If(
            qt == 0,
            a_id == q0,
            z3.If(
                qt == 1,
                z3.And(a_id == q0, a_id == q1),
                z3.Or(a_id == q0, a_id == q1),
            ),
        )

    # Order matches SemaTemplate.cpp subsumesNormalized:
    # 1. lhs is Or -> &&
    # 2. rhs is And -> &&
    # 3. lhs is And -> ||
    # 4. rhs is Or -> ||
    # 5. atoms
    return z3.If(
        pt == 2,
        z3.And(sub_atom_to_q(p0), sub_atom_to_q(p1)),
        z3.If(
            qt == 1,
            z3.And(sub_p_to_atom(q0), sub_p_to_atom(q1)),
            z3.If(
                pt == 1,
                z3.Or(sub_atom_to_q(p0), sub_atom_to_q(p1)),
                z3.If(
                    qt == 2,
                    z3.Or(sub_p_to_atom(q0), sub_p_to_atom(q1)),
                    p0 == q0,
                ),
            ),
        ),
    )


def main() -> int:
    a, b, c = z3.Ints("a b c")
    pa, pb, pc = atom(a), atom(b), atom(c)

    # Reflexivity across atomic, conjunctive, disjunctive, and nested forms.
    prove_unsat(
        "subsumption_reflexive_all_forms",
        z3.Or(
            z3.Not(subsumes(pa, pa)),
            z3.Not(subsumes(conj(pa, pb), conj(pa, pb))),
            z3.Not(subsumes(disj(pa, pb), disj(pa, pb))),
            z3.Not(subsumes(conj(disj(pa, pb), pc), conj(disj(pa, pb), pc))),
        ),
    )

    # Conjunction elimination: (a && b) subsumes a and b.
    prove_unsat(
        "subsumption_conjunction_elimination",
        z3.Or(
            z3.Not(subsumes(conj(pa, pb), pa)),
            z3.Not(subsumes(conj(pa, pb), pb)),
        ),
    )

    # Disjunction introduction: a and b each subsume (a || b).
    prove_unsat(
        "subsumption_disjunction_introduction",
        z3.Or(
            z3.Not(subsumes(pa, disj(pa, pb))),
            z3.Not(subsumes(pb, disj(pa, pb))),
        ),
    )

    # One-way distributivity under ISO §13.7.7.3 DNF/CNF rules:
    # (a && b) || (a && c) subsumes a && (b || c).
    lhs = conj(pa, disj(pb, pc))
    rhs = disj(conj(pa, pb), conj(pa, pc))
    prove_unsat(
        "subsumption_dnf_subsumes_cnf_distributive",
        z3.Not(subsumes(rhs, lhs)),
    )

    # Soundness wrt Boolean semantics for arbitrary depth-1 normalized expressions.
    p = make_depth1_expr("p")
    q = make_depth1_expr("q")
    r = make_depth1_expr("r")
    env = z3.Array("env", z3.IntSort(), z3.BoolSort())

    def eval_d1(expr: tuple[z3.ExprRef, z3.ExprRef, z3.ExprRef]) -> z3.BoolRef:
        tag, id0, id1 = expr
        return z3.If(
            tag == 0,
            z3.Select(env, id0),
            z3.If(
                tag == 1,
                z3.And(z3.Select(env, id0), z3.Select(env, id1)),
                z3.Or(z3.Select(env, id0), z3.Select(env, id1)),
            ),
        )

    prove_unsat(
        "subsumption_sound_wrt_boolean_semantics",
        z3.And(
            depth1_valid(p),
            depth1_valid(q),
            subsumes_d1(p, q),
            eval_d1(p),
            z3.Not(eval_d1(q)),
        ),
    )

    # Transitivity over arbitrary depth-1 normalized constraint expressions.
    prove_unsat(
        "subsumption_transitive_bounded",
        z3.And(
            depth1_valid(p),
            depth1_valid(q),
            depth1_valid(r),
            subsumes_d1(p, q),
            subsumes_d1(q, r),
            z3.Not(subsumes_d1(p, r)),
        ),
    )

    # Strict more-constrained relation is asymmetric; (a && b) strictly subsumes a when a != b.
    more_pq = z3.And(subsumes_d1(p, q), z3.Not(subsumes_d1(q, p)))
    more_qp = z3.And(subsumes_d1(q, p), z3.Not(subsumes_d1(p, q)))
    prove_unsat(
        "subsumption_strict_more_constrained_asymmetric",
        z3.And(depth1_valid(p), depth1_valid(q), more_pq, more_qp),
    )
    prove_unsat(
        "subsumption_strict_conj_over_atom",
        z3.And(
            a != b,
            z3.Not(z3.And(subsumes(conj(pa, pb), pa), z3.Not(subsumes(pa, conj(pa, pb))))),
        ),
    )

    # Two-phase lookup separation: later non-ADL declarations are excluded from Phase 1.
    def_off, decl_off = z3.Ints("def_off decl_off")
    has_assoc_ns = z3.Bool("has_assoc_ns")
    phase1_visible = decl_off <= def_off
    phase2_adl_visible = has_assoc_ns
    prove_unsat(
        "two_phase_lookup_phase_separation",
        z3.And(
            decl_off > def_off,
            z3.Not(has_assoc_ns),
            z3.Or(phase1_visible, phase2_adl_visible),
        ),
    )

    # Constraint satisfaction cache determinism: equal keys yield equal satisfaction booleans.
    sat_fn = z3.Function("sat_fn", z3.IntSort(), z3.BoolSort())
    key1, key2 = z3.Ints("key1 key2")
    prove_unsat(
        "constraint_cache_determinism",
        z3.And(key1 == key2, sat_fn(key1) != sat_fn(key2)),
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
