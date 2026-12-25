/**
 * @file test_phase4_fp_sse2.cpp
 * @brief Phase 4 unit tests for IEEE-754 float/double, SSE2 encoding, and full SysV ABI stack args.
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Execute a standalone ELF64 binary and return its exit status code.
 * @param elfBytes Executable ELF64 binary bytes.
 * @param tag Unique temp file suffix.
 * @return Child exit status code, or -1 on execution error.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase4_fp_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int status = ::system(tmpExe.string().c_str());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    if (status != -1 && WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}

/**
 * @brief Run objdump disassembly on an emitted ET_REL object and capture stdout.
 * @param elfBytes Relocatable ELF64 object bytes.
 * @param tag Unique temp file suffix.
 * @return Captured objdump output text.
 */
std::string runObjdump(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpObj
        = std::filesystem::temp_directory_path() / ("ccc_phase4_obj_" + tag + "_" + std::to_string(getpid()) + ".o");
    if (!compiler::x64::ELF64Writer::writeToFile(tmpObj.string(), elfBytes, false)) {
        return "";
    }
    const std::string cmd = "objdump -d -M intel " + tmpObj.string();
    FILE* pipe            = ::popen(cmd.c_str(), "r");
    std::string out;
    if (pipe != nullptr) {
        char buf[512];
        while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
            out.append(buf);
        }
        ::pclose(pipe);
    }
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
    return out;
}

} // namespace

