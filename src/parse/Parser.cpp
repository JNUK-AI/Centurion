/**
 * @file Parser.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/parse/Parser.hpp"

namespace compiler {

Parser::Parser(const std::vector<Token>& tokens, ASTContext& ctx, DiagnosticsEngine& diag)
    : tokens_(tokens)
    , context_(ctx)
    , diagnostics_(diag)
{
}

TranslationUnit* Parser::parseTranslationUnit()
{
    (void)context_;
    (void)diagnostics_;
    (void)cursor_;
    return nullptr;
}
FunctionDecl* Parser::parseFunctionDecl() { return nullptr; }
bool Parser::parseType(TypeKind&) { return false; }
CompoundStmt* Parser::parseCompoundStmt() { return nullptr; }
Stmt* Parser::parseStatement() { return nullptr; }
Stmt* Parser::parseVarDeclStmt() { return nullptr; }
Expr* Parser::parseExpression() { return nullptr; }
Expr* Parser::parseAssignment() { return nullptr; }
Expr* Parser::parseEquality() { return nullptr; }
Expr* Parser::parseRelational() { return nullptr; }
Expr* Parser::parseBitOr() { return nullptr; }
Expr* Parser::parseBitXor() { return nullptr; }
Expr* Parser::parseBitAnd() { return nullptr; }
Expr* Parser::parseShift() { return nullptr; }
Expr* Parser::parseAdditive() { return nullptr; }
Expr* Parser::parseMultiplicative() { return nullptr; }
Expr* Parser::parseUnary() { return nullptr; }
Expr* Parser::parsePrimary() { return nullptr; }
const Token& Parser::current() const { return tokens_[0]; }
bool Parser::check(TokenKind) const { return false; }
bool Parser::match(TokenKind) { return false; }
bool Parser::expect(TokenKind, const char*) { return false; }
const Token& Parser::advance() { return tokens_[0]; }

} // namespace compiler
