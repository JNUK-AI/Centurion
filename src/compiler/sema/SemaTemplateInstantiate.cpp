/**
 * @file SemaTemplateInstantiate.cpp
 * @brief Concrete class/function/member instantiation entry points.
 */
#include "SemaTemplateInstantiateInternal.hpp"

#include <charconv>

namespace compiler::sema {

using compiler::sema::detail::bindTemplateParams;
using compiler::sema::detail::cloneExpr;
using compiler::sema::detail::cloneStmt;
using compiler::sema::detail::expandFunctionParams;
using compiler::sema::detail::substituteType;
using detail::buildInstKey;
using detail::copyFunctionFlags;
using detail::copyInstantiationMetadata;
using detail::DepthGuardU32;
using detail::hasDependentTemplateArg;
using detail::Phase1Context;
using detail::Phase1WorkItem;
using detail::populateInstTemplateArgs;
using detail::SelectedClassTemplate;
using detail::TemplateBindings;

/// @cond INTERNAL

namespace detail {
struct InstCoreLocalTag { };
} // namespace detail

template <> struct SemaAccess<detail::InstCoreLocalTag> {

    /** @brief Enqueue if, while, and for children so init statements run before conditions and bodies. */
    static bool processPhase1BranchStmt(const compiler::parse::Stmt* st, std::vector<Phase1WorkItem>& stack)
    {
        const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(st);
        if (ifs != nullptr) {
            stack.push_back(Phase1WorkItem { .stmt = ifs->elseBranch, .expr = nullptr });
            stack.push_back(Phase1WorkItem { .stmt = ifs->thenBranch, .expr = nullptr });
            stack.push_back(Phase1WorkItem { .stmt = nullptr, .expr = ifs->condition });
            stack.push_back(Phase1WorkItem { .stmt = ifs->init, .expr = nullptr });
            return true;
        }
        const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(st);
        if (ws != nullptr) {
            stack.push_back(Phase1WorkItem { .stmt = ws->body, .expr = nullptr });
            stack.push_back(Phase1WorkItem { .stmt = nullptr, .expr = ws->condition });
            return true;
        }
        const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(st);
        if (fs != nullptr) {
            stack.push_back(Phase1WorkItem { .stmt = fs->body, .expr = nullptr });
            stack.push_back(Phase1WorkItem { .stmt = nullptr, .expr = fs->increment });
            stack.push_back(Phase1WorkItem { .stmt = nullptr, .expr = fs->condition });
            stack.push_back(Phase1WorkItem { .stmt = fs->init, .expr = nullptr });
            return true;
        }
        return true;
    }

    /** @brief Check concrete parameters and return type after substitution.
     * @satisfies REQ-CPP23-13.7-01-L05
     */
    static bool matchesFunctionType(Sema& self, const compiler::parse::TemplateDecl& primary,
        const compiler::parse::TemplateDecl& spec, const TemplateBindings& bindings)
    {
        const compiler::parse::FunctionDecl& pattern  = *primary.templatedFunction;
        const compiler::parse::FunctionDecl& concrete = *spec.templatedFunction;
        const auto substitute                         = [&](const compiler::parse::Type& type) {
            return self.resolveType(substituteType(type, bindings.types, &bindings.packs, &bindings.vals, self.tu_),
                                        primary.scopeNamespaces);
        };
        if ((pattern.params.size() != concrete.params.size()) || (pattern.isVariadic != concrete.isVariadic)
            || (substitute(pattern.returnRichType)
                != self.resolveType(concrete.returnRichType, spec.scopeNamespaces))) {
            return false;
        }
        for (size_t i = 0; i < pattern.params.size(); ++i) {
            if (substitute(pattern.params[i].richType)
                != self.resolveType(concrete.params[i].richType, spec.scopeNamespaces)) {
                return false;
            }
        }
        return true;
    }

    /** @brief Bind an explicit argument list against a primary function template.
     * @satisfies REQ-CPP23-13.7-01-L05
     */
    static bool bindSpecialisation(
        Sema& self, const compiler::parse::TemplateDecl& primary, const compiler::parse::TemplateDecl& spec)
    {
        if ((primary.templatedFunction == nullptr) || primary.isExplicitSpecialization
            || (primary.qualifiedName != spec.qualifiedName)
            || (primary.params.size() != spec.specializationArgs.size())) {
            return false;
        }
        TemplateBindings bindings;
        std::vector<compiler::parse::Type> args = spec.specializationArgs;
        for (size_t i = 0; i < args.size(); ++i) {
            args[i]       = self.resolveType(args[i], spec.scopeNamespaces);
            int64_t value = 0;
            if (primary.params[i].isTypeParam == detail::tryParseNonTypeInt(args[i].structName, value)) {
                return false;
            }
            detail::bindSingleTemplateArg(primary.params[i], args[i], bindings.types, bindings.vals);
        }
        if (!matchesFunctionType(self, primary, spec, bindings)) {
            return false;
        }
        compiler::parse::FunctionDecl* fn     = spec.templatedFunction;
        const compiler::parse::TypeSystem* ts = (self.tu_ != nullptr) ? self.tu_->typeSystem : nullptr;
        fn->qualifiedName                     = buildInstKey(primary.qualifiedName, args, ts);
        fn->name                              = fn->qualifiedName;
        copyInstantiationMetadata(&primary, primary.templatedFunction, fn);
        populateInstTemplateArgs(&primary, bindings, fn, true);
        self.tu_->functions.push_back(fn);
        return true;
    }

    /** @brief Match each explicit function specialisation to an earlier primary.
     * @satisfies REQ-CPP23-13.7-01-L05
     */
    static bool collectFunctionSpecialisations(Sema& self)
    {
        // ISO/IEC 14882:2024 [temp.expl.spec]. Reuse normal registration to detect duplicate definitions.
        const std::vector<compiler::parse::TemplateDecl*>& declarations = self.tu_->templates;
        for (size_t i = 0; i < declarations.size(); ++i) {
            const compiler::parse::TemplateDecl* spec = declarations[i];
            if ((spec->templatedFunction == nullptr) || spec->specializationArgs.empty()) {
                continue;
            }
            bool matched = false;
            for (size_t j = 0; j < i; ++j) {
                if (bindSpecialisation(self, *declarations[j], *spec)) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::DeductionFailure, spec->location, spec->name);
                return false;
            }
        }
        return true;
    }

