/**
 * @file X64LowerExpr.cpp
 * @brief x86-64 lowering for cast, unary, and binary SSA expressions.
 */
#include "X64MachineInternal.hpp"

#include <array>
#include <string>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Map a BinaryOp comparison to its X64Condition code.
 * @param op Binary comparison operator.
 * @param isUnsigned True for unsigned comparison condition codes.
 * @return Matching X64Condition.
 */
X64Condition comparisonToCondition(compiler::parse::BinaryOp op, bool isUnsigned)
{
    switch (op) {
    case compiler::parse::BinaryOp::Eq:
        return X64Condition::Equal;
    case compiler::parse::BinaryOp::Ne:
        return X64Condition::NotEqual;
    case compiler::parse::BinaryOp::Lt:
        return isUnsigned ? X64Condition::Below : X64Condition::Less;
    case compiler::parse::BinaryOp::Le:
        return isUnsigned ? X64Condition::BelowEqual : X64Condition::LessEqual;
    case compiler::parse::BinaryOp::Gt:
        return isUnsigned ? X64Condition::Above : X64Condition::Greater;
    case compiler::parse::BinaryOp::Ge:
        return isUnsigned ? X64Condition::AboveEqual : X64Condition::GreaterEqual;
    default:
        return X64Condition::Equal;
    }
}

/**
 * @brief Lower unsigned 64-bit integer to SSE float/double conversion.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA Cast instruction.
 */
void emitCastU64ToFloat(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    // [Intel SDM] Unsigned 64-bit to SSE float/double via conditional halving.
    const bool dst32          = (inst.sizeBytes == 4u);
    const X64Mnemonic cvt     = dst32 ? X64Mnemonic::Cvtsi2ss : X64Mnemonic::Cvtsi2sd;
    const std::string tag     = std::to_string(ctx.internalLabelSeq++);
    const std::string lblBig  = blockLabel(ctx.ssaFn.symbolName, bbId) + ".u64f_big_" + tag;
    const std::string lblDone = blockLabel(ctx.ssaFn.symbolName, bbId) + ".u64f_done_" + tag;
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Test, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Less, X64Operand::makeLabel(lblBig), {},
            RelocationKind::None });
    emitInst(ctx,
        X64Instruction { cvt, X64Width::Bits64, {}, X64Operand::makeXmm(X64XmmReg::XMM0),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Jmp, X64Width::Bits64, {}, X64Operand::makeLabel(lblDone), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Label, X64Width::Bits64, {}, X64Operand::makeLabel(lblBig), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RDX),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RCX),
            X64Operand::makeImm(1), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::ShrCl, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RDX), {},
            RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::And, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeImm(1), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Or, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RDX),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { cvt, X64Width::Bits64, {}, X64Operand::makeXmm(X64XmmReg::XMM0),
            X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { dst32 ? X64Mnemonic::Addss : X64Mnemonic::Addsd, widthFromBytes(inst.sizeBytes), {},
            X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Label, X64Width::Bits64, {}, X64Operand::makeLabel(lblDone), {}, RelocationKind::None });
}

/**
 * @brief Lower SSE float/double to unsigned 64-bit integer conversion.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA Cast instruction.
 */
