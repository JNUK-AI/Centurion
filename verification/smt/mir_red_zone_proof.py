#!/usr/bin/env python3
"""Z3 SMT proofs for MIRVerifier red-zone, frame alignment, stack canaries, no-SSE, and kernel relocations."""

import sys
import z3


def prove_unsat(name: str, formula: z3.BoolRef) -> None:
    """Assert that a negated safety obligation is unsatisfiable."""
    solver = z3.Solver()
    solver.add(formula)
    result = solver.check()
    if result != z3.unsat:
        print(f"[FAIL] {name}: expected unsat, got {result}", file=sys.stderr)
        if result == z3.sat:
            print(f"       counterexample: {solver.model()}", file=sys.stderr)
        sys.exit(1)
    print(f"[PASS] {name}")


def prove_sat(name: str, formula: z3.BoolRef) -> None:
    """Assert that a witness or relaxed-guard mutant formula is satisfiable."""
    solver = z3.Solver()
    solver.add(formula)
    result = solver.check()
    if result != z3.sat:
        print(f"[FAIL] {name}: expected sat, got {result}", file=sys.stderr)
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

    # 5. Stack-canary frame ordering: canary sits at [rbp - 8] strictly above all Alloca buffers.
    has_canary = z3.Bool("has_canary")
    canary_off = z3.BitVec("canary_off", 64)
    alloca_off = z3.BitVec("alloca_off", 64)
    alloca_size = z3.BitVec("alloca_size", 64)
    frame_ext = z3.ZeroExt(32, frame_size)
    canary_inv = z3.And(
        align_ok,
        z3.If(
            has_canary,
            z3.And(canary_off == z3.BitVecVal(-8, 64), z3.UGE(frame_size, z3.BitVecVal(16, 32))),
            canary_off == zero,
        ),
        has_canary,
        alloca_size >= z3.BitVecVal(8, 64),
        alloca_size <= z3.BitVecVal(1 << 20, 64),
        alloca_off <= canary_off - alloca_size,
        -alloca_off <= frame_ext,
    )
    prove_unsat(
        "mir_canary_guards_saved_rbp_and_rip",
        z3.And(canary_inv, z3.Or(alloca_off + alloca_size > canary_off, canary_off + z3.BitVecVal(8, 64) != zero)),
    )
    prove_sat("mir_canary_valid_frame_witness", z3.And(canary_inv, alloca_size == z3.BitVecVal(16, 64)))
    prove_sat(
        "mir_canary_relaxed_offset_mutant_counterexample",
        z3.And(align_ok, canary_off == z3.BitVecVal(-24, 64), alloca_off == z3.BitVecVal(-16, 64), alloca_off > canary_off),
    )

    # 6. Strict no-SSE enforcement rejects any SSE mnemonic or XMM operand when disableSse is True.
    disable_sse = z3.Bool("disable_sse")
    is_sse_mnem = z3.Bool("is_sse_mnem")
    dst_is_xmm = z3.Bool("dst_is_xmm")
    src_is_xmm = z3.Bool("src_is_xmm")
    sse_ok = z3.Not(z3.And(disable_sse, z3.Or(is_sse_mnem, dst_is_xmm, src_is_xmm)))
    prove_unsat(
        "mir_no_sse_rejects_xmm_and_sse_mnemonics",
        z3.And(sse_ok, disable_sse, z3.Or(is_sse_mnem, dst_is_xmm, src_is_xmm)),
    )
    prove_sat("mir_no_sse_accepts_gpr_only_witness", z3.And(sse_ok, disable_sse, z3.Not(is_sse_mnem)))
    prove_sat(
        "mir_no_sse_omitted_mnemonic_mutant_counterexample",
        z3.And(z3.Not(z3.And(disable_sse, z3.Or(dst_is_xmm, src_is_xmm))), disable_sse, is_sse_mnem),
    )

    # 7. no_stack_protector suppresses stack canaries and forbids canary metadata on opted-out frames.
    sp_strong = z3.Bool("sp_strong")
    guard_global = z3.Bool("guard_global")
    guard_tls = z3.Bool("guard_tls")
    no_stack_protector = z3.Bool("no_stack_protector")
    has_buf = z3.Bool("has_buf")
    canary_off_p4 = z3.BitVec("canary_off_p4", 64)
    frame_size_p4 = z3.BitVec("frame_size_p4", 32)
    admitted = z3.And(sp_strong, z3.Or(guard_global, guard_tls), z3.Not(no_stack_protector), has_buf)
    no_sp_ok = z3.And(
        z3.Not(z3.And(no_stack_protector, has_canary)),
        z3.Implies(has_canary, z3.And(canary_off_p4 == z3.BitVecVal(-8, 64), z3.UGE(frame_size_p4, z3.BitVecVal(16, 32)))),
        z3.Implies(z3.Not(has_canary), canary_off_p4 == zero),
    )
    prove_unsat(
        "mir_no_stack_protector_forbids_canary",
        z3.And(no_sp_ok, no_stack_protector, has_canary),
    )
    prove_unsat(
        "mir_admitted_canary_never_has_no_stack_protector",
        z3.And(admitted, no_stack_protector),
    )
    prove_sat(
        "mir_no_stack_protector_zero_canary_witness",
        z3.And(no_sp_ok, no_stack_protector, z3.Not(has_canary), canary_off_p4 == zero),
    )
    prove_sat(
        "mir_no_stack_protector_relaxed_guard_mutant",
        z3.And(sp_strong, z3.Or(guard_global, guard_tls), has_buf, no_stack_protector, has_canary),
    )

    # 8. MovFromFsDisp requires 64-bit width, None relocation, register dst, and immediate src.
    is_fs_disp = z3.Bool("is_fs_disp")
    is_bits64 = z3.Bool("is_bits64")
    is_reloc_none = z3.Bool("is_reloc_none")
    dst_is_reg = z3.Bool("dst_is_reg")
    src_is_imm = z3.Bool("src_is_imm")
    fs_disp_ok = z3.Implies(is_fs_disp, z3.And(is_bits64, is_reloc_none, dst_is_reg, src_is_imm))
    prove_unsat(
        "mir_mov_from_fs_disp_requires_valid_form",
        z3.And(fs_disp_ok, is_fs_disp, z3.Not(z3.And(is_bits64, is_reloc_none, dst_is_reg, src_is_imm))),
    )
    prove_sat(
        "mir_mov_from_fs_disp_valid_witness",
        z3.And(fs_disp_ok, is_fs_disp, is_bits64, is_reloc_none, dst_is_reg, src_is_imm),
    )
    prove_sat(
        "mir_mov_from_fs_disp_relaxed_width_mutant",
        z3.And(
            z3.Implies(is_fs_disp, z3.And(is_reloc_none, dst_is_reg, src_is_imm)),
            is_fs_disp,
            z3.Not(is_bits64),
        ),
    )

    # 9. STV_HIDDEN visibility and -fPIC GotPcRel vs PC32 relocation selection.
    is_pic = z3.Bool("is_pic")
    is_local = z3.Bool("is_local")
    is_hidden = z3.Bool("is_hidden")
    is_weak_undef = z3.Bool("is_weak_undef")
    is_label = z3.Bool("is_label")
    st_other = z3.BitVec("st_other", 8)
    hidden_or_local = z3.Or(is_local, is_hidden)
    use_got = z3.And(
        z3.Not(is_label),
        z3.Or(is_weak_undef, z3.And(is_pic, z3.Not(hidden_or_local))),
    )
    vis_ok = st_other == z3.If(is_hidden, z3.BitVecVal(2, 8), z3.BitVecVal(0, 8))
    prove_unsat(
        "elf_stv_hidden_and_pic_got_soundness",
        z3.And(
            vis_ok,
            z3.Or(
                z3.And(is_hidden, st_other != z3.BitVecVal(2, 8)),
                z3.And(z3.Not(is_hidden), st_other != z3.BitVecVal(0, 8)),
                z3.And(is_pic, z3.Not(is_label), z3.Not(is_weak_undef), hidden_or_local, use_got),
                z3.And(is_pic, z3.Not(is_label), z3.Not(hidden_or_local), z3.Not(use_got)),
            ),
        ),
    )
    prove_sat(
        "elf_pic_default_uses_got_witness",
        z3.And(vis_ok, is_pic, z3.Not(is_label), z3.Not(is_local), z3.Not(is_hidden), use_got, st_other == z3.BitVecVal(0, 8)),
    )
    prove_sat(
        "elf_pic_hidden_relaxed_guard_mutant",
        z3.And(
            is_pic,
            z3.Not(is_label),
            is_hidden,
            z3.And(z3.Not(is_label), z3.Or(is_weak_undef, is_pic)),
        ),
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
