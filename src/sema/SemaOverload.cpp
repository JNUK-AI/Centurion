/**
 * @file SemaOverload.cpp
 * @brief Implicit conversion sequences, overload resolution, default arguments, and C++23 comparisons.
 */
#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Map BinaryOp comparison operator to C++ operator function name.
     * @param op Binary operator kind.
     * @return Operator function name such as "operator==", or empty string.
     */
    std::string cmpOpName(BinaryOp op)
    {
        switch (op) {
        case BinaryOp::Eq:
            return "operator==";
        case BinaryOp::Ne:
            return "operator!=";
        case BinaryOp::Lt:
            return "operator<";
        case BinaryOp::Le:
            return "operator<=";
        case BinaryOp::Gt:
            return "operator>";
        case BinaryOp::Ge:
            return "operator>=";
        case BinaryOp::Spaceship:
            return "operator<=>";
        default:
            return "";
        }
    }

    /**
     * @brief Flip a relational operator for reversed C++20/23 operator<=> synthesis.
     * @param op Original relational operator.
     * @return Reversed relational operator against zero.
     */
    BinaryOp flipRelationalOp(BinaryOp op)
    {
        switch (op) {
        case BinaryOp::Lt:
            return BinaryOp::Gt;
        case BinaryOp::Le:
            return BinaryOp::Ge;
        case BinaryOp::Gt:
            return BinaryOp::Lt;
        case BinaryOp::Ge:
            return BinaryOp::Le;
        default:
            return op;
        }
    }

    /**
     * @brief Check if an AST Type is an instantiation of std::initializer_list.
     * @param t Input type descriptor.
     * @return True when base is Struct named std::initializer_list<...>.
     */
    bool isStdInitializerListType(const Type& t)
    {
        return t.base == BaseTypeKind::Struct && !t.isPointer()
            && t.structName.rfind("std::initializer_list", 0) == 0;
    }

    /**
     * @brief Count cv-qualifiers added by a conversion sequence.
     * @param ics ImplicitConversionSequence to score.
     * @return Added qualifier count (0, 1, or 2).
     */
    int cvAddedScore(const ImplicitConversionSequence& ics)
    {
        return (ics.addsConst ? 1 : 0) + (ics.addsVolatile ? 1 : 0);
    }

} // namespace

/**
 * @satisfies REQ-CPP23-12.2-01
 */
int compareICS(const ImplicitConversionSequence& a, const ImplicitConversionSequence& b)
{
    if (!a.isValid() && !b.isValid()) {
        return 0;
    }
    if (!a.isValid()) {
        return 1;
    }
    if (!b.isValid()) {
        return -1;
    }

    // [ISO/IEC 14882:2024 §12.2.4.3.2] List-initialization prefers std::initializer_list overloads.
    if (a.isListInit && b.isListInit && (a.isInitListParam != b.isInitListParam)) {
        return a.isInitListParam ? -1 : 1;
    }

    if (a.rank != b.rank) {
        return static_cast<int>(a.rank) - static_cast<int>(b.rank);
    }

    // [ISO/IEC 14882:2024 §12.2.4.3] Exact match & reference binding tie-breakers.
    if (a.rank == ConversionRank::ExactMatch) {
        // [ISO/IEC 14882:2024 §12.2.4.3/3.2.1] Identity beats ArrayToPointer and FunctionToPointer decay.
        const bool aDecay = (a.primaryKind == ConversionKind::ArrayToPointer || a.primaryKind == ConversionKind::FunctionToPointer);
        const bool bDecay = (b.primaryKind == ConversionKind::ArrayToPointer || b.primaryKind == ConversionKind::FunctionToPointer);
        if (aDecay != bDecay) {
            return aDecay ? 1 : -1;
        }
        if (a.isReferenceBinding && b.isReferenceBinding) {
            if (a.bindsRvalueToRvalueRef != b.bindsRvalueToRvalueRef) {
                return a.bindsRvalueToRvalueRef ? -1 : 1;
            }
            if (a.bindsLvalueToLvalueRef != b.bindsLvalueToLvalueRef) {
                return a.bindsLvalueToLvalueRef ? -1 : 1;
            }
        }
        if (a.isReferenceBinding == b.isReferenceBinding) {
            const int cvA = cvAddedScore(a);
            const int cvB = cvAddedScore(b);
            if (cvA != cvB) {
                return cvA - cvB;
            }
        }
        return 0;
    }

    // [ISO/IEC 14882:2024 §12.2.4.3.4] Standard conversion tie-breakers.
    if (a.rank == ConversionRank::StandardConversion) {
        if (a.isPointerToBool != b.isPointerToBool) {
            return a.isPointerToBool ? 1 : -1;
        }
        if (a.isDerivedToBase != b.isDerivedToBase) {
            return a.isDerivedToBase ? -1 : 1;
        }
        if (a.isDerivedToBase && b.isDerivedToBase && a.inheritanceDepth != b.inheritanceDepth) {
            return a.inheritanceDepth - b.inheritanceDepth;
        }
        if (a.primaryKind != b.primaryKind) {
            if (a.primaryKind == ConversionKind::BooleanConversion && b.primaryKind != ConversionKind::BooleanConversion) {
                return 1;
            }
            if (b.primaryKind == ConversionKind::BooleanConversion && a.primaryKind != ConversionKind::BooleanConversion) {
                return -1;
            }
        }
        // [ISO/IEC 14882:2024 §12.2.4.3.3] Prefer T&& over const T& when binding a materialized conversion result.
        if (a.bindsRvalueToRvalueRef != b.bindsRvalueToRvalueRef) {
            return a.bindsRvalueToRvalueRef ? -1 : 1;
        }
        return 0;
    }

    // [ISO/IEC 14882:2024 §12.2.4.3.3] User-defined conversions compare only when using the same conversion function.
    if (a.rank == ConversionRank::UserDefined) {
        if (a.userConvDecl != nullptr && a.userConvDecl == b.userConvDecl) {
            if (a.secondKind != b.secondKind) {
                return static_cast<int>(a.secondKind) - static_cast<int>(b.secondKind);
            }
            if (a.bindsRvalueToRvalueRef != b.bindsRvalueToRvalueRef) {
                return a.bindsRvalueToRvalueRef ? -1 : 1;
            }
        }
        return 0;
    }

    return 0;
}

int Sema::inheritanceDepth(const std::string& derivedStruct, const std::string& baseStruct) const
{
    if (derivedStruct.empty() || baseStruct.empty()) {
        return -1;
    }
    if (derivedStruct == baseStruct) {
        return 0;
    }
    std::queue<std::pair<std::string, int>> work;
    std::unordered_set<std::string> visited;
    work.push({ derivedStruct, 0 });
    visited.insert(derivedStruct);
    while (!work.empty()) {
        const auto [curName, depth] = work.front();
        work.pop();
        const auto sit = structs_.find(curName);
        if (sit == structs_.end() || sit->second == nullptr) {
            continue;
        }
        const StructDecl* sd = sit->second;
        auto pushBase = [&](const std::string& bName) {
            if (bName.empty() || !visited.insert(bName).second) {
                return;
            }
            if (bName == baseStruct) {
                work.push({ bName, depth + 1 });
                return;
            }
            work.push({ bName, depth + 1 });
        };
        if (!sd->baseStructName.empty()) {
            if (sd->baseStructName == baseStruct) {
                return depth + 1;
            }
            pushBase(sd->baseStructName);
        }
        for (const BaseClassSpec& bs : sd->bases) {
            if (bs.baseName == baseStruct) {
                return depth + 1;
            }
            pushBase(bs.baseName);
        }
    }
    return -1;
}

bool Sema::isExplicitConstructorOrOp(const FunctionDecl* decl)
{
    if (decl == nullptr || !decl->isExplicit) {
        return false;
    }
    if (decl->explicitCond == nullptr) {
        return true;
    }
    int64_t val = 1;
    if (evalConstExpr(decl->explicitCond, val)) {
        return val != 0;
    }
    return true;
}

