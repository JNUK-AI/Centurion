/**
 * @file SemaTemplateInstantiateLookup.cpp
 * @brief Variable and class template lookup, explicit/partial specialisation matching.
 */
#include "SemaTemplateInstantiateInternal.hpp"

namespace compiler::sema {

using compiler::sema::detail::bindTemplateParams;
using compiler::sema::detail::cloneExpr;
using compiler::sema::detail::hasDependentFailure;
using compiler::sema::detail::matchPatternType;
using compiler::sema::detail::PackBindings;
using compiler::sema::detail::parseNonTypeInt;
using compiler::sema::detail::sameTemplateArgOrValue;
using compiler::sema::detail::SFINAEGuard;
using compiler::sema::detail::substituteType;
using detail::appendNamespacePrefixes;
using detail::DepthGuardInt;
using detail::extractNonTypeBindings;
using detail::isUnboundTemplateArg;
using detail::matchesVarTmplArity;
using detail::PartialSpecCandidate;
using detail::SelectedClassTemplate;
using detail::TemplateBindings;

/// @cond INTERNAL

namespace detail {
struct InstLookupLocalTag { };
} // namespace detail

template <> struct SemaAccess<detail::InstLookupLocalTag> {

    static bool callEvalConst(Sema& self, compiler::parse::Expr* expr, int64_t& outVal,
        const std::unordered_map<std::string, int64_t>* vals, const std::vector<std::string>* scopeNs = nullptr)
    {
        if (expr == nullptr) {
            return false;
        }
        // @satisfies REQ-CPP23-13.8-02-L03
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        if ((scopeNs != nullptr) && !scopeNs->empty()) {
            self.activeNamespaces_ = *scopeNs;
        }
        bool ok = self.evalConstExpr(expr, outVal, vals);
        if (!ok && (self.tu_ != nullptr)) {
            SFINAEGuard sfinae(self.diagnostics_);
            const std::unordered_map<std::string, compiler::parse::Type> emptyTypes;
            const std::unordered_map<std::string, int64_t> emptyVals;
            compiler::parse::Expr* cloned
                = cloneExpr(expr, emptyTypes, (vals != nullptr) ? *vals : emptyVals, self.tu_);
            if ((cloned != nullptr) && self.analyzeExpr(cloned)) {
                ok = self.evalConstExpr(cloned, outVal, vals);
            }
        }
        self.activeNamespaces_ = savedNs;
        return ok;
    }

    static compiler::parse::Type callResolveType(
        Sema& self, const compiler::parse::Type& t, const std::vector<std::string>& ns)
    {
        return self.resolveType(t, ns);
    }

    /** @brief Collect ScopeGraph and namespace-prefix lookup candidates for a template name. */
    static std::vector<std::string> buildNameCandidates(const Sema& self, const std::string& tmplName,
        const std::vector<std::string>& scopeNamespaces, bool prependScopeGraph)
    {
        std::vector<std::string> nameCandidates;
        auto pushUnique = [&](const std::string& name, bool toFront) {
            if (!name.empty()
                && (std::find(nameCandidates.begin(), nameCandidates.end(), name) == nameCandidates.end())) {
                if (toFront) {
                    nameCandidates.insert(nameCandidates.begin(), name);
                } else {
                    nameCandidates.push_back(name);
                }
            }
        };
        std::string sgFn;
        if (self.scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, self.blockUsings_, sgFn)) {
            pushUnique(sgFn, false);
        }
        std::string sgTy;
        if (self.scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, self.blockUsings_, sgTy)) {
            pushUnique(sgTy, false);
        }
        appendNamespacePrefixes(tmplName, scopeNamespaces, nameCandidates);
        if (prependScopeGraph) {
            pushUnique(sgTy, true);
            pushUnique(sgFn, true);
        }
        return nameCandidates;
    }

    /** @brief Check whether a template declaration matches a class or alias template candidate. */
    static bool matchesClassOrAliasCandidate(const compiler::parse::TemplateDecl* td, const std::string& cand,
        std::vector<std::pair<std::string, int>>& work, int depth)
    {
        if ((td == nullptr) || td->isPartialSpecialization || td->isExplicitSpecialization) {
            return false;
        }
        if ((td->qualifiedName != cand) && (td->name != cand)) {
            return false;
        }
        if (td->templatedStruct != nullptr) {
            return true;
        }
        // [ISO/IEC 14882:2024 §13.7.2.3] Support alias CTAD (P1814R0).
        if ((td->templatedAlias != nullptr)
            && (td->templatedAlias->targetType.base == compiler::parse::BaseTypeKind::Struct)
            && !td->templatedAlias->targetType.structName.empty()) {
            work.emplace_back(td->templatedAlias->targetType.structName, depth + 1);
        }
        return false;
    }

    /** @brief Iteratively check whether name refers to a class or alias template in scopeNamespaces. */
    static bool isClassTemplateNameIter(
        const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces)
    {
        std::vector<std::pair<std::string, int>> work;
        work.emplace_back(name, 0);
        while (!work.empty()) {
            const auto [targetName, depth] = work.back();
            work.pop_back();
            if (targetName.empty() || (depth > 8)) {
                continue;
            }
            std::vector<std::string> candidates;
            std::string sgResolved;
            if (self.scopeGraph_.resolveTypeName(targetName, scopeNamespaces, self.blockUsings_, sgResolved)
                && !sgResolved.empty()) {
                candidates.push_back(sgResolved);
            }
            appendNamespacePrefixes(targetName, scopeNamespaces, candidates);
            for (const std::string& cand : candidates) {
                for (const compiler::parse::TemplateDecl* td : self.templates_) {
                    if (matchesClassOrAliasCandidate(td, cand, work, depth)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    /** @brief Build candidate lookup names for a variable template reference. */
    static std::vector<std::string> buildVarTemplateCandidates(const Sema& self, const std::string& fullName)
    {
        std::vector<std::string> varCandidates;
        std::string sgVal;
        if (self.scopeGraph_.resolveValueOrConstantName(fullName, self.activeNamespaces_, self.blockUsings_, sgVal)
            && !sgVal.empty()) {
            varCandidates.push_back(sgVal);
        }
        std::string sgTyp;
        if (self.scopeGraph_.resolveTypeName(fullName, self.activeNamespaces_, self.blockUsings_, sgTyp)
            && !sgTyp.empty()
            && (std::find(varCandidates.begin(), varCandidates.end(), sgTyp) == varCandidates.end())) {
            varCandidates.push_back(sgTyp);
        }
        if (std::find(varCandidates.begin(), varCandidates.end(), fullName) == varCandidates.end()) {
            varCandidates.push_back(fullName);
        }
        return varCandidates;
    }

    /** @brief Find the primary variable template matching vcand and argument count. */
    static compiler::parse::TemplateDecl* findMatchingVarTemplate(
        const Sema& self, const std::vector<std::string>& varCandidates, size_t argCount)
    {
        for (const std::string& vcand : varCandidates) {
            for (compiler::parse::TemplateDecl* td : self.templates_) {
                if ((td->templatedVar != nullptr) && !td->isExplicitSpecialization && !td->isPartialSpecialization
                    && ((td->qualifiedName == vcand) || (td->name == vcand)) && matchesVarTmplArity(td, argCount)) {
                    return td;
                }
            }
        }
        return nullptr;
    }

    /** @brief Pad trailing default template arguments on a variable template reference. */
    static void padVarTemplateDefaults(Sema& self, const compiler::parse::TemplateDecl* matchedVarTmpl,
        std::vector<compiler::parse::Type>& resolvedArgs)
    {
        while ((resolvedArgs.size() < matchedVarTmpl->params.size())
            && matchedVarTmpl->params[resolvedArgs.size()].hasDefault
            && !matchedVarTmpl->params[resolvedArgs.size()].isParameterPack) {
            const compiler::parse::TemplateParam& dp = matchedVarTmpl->params[resolvedArgs.size()];
            if (dp.isTypeParam) {
                resolvedArgs.push_back(self.resolveType(dp.defaultType, matchedVarTmpl->scopeNamespaces));
                continue;
            }
            int64_t dv = 0;
            if ((dp.defaultExpr != nullptr) && self.evalConstExpr(dp.defaultExpr, dv)) {
                compiler::parse::Type nt {};
                nt.base       = compiler::parse::BaseTypeKind::TemplateParam;
                nt.structName = std::to_string(dv);
                resolvedArgs.push_back(std::move(nt));
            } else {
                break;
            }
        }
    }

    /** @brief Select an explicit specialization matching a variable template instantiation. */
    static compiler::parse::TemplateDecl* matchVarExplicitSpec(Sema& self, const compiler::parse::TemplateDecl* primary,
        const std::vector<compiler::parse::Type>& resolvedArgs)
    {
        for (compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td->templatedVar == nullptr) || !td->isExplicitSpecialization
                || (td->qualifiedName != primary->qualifiedName)
                || (td->specializationArgs.size() != resolvedArgs.size())) {
                continue;
            }
            bool allMatch = true;
            for (size_t i = 0u; i < resolvedArgs.size(); ++i) {
                const compiler::parse::Type specResolved
                    = self.resolveType(td->specializationArgs[i], td->scopeNamespaces);
                if (!sameTemplateArgOrValue(specResolved, resolvedArgs[i])) {
                    allMatch = false;
                    break;
                }
            }
            if (allMatch) {
                return td;
            }
        }
        return nullptr;
    }

    /** @brief Select a partial specialization matching a variable template instantiation. */
    static compiler::parse::TemplateDecl* matchVarPartialSpec(Sema& self, const compiler::parse::TemplateDecl* primary,
        const std::vector<compiler::parse::Type>& resolvedArgs,
        std::unordered_map<std::string, compiler::parse::Type>& outBindings)
    {
        const compiler::parse::TypeSystem* ts = (self.tu_ != nullptr) ? self.tu_->typeSystem : nullptr;
        for (compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td->templatedVar == nullptr) || !td->isPartialSpecialization
                || (td->qualifiedName != primary->qualifiedName)
                || (td->specializationArgs.size() != resolvedArgs.size())) {
                continue;
            }
            std::unordered_map<std::string, compiler::parse::Type> localBind;
            bool allMatch = true;
            for (size_t i = 0u; i < resolvedArgs.size(); ++i) {
                // [temp.spec.partial.match] Retain the dependent arguments until deduction.
                // @satisfies REQ-CPP23-13.7-01-L10
                const compiler::parse::Type& pattern = td->specializationArgs[i];
                const compiler::parse::Type patT
                    = pattern.templateArgs.empty() ? self.resolveType(pattern, td->scopeNamespaces) : pattern;
                if (!matchPatternType(patT, resolvedArgs[i], td->params, localBind, &self.structs_, ts)) {
                    allMatch = false;
                    break;
                }
            }
            if (allMatch) {
                outBindings = std::move(localBind);
                return td;
            }
        }
        return nullptr;
    }

    /** @brief Instantiate and evaluate a variable template constant if not yet cached. */
    // clean-allow: CC-002 (pre-existing SemaAccess helper signature)
    static void evaluateVarTemplateConstant(Sema& self, compiler::parse::TemplateDecl* chosenVarTmpl,
        std::vector<compiler::parse::Type>& resolvedArgs, const std::string& instKey,
        std::unordered_map<std::string, compiler::parse::Type> specTypeBindings, bool usedSpecBindings)
    {
        std::unordered_map<std::string, compiler::parse::Type> typeBindings = std::move(specTypeBindings);
        std::unordered_map<std::string, int64_t> valBindings;
        PackBindings packBindings;
        if (!usedSpecBindings) {
            auto valEval
                = [&](compiler::parse::Expr* defExpr, const std::unordered_map<std::string, compiler::parse::Type>&,
                      const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
                return callEvalConst(self, defExpr, outV, &vals, &chosenVarTmpl->scopeNamespaces);
            };
            bindTemplateParams(
                chosenVarTmpl->params, resolvedArgs, typeBindings, valBindings, packBindings, true,
                [&](const compiler::parse::Type& defT) {
                    return callResolveType(self, defT, chosenVarTmpl->scopeNamespaces);
                },
                valEval, self.tu_);
        } else {
            extractNonTypeBindings(chosenVarTmpl->params, typeBindings, valBindings);
        }
        compiler::parse::Expr* clonedInit
            = cloneExpr(chosenVarTmpl->templatedVar->initializer, typeBindings, valBindings, self.tu_, &packBindings);
        const auto savedNs     = self.activeNamespaces_;
        self.activeNamespaces_ = chosenVarTmpl->scopeNamespaces;
        if ((clonedInit != nullptr) && self.analyzeExpr(clonedInit)) {
            int64_t val = 0;
            if (self.evalConstExpr(clonedInit, val)) {
                self.constants_[instKey] = val;
            }
        }
        self.activeNamespaces_ = savedNs;
    }

    /**
     * @brief Resolve an unqualified or qualified constant NTTP name against enclosing namespaces.
     * @param self Active semantic analyser state.
     * @param name Candidate constant identifier.
     * @param scopeNamespaces Enclosing namespace components from declaration site.
     * @param outVal Populated constant value when found.
     * @return True when resolved to a known integer constant.
     * @satisfies REQ-CPP23-6.5-03-L03
     */
    static bool lookupScopedNttpConstant(
        const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces, int64_t& outVal)
    {
        if (self.lookupConstant(name, outVal)) {
            return true;
        }
        std::vector<std::string> prefixed;
        appendNamespacePrefixes(name, scopeNamespaces, prefixed);
        for (const std::string& cand : prefixed) {
            if (self.lookupConstant(cand, outVal)) {
                return true;
            }
        }
        std::string sgKey;
        return self.scopeGraph_.resolveValueOrConstantName(name, scopeNamespaces, self.blockUsings_, sgKey)
            && self.lookupConstant(sgKey, outVal);
    }

    /** @brief Resolve raw class template arguments and reject unbound/dependent-failure inputs. */
    static bool resolveClassTemplateArgs(Sema& self, const std::vector<compiler::parse::Type>& rawArgs,
        const std::vector<std::string>& scopeNamespaces, std::vector<compiler::parse::Type>& outArgs)
    {
        outArgs = rawArgs;
        for (compiler::parse::Type& a : outArgs) {
            if ((a.nonTypeExpr != nullptr) || (a.base != compiler::parse::BaseTypeKind::TemplateParam)) {
                a = self.resolveType(a, scopeNamespaces);
            } else if (!a.structName.empty()) {
                int64_t cval = 0;
                if (lookupScopedNttpConstant(self, a.structName, scopeNamespaces, cval)) {
                    a.structName = std::to_string(cval);
                }
            } else {
                // Empty template parameter placeholder requires no substitution.
            }
            // [ISO/IEC 14882:2024 §13.10.3] Reject immediately on dependent lookup failure (void_t SFINAE).
            if (hasDependentFailure(a) || isUnboundTemplateArg(a)) {
                return false;
            }
        }
        return true;
    }

    /** @brief Find the primary class or alias template declaration preferring complete definitions. */
    static compiler::parse::TemplateDecl* findPrimaryClassTemplate(
        const Sema& self, const std::vector<std::string>& nameCandidates)
    {
        compiler::parse::TemplateDecl* primaryFwd = nullptr;
        for (const std::string& cand : nameCandidates) {
            for (compiler::parse::TemplateDecl* td : self.templates_) {
                if (((td->templatedStruct == nullptr) && (td->templatedAlias == nullptr))
                    || ((td->qualifiedName != cand) && (td->name != cand)) || td->isExplicitSpecialization
                    || td->isPartialSpecialization) {
                    continue;
                }
                if ((td->templatedStruct != nullptr) && td->templatedStruct->isForwardDecl) {
                    if (primaryFwd == nullptr) {
                        primaryFwd = td;
                    }
                    continue;
                }
                return td;
            }
        }
        return primaryFwd;
    }

    /** @brief Pad omitted trailing arguments from the primary class template defaults. */
    static void padPrimaryClassArgs(
        Sema& self, const compiler::parse::TemplateDecl* primaryTd, std::vector<compiler::parse::Type>& args)
    {
        if ((primaryTd == nullptr) || (args.size() >= primaryTd->params.size())
            || primaryTd->params[args.size()].isParameterPack || !primaryTd->params[args.size()].hasDefault) {
            return;
        }
        SFINAEGuard sfinae(self.diagnostics_);
        std::unordered_map<std::string, compiler::parse::Type> padTypes;
        std::unordered_map<std::string, int64_t> padVals;
        PackBindings padPacks;
        std::vector<compiler::parse::Type> paddedArgs = args;
        auto valEval
            = [&](compiler::parse::Expr* defExpr, const std::unordered_map<std::string, compiler::parse::Type>&,
                  const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
            return callEvalConst(self, defExpr, outV, &vals, &primaryTd->scopeNamespaces);
        };
        if (bindTemplateParams(
                primaryTd->params, paddedArgs, padTypes, padVals, padPacks, true,
                [&](const compiler::parse::Type& defT) {
                    return callResolveType(self, defT, primaryTd->scopeNamespaces);
                },
                valEval, self.tu_)
            && (paddedArgs.size() > args.size())) {
            args = std::move(paddedArgs);
        }
    }

    /** @brief Pad omitted trailing specialization arguments using primary template defaults. */
    static std::vector<compiler::parse::Type> padSpecArgs(Sema& self, const compiler::parse::TemplateDecl* primaryTd,
        const std::vector<compiler::parse::Type>& rawSpecArgs, size_t targetSize)
    {
        std::vector<compiler::parse::Type> out = rawSpecArgs;
        if ((primaryTd == nullptr) || (out.size() >= targetSize)) {
            return out;
        }
        while ((out.size() < targetSize) && (out.size() < primaryTd->params.size())) {
            const compiler::parse::TemplateParam& pp = primaryTd->params[out.size()];
            if (pp.isParameterPack || !pp.hasDefault) {
                break;
            }
            out.push_back(evalSpecDefaultArg(self, primaryTd, pp, out));
        }
        return out;
    }

    /** @brief Evaluate one omitted specialization default template argument. */
    static compiler::parse::Type evalSpecDefaultArg(Sema& self, const compiler::parse::TemplateDecl* primaryTd,
        const compiler::parse::TemplateParam& pp, const std::vector<compiler::parse::Type>& prefix)
    {
        if (pp.isTypeParam) {
            std::unordered_map<std::string, compiler::parse::Type> localBind;
            for (size_t bi = 0u; bi < prefix.size(); ++bi) {
                localBind[primaryTd->params[bi].name] = prefix[bi];
            }
            const compiler::parse::Type subDef = substituteType(pp.defaultType, localBind, nullptr, nullptr, self.tu_);
            return self.resolveType(subDef, primaryTd->scopeNamespaces);
        }
        int64_t val = 0;
        if ((pp.defaultExpr != nullptr) && self.evalConstExpr(pp.defaultExpr, val)) {
            compiler::parse::Type valT {};
            valT.base       = compiler::parse::BaseTypeKind::TemplateParam;
            valT.structName = std::to_string(val);
            return valT;
        }
        return pp.defaultType;
    }

    /** @brief Search explicit class/alias specializations matching args, preferring complete definitions. */
    static void matchExplicitClassSpec(Sema& self, const std::vector<std::string>& nameCandidates,
        const compiler::parse::TemplateDecl* primaryTd, detail::SelectedClassTemplate& sel)
    {
        for (const std::string& cand : nameCandidates) {
            for (compiler::parse::TemplateDecl* td : self.templates_) {
                if (!isMatchingExplicitClassSpec(self, td, cand, primaryTd, sel.args)) {
                    continue;
                }
                if ((td->templatedStruct != nullptr) && td->templatedStruct->isForwardDecl) {
                    if (sel.chosenForward == nullptr) {
                        sel.chosenForward = td;
                    }
                    continue;
                }
                sel.chosen = td;
                return;
            }
        }
    }

    /** @brief Check whether one explicit specialization matches cand and selArgs. */
    static bool isMatchingExplicitClassSpec(Sema& self, const compiler::parse::TemplateDecl* td,
        const std::string& cand, const compiler::parse::TemplateDecl* primaryTd,
        const std::vector<compiler::parse::Type>& args)
    {
        if (((td->templatedStruct == nullptr) && (td->templatedAlias == nullptr))
            || ((td->qualifiedName != cand) && (td->name != cand)) || !td->isExplicitSpecialization) {
            return false;
        }
        const std::vector<compiler::parse::Type> specArgs
            = padSpecArgs(self, primaryTd, td->specializationArgs, args.size());
        if (specArgs.size() != args.size()) {
            return false;
        }
        for (size_t i = 0u; i < args.size(); ++i) {
            const compiler::parse::Type specResolved = self.resolveType(specArgs[i], td->scopeNamespaces);
            if (!sameTemplateArgOrValue(specResolved, args[i])) {
                return false;
            }
        }
        return true;
    }

    /** @brief Match function-type partial specialization pattern R(Args...) or R(Args..., ...). */
    // clean-allow: CC-004 (pre-existing SemaAccess partial-spec matcher)
    static bool tryMatchFuncPartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
        const std::vector<compiler::parse::Type>& args, std::vector<detail::PartialSpecCandidate>& outCands)
    {
        if ((td->specializationArgs.size() != 1u) || (args.size() != 1u)
            || (td->specializationArgs[0].base != compiler::parse::BaseTypeKind::Function)
            || (args[0].base != compiler::parse::BaseTypeKind::Function)
            || !td->specializationArgs[0].canonicalType.isValid() || !args[0].canonicalType.isValid()
            || (self.tu_ == nullptr) || (self.tu_->typeSystem == nullptr)) {
            return false;
        }
        const compiler::parse::TypeSystem* ts = self.tu_->typeSystem;
        const compiler::parse::TypeNode& pn   = ts->nodeOf(td->specializationArgs[0].canonicalType.id);
        const compiler::parse::TypeNode& cn   = ts->nodeOf(args[0].canonicalType.id);
        if ((pn.kind != compiler::parse::TypeNodeKind::Function)
            || (cn.kind != compiler::parse::TypeNodeKind::Function)) {
            return false;
        }
        PartialSpecCandidate cand;
        cand.td = td;
        if (!matchPatternType(ts->toLegacyType(pn.returnType), ts->toLegacyType(cn.returnType), td->params,
                cand.bindings.types, &self.structs_, ts)) {
            return false;
        }
        if (!matchFuncNodeParams(self, td, pn, cn, cand.bindings)) {
            return false;
        }
        if ((td->requiresClause != nullptr) && !checkRequiresSfinae(self, td->requiresClause, cand.bindings)) {
            return false;
        }
        outCands.push_back(std::move(cand));
        return true;
    }

    /** @brief Match parameter lists of a canonical function type node against a concrete function type node. */
    static bool matchFuncNodeParams(const Sema& self, const compiler::parse::TemplateDecl* td,
        const compiler::parse::TypeNode& pn, const compiler::parse::TypeNode& cn, detail::TemplateBindings& bindings)
    {
        const compiler::parse::TypeSystem* ts = self.tu_->typeSystem;
        const bool hasFnPack                  = !pn.paramTypes.empty()
            && (ts->kindOf(pn.paramTypes.back()) == compiler::parse::TypeNodeKind::PackExpansion);
        if (!hasFnPack) {
            return (pn.paramTypes.size() == cn.paramTypes.size())
                && matchFuncParamPrefix(self, td, pn.paramTypes, cn.paramTypes, pn.paramTypes.size(), bindings);
        }
        if ((cn.paramTypes.size() + 1u) < pn.paramTypes.size()) {
            return false;
        }
        const size_t fixed = pn.paramTypes.size() - 1u;
        if (!matchFuncParamPrefix(self, td, pn.paramTypes, cn.paramTypes, fixed, bindings)) {
            return false;
        }
        const compiler::parse::Type packElemPat = ts->toLegacyType(ts->nodeOf(pn.paramTypes.back().id).pointee);
        std::vector<compiler::parse::Type> packItems;
        packItems.reserve(cn.paramTypes.size() - fixed);
        for (size_t pi = fixed; pi < cn.paramTypes.size(); ++pi) {
            packItems.push_back(ts->toLegacyType(cn.paramTypes[pi]));
        }
        bindings.packs.typePacks[packElemPat.structName] = std::move(packItems);
        return true;
    }

    /** @brief Match the first count canonical parameter types of a function pattern. */
    // clean-allow: CC-002 (pre-existing SemaAccess helper signature)
    static bool matchFuncParamPrefix(const Sema& self, const compiler::parse::TemplateDecl* td,
        const std::vector<compiler::parse::QualType>& patParams,
        const std::vector<compiler::parse::QualType>& argParams, size_t count, detail::TemplateBindings& bindings)
    {
        const compiler::parse::TypeSystem* ts = self.tu_->typeSystem;
        for (size_t pi = 0u; pi < count; ++pi) {
            if (!matchPatternType(ts->toLegacyType(patParams[pi]), ts->toLegacyType(argParams[pi]), td->params,
                    bindings.types, &self.structs_, ts)) {
                return false;
            }
        }
        return true;
    }

    /** @brief Evaluate a requires-clause under SFINAE guard. */
    static bool checkRequiresSfinae(Sema& self, compiler::parse::Expr* req, const detail::TemplateBindings& bindings)
    {
        SFINAEGuard sfinae(self.diagnostics_);
        return self.satisfiesConstraint(req, bindings.types, bindings.vals);
    }

    /** @brief Match a variadic class partial specialization ending in a pack expansion. */
    static bool tryMatchVariadicPartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
        const std::vector<compiler::parse::Type>& args, std::vector<detail::PartialSpecCandidate>& outCands)
    {
        const size_t packPos = td->specializationArgs.size() - 1u;
        if (args.size() < packPos) {
            return false;
        }
        const compiler::parse::TypeSystem* ts = (self.tu_ != nullptr) ? self.tu_->typeSystem : nullptr;
        PartialSpecCandidate cand;
        cand.td = td;
        for (size_t i = 0u; i < packPos; ++i) {
            if (!matchPatternType(td->specializationArgs[i], args[i], td->params, cand.bindings.types, &self.structs_,
                    ts, &cand.bindings.packs)) {
                return false;
            }
        }
        const std::string packName = td->specializationArgs[packPos].structName;
        std::vector<compiler::parse::Type> packItems;
        packItems.reserve(args.size() - packPos);
        for (size_t i = packPos; i < args.size(); ++i) {
            std::unordered_map<std::string, compiler::parse::Type> elemBind;
            compiler::parse::Type pat = td->specializationArgs[packPos];
            pat.isPackExpansion       = false;
            if (!matchPatternType(pat, args[i], td->params, elemBind, &self.structs_, ts)) {
                return false;
            }
            const decltype((elemBind).end()) eit = elemBind.find(packName);
            packItems.push_back((eit != elemBind.end()) ? eit->second : args[i]);
        }
        cand.bindings.packs.typePacks[packName] = std::move(packItems);
        for (const compiler::parse::TemplateParam& tp : td->params) {
            if (tp.isTypeParam || tp.isParameterPack) {
                continue;
            }
            const decltype((cand.bindings.types).end()) tit = cand.bindings.types.find(tp.name);
            if (tit == cand.bindings.types.end()) {
                continue;
            }
            cand.bindings.vals[tp.name] = parseNonTypeInt(tit->second);
        }
        if ((td->requiresClause != nullptr) && !checkRequiresSfinae(self, td->requiresClause, cand.bindings)) {
            return false;
        }
        outCands.push_back(std::move(cand));
        return true;
    }

    /** @brief Attempt dependent alias/template-id spec arg evaluation under deduced bindings. */
    static bool tryMatchDependentSpecArg(Sema& self, const compiler::parse::TemplateDecl* td,
        const compiler::parse::Type& specArg, const compiler::parse::Type& concreteArg,
        const detail::TemplateBindings& bindings)
    {
        // [ISO/IEC 14882:2024 §13.7.6.1] Evaluate dependent template-id spec args inside a SFINAE guard.
        static thread_local int s_specArgEvalDepth = 0;
        if ((s_specArgEvalDepth >= 8) || bindings.types.empty()
            || (!specArg.hasTemplateArgs && specArg.templateArgs.empty() && specArg.memberTypeName.empty())) {
            return false;
        }
        const DepthGuardInt ds(s_specArgEvalDepth);
        SFINAEGuard sfinae(self.diagnostics_);
        const size_t beforeErrs = self.diagnostics_.snapshot();
        const compiler::parse::Type subSpec
            = substituteType(specArg, bindings.types, &bindings.packs, &bindings.vals, self.tu_);
        if (hasDependentFailure(subSpec)) {
            return false;
        }
        const compiler::parse::Type resSpec = self.resolveType(subSpec, td->scopeNamespaces);
        return (self.diagnostics_.snapshot() == beforeErrs) && !hasDependentFailure(resSpec)
            && resSpec.memberTypeName.empty() && !resSpec.hasTemplateArgs && resSpec.templateArgs.empty()
            && sameTemplateArgOrValue(resSpec, concreteArg);
    }

    /** @brief Match a non-variadic class partial specialization against concrete args. */
    static void tryMatchSimplePartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
        const compiler::parse::TemplateDecl* primaryTd, const std::vector<compiler::parse::Type>& args,
        std::vector<detail::PartialSpecCandidate>& outCands)
    {
        const std::vector<compiler::parse::Type> specArgs
            = padSpecArgs(self, primaryTd, td->specializationArgs, args.size());
        if (specArgs.size() != args.size()) {
            return;
        }
        const compiler::parse::TypeSystem* ts = (self.tu_ != nullptr) ? self.tu_->typeSystem : nullptr;
        PartialSpecCandidate cand;
        cand.td = td;
        for (size_t i = 0u; i < args.size(); ++i) {
            if (matchPatternType(
                    specArgs[i], args[i], td->params, cand.bindings.types, &self.structs_, ts, &cand.bindings.packs)) {
                continue;
            }
            if (!tryMatchDependentSpecArg(self, td, specArgs[i], args[i], cand.bindings)) {
                return;
            }
        }
        for (const compiler::parse::TemplateParam& tp : td->params) {
            if (!tp.isTypeParam) {
                const decltype((cand.bindings.types).end()) lit = cand.bindings.types.find(tp.name);
                if (lit != cand.bindings.types.end()) {
                    cand.bindings.vals[tp.name] = parseNonTypeInt(lit->second);
                }
            }
        }
        if ((td->requiresClause != nullptr) && !checkRequiresSfinae(self, td->requiresClause, cand.bindings)) {
            return;
        }
        outCands.push_back(std::move(cand));
    }
};

