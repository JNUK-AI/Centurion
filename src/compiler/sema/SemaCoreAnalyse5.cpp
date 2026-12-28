/**
 * @file SemaCoreAnalyse5.cpp
 * @brief Translation-unit declaration and template registration helpers for translation-unit analysis (part 5 of 5).
 */
#include "SemaCoreAnalyseInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreAnalyse5LocalTag { };

template <> struct SemaAccess<SemaCoreAnalyse5LocalTag> {
    using AnalyzeState = detail::AnalyzeState;
    using OdrState     = detail::OdrState;
    using OdrWorkItem  = detail::OdrWorkItem;

    static void expandOdrStmtSimple(
        const Sema& self, OdrState& odr, const compiler::parse::Stmt* stmt, std::vector<OdrWorkItem>& work)
    {
        const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(stmt);
        if (vd != nullptr) {
            detail::markFnOdrUsed(odr, vd->resolvedDecl);
            if (vd->resolvedDecl == nullptr) {
                detail::pushOdrStruct(work, vd->richType);
            }
            detail::pushOdrExpr(work, vd->initializer);
            for (const compiler::parse::Expr* iv : vd->initValues) {
                detail::pushOdrExpr(work, iv);
            }
            return;
        }
        const auto* ret = dynamic_cast<const compiler::parse::ReturnStmt*>(stmt);
        if (ret != nullptr) {
            detail::pushOdrExpr(work, ret->value);
            return;
        }
        const auto* coret = dynamic_cast<const compiler::parse::CoReturnStmt*>(stmt);
        if (coret != nullptr) {
            detail::pushOdrExpr(work, coret->value);
            return;
        }
        const auto* es = dynamic_cast<const compiler::parse::ExprStmt*>(stmt);
        if (es != nullptr) {
            detail::pushOdrExpr(work, es->expr);
            return;
        }
        expandOdrStmtControl(self, odr, stmt, work);
    }

    static void expandOdrStmtControl(
        const Sema& self, OdrState& odr, const compiler::parse::Stmt* stmt, std::vector<OdrWorkItem>& work)
    {
        const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(stmt);
        if (ifs != nullptr) {
            detail::pushOdrStmt(work, ifs->init);
            detail::pushOdrExpr(work, ifs->condition);
            detail::pushOdrStmt(work, ifs->thenBranch);
            detail::pushOdrStmt(work, ifs->elseBranch);
            return;
        }
        const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(stmt);
        if (ws != nullptr) {
            detail::pushOdrExpr(work, ws->condition);
            detail::pushOdrStmt(work, ws->body);
            return;
        }
        const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(stmt);
        if (fs != nullptr) {
            detail::pushOdrStmt(work, fs->init);
            detail::pushOdrExpr(work, fs->condition);
            detail::pushOdrExpr(work, fs->increment);
            detail::pushOdrStmt(work, fs->body);
            return;
        }
        const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(stmt);
        if (dw != nullptr) {
            detail::pushOdrStmt(work, dw->body);
            detail::pushOdrExpr(work, dw->condition);
            return;
        }
        expandOdrStmtCompound(self, odr, stmt, work);
    }

    static void expandOdrStmtCompound(
        const Sema& self, OdrState& odr, const compiler::parse::Stmt* stmt, std::vector<OdrWorkItem>& work)
    {
        const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(stmt);
        if (sw != nullptr) {
            detail::pushOdrStmt(work, sw->init);
            detail::pushOdrExpr(work, sw->condition);
            for (const compiler::parse::Stmt* ls : sw->leadingStmts) {
                detail::pushOdrStmt(work, ls);
            }
            for (const compiler::parse::SwitchCase& sc : sw->cases) {
                for (const compiler::parse::Stmt* cs : sc.body) {
                    detail::pushOdrStmt(work, cs);
                }
            }
            return;
        }
        const auto* lb = dynamic_cast<const compiler::parse::LabelStmt*>(stmt);
        if (lb != nullptr) {
            detail::pushOdrStmt(work, lb->stmt);
            return;
        }
        const auto* rf = dynamic_cast<const compiler::parse::RangeForStmt*>(stmt);
        if (rf != nullptr) {
            expandOdrRangeFor(self, odr, rf, work);
            return;
        }
        expandOdrStmtMisc(stmt, work);
    }

    static void expandOdrRangeFor(
        const Sema& self, OdrState& odr, const compiler::parse::RangeForStmt* rf, std::vector<OdrWorkItem>& work)
    {
        detail::pushOdrStmt(work, rf->init);
        detail::pushOdrExpr(work, rf->rangeExpr);
        detail::markSymbolOdrUsed(self, odr, rf->beginCallee);
        detail::markSymbolOdrUsed(self, odr, rf->endCallee);
        detail::markSymbolOdrUsed(self, odr, rf->dataCallee);
        detail::markSymbolOdrUsed(self, odr, rf->sizeCallee);
        detail::markSymbolOdrUsed(self, odr, rf->iterDerefCallee);
        detail::markSymbolOdrUsed(self, odr, rf->iterIncCallee);
        detail::markFnOdrUsed(odr, rf->iterIncDecl);
        detail::markSymbolOdrUsed(self, odr, rf->iterNeCallee);
        detail::markFnOdrUsed(odr, rf->elemConvDecl);
        detail::pushOdrStmt(work, rf->body);
    }

    static void expandOdrStmtMisc(const compiler::parse::Stmt* stmt, std::vector<OdrWorkItem>& work)
    {
        const auto* sb = dynamic_cast<const compiler::parse::StructuredBindingStmt*>(stmt);
        if (sb != nullptr) {
            detail::pushOdrExpr(work, sb->initializer);
            return;
        }
        const auto* cs = dynamic_cast<const compiler::parse::CompoundStmt*>(stmt);
        if (cs != nullptr) {
            for (const compiler::parse::Stmt* child : cs->statements) {
                detail::pushOdrStmt(work, child);
            }
            return;
        }
        const auto* ic = dynamic_cast<const compiler::parse::IfConstevalStmt*>(stmt);
        if (ic != nullptr) {
            detail::pushOdrStmt(work, ic->constevalBranch);
            detail::pushOdrStmt(work, ic->runtimeBranch);
            return;
        }
        const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(stmt);
        if (ts != nullptr) {
            detail::pushOdrStmt(work, ts->tryBody);
            for (const compiler::parse::CatchClause& cc : ts->catches) {
                detail::pushOdrStmt(work, cc.body);
            }
        }
    }

    static void runOdrWorklist(const Sema& self, OdrState& odr, std::vector<OdrWorkItem>& work)
    {
        while (!work.empty()) {
            const OdrWorkItem item = std::move(work.back());
            work.pop_back();
            if (!item.defaultCtorStruct.empty()) {
                detail::expandOdrStruct(self, odr, item.defaultCtorStruct, work);
            } else if (item.expr != nullptr) {
                detail::expandOdrExprBasic(odr, item.expr, work);
            } else if (item.stmt != nullptr) {
                expandOdrStmtSimple(self, odr, item.stmt, work);
            }
            // No action required for remaining cases.
        }
    }

    static void collectFunctionOdrUsed(const Sema& self, OdrState& odr, const compiler::parse::FunctionDecl* fn)
    {
        if (fn == nullptr) {
            return;
        }
        std::vector<OdrWorkItem> work;
        detail::markFnOdrUsed(odr, fn->delegatingTargetDecl);
        if (fn->isConstructor && !fn->ownerStruct.empty()) {
            const decltype((self.structs_).end()) osit = self.structs_.find(fn->ownerStruct);
            if ((osit != self.structs_.end()) && (osit->second != nullptr)) {
                const compiler::parse::StructDecl* ownerSd = osit->second;
                for (const compiler::parse::StructField& f : ownerSd->fields) {
                    detail::pushOdrExpr(work, f.defaultInit);
                    detail::pushOdrStruct(work, f.type);
                }
                detail::pushOdrStructName(work, ownerSd->baseStructName);
                for (const compiler::parse::BaseClassSpec& bs : ownerSd->bases) {
                    detail::pushOdrStructName(work, bs.baseName);
                }
            }
        }
        for (const compiler::parse::MemberInit& mi : fn->memberInits) {
            detail::pushOdrExpr(work, mi.value);
            for (const compiler::parse::Expr* a : mi.args) {
                detail::pushOdrExpr(work, a);
            }
        }
        detail::pushOdrStmt(work, fn->body);
        for (const compiler::parse::CatchClause& cc : fn->functionTryCatches) {
            detail::pushOdrStmt(work, cc.body);
        }
        runOdrWorklist(self, odr, work);
    }

    static void collectInitialOdrUses(const Sema& self, OdrState& odr)
    {
        std::vector<OdrWorkItem> work;
        for (const compiler::parse::GlobalVarDecl* gv : self.tu_->globals) {
            if (gv == nullptr) {
                continue;
            }
            detail::markFnOdrUsed(odr, gv->resolvedCtorDecl);
            if (gv->resolvedCtorDecl == nullptr) {
                detail::pushOdrStruct(work, gv->type);
            }
            detail::pushOdrExpr(work, gv->initializer);
            for (const compiler::parse::Expr* iv : gv->initValues) {
                detail::pushOdrExpr(work, iv);
            }
        }
        for (const compiler::parse::StructDecl* sd : self.tu_->structs) {
            if ((sd == nullptr) || sd->isTemplateInstantiation || detail::isDependentTemplateNestedStruct(self, sd)) {
                continue;
            }
            for (const compiler::parse::StructField& f : sd->fields) {
                detail::pushOdrExpr(work, f.defaultInit);
            }
        }
        runOdrWorklist(self, odr, work);
    }

    static void collectNewAnalyzedOdrUses(const Sema& self, OdrState& odr)
    {
        for (const compiler::parse::FunctionDecl* fn : self.analyzedFunctions_) {
            if ((fn != nullptr) && odr.collectedOdrFuncs.insert(fn).second) {
                collectFunctionOdrUsed(self, odr, fn);
            }
        }
    }

    static bool trySpeculativeAnalyze(Sema& self, OdrState& odr, compiler::parse::FunctionDecl* fn)
    {
        const size_t snap          = self.diagnostics_.snapshot();
        const size_t fnCountBefore = self.tu_->functions.size();
        const bool ok              = self.analyzeFunction(fn);
        for (size_t ni = fnCountBefore; ni < self.tu_->functions.size(); ++ni) {
            odr.speculativeFunctions.insert(self.tu_->functions[ni]);
        }
        if (!ok || (self.diagnostics_.snapshot() != snap)) {
            self.diagnostics_.restore(snap);
            self.analyzedFunctions_.erase(fn);
            fn->isAnalyzed = false;
            odr.skippedUnusableCtors.insert(fn);
            return false;
        }
        odr.collectingSpeculative = true;
        collectNewAnalyzedOdrUses(self, odr);
        odr.collectingSpeculative = false;
        return true;
    }

    static bool analyzeFunctionsFixedPoint(Sema& self, OdrState& odr)
    {
        bool progressed = true;
        while (progressed) {
            progressed = false;
            if (!analyzeConcreteFunctionsPass(self, odr, progressed)) {
                return false;
            }
            if (!progressed) {
                analyzeSpeculativePass(self, odr, progressed);
            }
        }
        return true;
    }

    static bool analyzeConcreteFunctionsPass(Sema& self, OdrState& odr, bool& progressed)
    {
        for (size_t i = 0; i < self.tu_->functions.size(); ++i) {
            compiler::parse::FunctionDecl* fn = self.tu_->functions[i];
            if ((fn == nullptr) || fn->isDeclarationOnly || fn->isAnalyzed
                || (odr.speculativeFunctions.contains(fn) && !fn->isOdrUsed)) {
                continue;
            }
            if (!self.analyzeFunction(fn)) {
                return false;
            }
            progressed = true;
        }
        collectNewAnalyzedOdrUses(self, odr);
        for (size_t sIdx = 0; sIdx < self.tu_->structs.size(); ++sIdx) {
            compiler::parse::StructDecl* sd = self.tu_->structs[sIdx];
            if (!detail::isDependentTemplateNestedStruct(self, sd)
                && !analyzeStructMethodsPass(self, odr, sd, progressed)) {
                return false;
            }
        }
        return true;
    }

    static bool shouldSkipInstantiatedMethod(
        const compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* m)
    {
        return sd->isTemplateInstantiation && !m->isExplicitInstantiation && !m->isVirtual && !m->isPureVirtual
            && !m->isOverride && !m->isDestructor && !m->isOdrUsed;
    }

    static bool analyzeStructMethodsPass(Sema& self, OdrState& odr, compiler::parse::StructDecl* sd, bool& progressed)
    {
        for (size_t mIdx = 0; mIdx < sd->methods.size(); ++mIdx) {
            compiler::parse::FunctionDecl* m = sd->methods[mIdx];
            if ((m == nullptr) || m->isDeclarationOnly || m->isAnalyzed || shouldSkipInstantiatedMethod(sd, m)) {
                continue;
            }
            if (!self.analyzeFunction(m)) {
                return false;
            }
            progressed = true;
            collectNewAnalyzedOdrUses(self, odr);
        }
        for (size_t fIdx = 0; fIdx < sd->friendFunctions.size(); ++fIdx) {
            compiler::parse::FunctionDecl* friendFn = sd->friendFunctions[fIdx];
            if ((friendFn == nullptr) || friendFn->isDeclarationOnly || friendFn->isAnalyzed) {
                continue;
            }
            if (!self.analyzeFunction(friendFn)) {
                return false;
            }
            progressed = true;
            collectNewAnalyzedOdrUses(self, odr);
        }
        return true;
    }

    static bool isSpeculativeMethodCandidate(const OdrState& odr, const compiler::parse::FunctionDecl* m)
    {
        if ((m == nullptr) || m->isDeleted || m->isDeclarationOnly || (m->body == nullptr) || m->isAnalyzed
            || odr.skippedUnusableCtors.contains(m)) {
            return false;
        }
        return m->isConstructor || m->isDestructor || (m->name == "operator=") || odr.speculativeOdrUsed.contains(m);
    }

    static bool isSpeculativeFuncCandidate(const OdrState& odr, const compiler::parse::FunctionDecl* fn)
    {
        return (fn != nullptr) && odr.speculativeFunctions.contains(fn) && !fn->isDeleted && !fn->isDeclarationOnly
            && (fn->body != nullptr) && !fn->isAnalyzed && !odr.skippedUnusableCtors.contains(fn);
    }

    static void analyzeSpeculativePass(Sema& self, OdrState& odr, bool& progressed)
    {
        const size_t structSnapshot = self.tu_->structs.size();
        for (size_t sIdx = 0; sIdx < structSnapshot; ++sIdx) {
            compiler::parse::StructDecl* sd = self.tu_->structs[sIdx];
            if ((sd == nullptr) || !sd->isTemplateInstantiation) {
                continue;
            }
            for (size_t mIdx = 0; mIdx < sd->methods.size(); ++mIdx) {
                compiler::parse::FunctionDecl* m = sd->methods[mIdx];
                if (isSpeculativeMethodCandidate(odr, m) && trySpeculativeAnalyze(self, odr, m)) {
                    progressed = true;
                }
            }
        }
        const size_t specFnSnapshot = self.tu_->functions.size();
        for (size_t fi = 0; fi < specFnSnapshot; ++fi) {
            compiler::parse::FunctionDecl* specFn = self.tu_->functions[fi];
            if (isSpeculativeFuncCandidate(odr, specFn) && trySpeculativeAnalyze(self, odr, specFn)) {
                progressed = true;
            }
        }
    }

    static bool analyzePreFunctionPasses(Sema& self, AnalyzeState& st)
    {
        if (!detail::registerConceptsAndTemplates(self, st) || !detail::registerEnumsAndStructs(self, st)
            || !detail::registerAliasesAndEnums(self, st)) {
            return false;
        }
        detail::preRegisterConstexprGlobals(self);
        if (!detail::layoutAndCheckUsings(self) || !detail::registerAllFunctions(self)) {
            return false;
        }
        std::erase_if(
            self.constraintSatisfactionCache_, [](const std::pair<const std::string, bool>& kv) { return !kv.second; });
        return true;
    }

    static bool analyzeGlobalsAndTemplates(Sema& self, AnalyzeState& st)
    {
        detail::preAnalyzeDefaultMemberInits(self, st, true);
        const size_t seedSnap = self.diagnostics_.snapshot();
        for (compiler::parse::GlobalVarDecl* gv : self.tu_->globals) {
            if ((gv != nullptr) && !gv->name.empty() && (gv->type.base != compiler::parse::BaseTypeKind::Auto)) {
                const std::vector<std::string> gvNs = detail::extractEnclosingNs(gv->qualifiedName);
                self.globals_.try_emplace(gv->qualifiedName, self.resolveType(gv->type, gvNs));
            }
        }
        self.diagnostics_.restore(seedSnap);
        self.buildScopeGraph();
        for (size_t gi = 0; gi < self.tu_->globals.size(); ++gi) {
            if (!detail::checkAndRegisterGlobal(self, self.tu_->globals[gi], st)) {
                return false;
            }
        }
        self.buildScopeGraph();
        for (compiler::parse::TemplateDecl* tmpl : self.tu_->templates) {
            if (!detail::checkPartialSpecIdentity(self, tmpl) || !self.checkTemplateDefinitionPhase1(tmpl)) {
                return false;
            }
        }
        return detail::checkStaticAssertsAndNoexcept(self);
    }

    static bool analyzeImpl(Sema& self, compiler::parse::TranslationUnit* tu)
    {
        if (tu == nullptr) {
            return false;
        }
        detail::resetSemaState(self, tu);
        AnalyzeState st {};
        if (!analyzePreFunctionPasses(self, st) || !analyzeGlobalsAndTemplates(self, st)) {
            return false;
        }
        detail::preAnalyzeDefaultMemberInits(self, st, false);
        if (!detail::processExplicitInstantiations(self)) {
            return false;
        }
        collectInitialOdrUses(self, st.odr);
        return analyzeFunctionsFixedPoint(self, st.odr) && !st.hasGlobalConstError && !self.diagnostics_.hasErrors();
    }
};

namespace detail {

bool analyzeImpl(Sema& self, compiler::parse::TranslationUnit* tu)
{
    return SemaAccess<SemaCoreAnalyse5LocalTag>::analyzeImpl(self, tu);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
