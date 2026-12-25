/**
 * @file SSAOptimizerConstFold.cpp
 * @brief Constant folding, algebraic simplification, and branch folding pass for SSAOptimizer.
 */
#include "SSAOptimizerInternal.hpp"

#include <bit>
#include <cmath>
#include <limits>

/// @cond INTERNAL
namespace compiler::ssa {
namespace {

/**
 * @brief Truncate or extend a 64-bit integer according to SSA byte width and signedness.
 * @param value Raw 64-bit value.
 * @param sizeBytes Target width (1, 2, 4, or 8 bytes).
 * @param isUnsigned True for zero extension, false for sign extension.
 * @return Masked and extended 64-bit signed integer.
 */
int64_t maskWidth(int64_t value, uint64_t sizeBytes, bool isUnsigned)
{
    switch (sizeBytes) {
    case 1:
        return isUnsigned ? static_cast<int64_t>(static_cast<uint8_t>(value))
                          : static_cast<int64_t>(static_cast<int8_t>(value));
    case 2:
        return isUnsigned ? static_cast<int64_t>(static_cast<uint16_t>(value))
                          : static_cast<int64_t>(static_cast<int16_t>(value));
    case 4:
        return isUnsigned ? static_cast<int64_t>(static_cast<uint32_t>(value))
                          : static_cast<int64_t>(static_cast<int32_t>(value));
    default:
        return value;
    }
}

/**
 * @brief Decode raw IEEE-754 bits stored in a ConstFloat instruction.
 * @param inst ConstFloat instruction.
 * @return Decoded floating-point value as double.
 */
double decodeConstFloat(const SSAInstruction& inst)
{
    if (inst.type == compiler::parse::TypeKind::Float32) {
        return static_cast<double>(std::bit_cast<float>(static_cast<uint32_t>(inst.immValue)));
    }
    return std::bit_cast<double>(static_cast<uint64_t>(inst.immValue));
}

/**
 * @brief Encode a floating-point value into raw IEEE-754 bits for ConstFloat.
 * @param value Floating-point value.
 * @param kind Target scalar TypeKind.
 * @return Bit-pattern stored in immValue.
 */
int64_t encodeConstFloat(double value, compiler::parse::TypeKind kind)
{
    if (kind == compiler::parse::TypeKind::Float32) {
        return static_cast<int64_t>(std::bit_cast<uint32_t>(static_cast<float>(value)));
    }
    return std::bit_cast<int64_t>(value);
}

/**
 * @brief Fold a floating-point to floating-point cast instruction.
 * @param inst Cast instruction to rewrite.
 * @param state Mutable constant folding state.
 */
void foldFloatToFloatCast(SSAInstruction& inst, detail::ConstFoldState& state)
{
    const decltype((state.constFloats).end()) fit = state.constFloats.find(inst.operands[0]);
    if (fit != state.constFloats.end()) {
        const double v = (inst.type == compiler::parse::TypeKind::Float32)
            ? static_cast<double>(static_cast<float>(fit->second))
            : fit->second;
        inst.opcode    = SSAOpcode::ConstFloat;
        inst.immValue  = encodeConstFloat(v, inst.type);
        inst.operands.clear();
        state.constFloats[inst.id] = v;
        ++state.stats.foldedConstants;
        state.changed = true;
    } else if (inst.sizeBytes == inst.srcSizeBytes) {
        state.replacements[inst.id] = inst.operands[0];
        ++state.stats.foldedConstants;
        state.changed = true;
    } else {
        // Non-constant narrowing or widening float cast cannot fold.
    }
}

/**
 * @brief Fold an integer to floating-point cast instruction.
 * @param inst Cast instruction to rewrite.
 * @param state Mutable constant folding state.
 */
void foldIntToFloatCast(SSAInstruction& inst, detail::ConstFoldState& state)
{
    const decltype((state.constValues).end()) iit = state.constValues.find(inst.operands[0]);
    if (iit == state.constValues.end()) {
        return;
    }
    const double v
        = inst.srcUnsigned ? static_cast<double>(static_cast<uint64_t>(iit->second)) : static_cast<double>(iit->second);
    const double narrowed
        = (inst.type == compiler::parse::TypeKind::Float32) ? static_cast<double>(static_cast<float>(v)) : v;
    inst.opcode   = SSAOpcode::ConstFloat;
    inst.immValue = encodeConstFloat(narrowed, inst.type);
    inst.operands.clear();
    state.constFloats[inst.id] = narrowed;
    ++state.stats.foldedConstants;
    state.changed = true;
}

/**
 * @brief Fold a floating-point to integer cast instruction.
 * @param inst Cast instruction to rewrite.
 * @param state Mutable constant folding state.
 */
void foldFloatToIntCast(SSAInstruction& inst, detail::ConstFoldState& state)
{
    const decltype((state.constFloats).end()) fit = state.constFloats.find(inst.operands[0]);
    if (fit == state.constFloats.end()) {
        return;
    }
    int64_t iv = 0;
    if (inst.type == compiler::parse::TypeKind::Bool) {
        iv = (std::isnan(fit->second) || (fit->second < 0.0) || (fit->second > 0.0)) ? 1 : 0;
    } else if (inst.isUnsigned) {
        iv = static_cast<int64_t>(static_cast<uint64_t>(fit->second));
    } else {
        iv = static_cast<int64_t>(fit->second);
    }
    iv              = maskWidth(iv, inst.sizeBytes, inst.isUnsigned);
    inst.opcode     = SSAOpcode::ConstInt;
    inst.immValue   = iv;
    inst.isFloat    = false;
    inst.srcIsFloat = false;
    inst.operands.clear();
    state.constValues[inst.id] = iv;
    ++state.stats.foldedConstants;
    state.changed = true;
}

/**
 * @brief Fold an integer to integer cast instruction or forward redundant casts.
 * @param inst Cast instruction to rewrite.
 * @param state Mutable constant folding state.
 */
void foldIntCast(SSAInstruction& inst, detail::ConstFoldState& state)
{
    const decltype((state.constValues).end()) it = state.constValues.find(inst.operands[0]);
    if (it != state.constValues.end()) {
        const int64_t folded = maskWidth(it->second, inst.sizeBytes, inst.isUnsigned);
        inst.opcode          = SSAOpcode::ConstInt;
        inst.immValue        = folded;
        inst.operands.clear();
        state.constValues[inst.id] = folded;
        ++state.stats.foldedConstants;
        state.changed = true;
        return;
    }
    const bool isNoOpCast = (inst.operands.size() == 1u) && (inst.sizeBytes == inst.srcSizeBytes)
        && (inst.isUnsigned == inst.srcUnsigned);
    if (isNoOpCast) {
        state.replacements[inst.id] = inst.operands[0];
        ++state.stats.foldedConstants;
        state.changed = true;
    }
}

/**
 * @brief Fold any Cast instruction when its operand is constant or cast is redundant.
 * @param inst Cast instruction to rewrite.
 * @param state Mutable constant folding state.
 */
void foldCastInst(SSAInstruction& inst, detail::ConstFoldState& state)
{
    if (inst.srcIsFloat && inst.isFloat) {
        foldFloatToFloatCast(inst, state);
    } else if (!inst.srcIsFloat && inst.isFloat) {
        foldIntToFloatCast(inst, state);
    } else if (inst.srcIsFloat && !inst.isFloat) {
        foldFloatToIntCast(inst, state);
    } else {
        foldIntCast(inst, state);
    }
}

/**
 * @brief Fold a Unary instruction over a constant operand.
 * @param inst Unary instruction to rewrite.
 * @param state Mutable constant folding state.
 */
void foldUnaryInst(SSAInstruction& inst, detail::ConstFoldState& state)
{
    if (inst.isFloat) {
        const decltype((state.constFloats).end()) fit = state.constFloats.find(inst.operands[0]);
        if ((fit != state.constFloats.end()) && (inst.unaryOp == compiler::parse::UnaryOp::Negate)) {
            const double v = (inst.type == compiler::parse::TypeKind::Float32)
                ? static_cast<double>(-static_cast<float>(fit->second))
                : -fit->second;
            inst.opcode    = SSAOpcode::ConstFloat;
            inst.immValue  = encodeConstFloat(v, inst.type);
            inst.operands.clear();
            state.constFloats[inst.id] = v;
            ++state.stats.foldedConstants;
            state.changed = true;
        }
        return;
    }
    const decltype((state.constValues).end()) it = state.constValues.find(inst.operands[0]);
    if (it == state.constValues.end()) {
        return;
    }
    int64_t v = it->second;
    if (inst.unaryOp == compiler::parse::UnaryOp::Negate) {
        v = -v;
    } else if (inst.unaryOp == compiler::parse::UnaryOp::BitNot) {
        v = static_cast<int64_t>(~static_cast<uint64_t>(v));
    } else if (inst.unaryOp == compiler::parse::UnaryOp::LogicalNot) {
        v = (v == 0) ? 1 : 0;
    } else {
        // Other unary operators leave v unchanged before masking.
    }
    v             = maskWidth(v, inst.sizeBytes, inst.isUnsigned);
    inst.opcode   = SSAOpcode::ConstInt;
    inst.immValue = v;
    inst.operands.clear();
    state.constValues[inst.id] = v;
    ++state.stats.foldedConstants;
    state.changed = true;
}

/**
 * @brief Compare two floating-point values for IEEE-754 ordered equality.
 * @param lv Left operand value.
 * @param rv Right operand value.
 * @return True when neither operand is NaN and values are equal.
 */
bool isFloatOrderedEqual(double lv, double rv)
{
    return !std::isnan(lv) && !std::isnan(rv) && !(lv < rv) && !(rv < lv);
}

/**
 * @brief Evaluate a floating-point relational or equality comparison.
 * @param op Comparison operator.
 * @param lv Left operand value.
 * @param rv Right operand value.
 * @return Comparison result when supported.
 */
detail::BoolFoldResult evalFloatComparison(compiler::parse::BinaryOp op, double lv, double rv)
{
    switch (op) {
    case compiler::parse::BinaryOp::Eq:
        return detail::BoolFoldResult { true, isFloatOrderedEqual(lv, rv) };
    case compiler::parse::BinaryOp::Ne:
        return detail::BoolFoldResult { true, !isFloatOrderedEqual(lv, rv) };
    case compiler::parse::BinaryOp::Lt:
        return detail::BoolFoldResult { true, lv < rv };
    case compiler::parse::BinaryOp::Le:
        return detail::BoolFoldResult { true, lv <= rv };
    case compiler::parse::BinaryOp::Gt:
        return detail::BoolFoldResult { true, lv > rv };
    case compiler::parse::BinaryOp::Ge:
        return detail::BoolFoldResult { true, lv >= rv };
    default:
        return detail::BoolFoldResult {};
    }
}

/**
 * @brief Evaluate a 32-bit IEEE-754 arithmetic binary operation.
 * @param op Binary arithmetic operator.
 * @param fl Left operand value.
 * @param fr Right operand value.
 * @return Arithmetic result promoted to double when foldable.
 */
detail::FloatFoldResult evalFloat32Binary(compiler::parse::BinaryOp op, float fl, float fr)
{
    switch (op) {
    case compiler::parse::BinaryOp::Add:
        return detail::FloatFoldResult { true, static_cast<double>(fl + fr) };
    case compiler::parse::BinaryOp::Sub:
        return detail::FloatFoldResult { true, static_cast<double>(fl - fr) };
    case compiler::parse::BinaryOp::Mul:
        return detail::FloatFoldResult { true, static_cast<double>(fl * fr) };
    case compiler::parse::BinaryOp::Div:
        if (!std::isnan(fr) && !(fr < 0.0f) && !(fr > 0.0f)) {
            return detail::FloatFoldResult {};
        }
        return detail::FloatFoldResult { true, static_cast<double>(fl / fr) };
    default:
        return detail::FloatFoldResult {};
    }
}

/**
 * @brief Evaluate a 64-bit IEEE-754 arithmetic binary operation.
 * @param op Binary arithmetic operator.
 * @param lv Left operand value.
 * @param rv Right operand value.
 * @return Arithmetic result when foldable.
 */
detail::FloatFoldResult evalFloat64Binary(compiler::parse::BinaryOp op, double lv, double rv)
{
    switch (op) {
    case compiler::parse::BinaryOp::Add:
        return detail::FloatFoldResult { true, lv + rv };
    case compiler::parse::BinaryOp::Sub:
        return detail::FloatFoldResult { true, lv - rv };
    case compiler::parse::BinaryOp::Mul:
        return detail::FloatFoldResult { true, lv * rv };
    case compiler::parse::BinaryOp::Div:
        if (!std::isnan(rv) && !(rv < 0.0) && !(rv > 0.0)) {
            return detail::FloatFoldResult {};
        }
        return detail::FloatFoldResult { true, lv / rv };
    default:
        return detail::FloatFoldResult {};
    }
}

/**
 * @brief Fold a floating-point Binary instruction with two constant operands.
 * @param inst Binary instruction to rewrite.
 * @param state Mutable constant folding state.
 */
void foldFloatBinary(SSAInstruction& inst, detail::ConstFoldState& state)
{
    const decltype((state.constFloats).end()) flit = state.constFloats.find(inst.operands[0]);
    const decltype((state.constFloats).end()) frit = state.constFloats.find(inst.operands[1]);
    if ((flit == state.constFloats.end()) || (frit == state.constFloats.end())) {
        return;
    }
    if (inst.srcIsFloat) {
        const detail::BoolFoldResult cmp = evalFloatComparison(inst.binaryOp, flit->second, frit->second);
        if (!cmp.ok) {
            return;
        }
        const int64_t iv = cmp.value ? 1 : 0;
        inst.opcode      = SSAOpcode::ConstInt;
        inst.immValue    = iv;
        inst.isFloat     = false;
        inst.srcIsFloat  = false;
        inst.operands.clear();
        state.constValues[inst.id] = iv;
        ++state.stats.foldedConstants;
        state.changed = true;
        return;
    }
    const detail::FloatFoldResult arith = (inst.type == compiler::parse::TypeKind::Float32)
        ? evalFloat32Binary(inst.binaryOp, static_cast<float>(flit->second), static_cast<float>(frit->second))
        : evalFloat64Binary(inst.binaryOp, flit->second, frit->second);
    if (!arith.ok) {
        return;
    }
    inst.opcode   = SSAOpcode::ConstFloat;
    inst.immValue = encodeConstFloat(arith.value, inst.type);
    inst.operands.clear();
    state.constFloats[inst.id] = arith.value;
    ++state.stats.foldedConstants;
    state.changed = true;
}

/**
 * @brief Evaluate signed or unsigned integer division or remainder safely.
 * @param op BinaryOp::Div or BinaryOp::Mod.
 * @param in Operand values and signedness.
 * @return Quotient or remainder when defined.
 */
detail::IntFoldResult evalIntDivOrMod(compiler::parse::BinaryOp op, const detail::IntBinaryInputs& in)
{
    if ((in.rv == 0) || (!in.isUnsigned && (in.lv == std::numeric_limits<int64_t>::min()) && (in.rv == -1))) {
        return detail::IntFoldResult {};
    }
    const uint64_t ul = static_cast<uint64_t>(in.lv);
    const uint64_t ur = static_cast<uint64_t>(in.rv);
    if (op == compiler::parse::BinaryOp::Div) {
        return detail::IntFoldResult { true, in.isUnsigned ? static_cast<int64_t>(ul / ur) : (in.lv / in.rv) };
    }
    return detail::IntFoldResult { true, in.isUnsigned ? static_cast<int64_t>(ul % ur) : (in.lv % in.rv) };
}

/**
 * @brief Evaluate left or right shift over 64-bit integer operands.
 * @param op BinaryOp::Shl or BinaryOp::Shr.
 * @param in Operand values and signedness.
 * @return Shifted integer result.
 */
int64_t evalIntShift(compiler::parse::BinaryOp op, const detail::IntBinaryInputs& in)
{
    const uint64_t ul    = static_cast<uint64_t>(in.lv);
    const uint64_t shift = static_cast<uint64_t>(in.rv) & 63ull;
    if (op == compiler::parse::BinaryOp::Shl) {
        return static_cast<int64_t>(ul << shift);
    }
    if (in.isUnsigned) {
        return static_cast<int64_t>(ul >> shift);
    }
    if (in.lv >= 0) {
        return static_cast<int64_t>(ul >> shift);
    }
    return static_cast<int64_t>(~((~ul) >> shift));
}

/**
 * @brief Evaluate signed or unsigned integer relational ordering operators.
 * @param op Ordering BinaryOp (Lt, Le, Gt, or Ge).
 * @param in Operand values and signedness.
 * @return 0 or 1 result when supported.
 */
detail::IntFoldResult evalIntRelational(compiler::parse::BinaryOp op, const detail::IntBinaryInputs& in)
{
    const uint64_t ul = static_cast<uint64_t>(in.lv);
    const uint64_t ur = static_cast<uint64_t>(in.rv);
    const bool lt     = in.isUnsigned ? (ul < ur) : (in.lv < in.rv);
    const bool eq     = (in.lv == in.rv);
    switch (op) {
    case compiler::parse::BinaryOp::Lt:
        return detail::IntFoldResult { true, lt ? 1 : 0 };
    case compiler::parse::BinaryOp::Le:
        return detail::IntFoldResult { true, (lt || eq) ? 1 : 0 };
    case compiler::parse::BinaryOp::Gt:
        return detail::IntFoldResult { true, (!lt && !eq) ? 1 : 0 };
    case compiler::parse::BinaryOp::Ge:
        return detail::IntFoldResult { true, !lt ? 1 : 0 };
    default:
        return detail::IntFoldResult {};
    }
}

/**
 * @brief Evaluate integer comparison operators.
 * @param op Comparison BinaryOp.
 * @param in Operand values and signedness.
 * @return 0 or 1 result when supported.
 */
detail::IntFoldResult evalIntComparison(compiler::parse::BinaryOp op, const detail::IntBinaryInputs& in)
{
    if (op == compiler::parse::BinaryOp::Eq) {
        return detail::IntFoldResult { true, (in.lv == in.rv) ? 1 : 0 };
    }
    if (op == compiler::parse::BinaryOp::Ne) {
        return detail::IntFoldResult { true, (in.lv != in.rv) ? 1 : 0 };
    }
    return evalIntRelational(op, in);
}

/**
 * @brief Evaluate integer arithmetic, bitwise, shift, or comparison binary operations.
 * @param op Binary operator.
 * @param in Operand values and signedness.
 * @return Folded result when operator and operands are valid.
 */
detail::IntFoldResult evalIntBinaryOp(compiler::parse::BinaryOp op, const detail::IntBinaryInputs& in)
{
    const uint64_t ul = static_cast<uint64_t>(in.lv);
    const uint64_t ur = static_cast<uint64_t>(in.rv);
    switch (op) {
    case compiler::parse::BinaryOp::Add:
        return detail::IntFoldResult { true, in.lv + in.rv };
    case compiler::parse::BinaryOp::Sub:
        return detail::IntFoldResult { true, in.lv - in.rv };
    case compiler::parse::BinaryOp::Mul:
        return detail::IntFoldResult { true, in.lv * in.rv };
    case compiler::parse::BinaryOp::Div:
    case compiler::parse::BinaryOp::Mod:
        return evalIntDivOrMod(op, in);
    case compiler::parse::BinaryOp::BitAnd:
        return detail::IntFoldResult { true, static_cast<int64_t>(ul & ur) };
    case compiler::parse::BinaryOp::BitOr:
        return detail::IntFoldResult { true, static_cast<int64_t>(ul | ur) };
    case compiler::parse::BinaryOp::BitXor:
        return detail::IntFoldResult { true, static_cast<int64_t>(ul ^ ur) };
    case compiler::parse::BinaryOp::Shl:
    case compiler::parse::BinaryOp::Shr:
        return detail::IntFoldResult { true, evalIntShift(op, in) };
    default:
        return evalIntComparison(op, in);
    }
}

/**
 * @brief Check whether a binary operator simplifies to its left operand for a constant right operand.
 * @param op Binary operator.
 * @param rv Constant right operand value.
 * @return True for identity right operands such as x + 0 or x * 1.
 */
bool isIdentityRhsConst(compiler::parse::BinaryOp op, int64_t rv)
{
    if (rv == 1) {
        return op == compiler::parse::BinaryOp::Mul;
    }
    if (rv != 0) {
        return false;
    }
    return (op == compiler::parse::BinaryOp::Add) || (op == compiler::parse::BinaryOp::Sub)
        || (op == compiler::parse::BinaryOp::BitOr) || (op == compiler::parse::BinaryOp::BitXor)
        || (op == compiler::parse::BinaryOp::Shl) || (op == compiler::parse::BinaryOp::Shr);
}

/**
 * @brief Check whether a binary operator simplifies to its right operand for a constant left operand.
 * @param op Binary operator.
 * @param lv Constant left operand value.
 * @return True for identity left operands such as 0 + x or 1 * x.
 */
bool isIdentityLhsConst(compiler::parse::BinaryOp op, int64_t lv)
{
    if (lv == 1) {
        return op == compiler::parse::BinaryOp::Mul;
    }
    if (lv != 0) {
        return false;
    }
    return (op == compiler::parse::BinaryOp::Add) || (op == compiler::parse::BinaryOp::BitOr)
        || (op == compiler::parse::BinaryOp::BitXor);
}

/**
 * @brief Check whether an integer binary instruction simplifies algebraically to constant zero.
 * @param inst Binary instruction to inspect.
 * @param state Constant folding state.
 * @return True for x * 0, x & 0, x - x, or x ^ x.
 */
bool isZeroResultBinary(const SSAInstruction& inst, const detail::ConstFoldState& state)
{
    const uint32_t lhsId = inst.operands[0];
    const uint32_t rhsId = inst.operands[1];
    if ((lhsId == rhsId)
        && ((inst.binaryOp == compiler::parse::BinaryOp::Sub)
            || (inst.binaryOp == compiler::parse::BinaryOp::BitXor))) {
        return true;
    }
    if ((inst.binaryOp != compiler::parse::BinaryOp::Mul) && (inst.binaryOp != compiler::parse::BinaryOp::BitAnd)) {
        return false;
    }
    const decltype((state.constValues).end()) lit = state.constValues.find(lhsId);
    const decltype((state.constValues).end()) rit = state.constValues.find(rhsId);
    return ((lit != state.constValues.end()) && (lit->second == 0))
        || ((rit != state.constValues.end()) && (rit->second == 0));
}

/**
 * @brief Apply algebraic identity and absorbing-zero simplifications to an integer Binary instruction.
 * @param inst Binary instruction to simplify.
 * @param state Mutable constant folding state.
 */
void foldIntBinaryAlgebraic(SSAInstruction& inst, detail::ConstFoldState& state)
{
    const uint32_t lhsId                          = inst.operands[0];
    const uint32_t rhsId                          = inst.operands[1];
    const decltype((state.constValues).end()) lit = state.constValues.find(lhsId);
    const decltype((state.constValues).end()) rit = state.constValues.find(rhsId);
    if ((rit != state.constValues.end()) && isIdentityRhsConst(inst.binaryOp, rit->second)) {
        state.replacements[inst.id] = lhsId;
        ++state.stats.foldedConstants;
        state.changed = true;
    } else if ((lit != state.constValues.end()) && isIdentityLhsConst(inst.binaryOp, lit->second)) {
        state.replacements[inst.id] = rhsId;
        ++state.stats.foldedConstants;
        state.changed = true;
    } else if (isZeroResultBinary(inst, state)) {
        inst.opcode   = SSAOpcode::ConstInt;
        inst.immValue = 0;
        inst.operands.clear();
        state.constValues[inst.id] = 0;
        ++state.stats.foldedConstants;
        state.changed = true;
    } else {
        // No algebraic simplification applies.
    }
}

/**
 * @brief Fold an integer or floating-point Binary instruction.
 * @param inst Binary instruction to simplify.
 * @param state Mutable constant folding state.
 */
void foldBinaryInst(SSAInstruction& inst, detail::ConstFoldState& state)
{
    if (inst.isFloat || inst.srcIsFloat) {
        foldFloatBinary(inst, state);
        return;
    }
    const decltype((state.constValues).end()) lit = state.constValues.find(inst.operands[0]);
    const decltype((state.constValues).end()) rit = state.constValues.find(inst.operands[1]);
    if ((lit != state.constValues.end()) && (rit != state.constValues.end())) {
        const detail::IntFoldResult folded
            = evalIntBinaryOp(inst.binaryOp, detail::IntBinaryInputs { lit->second, rit->second, inst.isUnsigned });
        if (folded.ok) {
            const int64_t masked = maskWidth(folded.value, inst.sizeBytes, inst.isUnsigned);
            inst.opcode          = SSAOpcode::ConstInt;
            inst.immValue        = masked;
            inst.operands.clear();
            state.constValues[inst.id] = masked;
            ++state.stats.foldedConstants;
            state.changed = true;
            return;
        }
    }
    foldIntBinaryAlgebraic(inst, state);
}

/**
 * @brief Simplify a CondBranch instruction with a constant condition into an unconditional Branch.
 * @param inst CondBranch instruction to simplify.
 * @param state Mutable constant folding state.
 */
void foldCondBranchInst(SSAInstruction& inst, detail::ConstFoldState& state)
{
    const decltype((state.constValues).end()) it = state.constValues.find(inst.operands[0]);
    if (it == state.constValues.end()) {
        return;
    }
    const uint32_t target = (it->second != 0) ? inst.targetBlockA : inst.targetBlockB;
    inst.opcode           = SSAOpcode::Branch;
    inst.operands.clear();
    inst.targetBlockA = target;
    inst.targetBlockB = 0;
    ++state.stats.foldedConstants;
    state.changed = true;
}

/**
 * @brief Propagate replacements and fold one SSA instruction.
 * @param inst Instruction to inspect and possibly rewrite.
 * @param state Mutable constant folding state.
 */
void foldInstruction(SSAInstruction& inst, detail::ConstFoldState& state)
{
    for (uint32_t& op : inst.operands) {
        op = detail::resolveReplacement(state.replacements, op);
    }
    if (inst.opcode == SSAOpcode::ConstInt) {
        state.constValues[inst.id] = inst.immValue;
    } else if (inst.opcode == SSAOpcode::ConstFloat) {
        state.constFloats[inst.id] = decodeConstFloat(inst);
    } else if ((inst.opcode == SSAOpcode::Cast) && !inst.operands.empty()) {
        foldCastInst(inst, state);
    } else if ((inst.opcode == SSAOpcode::Unary) && !inst.operands.empty()) {
        foldUnaryInst(inst, state);
    } else if ((inst.opcode == SSAOpcode::Binary) && (inst.operands.size() >= 2u)) {
        foldBinaryInst(inst, state);
    } else if ((inst.opcode == SSAOpcode::CondBranch) && !inst.operands.empty()) {
        foldCondBranchInst(inst, state);
    } else {
        // Other opcodes are not folded in this pass.
    }
}

} // namespace

namespace detail {

bool runConstFoldImpl(SSAFunction& fn, SSAOptStats& stats)
{
    ConstFoldState state(stats);
    for (SSABasicBlock& bb : fn.blocks) {
        for (SSAInstruction& inst : bb.instructions) {
            foldInstruction(inst, state);
        }
    }
    rewriteOperands(fn, state.replacements);
    return state.changed;
}

} // namespace detail
} // namespace compiler::ssa
/// @endcond
