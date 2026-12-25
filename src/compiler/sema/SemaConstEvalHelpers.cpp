/**
 * @file SemaConstEvalHelpers.cpp
 * @brief Scalar metrics, default values, and checked integer/float helpers for ConstEvalVM.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

/**
 * @brief Normalise resolved type bit width and signedness for APValue integer math.
 * @param ty Resolved integer, boolean, character, or enum type.
 * @param outUnsigned Receives true for unsigned arithmetic types.
 * @param outBits Receives storage bit width (1, 8, 16, 32, or 64).
 */
void integerMetrics(const compiler::parse::Type& ty, bool& outUnsigned, uint8_t& outBits)
{
    if (ty.base == compiler::parse::BaseTypeKind::Bool) {
        outUnsigned = true;
        outBits     = 1;
        return;
    }
    outUnsigned = ty.isUnsigned();
    switch (ty.base) {
    case compiler::parse::BaseTypeKind::Int8:
    case compiler::parse::BaseTypeKind::UInt8:
    case compiler::parse::BaseTypeKind::Char8:
        outBits = 8;
        break;
    case compiler::parse::BaseTypeKind::Int16:
    case compiler::parse::BaseTypeKind::UInt16:
    case compiler::parse::BaseTypeKind::Char16:
        outBits = 16;
        break;
    case compiler::parse::BaseTypeKind::Int64:
    case compiler::parse::BaseTypeKind::UInt64:
        outBits = 64;
        break;
    default:
        outBits = 32;
        break;
    }
}

/**
 * @brief Build a canonical type identity key for constexpr typeid comparisons.
 * @param rawTy Resolved type descriptor.
 * @return Canonical key string ignoring top-level cv-ref qualifiers.
 * @satisfies REQ-CPP23-7.7-03-L02
 */
std::string canonicalTypeIdKey(const compiler::parse::Type& rawTy)
{
    std::string key = std::to_string(static_cast<int>(rawTy.base));
    if (!rawTy.structName.empty()) {
        key.push_back(':');
        key.append(rawTy.structName);
    }
    if (rawTy.pointerDepth > 0) {
        key.append("*p");
        key.append(std::to_string(rawTy.pointerDepth));
    }
    if (rawTy.arrayLength > 0) {
        key.append("[");
        key.append(std::to_string(rawTy.arrayLength));
        key.append("]");
    }
    return key;
}

/**
 * @brief Check whether a single pointer APValue refers only to null, functions, or live globals.
 * @param val Pointer APValue to inspect.
 * @param objects Live object table inside the interpreter.
 * @return True when pointer does not escape local or heap storage.
 */
bool isGlobalOrNullPointer(const APValue& val, const std::vector<ConstEvalObject>& objects)
{
    if (val.isFunctionPtr || (val.objectId == 0) || !val.globalObjectName.empty()) {
        return true;
    }
    if (val.objectId >= objects.size()) {
        return false;
    }
    const ConstEvalObject& target = objects[val.objectId];
    return target.isGlobal && target.isAlive;
}

/**
 * @brief Iteratively check if an APValue contains any pointer to a non-global object.
 * @param rootVal Root constant evaluation value to inspect.
 * @param objects Live object table inside the interpreter.
 * @return True when all embedded pointers refer to null, functions, or global storage.
 */
bool containsOnlyGlobalPointers(const APValue& rootVal, const std::vector<ConstEvalObject>& objects)
{
    std::vector<const APValue*> stack;
    stack.push_back(&rootVal);
    while (!stack.empty()) {
        const APValue* cur = stack.back();
        stack.pop_back();
        if (cur->kind == APValueKind::Pointer) {
            if (!isGlobalOrNullPointer(*cur, objects)) {
                return false;
            }
        } else if (cur->kind == APValueKind::Array) {
            for (const APValue& elem : cur->elements) {
                stack.push_back(&elem);
            }
        } else if (cur->kind == APValueKind::Struct) {
            for (const auto& [name, fieldVal] : cur->fields) {
                (void)name;
                stack.push_back(&fieldVal);
            }
        } else {
            // Scalar and void values carry no embedded pointers.
        }
    }
    return true;
}

