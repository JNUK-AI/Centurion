/**
 * @file X64Machine.cpp
 * @brief x86-64 instruction selection, SysV AMD64 stack frame lowering, and peephole optimisation.
 */
#include "X64MachineInternal.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Map an HIR SectionKind value to an X64Section value.
 * @param sec Source SectionKind enumerator.
 * @return Matching X64Section enumerator.
 */
X64Section toX64Section(compiler::hir::SectionKind sec)
{
    static constexpr std::array<std::pair<compiler::hir::SectionKind, X64Section>, 7> kMap = { {
        { compiler::hir::SectionKind::Text, X64Section::Text },
        { compiler::hir::SectionKind::Rodata, X64Section::Rodata },
        { compiler::hir::SectionKind::Data, X64Section::Data },
        { compiler::hir::SectionKind::Bss, X64Section::Bss },
        { compiler::hir::SectionKind::InitArray, X64Section::InitArray },
        { compiler::hir::SectionKind::TData, X64Section::TData },
        { compiler::hir::SectionKind::TBss, X64Section::TBss },
    } };
    for (const auto& [src, dst] : kMap) {
        if (src == sec) {
            return dst;
        }
    }
    return X64Section::Rodata;
}

/**
 * @brief Build a fallback scalar SysVParamABI descriptor for index i.
 * @param in Location computation inputs.
 * @param i Argument index.
 * @return Resolved SysVParamABI descriptor.
 */
compiler::hir::SysVParamABI resolveParamAbi(const SysVLocInput& in, size_t i)
{
    if (i < in.abis.size()) {
        return in.abis[i];
    }
    compiler::hir::SysVParamABI pAbi;
    const compiler::parse::TypeKind k
        = i < in.fallbackTypes.size() ? in.fallbackTypes[i] : compiler::parse::TypeKind::Int64;
    pAbi.argClass       = isFloatKind(k) ? compiler::hir::SysVArgClass::SSE : compiler::hir::SysVArgClass::Integer;
    pAbi.sizeBytes      = (k == compiler::parse::TypeKind::Float32) ? 4u : 8u;
    pAbi.alignBytes     = pAbi.sizeBytes;
    pAbi.eightbyteCount = 1u;
    pAbi.eightbytes[0]  = pAbi.argClass;
    return pAbi;
}

/**
 * @brief Assign an aligned stack slot to loc and advance out.totalStackBytes.
 * @param loc Destination location record.
 * @param pAbi ABI descriptor.
 * @param out Running SysV location counters.
 */
void assignStackAggSlot(SysVAssignedLoc& loc, const compiler::hir::SysVParamABI& pAbi, SysVLocResult& out)
{
    const uint32_t alignReq = static_cast<uint32_t>(std::max<uint64_t>(8u, pAbi.alignBytes));
    out.totalStackBytes     = (out.totalStackBytes + alignReq - 1u) & ~(alignReq - 1u);
    loc.onStack             = true;
    loc.stackByteOffset     = out.totalStackBytes;
    out.totalStackBytes += align8(pAbi.sizeBytes);
}

/**
 * @brief Assign register or stack location for a trivially copyable aggregate parameter.
 * @param loc Destination location record.
 * @param pAbi ABI descriptor.
 * @param out Running SysV location counters.
 */
void assignAggregateLocation(SysVAssignedLoc& loc, const compiler::hir::SysVParamABI& pAbi, SysVLocResult& out)
{
    size_t needInt = 0u;
    size_t needFp  = 0u;
    for (uint8_t eb = 0u; (eb < pAbi.eightbyteCount) && (eb < 2u); ++eb) {
        if (pAbi.eightbytes[eb] == compiler::hir::SysVArgClass::SSE) {
            ++needFp;
        } else if (pAbi.eightbytes[eb] == compiler::hir::SysVArgClass::Integer) {
            ++needInt;
        }
        // No action required for remaining cases.
    }
    // [SysV AMD64 ABI §3.2.3] If insufficient registers remain for all eightbytes, pass entire aggregate in MEMORY.
    if ((out.intUsed + needInt > 6u) || (out.fpUsed + needFp > 8u)) {
        assignStackAggSlot(loc, pAbi, out);
        return;
    }
    loc.onStack        = false;
    loc.eightbyteCount = pAbi.eightbyteCount;
    for (uint8_t eb = 0u; (eb < pAbi.eightbyteCount) && (eb < 2u); ++eb) {
        loc.ebClass[eb] = pAbi.eightbytes[eb];
        if (pAbi.eightbytes[eb] == compiler::hir::SysVArgClass::SSE) {
            loc.regIdx[eb] = static_cast<int>(out.fpUsed++);
        } else {
            loc.regIdx[eb] = static_cast<int>(out.intUsed++);
        }
    }
}

