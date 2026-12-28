/**
 * @file X64LowerMemAndCall.cpp
 * @brief x86-64 lowering for parameters, memory access, global addresses, and calls.
 */
#include "X64MachineInternal.hpp"

#include <string>
#include <vector>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Lower an aggregate-by-value Param instruction into its local stack slot.
 * @param ctx Lowering context.
 * @param loc Precomputed SysV parameter location.
 * @param slotOff Destination RBP-relative slot offset.
 */
void lowerAggParam(LowerCtx& ctx, const SysVAssignedLoc& loc, int32_t slotOff)
{
    if (loc.onStack) {
        const int32_t callerBase = 16 + static_cast<int32_t>(loc.stackByteOffset);
        const uint64_t copyEnd   = align8(loc.sizeBytes);
        for (uint64_t off = 0u; off < copyEnd; off += 8u) {
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                    X64Operand::makeMem(X64Register::RBP, callerBase + static_cast<int32_t>(off)),
                    RelocationKind::None });
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {},
                    X64Operand::makeMem(X64Register::RBP, slotOff + static_cast<int32_t>(off)),
                    X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
        }
        return;
    }
    for (uint8_t eb = 0u; (eb < loc.eightbyteCount) && (eb < 2u); ++eb) {
        const int32_t dstOff = slotOff + static_cast<int32_t>(eb * 8u);
        if (loc.ebClass[eb] == compiler::hir::SysVArgClass::SSE) {
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Movsd, X64Width::Bits64, {},
                    X64Operand::makeMem(X64Register::RBP, dstOff),
                    X64Operand::makeXmm(sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[eb]))),
                    RelocationKind::None });
        } else {
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeMem(X64Register::RBP, dstOff),
                    X64Operand::makeReg(sysVArgRegister(static_cast<size_t>(loc.regIdx[eb]))), RelocationKind::None });
        }
    }
}

/**
 * @brief Lower an SSA Load instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerLoad(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const int32_t slotOff = ctx.valueOffsets[inst.operands[0]];
    const X64Width w      = widthFromBytes(inst.sizeBytes);
    if (inst.isFloat) {
        const X64Mnemonic movFp = (inst.sizeBytes == 4u) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
        emitOp(ctx, movFp, w, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeMem(X64Register::RBP, slotOff));
        emitOp(ctx, movFp, w, X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]),
            X64Operand::makeXmm(X64XmmReg::XMM0));
        return;
    }
    emitOp(ctx, X64Mnemonic::Mov, w, X64Operand::makeReg(X64Register::RAX),
        X64Operand::makeMem(X64Register::RBP, slotOff));
    emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    storeValue(ctx, inst.id, X64Register::RAX);
}

/**
 * @brief Lower an SSA Store instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerStore(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const int32_t slotOff = ctx.valueOffsets[inst.operands[0]];
    if (inst.isFloat) {
        const X64Mnemonic movFp = (inst.sizeBytes == 4u) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
        const X64Width w        = widthFromBytes(inst.sizeBytes);
        emitOp(ctx, movFp, w, X64Operand::makeXmm(X64XmmReg::XMM0),
            X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[1]]));
        emitOp(ctx, movFp, w, X64Operand::makeMem(X64Register::RBP, slotOff), X64Operand::makeXmm(X64XmmReg::XMM0));
        return;
    }
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        loadValue(ctx, inst.operands[1]));
    emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::RBP, slotOff),
        X64Operand::makeReg(X64Register::RAX));
}

/**
 * @brief Return true when a symbol reference requires GOT-relative addressing.
 * @param ctx Lowering context.
 * @param sym Referenced ELF symbol name.
 * @return True for weak-undefined symbols or preemptible non-hidden symbols under -fPIC.
 * @satisfies REQ-ELF-4.4-01-L02
 */
bool shouldUseGotPcRel(const LowerCtx& ctx, const std::string& sym)
{
    if (sym.rfind(".L", 0) == 0u) {
        return false;
    }
    if (ctx.weakUndefSet.contains(sym)) {
        return true;
    }
    return ctx.target.isPic && !ctx.hiddenOrLocalSet.contains(sym);
}

