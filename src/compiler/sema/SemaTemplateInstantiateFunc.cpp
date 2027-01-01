/**
 * @file SemaTemplateInstantiateFunc.cpp
 * @brief Function template candidate filtering, local structs, and two-phase checking.
 */
#include "SemaTemplateInstantiateInternal.hpp"

namespace compiler::sema {

using compiler::sema::detail::bindTemplateParams;
using compiler::sema::detail::cloneExpr;
using compiler::sema::detail::cloneStmt;
using compiler::sema::detail::isExprDependent;
using compiler::sema::detail::isMoreSpecializedFunctionTemplate;
using compiler::sema::detail::matchesTemplateFnArity;
using compiler::sema::detail::SFINAEGuard;
using compiler::sema::detail::substituteType;
using detail::appendNamespacePrefixes;
using detail::checkSimplePhase1Expr;
using detail::ClassInstContext;
using detail::copyClassDeclMetadata;
using detail::filterNonVariadicCandidates;
using detail::injectEnclosingClassType;
using detail::InstantiatedNestedInfo;
using detail::InstantiatingStructGuard;
using detail::isOwnFieldName;
using detail::matchesFuncTmplArity;
using detail::matchOwnerStructTemplate;
using detail::MemberFuncCloneTarget;
using detail::Phase1Context;
using detail::Phase1WorkItem;
using detail::pushControlFlowChildren;
using detail::pushStructBases;
using detail::SelectedClassTemplate;
using detail::stripSpecOwnerSuffix;
using detail::structDeclContainsSymbol;
using detail::structHasDependentField;
using detail::TemplateBindings;
using detail::typeDependsOnTemplateParams;

/// @cond INTERNAL

namespace detail {
struct InstFuncLocalTag { };
} // namespace detail

namespace {

/** @brief Narrow function template candidates to those matching an expected call arity. */
void narrowCandidatesByExpectedArity(std::vector<compiler::parse::TemplateDecl*>& candidates, size_t expectedArgCount)
{
    if (expectedArgCount == static_cast<size_t>(-1)) {
        return;
    }
    std::vector<compiler::parse::TemplateDecl*> arityMatches;
    for (compiler::parse::TemplateDecl* td : candidates) {
        if (matchesTemplateFnArity(td->templatedFunction, expectedArgCount)) {
            arityMatches.push_back(td);
        }
    }
    if (!arityMatches.empty()) {
        candidates = std::move(arityMatches);
    }
}

} // namespace

template <> struct SemaAccess<detail::InstFuncLocalTag> {

    /** @brief Substitute types, params, member initializers, and body onto a cloned member function template. */
    static void populateClonedMemberFunc(Sema& self, const detail::MemberFuncCloneTarget& target,
        const compiler::parse::FunctionDecl* srcFn, compiler::parse::FunctionDecl* clonedFn,
        const detail::TemplateBindings& outer)
    {
        clonedFn->ownerStruct = target.dstOwnerQual;
        clonedFn->qualifiedName
            = target.dstOwnerQual + (srcFn->isConstructor ? std::string("::__ctor") : ("::" + srcFn->name));
        clonedFn->scopeNamespaces = target.dstScopeNs;
        clonedFn->returnRichType
            = substituteType(srcFn->returnRichType, outer.types, &outer.packs, &outer.vals, self.tu_);
        clonedFn->returnType   = clonedFn->returnRichType.toTypeKind();
        clonedFn->noexceptExpr = cloneExpr(srcFn->noexceptExpr, outer.types, outer.vals, self.tu_, &outer.packs);
        clonedFn->explicitCond = cloneExpr(srcFn->explicitCond, outer.types, outer.vals, self.tu_, &outer.packs);
        clonedFn->noexceptExpr = cloneExpr(srcFn->noexceptExpr, outer.types, outer.vals, self.tu_, &outer.packs);
        clonedFn->explicitCond = cloneExpr(srcFn->explicitCond, outer.types, outer.vals, self.tu_, &outer.packs);
        for (compiler::parse::ParamDecl& p : clonedFn->params) {
            p.richType     = substituteType(p.richType, outer.types, &outer.packs, &outer.vals, self.tu_);
            p.type         = p.richType.toTypeKind();
            p.defaultValue = cloneExpr(p.defaultValue, outer.types, outer.vals, self.tu_, &outer.packs);
        }
        for (compiler::parse::MemberInit& mi : clonedFn->memberInits) {
            substituteClonedMemberInit(self, target.dstOwnerSd, clonedFn->isConstructor, outer, mi);
        }
        clonedFn->body = dynamic_cast<compiler::parse::CompoundStmt*>(
            cloneStmt(srcFn->body, outer.types, outer.vals, self.tu_, &outer.packs));
    }

    /** @brief Substitute base-class alias and expressions in a cloned member-template constructor init. */
    static void substituteClonedMemberInit(const Sema& self, const compiler::parse::StructDecl* dstOwnerSd, bool isCtor,
        const detail::TemplateBindings& outer, compiler::parse::MemberInit& mi)
    {
        if (isCtor && !isOwnFieldName(dstOwnerSd, mi.memberName)) {
            const decltype((outer.types).end()) bit = outer.types.find(mi.memberName);
            if ((bit != outer.types.end()) && (bit->second.base == compiler::parse::BaseTypeKind::Struct)
                && !bit->second.isPointer() && !bit->second.isReference
                && self.structs_.contains(bit->second.structName)) {
                mi.memberName = bit->second.structName;
            }
        }
        if (mi.value != nullptr) {
            mi.value = cloneExpr(mi.value, outer.types, outer.vals, self.tu_, &outer.packs);
        }
        for (compiler::parse::Expr*& a : mi.args) {
            if (a != nullptr) {
                a = cloneExpr(a, outer.types, outer.vals, self.tu_, &outer.packs);
            }
        }
    }

    /** @brief Run all steps to build a complete concrete class template specialization. */
    static std::string buildConcreteClassInst(
        Sema& self, const detail::SelectedClassTemplate& sel, const std::string& instKey)
    {
        ClassInstContext ctx {};
        ctx.chosen   = sel.chosen;
        ctx.tmplSd   = sel.chosen->templatedStruct;
        ctx.instKey  = instKey;
        ctx.bindings = sel.bindings;

        auto instSdOwned = std::make_unique<compiler::parse::StructDecl>();
        ctx.instSd       = instSdOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(instSdOwned));
        copyClassDeclMetadata(ctx.tmplSd, ctx.instSd, instKey, sel.args);
        detail::applyTemplateAlignAsTypes(self, ctx);
        self.structs_[instKey] = ctx.instSd;
        if (ctx.instSd->isForwardDecl) {
            self.tu_->structs.push_back(ctx.instSd);
            return instKey;
        }
        return finishConcreteClassInst(self, ctx);
    }

