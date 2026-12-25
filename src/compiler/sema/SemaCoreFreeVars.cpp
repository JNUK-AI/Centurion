/**
 * @file SemaCoreFreeVars.cpp
 * @brief Iterative worklist collector for free variable references inside lambda bodies.
 */
#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL
namespace {

enum class FreeVarTaskKind {
    VisitStmt,
    VisitExpr,
    PushScope,
    PopScope,
    BindName,
};

struct FreeVarTask {
    FreeVarTaskKind kind { FreeVarTaskKind::VisitStmt };
    const compiler::parse::Stmt* stmt { nullptr };
    const compiler::parse::Expr* expr { nullptr };
    std::string name {};
};

struct FreeVarState {
    FreeVarState(std::vector<std::string>& out, std::unordered_set<std::string>& seen)
        : outFree(&out)
        , seenFree(&seen)
    {
    }
    std::vector<FreeVarTask> work {};
    std::vector<std::unordered_set<std::string>> scopes {};
    std::vector<std::string>* outFree { nullptr };
    std::unordered_set<std::string>* seenFree { nullptr };
};

void pushFreeVarStmtTask(std::vector<FreeVarTask>& work, const compiler::parse::Stmt* s)
{
    if (s != nullptr) {
        FreeVarTask t {};
        t.kind = FreeVarTaskKind::VisitStmt;
        t.stmt = s;
        work.push_back(std::move(t));
    }
}

void pushFreeVarExprTask(std::vector<FreeVarTask>& work, const compiler::parse::Expr* e)
{
    if (e != nullptr) {
        FreeVarTask t {};
        t.kind = FreeVarTaskKind::VisitExpr;
        t.expr = e;
        work.push_back(std::move(t));
    }
}

void pushFreeVarScopeOp(std::vector<FreeVarTask>& work, FreeVarTaskKind kind)
{
    FreeVarTask t {};
    t.kind = kind;
    work.push_back(std::move(t));
}

void pushFreeVarBind(std::vector<FreeVarTask>& work, const std::string& name)
{
    FreeVarTask t {};
    t.kind = FreeVarTaskKind::BindName;
    t.name = name;
    work.push_back(std::move(t));
}

void recordFreeVarName(const std::string& name, FreeVarState& st)
{
    if (!st.scopes.back().contains(name) && st.seenFree->insert(name).second) {
        st.outFree->push_back(name);
    }
}

void expandFreeVarSimpleStmt(const compiler::parse::Stmt* stmt, std::vector<FreeVarTask>& work)
{
    const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(stmt);
    if (blk != nullptr) {
        pushFreeVarScopeOp(work, FreeVarTaskKind::PopScope);
        using RevItit = decltype((blk->statements).rbegin());
        for (RevItit it = blk->statements.rbegin(); it != blk->statements.rend(); ++it) {
            pushFreeVarStmtTask(work, *it);
        }
        pushFreeVarScopeOp(work, FreeVarTaskKind::PushScope);
        return;
    }
    const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(stmt);
    if (vd != nullptr) {
        pushFreeVarBind(work, vd->name);
        using RevItit = decltype((vd->initValues).rbegin());
        for (RevItit it = vd->initValues.rbegin(); it != vd->initValues.rend(); ++it) {
            pushFreeVarExprTask(work, *it);
        }
        pushFreeVarExprTask(work, vd->initializer);
        return;
    }
    const auto* es = dynamic_cast<const compiler::parse::ExprStmt*>(stmt);
    if (es != nullptr) {
        pushFreeVarExprTask(work, es->expr);
        return;
    }
    const auto* rs = dynamic_cast<const compiler::parse::ReturnStmt*>(stmt);
    if (rs != nullptr) {
        pushFreeVarExprTask(work, rs->value);
        return;
    }
    const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(stmt);
    if (ls != nullptr) {
        pushFreeVarStmtTask(work, ls->stmt);
    }
}

void expandFreeVarBranchStmt(const compiler::parse::Stmt* stmt, std::vector<FreeVarTask>& work)
{
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(stmt);
    if (ifs != nullptr) {
        pushFreeVarScopeOp(work, FreeVarTaskKind::PopScope);
        pushFreeVarStmtTask(work, ifs->elseBranch);
        pushFreeVarStmtTask(work, ifs->thenBranch);
        pushFreeVarExprTask(work, ifs->condition);
        pushFreeVarStmtTask(work, ifs->init);
        pushFreeVarScopeOp(work, FreeVarTaskKind::PushScope);
        return;
    }
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(stmt);
    if (ws != nullptr) {
        pushFreeVarStmtTask(work, ws->body);
        pushFreeVarExprTask(work, ws->condition);
        return;
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(stmt);
    if (dw != nullptr) {
        pushFreeVarExprTask(work, dw->condition);
        pushFreeVarStmtTask(work, dw->body);
        return;
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(stmt);
    if (fs != nullptr) {
        pushFreeVarScopeOp(work, FreeVarTaskKind::PopScope);
        pushFreeVarStmtTask(work, fs->body);
        pushFreeVarExprTask(work, fs->increment);
        pushFreeVarExprTask(work, fs->condition);
        pushFreeVarStmtTask(work, fs->init);
        pushFreeVarScopeOp(work, FreeVarTaskKind::PushScope);
    }
}

void expandFreeVarComplexStmt(const compiler::parse::Stmt* stmt, std::vector<FreeVarTask>& work)
{
    const auto* rf = dynamic_cast<const compiler::parse::RangeForStmt*>(stmt);
    if (rf != nullptr) {
        pushFreeVarScopeOp(work, FreeVarTaskKind::PopScope);
        pushFreeVarStmtTask(work, rf->body);
        pushFreeVarBind(work, rf->varName);
        pushFreeVarScopeOp(work, FreeVarTaskKind::PushScope);
        pushFreeVarExprTask(work, rf->rangeExpr);
        return;
    }
    const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(stmt);
    if (sw != nullptr) {
        pushFreeVarScopeOp(work, FreeVarTaskKind::PopScope);
        using RevItcit = decltype((sw->cases).rbegin());
        for (RevItcit cit = sw->cases.rbegin(); cit != sw->cases.rend(); ++cit) {
            using RevItsit = decltype((cit->body).rbegin());
            for (RevItsit sit = cit->body.rbegin(); sit != cit->body.rend(); ++sit) {
                pushFreeVarStmtTask(work, *sit);
            }
            pushFreeVarExprTask(work, cit->value);
        }
        pushFreeVarScopeOp(work, FreeVarTaskKind::PushScope);
        pushFreeVarExprTask(work, sw->condition);
        return;
    }
    const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(stmt);
    if (ts != nullptr) {
        using RevItcit = decltype((ts->catches).rbegin());
        for (RevItcit cit = ts->catches.rbegin(); cit != ts->catches.rend(); ++cit) {
            pushFreeVarScopeOp(work, FreeVarTaskKind::PopScope);
            pushFreeVarStmtTask(work, cit->body);
            if (!cit->varName.empty()) {
                pushFreeVarBind(work, cit->varName);
            }
            pushFreeVarScopeOp(work, FreeVarTaskKind::PushScope);
        }
        pushFreeVarStmtTask(work, ts->tryBody);
        return;
    }
    expandFreeVarSimpleStmt(stmt, work);
    expandFreeVarBranchStmt(stmt, work);
}

void expandFreeVarUnaryLikeExpr(const compiler::parse::Expr* expr, std::vector<FreeVarTask>& work)
{
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if (un != nullptr) {
        pushFreeVarExprTask(work, un->operand);
        return;
    }
    const auto* inc = dynamic_cast<const compiler::parse::IncDecExpr*>(expr);
    if (inc != nullptr) {
        pushFreeVarExprTask(work, inc->operand);
        return;
    }
    const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(expr);
    if (cast != nullptr) {
        pushFreeVarExprTask(work, cast->expr);
        return;
    }
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(expr);
    if (mem != nullptr) {
        pushFreeVarExprTask(work, mem->base);
        return;
    }
    const auto* ad = dynamic_cast<const compiler::parse::AutoDecayExpr*>(expr);
    if (ad != nullptr) {
        pushFreeVarExprTask(work, ad->operand);
        return;
    }
    const auto* de = dynamic_cast<const compiler::parse::DeleteExpr*>(expr);
    if (de != nullptr) {
        pushFreeVarExprTask(work, de->operand);
    }
}

void expandFreeVarMultiExpr(const compiler::parse::Expr* expr, std::vector<FreeVarTask>& work)
{
    const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    if (bin != nullptr) {
        pushFreeVarExprTask(work, bin->rhs);
        pushFreeVarExprTask(work, bin->lhs);
        return;
    }
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
    if (tern != nullptr) {
        pushFreeVarExprTask(work, tern->elseExpr);
        pushFreeVarExprTask(work, tern->thenExpr);
        pushFreeVarExprTask(work, tern->condition);
        return;
    }
    const auto* sub = dynamic_cast<const compiler::parse::SubscriptExpr*>(expr);
    if (sub != nullptr) {
        if (!sub->indices.empty()) {
            using RevItit = decltype((sub->indices).rbegin());
            for (RevItit it = sub->indices.rbegin(); it != sub->indices.rend(); ++it) {
                pushFreeVarExprTask(work, *it);
            }
        } else {
            pushFreeVarExprTask(work, sub->index);
        }
        pushFreeVarExprTask(work, sub->base);
        return;
    }
    const auto* fe = dynamic_cast<const compiler::parse::FoldExpr*>(expr);
    if (fe != nullptr) {
        pushFreeVarExprTask(work, fe->pattern);
        pushFreeVarExprTask(work, fe->init);
    }
}

void expandFreeVarCallLikeExpr(const compiler::parse::Expr* expr, FreeVarState& st)
{
    const auto* init = dynamic_cast<const compiler::parse::InitListExpr*>(expr);
    if (init != nullptr) {
        using RevItit = decltype((init->elements).rbegin());
        for (RevItit it = init->elements.rbegin(); it != init->elements.rend(); ++it) {
            pushFreeVarExprTask(st.work, *it);
        }
        return;
    }
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        using RevItit = decltype((call->args).rbegin());
        for (RevItit it = call->args.rbegin(); it != call->args.rend(); ++it) {
            pushFreeVarExprTask(st.work, *it);
        }
        pushFreeVarExprTask(st.work, call->calleeExpr);
        return;
    }
    const auto* ne = dynamic_cast<const compiler::parse::NewExpr*>(expr);
    if (ne != nullptr) {
        using RevItit = decltype((ne->args).rbegin());
        for (RevItit it = ne->args.rbegin(); it != ne->args.rend(); ++it) {
            pushFreeVarExprTask(st.work, *it);
        }
        pushFreeVarExprTask(st.work, ne->arrayCount);
        pushFreeVarExprTask(st.work, ne->placementAddr);
        return;
    }
    const auto* lam = dynamic_cast<const compiler::parse::LambdaExpr*>(expr);
    if (lam != nullptr) {
        for (const compiler::parse::LambdaCapture& c : lam->captures) {
            recordFreeVarName(c.name, st);
        }
        pushFreeVarScopeOp(st.work, FreeVarTaskKind::PopScope);
        pushFreeVarStmtTask(st.work, lam->body);
        for (const compiler::parse::ParamDecl& p : lam->params) {
            pushFreeVarBind(st.work, p.name);
        }
        pushFreeVarScopeOp(st.work, FreeVarTaskKind::PushScope);
    }
}

void visitFreeVarExpr(const compiler::parse::Expr* expr, FreeVarState& st)
{
    const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(expr);
    if (ref != nullptr) {
        recordFreeVarName(ref->name, st);
        return;
    }
    expandFreeVarUnaryLikeExpr(expr, st.work);
    expandFreeVarMultiExpr(expr, st.work);
    expandFreeVarCallLikeExpr(expr, st);
}

void runFreeVarWorklist(FreeVarState& st)
{
    while (!st.work.empty()) {
        FreeVarTask task = std::move(st.work.back());
        st.work.pop_back();
        switch (task.kind) {
        case FreeVarTaskKind::PushScope:
            st.scopes.push_back(st.scopes.back());
            break;
        case FreeVarTaskKind::PopScope:
            st.scopes.pop_back();
            break;
        case FreeVarTaskKind::BindName:
            st.scopes.back().insert(std::move(task.name));
            break;
        case FreeVarTaskKind::VisitStmt:
            expandFreeVarComplexStmt(task.stmt, st.work);
            break;
        case FreeVarTaskKind::VisitExpr:
            visitFreeVarExpr(task.expr, st);
            break;
        default:
            break;
        }
    }
}

} // namespace

/**
 * @brief Collect free identifier names referenced across lambda statements.
 * @param stmt Current statement subtree.
 * @param bound Mutable set of locally bound names in the active lambda block.
 * @param outFree Ordered list of distinct free identifier names.
 * @param seenFree Membership set preventing duplicate entries.
 */
void collectFreeVarsInStmt(const compiler::parse::Stmt* stmt, std::unordered_set<std::string>& bound,
    std::vector<std::string>& outFree, std::unordered_set<std::string>& seenFree)
{
    if (stmt == nullptr) {
        return;
    }
    FreeVarState st { outFree, seenFree };
    st.scopes.push_back(bound);
    pushFreeVarStmtTask(st.work, stmt);
    runFreeVarWorklist(st);
    bound = std::move(st.scopes.front());
}

/// @endcond

} // namespace compiler::sema
