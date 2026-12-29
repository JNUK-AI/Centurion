/**
 * @file SemaCoreAnalyse4.cpp
 * @brief Translation-unit declaration and template registration helpers for translation-unit analysis (part 4 of 5).
 */
#include "SemaCoreAnalyseInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreAnalyse4LocalTag { };

template <> struct SemaAccess<SemaCoreAnalyse4LocalTag> {
    using OdrState    = detail::OdrState;
    using OdrWorkItem = detail::OdrWorkItem;

    static bool validateGlobalDeclHeader(
        Sema& self, compiler::parse::GlobalVarDecl* gv, const std::vector<std::string>& gvNamespaces)
    {
        if (gv->isConstexpr && gv->isConstinit) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, gv->location, gv->qualifiedName);
            return false;
        }
        if (detail::isUninitializedGlobalRef(gv)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::NonConstLValueBind, gv->location, gv->qualifiedName);
            return false;
        }
        if ((gv->initializer != nullptr) && !detail::analyzeGlobalInitializer(self, gv, gvNamespaces)) {
            return false;
        }
        if (detail::checkGlobalAbstractStruct(self, gv)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::AbstractClassInstantiation, gv->location, gv->type.structName);
            return false;
        }
        return true;
    }

    static const compiler::parse::StructDecl* findGlobalStructDecl(
        const Sema& self, const compiler::parse::GlobalVarDecl* gv)
    {
        if (gv->type.isReference || (gv->type.base != compiler::parse::BaseTypeKind::Struct) || gv->type.isPointer()) {
            return nullptr;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(gv->type.structName);
        return ((sit != self.structs_.end()) && (sit->second != nullptr)) ? sit->second : nullptr;
    }

    static bool hasNoTypeQualifiersOrBounds(const compiler::parse::Type& arg)
    {
        return (arg.pointerDepth == 0) && !arg.isReference && !arg.isConst && !arg.isVolatile && !arg.isPointeeConst
            && !arg.isPointeeVolatile && (arg.arrayLength == 0) && !arg.isUnboundedArray;
    }

    static bool isPlainUnqualifiedSpecArg(const compiler::parse::TemplateParam& primP,
        const compiler::parse::TemplateParam& tmplP, const compiler::parse::Type& arg)
    {
        if ((primP.isTypeParam != tmplP.isTypeParam) || (primP.isParameterPack != tmplP.isParameterPack)) {
            return false;
        }
        return hasNoTypeQualifiersOrBounds(arg) && arg.templateArgs.empty() && (arg.structName == tmplP.name)
            && (arg.isPackExpansion == tmplP.isParameterPack);
    }

    static bool isIdenticalToPrimaryTemplate(
        const compiler::parse::TemplateDecl* primary, const compiler::parse::TemplateDecl* tmpl)
    {
        for (size_t i = 0; i < tmpl->params.size(); ++i) {
            if (!isPlainUnqualifiedSpecArg(primary->params[i], tmpl->params[i], tmpl->specializationArgs[i])) {
                return false;
            }
        }
        return true;
    }

    static bool isPartialSpecMoreConstrained(
        Sema& self, const compiler::parse::TemplateDecl* primary, const compiler::parse::TemplateDecl* tmpl)
    {
        if (tmpl->requiresClause == nullptr) {
            return false;
        }
        if (primary->requiresClause == nullptr) {
            return true;
        }
        std::unordered_map<std::string, compiler::parse::Type> renameMap;
        for (size_t i = 0; i < tmpl->params.size(); ++i) {
            if (!primary->params[i].name.empty() && (primary->params[i].name != tmpl->params[i].name)) {
                compiler::parse::Type tp;
                tp.base                            = compiler::parse::BaseTypeKind::TemplateParam;
                tp.structName                      = tmpl->params[i].name;
                renameMap[primary->params[i].name] = std::move(tp);
            }
        }
        const compiler::parse::Expr* alignedReq = renameMap.empty()
            ? primary->requiresClause
            : compiler::sema::detail::cloneExpr(primary->requiresClause, renameMap, {}, self.tu_);
        return self.subsumesConstraint(tmpl->requiresClause, alignedReq);
    }

    static bool checkPartialSpecIdentity(Sema& self, const compiler::parse::TemplateDecl* tmpl)
    {
        if (!tmpl->isPartialSpecialization || (tmpl->templatedStruct == nullptr)
            || (tmpl->specializationArgs.size() != tmpl->params.size())) {
            return true;
        }
        const compiler::parse::TemplateDecl* primary = findPrimaryStructTemplate(self, tmpl);
        if ((primary == nullptr) || (primary->params.size() != tmpl->params.size())
            || !isIdenticalToPrimaryTemplate(primary, tmpl)) {
            return true;
        }
        if (!isPartialSpecMoreConstrained(self, primary, tmpl)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, tmpl->location, tmpl->qualifiedName);
            return false;
        }
        return true;
    }

    static const compiler::parse::TemplateDecl* findPrimaryStructTemplate(
        const Sema& self, const compiler::parse::TemplateDecl* tmpl)
    {
        for (const compiler::parse::TemplateDecl* cand : self.templates_) {
            if ((cand != tmpl) && !cand->isPartialSpecialization && !cand->isExplicitSpecialization
                && (cand->templatedStruct != nullptr)
                && ((cand->qualifiedName == tmpl->qualifiedName) || (cand->name == tmpl->name))) {
                return cand;
            }
        }
        return nullptr;
    }

    static void evalDeferredNoexcept(Sema& self, compiler::parse::FunctionDecl* fn)
    {
        if ((fn == nullptr) || (fn->noexceptExpr == nullptr)) {
            return;
        }
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        const std::string savedStruct          = self.activeStruct_;
        self.activeNamespaces_                 = fn->scopeNamespaces;
        self.activeStruct_                     = fn->ownerStruct;
        const size_t savedDiags                = self.diagnostics_.snapshot();
        int64_t val                            = 0;
        if (self.analyzeExpr(fn->noexceptExpr) && self.evalConstExpr(fn->noexceptExpr, val)) {
            fn->isNoexcept = (val != 0);
        }
        self.diagnostics_.restore(savedDiags);
        fn->noexceptExpr       = nullptr;
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
    }

    static bool checkStaticAssertsAndNoexcept(Sema& self)
    {
        for (compiler::parse::StructDecl* sd : self.tu_->structs) {
            if ((sd == nullptr) || sd->isTemplateInstantiation || detail::isDependentTemplateNestedStruct(self, sd)) {
                continue;
            }
            for (compiler::parse::FunctionDecl* m : sd->methods) {
                evalDeferredNoexcept(self, m);
            }
            for (compiler::parse::FunctionDecl* f : sd->friendFunctions) {
                evalDeferredNoexcept(self, f);
            }
        }
        for (compiler::parse::FunctionDecl* fn : self.tu_->functions) {
            evalDeferredNoexcept(self, fn);
        }
        return checkAllStaticAsserts(self);
    }

    static bool checkAllStaticAsserts(Sema& self)
    {
        for (compiler::parse::StructDecl* sd : self.tu_->structs) {
            if ((sd == nullptr) || sd->isTemplateInstantiation) {
                continue;
            }
            const std::string savedStruct = self.activeStruct_;
            self.activeStruct_            = sd->qualifiedName;
            const bool ok                 = checkStaticAssertList(self, sd->staticAsserts);
            self.activeStruct_            = savedStruct;
            if (!ok) {
                return false;
            }
        }
        for (compiler::parse::StaticAssertDecl* sa : self.tu_->staticAsserts) {
            const std::vector<std::string> savedNs = self.activeNamespaces_;
            self.activeNamespaces_                 = sa->scopeNamespaces;
            self.assertionSite_                    = sa->location;
            const bool ok                          = checkSingleStaticAssert(self, sa);
            self.assertionSite_                    = {};
            self.activeNamespaces_                 = savedNs;
            if (!ok) {
                return false;
            }
        }
        return true;
    }

    static bool checkStaticAssertList(Sema& self, const std::vector<compiler::parse::StaticAssertDecl*>& list)
    {
        for (compiler::parse::StaticAssertDecl* sa : list) {
            if (!checkSingleStaticAssert(self, sa)) {
                return false;
            }
        }
        return true;
    }

    static bool checkSingleStaticAssert(Sema& self, compiler::parse::StaticAssertDecl* sa)
    {
        if ((sa == nullptr) || !self.analyzeExpr(sa->condition)) {
            return false;
        }
        int64_t condVal = 0;
        if (!self.evalConstExpr(sa->condition, condVal) || (condVal == 0)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::StaticAssertFailed, sa->location, sa->message);
            return false;
        }
        return true;
    }

    static bool processExplicitInstantiations(Sema& self)
    {
        for (compiler::parse::ExplicitInstantiationDecl* ei : self.tu_->explicitInstantiations) {
            if ((ei == nullptr) || ei->isExtern) {
                continue;
            }
            if (!processOneExplicitInst(self, ei)) {
                return false;
            }
        }
        return true;
    }

    static bool processOneExplicitInst(Sema& self, const compiler::parse::ExplicitInstantiationDecl* ei)
    {
        if (ei->isStruct) {
            const std::string instName
                = self.instantiateStructTemplate(ei->name, ei->templateArgs, ei->scopeNamespaces);
            if (instName.empty()) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, ei->location, ei->name);
                return false;
            }
            const decltype((self.structs_).end()) sit = self.structs_.find(instName);
            if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
                for (compiler::parse::FunctionDecl* m : sit->second->methods) {
                    if ((m != nullptr) && !m->isDeclarationOnly && (m->body != nullptr)) {
                        m->isExplicitInstantiation = true;
                    }
                }
            }
            return true;
        }
        const std::string instName = self.instantiateFunctionTemplate(
            ei->name, ei->templateArgs, ei->scopeNamespaces, ei->funcParamTypes.size());
        if (instName.empty()) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, ei->location, ei->name);
            return false;
        }
        const decltype((self.functions_).end()) fit = self.functions_.find(instName);
        if ((fit != self.functions_.end()) && (fit->second.decl != nullptr)) {
            fit->second.decl->isExplicitInstantiation = true;
        }
        return true;
    }

    static void markFnOdrUsed(OdrState& odr, compiler::parse::FunctionDecl* fn)
    {
        if (fn == nullptr) {
            return;
        }
        if (odr.collectingSpeculative) {
            odr.speculativeOdrUsed.insert(fn);
        } else {
            fn->isOdrUsed = true;
        }
    }

    static void markSymbolOdrUsed(const Sema& self, OdrState& odr, const std::string& sym)
    {
        if (sym.empty()) {
            return;
        }
        const decltype((self.overloads_).end()) oit = self.overloads_.find(sym);
        if (oit != self.overloads_.end()) {
            for (const Sema::FunctionSignature& sig : oit->second) {
                markFnOdrUsed(odr, sig.decl);
            }
        }
        const decltype((self.functions_).end()) fit = self.functions_.find(sym);
        if (fit != self.functions_.end()) {
            markFnOdrUsed(odr, fit->second.decl);
        }
    }

    static void pushOdrExpr(std::vector<OdrWorkItem>& work, const compiler::parse::Expr* e)
    {
        if (e != nullptr) {
            OdrWorkItem item {};
            item.expr = e;
            work.push_back(std::move(item));
        }
    }

    static void pushOdrStmt(std::vector<OdrWorkItem>& work, const compiler::parse::Stmt* s)
    {
        if (s != nullptr) {
            OdrWorkItem item {};
            item.stmt = s;
            work.push_back(std::move(item));
        }
    }

    static void pushOdrStruct(std::vector<OdrWorkItem>& work, const compiler::parse::Type& t)
    {
        if ((t.base == compiler::parse::BaseTypeKind::Struct) && !t.isPointer() && !t.isReference
            && !t.structName.empty()) {
            OdrWorkItem item {};
            item.defaultCtorStruct = t.structName;
            work.push_back(std::move(item));
        }
    }

    static void pushOdrStructName(std::vector<OdrWorkItem>& work, const std::string& name)
    {
        if (!name.empty()) {
            OdrWorkItem item {};
            item.defaultCtorStruct = name;
            work.push_back(std::move(item));
        }
    }

    static void expandOdrStruct(
        const Sema& self, OdrState& odr, const std::string& structName, std::vector<OdrWorkItem>& work)
    {
        if (!odr.visitedDefaultCtorStructs.insert(structName).second) {
            return;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        markFnOdrUsed(odr, sd->destructor);
        for (compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m != nullptr) && m->isConstructor && ctorCanTakeZeroArgs(m)) {
                markFnOdrUsed(odr, m);
            }
        }
        for (const compiler::parse::StructField& f : sd->fields) {
            pushOdrExpr(work, f.defaultInit);
            pushOdrStruct(work, f.type);
        }
        pushOdrStructName(work, sd->baseStructName);
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            pushOdrStructName(work, bs.baseName);
        }
    }

    static bool ctorCanTakeZeroArgs(const compiler::parse::FunctionDecl* m)
    {
        return std::all_of(m->params.begin(), m->params.end(),
            [](const compiler::parse::ParamDecl& p) { return p.defaultValue != nullptr; });
    }

    static void expandOdrExprBasic(OdrState& odr, const compiler::parse::Expr* expr, std::vector<OdrWorkItem>& work)
    {
        const auto* d = dynamic_cast<const compiler::parse::DeclRefExpr*>(expr);
        if (d != nullptr) {
            markFnOdrUsed(odr, d->resolvedFuncDecl);
            return;
        }
        const auto* q = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr);
        if (q != nullptr) {
            markFnOdrUsed(odr, q->resolvedFuncDecl);
            return;
        }
        const auto* u = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
        if (u != nullptr) {
            markFnOdrUsed(odr, u->resolvedDecl);
            pushOdrExpr(work, u->operand);
            return;
        }
        const auto* id = dynamic_cast<const compiler::parse::IncDecExpr*>(expr);
        if (id != nullptr) {
            markFnOdrUsed(odr, id->resolvedDecl);
            pushOdrExpr(work, id->operand);
            return;
        }
        const auto* b = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
        if (b != nullptr) {
            markFnOdrUsed(odr, b->resolvedDecl);
            markFnOdrUsed(odr, b->synthesizedRelDecl);
            pushOdrExpr(work, b->lhs);
            pushOdrExpr(work, b->rhs);
            return;
        }
        expandOdrExprAccess(odr, expr, work);
    }

    static void expandOdrExprAccess(OdrState& odr, const compiler::parse::Expr* expr, std::vector<OdrWorkItem>& work)
    {
        const auto* t = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
        if (t != nullptr) {
            pushOdrExpr(work, t->condition);
            pushOdrExpr(work, t->thenExpr);
            pushOdrExpr(work, t->elseExpr);
            return;
        }
        const auto* c = dynamic_cast<const compiler::parse::CastExpr*>(expr);
        if (c != nullptr) {
            pushOdrExpr(work, c->expr);
            return;
        }
        const auto* m = dynamic_cast<const compiler::parse::MemberExpr*>(expr);
        if (m != nullptr) {
            markFnOdrUsed(odr, m->resolvedDecl);
            pushOdrExpr(work, m->base);
            return;
        }
        const auto* sub = dynamic_cast<const compiler::parse::SubscriptExpr*>(expr);
        if (sub != nullptr) {
            markFnOdrUsed(odr, sub->resolvedDecl);
            pushOdrExpr(work, sub->base);
            pushOdrExpr(work, sub->index);
            for (const compiler::parse::Expr* idx : sub->indices) {
                pushOdrExpr(work, idx);
            }
            return;
        }
        expandOdrExprCallAndMisc(odr, expr, work);
    }

    static void expandOdrExprCallAndMisc(
        OdrState& odr, const compiler::parse::Expr* expr, std::vector<OdrWorkItem>& work)
    {
        const auto* ad = dynamic_cast<const compiler::parse::AutoDecayExpr*>(expr);
        if (ad != nullptr) {
            pushOdrExpr(work, ad->operand);
            return;
        }
        const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(expr);
        if (il != nullptr) {
            for (const compiler::parse::Expr* el : il->elements) {
                pushOdrExpr(work, el);
            }
            return;
        }
        const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
        if (call != nullptr) {
            markFnOdrUsed(odr, call->resolvedDecl);
            pushOdrExpr(work, call->calleeExpr);
            for (const compiler::parse::Expr* a : call->args) {
                pushOdrExpr(work, a);
            }
            return;
        }
        expandOdrExprCoroAndNew(odr, expr, work);
    }

    static void expandOdrExprCoroAndNew(
        OdrState& odr, const compiler::parse::Expr* expr, std::vector<OdrWorkItem>& work)
    {
        const auto* cy = dynamic_cast<const compiler::parse::CoYieldExpr*>(expr);
        if (cy != nullptr) {
            pushOdrExpr(work, cy->value);
            return;
        }
        const auto* ca = dynamic_cast<const compiler::parse::CoAwaitExpr*>(expr);
        if (ca != nullptr) {
            markFnOdrUsed(odr, ca->awaitTransformDecl);
            pushOdrExpr(work, ca->operand);
            return;
        }
        const auto* dc = dynamic_cast<const compiler::parse::DynamicCastExpr*>(expr);
        if (dc != nullptr) {
            pushOdrExpr(work, dc->expr);
            return;
        }
        const auto* th = dynamic_cast<const compiler::parse::ThrowExpr*>(expr);
        if (th != nullptr) {
            pushOdrExpr(work, th->value);
            return;
        }
        const auto* nw = dynamic_cast<const compiler::parse::NewExpr*>(expr);
        if (nw != nullptr) {
            markFnOdrUsed(odr, nw->resolvedCtorDecl);
            pushOdrExpr(work, nw->placementAddr);
            pushOdrExpr(work, nw->arrayCount);
            for (const compiler::parse::Expr* a : nw->args) {
                pushOdrExpr(work, a);
            }
            return;
        }
        const auto* del = dynamic_cast<const compiler::parse::DeleteExpr*>(expr);
        if (del != nullptr) {
            pushOdrExpr(work, del->operand);
        }
    }
};

