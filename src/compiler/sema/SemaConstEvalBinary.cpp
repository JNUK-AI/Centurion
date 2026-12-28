/**
 * @file SemaConstEvalBinary.cpp
 * @brief ConstEvalVM binary, pointer, floating-point, and integer arithmetic operators.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::apValueToDouble;
using detail::checkedIntArith;
using detail::evalFloatCmp;
using detail::evalIntCmp;
using detail::evalIntDivMod;
using detail::evalIntShift;
using detail::evalMemberPtrBinary;
using detail::evalPointerRel;
using detail::IntBinaryCtx;
using detail::isAssignOp;
using detail::mapCompoundToBaseOp;
using detail::returnsReference;
using detail::sameArrayPointerPrefix;

/// @cond INTERNAL

bool ConstEvalVM::applyRewrittenCompare(const compiler::parse::BinaryExpr* bin, APValue& outValue)
{
    if (bin->usesSynthesizedCompare) {
        const APValue zeroVal
            = APValue::makeInt(0, false, 32, compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
        APValue cmpVal;
        if (!applyBinaryValues(bin->synthesizedCompareOp, outValue, zeroVal,
                compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool), cmpVal)) {
            return false;
        }
        outValue = std::move(cmpVal);
    }
    if (bin->isRewrittenNegated) {
        bool b = false;
        if (!outValue.toBool(b)) {
            return false;
        }
        outValue = APValue::makeBool(!b);
    }
    return true;
}

bool ConstEvalVM::evalOverloadedBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue)
{
    compiler::parse::Expr* leftExpr  = bin->isRewrittenReversed ? bin->rhs : bin->lhs;
    compiler::parse::Expr* rightExpr = bin->isRewrittenReversed ? bin->lhs : bin->rhs;
    ConstEvalLValue retLV;
    bool ok = false;
    if (bin->resolvedDecl->isMemberMethod && !bin->resolvedDecl->isStatic) {
        ConstEvalLValue lhsLV;
        if (!resolveObjectOrTempLValue(leftExpr, false, frame, lhsLV)) {
            return false;
        }
        const std::vector<compiler::parse::Expr*> oneArg { rightExpr };
        const CallArgs args { bin->resolvedDecl, &lhsLV, &oneArg, &retLV };
        ok = evalCall(args, frame, outValue);
    } else {
        const std::vector<compiler::parse::Expr*> twoArgs { leftExpr, rightExpr };
        const CallArgs args { bin->resolvedDecl, nullptr, &twoArgs, &retLV };
        ok = evalCall(args, frame, outValue);
    }
    if (!ok) {
        return false;
    }
    if (returnsReference(bin->resolvedDecl) && (retLV.objectId != 0) && !readLValue(retLV, outValue)) {
        return false;
    }
    return applyRewrittenCompare(bin, outValue);
}

bool ConstEvalVM::evalLogicalBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue)
{
    APValue lVal;
    bool lb = false;
    if (!evalExpr(bin->lhs, frame, lVal) || !lVal.toBool(lb)) {
        return false;
    }
    const bool isAnd = (bin->op == compiler::parse::BinaryOp::LogicalAnd);
    if (isAnd && !lb) {
        outValue = APValue::makeBool(false);
        return true;
    }
    if (!isAnd && lb) {
        outValue = APValue::makeBool(true);
        return true;
    }
    APValue rVal;
    bool rb = false;
    if (!evalExpr(bin->rhs, frame, rVal) || !rVal.toBool(rb)) {
        return false;
    }
    outValue = APValue::makeBool(rb);
    return true;
}

bool ConstEvalVM::evalCommaBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue)
{
    APValue discard;
    if (!evalExpr(bin->lhs, frame, discard)) {
        return false;
    }
    if ((discard.kind == APValueKind::Struct) && isPrvalueExpr(bin->lhs)) {
        AllocFlags tmpFlags;
        tmpFlags.frameDepth               = frame.depth;
        const compiler::parse::Type dType = discard.valueType;
        const uint64_t tmpId              = allocateObject(std::move(discard), dType, tmpFlags);
        if (!destroyObject(tmpId, frame)) {
            return false;
        }
    }
    return evalExpr(bin->rhs, frame, outValue);
}

bool ConstEvalVM::evalAssignBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue)
{
    ConstEvalLValue lhsLV;
    if (!evalLValue(bin->lhs, frame, lhsLV)) {
        return false;
    }
    APValue rVal;
    const bool arrayDecay = (bin->op == compiler::parse::BinaryOp::Assign) && bin->lhs->richType.isPointer()
        && bin->rhs->richType.isArray();
    if (arrayDecay) {
        // [ISO/IEC 14882:2024 §7.3.3] Array-to-pointer conversion on assignment rhs.
        ConstEvalLValue arrLV;
        if (!evalLValue(bin->rhs, frame, arrLV)) {
            return false;
        }
        arrLV.path.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
        rVal = APValue::makePointer(arrLV.objectId, arrLV.path, bin->lhs->richType);
    } else if (!evalExpr(bin->rhs, frame, rVal)) {
        return false;
    } else {
        // Assignment RHS evaluated directly.
    }
    APValue nextVal;
    if (bin->op == compiler::parse::BinaryOp::Assign) {
        nextVal = std::move(rVal);
    } else {
        APValue curVal;
        compiler::parse::BinaryOp baseOp = compiler::parse::BinaryOp::Add;
        if (!readLValue(lhsLV, curVal) || !mapCompoundToBaseOp(bin->op, baseOp)
            || !applyBinaryValues(baseOp, curVal, rVal, curVal.valueType, nextVal)) {
            return false;
        }
    }
    return writeLValue(lhsLV, nextVal) && readLValue(lhsLV, outValue);
}

bool ConstEvalVM::evalBinaryExpr(compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue)
{
    if (bin->resolvedDecl != nullptr) {
        return evalOverloadedBinary(bin, frame, outValue);
    }
    if ((bin->op == compiler::parse::BinaryOp::DotStar) || (bin->op == compiler::parse::BinaryOp::ArrowStar)) {
        ConstEvalLValue lv;
        return evalLValue(bin, frame, lv) && readLValue(lv, outValue);
    }
    if ((bin->op == compiler::parse::BinaryOp::LogicalAnd) || (bin->op == compiler::parse::BinaryOp::LogicalOr)) {
        return evalLogicalBinary(bin, frame, outValue);
    }
    if (bin->op == compiler::parse::BinaryOp::Comma) {
        return evalCommaBinary(bin, frame, outValue);
    }
    if (isAssignOp(bin->op)) {
        return evalAssignBinary(bin, frame, outValue);
    }
    APValue lhs;
    APValue rhs;
    if (!evalExpr(bin->lhs, frame, lhs) || !evalExpr(bin->rhs, frame, rhs)) {
        return false;
    }
    return applyBinaryValues(bin->op, lhs, rhs, bin->richType, outValue);
}

bool ConstEvalVM::evalPointerSub(const APValue& lhs, const APValue& rhs, APValue& outValue)
{
    if (rhs.kind == APValueKind::Int) {
        if (rhs.intVal == std::numeric_limits<int64_t>::min()) {
            return false;
        }
        return offsetPointer(lhs, -rhs.intVal, outValue);
    }
    if ((rhs.kind != APValueKind::Pointer) || lhs.isFunctionPtr || rhs.isFunctionPtr) {
        return false;
    }
    const compiler::parse::Type i64T = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
    if ((lhs.objectId == 0) && (rhs.objectId == 0)) {
        outValue = APValue::makeInt(0, false, 64, i64T);
        return true;
    }
    if (!sameArrayPointerPrefix(lhs, rhs)) {
        return false;
    }
    const int64_t diff = static_cast<int64_t>(lhs.path.back().index) - static_cast<int64_t>(rhs.path.back().index);
    outValue           = APValue::makeInt(diff, false, 64, i64T);
    return true;
}

bool ConstEvalVM::compareTwoPointers(const APValue& lhs, const APValue& rhs)
{
    if (lhs.isFunctionPtr || rhs.isFunctionPtr) {
        return lhs.fnTarget == rhs.fnTarget;
    }
    if (!lhs.globalObjectName.empty() && (lhs.globalObjectName == rhs.globalObjectName)) {
        return lhs.path == rhs.path;
    }
    const uint64_t lOid = rebindGlobalPointer(lhs);
    const uint64_t rOid = rebindGlobalPointer(rhs);
    return (lOid == rOid) && (lhs.path == rhs.path);
}

bool ConstEvalVM::isPointerNullValue(const APValue& ptr)
{
    return ptr.isFunctionPtr ? (ptr.fnTarget == nullptr) : (ptr.objectId == 0);
}

bool ConstEvalVM::evalPointerEq(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue)
{
    bool eq = false;
    if ((lhs.kind == APValueKind::Pointer) && (rhs.kind == APValueKind::Pointer)) {
        eq = compareTwoPointers(lhs, rhs);
    } else if ((lhs.kind == APValueKind::Pointer) && (rhs.kind == APValueKind::Int) && (rhs.intVal == 0)) {
        eq = isPointerNullValue(lhs);
    } else if ((rhs.kind == APValueKind::Pointer) && (lhs.kind == APValueKind::Int) && (lhs.intVal == 0)) {
        eq = isPointerNullValue(rhs);
    } else {
        return false;
    }
    outValue = APValue::makeBool((op == compiler::parse::BinaryOp::Eq) ? eq : !eq);
    return true;
}

bool ConstEvalVM::evalPointerBinary(
    compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue)
{
    if (op == compiler::parse::BinaryOp::Add) {
        if ((lhs.kind == APValueKind::Pointer) && (rhs.kind == APValueKind::Int)) {
            return offsetPointer(lhs, rhs.intVal, outValue);
        }
        return (rhs.kind == APValueKind::Pointer) && (lhs.kind == APValueKind::Int)
            && offsetPointer(rhs, lhs.intVal, outValue);
    }
    if ((op == compiler::parse::BinaryOp::Sub) && (lhs.kind == APValueKind::Pointer)) {
        return evalPointerSub(lhs, rhs, outValue);
    }
    if ((op == compiler::parse::BinaryOp::Eq) || (op == compiler::parse::BinaryOp::Ne)) {
        return evalPointerEq(op, lhs, rhs, outValue);
    }
    if ((lhs.kind == APValueKind::Pointer) && (rhs.kind == APValueKind::Pointer)) {
        return evalPointerRel(op, lhs, rhs, outValue);
    }
    return false;
}

bool ConstEvalVM::isFloat32Result(const APValue& lhs, const APValue& rhs, const compiler::parse::Type& resType)
{
    if (resType.base == compiler::parse::BaseTypeKind::Float32) {
        return true;
    }
    return lhs.isFloat32 && ((rhs.kind != APValueKind::Float) || rhs.isFloat32);
}

namespace {
bool isFloatArithOp(compiler::parse::BinaryOp op)
{
    return (op == compiler::parse::BinaryOp::Add) || (op == compiler::parse::BinaryOp::Sub)
        || (op == compiler::parse::BinaryOp::Mul) || (op == compiler::parse::BinaryOp::Div);
}

bool isLongDoubleOp(const APValue& lhs, const APValue& rhs, const compiler::parse::Type& resType)
{
    return (resType.base == compiler::parse::BaseTypeKind::LongDouble)
        || (lhs.valueType.base == compiler::parse::BaseTypeKind::LongDouble)
        || (rhs.valueType.base == compiler::parse::BaseTypeKind::LongDouble);
}

bool evalFloatArith(compiler::parse::BinaryOp op, long double lf, long double rf, long double& out)
{
    switch (op) {
    case compiler::parse::BinaryOp::Add:
        out = lf + rf;
        return true;
    case compiler::parse::BinaryOp::Sub:
        out = lf - rf;
        return true;
    case compiler::parse::BinaryOp::Mul:
        out = lf * rf;
        return true;
    case compiler::parse::BinaryOp::Div:
        if (!std::isnan(rf) && !(rf < 0.0L) && !(rf > 0.0L)) {
            return false;
        }
        out = lf / rf;
        return true;
    default:
        return false;
    }
}
} // namespace

/**
 * @brief Evaluate floating-point binary arithmetic including deterministic long double operations.
 * @satisfies REQ-CPP23-7.7-04-L02
 */
