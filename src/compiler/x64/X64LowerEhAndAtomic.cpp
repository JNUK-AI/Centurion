/**
 * @file X64LowerEhAndAtomic.cpp
 * @brief x86-64 lowering for dynamic_cast, EH landing pads, varargs, and atomic ops.
 */
#include "X64MachineInternal.hpp"

#include <string>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Lower SSA VaStart into a 24-byte SysV __va_list_tag struct.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerVaStart(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    // [SysV AMD64 ABI §3.5.7] Initialise 24-byte struct __va_list_tag at [vaListAddr].
    const X64Operand rax = X64Operand::makeReg(X64Register::RAX);
    const X64Operand rcx = X64Operand::makeReg(X64Register::RCX);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rcx, loadValue(ctx, inst.operands[0]));
    emitOp(
        ctx, X64Mnemonic::Mov, X64Width::Bits32, rax, X64Operand::makeImm(static_cast<int64_t>(ctx.fixedIntRegs * 8u)));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits32, X64Operand::makeMem(X64Register::RCX, 0), rax);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits32, rax,
        X64Operand::makeImm(static_cast<int64_t>(48u + ctx.fixedFpRegs * 16u)));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits32, X64Operand::makeMem(X64Register::RCX, 4), rax);
    emitOp(ctx, X64Mnemonic::Lea, X64Width::Bits64, rax,
        X64Operand::makeMem(X64Register::RBP, 16 + static_cast<int32_t>(ctx.fixedStackBytes)));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::RCX, 8), rax);
    emitOp(ctx, X64Mnemonic::Lea, X64Width::Bits64, rax, X64Operand::makeMem(X64Register::RBP, ctx.rsaRbpOffset));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::RCX, 16), rax);
}

/**
 * @brief Lower SSA Resume into a call to _Unwind_Resume with an empty LSDA site.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerResume(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RDI),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[0]]));
    emitOp(ctx, X64Mnemonic::Xor, X64Width::Bits32, X64Operand::makeReg(X64Register::RAX),
        X64Operand::makeReg(X64Register::RAX));
    const std::string tag        = std::to_string(ctx.internalLabelSeq++);
    const std::string csStartLbl = blockLabel(ctx.ssaFn.symbolName, bbId) + ".cs_b_" + tag;
    const std::string csEndLbl   = blockLabel(ctx.ssaFn.symbolName, bbId) + ".cs_e_" + tag;
    emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64, X64Operand::makeLabel(csStartLbl), {});
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Call, X64Width::Bits64, {}, X64Operand::makeSymbol("_Unwind_Resume"), {},
            RelocationKind::PLT32 });
    emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64, X64Operand::makeLabel(csEndLbl), {});
    ctx.x64Fn.callSites.push_back(X64CallSite { csStartLbl, csEndLbl, "", {} });
}

/**
 * @brief Lower 128-bit AtomicCompareExchange using LOCK CMPXCHG16B.
 * @param ctx Lowering context.
 * @param lblCasDone Completion label.
 * @param inst SSA instruction.
 */
