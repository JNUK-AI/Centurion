/**
 * @file SemaOverloadCompare.cpp
 * @brief C++20/23 rewritten and synthesized binary comparison overload resolution.
 */
#include "SemaOverloadInternal.hpp"

#include <algorithm>
#include <string_view>

namespace compiler::sema {

/// @cond INTERNAL

/**
 * @brief Map BinaryOp comparison operator to C++ operator function name.
 * @param op Binary operator kind.
 * @return Operator function name such as "operator==", or empty string.
 */
std::string cmpOpName(compiler::parse::BinaryOp op)
{
    switch (op) {
    case compiler::parse::BinaryOp::Eq:
        return "operator==";
    case compiler::parse::BinaryOp::Ne:
        return "operator!=";
    case compiler::parse::BinaryOp::Lt:
        return "operator<";
    case compiler::parse::BinaryOp::Le:
        return "operator<=";
    case compiler::parse::BinaryOp::Gt:
        return "operator>";
    case compiler::parse::BinaryOp::Ge:
        return "operator>=";
    case compiler::parse::BinaryOp::Spaceship:
        return "operator<=>";
    default:
        return "";
    }
}
/// @endcond

/// @cond INTERNAL
namespace {

struct SemaOverloadCompareTag { };

/**
 * @brief RAII guard bounding recursive comparison operator template instantiation depth.
 */
class OpTmplDepthGuard final {
public:
    explicit OpTmplDepthGuard(int& depth)
        : depth_(depth)
    {
        ++depth_;
    }

    OpTmplDepthGuard(const OpTmplDepthGuard&)            = delete;
    OpTmplDepthGuard& operator=(const OpTmplDepthGuard&) = delete;
    OpTmplDepthGuard(OpTmplDepthGuard&&)                 = delete;
    OpTmplDepthGuard& operator=(OpTmplDepthGuard&&)      = delete;