bool ConstEvalVM::evalFloatBinary(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs,
    const compiler::parse::Type& resType, APValue& outValue)
{
    double lf = 0.0;
    double rf = 0.0;
    if (!apValueToDouble(lhs, lf) || !apValueToDouble(rhs, rf)) {
        return false;
    }
    if (!isFloatArithOp(op)) {
        return evalFloatCmp(op, lf, rf, outValue);
    }
    const bool isLd               = isLongDoubleOp(lhs, rhs, resType);
    const bool isF32              = !isLd && isFloat32Result(lhs, rhs, resType);
    compiler::parse::Type floatTy = resType.isFloatingPoint()
        ? resType
        : compiler::parse::Type::fromTypeKind(
              isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
    if (!resType.isFloatingPoint() && isLd) {
        floatTy.base = compiler::parse::BaseTypeKind::LongDouble;
    }
    long double result = 0.0L;
    if (!evalFloatArith(op, static_cast<long double>(lf), static_cast<long double>(rf), result)) {
        return false;
    }
    outValue = APValue::makeFloat(static_cast<double>(result), isF32, floatTy);
    return std::isfinite(outValue.floatVal);
}

compiler::parse::BaseTypeKind ConstEvalVM::resolveIntOpBase(bool wide, bool isUns)
{
    if (wide) {
        return isUns ? compiler::parse::BaseTypeKind::UInt64 : compiler::parse::BaseTypeKind::Int64;
    }
    return isUns ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::Int32;
}

bool ConstEvalVM::isAnyUnsigned64(const APValue& lhs, const APValue& rhs)
{
    return ((lhs.bitWidth >= 64) && lhs.isUnsigned) || ((rhs.bitWidth >= 64) && rhs.isUnsigned);
}

detail::IntBinaryCtx ConstEvalVM::buildIntBinaryCtx(
    const APValue& lhs, const APValue& rhs, const compiler::parse::Type& resType)
{
    const bool isBothUns = lhs.isUnsigned && rhs.isUnsigned;
    const bool isUns     = isBothUns || resType.isUnsigned() || isAnyUnsigned64(lhs, rhs);
    const bool wide      = (lhs.bitWidth == 64) || (rhs.bitWidth == 64) || (resType.scalarSizeBytes() == 8);

    IntBinaryCtx ctx;
    ctx.lv      = lhs.intVal;
    ctx.rv      = rhs.intVal;
    ctx.lhsBits = static_cast<uint8_t>((lhs.bitWidth > 32) ? 64 : 32);
    ctx.lhsUns  = lhs.isUnsigned;
    ctx.isUns   = isUns;
    ctx.opBits  = static_cast<uint8_t>(wide ? 64 : 32);
    ctx.opTy    = resType;
    if (!ctx.opTy.isIntegral() && (ctx.opTy.base != compiler::parse::BaseTypeKind::Enum)) {
        ctx.opTy.base = resolveIntOpBase(wide, isUns);
    }
    return ctx;
}

bool ConstEvalVM::evalIntBitwise(compiler::parse::BinaryOp op, const detail::IntBinaryCtx& ctx, APValue& outValue)
{
    const uint64_t ul = static_cast<uint64_t>(ctx.lv);
    const uint64_t ur = static_cast<uint64_t>(ctx.rv);
    if (op == compiler::parse::BinaryOp::BitAnd) {
        outValue = APValue::makeInt(static_cast<int64_t>(ul & ur), ctx.isUns, ctx.opBits, ctx.opTy);
        return true;
    }
    if (op == compiler::parse::BinaryOp::BitOr) {
        outValue = APValue::makeInt(static_cast<int64_t>(ul | ur), ctx.isUns, ctx.opBits, ctx.opTy);
        return true;
    }
    outValue = APValue::makeInt(static_cast<int64_t>(ul ^ ur), ctx.isUns, ctx.opBits, ctx.opTy);
    return true;
}

bool ConstEvalVM::isAddSubMulOp(compiler::parse::BinaryOp op)
{
    return (op == compiler::parse::BinaryOp::Add) || (op == compiler::parse::BinaryOp::Sub)
        || (op == compiler::parse::BinaryOp::Mul);
}

bool ConstEvalVM::isBitwiseOp(compiler::parse::BinaryOp op)
{
    return (op == compiler::parse::BinaryOp::BitAnd) || (op == compiler::parse::BinaryOp::BitOr)
        || (op == compiler::parse::BinaryOp::BitXor);
}

bool ConstEvalVM::evalIntBinary(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs,
    const compiler::parse::Type& resType, APValue& outValue)
{
    if ((lhs.kind != APValueKind::Int) || (rhs.kind != APValueKind::Int)) {
        return false;
    }
    const IntBinaryCtx ctx = buildIntBinaryCtx(lhs, rhs, resType);
    if (isAddSubMulOp(op)) {
        return checkedIntArith(op, ctx.lv, ctx.rv, ctx.opTy, outValue);
    }
    if ((op == compiler::parse::BinaryOp::Div) || (op == compiler::parse::BinaryOp::Mod)) {
        return evalIntDivMod(op, ctx, outValue);
    }
    if (isBitwiseOp(op)) {
        return evalIntBitwise(op, ctx, outValue);
    }
    if ((op == compiler::parse::BinaryOp::Shl) || (op == compiler::parse::BinaryOp::Shr)) {
        return evalIntShift(op, ctx, outValue);
    }
    return evalIntCmp(op, ctx, outValue);
}

bool ConstEvalVM::applyBinaryValues(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs,
    const compiler::parse::Type& rawResType, APValue& outValue)
{
    const compiler::parse::Type resType = sema_.resolveType(rawResType, sema_.activeNamespaces_);
    if ((lhs.kind == APValueKind::Pointer) || (rhs.kind == APValueKind::Pointer)) {
        return evalPointerBinary(op, lhs, rhs, outValue);
    }
    if ((lhs.kind == APValueKind::MemberPointer) || (rhs.kind == APValueKind::MemberPointer)) {
        return evalMemberPtrBinary(op, lhs, rhs, outValue);
    }
    if ((lhs.kind == APValueKind::Float) || (rhs.kind == APValueKind::Float)) {
        return evalFloatBinary(op, lhs, rhs, resType, outValue);
    }
    return evalIntBinary(op, lhs, rhs, resType, outValue);
}

/// @endcond

} // namespace compiler::sema
