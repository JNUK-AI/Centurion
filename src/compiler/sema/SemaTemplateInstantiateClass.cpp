/**
 * @file SemaTemplateInstantiateClass.cpp
 * @brief Class template base expansion, nested blueprints, and member alias instantiation.
 */
#include "SemaTemplateInstantiateInternal.hpp"

namespace compiler::sema {

using compiler::sema::detail::bindTemplateParams;
using compiler::sema::detail::cloneExpr;
using compiler::sema::detail::cloneStmt;
using compiler::sema::detail::expandTypeList;
using compiler::sema::detail::findTypePackName;
using compiler::sema::detail::isMoreSpecializedPartialSpec;
using compiler::sema::detail::substituteType;
using detail::ClassInstContext;
using detail::copyNestedStructMetadata;
using detail::hasTemplateWithQualName;
using detail::injectEnclosingClassType;
using detail::InstantiatedNestedInfo;
using detail::PartialSpecCandidate;
using detail::SelectedClassTemplate;
using detail::shadowInnerTemplateParams;
using detail::TemplateBindings;

/// @cond INTERNAL

namespace detail {
struct InstClassLocalTag { };
} // namespace detail

template <> struct SemaAccess<detail::InstClassLocalTag> {

    /** @brief Collect all matching partial specializations and pick the most specialized candidate. */
    static bool selectPartialClassSpec(Sema& self, const std::vector<std::string>& nameCandidates,
        const compiler::parse::TemplateDecl* primaryTd, const std::string& tmplName, detail::SelectedClassTemplate& sel)
    {
        std::vector<PartialSpecCandidate> partialCands;
        for (const std::string& cand : nameCandidates) {
            for (compiler::parse::TemplateDecl* td : self.templates_) {
                if ((td->templatedStruct == nullptr) || ((td->qualifiedName != cand) && (td->name != cand))
                    || !td->isPartialSpecialization || td->specializationArgs.empty()
                    || td->templatedStruct->isForwardDecl) {
                    continue;
                }
                if (detail::tryMatchFuncPartialSpec(self, td, sel.args, partialCands)) {
                    continue;
                }
                if (td->specializationArgs.back().isPackExpansion) {
                    detail::tryMatchVariadicPartialSpec(self, td, sel.args, partialCands);
                    continue;
                }
                detail::tryMatchSimplePartialSpec(self, td, primaryTd, sel.args, partialCands);
            }
            if (!partialCands.empty()) {
                break;
            }
        }
        return finalizePartialSpecWinner(self, partialCands, tmplName, sel);
    }

    /** @brief Choose the most specialized candidate from matched partial specializations. */
    static bool finalizePartialSpecWinner(Sema& self, std::vector<detail::PartialSpecCandidate>& partialCands,
        const std::string& tmplName, detail::SelectedClassTemplate& sel)
    {
        if (partialCands.empty()) {
            return true;
        }
        if (partialCands.size() == 1u) {
            sel.chosen   = partialCands[0].td;
            sel.bindings = std::move(partialCands[0].bindings);
            return true;
        }
        const size_t winnerIdx = findMostSpecializedPartial(self, partialCands);
        if (winnerIdx == partialCands.size()) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::AmbiguousOverload, partialCands[0].td->location, tmplName);
            return false;
        }
        sel.chosen   = partialCands[winnerIdx].td;
        sel.bindings = std::move(partialCands[winnerIdx].bindings);
        return true;
    }

    /** @brief Return the index of the partial specialization beating all others, or size() on ambiguity. */
    static size_t findMostSpecializedPartial(
        const Sema& self, const std::vector<detail::PartialSpecCandidate>& partialCands)
    {
        for (size_t i = 0u; i < partialCands.size(); ++i) {
            bool beatsAll = true;
            for (size_t j = 0u; j < partialCands.size(); ++j) {
                if ((i == j) || partialBeatsOther(self, partialCands[i].td, partialCands[j].td)) {
                    continue;
                }
                beatsAll = false;
                break;
            }
            if (beatsAll) {
                return i;
            }
        }
        return partialCands.size();
    }

    /** @brief Return true when partial specialization a is strictly more specialized than b. */
    static bool partialBeatsOther(
        const Sema& self, const compiler::parse::TemplateDecl* a, const compiler::parse::TemplateDecl* b)
    {
        const bool aMore = isMoreSpecializedPartialSpec(a, b, &self.structs_);
        const bool bMore = isMoreSpecializedPartialSpec(b, a, &self.structs_);
        if (aMore && !bMore) {
            return true;
        }
        if (!aMore && !bMore) {
            return self.subsumesConstraint(a->requiresClause, b->requiresClause)
                && !self.subsumesConstraint(b->requiresClause, a->requiresClause);
        }
        return false;
    }

    /** @brief Fall back to primary class/alias template selection, preferring complete definitions. */
    static void selectPrimaryClassFallback(
        Sema& self, const std::vector<std::string>& nameCandidates, detail::SelectedClassTemplate& sel)
    {
        std::vector<compiler::parse::Type> fwdArgs;
        TemplateBindings fwdBindings;
        for (int exactPass = 0; (exactPass < 2) && (sel.chosen == nullptr); ++exactPass) {
            for (const std::string& cand : nameCandidates) {
                tryBindPrimaryInPass(self, cand, exactPass == 0, sel, fwdArgs, fwdBindings);
                if (sel.chosen != nullptr) {
                    return;
                }
            }
        }
        if (sel.chosenForward != nullptr) {
            sel.chosen = sel.chosenForward;
            if (!fwdArgs.empty()) {
                sel.args     = std::move(fwdArgs);
                sel.bindings = std::move(fwdBindings);
            }
        }
    }

    /** @brief Try binding primary templates matching cand in exact or unqualified lookup pass. */
    // clean-allow: CC-002 (pre-existing SemaAccess helper signature)
    static void tryBindPrimaryInPass(Sema& self, const std::string& cand, bool exactMatch,
        detail::SelectedClassTemplate& sel, std::vector<compiler::parse::Type>& fwdArgs,
        detail::TemplateBindings& fwdBindings)
    {
        for (compiler::parse::TemplateDecl* td : self.templates_) {
            const bool nameHit = exactMatch ? (td->qualifiedName == cand) : (td->name == cand);
            if (((td->templatedStruct == nullptr) && (td->templatedAlias == nullptr)) || !nameHit
                || td->isExplicitSpecialization || td->isPartialSpecialization) {
                continue;
            }
            auto valEval
                = [&](compiler::parse::Expr* defExpr, const std::unordered_map<std::string, compiler::parse::Type>&,
                      const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
                return detail::callEvalConst(self, defExpr, outV, &vals, &td->scopeNamespaces);
            };
            TemplateBindings local;
            std::vector<compiler::parse::Type> boundArgs = sel.args;
            if (!bindTemplateParams(
                    td->params, boundArgs, local.types, local.vals, local.packs, true,
                    [&](const compiler::parse::Type& defT) {
                        return detail::callResolveType(self, defT, td->scopeNamespaces);
                    },
                    valEval, self.tu_)) {
                continue;
            }
            if ((td->templatedStruct != nullptr) && td->templatedStruct->isForwardDecl) {
                if (sel.chosenForward == nullptr) {
                    sel.chosenForward = td;
                    fwdArgs           = std::move(boundArgs);
                    fwdBindings       = std::move(local);
                }
                continue;
            }
            sel.chosen   = td;
            sel.args     = std::move(boundArgs);
            sel.bindings = std::move(local);
            return;
        }
    }

    /** @brief Instantiate an alias template specialization into self.aliases_. */
    static std::string instantiateAliasTemplate(
        Sema& self, const detail::SelectedClassTemplate& sel, const std::string& instKey)
    {
        const compiler::parse::Type substitutedAlias = substituteType(sel.chosen->templatedAlias->targetType,
            sel.bindings.types, &sel.bindings.packs, &sel.bindings.vals, self.tu_);
        if ((substitutedAlias.structName.find("::") != std::string::npos)
            && substitutedAlias.structName.starts_with("__dependent_failure::")) {
            return "";
        }
        const compiler::parse::Type resolvedAlias = self.resolveType(substitutedAlias, sel.chosen->scopeNamespaces);
        if (!resolvedAlias.memberTypeName.empty()) {
            return "";
        }
        self.aliases_[instKey] = resolvedAlias;
        return instKey;
    }

    /** @brief Expand alignas(T...) pack attributes onto an instantiated StructDecl. */
    static void applyTemplateAlignAsTypes(Sema& self, const detail::ClassInstContext& ctx)
    {
        if (ctx.tmplSd->alignAsTypes.empty()) {
            return;
        }
        const std::vector<compiler::parse::Type> expanded = expandTypeList(
            ctx.tmplSd->alignAsTypes, ctx.bindings.types, &ctx.bindings.packs, &ctx.bindings.vals, self.tu_);
        for (const compiler::parse::Type& at : expanded) {
            const compiler::parse::Type resolvedAt = self.resolveType(at, ctx.chosen->scopeNamespaces);
            const uint64_t a                       = self.typeSizeAndAlign(resolvedAt).second;
            if (a > ctx.instSd->alignAsBytes) {
                ctx.instSd->alignAsBytes = a;
            }
        }
    }

    /** @brief Expand variadic base class packs and resolve substituted bases onto ctx.instSd. */
    static void expandInstantiatedBases(Sema& self, detail::ClassInstContext& ctx)
    {
        for (const compiler::parse::BaseClassSpec& bs : ctx.tmplSd->bases) {
            if (bs.isPackExpansion && expandVariadicBaseSpec(self, ctx, bs)) {
                continue;
            }
            compiler::parse::BaseClassSpec copy = bs;
            copy.isPackExpansion                = false;
            compiler::parse::Type srcBaseT      = bs.baseType;
            if (srcBaseT.structName.empty() && !bs.baseName.empty()) {
                srcBaseT.base       = compiler::parse::BaseTypeKind::Struct;
                srcBaseT.structName = bs.baseName;
            }
            const compiler::parse::Type resolvedBase = self.resolveType(
                substituteType(srcBaseT, ctx.bindings.types, &ctx.bindings.packs, &ctx.bindings.vals, self.tu_),
                ctx.chosen->scopeNamespaces);
            copy.baseType = resolvedBase;
            copy.baseName = resolvedBase.structName;
            ctx.instSd->bases.push_back(std::move(copy));
        }
        if (!ctx.instSd->bases.empty()) {
            ctx.instSd->baseStructName = ctx.instSd->bases[0].baseName;
        }
    }

    /** @brief Expand a pack-expansion BaseClassSpec if its type pack is bound. */
    static bool expandVariadicBaseSpec(
        Sema& self, detail::ClassInstContext& ctx, const compiler::parse::BaseClassSpec& bs)
    {
        compiler::parse::Type lookupT = bs.baseType;
        if (lookupT.base == compiler::parse::BaseTypeKind::Void) {
            lookupT.base       = compiler::parse::BaseTypeKind::Struct;
            lookupT.structName = bs.baseName;
        }
        const std::string packName                               = findTypePackName(lookupT, ctx.bindings.packs);
        const decltype((ctx.bindings.packs.typePacks).end()) pit = ctx.bindings.packs.typePacks.find(packName);
        if (pit == ctx.bindings.packs.typePacks.end()) {
            return false;
        }
        for (const compiler::parse::Type& elemT : pit->second) {
            compiler::parse::BaseClassSpec expanded = bs;
            expanded.isPackExpansion                = false;
            const compiler::parse::Type resolved    = self.resolveType(elemT, ctx.chosen->scopeNamespaces);
            expanded.baseType                       = resolved;
            expanded.baseName                       = resolved.structName;
            ctx.instSd->bases.push_back(std::move(expanded));
        }
        return true;
    }

    /** @brief Expand variadic member using-declarations such as `using Bases::operator()...;`. */
    static void expandInstantiatedUsings(Sema& self, detail::ClassInstContext& ctx)
    {
        ctx.instSd->memberUsings.clear();
        for (compiler::parse::UsingDecl* ud : ctx.tmplSd->memberUsings) {
            if (ud == nullptr) {
                continue;
            }
            if (ud->isPackExpansion && !ud->scopes.empty() && ctx.bindings.packs.typePacks.contains(ud->scopes[0])) {
                for (const compiler::parse::Type& elemT : ctx.bindings.packs.typePacks.at(ud->scopes[0])) {
                    auto uOwned             = std::make_unique<compiler::parse::UsingDecl>(*ud);
                    uOwned->isPackExpansion = false;
                    uOwned->scopes[0]       = self.resolveType(elemT, ctx.chosen->scopeNamespaces).structName;
                    ctx.instSd->memberUsings.push_back(uOwned.get());
                    self.tu_->synthesizedNodes.push_back(std::move(uOwned));
                }
                continue;
            }
            auto uOwned             = std::make_unique<compiler::parse::UsingDecl>(*ud);
            uOwned->isPackExpansion = false;
            if (!uOwned->scopes.empty()) {
                const decltype((ctx.bindings.types).end()) bit = ctx.bindings.types.find(uOwned->scopes[0]);
                if (bit != ctx.bindings.types.end()) {
                    uOwned->scopes[0] = bit->second.structName;
                }
            }
            ctx.instSd->memberUsings.push_back(uOwned.get());
            self.tu_->synthesizedNodes.push_back(std::move(uOwned));
        }
    }

    /** @brief Collect nested class/union blueprints and pre-register their instantiated names. */
    static void collectNestedBlueprints(Sema& self, detail::ClassInstContext& ctx,
        std::vector<const compiler::parse::StructDecl*>& nestedBlueprints, std::vector<std::string>& nestedInstKeys)
    {
        const std::string nestedPrefix = ctx.tmplSd->qualifiedName + "::";
        const size_t origStructCount   = self.tu_->structs.size();
        for (size_t si = 0u; si < origStructCount; ++si) {
            const compiler::parse::StructDecl* cand = self.tu_->structs[si];
            if ((cand != nullptr) && !cand->isTemplateInstantiation && cand->qualifiedName.starts_with(nestedPrefix)) {
                nestedBlueprints.push_back(cand);
            }
        }
        nestedInstKeys.reserve(nestedBlueprints.size());
        for (const compiler::parse::StructDecl* nb : nestedBlueprints) {
            const std::string relPath  = nb->qualifiedName.substr(nestedPrefix.size());
            const std::string nInstKey = ctx.instKey + "::" + relPath;
            nestedInstKeys.push_back(nInstKey);
            compiler::parse::Type nType {};
            nType.base                            = compiler::parse::BaseTypeKind::Struct;
            nType.structName                      = nInstKey;
            ctx.bindings.types[nb->qualifiedName] = nType;
            self.aliases_[nInstKey]               = nType;
            if (relPath.find("::") == std::string::npos) {
                ctx.bindings.types[nb->name] = nType;
            }
        }
    }

    /** @brief Clone member alias/struct templates owned by the primary/spec template into ctx.instKey. */
    static void cloneMemberTypeTemplates(
        Sema& self, const detail::ClassInstContext& ctx, const std::string& srcMemberOwnerKey)
    {
        const size_t origTmplCount = self.templates_.size();
        for (size_t ti = 0u; ti < origTmplCount; ++ti) {
            compiler::parse::TemplateDecl* mtd = self.templates_[ti];
            if ((mtd == nullptr) || (mtd->templatedFunction != nullptr)
                || ((mtd->templatedAlias == nullptr) && (mtd->templatedStruct == nullptr))
                || mtd->scopeNamespaces.empty() || (mtd->scopeNamespaces.back() != srcMemberOwnerKey)) {
                continue;
            }
            const std::string memberQual = ctx.instKey + "::" + mtd->name;
            if (hasTemplateWithQualName(self.templates_, memberQual)) {
                continue;
            }
            cloneOneMemberTypeTemplate(self, ctx, mtd, memberQual);
        }
    }

    /** @brief Clone a single member alias or struct template declaration. */
    static void cloneOneMemberTypeTemplate(Sema& self, const detail::ClassInstContext& ctx,
        compiler::parse::TemplateDecl* mtd, const std::string& memberQual)
    {
        TemplateBindings outer = ctx.bindings;
        injectEnclosingClassType(ctx.tmplSd->name, ctx.tmplSd->qualifiedName, ctx.instKey, outer.types);
        shadowInnerTemplateParams(mtd->params, outer);
        auto mtdOwned                           = std::make_unique<compiler::parse::TemplateDecl>(*mtd);
        compiler::parse::TemplateDecl* clonedTd = mtdOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(mtdOwned));
        clonedTd->qualifiedName   = memberQual;
        clonedTd->scopeNamespaces = ctx.instMemberNs;
        for (compiler::parse::TemplateParam& tp : clonedTd->params) {
            if (tp.isTypeParam && (tp.defaultType.base != compiler::parse::BaseTypeKind::Void)) {
                tp.defaultType = substituteType(tp.defaultType, outer.types, &outer.packs, &outer.vals, self.tu_);
            }
        }
        clonedTd->requiresClause = cloneExpr(mtd->requiresClause, outer.types, outer.vals, self.tu_, &outer.packs);
        if (mtd->templatedAlias != nullptr) {
            auto aliasOwned = std::make_unique<compiler::parse::TypeAliasDecl>(*mtd->templatedAlias);
            compiler::parse::TypeAliasDecl* clonedAlias = aliasOwned.get();
            self.tu_->synthesizedNodes.push_back(std::move(aliasOwned));
            clonedAlias->qualifiedName = memberQual;
            clonedAlias->targetType
                = substituteType(mtd->templatedAlias->targetType, outer.types, &outer.packs, &outer.vals, self.tu_);
            clonedTd->templatedAlias = clonedAlias;
        } else if (mtd->templatedStruct != nullptr) {
            clonedTd->templatedStruct = cloneMemberStructBody(self, mtd->templatedStruct, clonedTd, memberQual, outer);
        } else {
            // Non-alias, non-struct member templates are ignored.
        }
        self.templates_.push_back(clonedTd);
        self.tu_->templates.push_back(clonedTd);
    }

    /** @brief Clone the StructDecl body of a member struct template. */
    static compiler::parse::StructDecl* cloneMemberStructBody(Sema& self, const compiler::parse::StructDecl* srcSd,
        const compiler::parse::TemplateDecl* clonedTd, const std::string& memberQual,
        const detail::TemplateBindings& outer)
    {
        auto sdOwned                          = std::make_unique<compiler::parse::StructDecl>(*srcSd);
        compiler::parse::StructDecl* clonedSd = sdOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(sdOwned));
        clonedSd->qualifiedName = memberQual;
        clonedSd->fields.clear();
        for (const compiler::parse::StructField& f : srcSd->fields) {
            compiler::parse::StructField cf = f;
            cf.type                         = substituteType(f.type, outer.types, &outer.packs, &outer.vals, self.tu_);
            cf.ownerStruct                  = memberQual;
            cf.defaultInit                  = cloneExpr(f.defaultInit, outer.types, outer.vals, self.tu_, &outer.packs);
            clonedSd->fields.push_back(std::move(cf));
        }
        clonedSd->staticConstants.clear();
        for (const compiler::parse::VarDeclStmt* sc : srcSd->staticConstants) {
            auto scOwned         = std::make_unique<compiler::parse::VarDeclStmt>(*sc);
            scOwned->richType    = substituteType(sc->richType, outer.types, &outer.packs, &outer.vals, self.tu_);
            scOwned->initializer = cloneExpr(sc->initializer, outer.types, outer.vals, self.tu_, &outer.packs);
            clonedSd->staticConstants.push_back(scOwned.get());
            self.tu_->synthesizedNodes.push_back(std::move(scOwned));
        }
        cloneMemberStructMethods(self, srcSd, clonedSd, clonedTd->scopeNamespaces, memberQual, outer);
        return clonedSd;
    }

    /** @brief Clone methods inside a member struct template body. */
    // clean-allow: CC-002 (pre-existing SemaAccess helper signature)
    static void cloneMemberStructMethods(Sema& self, const compiler::parse::StructDecl* srcSd,
        compiler::parse::StructDecl* clonedSd, const std::vector<std::string>& scopeNs, const std::string& memberQual,
        const detail::TemplateBindings& outer)
    {
        clonedSd->methods.clear();
        for (const compiler::parse::FunctionDecl* sm : srcSd->methods) {
            auto smOwned                       = std::make_unique<compiler::parse::FunctionDecl>(*sm);
            compiler::parse::FunctionDecl* csm = smOwned.get();
            self.tu_->synthesizedNodes.push_back(std::move(smOwned));
            csm->ownerStruct     = memberQual;
            csm->qualifiedName   = memberQual + "::" + (csm->isConstructor ? std::string("__ctor") : csm->name);
            csm->scopeNamespaces = scopeNs;
            csm->returnRichType  = substituteType(sm->returnRichType, outer.types, &outer.packs, &outer.vals, self.tu_);
            csm->returnType      = csm->returnRichType.toTypeKind();
            for (compiler::parse::ParamDecl& p : csm->params) {
                p.richType     = substituteType(p.richType, outer.types, &outer.packs, &outer.vals, self.tu_);
                p.type         = p.richType.toTypeKind();
                p.defaultValue = cloneExpr(p.defaultValue, outer.types, outer.vals, self.tu_, &outer.packs);
            }
            csm->body = dynamic_cast<compiler::parse::CompoundStmt*>(
                cloneStmt(sm->body, outer.types, outer.vals, self.tu_, &outer.packs));
            clonedSd->methods.push_back(csm);
        }
    }

    /**
     * @brief Delay qualified names until the matching class alias is available.
     * @satisfies REQ-CPP23-13-03-L01
     */
    static bool needsDeferredOwner(
        const std::string& name, const std::vector<const compiler::parse::VarDeclStmt*>& pending)
    {
        const size_t sep = name.find("::");
        if (sep == std::string::npos) {
            return false;
        }
        const std::string owner = "__type_alias__:" + name.substr(0, sep);
        for (const compiler::parse::VarDeclStmt* alias : pending) {
            if (alias->name == owner) {
                return true;
            }
        }
        return false;
    }

    /** @brief Three-pass resolution of member type aliases and static constexpr constants. */
    static bool resolveMemberAliasesAndConstants(Sema& self, detail::ClassInstContext& ctx)
    {
        // Pass 1: resolve non-dependent member type aliases.
        std::vector<const compiler::parse::VarDeclStmt*> deferredAliases;
        for (const compiler::parse::VarDeclStmt* sc : ctx.tmplSd->staticConstants) {
            if (!sc->name.starts_with("__type_alias__:")) {
                continue;
            }
            const std::string aliasShort = sc->name.substr(15u);
            const compiler::parse::Type subT
                = substituteType(sc->richType, ctx.bindings.types, &ctx.bindings.packs, &ctx.bindings.vals, self.tu_);
            if (subT.structName.starts_with("__dependent_failure::")) {
                return false;
            }
            if (subT.hasTemplateArgs || !subT.templateArgs.empty() || (subT.nonTypeExpr != nullptr)
                || needsDeferredOwner(subT.structName, deferredAliases)) {
                deferredAliases.push_back(sc);
                continue;
            }
            const compiler::parse::Type aliased = self.resolveType(subT, ctx.chosen->scopeNamespaces);
            if (!aliased.hasTemplateArgs && aliased.templateArgs.empty() && aliased.memberTypeName.empty()) {
                self.aliases_[ctx.instKey + "::" + aliasShort] = aliased;
                ctx.bindings.types[aliasShort]                 = aliased;
            } else {
                deferredAliases.push_back(sc);
            }
        }
        // Pass 2: evaluate static constexpr constants.
        evaluateStaticConstants(self, ctx);
        // Pass 3: resolve deferred aliases depending on evaluated static constants.
        for (const compiler::parse::VarDeclStmt* sc : deferredAliases) {
            const std::string aliasShort = sc->name.substr(15u);
            const compiler::parse::Type subT
                = substituteType(sc->richType, ctx.bindings.types, &ctx.bindings.packs, &ctx.bindings.vals, self.tu_);
            if (subT.structName.starts_with("__dependent_failure::")) {
                return false;
            }
            const compiler::parse::Type aliased            = self.resolveType(subT, ctx.chosen->scopeNamespaces);
            self.aliases_[ctx.instKey + "::" + aliasShort] = aliased;
            ctx.bindings.types[aliasShort]                 = aliased;
        }
        return true;
    }

    /** @brief Clone and evaluate non-alias static constexpr constants on ctx.instSd. */
    static void evaluateStaticConstants(Sema& self, detail::ClassInstContext& ctx)
    {
        for (const compiler::parse::VarDeclStmt* sc : ctx.tmplSd->staticConstants) {
            if (sc->name.starts_with("__type_alias__:")) {
                continue;
            }
            auto scOwned      = std::make_unique<compiler::parse::VarDeclStmt>(*sc);
            scOwned->richType = self.resolveType(
                substituteType(sc->richType, ctx.bindings.types, &ctx.bindings.packs), ctx.chosen->scopeNamespaces);
            scOwned->type = scOwned->richType.toTypeKind();
            scOwned->initializer
                = cloneExpr(sc->initializer, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
            compiler::parse::VarDeclStmt* scRaw = scOwned.get();
            self.tu_->synthesizedNodes.push_back(std::move(scOwned));
            ctx.instSd->staticConstants.push_back(scRaw);
            if (scRaw->initializer == nullptr) {
                continue;
            }
            const auto savedNs            = self.activeNamespaces_;
            const std::string savedStruct = self.activeStruct_;
            self.activeNamespaces_        = ctx.chosen->scopeNamespaces;
            self.activeStruct_            = ctx.instKey;
            if (self.analyzeExpr(scRaw->initializer)) {
                int64_t val = 0;
                if (self.evalConstExpr(scRaw->initializer, val)) {
                    self.constants_[ctx.instKey + "::" + scRaw->name] = val;
                    ctx.bindings.vals[scRaw->name]                    = val;
                }
            }
            self.activeNamespaces_ = savedNs;
            self.activeStruct_     = savedStruct;
        }
    }

    /** @brief Instantiate all nested class/union blueprints belonging to ctx.tmplSd. */
    static std::vector<detail::InstantiatedNestedInfo> instantiateNestedStructs(Sema& self,
        const detail::ClassInstContext& ctx, const std::vector<const compiler::parse::StructDecl*>& nestedBlueprints,
        const std::vector<std::string>& nestedInstKeys)
    {
        std::vector<InstantiatedNestedInfo> instNestedInfos;
        for (size_t ni = 0u; ni < nestedBlueprints.size(); ++ni) {
            const compiler::parse::StructDecl* nb = nestedBlueprints[ni];
            const std::string& nInstKey           = nestedInstKeys[ni];
            if (self.structs_.contains(nInstKey)) {
                continue;
            }
            instNestedInfos.push_back(instantiateOneNestedStruct(self, ctx, nb, nInstKey));
        }
        return instNestedInfos;
    }

    /** @brief Instantiate a single nested struct/union member of a class template specialization. */
    static detail::InstantiatedNestedInfo instantiateOneNestedStruct(Sema& self, const detail::ClassInstContext& ctx,
        const compiler::parse::StructDecl* nb, const std::string& nInstKey)
    {
        auto nOwned                        = std::make_unique<compiler::parse::StructDecl>();
        compiler::parse::StructDecl* nInst = nOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(nOwned));
        copyNestedStructMetadata(nb, nInst, nInstKey);
        // [temp.inst] Bind sibling base names before layout and overload resolution.
        if (!nb->bases.empty()) {
            auto nested   = ctx;
            nested.tmplSd = nb;
            nested.instSd = nInst;
            expandInstantiatedBases(self, nested);
        }
        nInst->alignAsExpr
            = cloneExpr(nb->alignAsExpr, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
        std::vector<std::string> nInstMemberNs = ctx.instMemberNs;
        nInstMemberNs.push_back(nInstKey);
        populateNestedMembers(self, ctx, nb, nInst, nInstMemberNs);
        self.structs_[nInstKey] = nInst;
        self.layoutStruct(nInst);
        compiler::parse::FunctionDecl* synthDtor = nInst->destructor;
        for (const compiler::parse::FunctionDecl* nm : nb->methods) {
            if ((nm != nullptr) && nm->isDestructor && (synthDtor != nullptr)) {
                detail::removeSynthesizedDestructor(self, nInst, synthDtor);
                synthDtor = nullptr;
            }
            detail::cloneNestedMethod(self, ctx, nm, nInst, nInstMemberNs);
        }
        // [temp.friend] Give each nested class its own substituted friend declarations.
        if (!nb->friendFunctions.empty()) {
            detail::ClassInstContext nested = ctx;
            nested.tmplSd                   = nb;
            nested.instSd                   = nInst;
            nested.instKey                  = nInstKey;
            nested.instMemberNs             = nInstMemberNs;
            detail::instantiateFriendFunctions(self, nested);
        }
        self.declareImplicitSpecialMembers(nInst);
        self.tu_->structs.push_back(nInst);
        InstantiatedNestedInfo info {};
        info.srcOwnerQual  = nb->qualifiedName;
        info.srcOwnerShort = nb->name;
        info.dstOwnerQual  = nInstKey;
        info.dstOwnerSd    = nInst;
        info.dstScopeNs    = nInstMemberNs;
        return info;
    }

    /** @brief Populate static constants, type aliases, and fields of an instantiated nested struct. */
    static void populateNestedMembers(Sema& self, const detail::ClassInstContext& ctx,
        const compiler::parse::StructDecl* nb, compiler::parse::StructDecl* nInst,
        const std::vector<std::string>& nInstMemberNs)
    {
        for (const compiler::parse::VarDeclStmt* sc : nb->staticConstants) {
            if (sc->name.starts_with("__type_alias__:")) {
                const std::string aliasShort = sc->name.substr(15u);
                const compiler::parse::Type subT
                    = substituteType(sc->richType, ctx.bindings.types, &ctx.bindings.packs);
                if (!subT.structName.starts_with("__dependent_failure::")) {
                    self.aliases_[nInst->qualifiedName + "::" + aliasShort] = self.resolveType(subT, nInstMemberNs);
                }
                continue;
            }
            auto scOwned      = std::make_unique<compiler::parse::VarDeclStmt>(*sc);
            scOwned->richType = self.resolveType(
                substituteType(sc->richType, ctx.bindings.types, &ctx.bindings.packs), nInstMemberNs);
            scOwned->type = scOwned->richType.toTypeKind();
            scOwned->initializer
                = cloneExpr(sc->initializer, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
            nInst->staticConstants.push_back(scOwned.get());
            self.tu_->synthesizedNodes.push_back(std::move(scOwned));
        }
        for (const compiler::parse::StructField& f : nb->fields) {
            compiler::parse::StructField cf = f;
            cf.ownerStruct                  = nInst->qualifiedName;

            cf.type = self.resolveType(substituteType(f.type, ctx.bindings.types, &ctx.bindings.packs), nInstMemberNs);
            cf.defaultInit
                = cloneExpr(f.defaultInit, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
            nInst->fields.push_back(std::move(cf));
        }
    }
};

namespace detail {

bool selectPartialClassSpec(Sema& self, const std::vector<std::string>& nameCandidates,
    const compiler::parse::TemplateDecl* primaryTd, const std::string& tmplName, detail::SelectedClassTemplate& sel)
{
    return SemaAccess<InstClassLocalTag>::selectPartialClassSpec(self, nameCandidates, primaryTd, tmplName, sel);
}

void selectPrimaryClassFallback(
    Sema& self, const std::vector<std::string>& nameCandidates, detail::SelectedClassTemplate& sel)
{
    SemaAccess<InstClassLocalTag>::selectPrimaryClassFallback(self, nameCandidates, sel);
}

std::string instantiateAliasTemplate(Sema& self, const detail::SelectedClassTemplate& sel, const std::string& instKey)
{
    return SemaAccess<InstClassLocalTag>::instantiateAliasTemplate(self, sel, instKey);
}

void applyTemplateAlignAsTypes(Sema& self, const detail::ClassInstContext& ctx)
{
    SemaAccess<InstClassLocalTag>::applyTemplateAlignAsTypes(self, ctx);
}

void expandInstantiatedBases(Sema& self, detail::ClassInstContext& ctx)
{
    SemaAccess<InstClassLocalTag>::expandInstantiatedBases(self, ctx);
}

void expandInstantiatedUsings(Sema& self, detail::ClassInstContext& ctx)
{
    SemaAccess<InstClassLocalTag>::expandInstantiatedUsings(self, ctx);
}

void collectNestedBlueprints(Sema& self, detail::ClassInstContext& ctx,
    std::vector<const compiler::parse::StructDecl*>& nestedBlueprints, std::vector<std::string>& nestedInstKeys)
{
    SemaAccess<InstClassLocalTag>::collectNestedBlueprints(self, ctx, nestedBlueprints, nestedInstKeys);
}

void cloneMemberTypeTemplates(Sema& self, const detail::ClassInstContext& ctx, const std::string& srcMemberOwnerKey)
{
    SemaAccess<InstClassLocalTag>::cloneMemberTypeTemplates(self, ctx, srcMemberOwnerKey);
}

bool resolveMemberAliasesAndConstants(Sema& self, detail::ClassInstContext& ctx)
{
    return SemaAccess<InstClassLocalTag>::resolveMemberAliasesAndConstants(self, ctx);
}

std::vector<detail::InstantiatedNestedInfo> instantiateNestedStructs(Sema& self, const detail::ClassInstContext& ctx,
    const std::vector<const compiler::parse::StructDecl*>& nestedBlueprints,
    const std::vector<std::string>& nestedInstKeys)
{
    return SemaAccess<InstClassLocalTag>::instantiateNestedStructs(self, ctx, nestedBlueprints, nestedInstKeys);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
