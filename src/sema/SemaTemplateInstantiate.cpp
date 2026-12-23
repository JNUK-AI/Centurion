/**
 * @file SemaTemplateInstantiate.cpp
 * @brief C++23 class, variable, function, and member template instantiation and two-phase checking.
 */
#include "SemaTemplateInternal.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <functional>
#include <memory>
#include <unordered_set>

namespace compiler {

using sema_template_detail::applyReferenceCollapsing;
using sema_template_detail::bindPackElement;
using sema_template_detail::bindTemplateParams;
using sema_template_detail::canDeduceTemplateFromTemplate;
using sema_template_detail::cloneExpr;
using sema_template_detail::cloneStmt;
using sema_template_detail::deduceFunctionTemplateArgs;
using sema_template_detail::deduceFunctionTemplateFromTypes;
using sema_template_detail::deducePatternAgainstArgType;
using sema_template_detail::expandFunctionParams;
using sema_template_detail::expandTypeList;
using sema_template_detail::findPackLengthInExpr;
using sema_template_detail::findTemplateParamIndex;
using sema_template_detail::findTypePackName;
using sema_template_detail::formatTypeKey;
using sema_template_detail::hasDependentFailure;
using sema_template_detail::isExprDependent;
using sema_template_detail::isExprNoexcept;
using sema_template_detail::isMoreSpecializedFunctionTemplate;
using sema_template_detail::isMoreSpecializedPartialSpec;
using sema_template_detail::isSymbolicNonTypeArg;
using sema_template_detail::matchesTemplateFnArity;
using sema_template_detail::matchPatternType;
using sema_template_detail::PackBindings;
using sema_template_detail::parseNonTypeInt;
using sema_template_detail::sameTemplateArgOrValue;
using sema_template_detail::SFINAEGuard;
using sema_template_detail::stripTemplateSpecializationSuffix;
using sema_template_detail::substituteType;
using sema_template_detail::tryParseNonTypeInt;

bool Sema::isClassTemplateName(const std::string& name, const std::vector<std::string>& scopeNamespaces) const
{
    if (name.empty()) {
        return false;
    }
    auto checkDepth = [&](auto& self, const std::string& targetName, int depth) -> bool {
        if (targetName.empty() || depth > 8) {
            return false;
        }
        std::vector<std::string> candidates;
        std::string sgResolved;
        if (scopeGraph_.resolveTypeName(targetName, scopeNamespaces, blockUsings_, sgResolved) && !sgResolved.empty()) {
            candidates.push_back(sgResolved);
        }
        for (size_t n = scopeNamespaces.size(); n > 0; --n) {
            std::string p;
            for (size_t i = 0; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
            candidates.push_back(p + targetName);
        }
        candidates.push_back(targetName);
        for (const std::string& cand : candidates) {
            for (const TemplateDecl* td : templates_) {
                if (td == nullptr || td->isPartialSpecialization || td->isExplicitSpecialization) {
                    continue;
                }
                if (td->qualifiedName != cand && td->name != cand) {
                    continue;
                }
                if (td->templatedStruct != nullptr) {
                    return true;
                }
                // [ISO/IEC 14882:2024 §13.7.2.3] Support alias CTAD (P1814R0).
                if (td->templatedAlias != nullptr
                    && td->templatedAlias->targetType.base == BaseTypeKind::Struct
                    && !td->templatedAlias->targetType.structName.empty()
                    && self(self, td->templatedAlias->targetType.structName, depth + 1)) {
                    return true;
                }
            }
        }
        return false;
    };
    return checkDepth(checkDepth, name, 0);
}

bool Sema::instantiateVarTemplate(QualifiedRefExpr* qref, const std::string& fullName)
{
    if (qref == nullptr || (!qref->hasTemplateArgs && qref->templateArgs.empty())) {
        return false;
    }
    std::vector<Type> resolvedArgs = qref->templateArgs;
    for (Type& a : resolvedArgs) {
        if (a.base != BaseTypeKind::TemplateParam || a.nonTypeExpr != nullptr) {
            a = resolveType(a, activeNamespaces_);
        }
    }
    std::vector<std::string> varCandidates;
    {
        std::string sgVal;
        if (scopeGraph_.resolveValueOrConstantName(fullName, activeNamespaces_, blockUsings_, sgVal) && !sgVal.empty()) {
            varCandidates.push_back(sgVal);
        }
        std::string sgTyp;
        if (scopeGraph_.resolveTypeName(fullName, activeNamespaces_, blockUsings_, sgTyp) && !sgTyp.empty()
            && std::find(varCandidates.begin(), varCandidates.end(), sgTyp) == varCandidates.end()) {
            varCandidates.push_back(sgTyp);
        }
    }
    if (std::find(varCandidates.begin(), varCandidates.end(), fullName) == varCandidates.end()) {
        varCandidates.push_back(fullName);
    }
    TemplateDecl* matchedVarTmpl = nullptr;
    for (const std::string& vcand : varCandidates) {
        for (TemplateDecl* td : templates_) {
            if (td->templatedVar != nullptr && !td->isExplicitSpecialization && !td->isPartialSpecialization
                && (td->qualifiedName == vcand || td->name == vcand)) {
                const bool isVariadic = !td->params.empty() && td->params.back().isParameterPack;
                size_t required = td->params.size();
                while (required > 0 && td->params[required - 1].hasDefault && !td->params[required - 1].isParameterPack) {
                    --required;
                }
                const bool arityOk = isVariadic ? (resolvedArgs.size() >= td->params.size() - 1)
                                                : (resolvedArgs.size() >= required && resolvedArgs.size() <= td->params.size());
                if (arityOk) {
                    matchedVarTmpl = td;
                    break;
                }
            }
        }
        if (matchedVarTmpl != nullptr) {
            break;
        }
    }
    if (matchedVarTmpl == nullptr) {
        return false;
    }

    // Pad trailing default template arguments for canonical specialization lookup and cache key.
    while (resolvedArgs.size() < matchedVarTmpl->params.size()
        && matchedVarTmpl->params[resolvedArgs.size()].hasDefault
        && !matchedVarTmpl->params[resolvedArgs.size()].isParameterPack) {
        const TemplateParam& dp = matchedVarTmpl->params[resolvedArgs.size()];
        if (dp.isTypeParam) {
            resolvedArgs.push_back(resolveType(dp.defaultType, matchedVarTmpl->scopeNamespaces));
        } else if (dp.defaultExpr != nullptr) {
            int64_t dv = 0;
            if (evalConstExpr(dp.defaultExpr, dv)) {
                Type nt { };
                nt.base = BaseTypeKind::TemplateParam;
                nt.structName = std::to_string(dv);
                resolvedArgs.push_back(std::move(nt));
            } else {
                break;
            }
        } else {
            break;
        }
    }

    // [ISO/IEC 14882:2024 §13.7.6] Select matching explicit or partial variable template specialization.
    TemplateDecl* chosenVarTmpl = matchedVarTmpl;
    std::unordered_map<std::string, Type> specTypeBindings;
    bool usedSpecBindings = false;
    for (TemplateDecl* td : templates_) {
        if (td->templatedVar == nullptr || !td->isExplicitSpecialization
            || td->qualifiedName != matchedVarTmpl->qualifiedName) {
            continue;
        }
        if (td->specializationArgs.size() != resolvedArgs.size()) {
            continue;
        }
        bool allMatch = true;
        for (size_t i = 0; i < resolvedArgs.size(); ++i) {
            const Type specResolved = resolveType(td->specializationArgs[i], td->scopeNamespaces);
            if (!sameTemplateArgOrValue(specResolved, resolvedArgs[i])) {
                allMatch = false;
                break;
            }
        }
        if (allMatch) {
            chosenVarTmpl = td;
            usedSpecBindings = true;
            break;
        }
    }
    if (!usedSpecBindings) {
        for (TemplateDecl* td : templates_) {
            if (td->templatedVar == nullptr || !td->isPartialSpecialization
                || td->qualifiedName != matchedVarTmpl->qualifiedName) {
                continue;
            }
            if (td->specializationArgs.size() != resolvedArgs.size()) {
                continue;
            }
            std::unordered_map<std::string, Type> localBind;
            bool allMatch = true;
            for (size_t i = 0; i < resolvedArgs.size(); ++i) {
                const Type patT = resolveType(td->specializationArgs[i], td->scopeNamespaces);
                if (!matchPatternType(patT, resolvedArgs[i], td->params, localBind, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
                    allMatch = false;
                    break;
                }
            }
            if (allMatch) {
                chosenVarTmpl = td;
                specTypeBindings = std::move(localBind);
                usedSpecBindings = true;
                break;
            }
        }
    }

    std::string instKey = matchedVarTmpl->qualifiedName + "<";
    for (size_t i = 0; i < resolvedArgs.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(resolvedArgs[i]));
    }
    instKey.push_back('>');

    if (!constants_.contains(instKey)) {
        std::unordered_map<std::string, Type> typeBindings = std::move(specTypeBindings);
        std::unordered_map<std::string, int64_t> valBindings;
        PackBindings packBindings;
        if (!usedSpecBindings) {
            auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
                return evalConstExpr(defExpr, outV, &vals);
            };
            bindTemplateParams(
                chosenVarTmpl->params,
                resolvedArgs,
                typeBindings,
                valBindings,
                packBindings,
                true,
                [&](const Type& defT) { return resolveType(defT, chosenVarTmpl->scopeNamespaces); },
                valEval,
                tu_);
        } else {
            for (const TemplateParam& tp : chosenVarTmpl->params) {
                if (!tp.isTypeParam) {
                    if (const auto it = typeBindings.find(tp.name); it != typeBindings.end()) {
                        int64_t v = 0;
                        if (tryParseNonTypeInt(it->second.structName, v)) {
                            valBindings[tp.name] = v;
                        }
                    }
                }
            }
        }
        Expr* clonedInit = cloneExpr(
            chosenVarTmpl->templatedVar->initializer,
            typeBindings,
            valBindings,
            tu_,
            &packBindings);
        const auto savedNs = activeNamespaces_;
        activeNamespaces_ = chosenVarTmpl->scopeNamespaces;
        if (clonedInit != nullptr && analyzeExpr(clonedInit)) {
            int64_t val = 0;
            if (evalConstExpr(clonedInit, val)) {
                constants_[instKey] = val;
            }
        }
        activeNamespaces_ = savedNs;
    }
    qref->resolvedQualifiedName = instKey;
    qref->richType = resolveType(chosenVarTmpl->templatedVar->type, chosenVarTmpl->scopeNamespaces);
    qref->inferredType = qref->richType.toTypeKind();
    const auto cvIt = constants_.find(instKey);
    if (cvIt != constants_.end()) {
        qref->hasConstValue = true;
        qref->constValue = cvIt->second;
    }
    return true;
}

std::string Sema::instantiateStructTemplate(
    const std::string& tmplName,
    const std::vector<Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces)
{
    if (templateInstantiationDepth_ >= TranslationLimits::kMaxTemplateInstantiationDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum recursive class template instantiation depth.
        diagnostics_.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "translation limit exceeded: template instantiation depth");
        return "";
    }
    struct InstDepthGuard {
        uint32_t& depth;
        explicit InstDepthGuard(uint32_t& d)
            : depth(d)
        {
            ++depth;
        }
        ~InstDepthGuard()
        {
            --depth;
        }
    } instDepthGuard(templateInstantiationDepth_);
    std::vector<Type> args = rawArgs;
    for (Type& a : args) {
        if (a.nonTypeExpr != nullptr || a.base != BaseTypeKind::TemplateParam) {
            a = resolveType(a, scopeNamespaces);
        } else if (!a.structName.empty()) {
            int64_t cval = 0;
            if (lookupConstant(a.structName, cval)) {
                a.structName = std::to_string(cval);
            }
        }
        // [ISO/IEC 14882:2024 §13.10.3] Reject instantiation immediately if any argument contains a dependent lookup failure (void_t SFINAE).
        if (hasDependentFailure(a)) {
            return "";
        }
        // [ISO/IEC 14882:2024 §13.9.2] Never instantiate a concrete class specialization with an unbound type template parameter.
        if (a.base == BaseTypeKind::TemplateParam && !a.hasConstVal && !a.structName.empty()
            && !a.structName.starts_with("__nttp_")
            && a.structName != "true" && a.structName != "false") {
            size_t di = (a.structName[0] == '-' && a.structName.size() > 1) ? 1u : 0u;
            bool isIntLit = true;
            for (; di < a.structName.size(); ++di) {
                if (a.structName[di] < '0' || a.structName[di] > '9') {
                    isIntLit = false;
                    break;
                }
            }
            if (!isIntLit) {
                return "";
            }
        }
    }