ImplicitConversionSequence Sema::buildICS(
    const Expr* argExpr,
    const Type& argType,
    const Type& paramType,
    bool allowUserDefined,
    bool allowExplicit,
    bool isTemplateInst)
{
    ImplicitConversionSequence ics;
    ics.isReferenceBinding = paramType.isReference;

    // Bound recursive buildICS expansion (e.g., mutual converting constructors / UDC chains).
    static thread_local int s_buildIcsDepth = 0;
    if (s_buildIcsDepth >= 12) {
        return ics;
    }
    struct BuildIcsDepthGuard {
        int& depth;
        explicit BuildIcsDepthGuard(int& d)
            : depth(d)
        {
            ++depth;
        }
        ~BuildIcsDepthGuard() { --depth; }
    } depthGuard(s_buildIcsDepth);

    // Preserve generic pattern matching for unresolved template parameters.
    if (argType.base == BaseTypeKind::TemplateParam || paramType.base == BaseTypeKind::TemplateParam) {
        ics.rank = ConversionRank::ExactMatch;
        ics.primaryKind = ConversionKind::Identity;
        return ics;
    }

    // [ISO/IEC 14882:2024 §7.2.1] Named rvalue-reference id-expression is an lvalue.
    const bool argIsRValue = (argExpr != nullptr) ? !argExpr->isLValue : argType.isRvalueRef;
    const bool paramIsLValueRef = paramType.isReference && !paramType.isRvalueRef;
    const bool paramIsRValueRef = paramType.isReference && paramType.isRvalueRef;

    // [ISO/IEC 14882:2024 §12.2.4.1.5] Braced-init-list argument matching.
    if (const auto* il = dynamic_cast<const InitListExpr*>(argExpr);
        il != nullptr && il->typeName.empty()) {
        ics.isListInit = true;
        ics.initListSize = il->elements.size();
        if (isStdInitializerListType(paramType)) {
            // Unwrap reference wrapper check for const std::initializer_list<E>&.
            if (paramType.base == BaseTypeKind::Struct && !paramType.isPointer()
                && paramType.structName.rfind("std::initializer_list", 0) == 0
                && (!paramType.isReference || paramType.isPointeeConst || paramIsRValueRef)) {
                Type elemParam = Type::fromTypeKind(TypeKind::Int32);
                const auto sit = structs_.find(paramType.structName);
                if (sit != structs_.end() && sit->second != nullptr && !sit->second->fields.empty()) {
                    elemParam = sit->second->fields[0].type;
                    if (elemParam.pointerDepth > 0) {
                        --elemParam.pointerDepth;
                    }
                    elemParam.isPointeeConst = false;
                }
                bool allOk = true;
                for (const Expr* elem : il->elements) {
                    const ImplicitConversionSequence elemIcs = buildICS(elem, elem->richType, elemParam, false, false, false);
                    if (!elemIcs.isValid()) {
                        allOk = false;
                        break;
                    }
                }
                if (allOk) {
                    ics.rank = ConversionRank::ExactMatch;
                    ics.primaryKind = ConversionKind::InitializerList;
                    ics.isInitListParam = true;
                    return ics;
                }
            }
            // [ISO/IEC 14882:2024 §12.2.4.1.5] Do not fall through to private std::initializer_list constructors.
            return ics;
        }
        if (paramType.base == BaseTypeKind::Struct && !paramType.isPointer()
            && (!paramType.isReference || paramType.isPointeeConst || paramIsRValueRef)) {
            const std::string ctorKey = paramType.structName + "::__ctor";
            const auto ovIt = overloads_.find(ctorKey);
            if (ovIt != overloads_.end()) {
                // [ISO/IEC 14882:2024 §12.2.2.8/1] Prefer std::initializer_list constructors for non-empty braced-init-lists.
                if (!il->elements.empty()) {
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl != nullptr && !allowExplicit && isExplicitConstructorOrOp(sig.decl)) {
                            continue;
                        }
                        if (sig.paramTypes.size() >= 1 && isStdInitializerListType(sig.paramTypes[0])) {
                            bool tailDefaults = true;
                            for (size_t k = 1; k < sig.paramTypes.size(); ++k) {
                                if (sig.decl == nullptr || k >= sig.decl->params.size() || sig.decl->params[k].defaultValue == nullptr) {
                                    tailDefaults = false;
                                    break;
                                }
                            }
                            if (tailDefaults) {
                                const ImplicitConversionSequence ilIcs = buildICS(argExpr, argType, sig.paramTypes[0], false, false, false);
                                if (ilIcs.isValid()) {
                                    ics.rank = ConversionRank::UserDefined;
                                    ics.primaryKind = ConversionKind::UserDefinedCtor;
                                    ics.secondKind = ConversionKind::InitializerList;
                                    ics.userConvDecl = sig.decl;
                                    ics.isUserConvCtor = true;
                                    ics.isListInit = true;
                                    if (paramType.isReference) {
                                        ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                                        ics.addsConst = paramType.isPointeeConst;
                                    }
                                    return ics;
                                }
                            }
                        }
                    }
                }
                for (const FunctionSignature& sig : ovIt->second) {
                    if (sig.decl != nullptr && !allowExplicit && isExplicitConstructorOrOp(sig.decl)) {
                        continue;
                    }
                    if (sig.paramTypes.size() >= 1 && isStdInitializerListType(sig.paramTypes[0])) {
                        continue;
                    }
                    if (sig.paramTypes.size() < il->elements.size()) {
                        continue;
                    }
                    bool hasAllDefaults = true;
                    for (size_t k = il->elements.size(); k < sig.paramTypes.size(); ++k) {
                        if (sig.decl == nullptr || k >= sig.decl->params.size() || sig.decl->params[k].defaultValue == nullptr) {
                            hasAllDefaults = false;
                            break;
                        }
                    }
                    if (!hasAllDefaults) {
                        continue;
                    }
                    bool ok = true;
                    for (size_t k = 0; k < il->elements.size(); ++k) {
                        const ImplicitConversionSequence eIcs = buildICS(il->elements[k], il->elements[k]->richType, sig.paramTypes[k], false, false, false);
                        if (!eIcs.isValid()) {
                            ok = false;
                            break;
                        }
                    }
                    if (ok) {
                        ics.rank = ConversionRank::UserDefined;
                        ics.primaryKind = ConversionKind::UserDefinedCtor;
                        ics.userConvDecl = sig.decl;
                        ics.isUserConvCtor = true;
                        if (paramType.isReference) {
                            ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                            ics.addsConst = paramType.isPointeeConst;
                        }
                        return ics;
                    }
                }
            } else {
                const auto sit = structs_.find(paramType.structName);
                if (sit != structs_.end() && sit->second != nullptr && sit->second->bases.empty()
                    && il->elements.size() <= sit->second->fields.size()) {
                    bool ok = true;
                    for (size_t k = 0; k < il->elements.size(); ++k) {
                        const Type& ft = sit->second->fields[k].type;
                        if (ft.isArray()) {
                            if (dynamic_cast<const InitListExpr*>(il->elements[k]) == nullptr) {
                                ok = false;
                                break;
                            }
                        } else {
                            const ImplicitConversionSequence eIcs = buildICS(il->elements[k], il->elements[k]->richType, ft, false, false, false);
                            if (!eIcs.isValid()) {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok) {
                        ics.rank = ConversionRank::ExactMatch;
                        ics.primaryKind = ConversionKind::Identity;
                        if (paramType.isReference) {
                            ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                            ics.addsConst = paramType.isPointeeConst;
                        }
                        return ics;
                    }
                }
            }
        }
        if ((!paramType.isReference || paramType.isPointeeConst || paramIsRValueRef)
            && il->elements.size() == 1 && paramType.base != BaseTypeKind::Struct) {
            ImplicitConversionSequence scalarIcs = buildICS(il->elements[0], il->elements[0]->richType, paramType, false, false, false);
            scalarIcs.isListInit = true;
            scalarIcs.initListSize = 1;
            return scalarIcs;
        }
        if ((!paramType.isReference || paramType.isPointeeConst || paramIsRValueRef)
            && il->elements.empty() && paramType.base != BaseTypeKind::Struct) {
            ics.rank = ConversionRank::ExactMatch;
            ics.primaryKind = ConversionKind::Identity;
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }
        ics.rank = ConversionRank::Invalid;
        return ics;
    }

    auto isCanonicalArrayType = [&](const Type& t) -> bool {
        if (t.isArray()) {
            return true;
        }
        if (t.isPointer() || tu_ == nullptr || tu_->typeSystem == nullptr || !t.canonicalType.isValid()) {
            return false;
        }
        QualType qt = t.canonicalType;
        const TypeNodeKind k = tu_->typeSystem->kindOf(qt);
        if (k == TypeNodeKind::LValueRef || k == TypeNodeKind::RValueRef) {
            qt = tu_->typeSystem->nodeOf(qt.id).pointee;
        }
        return qt.isValid() && tu_->typeSystem->kindOf(qt) == TypeNodeKind::Array;
    };
    const bool argIsArray = isCanonicalArrayType(argType);
    const bool paramIsArray = isCanonicalArrayType(paramType);

    // Array parameter or reference to array: T[N] -> T (&)[N], or flexible T[] -> T (&)[].
    if (argIsArray && paramIsArray
        && argType.base == paramType.base && argType.structName == paramType.structName
        && argType.pointerDepth == paramType.pointerDepth
        && (paramType.arrayLength == 0 || argType.arrayLength == paramType.arrayLength)) {
        if ((argType.isConst || argType.isPointeeConst) && !paramType.isConst && !paramType.isPointeeConst) {
            return ics;
        }
        ics.rank = ConversionRank::ExactMatch;
        ics.primaryKind = ConversionKind::Identity;
        ics.bindsLvalueToLvalueRef = paramIsLValueRef && !paramType.isPointeeConst && !paramType.isConst;
        return ics;
    }

    // [ISO/IEC 14882:2024 §7.3.2] Array-to-pointer decay.
    if (argIsArray && paramType.isPointer() && !paramIsArray) {
        Type decayed = argType;
        decayed.arrayLength = 0;
        if (decayed.pointerDepth == 0) {
            decayed.isPointeeConst = decayed.isPointeeConst || decayed.isConst;
            decayed.isPointeeVolatile = decayed.isPointeeVolatile || decayed.isVolatile;
            decayed.isConst = false;
            decayed.isVolatile = false;
        }
        ++decayed.pointerDepth;
        if ((decayed.base == paramType.base && decayed.structName == paramType.structName
                && decayed.pointerDepth == paramType.pointerDepth)
            || (paramType.base == BaseTypeKind::Void && paramType.pointerDepth == 1)) {
            if (decayed.isPointeeConst && !paramType.isPointeeConst) {
                return ics;
            }
            const bool addsC = (!decayed.isPointeeConst && paramType.isPointeeConst);
            if (paramType.base == BaseTypeKind::Void && decayed.base != BaseTypeKind::Void) {
                ics.rank = ConversionRank::StandardConversion;
                ics.primaryKind = ConversionKind::PointerConversion;
                ics.addsConst = addsC;
            } else {
                ics.rank = ConversionRank::ExactMatch;
                ics.primaryKind = addsC ? ConversionKind::Qualification : ConversionKind::ArrayToPointer;
                ics.addsConst = addsC;
            }
            return ics;
        }
        return ics;
    }

    // [ISO/IEC 14882:2024 §7.3.2] Arrays do not bind directly to non-array, non-pointer parameters.
    if (argIsArray && !paramIsArray && !paramType.isPointer()) {
        if (paramType.base == BaseTypeKind::Bool
            && (!paramType.isReference || paramType.isPointeeConst || paramIsRValueRef)) {
            ics.rank = ConversionRank::StandardConversion;
            ics.primaryKind = ConversionKind::BooleanConversion;
            ics.isPointerToBool = true;
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }
        if (allowUserDefined) {
            goto try_udc;
        }
        return ics;
    }

    // [ISO/IEC 14882:2024 §7.3.12] Nullptr and pointer conversions.
    if (argType.pointerDepth > 0 || paramType.pointerDepth > 0) {
        if (argType.base == BaseTypeKind::NullPtr && paramType.pointerDepth > 0) {
            ics.rank = ConversionRank::StandardConversion;
            ics.primaryKind = ConversionKind::PointerConversion;
            ics.isNullPtrConv = true;
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }
        if (argType.pointerDepth > 0 && paramType.base == BaseTypeKind::Bool && !paramType.isPointer()
            && (!paramType.isReference || paramType.isPointeeConst || paramIsRValueRef)) {
            // [ISO/IEC 14882:2024 §7.3.15] Pointer-to-bool standard conversion ranks lower than pointer-to-void*.
            ics.rank = ConversionRank::StandardConversion;
            ics.primaryKind = ConversionKind::BooleanConversion;
            ics.isPointerToBool = true;
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }
        if (argType.pointerDepth == 0 || paramType.pointerDepth == 0) {
            if (allowUserDefined) {
                goto try_udc;
            }
            return ics;
        }
        // [ISO/IEC 14882:2024 §7.3.12] Allow decayed function pointer (void*) to convert to typed function pointer.
        if (paramType.base == BaseTypeKind::Function && paramType.pointerDepth >= 1
            && argType.base == BaseTypeKind::Void && argType.pointerDepth == 1) {
            ics.rank = ConversionRank::StandardConversion;
            ics.primaryKind = ConversionKind::PointerConversion;
            return ics;
        }
        // [ISO/IEC 14882:2024 §7.3.12] Any object pointer (including T**) converts to void*.
        if (paramType.base == BaseTypeKind::Void && paramType.pointerDepth == 1
            && (argType.base != BaseTypeKind::Void || argType.pointerDepth > 1)) {
            if (argType.pointerDepth == 1 && argType.isPointeeConst && !paramType.isPointeeConst) {
                return ics;
            }
            ics.rank = ConversionRank::StandardConversion;
            ics.primaryKind = ConversionKind::PointerConversion;
            ics.addsConst = (argType.pointerDepth == 1 && !argType.isPointeeConst && paramType.isPointeeConst);
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
            }
            return ics;
        }
        if (argType.pointerDepth == paramType.pointerDepth) {
            if (argType.base == paramType.base && argType.structName == paramType.structName) {
                if (paramIsRValueRef && !argIsRValue) {
                    // [ISO/IEC 14882:2024 §9.4.4] Rvalue reference cannot bind an lvalue pointer.
                    return ics;
                }
                if (argType.pointerDepth >= 2 && tu_ != nullptr && tu_->typeSystem != nullptr
                    && argType.canonicalType.isValid() && paramType.canonicalType.isValid()
                    && tu_->typeSystem->isPointer(argType.canonicalType)
                    && tu_->typeSystem->isPointer(paramType.canonicalType)) {
                    const QualType srcQt = argType.canonicalType.unqualified();
                    const QualType dstQt = paramType.canonicalType.unqualified();
                    // [ISO/IEC 14882:2024 §7.3.6] Multi-level qualification conversion check via TypeSystem.
                    if (!tu_->typeSystem->multiLevelQualificationConvertible(srcQt, dstQt)) {
                        return ics;
                    }
                    ics.rank = ConversionRank::ExactMatch;
                    ics.addsConst = (srcQt != dstQt) || (!argType.isPointeeConst && paramType.isPointeeConst);
                    ics.primaryKind = ics.addsConst ? ConversionKind::Qualification : ConversionKind::Identity;
                    if (paramType.isReference) {
                        ics.bindsLvalueToLvalueRef = paramIsLValueRef && !paramType.isPointeeConst && !paramType.isConst;
                        ics.bindsRvalueToRvalueRef = paramIsRValueRef && argIsRValue;
                    }
                    return ics;
                }
                if (argType.isPointeeConst && !paramType.isPointeeConst) {
                    return ics;
                }
                if (argType.isPointeeVolatile && !paramType.isPointeeVolatile) {
                    return ics;
                }
                ics.rank = ConversionRank::ExactMatch;
                ics.addsConst = (!argType.isPointeeConst && paramType.isPointeeConst);
                ics.addsVolatile = (!argType.isPointeeVolatile && paramType.isPointeeVolatile);
                ics.primaryKind = (ics.addsConst || ics.addsVolatile) ? ConversionKind::Qualification : ConversionKind::Identity;
                if (paramType.isReference) {
                    ics.bindsLvalueToLvalueRef = paramIsLValueRef && !paramType.isPointeeConst && !paramType.isConst;
                    ics.bindsRvalueToRvalueRef = paramIsRValueRef && argIsRValue;
                }
                return ics;
            }
            if (paramType.base == BaseTypeKind::Void && paramType.pointerDepth == 1) {
                if (argType.isPointeeConst && !paramType.isPointeeConst) {
                    return ics;
                }
                ics.rank = ConversionRank::StandardConversion;
                ics.primaryKind = ConversionKind::PointerConversion;
                ics.addsConst = (!argType.isPointeeConst && paramType.isPointeeConst);
                return ics;
            }
            if (argType.base == BaseTypeKind::Struct && paramType.base == BaseTypeKind::Struct) {
                const int depth = inheritanceDepth(argType.structName, paramType.structName);
                if (depth >= 0) {
                    if (depth > 0) {
                        uint64_t off = 0;
                        bool ambig = false;
                        AccessSpecifier baseAcc = AccessSpecifier::Public;
                        if (!findBaseSubobjectOffset(argType.structName, paramType.structName, off, ambig, baseAcc) || ambig) {
                            return ics;
                        }
                        if (baseAcc == AccessSpecifier::Private && !isFriendOf(argType.structName)) {
                            return ics;
                        }
                    }
                    if (argType.isPointeeConst && !paramType.isPointeeConst) {
                        return ics;
                    }
                    ics.rank = ConversionRank::StandardConversion;
                    ics.primaryKind = ConversionKind::DerivedToBase;
                    ics.isDerivedToBase = true;
                    ics.inheritanceDepth = depth;
                    ics.addsConst = (!argType.isPointeeConst && paramType.isPointeeConst);
                    if (paramType.isReference) {
                        if (!paramIsRValueRef && !paramType.isPointeeConst && !paramType.isConst) {
                            return ImplicitConversionSequence { };
                        }
                        ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                    }
                    return ics;
                }
            }
        }
        return ics;
    }

    // [ISO/IEC 14882:2024 §9.4.4] lvalues cannot bind to non-const lvalue-ref after a converting temporary is created.
    {
        const bool sameBaseObj = (argType.base == paramType.base && argType.structName == paramType.structName
            && argType.isLongLong == paramType.isLongLong);
        const bool isDerivedStructRef = (argType.base == BaseTypeKind::Struct
            && paramType.base == BaseTypeKind::Struct
            && inheritanceDepth(argType.structName, paramType.structName) > 0);
        if (paramIsLValueRef && !paramType.isPointeeConst && !paramType.isConst) {
            if ((!sameBaseObj && !isDerivedStructRef) || argIsRValue || argType.isConst || argType.isPointeeConst) {
                return ics;
            }
        }
        if (paramIsRValueRef && sameBaseObj && !argIsRValue && !isTemplateInst) {
            // Non-template rvalue reference cannot bind an lvalue of the exact same type.
            return ics;
        }
    }

    // Struct types: identity, derived-to-base, or user-defined conversions.
    if (argType.base == BaseTypeKind::Struct || paramType.base == BaseTypeKind::Struct) {
        if (argType.base == BaseTypeKind::Struct && paramType.base == BaseTypeKind::Struct) {
            if (argType.structName == paramType.structName) {
                ics.rank = ConversionRank::ExactMatch;
                ics.primaryKind = ConversionKind::Identity;
                if (paramType.isReference) {
                    if (argIsRValue) {
                        ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                        ics.addsConst = paramType.isPointeeConst;
                    } else {
                        ics.bindsLvalueToLvalueRef = paramIsLValueRef && !paramType.isPointeeConst;
                        ics.addsConst = (!argType.isConst && !argType.isPointeeConst && paramType.isPointeeConst);
                    }
                }
                return ics;
            }
            const int depth = inheritanceDepth(argType.structName, paramType.structName);
            if (depth > 0) {
                uint64_t off = 0;
                bool ambig = false;
                AccessSpecifier baseAcc = AccessSpecifier::Public;
                if (!findBaseSubobjectOffset(argType.structName, paramType.structName, off, ambig, baseAcc) || ambig) {
                    return ics;
                }
                if (baseAcc == AccessSpecifier::Private && !isFriendOf(argType.structName)) {
                    return ics;
                }
                ics.rank = ConversionRank::StandardConversion;
                ics.primaryKind = ConversionKind::DerivedToBase;
                ics.isDerivedToBase = true;
                ics.inheritanceDepth = depth;
                return ics;
            }
        }
        if (allowUserDefined) {
            goto try_udc;
        }
        return ics;
    }

    // Void never converts implicitly.
    if (argType.base == BaseTypeKind::Void || paramType.base == BaseTypeKind::Void) {
        if (argType.base == paramType.base) {
            ics.rank = ConversionRank::ExactMatch;
            ics.primaryKind = ConversionKind::Identity;
        }
        return ics;
    }

    // Same scalar base type (enums must share exact enum type identity).
    if (argType.base == paramType.base && argType.isLongLong == paramType.isLongLong
        && (argType.base != BaseTypeKind::Enum || argType.structName == paramType.structName)) {
        ics.rank = ConversionRank::ExactMatch;
        ics.primaryKind = ConversionKind::Identity;
        if (paramType.isReference) {
            if (argIsRValue) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            } else {
                ics.bindsLvalueToLvalueRef = paramIsLValueRef && !paramType.isPointeeConst;
                ics.addsConst = (!argType.isConst && !argType.isPointeeConst && paramType.isPointeeConst);
            }
        }
        return ics;
    }

    {
        Type argPlain = argType;
        argPlain.isReference = false;
        argPlain.isRvalueRef = false;
        Type paramPlain = paramType;
        paramPlain.isReference = false;
        paramPlain.isRvalueRef = false;

        // Enums convert implicitly to integral types only if unscoped (or legacy phase Enum behavior).
        if (argPlain.base == BaseTypeKind::Enum && paramPlain.isArithmetic()) {
            const auto eit = enums_.find(argPlain.structName);
            if (eit != enums_.end() && eit->second != nullptr && eit->second->isScoped) {
                return ics;
            }
            ics.rank = (paramPlain.base == BaseTypeKind::Int32) ? ConversionRank::Promotion : ConversionRank::StandardConversion;
            ics.primaryKind = (ics.rank == ConversionRank::Promotion)
                ? ConversionKind::IntegralPromotion
                : ConversionKind::IntegralConversion;
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }

        // [ISO/IEC 14882:2024 §7.3.7] Integral promotions.
        if ((argPlain.base == BaseTypeKind::Bool || argPlain.base == BaseTypeKind::Int8 || argPlain.base == BaseTypeKind::UInt8
                || argPlain.base == BaseTypeKind::Int16 || argPlain.base == BaseTypeKind::UInt16
                || argPlain.base == BaseTypeKind::Char8 || argPlain.base == BaseTypeKind::Char16)
            && paramPlain.base == BaseTypeKind::Int32) {
            ics.rank = ConversionRank::Promotion;
            ics.primaryKind = ConversionKind::IntegralPromotion;
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }

        // [ISO/IEC 14882:2024 §7.3.8] Floating-point promotion.
        if (argPlain.base == BaseTypeKind::Float32 && paramPlain.base == BaseTypeKind::Float64) {
            ics.rank = ConversionRank::Promotion;
            ics.primaryKind = ConversionKind::FloatingPromotion;
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }

        // [ISO/IEC 14882:2024 §7.3.9–§7.3.15] Standard arithmetic and boolean conversions.
        if (argPlain.isArithmetic() && paramPlain.isArithmetic()) {
            ics.rank = ConversionRank::StandardConversion;
            if (paramPlain.base == BaseTypeKind::Bool) {
                ics.primaryKind = ConversionKind::BooleanConversion;
            } else if (argPlain.isFloatingPoint() && paramPlain.isFloatingPoint()) {
                ics.primaryKind = ConversionKind::FloatingConversion;
            } else if (argPlain.isFloatingPoint() != paramPlain.isFloatingPoint()) {
                ics.primaryKind = ConversionKind::FloatIntConversion;
            } else {
                ics.primaryKind = ConversionKind::IntegralConversion;
            }
            if (paramType.isReference) {
                ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                ics.addsConst = paramType.isPointeeConst;
            }
            return ics;
        }
    }

    if (!allowUserDefined) {
        return ics;
    }

