/**
 * @file fuzz_lexer_parser.cpp
 * @brief Bounded libFuzzer smoke harness for Lexer, Parser, and ASTVerifier.
 */

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/parse/Parser.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>

/**
 * @brief Execute lexer, parser, and ASTVerifier on arbitrary fuzz input bytes.
 * @param data Pointer to fuzz input buffer.
 * @param size Length of fuzz input buffer in bytes.
 * @return Zero on completion.
 */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 512U) {
        size = 512U;
    }
    const std::string input(reinterpret_cast<const char*>(data), size);
    compiler::diag::SourceManager sm;
    compiler::diag::DiagnosticsEngine diag;
    const uint32_t fileId = sm.addFile("fuzz.cpp", input);
    compiler::lex::Lexer lexer(sm, diag, fileId);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    assert(!tokens.empty());
    assert(tokens.back().kind == compiler::lex::TokenKind::EndOfFile);
    compiler::parse::ASTContext ctx;
    compiler::parse::Parser parser(tokens, ctx, diag);
    compiler::parse::TranslationUnit* tu = parser.parseTranslationUnit();
    if (tu != nullptr && !diag.hasErrors()) {
        const bool verified = compiler::parse::ASTVerifier::verify(tu, diag);
        assert(verified || diag.hasErrors());
    }
    return 0;
}