    // Resolve template base name across enclosing namespaces.
    std::vector<std::string> nameCandidates;
    {
        std::string sgFn;
        if (scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings_, sgFn) && !sgFn.empty()) {
            nameCandidates.push_back(sgFn);
        }
        std::string sgTy;
        if (scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, blockUsings_, sgTy) && !sgTy.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgTy) == nameCandidates.end()) {
            nameCandidates.push_back(sgTy);
        }
    }
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        std::string p;
        if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
            p = scopeNamespaces[n - 1];
            p.append("::");
        } else {
            for (size_t i = 0; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
        }
        nameCandidates.push_back(p + tmplName);
    }
    nameCandidates.push_back(tmplName);
    {
        std::string sgType;
        if (scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, blockUsings_, sgType) && !sgType.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgType) == nameCandidates.end()) {
            nameCandidates.insert(nameCandidates.begin(), sgType);
        }
        std::string sgVal;
        if (scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings_, sgVal) && !sgVal.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgVal) == nameCandidates.end()) {
            nameCandidates.insert(nameCandidates.begin(), sgVal);
        }
    }

    // [ISO/IEC 14882:2024 §13.7.6] Pad default template arguments from primary template before specialization lookup.
    TemplateDecl* primaryTd = nullptr;
    {
        TemplateDecl* primaryFwd = nullptr;
        for (const std::string& cand : nameCandidates) {
            for (TemplateDecl* td : templates_) {
                if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                    || (td->qualifiedName != cand && td->name != cand)
                    || td->isExplicitSpecialization || td->isPartialSpecialization) {
                    continue;
                }
                if (td->templatedStruct != nullptr && td->templatedStruct->isForwardDecl) {
                    if (primaryFwd == nullptr) {
                        primaryFwd = td;
                    }
                    continue;
                }
                primaryTd = td;
                break;
            }
            if (primaryTd != nullptr) {
                break;
            }
        }
        if (primaryTd == nullptr) {
            primaryTd = primaryFwd;
        }
        if (primaryTd != nullptr && args.size() < primaryTd->params.size()
            && !primaryTd->params[args.size()].isParameterPack && primaryTd->params[args.size()].hasDefault) {
            SFINAEGuard sfinae(diagnostics_);
            std::unordered_map<std::string, Type> padTypes;
            std::unordered_map<std::string, int64_t> padVals;
            PackBindings padPacks;
            std::vector<Type> paddedArgs = args;
            auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
                return evalConstExpr(defExpr, outV, &vals);
            };
            if (bindTemplateParams(
                    primaryTd->params,
                    paddedArgs,
                    padTypes,
                    padVals,
                    padPacks,
                    true,
                    [&](const Type& defT) { return resolveType(defT, primaryTd->scopeNamespaces); },
                    valEval,
                    tu_)
                && paddedArgs.size() > args.size()) {
                args = std::move(paddedArgs);
            }
        }
    }

    // [ISO/IEC 14882:2024 §13.7.6.1] Pad omitted trailing arguments in specializations with primary defaults.
    auto padSpecArgs = [&](const std::vector<Type>& rawSpecArgs) -> std::vector<Type> {
        std::vector<Type> out = rawSpecArgs;
        if (primaryTd == nullptr || out.size() >= args.size()) {
            return out;
        }
        while (out.size() < args.size() && out.size() < primaryTd->params.size()) {
            const TemplateParam& pp = primaryTd->params[out.size()];
            if (pp.isParameterPack || !pp.hasDefault) {
                break;
            }
            if (pp.isTypeParam) {
                std::unordered_map<std::string, Type> localBind;
                for (size_t bi = 0; bi < out.size(); ++bi) {
                    localBind[primaryTd->params[bi].name] = out[bi];
                }
                const Type subDef = substituteType(pp.defaultType, localBind, nullptr, nullptr, tu_);
                out.push_back(resolveType(subDef, primaryTd->scopeNamespaces));
            } else {
                int64_t val = 0;
                if (pp.defaultExpr != nullptr && evalConstExpr(pp.defaultExpr, val)) {
                    Type valT;
                    valT.base = BaseTypeKind::TemplateParam;
                    valT.structName = std::to_string(val);
                    out.push_back(std::move(valT));
                } else {
                    out.push_back(pp.defaultType);
                }
            }
        }
        return out;
    };

    TemplateDecl* chosen = nullptr;
    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    PackBindings packBindings;

    // 1. Try explicit specialization first, preferring complete definitions over forward declarations.
    TemplateDecl* chosenForward = nullptr;
    for (const std::string& cand : nameCandidates) {
        for (TemplateDecl* td : templates_) {
            if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                || (td->qualifiedName != cand && td->name != cand) || !td->isExplicitSpecialization) {
                continue;
            }
            const std::vector<Type> specArgs = padSpecArgs(td->specializationArgs);
            if (specArgs.size() == args.size()) {
                bool match = true;
                for (size_t i = 0; i < args.size(); ++i) {
                    const Type specResolved = resolveType(specArgs[i], td->scopeNamespaces);
                    if (!sameTemplateArgOrValue(specResolved, args[i])) {
                        match = false;
                        break;
                    }
                }
                if (match) {
                    if (td->templatedStruct != nullptr && td->templatedStruct->isForwardDecl) {
                        if (chosenForward == nullptr) {
                            chosenForward = td;
                        }
                        continue;
                    }
                    chosen = td;
                    break;
                }
            }
        }
        if (chosen != nullptr) {
            break;
        }
    }

    // 2. Collect all matching partial specializations and select the most specialized via ISO §13.7.6.2.
    if (chosen == nullptr) {
        struct PartialCand {
            TemplateDecl* td { nullptr };
            std::unordered_map<std::string, Type> types;
            std::unordered_map<std::string, int64_t> vals;
            PackBindings packs;
        };
        std::vector<PartialCand> partialCands;
        for (const std::string& cand : nameCandidates) {
            for (TemplateDecl* td : templates_) {
                if (td->templatedStruct == nullptr || (td->qualifiedName != cand && td->name != cand)
                    || !td->isPartialSpecialization || td->specializationArgs.empty()
                    || td->templatedStruct->isForwardDecl) {
                    continue;
                }
                const bool hasVariadicSpec = td->specializationArgs.back().isPackExpansion;
                if (td->specializationArgs.size() == 1u && args.size() == 1u
                    && td->specializationArgs[0].base == BaseTypeKind::Function
                    && args[0].base == BaseTypeKind::Function
                    && td->specializationArgs[0].canonicalType.isValid()
                    && args[0].canonicalType.isValid()
                    && tu_ != nullptr && tu_->typeSystem != nullptr) {
                    const TypeSystem* ts = tu_->typeSystem;
                    const TypeNode& pn = ts->nodeOf(td->specializationArgs[0].canonicalType.id);
                    const TypeNode& cn = ts->nodeOf(args[0].canonicalType.id);
                    if (pn.kind == TypeNodeKind::Function && cn.kind == TypeNodeKind::Function) {
                        std::unordered_map<std::string, Type> localBindings;
                        PackBindings localPacks;
                        if (matchPatternType(
                                ts->toLegacyType(pn.returnType),
                                ts->toLegacyType(cn.returnType),
                                td->params,
                                localBindings,
                                &structs_,
                                ts)) {
                            const bool hasFnPack = !pn.paramTypes.empty()
                                && ts->kindOf(pn.paramTypes.back()) == TypeNodeKind::PackExpansion;
                            bool fnMatch = false;
                            if (hasFnPack && cn.paramTypes.size() + 1u >= pn.paramTypes.size()) {
                                const size_t fixed = pn.paramTypes.size() - 1u;
                                fnMatch = true;
                                for (size_t pi = 0; pi < fixed; ++pi) {
                                    if (!matchPatternType(
                                            ts->toLegacyType(pn.paramTypes[pi]),
                                            ts->toLegacyType(cn.paramTypes[pi]),
                                            td->params,
                                            localBindings,
                                            &structs_,
                                            ts)) {
                                        fnMatch = false;
                                        break;
                                    }
                                }
                                if (fnMatch) {
                                    const Type packElemPat = ts->toLegacyType(ts->nodeOf(pn.paramTypes.back().id).pointee);
                                    std::vector<Type> packItems;
                                    packItems.reserve(cn.paramTypes.size() - fixed);
                                    for (size_t pi = fixed; pi < cn.paramTypes.size(); ++pi) {
                                        packItems.push_back(ts->toLegacyType(cn.paramTypes[pi]));
                                    }
                                    localPacks.typePacks[packElemPat.structName] = std::move(packItems);
                                }
                            } else if (!hasFnPack && pn.paramTypes.size() == cn.paramTypes.size()) {
                                fnMatch = true;
                                for (size_t pi = 0; pi < pn.paramTypes.size(); ++pi) {
                                    if (!matchPatternType(
                                            ts->toLegacyType(pn.paramTypes[pi]),
                                            ts->toLegacyType(cn.paramTypes[pi]),
                                            td->params,
                                            localBindings,
                                            &structs_,
                                            ts)) {
                                        fnMatch = false;
                                        break;
                                    }
                                }
                            }
                            if (fnMatch) {
                                if (td->requiresClause != nullptr) {
                                    SFINAEGuard sfinae(diagnostics_);
                                    if (!satisfiesConstraint(td->requiresClause, localBindings, { })) {
                                        continue;
                                    }
                                }
                                partialCands.push_back(PartialCand { td, std::move(localBindings), { }, std::move(localPacks) });
                                continue;
                            }
                        }
                    }
                }
                if (hasVariadicSpec) {
                    const size_t packPos = td->specializationArgs.size() - 1;
                    if (args.size() < packPos) {
                        continue;
                    }
                    std::unordered_map<std::string, Type> localBindings;
                    bool match = true;
                    for (size_t i = 0; i < packPos; ++i) {
                        if (!matchPatternType(td->specializationArgs[i], args[i], td->params, localBindings, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
                            match = false;
                            break;
                        }
                    }
                    if (!match) {
                        continue;
                    }
                    PackBindings localPacks;
                    const std::string packName = td->specializationArgs[packPos].structName;
                    std::vector<Type> packItems;
                    packItems.reserve(args.size() - packPos);
                    for (size_t i = packPos; i < args.size(); ++i) {
                        std::unordered_map<std::string, Type> elemBind;
                        Type pat = td->specializationArgs[packPos];
                        pat.isPackExpansion = false;
                        if (!matchPatternType(pat, args[i], td->params, elemBind, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
                            match = false;
                            break;
                        }
                        const auto eit = elemBind.find(packName);
                        packItems.push_back(eit != elemBind.end() ? eit->second : args[i]);
                    }
                    if (!match) {
                        continue;
                    }
                    localPacks.typePacks[packName] = std::move(packItems);
                    if (td->requiresClause != nullptr) {
                        SFINAEGuard sfinae(diagnostics_);
                        if (!satisfiesConstraint(td->requiresClause, localBindings, { })) {
                            continue;
                        }
                    }
                    partialCands.push_back(PartialCand { td, std::move(localBindings), { }, std::move(localPacks) });
                    continue;
                }
                const std::vector<Type> specArgs = padSpecArgs(td->specializationArgs);
                if (specArgs.size() != args.size()) {
                    continue;
                }
                std::unordered_map<std::string, Type> localBindings;
                std::unordered_map<std::string, int64_t> localVals;
                bool match = true;
                for (size_t i = 0; i < args.size(); ++i) {
                    if (matchPatternType(specArgs[i], args[i], td->params, localBindings, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
                        continue;
                    }
                    // [ISO/IEC 14882:2024 §13.7.6.1] Evaluate dependent alias/template-id spec args (e.g., enable_if_t<...>)
                    // under previously deduced bindings inside a SFINAE guard.
                    static thread_local int s_specArgEvalDepth = 0;
                    if (s_specArgEvalDepth < 8 && !localBindings.empty()
                        && (specArgs[i].hasTemplateArgs || !specArgs[i].templateArgs.empty() || !specArgs[i].memberTypeName.empty())) {
                        struct DepthScope {
                            int& d;
                            explicit DepthScope(int& v)
                                : d(v)
                            {
                                ++d;
                            }
                            ~DepthScope() { --d; }
                        } ds(s_specArgEvalDepth);
                        SFINAEGuard sfinae(diagnostics_);
                        const size_t beforeErrs = diagnostics_.snapshot();
                        const Type subSpec = substituteType(specArgs[i], localBindings, nullptr, &localVals, tu_);
                        if (!hasDependentFailure(subSpec)) {
                            const Type resSpec = resolveType(subSpec, td->scopeNamespaces);
                            if (diagnostics_.snapshot() == beforeErrs
                                && !hasDependentFailure(resSpec)
                                && resSpec.memberTypeName.empty() && !resSpec.hasTemplateArgs
                                && resSpec.templateArgs.empty()
                                && sameTemplateArgOrValue(resSpec, args[i])) {
                                continue;
                            }
                        }
                    }
                    match = false;
                    break;
                }
                if (!match) {
                    continue;
                }
                for (const TemplateParam& tp : td->params) {
                    if (!tp.isTypeParam) {
                        if (const auto lit = localBindings.find(tp.name); lit != localBindings.end()) {
                            localVals[tp.name] = parseNonTypeInt(lit->second);
                        }
                    }
                }
                if (td->requiresClause != nullptr) {
                    SFINAEGuard sfinae(diagnostics_);
                    if (!satisfiesConstraint(td->requiresClause, localBindings, localVals)) {
                        continue;
                    }
                }
                partialCands.push_back(PartialCand { td, std::move(localBindings), std::move(localVals), { } });
            }
            if (!partialCands.empty()) {
                break;
            }
        }
        if (partialCands.size() == 1) {
            chosen = partialCands[0].td;
            typeBindings = std::move(partialCands[0].types);
            valBindings = std::move(partialCands[0].vals);
            packBindings = std::move(partialCands[0].packs);
        } else if (partialCands.size() > 1) {
            size_t winnerIdx = partialCands.size();
            for (size_t i = 0; i < partialCands.size(); ++i) {
                bool beatsAll = true;
                for (size_t j = 0; j < partialCands.size(); ++j) {
                    if (i == j) {
                        continue;
                    }
                    const bool iMore = isMoreSpecializedPartialSpec(partialCands[i].td, partialCands[j].td, &structs_);
                    const bool jMore = isMoreSpecializedPartialSpec(partialCands[j].td, partialCands[i].td, &structs_);
                    if (iMore && !jMore) {
                        continue;
                    }
                    if (!iMore && !jMore) {
                        const bool iSub = subsumesConstraint(partialCands[i].td->requiresClause, partialCands[j].td->requiresClause);
                        const bool jSub = subsumesConstraint(partialCands[j].td->requiresClause, partialCands[i].td->requiresClause);
                        if (iSub && !jSub) {
                            continue;
                        }
                    }
                    beatsAll = false;
                    break;
                }
                if (beatsAll) {
                    winnerIdx = i;
                    break;
                }
            }
            if (winnerIdx == partialCands.size()) {
                diagnostics_.emitError(DiagnosticId::AmbiguousOverload, partialCands[0].td->location, tmplName);
                return "";
            }
            chosen = partialCands[winnerIdx].td;
            typeBindings = std::move(partialCands[winnerIdx].types);
            valBindings = std::move(partialCands[winnerIdx].vals);
            packBindings = std::move(partialCands[winnerIdx].packs);
        }
    }

    // 3. Fall back to primary template, preferring complete definitions over forward declarations.
    if (chosen == nullptr) {
        auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
            return evalConstExpr(defExpr, outV, &vals);
        };
        std::vector<Type> fwdArgs;
        std::unordered_map<std::string, Type> fwdTypes;
        std::unordered_map<std::string, int64_t> fwdVals;
        PackBindings fwdPacks;
        for (int exactPass = 0; exactPass < 2 && chosen == nullptr; ++exactPass) {
            for (const std::string& cand : nameCandidates) {
                for (TemplateDecl* td : templates_) {
                    const bool nameHit = (exactPass == 0) ? (td->qualifiedName == cand) : (td->name == cand);
                    if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                        || !nameHit
                        || td->isExplicitSpecialization || td->isPartialSpecialization) {
                        continue;
                    }
                    std::unordered_map<std::string, Type> localTypes;
                    std::unordered_map<std::string, int64_t> localVals;
                    PackBindings localPacks;
                    std::vector<Type> boundArgs = args;
                    const bool bound = bindTemplateParams(
                        td->params,
                        boundArgs,
                        localTypes,
                        localVals,
                        localPacks,
                        true,
                        [&](const Type& defT) { return resolveType(defT, td->scopeNamespaces); },
                        valEval,
                        tu_);
                    if (bound) {
                        if (td->templatedStruct != nullptr && td->templatedStruct->isForwardDecl) {
                            if (chosenForward == nullptr) {
                                chosenForward = td;
                                fwdArgs = std::move(boundArgs);
                                fwdTypes = std::move(localTypes);
                                fwdVals = std::move(localVals);
                                fwdPacks = std::move(localPacks);
                            }
                            continue;
                        }
                        chosen = td;
                        args = std::move(boundArgs);
                        typeBindings = std::move(localTypes);
                        valBindings = std::move(localVals);
                        packBindings = std::move(localPacks);
                        break;
                    }
                }
                if (chosen != nullptr) {
                    break;
                }
            }
        }
        if (chosen == nullptr && chosenForward != nullptr) {
            chosen = chosenForward;
            if (!fwdArgs.empty()) {
                args = std::move(fwdArgs);
                typeBindings = std::move(fwdTypes);
                valBindings = std::move(fwdVals);
                packBindings = std::move(fwdPacks);
            }
        }
    }

    if (chosen == nullptr) {
        return "";
    }

    if (chosen->requiresClause != nullptr) {
        bool hasDependentArg = false;
        for (const Type& arg : args) {
            if (arg.base == BaseTypeKind::TemplateParam) {
                hasDependentArg = true;
                break;
            }
        }
        if (hasDependentArg) {
            return "";
        }
        if (!satisfiesConstraint(chosen->requiresClause, typeBindings, valBindings)) {
            diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, chosen->location, chosen->qualifiedName);
            return "";
        }
    }

    std::string instKey = chosen->qualifiedName + "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(args[i]));
    }
    instKey.push_back('>');

    if (aliases_.contains(instKey)) {
        return instKey;
    }
    if (const auto sit = structs_.find(instKey); sit != structs_.end() && sit->second != nullptr) {
        if (!sit->second->isForwardDecl || (chosen->templatedStruct != nullptr && chosen->templatedStruct->isForwardDecl)) {
            return instKey;
        }
    }

    if (chosen->templatedAlias != nullptr) {
        const Type substitutedAlias = substituteType(chosen->templatedAlias->targetType, typeBindings, &packBindings, &valBindings, tu_);
        if (substitutedAlias.structName.find("::") != std::string::npos
            && substitutedAlias.structName.starts_with("__dependent_failure::")) {
            return "";
        }
        const Type resolvedAlias = resolveType(substitutedAlias, chosen->scopeNamespaces);
        if (!resolvedAlias.memberTypeName.empty()) {
            return "";
        }
        aliases_[instKey] = resolvedAlias;
        return instKey;
    }

    const StructDecl* tmplSd = chosen->templatedStruct;
    auto instSdOwned = std::make_unique<StructDecl>();
    StructDecl* instSd = instSdOwned.get();
    tu_->synthesizedNodes.push_back(std::move(instSdOwned));

    instSd->location = tmplSd->location;
    instSd->name = instKey;
    instSd->qualifiedName = instKey;
    instSd->baseStructName = tmplSd->baseStructName;
    instSd->memberUsings = tmplSd->memberUsings;
    instSd->templateSpecArgs = args;
    instSd->isFinal = tmplSd->isFinal;
    instSd->isPacked = tmplSd->isPacked;
    instSd->isNoDiscard = tmplSd->isNoDiscard;
    instSd->isDeprecated = tmplSd->isDeprecated;
    instSd->alignAsBytes = tmplSd->alignAsBytes;
    if (!tmplSd->alignAsTypes.empty()) {
        const std::vector<Type> expandedAligns = expandTypeList(
            tmplSd->alignAsTypes, typeBindings, &packBindings, &valBindings, tu_);
        for (const Type& at : expandedAligns) {
            const Type resolvedAt = resolveType(at, chosen->scopeNamespaces);
            const uint64_t a = typeSizeAndAlign(resolvedAt).second;
            if (a > instSd->alignAsBytes) {
                instSd->alignAsBytes = a;
            }
        }
    }
    instSd->isTemplateInstantiation = true;
    instSd->isForwardDecl = tmplSd->isForwardDecl;
    instSd->friendDecls = tmplSd->friendDecls;
    structs_[instKey] = instSd;
    if (instSd->isForwardDecl) {
        tu_->structs.push_back(instSd);
        return instKey;
    }
    instantiatingStructs_.insert(instSd);
    struct InstantiatingStructGuard {
        std::unordered_set<const StructDecl*>& set;
        const StructDecl* sd;
        bool active { true };
        void release()
        {
            if (active) {
                set.erase(sd);
                active = false;
            }
        }
        ~InstantiatingStructGuard() { release(); }
    } instGuard { instantiatingStructs_, instSd };

    // Expand variadic base class packs and resolve substituted base class types.
    for (const BaseClassSpec& bs : tmplSd->bases) {
        if (bs.isPackExpansion) {
            const std::string packName = findTypePackName(
                bs.baseType.base != BaseTypeKind::Void ? bs.baseType : [&]() {
                    Type tmp;
                    tmp.base = BaseTypeKind::Struct;
                    tmp.structName = bs.baseName;
                    return tmp;
                }(),
                packBindings);
            if (const auto pit = packBindings.typePacks.find(packName); pit != packBindings.typePacks.end()) {
                for (const Type& elemT : pit->second) {
                    BaseClassSpec expanded = bs;
                    expanded.isPackExpansion = false;
                    Type elemResolved = resolveType(elemT, chosen->scopeNamespaces);
                    expanded.baseType = elemResolved;
                    expanded.baseName = elemResolved.structName;
                    instSd->bases.push_back(std::move(expanded));
                }
                continue;
            }
        }
        BaseClassSpec copy = bs;
        copy.isPackExpansion = false;
        Type srcBaseT = bs.baseType;
        if (srcBaseT.structName.empty() && !bs.baseName.empty()) {
            srcBaseT.base = BaseTypeKind::Struct;
            srcBaseT.structName = bs.baseName;
        }
        Type resolvedBase = resolveType(substituteType(srcBaseT, typeBindings, &packBindings, &valBindings, tu_), chosen->scopeNamespaces);
        copy.baseType = resolvedBase;
        copy.baseName = resolvedBase.structName;
        instSd->bases.push_back(std::move(copy));
    }
    if (!instSd->bases.empty()) {
        instSd->baseStructName = instSd->bases[0].baseName;
    }

    // Expand variadic using-declarations such as `using Bases::operator()...;`.
    instSd->memberUsings.clear();
    for (UsingDecl* ud : tmplSd->memberUsings) {
        if (ud == nullptr) {
            continue;
        }
        if (ud->isPackExpansion && !ud->scopes.empty() && packBindings.typePacks.contains(ud->scopes[0])) {
            for (const Type& elemT : packBindings.typePacks.at(ud->scopes[0])) {
                auto uOwned = std::make_unique<UsingDecl>(*ud);
                uOwned->isPackExpansion = false;
                const Type resolvedBase = resolveType(elemT, chosen->scopeNamespaces);
                uOwned->scopes[0] = resolvedBase.structName;
                instSd->memberUsings.push_back(uOwned.get());
                tu_->synthesizedNodes.push_back(std::move(uOwned));
            }
            continue;
        }
        auto uOwned = std::make_unique<UsingDecl>(*ud);
        uOwned->isPackExpansion = false;
        if (!uOwned->scopes.empty()) {
            if (const auto bit = typeBindings.find(uOwned->scopes[0]); bit != typeBindings.end()) {
                uOwned->scopes[0] = bit->second.structName;
            }
        }
        instSd->memberUsings.push_back(uOwned.get());
        tu_->synthesizedNodes.push_back(std::move(uOwned));
    }

    {
        Type injectedType;
        injectedType.base = BaseTypeKind::Struct;
        injectedType.structName = instKey;
        typeBindings.try_emplace(tmplSd->name, injectedType);
        typeBindings.try_emplace(tmplSd->qualifiedName, injectedType);
    }

    // Pre-register nested class/union names before resolving member type aliases (e.g. OwnedFrame using FrameDeleter).
    const std::string nestedPrefix = tmplSd->qualifiedName + "::";
    std::vector<const StructDecl*> nestedBlueprints;
    std::vector<std::string> nestedInstKeys;
    {
        const size_t origStructCount = tu_->structs.size();
        for (size_t si = 0; si < origStructCount; ++si) {
            const StructDecl* cand = tu_->structs[si];
            if (cand != nullptr && !cand->isTemplateInstantiation
                && cand->qualifiedName.starts_with(nestedPrefix)) {
                nestedBlueprints.push_back(cand);
            }
        }
        nestedInstKeys.reserve(nestedBlueprints.size());
        for (const StructDecl* nb : nestedBlueprints) {
            const std::string relPath = nb->qualifiedName.substr(nestedPrefix.size());
            const std::string nInstKey = instKey + "::" + relPath;
            nestedInstKeys.push_back(nInstKey);
            Type nType { };
            nType.base = BaseTypeKind::Struct;
            nType.structName = nInstKey;
            typeBindings[nb->qualifiedName] = nType;
            aliases_[nInstKey] = nType;
            if (relPath.find("::") == std::string::npos) {
                typeBindings[nb->name] = nType;
            }
        }
    }

    // [ISO/IEC 14882:2024 §13.9.2] Bind member type aliases before resolving fields, constants, and methods.
    std::vector<std::string> instMemberNs = chosen->scopeNamespaces;
    if (std::find(instMemberNs.begin(), instMemberNs.end(), instKey) == instMemberNs.end()) {
        instMemberNs.push_back(instKey);
    }
    // Pre-clone member struct/alias templates before resolving member aliases and methods.
    const std::string srcMemberOwnerKey = chosen->specializationArgs.empty()
        ? tmplSd->qualifiedName
        : (tmplSd->qualifiedName + "<__spec_" + std::to_string(tmplSd->location.offset) + ">");
    {
        const size_t origTmplCount = templates_.size();
        for (size_t ti = 0; ti < origTmplCount; ++ti) {
            TemplateDecl* mtd = templates_[ti];
            if (mtd == nullptr) {
                continue;
            }
            const bool isMemberAliasOrStruct = mtd->templatedFunction == nullptr
                && (mtd->templatedAlias != nullptr || mtd->templatedStruct != nullptr)
                && !mtd->scopeNamespaces.empty()
                && mtd->scopeNamespaces.back() == srcMemberOwnerKey;
            if (!isMemberAliasOrStruct) {
                continue;
            }
            const std::string memberQual = instKey + "::" + mtd->name;
            bool alreadyClonedTypeTmpl = false;
            for (const TemplateDecl* existing : templates_) {
                if (existing != nullptr && existing->qualifiedName == memberQual) {
                    alreadyClonedTypeTmpl = true;
                    break;
                }
            }
            if (alreadyClonedTypeTmpl) {
                continue;
            }
            auto outerTypes = typeBindings;
            auto outerVals = valBindings;
            auto outerPacks = packBindings;
            if (!outerTypes.contains(tmplSd->name)) {
                Type injected { };
                injected.base = BaseTypeKind::Struct;
                injected.structName = instKey;
                outerTypes[tmplSd->name] = injected;
                outerTypes[tmplSd->qualifiedName] = std::move(injected);
            }
            for (const TemplateParam& tp : mtd->params) {
                outerTypes.erase(tp.name);
                outerVals.erase(tp.name);
                outerPacks.typePacks.erase(tp.name);
                outerPacks.valPacks.erase(tp.name);
            }
            auto mtdOwned = std::make_unique<TemplateDecl>(*mtd);
            TemplateDecl* clonedTd = mtdOwned.get();
            tu_->synthesizedNodes.push_back(std::move(mtdOwned));
            clonedTd->qualifiedName = memberQual;
            clonedTd->scopeNamespaces = instMemberNs;
            for (TemplateParam& tp : clonedTd->params) {
                if (tp.isTypeParam && tp.defaultType.base != BaseTypeKind::Void) {
                    tp.defaultType = substituteType(tp.defaultType, outerTypes, &outerPacks, &outerVals, tu_);
                }
            }
            clonedTd->requiresClause = cloneExpr(mtd->requiresClause, outerTypes, outerVals, tu_, &outerPacks);
            if (mtd->templatedAlias != nullptr) {
                auto aliasOwned = std::make_unique<TypeAliasDecl>(*mtd->templatedAlias);
                TypeAliasDecl* clonedAlias = aliasOwned.get();
                tu_->synthesizedNodes.push_back(std::move(aliasOwned));
                clonedAlias->qualifiedName = memberQual;
                clonedAlias->targetType = substituteType(mtd->templatedAlias->targetType, outerTypes, &outerPacks, &outerVals, tu_);
                clonedTd->templatedAlias = clonedAlias;
            } else if (mtd->templatedStruct != nullptr) {
                const StructDecl* srcSd = mtd->templatedStruct;
                auto sdOwned = std::make_unique<StructDecl>(*srcSd);
                StructDecl* clonedSd = sdOwned.get();
                tu_->synthesizedNodes.push_back(std::move(sdOwned));
                clonedSd->qualifiedName = memberQual;
                clonedSd->fields.clear();
                for (const StructField& f : srcSd->fields) {
                    StructField cf = f;
                    cf.type = substituteType(f.type, outerTypes, &outerPacks, &outerVals, tu_);
                    cf.ownerStruct = memberQual;
                    cf.defaultInit = cloneExpr(f.defaultInit, outerTypes, outerVals, tu_, &outerPacks);
                    clonedSd->fields.push_back(std::move(cf));
                }
                clonedSd->staticConstants.clear();
                for (const VarDeclStmt* sc : srcSd->staticConstants) {
                    auto scOwned = std::make_unique<VarDeclStmt>(*sc);
                    scOwned->richType = substituteType(sc->richType, outerTypes, &outerPacks, &outerVals, tu_);
                    scOwned->initializer = cloneExpr(sc->initializer, outerTypes, outerVals, tu_, &outerPacks);
                    clonedSd->staticConstants.push_back(scOwned.get());
                    tu_->synthesizedNodes.push_back(std::move(scOwned));
                }
                clonedSd->methods.clear();
                for (const FunctionDecl* sm : srcSd->methods) {
                    auto smOwned = std::make_unique<FunctionDecl>(*sm);
                    FunctionDecl* csm = smOwned.get();
                    tu_->synthesizedNodes.push_back(std::move(smOwned));
                    csm->ownerStruct = memberQual;
                    csm->qualifiedName = memberQual + "::" + (csm->isConstructor ? std::string("__ctor") : csm->name);
                    csm->scopeNamespaces = clonedTd->scopeNamespaces;
                    csm->returnRichType = substituteType(sm->returnRichType, outerTypes, &outerPacks, &outerVals, tu_);
                    csm->returnType = csm->returnRichType.toTypeKind();
                    for (ParamDecl& p : csm->params) {
                        p.richType = substituteType(p.richType, outerTypes, &outerPacks, &outerVals, tu_);
                        p.type = p.richType.toTypeKind();
                        p.defaultValue = cloneExpr(p.defaultValue, outerTypes, outerVals, tu_, &outerPacks);
                    }
                    csm->body = dynamic_cast<CompoundStmt*>(cloneStmt(sm->body, outerTypes, outerVals, tu_, &outerPacks));
                    clonedSd->methods.push_back(csm);
                }
                clonedTd->templatedStruct = clonedSd;
            }
            templates_.push_back(clonedTd);
            tu_->templates.push_back(clonedTd);
        }
    }
    // [ISO/IEC 14882:2024 §13.9.2] Pass 1: resolve member type aliases that do not depend on static constants
    // (e.g., `using size_type = size_t;` needed by `static constexpr size_type npos = ...`).
    std::vector<const VarDeclStmt*> deferredAliases;
    for (const VarDeclStmt* sc : tmplSd->staticConstants) {
        if (!sc->name.starts_with("__type_alias__:")) {
            continue;
        }
        const std::string aliasShort = sc->name.substr(15);
        const Type subT = substituteType(sc->richType, typeBindings, &packBindings, &valBindings, tu_);
        if (subT.structName.starts_with("__dependent_failure::")) {
            return "";
        }
        // Defer aliases containing template arguments (e.g., `using type = ratio<num, den>;`) until static constants evaluate.
        if (subT.hasTemplateArgs || !subT.templateArgs.empty() || subT.nonTypeExpr != nullptr) {
            deferredAliases.push_back(sc);
            continue;
        }
        const Type aliased = resolveType(subT, chosen->scopeNamespaces);
        if (!aliased.hasTemplateArgs && aliased.templateArgs.empty() && aliased.memberTypeName.empty()) {
            aliases_[instKey + "::" + aliasShort] = aliased;
            typeBindings[aliasShort] = aliased;
        } else {
            deferredAliases.push_back(sc);
        }
    }
    // Pass 2: evaluate non-alias static constexpr constants so array bounds and deferred aliases observe them.
    for (const VarDeclStmt* sc : tmplSd->staticConstants) {
        if (sc->name.starts_with("__type_alias__:")) {
            continue;
        }
        auto scOwned = std::make_unique<VarDeclStmt>(*sc);
        scOwned->richType = resolveType(
            substituteType(sc->richType, typeBindings, &packBindings),
            chosen->scopeNamespaces);
        scOwned->type = scOwned->richType.toTypeKind();
        scOwned->initializer = cloneExpr(sc->initializer, typeBindings, valBindings, tu_, &packBindings);
        VarDeclStmt* scRaw = scOwned.get();
        tu_->synthesizedNodes.push_back(std::move(scOwned));
        instSd->staticConstants.push_back(scRaw);
        if (scRaw->initializer != nullptr) {
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            activeNamespaces_ = chosen->scopeNamespaces;
            activeStruct_ = instKey;
            if (analyzeExpr(scRaw->initializer)) {
                int64_t val = 0;
                if (evalConstExpr(scRaw->initializer, val)) {
                    constants_[instKey + "::" + scRaw->name] = val;
                    valBindings[scRaw->name] = val;
                }
            }
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
        }
    }
    // Pass 3: resolve aliases that depend on evaluated static constants (e.g., `using type = ratio<num, den>;`).
    for (const VarDeclStmt* sc : deferredAliases) {
        const std::string aliasShort = sc->name.substr(15);
        const Type subT = substituteType(sc->richType, typeBindings, &packBindings, &valBindings, tu_);
        if (subT.structName.starts_with("__dependent_failure::")) {
            return "";
        }
        const Type aliased = resolveType(subT, chosen->scopeNamespaces);
        aliases_[instKey + "::" + aliasShort] = aliased;
        typeBindings[aliasShort] = aliased;
    }

    // [ISO/IEC 14882:2024 §13.9.2] Instantiate nested class/union members of a class template specialization.
    struct InstantiatedNestedInfo {
        std::string srcOwnerQual;
        std::string srcOwnerShort;
        std::string dstOwnerQual;
        const StructDecl* dstOwnerSd { nullptr };
        std::vector<std::string> dstScopeNs;
    };
    std::vector<InstantiatedNestedInfo> instNestedInfos;
    {
        for (size_t ni = 0; ni < nestedBlueprints.size(); ++ni) {
            const StructDecl* nb = nestedBlueprints[ni];
            const std::string& nInstKey = nestedInstKeys[ni];
            if (structs_.contains(nInstKey)) {
                continue;
            }
            auto nOwned = std::make_unique<StructDecl>();
            StructDecl* nInst = nOwned.get();
            tu_->synthesizedNodes.push_back(std::move(nOwned));
            nInst->location = nb->location;
            nInst->name = nb->name;
            nInst->qualifiedName = nInstKey;
            nInst->isClass = nb->isClass;
            nInst->isUnion = nb->isUnion;
            nInst->isPacked = nb->isPacked;
            nInst->alignAsBytes = nb->alignAsBytes;
            nInst->alignAsExpr = cloneExpr(nb->alignAsExpr, typeBindings, valBindings, tu_, &packBindings);
            nInst->isFinal = nb->isFinal;
            nInst->isTemplateInstantiation = true;
            nInst->bases = nb->bases;
            nInst->baseStructName = nb->baseStructName;
            nInst->friendDecls = nb->friendDecls;
            nInst->friendFunctions = nb->friendFunctions;
            // [ISO/IEC 14882:2024 §13.9.2] Include enclosing and nested instantiated class scopes when resolving member types.
            std::vector<std::string> nInstMemberNs = instMemberNs;
            nInstMemberNs.push_back(nInstKey);
            for (const VarDeclStmt* sc : nb->staticConstants) {
                if (sc->name.starts_with("__type_alias__:")) {
                    const std::string aliasShort = sc->name.substr(15);
                    const Type subT = substituteType(sc->richType, typeBindings, &packBindings);
                    if (!subT.structName.starts_with("__dependent_failure::")) {
                        aliases_[nInstKey + "::" + aliasShort] = resolveType(subT, nInstMemberNs);
                    }
                    continue;
                }
                auto scOwned = std::make_unique<VarDeclStmt>(*sc);
                scOwned->richType = resolveType(
                    substituteType(sc->richType, typeBindings, &packBindings),
                    nInstMemberNs);
                scOwned->type = scOwned->richType.toTypeKind();
                scOwned->initializer = cloneExpr(sc->initializer, typeBindings, valBindings, tu_, &packBindings);
                VarDeclStmt* scRaw = scOwned.get();
                tu_->synthesizedNodes.push_back(std::move(scOwned));
                nInst->staticConstants.push_back(scRaw);
            }
            for (const StructField& f : nb->fields) {
                StructField cf = f;
                cf.type = resolveType(substituteType(f.type, typeBindings, &packBindings), nInstMemberNs);
                cf.ownerStruct = nInstKey;
                cf.defaultInit = cloneExpr(f.defaultInit, typeBindings, valBindings, tu_, &packBindings);
                nInst->fields.push_back(std::move(cf));
            }
            structs_[nInstKey] = nInst;
            layoutStruct(nInst);
            for (const FunctionDecl* nm : nb->methods) {
                auto nmOwned = std::make_unique<FunctionDecl>();
                FunctionDecl* cnm = nmOwned.get();
                tu_->synthesizedNodes.push_back(std::move(nmOwned));
                cnm->location = nm->location;
                cnm->name = nm->isConstructor ? nInstKey : nm->name;
                cnm->qualifiedName = nInstKey + "::" + (nm->isConstructor ? std::string("__ctor") : nm->name);
                cnm->returnRichType = resolveType(
                    substituteType(nm->returnRichType, typeBindings, &packBindings),
                    nInstMemberNs);
                cnm->returnType = cnm->returnRichType.toTypeKind();
                cnm->linkage = LinkageKind::CPlusPlus;
                cnm->isInline = true;
                cnm->isConstexpr = nm->isConstexpr;
                cnm->isConsteval = nm->isConsteval;
                cnm->isStatic = nm->isStatic;
                cnm->isMemberMethod = nm->isMemberMethod;
                cnm->isConstMethod = nm->isConstMethod;
                cnm->refQualifier = nm->refQualifier;
                cnm->isConstructor = nm->isConstructor;
                cnm->isDestructor = nm->isDestructor;
                cnm->isNoexcept = nm->isNoexcept;
                cnm->access = nm->access;
                cnm->ownerStruct = nInstKey;
                cnm->scopeNamespaces = nInstMemberNs;
                cnm->isDeclarationOnly = nm->isDeclarationOnly;
                cnm->isDeleted = nm->isDeleted;
                cnm->isDefaulted = nm->isDefaulted;
                PackBindings nMethodPacks = packBindings;
                std::vector<Type> npTypes;
                expandFunctionParams(
                    nm->params,
                    typeBindings,
                    nMethodPacks,
                    cnm->params,
                    npTypes,
                    [&](const Type& t) { return resolveType(t, nInstMemberNs); },
                    &valBindings,
                    tu_);
                for (ParamDecl& cp : cnm->params) {
                    if (cp.defaultValue != nullptr) {
                        cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &nMethodPacks);
                    }
                }
                for (const MemberInit& mi : nm->memberInits) {
                    MemberInit cmi;
                    cmi.memberName = mi.memberName;
                    if (!mi.args.empty()) {
                        for (const Expr* a : mi.args) {
                            cmi.args.push_back(cloneExpr(a, typeBindings, valBindings, tu_, &nMethodPacks));
                        }
                        cmi.value = cmi.args[0];
                    } else {
                        cmi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &nMethodPacks);
                    }
                    cnm->memberInits.push_back(std::move(cmi));
                }
                cnm->body = dynamic_cast<CompoundStmt*>(cloneStmt(nm->body, typeBindings, valBindings, tu_, &nMethodPacks));
                const std::string nFuncKey = cnm->isConstructor
                    ? (cnm->qualifiedName + "#" + std::to_string(cnm->params.size()))
                    : cnm->qualifiedName;
                FunctionSignature nSig {
                    cnm->returnRichType,
                    std::move(npTypes),
                    cnm->linkage,
                    !cnm->isDeclarationOnly,
                    cnm->isConstexpr || cnm->isConsteval,
                    cnm->isMemberMethod,
                    cnm->ownerStruct,
                    cnm,
                    cnm->isConstMethod
                };
                overloads_[cnm->qualifiedName].push_back(nSig);
                if (!cnm->isConstructor && cnm->isConstMethod) {
                    functions_[nFuncKey + "#const"] = nSig;
                    if (!functions_.contains(nFuncKey)) {
                        functions_[nFuncKey] = std::move(nSig);
                    }
                } else {
                    functions_[nFuncKey] = std::move(nSig);
                }
                if (cnm->isDestructor) {
                    nInst->destructor = cnm;
                    nInst->hasDestructor = true;
                }
                nInst->methods.push_back(cnm);
            }
            declareImplicitSpecialMembers(nInst);
            tu_->structs.push_back(nInst);
            instNestedInfos.push_back(InstantiatedNestedInfo {
                nb->qualifiedName,
                nb->name,
                nInstKey,
                nInst,
                nInstMemberNs });
        }
    }

    std::vector<StructField> resolvedOwnFields;
    resolvedOwnFields.reserve(tmplSd->fields.size());
    for (const StructField& f : tmplSd->fields) {
        StructField cf = f;
        cf.type = resolveType(substituteType(f.type, typeBindings, &packBindings, &valBindings, tu_), chosen->scopeNamespaces);
        if (!cf.type.arrayLengthParam.empty()) {
            const auto vit = valBindings.find(cf.type.arrayLengthParam);
            if (vit != valBindings.end() && vit->second >= 0) {
                cf.type.arrayLength = static_cast<uint64_t>(vit->second);
            }
            cf.type.arrayLengthParam.clear();
        }
        if (cf.type.arrayLength == 0 && cf.type.arrayLengthExpr != nullptr) {
            Expr* clonedBound = cloneExpr(cf.type.arrayLengthExpr, typeBindings, valBindings, tu_, &packBindings);
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            activeNamespaces_ = chosen->scopeNamespaces;
            activeStruct_ = instKey;
            if (clonedBound != nullptr && analyzeExpr(clonedBound)) {
                int64_t arrLen = 0;
                if (evalConstExpr(clonedBound, arrLen) && arrLen > 0) {
                    cf.type.arrayLength = static_cast<uint64_t>(arrLen);
                }
            }
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
            cf.type.arrayLengthExpr = nullptr;
        }
        cf.defaultInit = cloneExpr(f.defaultInit, typeBindings, valBindings, tu_, &packBindings);
        resolvedOwnFields.push_back(std::move(cf));
    }

    instGuard.release();
    instSd->fields = std::move(resolvedOwnFields);
    declaredOwnFields_[instSd] = instSd->fields;
    structs_[instKey] = instSd;
    laidOutStructs_.erase(instSd);
    layoutStruct(instSd);
    if (const auto depIt = deferredRelayoutDependents_.find(instSd); depIt != deferredRelayoutDependents_.end()) {
        std::vector<StructDecl*> deps = std::move(depIt->second);
        deferredRelayoutDependents_.erase(depIt);
        for (StructDecl* dep : deps) {
            if (dep != nullptr && !instantiatingStructs_.contains(dep)) {
                laidOutStructs_.erase(dep);
                layoutStruct(dep);
            }
        }
    }

    // Clone and evaluate class-scope static_assert declarations for the concrete specialization.
    for (const StaticAssertDecl* sa : tmplSd->staticAsserts) {
        if (sa == nullptr) {
            continue;
        }
        auto saOwned = std::make_unique<StaticAssertDecl>(*sa);
        saOwned->condition = cloneExpr(sa->condition, typeBindings, valBindings, tu_, &packBindings);
        StaticAssertDecl* saRaw = saOwned.get();
        tu_->synthesizedNodes.push_back(std::move(saOwned));
        instSd->staticAsserts.push_back(saRaw);
        const auto savedNs = activeNamespaces_;
        const std::string savedStruct = activeStruct_;
        activeNamespaces_ = chosen->scopeNamespaces;
        activeStruct_ = instKey;
        const bool analyzed = (saRaw->condition != nullptr) && analyzeExpr(saRaw->condition);
        int64_t condVal = 0;
        const bool okVal = analyzed && evalConstExpr(saRaw->condition, condVal) && (condVal != 0);
        activeNamespaces_ = savedNs;
        activeStruct_ = savedStruct;
        if (!okVal) {
            diagnostics_.emitError(DiagnosticId::StaticAssertFailed, saRaw->location, saRaw->message);
            return "";
        }
    }

    bool selectedDtorConstrained = false;
    std::vector<FunctionDecl*> synthEqMethods;
    for (const FunctionDecl* m : tmplSd->methods) {
        if (m->requiresClause != nullptr) {
            // [ISO/IEC 14882:2024 §11.4.4/6] Skip constrained special members and methods whose constraint fails.
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            activeNamespaces_ = chosen->scopeNamespaces;
            activeStruct_ = instKey;
            bool satisfied = false;
            {
                SFINAEGuard sfinae(diagnostics_);
                satisfied = satisfiesConstraint(m->requiresClause, typeBindings, valBindings);
            }
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
            if (!satisfied) {
                continue;
            }
        }
        auto mOwned = std::make_unique<FunctionDecl>();
        FunctionDecl* cm = mOwned.get();
        tu_->synthesizedNodes.push_back(std::move(mOwned));

        cm->location = m->location;
        cm->name = m->isConstructor ? instKey : m->name;
        cm->qualifiedName = instKey + "::" + (m->isConstructor ? std::string("__ctor") : m->name);
        cm->returnRichType = resolveType(
            substituteType(m->returnRichType, typeBindings, &packBindings, &valBindings, tu_),
            instMemberNs);
        cm->returnType = cm->returnRichType.toTypeKind();
        cm->linkage = LinkageKind::CPlusPlus;
        cm->isInline = true;
        cm->isConstexpr = m->isConstexpr;
        cm->isConsteval = m->isConsteval;
        cm->isStatic = m->isStatic;
        cm->isMemberMethod = m->isMemberMethod;
        cm->isConstMethod = m->isConstMethod;
        cm->refQualifier = m->refQualifier;
        cm->isConstructor = m->isConstructor;
        cm->isDestructor = m->isDestructor;
        cm->isVirtual = m->isVirtual;
        cm->isOverride = m->isOverride;
        cm->isFinal = m->isFinal;
        cm->isPureVirtual = m->isPureVirtual;
        cm->isNoexcept = m->isNoexcept;
        cm->noexceptExpr = cloneExpr(m->noexceptExpr, typeBindings, valBindings, tu_, &packBindings);
        cm->isExplicit = m->isExplicit;
        cm->explicitCond = cloneExpr(m->explicitCond, typeBindings, valBindings, tu_, &packBindings);
        cm->isNoDiscard = m->isNoDiscard;
        cm->isDeprecated = m->isDeprecated;
        cm->access = m->access;
        cm->vtableSlot = m->vtableSlot;
        cm->ownerStruct = instKey;
        cm->scopeNamespaces = chosen->scopeNamespaces;
        cm->isDeclarationOnly = m->isDeclarationOnly;
        cm->isDeleted = m->isDeleted;
        cm->isDefaulted = m->isDefaulted;

        PackBindings methodPacks = packBindings;
        std::vector<Type> pTypes;
        expandFunctionParams(
            m->params,
            typeBindings,
            methodPacks,
            cm->params,
            pTypes,
            [&](const Type& t) { return resolveType(t, instMemberNs); },
            &valBindings,
            tu_);
        for (ParamDecl& cp : cm->params) {
            if (cp.defaultValue != nullptr) {
                cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &methodPacks);
            }
        }
        for (const MemberInit& mi : m->memberInits) {
            if (mi.isPackExpansion && methodPacks.typePacks.contains(mi.memberName)) {
                const auto& baseTypes = methodPacks.typePacks.at(mi.memberName);
                size_t packArgLen = 0;
                const bool hasArgPack = !mi.args.empty() && findPackLengthInExpr(mi.args[0], methodPacks, packArgLen)
                    && packArgLen == baseTypes.size();
                for (size_t bi = 0; bi < baseTypes.size(); ++bi) {
                    MemberInit emi;
                    emi.memberName = resolveType(baseTypes[bi], chosen->scopeNamespaces).structName;
                    if (hasArgPack) {
                        std::unordered_map<std::string, Type> localTypes;
                        std::unordered_map<std::string, int64_t> localVals;
                        PackBindings localPacks;
                        bindPackElement(
                            bi, packArgLen, typeBindings, valBindings, methodPacks, localTypes, localVals, localPacks);
                        emi.value = cloneExpr(mi.value, localTypes, localVals, tu_, &localPacks);
                        emi.args.push_back(emi.value);
                    } else {
                        emi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &methodPacks);
                        emi.args.push_back(emi.value);
                    }
                    cm->memberInits.push_back(std::move(emi));
                }
                continue;
            }
            MemberInit cmi;
            cmi.memberName = mi.memberName;
            // [ISO/IEC 14882:2024 §11.9.3] Resolve base-class alias in cloned constructor mem-initializer.
            if (cm->isConstructor) {
                bool isOwnField = false;
                for (const StructField& f : instSd->fields) {
                    if (f.name == cmi.memberName) {
                        isOwnField = true;
                        break;
                    }
                }
                if (!isOwnField) {
                    if (const auto bit = typeBindings.find(cmi.memberName);
                        bit != typeBindings.end() && bit->second.base == BaseTypeKind::Struct
                        && !bit->second.isPointer() && !bit->second.isReference
                        && structs_.contains(bit->second.structName)) {
                        cmi.memberName = bit->second.structName;
                    }
                }
            }
            if (!mi.args.empty()) {
                for (const Expr* a : mi.args) {
                    cmi.args.push_back(cloneExpr(a, typeBindings, valBindings, tu_, &methodPacks));
                }
                cmi.value = cmi.args[0];
            } else {
                cmi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &methodPacks);
            }
            cm->memberInits.push_back(std::move(cmi));
        }
        cm->body = dynamic_cast<CompoundStmt*>(cloneStmt(m->body, typeBindings, valBindings, tu_, &methodPacks));
        if (cm->isDefaulted && (cm->name == "operator==" || cm->name == "operator<=>")) {
            synthesizeDefaultedComparison(cm, instKey);
        }
        if (cm->isDefaulted && cm->name == "operator<=>") {
            bool hasEq = false;
            for (const FunctionDecl* other : tmplSd->methods) {
                if (other != nullptr && other->name == "operator=="
                    && other->params.size() == cm->params.size()
                    && other->isConstMethod == cm->isConstMethod) {
                    hasEq = true;
                    break;
                }
            }
            if (!hasEq) {
                auto eqOwned = std::make_unique<FunctionDecl>();
                FunctionDecl* eqFn = eqOwned.get();
                eqFn->location = cm->location;
                eqFn->name = "operator==";
                eqFn->qualifiedName = instKey + "::operator==";
                eqFn->returnRichType = Type::fromTypeKind(TypeKind::Bool);
                eqFn->returnType = TypeKind::Bool;
                eqFn->isDefaulted = true;
                eqFn->isInline = true;
                eqFn->isConstexpr = cm->isConstexpr;
                eqFn->isNoexcept = cm->isNoexcept;
                eqFn->isMemberMethod = true;
                eqFn->isConstMethod = cm->isConstMethod;
                eqFn->ownerStruct = instKey;
                eqFn->scopeNamespaces = chosen->scopeNamespaces;
                eqFn->params = cm->params;
                auto bodyOwned = std::make_unique<CompoundStmt>();
                bodyOwned->location = cm->location;
                eqFn->body = bodyOwned.get();
                tu_->synthesizedNodes.push_back(std::move(bodyOwned));
                tu_->synthesizedNodes.push_back(std::move(eqOwned));
                synthEqMethods.push_back(eqFn);
            }
        }
        if (cm->isDefaulted && cm->name == "operator=") {
            synthesizeDefaultedAssign(cm, instKey);
        }

        const std::string funcKey = cm->isConstructor
            ? (cm->qualifiedName + "#" + std::to_string(cm->params.size()))
            : cm->qualifiedName;
        FunctionSignature sig {
            cm->returnRichType,
            std::move(pTypes),
            cm->linkage,
            !cm->isDeclarationOnly,
            cm->isConstexpr || cm->isConsteval,
            cm->isMemberMethod,
            cm->ownerStruct,
            cm,
            cm->isConstMethod
        };
        overloads_[cm->qualifiedName].push_back(sig);
        if (!cm->isConstructor && cm->isConstMethod) {
            functions_[funcKey + "#const"] = sig;
            if (!functions_.contains(funcKey)) {
                functions_[funcKey] = std::move(sig);
            }
        } else {
            functions_[funcKey] = std::move(sig);
        }
        if (cm->isDestructor) {
            if (instSd->destructor == nullptr || (m->requiresClause != nullptr && !selectedDtorConstrained)) {
                if (instSd->destructor != nullptr) {
                    const FunctionDecl* oldDtor = instSd->destructor;
                    instSd->methods.erase(
                        std::remove(instSd->methods.begin(), instSd->methods.end(), oldDtor),
                        instSd->methods.end());
                }
                instSd->destructor = cm;
                instSd->hasDestructor = !cm->isDefaulted || !cm->isDeleted;
                selectedDtorConstrained = (m->requiresClause != nullptr);
            } else {
                continue;
            }
        }
        instSd->methods.push_back(cm);
    }
    for (FunctionDecl* eqFn : synthEqMethods) {
        std::vector<Type> eqPTypes;
        for (const ParamDecl& p : eqFn->params) {
            eqPTypes.push_back(p.richType);
        }
        synthesizeDefaultedComparison(eqFn, instKey);
        FunctionSignature eqSig {
            eqFn->returnRichType,
            std::move(eqPTypes),
            eqFn->linkage,
            true,
            eqFn->isConstexpr,
            true,
            instKey,
            eqFn,
            eqFn->isConstMethod
        };
        overloads_[eqFn->qualifiedName].push_back(eqSig);
        if (eqFn->isConstMethod) {
            functions_[eqFn->qualifiedName + "#const"] = eqSig;
        }
        if (!functions_.contains(eqFn->qualifiedName)) {
            functions_[eqFn->qualifiedName] = std::move(eqSig);
        }
        instSd->methods.push_back(eqFn);
    }

    // [ISO/IEC 14882:2024 §6.5.4 / §11.8.4] Instantiate hidden friend functions for this specialization.
    for (const FunctionDecl* f : tmplSd->friendFunctions) {
        if (f == nullptr) {
            continue;
        }
        auto fOwned = std::make_unique<FunctionDecl>();
        FunctionDecl* cf = fOwned.get();
        tu_->synthesizedNodes.push_back(std::move(fOwned));

        std::string enclosingPrefix;
        for (size_t ni = 0; ni < chosen->scopeNamespaces.size(); ++ni) {
            if (ni > 0) {
                enclosingPrefix.append("::");
            }
            enclosingPrefix.append(chosen->scopeNamespaces[ni]);
        }

        cf->location = f->location;
        cf->name = f->name;
        cf->qualifiedName = enclosingPrefix.empty() ? f->name : (enclosingPrefix + "::" + f->name);
        cf->returnRichType = resolveType(
            substituteType(f->returnRichType, typeBindings, &packBindings, &valBindings, tu_),
            instMemberNs);
        cf->returnType = cf->returnRichType.toTypeKind();
        cf->linkage = LinkageKind::CPlusPlus;
        cf->isInline = true;
        cf->isConstexpr = f->isConstexpr;
        cf->isConsteval = f->isConsteval;
        cf->isFriend = true;
        cf->isMemberMethod = false;
        cf->isNoexcept = f->isNoexcept;
        cf->noexceptExpr = cloneExpr(f->noexceptExpr, typeBindings, valBindings, tu_, &packBindings);
        cf->isVariadic = f->isVariadic;
        cf->ownerStruct = instKey;
        cf->access = f->access;
        cf->scopeNamespaces = chosen->scopeNamespaces;
        cf->isDeclarationOnly = f->isDeclarationOnly;
        cf->isDeleted = f->isDeleted;
        cf->isDefaulted = f->isDefaulted;

        PackBindings friendPacks = packBindings;
        std::vector<Type> pTypes;
        expandFunctionParams(
            f->params,
            typeBindings,
            friendPacks,
            cf->params,
            pTypes,
            [&](const Type& t) { return resolveType(t, instMemberNs); },
            &valBindings,
            tu_);
        for (ParamDecl& cp : cf->params) {
            if (cp.defaultValue != nullptr) {
                cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &friendPacks);
            }
        }
        cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(f->body, typeBindings, valBindings, tu_, &friendPacks));

        FunctionSignature sig {
            cf->returnRichType,
            std::move(pTypes),
            cf->linkage,
            !cf->isDeclarationOnly,
            cf->isConstexpr || cf->isConsteval,
            false,
            instKey,
            cf,
            false
        };
        overloads_[cf->qualifiedName].push_back(sig);
        if (!functions_.contains(cf->qualifiedName)) {
            functions_[cf->qualifiedName] = std::move(sig);
        }
        instSd->friendDecls.push_back(cf->name);
        instSd->friendFunctions.push_back(cf);
        scopeGraph_.registerHiddenFriend(instKey, cf);
    }

    // [ISO/IEC 14882:2024 §6.4.7 / §11.4.1] Evaluate NSDMIs and conditional noexcept(expr) in complete-class context.
    {
        const auto savedNs = activeNamespaces_;
        const std::string savedStruct = activeStruct_;
        activeNamespaces_ = chosen->scopeNamespaces;
        activeStruct_ = instKey;
        auto evalNoexcept = [&](FunctionDecl* fn) {
            if (fn == nullptr) {
                return;
            }
            if (fn->noexceptExpr != nullptr) {
                const size_t savedDiags = diagnostics_.snapshot();
                int64_t val = 0;
                if (analyzeExpr(fn->noexceptExpr) && evalConstExpr(fn->noexceptExpr, val)) {
                    fn->isNoexcept = (val != 0);
                }
                diagnostics_.restore(savedDiags);
                fn->noexceptExpr = nullptr;
            }
            if (fn->isExplicit && fn->explicitCond != nullptr) {
                const size_t savedDiags = diagnostics_.snapshot();
                int64_t val = 1;
                if (analyzeExpr(fn->explicitCond) && evalConstExpr(fn->explicitCond, val)) {
                    fn->isExplicit = (val != 0);
                }
                diagnostics_.restore(savedDiags);
                fn->explicitCond = nullptr;
            }
        };
        for (FunctionDecl* cm : instSd->methods) {
            evalNoexcept(cm);
        }
        for (FunctionDecl* cf : instSd->friendFunctions) {
            evalNoexcept(cf);
        }
        for (StructField& cf : instSd->fields) {
            if (cf.defaultInit != nullptr) {
                analyzeExpr(cf.defaultInit);
                if (auto* il = dynamic_cast<InitListExpr*>(cf.defaultInit); il != nullptr && il->typeName.empty()) {
                    il->richType = cf.type;
                    il->inferredType = cf.type.toTypeKind();
                }
            }
        }
        activeNamespaces_ = savedNs;
        activeStruct_ = savedStruct;
    }

    // Recompute struct and polymorphic layout after cloned methods are attached.
    bool hasVirtualMethod = false;
    for (const FunctionDecl* m : instSd->methods) {
        if (m != nullptr && (m->isVirtual || m->isOverride || m->isPureVirtual)) {
            hasVirtualMethod = true;
            break;
        }
    }
    if (instSd->isAbstract || instSd->isPolymorphic || hasVirtualMethod) {
        laidOutStructs_.erase(instSd);
        layoutStruct(instSd);
    }

    // [ISO/IEC 14882:2024 §13.9.2] Clone member function templates for the outer class and each instantiated nested struct.
    auto cloneMemberFuncTemplates = [&](const std::string& srcOwnerQual,
                                        const std::string& srcOwnerShort,
                                        const std::string& dstOwnerQual,
                                        const StructDecl* dstOwnerSd,
                                        const std::vector<std::string>& dstScopeNs) {
        const size_t origTmplCount = templates_.size();
        for (size_t ti = 0; ti < origTmplCount; ++ti) {
            TemplateDecl* mtd = templates_[ti];
            if (mtd == nullptr) {
                continue;
            }
            if (mtd->templatedFunction == nullptr
                || mtd->templatedFunction->ownerStruct != srcOwnerQual) {
                continue;
            }
            const std::string memberQual = mtd->templatedFunction->isConstructor
                ? (dstOwnerQual + "::__ctor")
                : (dstOwnerQual + "::" + mtd->name);
            bool alreadyCloned = false;
            for (const TemplateDecl* existing : templates_) {
                if (existing != nullptr && existing->qualifiedName == memberQual
                    && existing->params.size() == mtd->params.size()
                    && existing->templatedFunction != nullptr
                    && existing->templatedFunction->params.size() == mtd->templatedFunction->params.size()
                    && existing->location.line == mtd->location.line
                    && existing->location.column == mtd->location.column) {
                    alreadyCloned = true;
                    break;
                }
            }
            if (alreadyCloned) {
                continue;
            }

            auto outerTypes = typeBindings;
            auto outerVals = valBindings;
            auto outerPacks = packBindings;
            if (!outerTypes.contains(tmplSd->name)) {
                Type injected { };
                injected.base = BaseTypeKind::Struct;
                injected.structName = instKey;
                outerTypes[tmplSd->name] = std::move(injected);
            }
            if (srcOwnerShort != tmplSd->name && !srcOwnerShort.empty()) {
                Type nestedInjected { };
                nestedInjected.base = BaseTypeKind::Struct;
                nestedInjected.structName = dstOwnerQual;
                outerTypes[srcOwnerShort] = std::move(nestedInjected);
            }
            for (const TemplateParam& tp : mtd->params) {
                outerTypes.erase(tp.name);
                outerVals.erase(tp.name);
                outerPacks.typePacks.erase(tp.name);
                outerPacks.valPacks.erase(tp.name);
            }

            auto mtdOwned = std::make_unique<TemplateDecl>(*mtd);
            auto fnOwned = std::make_unique<FunctionDecl>(*mtd->templatedFunction);
            TemplateDecl* clonedTd = mtdOwned.get();
            FunctionDecl* clonedFn = fnOwned.get();
            tu_->synthesizedNodes.push_back(std::move(mtdOwned));
            tu_->synthesizedNodes.push_back(std::move(fnOwned));

            clonedTd->scopeNamespaces = dstScopeNs;
            clonedTd->qualifiedName = memberQual;
            for (TemplateParam& tp : clonedTd->params) {
                if (tp.isTypeParam && tp.defaultType.base != BaseTypeKind::Void) {
                    tp.defaultType = substituteType(tp.defaultType, outerTypes, &outerPacks, &outerVals, tu_);
                }
            }
            clonedTd->requiresClause = cloneExpr(mtd->requiresClause, outerTypes, outerVals, tu_, &outerPacks);

            clonedFn->ownerStruct = dstOwnerQual;
            clonedFn->qualifiedName = memberQual;
            clonedFn->scopeNamespaces = dstScopeNs;
            clonedFn->requiresClause = clonedTd->requiresClause;
            clonedFn->returnRichType = substituteType(mtd->templatedFunction->returnRichType, outerTypes, &outerPacks, &outerVals, tu_);
            clonedFn->returnType = clonedFn->returnRichType.toTypeKind();
            for (ParamDecl& p : clonedFn->params) {
                p.richType = substituteType(p.richType, outerTypes, &outerPacks, &outerVals, tu_);
                p.type = p.richType.toTypeKind();
                p.defaultValue = cloneExpr(p.defaultValue, outerTypes, outerVals, tu_, &outerPacks);
            }
            for (MemberInit& mi : clonedFn->memberInits) {
                if (clonedFn->isConstructor && dstOwnerSd != nullptr) {
                    bool isOwnField = false;
                    for (const StructField& f : dstOwnerSd->fields) {
                        if (f.name == mi.memberName) {
                            isOwnField = true;
                            break;
                        }
                    }
                    if (!isOwnField) {
                        if (const auto bit = outerTypes.find(mi.memberName);
                            bit != outerTypes.end() && bit->second.base == BaseTypeKind::Struct
                            && !bit->second.isPointer() && !bit->second.isReference
                            && structs_.contains(bit->second.structName)) {
                            mi.memberName = bit->second.structName;
                        }
                    }
                }
                if (mi.value != nullptr) {
                    mi.value = cloneExpr(mi.value, outerTypes, outerVals, tu_, &outerPacks);
                }
                for (Expr*& a : mi.args) {
                    if (a != nullptr) {
                        a = cloneExpr(a, outerTypes, outerVals, tu_, &outerPacks);
                    }
                }
            }
            clonedFn->body = dynamic_cast<CompoundStmt*>(cloneStmt(mtd->templatedFunction->body, outerTypes, outerVals, tu_, &outerPacks));
            clonedTd->templatedFunction = clonedFn;

            templates_.push_back(clonedTd);
            tu_->templates.push_back(clonedTd);
        }
    };
    cloneMemberFuncTemplates(srcMemberOwnerKey, tmplSd->name, instKey, instSd, chosen->scopeNamespaces);
    for (const InstantiatedNestedInfo& ni : instNestedInfos) {
        cloneMemberFuncTemplates(ni.srcOwnerQual, ni.srcOwnerShort, ni.dstOwnerQual, ni.dstOwnerSd, ni.dstScopeNs);
    }

    declareImplicitSpecialMembers(instSd);
    tu_->structs.push_back(instSd);
    return instKey;
}

