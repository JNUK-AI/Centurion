/**
 * @file test_resilience_fault_injection.cpp
 * @brief Fault-injection and rollback resilience tests across diagnostics, verifiers, BMI loader, and CLI driver.
 */
#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/hir/HIRVerifier.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/ssa/SSA.hpp"
#include "compiler/ssa/SSAVerifier.hpp"
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"
#include "compiler/x64/MIRVerifier.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <fcntl.h>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

int runProcessQuiet(const std::vector<std::string>& args)
{
    if (args.empty()) {
        return -1;
    }
    std::vector<std::string> mutableArgs = args;
    std::vector<char*> argv;
    argv.reserve(mutableArgs.size() + 1U);
    for (std::string& item : mutableArgs) {
        argv.push_back(item.data());
    }
    argv.push_back(nullptr);
    const pid_t pid = ::fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        const int devNull = ::open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            ::dup2(devNull, STDOUT_FILENO);
            ::dup2(devNull, STDERR_FILENO);
            ::close(devNull);
        }
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/**
 * @brief Verify diagnostic snapshot/restore rollback and invalid SourceManager file IDs.
 * @return Zero on success, non-zero on failure.
 */
int testDiagnosticRollbackAndSourceBounds()
{
    compiler::diag::DiagnosticsEngine diag;
    diag.emit(compiler::diag::DiagnosticId::TypeMismatch, compiler::diag::DiagnosticSeverity::Note,
        compiler::diag::SourceLocation {});
    const size_t snap = diag.snapshot();
    diag.setWarningsAsErrors(true);
    diag.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, compiler::diag::SourceLocation {});
    diag.emit(compiler::diag::DiagnosticId::PreprocessorWarning, compiler::diag::DiagnosticSeverity::Warning,
        compiler::diag::SourceLocation {});
    COMPILER_EXPECT_EQ(diag.errorCount(), 2U);
    COMPILER_EXPECT_TRUE(diag.hasErrors());
    diag.restore(snap);
    COMPILER_EXPECT_EQ(diag.diagnostics().size(), static_cast<size_t>(1U));
    COMPILER_EXPECT_EQ(diag.errorCount(), 0U);
    COMPILER_EXPECT_FALSE(diag.hasErrors());

    compiler::diag::SourceManager sm;
    const uint32_t fid = sm.addFile("bounds.cpp", "int a;\n");
    COMPILER_EXPECT_FALSE(sm.resolveLocation(0U, 0U).isValid());
    COMPILER_EXPECT_FALSE(sm.resolveLocation(99U, 0U).isValid());
    const compiler::diag::SourceLocation clamped = sm.resolveLocation(fid, 1000U);
    COMPILER_EXPECT_TRUE(clamped.isValid());
    COMPILER_EXPECT_EQ(clamped.offset, static_cast<uint32_t>(7U));
    return 0;
}

/**
 * @brief Verify malformed compilation recovery and corrupt BMI1 module deserialisation rejection.
 * @return Zero on success, non-zero on failure.
 */
int testMalformedSourceRecoveryAndCorruptModuleDeserialize()
{
    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;

    const compiler::driver::CompileResult badRes
        = compiler::driver::CompilerDriver::compileSource("int broken( { return ;", opts);
    COMPILER_EXPECT_FALSE(badRes.success);
    COMPILER_EXPECT_FALSE(badRes.diagnostics.empty());

    const compiler::driver::CompileResult okRes
        = compiler::driver::CompilerDriver::compileSource("int main() { return 0; }\n", opts);
    COMPILER_EXPECT_TRUE(okRes.success);

    compiler::driver::ModuleInterface outMod;
    COMPILER_EXPECT_FALSE(compiler::driver::ModuleInterface::deserialize("", outMod));
    COMPILER_EXPECT_FALSE(compiler::driver::ModuleInterface::deserialize("BADMAGIC", outMod));
    COMPILER_EXPECT_FALSE(compiler::driver::ModuleInterface::deserialize(std::string("BMI1\0\x01", 6U), outMod));
    return 0;
}

/**
 * @brief Verify AST, HIR, SSA, MIR, and ELF64 verifiers reject injected invalid structures.
 * @return Zero on success, non-zero on failure.
 */
