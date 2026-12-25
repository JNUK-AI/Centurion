/**
 * @file test_lexer_parser.cpp
 * @brief TDD unit tests for Lexer, Parser, and ASTVerifier.
 * @verifies REQ-CPP23-5-01
 * @verifies REQ-CPP23-5-02
 * @verifies REQ-ARCH-AST-01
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
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("lex.cpp",
            "int add(int a, int b) { // sum\r\n"
            "  /* block\ncomment */ return a + \\\r\n"
            "  b + 0x1A + 0XfF;\n"
            "}\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(tokens.size() >= 15u);
        COMPILER_EXPECT_TRUE(tokens[0].kind == compiler::lex::TokenKind::KwInt);
        COMPILER_EXPECT_EQ(tokens[1].lexeme, std::string("add"));

        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(ctx.nodeCount() > 0u);
        COMPILER_EXPECT_EQ(tu->functions.size(), 1u);
        COMPILER_EXPECT_EQ(tu->functions[0]->params.size(), 2u);
    }

    {
        // Lexer error paths: invalid file id, unexpected char, unterminated block comment.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        compiler::lex::Lexer invalidLexer(sm, diag, 99);
        COMPILER_EXPECT_TRUE(invalidLexer.nextToken().kind == compiler::lex::TokenKind::EndOfFile);

        const uint32_t fid = sm.addFile("badlex.cpp", "int main() { return @ 1; /* open");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        COMPILER_EXPECT_TRUE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(tokens.back().kind == compiler::lex::TokenKind::EndOfFile);
    }

    {
        // Exercise forward declarations, void, bool, uninitialized locals, ExprStmt, and all operators.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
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
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->functions[0]->isDeclarationOnly);
    }

    {
        // Verify precedence: 1 + 2 * 3 must parse as Add(1, Mul(2, 3)).
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("prec.cpp", "int main() { return 1 + 2 * 3; }\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        auto* ret = dynamic_cast<compiler::parse::ReturnStmt*>(tu->functions[0]->body->statements[0]);
        COMPILER_EXPECT_TRUE(ret != nullptr);
        auto* add = dynamic_cast<compiler::parse::BinaryExpr*>(ret->value);
        COMPILER_EXPECT_TRUE(add != nullptr);
        COMPILER_EXPECT_TRUE(add->op == compiler::parse::BinaryOp::Add);
        auto* mul = dynamic_cast<compiler::parse::BinaryExpr*>(add->rhs);
        COMPILER_EXPECT_TRUE(mul != nullptr);
        COMPILER_EXPECT_TRUE(mul->op == compiler::parse::BinaryOp::Mul);
    }

    {
        // Verify extern "C" linkage parsing.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("extc.cpp", "extern \"C\" long kentry(long a) { return a; }\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->functions[0]->linkage == compiler::parse::LinkageKind::ExternC);
    }

    {
        // Negative parser syntax checks.
        const char* badInputs[] = {
            "extern \"Rust\" int f() { return 0; }\n",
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
            compiler::diag::SourceManager sm;
            compiler::diag::DiagnosticsEngine diag;
            const uint32_t fid = sm.addFile("bad.cpp", bad);
            compiler::lex::Lexer lexer(sm, diag, fid);
            auto tokens = lexer.tokenize();
            compiler::parse::ASTContext ctx;
            compiler::parse::Parser parser(tokens, ctx, diag);
            COMPILER_EXPECT_TRUE(parser.parseTranslationUnit() == nullptr);
            COMPILER_EXPECT_TRUE(diag.hasErrors());
        }
    }

    {
        // Exhaustive ASTVerifier negative checks.
        compiler::diag::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(nullptr, diag));

        compiler::parse::ASTContext ctx;
        auto* tu = ctx.create<compiler::parse::TranslationUnit>();
        auto* fn = ctx.create<compiler::parse::FunctionDecl>();
        fn->name = "";
        tu->functions.push_back(fn);
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        fn->name = "ok";
        fn->params.push_back({ compiler::parse::TypeKind::Void, "p", {} });
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        fn->params[0].type    = compiler::parse::TypeKind::Int32;
        fn->isDeclarationOnly = false;
        fn->body              = nullptr;
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        auto* block = ctx.create<compiler::parse::CompoundStmt>();
        fn->body    = block;
        block->statements.push_back(nullptr);
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        auto* badVar         = ctx.create<compiler::parse::VarDeclStmt>();
        badVar->type         = compiler::parse::TypeKind::Void;
        badVar->name         = "x";
        block->statements[0] = badVar;
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        badVar->type        = compiler::parse::TypeKind::Int32;
        auto* badRef        = ctx.create<compiler::parse::DeclRefExpr>();
        badRef->name        = "";
        badVar->initializer = badRef;
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        auto* badCall        = ctx.create<compiler::parse::CallExpr>();
        badCall->callee      = "";
        auto* ret            = ctx.create<compiler::parse::ReturnStmt>();
        ret->value           = badCall;
        block->statements[0] = ret;
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        badCall->callee = "g";
        badCall->args.push_back(nullptr);
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));

        auto* badIf          = ctx.create<compiler::parse::IfStmt>();
        auto* lit            = ctx.create<compiler::parse::BoolLiteralExpr>();
        badIf->condition     = lit;
        badIf->thenBranch    = ctx.create<compiler::parse::CompoundStmt>();
        badIf->elseBranch    = ctx.create<compiler::parse::ExprStmt>();
        block->statements[0] = badIf;
        COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(tu, diag));
    }

    {
        // Unnamed function, constructor, method, lambda, (void), and template parameters.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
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
        const uint32_t fid    = sm.addFile("unnamed.cpp", src);
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->functions.size() >= 4);
        COMPILER_EXPECT_TRUE(tu->functions[0]->params.size() == 1);
        COMPILER_EXPECT_TRUE(tu->functions[1]->params.size() == 2);
        COMPILER_EXPECT_TRUE(tu->functions[2]->params.empty());
    }

    {
        // Declaration-only ctors, = delete / = default, and C++23 statement/function attributes.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const std::string src = "struct D {\n"
                                "  D(const D&);\n"
                                "  D(D&&) = delete;\n"
                                "  constexpr D(int) = default;\n"
                                "  ~D() = delete;\n"
                                "  operator bool() const = delete;\n"
                                "  void m(int) = delete;\n"
                                "};\n"
                                "void free_del(int) = delete;\n"
                                "[[nodiscard]] int attr_fn(int x) {\n"
                                "  [[assume(x > 0 && x < 100)]];\n"
                                "  [[maybe_unused]] int y = x;\n"
                                "  [[likely]] if (y > 0) {\n"
                                "    return y;\n"
                                "  }\n"
                                "  return 0;\n"
                                "}\n";
        const uint32_t fid    = sm.addFile("item2.cpp", src);
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_EQ(tu->structs.size(), 1u);
        COMPILER_EXPECT_EQ(tu->structs[0]->methods.size(), 6u);
        COMPILER_EXPECT_TRUE(tu->structs[0]->methods[0]->isDeclarationOnly);
        COMPILER_EXPECT_FALSE(tu->structs[0]->methods[0]->isDeleted);
        COMPILER_EXPECT_TRUE(tu->structs[0]->methods[1]->isDeleted);
        COMPILER_EXPECT_TRUE(tu->structs[0]->methods[2]->isDefaulted);
        COMPILER_EXPECT_TRUE(tu->structs[0]->methods[3]->isDeleted);
        COMPILER_EXPECT_TRUE(tu->structs[0]->methods[4]->isDeleted);
        COMPILER_EXPECT_TRUE(tu->structs[0]->methods[5]->isDeleted);
        COMPILER_EXPECT_EQ(tu->functions.size(), 2u);
        COMPILER_EXPECT_TRUE(tu->functions[0]->isDeleted);
        COMPILER_EXPECT_FALSE(tu->functions[1]->isDeleted);
    }

    {
        // Lexing '...' as TokenKind::Ellipsis and preserving '.' / '..'.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("ellipsis_lex.cpp", "a.b a..b ...");
        compiler::lex::Lexer lexer(sm, diag, fid);
        const auto tokens = lexer.tokenize();
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(tokens.size() >= 8u);
        COMPILER_EXPECT_TRUE(tokens[1].kind == compiler::lex::TokenKind::Dot);
        COMPILER_EXPECT_TRUE(tokens[4].kind == compiler::lex::TokenKind::Dot);
        COMPILER_EXPECT_TRUE(tokens[5].kind == compiler::lex::TokenKind::Dot);
        COMPILER_EXPECT_TRUE(tokens[7].kind == compiler::lex::TokenKind::Ellipsis);
        COMPILER_EXPECT_EQ(tokens[7].lexeme, std::string("..."));
    }

    {
        // Parsing variadic template parameter packs, pack expansions, sizeof..., catch(...), and empty <>.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const std::string src = "template <typename... Args>\n"
                                "struct Tuple {};\n"
                                "template <typename...>\n"
                                "using void_t = void;\n"
                                "template <typename T, typename... Rest>\n"
                                "struct List {};\n"
                                "template <typename T, typename... Rest>\n"
                                "struct List<T, Rest...> {};\n"
                                "template <int... Ns>\n"
                                "struct IntSeq {};\n"
                                "template <typename... Args>\n"
                                "int count(Args&&... args) {\n"
                                "  return static_cast<int>(sizeof...(Args));\n"
                                "}\n"
                                "template <typename T, typename... Rest>\n"
                                "int sum(T first, Rest... rest) {\n"
                                "  return first + sum(rest...);\n"
                                "}\n"
                                "struct Box {\n"
                                "  template <typename... Ts>\n"
                                "  Box(Ts&&... xs) {}\n"
                                "};\n"
                                "int test_calls() {\n"
                                "  Tuple<> t;\n"
                                "  try { throw 1; } catch (...) { }\n"
                                "  return count<>();\n"
                                "}\n";
        const uint32_t fid    = sm.addFile("item3_variadic.cpp", src);
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_EQ(tu->templates.size(), 8u);
        COMPILER_EXPECT_TRUE(tu->templates[0]->params[0].isParameterPack);
        COMPILER_EXPECT_TRUE(tu->templates[1]->params[0].isParameterPack);
        COMPILER_EXPECT_FALSE(tu->templates[3]->params[0].isParameterPack);
        COMPILER_EXPECT_TRUE(tu->templates[3]->params[1].isParameterPack);
        COMPILER_EXPECT_EQ(tu->templates[3]->specializationArgs.size(), 2u);
        COMPILER_EXPECT_TRUE(tu->templates[3]->specializationArgs[1].isPackExpansion);
        COMPILER_EXPECT_TRUE(tu->templates[4]->params[0].isParameterPack);
        COMPILER_EXPECT_TRUE(tu->templates[5]->templatedFunction->params[0].isPackExpansion);
        COMPILER_EXPECT_TRUE(tu->templates[6]->templatedFunction->params[1].isPackExpansion);
        COMPILER_EXPECT_TRUE(tu->templates[7]->templatedFunction->isConstructor);
        COMPILER_EXPECT_TRUE(tu->templates[7]->templatedFunction->params[0].isPackExpansion);
        COMPILER_EXPECT_EQ(tu->structs.size(), 1u);
        COMPILER_EXPECT_EQ(tu->functions.size(), 1u);
        auto* retCount = dynamic_cast<const compiler::parse::ReturnStmt*>(
            tu->templates[5]->templatedFunction->body->statements[0]);
        COMPILER_EXPECT_TRUE(retCount != nullptr);
        auto* szCast = dynamic_cast<const compiler::parse::CastExpr*>(retCount->value);
        COMPILER_EXPECT_TRUE(szCast != nullptr);
        auto* szPack = dynamic_cast<const compiler::parse::SizeofExpr*>(szCast->expr);
        COMPILER_EXPECT_TRUE(szPack != nullptr);
        COMPILER_EXPECT_TRUE(szPack->isPackSize);
        COMPILER_EXPECT_EQ(szPack->packName, std::string("Args"));
    }

    {
        // Reject pack expansion on [[assume(...)]] attribute.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid
            = sm.addFile("assume_pack_err.cpp", "template <int... args> void f() { [[assume((args > 0))...]]; }\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu == nullptr);
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // Stage 2 M2.1: C++23 keywords, operators (<=>, .*, ->*), alternative tokens, and digraphs.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("cpp23_tokens.cpp",
            "union protected friend mutable explicit constinit thread_local alignas "
            "char8_t char16_t char32_t wchar_t "
            "<=> .* ->* "
            "and or not bitand bitor xor compl and_eq or_eq xor_eq not_eq "
            "<: :> <% %> std::vector<::Foo>\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(tokens[0].kind == compiler::lex::TokenKind::KwUnion);
        COMPILER_EXPECT_TRUE(tokens[1].kind == compiler::lex::TokenKind::KwProtected);
        COMPILER_EXPECT_TRUE(tokens[2].kind == compiler::lex::TokenKind::KwFriend);
        COMPILER_EXPECT_TRUE(tokens[3].kind == compiler::lex::TokenKind::KwMutable);
        COMPILER_EXPECT_TRUE(tokens[4].kind == compiler::lex::TokenKind::KwExplicit);
        COMPILER_EXPECT_TRUE(tokens[5].kind == compiler::lex::TokenKind::KwConstinit);
        COMPILER_EXPECT_TRUE(tokens[6].kind == compiler::lex::TokenKind::KwThreadLocal);
        COMPILER_EXPECT_TRUE(tokens[7].kind == compiler::lex::TokenKind::KwAlignas);
        COMPILER_EXPECT_TRUE(tokens[8].kind == compiler::lex::TokenKind::KwChar8);
        COMPILER_EXPECT_TRUE(tokens[9].kind == compiler::lex::TokenKind::KwChar16);
        COMPILER_EXPECT_TRUE(tokens[10].kind == compiler::lex::TokenKind::KwChar32);
        COMPILER_EXPECT_TRUE(tokens[11].kind == compiler::lex::TokenKind::KwWchar);
        COMPILER_EXPECT_TRUE(tokens[12].kind == compiler::lex::TokenKind::Spaceship);
        COMPILER_EXPECT_TRUE(tokens[13].kind == compiler::lex::TokenKind::DotStar);
        COMPILER_EXPECT_TRUE(tokens[14].kind == compiler::lex::TokenKind::ArrowStar);
        COMPILER_EXPECT_TRUE(tokens[15].kind == compiler::lex::TokenKind::AmpAmp);
        COMPILER_EXPECT_TRUE(tokens[16].kind == compiler::lex::TokenKind::PipePipe);
        COMPILER_EXPECT_TRUE(tokens[17].kind == compiler::lex::TokenKind::Bang);
        COMPILER_EXPECT_TRUE(tokens[18].kind == compiler::lex::TokenKind::Amp);
        COMPILER_EXPECT_TRUE(tokens[19].kind == compiler::lex::TokenKind::Pipe);
        COMPILER_EXPECT_TRUE(tokens[20].kind == compiler::lex::TokenKind::Caret);
        COMPILER_EXPECT_TRUE(tokens[21].kind == compiler::lex::TokenKind::Tilde);
        COMPILER_EXPECT_TRUE(tokens[22].kind == compiler::lex::TokenKind::AmpEqual);
        COMPILER_EXPECT_TRUE(tokens[23].kind == compiler::lex::TokenKind::PipeEqual);
        COMPILER_EXPECT_TRUE(tokens[24].kind == compiler::lex::TokenKind::CaretEqual);
        COMPILER_EXPECT_TRUE(tokens[25].kind == compiler::lex::TokenKind::BangEqual);
        COMPILER_EXPECT_TRUE(tokens[26].kind == compiler::lex::TokenKind::LBracket);
        COMPILER_EXPECT_TRUE(tokens[27].kind == compiler::lex::TokenKind::RBracket);
        COMPILER_EXPECT_TRUE(tokens[28].kind == compiler::lex::TokenKind::LBrace);
        COMPILER_EXPECT_TRUE(tokens[29].kind == compiler::lex::TokenKind::RBrace);
        // std :: vector < :: Foo > (<:: maximal-munch exception -> Less then ColonColon)
        COMPILER_EXPECT_TRUE(tokens[33].kind == compiler::lex::TokenKind::Less);
        COMPILER_EXPECT_TRUE(tokens[34].kind == compiler::lex::TokenKind::ColonColon);
    }

    {
        // Stage 2 M2.1: Octal, hex floats, digit separators, z/uz suffixes, and UDL suffixes.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile(
            "cpp23_num.cpp", "0755 0x1.8p+2 0x1p-1f 0xAp0L 1'000'000 42z 42uz 42zu 10_km 3.5_rad \"hi\"_sv 'a'_c\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_EQ(tokens[0].intValue, 493);
        COMPILER_EXPECT_TRUE(tokens[1].kind == compiler::lex::TokenKind::FloatLiteral);
        COMPILER_EXPECT_TRUE(tokens[1].floatValue > 5.9 && tokens[1].floatValue < 6.1);
        COMPILER_EXPECT_TRUE(tokens[2].kind == compiler::lex::TokenKind::FloatLiteral);
        COMPILER_EXPECT_TRUE(tokens[2].isFloat32);
        COMPILER_EXPECT_TRUE(tokens[3].kind == compiler::lex::TokenKind::FloatLiteral);
        COMPILER_EXPECT_TRUE(tokens[3].isLongDouble);
        COMPILER_EXPECT_EQ(tokens[4].intValue, 1000000);
        COMPILER_EXPECT_TRUE(tokens[5].isSizeSuffix);
        COMPILER_EXPECT_FALSE(tokens[5].isUnsigned);
        COMPILER_EXPECT_TRUE(tokens[6].isSizeSuffix);
        COMPILER_EXPECT_TRUE(tokens[6].isUnsigned);
        COMPILER_EXPECT_TRUE(tokens[7].isSizeSuffix);
        COMPILER_EXPECT_TRUE(tokens[7].isUnsigned);
        COMPILER_EXPECT_EQ(tokens[8].intValue, 10);
        COMPILER_EXPECT_EQ(tokens[8].udlSuffix, std::string("_km"));
        COMPILER_EXPECT_TRUE(tokens[9].kind == compiler::lex::TokenKind::FloatLiteral);
        COMPILER_EXPECT_EQ(tokens[9].udlSuffix, std::string("_rad"));
        COMPILER_EXPECT_TRUE(tokens[10].kind == compiler::lex::TokenKind::StringLiteral);
        COMPILER_EXPECT_EQ(tokens[10].lexeme, std::string("hi"));
        COMPILER_EXPECT_EQ(tokens[10].udlSuffix, std::string("_sv"));
        COMPILER_EXPECT_TRUE(tokens[11].kind == compiler::lex::TokenKind::CharLiteral);
        COMPILER_EXPECT_EQ(tokens[11].intValue, static_cast<int64_t>('a'));
        COMPILER_EXPECT_EQ(tokens[11].udlSuffix, std::string("_c"));
    }

    {
        // Stage 2 M2.1: Encoded/raw strings, escapes, raw backslash-newline preservation, and UTF-8 identifiers.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("cpp23_str_utf8.cpp",
            "u8\"hi\" u\"hi\" U\"hi\" L\"hi\" "
            "R\"(a\\nb)\" R\"del(line1\\\nline2)del\" u8R\"(raw)\" "
            "\"\\x41\\x{42}\\u0043\\u{44}\\N{LATIN CAPITAL LETTER E}\" "
            "caf\\u00E9 \xC3\xA9var\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(tokens[0].encoding == compiler::lex::LiteralEncoding::Utf8);
        COMPILER_EXPECT_TRUE(tokens[1].encoding == compiler::lex::LiteralEncoding::Utf16);
        COMPILER_EXPECT_TRUE(tokens[2].encoding == compiler::lex::LiteralEncoding::Utf32);
        COMPILER_EXPECT_TRUE(tokens[3].encoding == compiler::lex::LiteralEncoding::Wide);
        COMPILER_EXPECT_EQ(tokens[4].lexeme, std::string("a\\nb"));
        COMPILER_EXPECT_EQ(tokens[5].lexeme, std::string("line1\\\nline2"));
        COMPILER_EXPECT_TRUE(tokens[6].encoding == compiler::lex::LiteralEncoding::Utf8);
        COMPILER_EXPECT_EQ(tokens[6].lexeme, std::string("raw"));
        COMPILER_EXPECT_EQ(tokens[7].lexeme, std::string("ABCDE"));
        COMPILER_EXPECT_TRUE(tokens[8].kind == compiler::lex::TokenKind::Identifier);
        COMPILER_EXPECT_TRUE(tokens[9].kind == compiler::lex::TokenKind::Identifier);

        compiler::diag::DiagnosticsEngine badDiag;
        const uint32_t badFid = sm.addFile("bad_utf8.cpp", "int \x80x = 1;\n");
        compiler::lex::Lexer badLexer(sm, badDiag, badFid);
        (void)badLexer.tokenize();
        COMPILER_EXPECT_TRUE(badDiag.hasErrors());
        COMPILER_EXPECT_TRUE(badDiag.diagnostics()[0].id == compiler::diag::DiagnosticId::UnexpectedCharacter);
    }

    {
        // [ISO/IEC 14882:2024 §5.13.8] Parser rewrites UDL literals to operator"" calls (Sema rejects unresolved ones).
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine badUdlDiag;
        const uint32_t badUdlFid = sm.addFile("bad_udl.cpp", "int x = 123_x;\n");
        compiler::lex::Lexer badUdlLexer(sm, badUdlDiag, badUdlFid);
        auto badUdlTokens = badUdlLexer.tokenize();
        compiler::parse::ASTContext badUdlCtx;
        compiler::parse::Parser badUdlParser(badUdlTokens, badUdlCtx, badUdlDiag);
        auto* badUdlTu = badUdlParser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(badUdlTu != nullptr);
        COMPILER_EXPECT_FALSE(badUdlDiag.hasErrors());
        COMPILER_EXPECT_EQ(badUdlTu->globals.size(), 1u);
        auto* udlCall = dynamic_cast<compiler::parse::CallExpr*>(badUdlTu->globals[0]->initializer);
        COMPILER_EXPECT_TRUE(udlCall != nullptr);
        COMPILER_EXPECT_EQ(udlCall->callee, std::string("operator\"\"_x"));

        compiler::diag::DiagnosticsEngine opDiag;
        const uint32_t opFid
            = sm.addFile("op_udl.cpp", "void operator\"\"_km(double);\nvoid operator\"\" _m(double);\n");
        compiler::lex::Lexer opLexer(sm, opDiag, opFid);
        auto opTokens = opLexer.tokenize();
        compiler::parse::ASTContext opCtx;
        compiler::parse::Parser opParser(opTokens, opCtx, opDiag);
        auto* opTu = opParser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(opTu != nullptr);
        COMPILER_EXPECT_FALSE(opDiag.hasErrors());
        COMPILER_EXPECT_EQ(opTu->functions.size(), 2u);
        COMPILER_EXPECT_EQ(opTu->functions[0]->name, std::string("operator\"\"_km"));
        COMPILER_EXPECT_EQ(opTu->functions[1]->name, std::string("operator\"\"_m"));
    }

    {
        // Stage 2 M2.2: P2362R3 prefixed character literal validation.
        compiler::diag::SourceManager sm;
        auto lexCheck = [&](const char* name, const char* code, bool expectError) {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid = sm.addFile(name, code);
            compiler::lex::Lexer lex(sm, d, fid);
            (void)lex.tokenize();
            if (expectError) {
                COMPILER_EXPECT_TRUE(d.hasErrors());
                COMPILER_EXPECT_TRUE(d.diagnostics()[0].id == compiler::diag::DiagnosticId::UnexpectedCharacter);
            } else {
                COMPILER_EXPECT_FALSE(d.hasErrors());
            }
            return 0;
        };
        COMPILER_EXPECT_EQ(lexCheck("p2362_lmulti.cpp", "wchar_t x = L'ab';\n", true), 0);
        COMPILER_EXPECT_EQ(lexCheck("p2362_umulti.cpp", "char16_t x = u'ab';\n", true), 0);
        COMPILER_EXPECT_EQ(lexCheck("p2362_u16ovf.cpp", "char16_t x = u'\\U0001F525';\n", true), 0);
        COMPILER_EXPECT_EQ(
            lexCheck("p2362_ok.cpp",
                "wchar_t w = L'a'; char16_t c16 = u'a'; char32_t c32 = U'\\U0001F525'; int m = 'ab';\n", false),
            0);
    }

    {
        // Phase 6 (REQ-CPP23-5-02): UAX #31 XID_Start/XID_Continue, \N{...} identifiers, \o{...} escapes, extended
        // float suffixes, UTF char literal types.
        compiler::diag::SourceManager sm;
        {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid = sm.addFile("xid_ok.cpp",
                "\xCE\xB1 \xCE\xB2_1 \xE5\x8F\x98\xE9\x87\x8F a\\u0300 a\xCC\x80 \\u03B1 \\U000003B2 \\u{03B3} "
                "\\N{GREEK SMALL LETTER PI}\n");
            compiler::lex::Lexer lex(sm, d, fid);
            auto toks = lex.tokenize();
            COMPILER_EXPECT_FALSE(d.hasErrors());
            COMPILER_EXPECT_EQ(toks.size(), 10u); // 9 identifiers + EOF
            for (size_t i = 0; i < 9; ++i) {
                COMPILER_EXPECT_TRUE(toks[i].kind == compiler::lex::TokenKind::Identifier);
            }
            COMPILER_EXPECT_EQ(toks[5].lexeme, std::string("\xCE\xB1"));
            COMPILER_EXPECT_EQ(toks[6].lexeme, std::string("\xCE\xB2"));
            COMPILER_EXPECT_EQ(toks[7].lexeme, std::string("\xCE\xB3"));
            COMPILER_EXPECT_EQ(toks[8].lexeme, std::string("\xCF\x80"));
        }

        auto expectLexErr = [&](const char* name, const char* code) {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid = sm.addFile(name, code);
            compiler::lex::Lexer lex(sm, d, fid);
            (void)lex.tokenize();
            if (!d.hasErrors()) {
                return false;
            }
            return d.diagnostics()[0].id == compiler::diag::DiagnosticId::UnexpectedCharacter;
        };
        COMPILER_EXPECT_TRUE(expectLexErr("xid_emoji.cpp", "int \xF0\x9F\x90\xB1 = 1;\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("xid_euro.cpp", "int \xE2\x82\xAC = 1;\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("xid_comb_utf8.cpp",
            "int \xCC\x80"
            "a = 1;\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("xid_comb_ucn.cpp", "int \\u0300a = 1;\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("xid_named_cat.cpp", "int \\N{CAT FACE} = 1;\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("xid_named_euro.cpp", "int \\N{EURO SIGN} = 1;\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("xid_named_unterm.cpp", "int \\N{GREEK SMALL LETTER PI\n"));

        {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid
                = sm.addFile("delim_esc.cpp", "\"\\o{101}\\x{42}\\u{43}\" \"\\o{141}\\o{142}\" \"\\N{EURO SIGN}\"\n");
            compiler::lex::Lexer lex(sm, d, fid);
            auto toks = lex.tokenize();
            COMPILER_EXPECT_FALSE(d.hasErrors());
            COMPILER_EXPECT_EQ(toks[0].lexeme, std::string("ABC"));
            COMPILER_EXPECT_EQ(toks[1].lexeme, std::string("ab"));
            COMPILER_EXPECT_EQ(toks[2].lexeme, std::string("\xE2\x82\xAC"));
        }
        COMPILER_EXPECT_TRUE(expectLexErr("bad_o_empty.cpp", "\"\\o{}\"\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("bad_o_digit.cpp", "\"\\o{8}\"\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("bad_o_unterm.cpp", "\"\\o{101\"\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("bad_x_empty.cpp", "\"\\x{}\"\n"));
        COMPILER_EXPECT_TRUE(expectLexErr("bad_x_overflow.cpp", "\"\\x{FFFFFFFFF}\"\n"));

        {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid = sm.addFile("ext_float.cpp",
                "1.5f16 1.5F16 2.5f32 2.5F32 3.5f64 3.5F64 4.5f128 4.5F128 5.5bf16 5.5BF16 \"hi\"_\\u03B1\n");
            compiler::lex::Lexer lex(sm, d, fid);
            auto toks = lex.tokenize();
            COMPILER_EXPECT_FALSE(d.hasErrors());
            COMPILER_EXPECT_TRUE(toks[0].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float16);
            COMPILER_EXPECT_TRUE(toks[1].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float16);
            COMPILER_EXPECT_TRUE(toks[2].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float32);
            COMPILER_EXPECT_TRUE(toks[3].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float32);
            COMPILER_EXPECT_TRUE(toks[4].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float64);
            COMPILER_EXPECT_TRUE(toks[5].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float64);
            COMPILER_EXPECT_TRUE(toks[6].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float128);
            COMPILER_EXPECT_TRUE(toks[7].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::Float128);
            COMPILER_EXPECT_TRUE(toks[8].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::BFloat16);
            COMPILER_EXPECT_TRUE(toks[9].extendedFloatSuffix == compiler::lex::ExtendedFloatSuffix::BFloat16);
            for (size_t i = 0; i < 10; ++i) {
                COMPILER_EXPECT_TRUE(toks[i].kind == compiler::lex::TokenKind::FloatLiteral);
                COMPILER_EXPECT_TRUE(toks[i].udlSuffix.empty());
            }
            COMPILER_EXPECT_EQ(toks[10].udlSuffix, std::string("_\xCE\xB1"));
        }

        {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid = sm.addFile("utf_char_types.cpp",
                "int main() { auto c8 = u8'A'; auto c16 = u'B'; auto c32 = U'C'; auto cw = L'D'; "
                "auto f16 = 1.5f16; auto f32 = 2.5f32; auto f64 = 3.5f64; auto f128 = 4.5f128; auto bf = 5.5bf16; "
                "return 0; }\n");
            compiler::lex::Lexer lex(sm, d, fid);
            auto toks = lex.tokenize();
            COMPILER_EXPECT_FALSE(d.hasErrors());
            compiler::parse::ASTContext ctx;
            compiler::parse::Parser parser(toks, ctx, d);
            auto* tu = parser.parseTranslationUnit();
            COMPILER_EXPECT_TRUE(tu != nullptr);
            COMPILER_EXPECT_FALSE(d.hasErrors());
            auto* body = tu->functions[0]->body;
            auto* v0   = dynamic_cast<compiler::parse::VarDeclStmt*>(body->statements[0]);
            auto* v1   = dynamic_cast<compiler::parse::VarDeclStmt*>(body->statements[1]);
            auto* v2   = dynamic_cast<compiler::parse::VarDeclStmt*>(body->statements[2]);
            auto* v3   = dynamic_cast<compiler::parse::VarDeclStmt*>(body->statements[3]);
            COMPILER_EXPECT_TRUE(
                v0 != nullptr && v0->initializer->richType.base == compiler::parse::BaseTypeKind::Char8);
            COMPILER_EXPECT_TRUE(
                v1 != nullptr && v1->initializer->richType.base == compiler::parse::BaseTypeKind::Char16);
            COMPILER_EXPECT_TRUE(
                v2 != nullptr && v2->initializer->richType.base == compiler::parse::BaseTypeKind::Char32);
            COMPILER_EXPECT_TRUE(
                v3 != nullptr && v3->initializer->richType.base == compiler::parse::BaseTypeKind::Wchar);
        }

        {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid = sm.addFile("phase17_template_syntax.cpp",
                "template <class T> struct S { static bool flag; };\n"
                "template <class T> bool S<T>::flag = false;\n"
                "namespace std { template <class T> struct hash {}; }\n"
                "template <> struct std::hash<int> {};\n"
                "struct F { template <class T> int operator()() const { return 1; } };\n"
                "template <class T> int call(F f) { return f.template operator()<T>(); }\n");
            compiler::lex::Lexer lex(sm, d, fid);
            auto toks = lex.tokenize();
            COMPILER_EXPECT_FALSE(d.hasErrors());
            compiler::parse::ASTContext ctx;
            compiler::parse::Parser parser(toks, ctx, d);
            auto* tu = parser.parseTranslationUnit();
            COMPILER_EXPECT_TRUE(tu != nullptr);
            COMPILER_EXPECT_FALSE(d.hasErrors());
        }

        {
            compiler::diag::DiagnosticsEngine d;
            const uint32_t fid = sm.addFile("phase17b_typedef_ctor_requires.cpp",
                "typedef struct { int x; } AlignedT __attribute__((__aligned__));\n"
                "typedef int RegT __attribute__((__mode__(__word__)));\n"
                "struct Constrained { Constrained() requires true = default; };\n"
                "int main() { AlignedT a{}; RegT r = 0; Constrained c{}; return a.x + r; }\n");
            compiler::lex::Lexer lex(sm, d, fid);
            auto toks = lex.tokenize();
            COMPILER_EXPECT_FALSE(d.hasErrors());
            compiler::parse::ASTContext ctx;
            compiler::parse::Parser parser(toks, ctx, d);
            auto* tu = parser.parseTranslationUnit();
            COMPILER_EXPECT_TRUE(tu != nullptr);
            COMPILER_EXPECT_FALSE(d.hasErrors());
        }
    }

    return 0;
}