    ~OpTmplDepthGuard() noexcept
    {
        --depth_;
    }

private:
    int& depth_;
};

/**
 * @brief Flip a relational operator for reversed C++20/23 operator<=> synthesis.
 * @param op Original relational operator.
 * @return Reversed relational operator against zero.
 */
compiler::parse::BinaryOp flipRelationalOp(compiler::parse::BinaryOp op)
{
    switch (op) {
    case compiler::parse::BinaryOp::Lt:
        return compiler::parse::BinaryOp::Gt;
    case compiler::parse::BinaryOp::Le:
        return compiler::parse::BinaryOp::Ge;
    case compiler::parse::BinaryOp::Gt:
        return compiler::parse::BinaryOp::Lt;
    case compiler::parse::BinaryOp::Ge:
        return compiler::parse::BinaryOp::Le;
    default:
        return op;
    }
}

/**
 * @brief Return the character length of an operator token prefix after "operator".
 * @param rest Substring beginning immediately after "operator".
 * @return Total length including "operator" prefix, or 8 when no angle operator matches.
 */
size_t operatorTokenLength(std::string_view rest)
{
    if (rest.starts_with("<=>") || rest.starts_with("<<=") || rest.starts_with(">>=")) {
        return 11u;
    }
    if (rest.starts_with("<<") || rest.starts_with(">>") || rest.starts_with("<=") || rest.starts_with(">=")
        || rest.starts_with("==") || rest.starts_with("!=")) {
        return 10u;
    }
    if (rest.starts_with("<") || rest.starts_with(">")) {
        return 9u;
    }
    return 8u;
}

/**
 * @brief Advance past overloaded operator angle brackets at depth zero.
 * @param full Full operator name string.
 * @param index Current character index pointing at '<'.
 * @param lastTopSep Index of last top-level '::' separator.
 * @return True when index was advanced past an operator token.
 */
bool skipOperatorAngleToken(const std::string& full, size_t& index, size_t lastTopSep)
{
    const size_t start          = (lastTopSep == std::string::npos) ? 0u : (lastTopSep + 2u);
    const std::string_view tail = std::string_view(full).substr(start);
    const size_t opLen          = tail.starts_with("operator") ? operatorTokenLength(tail.substr(8u)) : 8u;
    if ((opLen > 8u) && (index >= start + 8u) && (index < start + opLen)) {
        index = start + opLen - 1u;
        return true;
    }
    return false;
}

/**
 * @brief Return true when index sits on a top-level '::' scope separator.
 * @param full Qualified identifier string.
 * @param index Current character index.
 * @param angleDepth Active template angle-bracket nesting depth.
 * @return True when full[index..index+1] is "::" at angleDepth zero.
 */
bool isTopLevelScopeSep(const std::string& full, size_t index, int angleDepth)
{
    return (angleDepth == 0) && (full[index] == ':') && (full[index + 1] == ':');
}

/**
 * @brief Check whether a qualified or templated operator function name matches op.
 * @param full Full operator name string.
 * @param op Expected base operator name such as "operator==".
 * @return True when the leaf operator base equals op.
 */
bool isOperatorBase(const std::string& full, std::string_view op)
{
    int angleDepth    = 0;
    size_t lastTopSep = std::string::npos;
    for (size_t i = 0; i + 1 < full.size(); ++i) {
        if (isTopLevelScopeSep(full, i, angleDepth)) {
            lastTopSep = i;
            ++i;
            continue;
        }
        if (full[i] == '<') {
            if ((angleDepth == 0) && skipOperatorAngleToken(full, i, lastTopSep)) {
                continue;
            }
            ++angleDepth;
        } else if ((full[i] == '>') && (angleDepth > 0)) {
            --angleDepth;
        } else {
            // Other characters do not alter scope separator or angle nesting depth.
        }
    }
    const std::string_view leaf
        = (lastTopSep == std::string::npos) ? std::string_view(full) : std::string_view(full).substr(lastTopSep + 2u);
    return (leaf == op) || ((leaf.size() > op.size()) && leaf.starts_with(op) && (leaf[op.size()] == '<'));
}

} // namespace
/// @endcond

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaOverloadCompareTag> {
    static OverloadCandidate buildMemberCmpCandidate(
        Sema& sema, const CompareCandCtx& ctx, const std::string& curStruct, const Sema::FunctionSignature& sig)
    {
        OverloadCandidate c;
        c.decl                    = sig.decl;
        c.isMemberMethod          = sig.isMemberMethod;
        c.isConstMethod           = sig.isConstMethod;
        c.isTemplateInstantiation = sig.decl->isTemplateInstantiation;
        c.isRewritten             = ctx.isRewritten;
        c.isReversed              = ctx.isReversed;
        c.synthesizedCompareOp    = ctx.synthOp;
        c.resolvedKey             = curStruct + "::" + ctx.opName;
        const bool recConst       = ctx.effL.isConst || ctx.effL.isPointeeConst;
        if (c.isMemberMethod && recConst && !c.isConstMethod) {
            c.viable = false;
        }
        // [ISO/IEC 14882:2024 §12.2.2.3 / §12.2.4] Include implicit object parameter ICS in original (lhs, rhs)
        // order.
        compiler::parse::Type selfParam;
        selfParam.base           = compiler::parse::BaseTypeKind::Struct;
        selfParam.structName     = curStruct;
        selfParam.isReference    = true;
        selfParam.isConst        = c.isConstMethod;
        selfParam.isPointeeConst = c.isConstMethod;
        const ImplicitConversionSequence selfIcs
            = sema.buildICS(ctx.effLExpr, ctx.effL, selfParam, true, false, c.isTemplateInstantiation);
        const ImplicitConversionSequence rhsIcs
            = sema.buildICS(ctx.effRExpr, ctx.effR, sig.paramTypes[0], true, false, c.isTemplateInstantiation);
        if (ctx.isReversed) {
            c.icsList.push_back(rhsIcs);
            c.icsList.push_back(selfIcs);
        } else {
            c.icsList.push_back(selfIcs);
            c.icsList.push_back(rhsIcs);
        }
        return c;
    }

    static OverloadCandidate buildFreeCmpCandidate(
        Sema& sema, const CompareCandCtx& ctx, compiler::parse::FunctionDecl* fn)
    {
        OverloadCandidate c;
        c.decl                    = fn;
        c.isMemberMethod          = false;
        c.isTemplateInstantiation = fn->isTemplateInstantiation;
        c.isRewritten             = ctx.isRewritten;
        c.isReversed              = ctx.isReversed;
        c.synthesizedCompareOp    = ctx.synthOp;
        c.resolvedKey             = fn->qualifiedName.empty() ? ctx.opName : fn->qualifiedName;
        const ImplicitConversionSequence effLIcs
            = sema.buildICS(ctx.effLExpr, ctx.effL, fn->params[0].richType, true, false, c.isTemplateInstantiation);
        const ImplicitConversionSequence effRIcs
            = sema.buildICS(ctx.effRExpr, ctx.effR, fn->params[1].richType, true, false, c.isTemplateInstantiation);
        if (ctx.isReversed) {
            c.icsList.push_back(effRIcs);
            c.icsList.push_back(effLIcs);
        } else {
            c.icsList.push_back(effLIcs);
            c.icsList.push_back(effRIcs);
        }
        return c;
    }

    static void addMemberComparisonCandidates(Sema& sema, const CompareCandCtx& ctx)
    {
        if ((ctx.effL.base != compiler::parse::BaseTypeKind::Struct) || ctx.effL.isPointer()) {
            return;
        }
        std::queue<std::string> classQueue;
        std::unordered_set<std::string> visitedClasses;
        classQueue.push(ctx.effL.structName);
        visitedClasses.insert(ctx.effL.structName);
        while (!classQueue.empty()) {
            const std::string curStruct = classQueue.front();
            classQueue.pop();
            const decltype((sema.overloads_).end()) ovIt = sema.overloads_.find(curStruct + "::" + ctx.opName);
            if (ovIt != sema.overloads_.end()) {
                for (const Sema::FunctionSignature& sig : ovIt->second) {
                    if ((sig.decl != nullptr) && (sig.paramTypes.size() == 1u)) {
                        ctx.candidates.push_back(buildMemberCmpCandidate(sema, ctx, curStruct, sig));
                    }
                }
            }
            const decltype((sema.structs_).end()) sit = sema.structs_.find(curStruct);
            if ((sit == sema.structs_.end()) || (sit->second == nullptr)) {
                continue;
            }
            const compiler::parse::StructDecl* sd = sit->second;
            if (!sd->baseStructName.empty() && visitedClasses.insert(sd->baseStructName).second) {
                classQueue.push(sd->baseStructName);
            }
            for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
                if (!bs.baseName.empty() && visitedClasses.insert(bs.baseName).second) {
                    classQueue.push(bs.baseName);
                }
            }
        }
    }

