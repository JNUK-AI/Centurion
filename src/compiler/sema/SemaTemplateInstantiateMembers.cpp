/**
 * @file SemaTemplateInstantiateMembers.cpp
 * @brief Class template fields, static asserts, methods, friends, and member templates.
 */
#include "SemaTemplateInstantiateInternal.hpp"

namespace compiler::sema {

using compiler::sema::detail::bindPackElement;
using compiler::sema::detail::cloneExpr;
using compiler::sema::detail::cloneStmt;
using compiler::sema::detail::expandFunctionParams;
using compiler::sema::detail::findPackLengthInExpr;
using compiler::sema::detail::SFINAEGuard;
using compiler::sema::detail::substituteType;
using detail::ClassInstContext;
using detail::cloneSimpleMemberInit;
using detail::copyFriendFuncMetadata;
using detail::copyMethodDeclFlags;
using detail::hasMatchingEqualityOperator;
using detail::injectEnclosingClassType;
using detail::isMemberFuncTemplateAlreadyCloned;
using detail::isOwnFieldName;
using detail::joinScopePrefix;
using detail::MemberFuncCloneTarget;
using detail::shadowInnerTemplateParams;
using detail::TemplateBindings;

/// @cond INTERNAL

namespace detail {
struct InstMembersLocalTag { };
} // namespace detail

template <> struct SemaAccess<detail::InstMembersLocalTag> {

    /** @brief Clone and register one method of an instantiated nested struct. */
    static void cloneNestedMethod(Sema& self, const detail::ClassInstContext& ctx,
        const compiler::parse::FunctionDecl* nm, compiler::parse::StructDecl* nInst,
        const std::vector<std::string>& nInstMemberNs)
    {
        auto nmOwned                       = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* cnm = nmOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(nmOwned));
        cnm->location        = nm->location;
        cnm->name            = nm->isConstructor ? nInst->qualifiedName : nm->name;
        cnm->qualifiedName   = nInst->qualifiedName + "::" + (nm->isConstructor ? std::string("__ctor") : nm->name);
        cnm->ownerStruct     = nInst->qualifiedName;
        cnm->scopeNamespaces = nInstMemberNs;
        cnm->returnRichType  = self.resolveType(
            substituteType(nm->returnRichType, ctx.bindings.types, &ctx.bindings.packs), nInstMemberNs);
        cnm->returnType = cnm->returnRichType.toTypeKind();
        copyMethodDeclFlags(nm, cnm);
        TemplateBindings methodBindings = ctx.bindings;
        std::vector<compiler::parse::Type> npTypes;
        expandFunctionParams(
            nm->params, methodBindings.types, methodBindings.packs, cnm->params, npTypes,
            [&](const compiler::parse::Type& t) { return detail::callResolveType(self, t, nInstMemberNs); },
            &methodBindings.vals, self.tu_);
        for (compiler::parse::ParamDecl& cp : cnm->params) {
            if (cp.defaultValue != nullptr) {
                cp.defaultValue = cloneExpr(
                    cp.defaultValue, methodBindings.types, methodBindings.vals, self.tu_, &methodBindings.packs);
            }
        }
        for (const compiler::parse::MemberInit& mi : nm->memberInits) {
            cloneSimpleMemberInit(mi, mi.memberName, methodBindings, self.tu_, cnm);
        }
        cnm->body = dynamic_cast<compiler::parse::CompoundStmt*>(
            cloneStmt(nm->body, methodBindings.types, methodBindings.vals, self.tu_, &methodBindings.packs));
        registerInstantiatedMethod(self, cnm, std::move(npTypes));
        if (cnm->isDestructor) {
            nInst->destructor    = cnm;
            nInst->hasDestructor = true;
        }
        nInst->methods.push_back(cnm);
    }

