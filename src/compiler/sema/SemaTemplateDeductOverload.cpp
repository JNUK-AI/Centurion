/**
 * @file SemaTemplateDeductOverload.cpp
 * @brief Template SFINAE filtering, partial ordering, and local struct rewriting.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

namespace {

bool isTemplateCandidateEligible(const compiler::parse::TemplateDecl* td, const std::string& candName,
    const std::unordered_set<const compiler::parse::TemplateDecl*>& seenTds, size_t argCount)
{
    if ((td == nullptr) || (td->templatedFunction == nullptr) || seenTds.contains(td)) {
        return false;
    }
    if (td->templatedFunction->isConstructor && (candName.find("::__ctor") == std::string::npos)) {
        return false;
    }
    // ISO/IEC 14882:2024 [basic.lookup.unqual]. A member requires its class lookup key.
    if ((td->qualifiedName != candName) && ((td->name != candName) || !td->templatedFunction->ownerStruct.empty())) {
        return false;
    }
    return detail::matchesTemplateFnArity(td->templatedFunction, argCount);
}

} // namespace

std::vector<ViableTmpl> collectRawTemplateCandidates(
    Sema& sema, const std::vector<std::string>& searchNames, const CandidateQuery& query)
{
    std::vector<ViableTmpl> rawCands;
    std::unordered_set<const compiler::parse::TemplateDecl*> seenTds;
    const std::unordered_map<std::string, std::vector<compiler::parse::TemplateDecl*>>& byName
        = SemaAccess<SemaDeductTag>::funcTemplatesByName(sema);
    for (const std::string& candName : searchNames) {
        const std::unordered_map<std::string, std::vector<compiler::parse::TemplateDecl*>>::const_iterator bucketIt
            = byName.find(candName);
        if (bucketIt == byName.end()) {
            continue;
        }
        const size_t beforeCount = rawCands.size();
        for (compiler::parse::TemplateDecl* td : bucketIt->second) {
            if (!isTemplateCandidateEligible(td, candName, seenTds, query.callArgs.size())) {
                continue;
            }
            if (query.enforcePhase1 && !passesPhase1Visibility(sema, td, bucketIt->second, query.adlNamespaces)) {
                continue;
            }
            std::vector<compiler::parse::Type> deducedArgs;
            if (!detail::deduceFunctionTemplateArgs(td, query.resolvedExplicit, query.callArgs, deducedArgs,
                    &SemaAccess<SemaDeductTag>::structs(sema), &SemaAccess<SemaDeductTag>::templates(sema))) {
                continue;
            }
            seenTds.insert(td);
            ViableTmpl entry;
            entry.td             = td;
            entry.args           = std::move(deducedArgs);
            entry.isVariadicPack = !td->params.empty() && td->params.back().isParameterPack;
            rawCands.push_back(std::move(entry));
        }
        if (!query.activeStructMember.empty() && (candName == query.activeStructMember)
            && (rawCands.size() > beforeCount)) {
            break;
        }
    }
    return rawCands;
}

namespace {

std::vector<std::string> buildCandidateLookupNamespaces(const compiler::parse::TemplateDecl* td)
{
    std::vector<std::string> ns = td->scopeNamespaces;
    if ((td->templatedFunction != nullptr) && !td->templatedFunction->ownerStruct.empty()) {
        addUniqueName(ns, td->templatedFunction->ownerStruct);
    }
    return ns;
}

bool isDependentParamType(const compiler::parse::Type& pt, const TypeMap& cTypes)
{
    return (pt.base == compiler::parse::BaseTypeKind::TemplateParam) || (pt.base == compiler::parse::BaseTypeKind::Auto)
        || pt.hasTemplateArgs || !pt.templateArgs.empty() || !pt.memberTypeName.empty() || (pt.decltypeExpr != nullptr)
        || (pt.arrayLengthExpr != nullptr) || !pt.arrayLengthParam.empty()
        || (pt.base == compiler::parse::BaseTypeKind::Function)
        || (pt.base == compiler::parse::BaseTypeKind::MemberPointer) || cTypes.contains(pt.structName);
}

bool checkNonDependentParamsViable(Sema& sema, const ViableTmpl& cand,
    const std::vector<compiler::parse::Expr*>& callArgs, const TypeMap& cTypes, const std::vector<std::string>& candNs)
{
    const compiler::parse::FunctionDecl* fn = cand.td->templatedFunction;
    if (fn == nullptr) {
        return true;
    }
    for (size_t pi = 0u; (pi < fn->params.size()) && (pi < callArgs.size()); ++pi) {
        const compiler::parse::ParamDecl& p = fn->params[pi];
        if (p.isPackExpansion) {
            break;
        }
        if (isDependentParamType(p.richType, cTypes) || (callArgs[pi] == nullptr)) {
            continue;
        }
        const compiler::parse::Type resolvedParam = SemaAccess<SemaDeductTag>::resolveType(sema, p.richType, candNs);
        if (resolvedParam.base == compiler::parse::BaseTypeKind::TemplateParam) {
            continue;
        }
        if (!SemaAccess<SemaDeductTag>::buildICS(sema, callArgs[pi], callArgs[pi]->richType, resolvedParam).isValid()) {
            return false;
        }
    }
    return true;
}

struct BoundTmplEnv {
    TypeMap cTypes;
    ValMap cVals;
    detail::PackBindings cPacks;
    std::vector<std::string> candNs;
};

/** @brief Bind named parameters for unevaluated operands [temp.deduct].
 * @satisfies REQ-CPP23-13.7.7.3-01-L07
 */