void emitCastFloatToU64(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    const bool src32          = (inst.srcSizeBytes == 4u);
    const X64Mnemonic cvt     = src32 ? X64Mnemonic::Cvttss2si : X64Mnemonic::Cvttsd2si;
    const std::string tag     = std::to_string(ctx.internalLabelSeq++);
    const std::string lblBig  = blockLabel(ctx.ssaFn.symbolName, bbId) + ".fu64_big_" + tag;
    const std::string lblDone = blockLabel(ctx.ssaFn.symbolName, bbId) + ".fu64_done_" + tag;
    const int64_t pow2_63Bits
        = src32 ? static_cast<int64_t>(0x5F000000ULL) : static_cast<int64_t>(0x43E0000000000000ULL);
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RCX),
            X64Operand::makeImm(pow2_63Bits), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { src32 ? X64Mnemonic::MovdXmmGpr : X64Mnemonic::MovqXmmGpr, widthFromBytes(inst.srcSizeBytes),
            {}, X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { src32 ? X64Mnemonic::Ucomiss : X64Mnemonic::Ucomisd, widthFromBytes(inst.srcSizeBytes), {},
            X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::AboveEqual, X64Operand::makeLabel(lblBig),
            {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { cvt, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Jmp, X64Width::Bits64, {}, X64Operand::makeLabel(lblDone), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Label, X64Width::Bits64, {}, X64Operand::makeLabel(lblBig), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { src32 ? X64Mnemonic::Subss : X64Mnemonic::Subsd, widthFromBytes(inst.srcSizeBytes), {},
            X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { cvt, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RDX),
            X64Operand::makeImm(static_cast<int64_t>(1ULL << 63u)), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Or, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Label, X64Width::Bits64, {}, X64Operand::makeLabel(lblDone), {}, RelocationKind::None });
}

/**
 * @brief Lower SSE float/double to bool conversion (NaN evaluates to true).
 * @param ctx Lowering context.
 * @param inst SSA Cast instruction.
 */
void emitCastFloatToBool(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const bool src32 = (inst.srcSizeBytes == 4u);
    emitInst(ctx,
        X64Instruction { src32 ? X64Mnemonic::Xorps : X64Mnemonic::Xorpd, widthFromBytes(inst.srcSizeBytes), {},
            X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { src32 ? X64Mnemonic::Ucomiss : X64Mnemonic::Ucomisd, widthFromBytes(inst.srcSizeBytes), {},
            X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::NotEqual,
            X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Parity,
            X64Operand::makeReg(X64Register::RDX), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Or, X64Width::Bits32, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
}

/**
 * @brief Lower floating-point to floating-point Cast.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerCastFloatToFloat(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const X64Mnemonic srcLoad  = (inst.srcSizeBytes == 4u) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
    const X64Mnemonic dstStore = (inst.sizeBytes == 4u) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
    emitOp(ctx, srcLoad, widthFromBytes(inst.srcSizeBytes), X64Operand::makeXmm(X64XmmReg::XMM0),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[0]]));
    if ((inst.srcSizeBytes == 4u) && (inst.sizeBytes == 8u)) {
        emitOp(ctx, X64Mnemonic::Cvtss2sd, X64Width::Bits64, X64Operand::makeXmm(X64XmmReg::XMM0),
            X64Operand::makeXmm(X64XmmReg::XMM0));
    } else if ((inst.srcSizeBytes == 8u) && (inst.sizeBytes == 4u)) {
        emitOp(ctx, X64Mnemonic::Cvtsd2ss, X64Width::Bits32, X64Operand::makeXmm(X64XmmReg::XMM0),
            X64Operand::makeXmm(X64XmmReg::XMM0));
    }
    // No action required for remaining cases.
    emitOp(ctx, dstStore, widthFromBytes(inst.sizeBytes),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]), X64Operand::makeXmm(X64XmmReg::XMM0));
}

/**
 * @brief Lower integer to floating-point Cast.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerCastIntToFloat(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    const bool dst32 = (inst.sizeBytes == 4u);
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        loadValue(ctx, inst.operands[0]));
    if ((inst.srcSizeBytes == 8u) && inst.srcUnsigned) {
        emitCastU64ToFloat(ctx, bbId, inst);
    } else {
        emitExtendTo64(ctx, X64Register::RAX, inst.srcSizeBytes, inst.srcUnsigned);
        emitOp(ctx, dst32 ? X64Mnemonic::Cvtsi2ss : X64Mnemonic::Cvtsi2sd, X64Width::Bits64,
            X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeReg(X64Register::RAX));
    }
    emitOp(ctx, dst32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd, widthFromBytes(inst.sizeBytes),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]), X64Operand::makeXmm(X64XmmReg::XMM0));
}

/**
 * @brief Lower floating-point to integer Cast.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerCastFloatToInt(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    const bool src32 = (inst.srcSizeBytes == 4u);
    emitOp(ctx, src32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd, widthFromBytes(inst.srcSizeBytes),
        X64Operand::makeXmm(X64XmmReg::XMM0),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[0]]));
    if (inst.type == compiler::parse::TypeKind::Bool) {
        emitCastFloatToBool(ctx, inst);
    } else if ((inst.sizeBytes == 8u) && inst.isUnsigned) {
        emitCastFloatToU64(ctx, bbId, inst);
    } else {
        emitOp(ctx, src32 ? X64Mnemonic::Cvttss2si : X64Mnemonic::Cvttsd2si, X64Width::Bits64,
            X64Operand::makeReg(X64Register::RAX), X64Operand::makeXmm(X64XmmReg::XMM0));
        emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    }
    storeValue(ctx, inst.id, X64Register::RAX);
}

/**
 * @brief Lower floating-point unary negation via sign-bit XOR.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerFloatNegate(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const bool is32         = (inst.sizeBytes == 4u);
    const X64Width w        = widthFromBytes(inst.sizeBytes);
    const X64Mnemonic movFp = is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
    const int64_t signBit   = is32 ? static_cast<int64_t>(0x80000000ULL) : static_cast<int64_t>(0x8000000000000000ULL);
    emitOp(ctx, movFp, w, X64Operand::makeXmm(X64XmmReg::XMM0),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[0]]));
    emitOp(
        ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(signBit));
    emitOp(ctx, is32 ? X64Mnemonic::MovdXmmGpr : X64Mnemonic::MovqXmmGpr, w, X64Operand::makeXmm(X64XmmReg::XMM1),
        X64Operand::makeReg(X64Register::RAX));
    emitOp(ctx, is32 ? X64Mnemonic::Xorps : X64Mnemonic::Xorpd, w, X64Operand::makeXmm(X64XmmReg::XMM0),
        X64Operand::makeXmm(X64XmmReg::XMM1));
    emitOp(ctx, movFp, w, X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]),
        X64Operand::makeXmm(X64XmmReg::XMM0));
}

/**
 * @brief Expand scalar comparison flags into a partial ordering [expr.spaceship].
 * @param ctx Instruction output context.
 * @satisfies REQ-CPP23-7-02-L21
 */
void emitFloatOrdering(LowerCtx& ctx)
{
    const X64Operand greater   = X64Operand::makeReg(X64Register::RAX);
    const X64Operand less      = X64Operand::makeReg(X64Register::RCX);
    const X64Operand unordered = X64Operand::makeReg(X64Register::RDX);
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Above, greater, {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Below, less, {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction {
            X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Parity, unordered, {}, RelocationKind::None });
    emitOp(ctx, X64Mnemonic::Movzx8To64, X64Width::Bits64, greater, greater);
    emitOp(ctx, X64Mnemonic::Movzx8To64, X64Width::Bits64, less, less);
    emitOp(ctx, X64Mnemonic::Movzx8To64, X64Width::Bits64, unordered, unordered);
    emitOp(ctx, X64Mnemonic::Sub, X64Width::Bits64, greater, less);
    // UCOMIS sets carry and parity for NaN. Map that -1 to partial_ordering code 2.
    emitOp(ctx, X64Mnemonic::Add, X64Width::Bits64, greater, unordered);
    emitOp(ctx, X64Mnemonic::Add, X64Width::Bits64, unordered, unordered);
    emitOp(ctx, X64Mnemonic::Add, X64Width::Bits64, greater, unordered);
}

/**
 * @brief Emit one ordered or unordered floating-point comparison sequence.
 * @param ctx Lowering context.
 * @param ucomi Ucomiss or Ucomisd mnemonic.
 * @param w Operand width.
 * @param op Binary comparison operator.
 */
void emitFloatCompare(LowerCtx& ctx, X64Mnemonic ucomi, X64Width w, compiler::parse::BinaryOp op)
{
    const bool swap = (op == compiler::parse::BinaryOp::Lt) || (op == compiler::parse::BinaryOp::Le);
    emitInst(ctx,
        X64Instruction { ucomi, w, {}, X64Operand::makeXmm(swap ? X64XmmReg::XMM1 : X64XmmReg::XMM0),
            X64Operand::makeXmm(swap ? X64XmmReg::XMM0 : X64XmmReg::XMM1), RelocationKind::None });
    if (op == compiler::parse::BinaryOp::Spaceship) {
        emitFloatOrdering(ctx);
        return;
    }
    if ((op == compiler::parse::BinaryOp::Eq) || (op == compiler::parse::BinaryOp::Ne)) {
        const bool isEq = (op == compiler::parse::BinaryOp::Eq);
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, isEq ? X64Condition::Equal : X64Condition::NotEqual,
                X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, isEq ? X64Condition::NotParity : X64Condition::Parity,
                X64Operand::makeReg(X64Register::RDX), {}, RelocationKind::None });
        emitInst(ctx,
            X64Instruction { isEq ? X64Mnemonic::And : X64Mnemonic::Or, X64Width::Bits32, {},
                X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
    } else {
        const bool isInclusive = (op == compiler::parse::BinaryOp::Le) || (op == compiler::parse::BinaryOp::Ge);
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8,
                isInclusive ? X64Condition::AboveEqual : X64Condition::Above, X64Operand::makeReg(X64Register::RAX), {},
                RelocationKind::None });
    }
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
}

/**
 * @brief Return the SSE2 scalar arithmetic mnemonic for a binary operator.
 * @param op Binary operator.
 * @param is32 True for single-precision, false for double-precision.
 * @return Matching SSE2 arithmetic mnemonic.
 */
X64Mnemonic floatArithMnem(compiler::parse::BinaryOp op, bool is32)
{
    switch (op) {
    case compiler::parse::BinaryOp::Sub:
    case compiler::parse::BinaryOp::CompoundSub:
        return is32 ? X64Mnemonic::Subss : X64Mnemonic::Subsd;
    case compiler::parse::BinaryOp::Mul:
    case compiler::parse::BinaryOp::CompoundMul:
        return is32 ? X64Mnemonic::Mulss : X64Mnemonic::Mulsd;
    case compiler::parse::BinaryOp::Div:
    case compiler::parse::BinaryOp::CompoundDiv:
        return is32 ? X64Mnemonic::Divss : X64Mnemonic::Divsd;
    default:
        return is32 ? X64Mnemonic::Addss : X64Mnemonic::Addsd;
    }
}

/**
 * @brief Lower an SSE2 scalar floating-point Binary instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerFloatBinary(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    const bool is32         = (inst.sizeBytes == 4u);
    const X64Width w        = widthFromBytes(inst.sizeBytes);
    const X64Mnemonic movFp = is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
    emitOp(ctx, movFp, w, X64Operand::makeXmm(X64XmmReg::XMM0),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[0]]));
    emitOp(ctx, movFp, w, X64Operand::makeXmm(X64XmmReg::XMM1),
        X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.operands[1]]));
    if (inst.srcIsFloat) {
        // [IEEE-754 / Intel SDM] NaN-safe scalar floating-point comparisons.
        emitFloatCompare(ctx, is32 ? X64Mnemonic::Ucomiss : X64Mnemonic::Ucomisd, w, inst.binaryOp);
        storeValue(ctx, inst.id, X64Register::RAX);
        return;
    }
    emitOp(ctx, floatArithMnem(inst.binaryOp, is32), w, X64Operand::makeXmm(X64XmmReg::XMM0),
        X64Operand::makeXmm(X64XmmReg::XMM1));
    emitOp(ctx, movFp, w, X64Operand::makeMem(X64Register::RBP, ctx.valueOffsets[inst.id]),
        X64Operand::makeXmm(X64XmmReg::XMM0));
}

/**
 * @brief Emit integer division or modulo using RDX:RAX and RCX.
 * @param ctx Lowering context.
 * @param opWidth Operand width.
 * @param inst SSA instruction.
 */
void emitIntDivMod(LowerCtx& ctx, X64Width opWidth, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.isUnsigned) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Xor, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RDX),
                X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
        emitInst(ctx,
            X64Instruction {
                X64Mnemonic::Div, opWidth, {}, X64Operand::makeReg(X64Register::RCX), {}, RelocationKind::None });
    } else {
        emitInst(ctx,
            X64Instruction { opWidth == X64Width::Bits32 ? X64Mnemonic::Cdq : X64Mnemonic::Cqo, opWidth, {}, {}, {},
                RelocationKind::None });
        emitInst(ctx,
            X64Instruction {
                X64Mnemonic::Idiv, opWidth, {}, X64Operand::makeReg(X64Register::RCX), {}, RelocationKind::None });
    }
    if ((inst.binaryOp == compiler::parse::BinaryOp::Mod)
        || (inst.binaryOp == compiler::parse::BinaryOp::CompoundMod)) {
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Mov, opWidth, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
    }
}

/**
 * @brief Emit integer three-way spaceship comparison producing -1, 0, or 1.
 * @param ctx Lowering context.
 * @param opWidth Operand width.
 * @param isUnsigned True for unsigned ordering.
 */
void emitIntSpaceship(LowerCtx& ctx, X64Width opWidth, bool isUnsigned)
{
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Cmp, opWidth, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, isUnsigned ? X64Condition::Above : X64Condition::Greater,
            X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, isUnsigned ? X64Condition::Below : X64Condition::Less,
            X64Operand::makeReg(X64Register::RCX), {}, RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RCX),
            X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Sub, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
}