std::string Sema::instantiateFunctionTemplate(
    const std::string& tmplName,
    const std::vector<Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces,
    size_t expectedArgCount)
{
    if (templateInstantiationDepth_ >= TranslationLimits::kMaxTemplateInstantiationDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum recursive function template instantiation depth.
        diagnostics_.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "translation limit exceeded: template instantiation depth");
        return "";
    }
    struct FnInstDepthGuard {
        uint32_t& depth;
        explicit FnInstDepthGuard(uint32_t& d)
            : depth(d)
        {
            ++depth;
        }
        ~FnInstDepthGuard()
        {
            --depth;
        }
    } fnInstDepthGuard(templateInstantiationDepth_);
    std::vector<Type> args = rawArgs;
    for (Type& a : args) {
        a = resolveType(a, scopeNamespaces);
    }

    std::vector<std::string> nameCandidates;
    {
        std::string sgFn;
        if (scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings_, sgFn) && !sgFn.empty()) {
            nameCandidates.push_back(sgFn);
        }
        std::string sgTy;
        if (scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, blockUsings_, sgTy) && !sgTy.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgTy) == nameCandidates.end()) {
            nameCandidates.push_back(sgTy);
        }
    }
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        std::string p;
        if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
            p = scopeNamespaces[n - 1];
            p.append("::");
        } else {
            for (size_t i = 0; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
        }
        nameCandidates.push_back(p + tmplName);
    }
    nameCandidates.push_back(tmplName);

    std::vector<TemplateDecl*> candidates;
    for (const std::string& cand : nameCandidates) {
        for (TemplateDecl* td : templates_) {
            if (td->templatedFunction == nullptr || (td->qualifiedName != cand && td->name != cand)) {
                continue;
            }
            const bool isVariadic = !td->params.empty() && td->params.back().isParameterPack;
            const bool arityOk = isVariadic ? (args.size() >= td->params.size() - 1) : (td->params.size() == args.size());
            if (arityOk) {
                candidates.push_back(td);
            }
        }
        if (!candidates.empty()) {
            break;
        }
    }
    if (candidates.empty()) {
        return "";
    }
    if (expectedArgCount != static_cast<size_t>(-1)) {
        std::vector<TemplateDecl*> arityMatches;
        for (TemplateDecl* td : candidates) {
            if (matchesTemplateFnArity(td->templatedFunction, expectedArgCount)) {
                arityMatches.push_back(td);
            }
        }
        if (!arityMatches.empty()) {
            candidates = std::move(arityMatches);
        }
    }

    // [ISO/IEC 14882:2024 §13.7.7.2] Prefer non-variadic candidates over variadic templates when both match.
    {
        std::vector<TemplateDecl*> nonVariadic;
        for (TemplateDecl* td : candidates) {
            if (td->params.empty() || !td->params.back().isParameterPack) {
                nonVariadic.push_back(td);
            }
        }
        if (!nonVariadic.empty()) {
            candidates = std::move(nonVariadic);
        }
    }

    auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
        return evalConstExpr(defExpr, outV, &vals);
    };

    std::vector<TemplateDecl*> passing;
    for (TemplateDecl* cand : candidates) {
        std::unordered_map<std::string, Type> cTypeBindings;
        std::unordered_map<std::string, int64_t> cValBindings;
        PackBindings cPackBindings;
        std::vector<Type> cArgs = args;
        if (!bindTemplateParams(
                cand->params,
                cArgs,
                cTypeBindings,
                cValBindings,
                cPackBindings,
                false,
                [&](const Type& defT) { return resolveType(defT, cand->scopeNamespaces); },
                valEval,
                tu_)) {
            continue;
        }
        SFINAEGuard sfinae(diagnostics_);
        if (cand->requiresClause == nullptr
            || satisfiesConstraint(cand->requiresClause, cTypeBindings, cValBindings)) {
            passing.push_back(cand);
        }
    }

    if (passing.empty()) {
        diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, candidates[0]->location, tmplName);
        return "";
    }

    TemplateDecl* chosen = nullptr;
    if (passing.size() == 1) {
        chosen = passing[0];
    } else {
        for (size_t i = 0; i < passing.size(); ++i) {
            bool beatsAll = true;
            for (size_t j = 0; j < passing.size(); ++j) {
                if (i == j) {
                    continue;
                }
                const bool iMore = isMoreSpecializedFunctionTemplate(passing[i], passing[j], &structs_);
                const bool jMore = isMoreSpecializedFunctionTemplate(passing[j], passing[i], &structs_);
                if (iMore && !jMore) {
                    continue;
                }
                if (jMore && !iMore) {
                    beatsAll = false;
                    break;
                }
                const bool iSubsumesJ = subsumesConstraint(passing[i]->requiresClause, passing[j]->requiresClause);
                const bool jSubsumesI = subsumesConstraint(passing[j]->requiresClause, passing[i]->requiresClause);
                if (!iSubsumesJ || jSubsumesI) {
                    beatsAll = false;
                    break;
                }
            }
            if (beatsAll) {
                chosen = passing[i];
                break;
            }
        }
        if (chosen == nullptr) {
            diagnostics_.emitError(DiagnosticId::AmbiguousOverload, passing[0]->location, tmplName);
            return "";
        }
    }

    std::string instKey = chosen->qualifiedName + "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(args[i]));
    }
    instKey.push_back('>');

    std::vector<std::string> typeLookupNs = chosen->scopeNamespaces;
    if (chosen->templatedFunction != nullptr && !chosen->templatedFunction->ownerStruct.empty()
        && std::find(typeLookupNs.begin(), typeLookupNs.end(), chosen->templatedFunction->ownerStruct) == typeLookupNs.end()) {
        typeLookupNs.push_back(chosen->templatedFunction->ownerStruct);
    }

    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    PackBindings packBindings;
    std::vector<Type> boundArgs = args;
    if (!bindTemplateParams(
            chosen->params,
            boundArgs,
            typeBindings,
            valBindings,
            packBindings,
            false,
            [&](const Type& defT) { return resolveType(defT, typeLookupNs); },
            valEval,
            tu_)) {
        return "";
    }

    const FunctionDecl* tmplFn = chosen->templatedFunction;
    std::vector<ParamDecl> expandedParams;
    std::vector<Type> expectedParams;
    expandFunctionParams(
        tmplFn->params,
        typeBindings,
        packBindings,
        expandedParams,
        expectedParams,
        [&](const Type& t) { return resolveType(t, typeLookupNs); },
        &valBindings,
        tu_);
    if (const auto ovIt = overloads_.find(instKey); ovIt != overloads_.end()) {
        for (const FunctionSignature& existing : ovIt->second) {
            if (existing.paramTypes == expectedParams) {
                return instKey;
            }
        }
    }
    auto fnOwned = std::make_unique<FunctionDecl>();
    FunctionDecl* cf = fnOwned.get();
    tu_->synthesizedNodes.push_back(std::move(fnOwned));

    cf->location = tmplFn->location;
    cf->name = instKey;
    cf->qualifiedName = instKey;
    cf->returnRichType = resolveType(
        substituteType(tmplFn->returnRichType, typeBindings, &packBindings, &valBindings, tu_),
        typeLookupNs);
    cf->returnType = cf->returnRichType.toTypeKind();
    cf->linkage = LinkageKind::CPlusPlus;
    cf->isInline = true;
    cf->isConstexpr = tmplFn->isConstexpr;
    cf->isConsteval = tmplFn->isConsteval;
    cf->isNoexcept = tmplFn->isNoexcept;
    cf->isNoDiscard = tmplFn->isNoDiscard;
    cf->isNoReturn = tmplFn->isNoReturn;
    cf->isDeprecated = tmplFn->isDeprecated;
    cf->isWeak = tmplFn->isWeak;
    cf->scopeNamespaces = chosen->scopeNamespaces;
    cf->isDeclarationOnly = tmplFn->isDeclarationOnly;
    cf->isDeleted = tmplFn->isDeleted;
    cf->isDefaulted = tmplFn->isDefaulted;
    cf->isVariadic = tmplFn->isVariadic;
    cf->isTemplateInstantiation = true;
    cf->templateDefFileId = chosen->location.fileId;
    cf->templateDefOffset = chosen->location.offset;
    cf->templateBaseName = tmplFn->qualifiedName.empty() ? tmplFn->name : tmplFn->qualifiedName;
    cf->templateReturnPattern = tmplFn->returnRichType;
    for (const ParamDecl& tp : tmplFn->params) {
        cf->templateParamPatterns.push_back(tp.richType);
    }
    for (const TemplateParam& tpar : chosen->params) {
        cf->templateParamNames.push_back(tpar.name);
        if (tpar.isParameterPack) {
            // [Itanium C++ ABI §5.1.5] Expand variadic pack arguments so instantiations get distinct mangled symbols.
            if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
                if (const auto vpit = packBindings.valPacks.find(tpar.name); vpit != packBindings.valPacks.end()) {
                    for (int64_t val : vpit->second) {
                        Type nt = tpar.nonType;
                        nt.hasConstVal = true;
                        nt.constVal = val;
                        cf->templateArgs.push_back(std::move(nt));
                    }
                }
            } else if (const auto tpit = packBindings.typePacks.find(tpar.name); tpit != packBindings.typePacks.end()) {
                for (const Type& elem : tpit->second) {
                    cf->templateArgs.push_back(elem);
                }
            }
        } else if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
            Type nt = tpar.nonType;
            nt.hasConstVal = true;
            const auto vit = valBindings.find(tpar.name);
            nt.constVal = (vit != valBindings.end()) ? vit->second : 0;
            cf->templateArgs.push_back(std::move(nt));
        } else {
            const auto tit = typeBindings.find(tpar.name);
            cf->templateArgs.push_back(tit != typeBindings.end() ? tit->second : Type::fromTypeKind(TypeKind::Int32));
        }
    }

    cf->params = std::move(expandedParams);
    for (ParamDecl& cp : cf->params) {
        if (cp.defaultValue != nullptr) {
            cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &packBindings);
        }
    }
    cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(tmplFn->body, typeBindings, valBindings, tu_, &packBindings));

    // Clone any local structs declared inside the template body whose fields depend on template parameters.
    std::unordered_map<std::string, std::string> localStructMap;
    auto rewriteLocalStructs = [&](auto&& self, Stmt* s) -> void {
        if (s == nullptr) {
            return;
        }
        if (auto* blk = dynamic_cast<CompoundStmt*>(s)) {
            for (Stmt* child : blk->statements) {
                self(self, child);
            }
            return;
        }
        if (auto* ifs = dynamic_cast<IfStmt*>(s)) {
            self(self, ifs->init);
            self(self, ifs->thenBranch);
            self(self, ifs->elseBranch);
            return;
        }
        if (auto* ws = dynamic_cast<WhileStmt*>(s)) {
            self(self, ws->body);
            return;
        }
        if (auto* dw = dynamic_cast<DoWhileStmt*>(s)) {
            self(self, dw->body);
            return;
        }
        if (auto* fs = dynamic_cast<ForStmt*>(s)) {
            self(self, fs->init);
            self(self, fs->body);
            return;
        }
        if (auto* vd = dynamic_cast<VarDeclStmt*>(s)) {
            if (vd->richType.base == BaseTypeKind::Struct
                && (vd->richType.structName.starts_with("__local_")
                    || vd->richType.structName.find("::__local_") != std::string::npos)) {
                const std::string& origName = vd->richType.structName;
                auto mapIt = localStructMap.find(origName);
                if (mapIt == localStructMap.end()) {
                    const auto sit = structs_.find(origName);
                    if (sit != structs_.end() && sit->second != nullptr) {
                        const StructDecl* origSd = sit->second;
                        bool hasDependent = false;
                        for (const StructField& f : origSd->fields) {
                            if (f.type.base == BaseTypeKind::TemplateParam
                                || (f.type.arrayLength == 0 && (f.type.arrayLengthExpr != nullptr || !f.type.arrayLengthParam.empty()))) {
                                hasDependent = true;
                                break;
                            }
                        }
                        if (hasDependent) {
                            auto clonedOwned = std::make_unique<StructDecl>(*origSd);
                            StructDecl* clonedSd = clonedOwned.get();
                            const std::string newName = origName + "__inst_" + std::to_string(tu_->structs.size());
                            clonedSd->name = newName;
                            clonedSd->qualifiedName = newName;
                            clonedSd->isTemplateInstantiation = true;
                            for (StructField& f : clonedSd->fields) {
                                Expr* origLenExpr = f.type.arrayLengthExpr;
                                f.type = substituteType(f.type, typeBindings, &packBindings);
                                if (origLenExpr != nullptr) {
                                    f.type.arrayLengthExpr = cloneExpr(origLenExpr, typeBindings, valBindings, tu_, &packBindings);
                                }
                            }
                            tu_->synthesizedNodes.push_back(std::move(clonedOwned));
                            tu_->structs.push_back(clonedSd);
                            structs_[newName] = clonedSd;
                            layoutStruct(clonedSd);
                            localStructMap[origName] = newName;
                            mapIt = localStructMap.find(origName);
                        }
                    }
                }
                if (mapIt != localStructMap.end()) {
                    vd->richType.structName = mapIt->second;
                    if (tu_ != nullptr && tu_->typeSystem != nullptr) {
                        vd->richType.canonicalType = tu_->typeSystem->getRecordType(mapIt->second);
                    }
                }
            }
        }
    };
    rewriteLocalStructs(rewriteLocalStructs, cf->body);

    FunctionSignature fnSig {
        cf->returnRichType,
        std::move(expectedParams),
        cf->linkage,
        !cf->isDeclarationOnly,
        cf->isConstexpr || cf->isConsteval,
        false,
        "",
        cf,
        false
    };
    overloads_[instKey].push_back(fnSig);
    functions_[instKey] = std::move(fnSig);
    tu_->functions.push_back(cf);
    return instKey;
}