int testVerifierFaultInjection()
{
    compiler::diag::DiagnosticsEngine astDiag;
    COMPILER_EXPECT_FALSE(compiler::parse::ASTVerifier::verify(nullptr, astDiag));
    COMPILER_EXPECT_TRUE(astDiag.hasErrors());

    compiler::hir::HIRModule badHir;
    compiler::hir::HIRFunction hirFn;
    hirFn.symbolName   = "badHirFn";
    hirFn.hasBody      = true;
    hirFn.returnType   = compiler::parse::TypeKind::Int32;
    auto badRef        = std::make_unique<compiler::hir::HIRLocalRef>();
    badRef->localIndex = 99U;
    auto ret           = std::make_unique<compiler::hir::HIRReturnStmt>();
    ret->value         = std::move(badRef);
    hirFn.body.push_back(std::move(ret));
    badHir.functions.push_back(std::move(hirFn));
    compiler::diag::DiagnosticsEngine hirDiag;
    COMPILER_EXPECT_FALSE(compiler::hir::HIRVerifier::verify(badHir, hirDiag));

    compiler::ssa::SSAModule badSsa;
    compiler::ssa::SSAFunction ssaFn;
    ssaFn.symbolName = "badSsaFn";
    ssaFn.hasBody    = true;
    compiler::ssa::SSABasicBlock bb;
    bb.id = 0U;
    compiler::ssa::SSAInstruction br;
    br.opcode       = compiler::ssa::SSAOpcode::Branch;
    br.targetBlockA = 99U;
    bb.instructions.push_back(br);
    ssaFn.blocks.push_back(bb);
    badSsa.functions.push_back(ssaFn);
    compiler::diag::DiagnosticsEngine ssaDiag;
    COMPILER_EXPECT_FALSE(compiler::ssa::SSAVerifier::verify(badSsa, ssaDiag));

    compiler::x64::X64Module badMir;
    compiler::x64::X64Function mirFn;
    mirFn.symbolName = "badMirFn";
    mirFn.hasBody    = true;
    compiler::x64::X64Instruction redZone;
    redZone.mnemonic = compiler::x64::X64Mnemonic::Mov;
    redZone.dst      = compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RSP, -16);
    redZone.src      = compiler::x64::X64Operand::makeImm(1);
    mirFn.instructions.push_back(redZone);
    badMir.functions.push_back(mirFn);
    compiler::diag::DiagnosticsEngine mirDiag;
    const compiler::target::TargetInfo kernel = compiler::target::TargetInfo::forVictoriosKernel();
    COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(badMir, kernel, mirDiag));

    compiler::diag::DiagnosticsEngine elfDiag;
    const std::vector<uint8_t> badElf = { 0x00U, 0x01U, 0x02U, 0x03U };
    COMPILER_EXPECT_FALSE(
        compiler::x64::ELFValidator::validate(badElf, compiler::x64::ELFOutputKind::RelocatableObject, elfDiag));
    return 0;
}

/**
 * @brief Verify CLI driver fails closed on unknown flags, missing option operands, and missing inputs.
 * @return Zero on success, non-zero on failure.
 */
int testCliFailClosedFaults()
{
    const std::string ccc     = COMPILER_CCC_BIN_PATH;
    const std::string badOut  = "/tmp/centurion_fault_should_not_exist.o";
    const std::string missing = "/tmp/centurion_nonexistent_fault_input.cpp";
    std::error_code ec;
    std::filesystem::remove(badOut, ec);

    COMPILER_EXPECT_TRUE(runProcessQuiet({ ccc, "--centurion-unknown-fault-flag" }) != 0);
    COMPILER_EXPECT_TRUE(runProcessQuiet({ ccc, "-c", "-o" }) != 0);
    COMPILER_EXPECT_TRUE(runProcessQuiet({ ccc, "-c", "-o", badOut, missing }) != 0);
    COMPILER_EXPECT_FALSE(std::filesystem::exists(badOut));
    return 0;
}

} // namespace

/**
 * @brief Execute all fault-injection and rollback resilience tests.
 * @return Zero when all tests pass, non-zero otherwise.
 */
int main()
{
    if (testDiagnosticRollbackAndSourceBounds() != 0) {
        return 1;
    }
    if (testMalformedSourceRecoveryAndCorruptModuleDeserialize() != 0) {
        return 1;
    }
    if (testVerifierFaultInjection() != 0) {
        return 1;
    }
    if (testCliFailClosedFaults() != 0) {
        return 1;
    }
    return 0;
}