    /** @brief Populate and register an instantiated free function template specialization. */
    static std::string buildConcreteFuncInst(Sema& self, compiler::parse::TemplateDecl* chosen,
        const std::vector<compiler::parse::Type>& args, const std::string& instKey)
    {
        std::vector<std::string> typeLookupNs = chosen->scopeNamespaces;
        if ((chosen->templatedFunction != nullptr) && !chosen->templatedFunction->ownerStruct.empty()
            && (std::find(typeLookupNs.begin(), typeLookupNs.end(), chosen->templatedFunction->ownerStruct)
                == typeLookupNs.end())) {
            typeLookupNs.push_back(chosen->templatedFunction->ownerStruct);
        }
        TemplateBindings bindings;
        std::vector<compiler::parse::Type> boundArgs = args;
        auto valEval
            = [&](compiler::parse::Expr* defExpr, const std::unordered_map<std::string, compiler::parse::Type>&,
                  const std::unordered_map<std::string, int64_t>& vals,
                  int64_t& outV) -> bool { return detail::callEvalConst(self, defExpr, outV, &vals, &typeLookupNs); };
        if (!bindTemplateParams(
                chosen->params, boundArgs, bindings.types, bindings.vals, bindings.packs, false,
                [&](const compiler::parse::Type& defT) { return detail::callResolveType(self, defT, typeLookupNs); },
                valEval, self.tu_)) {
            return "";
        }
        return emitConcreteFuncInst(self, chosen, bindings, typeLookupNs, instKey);
    }