namespace detail {

bool checkPartialSpecIdentity(Sema& self, const compiler::parse::TemplateDecl* tmpl)
{
    return SemaAccess<SemaCoreAnalyse4LocalTag>::checkPartialSpecIdentity(self, tmpl);
}

bool checkStaticAssertsAndNoexcept(Sema& self)
{
    return SemaAccess<SemaCoreAnalyse4LocalTag>::checkStaticAssertsAndNoexcept(self);
}

void expandOdrExprBasic(OdrState& odr, const compiler::parse::Expr* expr, std::vector<OdrWorkItem>& work)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::expandOdrExprBasic(odr, expr, work);
}

void expandOdrStruct(const Sema& self, OdrState& odr, const std::string& structName, std::vector<OdrWorkItem>& work)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::expandOdrStruct(self, odr, structName, work);
}

const compiler::parse::StructDecl* findGlobalStructDecl(const Sema& self, const compiler::parse::GlobalVarDecl* gv)
{
    return SemaAccess<SemaCoreAnalyse4LocalTag>::findGlobalStructDecl(self, gv);
}

void markFnOdrUsed(OdrState& odr, compiler::parse::FunctionDecl* fn)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::markFnOdrUsed(odr, fn);
}

void markSymbolOdrUsed(const Sema& self, OdrState& odr, const std::string& sym)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::markSymbolOdrUsed(self, odr, sym);
}

bool processExplicitInstantiations(Sema& self)
{
    return SemaAccess<SemaCoreAnalyse4LocalTag>::processExplicitInstantiations(self);
}

void pushOdrExpr(std::vector<OdrWorkItem>& work, const compiler::parse::Expr* e)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::pushOdrExpr(work, e);
}

void pushOdrStmt(std::vector<OdrWorkItem>& work, const compiler::parse::Stmt* s)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::pushOdrStmt(work, s);
}

void pushOdrStruct(std::vector<OdrWorkItem>& work, const compiler::parse::Type& t)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::pushOdrStruct(work, t);
}

void pushOdrStructName(std::vector<OdrWorkItem>& work, const std::string& name)
{
    SemaAccess<SemaCoreAnalyse4LocalTag>::pushOdrStructName(work, name);
}

bool validateGlobalDeclHeader(
    Sema& self, compiler::parse::GlobalVarDecl* gv, const std::vector<std::string>& gvNamespaces)
{
    return SemaAccess<SemaCoreAnalyse4LocalTag>::validateGlobalDeclHeader(self, gv, gvNamespaces);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
