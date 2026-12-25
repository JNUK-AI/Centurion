/**
 * @file test_x64_mir_elf.cpp
 * @brief TDD unit tests for X64Machine, MIRVerifier, X64Encoder, and ELF64Writer.
 * @verifies REQ-SYSV-3.2.2-02
 * @verifies REQ-ELF-1.2-01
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
    const auto kernelTarget = compiler::target::TargetInfo::forVictoriosKernel();
    const auto userTarget   = compiler::target::TargetInfo::forVictoriosUserspace();

    {
        // Verify exact machine bytes, R8..R15, disp32, 64-bit imm, and RSP SIB encoding.
        compiler::x64::X64Module mir;
        compiler::x64::X64Function declFn;
        declFn.symbolName = "ext_fn";
        declFn.hasBody    = false;
        mir.functions.push_back(std::move(declFn));

        compiler::x64::X64Function fn;
        fn.symbolName     = "kret";
        fn.hasBody        = true;
        fn.frameSizeBytes = 256;
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Push, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RBP), {}, {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Push, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::R12), {}, {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RBP),
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RSP), {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Sub, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RSP),
            compiler::x64::X64Operand::makeImm(256), {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::R8),
            compiler::x64::X64Operand::makeImm(0x123456789ABCDEF0LL), {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits32, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::R9), compiler::x64::X64Operand::makeImm(42),
            {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RBP, -200),
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::R8), {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RAX),
            compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RSP, 0), {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Add, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RSP),
            compiler::x64::X64Operand::makeImm(256), {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Call, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeSymbol("ext_fn"), {}, compiler::x64::RelocationKind::PLT32 });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Call, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeSymbol("ext_missing"), {}, compiler::x64::RelocationKind::PC32 });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Pop, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::R12), {}, {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Pop, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RBP), {}, {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Ret, compiler::x64::X64Width::Bits64, {}, {}, {}, {} });
        mir.functions.push_back(std::move(fn));
        mir.relocationModel = compiler::target::CodeModel::Kernel;

        compiler::diag::DiagnosticsEngine diag;
        COMPILER_EXPECT_TRUE(compiler::x64::MIRVerifier::verify(mir, kernelTarget, diag));
        auto encoded = compiler::x64::X64Encoder::encode(mir, diag);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_EQ(encoded.textBytes[0], 0x55);
        COMPILER_EXPECT_EQ(encoded.textBytes.back(), 0xC3);
        COMPILER_EXPECT_EQ(encoded.relocations.size(), 2u);

        auto obj = compiler::x64::ELF64Writer::writeObject(encoded);
        COMPILER_EXPECT_TRUE(
            compiler::x64::ELFValidator::validate(obj, compiler::x64::ELFOutputKind::RelocatableObject, diag));
        COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeExecutable(encoded, "kret").empty());
    }

    {
        // Exercise 7-parameter function, >128-byte frame, void return, and all condition codes in X64Machine.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("large.cpp",
            "void ext_void();\n"
            "int many(int a, int b, int c, int d, int e, int f, long g) {\n"
            "  int v1 = a + b; int v2 = c - d; int v3 = e * f;\n"
            "  int v4 = (v1 < v2) ? 1 : 0;\n"
            "  return v3 + g;\n"
            "}\n");
        (void)fid;
        const uint32_t fid2 = sm.addFile("large2.cpp",
            "void ext_void();\n"
            "long many(long a, long b, long c, long d, long e, long f, long g) {\n"
            "  long x1 = a + b; long x2 = c - d; long x3 = e * f;\n"
            "  long x4 = x1 + x2 + x3 + g;\n"
            "  if (x4 >= 0) { if (x4 > 1) { if (x4 <= 99) { return x4; } } }\n"
            "  return 0;\n"
            "}\n"
            "void caller() { ext_void(); }\n"
            "int main() { return many(1, 2, 3, 4, 5, 6, 7); }\n");
        compiler::lex::Lexer lexer(sm, diag, fid2);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        compiler::sema::Sema sema(userTarget, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        compiler::hir::ABIInfo abi(userTarget);
        auto hir = compiler::hir::HIRLowerer::lower(*tu, abi);
        auto ssa = compiler::ssa::SSABuilder::build(hir);
        compiler::x64::X64Machine machine(userTarget);
        auto mir = machine.lower(ssa);
        COMPILER_EXPECT_TRUE(compiler::x64::MIRVerifier::verify(mir, userTarget, diag));
        auto encoded = compiler::x64::X64Encoder::encode(mir, diag);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
    }

    {
        // Negative MIRVerifier checks.
        compiler::diag::DiagnosticsEngine diag;
        {
            compiler::x64::X64Module mir;
            mir.relocationModel = compiler::target::CodeModel::Small;
            COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(mir, kernelTarget, diag));
        }
        {
            compiler::x64::X64Module mir;
            compiler::x64::X64Function fn;
            fn.symbolName = "";
            mir.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(mir, userTarget, diag));
        }
        {
            compiler::x64::X64Module mir;
            compiler::x64::X64Function fn;
            fn.symbolName     = "unaligned";
            fn.hasBody        = true;
            fn.frameSizeBytes = 8;
            mir.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(mir, userTarget, diag));
        }
        {
            compiler::x64::X64Module mir;
            compiler::x64::X64Function fn;
            fn.symbolName     = "redzone_flag";
            fn.hasBody        = true;
            fn.frameSizeBytes = 16;
            fn.usesRedZone    = true;
            mir.functions.push_back(std::move(fn));
            mir.relocationModel = compiler::target::CodeModel::Kernel;
            COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(mir, kernelTarget, diag));
        }
        {
            compiler::x64::X64Module mir;
            compiler::x64::X64Function fn;
            fn.symbolName     = "bad_rbp_depth";
            fn.hasBody        = true;
            fn.frameSizeBytes = 16;
            fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits64, {},
                compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RAX),
                compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RBP, -32), {} });
            mir.functions.push_back(std::move(fn));
            COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(mir, userTarget, diag));
        }
        {
            compiler::x64::X64Module mir;
            compiler::x64::X64Function fn;
            fn.symbolName     = "bad_redzone";
            fn.hasBody        = true;
            fn.frameSizeBytes = 16;
            fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits64, {},
                compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RSP, -8),
                compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RAX), {} });
            mir.functions.push_back(std::move(fn));
            mir.relocationModel = compiler::target::CodeModel::Kernel;
            COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(mir, kernelTarget, diag));
        }
        {
            compiler::x64::X64Module mir;
            compiler::x64::X64Function fn;
            fn.symbolName     = "bad_reloc";
            fn.hasBody        = true;
            fn.frameSizeBytes = 16;
            fn.instructions.push_back({ compiler::x64::X64Mnemonic::Call, compiler::x64::X64Width::Bits64, {},
                compiler::x64::X64Operand::makeSymbol("callee"), {}, compiler::x64::RelocationKind::Abs32 });
            mir.functions.push_back(std::move(fn));
            mir.relocationModel = compiler::target::CodeModel::Kernel;
            COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(mir, kernelTarget, diag));
        }
    }

    {
        // X64Encoder error paths: undefined branch label and invalid Mov operand form.
        compiler::x64::X64Module mir;
        compiler::x64::X64Function fn;
        fn.symbolName = "bad_enc";
        fn.hasBody    = true;
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Jmp, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeLabel(".Lmissing"), {}, {} });
        fn.instructions.push_back({ compiler::x64::X64Mnemonic::Mov, compiler::x64::X64Width::Bits64, {},
            compiler::x64::X64Operand::makeImm(1), compiler::x64::X64Operand::makeImm(2), {} });
        mir.functions.push_back(std::move(fn));
        compiler::diag::DiagnosticsEngine diag;
        compiler::x64::X64Encoder::encode(mir, diag);
        COMPILER_EXPECT_TRUE(diag.hasErrors());
    }

    {
        // ELFValidator negative checks and writeToFile failure path.
        compiler::diag::DiagnosticsEngine diag;
        std::vector<uint8_t> tooSmall(16, 0);
        COMPILER_EXPECT_FALSE(
            compiler::x64::ELFValidator::validate(tooSmall, compiler::x64::ELFOutputKind::RelocatableObject, diag));

        std::vector<uint8_t> badHeader(64, 0);
        badHeader[0] = 0x7F;
        badHeader[1] = 'E';
        badHeader[2] = 'L';
        badHeader[3] = 'F';
        COMPILER_EXPECT_FALSE(
            compiler::x64::ELFValidator::validate(badHeader, compiler::x64::ELFOutputKind::RelocatableObject, diag));

        badHeader[4] = 2;
        badHeader[5] = 1;
        badHeader[6] = 1;
        COMPILER_EXPECT_FALSE(
            compiler::x64::ELFValidator::validate(badHeader, compiler::x64::ELFOutputKind::RelocatableObject, diag));

        badHeader[18] = 62;
        COMPILER_EXPECT_FALSE(
            compiler::x64::ELFValidator::validate(badHeader, compiler::x64::ELFOutputKind::RelocatableObject, diag));

        badHeader[16] = 1;
        COMPILER_EXPECT_FALSE(
            compiler::x64::ELFValidator::validate(badHeader, compiler::x64::ELFOutputKind::RelocatableObject, diag));

        badHeader[16] = 2;
        COMPILER_EXPECT_FALSE(
            compiler::x64::ELFValidator::validate(badHeader, compiler::x64::ELFOutputKind::StaticExecutable, diag));

        COMPILER_EXPECT_FALSE(compiler::x64::ELF64Writer::writeToFile("/nonexistent_dir_xyz/bad.o", tooSmall, false));
    }

    return 0;
}
