/**
 * @file test_driver.cpp
 * @brief TDD unit tests for CompilerDriver success and per-stage failure paths.
 * @verifies REQ-ARCH-DRV-01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"

#include <filesystem>
#include <fstream>

int main()
{
    {
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::StaticExecutable;

        // Lexer error propagation.
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileSource("int main() { return @; }", opts).success);
        // Parser error propagation.
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileSource("int main() { return ; }", opts).success);
        // Sema error propagation.
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileSource("int main() { return missing; }", opts).success);
        // ELF64 missing entry symbol propagation.
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileSource("int helper() { return 1; }", opts).success);
    }

    {
        compiler::CompileOptions opts;
        opts.inputPath = "/nonexistent_input_path_xyz.cpp";
        opts.outputPath = "/tmp/unused_out.o";
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileFile(opts).success);
    }

    {
        const auto tmpDir = std::filesystem::temp_directory_path();
        const auto inFile = tmpDir / "driver_unit_test.cpp";
        const auto outFile = tmpDir / "driver_unit_test.o";
        {
            std::ofstream f(inFile);
            f << "extern \"C\" int kdrv() { return 3; }\n";
        }

        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::FreestandingKernel;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        opts.inputPath = inFile.string();
        opts.outputPath = outFile.string();
        COMPILER_EXPECT_TRUE(compiler::CompilerDriver::compileFile(opts).success);
        COMPILER_EXPECT_TRUE(std::filesystem::exists(outFile));

        opts.outputPath = "/nonexistent_dir_xyz/out.o";
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileFile(opts).success);

        std::filesystem::remove(inFile);
        std::filesystem::remove(outFile);
    }

    {
        // Verify standalone hosted C++23 compilation resolves all Annex D C compatibility headers.
        const std::filesystem::path stdlibDir = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "stdlib";
        const char* hostedCSrc = "#include <cassert>\n"
                                 "#include <cerrno>\n"
                                 "#include <cfloat>\n"
                                 "#include <climits>\n"
                                 "#include <cmath>\n"
                                 "#include <cstdio>\n"
                                 "#include <cstdlib>\n"
                                 "#include <cstring>\n"
                                 "extern \"C\" int check_c_headers() {\n"
                                 "    assert(INT_MAX > 0);\n"
                                 "    double lim = DBL_MAX;\n"
                                 "    errno = 0;\n"
                                 "    void* p = std::malloc(16UL);\n"
                                 "    std::free(p);\n"
                                 "    unsigned long len = std::strlen(\"cc23\");\n"
                                 "    double r = std::sqrt(16.0);\n"
                                 "    std::printf(\"%lu\\n\", len);\n"
                                 "    return (lim > 0.0 && r > 0.0) ? static_cast<int>(len) : 0;\n"
                                 "}\n";

        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        opts.inputPath = "hosted_c_headers.cpp";
        opts.noStdLibInc = true;
        opts.systemIncludeDirs.push_back(stdlibDir.string());
        const auto res = compiler::CompilerDriver::compileSource(hostedCSrc, opts);
        COMPILER_EXPECT_TRUE(res.success);
    }

    return 0;
}