/**
 * @brief Map basic integer binary operators to their X64Mnemonic.
 * @param op Binary operator.
 * @param outMnem Receives matched mnemonic.
 * @return True if op is a simple RAX/RCX ALU instruction.
 */
bool lookupIntAluMnem(compiler::parse::BinaryOp op, X64Mnemonic& outMnem)
{
    struct Entry {
        compiler::parse::BinaryOp op;
        X64Mnemonic mnem;
    };
    static const std::array<Entry, 12> kTable = { {
        { compiler::parse::BinaryOp::Add, X64Mnemonic::Add },
        { compiler::parse::BinaryOp::CompoundAdd, X64Mnemonic::Add },
        { compiler::parse::BinaryOp::Sub, X64Mnemonic::Sub },
        { compiler::parse::BinaryOp::CompoundSub, X64Mnemonic::Sub },
        { compiler::parse::BinaryOp::Mul, X64Mnemonic::Imul },
        { compiler::parse::BinaryOp::CompoundMul, X64Mnemonic::Imul },
        { compiler::parse::BinaryOp::BitAnd, X64Mnemonic::And },
        { compiler::parse::BinaryOp::CompoundBitAnd, X64Mnemonic::And },
        { compiler::parse::BinaryOp::BitOr, X64Mnemonic::Or },
        { compiler::parse::BinaryOp::CompoundBitOr, X64Mnemonic::Or },
        { compiler::parse::BinaryOp::BitXor, X64Mnemonic::Xor },
        { compiler::parse::BinaryOp::CompoundBitXor, X64Mnemonic::Xor },
    } };
    for (const Entry& e : kTable) {
        if (e.op == op) {
            outMnem = e.mnem;
            return true;
        }
    }
    return false;
}