void pushParameterScope(Sema& sema, const compiler::parse::FunctionDecl* fn, const BoundTmplEnv& env)
{
    SemaAccess<SemaDeductTag>::scopes(sema).emplace_back();
    if (fn != nullptr) {
        for (const compiler::parse::ParamDecl& p : fn->params) {
            if (!p.isPackExpansion && !p.name.empty()) {
                const compiler::parse::Type pSub = detail::substituteType(
                    p.richType, env.cTypes, &env.cPacks, &env.cVals, SemaAccess<SemaDeductTag>::tu(sema));
                SemaAccess<SemaDeductTag>::scopes(sema).back()[p.name]
                    = SemaAccess<SemaDeductTag>::resolveType(sema, pSub, env.candNs);
            }
        }
    }
}

bool checkCandidateConstraint(Sema& sema, const ViableTmpl& cand, const BoundTmplEnv& env,
    const std::vector<compiler::parse::Expr*>& callArgs, bool& outFailed)
{
    outFailed = false;
    if (cand.td->requiresClause == nullptr) {
        return true;
    }
    if (!checkNonDependentParamsViable(sema, cand, callArgs, env.cTypes, env.candNs)) {
        return false;
    }
    const auto savedNs            = SemaAccess<SemaDeductTag>::activeNamespaces(sema);
    const std::string savedStruct = SemaAccess<SemaDeductTag>::activeStruct(sema);
    if (!cand.td->scopeNamespaces.empty()) {
        SemaAccess<SemaDeductTag>::activeNamespaces(sema) = cand.td->scopeNamespaces;
        if ((cand.td->templatedFunction != nullptr) && !cand.td->templatedFunction->ownerStruct.empty()) {
            SemaAccess<SemaDeductTag>::activeStruct(sema) = cand.td->templatedFunction->ownerStruct;
        }
    }
    pushParameterScope(sema, cand.td->templatedFunction, env);
    // [temp.variadic] Expand a fold while all argument packs remain available.
    // @satisfies REQ-CPP23-13.8-02-L08
    const compiler::parse::Expr* constraint = cand.td->requiresClause;
    if (dynamic_cast<const compiler::parse::FoldExpr*>(constraint) != nullptr) {
        constraint
            = detail::cloneExpr(constraint, env.cTypes, env.cVals, SemaAccess<SemaDeductTag>::tu(sema), &env.cPacks);
    }
    const bool ok = (constraint != nullptr)
        && SemaAccess<SemaDeductTag>::satisfiesConstraint(sema, constraint, env.cTypes, env.cVals);
    SemaAccess<SemaDeductTag>::scopes(sema).pop_back();
    SemaAccess<SemaDeductTag>::activeNamespaces(sema) = savedNs;
    SemaAccess<SemaDeductTag>::activeStruct(sema)     = savedStruct;
    outFailed                                         = !ok;
    return ok;
}