    /** @brief Complete non-forward class template instantiation inside an InstantiatingStructGuard. */
    static std::string finishConcreteClassInst(Sema& self, detail::ClassInstContext& ctx)
    {
        InstantiatingStructGuard instGuard(self.instantiatingStructs_, ctx.instSd);
        detail::expandInstantiatedBases(self, ctx);
        detail::expandInstantiatedUsings(self, ctx);
        injectEnclosingClassType(ctx.tmplSd->name, ctx.tmplSd->qualifiedName, ctx.instKey, ctx.bindings.types);
        std::vector<const compiler::parse::StructDecl*> nestedBlueprints;
        std::vector<std::string> nestedInstKeys;
        detail::collectNestedBlueprints(self, ctx, nestedBlueprints, nestedInstKeys);
        ctx.instMemberNs = ctx.chosen->scopeNamespaces;
        if (std::find(ctx.instMemberNs.begin(), ctx.instMemberNs.end(), ctx.instKey) == ctx.instMemberNs.end()) {
            ctx.instMemberNs.push_back(ctx.instKey);
        }
        const std::string srcMemberOwnerKey = ctx.chosen->specializationArgs.empty()
            ? ctx.tmplSd->qualifiedName
            : (ctx.tmplSd->qualifiedName + "<__spec_" + std::to_string(ctx.tmplSd->location.offset) + ">");
        detail::cloneMemberTypeTemplates(self, ctx, srcMemberOwnerKey);
        if (!detail::resolveMemberAliasesAndConstants(self, ctx)) {
            return "";
        }
        const std::vector<InstantiatedNestedInfo> instNestedInfos
            = detail::instantiateNestedStructs(self, ctx, nestedBlueprints, nestedInstKeys);
        std::vector<compiler::parse::StructField> resolvedOwnFields = detail::resolveInstantiatedFields(self, ctx);
        instGuard.release();
        ctx.instSd->fields                  = std::move(resolvedOwnFields);
        self.declaredOwnFields_[ctx.instSd] = ctx.instSd->fields;
        self.structs_[ctx.instKey]          = ctx.instSd;
        self.laidOutStructs_.erase(ctx.instSd);
        self.layoutStruct(ctx.instSd);
        ctx.synthDtor = ctx.instSd->destructor;
        detail::relayoutDeferredDependents(self, ctx.instSd);
        if (!detail::evaluateClassStaticAsserts(self, ctx)) {
            return "";
        }
        return finalizeClassMembers(self, ctx, srcMemberOwnerKey, instNestedInfos);
    }