/**
 * @brief Lower an SSA GlobalAddr instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerGlobalAddr(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.isThreadLocal) {
        emitOp(ctx, X64Mnemonic::MovFsBase, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), {});
        emitInst(ctx,
            X64Instruction { X64Mnemonic::AddTpoff32, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeRipSymbol(inst.callee), RelocationKind::Tpoff32 });
    } else {
        const bool useGot = shouldUseGotPcRel(ctx, inst.callee);
        emitInst(ctx,
            X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeRipSymbol(inst.callee), useGot ? RelocationKind::GotPcRel : RelocationKind::PC32 });
    }
    storeValue(ctx, inst.id, X64Register::RAX);
}

/**
 * @brief Lower an SSA LoadMem instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerLoadMem(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const X64Width w = widthFromBytes(inst.sizeBytes);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RCX),
        loadValue(ctx, inst.operands[0]));
    if (inst.isFloat) {
        const X64Mnemonic movFp = (inst.sizeBytes == 4u) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
        emitOp(ctx, movFp, w, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeMem(X64Register::RCX, 0));
        emitOp(ctx, movFp, w, X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]),
            X64Operand::makeXmm(X64XmmReg::XMM0));
        return;
    }
    emitOp(ctx, X64Mnemonic::Mov, w, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RCX, 0));
    emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    storeValue(ctx, inst.id, X64Register::RAX);
}

/**
 * @brief Copy outgoing stack arguments onto RSP after reserving stackSpace.
 * @param ctx Lowering context.
 * @param inst Call instruction.
 * @param firstArgOp Index of first argument operand.
 * @param argLocs Precomputed SysV argument locations.
 */
void emitCallStackArgs(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst, size_t firstArgOp,
    const std::vector<SysVAssignedLoc>& argLocs)
{
    for (size_t i = 0u; i < argLocs.size(); ++i) {
        const SysVAssignedLoc& loc = argLocs[i];
        if (!loc.onStack) {
            continue;
        }
        const uint32_t opId = inst.operands[firstArgOp + i];
        if (loc.isAggregate) {
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RCX),
                    loadValue(ctx, opId), RelocationKind::None });
            const uint64_t copyEnd = align8(loc.sizeBytes);
            for (uint64_t off = 0u; off < copyEnd; off += 8u) {
                emitInst(ctx,
                    X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RCX, static_cast<int32_t>(off)), RelocationKind::None });
                emitInst(ctx,
                    X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {},
                        X64Operand::makeMem(X64Register::RSP, static_cast<int32_t>(loc.stackByteOffset + off)),
                        X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
            }
        } else {
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                    loadValue(ctx, opId), RelocationKind::None });
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {},
                    X64Operand::makeMem(X64Register::RSP, static_cast<int32_t>(loc.stackByteOffset)),
                    X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
        }
    }
}

/**
 * @brief Load outgoing register arguments for one call instruction.
 * @param ctx Lowering context.
 * @param inst Call instruction.
 * @param firstArgOp Index of first argument operand.
 * @param argLocs Precomputed SysV argument locations.
 */
void emitCallRegArgs(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst, size_t firstArgOp,
    const std::vector<SysVAssignedLoc>& argLocs)
{
    for (size_t i = 0u; i < argLocs.size(); ++i) {
        const SysVAssignedLoc& loc = argLocs[i];
        if (loc.onStack) {
            continue;
        }
        const uint32_t opId = inst.operands[firstArgOp + i];
        if (loc.isAggregate) {
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::R10),
                    loadValue(ctx, opId), RelocationKind::None });
            for (uint8_t eb = 0u; (eb < loc.eightbyteCount) && (eb < 2u); ++eb) {
                const int32_t srcOff = static_cast<int32_t>(eb * 8u);
                if (loc.ebClass[eb] == compiler::hir::SysVArgClass::SSE) {
                    emitInst(ctx,
                        X64Instruction { X64Mnemonic::Movsd, X64Width::Bits64, {},
                            X64Operand::makeXmm(sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[eb]))),
                            X64Operand::makeMem(X64Register::R10, srcOff), RelocationKind::None });
                } else {
                    emitInst(ctx,
                        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {},
                            X64Operand::makeReg(sysVArgRegister(static_cast<size_t>(loc.regIdx[eb]))),
                            X64Operand::makeMem(X64Register::R10, srcOff), RelocationKind::None });
                }
            }
        } else if (loc.ebClass[0] == compiler::hir::SysVArgClass::SSE) {
            const bool is32 = (loc.sizeBytes == 4u);
            emitInst(ctx,
                X64Instruction { is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd,
                    is32 ? X64Width::Bits32 : X64Width::Bits64, {},
                    X64Operand::makeXmm(sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[0]))),
                    X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[opId]), RelocationKind::None });
        } else {
            emitInst(ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {},
                    X64Operand::makeReg(sysVArgRegister(static_cast<size_t>(loc.regIdx[0]))), loadValue(ctx, opId),
                    RelocationKind::None });
        }
    }
}

/**
 * @brief Capture scalar or aggregate return registers after a call returns.
 * @param ctx Lowering context.
 * @param inst Call instruction.
 */