    /** @brief Emit and register a concrete instantiated FunctionDecl once bindings are prepared. */
    static std::string emitConcreteFuncInst(Sema& self, compiler::parse::TemplateDecl* chosen,
        detail::TemplateBindings& bindings, const std::vector<std::string>& typeLookupNs, const std::string& instKey)
    {
        const compiler::parse::FunctionDecl* tmplFn = chosen->templatedFunction;
        std::vector<compiler::parse::ParamDecl> expandedParams;
        std::vector<compiler::parse::Type> expectedParams;
        expandFunctionParams(
            tmplFn->params, bindings.types, bindings.packs, expandedParams, expectedParams,
            [&](const compiler::parse::Type& t) { return detail::callResolveType(self, t, typeLookupNs); },
            &bindings.vals, self.tu_);
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(instKey);
        if (ovIt != self.overloads_.end()) {
            for (const Sema::FunctionSignature& existing : ovIt->second) {
                if (existing.paramTypes == expectedParams) {
                    return instKey;
                }
            }
        }
        auto fnOwned                      = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* cf = fnOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(fnOwned));
        cf->location        = tmplFn->location;
        cf->name            = instKey;
        cf->qualifiedName   = instKey;
        cf->scopeNamespaces = chosen->scopeNamespaces;
        cf->returnRichType  = self.resolveType(
            substituteType(tmplFn->returnRichType, bindings.types, &bindings.packs, &bindings.vals, self.tu_),
            typeLookupNs);
        cf->returnType = cf->returnRichType.toTypeKind();
        copyFunctionFlags(tmplFn, cf);
        copyInstantiationMetadata(chosen, tmplFn, cf);
        populateInstTemplateArgs(chosen, bindings, cf, true);
        cf->params = std::move(expandedParams);
        for (compiler::parse::ParamDecl& cp : cf->params) {
            if (cp.defaultValue != nullptr) {
                cp.defaultValue = cloneExpr(cp.defaultValue, bindings.types, bindings.vals, self.tu_, &bindings.packs);
            }
        }
        cf->body = dynamic_cast<compiler::parse::CompoundStmt*>(
            cloneStmt(tmplFn->body, bindings.types, bindings.vals, self.tu_, &bindings.packs));
        detail::rewriteLocalStructsIter(self, cf->body, bindings);
        registerFreeFuncInst(self, cf, std::move(expectedParams), instKey);
        return instKey;
    }

    /** @brief Register a concrete instantiated free function into overload and function maps. */
    static void registerFreeFuncInst(Sema& self, compiler::parse::FunctionDecl* cf,
        std::vector<compiler::parse::Type> expectedParams, const std::string& instKey)
    {
        Sema::FunctionSignature fnSig {};
        fnSig.returnType     = cf->returnRichType;
        fnSig.paramTypes     = std::move(expectedParams);
        fnSig.linkage        = cf->linkage;
        fnSig.hasBody        = !cf->isDeclarationOnly;
        fnSig.isConstexpr    = cf->isConstexpr || cf->isConsteval;
        fnSig.isMemberMethod = false;
        fnSig.decl           = cf;
        fnSig.isConstMethod  = false;
        self.overloads_[instKey].push_back(fnSig);
        self.functions_[instKey] = std::move(fnSig);
        self.tu_->functions.push_back(cf);
    }

    /** @brief Validate selected class template constraints and dispatch cached/alias/concrete build. */
    static std::string materializeSelectedClass(Sema& self, const detail::SelectedClassTemplate& sel)
    {
        if (sel.chosen == nullptr) {
            return "";
        }
        if (sel.chosen->requiresClause != nullptr) {
            if (hasDependentTemplateArg(sel.args)) {
                return "";
            }
            if (!self.satisfiesConstraint(sel.chosen->requiresClause, sel.bindings.types, sel.bindings.vals)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::ConstraintNotSatisfied, sel.chosen->location,
                    sel.chosen->qualifiedName);
                return "";
            }
        }
        const compiler::parse::TypeSystem* ts = (self.tu_ != nullptr) ? self.tu_->typeSystem : nullptr;
        const std::string instKey             = buildInstKey(sel.chosen->qualifiedName, sel.args, ts);
        if (self.aliases_.contains(instKey)) {
            return instKey;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(instKey);
        if ((sit != self.structs_.end()) && (sit->second != nullptr)
            && (!sit->second->isForwardDecl
                || ((sel.chosen->templatedStruct != nullptr) && sel.chosen->templatedStruct->isForwardDecl))) {
            return instKey;
        }
        if (sel.chosen->templatedAlias != nullptr) {
            return detail::instantiateAliasTemplate(self, sel, instKey);
        }
        return detail::buildConcreteClassInst(self, sel, instKey);
    }

    /** @brief Populate and register a concrete member function template instantiation. */
    static std::string emitMemberTemplateInst(Sema& self, compiler::parse::TemplateDecl* td,
        const detail::TemplateBindings& bindings, const std::string& receiverStruct, const std::string& instKey)
    {
        const compiler::parse::FunctionDecl* tmplFn = td->templatedFunction;
        auto fnOwned                                = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* cf           = fnOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(fnOwned));
        cf->location        = tmplFn->location;
        cf->name            = instKey;
        cf->qualifiedName   = instKey;
        cf->isMemberMethod  = true;
        cf->ownerStruct     = receiverStruct;
        cf->scopeNamespaces = td->scopeNamespaces;
        cf->returnRichType  = self.resolveType(
            substituteType(tmplFn->returnRichType, bindings.types, nullptr, &bindings.vals, self.tu_),
            td->scopeNamespaces);
        cf->returnType = cf->returnRichType.toTypeKind();
        copyFunctionFlags(tmplFn, cf);
        copyInstantiationMetadata(td, tmplFn, cf);
        populateInstTemplateArgs(td, bindings, cf, false);
        std::vector<compiler::parse::Type> pTypes;
        for (const compiler::parse::ParamDecl& p : tmplFn->params) {
            compiler::parse::ParamDecl cp = p;
            cp.richType                   = self.resolveType(
                substituteType(p.richType, bindings.types, nullptr, &bindings.vals, self.tu_), td->scopeNamespaces);
            cp.type = cp.richType.toTypeKind();
            pTypes.push_back(cp.richType);
            cf->params.push_back(std::move(cp));
        }
        cf->body = dynamic_cast<compiler::parse::CompoundStmt*>(
            cloneStmt(tmplFn->body, bindings.types, bindings.vals, self.tu_));
        Sema::FunctionSignature memSig {};
        memSig.returnType     = cf->returnRichType;
        memSig.paramTypes     = std::move(pTypes);
        memSig.linkage        = cf->linkage;
        memSig.hasBody        = !cf->isDeclarationOnly;
        memSig.isConstexpr    = cf->isConstexpr || cf->isConsteval;
        memSig.isMemberMethod = true;
        memSig.ownerStruct    = receiverStruct;
        memSig.decl           = cf;
        memSig.isConstMethod  = cf->isConstMethod;
        self.overloads_[instKey].push_back(memSig);
        self.functions_[instKey] = std::move(memSig);
        self.tu_->functions.push_back(cf);
        return instKey;
    }
};