/**
 * @brief Build a non-array default or zero-initialised APValue leaf.
 * @param ty Resolved non-array C++23 type.
 * @param zeroInit True to zero-initialise scalar fields.
 * @return Constructed APValue leaf matching ty.
 */
APValue buildScalarDefaultValue(const compiler::parse::Type& ty, bool zeroInit)
{
    if (ty.isPointer() || (ty.base == compiler::parse::BaseTypeKind::NullPtr)) {
        return zeroInit ? APValue::makeNullPtr(ty) : APValue::makeUninitialized();
    }
    if (ty.base == compiler::parse::BaseTypeKind::MemberPointer) {
        return zeroInit ? APValue::makeMemberPointer(ty.structName, "", ty) : APValue::makeUninitialized();
    }
    if (ty.isFloatingPoint()) {
        const bool isF32 = (ty.base == compiler::parse::BaseTypeKind::Float32);
        return zeroInit ? APValue::makeFloat(0.0, isF32, ty) : APValue::makeUninitialized();
    }
    if (ty.isIntegral() || (ty.base == compiler::parse::BaseTypeKind::Enum)) {
        if (!zeroInit) {
            return APValue::makeUninitialized();
        }
        bool isUns   = false;
        uint8_t bits = 32;
        integerMetrics(ty, isUns, bits);
        return APValue::makeInt(0, isUns, bits, ty);
    }
    if (ty.base == compiler::parse::BaseTypeKind::Struct) {
        return APValue::makeStruct(ty.structName, false, ty);
    }
    return APValue::makeUninitialized();
}

/**
 * @brief Build an uninitialized or default-member value tree iteratively without executing constructors.
 * @param rawTy Target C++23 type.
 * @param zeroInit True to zero-initialise scalar fields and omitted aggregate elements.
 * @return Constructed APValue placeholder matching rawTy.
 */
APValue buildDefaultObjectValue(const compiler::parse::Type& rawTy, bool zeroInit)
{
    std::vector<compiler::parse::Type> arrayDims;
    compiler::parse::Type cur = rawTy;
    while (cur.arrayLength > 0) {
        arrayDims.push_back(cur);
        cur.arrayLength = 0;
        cur.arrayLengthParam.clear();
        cur.arrayLengthExpr = nullptr;
        cur.canonicalType   = compiler::parse::QualType {};
    }
    APValue value = buildScalarDefaultValue(cur, zeroInit);
    for (size_t i = arrayDims.size(); i > 0; --i) {
        const compiler::parse::Type& dimTy = arrayDims[i - 1];
        std::vector<APValue> elems;
        elems.reserve(dimTy.arrayLength);
        for (uint64_t idx = 0; idx < dimTy.arrayLength; ++idx) {
            elems.push_back(value);
        }
        value = APValue::makeArray(std::move(elems), dimTy);
    }
    return value;
}

/**
 * @brief Strip any namespace qualification prefix from a member name.
 * @param memberName Raw member identifier possibly containing "::".
 * @return Unqualified leaf identifier.
 */
std::string memberLeafName(const std::string& memberName)
{
    const size_t qSep = memberName.rfind("::");
    return (qSep == std::string::npos) ? memberName : memberName.substr(qSep + 2);
}

/**
 * @brief Check whether a function declaration returns an lvalue or rvalue reference.
 * @param decl Candidate function declaration pointer.
 * @return True when return type is a reference.
 */
bool returnsReference(const compiler::parse::FunctionDecl* decl)
{
    if (decl == nullptr) {
        return false;
    }
    return decl->returnRichType.isReference || decl->returnRichType.isRvalueRef;
}

/**
 * @brief Check whether a binary operator is an assignment or compound assignment.
 * @param op Binary operator enum value.
 * @return True for Assign and all Compound* operators.
 */
bool isAssignOp(compiler::parse::BinaryOp op)
{
    return (op == compiler::parse::BinaryOp::Assign) || (op >= compiler::parse::BinaryOp::CompoundAdd);
}

/**
 * @brief Map a compound assignment operator to its underlying binary arithmetic/bitwise operator.
 * @param op Compound assignment operator.
 * @param outBaseOp Receives the corresponding simple BinaryOp.
 * @return True when op is a supported compound assignment operator.
 */