void captureCallResult(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.hasAggRetDest && inst.callReturnABI.isAggregate && !inst.callReturnABI.isMemory) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RCX),
                loadValue(ctx, inst.operands.back()), RelocationKind::None });
        size_t retInt = 0u;
        size_t retFp  = 0u;
        for (uint8_t eb = 0u; (eb < inst.callReturnABI.eightbyteCount) && (eb < 2u); ++eb) {
            const int32_t dstOff = static_cast<int32_t>(eb * 8u);
            if (inst.callReturnABI.eightbytes[eb] == compiler::hir::SysVArgClass::SSE) {
                const X64XmmReg xr = (retFp++ == 0u) ? X64XmmReg::XMM0 : X64XmmReg::XMM1;
                emitInst(ctx,
                    X64Instruction { X64Mnemonic::Movsd, X64Width::Bits64, {},
                        X64Operand::makeMem(X64Register::RCX, dstOff), X64Operand::makeXmm(xr), RelocationKind::None });
            } else {
                const X64Register gr = (retInt++ == 0u) ? X64Register::RAX : X64Register::RDX;
                emitInst(ctx,
                    X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {},
                        X64Operand::makeMem(X64Register::RCX, dstOff), X64Operand::makeReg(gr), RelocationKind::None });
            }
        }
    } else if (inst.hasResult) {
        if (inst.isFloat) {
            const bool is32 = (inst.sizeBytes == 4u);
            emitInst(ctx,
                X64Instruction { is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd, widthFromBytes(inst.sizeBytes), {},
                    X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]),
                    X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
        } else {
            emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
            storeValue(ctx, inst.id, X64Register::RAX);
        }
    }
    // No action required for remaining cases.
}

/**
 * @brief Emit direct or indirect call instruction with optional LSDA call-site labels.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst Call instruction.
 */
void emitCallSiteAndTarget(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    std::string csStartLbl;
    std::string csEndLbl;
    const bool hasUnwindTarget = (inst.unwindBlock < ctx.ssaFn.blocks.size());
    if (hasUnwindTarget || ctx.ssaFn.hasExceptionHandling) {
        const std::string tag = std::to_string(ctx.internalLabelSeq++);
        csStartLbl            = blockLabel(ctx.ssaFn.symbolName, bbId) + ".cs_b_" + tag;
        csEndLbl              = blockLabel(ctx.ssaFn.symbolName, bbId) + ".cs_e_" + tag;
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Label, X64Width::Bits64, {}, X64Operand::makeLabel(csStartLbl), {},
                RelocationKind::None });
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::CallIndirect) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::R11),
                loadValue(ctx, inst.operands[0]), RelocationKind::None });
        emitInst(ctx,
            X64Instruction { X64Mnemonic::CallReg, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::R11), {},
                RelocationKind::None });
    } else {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Call, X64Width::Bits64, {}, X64Operand::makeSymbol(inst.callee), {},
                RelocationKind::PLT32 });
    }
    if (csStartLbl.empty()) {
        return;
    }
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Label, X64Width::Bits64, {}, X64Operand::makeLabel(csEndLbl), {}, RelocationKind::None });
    X64CallSite cs { csStartLbl, csEndLbl, "", {} };
    if (hasUnwindTarget) {
        cs.landingPadLabel = blockLabel(ctx.ssaFn.symbolName, inst.unwindBlock);
        for (const compiler::ssa::SSALandingPadAction& act : ctx.ssaFn.blocks[inst.unwindBlock].lpActions) {
            cs.actions.push_back(X64CatchAction { act.isCleanup, act.isCatchAll, act.rttiSym, act.ttypeIndex });
        }
    }
    ctx.x64Fn.callSites.push_back(std::move(cs));
}

} // namespace