/**
 * @brief Return true when op is an integer relational or equality comparison operator.
 * @param op Binary operator.
 * @return True for ==, !=, <, <=, >, >=.
 */
bool isIntCompareOp(compiler::parse::BinaryOp op)
{
    return (op == compiler::parse::BinaryOp::Eq) || (op == compiler::parse::BinaryOp::Ne)
        || (op == compiler::parse::BinaryOp::Lt) || (op == compiler::parse::BinaryOp::Le)
        || (op == compiler::parse::BinaryOp::Gt) || (op == compiler::parse::BinaryOp::Ge);
}

/**
 * @brief Return true when op is an integer division or modulo operator.
 * @param op Binary operator.
 * @return True for /, %, /=, %=.
 */
bool isIntDivModOp(compiler::parse::BinaryOp op)
{
    return (op == compiler::parse::BinaryOp::Div) || (op == compiler::parse::BinaryOp::Mod)
        || (op == compiler::parse::BinaryOp::CompoundDiv) || (op == compiler::parse::BinaryOp::CompoundMod);
}

/**
 * @brief Emit integer comparison, shift, div/mod, or ALU operation on RAX and RCX.
 * @param ctx Lowering context.
 * @param opWidth Operand width.
 * @param inst SSA instruction.
 * @return True if result is already zero-extended boolean comparison output.
 */