try_udc:
    // [ISO/IEC 14882:2024 §12.2.4.1.2] Single user-defined conversion step (converting ctor or conversion op).
    if (paramType.base == BaseTypeKind::Struct && !paramType.isPointer()
        && (!paramType.isReference || paramType.isPointeeConst || paramIsRValueRef)) {
        const std::string ctorKey = paramType.structName + "::__ctor";
        const auto ovIt = overloads_.find(ctorKey);
        if (ovIt != overloads_.end()) {
            FunctionDecl* bestCtor = nullptr;
            ImplicitConversionSequence bestInner;
            int matches = 0;
            for (const FunctionSignature& sig : ovIt->second) {
                if (sig.decl == nullptr || sig.paramTypes.empty()) {
                    continue;
                }
                if (!allowExplicit && isExplicitConstructorOrOp(sig.decl)) {
                    continue;
                }
                bool tailHasDefaults = true;
                for (size_t k = 1; k < sig.paramTypes.size(); ++k) {
                    if (k >= sig.decl->params.size() || sig.decl->params[k].defaultValue == nullptr) {
                        tailHasDefaults = false;
                        break;
                    }
                }
                if (!tailHasDefaults) {
                    continue;
                }
                const ImplicitConversionSequence inner = buildICS(argExpr, argType, sig.paramTypes[0], false, false, false);
                if (!inner.isValid()) {
                    continue;
                }
                if (bestCtor == nullptr || compareICS(inner, bestInner) < 0) {
                    bestCtor = sig.decl;
                    bestInner = inner;
                    matches = 1;
                } else if (compareICS(inner, bestInner) == 0) {
                    ++matches;
                }
            }
            if (bestCtor != nullptr && matches == 1) {
                ics.rank = ConversionRank::UserDefined;
                ics.primaryKind = ConversionKind::UserDefinedCtor;
                ics.secondKind = bestInner.primaryKind;
                ics.userConvDecl = bestCtor;
                ics.isUserConvCtor = true;
                if (paramType.isReference) {
                    ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                    ics.addsConst = paramType.isPointeeConst;
                }
                return ics;
            }
        }
        // Probe templated converting constructors (e.g. Span<T>(T (&arr)[N]), unique_ptr<B>(unique_ptr<D>&&)).
        if (argExpr != nullptr) {
            const size_t savedDiags = diagnostics_.snapshot();
            std::string tmplKey = ctorKey;
            std::vector<FunctionDecl*> tmplDecls;
            bool tmplAmbig = false;
            const bool foundTmpl = resolveFunctionTemplateCall(
                tmplKey, { }, { const_cast<Expr*>(argExpr) }, tmplDecls, tmplAmbig, argExpr->location, true);
            diagnostics_.restore(savedDiags);
            if (foundTmpl && !tmplAmbig && tmplDecls.size() == 1 && tmplDecls[0] != nullptr
                && (allowExplicit || !isExplicitConstructorOrOp(tmplDecls[0]))) {
                ics.rank = ConversionRank::UserDefined;
                ics.primaryKind = ConversionKind::UserDefinedCtor;
                ics.secondKind = ConversionKind::Identity;
                ics.userConvDecl = tmplDecls[0];
                ics.isUserConvCtor = true;
                if (paramType.isReference) {
                    ics.bindsRvalueToRvalueRef = paramIsRValueRef;
                    ics.addsConst = paramType.isPointeeConst;
                }
                return ics;
            }
        }
    }

    if (argType.base == BaseTypeKind::Struct && !argType.isPointer()) {
        const auto sit = structs_.find(argType.structName);
        if (sit != structs_.end() && sit->second != nullptr) {
            FunctionDecl* bestOp = nullptr;
            ImplicitConversionSequence bestSecond;
            int matches = 0;
            const bool argConst = argType.isConst || argType.isPointeeConst;
            for (FunctionDecl* method : sit->second->methods) {
                if (method == nullptr || method->name.rfind("operator ", 0) != 0 || !method->params.empty()) {
                    continue;
                }
                if (argConst && !method->isConstMethod) {
                    continue;
                }
                if (!allowExplicit && isExplicitConstructorOrOp(method)) {
                    continue;
                }
                const ImplicitConversionSequence second = buildICS(nullptr, method->returnRichType, paramType, false, false, false);
                if (!second.isValid()) {
                    continue;
                }
                if (bestOp == nullptr || compareICS(second, bestSecond) < 0) {
                    bestOp = method;
                    bestSecond = second;
                    matches = 1;
                } else if (compareICS(second, bestSecond) == 0) {
                    ++matches;
                }
            }
            if (bestOp != nullptr && matches == 1) {
                ics.rank = ConversionRank::UserDefined;
                ics.primaryKind = ConversionKind::UserDefinedConvOp;
                ics.secondKind = bestSecond.primaryKind;
                ics.userConvDecl = bestOp;
                ics.isUserConvCtor = false;
                return ics;
            }
        }
    }

    return ics;
}