bool Sema::checkTemplateDefinitionPhase1(TemplateDecl* tmpl)
{
    if (tmpl == nullptr || tmpl->templatedFunction == nullptr || tmpl->templatedFunction->body == nullptr) {
        return true;
    }
    // [ISO/IEC 14882:2024 §13.8.3] Check non-dependent names at template definition point.
    std::unordered_set<std::string> tparams;
    for (const TemplateParam& tp : tmpl->params) {
        tparams.insert(tp.name);
    }
    auto typeDependsOnTParam = [&](auto& selfType, const Type& t) -> bool {
        if (t.base == BaseTypeKind::TemplateParam || tparams.contains(t.structName)) {
            return true;
        }
        for (const Type& arg : t.templateArgs) {
            if (selfType(selfType, arg)) {
                return true;
            }
        }
        return false;
    };
    std::unordered_set<std::string> depExprNames = tparams;
    std::unordered_set<std::string> localVars;
    for (const ParamDecl& p : tmpl->templatedFunction->params) {
        localVars.insert(p.name);
        if (p.richType.base == BaseTypeKind::TemplateParam) {
            tparams.insert(p.richType.structName);
        }
        if (typeDependsOnTParam(typeDependsOnTParam, p.richType)) {
            depExprNames.insert(p.name);
        }
    }
    if (!tmpl->templatedFunction->ownerStruct.empty()) {
        auto matchOwnerStructTmpl = [](const TemplateDecl* ctd, const std::string& ownerKey) -> bool {
            if (ctd == nullptr || ctd->templatedStruct == nullptr) {
                return false;
            }
            const size_t specPos = ownerKey.find("<__spec_");
            if (specPos != std::string::npos) {
                const std::string baseOwner = ownerKey.substr(0, specPos);
                if (ctd->qualifiedName != baseOwner && ctd->templatedStruct->qualifiedName != baseOwner) {
                    return false;
                }
                const std::string offStr = ownerKey.substr(specPos + 8u);
                try {
                    const size_t specOff = std::stoull(offStr);
                    return ctd->templatedStruct->location.offset == specOff;
                } catch (...) {
                    return false;
                }
            }
            return ctd->qualifiedName == ownerKey || ctd->templatedStruct->qualifiedName == ownerKey;
        };
        auto stripSpecSuffix = [](const std::string& ownerKey) -> std::string {
            const size_t specPos = ownerKey.find("<__spec_");
            return specPos == std::string::npos ? ownerKey : ownerKey.substr(0, specPos);
        };
        // [ISO/IEC 14882:2024 §13.8.3] Enclosing class template parameters are in scope inside member templates.
        std::string ownerPrefix = tmpl->templatedFunction->ownerStruct;
        while (!ownerPrefix.empty()) {
            for (const TemplateDecl* ctd : templates_) {
                if (matchOwnerStructTmpl(ctd, ownerPrefix)) {
                    for (const TemplateParam& ctp : ctd->params) {
                        tparams.insert(ctp.name);
                        depExprNames.insert(ctp.name);
                    }
                }
            }
            const std::string basePrefix = stripSpecSuffix(ownerPrefix);
            const size_t sep = basePrefix.rfind("::");
            if (sep == std::string::npos) {
                break;
            }
            ownerPrefix = basePrefix.substr(0, sep);
        }
        const std::string directOwner = stripSpecSuffix(tmpl->templatedFunction->ownerStruct);
        const auto sit = structs_.find(directOwner);
        if (sit != structs_.end() && sit->second != nullptr) {
            for (const StructField& f : sit->second->fields) {
                localVars.insert(f.name);
            }
        }
    }

    auto hasNamespaceSymbol = [&](const std::string& name) -> bool {
        if (name.starts_with("__builtin_") || name.starts_with("__atomic_")) {
            return true;
        }
        // [ISO/IEC 14882:2024 §13.8.3] Check enclosing class and base members inside member templates.
        if (!tmpl->templatedFunction->ownerStruct.empty()) {
            auto matchSpecOwner = [](const TemplateDecl* ctd, const std::string& ownerKey) -> bool {
                if (ctd == nullptr || ctd->templatedStruct == nullptr) {
                    return false;
                }
                const size_t specPos = ownerKey.find("<__spec_");
                if (specPos != std::string::npos) {
                    const std::string baseOwner = ownerKey.substr(0, specPos);
                    if (ctd->qualifiedName != baseOwner && ctd->templatedStruct->qualifiedName != baseOwner) {
                        return false;
                    }
                    const std::string offStr = ownerKey.substr(specPos + 8u);
                    try {
                        const size_t specOff = std::stoull(offStr);
                        return ctd->templatedStruct->location.offset == specOff;
                    } catch (...) {
                        return false;
                    }
                }
                return ctd->qualifiedName == ownerKey || ctd->templatedStruct->qualifiedName == ownerKey;
            };
            std::vector<std::string> baseStack;
            std::unordered_set<std::string> visited;
            baseStack.push_back(tmpl->templatedFunction->ownerStruct);
            visited.insert(tmpl->templatedFunction->ownerStruct);
            while (!baseStack.empty()) {
                const std::string owner = std::move(baseStack.back());
                baseStack.pop_back();
                const size_t specPos = owner.find("<__spec_");
                const std::string baseOwner = specPos == std::string::npos ? owner : owner.substr(0, specPos);
                const std::string qn = owner + "::" + name;
                const std::string bqn = baseOwner + "::" + name;
                if (functions_.contains(qn) || overloads_.contains(qn) || globals_.contains(qn)
                    || constants_.contains(qn) || structs_.contains(qn) || enums_.contains(qn)
                    || concepts_.contains(qn) || aliases_.contains(qn)
                    || functions_.contains(bqn) || overloads_.contains(bqn) || globals_.contains(bqn)
                    || constants_.contains(bqn) || structs_.contains(bqn) || enums_.contains(bqn)
                    || concepts_.contains(bqn) || aliases_.contains(bqn)) {
                    return true;
                }
                for (const TemplateDecl* td : templates_) {
                    if (td != nullptr && td->templatedFunction != nullptr
                        && td->templatedFunction->ownerStruct == owner && td->name == name) {
                        return true;
                    }
                }
                if (const auto sit = structs_.find(baseOwner); sit != structs_.end() && sit->second != nullptr) {
                    for (const FunctionDecl* m : sit->second->methods) {
                        if (m != nullptr && m->name == name) {
                            return true;
                        }
                    }
                    for (const VarDeclStmt* sc : sit->second->staticConstants) {
                        if (sc != nullptr && sc->name == name) {
                            return true;
                        }
                    }
                    if (!sit->second->baseStructName.empty() && visited.insert(sit->second->baseStructName).second) {
                        baseStack.push_back(sit->second->baseStructName);
                    }
                    for (const BaseClassSpec& bs : sit->second->bases) {
                        if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
                            baseStack.push_back(bs.baseName);
                        }
                    }
                }
                for (const TemplateDecl* ctd : templates_) {
                    if (!matchSpecOwner(ctd, owner)) {
                        continue;
                    }
                    const StructDecl* tsd = ctd->templatedStruct;
                    for (const FunctionDecl* m : tsd->methods) {
                        if (m != nullptr && m->name == name) {
                            return true;
                        }
                    }
                    for (const VarDeclStmt* sc : tsd->staticConstants) {
                        if (sc != nullptr && sc->name == name) {
                            return true;
                        }
                    }
                    for (const StructField& f : tsd->fields) {
                        if (f.name == name) {
                            return true;
                        }
                    }
                    if (!tsd->baseStructName.empty() && visited.insert(tsd->baseStructName).second) {
                        baseStack.push_back(tsd->baseStructName);
                    }
                    for (const BaseClassSpec& bs : tsd->bases) {
                        if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
                            baseStack.push_back(bs.baseName);
                        }
                    }
                }
            }
        }
        if (functions_.contains(name) || overloads_.contains(name) || globals_.contains(name)
            || constants_.contains(name) || structs_.contains(name) || enums_.contains(name)
            || concepts_.contains(name) || aliases_.contains(name)) {
            return true;
        }
        for (const TemplateDecl* td : templates_) {
            if (td->name == name || td->qualifiedName == name) {
                return true;
            }
        }
        for (size_t n = tmpl->scopeNamespaces.size(); n > 0; --n) {
            std::string prefix;
            if (tmpl->scopeNamespaces[n - 1].find("::") != std::string::npos) {
                prefix = tmpl->scopeNamespaces[n - 1];
                prefix.append("::");
            } else {
                for (size_t i = 0; i < n; ++i) {
                    prefix.append(tmpl->scopeNamespaces[i]);
                    prefix.append("::");
                }
            }
            const std::string qn = prefix + name;
            if (functions_.contains(qn) || overloads_.contains(qn) || globals_.contains(qn)
                || constants_.contains(qn) || structs_.contains(qn) || enums_.contains(qn)
                || concepts_.contains(qn) || aliases_.contains(qn)) {
                return true;
            }
        }
        return false;
    };

    auto checkExpr = [&](auto& selfExpr, const Expr* e) -> bool {
        if (e == nullptr) {
            return true;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(e)) {
            if (!tparams.contains(ref->name) && !localVars.contains(ref->name) && !hasNamespaceSymbol(ref->name)) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ref->location, ref->name);
                return false;
            }
            return true;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(e)) {
            return selfExpr(selfExpr, un->operand);
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(e)) {
            return selfExpr(selfExpr, inc->operand);
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(e)) {
            return selfExpr(selfExpr, bin->lhs) && selfExpr(selfExpr, bin->rhs);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(e)) {
            return selfExpr(selfExpr, tern->condition) && selfExpr(selfExpr, tern->thenExpr) && selfExpr(selfExpr, tern->elseExpr);
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(e)) {
            return selfExpr(selfExpr, cast->expr);
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(e)) {
            if (sz->isPackSize) {
                if (!tparams.contains(sz->packName) && !localVars.contains(sz->packName)) {
                    diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, sz->location, sz->packName);
                    return false;
                }
                return true;
            }
            return sz->isType ? true : selfExpr(selfExpr, sz->queryExpr);
        }
        if (const auto* pe = dynamic_cast<const PackExpansionExpr*>(e)) {
            return selfExpr(selfExpr, pe->pattern);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(e)) {
            bool anyArgDep = false;
            for (const Expr* a : call->args) {
                if (isExprDependent(a, depExprNames)) {
                    anyArgDep = true;
                }
                if (!selfExpr(selfExpr, a)) {
                    return false;
                }
            }
            if (const auto* memCallee = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                if (!selfExpr(selfExpr, memCallee->base)) {
                    return false;
                }
            } else if ((call->calleeExpr == nullptr || dynamic_cast<const DeclRefExpr*>(call->calleeExpr) != nullptr)
                && !call->callee.empty() && !anyArgDep && !tparams.contains(call->callee)
                && !localVars.contains(call->callee) && !hasNamespaceSymbol(call->callee)) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, call->location, call->callee);
                return false;
            }
        }
        return true;
    };

    auto checkStmt = [&](auto& selfStmt, const Stmt* st) -> bool {
        if (st == nullptr) {
            return true;
        }
        // [ISO/IEC 14882:2024 P2593R1] Defer static_assert(false) inside templates until instantiation.
        if (dynamic_cast<const StaticAssertDecl*>(st) != nullptr) {
            return true;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(st)) {
            for (const Stmt* s : blk->statements) {
                if (!selfStmt(selfStmt, s)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(st)) {
            localVars.insert(vd->name);
            if (typeDependsOnTParam(typeDependsOnTParam, vd->richType)
                || isExprDependent(vd->initializer, depExprNames)) {
                depExprNames.insert(vd->name);
            }
            return checkExpr(checkExpr, vd->initializer);
        }
        if (const auto* rs = dynamic_cast<const ReturnStmt*>(st)) {
            return checkExpr(checkExpr, rs->value);
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(st)) {
            return checkExpr(checkExpr, es->expr);
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(st)) {
            return selfStmt(selfStmt, ifs->init) && checkExpr(checkExpr, ifs->condition) && selfStmt(selfStmt, ifs->thenBranch) && selfStmt(selfStmt, ifs->elseBranch);
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(st)) {
            return checkExpr(checkExpr, ws->condition) && selfStmt(selfStmt, ws->body);
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(st)) {
            return selfStmt(selfStmt, fs->init) && checkExpr(checkExpr, fs->condition) && checkExpr(checkExpr, fs->increment) && selfStmt(selfStmt, fs->body);
        }
        return true;
    };

    return checkStmt(checkStmt, tmpl->templatedFunction->body);
}

std::string Sema::instantiateMemberTemplate(
    TemplateDecl* td,
    const std::vector<Type>& explicitArgs,
    const std::string& receiverStruct,
    bool isConstReceiver)
{
    if (td == nullptr || td->templatedFunction == nullptr) {
        return "";
    }
    Type selfType { };
    selfType.base = BaseTypeKind::Struct;
    selfType.structName = receiverStruct;
    selfType.isConst = isConstReceiver;

    std::vector<Type> args;
    args.push_back(selfType);
    for (const Type& a : explicitArgs) {
        args.push_back(resolveType(a, td->scopeNamespaces));
    }
    while (args.size() < td->params.size()) {
        args.push_back(selfType);
    }

    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    for (size_t i = 0; i < td->params.size() && i < args.size(); ++i) {
        typeBindings[td->params[i].name] = args[i];
    }
    if (td->requiresClause != nullptr && !satisfiesConstraint(td->requiresClause, typeBindings, valBindings)) {
        diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, td->location, td->qualifiedName);
        return "";
    }

    std::string instKey = td->qualifiedName + "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(args[i]));
    }
    instKey.push_back('>');
    if (functions_.contains(instKey)) {
        return instKey;
    }

    const FunctionDecl* tmplFn = td->templatedFunction;
    auto fnOwned = std::make_unique<FunctionDecl>();
    FunctionDecl* cf = fnOwned.get();
    tu_->synthesizedNodes.push_back(std::move(fnOwned));

    cf->location = tmplFn->location;
    cf->name = instKey;
    cf->qualifiedName = instKey;
    cf->returnRichType = resolveType(substituteType(tmplFn->returnRichType, typeBindings, nullptr, &valBindings, tu_), td->scopeNamespaces);
    cf->returnType = cf->returnRichType.toTypeKind();
    cf->linkage = LinkageKind::CPlusPlus;
    cf->isInline = true;
    cf->isConstexpr = tmplFn->isConstexpr;
    cf->isConsteval = tmplFn->isConsteval;
    cf->isNoexcept = tmplFn->isNoexcept;
    cf->isNoDiscard = tmplFn->isNoDiscard;
    cf->isNoReturn = tmplFn->isNoReturn;
    cf->isDeprecated = tmplFn->isDeprecated;
    cf->isWeak = tmplFn->isWeak;
    cf->isMemberMethod = true;
    cf->ownerStruct = receiverStruct;
    cf->scopeNamespaces = td->scopeNamespaces;
    cf->isDeclarationOnly = tmplFn->isDeclarationOnly;
    cf->isDeleted = tmplFn->isDeleted;
    cf->isDefaulted = tmplFn->isDefaulted;
    cf->isVariadic = tmplFn->isVariadic;
    cf->isTemplateInstantiation = true;
    cf->templateDefFileId = td->location.fileId;
    cf->templateDefOffset = td->location.offset;
    cf->templateBaseName = tmplFn->qualifiedName.empty() ? tmplFn->name : tmplFn->qualifiedName;
    cf->templateReturnPattern = tmplFn->returnRichType;
    for (const ParamDecl& tp : tmplFn->params) {
        cf->templateParamPatterns.push_back(tp.richType);
    }
    for (const TemplateParam& tpar : td->params) {
        cf->templateParamNames.push_back(tpar.name);
        if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
            Type nt = tpar.nonType;
            nt.hasConstVal = true;
            const auto vit = valBindings.find(tpar.name);
            nt.constVal = (vit != valBindings.end()) ? vit->second : 0;
            cf->templateArgs.push_back(std::move(nt));
        } else {
            const auto tit = typeBindings.find(tpar.name);
            cf->templateArgs.push_back(tit != typeBindings.end() ? tit->second : Type::fromTypeKind(TypeKind::Int32));
        }
    }

    std::vector<Type> pTypes;
    for (const ParamDecl& p : tmplFn->params) {
        ParamDecl cp = p;
        cp.richType = resolveType(substituteType(p.richType, typeBindings, nullptr, &valBindings, tu_), td->scopeNamespaces);
        cp.type = cp.richType.toTypeKind();
        pTypes.push_back(cp.richType);
        cf->params.push_back(std::move(cp));
    }
    cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(tmplFn->body, typeBindings, valBindings, tu_));

    FunctionSignature memSig {
        cf->returnRichType,
        std::move(pTypes),
        cf->linkage,
        !cf->isDeclarationOnly,
        cf->isConstexpr || cf->isConsteval,
        true,
        receiverStruct,
        cf,
        cf->isConstMethod
    };
    overloads_[instKey].push_back(memSig);
    functions_[instKey] = std::move(memSig);
    tu_->functions.push_back(cf);
    return instKey;
}

} // namespace compiler