/**
 * @brief Assign register or stack location for a scalar parameter.
 * @param loc Destination location record.
 * @param pAbi ABI descriptor.
 * @param out Running SysV location counters.
 */
void assignScalarLocation(SysVAssignedLoc& loc, const compiler::hir::SysVParamABI& pAbi, SysVLocResult& out)
{
    const bool isFp    = (pAbi.argClass == compiler::hir::SysVArgClass::SSE);
    loc.eightbyteCount = 1u;
    loc.ebClass[0]     = pAbi.argClass;
    size_t& used       = isFp ? out.fpUsed : out.intUsed;
    const size_t limit = isFp ? 8u : 6u;
    if (used < limit) {
        loc.onStack   = false;
        loc.regIdx[0] = static_cast<int>(used++);
    } else {
        loc.onStack         = true;
        loc.stackByteOffset = out.totalStackBytes;
        out.totalStackBytes += 8u;
    }
}

/**
 * @brief Build the local failure-trap label for a stack-protected function.
 * @param fnSymbol Mangled or extern "C" function symbol.
 * @return Local assembler label for the __stack_chk_fail call block.
 * @satisfies REQ-SYSV-3.2.2-03-L02
 */
std::string stackCheckFailLabel(const std::string& fnSymbol)
{
    return ".L" + fnSymbol + ".stk_chk_fail";
}

/// @brief Return true when any non-register-allocated Alloca exists in ctx. @param ctx Lowering context. @return True
/// if found.
bool hasUnallocatedAlloca(const LowerCtx& ctx)
{
    for (const compiler::ssa::SSABasicBlock& bb : ctx.ssaFn.blocks) {
        for (const compiler::ssa::SSAInstruction& inst : bb.instructions) {
            if (inst.hasResult && (inst.opcode == compiler::ssa::SSAOpcode::Alloca) && !ctx.regMap.contains(inst.id)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Check whether a function requires strong stack-protector canary instrumentation.
 * @param ctx Lowering context.
 * @return True when target enables strong stack protection and the frame holds stack buffers.
 * @satisfies REQ-SYSV-3.2.2-03-L02
 * @satisfies REQ-SYSV-3.2.2-04-L02
 */
bool needsStrongStackProtector(const LowerCtx& ctx)
{
    const bool guardEnabled = ctx.target.stackProtectorGlobalGuard || ctx.target.stackProtectorTlsGuard;
    if (!ctx.target.stackProtectorStrong || !guardEnabled || ctx.ssaFn.noStackProtector
        || (ctx.ssaFn.symbolName == "__stack_chk_fail")) {
        return false;
    }
    return ctx.ssaFn.isVariadic || hasUnallocatedAlloca(ctx);
}

/**
 * @brief Load the active stack-protector guard value into R11 via TLS %fs:0x28 or global symbol.
 * @param ctx Lowering context.
 * @satisfies REQ-SYSV-3.2.2-04-L02
 */
void emitLoadStackCanaryGuard(LowerCtx& ctx)
{
    if (ctx.target.stackProtectorTlsGuard) {
        emitOp(ctx, X64Mnemonic::MovFromFsDisp, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
            X64Operand::makeImm(0x28));
        return;
    }
    const bool useGot = ctx.target.isPic || ctx.weakUndefSet.contains("__stack_chk_guard");
    emitInst(ctx,
        X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::R11),
            X64Operand::makeRipSymbol("__stack_chk_guard"), useGot ? RelocationKind::GotPcRel : RelocationKind::PC32 });
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
        X64Operand::makeMem(X64Register::R11, 0));
}

/**
 * @brief Load stack-protector guard into the frame canary slot and scrub R11.
 * @param ctx Lowering context.
 * @satisfies REQ-SYSV-3.2.2-03-L02
 * @satisfies REQ-SYSV-3.2.2-04-L02
 */
void emitPrologueCanaryStore(LowerCtx& ctx)
{
    if (!ctx.x64Fn.hasStackCanary) {
        return;
    }
    emitLoadStackCanaryGuard(ctx);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::RBP, ctx.x64Fn.canaryRbpOffset),
        X64Operand::makeReg(X64Register::R11));
    emitOp(ctx, X64Mnemonic::Xor, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
        X64Operand::makeReg(X64Register::R11));
}