void lowerParam(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const size_t paramIdx     = static_cast<size_t>(inst.immValue);
    const SysVAssignedLoc loc = paramIdx < ctx.paramLocs.size() ? ctx.paramLocs[paramIdx] : SysVAssignedLoc {};
    if (loc.isAggregate && !inst.hasResult) {
        lowerAggParam(ctx, loc, ctx.valueOffsets[inst.operands[0]]);
        return;
    }
    if (loc.ebClass[0] == compiler::hir::SysVArgClass::SSE) {
        const X64Mnemonic movFp = (inst.sizeBytes == 4u) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
        if (!loc.onStack && (loc.regIdx[0] >= 0)) {
            emitInst(ctx,
                X64Instruction { movFp, widthFromBytes(inst.sizeBytes), {},
                    X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]),
                    X64Operand::makeXmm(sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[0]))),
                    RelocationKind::None });
        } else {
            const int32_t callerOffset = 16 + static_cast<int32_t>(loc.stackByteOffset);
            emitInst(ctx,
                X64Instruction { movFp, widthFromBytes(inst.sizeBytes), {}, X64Operand::makeXmm(X64XmmReg::XMM0),
                    X64Operand::makeMem(X64Register::RBP, callerOffset), RelocationKind::None });
            emitInst(ctx,
                X64Instruction { movFp, widthFromBytes(inst.sizeBytes), {},
                    X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]),
                    X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
        }
        return;
    }
    if (!loc.onStack && (loc.regIdx[0] >= 0)) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeReg(sysVArgRegister(static_cast<size_t>(loc.regIdx[0]))), RelocationKind::None });
    } else {
        const int32_t callerOffset = 16 + static_cast<int32_t>(loc.stackByteOffset);
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeMem(X64Register::RBP, callerOffset), RelocationKind::None });
    }
    emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    storeValue(ctx, inst.id, X64Register::RAX);
}

bool lowerMemoryOp(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.opcode == compiler::ssa::SSAOpcode::Load) {
        lowerLoad(ctx, inst);
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::Store) {
        lowerStore(ctx, inst);
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::AddrOf) {
        emitOp(ctx, X64Mnemonic::Lea, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[0]]));
        storeValue(ctx, inst.id, X64Register::RAX);
        return true;
    }
    return false;
}

bool lowerAddrAndIndirectMem(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.opcode == compiler::ssa::SSAOpcode::GlobalAddr) {
        lowerGlobalAddr(ctx, inst);
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::LoadMem) {
        lowerLoadMem(ctx, inst);
        return true;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::StoreMem) {
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RCX),
            loadValue(ctx, inst.operands[0]));
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            loadValue(ctx, inst.operands[1]));
        emitOp(ctx, X64Mnemonic::Mov, widthFromBytes(inst.sizeBytes), X64Operand::makeMem(X64Register::RCX, 0),
            X64Operand::makeReg(X64Register::RAX));
        return true;
    }
    return false;
}

void lowerCall(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    const size_t firstArgOp = (inst.opcode == compiler::ssa::SSAOpcode::CallIndirect) ? 1u : 0u;
    const size_t tailOps    = inst.hasAggRetDest ? 1u : 0u;
    const size_t argCount
        = inst.operands.size() > (firstArgOp + tailOps) ? (inst.operands.size() - firstArgOp - tailOps) : 0u;

    // [SysV AMD64 ABI §3.2.2-§3.2.3] Separate GPR/XMM banks + all-or-nothing aggregate spill.
    SysVLocResult callLocs;
    computeSysVLocations(SysVLocInput { inst.callArgABIs, inst.callArgTypes, argCount }, callLocs);
    const uint32_t stackSpace = align16(callLocs.totalStackBytes);
    if (stackSpace > 0u) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Sub, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RSP),
                X64Operand::makeImm(stackSpace), RelocationKind::None });
        emitCallStackArgs(ctx, inst, firstArgOp, callLocs.locs);
    }
    emitCallRegArgs(ctx, inst, firstArgOp, callLocs.locs);
    if (callLocs.fpUsed == 0u) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Xor, X64Width::Bits32, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    } else {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Mov, X64Width::Bits32, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeImm(static_cast<int64_t>(callLocs.fpUsed)), RelocationKind::None });
    }
    emitCallSiteAndTarget(ctx, bbId, inst);
    if (stackSpace > 0u) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Add, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RSP),
                X64Operand::makeImm(stackSpace), RelocationKind::None });
    }
    captureCallResult(ctx, inst);
}

void emitExtendTo64(LowerCtx& ctx, X64Register reg, uint64_t sizeBytes, bool isUnsigned)
{
    const X64Operand op = X64Operand::makeReg(reg);
    if (sizeBytes == 1u) {
        emitOp(ctx, isUnsigned ? X64Mnemonic::Movzx8To64 : X64Mnemonic::Movsx8To64, X64Width::Bits64, op, op);
    } else if (sizeBytes == 2u) {
        emitOp(ctx, isUnsigned ? X64Mnemonic::Movzx16To64 : X64Mnemonic::Movsx16To64, X64Width::Bits64, op, op);
    } else if (sizeBytes == 4u) {
        emitOp(ctx, isUnsigned ? X64Mnemonic::Mov : X64Mnemonic::Movsxd,
            isUnsigned ? X64Width::Bits32 : X64Width::Bits64, op, op);
    }
    // No action required for remaining cases.
}

} // namespace compiler::x64
/// @endcond