namespace detail {

bool processPhase1BranchStmt(const compiler::parse::Stmt* st, std::vector<Phase1WorkItem>& stack)
{
    return SemaAccess<InstCoreLocalTag>::processPhase1BranchStmt(st, stack);
}

} // namespace detail

/// @endcond

bool Sema::isClassTemplateName(const std::string& name, const std::vector<std::string>& scopeNamespaces) const
{
    if (name.empty()) {
        return false;
    }
    return detail::isClassTemplateNameIter(*this, name, scopeNamespaces);
}

compiler::parse::TemplateDecl* selectVarTemplateSpec(Sema& self, compiler::parse::TemplateDecl* primary,
    const std::vector<compiler::parse::Type>& resolvedArgs,
    std::unordered_map<std::string, compiler::parse::Type>& specBindings, bool& usedSpecBindings)
{
    compiler::parse::TemplateDecl* chosen = detail::matchVarExplicitSpec(self, primary, resolvedArgs);
    usedSpecBindings                      = (chosen != nullptr);
    if (!usedSpecBindings) {
        chosen           = detail::matchVarPartialSpec(self, primary, resolvedArgs, specBindings);
        usedSpecBindings = (chosen != nullptr);
    }
    return (chosen != nullptr) ? chosen : primary;
}

bool Sema::instantiateVarTemplate(compiler::parse::QualifiedRefExpr* qref, const std::string& fullName)
{
    if ((qref == nullptr) || (!qref->hasTemplateArgs && qref->templateArgs.empty())) {
        return false;
    }
    std::vector<compiler::parse::Type> resolvedArgs = qref->templateArgs;
    for (compiler::parse::Type& a : resolvedArgs) {
        if ((a.base != compiler::parse::BaseTypeKind::TemplateParam) || (a.nonTypeExpr != nullptr)) {
            a = resolveType(a, activeNamespaces_);
        }
    }
    const std::vector<std::string> varCandidates = detail::buildVarTemplateCandidates(*this, fullName);
    compiler::parse::TemplateDecl* matchedVarTmpl
        = detail::findMatchingVarTemplate(*this, varCandidates, resolvedArgs.size());
    if (matchedVarTmpl == nullptr) {
        return false;
    }
    detail::padVarTemplateDefaults(*this, matchedVarTmpl, resolvedArgs);

    // [ISO/IEC 14882:2024 §13.7.6] Select matching explicit or partial variable template specialisation.
    std::unordered_map<std::string, compiler::parse::Type> specTypeBindings;
    bool usedSpecBindings = false;
    compiler::parse::TemplateDecl* chosenVarTmpl
        = selectVarTemplateSpec(*this, matchedVarTmpl, resolvedArgs, specTypeBindings, usedSpecBindings);

    const compiler::parse::TypeSystem* ts = (tu_ != nullptr) ? tu_->typeSystem : nullptr;
    const std::string instKey             = buildInstKey(matchedVarTmpl->qualifiedName, resolvedArgs, ts);
    if (!constants_.contains(instKey)) {
        detail::evaluateVarTemplateConstant(
            *this, chosenVarTmpl, resolvedArgs, instKey, std::move(specTypeBindings), usedSpecBindings);
    }
    qref->resolvedQualifiedName = instKey;
    qref->richType              = resolveType(chosenVarTmpl->templatedVar->type, chosenVarTmpl->scopeNamespaces);
    qref->inferredType          = qref->richType.toTypeKind();
    const decltype((constants_).end()) cvIt = constants_.find(instKey);
    if (cvIt != constants_.end()) {
        qref->hasConstValue = true;
        qref->constValue    = cvIt->second;
    }
    return true;
}