/**
 * @brief Verify the frame stack canary against the active guard before function return.
 * @param ctx Lowering context.
 * @satisfies REQ-SYSV-3.2.2-03-L02
 * @satisfies REQ-SYSV-3.2.2-04-L02
 */
void emitEpilogueCanaryCheck(LowerCtx& ctx)
{
    if (!ctx.x64Fn.hasStackCanary) {
        return;
    }
    ctx.emittedCanaryCheck = true;
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R10),
        X64Operand::makeMem(X64Register::RBP, ctx.x64Fn.canaryRbpOffset));
    emitLoadStackCanaryGuard(ctx);
    emitOp(ctx, X64Mnemonic::Xor, X64Width::Bits64, X64Operand::makeReg(X64Register::R10),
        X64Operand::makeReg(X64Register::R11));
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::NotEqual,
            X64Operand::makeLabel(stackCheckFailLabel(ctx.ssaFn.symbolName)), {}, RelocationKind::None });
    emitOp(ctx, X64Mnemonic::Xor, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
        X64Operand::makeReg(X64Register::R11));
}

/**
 * @brief Emit callee-saved restores, frame teardown, and RET.
 * @param ctx Lowering context.
 */
void emitEpilogueAndRet(LowerCtx& ctx)
{
    emitEpilogueCanaryCheck(ctx);
    for (size_t i = ctx.savedRegs.size(); i-- > 0u;) {
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(ctx.savedRegs[i]),
            X64Operand::makeMem(X64Register::RBP, ctx.calleeSaveOffsets[i]));
    }
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RSP),
        X64Operand::makeReg(X64Register::RBP));
    emitOp(ctx, X64Mnemonic::Pop, X64Width::Bits64, X64Operand::makeReg(X64Register::RBP), {});
    emitOp(ctx, X64Mnemonic::Ret, X64Width::Bits64, {}, {});
}

/**
 * @brief Save variadic argument registers into the Register Save Area, omitting XMM saves when SSE is disabled.
 * @param ctx Lowering context.
 * @satisfies REQ-SDM-2.2-03-L01
 */
void emitVariadicRsaPrologue(LowerCtx& ctx)
{
    // [SysV AMD64 ABI §3.5.7] Save 6 GPRs and conditionally 8 XMM registers into RSA.
    for (size_t ri = 0u; ri < 6u; ++ri) {
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64,
            X64Operand::makeMem(X64Register::RBP, ctx.rsaRbpOffset + static_cast<int32_t>(ri * 8u)),
            X64Operand::makeReg(sysVArgRegister(ri)));
    }
    // [Intel SDM Vol. 1 §13.1] Omit variadic XMM register saves when target SSE generation is disabled.
    if (ctx.target.disableSse) {
        return;
    }
    const std::string skipXmmLbl = blockLabel(ctx.ssaFn.symbolName, 0u) + ".va_skip_xmm";
    emitOp(ctx, X64Mnemonic::Test, X64Width::Bits32, X64Operand::makeReg(X64Register::RAX),
        X64Operand::makeReg(X64Register::RAX));
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(skipXmmLbl), {},
            RelocationKind::None });
    for (size_t xi = 0u; xi < 8u; ++xi) {
        emitOp(ctx, X64Mnemonic::Movsd, X64Width::Bits64,
            X64Operand::makeMem(X64Register::RBP, ctx.rsaRbpOffset + 48 + static_cast<int32_t>(xi * 16u)),
            X64Operand::makeXmm(sysVFloatArgRegister(xi)));
    }
    emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64, X64Operand::makeLabel(skipXmmLbl), {});
}