    static bool hasMatchingCmpTemplate(
        const Sema& sema, const std::string& opName, const std::string& candKey, size_t arity)
    {
        for (const compiler::parse::TemplateDecl* td : sema.templates_) {
            if ((td == nullptr) || (td->templatedFunction == nullptr)) {
                continue;
            }
            if ((td->name != opName) && (td->qualifiedName != candKey)) {
                continue;
            }
            if ((candKey.find("::") != std::string::npos) && (td->qualifiedName != candKey)) {
                continue;
            }
            if (td->templatedFunction->params.size() == arity) {
                return true;
            }
        }
        return false;
    }

    static void instantiateFreeCmpTemplates(Sema& sema, const CompareCandCtx& ctx,
        std::vector<compiler::parse::FunctionDecl*>& freeDecls,
        std::unordered_set<const compiler::parse::FunctionDecl*>& seenFreeDecls)
    {
        std::unordered_set<std::string> assocNs;
        std::unordered_set<std::string> assocClasses;
        sema.scopeGraph_.collectAssociatedNamespacesAndClasses({ ctx.effL, ctx.effR }, sema.structs_,
            (sema.tu_ != nullptr) ? sema.tu_->typeSystem : nullptr, assocNs, assocClasses);
        std::vector<std::string> tmplKeys;
        std::unordered_set<std::string> seenKeys;
        if (seenKeys.insert(ctx.opName).second) {
            tmplKeys.push_back(ctx.opName);
        }
        for (const std::string& ns : assocNs) {
            const std::string nsKey = ns + "::" + ctx.opName;
            if (seenKeys.insert(nsKey).second) {
                tmplKeys.push_back(nsKey);
            }
        }
        for (const std::string& candKey : tmplKeys) {
            if (!hasMatchingCmpTemplate(sema, ctx.opName, candKey, 2u)) {
                continue;
            }
            std::string lookupKey = candKey;
            std::vector<compiler::parse::FunctionDecl*> tmplDecls;
            bool tmplAmbig = false;
            std::vector<compiler::parse::Expr*> callArgs { ctx.effLExpr, ctx.effRExpr };
            const size_t savedDiags = sema.diagnostics_.snapshot();
            const bool resolvedTmpl = sema.resolveFunctionTemplateCall(
                lookupKey, {}, callArgs, tmplDecls, tmplAmbig, ctx.binary->location, true);
            sema.diagnostics_.restore(savedDiags);
            if (!resolvedTmpl) {
                continue;
            }
            for (compiler::parse::FunctionDecl* tfn : tmplDecls) {
                if ((tfn != nullptr) && (tfn->params.size() == 2u) && seenFreeDecls.insert(tfn).second) {
                    freeDecls.push_back(tfn);
                }
            }
        }
    }