bool emitIntBinaryBody(LowerCtx& ctx, X64Width opWidth, const compiler::ssa::SSAInstruction& inst)
{
    X64Mnemonic aluMnem = X64Mnemonic::Add;
    if (lookupIntAluMnem(inst.binaryOp, aluMnem)) {
        emitOp(ctx, aluMnem, opWidth, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX));
        return false;
    }
    if (isIntDivModOp(inst.binaryOp)) {
        emitIntDivMod(ctx, opWidth, inst);
        return false;
    }
    if (isIntCompareOp(inst.binaryOp)) {
        emitOp(ctx, X64Mnemonic::Cmp, opWidth, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RCX));
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, comparisonToCondition(inst.binaryOp, inst.isUnsigned),
                X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
        emitOp(ctx, X64Mnemonic::Movzx8To64, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX));
        return true;
    }
    if ((inst.binaryOp == compiler::parse::BinaryOp::Shl)
        || (inst.binaryOp == compiler::parse::BinaryOp::CompoundShl)) {
        emitOp(ctx, X64Mnemonic::ShlCl, opWidth, X64Operand::makeReg(X64Register::RAX), {});
        return false;
    }
    if ((inst.binaryOp == compiler::parse::BinaryOp::Shr)
        || (inst.binaryOp == compiler::parse::BinaryOp::CompoundShr)) {
        emitOp(ctx, inst.isUnsigned ? X64Mnemonic::ShrCl : X64Mnemonic::SarCl, opWidth,
            X64Operand::makeReg(X64Register::RAX), {});
        return false;
    }
    if (inst.binaryOp == compiler::parse::BinaryOp::Spaceship) {
        emitIntSpaceship(ctx, opWidth, inst.isUnsigned);
        return true;
    }
    if (inst.binaryOp == compiler::parse::BinaryOp::Comma) {
        emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RCX));
    }
    return false;
}

} // namespace