namespace detail {

bool callEvalConst(Sema& self, compiler::parse::Expr* expr, int64_t& outVal,
    const std::unordered_map<std::string, int64_t>* vals, const std::vector<std::string>* scopeNs)
{
    return SemaAccess<InstLookupLocalTag>::callEvalConst(self, expr, outVal, vals, scopeNs);
}

compiler::parse::Type callResolveType(Sema& self, const compiler::parse::Type& t, const std::vector<std::string>& ns)
{
    return SemaAccess<InstLookupLocalTag>::callResolveType(self, t, ns);
}

std::vector<std::string> buildNameCandidates(const Sema& self, const std::string& tmplName,
    const std::vector<std::string>& scopeNamespaces, bool prependScopeGraph)
{
    return SemaAccess<InstLookupLocalTag>::buildNameCandidates(self, tmplName, scopeNamespaces, prependScopeGraph);
}

bool isClassTemplateNameIter(const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<InstLookupLocalTag>::isClassTemplateNameIter(self, name, scopeNamespaces);
}

std::vector<std::string> buildVarTemplateCandidates(const Sema& self, const std::string& fullName)
{
    return SemaAccess<InstLookupLocalTag>::buildVarTemplateCandidates(self, fullName);
}

compiler::parse::TemplateDecl* findMatchingVarTemplate(
    const Sema& self, const std::vector<std::string>& varCandidates, size_t argCount)
{
    return SemaAccess<InstLookupLocalTag>::findMatchingVarTemplate(self, varCandidates, argCount);
}

void padVarTemplateDefaults(
    Sema& self, const compiler::parse::TemplateDecl* matchedVarTmpl, std::vector<compiler::parse::Type>& resolvedArgs)
{
    SemaAccess<InstLookupLocalTag>::padVarTemplateDefaults(self, matchedVarTmpl, resolvedArgs);
}

compiler::parse::TemplateDecl* matchVarExplicitSpec(
    Sema& self, const compiler::parse::TemplateDecl* primary, const std::vector<compiler::parse::Type>& resolvedArgs)
{
    return SemaAccess<InstLookupLocalTag>::matchVarExplicitSpec(self, primary, resolvedArgs);
}

compiler::parse::TemplateDecl* matchVarPartialSpec(Sema& self, const compiler::parse::TemplateDecl* primary,
    const std::vector<compiler::parse::Type>& resolvedArgs,
    std::unordered_map<std::string, compiler::parse::Type>& outBindings)
{
    return SemaAccess<InstLookupLocalTag>::matchVarPartialSpec(self, primary, resolvedArgs, outBindings);
}

// clean-allow: CC-002 (pre-existing SemaAccess helper signature)
void evaluateVarTemplateConstant(Sema& self, compiler::parse::TemplateDecl* chosenVarTmpl,
    std::vector<compiler::parse::Type>& resolvedArgs, const std::string& instKey,
    std::unordered_map<std::string, compiler::parse::Type> specTypeBindings, bool usedSpecBindings)
{
    SemaAccess<InstLookupLocalTag>::evaluateVarTemplateConstant(
        self, chosenVarTmpl, resolvedArgs, instKey, specTypeBindings, usedSpecBindings);
}

bool resolveClassTemplateArgs(Sema& self, const std::vector<compiler::parse::Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces, std::vector<compiler::parse::Type>& outArgs)
{
    return SemaAccess<InstLookupLocalTag>::resolveClassTemplateArgs(self, rawArgs, scopeNamespaces, outArgs);
}

compiler::parse::TemplateDecl* findPrimaryClassTemplate(
    const Sema& self, const std::vector<std::string>& nameCandidates)
{
    return SemaAccess<InstLookupLocalTag>::findPrimaryClassTemplate(self, nameCandidates);
}

void padPrimaryClassArgs(
    Sema& self, const compiler::parse::TemplateDecl* primaryTd, std::vector<compiler::parse::Type>& args)
{
    SemaAccess<InstLookupLocalTag>::padPrimaryClassArgs(self, primaryTd, args);
}

void matchExplicitClassSpec(Sema& self, const std::vector<std::string>& nameCandidates,
    const compiler::parse::TemplateDecl* primaryTd, detail::SelectedClassTemplate& sel)
{
    SemaAccess<InstLookupLocalTag>::matchExplicitClassSpec(self, nameCandidates, primaryTd, sel);
}

bool tryMatchFuncPartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& args, std::vector<detail::PartialSpecCandidate>& outCands)
{
    return SemaAccess<InstLookupLocalTag>::tryMatchFuncPartialSpec(self, td, args, outCands);
}

bool tryMatchVariadicPartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& args, std::vector<detail::PartialSpecCandidate>& outCands)
{
    return SemaAccess<InstLookupLocalTag>::tryMatchVariadicPartialSpec(self, td, args, outCands);
}

void tryMatchSimplePartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
    const compiler::parse::TemplateDecl* primaryTd, const std::vector<compiler::parse::Type>& args,
    std::vector<detail::PartialSpecCandidate>& outCands)
{
    SemaAccess<InstLookupLocalTag>::tryMatchSimplePartialSpec(self, td, primaryTd, args, outCands);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