    static void instantiateMemberCmpTemplates(Sema& sema, const CompareCandCtx& ctx)
    {
        if ((ctx.effL.base != compiler::parse::BaseTypeKind::Struct) || ctx.effL.isPointer()) {
            return;
        }
        const std::string memKey = ctx.effL.structName + "::" + ctx.opName;
        if (!hasMatchingCmpTemplate(sema, ctx.opName, memKey, 1u)) {
            return;
        }
        std::string lookupKey = memKey;
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig = false;
        std::vector<compiler::parse::Expr*> callArgs { ctx.effRExpr };
        const size_t savedDiags = sema.diagnostics_.snapshot();
        const bool resolvedTmpl = sema.resolveFunctionTemplateCall(
            lookupKey, {}, callArgs, tmplDecls, tmplAmbig, ctx.binary->location, true);
        sema.diagnostics_.restore(savedDiags);
        if (!resolvedTmpl) {
            return;
        }
        const bool recConst = ctx.effL.isConst || ctx.effL.isPointeeConst;
        for (compiler::parse::FunctionDecl* tfn : tmplDecls) {
            if ((tfn == nullptr) || (tfn->params.size() != 1u)) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = tfn;
            c.isMemberMethod          = tfn->isMemberMethod;
            c.isConstMethod           = tfn->isConstMethod;
            c.isTemplateInstantiation = true;
            c.isRewritten             = ctx.isRewritten;
            c.isReversed              = ctx.isReversed;
            c.synthesizedCompareOp    = ctx.synthOp;
            c.resolvedKey             = memKey;
            if (c.isMemberMethod && recConst && !c.isConstMethod) {
                c.viable = false;
            }
            compiler::parse::Type selfParam;
            selfParam.base           = compiler::parse::BaseTypeKind::Struct;
            selfParam.structName     = ctx.effL.structName;
            selfParam.isReference    = true;
            selfParam.isConst        = c.isConstMethod;
            selfParam.isPointeeConst = c.isConstMethod;
            const ImplicitConversionSequence selfIcs
                = sema.buildICS(ctx.effLExpr, ctx.effL, selfParam, true, false, true);
            const ImplicitConversionSequence rhsIcs
                = sema.buildICS(ctx.effRExpr, ctx.effR, tfn->params[0].richType, true, false, true);
            if (ctx.isReversed) {
                c.icsList.push_back(rhsIcs);
                c.icsList.push_back(selfIcs);
            } else {
                c.icsList.push_back(selfIcs);
                c.icsList.push_back(rhsIcs);
            }
            ctx.candidates.push_back(std::move(c));
        }
    }

    static void addFreeComparisonCandidates(Sema& sema, const CompareCandCtx& ctx)
    {
        std::vector<compiler::parse::FunctionDecl*> freeDecls;
        sema.scopeGraph_.collectUnqualifiedFunctions(ctx.opName, sema.activeNamespaces_, sema.blockUsings_, freeDecls);
        sema.scopeGraph_.collectADLFunctions(ctx.opName, { ctx.effL, ctx.effR }, sema.structs_,
            (sema.tu_ != nullptr) ? sema.tu_->typeSystem : nullptr, freeDecls);
        std::unordered_set<const compiler::parse::FunctionDecl*> seenFreeDecls;
        for (compiler::parse::FunctionDecl* fn : freeDecls) {
            if (fn != nullptr) {
                seenFreeDecls.insert(fn);
            }
        }
        static thread_local int s_cmpOpTmplDepth = 0;
        if (s_cmpOpTmplDepth < 8) {
            const OpTmplDepthGuard depthGuard(s_cmpOpTmplDepth);
            instantiateFreeCmpTemplates(sema, ctx, freeDecls, seenFreeDecls);
            instantiateMemberCmpTemplates(sema, ctx);
        }
        for (compiler::parse::FunctionDecl* fn : freeDecls) {
            if ((fn != nullptr) && (fn->params.size() == 2u)) {
                ctx.candidates.push_back(buildFreeCmpCandidate(sema, ctx, fn));
            }
        }
    }