bool checkImmediateTypeValid(Sema& sema, const compiler::parse::Type& pat, const BoundTmplEnv& env)
{
    const compiler::parse::Type sub
        = detail::substituteType(pat, env.cTypes, &env.cPacks, &env.cVals, SemaAccess<SemaDeductTag>::tu(sema));
    if (sub.structName.starts_with("__dependent_failure::")) {
        return false;
    }
    const bool needsInstOrMember    = sub.hasTemplateArgs || !sub.templateArgs.empty() || !sub.memberTypeName.empty();
    const size_t beforeErrs         = SemaAccess<SemaDeductTag>::diagnostics(sema).snapshot();
    const compiler::parse::Type res = SemaAccess<SemaDeductTag>::resolveType(sema, sub, env.candNs);
    // [temp.deduct] Resolution can fail after the first substitution.
    // @satisfies REQ-CPP23-13.7.7.3-01-L07
    if (res.structName.starts_with("__dependent_failure::")) {
        return false;
    }
    if (SemaAccess<SemaDeductTag>::diagnostics(sema).snapshot() > beforeErrs) {
        return false;
    }
    return !(needsInstOrMember && (!res.memberTypeName.empty() || res.hasTemplateArgs));
}

bool checkImmediatePackParamValid(Sema& sema, const compiler::parse::Type& paramType, BoundTmplEnv& env)
{
    const std::string packName = detail::findTypePackName(paramType, env.cPacks);
    const std::unordered_map<std::string, std::vector<compiler::parse::Type>>::const_iterator pit
        = env.cPacks.typePacks.find(packName);
    if (pit == env.cPacks.typePacks.end()) {
        return true;
    }
    for (const compiler::parse::Type& elem : pit->second) {
        env.cTypes[packName] = elem;
        if (!checkImmediateTypeValid(sema, paramType, env)) {
            return false;
        }
    }
    return true;
}

bool checkImmediateSignatureValid(Sema& sema, const compiler::parse::FunctionDecl* fn, BoundTmplEnv& env)
{
    // [temp.deduct] Trailing return types can name function parameters.
    if (fn->returnRichType.decltypeExpr != nullptr) {
        pushParameterScope(sema, fn, env);
    }
    const bool valid = checkImmediateTypeValid(sema, fn->returnRichType, env);
    if (fn->returnRichType.decltypeExpr != nullptr) {
        SemaAccess<SemaDeductTag>::scopes(sema).pop_back();
    }
    if (!valid) {
        return false;
    }
    for (const compiler::parse::ParamDecl& p : fn->params) {
        const bool ok = p.isPackExpansion ? checkImmediatePackParamValid(sema, p.richType, env)
                                          : checkImmediateTypeValid(sema, p.richType, env);
        if (!ok) {
            return false;
        }
    }
    return true;
}

} // namespace

std::vector<ViableTmpl> filterViableCandidatesBySfinae(Sema& sema, std::vector<ViableTmpl>& rawCands,
    const std::vector<compiler::parse::Expr*>& callArgs, bool& outHadConstraintFailure,
    compiler::diag::SourceLocation& outFailLoc)
{
    std::vector<ViableTmpl> viable;
    outHadConstraintFailure = false;
    outFailLoc              = rawCands[0].td->location;
    auto valEval = [&](compiler::parse::Expr* defExpr, const TypeMap&, const ValMap& vals, int64_t& outV) -> bool {
        return SemaAccess<SemaDeductTag>::evalConstExpr(sema, defExpr, outV, &vals);
    };
    for (ViableTmpl& cand : rawCands) {
        detail::SFINAEGuard sfinae(SemaAccess<SemaDeductTag>::diagnostics(sema));
        BoundTmplEnv env;
        env.candNs                               = buildCandidateLookupNamespaces(cand.td);
        std::vector<compiler::parse::Type> cArgs = cand.args;
        if (!detail::bindTemplateParams(
                cand.td->params, cArgs, env.cTypes, env.cVals, env.cPacks, true,
                [&](const compiler::parse::Type& defT) {
                    return SemaAccess<SemaDeductTag>::resolveType(sema, defT, env.candNs);
                },
                valEval, SemaAccess<SemaDeductTag>::tu(sema))) {
            continue;
        }
        cand.args           = cArgs;
        bool constraintFail = false;
        if (!checkCandidateConstraint(sema, cand, env, callArgs, constraintFail)) {
            if (constraintFail) {
                outHadConstraintFailure = true;
                outFailLoc              = cand.td->location;
            }
            continue;
        }
        if (!checkImmediateSignatureValid(sema, cand.td->templatedFunction, env)) {
            continue;
        }
        viable.push_back(std::move(cand));
    }
    return viable;
}

