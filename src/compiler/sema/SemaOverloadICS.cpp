/**
 * @file SemaOverloadICS.cpp
 * @brief Implicit conversion sequence construction for scalar, pointer, array, struct, and user conversions.
 */
#include "SemaOverloadInternal.hpp"

#include <algorithm>
#include <unordered_set>

namespace compiler::sema {

/// @cond INTERNAL
/**
 * @brief Enqueue an unvisited base class name into an inheritance BFS queue.
 * @param work BFS queue of (structName, depth) pairs.
 * @param visited Set of already-visited struct names.
 * @param baseName Candidate base struct name.
 * @param nextDepth Depth of baseName from the derived class.
 */
void enqueueUniqueBase(std::queue<std::pair<std::string, int>>& work, std::unordered_set<std::string>& visited,
    const std::string& baseName, int nextDepth)
{
    if (!baseName.empty() && visited.insert(baseName).second) {
        work.push(std::make_pair(baseName, nextDepth));
    }
}

/**
 * @brief Apply reference binding metadata onto a conversion sequence for temporary binding.
 * @param ics Conversion sequence to update.
 * @param paramType Target parameter type.
 * @param paramIsRValueRef True when parameter is an rvalue reference.
 */
void applyTempRefBindingFlags(
    ImplicitConversionSequence& ics, const compiler::parse::Type& paramType, bool paramIsRValueRef)
{
    if (paramType.isReference) {
        ics.bindsRvalueToRvalueRef = paramIsRValueRef;
        ics.addsConst              = paramType.isPointeeConst;
    }
}

/**
 * @brief Check if a parameter type allows binding to a non-lvalue/temporary.
 * @param paramType Target parameter type.
 * @param paramIsRValueRef True when parameter is an rvalue reference.
 * @return True when parameter is non-reference, const-ref, or rvalue-ref.
 */
bool canBindTemporary(const compiler::parse::Type& paramType, bool paramIsRValueRef)
{
    return !paramType.isReference || paramType.isPointeeConst || paramIsRValueRef;
}

/**
 * @brief Strip reference and top-level const qualifiers from a type copy.
 * @param type Input type descriptor.
 * @return Unqualified value type.
 */
compiler::parse::Type stripRefAndConst(const compiler::parse::Type& type)
{
    compiler::parse::Type result = type;
    result.isReference           = false;
    result.isRvalueRef           = false;
    result.isConst               = false;
    result.isPointeeConst        = false;
    return result;
}
/// @endcond

/// @cond INTERNAL
namespace {

struct SemaOverloadIcsTag { };

/**
 * @brief RAII guard bounding recursive buildICS expansion depth.
 */
class BuildIcsDepthGuard final {
public:
    explicit BuildIcsDepthGuard(int& depth)
        : depth_(depth)
    {
        ++depth_;
    }

    BuildIcsDepthGuard(const BuildIcsDepthGuard&)            = delete;
    BuildIcsDepthGuard& operator=(const BuildIcsDepthGuard&) = delete;
    BuildIcsDepthGuard(BuildIcsDepthGuard&&)                 = delete;
    BuildIcsDepthGuard& operator=(BuildIcsDepthGuard&&)      = delete;

