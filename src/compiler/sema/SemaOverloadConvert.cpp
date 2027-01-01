/**
 * @file SemaOverloadConvert.cpp
 * @brief Init-list ICS, default argument cloning, and call/initialiser coercion helpers.
 */
#include "SemaOverloadInternal.hpp"

#include <algorithm>
#include <memory>

namespace compiler::sema {

/// @cond INTERNAL
/**
 * @brief Check if an AST Type is an instantiation of std::initializer_list.
 * @param t Input type descriptor.
 * @return True when base is Struct named std::initializer_list<...>.
 */
bool isStdInitializerListType(const compiler::parse::Type& t)
{
    return (t.base == compiler::parse::BaseTypeKind::Struct) && !t.isPointer()
        && (t.structName.rfind("std::initializer_list", 0) == 0);
}
/// @endcond

namespace {

struct SemaOverloadConvertTag { };

/**
 * @brief Check whether a builtin callee name captures the caller source location.
 * @param callee Callee identifier string.
 * @return True for __builtin_FILE/LINE/FUNCTION/COLUMN.
 */
bool isSourceLocBuiltin(const std::string& callee)
{
    return (callee == "__builtin_FILE") || (callee == "__builtin_LINE") || (callee == "__builtin_FUNCTION")
        || (callee == "__builtin_COLUMN");
}

/**
 * @brief Clone an AST expression node of concrete type NodeT into synthesizedNodes.
 * @tparam NodeT Concrete AST expression subclass.
 * @param tu Owning translation unit.
 * @param expr Source expression pointer.
 * @return Cloned node pointer, or nullptr when dynamic_cast fails.
 */
template <typename NodeT> NodeT* cloneTypedExpr(compiler::parse::TranslationUnit* tu, const compiler::parse::Expr* expr)
{
    const auto* src = dynamic_cast<const NodeT*>(expr);
    if (src == nullptr) {
        return nullptr;
    }
    auto copy  = std::make_unique<NodeT>(*src);
    NodeT* raw = copy.get();
    tu->synthesizedNodes.push_back(std::move(copy));
    return raw;
}

/**
 * @brief Clone a non-recursive leaf expression node into synthesizedNodes.
 * @param tu Owning translation unit.
 * @param expr Source expression pointer.
 * @return Cloned expression pointer, or nullptr when expr is not a leaf literal/ref.
 */
compiler::parse::Expr* cloneLeafDefaultArg(compiler::parse::TranslationUnit* tu, const compiler::parse::Expr* expr)
{
    compiler::parse::Expr* out = cloneTypedExpr<compiler::parse::IntLiteralExpr>(tu, expr);
    if (out != nullptr) {
        return out;
    }
    out = cloneTypedExpr<compiler::parse::FloatLiteralExpr>(tu, expr);
    if (out != nullptr) {
        return out;
    }
    out = cloneTypedExpr<compiler::parse::BoolLiteralExpr>(tu, expr);
    if (out != nullptr) {
        return out;
    }
    out = cloneTypedExpr<compiler::parse::NullLiteralExpr>(tu, expr);
    if (out != nullptr) {
        return out;
    }
    out = cloneTypedExpr<compiler::parse::StringLiteralExpr>(tu, expr);
    if (out != nullptr) {
        return out;
    }
    out = cloneTypedExpr<compiler::parse::DeclRefExpr>(tu, expr);
    return (out != nullptr) ? out : cloneTypedExpr<compiler::parse::QualifiedRefExpr>(tu, expr);
}

} // namespace

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaOverloadConvertTag> {
    static ImplicitConversionSequence tryStdInitListParam(
        Sema& sema, BuildIcsCtx& ctx, const compiler::parse::InitListExpr* il)
    {
        if (!canBindTemporary(ctx.paramType, ctx.paramIsRValueRef)) {
            return ctx.ics;
        }
        compiler::parse::Type elemParam = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
        const decltype((sema.structs_).end()) sit = sema.structs_.find(ctx.paramType.structName);
        if ((sit != sema.structs_.end()) && (sit->second != nullptr) && !sit->second->fields.empty()) {
            elemParam = sit->second->fields[0].type;
            if (elemParam.pointerDepth > 0) {
                --elemParam.pointerDepth;
            }
            elemParam.isPointeeConst = false;
        }
        for (compiler::parse::Expr* elem : il->elements) {
            // [ISO/IEC 14882:2024 §12.2.4.1.5] Elements of std::initializer_list allow one user-defined conversion.
            const ImplicitConversionSequence elemIcs
                = sema.buildICS(elem, elem->richType, elemParam, true, false, false);
            if (!elemIcs.isValid()) {
                return ctx.ics;
            }
        }
        ctx.ics.rank            = ConversionRank::ExactMatch;
        ctx.ics.primaryKind     = ConversionKind::InitializerList;
        ctx.ics.isInitListParam = true;
        return ctx.ics;
    }

    static bool tryInitListInitListCtor(
        Sema& sema, BuildIcsCtx& ctx, const std::vector<Sema::FunctionSignature>& ovList)
    {
        for (const Sema::FunctionSignature& sig : ovList) {
            if ((sig.decl != nullptr) && !ctx.allowExplicit && sema.isExplicitConstructorOrOp(sig.decl)) {
                continue;
            }
            if (sig.paramTypes.empty() || !isStdInitializerListType(sig.paramTypes[0])
                || !hasTrailingDefaults(sig.decl, sig.paramTypes.size(), 1u)) {
                continue;
            }
            const ImplicitConversionSequence ilIcs
                = sema.buildICS(ctx.argExpr, ctx.argType, sig.paramTypes[0], false, false, false);
            if (ilIcs.isValid()) {
                ctx.ics.rank           = ConversionRank::UserDefined;
                ctx.ics.primaryKind    = ConversionKind::UserDefinedCtor;
                ctx.ics.secondKind     = ConversionKind::InitializerList;
                ctx.ics.userConvDecl   = sig.decl;
                ctx.ics.isUserConvCtor = true;
                ctx.ics.isListInit     = true;
                applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
                return true;
            }
        }
        return false;
    }

    static bool tryInitListNormalCtor(Sema& sema, BuildIcsCtx& ctx, const compiler::parse::InitListExpr* il,
        const std::vector<Sema::FunctionSignature>& ovList)
    {
        for (const Sema::FunctionSignature& sig : ovList) {
            if ((sig.decl != nullptr) && !ctx.allowExplicit && sema.isExplicitConstructorOrOp(sig.decl)) {
                continue;
            }
            if ((!sig.paramTypes.empty() && isStdInitializerListType(sig.paramTypes[0]))
                || (sig.paramTypes.size() < il->elements.size())
                || !hasTrailingDefaults(sig.decl, sig.paramTypes.size(), il->elements.size())) {
                continue;
            }
            bool ok = true;
            for (size_t k = 0; k < il->elements.size(); ++k) {
                const ImplicitConversionSequence eIcs
                    = sema.buildICS(il->elements[k], il->elements[k]->richType, sig.paramTypes[k], true, false, false);
                if (!eIcs.isValid()) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                ctx.ics.rank           = ConversionRank::UserDefined;
                ctx.ics.primaryKind    = ConversionKind::UserDefinedCtor;
                ctx.ics.userConvDecl   = sig.decl;
                ctx.ics.isUserConvCtor = true;
                applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
                return true;
            }
        }
        return false;
    }

    static bool tryInitListAggregate(Sema& sema, BuildIcsCtx& ctx, const compiler::parse::InitListExpr* il)
    {
        const decltype((sema.structs_).end()) sit = sema.structs_.find(ctx.paramType.structName);
        if ((sit == sema.structs_.end()) || (sit->second == nullptr) || !sit->second->bases.empty()
            || (il->elements.size() > sit->second->fields.size())) {
            return false;
        }
        for (size_t k = 0; k < il->elements.size(); ++k) {
            const compiler::parse::Type& ft = sit->second->fields[k].type;
            if (ft.isArray()) {
                if (dynamic_cast<const compiler::parse::InitListExpr*>(il->elements[k]) == nullptr) {
                    return false;
                }
                continue;
            }
            const ImplicitConversionSequence eIcs
                = sema.buildICS(il->elements[k], il->elements[k]->richType, ft, true, false, false);
            if (!eIcs.isValid()) {
                return false;
            }
        }
        ctx.ics.rank        = ConversionRank::ExactMatch;
        ctx.ics.primaryKind = ConversionKind::Identity;
        applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
        return true;
    }

    static ImplicitConversionSequence buildInitListICS(
        Sema& sema, BuildIcsCtx& ctx, const compiler::parse::InitListExpr* il)
    {
        ctx.ics.isListInit   = true;
        ctx.ics.initListSize = il->elements.size();
        if (isStdInitializerListType(ctx.paramType)) {
            return tryStdInitListParam(sema, ctx, il);
        }
        if ((ctx.paramType.base == compiler::parse::BaseTypeKind::Struct) && !ctx.paramType.isPointer()
            && canBindTemporary(ctx.paramType, ctx.paramIsRValueRef)) {
            const decltype((sema.overloads_).end()) ovIt = sema.overloads_.find(ctx.paramType.structName + "::__ctor");
            if (ovIt != sema.overloads_.end()) {
                if ((!il->elements.empty() && tryInitListInitListCtor(sema, ctx, ovIt->second))
                    || tryInitListNormalCtor(sema, ctx, il, ovIt->second)) {
                    return ctx.ics;
                }
            } else if (tryInitListAggregate(sema, ctx, il)) {
                return ctx.ics;
            } else {
                // Fall through to scalar/empty or invalid list init handling.
            }
        }
        if (canBindTemporary(ctx.paramType, ctx.paramIsRValueRef)
            && (ctx.paramType.base != compiler::parse::BaseTypeKind::Struct)) {
            if (il->elements.size() == 1u) {
                ImplicitConversionSequence scalarIcs
                    = sema.buildICS(il->elements[0], il->elements[0]->richType, ctx.paramType, false, false, false);
                scalarIcs.isListInit   = true;
                scalarIcs.initListSize = 1u;
                return scalarIcs;
            }
            if (il->elements.empty()) {
                ctx.ics.rank        = ConversionRank::ExactMatch;
                ctx.ics.primaryKind = ConversionKind::Identity;
                applyTempRefBindingFlags(ctx.ics, ctx.paramType, ctx.paramIsRValueRef);
                return ctx.ics;
            }
        }
        ctx.ics.rank = ConversionRank::Invalid;
        return ctx.ics;
    }

    static bool checkCopyCtorUsable(Sema& sema, const std::string& structName, compiler::diag::SourceLocation loc)
    {
        const std::string ctorKey                 = structName + "::__ctor";
        const decltype((sema.structs_).end()) sit = sema.structs_.find(structName);
        if ((sit != sema.structs_.end()) && (sit->second != nullptr) && sit->second->copyCtorDeleted) {
            sema.diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, loc, ctorKey);
            return false;
        }
        const decltype((sema.overloads_).end()) ovIt = sema.overloads_.find(ctorKey);
        if (ovIt == sema.overloads_.end()) {
            return true;
        }
        for (const Sema::FunctionSignature& sig : ovIt->second) {
            if ((sig.decl == nullptr) || (sig.paramTypes.size() != 1u)) {
                continue;
            }
            const compiler::parse::Type& p0 = sig.paramTypes[0];
            if (!p0.isReference || p0.isRvalueRef || p0.isPointer() || (p0.structName != structName)) {
                continue;
            }
            if (sig.decl->isDeleted) {
                sema.diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, loc, ctorKey);
                return false;
            }
            if (!sema.checkMemberAccess(sig.decl->ownerStruct, sig.decl->access, loc, ctorKey)) {
                return false;
            }
        }
        return true;
    }

    static bool wrapWithConversionOp(Sema& sema, compiler::parse::Expr*& arg, const ImplicitConversionSequence& ics)
    {
        auto memOwned                       = std::make_unique<compiler::parse::MemberExpr>();
        memOwned->location                  = arg->location;
        memOwned->base                      = arg;
        memOwned->memberName                = ics.userConvDecl->name;
        memOwned->isArrow                   = false;
        compiler::parse::MemberExpr* memRaw = memOwned.get();
        sema.tu_->synthesizedNodes.push_back(std::move(memOwned));

        auto convCall            = std::make_unique<compiler::parse::CallExpr>();
        convCall->location       = arg->location;
        convCall->callee         = ics.userConvDecl->name;
        convCall->calleeExpr     = memRaw;
        convCall->resolvedDecl   = ics.userConvDecl;
        convCall->resolvedCallee = ics.userConvDecl->qualifiedName;
        convCall->richType       = ics.userConvDecl->returnRichType;
        convCall->inferredType   = ics.userConvDecl->returnRichType.toTypeKind();
        arg                      = convCall.get();
        sema.tu_->synthesizedNodes.push_back(std::move(convCall));
        return true;
    }

    static bool materializeStdInitListElements(
        Sema& sema, compiler::parse::InitListExpr* il, const compiler::parse::Type& initListType)
    {
        if ((il == nullptr) || !isStdInitializerListType(initListType)) {
            return true;
        }
        const decltype((sema.structs_).end()) sit = sema.structs_.find(initListType.structName);
        if ((sit == sema.structs_.end()) || (sit->second == nullptr) || sit->second->fields.empty()) {
            return true;
        }
        compiler::parse::Type elemParam = sit->second->fields[0].type;
        if (elemParam.pointerDepth > 0) {
            --elemParam.pointerDepth;
        }
        elemParam.isPointeeConst = false;
        elemParam.isConst        = false;
        for (size_t i = 0u; i < il->elements.size(); ++i) {
            if ((il->elements[i] != nullptr) && !sema.coerceAggregateElem(il->elements[i], elemParam)) {
                return false;
            }
        }
        return true;
    }

    static bool wrapWithConvertingCtor(Sema& sema, compiler::parse::Expr*& arg, const compiler::parse::Type& paramT,
        const ImplicitConversionSequence& ics, bool checkAbstractAndEmpty)
    {
        const compiler::parse::Type targetT = stripRefAndConst(paramT);
        if (checkAbstractAndEmpty) {
            const decltype((sema.structs_).end()) sit = sema.structs_.find(targetT.structName);
            if ((sit != sema.structs_.end()) && (sit->second != nullptr) && sit->second->isAbstract) {
                sema.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::AbstractClassInstantiation, arg->location, targetT.structName);
                return false;
            }
        }
        auto ctorCall      = std::make_unique<compiler::parse::CallExpr>();
        ctorCall->location = arg->location;
        ctorCall->callee   = targetT.structName;
        size_t filledArgs  = 1u;
        auto* ilArg        = dynamic_cast<compiler::parse::InitListExpr*>(arg);
        const bool unpack  = (ilArg != nullptr) && (ics.secondKind != ConversionKind::InitializerList)
            && (!checkAbstractAndEmpty || ilArg->typeName.empty());
        if (unpack) {
            for (compiler::parse::Expr* el : ilArg->elements) {
                ctorCall->args.push_back(el);
            }
            filledArgs = ilArg->elements.size();
            for (size_t ai = 0; (ai < filledArgs) && (ai < ics.userConvDecl->params.size()); ++ai) {
                if (!sema.materializeOperandConversion(ctorCall->args[ai], ics.userConvDecl->params[ai].richType,
                        ics.userConvDecl->isTemplateInstantiation)) {
                    return false;
                }
            }
        } else {
            if ((ics.secondKind == ConversionKind::InitializerList) && (ilArg != nullptr)
                && !ics.userConvDecl->params.empty()
                && !materializeStdInitListElements(sema, ilArg, ics.userConvDecl->params[0].richType)) {
                return false;
            }
            ctorCall->args.push_back(arg);
        }
        if (!sema.appendCtorDefaultArgs(ctorCall->args, ics.userConvDecl, filledArgs, arg->location)) {
            return false;
        }
        ctorCall->resolvedDecl   = ics.userConvDecl;
        ctorCall->resolvedCallee = targetT.structName + "::__ctor";
        ctorCall->richType       = targetT;
        ctorCall->inferredType   = compiler::parse::TypeKind::Int64;
        arg                      = ctorCall.get();
        sema.tu_->synthesizedNodes.push_back(std::move(ctorCall));
        return true;
    }

    static bool checkCallArgCopyEligibility(Sema& sema, compiler::parse::Expr* arg, const compiler::parse::Type* paramT,
        const ImplicitConversionSequence& ics)
    {
        if (sema.inUnevaluatedContext_ || (arg == nullptr)) {
            return true;
        }
        const compiler::parse::Type& argT = arg->richType;
        if ((ics.primaryKind == ConversionKind::EllipsisConv) && (argT.base == compiler::parse::BaseTypeKind::Struct)
            && !argT.isPointer() && !checkCopyCtorUsable(sema, argT.structName, arg->location)) {
            return false;
        }
        if (paramT == nullptr) {
            return true;
        }
        auto* il = dynamic_cast<compiler::parse::InitListExpr*>(arg);
        if ((il != nullptr) && il->typeName.empty() && (paramT->base == compiler::parse::BaseTypeKind::Struct)
            && !paramT->isPointer() && (ics.userConvDecl == nullptr)) {
            const compiler::parse::Type st = stripRefAndConst(*paramT);
            il->typeName                   = st.structName;
            il->richType                   = st;
            il->inferredType               = st.toTypeKind();
        }
        if (!paramT->isPointer() && !paramT->isReference && (paramT->base == compiler::parse::BaseTypeKind::Struct)
            && !argT.isPointer() && (argT.base == compiler::parse::BaseTypeKind::Struct)
            && (argT.structName == paramT->structName) && arg->isLValue) {
            return checkCopyCtorUsable(sema, paramT->structName, arg->location);
        }
        return true;
    }

    static bool evaluateAndAppendDefaultArg(Sema& sema, std::vector<compiler::parse::Expr*>& args,
        const compiler::parse::FunctionDecl* decl, size_t pIdx, compiler::diag::SourceLocation callLoc)
    {
        compiler::parse::Expr* clonedDef = sema.cloneDefaultArgExpr(decl->params[pIdx].defaultValue);
        auto* defCall                    = dynamic_cast<compiler::parse::CallExpr*>(clonedDef);
        if ((defCall != nullptr) && isSourceLocBuiltin(defCall->callee)) {
            // [ISO/IEC 14882:2024 §22.14.1] Default source-location intrinsics capture caller location.
            defCall->location = callLoc;
        }
        const std::vector<std::string> savedDefNs = sema.activeNamespaces_;
        const bool savedDefConstEval              = sema.inConstEvalContext_;
        if (!decl->scopeNamespaces.empty()) {
            sema.activeNamespaces_ = decl->scopeNamespaces;
        }
        if (decl->isConsteval) {
            sema.inConstEvalContext_ = true;
        }
        compiler::parse::Type defTargetT = decl->params[pIdx].richType;
        if (defTargetT.isReference && (defTargetT.isConst || defTargetT.isPointeeConst || defTargetT.isRvalueRef)) {
            defTargetT               = stripRefAndConst(defTargetT);
            defTargetT.canonicalType = compiler::parse::QualType {};
        }
        const bool defOk = (clonedDef != nullptr) && sema.analyzeExpr(clonedDef)
            && sema.coerceAggregateElem(clonedDef, defTargetT)
            && sema.materializeOperandConversion(clonedDef, decl->params[pIdx].richType, decl->isTemplateInstantiation);
        sema.inConstEvalContext_ = savedDefConstEval;
        sema.activeNamespaces_   = savedDefNs;
        if (!defOk) {
            return false;
        }
        args.push_back(clonedDef);
        return true;
    }

    static bool coerceStructInitListWithCtors(
        Sema& sema, compiler::parse::Expr*& elem, compiler::parse::InitListExpr* il, const compiler::parse::Type& tgt)
    {
        const std::string ctorKey = tgt.structName + "::__ctor";
        if (!il->elements.empty()) {
            const ImplicitConversionSequence ilIcs = sema.buildICS(il, il->richType, tgt, true, false, false);
            if (ilIcs.isValid() && (ilIcs.rank == ConversionRank::UserDefined) && (ilIcs.userConvDecl != nullptr)
                && ilIcs.isUserConvCtor && (ilIcs.secondKind == ConversionKind::InitializerList)) {
                if (!ilIcs.userConvDecl->params.empty()
                    && !materializeStdInitListElements(sema, il, ilIcs.userConvDecl->params[0].richType)) {
                    return false;
                }
                auto ctorCall      = std::make_unique<compiler::parse::CallExpr>();
                ctorCall->location = il->location;
                ctorCall->callee   = tgt.structName;
                ctorCall->args.push_back(il);
                if (!sema.appendCtorDefaultArgs(ctorCall->args, ilIcs.userConvDecl, 1u, il->location)) {
                    return false;
                }
                ctorCall->resolvedDecl   = ilIcs.userConvDecl;
                ctorCall->resolvedCallee = ctorKey;
                ctorCall->richType       = tgt;
                ctorCall->inferredType   = compiler::parse::TypeKind::Int64;
                ctorCall->isLValue       = false;
                elem                     = ctorCall.get();
                sema.tu_->synthesizedNodes.push_back(std::move(ctorCall));
                return true;
            }
        }
        std::vector<compiler::parse::Type> cArgs;
        cArgs.reserve(il->elements.size());
        for (const compiler::parse::Expr* e : il->elements) {
            compiler::parse::Type et = e->richType;
            et.isRvalueRef           = !e->isLValue;
            cArgs.push_back(std::move(et));
        }
        bool ambig                             = false;
        const Sema::FunctionSignature* ctorSig = sema.resolveOverload(ctorKey, cArgs, false, il->location, ambig);
        if (ambig || (ctorSig == nullptr) || (ctorSig->decl == nullptr)) {
            return true;
        }
        auto ctorCall          = std::make_unique<compiler::parse::CallExpr>();
        ctorCall->location     = il->location;
        ctorCall->callee       = tgt.structName;
        ctorCall->args         = il->elements;
        const size_t origCount = ctorCall->args.size();
        for (size_t ai = 0; (ai < origCount) && (ai < ctorSig->decl->params.size()); ++ai) {
            if (!sema.materializeOperandConversion(
                    ctorCall->args[ai], ctorSig->decl->params[ai].richType, ctorSig->decl->isTemplateInstantiation)) {
                return false;
            }
        }
        if (!sema.appendCtorDefaultArgs(ctorCall->args, ctorSig->decl, origCount, il->location)) {
            return false;
        }
        ctorCall->resolvedDecl   = ctorSig->decl;
        ctorCall->resolvedCallee = ctorKey;
        ctorCall->richType       = tgt;
        ctorCall->inferredType   = compiler::parse::TypeKind::Int64;
        ctorCall->isLValue       = false;
        elem                     = ctorCall.get();
        sema.tu_->synthesizedNodes.push_back(std::move(ctorCall));
        return true;
    }

    static bool coerceStructInitListAggregate(
        Sema& sema, compiler::parse::InitListExpr* il, const compiler::parse::Type& tgt)
    {
        const decltype((sema.structs_).end()) sit = sema.structs_.find(tgt.structName);
        if ((sit == sema.structs_.end()) || (sit->second == nullptr)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        for (size_t i = 0; i < il->elements.size(); ++i) {
            const compiler::parse::StructField* fPtr = nullptr;
            if ((i < il->designators.size()) && !il->designators[i].empty()) {
                for (const compiler::parse::StructField& f : sd->fields) {
                    if (f.name == il->designators[i]) {
                        fPtr = &f;
                        break;
                    }
                }
            } else if (i < sd->fields.size()) {
                fPtr = &sd->fields[i];
            } else {
                // No corresponding aggregate field.
            }
            if ((fPtr != nullptr) && (il->elements[i] != nullptr)
                && !sema.coerceAggregateElem(il->elements[i], fPtr->type)) {
                return false;
            }
        }
        return true;
    }

    static bool applyUserConvToComparisonOperand(Sema& sema, compiler::parse::Expr*& operand,
        const ImplicitConversionSequence& ics, const compiler::parse::Type& paramType)
    {
        if ((ics.rank != ConversionRank::UserDefined) || (ics.userConvDecl == nullptr)) {
            return true;
        }
        if (!ics.isUserConvCtor) {
            return wrapWithConversionOp(sema, operand, ics);
        }
        const compiler::parse::Type targetT = stripRefAndConst(paramType);
        auto ctorCall                       = std::make_unique<compiler::parse::CallExpr>();
        ctorCall->location                  = operand->location;
        ctorCall->callee                    = targetT.structName;
        ctorCall->args.push_back(operand);
        for (size_t k = 1; k < ics.userConvDecl->params.size(); ++k) {
            compiler::parse::Expr* defCopy = sema.cloneDefaultArgExpr(ics.userConvDecl->params[k].defaultValue);
            const std::vector<std::string> savedDefNs = sema.activeNamespaces_;
            if (!ics.userConvDecl->scopeNamespaces.empty()) {
                sema.activeNamespaces_ = ics.userConvDecl->scopeNamespaces;
            }
            const bool defOk       = (defCopy != nullptr) && sema.analyzeExpr(defCopy);
            sema.activeNamespaces_ = savedDefNs;
            if (!defOk) {
                return false;
            }
            ctorCall->args.push_back(defCopy);
        }
        ctorCall->resolvedDecl   = ics.userConvDecl;
        ctorCall->resolvedCallee = targetT.structName + "::__ctor";
        ctorCall->richType       = targetT;
        ctorCall->inferredType   = compiler::parse::TypeKind::Int64;
        operand                  = ctorCall.get();
        sema.tu_->synthesizedNodes.push_back(std::move(ctorCall));
        return true;
    }

    static bool applySingleCallArgConversion(Sema& sema, compiler::parse::Expr*& arg,
        const compiler::parse::Type* paramT, const ImplicitConversionSequence& ics)
    {
        if (!checkCallArgCopyEligibility(sema, arg, paramT, ics)) {
            return false;
        }
        if ((ics.rank != ConversionRank::UserDefined) || (ics.userConvDecl == nullptr)) {
            if ((paramT != nullptr) && (arg != nullptr)) {
                auto* il = dynamic_cast<compiler::parse::InitListExpr*>(arg);
                if ((il != nullptr) && isStdInitializerListType(*paramT)
                    && !materializeStdInitListElements(sema, il, *paramT)) {
                    return false;
                }
                sema.resolveOverloadedFunctionAddress(arg, *paramT);
            }
            return true;
        }
        if (ics.isUserConvCtor && (paramT != nullptr)) {
            return wrapWithConvertingCtor(sema, arg, *paramT, ics, true);
        }
        if (!ics.isUserConvCtor) {
            return wrapWithConversionOp(sema, arg, ics);
        }
        return true;
    }

    static bool coerceStructAggregateElem(Sema& sema, compiler::parse::Expr*& elem, const compiler::parse::Type& tgt)
    {
        auto* il = dynamic_cast<compiler::parse::InitListExpr*>(elem);
        if (il != nullptr) {
            if (!il->typeName.empty()) {
                return true;
            }
            il->richType     = tgt;
            il->inferredType = tgt.toTypeKind();
            return sema.overloads_.contains(tgt.structName + "::__ctor")
                ? coerceStructInitListWithCtors(sema, elem, il, tgt)
                : coerceStructInitListAggregate(sema, il, tgt);
        }
        if ((elem->richType.base != compiler::parse::BaseTypeKind::Struct) || elem->richType.isPointer()
            || (elem->richType.structName != tgt.structName)) {
            return sema.materializeOperandConversion(elem, tgt, false);
        }
        return true;
    }
};