std::string Sema::instantiateStructTemplate(const std::string& tmplName,
    const std::vector<compiler::parse::Type>& rawArgs, const std::vector<std::string>& scopeNamespaces)
{
    if (templateInstantiationDepth_ >= compiler::diag::TranslationLimits::kMaxTemplateInstantiationDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum recursive class template instantiation depth.
        diagnostics_.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "translation limit exceeded: template instantiation depth");
        return "";
    }
    const DepthGuardU32 instDepthGuard(templateInstantiationDepth_);
    SelectedClassTemplate sel {};
    if (!detail::resolveClassTemplateArgs(*this, rawArgs, scopeNamespaces, sel.args)) {
        return "";
    }
    const std::vector<std::string> nameCandidates = detail::buildNameCandidates(*this, tmplName, scopeNamespaces, true);
    const compiler::parse::TemplateDecl* primaryTd = detail::findPrimaryClassTemplate(*this, nameCandidates);
    detail::padPrimaryClassArgs(*this, primaryTd, sel.args);
    detail::matchExplicitClassSpec(*this, nameCandidates, primaryTd, sel);
    if ((sel.chosen == nullptr) && !detail::selectPartialClassSpec(*this, nameCandidates, primaryTd, tmplName, sel)) {
        return "";
    }
    if (sel.chosen == nullptr) {
        detail::selectPrimaryClassFallback(*this, nameCandidates, sel);
    }
    return SemaAccess<detail::InstCoreLocalTag>::materializeSelectedClass(*this, sel);
}