    ~BuildIcsDepthGuard() noexcept
    {
        --depth_;
    }

private:
    int& depth_;
};

/**
 * @brief Return true when a Type represents an array directly or via canonical TypeSystem node.
 * @param tu Active translation unit providing TypeSystem.
 * @param t Type descriptor to test.
 * @return True for array or reference-to-array types.
 */
bool isCanonicalArrayType(const compiler::parse::TranslationUnit* tu, const compiler::parse::Type& t)
{
    if (t.isArray()) {
        return true;
    }
    if (t.isPointer() || (tu == nullptr) || (tu->typeSystem == nullptr) || !t.canonicalType.isValid()) {
        return false;
    }
    compiler::parse::QualType qt          = t.canonicalType;
    const compiler::parse::TypeNodeKind k = tu->typeSystem->kindOf(qt);
    if ((k == compiler::parse::TypeNodeKind::LValueRef) || (k == compiler::parse::TypeNodeKind::RValueRef)) {
        qt = tu->typeSystem->nodeOf(qt.id).pointee;
    }
    return qt.isValid() && (tu->typeSystem->kindOf(qt) == compiler::parse::TypeNodeKind::Array);
}

/**
 * @brief Check whether converting argPlain to paramPlain is an ISO §7.3.7 integral promotion.
 * @param argPlain Unreferenced source type.
 * @param paramPlain Unreferenced target type.
 * @return True when conversion promotes to Int32.
 */
bool isIntegralPromotion(const compiler::parse::Type& argPlain, const compiler::parse::Type& paramPlain)
{
    if (paramPlain.base != compiler::parse::BaseTypeKind::Int32) {
        return false;
    }
    switch (argPlain.base) {
    case compiler::parse::BaseTypeKind::Bool:
    case compiler::parse::BaseTypeKind::Int8:
    case compiler::parse::BaseTypeKind::UInt8:
    case compiler::parse::BaseTypeKind::Int16:
    case compiler::parse::BaseTypeKind::UInt16:
    case compiler::parse::BaseTypeKind::Char8:
    case compiler::parse::BaseTypeKind::Char16:
        return true;
    default:
        return false;
    }
}

} // namespace
/// @endcond

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaOverloadIcsTag> {
    static bool checkDerivedAccess(
        const Sema& sema, const std::string& derivedName, const std::string& baseName, int& outDepth)
    {
        outDepth = sema.inheritanceDepth(derivedName, baseName);
        if (outDepth < 0) {
            return false;
        }
        if (outDepth == 0) {
            return true;
        }
        uint64_t off                             = 0;
        bool ambig                               = false;
        compiler::parse::AccessSpecifier baseAcc = compiler::parse::AccessSpecifier::Public;
        if (!sema.findBaseSubobjectOffset(derivedName, baseName, off, ambig, baseAcc) || ambig) {
            return false;
        }
        return (baseAcc != compiler::parse::AccessSpecifier::Private) || sema.isFriendOf(derivedName);
    }

    static bool tryConvertingCtor(Sema& sema, BuildIcsCtx& ctx, const std::string& ctorKey)
    {
        const decltype((sema.overloads_).end()) ovIt = sema.overloads_.find(ctorKey);
        if (ovIt == sema.overloads_.end()) {
            return false;
        }
        compiler::parse::FunctionDecl* bestCtor = nullptr;
        ImplicitConversionSequence bestInner;
        int matches = 0;
        for (const Sema::FunctionSignature& sig : ovIt->second) {
            if ((sig.decl == nullptr) || sig.paramTypes.empty()) {
                continue;
            }
            if ((!ctx.allowExplicit && sema.isExplicitConstructorOrOp(sig.decl))
                || !hasTrailingDefaults(sig.decl, sig.paramTypes.size(), 1u)) {
                continue;
            }
            const ImplicitConversionSequence inner
                = sema.buildICS(ctx.argExpr, ctx.argType, sig.paramTypes[0], false, false, false);
            if (!inner.isValid()) {
                continue;
            }
            if ((bestCtor == nullptr) || (compareICS(inner, bestInner) < 0)) {
                bestCtor  = sig.decl;
                bestInner = inner;
                matches   = 1;
            } else if (compareICS(inner, bestInner) == 0) {
                ++matches;
            } else {
                // Worse candidate ignored.
            }
        }
        if ((bestCtor == nullptr) || (matches != 1)) {
            return false;
        }
        ctx.ics.rank           = ConversionRank::UserDefined;
        ctx.ics.primaryKind    = ConversionKind::UserDefinedCtor;
        ctx.ics.secondKind     = bestInner.primaryKind;
        ctx.ics.userConvDecl   = bestCtor;
        ctx.ics.isUserConvCtor = true;
        applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
        return true;
    }

    static bool tryTemplateConvertingCtor(Sema& sema, BuildIcsCtx& ctx, const std::string& ctorKey)
    {
        if (ctx.argExpr == nullptr) {
            return false;
        }
        const size_t savedDiags = sema.diagnostics_.snapshot();
        std::string tmplKey     = ctorKey;
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig       = false;
        const bool foundTmpl = sema.resolveFunctionTemplateCall(
            tmplKey, {}, { ctx.argExpr }, tmplDecls, tmplAmbig, ctx.argExpr->location, true);
        sema.diagnostics_.restore(savedDiags);
        if (!foundTmpl || tmplAmbig || tmplDecls.empty()) {
            return false;
        }
        compiler::parse::FunctionDecl* bestDecl = nullptr;
        ImplicitConversionSequence bestInner;
        int matches = 0;
        for (compiler::parse::FunctionDecl* decl : tmplDecls) {
            if ((decl == nullptr) || decl->params.empty()) {
                continue;
            }
            if (!ctx.allowExplicit && sema.isExplicitConstructorOrOp(decl)) {
                continue;
            }
            const ImplicitConversionSequence inner
                = sema.buildICS(ctx.argExpr, ctx.argType, decl->params[0].richType, false, false, true);
            if (!inner.isValid()) {
                continue;
            }
            if ((bestDecl == nullptr) || (compareICS(inner, bestInner) < 0)) {
                bestDecl  = decl;
                bestInner = inner;
                matches   = 1;
            } else if (compareICS(inner, bestInner) == 0) {
                ++matches;
            } else {
                // Worse candidate ignored.
            }
        }
        if ((bestDecl == nullptr) || (matches != 1)) {
            return false;
        }
        ctx.ics.rank           = ConversionRank::UserDefined;
        ctx.ics.primaryKind    = ConversionKind::UserDefinedCtor;
        ctx.ics.secondKind     = bestInner.primaryKind;
        ctx.ics.userConvDecl   = bestDecl;
        ctx.ics.isUserConvCtor = true;
        applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
        return true;
    }

    static bool tryConversionOp(Sema& sema, BuildIcsCtx& ctx)
    {
        if ((ctx.argType.base != compiler::parse::BaseTypeKind::Struct) || ctx.argType.isPointer()) {
            return false;
        }
        const decltype((sema.structs_).end()) sit = sema.structs_.find(ctx.argType.structName);
        if ((sit == sema.structs_.end()) || (sit->second == nullptr)) {
            return false;
        }
        compiler::parse::FunctionDecl* bestOp = nullptr;
        ImplicitConversionSequence bestSecond;
        int matches         = 0;
        const bool argConst = ctx.argType.isConst || ctx.argType.isPointeeConst;
        for (compiler::parse::FunctionDecl* method : sit->second->methods) {
            if ((method == nullptr) || (method->name.rfind("operator ", 0) != 0) || !method->params.empty()) {
                continue;
            }
            if ((argConst && !method->isConstMethod)
                || (!ctx.allowExplicit && sema.isExplicitConstructorOrOp(method))) {
                continue;
            }
            if (ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst && !ctx.paramType.isConst
                && (!method->returnRichType.isReference || method->returnRichType.isRvalueRef)) {
                continue;
            }
            const ImplicitConversionSequence second
                = sema.buildICS(nullptr, method->returnRichType, ctx.paramType, false, false, false);
            if (!second.isValid()) {
                continue;
            }
            if ((bestOp == nullptr) || (compareICS(second, bestSecond) < 0)) {
                bestOp     = method;
                bestSecond = second;
                matches    = 1;
            } else if (compareICS(second, bestSecond) == 0) {
                ++matches;
            } else {
                // Worse candidate ignored.
            }
        }
        if ((bestOp == nullptr) || (matches != 1)) {
            return false;
        }
        ctx.ics.rank           = ConversionRank::UserDefined;
        ctx.ics.primaryKind    = ConversionKind::UserDefinedConvOp;
        ctx.ics.secondKind     = bestSecond.primaryKind;
        ctx.ics.userConvDecl   = bestOp;
        ctx.ics.isUserConvCtor = false;
        return true;
    }

    static ImplicitConversionSequence tryUserDefinedConv(Sema& sema, BuildIcsCtx& ctx)
    {
        // [ISO/IEC 14882:2024 §12.2.4.1.2] Single user-defined conversion step.
        if ((ctx.paramType.base == compiler::parse::BaseTypeKind::Struct) && !ctx.paramType.isPointer()
            && canBindTemporary(ctx.paramType, ctx.paramIsRValueRef)) {
            const std::string ctorKey = ctx.paramType.structName + "::__ctor";
            if (tryConvertingCtor(sema, ctx, ctorKey) || tryTemplateConvertingCtor(sema, ctx, ctorKey)) {
                return ctx.ics;
            }
        }
        if (tryConversionOp(sema, ctx)) {
            return ctx.ics;
        }
        return ctx.ics;
    }

    static ImplicitConversionSequence buildArrayICS(Sema& sema, BuildIcsCtx& ctx, bool paramIsArray)
    {
        if (paramIsArray && (ctx.argType.base == ctx.paramType.base)
            && (ctx.argType.structName == ctx.paramType.structName)
            && (ctx.argType.pointerDepth == ctx.paramType.pointerDepth)
            && ((ctx.paramType.arrayLength == 0) || (ctx.argType.arrayLength == ctx.paramType.arrayLength))) {
            if ((ctx.argType.isConst || ctx.argType.isPointeeConst) && !ctx.paramType.isConst
                && !ctx.paramType.isPointeeConst) {
                return ctx.ics;
            }
            ctx.ics.rank        = ConversionRank::ExactMatch;
            ctx.ics.primaryKind = ConversionKind::Identity;
            ctx.ics.bindsLvalueToLvalueRef
                = ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst && !ctx.paramType.isConst;
            return ctx.ics;
        }
        if (ctx.paramType.isPointer() && !paramIsArray) {
            compiler::parse::Type decayed = ctx.argType;
            decayed.arrayLength           = 0;
            if (decayed.pointerDepth == 0) {
                decayed.isPointeeConst    = decayed.isPointeeConst || decayed.isConst;
                decayed.isPointeeVolatile = decayed.isPointeeVolatile || decayed.isVolatile;
                decayed.isConst           = false;
                decayed.isVolatile        = false;
            }
            ++decayed.pointerDepth;
            const bool sameTarget = (decayed.base == ctx.paramType.base)
                && (decayed.structName == ctx.paramType.structName)
                && (decayed.pointerDepth == ctx.paramType.pointerDepth);
            const bool toVoidPtr
                = (ctx.paramType.base == compiler::parse::BaseTypeKind::Void) && (ctx.paramType.pointerDepth == 1);
            if ((!sameTarget && !toVoidPtr) || (decayed.isPointeeConst && !ctx.paramType.isPointeeConst)) {
                return ctx.ics;
            }
            const bool addsC = (!decayed.isPointeeConst && ctx.paramType.isPointeeConst);
            if (toVoidPtr && (decayed.base != compiler::parse::BaseTypeKind::Void)) {
                ctx.ics.rank        = ConversionRank::StandardConversion;
                ctx.ics.primaryKind = ConversionKind::PointerConversion;
            } else {
                ctx.ics.rank        = ConversionRank::ExactMatch;
                ctx.ics.primaryKind = addsC ? ConversionKind::Qualification : ConversionKind::ArrayToPointer;
            }
            ctx.ics.addsConst = addsC;
            return ctx.ics;
        }
        if ((ctx.paramType.base == compiler::parse::BaseTypeKind::Bool)
            && canBindTemporary(ctx.paramType, ctx.paramIsRValueRef)) {
            ctx.ics.rank            = ConversionRank::StandardConversion;
            ctx.ics.primaryKind     = ConversionKind::BooleanConversion;
            ctx.ics.isPointerToBool = true;
            applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
            return ctx.ics;
        }
        return ctx.allowUserDefined ? tryUserDefinedConv(sema, ctx) : ctx.ics;
    }

    static bool buildMultiLevelPtrICS(const Sema& sema, BuildIcsCtx& ctx)
    {
        if (ctx.paramIsRValueRef && !ctx.argIsRValue) {
            return true;
        }
        if ((ctx.argType.pointerDepth >= 2) && (sema.tu_ != nullptr) && (sema.tu_->typeSystem != nullptr)
            && ctx.argType.canonicalType.isValid() && ctx.paramType.canonicalType.isValid()
            && sema.tu_->typeSystem->isPointer(ctx.argType.canonicalType)
            && sema.tu_->typeSystem->isPointer(ctx.paramType.canonicalType)) {
            const compiler::parse::QualType srcQt = ctx.argType.canonicalType.unqualified();
            const compiler::parse::QualType dstQt = ctx.paramType.canonicalType.unqualified();
            if (!sema.tu_->typeSystem->multiLevelQualificationConvertible(srcQt, dstQt)) {
                return true;
            }
            ctx.ics.rank        = ConversionRank::ExactMatch;
            ctx.ics.addsConst   = (srcQt != dstQt) || (!ctx.argType.isPointeeConst && ctx.paramType.isPointeeConst);
            ctx.ics.primaryKind = ctx.ics.addsConst ? ConversionKind::Qualification : ConversionKind::Identity;
            if (ctx.paramType.isReference) {
                ctx.ics.bindsLvalueToLvalueRef
                    = ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst && !ctx.paramType.isConst;
                ctx.ics.bindsRvalueToRvalueRef = ctx.paramIsRValueRef && ctx.argIsRValue;
            }
            return true;
        }
        if ((ctx.argType.isPointeeConst && !ctx.paramType.isPointeeConst)
            || (ctx.argType.isPointeeVolatile && !ctx.paramType.isPointeeVolatile)) {
            return true;
        }
        ctx.ics.rank         = ConversionRank::ExactMatch;
        ctx.ics.addsConst    = (!ctx.argType.isPointeeConst && ctx.paramType.isPointeeConst);
        ctx.ics.addsVolatile = (!ctx.argType.isPointeeVolatile && ctx.paramType.isPointeeVolatile);
        ctx.ics.primaryKind
            = (ctx.ics.addsConst || ctx.ics.addsVolatile) ? ConversionKind::Qualification : ConversionKind::Identity;
        if (ctx.paramType.isReference) {
            ctx.ics.bindsLvalueToLvalueRef
                = ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst && !ctx.paramType.isConst;
            ctx.ics.bindsRvalueToRvalueRef = ctx.paramIsRValueRef && ctx.argIsRValue;
        }
        return true;
    }

    static ImplicitConversionSequence buildDerivedPtrICS(const Sema& sema, BuildIcsCtx& ctx)
    {
        int depth = -1;
        if (!checkDerivedAccess(sema, ctx.argType.structName, ctx.paramType.structName, depth)) {
            return ctx.ics;
        }
        if (ctx.argType.isPointeeConst && !ctx.paramType.isPointeeConst) {
            return ctx.ics;
        }
        if (ctx.paramType.isReference && !ctx.paramIsRValueRef && !ctx.paramType.isPointeeConst
            && !ctx.paramType.isConst) {
            return ImplicitConversionSequence {};
        }
        ctx.ics.rank             = ConversionRank::StandardConversion;
        ctx.ics.primaryKind      = ConversionKind::DerivedToBase;
        ctx.ics.isDerivedToBase  = true;
        ctx.ics.inheritanceDepth = depth;
        ctx.ics.addsConst        = (!ctx.argType.isPointeeConst && ctx.paramType.isPointeeConst);
        if (ctx.paramType.isReference) {
            ctx.ics.bindsRvalueToRvalueRef = ctx.paramIsRValueRef;
        }
        return ctx.ics;
    }

    static ImplicitConversionSequence buildPointerICS(Sema& sema, BuildIcsCtx& ctx)
    {
        // [conv.ptr] Preserve integer ranking for other candidates. Only a literal zero qualifies.
        const auto* literal = dynamic_cast<const compiler::parse::IntLiteralExpr*>(ctx.argExpr);
        using Base          = compiler::parse::BaseTypeKind;
        const Base base     = ctx.argType.base;
        const bool integer
            = (base == Base::Int32) || (base == Base::UInt32) || (base == Base::Int64) || (base == Base::UInt64);
        const bool zero = integer && (literal != nullptr) && (literal->value == 0) && !ctx.argType.isPointer();
        if (((base == Base::NullPtr) || zero) && (ctx.paramType.pointerDepth > 0)) {
            ctx.ics.rank          = ConversionRank::StandardConversion;
            ctx.ics.primaryKind   = ConversionKind::PointerConversion;
            ctx.ics.isNullPtrConv = true;
            applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
            return ctx.ics;
        }
        if ((ctx.argType.pointerDepth > 0) && (ctx.paramType.base == compiler::parse::BaseTypeKind::Bool)
            && !ctx.paramType.isPointer() && canBindTemporary(ctx.paramType, ctx.paramIsRValueRef)) {
            ctx.ics.rank            = ConversionRank::StandardConversion;
            ctx.ics.primaryKind     = ConversionKind::BooleanConversion;
            ctx.ics.isPointerToBool = true;
            applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
            return ctx.ics;
        }
        if ((ctx.argType.pointerDepth == 0) || (ctx.paramType.pointerDepth == 0)) {
            return ctx.allowUserDefined ? tryUserDefinedConv(sema, ctx) : ctx.ics;
        }
        if ((ctx.paramType.base == compiler::parse::BaseTypeKind::Function) && (ctx.paramType.pointerDepth >= 1)
            && (ctx.argType.base == compiler::parse::BaseTypeKind::Void) && (ctx.argType.pointerDepth == 1)) {
            ctx.ics.rank        = ConversionRank::StandardConversion;
            ctx.ics.primaryKind = ConversionKind::PointerConversion;
            return ctx.ics;
        }
        if ((ctx.paramType.base == compiler::parse::BaseTypeKind::Void) && (ctx.paramType.pointerDepth == 1)
            && ((ctx.argType.base != compiler::parse::BaseTypeKind::Void) || (ctx.argType.pointerDepth > 1))) {
            if ((ctx.argType.pointerDepth == 1) && ctx.argType.isPointeeConst && !ctx.paramType.isPointeeConst) {
                return ctx.ics;
            }
            ctx.ics.rank        = ConversionRank::StandardConversion;
            ctx.ics.primaryKind = ConversionKind::PointerConversion;
            ctx.ics.addsConst
                = ((ctx.argType.pointerDepth == 1) && !ctx.argType.isPointeeConst && ctx.paramType.isPointeeConst);
            if (ctx.paramType.isReference) {
                ctx.ics.bindsRvalueToRvalueRef = ctx.paramIsRValueRef;
            }
            return ctx.ics;
        }
        if (ctx.argType.pointerDepth != ctx.paramType.pointerDepth) {
            return ctx.ics;
        }
        if ((ctx.argType.base == ctx.paramType.base) && (ctx.argType.structName == ctx.paramType.structName)) {
            if (buildMultiLevelPtrICS(sema, ctx)) {
                return ctx.ics;
            }
            return ctx.ics;
        }
        if ((ctx.argType.base == compiler::parse::BaseTypeKind::Struct)
            && (ctx.paramType.base == compiler::parse::BaseTypeKind::Struct)) {
            return buildDerivedPtrICS(sema, ctx);
        }
        return ctx.ics;
    }

    static bool violatesRefBindingPrecheck(const Sema& sema, const BuildIcsCtx& ctx)
    {
        const bool sameBaseObj
            = ((ctx.argType.base == ctx.paramType.base) && (ctx.argType.structName == ctx.paramType.structName)
                && (ctx.argType.isLongLong == ctx.paramType.isLongLong));
        const bool isDerivedStructRef = ((ctx.argType.base == compiler::parse::BaseTypeKind::Struct)
            && (ctx.paramType.base == compiler::parse::BaseTypeKind::Struct)
            && (sema.inheritanceDepth(ctx.argType.structName, ctx.paramType.structName) > 0));
        if (ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst && !ctx.paramType.isConst) {
            if ((!sameBaseObj && !isDerivedStructRef) || ctx.argIsRValue || ctx.argType.isConst
                || ctx.argType.isPointeeConst) {
                return true;
            }
        }
        return ctx.paramIsRValueRef && sameBaseObj && !ctx.argIsRValue;
    }

    static ImplicitConversionSequence buildStructICS(Sema& sema, BuildIcsCtx& ctx)
    {
        if ((ctx.argType.base == compiler::parse::BaseTypeKind::Struct)
            && (ctx.paramType.base == compiler::parse::BaseTypeKind::Struct)) {
            if (ctx.argType.structName == ctx.paramType.structName) {
                ctx.ics.rank        = ConversionRank::ExactMatch;
                ctx.ics.primaryKind = ConversionKind::Identity;
                if (ctx.paramType.isReference) {
                    if (ctx.argIsRValue) {
                        ctx.ics.bindsRvalueToRvalueRef = ctx.paramIsRValueRef;
                        ctx.ics.addsConst              = ctx.paramType.isPointeeConst;
                    } else {
                        ctx.ics.bindsLvalueToLvalueRef = ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst;
                        ctx.ics.addsConst
                            = (!ctx.argType.isConst && !ctx.argType.isPointeeConst && ctx.paramType.isPointeeConst);
                    }
                }
                return ctx.ics;
            }
            int depth = -1;
            if (checkDerivedAccess(sema, ctx.argType.structName, ctx.paramType.structName, depth) && (depth > 0)) {
                ctx.ics.rank             = ConversionRank::StandardConversion;
                ctx.ics.primaryKind      = ConversionKind::DerivedToBase;
                ctx.ics.isDerivedToBase  = true;
                ctx.ics.inheritanceDepth = depth;
                if (ctx.paramType.isReference) {
                    if (ctx.argIsRValue) {
                        ctx.ics.bindsRvalueToRvalueRef = ctx.paramIsRValueRef;
                        ctx.ics.addsConst              = ctx.paramType.isPointeeConst;
                    } else {
                        ctx.ics.bindsLvalueToLvalueRef = ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst;
                        ctx.ics.addsConst
                            = (!ctx.argType.isConst && !ctx.argType.isPointeeConst && ctx.paramType.isPointeeConst);
                    }
                }
                return ctx.ics;
            }
        }
        return ctx.allowUserDefined ? tryUserDefinedConv(sema, ctx) : ctx.ics;
    }

    static ImplicitConversionSequence buildArithmeticOrEnumICS(Sema& sema, BuildIcsCtx& ctx)
    {
        compiler::parse::Type argPlain   = ctx.argType;
        argPlain.isReference             = false;
        argPlain.isRvalueRef             = false;
        compiler::parse::Type paramPlain = ctx.paramType;
        paramPlain.isReference           = false;
        paramPlain.isRvalueRef           = false;

        if ((argPlain.base == compiler::parse::BaseTypeKind::Enum) && paramPlain.isArithmetic()) {
            const decltype((sema.enums_).end()) eit = sema.enums_.find(argPlain.structName);
            if ((eit != sema.enums_.end()) && (eit->second != nullptr) && eit->second->isScoped) {
                return ctx.ics;
            }
            ctx.ics.rank        = (paramPlain.base == compiler::parse::BaseTypeKind::Int32)
                       ? ConversionRank::Promotion
                       : ConversionRank::StandardConversion;
            ctx.ics.primaryKind = (ctx.ics.rank == ConversionRank::Promotion) ? ConversionKind::IntegralPromotion
                                                                              : ConversionKind::IntegralConversion;
            applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
            return ctx.ics;
        }
        if (isIntegralPromotion(argPlain, paramPlain)) {
            ctx.ics.rank        = ConversionRank::Promotion;
            ctx.ics.primaryKind = ConversionKind::IntegralPromotion;
            applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
            return ctx.ics;
        }
        if ((argPlain.base == compiler::parse::BaseTypeKind::Float32)
            && (paramPlain.base == compiler::parse::BaseTypeKind::Float64)) {
            ctx.ics.rank        = ConversionRank::Promotion;
            ctx.ics.primaryKind = ConversionKind::FloatingPromotion;
            applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
            return ctx.ics;
        }
        if (argPlain.isArithmetic() && paramPlain.isArithmetic()) {
            ctx.ics.rank = ConversionRank::StandardConversion;
            if (paramPlain.base == compiler::parse::BaseTypeKind::Bool) {
                ctx.ics.primaryKind = ConversionKind::BooleanConversion;
            } else if (argPlain.isFloatingPoint() && paramPlain.isFloatingPoint()) {
                ctx.ics.primaryKind = ConversionKind::FloatingConversion;
            } else if (argPlain.isFloatingPoint() != paramPlain.isFloatingPoint()) {
                ctx.ics.primaryKind = ConversionKind::FloatIntConversion;
            } else {
                ctx.ics.primaryKind = ConversionKind::IntegralConversion;
            }
            applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
            return ctx.ics;
        }
        return ctx.allowUserDefined ? tryUserDefinedConv(sema, ctx) : ctx.ics;
    }

    static ImplicitConversionSequence buildICSImpl(Sema& sema, BuildIcsCtx& ctx)
    {
        if ((ctx.argType.base == compiler::parse::BaseTypeKind::TemplateParam)
            || (ctx.paramType.base == compiler::parse::BaseTypeKind::TemplateParam)) {
            ctx.ics.rank        = ConversionRank::ExactMatch;
            ctx.ics.primaryKind = ConversionKind::Identity;
            return ctx.ics;
        }
        const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(ctx.argExpr);
        if ((il != nullptr) && il->typeName.empty()) {
            return overloadBuildInitListICS(sema, ctx, il);
        }
        const bool argIsArray   = isCanonicalArrayType(sema.tu_, ctx.argType);
        const bool paramIsArray = isCanonicalArrayType(sema.tu_, ctx.paramType);
        if (argIsArray) {
            return buildArrayICS(sema, ctx, paramIsArray);
        }
        if ((ctx.argType.pointerDepth > 0) || (ctx.paramType.pointerDepth > 0)) {
            return buildPointerICS(sema, ctx);
        }
        if (violatesRefBindingPrecheck(sema, ctx)) {
            // [dcl.init.ref] A class conversion can produce the required lvalue.
            if (ctx.allowUserDefined && ctx.paramIsLValueRef && (ctx.argType.structName != ctx.paramType.structName)) {
                tryConversionOp(sema, ctx);
            }
            return ctx.ics;
        }
        if ((ctx.argType.base == compiler::parse::BaseTypeKind::Struct)
            || (ctx.paramType.base == compiler::parse::BaseTypeKind::Struct)) {
            return buildStructICS(sema, ctx);
        }
        if ((ctx.argType.base == compiler::parse::BaseTypeKind::Void)
            || (ctx.paramType.base == compiler::parse::BaseTypeKind::Void)) {
            if (ctx.argType.base == ctx.paramType.base) {
                ctx.ics.rank        = ConversionRank::ExactMatch;
                ctx.ics.primaryKind = ConversionKind::Identity;
            }
            return ctx.ics;
        }
        if ((ctx.argType.base == ctx.paramType.base) && (ctx.argType.isLongLong == ctx.paramType.isLongLong)
            && ((ctx.argType.base != compiler::parse::BaseTypeKind::Enum)
                || (ctx.argType.structName == ctx.paramType.structName))) {
            ctx.ics.rank        = ConversionRank::ExactMatch;
            ctx.ics.primaryKind = ConversionKind::Identity;
            if (ctx.paramType.isReference) {
                if (ctx.argIsRValue) {
                    ctx.ics.bindsRvalueToRvalueRef = ctx.paramIsRValueRef;
                    ctx.ics.addsConst              = ctx.paramType.isPointeeConst;
                } else {
                    ctx.ics.bindsLvalueToLvalueRef = ctx.paramIsLValueRef && !ctx.paramType.isPointeeConst;
                    ctx.ics.addsConst
                        = (!ctx.argType.isConst && !ctx.argType.isPointeeConst && ctx.paramType.isPointeeConst);
                }
            }
            return ctx.ics;
        }
        return buildArithmeticOrEnumICS(sema, ctx);
    }
};
/// @endcond

// clean-allow: CC-002 (header signature fixed in Sema.hpp)
ImplicitConversionSequence Sema::buildICS(compiler::parse::Expr* argExpr, const compiler::parse::Type& argType,
    const compiler::parse::Type& paramType, bool allowUserDefined, bool allowExplicit, bool isTemplateInst)
{
    ImplicitConversionSequence ics;
    ics.isReferenceBinding                  = paramType.isReference;
    static thread_local int s_buildIcsDepth = 0;
    if (s_buildIcsDepth >= 12) {
        return ics;
    }
    const BuildIcsDepthGuard depthGuard(s_buildIcsDepth);
    const bool argIsRValue = (argExpr != nullptr) ? !argExpr->isLValue : argType.isRvalueRef;
    BuildIcsCtx ctx { std::exchange(argExpr, nullptr), argType, paramType, allowUserDefined, allowExplicit,
        isTemplateInst, argIsRValue, paramType.isReference && !paramType.isRvalueRef,
        paramType.isReference && paramType.isRvalueRef, ics };
    return SemaAccess<SemaOverloadIcsTag>::buildICSImpl(*this, ctx);
}

} // namespace compiler::sema