ImplicitConversionSequence overloadBuildInitListICS(
    Sema& sema, BuildIcsCtx& ctx, const compiler::parse::InitListExpr* il)
{
    return SemaAccess<SemaOverloadConvertTag>::buildInitListICS(sema, ctx, il);
}

bool overloadApplyUserConvToComparisonOperand(Sema& sema, compiler::parse::Expr*& operand,
    const ImplicitConversionSequence& ics, const compiler::parse::Type& paramType)
{
    return SemaAccess<SemaOverloadConvertTag>::applyUserConvToComparisonOperand(sema, operand, ics, paramType);
}
/// @endcond

compiler::parse::Expr* Sema::cloneDefaultArgExpr(compiler::parse::Expr* expr)
{
    if (expr == nullptr) {
        return nullptr;
    }
    compiler::parse::Expr* leaf = cloneLeafDefaultArg(tu_, expr);
    if (leaf != nullptr) {
        return leaf;
    }
    compiler::parse::UnaryExpr* ue = cloneTypedExpr<compiler::parse::UnaryExpr>(tu_, expr);
    if (ue != nullptr) {
        ue->operand = cloneDefaultArgExpr(ue->operand);
        return ue;
    }
    compiler::parse::BinaryExpr* be = cloneTypedExpr<compiler::parse::BinaryExpr>(tu_, expr);
    if (be != nullptr) {
        be->lhs = cloneDefaultArgExpr(be->lhs);
        be->rhs = cloneDefaultArgExpr(be->rhs);
        return be;
    }
    compiler::parse::CastExpr* ce = cloneTypedExpr<compiler::parse::CastExpr>(tu_, expr);
    if (ce != nullptr) {
        ce->expr = cloneDefaultArgExpr(ce->expr);
        return ce;
    }
    compiler::parse::CallExpr* call = cloneTypedExpr<compiler::parse::CallExpr>(tu_, expr);
    if (call != nullptr) {
        call->calleeExpr = cloneDefaultArgExpr(call->calleeExpr);
        for (compiler::parse::Expr*& a : call->args) {
            a = cloneDefaultArgExpr(a);
        }
        return call;
    }
    compiler::parse::InitListExpr* ile = cloneTypedExpr<compiler::parse::InitListExpr>(tu_, expr);
    if (ile != nullptr) {
        for (compiler::parse::Expr*& el : ile->elements) {
            el = cloneDefaultArgExpr(el);
        }
        return ile;
    }
    return expr;
}

