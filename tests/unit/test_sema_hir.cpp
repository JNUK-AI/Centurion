/**
 * @file test_sema_hir.cpp
 * @brief TDD unit tests for Sema, ABIInfo, HIRLowerer, and HIRVerifier.
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/hir/HIRVerifier.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/target/TargetInfo.hpp"

namespace {

bool compileToAST(const std::string& code, compiler::ASTContext& ctx, compiler::TranslationUnit*& outTu, compiler::DiagnosticsEngine& diag)
{
    compiler::SourceManager sm;
    const uint32_t fid = sm.addFile("test.cpp", code);
    compiler::Lexer lexer(sm, diag, fid);
    auto tokens = lexer.tokenize();
    compiler::Parser parser(tokens, ctx, diag);
    outTu = parser.parseTranslationUnit();
    return outTu != nullptr && !diag.hasErrors();
}

} // namespace

int main()
{
    const auto target = compiler::TargetInfo::forPosixOSUserspace();

    {
        compiler::ASTContext ctx;
        compiler::DiagnosticsEngine diag;
        compiler::TranslationUnit* tu = nullptr;
        COMPILER_EXPECT_TRUE(compileToAST(
            "int add(int a, int b) { return a + b; }\n"
            "long sum6(long a, long b, long c, long d, long e, long f) { return a + b + c + d + e + f; }\n"
            "extern \"C\" int kentry() { return 7; }\n"
            "int main() { return add(1, 2); }\n",
            ctx, tu, diag));

        compiler::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        COMPILER_EXPECT_FALSE(diag.hasErrors());

        compiler::ABIInfo abi(target);
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[0]), std::string("_Z3addii"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[1]), std::string("_Z4sum6llllll"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[2]), std::string("kentry"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[3]), std::string("main"));
        COMPILER_EXPECT_EQ(compiler::ABIInfo::sysVParamRegisterIndex(0), 0);
        COMPILER_EXPECT_EQ(compiler::ABIInfo::sysVParamRegisterIndex(5), 5);
        COMPILER_EXPECT_EQ(compiler::ABIInfo::sysVParamRegisterIndex(6), -1);

        auto hir = compiler::HIRLowerer::lower(*tu, abi);
        COMPILER_EXPECT_TRUE(compiler::HIRVerifier::verify(hir, diag));
        COMPILER_EXPECT_EQ(hir.functions.size(), 4u);
    }

    {
        // Reject undeclared identifier.
        compiler::ASTContext ctx;
        compiler::DiagnosticsEngine diag;
        compiler::TranslationUnit* tu = nullptr;
        COMPILER_EXPECT_TRUE(compileToAST("int main() { return missing_var; }\n", ctx, tu, diag));
        compiler::Sema sema(target, diag);
        COMPILER_EXPECT_FALSE(sema.analyze(tu));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // Reject wrong call arity.
        compiler::ASTContext ctx;
        compiler::DiagnosticsEngine diag;
        compiler::TranslationUnit* tu = nullptr;
        COMPILER_EXPECT_TRUE(compileToAST(
            "int add(int a, int b) { return a + b; }\n"
            "int main() { return add(1); }\n",
            ctx, tu, diag));
        compiler::Sema sema(target, diag);
        COMPILER_EXPECT_FALSE(sema.analyze(tu));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // Reject missing return in non-void function.
        compiler::ASTContext ctx;
        compiler::DiagnosticsEngine diag;
        compiler::TranslationUnit* tu = nullptr;
        COMPILER_EXPECT_TRUE(compileToAST(
            "int f(bool c) { if (c) { return 1; } }\n",
            ctx, tu, diag));
        compiler::Sema sema(target, diag);
        COMPILER_EXPECT_FALSE(sema.analyze(tu));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // HIRVerifier must reject empty function symbol names.
        compiler::HIRModule bad;
        compiler::HIRFunction fn;
        fn.symbolName = "";
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::HIRVerifier::verify(bad, diag));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    return 0;
}
