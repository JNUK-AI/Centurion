/**
 * @file SemaCoreCore2.cpp
 * @brief Core Sema lookup, lambda closure, goto validation, and overload address helpers (part 2 of 3).
 */
#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCore2LocalTag { };

template <> struct SemaAccess<SemaCoreCore2LocalTag> {
    using GotoRecord    = detail::GotoRecord;
    using GotoScopeStep = detail::GotoScopeStep;
    using GotoTask      = detail::GotoTask;
    using GotoTaskKind  = detail::GotoTaskKind;
    using GotoWalkState = detail::GotoWalkState;

    static void finalizeLambdaClosureType(compiler::parse::LambdaExpr* lambda, const std::string& closureName)
    {
        lambda->synthesizedStructName = closureName;
        compiler::parse::Type closureType {};
        closureType.base       = compiler::parse::BaseTypeKind::Struct;
        closureType.structName = closureName;
        lambda->richType       = closureType;
        lambda->inferredType   = compiler::parse::TypeKind::Int64;
    }

    static bool finalizeGenericLambda(Sema& self, compiler::parse::LambdaExpr* lambda,
        std::unique_ptr<compiler::parse::StructDecl> sdOwned, std::unique_ptr<compiler::parse::FunctionDecl> fnOwned)
    {
        compiler::parse::StructDecl* sd     = sdOwned.get();
        compiler::parse::FunctionDecl* op   = fnOwned.get();
        const std::string closureName       = sd->qualifiedName;
        auto tmplOwned                      = std::make_unique<compiler::parse::TemplateDecl>();
        compiler::parse::TemplateDecl* tmpl = tmplOwned.get();
        tmpl->location                      = lambda->location;
        tmpl->name                          = "operator()";
        tmpl->qualifiedName                 = closureName + "::operator()";
        tmpl->scopeNamespaces               = op->scopeNamespaces;
        tmpl->params                        = lambda->templateParams;
        compiler::parse::Expr* extra        = nullptr;
        detail::appendLambdaConstraint(self, extra, lambda->templateRequiresClause);
        uint32_t autoIdx = 0u;
        for (compiler::parse::ParamDecl& p : op->params) {
            detail::rewriteAutoLambdaParam(self, p, tmpl, autoIdx, extra);
        }
        if ((lambda->trailingRequiresClause != nullptr)
            && !detail::exprReferencesOuterLocal(self, lambda->trailingRequiresClause, op->params, tmpl->params)) {
            detail::appendLambdaConstraint(self, extra, lambda->trailingRequiresClause);
        }
        if (extra != nullptr) {
            tmpl->requiresClause = extra;
            op->requiresClause   = extra;
        }
        tmpl->templatedFunction    = op;
        self.structs_[closureName] = sd;
        if (!self.layoutStruct(sd)) {
            return false;
        }
        self.tu_->structs.push_back(sd);
        self.tu_->templates.push_back(tmpl);
        self.templates_.push_back(tmpl);
        self.tu_->synthesizedNodes.push_back(std::move(sdOwned));
        self.tu_->synthesizedNodes.push_back(std::move(fnOwned));
        self.tu_->synthesizedNodes.push_back(std::move(tmplOwned));
        finalizeLambdaClosureType(lambda, closureName);
        return true;
    }

    static std::unique_ptr<compiler::parse::FunctionDecl> buildLambdaOpCall(
        Sema& self, compiler::parse::LambdaExpr* lambda, const std::string& closureName)
    {
        for (compiler::parse::ParamDecl& p : lambda->params) {
            p.richType = self.resolveType(p.richType, self.activeNamespaces_);
            // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] to pointer T*.
            if (!p.richType.isReference && p.richType.isArray()) {
                p.richType.arrayLength = 0;
                p.richType.arrayLengthParam.clear();
                p.richType.arrayLengthExpr = nullptr;
                ++p.richType.pointerDepth;
                p.richType.canonicalType = compiler::parse::QualType {};
            }
            p.type = p.richType.toTypeKind();
        }
        compiler::parse::Type retT {};
        if (lambda->hasExplicitReturnType) {
            lambda->returnType = self.resolveType(lambda->returnType, self.activeNamespaces_);
            retT               = lambda->returnType;
        } else {
            retT.base = compiler::parse::BaseTypeKind::Auto;
        }
        auto fnOwned                          = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* opCall = fnOwned.get();
        opCall->location                      = lambda->location;
        opCall->name                          = "operator()";
        opCall->qualifiedName                 = closureName + "::operator()";
        opCall->returnRichType                = retT;
        opCall->returnType                    = retT.toTypeKind();
        opCall->params                        = lambda->params;
        opCall->body                          = lambda->body;
        opCall->isMemberMethod                = true;
        opCall->isConstMethod                 = !lambda->isMutable;
        opCall->isConstexpr                   = lambda->isConstexpr || lambda->isConsteval;
        opCall->isConsteval                   = lambda->isConsteval;
        opCall->ownerStruct                   = closureName;
        opCall->scopeNamespaces               = self.activeNamespaces_;
        if (!self.activeStruct_.empty() && !self.activeStruct_.starts_with("__lambda_")
            && (std::find(opCall->scopeNamespaces.begin(), opCall->scopeNamespaces.end(), self.activeStruct_)
                == opCall->scopeNamespaces.end())) {
            opCall->scopeNamespaces.push_back(self.activeStruct_);
        }
        return fnOwned;
    }

    static void registerConcreteLambdaSig(Sema& self, compiler::parse::FunctionDecl* op,
        std::vector<compiler::parse::Type> paramTypes, const std::string& closureName)
    {
        Sema::FunctionSignature sig {};
        sig.returnType     = op->returnRichType;
        sig.paramTypes     = std::move(paramTypes);
        sig.linkage        = compiler::parse::LinkageKind::CPlusPlus;
        sig.hasBody        = true;
        sig.isConstexpr    = op->isConstexpr;
        sig.isMemberMethod = true;
        sig.ownerStruct    = closureName;
        sig.decl           = op;
        sig.isConstMethod  = op->isConstMethod;
        self.overloads_[op->qualifiedName].push_back(sig);
        self.functions_[op->qualifiedName] = sig;
        if (op->isConstMethod) {
            self.functions_[op->qualifiedName + "#const"] = sig;
        }
    }

    static bool finalizeConcreteLambda(Sema& self, compiler::parse::LambdaExpr* lambda,
        std::unique_ptr<compiler::parse::StructDecl> sdOwned, std::unique_ptr<compiler::parse::FunctionDecl> fnOwned)
    {
        compiler::parse::StructDecl* sd   = sdOwned.get();
        compiler::parse::FunctionDecl* op = fnOwned.get();
        const std::string closureName     = sd->qualifiedName;
        std::vector<compiler::parse::Type> paramTypes;
        paramTypes.reserve(op->params.size());
        for (const compiler::parse::ParamDecl& p : op->params) {
            paramTypes.push_back(p.richType);
        }
        self.structs_[closureName] = sd;
        if (!self.layoutStruct(sd)) {
            return false;
        }
        sd->methods.push_back(op);
        self.tu_->structs.push_back(sd);
        self.tu_->synthesizedNodes.push_back(std::move(sdOwned));
        self.tu_->synthesizedNodes.push_back(std::move(fnOwned));
        registerConcreteLambdaSig(self, op, std::move(paramTypes), closureName);
        if (!analyzeConcreteLambdaBody(self, op)) {
            return false;
        }
        lambda->returnType = op->returnRichType;
        for (Sema::FunctionSignature& cand : self.overloads_[op->qualifiedName]) {
            if (cand.decl == op) {
                cand.returnType = op->returnRichType;
            }
        }
        self.functions_[op->qualifiedName].returnType = op->returnRichType;
        if (op->isConstMethod) {
            self.functions_[op->qualifiedName + "#const"].returnType = op->returnRichType;
        }
        finalizeLambdaClosureType(lambda, closureName);
        return true;
    }

    static bool analyzeConcreteLambdaBody(Sema& self, compiler::parse::FunctionDecl* op)
    {
        const std::vector<std::unordered_map<std::string, compiler::parse::Type>> savedScopes = self.scopes_;
        const std::vector<std::unordered_map<std::string, APValue>> savedConst                = self.localConstValues_;
        const std::vector<std::vector<const compiler::parse::UsingDecl*>> savedUsings         = self.blockUsings_;

        const std::string savedStruct                     = self.activeStruct_;
        const std::vector<std::string> savedNs            = self.activeNamespaces_;
        const int savedLoop                               = self.loopDepth_;
        const int savedSwitch                             = self.switchDepth_;
        const std::unordered_set<std::string> savedLabels = self.functionLabels_;
        const bool savedConstEval                         = self.inConstEvalContext_;
        compiler::parse::FunctionDecl* savedFuncDecl      = self.activeFuncDecl_;
        self.loopDepth_                                   = 0;
        self.switchDepth_                                 = 0;
        const bool bodyOk                                 = self.analyzeFunction(op);
        self.scopes_                                      = savedScopes;
        self.localConstValues_                            = savedConst;
        self.blockUsings_                                 = savedUsings;
        self.activeStruct_                                = savedStruct;
        self.activeNamespaces_                            = savedNs;
        self.loopDepth_                                   = savedLoop;
        self.switchDepth_                                 = savedSwitch;
        self.functionLabels_                              = savedLabels;
        self.inConstEvalContext_                          = savedConstEval;
        self.activeFuncDecl_                              = savedFuncDecl;
        return bodyOk;
    }

    static bool structVarHasNonVacuousInit(const Sema& self, const compiler::parse::VarDeclStmt* vd)
    {
        if ((vd->richType.base != compiler::parse::BaseTypeKind::Struct) || vd->richType.isPointer()) {
            return false;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(vd->richType.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return false;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        if (sd->hasDestructor || ((vd->resolvedDecl != nullptr) && !vd->resolvedDecl->isDefaulted)) {
            return true;
        }
        return std::any_of(sd->fields.begin(), sd->fields.end(),
            [](const compiler::parse::StructField& field) { return field.defaultInit != nullptr; });
    }

    static void pushGotoVisit(std::vector<GotoTask>& work, const compiler::parse::Stmt* s)
    {
        if (s != nullptr) {
            GotoTask t {};
            t.kind = GotoTaskKind::Visit;
            t.stmt = s;
            work.push_back(t);
        }
    }

    static void pushGotoScope(std::vector<GotoTask>& work, const void* id, size_t initCount)
    {
        GotoTask t {};
        t.kind      = GotoTaskKind::PushScope;
        t.scopeId   = id;
        t.initCount = initCount;
        work.push_back(t);
    }

    static void pushGotoOp(std::vector<GotoTask>& work, GotoTaskKind kind)
    {
        GotoTask t {};
        t.kind = kind;
        work.push_back(t);
    }

    static void pushGotoIfBranch(std::vector<GotoTask>& work, const compiler::parse::Stmt* branch)
    {
        if (branch == nullptr) {
            return;
        }
        if (dynamic_cast<const compiler::parse::CompoundStmt*>(branch) != nullptr) {
            pushGotoVisit(work, branch);
            return;
        }
        pushGotoOp(work, GotoTaskKind::PopScope);
        pushGotoVisit(work, branch);
        pushGotoScope(work, branch, 0u);
    }

    static void expandGotoIfStmt(const compiler::parse::IfStmt* ifs, std::vector<GotoTask>& work)
    {
        pushGotoOp(work, GotoTaskKind::PopScope);
        if (ifs->isConstexpr && (ifs->condition != nullptr) && ifs->condition->hasConstValue) {
            const compiler::parse::Stmt* active = (ifs->condition->constValue != 0) ? ifs->thenBranch : ifs->elseBranch;
            pushGotoIfBranch(work, active);
        } else {
            pushGotoIfBranch(work, ifs->elseBranch);
            pushGotoIfBranch(work, ifs->thenBranch);
        }
        pushGotoVisit(work, ifs->init);
        pushGotoScope(work, ifs, 0u);
    }

    static void expandGotoLoopOrSwitch(const compiler::parse::Stmt* s, std::vector<GotoTask>& work)
    {
        const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(s);
        if (ws != nullptr) {
            pushGotoOp(work, GotoTaskKind::PopScope);
            pushGotoVisit(work, ws->body);
            pushGotoScope(work, ws, 0u);
            return;
        }
        const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(s);
        if (dw != nullptr) {
            pushGotoOp(work, GotoTaskKind::PopScope);
            pushGotoVisit(work, dw->body);
            pushGotoScope(work, dw, 0u);
            return;
        }
        const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(s);
        if (fs != nullptr) {
            pushGotoOp(work, GotoTaskKind::PopScope);
            pushGotoVisit(work, fs->body);
            pushGotoVisit(work, fs->init);
            pushGotoScope(work, fs, 0u);
            return;
        }
        const auto* rf = dynamic_cast<const compiler::parse::RangeForStmt*>(s);
        if (rf != nullptr) {
            pushGotoOp(work, GotoTaskKind::PopScope);
            pushGotoVisit(work, rf->body);
            // [ISO/IEC 14882:2024 §8.6.5] Range-for always initializes its hidden range and loop variable.
            pushGotoOp(work, GotoTaskKind::IncCount);
            pushGotoVisit(work, rf->init);
            pushGotoScope(work, rf, 0u);
            return;
        }
        expandGotoSwitchOrTry(s, work);
    }

    static void expandGotoSwitchOrTry(const compiler::parse::Stmt* s, std::vector<GotoTask>& work)
    {
        const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(s);
        if (sw != nullptr) {
            pushGotoOp(work, GotoTaskKind::PopScope);
            pushGotoOp(work, GotoTaskKind::PopScope);
            using RevItcit = decltype((sw->cases).rbegin());
            for (RevItcit cit = sw->cases.rbegin(); cit != sw->cases.rend(); ++cit) {
                using RevItsit = decltype((cit->body).rbegin());
                for (RevItsit sit = cit->body.rbegin(); sit != cit->body.rend(); ++sit) {
                    pushGotoVisit(work, *sit);
                }
            }
            using RevItlit = decltype((sw->leadingStmts).rbegin());
            for (RevItlit lit = sw->leadingStmts.rbegin(); lit != sw->leadingStmts.rend(); ++lit) {
                pushGotoVisit(work, *lit);
            }
            pushGotoScope(work, &sw->cases, 0u);
            pushGotoVisit(work, sw->init);
            pushGotoScope(work, sw, 0u);
            return;
        }
        const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(s);
        if (ts != nullptr) {
            // [ISO/IEC 14882:2024 §14.1] Goto cannot enter a try block or catch handler.
            using RevItcit = decltype((ts->catches).rbegin());
            for (RevItcit cit = ts->catches.rbegin(); cit != ts->catches.rend(); ++cit) {
                pushGotoOp(work, GotoTaskKind::PopScope);
                pushGotoVisit(work, cit->body);
                pushGotoScope(work, &(*cit), 1u);
            }
            pushGotoOp(work, GotoTaskKind::PopScope);
            pushGotoVisit(work, ts->tryBody);
            pushGotoScope(work, ts->tryBody, 1u);
        }
    }

    static void expandGotoStmtNode(const Sema& self, const compiler::parse::Stmt* s, GotoWalkState& ws)
    {
        const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(s);
        if (ls != nullptr) {
            ws.labelPaths[ls->labelName] = ws.stack;
            pushGotoVisit(ws.work, ls->stmt);
            return;
        }
        const auto* gs = dynamic_cast<const compiler::parse::GotoStmt*>(s);
        if (gs != nullptr) {
            GotoRecord rec {};
            rec.stmt = gs;
            rec.path = ws.stack;
            ws.gotos.push_back(std::move(rec));
            return;
        }
        const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(s);
        if (((vd != nullptr) && self.varDeclHasNonVacuousInit(vd))
            || (dynamic_cast<const compiler::parse::StructuredBindingStmt*>(s) != nullptr)) {
            ++ws.stack.back().nonVacuousCount;
            return;
        }
        const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(s);
        if (blk != nullptr) {
            pushGotoOp(ws.work, GotoTaskKind::PopScope);
            using RevItit = decltype((blk->statements).rbegin());
            for (RevItit it = blk->statements.rbegin(); it != blk->statements.rend(); ++it) {
                pushGotoVisit(ws.work, *it);
            }
            pushGotoScope(ws.work, blk, 0u);
            return;
        }
        const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(s);
        if (ifs != nullptr) {
            expandGotoIfStmt(ifs, ws.work);
            return;
        }
        const auto* ic = dynamic_cast<const compiler::parse::IfConstevalStmt*>(s);
        if (ic != nullptr) {
            pushGotoVisit(ws.work, ic->runtimeBranch);
            pushGotoVisit(ws.work, ic->constevalBranch);
            return;
        }
        expandGotoLoopOrSwitch(s, ws.work);
    }

    static bool verifyGotoRecords(Sema& self, const std::vector<GotoRecord>& gotos,
        const std::unordered_map<std::string, std::vector<GotoScopeStep>>& labelPaths)
    {
        for (const GotoRecord& g : gotos) {
            const decltype((labelPaths).end()) it = labelPaths.find(g.stmt->targetLabel);
            if (it == labelPaths.end()) {
                continue;
            }
            const std::vector<GotoScopeStep>& lPath = it->second;
            size_t lca                              = 0u;
            while ((lca < g.path.size()) && (lca < lPath.size()) && (g.path[lca].scopeId == lPath[lca].scopeId)) {
                ++lca;
            }
            if ((lca > 0u) && (lPath[lca - 1u].nonVacuousCount > g.path[lca - 1u].nonVacuousCount)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::VerifierFailure, g.stmt->location,
                    "goto bypasses variable initialization");
                return false;
            }
            for (size_t k = lca; k < lPath.size(); ++k) {
                if (lPath[k].nonVacuousCount > 0u) {
                    self.diagnostics_.emitError(compiler::diag::DiagnosticId::VerifierFailure, g.stmt->location,
                        "goto bypasses variable initialization");
                    return false;
                }
            }
        }
        return true;
    }

    static compiler::parse::QualType extractTargetFunctionQualType(
        const compiler::parse::TypeSystem& ts, const compiler::parse::Type& targetType)
    {
        if (!targetType.canonicalType.isValid()) {
            return compiler::parse::QualType {};
        }
        const compiler::parse::TypeNode& tNode = ts.nodeOf(targetType.canonicalType.id);
        if (tNode.kind == compiler::parse::TypeNodeKind::Function) {
            return targetType.canonicalType;
        }
        if ((tNode.kind == compiler::parse::TypeNodeKind::Pointer) && tNode.pointee.isValid()
            && (ts.kindOf(tNode.pointee) == compiler::parse::TypeNodeKind::Function)) {
            return tNode.pointee;
        }
        if ((tNode.kind == compiler::parse::TypeNodeKind::MemberPointer) && tNode.memberType.isValid()
            && (ts.kindOf(tNode.memberType) == compiler::parse::TypeNodeKind::Function)) {
            return tNode.memberType;
        }
        return compiler::parse::QualType {};
    }
};

namespace detail {

std::unique_ptr<compiler::parse::FunctionDecl> buildLambdaOpCall(
    Sema& self, compiler::parse::LambdaExpr* lambda, const std::string& closureName)
{
    return SemaAccess<SemaCoreCore2LocalTag>::buildLambdaOpCall(self, lambda, closureName);
}

void expandGotoStmtNode(const Sema& self, const compiler::parse::Stmt* s, GotoWalkState& ws)
{
    SemaAccess<SemaCoreCore2LocalTag>::expandGotoStmtNode(self, s, ws);
}

compiler::parse::QualType extractTargetFunctionQualType(
    const compiler::parse::TypeSystem& ts, const compiler::parse::Type& targetType)
{
    return SemaAccess<SemaCoreCore2LocalTag>::extractTargetFunctionQualType(ts, targetType);
}

bool finalizeConcreteLambda(Sema& self, compiler::parse::LambdaExpr* lambda,
    std::unique_ptr<compiler::parse::StructDecl> sdOwned, std::unique_ptr<compiler::parse::FunctionDecl> fnOwned)
{
    return SemaAccess<SemaCoreCore2LocalTag>::finalizeConcreteLambda(
        self, lambda, std::move(sdOwned), std::move(fnOwned));
}

bool finalizeGenericLambda(Sema& self, compiler::parse::LambdaExpr* lambda,
    std::unique_ptr<compiler::parse::StructDecl> sdOwned, std::unique_ptr<compiler::parse::FunctionDecl> fnOwned)
{
    return SemaAccess<SemaCoreCore2LocalTag>::finalizeGenericLambda(
        self, lambda, std::move(sdOwned), std::move(fnOwned));
}

void finalizeLambdaClosureType(compiler::parse::LambdaExpr* lambda, const std::string& closureName)
{
    SemaAccess<SemaCoreCore2LocalTag>::finalizeLambdaClosureType(lambda, closureName);
}

void pushGotoVisit(std::vector<GotoTask>& work, const compiler::parse::Stmt* s)
{
    SemaAccess<SemaCoreCore2LocalTag>::pushGotoVisit(work, s);
}

bool structVarHasNonVacuousInit(const Sema& self, const compiler::parse::VarDeclStmt* vd)
{
    return SemaAccess<SemaCoreCore2LocalTag>::structVarHasNonVacuousInit(self, vd);
}

bool verifyGotoRecords(Sema& self, const std::vector<GotoRecord>& gotos,
    const std::unordered_map<std::string, std::vector<GotoScopeStep>>& labelPaths)
{
    return SemaAccess<SemaCoreCore2LocalTag>::verifyGotoRecords(self, gotos, labelPaths);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
