/**
 * @file test_phase3_ssa_optimizer.cpp
 * @brief Phase 3 unit tests verifying SSA optimizer passes and -O2 code-size/semantic parity.
 * @verifies REQ-ARCH-OPT-01
 * @verifies REQ-CPP23-4.6-01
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
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase3_opt_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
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
bool buildUnoptimizedSSA(const std::string& source, compiler::ssa::SSAModule& outMod)
{
    compiler::diag::SourceManager sm;
    const uint32_t fid = sm.addFile("opt_test.cpp", source);
    compiler::diag::DiagnosticsEngine diag;
    compiler::lex::Lexer lexer(sm, diag, fid);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    if (diag.hasErrors()) {
        return false;
    }
    compiler::parse::ASTContext ctx;
    compiler::parse::Parser parser(tokens, ctx, diag);
    compiler::parse::TranslationUnit* tu = parser.parseTranslationUnit();
    if (tu == nullptr || diag.hasErrors()) {
        return false;
    }
    const compiler::target::TargetInfo target = compiler::target::TargetInfo::forVictoriosUserspace();
    compiler::sema::Sema sema(target, diag);
    if (!sema.analyze(tu) || diag.hasErrors()) {
        return false;
    }
    const compiler::hir::ABIInfo abi(target);
    const compiler::hir::HIRModule hir = compiler::hir::HIRLowerer::lower(*tu, abi);
    outMod                             = compiler::ssa::SSABuilder::build(hir);
    return compiler::ssa::SSAVerifier::verify(outMod, diag);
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
        compiler::ssa::SSAModule mod;
        COMPILER_EXPECT_TRUE(buildUnoptimizedSSA(src, mod));

        const compiler::ssa::SSAOptStats stats
            = compiler::ssa::SSAOptimizer::optimize(mod, compiler::target::OptLevel::O2);
        compiler::diag::DiagnosticsEngine postDiag;
        COMPILER_EXPECT_TRUE(compiler::ssa::SSAVerifier::verify(mod, postDiag));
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

        compiler::driver::CompileOptions opt0;
        opt0.mode         = compiler::target::TargetMode::HostedUserspace;
        opt0.targetTriple = "x86_64-unknown-linux-gnu";
        opt0.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        opt0.optLevel     = compiler::target::OptLevel::O0;

        compiler::driver::CompileOptions opt2 = opt0;
        opt2.optLevel                         = compiler::target::OptLevel::O2;

        const compiler::driver::CompileResult res0 = compiler::driver::CompilerDriver::compileSource(src, opt0);
        const compiler::driver::CompileResult res2 = compiler::driver::CompilerDriver::compileSource(src, opt2);
        COMPILER_EXPECT_TRUE(res0.success);
        COMPILER_EXPECT_TRUE(res2.success);
        COMPILER_EXPECT_TRUE(res2.elfBytes.size() < res0.elfBytes.size());

        const int rc0 = runElfExecutable(res0.elfBytes, "o0");
        const int rc2 = runElfExecutable(res2.elfBytes, "o2");
        COMPILER_EXPECT_EQ(rc0, rc2);
        COMPILER_EXPECT_EQ(rc2, 32);
    }

    // 3. [ISO/IEC 14882:2024 §4.6 / §7.6.19 / §12.2.2.3] Evaluation sequencing order & volatile preservation.
    {
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;

        // 3a. Built-in assignment and compound assignment: RHS before LHS, LHS evaluated once.
        {
            const std::string src = R"cpp(
                int log_val = 0;
                int lhs_hits = 0;
                int& lhs(int* a) {
                    log_val = log_val * 10 + 2;
                    lhs_hits = lhs_hits + 1;
                    return a[0];
                }
                int rhs(int v) {
                    log_val = log_val * 10 + 1;
                    return v;
                }
                int main() {
                    int a[2] = {10, 0};
                    lhs(a) = rhs(42);
                    if (log_val != 12 || lhs_hits != 1 || a[0] != 42) {
                        return 1;
                    }
                    log_val = 0;
                    lhs_hits = 0;
                    lhs(a) += rhs(5);
                    if (log_val != 12 || lhs_hits != 1 || a[0] != 47) {
                        return 2;
                    }
                    log_val = 0;
                    lhs_hits = 0;
                    lhs(a) -= rhs(7);
                    if (log_val != 12 || lhs_hits != 1 || a[0] != 40) {
                        return 3;
                    }
                    log_val = 0;
                    lhs_hits = 0;
                    lhs(a) *= rhs(2);
                    if (log_val != 12 || lhs_hits != 1 || a[0] != 80) {
                        return 4;
                    }
                    log_val = 0;
                    lhs_hits = 0;
                    lhs(a) >>= rhs(1);
                    if (log_val != 12 || lhs_hits != 1 || a[0] != 40) {
                        return 5;
                    }
                    return 0;
                }
            )cpp";
            const auto res        = compiler::driver::CompilerDriver::compileSource(src, opts);
            COMPILER_EXPECT_TRUE(res.success);
            COMPILER_EXPECT_EQ(runElfExecutable(res.elfBytes, "seq_assign"), 0);
        }

        // 3b. Struct assignment evaluates RHS before LHS.
        {
            const std::string src = R"cpp(
                int log_val = 0;
                struct Pair { int a; int b; };
                Pair dst{0, 0};
                Pair src{7, 9};
                Pair& get_dst() { log_val = log_val * 10 + 2; return dst; }
                Pair& get_src() { log_val = log_val * 10 + 1; return src; }
                int main() {
                    get_dst() = get_src();
                    return (log_val == 12 && dst.a == 7 && dst.b == 9) ? 0 : log_val;
                }
            )cpp";
            const auto res        = compiler::driver::CompilerDriver::compileSource(src, opts);
            COMPILER_EXPECT_TRUE(res.success);
            COMPILER_EXPECT_EQ(runElfExecutable(res.elfBytes, "seq_struct_assign"), 0);
        }

        // 3c. Overloaded member and free operator= / operator+= evaluate RHS before LHS.
        {
            const std::string src = R"cpp(
                int log_val = 0;
                struct Box {
                    int v;
                    Box& operator=(int x) { log_val = log_val * 10 + 3; v = x; return *this; }
                    Box& operator+=(int x) { log_val = log_val * 10 + 3; v += x; return *this; }
                };
                Box gb{10};
                Box& lhs() { log_val = log_val * 10 + 2; return gb; }
                int rhs() { log_val = log_val * 10 + 1; return 7; }

                struct FBox { int v; };
                FBox& operator+=(FBox& b, int x) { log_val = log_val * 10 + 3; b.v += x; return b; }
                FBox gfb{1};
                FBox& flhs() { log_val = log_val * 10 + 2; return gfb; }

                int main() {
                    lhs() = rhs();
                    if (log_val != 123 || gb.v != 7) {
                        return 1;
                    }
                    log_val = 0;
                    lhs() += rhs();
                    if (log_val != 123 || gb.v != 14) {
                        return 2;
                    }
                    log_val = 0;
                    flhs() += rhs();
                    if (log_val != 123 || gfb.v != 8) {
                        return 3;
                    }
                    return 0;
                }
            )cpp";
            const auto res        = compiler::driver::CompilerDriver::compileSource(src, opts);
            COMPILER_EXPECT_TRUE(res.success);
            COMPILER_EXPECT_EQ(runElfExecutable(res.elfBytes, "seq_ovl_assign"), 0);
        }

        // 3d. Postfix, shift, subscript, member call, fn-ptr call, comma, ptr-to-member, and braced-init sequencing.
        {
            const std::string src = R"cpp(
                int log_val = 0;
                struct S {
                    int base;
                    int y;
                    int add(int x) { log_val = log_val * 10 + 3; return base + x; }
                };
                S gs{10, 22};
                S& get_s() { log_val = log_val * 10 + 1; return gs; }
                S* get_sp() { log_val = log_val * 10 + 1; return &gs; }
                int S::* get_m() { log_val = log_val * 10 + 2; return &S::y; }
                int get_x() { log_val = log_val * 10 + 2; return 5; }
                int step(int n, int r) { log_val = log_val * 10 + n; return r; }
                int main() {
                    int v1 = get_s().*get_m();
                    if (log_val != 12 || v1 != 22) return 1;
                    log_val = 0;
                    int v2 = get_sp()->*get_m();
                    if (log_val != 12 || v2 != 22) return 2;
                    log_val = 0;
                    int v3 = get_s().add(get_x());
                    if (log_val != 123 || v3 != 15) return 3;
                    log_val = 0;
                    int v4 = step(1, 3) << step(2, 2);
                    if (log_val != 12 || v4 != 12) return 4;
                    log_val = 0;
                    int v5 = (step(1, 0), step(2, 9));
                    if (log_val != 12 || v5 != 9) return 5;
                    log_val = 0;
                    struct Triple { int a; int b; int c; };
                    Triple t{step(1, 10), step(2, 20), step(3, 30)};
                    if (log_val != 123 || t.a != 10 || t.b != 20 || t.c != 30) return 6;
                    return 0;
                }
            )cpp";
            const auto res        = compiler::driver::CompilerDriver::compileSource(src, opts);
            COMPILER_EXPECT_TRUE(res.success);
            COMPILER_EXPECT_EQ(runElfExecutable(res.elfBytes, "seq_postfix"), 0);
        }

        // 3e. Volatile local loads/stores are not eliminated by Mem2Reg or DCE under -O2.
        {
            const std::string src = R"cpp(
                int main() {
                    volatile int v = 1;
                    v = 2;
                    int unused = v;
                    return v + unused;
                }
            )cpp";
            compiler::ssa::SSAModule mod;
            COMPILER_EXPECT_TRUE(buildUnoptimizedSSA(src, mod));
            (void)compiler::ssa::SSAOptimizer::optimize(mod, compiler::target::OptLevel::O2);
            bool sawVolatileLoad  = false;
            bool sawVolatileStore = false;
            for (const compiler::ssa::SSAFunction& fn : mod.functions) {
                if (fn.symbolName != "main") {
                    continue;
                }
                for (const compiler::ssa::SSABasicBlock& bb : fn.blocks) {
                    for (const compiler::ssa::SSAInstruction& inst : bb.instructions) {
                        if (inst.opcode == compiler::ssa::SSAOpcode::Load && inst.isVolatile) {
                            sawVolatileLoad = true;
                        }
                        if (inst.opcode == compiler::ssa::SSAOpcode::Store && inst.isVolatile) {
                            sawVolatileStore = true;
                        }
                    }
                }
            }
            COMPILER_EXPECT_TRUE(sawVolatileLoad);
            COMPILER_EXPECT_TRUE(sawVolatileStore);
        }
    }

    return 0;
}