bool Sema::applyDefaultArgsAndConversions(compiler::parse::CallExpr* call, const OverloadCandidate& winner)
{
    if ((call == nullptr) || (winner.decl == nullptr)) {
        return true;
    }
    const compiler::parse::FunctionDecl* decl = winner.decl;
    const size_t paramOffset                  = (!decl->params.empty() && decl->params[0].isExplicitObject) ? 1u : 0u;
    const size_t origArgs                     = call->args.size();
    for (size_t i = 0; (i < origArgs) && (i < winner.icsList.size()); ++i) {
        const compiler::parse::Type* paramT
            = ((i + paramOffset) < decl->params.size()) ? &decl->params[i + paramOffset].richType : nullptr;
        if (!SemaAccess<SemaOverloadConvertTag>::applySingleCallArgConversion(
                *this, call->args[i], paramT, winner.icsList[i])) {
            return false;
        }
    }
    for (size_t pIdx = origArgs + paramOffset; pIdx < decl->params.size(); ++pIdx) {
        if (decl->params[pIdx].defaultValue == nullptr) {
            break;
        }
        if (!SemaAccess<SemaOverloadConvertTag>::evaluateAndAppendDefaultArg(
                *this, call->args, decl, pIdx, call->location)) {
            return false;
        }
    }
    return true;
}