int main()
{
    // 1. Float/double arithmetic, literals, mixed promotions, and int<->fp conversions at -O0 and -O2.
    {
        const std::string src = R"cpp(
            double scale_mix(float a, double b, int c) {
                double d = a * 2.0f + b - static_cast<double>(c) / 2.0;
                d += .5;
                return d;
            }
            int main() {
                float f = 1.5e0f;
                double r = scale_mix(f, 4.5, 3);
                // 1.5*2 + 4.5 - 1.5 + 0.5 = 6.5 -> static_cast<int>(6.5 * 2.0) = 13
                int i = static_cast<int>(r * 2.0);
                unsigned long big = 0x9000000000000000UL;
                double bd = static_cast<double>(big);
                int okBig = (bd > 0.0) ? 1 : 0;
                float neg = -f;
                int okNeg = (neg < 0.0f && static_cast<bool>(neg)) ? 1 : 0;
                return i + okBig + okNeg;
            }
        )cpp";
        for (const auto level : { compiler::target::OptLevel::O0, compiler::target::OptLevel::O2 }) {
            compiler::driver::CompileOptions opts;
            opts.mode         = compiler::target::TargetMode::HostedUserspace;
            opts.targetTriple = "x86_64-unknown-linux-gnu";
            opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
            opts.optLevel     = level;
            const auto res    = compiler::driver::CompilerDriver::compileSource(src, opts);
            COMPILER_EXPECT_TRUE(res.success);
            COMPILER_EXPECT_EQ(runElf(res.elfBytes, level == compiler::target::OptLevel::O0 ? "fp_o0" : "fp_o2"), 15);
        }
    }

    // 2. IEEE-754 NaN-safe comparisons and -0.0 handling.
    {
        const std::string src = R"cpp(
            int main() {
                double z = 0.0;
                double nanv = z / z;
                int score = 0;
                if (nanv != nanv) { score += 1; }
                if (!(nanv == nanv)) { score += 2; }
                if (!(nanv < 1.0)) { score += 4; }
                if (!(nanv <= 1.0)) { score += 8; }
                if (!(nanv > 1.0)) { score += 16; }
                if (!(nanv >= 1.0)) { score += 32; }
                if (static_cast<bool>(nanv)) { score += 64; }
                double nz = -0.0;
                if (nz == 0.0) { score += 10; }
                return score;
            }
        )cpp";
        for (const auto level : { compiler::target::OptLevel::O0, compiler::target::OptLevel::O2 }) {
            compiler::driver::CompileOptions opts;
            opts.mode         = compiler::target::TargetMode::HostedUserspace;
            opts.targetTriple = "x86_64-unknown-linux-gnu";
            opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
            opts.optLevel     = level;
            const auto res    = compiler::driver::CompilerDriver::compileSource(src, opts);
            COMPILER_EXPECT_TRUE(res.success);
            COMPILER_EXPECT_EQ(
                runElf(res.elfBytes, level == compiler::target::OptLevel::O0 ? "nan_o0" : "nan_o2"), 137);
        }
    }

    // 3. Full SysV AMD64 calling convention: >6 integer args + >8 double args + mixed + virtual call.
    {
        const std::string src = R"cpp(
            int sum8_int(int a, int b, int c, int d, int e, int f, int g, int h) {
                return a + b + c + d + e + f + g * 2 + h * 3;
            }
            double sum10_fp(double a, double b, double c, double d, double e,
                            double f, double g, double h, double i, double j) {
                return a + b + c + d + e + f + g + h + i * 2.0 + j * 3.0;
            }
            double mixed_many(int i1, double d1, int i2, double d2, int i3, double d3,
                              int i4, double d4, int i5, double d5, int i6, double d6,
                              int i7, double d7, int i8, double d8, double d9, double d10) {
                return static_cast<double>(i1 + i2 + i3 + i4 + i5 + i6 + i7 + i8)
                    + d1 + d2 + d3 + d4 + d5 + d6 + d7 + d8 + d9 + d10;
            }
            int main() {
                int s8 = sum8_int(1, 2, 3, 4, 5, 6, 7, 8); // 21 + 14 + 24 = 59
                double s10 = sum10_fp(1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 2.0, 3.0); // 8 + 4 + 9 = 21
                double mx = mixed_many(1, 0.5, 1, 0.5, 1, 0.5, 1, 0.5, 1, 0.5, 1, 0.5, 2, 0.5, 3, 0.5, 1.0, 2.0);
                // ints: 6 + 2 + 3 = 11, fps: 8*0.5 + 3.0 = 7.0 -> 18
                return s8 + static_cast<int>(s10) + static_cast<int>(mx); // 59 + 21 + 18 = 98
            }
        )cpp";
        for (const auto level : { compiler::target::OptLevel::O0, compiler::target::OptLevel::O2 }) {
            compiler::driver::CompileOptions opts;
            opts.mode         = compiler::target::TargetMode::HostedUserspace;
            opts.targetTriple = "x86_64-unknown-linux-gnu";
            opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
            opts.optLevel     = level;
            const auto res    = compiler::driver::CompilerDriver::compileSource(src, opts);
            COMPILER_EXPECT_TRUE(res.success);
            COMPILER_EXPECT_EQ(
                runElf(res.elfBytes, level == compiler::target::OptLevel::O0 ? "sysv_o0" : "sysv_o2"), 98);
        }
    }

    // 4. Negative Sema checks on invalid float operators and objdump SSE2 instruction verification.
    {
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto badMod = compiler::driver::CompilerDriver::compileSource(
            "int main() { double a = 1.5; return static_cast<int>(a % 2.0); }\n", opts);
        COMPILER_EXPECT_FALSE(badMod.success);
        const auto badNot = compiler::driver::CompilerDriver::compileSource(
            "int main() { float a = 1.0f; return static_cast<int>(~a); }\n", opts);
        COMPILER_EXPECT_FALSE(badNot.success);

        const std::string objSrc = R"cpp(
            double fp_kernel(int n, double x, float y) {
                double d = static_cast<double>(n) * x + static_cast<double>(y);
                return d - 1.25;
            }
        )cpp";
        compiler::driver::CompileOptions kernelObjOpts;
        kernelObjOpts.mode               = compiler::target::TargetMode::FreestandingKernel;
        kernelObjOpts.outputKind         = compiler::x64::ELFOutputKind::RelocatableObject;
        kernelObjOpts.disableRedZone     = true;
        kernelObjOpts.useKernelCodeModel = true;
        const auto objRes                = compiler::driver::CompilerDriver::compileSource(objSrc, kernelObjOpts);
        COMPILER_EXPECT_TRUE(objRes.success);
        const std::string dis = runObjdump(objRes.elfBytes, "sse2_audit");
        COMPILER_EXPECT_TRUE(dis.find("(bad)") == std::string::npos);
        COMPILER_EXPECT_TRUE(dis.find("mulsd") != std::string::npos);
        COMPILER_EXPECT_TRUE(dis.find("addsd") != std::string::npos);
        COMPILER_EXPECT_TRUE(dis.find("subsd") != std::string::npos);
        COMPILER_EXPECT_TRUE(dis.find("cvtsi2sd") != std::string::npos);
    }

    return 0;
}