    /** @brief Instantiate methods, hidden friends, member templates, and special members. */
    static std::string finalizeClassMembers(Sema& self, const detail::ClassInstContext& ctx,
        const std::string& srcMemberOwnerKey, const std::vector<detail::InstantiatedNestedInfo>& instNestedInfos)
    {
        detail::instantiateClassMethods(self, ctx);
        detail::instantiateFriendFunctions(self, ctx);
        detail::evaluateCompleteClassSpecs(self, ctx);
        detail::relayoutIfPolymorphic(self, ctx.instSd);
        MemberFuncCloneTarget outerTarget {};
        outerTarget.srcOwnerQual  = srcMemberOwnerKey;
        outerTarget.srcOwnerShort = ctx.tmplSd->name;
        outerTarget.dstOwnerQual  = ctx.instKey;
        outerTarget.dstOwnerSd    = ctx.instSd;
        outerTarget.dstScopeNs    = ctx.chosen->scopeNamespaces;
        detail::cloneMemberFuncTemplates(self, ctx, outerTarget);
        for (const InstantiatedNestedInfo& ni : instNestedInfos) {
            MemberFuncCloneTarget nestedTarget {};
            nestedTarget.srcOwnerQual  = ni.srcOwnerQual;
            nestedTarget.srcOwnerShort = ni.srcOwnerShort;
            nestedTarget.dstOwnerQual  = ni.dstOwnerQual;
            nestedTarget.dstOwnerSd    = ni.dstOwnerSd;
            nestedTarget.dstScopeNs    = ni.dstScopeNs;
            detail::cloneMemberFuncTemplates(self, ctx, nestedTarget);
        }
        self.declareImplicitSpecialMembers(ctx.instSd);
        self.tu_->structs.push_back(ctx.instSd);
        return ctx.instKey;
    }

    /** @brief Collect matching function template candidates filtered by arity and non-variadic preference. */
    static std::vector<compiler::parse::TemplateDecl*> collectFuncTemplateCandidates(
        const Sema& self, const std::vector<std::string>& nameCandidates, size_t argCount, size_t expectedArgCount)
    {
        std::vector<compiler::parse::TemplateDecl*> candidates;
        for (const std::string& cand : nameCandidates) {
            for (compiler::parse::TemplateDecl* td : self.templates_) {
                if ((td->templatedFunction != nullptr) && ((td->qualifiedName == cand) || (td->name == cand))
                    && matchesFuncTmplArity(td, argCount)) {
                    candidates.push_back(td);
                }
            }
            if (!candidates.empty()) {
                break;
            }
        }
        if (candidates.empty()) {
            return candidates;
        }
        narrowCandidatesByExpectedArity(candidates, expectedArgCount);
        // [ISO/IEC 14882:2024 §13.7.7.2] Prefer non-variadic candidates when both match.
        std::vector<compiler::parse::TemplateDecl*> nonVariadic = filterNonVariadicCandidates(candidates);
        if (!nonVariadic.empty()) {
            candidates = std::move(nonVariadic);
        }
        return candidates;
    }