bool Sema::appendCtorDefaultArgs(std::vector<compiler::parse::Expr*>& args,
    const compiler::parse::FunctionDecl* ctorDecl, size_t providedCount, compiler::diag::SourceLocation callLoc)
{
    if ((ctorDecl == nullptr) || (providedCount >= ctorDecl->params.size())) {
        return true;
    }
    // [ISO/IEC 14882:2024 §11.3.6] Clone and analyse missing trailing default constructor arguments.
    for (size_t pIdx = providedCount; pIdx < ctorDecl->params.size(); ++pIdx) {
        if (ctorDecl->params[pIdx].defaultValue == nullptr) {
            break;
        }
        if (!SemaAccess<SemaOverloadConvertTag>::evaluateAndAppendDefaultArg(*this, args, ctorDecl, pIdx, callLoc)) {
            return false;
        }
    }
    return true;
}

bool Sema::materializeOperandConversion(compiler::parse::Expr*& operand, const compiler::parse::Type& paramType,
    bool isTemplateInstantiation, bool allowExplicit)
{
    if (operand == nullptr) {
        return true;
    }
    auto* il = dynamic_cast<compiler::parse::InitListExpr*>(operand);
    if ((il != nullptr) && isStdInitializerListType(paramType)) {
        return SemaAccess<SemaOverloadConvertTag>::materializeStdInitListElements(*this, il, paramType);
    }
    // [ISO/IEC 14882:2024 §12.2.2] Wrap operand with converting constructor or conversion function when required.
    const ImplicitConversionSequence ics
        = buildICS(operand, operand->richType, paramType, true, allowExplicit, isTemplateInstantiation);
    if ((ics.rank != ConversionRank::UserDefined) || (ics.userConvDecl == nullptr)) {
        return true;
    }
    if (ics.isUserConvCtor) {
        return SemaAccess<SemaOverloadConvertTag>::wrapWithConvertingCtor(*this, operand, paramType, ics, false);
    }
    return SemaAccess<SemaOverloadConvertTag>::wrapWithConversionOp(*this, operand, ics);
}

bool Sema::coerceAggregateElem(compiler::parse::Expr*& elem, const compiler::parse::Type& targetT)
{
    if (elem == nullptr) {
        return true;
    }
    compiler::parse::Type tgt = targetT;
    tgt.isConst               = false;
    tgt.canonicalType         = compiler::parse::QualType {};
    if (tgt.isArray() && !tgt.isPointer() && !tgt.isReference) {
        auto* subIl = dynamic_cast<compiler::parse::InitListExpr*>(elem);
        if (subIl != nullptr) {
            compiler::parse::Type subElemT = tgt;
            subElemT.arrayLength           = 0;
            subElemT.canonicalType         = compiler::parse::QualType {};
            for (compiler::parse::Expr*& se : subIl->elements) {
                if (!coerceAggregateElem(se, subElemT)) {
                    return false;
                }
            }
        }
        return true;
    }
    if ((tgt.base == compiler::parse::BaseTypeKind::Struct) && !tgt.isPointer() && !tgt.isReference) {
        return SemaAccess<SemaOverloadConvertTag>::coerceStructAggregateElem(*this, elem, tgt);
    }
    return true;
}

} // namespace compiler::sema
