/**
 * @file Lexer.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/lex/Lexer.hpp"

namespace compiler {

Lexer::Lexer(const SourceManager& sm, DiagnosticsEngine& diag, uint32_t fid)
    : sourceManager_(sm)
    , diagnostics_(diag)
    , fileId_(fid)
{
}

std::vector<Token> Lexer::tokenize()
{
    (void)sourceManager_;
    (void)diagnostics_;
    (void)fileId_;
    (void)cursor_;
    return { Token { } };
}
Token Lexer::nextToken() { return Token { }; }
void Lexer::skipWhitespaceAndComments() { }
char Lexer::peek(size_t) const { return '\0'; }
char Lexer::advance() { return '\0'; }
SourceLocation Lexer::locationAt(size_t) const { return SourceLocation { }; }

} // namespace compiler