bool mapCompoundToBaseOp(compiler::parse::BinaryOp op, compiler::parse::BinaryOp& outBaseOp)
{
    struct CompoundEntry {
        compiler::parse::BinaryOp compound;
        compiler::parse::BinaryOp simple;
    };
    static constexpr CompoundEntry kTable[] = {
        { compiler::parse::BinaryOp::CompoundAdd, compiler::parse::BinaryOp::Add },
        { compiler::parse::BinaryOp::CompoundSub, compiler::parse::BinaryOp::Sub },
        { compiler::parse::BinaryOp::CompoundMul, compiler::parse::BinaryOp::Mul },
        { compiler::parse::BinaryOp::CompoundDiv, compiler::parse::BinaryOp::Div },
        { compiler::parse::BinaryOp::CompoundMod, compiler::parse::BinaryOp::Mod },
        { compiler::parse::BinaryOp::CompoundBitAnd, compiler::parse::BinaryOp::BitAnd },
        { compiler::parse::BinaryOp::CompoundBitOr, compiler::parse::BinaryOp::BitOr },
        { compiler::parse::BinaryOp::CompoundBitXor, compiler::parse::BinaryOp::BitXor },
        { compiler::parse::BinaryOp::CompoundShl, compiler::parse::BinaryOp::Shl },
        { compiler::parse::BinaryOp::CompoundShr, compiler::parse::BinaryOp::Shr },
    };
    for (const CompoundEntry& entry : kTable) {
        if (entry.compound == op) {
            outBaseOp = entry.simple;
            return true;
        }
    }
    return false;
}

/**
 * @brief Detect signed 64-bit integer multiplication overflow.
 * @param lhs Left operand.
 * @param rhs Right operand.
 * @return True when lhs * rhs overflows int64_t.
 */
bool mulOverflow64(int64_t lhs, int64_t rhs)
{
    if ((lhs == 0) || (rhs == 0)) {
        return false;
    }
    if (lhs > 0) {
        return (rhs > 0) ? (lhs > std::numeric_limits<int64_t>::max() / rhs)
                         : (rhs < std::numeric_limits<int64_t>::min() / lhs);
    }
    return (rhs > 0) ? (lhs < std::numeric_limits<int64_t>::min() / rhs)
                     : (lhs < std::numeric_limits<int64_t>::max() / rhs);
}

/**
 * @brief Evaluate unsigned 32/64-bit addition, subtraction, or multiplication.
 * @param op Binary operator (Add, Sub, or Mul).
 * @param lhs Left integer operand.
 * @param rhs Right integer operand.
 * @param bits Storage bit width.
 * @param resType Promoted result type.
 * @return Resulting APValue.
 */
APValue evalUnsignedArith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, uint8_t bits, const compiler::parse::Type& resType)
{
    const uint64_t ul = static_cast<uint64_t>(lhs);
    const uint64_t ur = static_cast<uint64_t>(rhs);
    uint64_t ures     = 0;
    if (op == compiler::parse::BinaryOp::Add) {
        ures = ul + ur;
    } else if (op == compiler::parse::BinaryOp::Sub) {
        ures = ul - ur;
    } else {
        ures = ul * ur;
    }
    return APValue::makeInt(static_cast<int64_t>(ures), true, bits, resType);
}

/**
 * @brief Evaluate signed 32-bit addition, subtraction, or multiplication with overflow check.
 * @param op Binary operator (Add, Sub, or Mul).
 * @param lhs Left integer operand.
 * @param rhs Right integer operand.
 * @param resType Promoted result type.
 * @param outValue Receives checked result.
 * @return True when result fits in int32_t.
 */
bool evalSigned32Arith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, const compiler::parse::Type& resType, APValue& outValue)
{
    const int64_t l64 = static_cast<int32_t>(lhs);
    const int64_t r64 = static_cast<int32_t>(rhs);
    int64_t wide      = 0;
    if (op == compiler::parse::BinaryOp::Add) {
        wide = l64 + r64;
    } else if (op == compiler::parse::BinaryOp::Sub) {
        wide = l64 - r64;
    } else {
        wide = l64 * r64;
    }
    if ((wide < std::numeric_limits<int32_t>::min()) || (wide > std::numeric_limits<int32_t>::max())) {
        return false;
    }
    outValue = APValue::makeInt(wide, false, 32, resType);
    return true;
}

