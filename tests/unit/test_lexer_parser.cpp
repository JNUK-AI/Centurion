/**
 * @file test_lexer_parser.cpp
 * @brief TDD unit tests for Lexer, Parser, and ASTVerifier.
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/parse/Parser.hpp"

int main()
{
    {
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("lex.cpp",
            "int add(int a, int b) { // sum\n"
            "  /* block\ncomment */ return a + \\\n"
            "  b + 0x10;\n"
            "}\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(tokens.size() >= 15u);
        COMPILER_EXPECT_TRUE(tokens[0].kind == compiler::TokenKind::KwInt);
        COMPILER_EXPECT_EQ(tokens[1].lexeme, std::string("add"));

        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_EQ(tu->functions.size(), 1u);
        COMPILER_EXPECT_EQ(tu->functions[0]->params.size(), 2u);
    }

    {
        // Verify precedence: 1 + 2 * 3 must parse as Add(1, Mul(2, 3)).
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("prec.cpp", "int main() { return 1 + 2 * 3; }\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_TRUE(compiler::ASTVerifier::verify(tu, diag));
        auto* ret = dynamic_cast<compiler::ReturnStmt*>(tu->functions[0]->body->statements[0]);
        COMPILER_EXPECT_TRUE(ret != nullptr);
        auto* add = dynamic_cast<compiler::BinaryExpr*>(ret->value);
        COMPILER_EXPECT_TRUE(add != nullptr);
        COMPILER_EXPECT_TRUE(add->op == compiler::BinaryOp::Add);
        auto* mul = dynamic_cast<compiler::BinaryExpr*>(add->rhs);
        COMPILER_EXPECT_TRUE(mul != nullptr);
        COMPILER_EXPECT_TRUE(mul->op == compiler::BinaryOp::Mul);
    }

    {
        // Verify extern "C" linkage parsing.
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("extc.cpp", "extern \"C\" long kentry(long a) { return a; }\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_TRUE(compiler::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->functions[0]->linkage == compiler::LinkageKind::ExternC);
    }

    {
        // ASTVerifier must reject malformed AST nodes.
        compiler::ASTContext ctx;
        auto* tu = ctx.create<compiler::TranslationUnit>();
        auto* fn = ctx.create<compiler::FunctionDecl>();
        fn->name = "";
        tu->functions.push_back(fn);
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    return 0;
}