namespace {

bool isShadowedByDefinition(const std::vector<ViableTmpl>& viable, size_t idx)
{
    const compiler::parse::FunctionDecl* fn = viable[idx].td->templatedFunction;
    if (!fn->isDeclarationOnly && (fn->body != nullptr)) {
        return false;
    }
    for (size_t j = 0u; j < viable.size(); ++j) {
        const compiler::parse::FunctionDecl* otherFn = viable[j].td->templatedFunction;
        if ((idx != j) && !otherFn->isDeclarationOnly && (otherFn->body != nullptr)
            && (viable[j].td->qualifiedName == viable[idx].td->qualifiedName)
            && (viable[j].td->params.size() == viable[idx].td->params.size())
            && (otherFn->params.size() == fn->params.size())) {
            return true;
        }
    }
    return false;
}

} // namespace

void preferDefinedOverForwardDecls(std::vector<ViableTmpl>& viable)
{
    if (viable.size() <= 1u) {
        return;
    }
    std::vector<ViableTmpl> deduped;
    deduped.reserve(viable.size());
    for (size_t i = 0u; i < viable.size(); ++i) {
        if (!isShadowedByDefinition(viable, i)) {
            deduped.push_back(std::move(viable[i]));
        }
    }
    if (!deduped.empty()) {
        viable = std::move(deduped);
    }
}

void preferNonVariadicTemplates(std::vector<ViableTmpl>& viable)
{
    std::vector<ViableTmpl> nonVar;
    for (const ViableTmpl& c : viable) {
        if (!c.isVariadicPack) {
            nonVar.push_back(c);
        }
    }
    if (!nonVar.empty()) {
        viable = std::move(nonVar);
    }
}

std::vector<size_t> selectSurvivingByPartialOrder(Sema& sema, const std::vector<ViableTmpl>& viable)
{
    std::vector<size_t> surviving;
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs
        = SemaAccess<SemaDeductTag>::structs(sema);
    for (size_t i = 0u; i < viable.size(); ++i) {
        bool dominated = false;
        for (size_t j = 0u; j < viable.size(); ++j) {
            if (i == j) {
                continue;
            }
            const bool jMore = detail::isMoreSpecializedFunctionTemplate(viable[j].td, viable[i].td, &structs);
            const bool iMore = detail::isMoreSpecializedFunctionTemplate(viable[i].td, viable[j].td, &structs);
            if (jMore && !iMore) {
                dominated = true;
                break;
            }
            if (!jMore && !iMore) {
                const bool jSub = SemaAccess<SemaDeductTag>::subsumesConstraint(
                    sema, viable[j].td->requiresClause, viable[i].td->requiresClause);
                const bool iSub = SemaAccess<SemaDeductTag>::subsumesConstraint(
                    sema, viable[i].td->requiresClause, viable[j].td->requiresClause);
                if (jSub && !iSub) {
                    dominated = true;
                    break;
                }
            }
        }
        if (!dominated) {
            surviving.push_back(i);
        }
    }
    return surviving;
}

namespace {

void appendPackTemplateArgs(
    const compiler::parse::TemplateParam& tpar, const BoundTmplEnv& env, compiler::parse::FunctionDecl* cf)
{
    if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
        const std::unordered_map<std::string, std::vector<int64_t>>::const_iterator vpit
            = env.cPacks.valPacks.find(tpar.name);
        if (vpit == env.cPacks.valPacks.end()) {
            return;
        }
        for (int64_t val : vpit->second) {
            compiler::parse::Type nt = tpar.nonType;
            nt.hasConstVal           = true;
            nt.constVal              = val;
            cf->templateArgs.push_back(std::move(nt));
        }
        return;
    }
    const std::unordered_map<std::string, std::vector<compiler::parse::Type>>::const_iterator tpit
        = env.cPacks.typePacks.find(tpar.name);
    if (tpit == env.cPacks.typePacks.end()) {
        return;
    }
    for (const compiler::parse::Type& elem : tpit->second) {
        cf->templateArgs.push_back(elem);
    }
}