    /** @brief Remove a prematurely synthesized implicit destructor before attaching a user-declared destructor. */
    static void removeSynthesizedDestructor(
        Sema& self, compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* synthDtor)
    {
        if ((sd == nullptr) || (synthDtor == nullptr)) {
            return;
        }
        sd->methods.erase(std::remove(sd->methods.begin(), sd->methods.end(), synthDtor), sd->methods.end());
        const decltype((self.overloads_).end()) oit = self.overloads_.find(synthDtor->qualifiedName);
        if (oit != self.overloads_.end()) {
            std::vector<Sema::FunctionSignature>& ovs = oit->second;
            ovs.erase(std::remove_if(ovs.begin(), ovs.end(),
                          [synthDtor](const Sema::FunctionSignature& sig) { return sig.decl == synthDtor; }),
                ovs.end());
        }
        const decltype((self.functions_).end()) fit = self.functions_.find(synthDtor->qualifiedName);
        if ((fit != self.functions_.end()) && (fit->second.decl == synthDtor)) {
            self.functions_.erase(fit);
        }
        if (sd->destructor == synthDtor) {
            sd->destructor = nullptr;
        }
    }

    /** @brief Register an instantiated member method or constructor in Sema overload and function tables. */
    static void registerInstantiatedMethod(
        Sema& self, compiler::parse::FunctionDecl* fn, std::vector<compiler::parse::Type> paramTypes)
    {
        const std::string funcKey
            = fn->isConstructor ? (fn->qualifiedName + "#" + std::to_string(fn->params.size())) : fn->qualifiedName;
        Sema::FunctionSignature sig {};
        sig.returnType     = fn->returnRichType;
        sig.paramTypes     = std::move(paramTypes);
        sig.linkage        = fn->linkage;
        sig.hasBody        = !fn->isDeclarationOnly;
        sig.isConstexpr    = fn->isConstexpr || fn->isConsteval;
        sig.isMemberMethod = fn->isMemberMethod;
        sig.ownerStruct    = fn->ownerStruct;
        sig.decl           = fn;
        sig.isConstMethod  = fn->isConstMethod;
        self.overloads_[fn->qualifiedName].push_back(sig);
        if (!fn->isConstructor && fn->isConstMethod) {
            self.functions_[funcKey + "#const"] = sig;
            if (!self.functions_.contains(funcKey)) {
                self.functions_[funcKey] = std::move(sig);
            }
        } else {
            self.functions_[funcKey] = std::move(sig);
        }
    }

