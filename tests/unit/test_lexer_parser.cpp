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
            "int add(int a, int b) { // sum\r\n"
            "  /* block\ncomment */ return a + \\\r\n"
            "  b + 0x1A + 0XfF;\n"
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
        COMPILER_EXPECT_TRUE(ctx.nodeCount() > 0u);
        COMPILER_EXPECT_EQ(tu->functions.size(), 1u);
        COMPILER_EXPECT_EQ(tu->functions[0]->params.size(), 2u);
    }

    {
        // Lexer error paths: invalid file id, unexpected char, unterminated block comment.
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        compiler::Lexer invalidLexer(sm, diag, 99);
        COMPILER_EXPECT_TRUE(invalidLexer.nextToken().kind == compiler::TokenKind::EndOfFile);

        const uint32_t fid = sm.addFile("badlex.cpp", "int main() { return @ 1; /* open");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        COMPILER_EXPECT_TRUE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(tokens.back().kind == compiler::TokenKind::EndOfFile);
    }

    {
        // Exercise forward declarations, void, bool, uninitialized locals, ExprStmt, and all operators.
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("full.cpp",
            "int helper(int x);\n"
            "void nop() { return; }\n"
            "int main() {\n"
            "  bool b = true;\n"
            "  int u;\n"
            "  u = 4;\n"
            "  nop();\n"
            "  if (b != false) { u = (~u) | (1 ^ 2) & (3 << 1) >> 1; }\n"
            "  if (u <= 0) { return 1; } else if (u >= 10) { return 2; } else { return !b; }\n"
            "}\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->functions[0]->isDeclarationOnly);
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
        // Negative parser syntax checks.
        const char* badInputs[] = {
            "extern \"C++\" int f() { return 0; }\n",
            "unknown f() { return 0; }\n",
            "int () { return 0; }\n",
            "int f(int 123) { return 0; }\n",
            "int f(int a { return 0; }\n",
            "int f() return 0;\n",
            "int f() { int ; }\n",
            "int f() { int x = ; }\n",
            "int f() { return (1 + ); }\n",
            "int f() { if 1) return 0; }\n",
            "int f() { if (1 return 0; }\n",
            "int f() { return 1 }\n",
            "int f() { int a = f(1, ); }\n",
            "int f() { return 1 + ; }\n",
            "int f() { return - ; }\n",
        };
        for (const char* bad : badInputs) {
            compiler::SourceManager sm;
            compiler::DiagnosticsEngine diag;
            const uint32_t fid = sm.addFile("bad.cpp", bad);
            compiler::Lexer lexer(sm, diag, fid);
            auto tokens = lexer.tokenize();
            compiler::ASTContext ctx;
            compiler::Parser parser(tokens, ctx, diag);
            COMPILER_EXPECT_TRUE(parser.parseTranslationUnit() == nullptr);
            COMPILER_EXPECT_TRUE(diag.hasErrors());
        }
    }

    {
        // Exhaustive ASTVerifier negative checks.
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(nullptr, diag));

        compiler::ASTContext ctx;
        auto* tu = ctx.create<compiler::TranslationUnit>();
        auto* fn = ctx.create<compiler::FunctionDecl>();
        fn->name = "";
        tu->functions.push_back(fn);
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        fn->name = "ok";
        fn->params.push_back({ compiler::TypeKind::Void, "p", { } });
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        fn->params[0].type = compiler::TypeKind::Int32;
        fn->isDeclarationOnly = false;
        fn->body = nullptr;
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        auto* block = ctx.create<compiler::CompoundStmt>();
        fn->body = block;
        block->statements.push_back(nullptr);
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        auto* badVar = ctx.create<compiler::VarDeclStmt>();
        badVar->type = compiler::TypeKind::Void;
        badVar->name = "x";
        block->statements[0] = badVar;
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        badVar->type = compiler::TypeKind::Int32;
        auto* badRef = ctx.create<compiler::DeclRefExpr>();
        badRef->name = "";
        badVar->initializer = badRef;
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        auto* badCall = ctx.create<compiler::CallExpr>();
        badCall->callee = "";
        auto* ret = ctx.create<compiler::ReturnStmt>();
        ret->value = badCall;
        block->statements[0] = ret;
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        badCall->callee = "g";
        badCall->args.push_back(nullptr);
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));

        auto* badIf = ctx.create<compiler::IfStmt>();
        auto* lit = ctx.create<compiler::BoolLiteralExpr>();
        badIf->condition = lit;
        badIf->thenBranch = ctx.create<compiler::CompoundStmt>();
        badIf->elseBranch = ctx.create<compiler::ExprStmt>();
        block->statements[0] = badIf;
        COMPILER_EXPECT_FALSE(compiler::ASTVerifier::verify(tu, diag));
    }

    {
        // Unnamed function, constructor, method, lambda, (void), and template parameters.
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const std::string src = "int f(int) { return 0; }\n"
                                "void g(int, char**);\n"
                                "int h(void) { return 7; }\n"
                                "struct S {\n"
                                "  S(const S&) {}\n"
                                "  int m(int, const S&) { return 0; }\n"
                                "};\n"
                                "struct S0 { void f0(this S0 volatile&); };\n"
                                "int fv(int volatile*, int const volatile&);\n"
                                "template <typename, class = int> struct Pair { int v; };\n"
                                "template <typename T, int> struct Tag { T v; };\n"
                                "template <typename = int> int ret_one() { return 1; }\n"
                                "int test_lambda() { auto fn = [](int) { return 1; }; return fn(2); }\n";
        const uint32_t fid = sm.addFile("unnamed.cpp", src);
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->functions.size() >= 4);
        COMPILER_EXPECT_TRUE(tu->functions[0]->params.size() == 1);
        COMPILER_EXPECT_TRUE(tu->functions[1]->params.size() == 2);
        COMPILER_EXPECT_TRUE(tu->functions[2]->params.empty());
    }

    return 0;
}
