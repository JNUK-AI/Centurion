/**
 * @file SemaTemplateDeductGuide.cpp
 * @brief Surviving candidate instantiation and class template deduction guides.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

namespace {

bool areSameConcreteParams(const std::vector<compiler::parse::FunctionDecl*>& decls)
{
    for (size_t mi = 1u; mi < decls.size(); ++mi) {
        if (decls[mi]->params.size() != decls[0]->params.size()) {
            return false;
        }
        for (size_t pi = 0u; pi < decls[0]->params.size(); ++pi) {
            if (!(decls[mi]->params[pi].richType == decls[0]->params[pi].richType)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

// ---------- Sema::deduceClassTemplateArgs helpers ----------

std::vector<std::string> buildClassNameCandidates(
    const Sema& sema, const std::string& tmplName, const std::vector<std::string>& scopeNamespaces)
{
    std::vector<std::string> nameCandidates;
    const ScopeGraph& sg = SemaAccess<SemaDeductTag>::scopeGraph(sema);
    const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings
        = SemaAccess<SemaDeductTag>::blockUsings(sema);
    std::string sgFn;
    if (sg.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings, sgFn) && !sgFn.empty()) {
        nameCandidates.push_back(sgFn);
    }
    std::string sgTy;
    if (sg.resolveTypeName(tmplName, scopeNamespaces, blockUsings, sgTy)) {
        addUniqueName(nameCandidates, sgTy);
    }
    for (size_t n = scopeNamespaces.size(); n > 0u; --n) {
        std::string p;
        if (scopeNamespaces[n - 1u].find("::") != std::string::npos) {
            p = scopeNamespaces[n - 1u];
            p.append("::");
        } else {
            for (size_t i = 0u; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
        }
        nameCandidates.push_back(p + tmplName);
    }
    nameCandidates.push_back(tmplName);
    return nameCandidates;
}

compiler::parse::TemplateDecl* findClassOrAliasTemplate(
    Sema& sema, const std::vector<std::string>& nameCandidates, bool wantAlias)
{
    for (const std::string& cand : nameCandidates) {
        for (compiler::parse::TemplateDecl* td : SemaAccess<SemaDeductTag>::templates(sema)) {
            if (td == nullptr) {
                continue;
            }
            const bool nameOk = (td->qualifiedName == cand) || (td->name == cand);
            if (!nameOk) {
                continue;
            }
            if (wantAlias && (td->templatedAlias != nullptr)) {
                return td;
            }
            if (!wantAlias && (td->templatedStruct != nullptr) && !td->isExplicitSpecialization
                && !td->isPartialSpecialization) {
                return td;
            }
        }
    }
    return nullptr;
}

bool verifyAliasChainConstraints(
    Sema& sema, const std::vector<compiler::parse::TemplateDecl*>& aliasStack, const std::string& baseInst)
{
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs
        = SemaAccess<SemaDeductTag>::structs(sema);
    const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator sit = structs.find(baseInst);
    if ((sit == structs.end()) || (sit->second == nullptr)) {
        return false;
    }
    const compiler::parse::StructDecl* instSd = sit->second;
    for (size_t idx = aliasStack.size(); idx > 0u; --idx) {
        const compiler::parse::TemplateDecl* aliasTmpl = aliasStack[idx - 1u];
        const compiler::parse::Type& aliasTarget       = aliasTmpl->templatedAlias->targetType;
        if (aliasTarget.templateArgs.size() > instSd->templateSpecArgs.size()) {
            return false;
        }
        NameSet tpNames;
        NameSet typeParamNames;
        for (const compiler::parse::TemplateParam& tp : aliasTmpl->params) {
            tpNames.insert(tp.name);
            if (tp.isTypeParam) {
                typeParamNames.insert(tp.name);
            }
        }
        TypeMap deducedMap;
        for (size_t i = 0u; i < aliasTarget.templateArgs.size(); ++i) {
            if (!detail::deducePatternAgainstArgType(aliasTarget.templateArgs[i], instSd->templateSpecArgs[i], false,
                    aliasTmpl->params, typeParamNames, tpNames, deducedMap, &structs,
                    &SemaAccess<SemaDeductTag>::templates(sema))) {
                return false;
            }
        }
        if (aliasTmpl->requiresClause != nullptr) {
            ValMap vBinds;
            detail::SFINAEGuard sfinae(SemaAccess<SemaDeductTag>::diagnostics(sema));
            if (!SemaAccess<SemaDeductTag>::satisfiesConstraint(sema, aliasTmpl->requiresClause, deducedMap, vBinds)) {
                return false;
            }
        }
    }
    return true;
}

namespace {

std::string tryMatchNonTemplateGuide(Sema& sema, const compiler::parse::DeductionGuideDecl* dg, const GuideQuery& query)
{
    if (dg->params.size() != query.argTypes.size()) {
        return "";
    }
    for (size_t i = 0u; i < query.argTypes.size(); ++i) {
        const compiler::parse::Type pT
            = SemaAccess<SemaDeductTag>::resolveType(sema, dg->params[i].richType, query.scopeNamespaces);
        if (SemaAccess<SemaDeductTag>::rankConversion(sema, query.argTypes[i], pT) < 0) {
            return "";
        }
    }
    std::vector<compiler::parse::Type> targetArgs;
    targetArgs.reserve(dg->targetType.templateArgs.size());
    for (const compiler::parse::Type& ta : dg->targetType.templateArgs) {
        targetArgs.push_back(SemaAccess<SemaDeductTag>::resolveType(sema, ta, query.scopeNamespaces));
    }
    return SemaAccess<SemaDeductTag>::instantiateStructTemplate(
        sema, dg->targetType.structName, targetArgs, query.scopeNamespaces);
}

std::string tryMatchTemplateGuide(Sema& sema, const compiler::parse::DeductionGuideDecl* dg, const GuideQuery& query)
{
    compiler::parse::FunctionDecl synthGuideFn;
    synthGuideFn.params = dg->params;
    compiler::parse::TemplateDecl synthGuideTmpl;
    synthGuideTmpl.params            = dg->templateParams;
    synthGuideTmpl.templatedFunction = &synthGuideFn;
    std::vector<compiler::parse::Type> deducedGuideArgs;
    if (!detail::deduceFunctionTemplateFromTypes(&synthGuideTmpl, {}, query.argTypes, query.argLVals, deducedGuideArgs,
            &SemaAccess<SemaDeductTag>::structs(sema))) {
        return "";
    }
    TypeMap tBinds;
    ValMap vBinds;
    detail::PackBindings pBinds;
    for (size_t i = 0u; (i < synthGuideTmpl.params.size()) && (i < deducedGuideArgs.size()); ++i) {
        tBinds[synthGuideTmpl.params[i].name] = deducedGuideArgs[i];
    }
    if (dg->requiresClause != nullptr) {
        detail::SFINAEGuard sfinae(SemaAccess<SemaDeductTag>::diagnostics(sema));
        if (!SemaAccess<SemaDeductTag>::satisfiesConstraint(sema, dg->requiresClause, tBinds, vBinds)) {
            return "";
        }
    }
    const compiler::parse::Type targetT = detail::substituteType(dg->targetType, tBinds, &pBinds);
    return SemaAccess<SemaDeductTag>::instantiateStructTemplate(
        sema, targetT.structName, targetT.templateArgs, query.scopeNamespaces);
}

} // namespace

std::string tryDeduceExplicitGuides(Sema& sema, const GuideQuery& query)
{
    const compiler::parse::TranslationUnit* tu = SemaAccess<SemaDeductTag>::tu(sema);
    if (tu == nullptr) {
        return "";
    }
    for (const compiler::parse::DeductionGuideDecl* dg : tu->deductionGuides) {
        if ((dg == nullptr) || ((dg->name != query.tmplName) && (dg->qualifiedName != query.primary->qualifiedName))) {
            continue;
        }
        const std::string matched = dg->templateParams.empty() ? tryMatchNonTemplateGuide(sema, dg, query)
                                                               : tryMatchTemplateGuide(sema, dg, query);
        if (!matched.empty()) {
            return matched;
        }
    }
    return "";
}

namespace {

std::string tryDeduceFromConstructors(Sema& sema, const GuideQuery& query, bool& outHasAnyCtor)
{
    outHasAnyCtor                             = false;
    const compiler::parse::StructDecl* tmplSd = query.primary->templatedStruct;
    for (compiler::parse::FunctionDecl* m : tmplSd->methods) {
        if ((m == nullptr) || !m->isConstructor) {
            continue;
        }
        outHasAnyCtor = true;
        if (m->params.size() != query.argTypes.size()) {
            continue;
        }
        compiler::parse::TemplateDecl synthTmpl;
        synthTmpl.params            = query.primary->params;
        synthTmpl.templatedFunction = m;
        std::vector<compiler::parse::Type> deducedArgs;
        if (detail::deduceFunctionTemplateFromTypes(&synthTmpl, {}, query.argTypes, query.argLVals, deducedArgs,
                &SemaAccess<SemaDeductTag>::structs(sema), &SemaAccess<SemaDeductTag>::templates(sema))) {
            return SemaAccess<SemaDeductTag>::instantiateStructTemplate(
                sema, query.primary->qualifiedName, deducedArgs, query.scopeNamespaces);
        }
    }
    return "";
}

std::string tryDeduceFromAggregateFields(Sema& sema, const GuideQuery& query)
{
    const compiler::parse::StructDecl* tmplSd = query.primary->templatedStruct;
    if (query.argTypes.size() > tmplSd->fields.size()) {
        return "";
    }
    NameSet tpNames;
    NameSet typeParamNames;
    for (const compiler::parse::TemplateParam& tp : query.primary->params) {
        tpNames.insert(tp.name);
        if (tp.isTypeParam) {
            typeParamNames.insert(tp.name);
        }
    }
    TypeMap deducedMap;
    for (size_t i = 0u; i < query.argTypes.size(); ++i) {
        if (!detail::deducePatternAgainstArgType(tmplSd->fields[i].type, query.argTypes[i], query.argLVals[i],
                query.primary->params, typeParamNames, tpNames, deducedMap, &SemaAccess<SemaDeductTag>::structs(sema),
                &SemaAccess<SemaDeductTag>::templates(sema))) {
            return "";
        }
    }
    std::vector<compiler::parse::Type> deducedArgs;
    for (const compiler::parse::TemplateParam& tp : query.primary->params) {
        const TypeMap::const_iterator it = deducedMap.find(tp.name);
        if (it == deducedMap.end()) {
            if (tp.hasDefault) {
                continue;
            }
            return "";
        }
        deducedArgs.push_back(it->second);
    }
    return SemaAccess<SemaDeductTag>::instantiateStructTemplate(
        sema, query.primary->qualifiedName, deducedArgs, query.scopeNamespaces);
}

} // namespace

std::string tryDeduceImplicitCtorsOrAggregate(Sema& sema, const GuideQuery& query)
{
    bool hasAnyCtor        = false;
    const std::string ctor = tryDeduceFromConstructors(sema, query, hasAnyCtor);
    if (!ctor.empty() || hasAnyCtor) {
        return ctor;
    }
    return tryDeduceFromAggregateFields(sema, query);
}

void collectArgTypesAndValueCategories(const std::vector<compiler::parse::Expr*>& exprs,
    std::vector<compiler::parse::Type>& outTypes, std::vector<bool>& outLVals)
{
    outTypes.clear();
    outLVals.clear();
    outTypes.reserve(exprs.size());
    outLVals.reserve(exprs.size());
    for (const compiler::parse::Expr* e : exprs) {
        outTypes.push_back((e != nullptr) ? e->richType : compiler::parse::Type {});
        outLVals.push_back((e != nullptr) && (e->isLValue || (e->richType.isReference && !e->richType.isRvalueRef)));
    }
}

namespace {

bool isDirectTemplateParamMatch(const PatternPair& item, size_t tpIdx, const MatchCtx& ctx)
{
    return isStructOrTemplateParam(item.first) && (tpIdx < ctx.params.size()) && !item.first.hasTemplateArgs
        && item.first.templateArgs.empty();
}

bool isTemplateSpecMatch(const PatternPair& item, const MatchCtx& ctx)
{
    const bool hasArgs = item.first.hasTemplateArgs || !item.first.templateArgs.empty();
    return hasArgs && (item.second.base == compiler::parse::BaseTypeKind::Struct) && (ctx.structs != nullptr);
}

} // namespace

bool stepOnePatternPair(const PatternPair& item, const MatchCtx& ctx, std::vector<PatternPair>& work)
{
    if (item.first.isUnboundedArray) {
        return stepMatchUnboundedArray(item, work);
    }
    if ((item.first.arrayLength > 0u) || !item.first.arrayLengthParam.empty()) {
        return stepMatchBoundedArray(item, ctx, work);
    }
    if (item.first.base == compiler::parse::BaseTypeKind::MemberPointer) {
        return stepMatchMemberPointer(item, ctx, work);
    }
    const size_t tpIdx = detail::findTemplateParamIndex(ctx.params, item.first.structName);
    if (isDirectTemplateParamMatch(item, tpIdx, ctx)) {
        return stepMatchTemplateParam(item, ctx);
    }
    if (isTemplateSpecMatch(item, ctx)) {
        return stepMatchTemplateSpec(item, tpIdx, ctx, work);
    }
    return detail::sameTemplateArgOrValue(item.first, item.second);
}

namespace {

bool haveDistinctMethodConstness(const std::vector<compiler::parse::FunctionDecl*>& decls)
{
    bool seenConst    = false;
    bool seenNonConst = false;
    for (const compiler::parse::FunctionDecl* d : decls) {
        if ((d == nullptr) || !d->isMemberMethod) {
            continue;
        }
        if (d->isConstMethod) {
            seenConst = true;
        } else {
            seenNonConst = true;
        }
    }
    return seenConst && seenNonConst;
}

bool resolveMultiSurvivingCandidates(Sema& sema, const std::vector<ViableTmpl>& viable,
    const std::vector<size_t>& surviving, const std::vector<compiler::parse::Expr*>& callArgs,
    std::vector<compiler::parse::FunctionDecl*>& outInstDecls)
{
    std::vector<compiler::parse::FunctionDecl*> multiDecls;
    multiDecls.reserve(surviving.size());
    for (size_t idx : surviving) {
        compiler::parse::FunctionDecl* d = instantiateSurvivingCandidate(sema, viable[idx]);
        if (d != nullptr) {
            multiDecls.push_back(d);
        }
    }
    if ((multiDecls.size() >= 2u) && areSameConcreteParams(multiDecls) && !haveDistinctMethodConstness(multiDecls)) {
        const compiler::diag::SourceLocation loc
            = callArgs.empty() ? viable[surviving[0]].td->location : callArgs[0]->location;
        SemaAccess<SemaDeductTag>::diagnostics(sema).emitError(
            compiler::diag::DiagnosticId::AmbiguousOverload, loc, viable[surviving[0]].td->qualifiedName);
        return false;
    }
    outInstDecls = std::move(multiDecls);
    return true;
}

} // namespace

bool isFixedMoreSpecializedThanPack(const compiler::parse::TemplateDecl* lhs, const compiler::parse::TemplateDecl* rhs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs)
{
    const bool lhsPack = !lhs->specializationArgs.empty() && lhs->specializationArgs.back().isPackExpansion;
    const bool rhsPack = !rhs->specializationArgs.empty() && rhs->specializationArgs.back().isPackExpansion;
    if (!lhsPack && rhsPack && ((lhs->specializationArgs.size() + 1u) == rhs->specializationArgs.size())) {
        return partialSpecMatchesOther(lhs, rhs, structs, lhs->specializationArgs.size(), false);
    }
    return false;
}

bool finalizeResolvedTemplateCall(Sema& sema, const std::vector<ViableTmpl>& viable,
    const std::vector<compiler::parse::Expr*>& callArgs, const ResolvedCallOut& out)
{
    const std::vector<size_t> surviving = selectSurvivingByPartialOrder(sema, viable);
    if (surviving.size() > 1u) {
        if (!resolveMultiSurvivingCandidates(sema, viable, surviving, callArgs, out.outInstDecls)) {
            out.outAmbiguous = true;
            return false;
        }
        if (!out.outInstDecls.empty()) {
            out.lookupName = out.outInstDecls.front()->qualifiedName;
        }
        return !out.outInstDecls.empty();
    }
    const ViableTmpl& win             = viable[surviving.front()];
    out.lookupName                    = win.td->qualifiedName;
    compiler::parse::FunctionDecl* cf = instantiateSurvivingCandidate(sema, win);
    if (cf != nullptr) {
        out.outInstDecls.push_back(cf);
    }
    return !out.outInstDecls.empty();
}

namespace {

bool expandPackAliasPattern(const FnDeductionArgs& req, const compiler::parse::Type& rawPat,
    const compiler::parse::Type& arg, ClassTemplatePackState& state, compiler::parse::Type& outPat)
{
    DeductionItem patItem;
    patItem.pt      = rawPat;
    patItem.argType = arg;
    const NameSet emptyNames;
    const TemplateLookupTables tables { req.structs, req.allTemplates };
    const DeductionCtx dctx { req.td->params, emptyNames, emptyNames, state.deducedMap, tables };
    for (int depth = 0; (depth < 4) && tryExpandAliasPattern(patItem, dctx); ++depth) { }
    outPat = std::move(patItem.pt);
    return !outPat.templateArgs.empty() && outPat.templateArgs.back().isPackExpansion
        && (outPat.templateArgs.back().structName == state.packName);
}

bool matchClassPackPrefix(const FnDeductionArgs& req, const compiler::parse::Type& pat,
    const compiler::parse::StructDecl* argSd, TypeMap& deducedMap)
{
    const size_t prefixLen = pat.templateArgs.size() - 1u;
    if (argSd->templateSpecArgs.size() < prefixLen) {
        return false;
    }
    NameSet fixedNames;
    NameSet fixedTypes;
    for (size_t i = 0u; i + 1u < req.td->params.size(); ++i) {
        fixedNames.insert(req.td->params[i].name);
        if (req.td->params[i].isTypeParam) {
            fixedTypes.insert(req.td->params[i].name);
        }
    }
    for (size_t i = 0u; i < prefixLen; ++i) {
        if (!detail::deducePatternAgainstArgType(pat.templateArgs[i], argSd->templateSpecArgs[i], false, req.td->params,
                fixedTypes, fixedNames, deducedMap, req.structs, req.allTemplates)) {
            return false;
        }
    }
    return true;
}

bool hasPackTailMatch(
    const compiler::parse::Type& rawPat, const compiler::parse::Type& arg, const std::string& packName)
{
    const bool bothStruct = (rawPat.base == compiler::parse::BaseTypeKind::Struct)
        && (arg.base == compiler::parse::BaseTypeKind::Struct) && (rawPat.pointerDepth == arg.pointerDepth);
    return bothStruct && !rawPat.templateArgs.empty() && rawPat.templateArgs.back().isPackExpansion
        && (rawPat.templateArgs.back().structName == packName);
}

} // namespace

bool matchClassTemplatePackParam(const FnDeductionArgs& req, const compiler::parse::Type& rawPat,
    const compiler::parse::Type& arg, ClassTemplatePackState& state)
{
    if ((req.structs == nullptr) || !hasPackTailMatch(rawPat, arg, state.packName)) {
        return false;
    }
    compiler::parse::Type pat;
    if (!expandPackAliasPattern(req, rawPat, arg, state, pat)) {
        return false;
    }
    const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator sit
        = req.structs->find(arg.structName);
    if ((sit == req.structs->end()) || (sit->second == nullptr)) {
        return false;
    }
    // [ISO/IEC 14882:2024 §13.10.3.2/4.3] Also deduce from matching base class template specializations.
    const compiler::parse::StructDecl* argSd = findMatchingBaseStructSpec(sit->second, pat.structName, *req.structs);
    if ((argSd == nullptr) || !matchClassPackPrefix(req, pat, argSd, state.deducedMap)) {
        return false;
    }
    if (!state.matchedPack) {
        const size_t prefixLen = pat.templateArgs.size() - 1u;
        state.matchedPack      = true;
        state.packArgs.assign(
            argSd->templateSpecArgs.begin() + static_cast<ptrdiff_t>(prefixLen), argSd->templateSpecArgs.end());
    }
    return true;
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