    /** @brief Check matching inequality declarations before the compiler reverses equality.
     * @satisfies REQ-CPP23-12-03-L05
     */
    static bool hasCorrespondingInequality(Sema& sema, const compiler::parse::FunctionDecl& eq)
    {
        // ISO/IEC 14882:2024 [over.match.oper] The inequality operator must correspond in the same scope.
        if (!eq.qualifiedName.ends_with("operator==")) {
            return false;
        }
        std::string key                          = eq.qualifiedName;
        key[key.size() - 2u]                     = '!';
        const decltype(sema.overloads_.end()) it = sema.overloads_.find(key);
        if (it == sema.overloads_.end()) {
            return false;
        }
        for (const Sema::FunctionSignature& sig : it->second) {
            if ((sig.decl == nullptr) || (sig.isConstMethod != eq.isConstMethod)
                || (sig.decl->refQualifier != eq.refQualifier) || (sig.decl->isVolatileMethod != eq.isVolatileMethod)) {
                continue;
            }
            if (std::equal(eq.params.begin(), eq.params.end(), sig.paramTypes.begin(), sig.paramTypes.end(),
                    [](const compiler::parse::ParamDecl& param, const compiler::parse::Type& type) {
                        return param.richType == type;
                    })) {
                return true;
            }
        }
        return false;
    }

    /** @brief Require a Boolean result when the compiler rewrites equality.
     * @satisfies REQ-CPP23-12-03-L05
     */
    static bool validRewrittenResult(const OverloadCandidate& candidate)
    {
        if (!candidate.isRewritten || (candidate.decl == nullptr)
            || !isOperatorBase(candidate.decl->name, "operator==")) {
            return true;
        }
        const compiler::parse::Type& result = candidate.decl->returnRichType;
        return (result.base == compiler::parse::BaseTypeKind::Bool) && !result.isReference && !result.isPointer();
    }

    static void addDirectCandidatesForOp(Sema& sema, const compiler::parse::BinaryExpr* binary,
        const std::string& opName, bool isRewritten, bool isReversed, compiler::parse::BinaryOp synthOp,
        std::vector<OverloadCandidate>& candidates)
    {
        std::vector<OverloadCandidate> localCands;
        const compiler::parse::Type& lhsT = binary->lhs->richType;
        const compiler::parse::Type& rhsT = binary->rhs->richType;
        CompareCandCtx ctx { binary, opName, isRewritten, isReversed, synthOp, isReversed ? rhsT : lhsT,
            isReversed ? lhsT : rhsT, isReversed ? binary->rhs : binary->lhs, isReversed ? binary->lhs : binary->rhs,
            localCands };
        addMemberComparisonCandidates(sema, ctx);
        addFreeComparisonCandidates(sema, ctx);
        for (OverloadCandidate& cand : localCands) {
            if (isRewritten && (opName == "operator==") && (cand.decl != nullptr)
                && hasCorrespondingInequality(sema, *cand.decl)) {
                continue;
            }
            candidates.push_back(std::move(cand));
        }
    }

    static bool applyComparisonOperandConversions(
        Sema& sema, compiler::parse::BinaryExpr* binary, const OverloadCandidate* winner)
    {
        if (winner->decl == nullptr) {
            return true;
        }
        if (winner->decl->isMemberMethod) {
            if ((winner->icsList.size() >= 2u) && !winner->decl->params.empty()) {
                if (winner->isReversed) {
                    return overloadApplyUserConvToComparisonOperand(
                        sema, binary->lhs, winner->icsList[0u], winner->decl->params[0].richType);
                }
                return overloadApplyUserConvToComparisonOperand(
                    sema, binary->rhs, winner->icsList[1u], winner->decl->params[0].richType);
            }
            return true;
        }
        if ((winner->icsList.size() >= 2u) && (winner->decl->params.size() >= 2u)) {
            if (winner->isReversed) {
                return overloadApplyUserConvToComparisonOperand(
                           sema, binary->rhs, winner->icsList[1u], winner->decl->params[0].richType)
                    && overloadApplyUserConvToComparisonOperand(
                        sema, binary->lhs, winner->icsList[0u], winner->decl->params[1].richType);
            }
            return overloadApplyUserConvToComparisonOperand(
                       sema, binary->lhs, winner->icsList[0u], winner->decl->params[0].richType)
                && overloadApplyUserConvToComparisonOperand(
                    sema, binary->rhs, winner->icsList[1u], winner->decl->params[1].richType);
        }
        return true;
    }

