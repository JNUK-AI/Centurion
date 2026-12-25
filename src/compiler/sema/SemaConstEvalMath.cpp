/**
 * @file SemaConstEvalMath.cpp
 * @brief Integer comparison, pointer relation, conversion, and bit-cast helpers for ConstEvalVM.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

/**
 * @brief Evaluate integer left or right shift with shift-count bounds check.
 * @param op BinaryOp::Shl or BinaryOp::Shr.
 * @param ctx Operand and promoted type context.
 * @param outValue Receives result APValue.
 * @return True when shift count is in [0, bitWidth).
 */
bool evalIntShift(compiler::parse::BinaryOp op, const IntBinaryCtx& ctx, APValue& outValue)
{
    if ((ctx.rv < 0) || (ctx.rv >= ctx.lhsBits)) {
        return false;
    }
    if (op == compiler::parse::BinaryOp::Shl) {
        if (ctx.lhsBits == 32) {
            const uint32_t shifted = static_cast<uint32_t>(ctx.lv) << static_cast<unsigned>(ctx.rv);
            const int64_t res
                = ctx.lhsUns ? static_cast<int64_t>(shifted) : static_cast<int64_t>(static_cast<int32_t>(shifted));
            outValue = APValue::makeInt(res, ctx.lhsUns, 32, ctx.opTy);
        } else {
            const uint64_t shifted = static_cast<uint64_t>(ctx.lv) << static_cast<unsigned>(ctx.rv);
            outValue               = APValue::makeInt(static_cast<int64_t>(shifted), ctx.lhsUns, 64, ctx.opTy);
        }
        return true;
    }
    const uint64_t shiftAmt = static_cast<uint64_t>(ctx.rv);
    if (ctx.lhsBits == 32) {
        const uint32_t base
            = ctx.lhsUns ? static_cast<uint32_t>(ctx.lv) : static_cast<uint32_t>(static_cast<int32_t>(ctx.lv));
        outValue = APValue::makeInt(static_cast<int64_t>(base >> shiftAmt), ctx.lhsUns, 32, ctx.opTy);
    } else {
        outValue = APValue::makeInt(
            static_cast<int64_t>(static_cast<uint64_t>(ctx.lv) >> shiftAmt), ctx.lhsUns, 64, ctx.opTy);
    }
    return true;
}

int64_t compareOrderedInt(const IntBinaryCtx& ctx)
{
    if (ctx.isUns) {
        const uint64_t ul = static_cast<uint64_t>(ctx.lv);
        const uint64_t ur = static_cast<uint64_t>(ctx.rv);
        return (ul < ur) ? -1 : ((ul > ur) ? 1 : 0);
    }
    return (ctx.lv < ctx.rv) ? -1 : ((ctx.lv > ctx.rv) ? 1 : 0);
}

/**
 * @brief Evaluate integer relational, equality, or three-way comparison.
 * @param op Comparison operator.
 * @param ctx Operand and promoted type context.
 * @param outValue Receives boolean or spaceship int32 result.
 * @return True when op is a comparison operator.
 */