void populateInstantiatedTemplateArgs(const ViableTmpl& win, const BoundTmplEnv& env, compiler::parse::FunctionDecl* cf)
{
    for (const compiler::parse::TemplateParam& tpar : win.td->params) {
        cf->templateParamNames.push_back(tpar.name);
        if (tpar.isParameterPack) {
            appendPackTemplateArgs(tpar, env, cf);
        } else if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
            compiler::parse::Type nt         = tpar.nonType;
            nt.hasConstVal                   = true;
            const ValMap::const_iterator vit = env.cVals.find(tpar.name);
            nt.constVal                      = (vit != env.cVals.end()) ? vit->second : 0;
            cf->templateArgs.push_back(std::move(nt));
        } else {
            const TypeMap::const_iterator tit = env.cTypes.find(tpar.name);
            cf->templateArgs.push_back((tit != env.cTypes.end())
                    ? tit->second
                    : compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
        }
    }
}

void copyInstantiatedFunctionFlags(const ViableTmpl& win, const BoundTmplEnv& env, compiler::parse::TranslationUnit* tu,
    compiler::parse::FunctionDecl* cf)
{
    const compiler::parse::FunctionDecl* tmplFn = win.td->templatedFunction;
    cf->linkage                                 = compiler::parse::LinkageKind::CPlusPlus;
    cf->isInline                                = true;
    cf->isConstexpr                             = tmplFn->isConstexpr;
    cf->isConsteval                             = tmplFn->isConsteval;
    cf->isNoexcept                              = tmplFn->isNoexcept;
    cf->isNoDiscard                             = tmplFn->isNoDiscard;
    cf->isNoReturn                              = tmplFn->isNoReturn;
    cf->isDeprecated                            = tmplFn->isDeprecated;
    cf->isWeak                                  = tmplFn->isWeak;
    cf->noexceptExpr            = detail::cloneExpr(tmplFn->noexceptExpr, env.cTypes, env.cVals, tu, &env.cPacks);
    cf->requiresClause          = win.td->requiresClause;
    cf->refQualifier            = tmplFn->refQualifier;
    cf->isMemberMethod          = tmplFn->isMemberMethod;
    cf->isStatic                = tmplFn->isStatic;
    cf->isConstMethod           = tmplFn->isConstMethod;
    cf->isConstructor           = tmplFn->isConstructor;
    cf->isExplicit              = tmplFn->isExplicit;
    cf->explicitCond            = detail::cloneExpr(tmplFn->explicitCond, env.cTypes, env.cVals, tu, &env.cPacks);
    cf->ownerStruct             = tmplFn->ownerStruct;
    cf->scopeNamespaces         = win.td->scopeNamespaces;
    cf->isDeclarationOnly       = tmplFn->isDeclarationOnly;
    cf->isDeleted               = tmplFn->isDeleted;
    cf->isDefaulted             = tmplFn->isDefaulted;
    cf->isVariadic              = tmplFn->isVariadic;
    cf->isTemplateInstantiation = true;
    cf->templateDefFileId       = win.td->location.fileId;
    cf->templateDefOffset       = win.td->location.offset;
    cf->templateBaseName        = tmplFn->qualifiedName.empty() ? tmplFn->name : tmplFn->qualifiedName;
    cf->templateReturnPattern   = tmplFn->returnRichType;
    for (const compiler::parse::ParamDecl& tp : tmplFn->params) {
        cf->templateParamPatterns.push_back(tp.richType);
    }
}

bool structHasDependentField(const compiler::parse::StructDecl* sd)
{
    for (const compiler::parse::StructField& f : sd->fields) {
        if (f.type.base == compiler::parse::BaseTypeKind::TemplateParam) {
            return true;
        }
        if ((f.type.arrayLength == 0u) && ((f.type.arrayLengthExpr != nullptr) || !f.type.arrayLengthParam.empty())) {
            return true;
        }
    }
    return false;
}