    static void collectComparisonCandidates(Sema& sema, const compiler::parse::BinaryExpr* binary,
        const std::string& directOpName, std::vector<OverloadCandidate>& candidates)
    {
        addDirectCandidatesForOp(sema, binary, directOpName, false, false, binary->op, candidates);
        switch (binary->op) {
        case compiler::parse::BinaryOp::Eq:
            addDirectCandidatesForOp(sema, binary, "operator==", true, true, compiler::parse::BinaryOp::Eq, candidates);
            break;
        case compiler::parse::BinaryOp::Ne:
            addDirectCandidatesForOp(
                sema, binary, "operator==", true, false, compiler::parse::BinaryOp::Ne, candidates);
            addDirectCandidatesForOp(sema, binary, "operator==", true, true, compiler::parse::BinaryOp::Ne, candidates);
            break;
        case compiler::parse::BinaryOp::Lt:
        case compiler::parse::BinaryOp::Le:
        case compiler::parse::BinaryOp::Gt:
        case compiler::parse::BinaryOp::Ge:
            addDirectCandidatesForOp(sema, binary, "operator<=>", true, false, binary->op, candidates);
            addDirectCandidatesForOp(sema, binary, "operator<=>", true, true, flipRelationalOp(binary->op), candidates);
            break;
        case compiler::parse::BinaryOp::Spaceship:
            addDirectCandidatesForOp(
                sema, binary, "operator<=>", true, true, compiler::parse::BinaryOp::Spaceship, candidates);
            break;
        default:
            break;
        }
    }

    static void applyResolvedComparisonResult(
        Sema& sema, compiler::parse::BinaryExpr* binary, const OverloadCandidate* winner)
    {
        binary->resolvedDecl           = winner->decl;
        binary->isRewrittenReversed    = winner->isReversed;
        binary->isRewrittenNegated     = ((binary->op == compiler::parse::BinaryOp::Ne) && (winner->decl != nullptr)
            && isOperatorBase(winner->decl->name, "operator=="));
        binary->usesSynthesizedCompare = ((binary->op != compiler::parse::BinaryOp::Spaceship)
            && (winner->decl != nullptr) && isOperatorBase(winner->decl->name, "operator<=>"));
        binary->synthesizedCompareOp   = winner->synthesizedCompareOp;
        binary->synthesizedRelDecl     = nullptr;
        if (binary->usesSynthesizedCompare && (winner->decl != nullptr)) {
            overloadFinalizeSynthesizedComparison(sema, binary, winner);
        } else if (binary->isRewrittenNegated) {
            binary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            binary->inferredType = compiler::parse::TypeKind::Bool;
        } else {
            binary->richType     = winner->decl->returnRichType;
            binary->inferredType = binary->richType.toTypeKind();
        }
    }
};
/// @endcond

int Sema::resolveBinaryComparison(compiler::parse::BinaryExpr* binary)
{
    if (binary == nullptr) {
        return 0;
    }
    const bool hasUserOperand
        = isUserDefinedValueType(binary->lhs->richType) || isUserDefinedValueType(binary->rhs->richType);
    const std::string directOpName = cmpOpName(binary->op);
    if (!hasUserOperand || directOpName.empty()) {
        return 0;
    }
    std::vector<OverloadCandidate> candidates;
    SemaAccess<SemaOverloadCompareTag>::collectComparisonCandidates(*this, binary, directOpName, candidates);
    if (candidates.empty()) {
        return 0;
    }
    bool ambiguous                  = false;
    const OverloadCandidate* winner = resolveOverloadCandidates(candidates, false, binary->location, ambiguous);
    if (ambiguous) {
        return -1;
    }
    if (winner == nullptr) {
        return 0;
    }
    if (!SemaAccess<SemaOverloadCompareTag>::validRewrittenResult(*winner)) {
        diagnostics_.emitError(
            compiler::diag::DiagnosticId::TypeMismatch, binary->location, "rewritten equality requires bool");
        return -1;
    }
    if (!SemaAccess<SemaOverloadCompareTag>::applyComparisonOperandConversions(*this, binary, winner)) {
        return -1;
    }
    SemaAccess<SemaOverloadCompareTag>::applyResolvedComparisonResult(*this, binary, winner);
    return 1;
}

} // namespace compiler::sema