/**
 * @brief Emit function prologue, frame allocation, callee-saved spills, and variadic RSA.
 * @param ctx Lowering context.
 */
void emitPrologue(LowerCtx& ctx)
{
    // [SysV AMD64 ABI §3.2.2] Establish 16-byte aligned stack frame and never access below RSP.
    emitOp(ctx, X64Mnemonic::Push, X64Width::Bits64, X64Operand::makeReg(X64Register::RBP), {});
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RBP),
        X64Operand::makeReg(X64Register::RSP));
    if (ctx.x64Fn.frameSizeBytes > 0u) {
        emitOp(ctx, X64Mnemonic::Sub, X64Width::Bits64, X64Operand::makeReg(X64Register::RSP),
            X64Operand::makeImm(ctx.x64Fn.frameSizeBytes));
    }
    emitPrologueCanaryStore(ctx);
    for (size_t i = 0u; i < ctx.savedRegs.size(); ++i) {
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeMem(X64Register::RBP, ctx.calleeSaveOffsets[i]),
            X64Operand::makeReg(ctx.savedRegs[i]));
    }
    if (ctx.ssaFn.isVariadic) {
        emitVariadicRsaPrologue(ctx);
    }
}

/**
 * @brief Load aggregate return value eightbytes into RAX/RDX and XMM0/XMM1.
 * @param ctx Lowering context.
 * @param valueId SSA operand holding the return aggregate pointer.
 */
void emitAggReturn(LowerCtx& ctx, uint32_t valueId)
{
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RCX), loadValue(ctx, valueId));
    size_t retInt = 0u;
    size_t retFp  = 0u;
    for (uint8_t eb = 0u; (eb < ctx.ssaFn.returnABI.eightbyteCount) && (eb < 2u); ++eb) {
        const int32_t srcOff = static_cast<int32_t>(eb * 8u);
        if (ctx.ssaFn.returnABI.eightbytes[eb] == compiler::hir::SysVArgClass::SSE) {
            const X64XmmReg xr = (retFp++ == 0u) ? X64XmmReg::XMM0 : X64XmmReg::XMM1;
            emitOp(ctx, X64Mnemonic::Movsd, X64Width::Bits64, X64Operand::makeXmm(xr),
                X64Operand::makeMem(X64Register::RCX, srcOff));
        } else {
            const X64Register gr = (retInt++ == 0u) ? X64Register::RAX : X64Register::RDX;
            emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(gr),
                X64Operand::makeMem(X64Register::RCX, srcOff));
        }
    }
}

/**
 * @brief Lower an SSA Return instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerReturn(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    if (!inst.operands.empty()) {
        if (ctx.ssaFn.returnABI.isAggregate && !ctx.ssaFn.returnABI.isMemory) {
            emitAggReturn(ctx, inst.operands[0]);
        } else if (inst.isFloat || isFloatKind(ctx.ssaFn.returnType)) {
            const bool is32 = (ctx.ssaFn.returnType == compiler::parse::TypeKind::Float32);
            emitOp(ctx, is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd, is32 ? X64Width::Bits32 : X64Width::Bits64,
                X64Operand::makeXmm(X64XmmReg::XMM0),
                X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[0]]));
        } else {
            emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
                loadValue(ctx, inst.operands[0]));
        }
    }
    emitEpilogueAndRet(ctx);
}

/**
 * @brief Lower an SSA ConstInt instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerConstInt(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    int64_t val = inst.immValue;
    if ((inst.type == compiler::parse::TypeKind::Int32) && !inst.isUnsigned) {
        val = static_cast<int64_t>(static_cast<int32_t>(val));
    }
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(val));
    storeValue(ctx, inst.id, X64Register::RAX);
}

/**
 * @brief Lower an SSA CondBranch instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerCondBranch(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        loadValue(ctx, inst.operands[0]));
    emitOp(ctx, X64Mnemonic::Test, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        X64Operand::makeReg(X64Register::RAX));
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::NotEqual,
            X64Operand::makeLabel(blockLabel(ctx.ssaFn.symbolName, inst.targetBlockA)), {}, RelocationKind::None });
    emitOp(ctx, X64Mnemonic::Jmp, X64Width::Bits64,
        X64Operand::makeLabel(blockLabel(ctx.ssaFn.symbolName, inst.targetBlockB)), {});
}

/**
 * @brief Lower constant, parameter, cast, unary, and binary SSA instructions.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 * @return True if inst was handled.
 */