std::string synthesizeInstantiatedLocalStruct(
    Sema& sema, const std::string& origName, const compiler::parse::StructDecl* origSd, const BoundTmplEnv& env)
{
    compiler::parse::TranslationUnit* tu  = SemaAccess<SemaDeductTag>::tu(sema);
    auto clonedOwned                      = std::make_unique<compiler::parse::StructDecl>(*origSd);
    compiler::parse::StructDecl* clonedSd = clonedOwned.get();
    const std::string newName             = origName + "__inst_" + std::to_string(tu->structs.size());
    clonedSd->name                        = newName;
    clonedSd->qualifiedName               = newName;
    clonedSd->isTemplateInstantiation     = true;
    for (compiler::parse::StructField& f : clonedSd->fields) {
        compiler::parse::Expr* origLenExpr = f.type.arrayLengthExpr;
        f.type                             = detail::substituteType(f.type, env.cTypes, &env.cPacks);
        if (origLenExpr != nullptr) {
            f.type.arrayLengthExpr = detail::cloneExpr(origLenExpr, env.cTypes, env.cVals, tu, &env.cPacks);
        }
    }
    tu->synthesizedNodes.push_back(std::move(clonedOwned));
    tu->structs.push_back(clonedSd);
    SemaAccess<SemaDeductTag>::structs(sema)[newName] = clonedSd;
    SemaAccess<SemaDeductTag>::layoutStruct(sema, clonedSd);
    return newName;
}

void cloneLocalStructForVarDecl(Sema& sema, compiler::parse::VarDeclStmt* vd, const BoundTmplEnv& env,
    std::unordered_map<std::string, std::string>& localStructMap)
{
    if ((vd->richType.base != compiler::parse::BaseTypeKind::Struct)
        || (vd->richType.structName.find("::__local_") == std::string::npos)) {
        return;
    }
    const std::string& origName                                  = vd->richType.structName;
    std::unordered_map<std::string, std::string>::iterator mapIt = localStructMap.find(origName);
    if (mapIt == localStructMap.end()) {
        std::unordered_map<std::string, compiler::parse::StructDecl*>& structs
            = SemaAccess<SemaDeductTag>::structs(sema);
        const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator sit
            = structs.find(origName);
        if ((sit != structs.end()) && (sit->second != nullptr) && structHasDependentField(sit->second)) {
            const std::string newName = synthesizeInstantiatedLocalStruct(sema, origName, sit->second, env);
            localStructMap[origName]  = newName;
            mapIt                     = localStructMap.find(origName);
        }
    }
    if (mapIt == localStructMap.end()) {
        return;
    }
    vd->richType.structName              = mapIt->second;
    compiler::parse::TranslationUnit* tu = SemaAccess<SemaDeductTag>::tu(sema);
    if ((tu != nullptr) && (tu->typeSystem != nullptr)) {
        vd->richType.canonicalType = tu->typeSystem->getRecordType(mapIt->second);
    }
}

void rewriteLocalStructsInBody(Sema& sema, compiler::parse::Stmt* root, const BoundTmplEnv& env)
{
    if (root == nullptr) {
        return;
    }
    std::unordered_map<std::string, std::string> localStructMap;
    std::vector<compiler::parse::Stmt*> stack;
    stack.push_back(root);
    while (!stack.empty()) {
        compiler::parse::Stmt* s = stack.back();
        stack.pop_back();
        if (s == nullptr) {
            continue;
        }
        auto* blk = dynamic_cast<compiler::parse::CompoundStmt*>(s);
        auto* ifs = dynamic_cast<compiler::parse::IfStmt*>(s);
        auto* ws  = dynamic_cast<compiler::parse::WhileStmt*>(s);
        auto* dw  = dynamic_cast<compiler::parse::DoWhileStmt*>(s);
        auto* fs  = dynamic_cast<compiler::parse::ForStmt*>(s);
        auto* vd  = dynamic_cast<compiler::parse::VarDeclStmt*>(s);
        if (blk != nullptr) {
            for (size_t i = blk->statements.size(); i > 0u; --i) {
                stack.push_back(blk->statements[i - 1u]);
            }
        } else if (ifs != nullptr) {
            stack.push_back(ifs->elseBranch);
            stack.push_back(ifs->thenBranch);
            stack.push_back(ifs->init);
        } else if (ws != nullptr) {
            stack.push_back(ws->body);
        } else if (dw != nullptr) {
            stack.push_back(dw->body);
        } else if (fs != nullptr) {
            stack.push_back(fs->body);
            stack.push_back(fs->init);
        } else if (vd != nullptr) {
            cloneLocalStructForVarDecl(sema, vd, env, localStructMap);
        } else {
            // No local struct rewrite required for remaining statement kinds.
        }
    }
}