void lowerAtomicCas128(LowerCtx& ctx, const std::string& lblCasDone, const compiler::ssa::SSAInstruction& inst)
{
    // [ISO/IEC 14882:2024 §4.7] [Intel SDM Vol. 2A] 128-bit CAS uses RDX:RAX expected and RCX:RBX desired.
    const X64Operand rax = X64Operand::makeReg(X64Register::RAX);
    const X64Operand rbx = X64Operand::makeReg(X64Register::RBX);
    const X64Operand rcx = X64Operand::makeReg(X64Register::RCX);
    const X64Operand rdx = X64Operand::makeReg(X64Register::RDX);
    const X64Operand r8  = X64Operand::makeReg(X64Register::R8);
    const X64Operand r9  = X64Operand::makeReg(X64Register::R9);
    emitOp(ctx, X64Mnemonic::Push, X64Width::Bits64, rbx, {});
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R10),
        loadValue(ctx, inst.operands[0]));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, r8, loadValue(ctx, inst.operands[1]));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, r9, loadValue(ctx, inst.operands[2]));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rax, X64Operand::makeMem(X64Register::R8, 0));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rdx, X64Operand::makeMem(X64Register::R8, 8));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rbx, X64Operand::makeMem(X64Register::R9, 0));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rcx, X64Operand::makeMem(X64Register::R9, 8));
    emitOp(ctx, X64Mnemonic::LockCmpxchg16b, X64Width::Bits64, X64Operand::makeMem(X64Register::R10, 0), {});
    emitInst(
        ctx, X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Equal, r9, {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblCasDone), {},
            RelocationKind::None });
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::R8, 0), rax);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::R8, 8), rdx);
    emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64, X64Operand::makeLabel(lblCasDone), {});
    emitOp(ctx, X64Mnemonic::Pop, X64Width::Bits64, rbx, {});
    emitOp(ctx, X64Mnemonic::Movzx8To64, X64Width::Bits64, r9, r9);
    storeValue(ctx, inst.id, X64Register::R9);
}

