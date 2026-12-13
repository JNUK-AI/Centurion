/**
 * @file Sema.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/sema/Sema.hpp"

namespace compiler {

Sema::Sema(const TargetInfo& target, DiagnosticsEngine& diag)
    : target_(target)
    , diagnostics_(diag)
{
}

bool Sema::analyze(TranslationUnit*)
{
    (void)target_;
    (void)diagnostics_;
    return false;
}
bool Sema::analyzeFunction(FunctionDecl*) { return false; }
bool Sema::analyzeStmt(Stmt*, TypeKind, bool&) { return false; }
bool Sema::analyzeExpr(Expr*) { return false; }
bool Sema::lookupVar(const std::string&, TypeKind&) const { return false; }

} // namespace compiler
