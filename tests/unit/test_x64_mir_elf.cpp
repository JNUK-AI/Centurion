/**
 * @file test_x64_mir_elf.cpp
 * @brief TDD unit tests for X64Machine, MIRVerifier, X64Encoder, and ELF64Writer.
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
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"
#include "compiler/x64/MIRVerifier.hpp"
#include "compiler/x64/X64Encoder.hpp"
#include "compiler/x64/X64Machine.hpp"

int main()
{
    const auto kernelTarget = compiler::TargetInfo::forPosixOSKernel();
    const auto userTarget = compiler::TargetInfo::forPosixOSUserspace();

    {
        // Verify exact machine bytes for simple prologue/return sequence.
        compiler::X64Module mir;
        compiler::X64Function fn;
        fn.symbolName = "kret";
        fn.hasBody = true;
        fn.frameSizeBytes = 16;
        fn.instructions.push_back({ compiler::X64Mnemonic::Push, compiler::X64Width::Bits64, { }, compiler::X64Operand::makeReg(compiler::X64Register::RBP), { }, { } });
        fn.instructions.push_back({ compiler::X64Mnemonic::Mov, compiler::X64Width::Bits64, { }, compiler::X64Operand::makeReg(compiler::X64Register::RBP), compiler::X64Operand::makeReg(compiler::X64Register::RSP), { } });
        fn.instructions.push_back({ compiler::X64Mnemonic::Mov, compiler::X64Width::Bits64, { }, compiler::X64Operand::makeReg(compiler::X64Register::RAX), compiler::X64Operand::makeImm(42), { } });
        fn.instructions.push_back({ compiler::X64Mnemonic::Pop, compiler::X64Width::Bits64, { }, compiler::X64Operand::makeReg(compiler::X64Register::RBP), { }, { } });
        fn.instructions.push_back({ compiler::X64Mnemonic::Ret, compiler::X64Width::Bits64, { }, { }, { }, { } });
        mir.functions.push_back(std::move(fn));
        mir.relocationModel = compiler::CodeModel::Kernel;

        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_TRUE(compiler::MIRVerifier::verify(mir, kernelTarget, diag));
        auto encoded = compiler::X64Encoder::encode(mir, diag);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        // push rbp (0x55), mov rbp, rsp (0x48 0x89 0xE5)
        COMPILER_EXPECT_TRUE(encoded.textBytes.size() >= 6u);
        COMPILER_EXPECT_EQ(encoded.textBytes[0], 0x55);
        COMPILER_EXPECT_EQ(encoded.textBytes[1], 0x48);
        COMPILER_EXPECT_EQ(encoded.textBytes[2], 0x89);
        COMPILER_EXPECT_EQ(encoded.textBytes[3], 0xE5);
        COMPILER_EXPECT_EQ(encoded.textBytes.back(), 0xC3);

        auto obj = compiler::ELF64Writer::writeObject(encoded);
        COMPILER_EXPECT_TRUE(compiler::ELFValidator::validate(obj, compiler::ELFOutputKind::RelocatableObject, diag));
    }

    {
        // MIRVerifier must reject negative RSP access under -mno-red-zone.
        compiler::X64Module mir;
        compiler::X64Function fn;
        fn.symbolName = "bad_redzone";
        fn.hasBody = true;
        fn.frameSizeBytes = 16;
        fn.instructions.push_back({ compiler::X64Mnemonic::Mov, compiler::X64Width::Bits64, { }, compiler::X64Operand::makeMem(compiler::X64Register::RSP, -8), compiler::X64Operand::makeReg(compiler::X64Register::RAX), { } });
        mir.functions.push_back(std::move(fn));
        mir.relocationModel = compiler::CodeModel::Kernel;

        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::MIRVerifier::verify(mir, kernelTarget, diag));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // MIRVerifier must reject R_X86_64_32 under CodeModel::Kernel.
        compiler::X64Module mir;
        compiler::X64Function fn;
        fn.symbolName = "bad_reloc";
        fn.hasBody = true;
        fn.frameSizeBytes = 16;
        fn.instructions.push_back({ compiler::X64Mnemonic::Call, compiler::X64Width::Bits64, { }, compiler::X64Operand::makeSymbol("callee"), { }, compiler::RelocationKind::Abs32 });
        mir.functions.push_back(std::move(fn));
        mir.relocationModel = compiler::CodeModel::Kernel;

        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(compiler::MIRVerifier::verify(mir, kernelTarget, diag));
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // End-to-end compile to ET_EXEC and validate ELF64 headers.
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("main.cpp", "int main() { return 7; }\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        compiler::Sema sema(userTarget, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        compiler::ABIInfo abi(userTarget);
        auto hir = compiler::HIRLowerer::lower(*tu, abi);
        auto ssa = compiler::SSABuilder::build(hir);
        compiler::X64Machine machine(userTarget);
        auto mir = machine.lower(ssa);
        COMPILER_EXPECT_TRUE(compiler::MIRVerifier::verify(mir, userTarget, diag));
        auto encoded = compiler::X64Encoder::encode(mir, diag);
        auto exe = compiler::ELF64Writer::writeExecutable(encoded, "main");
        COMPILER_EXPECT_TRUE(compiler::ELFValidator::validate(exe, compiler::ELFOutputKind::StaticExecutable, diag));

        // Corrupt magic and ensure ELFValidator rejects it.
        exe[0] = 0x00;
        COMPILER_EXPECT_FALSE(compiler::ELFValidator::validate(exe, compiler::ELFOutputKind::StaticExecutable, diag));
    }

    return 0;
}