/**
 * @brief Lower AtomicCompareExchange for 1..8 or 16 byte operands.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerAtomicCas(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    const std::string tag        = std::to_string(ctx.internalLabelSeq++);
    const std::string lblCasDone = blockLabel(ctx.ssaFn.symbolName, bbId) + ".cas_done_" + tag;
    if (inst.sizeBytes == 16u) {
        lowerAtomicCas128(ctx, lblCasDone, inst);
        return;
    }
    const X64Width w = widthFromBytes(inst.sizeBytes);
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RCX),
            loadValue(ctx, inst.operands[0]), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::R8),
            loadValue(ctx, inst.operands[1]), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RDX),
            loadValue(ctx, inst.operands[2]), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Xor, X64Width::Bits32, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, w, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeMem(X64Register::R8, 0), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::LockCmpxchg, w, {}, X64Operand::makeMem(X64Register::RCX, 0),
            X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Equal, X64Operand::makeReg(X64Register::R9),
            {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblCasDone), {},
            RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, w, {}, X64Operand::makeMem(X64Register::R8, 0),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Label, X64Width::Bits64, {}, X64Operand::makeLabel(lblCasDone), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::R9),
            X64Operand::makeReg(X64Register::R9), RelocationKind::None });
    storeValue(ctx, inst.id, X64Register::R9);
}

/**
 * @brief Lower AtomicStore, AtomicExchange, or AtomicFetchAdd instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerAtomicRmwOrStore(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const X64Width w = widthFromBytes(inst.sizeBytes);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RCX),
        loadValue(ctx, inst.operands[0]));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        loadValue(ctx, inst.operands[1]));
    if (inst.opcode == compiler::ssa::SSAOpcode::AtomicStore) {
        const X64Mnemonic mnem = (inst.atomicMemOrder >= 5) ? X64Mnemonic::Xchg : X64Mnemonic::Mov;
        emitOp(ctx, mnem, w, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX));
        return;
    }
    const X64Mnemonic mnem
        = (inst.opcode == compiler::ssa::SSAOpcode::AtomicExchange) ? X64Mnemonic::Xchg : X64Mnemonic::LockXadd;
    emitOp(ctx, mnem, w, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX));
    emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    storeValue(ctx, inst.id, X64Register::RAX);
}

} // namespace

void lowerDynCast(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    // [Itanium C++ ABI §2.9.7] Walk _ZTI inheritance pointers via [cur + 16].
    const std::string tag     = std::to_string(ctx.internalLabelSeq++);
    const std::string lblLoop = blockLabel(ctx.ssaFn.symbolName, bbId) + ".dc_loop_" + tag;
    const std::string lblDone = blockLabel(ctx.ssaFn.symbolName, bbId) + ".dc_done_" + tag;
    const X64Operand rax      = X64Operand::makeReg(X64Register::RAX);
    const X64Operand rcx      = X64Operand::makeReg(X64Register::RCX);
    const X64Operand rdx      = X64Operand::makeReg(X64Register::RDX);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rax, loadValue(ctx, inst.operands[0]));
    emitOp(ctx, X64Mnemonic::Test, X64Width::Bits64, rax, rax);
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblDone), {},
            RelocationKind::None });
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rcx, X64Operand::makeMem(X64Register::RAX, 0));
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rcx, X64Operand::makeMem(X64Register::RCX, -8));
    emitInst(ctx,
        X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, {}, rdx, X64Operand::makeRipSymbol(inst.callee),
            ctx.target.isPic ? RelocationKind::GotPcRel : RelocationKind::PC32 });
    emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64, X64Operand::makeLabel(lblLoop), {});
    emitOp(ctx, X64Mnemonic::Cmp, X64Width::Bits64, rcx, rdx);
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblDone), {},
            RelocationKind::None });
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, rcx, X64Operand::makeMem(X64Register::RCX, 16));
    emitOp(ctx, X64Mnemonic::Test, X64Width::Bits64, rcx, rcx);
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::NotEqual, X64Operand::makeLabel(lblLoop), {},
            RelocationKind::None });
    emitOp(ctx, X64Mnemonic::Xor, X64Width::Bits64, rax, rax);
    emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64, X64Operand::makeLabel(lblDone), {});
    storeValue(ctx, inst.id, X64Register::RAX);
}

bool lowerEhAndVarargs(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.opcode == compiler::ssa::SSAOpcode::LandingPad) {
        if (ctx.x64Fn.frameSizeBytes > 0u) {
            emitOp(ctx, X64Mnemonic::Lea, X64Width::Bits64, X64Operand::makeReg(X64Register::RSP),
                X64Operand::makeMem(X64Register::RBP, -static_cast<int32_t>(ctx.x64Fn.frameSizeBytes)));
        } else {
            emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RSP),
                X64Operand::makeReg(X64Register::RBP));
        }
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64,
            X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]), X64Operand::makeReg(X64Register::RAX));
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::RBP, ctx.ehSelectorOff),
            X64Operand::makeReg(X64Register::RDX));
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::EhSelector) {
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeMem(X64Register::RBP, ctx.ehSelectorOff));
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64,
            X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]), X64Operand::makeReg(X64Register::RAX));
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::Resume) {
        lowerResume(ctx, bbId, inst);
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::VaStart) {
        lowerVaStart(ctx, inst);
        return true;
    }
    return false;
}

bool lowerAtomicOp(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.opcode == compiler::ssa::SSAOpcode::AtomicFence) {
        if (inst.atomicMemOrder != 0) {
            X64Mnemonic fence = X64Mnemonic::Mfence;
            if ((inst.atomicMemOrder == 1) || (inst.atomicMemOrder == 2)) {
                fence = X64Mnemonic::Lfence;
            } else if (inst.atomicMemOrder == 3) {
                fence = X64Mnemonic::Sfence;
            }
            // No action required for remaining cases.
            emitOp(ctx, fence, X64Width::Bits64, {}, {});
        }
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::AtomicLoad) {
        const X64Width w = widthFromBytes(inst.sizeBytes);
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RCX),
            loadValue(ctx, inst.operands[0]));
        emitOp(
            ctx, X64Mnemonic::Mov, w, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RCX, 0));
        emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
        if (inst.atomicMemOrder >= 5) {
            emitOp(ctx, X64Mnemonic::Mfence, X64Width::Bits64, {}, {});
        }
        storeValue(ctx, inst.id, X64Register::RAX);
        return true;
    }
    if ((inst.opcode == compiler::ssa::SSAOpcode::AtomicStore)
        || (inst.opcode == compiler::ssa::SSAOpcode::AtomicExchange)
        || (inst.opcode == compiler::ssa::SSAOpcode::AtomicFetchAdd)) {
        lowerAtomicRmwOrStore(ctx, inst);
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::AtomicCompareExchange) {
        lowerAtomicCas(ctx, bbId, inst);
        return true;
    }
    return false;
}

} // namespace compiler::x64
/// @endcond