const OverloadCandidate* Sema::resolveOverloadCandidates(
    std::vector<OverloadCandidate>& candidates,
    bool isConstObject,
    SourceLocation loc,
    bool& outAmbiguous) const
{
    outAmbiguous = false;
    std::vector<size_t> viableIndices;
    for (size_t i = 0; i < candidates.size(); ++i) {
        OverloadCandidate& cand = candidates[i];
        if (!cand.viable) {
            continue;
        }
        if (cand.isMemberMethod && isConstObject && !cand.isConstMethod) {
            continue;
        }
        bool allValid = true;
        for (const ImplicitConversionSequence& ics : cand.icsList) {
            if (!ics.isValid()) {
                allValid = false;
                break;
            }
        }
        if (allValid) {
            viableIndices.push_back(i);
        }
    }

    if (viableIndices.empty()) {
        return nullptr;
    }

    // [ISO/IEC 14882:2024 §12.2.4.1] Pairwise best viable function selection.
    auto isStrictlyBetter = [&](const OverloadCandidate& a, const OverloadCandidate& b) -> bool {
        const size_t n = std::min(a.icsList.size(), b.icsList.size());
        bool anyBetter = false;
        for (size_t i = 0; i < n; ++i) {
            const int cmp = compareICS(a.icsList[i], b.icsList[i]);
            if (cmp > 0) {
                return false;
            }
            if (cmp < 0) {
                anyBetter = true;
            }
        }
        if (anyBetter) {
            return true;
        }
        // Tie-breaker 1: non-template beats template specialization.
        if (a.isTemplateInstantiation != b.isTemplateInstantiation) {
            return !a.isTemplateInstantiation;
        }
        // Tie-breaker 2: non-rewritten candidate beats C++20/23 rewritten candidate.
        if (a.isRewritten != b.isRewritten) {
            return !a.isRewritten;
        }
        // Tie-breaker 3: non-reversed candidate beats reversed candidate.
        if (a.isReversed != b.isReversed) {
            return !a.isReversed;
        }
        // Tie-breaker 4: non-const method beats const method on non-const receiver.
        if (!isConstObject && a.isMemberMethod && b.isMemberMethod && a.isConstMethod != b.isConstMethod) {
            return !a.isConstMethod;
        }
        // Tie-breaker 4b: [ISO/IEC 14882:2024 §12.2.4.3] Prefer non-volatile member overload over volatile overload.
        if (a.isMemberMethod && b.isMemberMethod && a.decl != nullptr && b.decl != nullptr
            && a.decl->isVolatileMethod != b.decl->isVolatileMethod) {
            return !a.decl->isVolatileMethod;
        }
        // Tie-breaker 5: [ISO/IEC 14882:2024 §12.2.4.3] Rvalue ref-qualified method beats lvalue ref-qualified on rvalue receiver.
        if (a.isMemberMethod && b.isMemberMethod && a.decl != nullptr && b.decl != nullptr
            && a.decl->refQualifier != b.decl->refQualifier) {
            if (a.decl->refQualifier == RefQualifier::RValue && b.decl->refQualifier == RefQualifier::LValue) {
                return true;
            }
        }
        return false;
    };

    size_t bestViablePos = 0;
    for (size_t i = 1; i < viableIndices.size(); ++i) {
        if (isStrictlyBetter(candidates[viableIndices[i]], candidates[viableIndices[bestViablePos]])) {
            bestViablePos = i;
        }
    }

    const OverloadCandidate& best = candidates[viableIndices[bestViablePos]];
    for (size_t i = 0; i < viableIndices.size(); ++i) {
        if (i == bestViablePos) {
            continue;
        }
        if (!isStrictlyBetter(best, candidates[viableIndices[i]])) {
            diagnostics_.emitError(DiagnosticId::AmbiguousOverload, loc, best.resolvedKey);
            outAmbiguous = true;
            return nullptr;
        }
    }

    if (best.decl != nullptr && best.decl->isDeleted) {
        // [ISO/IEC 14882:2024 §9.5.3] Deleted best viable overload is ill-formed.
        diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, loc, best.resolvedKey);
        outAmbiguous = true;
        return nullptr;
    }

    return &best;
}

Expr* Sema::cloneDefaultArgExpr(const Expr* expr)
{
    if (expr == nullptr) {
        return nullptr;
    }
    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
        auto copy = std::make_unique<IntLiteralExpr>(*il);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(expr)) {
        auto copy = std::make_unique<FloatLiteralExpr>(*fl);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(expr)) {
        auto copy = std::make_unique<BoolLiteralExpr>(*bl);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* nl = dynamic_cast<const NullLiteralExpr*>(expr)) {
        auto copy = std::make_unique<NullLiteralExpr>(*nl);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(expr)) {
        auto copy = std::make_unique<StringLiteralExpr>(*sl);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* dr = dynamic_cast<const DeclRefExpr*>(expr)) {
        auto copy = std::make_unique<DeclRefExpr>(*dr);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* qr = dynamic_cast<const QualifiedRefExpr*>(expr)) {
        auto copy = std::make_unique<QualifiedRefExpr>(*qr);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* ue = dynamic_cast<const UnaryExpr*>(expr)) {
        auto copy = std::make_unique<UnaryExpr>(*ue);
        copy->operand = cloneDefaultArgExpr(ue->operand);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* be = dynamic_cast<const BinaryExpr*>(expr)) {
        auto copy = std::make_unique<BinaryExpr>(*be);
        copy->lhs = cloneDefaultArgExpr(be->lhs);
        copy->rhs = cloneDefaultArgExpr(be->rhs);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* ce = dynamic_cast<const CastExpr*>(expr)) {
        auto copy = std::make_unique<CastExpr>(*ce);
        copy->expr = cloneDefaultArgExpr(ce->expr);
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* c = dynamic_cast<const CallExpr*>(expr)) {
        auto copy = std::make_unique<CallExpr>(*c);
        copy->calleeExpr = cloneDefaultArgExpr(c->calleeExpr);
        copy->args.clear();
        for (const Expr* a : c->args) {
            copy->args.push_back(cloneDefaultArgExpr(a));
        }
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    if (const auto* ile = dynamic_cast<const InitListExpr*>(expr)) {
        auto copy = std::make_unique<InitListExpr>(*ile);
        copy->elements.clear();
        for (const Expr* el : ile->elements) {
            copy->elements.push_back(cloneDefaultArgExpr(el));
        }
        Expr* raw = copy.get();
        tu_->synthesizedNodes.push_back(std::move(copy));
        return raw;
    }
    return const_cast<Expr*>(expr);
}