std::string buildInstKey(const ViableTmpl& win, const compiler::parse::TypeSystem* ts)
{
    std::string instKey = win.td->qualifiedName + "<";
    for (size_t i = 0u; i < win.args.size(); ++i) {
        if (i > 0u) {
            instKey.push_back(',');
        }
        instKey.append(detail::formatTypeKey(win.args[i], ts));
    }
    instKey.push_back('>');
    return instKey;
}

void evalInstantiatedConditionalSpecs(
    Sema& sema, compiler::parse::FunctionDecl* cf, const std::vector<std::string>& candNs)
{
    if ((cf == nullptr) || ((cf->noexceptExpr == nullptr) && (!cf->isExplicit || (cf->explicitCond == nullptr)))) {
        return;
    }
    const std::vector<std::string> savedNs            = SemaAccess<SemaDeductTag>::activeNamespaces(sema);
    const std::string savedStruct                     = SemaAccess<SemaDeductTag>::activeStruct(sema);
    SemaAccess<SemaDeductTag>::activeNamespaces(sema) = candNs;
    SemaAccess<SemaDeductTag>::activeStruct(sema)     = cf->ownerStruct;
    if (cf->noexceptExpr != nullptr) {
        const size_t savedDiags = SemaAccess<SemaDeductTag>::diagnostics(sema).snapshot();
        int64_t val             = 0;
        if (SemaAccess<SemaDeductTag>::analyzeExpr(sema, cf->noexceptExpr)
            && SemaAccess<SemaDeductTag>::evalConstExpr(sema, cf->noexceptExpr, val, nullptr)) {
            cf->isNoexcept = (val != 0);
        }
        SemaAccess<SemaDeductTag>::diagnostics(sema).restore(savedDiags);
        cf->noexceptExpr = nullptr;
    }
    if (cf->isExplicit && (cf->explicitCond != nullptr)) {
        const size_t savedDiags = SemaAccess<SemaDeductTag>::diagnostics(sema).snapshot();
        int64_t val             = 1;
        if (SemaAccess<SemaDeductTag>::analyzeExpr(sema, cf->explicitCond)
            && SemaAccess<SemaDeductTag>::evalConstExpr(sema, cf->explicitCond, val, nullptr)) {
            cf->isExplicit = (val != 0);
        }
        SemaAccess<SemaDeductTag>::diagnostics(sema).restore(savedDiags);
        cf->explicitCond = nullptr;
    }
    SemaAccess<SemaDeductTag>::activeNamespaces(sema) = savedNs;
    SemaAccess<SemaDeductTag>::activeStruct(sema)     = savedStruct;
}

void cloneMemberInitializers(const compiler::parse::FunctionDecl* tmplFn, const BoundTmplEnv& env,
    compiler::parse::TranslationUnit* tu, compiler::parse::FunctionDecl* cf)
{
    const std::shared_ptr<const CloneEnv> cloneEnv = makeCloneEnv(env.cTypes, env.cVals, &env.cPacks);
    for (const compiler::parse::MemberInit& origMi : tmplFn->memberInits) {
        compiler::parse::MemberInit mi = origMi;
        mi.resolvedCtorDecl            = nullptr;
        if (!origMi.args.empty()) {
            CloneState st;
            st.owner = tu;
            enqueueExpandedExprList(st, cloneEnv, origMi.args, mi.args);
            runCloneWorklist(st);
            mi.value = mi.args.empty() ? nullptr : mi.args[0];
        } else if (origMi.value != nullptr) {
            mi.value = detail::cloneExpr(origMi.value, env.cTypes, env.cVals, tu, &env.cPacks);
        } else {
            // No initializer expressions to clone.
        }
        cf->memberInits.push_back(std::move(mi));
    }
}

compiler::parse::FunctionDecl* findCachedInstantiation(Sema& sema, const std::string& instKey,
    const std::vector<compiler::parse::Type>& expectedParams, const compiler::parse::FunctionDecl* tmplFn)
{
    const std::unordered_map<std::string, std::vector<SemaAccess<SemaDeductTag>::Sig>>::const_iterator ovIt
        = SemaAccess<SemaDeductTag>::overloads(sema).find(instKey);
    if (ovIt == SemaAccess<SemaDeductTag>::overloads(sema).end()) {
        return nullptr;
    }
    for (const SemaAccess<SemaDeductTag>::Sig& existing : ovIt->second) {
        if ((existing.paramTypes == expectedParams) && (existing.decl != nullptr)
            && (existing.isConstMethod == tmplFn->isConstMethod)
            && (existing.decl->refQualifier == tmplFn->refQualifier)) {
            return existing.decl;
        }
    }
    return nullptr;
}