void lowerCast(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.srcIsFloat && inst.isFloat) {
        lowerCastFloatToFloat(ctx, inst);
        return;
    }
    if (!inst.srcIsFloat && inst.isFloat) {
        lowerCastIntToFloat(ctx, bbId, inst);
        return;
    }
    if (inst.srcIsFloat && !inst.isFloat) {
        lowerCastFloatToInt(ctx, bbId, inst);
        return;
    }
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        loadValue(ctx, inst.operands[0]));
    if (inst.type == compiler::parse::TypeKind::Bool) {
        emitOp(ctx, X64Mnemonic::Test, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX));
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::NotEqual,
                X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
        emitOp(ctx, X64Mnemonic::Movzx8To64, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX));
    } else {
        emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    }
    storeValue(ctx, inst.id, X64Register::RAX);
}

void lowerUnary(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.isFloat && (inst.unaryOp == compiler::parse::UnaryOp::Negate)) {
        lowerFloatNegate(ctx, inst);
        return;
    }
    emitOp(ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        loadValue(ctx, inst.operands[0]));
    const X64Width opWidth = ((inst.sizeBytes <= 4u) && (inst.type != compiler::parse::TypeKind::Int64))
        ? X64Width::Bits32
        : X64Width::Bits64;
    if (inst.unaryOp == compiler::parse::UnaryOp::Negate) {
        emitOp(ctx, X64Mnemonic::Neg, opWidth, X64Operand::makeReg(X64Register::RAX), {});
        emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    } else if (inst.unaryOp == compiler::parse::UnaryOp::BitNot) {
        emitOp(ctx, X64Mnemonic::Not, opWidth, X64Operand::makeReg(X64Register::RAX), {});
        emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    } else if (inst.unaryOp != compiler::parse::UnaryOp::Plus) {
        emitOp(ctx, X64Mnemonic::Test, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX));
        emitInst(ctx,
            X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Equal,
                X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
        emitOp(ctx, X64Mnemonic::Movzx8To64, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeReg(X64Register::RAX));
    }
    // No action required for remaining cases.
    storeValue(ctx, inst.id, X64Register::RAX);
}

void lowerBinary(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    if (inst.isFloat || inst.srcIsFloat) {
        lowerFloatBinary(ctx, inst);
        return;
    }
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
            loadValue(ctx, inst.operands[0]), RelocationKind::None });
    emitInst(ctx,
        X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RCX),
            loadValue(ctx, inst.operands[1]), RelocationKind::None });
    const X64Width opWidth = ((inst.sizeBytes <= 4u) && (inst.type != compiler::parse::TypeKind::Int64))
        ? X64Width::Bits32
        : X64Width::Bits64;
    if (!emitIntBinaryBody(ctx, opWidth, inst)) {
        emitExtendTo64(ctx, X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
    }
    storeValue(ctx, inst.id, X64Register::RAX);
}

} // namespace compiler::x64
/// @endcond