namespace detail {
/// @brief Match explicit functions before registering ordinary overloads.
/// @param self Semantic analysis state.
/// @return True if each specialisation matches a primary template.
/// @satisfies REQ-CPP23-13.7-01-L05
bool collectFunctionSpecialisations(Sema& self)
{
    return SemaAccess<InstCoreLocalTag>::collectFunctionSpecialisations(self);
}
} // namespace detail

std::string Sema::instantiateFunctionTemplate(const std::string& tmplName,
    const std::vector<compiler::parse::Type>& rawArgs, const std::vector<std::string>& scopeNamespaces,
    size_t expectedArgCount)
{
    if (templateInstantiationDepth_ >= compiler::diag::TranslationLimits::kMaxTemplateInstantiationDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum recursive function template instantiation depth.
        diagnostics_.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "translation limit exceeded: template instantiation depth");
        return "";
    }
    const DepthGuardU32 fnInstDepthGuard(templateInstantiationDepth_);
    std::vector<compiler::parse::Type> args = rawArgs;
    for (compiler::parse::Type& a : args) {
        a = resolveType(a, scopeNamespaces);
    }
    const std::vector<std::string> nameCandidates
        = detail::buildNameCandidates(*this, tmplName, scopeNamespaces, false);
    const std::vector<compiler::parse::TemplateDecl*> candidates
        = detail::collectFuncTemplateCandidates(*this, nameCandidates, args.size(), expectedArgCount);
    if (candidates.empty()) {
        return "";
    }
    const std::vector<compiler::parse::TemplateDecl*> passing
        = detail::filterSatisfiedFuncCandidates(*this, candidates, args);
    if (passing.empty()) {
        diagnostics_.emitError(compiler::diag::DiagnosticId::ConstraintNotSatisfied, candidates[0]->location, tmplName);
        return "";
    }
    compiler::parse::TemplateDecl* chosen = detail::selectBestFuncCandidate(*this, passing, tmplName);
    if (chosen == nullptr) {
        return "";
    }
    const compiler::parse::TypeSystem* ts = (tu_ != nullptr) ? tu_->typeSystem : nullptr;
    const std::string instKey             = buildInstKey(chosen->qualifiedName, args, ts);
    return SemaAccess<detail::InstCoreLocalTag>::buildConcreteFuncInst(*this, chosen, args, instKey);
}

bool Sema::checkTemplateDefinitionPhase1(compiler::parse::TemplateDecl* tmpl)
{
    if ((tmpl == nullptr) || (tmpl->templatedFunction == nullptr) || (tmpl->templatedFunction->body == nullptr)) {
        return true;
    }
    // [ISO/IEC 14882:2024 §13.8.3] Check non-dependent names at template definition point.
    Phase1Context ctx {};
    ctx.tmpl = tmpl;
    detail::seedPhase1Context(*this, ctx);
    return detail::checkPhase1Stmt(*this, ctx, tmpl->templatedFunction->body);
}