void registerInstantiatedFunction(Sema& sema, const std::string& instKey,
    std::vector<compiler::parse::Type>&& expectedParams, compiler::parse::FunctionDecl* cf)
{
    SemaAccess<SemaDeductTag>::Sig fnSig { cf->returnRichType, std::move(expectedParams), cf->linkage,
        !cf->isDeclarationOnly, cf->isConstexpr || cf->isConsteval, cf->isMemberMethod, cf->ownerStruct, cf,
        cf->isConstMethod };
    SemaAccess<SemaDeductTag>::overloads(sema)[instKey].push_back(fnSig);
    SemaAccess<SemaDeductTag>::functions(sema)[instKey] = std::move(fnSig);
    SemaAccess<SemaDeductTag>::tu(sema)->functions.push_back(cf);
}

} // namespace

compiler::parse::FunctionDecl* instantiateSurvivingCandidate(Sema& sema, const ViableTmpl& win)
{
    compiler::parse::TranslationUnit* tu  = SemaAccess<SemaDeductTag>::tu(sema);
    const compiler::parse::TypeSystem* ts = (tu != nullptr) ? tu->typeSystem : nullptr;
    const std::string instKey             = buildInstKey(win, ts);
    BoundTmplEnv env;
    env.candNs                              = buildCandidateLookupNamespaces(win.td);
    std::vector<compiler::parse::Type> args = win.args;
    auto valEval = [&](compiler::parse::Expr* defExpr, const TypeMap&, const ValMap& vals, int64_t& outV) -> bool {
        return SemaAccess<SemaDeductTag>::evalConstExpr(sema, defExpr, outV, &vals);
    };
    if (!detail::bindTemplateParams(
            win.td->params, args, env.cTypes, env.cVals, env.cPacks, true,
            [&](const compiler::parse::Type& defT) {
                return SemaAccess<SemaDeductTag>::resolveType(sema, defT, env.candNs);
            },
            valEval, SemaAccess<SemaDeductTag>::tu(sema))) {
        return nullptr;
    }
    const compiler::parse::FunctionDecl* tmplFn = win.td->templatedFunction;
    std::vector<compiler::parse::ParamDecl> expandedParams;
    std::vector<compiler::parse::Type> expectedParams;
    detail::expandFunctionParams(
        tmplFn->params, env.cTypes, env.cPacks, expandedParams, expectedParams,
        [&](const compiler::parse::Type& t) { return SemaAccess<SemaDeductTag>::resolveType(sema, t, env.candNs); },
        &env.cVals, SemaAccess<SemaDeductTag>::tu(sema));
    compiler::parse::FunctionDecl* cached = findCachedInstantiation(sema, instKey, expectedParams, tmplFn);
    if (cached != nullptr) {
        return cached;
    }
    auto fnOwned                      = std::make_unique<compiler::parse::FunctionDecl>();
    compiler::parse::FunctionDecl* cf = fnOwned.get();
    tu->synthesizedNodes.push_back(std::move(fnOwned));
    cf->location       = tmplFn->location;
    cf->name           = instKey;
    cf->qualifiedName  = instKey;
    cf->returnRichType = SemaAccess<SemaDeductTag>::resolveType(
        sema, detail::substituteType(tmplFn->returnRichType, env.cTypes, &env.cPacks, &env.cVals, tu), env.candNs);
    cf->returnType = cf->returnRichType.toTypeKind();
    copyInstantiatedFunctionFlags(win, env, tu, cf);
    evalInstantiatedConditionalSpecs(sema, cf, env.candNs);
    populateInstantiatedTemplateArgs(win, env, cf);
    cf->params = std::move(expandedParams);
    cloneMemberInitializers(tmplFn, env, tu, cf);
    cf->body = dynamic_cast<compiler::parse::CompoundStmt*>(
        detail::cloneStmt(tmplFn->body, env.cTypes, env.cVals, tu, &env.cPacks));
    rewriteLocalStructsInBody(sema, cf->body, env);
    registerInstantiatedFunction(sema, instKey, std::move(expectedParams), cf);
    return cf;
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