bool signedAddOverflow64(int64_t lhs, int64_t rhs)
{
    return ((rhs > 0) && (lhs > std::numeric_limits<int64_t>::max() - rhs))
        || ((rhs < 0) && (lhs < std::numeric_limits<int64_t>::min() - rhs));
}

bool signedSubOverflow64(int64_t lhs, int64_t rhs)
{
    return ((rhs < 0) && (lhs > std::numeric_limits<int64_t>::max() + rhs))
        || ((rhs > 0) && (lhs < std::numeric_limits<int64_t>::min() + rhs));
}

/**
 * @brief Evaluate signed 64-bit addition, subtraction, or multiplication with overflow check.
 * @param op Binary operator (Add, Sub, or Mul).
 * @param lhs Left integer operand.
 * @param rhs Right integer operand.
 * @param resType Promoted result type.
 * @param outValue Receives checked result.
 * @return True when operation does not overflow int64_t.
 */
bool evalSigned64Arith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, const compiler::parse::Type& resType, APValue& outValue)
{
    bool ov       = false;
    int64_t out64 = 0;
    if (op == compiler::parse::BinaryOp::Add) {
        ov    = signedAddOverflow64(lhs, rhs);
        out64 = ov ? 0 : (lhs + rhs);
    } else if (op == compiler::parse::BinaryOp::Sub) {
        ov    = signedSubOverflow64(lhs, rhs);
        out64 = ov ? 0 : (lhs - rhs);
    } else {
        ov    = mulOverflow64(lhs, rhs);
        out64 = ov ? 0 : (lhs * rhs);
    }
    if (ov) {
        return false;
    }
    outValue = APValue::makeInt(out64, false, 64, resType);
    return true;
}

/**
 * @brief Evaluate signed or unsigned addition, subtraction, or multiplication with UB trapping.
 * @param op Binary operator (Add, Sub, or Mul).
 * @param lhs Left integer operand.
 * @param rhs Right integer operand.
 * @param resType Promoted result type.
 * @param outValue Receives checked result.
 * @return True when operation has no signed integer overflow.
 */
bool checkedIntArith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, const compiler::parse::Type& resType, APValue& outValue)
{
    bool isUns   = false;
    uint8_t bits = 32;
    integerMetrics(resType, isUns, bits);
    if (bits < 32) {
        bits  = 32;
        isUns = false;
    }
    if (isUns) {
        outValue = evalUnsignedArith(op, lhs, rhs, bits, resType);
        return true;
    }
    if (bits == 32) {
        return evalSigned32Arith(op, lhs, rhs, resType, outValue);
    }
    return evalSigned64Arith(op, lhs, rhs, resType, outValue);
}

/**
 * @brief Check whether two pointers share the same object and enclosing subobject prefix.
 * @param lhs Left pointer APValue.
 * @param rhs Right pointer APValue.
 * @return True when both address elements inside the same array object.
 */
bool sameArrayPointerPrefix(const APValue& lhs, const APValue& rhs)
{
    if ((lhs.objectId != rhs.objectId) || (lhs.path.size() != rhs.path.size()) || lhs.path.empty()) {
        return false;
    }
    for (size_t i = 0; i + 1 < lhs.path.size(); ++i) {
        if (!(lhs.path[i] == rhs.path[i])) {
            return false;
        }
    }
    return (lhs.path.back().kind == SubobjectStepKind::ArrayIndex)
        && (rhs.path.back().kind == SubobjectStepKind::ArrayIndex);
}

/**
 * @brief Extract a double value from a float or integer APValue.
 * @param val Source APValue.
 * @param outDouble Receives converted double.
 * @return True when val is Float or Int.
 */
