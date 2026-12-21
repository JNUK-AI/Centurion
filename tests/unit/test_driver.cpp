/**
 * @file test_driver.cpp
 * @brief TDD unit tests for CompilerDriver success and per-stage failure paths.
 * @verifies REQ-ARCH-DRV-01
 * @verifies REQ-CPP23-4.1-01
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

    {
        // Verify __cpp_exceptions and __cpp_rtti synchronize with target flags.
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        opts.inputPath = "flag_macros.cpp";

        const char* bothOn = "#if defined(__cpp_exceptions) && defined(__cpp_rtti)\n"
                             "extern \"C\" int flag_ok() { return 1; }\n"
                             "#else\n"
                             "#error missing_eh_or_rtti_macro\n"
                             "#endif\n";
        COMPILER_EXPECT_TRUE(compiler::CompilerDriver::compileSource(bothOn, opts).success);

        compiler::CompileOptions noEh = opts;
        noEh.noExceptions = true;
        const char* ehOff = "#if !defined(__cpp_exceptions) && defined(__cpp_rtti)\n"
                            "extern \"C\" int flag_ok() { return 1; }\n"
                            "#else\n"
                            "#error bad_eh_macro_state\n"
                            "#endif\n";
        COMPILER_EXPECT_TRUE(compiler::CompilerDriver::compileSource(ehOff, noEh).success);

        compiler::CompileOptions noRtti = opts;
        noRtti.noRtti = true;
        const char* rttiOff = "#if defined(__cpp_exceptions) && !defined(__cpp_rtti)\n"
                              "extern \"C\" int flag_ok() { return 1; }\n"
                              "#else\n"
                              "#error bad_rtti_macro_state\n"
                              "#endif\n";
        COMPILER_EXPECT_TRUE(compiler::CompilerDriver::compileSource(rttiOff, noRtti).success);
    }

    // REQ-CPP23-4.1-01: Hosted vs freestanding conformance, #error/#warning, -Werror, and translation limits.
    {
        compiler::CompileOptions hosted;
        hosted.mode = compiler::TargetMode::HostedUserspace;
        hosted.outputKind = compiler::ELFOutputKind::RelocatableObject;
        hosted.inputPath = "hosted_mode.cpp";
        COMPILER_EXPECT_TRUE(compiler::CompilerDriver::compileSource(
            "#if __STDC_HOSTED__ != 1\n#error bad_hosted\n#endif\nint hosted_ok() { return 1; }\n",
            hosted)
                .success);

        compiler::CompileOptions freestanding;
        freestanding.mode = compiler::TargetMode::FreestandingKernel;
        freestanding.outputKind = compiler::ELFOutputKind::RelocatableObject;
        freestanding.inputPath = "freestanding_mode.cpp";
        COMPILER_EXPECT_TRUE(compiler::CompilerDriver::compileSource(
            "#if __STDC_HOSTED__ != 0\n#error bad_freestanding\n#endif\n"
            "#if defined(__cpp_exceptions) || defined(__cpp_rtti)\n#error bad_freestanding_flags\n#endif\n"
            "extern \"C\" int kernel_ok() { return 2; }\n",
            freestanding)
                .success);

        // #error stops compilation with PreprocessorError.
        const auto errRes = compiler::CompilerDriver::compileSource("#error halt_now\nint f() { return 0; }\n", hosted);
        COMPILER_EXPECT_FALSE(errRes.success);
        COMPILER_EXPECT_TRUE(!errRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(errRes.diagnostics[0].id == compiler::DiagnosticId::PreprocessorError);
        COMPILER_EXPECT_TRUE(errRes.diagnostics[0].severity == compiler::DiagnosticSeverity::Error);

        // #warning succeeds by default with Warning severity, fails under warningsAsErrors (-Werror).
        const auto warnRes = compiler::CompilerDriver::compileSource("#warning soft_note\nint f() { return 0; }\n", hosted);
        COMPILER_EXPECT_TRUE(warnRes.success);
        COMPILER_EXPECT_TRUE(!warnRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(warnRes.diagnostics[0].id == compiler::DiagnosticId::PreprocessorWarning);
        COMPILER_EXPECT_TRUE(warnRes.diagnostics[0].severity == compiler::DiagnosticSeverity::Warning);

        compiler::CompileOptions werror = hosted;
        werror.warningsAsErrors = true;
        const auto werrRes = compiler::CompilerDriver::compileSource("#warning soft_note\nint f() { return 0; }\n", werror);
        COMPILER_EXPECT_FALSE(werrRes.success);
        COMPILER_EXPECT_TRUE(!werrRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(werrRes.diagnostics[0].severity == compiler::DiagnosticSeverity::Error);

        // Discarded [[nodiscard]] call succeeds by default and fails under -Werror.
        const char* ndSrc = "[[nodiscard]] int mustCheck() { return 1; }\nint caller() { mustCheck(); return 0; }\n";
        COMPILER_EXPECT_TRUE(compiler::CompilerDriver::compileSource(ndSrc, hosted).success);
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileSource(ndSrc, werror).success);

        // Verify documented Annex B translation limits.
        COMPILER_EXPECT_EQ(compiler::TranslationLimits::kMaxIncludeDepth, 64u);
        COMPILER_EXPECT_EQ(compiler::TranslationLimits::kMaxMacroExpansionDepth, 64u);
        COMPILER_EXPECT_EQ(compiler::TranslationLimits::kMaxParserNestingDepth, 256u);
        COMPILER_EXPECT_EQ(compiler::TranslationLimits::kMaxTemplateInstantiationDepth, 64u);
        COMPILER_EXPECT_EQ(compiler::TranslationLimits::kMaxConstEvalDepth, 256u);
        COMPILER_EXPECT_EQ(compiler::TranslationLimits::kMaxConstEvalSteps, 100000u);

        // Deeply nested compound statements fail cleanly at kMaxParserNestingDepth.
        std::string deepBlocks = "int f() ";
        for (uint32_t i = 0u; i < 300u; ++i) {
            deepBlocks.append("{ ");
        }
        deepBlocks.append("return 0; ");
        for (uint32_t i = 0u; i < 300u; ++i) {
            deepBlocks.append("} ");
        }
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileSource(deepBlocks, hosted).success);

        // Deeply nested parenthesized expressions fail cleanly at kMaxParserNestingDepth.
        std::string deepParens = "int f() { return ";
        for (uint32_t i = 0u; i < 300u; ++i) {
            deepParens.push_back('(');
        }
        deepParens.push_back('1');
        for (uint32_t i = 0u; i < 300u; ++i) {
            deepParens.push_back(')');
        }
        deepParens.append("; }");
        COMPILER_EXPECT_FALSE(compiler::CompilerDriver::compileSource(deepParens, hosted).success);

        // Infinite recursive class template fails cleanly at kMaxTemplateInstantiationDepth.
        const auto recRes = compiler::CompilerDriver::compileSource(
            "template <int N> struct Rec { Rec<N + 1> next; };\nint f() { Rec<0> r; (void)r; return 0; }\n",
            hosted);
        COMPILER_EXPECT_FALSE(recRes.success);

        // Recursive #include self-inclusion fails cleanly at kMaxIncludeDepth.
        const auto selfInc = std::filesystem::temp_directory_path() / "cc23_self_inc_limit.hpp";
        {
            std::ofstream f(selfInc);
            f << "#include \"" << selfInc.string() << "\"\n";
        }
        const auto incRes = compiler::CompilerDriver::compileSource(
            "#include \"" + selfInc.string() + "\"\nint f() { return 0; }\n",
            hosted);
        std::error_code ec;
        std::filesystem::remove(selfInc, ec);
        COMPILER_EXPECT_FALSE(incRes.success);
        COMPILER_EXPECT_TRUE(!incRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(incRes.diagnostics[0].id == compiler::DiagnosticId::IncludeNotFound);
    }

    return 0;
}