    /** @brief Resolve own fields of the instantiated class template specialization. */
    static std::vector<compiler::parse::StructField> resolveInstantiatedFields(
        Sema& self, const detail::ClassInstContext& ctx)
    {
        std::vector<compiler::parse::StructField> resolvedOwnFields;
        resolvedOwnFields.reserve(ctx.tmplSd->fields.size());
        for (const compiler::parse::StructField& f : ctx.tmplSd->fields) {
            compiler::parse::StructField cf = f;
            cf.type                         = self.resolveType(
                substituteType(f.type, ctx.bindings.types, &ctx.bindings.packs, &ctx.bindings.vals, self.tu_),
                ctx.chosen->scopeNamespaces);
            resolveFieldArrayBounds(self, ctx, cf.type);
            cf.defaultInit
                = cloneExpr(f.defaultInit, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
            resolvedOwnFields.push_back(std::move(cf));
        }
        return resolvedOwnFields;
    }

    /** @brief Resolve arrayLengthParam or dependent arrayLengthExpr on an instantiated field type. */
    static void resolveFieldArrayBounds(Sema& self, const detail::ClassInstContext& ctx, compiler::parse::Type& ft)
    {
        if (!ft.arrayLengthParam.empty()) {
            const decltype((ctx.bindings.vals).end()) vit = ctx.bindings.vals.find(ft.arrayLengthParam);
            if ((vit != ctx.bindings.vals.end()) && (vit->second >= 0)) {
                ft.arrayLength = static_cast<uint64_t>(vit->second);
            }
            ft.arrayLengthParam.clear();
        }
        if ((ft.arrayLength != 0u) || (ft.arrayLengthExpr == nullptr)) {
            return;
        }
        compiler::parse::Expr* clonedBound
            = cloneExpr(ft.arrayLengthExpr, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
        const auto savedNs            = self.activeNamespaces_;
        const std::string savedStruct = self.activeStruct_;
        self.activeNamespaces_        = ctx.chosen->scopeNamespaces;
        self.activeStruct_            = ctx.instKey;
        if ((clonedBound != nullptr) && self.analyzeExpr(clonedBound)) {
            int64_t arrLen = 0;
            if (self.evalConstExpr(clonedBound, arrLen) && (arrLen > 0)) {
                ft.arrayLength = static_cast<uint64_t>(arrLen);
            }
        }
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
        ft.arrayLengthExpr     = nullptr;
    }

    /** @brief Re-lay out any dependent structs deferred while ctx.instSd was incomplete. */
    static void relayoutDeferredDependents(Sema& self, compiler::parse::StructDecl* instSd)
    {
        const decltype((self.deferredRelayoutDependents_).end()) depIt = self.deferredRelayoutDependents_.find(instSd);
        if (depIt == self.deferredRelayoutDependents_.end()) {
            return;
        }
        std::vector<compiler::parse::StructDecl*> deps = std::move(depIt->second);
        self.deferredRelayoutDependents_.erase(depIt);
        for (compiler::parse::StructDecl* dep : deps) {
            if ((dep != nullptr) && !self.instantiatingStructs_.contains(dep)) {
                self.laidOutStructs_.erase(dep);
                self.layoutStruct(dep);
            }
        }
    }

    /** @brief Clone and evaluate class-scope static_assert declarations. */
    static bool evaluateClassStaticAsserts(Sema& self, const detail::ClassInstContext& ctx)
    {
        for (const compiler::parse::StaticAssertDecl* sa : ctx.tmplSd->staticAsserts) {
            if (sa == nullptr) {
                continue;
            }
            auto saOwned = std::make_unique<compiler::parse::StaticAssertDecl>(*sa);
            saOwned->condition
                = cloneExpr(sa->condition, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
            compiler::parse::StaticAssertDecl* saRaw = saOwned.get();
            self.tu_->synthesizedNodes.push_back(std::move(saOwned));
            ctx.instSd->staticAsserts.push_back(saRaw);
            const auto savedNs            = self.activeNamespaces_;
            const std::string savedStruct = self.activeStruct_;
            self.activeNamespaces_        = ctx.chosen->scopeNamespaces;
            self.activeStruct_            = ctx.instKey;
            const bool analyzed           = (saRaw->condition != nullptr) && self.analyzeExpr(saRaw->condition);
            int64_t condVal               = 0;
            const bool okVal              = analyzed && self.evalConstExpr(saRaw->condition, condVal) && (condVal != 0);
            self.activeNamespaces_        = savedNs;
            self.activeStruct_            = savedStruct;
            if (!okVal) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::StaticAssertFailed, saRaw->location, saRaw->message);
                return false;
            }
        }
        return true;
    }

    /** @brief Check a method's requires-clause inside the instantiated class context. */
    static bool methodSatisfiesConstraint(
        Sema& self, const detail::ClassInstContext& ctx, const compiler::parse::FunctionDecl* m)
    {
        if (m->requiresClause == nullptr) {
            return true;
        }
        // [ISO/IEC 14882:2024 §11.4.4/6] Skip constrained special members whose constraint fails.
        const auto savedNs            = self.activeNamespaces_;
        const std::string savedStruct = self.activeStruct_;
        self.activeNamespaces_        = ctx.chosen->scopeNamespaces;
        self.activeStruct_            = ctx.instKey;
        bool satisfied                = false;
        {
            SFINAEGuard sfinae(self.diagnostics_);
            compiler::parse::Expr* reqExpr
                = cloneExpr(m->requiresClause, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
            satisfied
                = (reqExpr != nullptr) && self.satisfiesConstraint(reqExpr, ctx.bindings.types, ctx.bindings.vals);
        }
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
        return satisfied;
    }

    /** @brief Clone member initializers for an instantiated constructor. */
    static void cloneCtorMemberInits(Sema& self, const detail::ClassInstContext& ctx,
        const compiler::parse::FunctionDecl* m, compiler::parse::FunctionDecl* cm,
        const detail::TemplateBindings& methodBindings)
    {
        for (const compiler::parse::MemberInit& mi : m->memberInits) {
            if (mi.isPackExpansion && methodBindings.packs.typePacks.contains(mi.memberName)) {
                expandPackMemberInit(self, ctx, mi, methodBindings, cm);
                continue;
            }
            std::string memName = mi.memberName;
            // [ISO/IEC 14882:2024 §11.9.3] Resolve base-class alias in cloned constructor mem-initializer.
            if (cm->isConstructor && !isOwnFieldName(ctx.instSd, memName)) {
                const decltype((ctx.bindings.types).end()) bit = ctx.bindings.types.find(memName);
                if ((bit != ctx.bindings.types.end()) && (bit->second.base == compiler::parse::BaseTypeKind::Struct)
                    && !bit->second.isPointer() && !bit->second.isReference
                    && self.structs_.contains(bit->second.structName)) {
                    memName = bit->second.structName;
                }
            }
            cloneSimpleMemberInit(mi, memName, methodBindings, self.tu_, cm);
        }
    }

    /** @brief Expand a pack-expansion base member initializer list. */
    static void expandPackMemberInit(Sema& self, const detail::ClassInstContext& ctx,
        const compiler::parse::MemberInit& mi, const detail::TemplateBindings& methodBindings,
        compiler::parse::FunctionDecl* cm)
    {
        size_t packArgLen                                   = 0u;
        const std::vector<compiler::parse::Type>& baseTypes = methodBindings.packs.typePacks.at(mi.memberName);

        const bool hasArgPack = !mi.args.empty() && findPackLengthInExpr(mi.args[0], methodBindings.packs, packArgLen)
            && (packArgLen == baseTypes.size());
        for (size_t bi = 0u; bi < baseTypes.size(); ++bi) {
            compiler::parse::MemberInit emi;
            emi.memberName = self.resolveType(baseTypes[bi], ctx.chosen->scopeNamespaces).structName;
            if (hasArgPack) {
                TemplateBindings local;
                bindPackElement(bi, packArgLen, ctx.bindings.types, ctx.bindings.vals, methodBindings.packs,
                    local.types, local.vals, local.packs);
                emi.value = cloneExpr(mi.value, local.types, local.vals, self.tu_, &local.packs);
            } else {
                emi.value = cloneExpr(mi.value, ctx.bindings.types, ctx.bindings.vals, self.tu_, &methodBindings.packs);
            }
            emi.args.push_back(emi.value);
            cm->memberInits.push_back(std::move(emi));
        }
    }

    /** @brief Synthesize an implicit defaulted operator== companion for a defaulted operator<=>. */
    static compiler::parse::FunctionDecl* makeSyntheticEqualityOp(
        Sema& self, const detail::ClassInstContext& ctx, const compiler::parse::FunctionDecl* spaceship)
    {
        auto eqOwned                        = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* eqFn = eqOwned.get();
        eqFn->location                      = spaceship->location;
        eqFn->name                          = "operator==";
        eqFn->qualifiedName                 = ctx.instKey + "::operator==";
        eqFn->returnRichType                = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
        eqFn->returnType                    = compiler::parse::TypeKind::Bool;
        eqFn->isDefaulted                   = true;
        eqFn->isInline                      = true;
        eqFn->isConstexpr                   = spaceship->isConstexpr;
        eqFn->isNoexcept                    = spaceship->isNoexcept;
        eqFn->isMemberMethod                = true;
        eqFn->isConstMethod                 = spaceship->isConstMethod;
        eqFn->ownerStruct                   = ctx.instKey;
        eqFn->scopeNamespaces               = ctx.chosen->scopeNamespaces;
        eqFn->params                        = spaceship->params;
        auto bodyOwned                      = std::make_unique<compiler::parse::CompoundStmt>();
        bodyOwned->location                 = spaceship->location;
        eqFn->body                          = bodyOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(bodyOwned));
        self.tu_->synthesizedNodes.push_back(std::move(eqOwned));
        return eqFn;
    }

    /** @brief Instantiate all methods of ctx.tmplSd onto ctx.instSd. */
    static void instantiateClassMethods(Sema& self, const detail::ClassInstContext& ctx)
    {
        bool selectedDtorConstrained = false;
        std::vector<compiler::parse::FunctionDecl*> synthEqMethods;
        for (const compiler::parse::FunctionDecl* m : ctx.tmplSd->methods) {
            if (!methodSatisfiesConstraint(self, ctx, m)) {
                continue;
            }
            instantiateOneClassMethod(self, ctx, m, selectedDtorConstrained, synthEqMethods);
        }
        for (compiler::parse::FunctionDecl* eqFn : synthEqMethods) {
            std::vector<compiler::parse::Type> eqPTypes;
            for (const compiler::parse::ParamDecl& p : eqFn->params) {
                eqPTypes.push_back(p.richType);
            }
            self.synthesizeDefaultedComparison(eqFn, ctx.instKey);
            registerInstantiatedMethod(self, eqFn, std::move(eqPTypes));
            ctx.instSd->methods.push_back(eqFn);
        }
    }

    /** @brief Instantiate one method declaration and attach it to ctx.instSd. */
    static void instantiateOneClassMethod(Sema& self, const detail::ClassInstContext& ctx,
        const compiler::parse::FunctionDecl* m, bool& selectedDtorConstrained,
        std::vector<compiler::parse::FunctionDecl*>& synthEqMethods)
    {
        auto mOwned                       = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* cm = mOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(mOwned));
        cm->location        = m->location;
        cm->name            = m->isConstructor ? ctx.instKey : m->name;
        cm->qualifiedName   = ctx.instKey + "::" + (m->isConstructor ? std::string("__ctor") : m->name);
        cm->ownerStruct     = ctx.instKey;
        cm->scopeNamespaces = ctx.chosen->scopeNamespaces;
        cm->returnRichType  = self.resolveType(
            substituteType(m->returnRichType, ctx.bindings.types, &ctx.bindings.packs, &ctx.bindings.vals, self.tu_),
            ctx.instMemberNs);
        cm->returnType = cm->returnRichType.toTypeKind();
        copyMethodDeclFlags(m, cm);
        cm->noexceptExpr
            = cloneExpr(m->noexceptExpr, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
        cm->explicitCond
            = cloneExpr(m->explicitCond, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);

        TemplateBindings methodBindings = ctx.bindings;
        std::vector<compiler::parse::Type> pTypes;
        expandFunctionParams(
            m->params, methodBindings.types, methodBindings.packs, cm->params, pTypes,
            [&](const compiler::parse::Type& t) { return detail::callResolveType(self, t, ctx.instMemberNs); },
            &methodBindings.vals, self.tu_);
        for (compiler::parse::ParamDecl& cp : cm->params) {
            if (cp.defaultValue != nullptr) {
                cp.defaultValue = cloneExpr(
                    cp.defaultValue, methodBindings.types, methodBindings.vals, self.tu_, &methodBindings.packs);
            }
        }
        cloneCtorMemberInits(self, ctx, m, cm, methodBindings);
        cm->body = dynamic_cast<compiler::parse::CompoundStmt*>(
            cloneStmt(m->body, methodBindings.types, methodBindings.vals, self.tu_, &methodBindings.packs));
        synthesizeSpecialDefaultedBody(self, ctx, cm, synthEqMethods);
        if (cm->isDestructor && (ctx.synthDtor != nullptr) && (ctx.instSd->destructor == ctx.synthDtor)) {
            removeSynthesizedDestructor(self, ctx.instSd, ctx.synthDtor);
        }
        registerInstantiatedMethod(self, cm, std::move(pTypes));
        attachInstantiatedMethod(ctx, m, cm, selectedDtorConstrained);
    }

    /** @brief Synthesize defaulted comparison/assignment bodies and enqueue implicit operator== if needed. */
    static void synthesizeSpecialDefaultedBody(Sema& self, const detail::ClassInstContext& ctx,
        compiler::parse::FunctionDecl* cm, std::vector<compiler::parse::FunctionDecl*>& synthEqMethods)
    {
        if (!cm->isDefaulted) {
            return;
        }
        if ((cm->name == "operator==") || (cm->name == "operator<=>") || (cm->name == "operator!=")) {
            self.synthesizeDefaultedComparison(cm, ctx.instKey);
        }
        if ((cm->name == "operator<=>") && !hasMatchingEqualityOperator(ctx.tmplSd->methods, cm)) {
            synthEqMethods.push_back(makeSyntheticEqualityOp(self, ctx, cm));
        }
        if (cm->name == "operator=") {
            self.synthesizeDefaultedAssign(cm, ctx.instKey);
        }
    }

    /** @brief Attach a cloned method to ctx.instSd->methods, handling constrained destructor selection. */
    static void attachInstantiatedMethod(const detail::ClassInstContext& ctx, const compiler::parse::FunctionDecl* m,
        compiler::parse::FunctionDecl* cm, bool& selectedDtorConstrained)
    {
        if (cm->isDestructor) {
            if ((ctx.instSd->destructor != nullptr) && ((m->requiresClause == nullptr) || selectedDtorConstrained)) {
                return;
            }
            if (ctx.instSd->destructor != nullptr) {
                const compiler::parse::FunctionDecl* oldDtor = ctx.instSd->destructor;
                ctx.instSd->methods.erase(std::remove(ctx.instSd->methods.begin(), ctx.instSd->methods.end(), oldDtor),
                    ctx.instSd->methods.end());
            }
            ctx.instSd->destructor    = cm;
            ctx.instSd->hasDestructor = !cm->isDefaulted || !cm->isDeleted;
            selectedDtorConstrained   = (m->requiresClause != nullptr);
        }
        ctx.instSd->methods.push_back(cm);
    }

    /** @brief Instantiate hidden friend functions declared inside ctx.tmplSd. */
    static void instantiateFriendFunctions(Sema& self, const detail::ClassInstContext& ctx)
    {
        const std::string enclosingPrefix = joinScopePrefix(ctx.chosen->scopeNamespaces);
        for (const compiler::parse::FunctionDecl* f : ctx.tmplSd->friendFunctions) {
            if (f == nullptr) {
                continue;
            }
            auto fOwned                       = std::make_unique<compiler::parse::FunctionDecl>();
            compiler::parse::FunctionDecl* cf = fOwned.get();
            self.tu_->synthesizedNodes.push_back(std::move(fOwned));
            copyFriendFuncMetadata(f, cf, ctx.instKey);
            cf->qualifiedName   = enclosingPrefix.empty() ? f->name : (enclosingPrefix + "::" + f->name);
            cf->scopeNamespaces = ctx.chosen->scopeNamespaces;
            cf->returnRichType  = self.resolveType(substituteType(f->returnRichType, ctx.bindings.types,
                                                       &ctx.bindings.packs, &ctx.bindings.vals, self.tu_),
                 ctx.instMemberNs);
            cf->returnType      = cf->returnRichType.toTypeKind();
            cf->noexceptExpr
                = cloneExpr(f->noexceptExpr, ctx.bindings.types, ctx.bindings.vals, self.tu_, &ctx.bindings.packs);
            TemplateBindings friendBindings = ctx.bindings;
            std::vector<compiler::parse::Type> pTypes;
            expandFunctionParams(
                f->params, friendBindings.types, friendBindings.packs, cf->params, pTypes,
                [&](const compiler::parse::Type& t) { return detail::callResolveType(self, t, ctx.instMemberNs); },
                &friendBindings.vals, self.tu_);
            for (compiler::parse::ParamDecl& cp : cf->params) {
                if (cp.defaultValue != nullptr) {
                    cp.defaultValue = cloneExpr(
                        cp.defaultValue, friendBindings.types, friendBindings.vals, self.tu_, &friendBindings.packs);
                }
            }
            cf->body = dynamic_cast<compiler::parse::CompoundStmt*>(
                cloneStmt(f->body, friendBindings.types, friendBindings.vals, self.tu_, &friendBindings.packs));
            registerFriendFunction(self, ctx.instSd, cf, std::move(pTypes));
        }
    }

    /** @brief Register an instantiated hidden friend function in Sema and ScopeGraph. */
    static void registerFriendFunction(Sema& self, compiler::parse::StructDecl* instSd,
        compiler::parse::FunctionDecl* cf, std::vector<compiler::parse::Type> pTypes)
    {
        // [class.compare.default] Determine deletion before overload resolution can select a hidden friend.
        if (cf->isDefaulted && ((cf->name == "operator==") || (cf->name == "operator<=>"))) {
            self.synthesizeDefaultedComparison(cf, instSd->qualifiedName);
        }
        Sema::FunctionSignature sig {};
        sig.returnType     = cf->returnRichType;
        sig.paramTypes     = std::move(pTypes);
        sig.linkage        = cf->linkage;
        sig.hasBody        = !cf->isDeclarationOnly;
        sig.isConstexpr    = cf->isConstexpr || cf->isConsteval;
        sig.isMemberMethod = false;
        sig.ownerStruct    = instSd->qualifiedName;
        sig.decl           = cf;
        sig.isConstMethod  = false;
        self.overloads_[cf->qualifiedName].push_back(sig);
        if (!self.functions_.contains(cf->qualifiedName)) {
            self.functions_[cf->qualifiedName] = std::move(sig);
        }
        instSd->friendDecls.push_back(cf->name);
        instSd->friendFunctions.push_back(cf);
        self.scopeGraph_.registerHiddenFriend(instSd->qualifiedName, cf);
    }

    /** @brief Evaluate conditional noexcept/explicit specs and NSDMIs in complete-class context. */
    static void evaluateCompleteClassSpecs(Sema& self, const detail::ClassInstContext& ctx)
    {
        const auto savedNs            = self.activeNamespaces_;
        const std::string savedStruct = self.activeStruct_;
        self.activeNamespaces_        = ctx.chosen->scopeNamespaces;
        self.activeStruct_            = ctx.instKey;
        for (compiler::parse::FunctionDecl* cm : ctx.instSd->methods) {
            evalFunctionConditionalSpecs(self, cm);
        }
        for (compiler::parse::FunctionDecl* cf : ctx.instSd->friendFunctions) {
            evalFunctionConditionalSpecs(self, cf);
        }
        for (compiler::parse::StructField& cf : ctx.instSd->fields) {
            if (cf.defaultInit == nullptr) {
                continue;
            }
            self.analyzeExpr(cf.defaultInit);
            auto* il = dynamic_cast<compiler::parse::InitListExpr*>(cf.defaultInit);
            if ((il != nullptr) && il->typeName.empty()) {
                il->richType     = cf.type;
                il->inferredType = cf.type.toTypeKind();
            }
        }
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
    }

    /** @brief Evaluate conditional noexcept(expr) and explicit(expr) on a single FunctionDecl. */
    static void evalFunctionConditionalSpecs(Sema& self, compiler::parse::FunctionDecl* fn)
    {
        if (fn == nullptr) {
            return;
        }
        if (fn->noexceptExpr != nullptr) {
            const size_t savedDiags = self.diagnostics_.snapshot();
            int64_t val             = 0;
            if (self.analyzeExpr(fn->noexceptExpr) && self.evalConstExpr(fn->noexceptExpr, val)) {
                fn->isNoexcept = (val != 0);
            }
            self.diagnostics_.restore(savedDiags);
            fn->noexceptExpr = nullptr;
        }
        if (fn->isExplicit && (fn->explicitCond != nullptr)) {
            const size_t savedDiags = self.diagnostics_.snapshot();
            int64_t val             = 1;
            if (self.analyzeExpr(fn->explicitCond) && self.evalConstExpr(fn->explicitCond, val)) {
                fn->isExplicit = (val != 0);
            }
            self.diagnostics_.restore(savedDiags);
            fn->explicitCond = nullptr;
        }
    }

    /** @brief Recompute class layout after methods are attached when virtual/abstract status applies. */
    static void relayoutIfPolymorphic(Sema& self, compiler::parse::StructDecl* instSd)
    {
        bool hasVirtualMethod = false;
        for (const compiler::parse::FunctionDecl* m : instSd->methods) {
            if ((m != nullptr) && (m->isVirtual || m->isOverride || m->isPureVirtual)) {
                hasVirtualMethod = true;
                break;
            }
        }
        if (instSd->isAbstract || instSd->isPolymorphic || hasVirtualMethod) {
            self.laidOutStructs_.erase(instSd);
            self.layoutStruct(instSd);
        }
    }

    /** @brief Clone member function templates owned by target.srcOwnerQual into target.dstOwnerQual. */
    static void cloneMemberFuncTemplates(
        Sema& self, const detail::ClassInstContext& ctx, const detail::MemberFuncCloneTarget& target)
    {
        const size_t origTmplCount = self.templates_.size();
        for (size_t ti = 0u; ti < origTmplCount; ++ti) {
            compiler::parse::TemplateDecl* mtd = self.templates_[ti];
            if ((mtd == nullptr) || (mtd->templatedFunction == nullptr)
                || (mtd->templatedFunction->ownerStruct != target.srcOwnerQual)) {
                continue;
            }
            const std::string memberQual = mtd->templatedFunction->isConstructor
                ? (target.dstOwnerQual + "::__ctor")
                : (target.dstOwnerQual + "::" + mtd->name);
            if (isMemberFuncTemplateAlreadyCloned(self.templates_, memberQual, mtd)) {
                continue;
            }
            cloneOneMemberFuncTemplate(self, ctx, target, mtd, memberQual);
        }
    }

    /** @brief Clone a single member function template into target.dstOwnerQual. */
    static void cloneOneMemberFuncTemplate(Sema& self, const detail::ClassInstContext& ctx,
        const detail::MemberFuncCloneTarget& target, compiler::parse::TemplateDecl* mtd, const std::string& memberQual)
    {
        TemplateBindings outer = ctx.bindings;
        injectEnclosingClassType(ctx.tmplSd->name, ctx.tmplSd->qualifiedName, ctx.instKey, outer.types);
        if ((target.srcOwnerShort != ctx.tmplSd->name) && !target.srcOwnerShort.empty()) {
            compiler::parse::Type nestedInjected {};
            nestedInjected.base               = compiler::parse::BaseTypeKind::Struct;
            nestedInjected.structName         = target.dstOwnerQual;
            outer.types[target.srcOwnerShort] = std::move(nestedInjected);
        }
        shadowInnerTemplateParams(mtd->params, outer);

        auto mtdOwned                           = std::make_unique<compiler::parse::TemplateDecl>(*mtd);
        compiler::parse::TemplateDecl* clonedTd = mtdOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(mtdOwned));

        auto fnOwned = std::make_unique<compiler::parse::FunctionDecl>(*mtd->templatedFunction);
        compiler::parse::FunctionDecl* clonedFn = fnOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(fnOwned));