bool lowerValueOp(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    switch (inst.opcode) {
    case compiler::ssa::SSAOpcode::ConstInt:
        lowerConstInt(ctx, inst);
        return true;
    case compiler::ssa::SSAOpcode::ConstFloat:
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeImm(inst.immValue));
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64,
            X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]), X64Operand::makeReg(X64Register::RAX));
        return true;
    case compiler::ssa::SSAOpcode::Param:
        lowerParam(ctx, inst);
        return true;
    case compiler::ssa::SSAOpcode::Cast:
        lowerCast(ctx, bbId, inst);
        return true;
    case compiler::ssa::SSAOpcode::Unary:
        lowerUnary(ctx, inst);
        return true;
    case compiler::ssa::SSAOpcode::Binary:
        lowerBinary(ctx, inst);
        return true;
    default:
        return false;
    }
}

/**
 * @brief Lower call, dyncast, inline-asm, branch, and return SSA instructions.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerControlOrCallOp(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    switch (inst.opcode) {
    case compiler::ssa::SSAOpcode::Call:
    case compiler::ssa::SSAOpcode::CallIndirect:
        lowerCall(ctx, bbId, inst);
        break;
    case compiler::ssa::SSAOpcode::DynCast:
        lowerDynCast(ctx, bbId, inst);
        break;
    case compiler::ssa::SSAOpcode::InlineAsm:
        lowerInlineAsm(ctx, inst);
        break;
    case compiler::ssa::SSAOpcode::Branch:
        emitOp(ctx, X64Mnemonic::Jmp, X64Width::Bits64,
            X64Operand::makeLabel(blockLabel(ctx.ssaFn.symbolName, inst.targetBlockA)), {});
        break;
    case compiler::ssa::SSAOpcode::CondBranch:
        lowerCondBranch(ctx, inst);
        break;
    case compiler::ssa::SSAOpcode::Return:
        lowerReturn(ctx, inst);
        break;
    default:
        break;
    }
}

/**
 * @brief Lower one SSA instruction into x86-64 MIR instructions.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerInstruction(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    if (lowerMemoryOp(ctx, inst) || lowerAddrAndIndirectMem(ctx, inst) || lowerEhAndVarargs(ctx, bbId, inst)
        || lowerAtomicOp(ctx, bbId, inst) || lowerValueOp(ctx, bbId, inst)) {
        return;
    }
    lowerControlOrCallOp(ctx, bbId, inst);
}

/**
 * @brief Assign frame offsets for surviving Alloca instructions, placing multi-eightbyte buffers nearest the canary.
 * @param ctx Lowering context.
 * @param allocatedBelowRbp Running byte depth below RBP.
 * @param largeBuffers True to place slots larger than 8 bytes, false for 8-byte scalar slots.
 * @satisfies REQ-SYSV-3.2.2-03-L02
 */
void assignFrameAllocas(LowerCtx& ctx, uint32_t& allocatedBelowRbp, bool largeBuffers)
{
    for (const compiler::ssa::SSABasicBlock& bb : ctx.ssaFn.blocks) {
        for (const compiler::ssa::SSAInstruction& inst : bb.instructions) {
            if (!inst.hasResult || (inst.opcode != compiler::ssa::SSAOpcode::Alloca) || ctx.regMap.contains(inst.id)) {
                continue;
            }
            if ((inst.sizeBytes > 8u) != largeBuffers) {
                continue;
            }
            allocatedBelowRbp += largeBuffers ? align8(inst.sizeBytes) : 8u;
            ctx.valueOffsets[inst.id] = -static_cast<int32_t>(allocatedBelowRbp);
        }
    }
}

/**
 * @brief Allocate stack frame offsets for Allocas, spills, RSA, EH selector, and callee-saved GPRs.
 * @param ctx Lowering context populated in place.
 */