    /** @brief Filter function template candidates to those passing parameter binding and requires-clause. */
    static std::vector<compiler::parse::TemplateDecl*> filterSatisfiedFuncCandidates(Sema& self,
        const std::vector<compiler::parse::TemplateDecl*>& candidates, const std::vector<compiler::parse::Type>& args)
    {
        auto valEval
            = [&](compiler::parse::Expr* defExpr, const std::unordered_map<std::string, compiler::parse::Type>&,
                  const std::unordered_map<std::string, int64_t>& vals,
                  int64_t& outV) -> bool { return detail::callEvalConst(self, defExpr, outV, &vals); };
        std::vector<compiler::parse::TemplateDecl*> passing;
        for (compiler::parse::TemplateDecl* cand : candidates) {
            TemplateBindings cBindings;
            std::vector<compiler::parse::Type> cArgs = args;
            if (!bindTemplateParams(
                    cand->params, cArgs, cBindings.types, cBindings.vals, cBindings.packs, false,
                    [&](const compiler::parse::Type& defT) {
                        return detail::callResolveType(self, defT, cand->scopeNamespaces);
                    },
                    valEval, self.tu_)) {
                continue;
            }
            SFINAEGuard sfinae(self.diagnostics_);
            if ((cand->requiresClause == nullptr)
                || self.satisfiesConstraint(cand->requiresClause, cBindings.types, cBindings.vals)) {
                passing.push_back(cand);
            }
        }
        return passing;
    }

    /** @brief Return true when function template a beats b by partial ordering or constraint subsumption. */
    static bool funcBeatsOther(
        const Sema& self, const compiler::parse::TemplateDecl* a, const compiler::parse::TemplateDecl* b)
    {
        const bool aMore = isMoreSpecializedFunctionTemplate(a, b, &self.structs_);
        const bool bMore = isMoreSpecializedFunctionTemplate(b, a, &self.structs_);
        if (aMore && !bMore) {
            return true;
        }
        if (bMore && !aMore) {
            return false;
        }
        return self.subsumesConstraint(a->requiresClause, b->requiresClause)
            && !self.subsumesConstraint(b->requiresClause, a->requiresClause);
    }

    /** @brief Select the unique best function template from passing candidates. */
    static compiler::parse::TemplateDecl* selectBestFuncCandidate(
        Sema& self, const std::vector<compiler::parse::TemplateDecl*>& passing, const std::string& tmplName)
    {
        if (passing.size() == 1u) {
            return passing[0];
        }
        for (size_t i = 0u; i < passing.size(); ++i) {
            bool beatsAll = true;
            for (size_t j = 0u; j < passing.size(); ++j) {
                if ((i != j) && !funcBeatsOther(self, passing[i], passing[j])) {
                    beatsAll = false;
                    break;
                }
            }
            if (beatsAll) {
                return passing[i];
            }
        }
        self.diagnostics_.emitError(compiler::diag::DiagnosticId::AmbiguousOverload, passing[0]->location, tmplName);
        return nullptr;
    }

    /** @brief Clone any local structs with dependent fields declared inside an instantiated function body. */
    static void rewriteLocalStructsIter(
        Sema& self, compiler::parse::Stmt* root, const detail::TemplateBindings& bindings)
    {
        std::unordered_map<std::string, std::string> localStructMap;
        std::vector<compiler::parse::Stmt*> stack;
        stack.push_back(root);
        while (!stack.empty()) {
            compiler::parse::Stmt* s = stack.back();
            stack.pop_back();
            if (s == nullptr) {
                continue;
            }
            auto* vd = dynamic_cast<compiler::parse::VarDeclStmt*>(s);
            if (vd != nullptr) {
                rewriteOneLocalStructVarDecl(self, vd, bindings, localStructMap);
                continue;
            }
            pushControlFlowChildren(s, stack);
        }
    }

