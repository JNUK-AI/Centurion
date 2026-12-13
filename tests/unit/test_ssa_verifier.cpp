/**
 * @file test_ssa_verifier.cpp
 * @brief TDD unit tests for SSABuilder and SSAVerifier dominance/single-def checks.
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/ssa/SSA.hpp"
#include "compiler/ssa/SSAVerifier.hpp"
#include "compiler/target/TargetInfo.hpp"

int main()
{
    {
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("cfg.cpp",
            "int choose(int x) {\n"
            "  if (x > 10) { return x - 1; } else { return x + 1; }\n"
            "}\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        auto target = compiler::TargetInfo::forPosixOSUserspace();
        compiler::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        compiler::ABIInfo abi(target);
        auto hir = compiler::HIRLowerer::lower(*tu, abi);
        auto ssa = compiler::SSABuilder::build(hir);
        COMPILER_EXPECT_TRUE(compiler::SSAVerifier::verify(ssa, diag));
        COMPILER_EXPECT_EQ(ssa.functions.size(), 1u);
        COMPILER_EXPECT_TRUE(ssa.functions[0].blocks.size() >= 3u);
    }

    {
        // Reject duplicate SSA value definition.
        compiler::SSAModule bad;
        compiler::SSAFunction fn;
        fn.symbolName = "dup";
        fn.hasBody = true;
        compiler::SSABasicBlock bb;
        bb.id = 0;
        bb.label = "entry";
        bb.instructions.push_back({ 1, compiler::SSAOpcode::ConstInt, compiler::TypeKind::Int32, 1, { }, { }, { }, "", 0, 0, true });
        bb.instructions.push_back({ 1, compiler::SSAOpcode::ConstInt, compiler::TypeKind::Int32, 2, { }, { }, { }, "", 0, 0, true });
        bb.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Int32, 0, { }, { }, { 1 }, "", 0, 0, false });
        fn.blocks.push_back(std::move(bb));
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // Reject undefined / non-dominating SSA operand.
        compiler::SSAModule bad;
        compiler::SSAFunction fn;
        fn.symbolName = "undef";
        fn.hasBody = true;
        compiler::SSABasicBlock bb;
        bb.id = 0;
        bb.label = "entry";
        bb.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Int32, 0, { }, { }, { 99 }, "", 0, 0, false });
        fn.blocks.push_back(std::move(bb));
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // Reject basic block missing a terminator instruction.
        compiler::SSAModule bad;
        compiler::SSAFunction fn;
        fn.symbolName = "noterm";
        fn.hasBody = true;
        compiler::SSABasicBlock bb;
        bb.id = 0;
        bb.label = "entry";
        bb.instructions.push_back({ 1, compiler::SSAOpcode::ConstInt, compiler::TypeKind::Int32, 5, { }, { }, { }, "", 0, 0, true });
        fn.blocks.push_back(std::move(bb));
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    return 0;
}
