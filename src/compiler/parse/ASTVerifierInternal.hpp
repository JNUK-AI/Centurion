/**
 * @file ASTVerifierInternal.hpp
 * @brief Internal shared worklist types and helpers for split ASTVerifier translation units.
 */
#pragma once

#include "compiler/parse/ASTVerifier.hpp"

#include <vector>

namespace compiler::parse {

/// @cond INTERNAL

/**
 * @brief Tag identifying whether a worklist item refers to an expression or statement.
 */
enum class VerifyNodeKind {
    Expr,
    Stmt,
};

/**
 * @brief Iterative DFS worklist entry for AST verification.
 */
struct VerifyWorkItem {
    VerifyNodeKind kind { VerifyNodeKind::Expr }; ///< Node kind stored in this entry.
    const Expr* expr { nullptr }; ///< Expression node pointer when kind is Expr.
    const Stmt* stmt { nullptr }; ///< Statement node pointer when kind is Stmt.
};

/**
 * @brief Push an expression node onto the verification worklist.
 * @param work Active verification worklist.
 * @param expr Expression pointer to push.
 */
inline void pushExprWork(std::vector<VerifyWorkItem>& work, const Expr* expr)
{
    work.push_back(VerifyWorkItem { .kind = VerifyNodeKind::Expr, .expr = expr, .stmt = nullptr });
}

/**
 * @brief Push a statement node onto the verification worklist.
 * @param work Active verification worklist.
 * @param stmt Statement pointer to push.
 */
inline void pushStmtWork(std::vector<VerifyWorkItem>& work, const Stmt* stmt)
{
    work.push_back(VerifyWorkItem { .kind = VerifyNodeKind::Stmt, .expr = nullptr, .stmt = stmt });
}

/**
 * @brief Push an expression list onto the worklist in reverse order.
 * @param work Active verification worklist.
 * @param exprs Expression pointers to enqueue.
 */
inline void pushExprListReverse(std::vector<VerifyWorkItem>& work, const std::vector<Expr*>& exprs)
{
    using RevIter = decltype((exprs).rbegin());
    for (RevIter it = exprs.rbegin(); it != exprs.rend(); ++it) {
        pushExprWork(work, *it);
    }
}

/**
 * @brief Push a statement list onto the worklist in reverse order.
 * @param work Active verification worklist.
 * @param stmts Statement pointers to enqueue.
 */
inline void pushStmtListReverse(std::vector<VerifyWorkItem>& work, const std::vector<Stmt*>& stmts)
{
    using RevIter = decltype((stmts).rbegin());
    for (RevIter it = stmts.rbegin(); it != stmts.rend(); ++it) {
        pushStmtWork(work, *it);
    }
}

/**
 * @brief Verify a single expression AST node and push child nodes onto work.
 * @param expr Expression node to inspect.
 * @param work Active verification worklist.
 * @param diag Diagnostic engine receiving failures.
 * @return True when the node satisfies structural invariants.
 */
bool stepVerifyExpr(const Expr* expr, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag);

/// @endcond

} // namespace compiler::parse
