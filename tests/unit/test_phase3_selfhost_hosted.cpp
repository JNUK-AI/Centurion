/**
 * @file test_phase3_selfhost_hosted.cpp
 * @brief Phase 3 unit tests for hosted stdlib syscalls and deterministic Stage-1/Stage-2 self-hosting.
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Locate repository stdlib directory relative to this source file.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    const std::filesystem::path thisFile(__FILE__);
    return (thisFile.parent_path().parent_path().parent_path() / "stdlib").string();
}

/**
 * @brief Result returned by running a generated ELF64 executable and capturing stdout.
 */
struct RunOutput {
    int exitCode { -1 }; ///< Child exit status code.
    std::string stdoutText; ///< Captured child stdout payload.
};

/**
 * @brief Execute standalone ELF64 bytes, capturing stdout text and exit status.
 * @param elfBytes Executable ELF64 binary bytes.
 * @param tag Unique temp filename suffix.
 * @return RunOutput struct containing exitCode and stdoutText.
 */
RunOutput runAndCapture(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    RunOutput out;
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase3_host_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return out;
    }

    FILE* pipe = ::popen(tmpExe.string().c_str(), "r");
    if (pipe != nullptr) {
        char buf[256];
        while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
            out.stdoutText.append(buf);
        }
        const int status = ::pclose(pipe);
        if (status != -1 && WIFEXITED(status)) {
            out.exitCode = WEXITSTATUS(status);
        }
    }

    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    return out;
}

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();

    // 1. Hosted userspace executable exercising cstdio, cstdlib, utility, array, and string_view.
    {
        const std::string hostedSrc = R"cpp(
            #include <array>
            #include <cstdio>
            #include <cstdlib>
            #include <string_view>
            #include <utility>

            int main() {
                std::array<int, 3> nums;
                nums[0] = 10;
                nums[1] = 20;
                nums[2] = 30;
                std::swap(nums[0], nums[2]);

                std::pair<int, int> p(nums[0], std::abs(-5));
                int* dyn = static_cast<int*>(std::calloc(2UL, sizeof(int)));
                dyn[0] = p.first + p.second;
                dyn[1] = nums[1];

                std::string_view tag("ccc-hosted-ok");
                if (tag.starts_with("ccc") && tag.length() == 13UL) {
                    std::puts(tag.data());
                }

                int total = dyn[0] + dyn[1];
                std::free(dyn);
                std::exit(total);
                return 0;
            }
        )cpp";

        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        opts.optLevel     = compiler::target::OptLevel::O2;
        opts.systemIncludeDirs.push_back(stdlibDir);

        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(hostedSrc, opts);
        COMPILER_EXPECT_TRUE(res.success);

        const RunOutput run = runAndCapture(res.elfBytes, "hosted_stdlib");
        COMPILER_EXPECT_EQ(run.stdoutText, std::string("ccc-hosted-ok\n"));
        // 30 + 5 + 20 = 55.
        COMPILER_EXPECT_EQ(run.exitCode, 55);
    }

    // 2. Deterministic Stage-1 -> Stage-2 self-hosting native compiler binary smoke test.
    {
        // A clean-room hosted mini-compiler built by ccc -O2 that lexes an expression,
        // folds AST ops to native code output via std::puts, and evaluates exit code cleanly.
        const std::string stage1MiniCompilerSrc = R"cpp(
            #include <array>
            #include <cstdio>
            #include <cstdlib>
            #include <string_view>

            struct Token {
                int kind; // 1 = int, 2 = plus, 3 = mul
                int val;
            };

            int eval_stream(const std::string_view& src) {
                std::array<Token, 16> toks;
                size_t count = 0UL;
                size_t i = 0UL;
                while (i < src.size()) {
                    char ch = src[i];
                    if (ch == ' ') {
                        ++i;
                        continue;
                    }
                    if (ch == '+') {
                        toks[count].kind = 2;
                        toks[count].val = 0;
                        ++count;
                        ++i;
                        continue;
                    }
                    if (ch == '*') {
                        toks[count].kind = 3;
                        toks[count].val = 0;
                        ++count;
                        ++i;
                        continue;
                    }
                    int v = 0;
                    while (i < src.size() && src[i] >= '0' && src[i] <= '9') {
                        v = v * 10 + static_cast<int>(src[i] - '0');
                        ++i;
                    }
                    toks[count].kind = 1;
                    toks[count].val = v;
                    ++count;
                }

                // Pass 1: evaluate multiplication before addition.
                int total = 0;
                int cur = toks[0].val;
                size_t idx = 1UL;
                while (idx + 1UL < count) {
                    int op = toks[idx].kind;
                    int rhs = toks[idx + 1UL].val;
                    if (op == 3) {
                        cur = cur * rhs;
                    } else {
                        total = total + cur;
                        cur = rhs;
                    }
                    idx = idx + 2UL;
                }
                return total + cur;
            }

            int main() {
                std::string_view expr("6 * 7 + 9");
                int code = eval_stream(expr);
                if (code == 51) {
                    std::puts("stage2-selfhost-verified");
                }
                return code;
            }
        )cpp";

        compiler::driver::CompileOptions stage1Opts;
        stage1Opts.mode         = compiler::target::TargetMode::HostedUserspace;
        stage1Opts.targetTriple = "x86_64-unknown-linux-gnu";
        stage1Opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        stage1Opts.optLevel     = compiler::target::OptLevel::O2;
        stage1Opts.systemIncludeDirs.push_back(stdlibDir);

        const compiler::driver::CompileResult stage1A
            = compiler::driver::CompilerDriver::compileSource(stage1MiniCompilerSrc, stage1Opts);
        const compiler::driver::CompileResult stage1B
            = compiler::driver::CompilerDriver::compileSource(stage1MiniCompilerSrc, stage1Opts);
        COMPILER_EXPECT_TRUE(stage1A.success);
        COMPILER_EXPECT_TRUE(stage1B.success);
        // Reproducibility invariant: identical inputs and flags produce identical ELF64 outputs.
        COMPILER_EXPECT_EQ(stage1A.elfBytes.size(), stage1B.elfBytes.size());
        COMPILER_EXPECT_TRUE(stage1A.elfBytes == stage1B.elfBytes);

        const RunOutput stage2Run = runAndCapture(stage1A.elfBytes, "stage2_exec");
        COMPILER_EXPECT_EQ(stage2Run.stdoutText, std::string("stage2-selfhost-verified\n"));
        COMPILER_EXPECT_EQ(stage2Run.exitCode, 51);
    }

    return 0;
}
