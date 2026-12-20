/**
 * @file test_ssa_verifier.cpp
 * @brief TDD unit tests for SSABuilder and SSAVerifier dominance/single-def checks.
 * @verifies REQ-ARCH-SSA-01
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
            "int declOnly(int a);\n"
            "void doVoid(int x) { if (x > 0) { x = x + 1; } else { x = x - 1; } }\n"
            "int singleIf(int x) { int y; y = 2; if (x > 0) { y = y + 3; } return y; }\n"
            "int choose(int x) {\n"
            "  if (x > 10) { return x - 1; } else { return x + 1; }\n"
            "}\n"
            "int main() { doVoid(1); int r = singleIf(2) + choose(5); }\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        auto target = compiler::TargetInfo::forVictoriosUserspace();
        compiler::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        compiler::ABIInfo abi(target);
        auto hir = compiler::HIRLowerer::lower(*tu, abi);
        auto ssa = compiler::SSABuilder::build(hir);
        COMPILER_EXPECT_TRUE(compiler::SSAVerifier::verify(ssa, diag));
        COMPILER_EXPECT_EQ(ssa.functions.size(), 5u);
        COMPILER_EXPECT_FALSE(ssa.functions[0].hasBody);
        COMPILER_EXPECT_TRUE(ssa.functions[3].blocks.size() >= 3u);
    }

    {
        // Reject empty symbol name.
        compiler::SSAModule bad;
        compiler::SSAFunction fn;
        fn.symbolName = "";
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
    }

    {
        // Reject defined function with zero blocks.
        compiler::SSAModule bad;
        compiler::SSAFunction fn;
        fn.symbolName = "noblocks";
        fn.hasBody = true;
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
    }

    {
        // Reject terminator in middle of block.
        compiler::SSAModule bad;
        compiler::SSAFunction fn;
        fn.symbolName = "midterm";
        fn.hasBody = true;
        compiler::SSABasicBlock bb;
        bb.id = 0;
        bb.label = "entry";
        bb.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false });
        bb.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false });
        fn.blocks.push_back(std::move(bb));
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
    }

    {
        // Reject out-of-range Branch and CondBranch targets.
        compiler::DiagnosticsEngine diag;
        {
            compiler::SSAModule bad;
            compiler::SSAFunction fn;
            fn.symbolName = "badbr";
            fn.hasBody = true;
            compiler::SSABasicBlock bb;
            bb.id = 0;
            bb.instructions.push_back({ 0, compiler::SSAOpcode::Branch, compiler::TypeKind::Void, 0, { }, { }, { }, "", 9, 0, false });
            fn.blocks.push_back(std::move(bb));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
        }
        {
            compiler::SSAModule bad;
            compiler::SSAFunction fn;
            fn.symbolName = "badcbr";
            fn.hasBody = true;
            compiler::SSABasicBlock bb;
            bb.id = 0;
            bb.instructions.push_back({ 1, compiler::SSAOpcode::ConstInt, compiler::TypeKind::Bool, 1, { }, { }, { }, "", 0, 0, true });
            bb.instructions.push_back({ 0, compiler::SSAOpcode::CondBranch, compiler::TypeKind::Bool, 0, { }, { }, { 1 }, "", 0, 7, false });
            fn.blocks.push_back(std::move(bb));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
        }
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
    }

    {
        // Reject undefined SSA operand and use-before-def in same block.
        compiler::DiagnosticsEngine diag;
        {
            compiler::SSAModule bad;
            compiler::SSAFunction fn;
            fn.symbolName = "undef";
            fn.hasBody = true;
            compiler::SSABasicBlock bb;
            bb.id = 0;
            bb.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Int32, 0, { }, { }, { 99 }, "", 0, 0, false });
            fn.blocks.push_back(std::move(bb));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
        }
        {
            compiler::SSAModule bad;
            compiler::SSAFunction fn;
            fn.symbolName = "usebeforedef";
            fn.hasBody = true;
            compiler::SSABasicBlock bb;
            bb.id = 0;
            bb.instructions.push_back({ 2, compiler::SSAOpcode::Unary, compiler::TypeKind::Int32, 0, compiler::UnaryOp::Negate, { }, { 1 }, "", 0, 0, true });
            bb.instructions.push_back({ 1, compiler::SSAOpcode::ConstInt, compiler::TypeKind::Int32, 5, { }, { }, { }, "", 0, 0, true });
            bb.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Int32, 0, { }, { }, { 2 }, "", 0, 0, false });
            fn.blocks.push_back(std::move(bb));
            bad.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
        }
    }

    {
        // Reject non-dominating SSA use across sibling branches.
        compiler::SSAModule bad;
        compiler::SSAFunction fn;
        fn.symbolName = "nondom";
        fn.hasBody = true;
        compiler::SSABasicBlock b0 { 0, "entry", { }, { }, { }, false, { } };
        b0.instructions.push_back({ 1, compiler::SSAOpcode::ConstInt, compiler::TypeKind::Bool, 1, { }, { }, { }, "", 0, 0, true });
        b0.instructions.push_back({ 0, compiler::SSAOpcode::CondBranch, compiler::TypeKind::Bool, 0, { }, { }, { 1 }, "", 1, 2, false });
        compiler::SSABasicBlock b1 { 1, "then", { }, { }, { }, false, { } };
        b1.instructions.push_back({ 2, compiler::SSAOpcode::ConstInt, compiler::TypeKind::Int32, 42, { }, { }, { }, "", 0, 0, true });
        b1.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Int32, 0, { }, { }, { 2 }, "", 0, 0, false });
        compiler::SSABasicBlock b2 { 2, "else", { }, { }, { }, false, { } };
        b2.instructions.push_back({ 0, compiler::SSAOpcode::Return, compiler::TypeKind::Int32, 0, { }, { }, { 2 }, "", 0, 0, false });
        fn.blocks.push_back(std::move(b0));
        fn.blocks.push_back(std::move(b1));
        fn.blocks.push_back(std::move(b2));
        bad.functions.push_back(std::move(fn));
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::SSAVerifier::verify(bad, diag));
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