        clonedTd->scopeNamespaces = target.dstScopeNs;
        clonedTd->qualifiedName   = memberQual;
        for (compiler::parse::TemplateParam& tp : clonedTd->params) {
            if (tp.isTypeParam && (tp.defaultType.base != compiler::parse::BaseTypeKind::Void)) {
                tp.defaultType = substituteType(tp.defaultType, outer.types, &outer.packs, &outer.vals, self.tu_);
            }
        }
        clonedTd->requiresClause = cloneExpr(mtd->requiresClause, outer.types, outer.vals, self.tu_, &outer.packs);
        detail::populateClonedMemberFunc(self, target, mtd->templatedFunction, clonedFn, outer);
        clonedFn->requiresClause    = clonedTd->requiresClause;
        clonedTd->templatedFunction = clonedFn;
        self.templates_.push_back(clonedTd);
        self.tu_->templates.push_back(clonedTd);
    }
};

namespace detail {

void cloneNestedMethod(Sema& self, const detail::ClassInstContext& ctx, const compiler::parse::FunctionDecl* nm,
    compiler::parse::StructDecl* nInst, const std::vector<std::string>& nInstMemberNs)
{
    SemaAccess<InstMembersLocalTag>::cloneNestedMethod(self, ctx, nm, nInst, nInstMemberNs);
}

void removeSynthesizedDestructor(Sema& self, compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* synthDtor)
{
    SemaAccess<InstMembersLocalTag>::removeSynthesizedDestructor(self, sd, synthDtor);
}

std::vector<compiler::parse::StructField> resolveInstantiatedFields(Sema& self, const detail::ClassInstContext& ctx)
{
    return SemaAccess<InstMembersLocalTag>::resolveInstantiatedFields(self, ctx);
}

void relayoutDeferredDependents(Sema& self, compiler::parse::StructDecl* instSd)
{
    SemaAccess<InstMembersLocalTag>::relayoutDeferredDependents(self, instSd);
}

bool evaluateClassStaticAsserts(Sema& self, const detail::ClassInstContext& ctx)
{
    return SemaAccess<InstMembersLocalTag>::evaluateClassStaticAsserts(self, ctx);
}

void instantiateClassMethods(Sema& self, const detail::ClassInstContext& ctx)
{
    SemaAccess<InstMembersLocalTag>::instantiateClassMethods(self, ctx);
}

void instantiateFriendFunctions(Sema& self, const detail::ClassInstContext& ctx)
{
    SemaAccess<InstMembersLocalTag>::instantiateFriendFunctions(self, ctx);
}

void evaluateCompleteClassSpecs(Sema& self, const detail::ClassInstContext& ctx)
{
    SemaAccess<InstMembersLocalTag>::evaluateCompleteClassSpecs(self, ctx);
}

void relayoutIfPolymorphic(Sema& self, compiler::parse::StructDecl* instSd)
{
    SemaAccess<InstMembersLocalTag>::relayoutIfPolymorphic(self, instSd);
}

void cloneMemberFuncTemplates(
    Sema& self, const detail::ClassInstContext& ctx, const detail::MemberFuncCloneTarget& target)
{
    SemaAccess<InstMembersLocalTag>::cloneMemberFuncTemplates(self, ctx, target);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