void layoutFunctionFrame(LowerCtx& ctx)
{
    uint32_t allocatedBelowRbp = 0u;
    if (needsStrongStackProtector(ctx)) {
        allocatedBelowRbp         = 8u;
        ctx.x64Fn.hasStackCanary  = true;
        ctx.x64Fn.canaryRbpOffset = -8;
    }
    assignFrameAllocas(ctx, allocatedBelowRbp, true);
    assignFrameAllocas(ctx, allocatedBelowRbp, false);
    assignSpillSlots(ctx.ssaFn, ctx.regMap, ctx.valueOffsets, allocatedBelowRbp);
    if (ctx.ssaFn.isVariadic) {
        allocatedBelowRbp = align16(allocatedBelowRbp) + 176u;
        ctx.rsaRbpOffset  = -static_cast<int32_t>(allocatedBelowRbp);
    }
    if (ctx.ssaFn.hasExceptionHandling) {
        allocatedBelowRbp += 8u;
        ctx.ehSelectorOff = -static_cast<int32_t>(allocatedBelowRbp);
    }
    ctx.calleeSaveOffsets.reserve(ctx.savedRegs.size());
    for (size_t i = 0u; i < ctx.savedRegs.size(); ++i) {
        allocatedBelowRbp += 8u;
        ctx.calleeSaveOffsets.push_back(-static_cast<int32_t>(allocatedBelowRbp));
    }
    ctx.x64Fn.frameSizeBytes = align16(allocatedBelowRbp);
}

/**
 * @brief Lower one SSAFunction with a body into an X64Function.
 * @param target Target ABI and code-model configuration.
 * @param weakUndefSet Weak undefined symbols requiring GOT access.
 * @param ssaFn Source SSA function.
 * @return Lowered X64Function.
 */
X64Function lowerOneFunction(const compiler::target::TargetInfo& target,
    const std::unordered_set<std::string>& weakUndefSet, const compiler::ssa::SSAFunction& ssaFn)
{
    X64Function x64Fn;
    x64Fn.symbolName       = ssaFn.symbolName;
    x64Fn.hasBody          = ssaFn.hasBody;
    x64Fn.comdatGroup      = ssaFn.comdatGroup;
    x64Fn.isWeak           = ssaFn.isWeak;
    x64Fn.isLocal          = ssaFn.isLocal;
    x64Fn.noStackProtector = ssaFn.noStackProtector;
    if (!ssaFn.hasBody) {
        return x64Fn;
    }

    LinearScanAllocator regAlloc;
    const std::unordered_map<uint32_t, X64Register> regMap = regAlloc.allocate(ssaFn);
    const std::vector<X64Register>& savedRegs              = regAlloc.usedCalleeSaved();
    LowerCtx ctx { target, weakUndefSet, ssaFn, x64Fn, regMap, savedRegs, {}, {}, 0, 0, 0u, 0u, 0u, 0u, {}, false };
    layoutFunctionFrame(ctx);
    emitPrologue(ctx);

    SysVLocResult paramRes;
    computeSysVLocations(SysVLocInput { ssaFn.paramABIs, ssaFn.paramTypes, ssaFn.paramTypes.size() }, paramRes);
    ctx.fixedIntRegs    = paramRes.intUsed;
    ctx.fixedFpRegs     = paramRes.fpUsed;
    ctx.fixedStackBytes = paramRes.totalStackBytes;
    ctx.paramLocs       = std::move(paramRes.locs);

    for (const compiler::ssa::SSABasicBlock& bb : ssaFn.blocks) {
        if (bb.id > 0u) {
            emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64,
                X64Operand::makeLabel(blockLabel(ssaFn.symbolName, bb.id)), {});
        }
        for (const compiler::ssa::SSAInstruction& inst : bb.instructions) {
            lowerInstruction(ctx, bb.id, inst);
        }
    }
    if (ctx.emittedCanaryCheck) {
        emitOp(ctx, X64Mnemonic::Label, X64Width::Bits64, X64Operand::makeLabel(stackCheckFailLabel(ssaFn.symbolName)),
            {});
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Call, X64Width::Bits64, {}, X64Operand::makeSymbol("__stack_chk_fail"), {},
                RelocationKind::PLT32 });
    }
    return x64Fn;
}