    /** @brief Rewrite one local-struct VarDeclStmt to point at a freshly instantiated clone. */
    static void rewriteOneLocalStructVarDecl(Sema& self, compiler::parse::VarDeclStmt* vd,
        const detail::TemplateBindings& bindings, std::unordered_map<std::string, std::string>& localStructMap)
    {
        if ((vd->richType.base != compiler::parse::BaseTypeKind::Struct)
            || (!vd->richType.structName.starts_with("__local_")
                && (vd->richType.structName.find("::__local_") == std::string::npos))) {
            return;
        }
        const std::string origName             = vd->richType.structName;
        decltype((localStructMap).end()) mapIt = localStructMap.find(origName);
        if (mapIt == localStructMap.end()) {
            const std::string clonedName = cloneDependentLocalStruct(self, origName, bindings);
            if (!clonedName.empty()) {
                localStructMap[origName] = clonedName;
                mapIt                    = localStructMap.find(origName);
            }
        }
        if (mapIt != localStructMap.end()) {
            vd->richType.structName = mapIt->second;
            if ((self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)) {
                vd->richType.canonicalType = self.tu_->typeSystem->getRecordType(mapIt->second);
            }
        }
    }

    /** @brief Clone a dependent local struct declaration inside a template function body. */
    static std::string cloneDependentLocalStruct(
        Sema& self, const std::string& origName, const detail::TemplateBindings& bindings)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(origName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr) || !structHasDependentField(sit->second)) {
            return "";
        }
        auto clonedOwned                      = std::make_unique<compiler::parse::StructDecl>(*sit->second);
        compiler::parse::StructDecl* clonedSd = clonedOwned.get();
        const std::string newName             = origName + "__inst_" + std::to_string(self.tu_->structs.size());
        clonedSd->name                        = newName;
        clonedSd->qualifiedName               = newName;
        clonedSd->isTemplateInstantiation     = true;
        for (compiler::parse::StructField& f : clonedSd->fields) {
            compiler::parse::Expr* origLenExpr = f.type.arrayLengthExpr;
            f.type                             = substituteType(f.type, bindings.types, &bindings.packs);
            if (origLenExpr != nullptr) {
                f.type.arrayLengthExpr
                    = cloneExpr(origLenExpr, bindings.types, bindings.vals, self.tu_, &bindings.packs);
            }
        }
        self.tu_->synthesizedNodes.push_back(std::move(clonedOwned));
        self.tu_->structs.push_back(clonedSd);
        self.structs_[newName] = clonedSd;
        self.layoutStruct(clonedSd);
        return newName;
    }

    /** @brief Check whether name exists in owner struct scope or enclosing bases during Phase-1. */
    static bool hasEnclosingClassSymbol(const Sema& self, const std::string& startOwner, const std::string& name)
    {
        struct OwnerSearchState {
            std::unordered_set<std::string> visited;
            std::vector<std::string> baseStack;
        };
        OwnerSearchState state;
        state.baseStack.push_back(startOwner);
        state.visited.insert(startOwner);
        while (!state.baseStack.empty()) {
            const std::string owner = std::move(state.baseStack.back());
            state.baseStack.pop_back();
            const std::string baseOwner = stripSpecOwnerSuffix(owner);
            if (hasDirectSymbol(self, owner + "::" + name) || hasDirectSymbol(self, baseOwner + "::" + name)) {
                return true;
            }
            if (hasMemberTemplateNamed(self, owner, name)
                || hasOwnerStructMember(self, owner, name, state.visited, state.baseStack)) {
                return true;
            }
        }
        return false;
    }

    /** @brief Check whether name exists directly in any Sema symbol table. */
    static bool hasDirectSymbol(const Sema& self, const std::string& qn)
    {
        return self.functions_.contains(qn) || self.overloads_.contains(qn) || self.globals_.contains(qn)
            || self.constants_.contains(qn) || self.structs_.contains(qn) || self.enums_.contains(qn)
            || self.concepts_.contains(qn) || self.aliases_.contains(qn);
    }

    /** @brief Check whether a member function template named name belongs to owner. */
    static bool hasMemberTemplateNamed(const Sema& self, const std::string& owner, const std::string& name)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedFunction != nullptr) && (td->templatedFunction->ownerStruct == owner)
                && (td->name == name)) {
                return true;
            }
        }
        return false;
    }

    /** @brief Check concrete and templated owner structs for name and enqueue base classes. */
    static bool hasOwnerStructMember(const Sema& self, const std::string& owner, const std::string& name,
        std::unordered_set<std::string>& visited, std::vector<std::string>& baseStack)
    {
        const std::string baseOwner               = stripSpecOwnerSuffix(owner);
        const decltype((self.structs_).end()) sit = self.structs_.find(baseOwner);
        if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
            if (structDeclContainsSymbol(sit->second, name, false)) {
                return true;
            }
            pushStructBases(sit->second, visited, baseStack);
        }
        for (const compiler::parse::TemplateDecl* ctd : self.templates_) {
            if (!matchOwnerStructTemplate(ctd, owner)) {
                continue;
            }
            if (structDeclContainsSymbol(ctd->templatedStruct, name, true)) {
                return true;
            }
            pushStructBases(ctd->templatedStruct, visited, baseStack);
        }
        return false;
    }

    /** @brief Check whether name is visible as a global, template, or enclosing-namespace symbol. */
    static bool hasNamespaceSymbol(const Sema& self, const compiler::parse::TemplateDecl* tmpl, const std::string& name)
    {
        if (name.starts_with("__builtin_") || name.starts_with("__atomic_")) {
            return true;
        }
        if (!tmpl->templatedFunction->ownerStruct.empty()
            && hasEnclosingClassSymbol(self, tmpl->templatedFunction->ownerStruct, name)) {
            return true;
        }
        if (hasDirectSymbol(self, name)) {
            return true;
        }
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td->name == name) || (td->qualifiedName == name)) {
                return true;
            }
        }
        std::vector<std::string> prefixed;
        appendNamespacePrefixes(name, tmpl->scopeNamespaces, prefixed);
        for (const std::string& qn : prefixed) {
            if (hasDirectSymbol(self, qn)) {
                return true;
            }
        }
        std::string sgVal;
        if (self.scopeGraph_.resolveValueOrConstantName(name, tmpl->scopeNamespaces, self.blockUsings_, sgVal)
            && hasDirectSymbol(self, sgVal)) {
            return true;
        }
        std::vector<compiler::parse::FunctionDecl*> sgFns;
        self.scopeGraph_.collectUnqualifiedFunctions(name, tmpl->scopeNamespaces, self.blockUsings_, sgFns);
        return !sgFns.empty();
    }

    /** @brief Seed Phase-1 context with template parameters, function params, and enclosing class params. */
    // clean-allow: CC-004 (pre-existing SemaAccess Phase-1 seeding)
    static void seedPhase1Context(const Sema& self, detail::Phase1Context& ctx)
    {
        for (const compiler::parse::TemplateParam& tp : ctx.tmpl->params) {
            ctx.tparams.insert(tp.name);
        }
        ctx.depExprNames = ctx.tparams;
        for (const compiler::parse::ParamDecl& p : ctx.tmpl->templatedFunction->params) {
            ctx.localVars.insert(p.name);
            if (p.richType.base == compiler::parse::BaseTypeKind::TemplateParam) {
                ctx.tparams.insert(p.richType.structName);
            }
            if (typeDependsOnTemplateParams(p.richType, ctx.tparams)) {
                ctx.depExprNames.insert(p.name);
            }
        }
        if (ctx.tmpl->templatedFunction->ownerStruct.empty()) {
            return;
        }
        std::string ownerPrefix = ctx.tmpl->templatedFunction->ownerStruct;
        while (!ownerPrefix.empty()) {
            for (const compiler::parse::TemplateDecl* ctd : self.templates_) {
                if (matchOwnerStructTemplate(ctd, ownerPrefix)) {
                    for (const compiler::parse::TemplateParam& ctp : ctd->params) {
                        ctx.tparams.insert(ctp.name);
                        ctx.depExprNames.insert(ctp.name);
                    }
                }
            }
            const std::string basePrefix = stripSpecOwnerSuffix(ownerPrefix);
            const size_t sep             = basePrefix.rfind("::");
            if (sep == std::string::npos) {
                break;
            }
            ownerPrefix = basePrefix.substr(0u, sep);
        }
        const std::string directOwner             = stripSpecOwnerSuffix(ctx.tmpl->templatedFunction->ownerStruct);
        const decltype((self.structs_).end()) sit = self.structs_.find(directOwner);
        if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
            for (const compiler::parse::StructField& f : sit->second->fields) {
                ctx.localVars.insert(f.name);
            }
        }
    }

    /** @brief Iteratively validate non-dependent names inside a Phase-1 expression subtree. */
    static bool checkPhase1Expr(const Sema& self, const detail::Phase1Context& ctx, const compiler::parse::Expr* root)
    {
        std::vector<const compiler::parse::Expr*> stack;
        stack.push_back(root);
        while (!stack.empty()) {
            const compiler::parse::Expr* e = stack.back();
            stack.pop_back();
            if (e == nullptr) {
                continue;
            }
            if (checkSimplePhase1Expr(e, stack)) {
                continue;
            }
            if (!checkPhase1LeafExpr(self, ctx, e, stack)) {
                return false;
            }
        }
        return true;
    }

    /** @brief Validate DeclRef, Sizeof, and Call expressions in Phase-1 name lookup. */
    static bool checkPhase1LeafExpr(const Sema& self, const detail::Phase1Context& ctx, const compiler::parse::Expr* e,
        std::vector<const compiler::parse::Expr*>& stack)
    {
        const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(e);
        if (ref != nullptr) {
            if (!ctx.tparams.contains(ref->name) && !ctx.localVars.contains(ref->name)
                && !hasNamespaceSymbol(self, ctx.tmpl, ref->name)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::UndeclaredIdentifier, ref->location, ref->name);
                return false;
            }
            return true;
        }
        const auto* sz = dynamic_cast<const compiler::parse::SizeofExpr*>(e);
        if (sz != nullptr) {
            if (sz->isPackSize && !ctx.tparams.contains(sz->packName) && !ctx.localVars.contains(sz->packName)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::UndeclaredIdentifier, sz->location, sz->packName);
                return false;
            }
            if (!sz->isPackSize && !sz->isType) {
                stack.push_back(sz->queryExpr);
            }
            return true;
        }
        const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(e);
        if (call != nullptr) {
            return checkPhase1CallExpr(self, ctx, call, stack);
        }
        return true;
    }

    /** @brief Validate a CallExpr callee and enqueue its argument expressions for Phase-1 checking. */
    static bool checkPhase1CallExpr(const Sema& self, const detail::Phase1Context& ctx,
        const compiler::parse::CallExpr* call, std::vector<const compiler::parse::Expr*>& stack)
    {
        bool anyArgDep = false;
        for (const compiler::parse::Expr* a : call->args) {
            anyArgDep = anyArgDep || isExprDependent(a, ctx.depExprNames);
            stack.push_back(a);
        }
        const auto* memCallee = dynamic_cast<const compiler::parse::MemberExpr*>(call->calleeExpr);
        if (memCallee != nullptr) {
            stack.push_back(memCallee->base);
            return true;
        }
        const bool isPlainCallee = (call->calleeExpr == nullptr)
            || (dynamic_cast<const compiler::parse::DeclRefExpr*>(call->calleeExpr) != nullptr);
        if (isPlainCallee && !call->callee.empty() && !anyArgDep && !ctx.tparams.contains(call->callee)
            && !ctx.localVars.contains(call->callee) && !hasNamespaceSymbol(self, ctx.tmpl, call->callee)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::UndeclaredIdentifier, call->location, call->callee);
            return false;
        }
        return true;
    }

    /** @brief Iteratively validate non-dependent names inside a Phase-1 statement tree. */
    static bool checkPhase1Stmt(Sema& self, detail::Phase1Context& ctx, const compiler::parse::Stmt* root)
    {
        std::vector<Phase1WorkItem> stack;
        stack.push_back(Phase1WorkItem { .stmt = root, .expr = nullptr });
        while (!stack.empty()) {
            const Phase1WorkItem item = stack.back();
            stack.pop_back();
            if (item.expr != nullptr) {
                if (!checkPhase1Expr(self, ctx, item.expr)) {
                    return false;
                }
                continue;
            }
            const compiler::parse::Stmt* st = item.stmt;
            // [ISO/IEC 14882:2024 P2593R1] Defer static_assert(false) inside templates until instantiation.
            if ((st == nullptr) || (dynamic_cast<const compiler::parse::StaticAssertDecl*>(st) != nullptr)) {
                continue;
            }
            if (!processPhase1StmtNode(self, ctx, st, stack)) {
                return false;
            }
        }
        return true;
    }

    /** @brief Dispatch one Phase-1 statement node, checking its direct expressions and enqueueing children. */
    static bool processPhase1StmtNode(const Sema& self, detail::Phase1Context& ctx, const compiler::parse::Stmt* st,
        std::vector<Phase1WorkItem>& stack)
    {
        const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(st);
        if (blk != nullptr) {
            for (size_t i = blk->statements.size(); i > 0u; --i) {
                stack.push_back(Phase1WorkItem { .stmt = blk->statements[i - 1u], .expr = nullptr });
            }
            return true;
        }
        // [temp.res] A local type alias can name a functional cast.
        // @satisfies REQ-CPP23-13.7.7.3-01-L06
        const auto* alias = dynamic_cast<const compiler::parse::UsingDecl*>(st);
        if ((alias != nullptr) && alias->isTypeAlias) {
            ctx.localVars.insert(alias->name);
            if (typeDependsOnTemplateParams(alias->aliasTarget, ctx.tparams)) {
                ctx.depExprNames.insert(alias->name);
            }
            return true;
        }
        const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(st);
        if (vd != nullptr) {
            ctx.localVars.insert(vd->name);
            if (typeDependsOnTemplateParams(vd->richType, ctx.tparams)
                || isExprDependent(vd->initializer, ctx.depExprNames)) {
                ctx.depExprNames.insert(vd->name);
            }
            return checkPhase1Expr(self, ctx, vd->initializer);
        }
        const auto* rs = dynamic_cast<const compiler::parse::ReturnStmt*>(st);
        if (rs != nullptr) {
            return checkPhase1Expr(self, ctx, rs->value);
        }
        const auto* es = dynamic_cast<const compiler::parse::ExprStmt*>(st);
        if (es != nullptr) {
            return checkPhase1Expr(self, ctx, es->expr);
        }
        return detail::processPhase1BranchStmt(st, stack);
    }
};