namespace {

void parseEnclosingNttpTokens(const compiler::parse::TemplateDecl* ctd, const std::string& argText,
    std::unordered_map<std::string, int64_t>& outVals)
{
    size_t pIdx = 0u;
    size_t pos  = 0u;
    while ((pos < argText.size()) && (pIdx < ctd->params.size())) {
        const size_t comma = argText.find(',', pos);
        std::string tok    = (comma == std::string::npos) ? argText.substr(pos) : argText.substr(pos, comma - pos);
        while (!tok.empty() && (tok.front() == ' ')) {
            tok.erase(tok.begin());
        }
        if (!ctd->params[pIdx].isTypeParam && !tok.empty()) {
            int64_t parsedVal                  = 0;
            const std::from_chars_result fcRes = std::from_chars(tok.data(), tok.data() + tok.size(), parsedVal);
            if (fcRes.ec == std::errc {}) {
                outVals[ctd->params[pIdx].name] = parsedVal;
            }
        }
        ++pIdx;
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1u;
    }
}

void extractEnclosingClassNttpBindings(const std::vector<compiler::parse::TemplateDecl*>& templates,
    const std::string& receiverStruct, std::unordered_map<std::string, int64_t>& outVals)
{
    // @satisfies REQ-CPP23-13.8-02-L04
    const size_t lAngle = receiverStruct.find('<');
    if ((lAngle == std::string::npos) || (receiverStruct.back() != '>')) {
        return;
    }
    const std::string primaryQual = receiverStruct.substr(0u, lAngle);
    for (const compiler::parse::TemplateDecl* ctd : templates) {
        if ((ctd != nullptr) && (ctd->templatedStruct != nullptr) && !ctd->isPartialSpecialization
            && !ctd->isExplicitSpecialization && (ctd->qualifiedName == primaryQual)) {
            const std::string argText = receiverStruct.substr(lAngle + 1u, receiverStruct.size() - lAngle - 2u);
            parseEnclosingNttpTokens(ctd, argText, outVals);
            return;
        }
    }
}

} // namespace

std::string Sema::instantiateMemberTemplate(compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& explicitArgs, const std::string& receiverStruct, bool isConstReceiver)
{
    if ((td == nullptr) || (td->templatedFunction == nullptr)) {
        return "";
    }
    compiler::parse::Type selfType {};
    selfType.base       = compiler::parse::BaseTypeKind::Struct;
    selfType.structName = receiverStruct;
    selfType.isConst    = isConstReceiver;

    std::vector<compiler::parse::Type> args;
    args.push_back(selfType);
    for (const compiler::parse::Type& a : explicitArgs) {
        args.push_back(resolveType(a, td->scopeNamespaces));
    }
    while (args.size() < td->params.size()) {
        args.push_back(selfType);
    }
    TemplateBindings bindings;
    extractEnclosingClassNttpBindings(templates_, receiverStruct, bindings.vals);
    for (size_t i = 0u; (i < td->params.size()) && (i < args.size()); ++i) {
        bindings.types[td->params[i].name] = args[i];
    }
    if ((td->requiresClause != nullptr) && !satisfiesConstraint(td->requiresClause, bindings.types, bindings.vals)) {
        diagnostics_.emitError(compiler::diag::DiagnosticId::ConstraintNotSatisfied, td->location, td->qualifiedName);
        return "";
    }
    const compiler::parse::TypeSystem* ts = (tu_ != nullptr) ? tu_->typeSystem : nullptr;
    const std::string instKey             = buildInstKey(td->qualifiedName, args, ts);
    if (functions_.contains(instKey)) {
        return instKey;
    }
    return SemaAccess<detail::InstCoreLocalTag>::emitMemberTemplateInst(*this, td, bindings, receiverStruct, instKey);
}

} // namespace compiler::sema