bool apValueToDouble(const APValue& val, double& outDouble)
{
    if (val.kind == APValueKind::Float) {
        outDouble = val.floatVal;
        return true;
    }
    if (val.kind == APValueKind::Int) {
        outDouble
            = val.isUnsigned ? static_cast<double>(static_cast<uint64_t>(val.intVal)) : static_cast<double>(val.intVal);
        return true;
    }
    return false;
}

bool floatsEqual(double lf, double rf)
{
    return !std::isnan(lf) && !std::isnan(rf) && !(lf < rf) && !(rf < lf);
}

/**
 * @brief Evaluate a floating-point comparison operator.
 * @param op Comparison operator.
 * @param lf Left operand.
 * @param rf Right operand.
 * @param outValue Receives boolean or spaceship integer result.
 * @return True when op is a floating-point comparison.
 */
bool evalFloatCmp(compiler::parse::BinaryOp op, double lf, double rf, APValue& outValue)
{
    switch (op) {
    case compiler::parse::BinaryOp::Eq:
        outValue = APValue::makeBool(floatsEqual(lf, rf));
        return true;
    case compiler::parse::BinaryOp::Ne:
        outValue = APValue::makeBool(!floatsEqual(lf, rf));
        return true;
    case compiler::parse::BinaryOp::Lt:
        outValue = APValue::makeBool(lf < rf);
        return true;
    case compiler::parse::BinaryOp::Le:
        outValue = APValue::makeBool(lf <= rf);
        return true;
    case compiler::parse::BinaryOp::Gt:
        outValue = APValue::makeBool(lf > rf);
        return true;
    case compiler::parse::BinaryOp::Ge:
        outValue = APValue::makeBool(lf >= rf);
        return true;
    case compiler::parse::BinaryOp::Spaceship:
        outValue = APValue::makeInt((lf < rf) ? -1 : ((lf > rf) ? 1 : 0), false, 32,
            compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
        return true;
    default:
        return false;
    }
}

APValue evalUnsignedDivMod(bool isDiv, const IntBinaryCtx& ctx)
{
    if (ctx.opBits == 32) {
        const uint32_t l32 = static_cast<uint32_t>(ctx.lv);
        const uint32_t r32 = static_cast<uint32_t>(ctx.rv);
        const uint32_t res = isDiv ? (l32 / r32) : (l32 % r32);
        return APValue::makeInt(static_cast<int64_t>(res), true, 32, ctx.opTy);
    }
    const uint64_t l64 = static_cast<uint64_t>(ctx.lv);
    const uint64_t r64 = static_cast<uint64_t>(ctx.rv);
    const uint64_t res = isDiv ? (l64 / r64) : (l64 % r64);
    return APValue::makeInt(static_cast<int64_t>(res), true, 64, ctx.opTy);
}

/**
 * @brief Evaluate integer division or modulo with divide-by-zero and INT_MIN / -1 checks.
 * @param op BinaryOp::Div or BinaryOp::Mod.
 * @param ctx Operand and promoted type context.
 * @param outValue Receives result APValue.
 * @return True when operation is defined.
 */
bool evalIntDivMod(compiler::parse::BinaryOp op, const IntBinaryCtx& ctx, APValue& outValue)
{
    if (ctx.rv == 0) {
        return false;
    }
    const bool isDiv = (op == compiler::parse::BinaryOp::Div);
    if (ctx.isUns) {
        outValue = evalUnsignedDivMod(isDiv, ctx);
        return true;
    }
    if (ctx.opBits == 32) {
        const int32_t l32 = static_cast<int32_t>(ctx.lv);
        const int32_t r32 = static_cast<int32_t>(ctx.rv);
        if ((l32 == std::numeric_limits<int32_t>::min()) && (r32 == -1)) {
            return false;
        }
        outValue = APValue::makeInt(static_cast<int64_t>(isDiv ? (l32 / r32) : (l32 % r32)), false, 32, ctx.opTy);
        return true;
    }
    if ((ctx.lv == std::numeric_limits<int64_t>::min()) && (ctx.rv == -1)) {
        return false;
    }
    outValue = APValue::makeInt(isDiv ? (ctx.lv / ctx.rv) : (ctx.lv % ctx.rv), false, 64, ctx.opTy);
    return true;
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
