/**
 * @file test_sema_hir.cpp
 * @brief TDD unit tests for Sema, ABIInfo, HIRLowerer, and HIRVerifier.
 * @verifies REQ-ARCH-HIR-01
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

bool compileToAST(const std::string& code, compiler::parse::ASTContext& ctx, compiler::parse::TranslationUnit*& outTu,
    compiler::diag::DiagnosticsEngine& diag)
{
    compiler::diag::SourceManager sm;
    const uint32_t fid = sm.addFile("test.cpp", code);
    compiler::lex::Lexer lexer(sm, diag, fid);
    auto tokens = lexer.tokenize();
    compiler::parse::Parser parser(tokens, ctx, diag);
    outTu = parser.parseTranslationUnit();
    return outTu != nullptr && !diag.hasErrors();
}

} // namespace

int main()
{
    const auto target = compiler::target::TargetInfo::forVictoriosUserspace();

    {
        compiler::parse::ASTContext ctx;
        compiler::diag::DiagnosticsEngine diag;
        compiler::parse::TranslationUnit* tu = nullptr;
        COMPILER_EXPECT_TRUE(
            compileToAST("int add(int a, int b);\n"
                         "int add(int a, int b) { return a + b; }\n"
                         "long sum6(long a, long b, long c, long d, long e, long f) { return a + b + c + d + e + f; }\n"
                         "extern \"C\" int kentry() { return 7; }\n"
                         "void ping(bool flag) { if (flag) { return; } }\n"
                         "int empty0() { return 1; }\n"
                         "int main() { ping(true); int x = empty0(); x = x + 1; }\n",
                ctx, tu, diag));

        compiler::sema::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        COMPILER_EXPECT_FALSE(diag.hasErrors());

        compiler::hir::ABIInfo abi(target);
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(compiler::parse::TypeKind::Void).sizeBytes, 0u);
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(compiler::parse::TypeKind::Bool).sizeBytes, 1u);
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(compiler::parse::TypeKind::Int32).sizeBytes, 4u);
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(compiler::parse::TypeKind::Int64).sizeBytes, 8u);
        COMPILER_EXPECT_TRUE(
            abi.classifySysVArg(compiler::parse::TypeKind::Void) == compiler::hir::SysVArgClass::NoClass);
        COMPILER_EXPECT_TRUE(
            abi.classifySysVArg(compiler::parse::TypeKind::Int64) == compiler::hir::SysVArgClass::Integer);

        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[0]), std::string("_Z3addii"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[2]), std::string("_Z4sum6llllll"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[3]), std::string("kentry"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[4]), std::string("_Z4pingb"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[5]), std::string("_Z6empty0v"));
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*tu->functions[6]), std::string("main"));
        COMPILER_EXPECT_EQ(compiler::hir::ABIInfo::sysVParamRegisterIndex(0), 0);
        COMPILER_EXPECT_EQ(compiler::hir::ABIInfo::sysVParamRegisterIndex(5), 5);
        COMPILER_EXPECT_EQ(compiler::hir::ABIInfo::sysVParamRegisterIndex(6), -1);

        auto hir = compiler::hir::HIRLowerer::lower(*tu, abi);
        COMPILER_EXPECT_TRUE(compiler::hir::HIRVerifier::verify(hir, diag));
        COMPILER_EXPECT_EQ(hir.functions.size(), 7u);
    }

    {
        // Negative Sema checks.
        const char* badPrograms[] = {
            "int main() { return missing_var; }\n",
            "int add(int a, int b) { return a + b; }\nint main() { return add(1); }\n",
            "int f(bool c) { if (c) { return 1; } }\n",
            "int f() { return 1; }\nint f() { return 2; }\n",
            "int f(int a);\nlong f(int a) { return 1; }\n",
            "int f(int a, int a) { return a; }\n",
            "int f() { int a = 1; int a = 2; return a; }\n",
            "void f() { return 1; }\n",
            "int f() { return; }\n",
            "int main() { return nope(); }\n",
            "int main() { 1 = 2; return 0; }\n",
            "void v() {}\nint main() { int x = v(); return 0; }\n",
            "void v() {}\nint main() { if (v()) { return 1; } return 0; }\n",
            "void v() {}\nint main() { return -v(); }\n",
            "void v() {}\nint main() { return 1 + v(); }\n",
            "void v() {}\nint f(int a) { return a; }\nint main() { return f(v()); }\n",
            "void v() {}\nint main() { int a = 1; a = v(); return a; }\n",
        };
        for (const char* prog : badPrograms) {
            compiler::parse::ASTContext ctx;
            compiler::diag::DiagnosticsEngine diag;
            compiler::parse::TranslationUnit* tu = nullptr;
            COMPILER_EXPECT_TRUE(compileToAST(prog, ctx, tu, diag));
            compiler::sema::Sema sema(target, diag);
            COMPILER_EXPECT_FALSE(sema.analyze(tu));
            COMPILER_EXPECT_TRUE(diag.hasErrors());
        }
        compiler::diag::DiagnosticsEngine diag;
        compiler::sema::Sema sema(target, diag);
        COMPILER_EXPECT_FALSE(sema.analyze(nullptr));
    }

    {
        // Exhaustive HIRVerifier negative checks.
        compiler::diag::DiagnosticsEngine diag;
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName = "";
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName = "f";
            fn.paramTypes = { compiler::parse::TypeKind::Int32 };
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName = "f";
            fn.body.push_back(nullptr);
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName = "f";
            fn.returnType = compiler::parse::TypeKind::Void;
            auto ret      = std::make_unique<compiler::hir::HIRReturnStmt>();
            ret->value    = std::make_unique<compiler::hir::HIRIntConst>();
            fn.body.push_back(std::move(ret));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName = "f";
            fn.returnType = compiler::parse::TypeKind::Int32;
            fn.body.push_back(std::make_unique<compiler::hir::HIRReturnStmt>());
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName   = "f";
            fn.returnType   = compiler::parse::TypeKind::Int32;
            auto ret        = std::make_unique<compiler::hir::HIRReturnStmt>();
            auto ref        = std::make_unique<compiler::hir::HIRLocalRef>();
            ref->localIndex = 99;
            ret->value      = std::move(ref);
            fn.body.push_back(std::move(ret));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName  = "f";
            auto vd        = std::make_unique<compiler::hir::HIRVarDeclStmt>();
            vd->localIndex = 5;
            fn.body.push_back(std::move(vd));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName      = "f";
            auto es            = std::make_unique<compiler::hir::HIRExprStmt>();
            auto call          = std::make_unique<compiler::hir::HIRCallExpr>();
            call->calleeSymbol = "";
            es->expr           = std::move(call);
            fn.body.push_back(std::move(es));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
        {
            compiler::hir::HIRModule bad;
            compiler::hir::HIRFunction fn;
            fn.symbolName      = "f";
            auto es            = std::make_unique<compiler::hir::HIRExprStmt>();
            auto assign        = std::make_unique<compiler::hir::HIRAssignExpr>();
            assign->localIndex = 3;
            assign->value      = std::make_unique<compiler::hir::HIRIntConst>();
            es->expr           = std::move(assign);
            fn.body.push_back(std::move(es));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(bad, diag));
        }
    }

    {
        // Deleted function, overload, method, and constructor rejection + statement attributes.
        const char* badDeleted[] = {
            "void nope(int) = delete;\nint main() { nope(1); return 0; }\n",
            "void f(int) = delete;\nint f(long x) { return static_cast<int>(x); }\nint main() { f(1); return 0; }\n",
            "struct M { void kill(int) = delete; };\nint main() { M m; m.kill(1); return 0; }\n",
            "struct C { C(int) = delete; };\nint main() { C c(1); return 0; }\n",
        };
        for (const char* src : badDeleted) {
            compiler::parse::ASTContext ctx;
            compiler::diag::DiagnosticsEngine diag;
            compiler::parse::TranslationUnit* tu = nullptr;
            COMPILER_EXPECT_TRUE(compileToAST(src, ctx, tu, diag));
            compiler::sema::Sema sema(target, diag);
            COMPILER_EXPECT_FALSE(sema.analyze(tu));
            COMPILER_EXPECT_TRUE(diag.hasErrors());
            COMPILER_EXPECT_TRUE(diag.diagnostics().back().id == compiler::diag::DiagnosticId::DeletedFunctionCall);
        }

        compiler::parse::ASTContext ctx;
        compiler::diag::DiagnosticsEngine diag;
        compiler::parse::TranslationUnit* tu = nullptr;
        COMPILER_EXPECT_TRUE(compileToAST("int f(int) = delete;\n"
                                          "int f(long x) { return static_cast<int>(x); }\n"
                                          "[[nodiscard]] int ok(int x) {\n"
                                          "  [[assume(x > 0)]];\n"
                                          "  [[likely]] if (x > 0) { return f(1L) + x; }\n"
                                          "  return 0;\n"
                                          "}\n"
                                          "int main() { return ok(4); }\n",
            ctx, tu, diag));
        compiler::sema::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        compiler::hir::ABIInfo abi(target);
        const compiler::hir::HIRModule mod = compiler::hir::HIRLowerer::lower(*tu, abi);
        COMPILER_EXPECT_TRUE(compiler::hir::HIRVerifier::verify(mod, diag));
    }

    {
        // Variadic class/alias/variable templates, sizeof...(Args), recursive variadic functions, and pack expansion.
        compiler::parse::ASTContext ctx;
        compiler::diag::DiagnosticsEngine diag;
        compiler::parse::TranslationUnit* tu = nullptr;
        const std::string src
            = "template <typename...> using void_t = void;\n"
              "template <typename... Args> struct Count;\n"
              "template <> struct Count<> { static constexpr int value = 0; };\n"
              "template <typename Head, typename... Tail>\n"
              "struct Count<Head, Tail...> { static constexpr int value = 1 + Count<Tail...>::value; };\n"
              "template <typename... Args> inline constexpr int pack_count_v = static_cast<int>(sizeof...(Args));\n"
              "static_assert(Count<>::value == 0, \"empty count\");\n"
              "static_assert(Count<int>::value == 1, \"one count\");\n"
              "static_assert(Count<int, long, double>::value == 3, \"three count\");\n"
              "static_assert(pack_count_v<> == 0, \"var tmpl 0\");\n"
              "static_assert(pack_count_v<int, long> == 2, \"var tmpl 2\");\n"
              "template <typename... Args>\n"
              "constexpr int fn_count(Args... args) { return static_cast<int>(sizeof...(args)); }\n"
              "static_assert(fn_count() == 0, \"fn_count 0\");\n"
              "static_assert(fn_count(1, 2, 3) == 3, \"fn_count 3\");\n"
              "constexpr int csum() { return 0; }\n"
              "template <typename T, typename... Rest>\n"
              "constexpr int csum(T first, Rest... rest) { return first + csum(rest...); }\n"
              "static_assert(csum(1, 2, 3, 4) == 10, \"constexpr csum\");\n"
              "int add3(int a, int b, int c) { return a + b + c; }\n"
              "template <typename... Args>\n"
              "int forward_inc(Args... args) { return add3((args + 1)...); }\n"
              "int sum() { return 0; }\n"
              "template <typename T, typename... Rest>\n"
              "int sum(T first, Rest... rest) { return first + sum(rest...); }\n"
              "int main() {\n"
              "  void_t<int, double>* p = nullptr;\n"
              "  (void)p;\n"
              "  return sum() + sum(7) + sum(10, 20, 30) + forward_inc(1, 2, 3) + fn_count();\n"
              "}\n";
        COMPILER_EXPECT_TRUE(compileToAST(src, ctx, tu, diag));
        compiler::sema::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        compiler::hir::ABIInfo abi(target);
        const compiler::hir::HIRModule mod = compiler::hir::HIRLowerer::lower(*tu, abi);
        COMPILER_EXPECT_TRUE(compiler::hir::HIRVerifier::verify(mod, diag));
    }

    {
        // Negative C++23 checks: identical partial spec, unrelated template struct ptr init, unspecialized template
        // var.
        const char* badCases[] = {
            "template <typename T, typename... Ts> struct X1;\n"
            "template <typename T, typename... Ts> struct X1<T, Ts...> {};\n",
            "template <typename... Ts> struct Tuple;\n"
            "Tuple<int, char>* t2a;\n"
            "Tuple<int, double>* t2b = t2a;\n",
            "template <typename T> struct Box { T v; };\n"
            "int main() { Box b; return 0; }\n",
        };
        for (const char* src : badCases) {
            compiler::parse::ASTContext ctx;
            compiler::diag::DiagnosticsEngine diag;
            compiler::parse::TranslationUnit* tu = nullptr;
            COMPILER_EXPECT_TRUE(compileToAST(src, ctx, tu, diag));
            compiler::sema::Sema sema(target, diag);
            COMPILER_EXPECT_FALSE(sema.analyze(tu));
            COMPILER_EXPECT_TRUE(diag.hasErrors());
        }
    }

    return 0;
}