namespace detail {

void populateClonedMemberFunc(Sema& self, const detail::MemberFuncCloneTarget& target,
    const compiler::parse::FunctionDecl* srcFn, compiler::parse::FunctionDecl* clonedFn,
    const detail::TemplateBindings& outer)
{
    SemaAccess<InstFuncLocalTag>::populateClonedMemberFunc(self, target, srcFn, clonedFn, outer);
}

std::string buildConcreteClassInst(Sema& self, const detail::SelectedClassTemplate& sel, const std::string& instKey)
{
    return SemaAccess<InstFuncLocalTag>::buildConcreteClassInst(self, sel, instKey);
}

std::vector<compiler::parse::TemplateDecl*> collectFuncTemplateCandidates(
    const Sema& self, const std::vector<std::string>& nameCandidates, size_t argCount, size_t expectedArgCount)
{
    return SemaAccess<InstFuncLocalTag>::collectFuncTemplateCandidates(
        self, nameCandidates, argCount, expectedArgCount);
}

std::vector<compiler::parse::TemplateDecl*> filterSatisfiedFuncCandidates(Sema& self,
    const std::vector<compiler::parse::TemplateDecl*>& candidates, const std::vector<compiler::parse::Type>& args)
{
    return SemaAccess<InstFuncLocalTag>::filterSatisfiedFuncCandidates(self, candidates, args);
}

compiler::parse::TemplateDecl* selectBestFuncCandidate(
    Sema& self, const std::vector<compiler::parse::TemplateDecl*>& passing, const std::string& tmplName)
{
    return SemaAccess<InstFuncLocalTag>::selectBestFuncCandidate(self, passing, tmplName);
}

void rewriteLocalStructsIter(Sema& self, compiler::parse::Stmt* root, const detail::TemplateBindings& bindings)
{
    SemaAccess<InstFuncLocalTag>::rewriteLocalStructsIter(self, root, bindings);
}

void seedPhase1Context(const Sema& self, detail::Phase1Context& ctx)
{
    SemaAccess<InstFuncLocalTag>::seedPhase1Context(self, ctx);
}

bool checkPhase1Stmt(Sema& self, detail::Phase1Context& ctx, const compiler::parse::Stmt* root)
{
    return SemaAccess<InstFuncLocalTag>::checkPhase1Stmt(self, ctx, root);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