/**
 * @brief Return true when cur is a 64-bit identity register move (mov r, r).
 * @param cur Instruction to test.
 * @return True if cur is a no-op move.
 */
bool isIdentityMov64(const X64Instruction& cur)
{
    return (cur.mnemonic == X64Mnemonic::Mov) && (cur.width == X64Width::Bits64)
        && (cur.dst.kind == X64OperandKind::Register) && (cur.src.kind == X64OperandKind::Register)
        && (cur.dst.reg == cur.src.reg);
}

/**
 * @brief Return true when cur reloads the exact RBP slot just written by prev.
 * @param prev Preceding emitted instruction.
 * @param cur Candidate instruction.
 * @return True if cur is a redundant store-to-load reload.
 */
bool isRedundantRbpReload(const X64Instruction& prev, const X64Instruction& cur)
{
    const bool curLoad = (cur.mnemonic == X64Mnemonic::Mov) && (cur.width == X64Width::Bits64)
        && (cur.dst.kind == X64OperandKind::Register) && (cur.src.kind == X64OperandKind::Memory)
        && (cur.src.reg == X64Register::RBP);
    const bool prevStore = (prev.mnemonic == X64Mnemonic::Mov) && (prev.width == X64Width::Bits64)
        && (prev.dst.kind == X64OperandKind::Memory) && (prev.dst.reg == X64Register::RBP)
        && (prev.src.kind == X64OperandKind::Register);
    return curLoad && prevStore && (prev.dst.imm == cur.src.imm) && (prev.src.reg == cur.dst.reg);
}

/**
 * @brief Return true when cur is `mov reg64, 0` and can be compacted into `xor reg64, reg64`.
 * @param cur Candidate instruction.
 * @param next Next instruction in the stream.
 * @return True if rewriting to xor preserves flags semantics.
 */
bool canCompactMovZero(const X64Instruction& cur, const X64Instruction& next)
{
    const bool isMovZero = (cur.mnemonic == X64Mnemonic::Mov) && (cur.width == X64Width::Bits64)
        && (cur.dst.kind == X64OperandKind::Register) && (cur.src.kind == X64OperandKind::Immediate)
        && (cur.src.imm == 0);
    const bool flagsDead = (next.mnemonic != X64Mnemonic::Jcc) && (next.mnemonic != X64Mnemonic::Setcc);
    return isMovZero && flagsDead;
}

/**
 * @brief Run local peephole optimisations over one X64Function.
 * @param fn Function to optimise in place.
 * @return Number of eliminated instructions.
 */
uint32_t optimizeFunctionMIR(X64Function& fn)
{
    if (!fn.hasBody || (fn.instructions.size() < 2u)) {
        return 0u;
    }
    uint32_t removed = 0u;
    std::vector<X64Instruction> out;
    out.reserve(fn.instructions.size());
    for (size_t i = 0u; i < fn.instructions.size(); ++i) {
        X64Instruction cur = fn.instructions[i];
        if (isIdentityMov64(cur) || (!out.empty() && isRedundantRbpReload(out.back(), cur))) {
            ++removed;
            continue;
        }
        if (((i + 1u) < fn.instructions.size()) && canCompactMovZero(cur, fn.instructions[i + 1u])) {
            cur.mnemonic = X64Mnemonic::Xor;
            cur.src      = cur.dst;
        }
        out.push_back(std::move(cur));
    }
    fn.instructions = std::move(out);
    return removed;
}

} // namespace

void computeSysVLocations(const SysVLocInput& in, SysVLocResult& out)
{
    out.locs.assign(in.argCount, SysVAssignedLoc {});
    out.intUsed         = 0u;
    out.fpUsed          = 0u;
    out.totalStackBytes = 0u;

    for (size_t i = 0u; i < in.argCount; ++i) {
        const compiler::hir::SysVParamABI pAbi = resolveParamAbi(in, i);
        SysVAssignedLoc& loc                   = out.locs[i];
        loc.isAggregate                        = pAbi.isAggregate && !pAbi.isNonTrivialForCalls;
        loc.sizeBytes                          = std::max<uint64_t>(1u, pAbi.sizeBytes);
        if (pAbi.isAggregate && pAbi.isMemory) {
            assignStackAggSlot(loc, pAbi, out);
        } else if (loc.isAggregate) {
            assignAggregateLocation(loc, pAbi, out);
        } else {
            assignScalarLocation(loc, pAbi, out);
        }
    }
}

