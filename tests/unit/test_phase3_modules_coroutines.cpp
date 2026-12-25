/**
 * @file test_phase3_modules_coroutines.cpp
 * @brief Phase 3 unit tests for C++23 modules (.pcm BMI, export/import) and coroutines.
 * @verifies REQ-CPP23-10-01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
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
 * @brief Write an executable ELF64 buffer to a temporary path, run it, and return exit code.
 * @param elfBytes Standalone ELF64 ET_EXEC binary bytes.
 * @param tag Unique filename suffix.
 * @return Child process exit code, or -1 on error.
 */
int runElfExecutable(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase3_mc_" + tag + "_" + std::to_string(getpid()));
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
 * @brief Check whether any recorded diagnostic has the expected DiagnosticId.
 * @param diags Recorded diagnostics list.
 * @param expected Expected diagnostic identifier.
 * @return True if present.
 */
bool hasDiagnostic(const std::vector<compiler::diag::Diagnostic>& diags, compiler::diag::DiagnosticId expected)
{
    for (const compiler::diag::Diagnostic& d : diags) {
        if (d.id == expected) {
            return true;
        }
    }
    return false;
}

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();

    // 1. C++23 module compilation to .pcm BMI and binary import execution.
    const std::string moduleSrc = R"cpp(
        export module math.core;

        int secret_bias() {
            return 7;
        }

        export int add_scaled(int x, int scale) {
            return x * scale + secret_bias();
        }
    )cpp";

    compiler::driver::CompileOptions modOpts;
    modOpts.mode     = compiler::target::TargetMode::HostedUserspace;
    modOpts.emitBmi  = true;
    modOpts.optLevel = compiler::target::OptLevel::O2;

    const compiler::driver::CompileResult modRes = compiler::driver::CompilerDriver::compileSource(moduleSrc, modOpts);
    COMPILER_EXPECT_TRUE(modRes.success);
    COMPILER_EXPECT_TRUE(!modRes.bmiContent.empty());

    compiler::driver::ModuleInterface parsedBmi;
    COMPILER_EXPECT_TRUE(compiler::driver::ModuleInterface::deserialize(modRes.bmiContent, parsedBmi));
    COMPILER_EXPECT_EQ(parsedBmi.moduleName, std::string("math.core"));
    COMPILER_EXPECT_EQ(parsedBmi.privateSymbols.size(), size_t(1));
    COMPILER_EXPECT_EQ(parsedBmi.privateSymbols[0], std::string("secret_bias"));

    // Import via in-memory BMI and execute native binary.
    {
        const std::string consumerSrc = R"cpp(
            import math.core;
            int main() {
                return add_scaled(5, 6);
            }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        appOpts.mode                         = compiler::target::TargetMode::HostedUserspace;
        appOpts.targetTriple                 = "x86_64-unknown-linux-gnu";
        appOpts.outputKind                   = compiler::x64::ELFOutputKind::StaticExecutable;
        appOpts.optLevel                     = compiler::target::OptLevel::O2;
        appOpts.inMemoryModules["math.core"] = modRes.bmiContent;

        const compiler::driver::CompileResult appRes
            = compiler::driver::CompilerDriver::compileSource(consumerSrc, appOpts);
        COMPILER_EXPECT_TRUE(appRes.success);
        COMPILER_EXPECT_EQ(runElfExecutable(appRes.elfBytes, "mod_mem"), 37);
    }

    // Import via filesystem .pcm directory search.
    {
        const std::filesystem::path modDir
            = std::filesystem::temp_directory_path() / ("ccc_pcm_dir_" + std::to_string(getpid()));
        std::filesystem::create_directories(modDir);
        const std::filesystem::path pcmPath = modDir / "math.core.pcm";
        {
            std::ofstream out(pcmPath, std::ios::binary);
            out << modRes.bmiContent;
        }

        const std::string consumerSrc = R"cpp(
            import math.core;
            int main() {
                return add_scaled(3, 9);
            }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        appOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        appOpts.targetTriple = "x86_64-unknown-linux-gnu";
        appOpts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        appOpts.moduleSearchDirs.push_back(modDir.string());

        const compiler::driver::CompileResult appRes
            = compiler::driver::CompilerDriver::compileSource(consumerSrc, appOpts);
        std::error_code ec;
        std::filesystem::remove_all(modDir, ec);

        COMPILER_EXPECT_TRUE(appRes.success);
        COMPILER_EXPECT_EQ(runElfExecutable(appRes.elfBytes, "mod_disk"), 34);
    }

    // Reject missing module import with ModuleNotFound.
    {
        const std::string missingSrc = R"cpp(
            import missing.unit;
            int main() { return 0; }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        const compiler::driver::CompileResult res
            = compiler::driver::CompilerDriver::compileSource(missingSrc, appOpts);
        COMPILER_EXPECT_TRUE(!res.success);
        COMPILER_EXPECT_TRUE(hasDiagnostic(res.diagnostics, compiler::diag::DiagnosticId::ModuleNotFound));
    }

    // Reject access to non-exported module declaration with ModulePrivateAccess.
    {
        const std::string privSrc = R"cpp(
            import math.core;
            int main() {
                return secret_bias();
            }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        appOpts.inMemoryModules["math.core"]      = modRes.bmiContent;
        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(privSrc, appOpts);
        COMPILER_EXPECT_TRUE(!res.success);
        COMPILER_EXPECT_TRUE(hasDiagnostic(res.diagnostics, compiler::diag::DiagnosticId::ModulePrivateAccess));
    }

    // 2. Stackless C++20/23 coroutine generator execution and InvalidCoroutine check.
    {
        const std::string coroSrc = R"cpp(
            #include <coroutine>

            struct Generator {
                struct promise_type {
                    int current_value;
                    Generator get_return_object() {
                        return Generator { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_always initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    std::suspend_always yield_value(int value) {
                        current_value = value;
                        return {};
                    }
                    void return_void() {}
                    void unhandled_exception() {}
                };

                std::coroutine_handle<promise_type> handle;

                bool next() {
                    if (!handle.done()) {
                        handle.resume();
                    }
                    return !handle.done();
                }

                int value() const {
                    return handle.promise().current_value;
                }
            };

            Generator sequence(int count) {
                for (int i = 1; i <= count; ++i) {
                    co_yield i * 2;
                }
                co_return;
            }

            int main() {
                Generator gen = sequence(6);
                int sum = 0;
                while (gen.next()) {
                    sum = sum + gen.value();
                }
                gen.handle.destroy();
                return sum;
            }
        )cpp";

        compiler::driver::CompileOptions coroOpts;
        coroOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        coroOpts.targetTriple = "x86_64-unknown-linux-gnu";
        coroOpts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        coroOpts.optLevel     = compiler::target::OptLevel::O2;
        coroOpts.systemIncludeDirs.push_back(stdlibDir);

        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(coroSrc, coroOpts);
        COMPILER_EXPECT_TRUE(res.success);
        // Sum of 2 + 4 + 6 + 8 + 10 + 12 = 42.
        COMPILER_EXPECT_EQ(runElfExecutable(res.elfBytes, "coro_gen"), 42);
    }

    // Invalid coroutine return type without promise_type must emit InvalidCoroutine.
    {
        const std::string badCoro = R"cpp(
            int not_a_coroutine() {
                co_return 5;
            }
            int main() { return 0; }
        )cpp";
        compiler::driver::CompileOptions opts;
        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(badCoro, opts);
        COMPILER_EXPECT_TRUE(!res.success);
        COMPILER_EXPECT_TRUE(hasDiagnostic(res.diagnostics, compiler::diag::DiagnosticId::InvalidCoroutine));
    }

    return 0;
}