bool Sema::applyDefaultArgsAndConversions(CallExpr* call, const OverloadCandidate& winner)
{
    if (call == nullptr || winner.decl == nullptr) {
        return true;
    }
    const FunctionDecl* decl = winner.decl;
    const size_t paramOffset = (!decl->params.empty() && decl->params[0].isExplicitObject) ? 1u : 0u;

    // 1. Apply single-step user-defined conversion wrappers onto existing arguments.
    const size_t origArgs = call->args.size();
    for (size_t i = 0; i < origArgs && i < winner.icsList.size(); ++i) {
        const ImplicitConversionSequence& ics = winner.icsList[i];
        // [ISO/IEC 14882:2024 §7.6.1.3] Reject deleted or inaccessible copy constructors on evaluated ellipsis arguments.
        if (ics.primaryKind == ConversionKind::EllipsisConv && !inUnevaluatedContext_ && call->args[i] != nullptr) {
            const Type& argT = call->args[i]->richType;
            if (argT.base == BaseTypeKind::Struct && !argT.isPointer()) {
                if (const auto sit = structs_.find(argT.structName); sit != structs_.end() && sit->second != nullptr && sit->second->copyCtorDeleted) {
                    diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, call->args[i]->location, argT.structName + "::__ctor");
                    return false;
                }
                const std::string ctorKey = argT.structName + "::__ctor";
                if (const auto ovIt = overloads_.find(ctorKey); ovIt != overloads_.end()) {
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl != nullptr && sig.paramTypes.size() == 1) {
                            const Type& p0 = sig.paramTypes[0];
                            if (p0.isReference && !p0.isRvalueRef && !p0.isPointer() && p0.structName == argT.structName) {
                                if (sig.decl->isDeleted) {
                                    diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, call->args[i]->location, ctorKey);
                                    return false;
                                }
                                if (!checkMemberAccess(sig.decl->ownerStruct, sig.decl->access, call->args[i]->location, ctorKey)) {
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
        }
        if ((i + paramOffset) < decl->params.size() && !inUnevaluatedContext_ && call->args[i] != nullptr) {
            const Type& paramT = decl->params[i + paramOffset].richType;
            if (auto* il = dynamic_cast<InitListExpr*>(call->args[i]);
                il != nullptr && il->typeName.empty() && paramT.base == BaseTypeKind::Struct && !paramT.isPointer()
                && ics.userConvDecl == nullptr) {
                Type st = paramT;
                st.isReference = false;
                st.isRvalueRef = false;
                st.isConst = false;
                st.isPointeeConst = false;
                il->typeName = st.structName;
                il->richType = st;
                il->inferredType = st.toTypeKind();
            }
            const Type& argT = call->args[i]->richType;
            if (!paramT.isPointer() && !paramT.isReference && paramT.base == BaseTypeKind::Struct
                && !argT.isPointer() && argT.base == BaseTypeKind::Struct && argT.structName == paramT.structName
                && call->args[i]->isLValue) {
                if (const auto sit = structs_.find(paramT.structName); sit != structs_.end() && sit->second != nullptr && sit->second->copyCtorDeleted) {
                    diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, call->args[i]->location, paramT.structName + "::__ctor");
                    return false;
                }
                const std::string ctorKey = paramT.structName + "::__ctor";
                if (const auto ovIt = overloads_.find(ctorKey); ovIt != overloads_.end()) {
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl != nullptr && sig.paramTypes.size() == 1) {
                            const Type& p0 = sig.paramTypes[0];
                            if (p0.isReference && !p0.isRvalueRef && !p0.isPointer() && p0.structName == paramT.structName) {
                                if (sig.decl->isDeleted) {
                                    diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, call->args[i]->location, ctorKey);
                                    return false;
                                }
                                if (!checkMemberAccess(sig.decl->ownerStruct, sig.decl->access, call->args[i]->location, ctorKey)) {
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
        }
        if (ics.rank != ConversionRank::UserDefined || ics.userConvDecl == nullptr) {
            if ((i + paramOffset) < decl->params.size() && call->args[i] != nullptr) {
                resolveOverloadedFunctionAddress(call->args[i], decl->params[i + paramOffset].richType);
            }
            continue;
        }
        if (ics.isUserConvCtor && (i + paramOffset) < decl->params.size()) {
            Type targetT = decl->params[i + paramOffset].richType;
            targetT.isReference = false;
            targetT.isRvalueRef = false;
            targetT.isConst = false;
            targetT.isPointeeConst = false;
            if (const auto sit = structs_.find(targetT.structName);
                sit != structs_.end() && sit->second != nullptr && sit->second->isAbstract) {
                // [ISO/IEC 14882:2024 §11.7.4] Reject materializing an abstract class via converting constructor.
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, call->args[i]->location, targetT.structName);
                return false;
            }

            auto ctorCall = std::make_unique<CallExpr>();
            ctorCall->location = call->args[i]->location;
            ctorCall->callee = targetT.structName;
            size_t filledArgs = 1u;
            if (auto* ilArg = dynamic_cast<InitListExpr*>(call->args[i]);
                ilArg != nullptr && ilArg->typeName.empty() && ics.secondKind != ConversionKind::InitializerList) {
                // [ISO/IEC 14882:2024 §12.2.4.1.5] Unpack braced-init-list elements into multi-argument converting constructor.
                for (Expr* el : ilArg->elements) {
                    ctorCall->args.push_back(el);
                }
                filledArgs = ilArg->elements.size();
            } else {
                ctorCall->args.push_back(call->args[i]);
            }
            if (!appendCtorDefaultArgs(ctorCall->args, ics.userConvDecl, filledArgs, call->args[i]->location)) {
                return false;
            }
            ctorCall->resolvedDecl = ics.userConvDecl;
            ctorCall->resolvedCallee = targetT.structName + "::__ctor";
            ctorCall->richType = targetT;
            ctorCall->inferredType = TypeKind::Int64;
            call->args[i] = ctorCall.get();
            tu_->synthesizedNodes.push_back(std::move(ctorCall));
        } else if (!ics.isUserConvCtor) {
            auto memOwned = std::make_unique<MemberExpr>();
            memOwned->location = call->args[i]->location;
            memOwned->base = call->args[i];
            memOwned->memberName = ics.userConvDecl->name;
            memOwned->isArrow = false;
            MemberExpr* memRaw = memOwned.get();
            tu_->synthesizedNodes.push_back(std::move(memOwned));

            auto convCall = std::make_unique<CallExpr>();
            convCall->location = call->args[i]->location;
            convCall->callee = ics.userConvDecl->name;
            convCall->calleeExpr = memRaw;
            convCall->resolvedDecl = ics.userConvDecl;
            convCall->resolvedCallee = ics.userConvDecl->qualifiedName;
            convCall->richType = ics.userConvDecl->returnRichType;
            convCall->inferredType = ics.userConvDecl->returnRichType.toTypeKind();
            call->args[i] = convCall.get();
            tu_->synthesizedNodes.push_back(std::move(convCall));
        }
    }

    // 2. Pad missing trailing default argument expressions.
    for (size_t pIdx = origArgs + paramOffset; pIdx < decl->params.size(); ++pIdx) {
        if (decl->params[pIdx].defaultValue == nullptr) {
            break;
        }
        Expr* clonedDef = cloneDefaultArgExpr(decl->params[pIdx].defaultValue);
        if (auto* defCall = dynamic_cast<CallExpr*>(clonedDef)) {
            if (defCall->callee == "__builtin_FILE" || defCall->callee == "__builtin_LINE"
                || defCall->callee == "__builtin_FUNCTION" || defCall->callee == "__builtin_COLUMN") {
                // [ISO/IEC 14882:2024 §22.14.1] Default source-location intrinsics capture caller location.
                defCall->location = call->location;
            }
        }
        const auto savedDefNs = activeNamespaces_;
        const bool savedDefConstEval = inConstEvalContext_;
        if (!decl->scopeNamespaces.empty()) {
            activeNamespaces_ = decl->scopeNamespaces;
        }
        // [ISO/IEC 14882:2024 §7.7] Default arguments of consteval functions are evaluated in an immediate context.
        if (decl->isConsteval) {
            inConstEvalContext_ = true;
        }
        Type defTargetT = decl->params[pIdx].richType;
        if (defTargetT.isReference && (defTargetT.isConst || defTargetT.isPointeeConst || defTargetT.isRvalueRef)) {
            // [ISO/IEC 14882:2024 §12.2.4.2] Materialize temporary for const-ref or rvalue-ref default argument.
            defTargetT.isReference = false;
            defTargetT.isRvalueRef = false;
            defTargetT.isConst = false;
            defTargetT.isPointeeConst = false;
            defTargetT.canonicalType = QualType { };
        }
        const bool defOk = clonedDef != nullptr && analyzeExpr(clonedDef)
            && coerceAggregateElem(clonedDef, defTargetT)
            && materializeOperandConversion(clonedDef, decl->params[pIdx].richType, decl->isTemplateInstantiation);
        inConstEvalContext_ = savedDefConstEval;
        activeNamespaces_ = savedDefNs;
        if (!defOk) {
            return false;
        }
        call->args.push_back(clonedDef);
    }
    return true;
}

bool Sema::appendCtorDefaultArgs(
    std::vector<Expr*>& args,
    const FunctionDecl* ctorDecl,
    size_t providedCount,
    SourceLocation callLoc)
{
    if (ctorDecl == nullptr || providedCount >= ctorDecl->params.size()) {
        return true;
    }
    // [ISO/IEC 14882:2024 §11.3.6] Clone and analyze missing trailing default constructor arguments.
    for (size_t pIdx = providedCount; pIdx < ctorDecl->params.size(); ++pIdx) {
        if (ctorDecl->params[pIdx].defaultValue == nullptr) {
            break;
        }
        Expr* clonedDef = cloneDefaultArgExpr(ctorDecl->params[pIdx].defaultValue);
        if (auto* defCall = dynamic_cast<CallExpr*>(clonedDef)) {
            if (defCall->callee == "__builtin_FILE" || defCall->callee == "__builtin_LINE"
                || defCall->callee == "__builtin_FUNCTION" || defCall->callee == "__builtin_COLUMN") {
                // [ISO/IEC 14882:2024 §22.14.1] Default source-location intrinsics capture caller location.
                defCall->location = callLoc;
            }
        }
        const auto savedDefNs = activeNamespaces_;
        const bool savedDefConstEval = inConstEvalContext_;
        if (!ctorDecl->scopeNamespaces.empty()) {
            activeNamespaces_ = ctorDecl->scopeNamespaces;
        }
        // [ISO/IEC 14882:2024 §7.7] Default arguments of consteval constructors are evaluated in an immediate context.
        if (ctorDecl->isConsteval) {
            inConstEvalContext_ = true;
        }
        Type defTargetT = ctorDecl->params[pIdx].richType;
        if (defTargetT.isReference && (defTargetT.isConst || defTargetT.isPointeeConst || defTargetT.isRvalueRef)) {
            // [ISO/IEC 14882:2024 §12.2.4.2] Materialize temporary for const-ref or rvalue-ref default argument.
            defTargetT.isReference = false;
            defTargetT.isRvalueRef = false;
            defTargetT.isConst = false;
            defTargetT.isPointeeConst = false;
            defTargetT.canonicalType = QualType { };
        }
        const bool defOk = clonedDef != nullptr && analyzeExpr(clonedDef)
            && coerceAggregateElem(clonedDef, defTargetT)
            && materializeOperandConversion(clonedDef, ctorDecl->params[pIdx].richType, ctorDecl->isTemplateInstantiation);
        inConstEvalContext_ = savedDefConstEval;
        activeNamespaces_ = savedDefNs;
        if (!defOk) {
            return false;
        }
        args.push_back(clonedDef);
    }
    return true;
}

bool Sema::materializeOperandConversion(Expr*& operand, const Type& paramType, bool isTemplateInstantiation)
{
    if (operand == nullptr) {
        return true;
    }
    // [ISO/IEC 14882:2024 §12.2.2] Wrap operand with converting constructor or conversion function when required.
    const ImplicitConversionSequence ics = buildICS(operand, operand->richType, paramType, true, false, isTemplateInstantiation);
    if (ics.rank != ConversionRank::UserDefined || ics.userConvDecl == nullptr) {
        return true;
    }
    if (ics.isUserConvCtor) {
        Type targetT = paramType;
        targetT.isReference = false;
        targetT.isRvalueRef = false;
        targetT.isConst = false;
        targetT.isPointeeConst = false;
        auto ctorCall = std::make_unique<CallExpr>();
        ctorCall->location = operand->location;
        ctorCall->callee = targetT.structName;
        if (const auto* il = dynamic_cast<const InitListExpr*>(operand);
            il != nullptr && ics.secondKind != ConversionKind::InitializerList) {
            for (Expr* e : il->elements) {
                ctorCall->args.push_back(e);
            }
            if (!appendCtorDefaultArgs(ctorCall->args, ics.userConvDecl, il->elements.size(), operand->location)) {
                return false;
            }
        } else {
            ctorCall->args.push_back(operand);
            if (!appendCtorDefaultArgs(ctorCall->args, ics.userConvDecl, 1u, operand->location)) {
                return false;
            }
        }
        ctorCall->resolvedDecl = ics.userConvDecl;
        ctorCall->resolvedCallee = targetT.structName + "::__ctor";
        ctorCall->richType = targetT;
        ctorCall->inferredType = TypeKind::Int64;
        operand = ctorCall.get();
        tu_->synthesizedNodes.push_back(std::move(ctorCall));
        return true;
    }
    auto memOwned = std::make_unique<MemberExpr>();
    memOwned->location = operand->location;
    memOwned->base = operand;
    memOwned->memberName = ics.userConvDecl->name;
    memOwned->isArrow = false;
    MemberExpr* memRaw = memOwned.get();
    tu_->synthesizedNodes.push_back(std::move(memOwned));
    auto convCall = std::make_unique<CallExpr>();
    convCall->location = operand->location;
    convCall->callee = ics.userConvDecl->name;
    convCall->calleeExpr = memRaw;
    convCall->resolvedDecl = ics.userConvDecl;
    convCall->resolvedCallee = ics.userConvDecl->qualifiedName;
    convCall->richType = ics.userConvDecl->returnRichType;
    convCall->inferredType = ics.userConvDecl->returnRichType.toTypeKind();
    operand = convCall.get();
    tu_->synthesizedNodes.push_back(std::move(convCall));
    return true;
}

bool Sema::coerceAggregateElem(Expr*& elem, const Type& targetT)
{
    if (elem == nullptr) {
        return true;
    }
    Type tgt = targetT;
    tgt.isConst = false;
    tgt.canonicalType = QualType { };
    if (tgt.isArray() && !tgt.isPointer() && !tgt.isReference) {
        if (auto* subIl = dynamic_cast<InitListExpr*>(elem); subIl != nullptr) {
            Type subElemT = tgt;
            subElemT.arrayLength = 0;
            subElemT.canonicalType = QualType { };
            for (Expr*& se : subIl->elements) {
                if (!coerceAggregateElem(se, subElemT)) {
                    return false;
                }
            }
        }
        return true;
    }
    if (tgt.base == BaseTypeKind::Struct && !tgt.isPointer() && !tgt.isReference) {
        if (auto* il = dynamic_cast<InitListExpr*>(elem); il != nullptr) {
            if (il->typeName.empty()) {
                il->richType = tgt;
                il->inferredType = tgt.toTypeKind();
                const std::string ctorKey = tgt.structName + "::__ctor";
                if (overloads_.contains(ctorKey)) {
                    // [ISO/IEC 14882:2024 §12.2.2.8] Prefer std::initializer_list constructor for non-empty braced-init-lists.
                    if (!il->elements.empty()) {
                        const ImplicitConversionSequence ilIcs = buildICS(il, il->richType, tgt, true, false, false);
                        if (ilIcs.isValid() && ilIcs.rank == ConversionRank::UserDefined
                            && ilIcs.userConvDecl != nullptr && ilIcs.isUserConvCtor
                            && ilIcs.secondKind == ConversionKind::InitializerList) {
                            auto ctorCall = std::make_unique<CallExpr>();
                            ctorCall->location = il->location;
                            ctorCall->callee = tgt.structName;
                            ctorCall->args.push_back(il);
                            if (!appendCtorDefaultArgs(ctorCall->args, ilIcs.userConvDecl, 1u, il->location)) {
                                return false;
                            }
                            ctorCall->resolvedDecl = ilIcs.userConvDecl;
                            ctorCall->resolvedCallee = ctorKey;
                            ctorCall->richType = tgt;
                            ctorCall->inferredType = TypeKind::Int64;
                            ctorCall->isLValue = false;
                            elem = ctorCall.get();
                            tu_->synthesizedNodes.push_back(std::move(ctorCall));
                            return true;
                        }
                    }
                    std::vector<Type> cArgs;
                    cArgs.reserve(il->elements.size());
                    for (const Expr* e : il->elements) {
                        Type et = e->richType;
                        et.isRvalueRef = !e->isLValue;
                        cArgs.push_back(std::move(et));
                    }
                    bool ambig = false;
                    const FunctionSignature* ctorSig = resolveOverload(ctorKey, cArgs, false, il->location, ambig);
                    if (!ambig && ctorSig != nullptr && ctorSig->decl != nullptr) {
                        auto ctorCall = std::make_unique<CallExpr>();
                        ctorCall->location = il->location;
                        ctorCall->callee = tgt.structName;
                        ctorCall->args = il->elements;
                        const size_t origCount = ctorCall->args.size();
                        for (size_t ai = 0; ai < origCount && ai < ctorSig->decl->params.size(); ++ai) {
                            if (!materializeOperandConversion(
                                    ctorCall->args[ai],
                                    ctorSig->decl->params[ai].richType,
                                    ctorSig->decl->isTemplateInstantiation)) {
                                return false;
                            }
                        }
                        if (!appendCtorDefaultArgs(ctorCall->args, ctorSig->decl, origCount, il->location)) {
                            return false;
                        }
                        ctorCall->resolvedDecl = ctorSig->decl;
                        ctorCall->resolvedCallee = ctorKey;
                        ctorCall->richType = tgt;
                        ctorCall->inferredType = TypeKind::Int64;
                        ctorCall->isLValue = false;
                        elem = ctorCall.get();
                        tu_->synthesizedNodes.push_back(std::move(ctorCall));
                        return true;
                    }
                } else {
                    const auto sit = structs_.find(tgt.structName);
                    if (sit != structs_.end() && sit->second != nullptr) {
                        const StructDecl* sd = sit->second;
                        for (size_t i = 0; i < il->elements.size(); ++i) {
                            const StructField* fPtr = nullptr;
                            if (i < il->designators.size() && !il->designators[i].empty()) {
                                for (const StructField& f : sd->fields) {
                                    if (f.name == il->designators[i]) {
                                        fPtr = &f;
                                        break;
                                    }
                                }
                            } else if (i < sd->fields.size()) {
                                fPtr = &sd->fields[i];
                            }
                            if (fPtr != nullptr && il->elements[i] != nullptr) {
                                if (!coerceAggregateElem(il->elements[i], fPtr->type)) {
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
            return true;
        }
        if (elem->richType.base != BaseTypeKind::Struct || elem->richType.isPointer()
            || elem->richType.structName != tgt.structName) {
            return materializeOperandConversion(elem, tgt, false);
        }
    }
    return true;
}

int Sema::resolveBinaryComparison(BinaryExpr* binary)
{
    if (binary == nullptr) {
        return 0;
    }
    const Type& lhsT = binary->lhs->richType;
    const Type& rhsT = binary->rhs->richType;
    const bool lhsStructOrEnum = (lhsT.base == BaseTypeKind::Struct || lhsT.base == BaseTypeKind::Enum) && !lhsT.isPointer();
    const bool rhsStructOrEnum = (rhsT.base == BaseTypeKind::Struct || rhsT.base == BaseTypeKind::Enum) && !rhsT.isPointer();
    if (!lhsStructOrEnum && !rhsStructOrEnum) {
        return 0;
    }

    const std::string directOpName = cmpOpName(binary->op);
    if (directOpName.empty()) {
        return 0;
    }

    std::vector<OverloadCandidate> candidates;
    auto addDirectCandidatesForOp = [&](
                                        const std::string& opName,
                                        bool isRewritten,
                                        bool isReversed,
                                        BinaryOp synthOp) {
        const Type& effL = isReversed ? rhsT : lhsT;
        const Type& effR = isReversed ? lhsT : rhsT;
        const Expr* effLExpr = isReversed ? binary->rhs : binary->lhs;
        const Expr* effRExpr = isReversed ? binary->lhs : binary->rhs;

        // 1. Member operator candidates on effective LHS struct and its base classes.
        if (effL.base == BaseTypeKind::Struct && !effL.isPointer()) {
            std::queue<std::string> classQueue;
            std::unordered_set<std::string> visitedClasses;
            classQueue.push(effL.structName);
            visitedClasses.insert(effL.structName);
            while (!classQueue.empty()) {
                const std::string curStruct = classQueue.front();
                classQueue.pop();
                const std::string memKey = curStruct + "::" + opName;
                const auto ovIt = overloads_.find(memKey);
                if (ovIt != overloads_.end()) {
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl == nullptr || sig.paramTypes.size() != 1) {
                            continue;
                        }
                        OverloadCandidate c;
                        c.decl = sig.decl;
                        c.isMemberMethod = sig.isMemberMethod;
                        c.isConstMethod = sig.isConstMethod;
                        c.isTemplateInstantiation = sig.decl->isTemplateInstantiation;
                        c.isRewritten = isRewritten;
                        c.isReversed = isReversed;
                        c.synthesizedCompareOp = synthOp;
                        c.resolvedKey = memKey;
                        const bool recConst = effL.isConst || effL.isPointeeConst;
                        if (c.isMemberMethod && recConst && !c.isConstMethod) {
                            c.viable = false;
                        }
                        // [ISO/IEC 14882:2024 §12.2.2.3 / §12.2.4] Include implicit object parameter ICS in original (lhs, rhs) order.
                        Type selfParam;
                        selfParam.base = BaseTypeKind::Struct;
                        selfParam.structName = curStruct;
                        selfParam.isReference = true;
                        selfParam.isConst = c.isConstMethod;
                        selfParam.isPointeeConst = c.isConstMethod;
                        const ImplicitConversionSequence selfIcs = buildICS(effLExpr, effL, selfParam, true, false, c.isTemplateInstantiation);
                        const ImplicitConversionSequence rhsIcs = buildICS(effRExpr, effR, sig.paramTypes[0], true, false, c.isTemplateInstantiation);
                        if (isReversed) {
                            c.icsList.push_back(rhsIcs);
                            c.icsList.push_back(selfIcs);
                        } else {
                            c.icsList.push_back(selfIcs);
                            c.icsList.push_back(rhsIcs);
                        }
                        candidates.push_back(std::move(c));
                    }
                }
                const auto sit = structs_.find(curStruct);
                if (sit != structs_.end() && sit->second != nullptr) {
                    const StructDecl* sd = sit->second;
                    if (!sd->baseStructName.empty() && visitedClasses.insert(sd->baseStructName).second) {
                        classQueue.push(sd->baseStructName);
                    }
                    for (const BaseClassSpec& bs : sd->bases) {
                        if (!bs.baseName.empty() && visitedClasses.insert(bs.baseName).second) {
                            classQueue.push(bs.baseName);
                        }
                    }
                }
            }
        }

        // 2. Non-member operator candidates via unqualified lookup + ADL.
        std::vector<FunctionDecl*> freeDecls;
        scopeGraph_.collectUnqualifiedFunctions(opName, activeNamespaces_, blockUsings_, freeDecls);
        scopeGraph_.collectADLFunctions(opName, { effL, effR }, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, freeDecls);
        std::unordered_set<const FunctionDecl*> seenFreeDecls;
        for (FunctionDecl* fn : freeDecls) {
            if (fn != nullptr) {
                seenFreeDecls.insert(fn);
            }
        }
        // [ISO/IEC 14882:2024 §12.2.2.3 / §6.5.4] Instantiate matching non-member function template operators via ADL.
        static thread_local int s_cmpOpTmplDepth = 0;
        if (s_cmpOpTmplDepth < 8) {
            struct OpTmplDepthGuard {
                int& depth;
                explicit OpTmplDepthGuard(int& d)
                    : depth(d)
                {
                    ++depth;
                }
                ~OpTmplDepthGuard()
                {
                    --depth;
                }
            } depthGuard(s_cmpOpTmplDepth);
            std::unordered_set<std::string> assocNs;
            std::unordered_set<std::string> assocClasses;
            scopeGraph_.collectAssociatedNamespacesAndClasses(
                { effL, effR }, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, assocNs, assocClasses);
            std::vector<std::string> tmplKeys;
            std::unordered_set<std::string> seenKeys;
            auto addTmplKey = [&](const std::string& k) {
                if (!k.empty() && seenKeys.insert(k).second) {
                    tmplKeys.push_back(k);
                }
            };
            addTmplKey(opName);
            for (const std::string& ns : assocNs) {
                addTmplKey(ns + "::" + opName);
            }
            for (const std::string& candKey : tmplKeys) {
                bool hasMatchingTmpl = false;
                for (const TemplateDecl* td : templates_) {
                    if (td == nullptr || td->templatedFunction == nullptr) {
                        continue;
                    }
                    if (td->name != opName && td->qualifiedName != candKey) {
                        continue;
                    }
                    if (candKey.find("::") != std::string::npos && td->qualifiedName != candKey) {
                        continue;
                    }
                    if (td->templatedFunction->params.size() == 2u) {
                        hasMatchingTmpl = true;
                        break;
                    }
                }
                if (!hasMatchingTmpl) {
                    continue;
                }
                std::string lookupKey = candKey;
                std::vector<FunctionDecl*> tmplDecls;
                bool tmplAmbig = false;
                std::vector<Expr*> callArgs { const_cast<Expr*>(effLExpr), const_cast<Expr*>(effRExpr) };
                const size_t savedDiags = diagnostics_.snapshot();
                const bool resolvedTmpl = resolveFunctionTemplateCall(
                    lookupKey, { }, callArgs, tmplDecls, tmplAmbig, binary->location, true);
                diagnostics_.restore(savedDiags);
                if (resolvedTmpl) {
                    for (FunctionDecl* tfn : tmplDecls) {
                        if (tfn != nullptr && tfn->params.size() == 2u && seenFreeDecls.insert(tfn).second) {
                            freeDecls.push_back(tfn);
                        }
                    }
                }
            }
            // Also check member function template operators on effective LHS struct.
            if (effL.base == BaseTypeKind::Struct && !effL.isPointer()) {
                const std::string memKey = effL.structName + "::" + opName;
                bool hasMemTmpl = false;
                for (const TemplateDecl* td : templates_) {
                    if (td != nullptr && td->templatedFunction != nullptr
                        && td->qualifiedName == memKey && td->templatedFunction->params.size() == 1u) {
                        hasMemTmpl = true;
                        break;
                    }
                }
                if (hasMemTmpl) {
                    std::string lookupKey = memKey;
                    std::vector<FunctionDecl*> tmplDecls;
                    bool tmplAmbig = false;
                    std::vector<Expr*> callArgs { const_cast<Expr*>(effRExpr) };
                    const size_t savedDiags = diagnostics_.snapshot();
                    const bool resolvedTmpl = resolveFunctionTemplateCall(
                        lookupKey, { }, callArgs, tmplDecls, tmplAmbig, binary->location, true);
                    diagnostics_.restore(savedDiags);
                    if (resolvedTmpl) {
                        const bool recConst = effL.isConst || effL.isPointeeConst;
                        for (FunctionDecl* tfn : tmplDecls) {
                            if (tfn == nullptr || tfn->params.size() != 1u) {
                                continue;
                            }
                            OverloadCandidate c;
                            c.decl = tfn;
                            c.isMemberMethod = tfn->isMemberMethod;
                            c.isConstMethod = tfn->isConstMethod;
                            c.isTemplateInstantiation = true;
                            c.isRewritten = isRewritten;
                            c.isReversed = isReversed;
                            c.synthesizedCompareOp = synthOp;
                            c.resolvedKey = memKey;
                            if (c.isMemberMethod && recConst && !c.isConstMethod) {
                                c.viable = false;
                            }
                            Type selfParam;
                            selfParam.base = BaseTypeKind::Struct;
                            selfParam.structName = effL.structName;
                            selfParam.isReference = true;
                            selfParam.isConst = c.isConstMethod;
                            selfParam.isPointeeConst = c.isConstMethod;
                            const ImplicitConversionSequence selfIcs = buildICS(effLExpr, effL, selfParam, true, false, true);
                            const ImplicitConversionSequence rhsIcs = buildICS(effRExpr, effR, tfn->params[0].richType, true, false, true);
                            if (isReversed) {
                                c.icsList.push_back(rhsIcs);
                                c.icsList.push_back(selfIcs);
                            } else {
                                c.icsList.push_back(selfIcs);
                                c.icsList.push_back(rhsIcs);
                            }
                            candidates.push_back(std::move(c));
                        }
                    }
                }
            }
        }
        for (FunctionDecl* fn : freeDecls) {
            if (fn == nullptr || fn->params.size() != 2) {
                continue;
            }
            OverloadCandidate c;
            c.decl = fn;
            c.isMemberMethod = false;
            c.isTemplateInstantiation = fn->isTemplateInstantiation;
            c.isRewritten = isRewritten;
            c.isReversed = isReversed;
            c.synthesizedCompareOp = synthOp;
            c.resolvedKey = fn->qualifiedName.empty() ? opName : fn->qualifiedName;
            const ImplicitConversionSequence effLIcs = buildICS(effLExpr, effL, fn->params[0].richType, true, false, c.isTemplateInstantiation);
            const ImplicitConversionSequence effRIcs = buildICS(effRExpr, effR, fn->params[1].richType, true, false, c.isTemplateInstantiation);
            if (isReversed) {
                c.icsList.push_back(effRIcs);
                c.icsList.push_back(effLIcs);
            } else {
                c.icsList.push_back(effLIcs);
                c.icsList.push_back(effRIcs);
            }
            candidates.push_back(std::move(c));
        }
    };

    // Direct candidate for requested operator.
    addDirectCandidatesForOp(directOpName, false, false, binary->op);

    // [ISO/IEC 14882:2024 §12.2.2.3] Equality rewriting & reversed candidates.
    if (binary->op == BinaryOp::Eq) {
        addDirectCandidatesForOp("operator==", true, true, BinaryOp::Eq);
    } else if (binary->op == BinaryOp::Ne) {
        addDirectCandidatesForOp("operator==", true, false, BinaryOp::Ne);
        addDirectCandidatesForOp("operator==", true, true, BinaryOp::Ne);
    } else if (binary->op == BinaryOp::Lt || binary->op == BinaryOp::Le
        || binary->op == BinaryOp::Gt || binary->op == BinaryOp::Ge) {
        // Relational synthesis from operator<=> (forward and reversed).
        addDirectCandidatesForOp("operator<=>", true, false, binary->op);
        addDirectCandidatesForOp("operator<=>", true, true, flipRelationalOp(binary->op));
    } else if (binary->op == BinaryOp::Spaceship) {
        addDirectCandidatesForOp("operator<=>", true, true, BinaryOp::Spaceship);
    }

    if (candidates.empty()) {
        return 0;
    }

    bool ambiguous = false;
    const OverloadCandidate* winner = resolveOverloadCandidates(candidates, false, binary->location, ambiguous);
    if (ambiguous) {
        return -1;
    }
    if (winner == nullptr) {
        return 0;
    }

    // [ISO/IEC 14882:2024 §12.2.2.3] Materialize user-defined operand conversions for overloaded comparison.
    auto applyUserConvToOperand = [&](Expr*& operand, const ImplicitConversionSequence& ics, const Type& paramType) -> bool {
        if (ics.rank != ConversionRank::UserDefined || ics.userConvDecl == nullptr) {
            return true;
        }
        if (ics.isUserConvCtor) {
            Type targetT = paramType;
            targetT.isReference = false;
            targetT.isRvalueRef = false;
            targetT.isConst = false;
            targetT.isPointeeConst = false;

            auto ctorCall = std::make_unique<CallExpr>();
            ctorCall->location = operand->location;
            ctorCall->callee = targetT.structName;
            ctorCall->args.push_back(operand);
            for (size_t k = 1; k < ics.userConvDecl->params.size(); ++k) {
                Expr* defCopy = cloneDefaultArgExpr(ics.userConvDecl->params[k].defaultValue);
                const auto savedDefNs = activeNamespaces_;
                if (!ics.userConvDecl->scopeNamespaces.empty()) {
                    activeNamespaces_ = ics.userConvDecl->scopeNamespaces;
                }
                const bool defOk = defCopy != nullptr && analyzeExpr(defCopy);
                activeNamespaces_ = savedDefNs;
                if (!defOk) {
                    return false;
                }
                ctorCall->args.push_back(defCopy);
            }
            ctorCall->resolvedDecl = ics.userConvDecl;
            ctorCall->resolvedCallee = targetT.structName + "::__ctor";
            ctorCall->richType = targetT;
            ctorCall->inferredType = TypeKind::Int64;
            operand = ctorCall.get();
            tu_->synthesizedNodes.push_back(std::move(ctorCall));
            return true;
        }
        auto memOwned = std::make_unique<MemberExpr>();
        memOwned->location = operand->location;
        memOwned->base = operand;
        memOwned->memberName = ics.userConvDecl->name;
        memOwned->isArrow = false;
        MemberExpr* memRaw = memOwned.get();
        tu_->synthesizedNodes.push_back(std::move(memOwned));

        auto convCall = std::make_unique<CallExpr>();
        convCall->location = operand->location;
        convCall->callee = ics.userConvDecl->name;
        convCall->calleeExpr = memRaw;
        convCall->resolvedDecl = ics.userConvDecl;
        convCall->resolvedCallee = ics.userConvDecl->qualifiedName;
        convCall->richType = ics.userConvDecl->returnRichType;
        convCall->inferredType = ics.userConvDecl->returnRichType.toTypeKind();
        operand = convCall.get();
        tu_->synthesizedNodes.push_back(std::move(convCall));
        return true;
    };
    if (winner->decl != nullptr) {
        Expr*& effL = winner->isReversed ? binary->rhs : binary->lhs;
        Expr*& effR = winner->isReversed ? binary->lhs : binary->rhs;
        if (winner->decl->isMemberMethod) {
            if (winner->icsList.size() >= 2 && !winner->decl->params.empty()) {
                const size_t rhsIdx = winner->isReversed ? 0u : 1u;
                if (!applyUserConvToOperand(effR, winner->icsList[rhsIdx], winner->decl->params[0].richType)) {
                    return -1;
                }
            }
        } else {
            if (winner->icsList.size() >= 2 && winner->decl->params.size() >= 2) {
                const size_t lIdx = winner->isReversed ? 1u : 0u;
                const size_t rIdx = winner->isReversed ? 0u : 1u;
                if (!applyUserConvToOperand(effL, winner->icsList[lIdx], winner->decl->params[0].richType)) {
                    return -1;
                }
                if (!applyUserConvToOperand(effR, winner->icsList[rIdx], winner->decl->params[1].richType)) {
                    return -1;
                }
            }
        }
    }

    auto isOperatorBase = [](const std::string& full, const std::string_view op) -> bool {
        int angleDepth = 0;
        size_t lastTopSep = std::string::npos;
        for (size_t i = 0; i + 1 < full.size(); ++i) {
            if (angleDepth == 0 && full[i] == ':' && full[i + 1] == ':') {
                lastTopSep = i;
                ++i;
                continue;
            }
            if (full[i] == '<') {
                if (angleDepth == 0) {
                    const size_t start = (lastTopSep == std::string::npos) ? 0u : (lastTopSep + 2u);
                    const std::string_view tail = std::string_view(full).substr(start);
                    if (tail.starts_with("operator")) {
                        const std::string_view rest = tail.substr(8u);
                        size_t opLen = 8u;
                        if (rest.starts_with("<=>") || rest.starts_with("<<=") || rest.starts_with(">>=")) {
                            opLen = 11u;
                        } else if (rest.starts_with("<<") || rest.starts_with(">>") || rest.starts_with("<=")
                            || rest.starts_with(">=") || rest.starts_with("==") || rest.starts_with("!=")) {
                            opLen = 10u;
                        } else if (rest.starts_with("<") || rest.starts_with(">")) {
                            opLen = 9u;
                        }
                        if (opLen > 8u && i >= start + 8u && i < start + opLen) {
                            i = start + opLen - 1u;
                            continue;
                        }
                    }
                }
                ++angleDepth;
            } else if (full[i] == '>' && angleDepth > 0) {
                --angleDepth;
            }
        }
        const std::string_view leaf = (lastTopSep == std::string::npos)
            ? std::string_view(full)
            : std::string_view(full).substr(lastTopSep + 2u);
        return leaf == op || (leaf.size() > op.size() && leaf.starts_with(op) && leaf[op.size()] == '<');
    };
    binary->resolvedDecl = winner->decl;
    binary->isRewrittenReversed = winner->isReversed;
    binary->isRewrittenNegated = (binary->op == BinaryOp::Ne && winner->decl != nullptr && isOperatorBase(winner->decl->name, "operator=="));
    binary->usesSynthesizedCompare = (binary->op != BinaryOp::Spaceship
        && winner->decl != nullptr && isOperatorBase(winner->decl->name, "operator<=>"));
    binary->synthesizedCompareOp = winner->synthesizedCompareOp;
    binary->synthesizedRelDecl = nullptr;

    if (binary->usesSynthesizedCompare && winner->decl != nullptr) {
        if (winner->decl->returnRichType.base == BaseTypeKind::Auto
            && winner->decl->body != nullptr && !winner->decl->isAnalyzed) {
            // [ISO/IEC 14882:2024 §9.2.9.6] Deduce auto return type on lazy operator<=> without clobbering caller scopes.
            const auto savedScopes = scopes_;
            const auto savedBlockUsings = blockUsings_;
            const auto savedLocalConsts = localConstValues_;
            const auto savedActiveNs = activeNamespaces_;
            const auto savedActiveStruct = activeStruct_;
            const auto savedActiveFn = activeFunction_;
            FunctionDecl* savedActiveFnDecl = activeFuncDecl_;
            Type* savedDedRet = activeDeducedReturn_;
            const int savedLoop = loopDepth_;
            const int savedSwitch = switchDepth_;
            analyzeFunction(winner->decl);
            scopes_ = savedScopes;
            blockUsings_ = savedBlockUsings;
            localConstValues_ = savedLocalConsts;
            activeNamespaces_ = savedActiveNs;
            activeStruct_ = savedActiveStruct;
            activeFunction_ = savedActiveFn;
            activeFuncDecl_ = savedActiveFnDecl;
            activeDeducedReturn_ = savedDedRet;
            loopDepth_ = savedLoop;
            switchDepth_ = savedSwitch;
        }
        const Type& ordRet = winner->decl->returnRichType;
        if (ordRet.base == BaseTypeKind::Struct && !ordRet.isPointer()) {
            const std::string relOpName = cmpOpName(binary->synthesizedCompareOp);
            const std::string relKey = ordRet.structName + "::" + relOpName;
            const auto ovIt = overloads_.find(relKey);
            if (ovIt != overloads_.end()) {
                for (const FunctionSignature& sig : ovIt->second) {
                    if (sig.decl != nullptr && sig.paramTypes.size() == 1) {
                        binary->synthesizedRelDecl = sig.decl;
                        break;
                    }
                }
            }
        }
        binary->richType = Type::fromTypeKind(TypeKind::Bool);
        binary->inferredType = TypeKind::Bool;
    } else if (binary->isRewrittenNegated) {
        binary->richType = Type::fromTypeKind(TypeKind::Bool);
        binary->inferredType = TypeKind::Bool;
    } else {
        binary->richType = winner->decl->returnRichType;
        binary->inferredType = binary->richType.toTypeKind();
    }
    return 1;
}

void Sema::synthesizeDefaultedAssign(FunctionDecl* fn, const std::string& structName)
{
    if (fn == nullptr || !fn->isDefaulted || !fn->isMemberMethod || fn->name != "operator="
        || (fn->body != nullptr && !fn->body->statements.empty()) || tu_ == nullptr) {
        return;
    }
    const auto sit = structs_.find(structName);
    if (sit == structs_.end() || sit->second == nullptr) {
        return;
    }
    StructDecl* sd = sit->second;
    if (!fn->params.empty() && fn->params[0].name.empty()) {
        fn->params[0].name = "__rhs";
    }

    auto bodyOwned = std::make_unique<CompoundStmt>();
    bodyOwned->location = fn->location;
    if (!fn->params.empty()) {
        const std::string& rhsName = fn->params[0].name;
        for (const StructField& fld : sd->fields) {
            auto thisOwned = std::make_unique<ThisExpr>();
            thisOwned->location = fn->location;
            ThisExpr* thisRaw = thisOwned.get();
            tu_->synthesizedNodes.push_back(std::move(thisOwned));

            auto lhsMemOwned = std::make_unique<MemberExpr>();
            lhsMemOwned->location = fn->location;
            lhsMemOwned->base = thisRaw;
            lhsMemOwned->memberName = fld.name;
            lhsMemOwned->isArrow = true;
            MemberExpr* lhsMemRaw = lhsMemOwned.get();
            tu_->synthesizedNodes.push_back(std::move(lhsMemOwned));

            auto rhsRefOwned = std::make_unique<DeclRefExpr>();
            rhsRefOwned->location = fn->location;
            rhsRefOwned->name = rhsName;
            DeclRefExpr* rhsRefRaw = rhsRefOwned.get();
            tu_->synthesizedNodes.push_back(std::move(rhsRefOwned));

            auto rhsMemOwned = std::make_unique<MemberExpr>();
            rhsMemOwned->location = fn->location;
            rhsMemOwned->base = rhsRefRaw;
            rhsMemOwned->memberName = fld.name;
            rhsMemOwned->isArrow = false;
            MemberExpr* rhsMemRaw = rhsMemOwned.get();
            tu_->synthesizedNodes.push_back(std::move(rhsMemOwned));

            auto assignOwned = std::make_unique<BinaryExpr>();
            assignOwned->location = fn->location;
            assignOwned->op = BinaryOp::Assign;
            assignOwned->lhs = lhsMemRaw;
            assignOwned->rhs = rhsMemRaw;
            BinaryExpr* assignRaw = assignOwned.get();
            tu_->synthesizedNodes.push_back(std::move(assignOwned));

            auto esOwned = std::make_unique<ExprStmt>();
            esOwned->location = fn->location;
            esOwned->expr = assignRaw;
            ExprStmt* esRaw = esOwned.get();
            tu_->synthesizedNodes.push_back(std::move(esOwned));
            bodyOwned->statements.push_back(esRaw);
        }
    }

    auto retThisOwned = std::make_unique<ThisExpr>();
    retThisOwned->location = fn->location;
    ThisExpr* retThisRaw = retThisOwned.get();
    tu_->synthesizedNodes.push_back(std::move(retThisOwned));

    auto derefOwned = std::make_unique<UnaryExpr>();
    derefOwned->location = fn->location;
    derefOwned->op = UnaryOp::Deref;
    derefOwned->operand = retThisRaw;
    UnaryExpr* derefRaw = derefOwned.get();
    tu_->synthesizedNodes.push_back(std::move(derefOwned));

    auto retOwned = std::make_unique<ReturnStmt>();
    retOwned->location = fn->location;
    retOwned->value = derefRaw;
    ReturnStmt* retRaw = retOwned.get();
    tu_->synthesizedNodes.push_back(std::move(retOwned));
    bodyOwned->statements.push_back(retRaw);

    fn->body = bodyOwned.get();
    fn->isDeclarationOnly = false;
    tu_->synthesizedNodes.push_back(std::move(bodyOwned));
}

bool Sema::synthesizeDefaultedComparison(FunctionDecl* fn, const std::string& ownerStruct)
{
    if (fn == nullptr || ownerStruct.empty()) {
        return false;
    }
    const auto sit = structs_.find(ownerStruct);
    if (sit == structs_.end() || sit->second == nullptr || fn->params.empty()) {
        return false;
    }
    const StructDecl* sd = sit->second;
    const bool isBinaryFriend = fn->isFriend && fn->params.size() >= 2;
    const std::string& lhsName = isBinaryFriend ? fn->params[0].name : fn->params[0].name;
    const std::string& rhsName = isBinaryFriend ? fn->params[1].name : fn->params[0].name;

    auto makeFieldAccess = [&](bool onRhs, const std::string& fname, const Type& ftype) -> Expr* {
        auto* baseExpr = [&]() -> Expr* {
            if (onRhs || isBinaryFriend) {
                auto ref = std::make_unique<DeclRefExpr>();
                ref->location = fn->location;
                ref->name = onRhs ? rhsName : lhsName;
                Expr* raw = ref.get();
                tu_->synthesizedNodes.push_back(std::move(ref));
                return raw;
            }
            auto th = std::make_unique<ThisExpr>();
            th->location = fn->location;
            Expr* raw = th.get();
            tu_->synthesizedNodes.push_back(std::move(th));
            return raw;
        }();
        auto mem = std::make_unique<MemberExpr>();
        mem->location = fn->location;
        mem->base = baseExpr;
        mem->memberName = fname;
        mem->isArrow = !(onRhs || isBinaryFriend);
        mem->richType = ftype;
        mem->inferredType = ftype.toTypeKind();
        mem->isLValue = true;
        Expr* raw = mem.get();
        tu_->synthesizedNodes.push_back(std::move(mem));
        return raw;
    };

    if (fn->name == "operator==") {
        Expr* combined = nullptr;
        for (const StructField& field : sd->fields) {
            auto eq = std::make_unique<BinaryExpr>();
            eq->location = fn->location;
            eq->op = BinaryOp::Eq;
            eq->lhs = makeFieldAccess(false, field.name, field.type);
            eq->rhs = makeFieldAccess(true, field.name, field.type);
            Expr* eqRaw = eq.get();
            tu_->synthesizedNodes.push_back(std::move(eq));
            if (combined == nullptr) {
                combined = eqRaw;
            } else {
                auto land = std::make_unique<BinaryExpr>();
                land->location = fn->location;
                land->op = BinaryOp::LogicalAnd;
                land->lhs = combined;
                land->rhs = eqRaw;
                combined = land.get();
                tu_->synthesizedNodes.push_back(std::move(land));
            }
        }
        if (combined == nullptr) {
            auto b = std::make_unique<BoolLiteralExpr>();
            b->location = fn->location;
            b->value = true;
            combined = b.get();
            tu_->synthesizedNodes.push_back(std::move(b));
        }
        auto ret = std::make_unique<ReturnStmt>();
        ret->location = fn->location;
        ret->value = combined;
        fn->body->statements.clear();
        fn->body->statements.push_back(ret.get());
        tu_->synthesizedNodes.push_back(std::move(ret));
        return true;
    }

    if (fn->name == "operator<=>") {
        // Resolve auto return type of defaulted <=> cleanly to signed int (-1, 0, +1).
        if (fn->returnRichType.base == BaseTypeKind::Auto) {
            fn->returnRichType = Type::fromTypeKind(TypeKind::Int32);
            fn->returnType = TypeKind::Int32;
        }
        fn->body->statements.clear();
        for (const StructField& field : sd->fields) {
            auto emitBranch = [&](BinaryOp cmpOp, int64_t code) {
                auto cmp = std::make_unique<BinaryExpr>();
                cmp->location = fn->location;
                cmp->op = cmpOp;
                cmp->lhs = makeFieldAccess(false, field.name, field.type);
                cmp->rhs = makeFieldAccess(true, field.name, field.type);

                auto lit = std::make_unique<IntLiteralExpr>();
                lit->location = fn->location;
                lit->value = code;

                auto ret = std::make_unique<ReturnStmt>();
                ret->location = fn->location;
                ret->value = lit.get();

                auto block = std::make_unique<CompoundStmt>();
                block->location = fn->location;
                block->statements.push_back(ret.get());

                auto ifs = std::make_unique<IfStmt>();
                ifs->location = fn->location;
                ifs->condition = cmp.get();
                ifs->thenBranch = block.get();

                fn->body->statements.push_back(ifs.get());
                tu_->synthesizedNodes.push_back(std::move(cmp));
                tu_->synthesizedNodes.push_back(std::move(lit));
                tu_->synthesizedNodes.push_back(std::move(ret));
                tu_->synthesizedNodes.push_back(std::move(block));
                tu_->synthesizedNodes.push_back(std::move(ifs));
            };
            emitBranch(BinaryOp::Lt, -1);
            emitBranch(BinaryOp::Gt, 1);
        }
        auto zero = std::make_unique<IntLiteralExpr>();
        zero->location = fn->location;
        zero->value = 0;
        auto finalRet = std::make_unique<ReturnStmt>();
        finalRet->location = fn->location;
        finalRet->value = zero.get();
        fn->body->statements.push_back(finalRet.get());
        tu_->synthesizedNodes.push_back(std::move(zero));
        tu_->synthesizedNodes.push_back(std::move(finalRet));
        return true;
    }

    return true;
}

int Sema::rankConversion(const Type& arg, const Type& param) const
{
    Sema* mutableThis = const_cast<Sema*>(this);
    const ImplicitConversionSequence ics = mutableThis->buildICS(nullptr, arg, param, false, false, false);
    if (!ics.isValid()) {
        return -1;
    }
    return static_cast<int>(ics.rank);
}

const Sema::FunctionSignature* Sema::resolveOverload(
    const std::string& key,
    const std::vector<Type>& argTypes,
    bool isConstObject,
    SourceLocation loc,
    bool& outAmbiguous) const
{
    outAmbiguous = false;
    const auto ovIt = overloads_.find(key);
    if (ovIt == overloads_.end()) {
        return nullptr;
    }

    Sema* mutableThis = const_cast<Sema*>(this);
    std::vector<OverloadCandidate> candidates;
    std::vector<const FunctionSignature*> sigPtrs;
    for (const FunctionSignature& sig : ovIt->second) {
        const bool isExplicitObj = sig.decl != nullptr && !sig.decl->params.empty() && sig.decl->params[0].isExplicitObject;
        const size_t offset = isExplicitObj ? 1u : 0u;
        const bool isVariadic = sig.decl != nullptr && sig.decl->isVariadic;
        const size_t totalParams = sig.paramTypes.size() - offset;
        if (argTypes.size() > totalParams && !isVariadic) {
            continue;
        }
        bool defaultsOk = true;
        for (size_t k = argTypes.size() + offset; k < sig.paramTypes.size(); ++k) {
            if (sig.decl == nullptr || k >= sig.decl->params.size() || sig.decl->params[k].defaultValue == nullptr) {
                defaultsOk = false;
                break;
            }
        }
        if (!defaultsOk) {
            continue;
        }

        OverloadCandidate c;
        c.decl = sig.decl;
        c.isMemberMethod = sig.isMemberMethod;
        c.isConstMethod = sig.isConstMethod;
        c.isTemplateInstantiation = sig.decl != nullptr && sig.decl->isTemplateInstantiation;
        c.resolvedKey = key;
        const size_t checkArgs = std::min(argTypes.size(), totalParams);
        for (size_t i = 0; i < checkArgs; ++i) {
            c.icsList.push_back(mutableThis->buildICS(nullptr, argTypes[i], sig.paramTypes[i + offset], true, false, c.isTemplateInstantiation));
        }
        if (isVariadic && argTypes.size() > totalParams) {
            for (size_t i = totalParams; i < argTypes.size(); ++i) {
                ImplicitConversionSequence ell;
                ell.rank = ConversionRank::Ellipsis;
                ell.primaryKind = ConversionKind::EllipsisConv;
                c.icsList.push_back(ell);
            }
        }
        candidates.push_back(std::move(c));
        sigPtrs.push_back(&sig);
    }

    const OverloadCandidate* winner = resolveOverloadCandidates(candidates, isConstObject, loc, outAmbiguous);
    if (winner == nullptr) {
        return nullptr;
    }
    const size_t idx = static_cast<size_t>(winner - candidates.data());
    return sigPtrs[idx];
}

} // namespace compiler