bool evalIntCmp(compiler::parse::BinaryOp op, const IntBinaryCtx& ctx, APValue& outValue)
{
    const int64_t ord = compareOrderedInt(ctx);
    switch (op) {
    case compiler::parse::BinaryOp::Eq:
        outValue = APValue::makeBool(ord == 0);
        return true;
    case compiler::parse::BinaryOp::Ne:
        outValue = APValue::makeBool(ord != 0);
        return true;
    case compiler::parse::BinaryOp::Lt:
        outValue = APValue::makeBool(ord < 0);
        return true;
    case compiler::parse::BinaryOp::Le:
        outValue = APValue::makeBool(ord <= 0);
        return true;
    case compiler::parse::BinaryOp::Gt:
        outValue = APValue::makeBool(ord > 0);
        return true;
    case compiler::parse::BinaryOp::Ge:
        outValue = APValue::makeBool(ord >= 0);
        return true;
    case compiler::parse::BinaryOp::Spaceship:
        outValue
            = APValue::makeInt(ord, false, 32, compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
        return true;
    default:
        return false;
    }
}

/**
 * @brief Compare two pointer APValues using relational or spaceship operators.
 * @param op Relational operator.
 * @param lhs Left pointer value.
 * @param rhs Right pointer value.
 * @param outValue Receives comparison result.
 * @return True when both pointers address the same array and op is relational.
 */
bool evalPointerRel(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue)
{
    if (lhs.isFunctionPtr || rhs.isFunctionPtr || !sameArrayPointerPrefix(lhs, rhs)) {
        return false;
    }
    const uint64_t lIdx = lhs.path.back().index;
    const uint64_t rIdx = rhs.path.back().index;
    switch (op) {
    case compiler::parse::BinaryOp::Lt:
        outValue = APValue::makeBool(lIdx < rIdx);
        return true;
    case compiler::parse::BinaryOp::Le:
        outValue = APValue::makeBool(lIdx <= rIdx);
        return true;
    case compiler::parse::BinaryOp::Gt:
        outValue = APValue::makeBool(lIdx > rIdx);
        return true;
    case compiler::parse::BinaryOp::Ge:
        outValue = APValue::makeBool(lIdx >= rIdx);
        return true;
    case compiler::parse::BinaryOp::Spaceship:
        outValue = APValue::makeInt((lIdx < rIdx) ? -1 : ((lIdx > rIdx) ? 1 : 0), false, 32,
            compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
        return true;
    default:
        return false;
    }
}

/**
 * @brief Check whether a member pointer value is compared equal to a null literal.
 * @param val APValue representing potential null literal or null pointer.
 * @return True when val is a null pointer or integer 0.
 */
bool isNullMemberPtrOperand(const APValue& val)
{
    return ((val.kind == APValueKind::Pointer) && !val.isFunctionPtr && (val.objectId == 0))
        || ((val.kind == APValueKind::Int) && (val.intVal == 0));
}

/**
 * @brief Evaluate equality or inequality on member pointer APValues.
 * @param op BinaryOp::Eq or BinaryOp::Ne.
 * @param lhs Left operand value.
 * @param rhs Right operand value.
 * @param outValue Receives boolean result.
 * @return True when operand kinds are valid for member pointer comparison.
 */
bool evalMemberPtrBinary(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue)
{
    if ((op != compiler::parse::BinaryOp::Eq) && (op != compiler::parse::BinaryOp::Ne)) {
        return false;
    }
    bool eq = false;
    if ((lhs.kind == APValueKind::MemberPointer) && (rhs.kind == APValueKind::MemberPointer)) {
        eq = (lhs.memberName == rhs.memberName) && (lhs.memberName.empty() || (lhs.memberOwner == rhs.memberOwner));
    } else if ((lhs.kind == APValueKind::MemberPointer) && isNullMemberPtrOperand(rhs)) {
        eq = lhs.memberName.empty();
    } else if ((rhs.kind == APValueKind::MemberPointer) && isNullMemberPtrOperand(lhs)) {
        eq = rhs.memberName.empty();
    } else {
        return false;
    }
    outValue = APValue::makeBool((op == compiler::parse::BinaryOp::Eq) ? eq : !eq);
    return true;
}

/**
 * @brief Evaluate pointer conversion for convertAPValue.
 * @param src Source APValue.
 * @param target Target pointer or nullptr_t type.
 * @param out Receives converted APValue.
 * @return True when conversion is valid.
 */
bool convertToPointer(const APValue& src, const compiler::parse::Type& target, APValue& out)
{
    if (src.kind == APValueKind::Pointer) {
        out           = src;
        out.valueType = target;
        return true;
    }
    if ((src.kind == APValueKind::Int) && (src.intVal == 0)) {
        out = APValue::makeNullPtr(target);
        return true;
    }
    return false;
}

/**
 * @brief Evaluate member pointer conversion for convertAPValue.
 * @param src Source APValue.
 * @param target Target member pointer type.
 * @param out Receives converted APValue.
 * @return True when conversion is valid.
 */
bool convertToMemberPointer(const APValue& src, const compiler::parse::Type& target, APValue& out)
{
    if (src.kind == APValueKind::MemberPointer) {
        out           = src;
        out.valueType = target;
        return true;
    }
    if (isNullMemberPtrOperand(src)) {
        out = APValue::makeMemberPointer(target.structName, "", target);
        return true;
    }
    return false;
}

/**
 * @brief Evaluate floating-point conversion for convertAPValue.
 * @param src Source APValue.
 * @param target Target floating-point type.
 * @param out Receives converted APValue.
 * @return True when conversion is valid.
 */
bool convertToFloat(const APValue& src, const compiler::parse::Type& target, APValue& out)
{
    const bool isF32 = (target.base == compiler::parse::BaseTypeKind::Float32);
    double dv        = 0.0;
    if (!apValueToDouble(src, dv)) {
        return false;
    }
    out = APValue::makeFloat(dv, isF32, target);
    return true;
}

/**
 * @brief Evaluate integral or enum conversion for convertAPValue.
 * @param src Source APValue.
 * @param target Target integer or enum type.
 * @param out Receives converted APValue.
 * @return True when conversion is valid.
 */
bool convertToInt(const APValue& src, const compiler::parse::Type& target, APValue& out)
{
    bool isUns   = false;
    uint8_t bits = 32;
    integerMetrics(target, isUns, bits);
    if (src.kind == APValueKind::Int) {
        out = APValue::makeInt(src.intVal, isUns, bits, target);
        return true;
    }
    if (src.kind == APValueKind::Float) {
        if (!std::isfinite(src.floatVal)) {
            return false;
        }
        const int64_t iv
            = isUns ? static_cast<int64_t>(static_cast<uint64_t>(src.floatVal)) : static_cast<int64_t>(src.floatVal);
        out = APValue::makeInt(iv, isUns, bits, target);
        return true;
    }
    return false;
}

/**
 * @brief Check whether a candidate method signature matches a virtual base method.
 * @param candidate Method declared on a derived struct.
 * @param baseMethod Base virtual method declaration.
 * @return True when names and parameter rich types match.
 */
bool matchesVirtualSignature(
    const compiler::parse::FunctionDecl* candidate, const compiler::parse::FunctionDecl* baseMethod)
{
    if ((candidate == nullptr) || candidate->isConstructor || candidate->isDestructor) {
        return false;
    }
    if ((candidate->name != baseMethod->name) || (candidate->params.size() != baseMethod->params.size())) {
        return false;
    }
    for (size_t pi = 0; pi < candidate->params.size(); ++pi) {
        if (!(candidate->params[pi].richType == baseMethod->params[pi].richType)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Build a fully qualified name from scope segments and a leaf identifier.
 * @param qref Qualified reference expression node.
 * @return Colon-separated qualified identifier.
 */
std::string buildQualifiedRefName(const compiler::parse::QualifiedRefExpr* qref)
{
    std::string full;
    for (size_t i = 0; i < qref->scopes.size(); ++i) {
        if (i > 0) {
            full.append("::");
        }
        full.append(qref->scopes[i]);
    }
    if (!full.empty()) {
        full.append("::");
    }
    full.append(qref->name);
    return full;
}

/**
 * @brief Evaluate an integer literal expression into an APValue.
 * @param il Integer literal AST node.
 * @param outValue Receives integer APValue.
 * @return Always true.
 */
bool evalIntLiteral(const compiler::parse::IntLiteralExpr* il, APValue& outValue)
{
    compiler::parse::Type ty = il->richType;
    if ((ty.base != compiler::parse::BaseTypeKind::Bool) && !ty.isIntegral()) {
        ty = il->is64Bit ? compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64)
                         : compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
        if (il->isUnsigned) {
            ty.base = il->is64Bit ? compiler::parse::BaseTypeKind::UInt64 : compiler::parse::BaseTypeKind::UInt32;
        }
    }
    bool isUns   = false;
    uint8_t bits = 32;
    integerMetrics(ty, isUns, bits);
    outValue = APValue::makeInt(il->value, isUns, bits, ty);
    return true;
}

bool extractBitCastRawBits(const compiler::parse::CastExpr* cast, const APValue& inner, uint64_t& outBits)
{
    if (inner.kind == APValueKind::Int) {
        outBits = static_cast<uint64_t>(inner.intVal);
        return true;
    }
    if (inner.kind != APValueKind::Float) {
        return false;
    }
    if (cast->expr->richType.base == compiler::parse::BaseTypeKind::Float32) {
        const float f = static_cast<float>(inner.floatVal);
        uint32_t u    = 0;
        std::memcpy(&u, &f, sizeof(u));
        outBits = u;
        return true;
    }
    const double d = inner.floatVal;
    std::memcpy(&outBits, &d, sizeof(outBits));
    return true;
}

uint64_t unsignedScalarMask(uint64_t sizeBytes)
{
    if (sizeBytes == 4) {
        return 0xFFFFFFFFULL;
    }
    if (sizeBytes == 2) {
        return 0xFFFFULL;
    }
    if (sizeBytes == 1) {
        return 0xFFULL;
    }
    return ~0ULL;
}

/**
 * @brief Evaluate a bit_cast expression on scalar integer or floating-point values.
 * @param cast CastExpr node with CastKind::BitCast.
 * @param inner Evaluated operand value.
 * @param targetT Resolved destination scalar type.
 * @param outValue Receives reinterpreted APValue.
 * @return True when operand and destination are supported scalars.
 */
bool evalBitCast(const compiler::parse::CastExpr* cast, const APValue& inner, const compiler::parse::Type& targetT,
    APValue& outValue)
{
    uint64_t rawBits = 0;
    if (!extractBitCastRawBits(cast, inner, rawBits)) {
        return false;
    }
    if ((targetT.base == compiler::parse::BaseTypeKind::Float32) && !targetT.isPointer()) {
        const uint32_t u = static_cast<uint32_t>(rawBits);
        float f          = 0.0f;
        std::memcpy(&f, &u, sizeof(f));
        outValue = APValue::makeFloat(static_cast<double>(f), true, targetT);
        return true;
    }
    if ((targetT.base == compiler::parse::BaseTypeKind::Float64) && !targetT.isPointer()) {
        double d = 0.0;
        std::memcpy(&d, &rawBits, sizeof(d));
        outValue = APValue::makeFloat(d, false, targetT);
        return true;
    }
    if (!targetT.isIntegral()) {
        return false;
    }
    const uint8_t bits = static_cast<uint8_t>(targetT.scalarSizeBytes() * 8u);
    const uint64_t val = targetT.isUnsigned() ? (rawBits & unsignedScalarMask(targetT.scalarSizeBytes())) : rawBits;
    outValue           = APValue::makeInt(static_cast<int64_t>(val), targetT.isUnsigned(), bits, targetT);
    return true;
}

/**
 * @brief Convert an integer constant value into an APValue matching the reference rich type.
 * @param val Integer value read from symbol tables.
 * @param refType Reference expression type.
 * @return Constructed integer APValue.
 */
APValue makeLookupIntAPValue(int64_t val, const compiler::parse::Type& refType)
{
    compiler::parse::Type ty = refType;
    if (!ty.isIntegral() && (ty.base != compiler::parse::BaseTypeKind::Bool)
        && (ty.base != compiler::parse::BaseTypeKind::Enum)) {
        ty = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
    }
    bool isUns   = false;
    uint8_t bits = 64;
    integerMetrics(ty, isUns, bits);
    return APValue::makeInt(val, isUns, bits, ty);
}

/**
 * @brief Find the statement index of a label matching targetLabel within a compound block.
 * @param blk Compound statement to search.
 * @param targetLabel Label identifier to locate.
 * @return Matching statement index, or blk->statements.size() when absent.
 */
size_t findGotoTargetIndex(const compiler::parse::CompoundStmt* blk, const std::string& targetLabel)
{
    for (size_t k = 0; k < blk->statements.size(); ++k) {
        const compiler::parse::Stmt* cur = blk->statements[k];
        while (cur != nullptr) {
            const auto* lbl = dynamic_cast<const compiler::parse::LabelStmt*>(cur);
            if (lbl == nullptr) {
                break;
            }
            if (lbl->labelName == targetLabel) {
                return k;
            }
            cur = lbl->stmt;
        }
    }
    return blk->statements.size();
}

/**
 * @brief Compute whether a constructor argument count matches a method declaration.
 * @param method Candidate member method declaration.
 * @param argCount Provided call argument count.
 * @return True when argCount satisfies required and total parameters.
 */
bool argCountFitsMethod(const compiler::parse::FunctionDecl* method, size_t argCount)
{
    size_t required = 0;
    for (const compiler::parse::ParamDecl& p : method->params) {
        if (p.defaultValue == nullptr) {
            ++required;
        }
    }
    return (argCount >= required) && (argCount <= method->params.size());
}

/**
 * @brief Find a matching single-element constructor on a struct declaration.
 * @param allocSd Struct declaration pointer.
 * @return Matching constructor declaration or nullptr.
 */
compiler::parse::FunctionDecl* findSingleArgCtor(const compiler::parse::StructDecl* allocSd)
{
    if (allocSd == nullptr) {
        return nullptr;
    }
    for (compiler::parse::FunctionDecl* m : allocSd->methods) {
        if ((m != nullptr) && m->isConstructor && !m->isDeleted && (m->params.size() == 1u)) {
            return m;
        }
    }
    return nullptr;
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