void emitInst(LowerCtx& ctx, X64Instruction inst)
{
    ctx.x64Fn.instructions.push_back(std::move(inst));
}

void emitOp(LowerCtx& ctx, X64Mnemonic mnem, X64Width width, X64Operand dst, X64Operand src)
{
    emitInst(ctx, X64Instruction { mnem, width, {}, std::move(dst), std::move(src), RelocationKind::None });
}

X64Operand loadValue(LowerCtx& ctx, uint32_t id)
{
    const decltype((ctx.regMap).end()) it = ctx.regMap.find(id);
    if (it != ctx.regMap.end()) {
        return X64Operand::makeReg(it->second);
    }
    return X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[id]);
}

void storeValue(LowerCtx& ctx, uint32_t id, X64Register srcReg)
{
    const decltype((ctx.regMap).end()) it = ctx.regMap.find(id);
    const X64Operand dst                  = (it != ctx.regMap.end()) ? X64Operand::makeReg(it->second)
                                                                     : X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[id]);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, dst, X64Operand::makeReg(srcReg));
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

X64Operand X64Operand::makeReg(X64Register r)
{
    return X64Operand { X64OperandKind::Register, r, X64XmmReg::XMM0, 0, {} };
}

X64Operand X64Operand::makeXmm(X64XmmReg r)
{
    return X64Operand { X64OperandKind::XmmRegister, X64Register::RAX, r, 0, {} };
}

X64Operand X64Operand::makeImm(int64_t value)
{
    return X64Operand { X64OperandKind::Immediate, X64Register::RAX, X64XmmReg::XMM0, value, {} };
}

X64Operand X64Operand::makeMem(X64Register base, int32_t disp)
{
    return X64Operand { X64OperandKind::Memory, base, X64XmmReg::XMM0, disp, {} };
}

X64Operand X64Operand::makeLabel(std::string name)
{
    return X64Operand { X64OperandKind::Label, X64Register::RAX, X64XmmReg::XMM0, 0, std::move(name) };
}

X64Operand X64Operand::makeSymbol(std::string name)
{
    return X64Operand { X64OperandKind::Symbol, X64Register::RAX, X64XmmReg::XMM0, 0, std::move(name) };
}

X64Operand X64Operand::makeRipSymbol(std::string name)
{
    return X64Operand { X64OperandKind::RipSymbol, X64Register::RAX, X64XmmReg::XMM0, 0, std::move(name) };
}

X64Machine::X64Machine(const compiler::target::TargetInfo& target)
    : target_(target)
{
}

X64Module X64Machine::lower(const compiler::ssa::SSAModule& ssa) const
{
    X64Module mir;
    mir.relocationModel  = target_.codeModel;
    mir.functionSections = target_.functionSections;
    mir.weakUndefSymbols = ssa.weakUndefSymbols;
    const std::unordered_set<std::string> weakUndefSet(ssa.weakUndefSymbols.begin(), ssa.weakUndefSymbols.end());
    mir.globals.reserve(ssa.globals.size());
    for (const compiler::ssa::SSAGlobal& g : ssa.globals) {
        mir.globals.push_back(X64Global { g.symbolName, toX64Section(g.section), g.sizeBytes, g.alignBytes, g.bytes,
            g.relocations, g.comdatGroup, g.isWeak, g.isLocal });
    }
    mir.functions.reserve(ssa.functions.size());
    for (const compiler::ssa::SSAFunction& ssaFn : ssa.functions) {
        mir.functions.push_back(lowerOneFunction(target_, weakUndefSet, ssaFn));
    }
    return mir;
}

uint32_t X64Machine::optimizeMIR(X64Module& mir, compiler::target::OptLevel level)
{
    if (level == compiler::target::OptLevel::O0) {
        return 0u;
    }
    uint32_t removed = 0u;
    for (size_t i = 0u; i < mir.functions.size(); ++i) {
        removed += optimizeFunctionMIR(mir.functions[i]);
    }
    return removed;
}

} // namespace compiler::x64
/// @endcond
