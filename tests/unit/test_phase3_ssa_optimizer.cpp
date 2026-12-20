/**
 * @file test_phase3_ssa_optimizer.cpp
 * @brief Phase 3 unit tests verifying SSA optimizer passes and -O2 code-size/semantic parity.
 * @verifies REQ-ARCH-OPT-01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/ssa/SSAOptimizer.hpp"
#include "compiler/ssa/SSAVerifier.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Write an executable ELF64 buffer to disk, run it, and return exit code.
 * @param elfBytes Standalone ELF64 ET_EXEC binary bytes.
 * @param tag Unique temp filename suffix.
 * @return Process exit code, or -1 on launch failure.
 */
int runElfExecutable(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe = std::filesystem::temp_directory_path()
        / ("posixcc_phase3_opt_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int status = std::system(tmpExe.string().c_str());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    if (status == -1 || !WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

/**
 * @brief Lower source text to verified SSAModule without optimization.
 * @param source C++23 source string.
 * @param outMod Output SSAModule.
 * @return True if frontend, Sema, HIR, and SSA lowering succeed.
 */
bool buildUnoptimizedSSA(const std::string& source, compiler::SSAModule& outMod)
{
    compiler::SourceManager sm;
    const uint32_t fid = sm.addFile("opt_test.cpp", source);
    compiler::DiagnosticsEngine diag;
    compiler::Lexer lexer(sm, diag, fid);
    const std::vector<compiler::Token> tokens = lexer.tokenize();
    if (diag.hasErrors()) {
        return false;
    }
    compiler::ASTContext ctx;
    compiler::Parser parser(tokens, ctx, diag);
    compiler::TranslationUnit* tu = parser.parseTranslationUnit();
    if (tu == nullptr || diag.hasErrors()) {
        return false;
    }
    const compiler::TargetInfo target = compiler::TargetInfo::forVictoriosUserspace();
    compiler::Sema sema(target, diag);
    if (!sema.analyze(tu) || diag.hasErrors()) {
        return false;
    }
    const compiler::ABIInfo abi(target);
    const compiler::HIRModule hir = compiler::HIRLowerer::lower(*tu, abi);
    outMod = compiler::SSABuilder::build(hir);
    return compiler::SSAVerifier::verify(outMod, diag);
}

} // namespace

int main()
{
    // 1. Direct SSAOptimizer pass counters and post-optimization SSA verification.
    {
        const std::string src = R"cpp(
            int leaf_double(int v) {
                return v + v;
            }
            int compute(int x) {
                int dead_branch = 0;
                if (0) {
                    dead_branch = x * 99;
                }
                int a = x * 3;
                int b = x * 3;
                int c = 2 + 4 * 5;
                int inl = leaf_double(7);
                return a + b + c + inl + dead_branch;
            }
            int main() {
                return compute(4);
            }
        )cpp";
        compiler::SSAModule mod;
        COMPILER_EXPECT_TRUE(buildUnoptimizedSSA(src, mod));

        const compiler::SSAOptStats stats = compiler::SSAOptimizer::optimize(mod, compiler::OptLevel::O2);
        compiler::DiagnosticsEngine postDiag;
        COMPILER_EXPECT_TRUE(compiler::SSAVerifier::verify(mod, postDiag));
        COMPILER_EXPECT_TRUE(stats.promotedAllocas > 0U);
        COMPILER_EXPECT_TRUE(stats.foldedConstants > 0U);
        COMPILER_EXPECT_TRUE(stats.inlinedCalls > 0U);
        COMPILER_EXPECT_TRUE(stats.cseEliminated > 0U);
        COMPILER_EXPECT_TRUE(stats.eliminatedInstructions > 0U);
        COMPILER_EXPECT_TRUE(stats.removedBlocks > 0U);
    }

    // 2. End-to-end -O0 vs -O2 executable parity and ELF binary size shrink.
    {
        const std::string src = R"cpp(
            int helper(int a, int b) {
                int s = a + b;
                return s * 2;
            }
            int main() {
                int base = 5 + 3 * 2;
                int k1 = base + 4;
                int k2 = base + 4;
                int dead = 999;
                if (0) {
                    return dead;
                }
                return helper(3, 4) + k1 + k2 - 12;
            }
        )cpp";

        compiler::CompileOptions opt0;
        opt0.mode = compiler::TargetMode::HostedUserspace;
        opt0.targetTriple = "x86_64-unknown-linux-gnu";
        opt0.outputKind = compiler::ELFOutputKind::StaticExecutable;
        opt0.optLevel = compiler::OptLevel::O0;

        compiler::CompileOptions opt2 = opt0;
        opt2.optLevel = compiler::OptLevel::O2;

        const compiler::CompileResult res0 = compiler::CompilerDriver::compileSource(src, opt0);
        const compiler::CompileResult res2 = compiler::CompilerDriver::compileSource(src, opt2);
        COMPILER_EXPECT_TRUE(res0.success);
        COMPILER_EXPECT_TRUE(res2.success);
        COMPILER_EXPECT_TRUE(res2.elfBytes.size() < res0.elfBytes.size());

        const int rc0 = runElfExecutable(res0.elfBytes, "o0");
        const int rc2 = runElfExecutable(res2.elfBytes, "o2");
        COMPILER_EXPECT_EQ(rc0, rc2);
        COMPILER_EXPECT_EQ(rc2, 32);
    }

    return 0;
}
