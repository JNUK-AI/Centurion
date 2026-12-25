/**
 * @file test_driver.cpp
 * @brief TDD unit tests for CompilerDriver success and per-stage failure paths.
 * @verifies REQ-ARCH-DRV-01
 * @verifies REQ-CPP23-4.1-01
 * @verifies REQ-CPP23-4.1-03
 * @verifies REQ-CPP23-15-03
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"

#include <filesystem>
#include <fstream>

int main()
{
    {
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::StaticExecutable;

        // Lexer error propagation.
        COMPILER_EXPECT_FALSE(
            compiler::driver::CompilerDriver::compileSource("int main() { return @; }", opts).success);
        // Parser error propagation.
        COMPILER_EXPECT_FALSE(compiler::driver::CompilerDriver::compileSource("int main() { return ; }", opts).success);
        // Sema error propagation.
        COMPILER_EXPECT_FALSE(
            compiler::driver::CompilerDriver::compileSource("int main() { return missing; }", opts).success);
        // ELF64 missing entry symbol propagation.
        COMPILER_EXPECT_FALSE(
            compiler::driver::CompilerDriver::compileSource("int helper() { return 1; }", opts).success);
    }

    {
        compiler::driver::CompileOptions opts;
        opts.inputPath  = "/nonexistent_input_path_xyz.cpp";
        opts.outputPath = "/tmp/unused_out.o";
        COMPILER_EXPECT_FALSE(compiler::driver::CompilerDriver::compileFile(opts).success);
    }

    {
        const auto tmpDir  = std::filesystem::temp_directory_path();
        const auto inFile  = tmpDir / "driver_unit_test.cpp";
        const auto outFile = tmpDir / "driver_unit_test.o";
        {
            std::ofstream f(inFile);
            f << "extern \"C\" int kdrv() { return 3; }\n";
        }

        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::FreestandingKernel;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.inputPath  = inFile.string();
        opts.outputPath = outFile.string();
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileFile(opts).success);
        COMPILER_EXPECT_TRUE(std::filesystem::exists(outFile));

        opts.outputPath = "/nonexistent_dir_xyz/out.o";
        COMPILER_EXPECT_FALSE(compiler::driver::CompilerDriver::compileFile(opts).success);

        std::filesystem::remove(inFile);
        std::filesystem::remove(outFile);
    }

    {
        // Verify standalone hosted C++23 compilation resolves all Annex D C compatibility headers.
        const std::filesystem::path stdlibDir
            = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "stdlib";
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
                                 "    unsigned long len = std::strlen(\"ccc\");\n"
                                 "    double r = std::sqrt(16.0);\n"
                                 "    std::printf(\"%lu\\n\", len);\n"
                                 "    return (lim > 0.0 && r > 0.0) ? static_cast<int>(len) : 0;\n"
                                 "}\n";

        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.inputPath    = "hosted_c_headers.cpp";
        opts.noStdLibInc  = true;
        opts.systemIncludeDirs.push_back(stdlibDir.string());
        const auto res = compiler::driver::CompilerDriver::compileSource(hostedCSrc, opts);
        COMPILER_EXPECT_TRUE(res.success);
    }

    {
        // Verify __cpp_exceptions and __cpp_rtti synchronize with target flags.
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.inputPath  = "flag_macros.cpp";

        const char* bothOn = "#if defined(__cpp_exceptions) && defined(__cpp_rtti)\n"
                             "extern \"C\" int flag_ok() { return 1; }\n"
                             "#else\n"
                             "#error missing_eh_or_rtti_macro\n"
                             "#endif\n";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(bothOn, opts).success);

        compiler::driver::CompileOptions noEh = opts;
        noEh.noExceptions                     = true;
        const char* ehOff                     = "#if !defined(__cpp_exceptions) && defined(__cpp_rtti)\n"
                                                "extern \"C\" int flag_ok() { return 1; }\n"
                                                "#else\n"
                                                "#error bad_eh_macro_state\n"
                                                "#endif\n";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(ehOff, noEh).success);

        compiler::driver::CompileOptions noRtti = opts;
        noRtti.noRtti                           = true;
        const char* rttiOff                     = "#if defined(__cpp_exceptions) && !defined(__cpp_rtti)\n"
                                                  "extern \"C\" int flag_ok() { return 1; }\n"
                                                  "#else\n"
                                                  "#error bad_rtti_macro_state\n"
                                                  "#endif\n";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(rttiOff, noRtti).success);
    }

    // REQ-CPP23-4.1-01: Hosted vs freestanding conformance, #error/#warning, -Werror, and translation limits.
    {
        compiler::driver::CompileOptions hosted;
        hosted.mode       = compiler::target::TargetMode::HostedUserspace;
        hosted.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        hosted.inputPath  = "hosted_mode.cpp";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(
            "#if __STDC_HOSTED__ != 1\n#error bad_hosted\n#endif\nint hosted_ok() { return 1; }\n", hosted)
                .success);

        compiler::driver::CompileOptions freestanding;
        freestanding.mode       = compiler::target::TargetMode::FreestandingKernel;
        freestanding.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        freestanding.inputPath  = "freestanding_mode.cpp";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(
            "#if __STDC_HOSTED__ != 0\n#error bad_freestanding\n#endif\n"
            "#if defined(__cpp_exceptions) || defined(__cpp_rtti)\n#error bad_freestanding_flags\n#endif\n"
            "extern \"C\" int kernel_ok() { return 2; }\n",
            freestanding)
                .success);

        // #error stops compilation with PreprocessorError.
        const auto errRes
            = compiler::driver::CompilerDriver::compileSource("#error halt_now\nint f() { return 0; }\n", hosted);
        COMPILER_EXPECT_FALSE(errRes.success);
        COMPILER_EXPECT_TRUE(!errRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(errRes.diagnostics[0].id == compiler::diag::DiagnosticId::PreprocessorError);
        COMPILER_EXPECT_TRUE(errRes.diagnostics[0].severity == compiler::diag::DiagnosticSeverity::Error);

        // #warning succeeds by default with Warning severity, fails under warningsAsErrors (-Werror).
        const auto warnRes
            = compiler::driver::CompilerDriver::compileSource("#warning soft_note\nint f() { return 0; }\n", hosted);
        COMPILER_EXPECT_TRUE(warnRes.success);
        COMPILER_EXPECT_TRUE(!warnRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(warnRes.diagnostics[0].id == compiler::diag::DiagnosticId::PreprocessorWarning);
        COMPILER_EXPECT_TRUE(warnRes.diagnostics[0].severity == compiler::diag::DiagnosticSeverity::Warning);

        compiler::driver::CompileOptions werror = hosted;
        werror.warningsAsErrors                 = true;
        const auto werrRes
            = compiler::driver::CompilerDriver::compileSource("#warning soft_note\nint f() { return 0; }\n", werror);
        COMPILER_EXPECT_FALSE(werrRes.success);
        COMPILER_EXPECT_TRUE(!werrRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(werrRes.diagnostics[0].severity == compiler::diag::DiagnosticSeverity::Error);

        // Discarded [[nodiscard]] call succeeds by default and fails under -Werror.
        const char* ndSrc = "[[nodiscard]] int mustCheck() { return 1; }\nint caller() { mustCheck(); return 0; }\n";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(ndSrc, hosted).success);
        COMPILER_EXPECT_FALSE(compiler::driver::CompilerDriver::compileSource(ndSrc, werror).success);

        // Verify documented Annex B translation limits.
        COMPILER_EXPECT_EQ(compiler::diag::TranslationLimits::kMaxIncludeDepth, 64u);
        COMPILER_EXPECT_EQ(compiler::diag::TranslationLimits::kMaxMacroExpansionDepth, 64u);
        COMPILER_EXPECT_EQ(compiler::diag::TranslationLimits::kMaxParserNestingDepth, 256u);
        COMPILER_EXPECT_EQ(compiler::diag::TranslationLimits::kMaxTemplateInstantiationDepth, 64u);
        COMPILER_EXPECT_EQ(compiler::diag::TranslationLimits::kMaxConstEvalDepth, 256u);
        COMPILER_EXPECT_EQ(compiler::diag::TranslationLimits::kMaxConstEvalSteps, 100000u);

        // Deeply nested compound statements fail cleanly at kMaxParserNestingDepth.
        std::string deepBlocks = "int f() ";
        for (uint32_t i = 0u; i < 300u; ++i) {
            deepBlocks.append("{ ");
        }
        deepBlocks.append("return 0; ");
        for (uint32_t i = 0u; i < 300u; ++i) {
            deepBlocks.append("} ");
        }
        COMPILER_EXPECT_FALSE(compiler::driver::CompilerDriver::compileSource(deepBlocks, hosted).success);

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
        COMPILER_EXPECT_FALSE(compiler::driver::CompilerDriver::compileSource(deepParens, hosted).success);

        // Infinite recursive class template fails cleanly at kMaxTemplateInstantiationDepth.
        const auto recRes = compiler::driver::CompilerDriver::compileSource(
            "template <int N> struct Rec { Rec<N + 1> next; };\nint f() { Rec<0> r; (void)r; return 0; }\n", hosted);
        COMPILER_EXPECT_FALSE(recRes.success);

        // Recursive #include self-inclusion fails cleanly at kMaxIncludeDepth.
        const auto selfInc = std::filesystem::temp_directory_path() / "ccc_self_inc_limit.hpp";
        {
            std::ofstream f(selfInc);
            f << "#include \"" << selfInc.string() << "\"\n";
        }
        const auto incRes = compiler::driver::CompilerDriver::compileSource(
            "#include \"" + selfInc.string() + "\"\nint f() { return 0; }\n", hosted);
        std::error_code ec;
        std::filesystem::remove(selfInc, ec);
        COMPILER_EXPECT_FALSE(incRes.success);
        COMPILER_EXPECT_TRUE(!incRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(incRes.diagnostics[0].id == compiler::diag::DiagnosticId::IncludeNotFound);
    }

    // REQ-CPP23-15-03: End-to-end nested #include origin file and line accuracy.
    {
        const auto tmpDir = std::filesystem::temp_directory_path() / "ccc_drv_linemap_test";
        std::filesystem::create_directories(tmpDir);
        const auto hdrPath  = tmpDir / "nested_err.hpp";
        const auto mainPath = tmpDir / "main_err.cpp";
        {
            std::ofstream hdr(hdrPath);
            hdr << "// line 1\n"
                << "// line 2\n"
                << "int bad_hdr_fn() { return missing_in_hdr; }\n";
        }
        const std::string mainSrc = "#include \"nested_err.hpp\"\n"
                                    "int ok_after_hdr() { return 0; }\n";

        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.inputPath    = mainPath.string();
        opts.includeDirs.push_back(tmpDir.string());

        const auto res = compiler::driver::CompilerDriver::compileSource(mainSrc, opts);
        COMPILER_EXPECT_FALSE(res.success);
        COMPILER_EXPECT_TRUE(!res.diagnostics.empty());
        const auto& diag = res.diagnostics[0];
        COMPILER_EXPECT_TRUE(diag.id == compiler::diag::DiagnosticId::UndeclaredIdentifier);
        COMPILER_EXPECT_EQ(diag.location.line, 3u);
        COMPILER_EXPECT_TRUE(diag.filePath.find("nested_err.hpp") != std::string::npos);

        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
    }

    // REQ-CPP23-4.1-03: Hosted POSIX sysroot search order and freestanding isolation.
    {
        const auto tmpRoot    = std::filesystem::temp_directory_path() / "ccc_drv_sysroot_test";
        const auto fakeUsrInc = tmpRoot / "usr" / "include";
        std::filesystem::create_directories(fakeUsrInc);
        {
            std::ofstream h1(fakeUsrInc / "fake_posix_hdr.h");
            h1 << "int fake_posix_val() { return 77; }\n";
            // Confirm sovereign stdlib/ beats sysroot even if a conflicting name exists.
            std::ofstream h2(fakeUsrInc / "cstdint");
            h2 << "#error sysroot_shadowed_stdlib\n";
        }

        compiler::driver::CompileOptions sysOpts;
        sysOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        sysOpts.targetTriple = "x86_64-unknown-linux-gnu";
        sysOpts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        sysOpts.inputPath    = "sysroot_check.cpp";
        sysOpts.sysroot      = tmpRoot.string();

        const auto sysRes = compiler::driver::CompilerDriver::compileSource(
            "#include <cstdint>\n#include <fake_posix_hdr.h>\nint caller() { return fake_posix_val(); }\n", sysOpts);
        COMPILER_EXPECT_TRUE(sysRes.success);

        // Hosted Linux default discovery locates real POSIX headers without explicit -isystem /usr/include.
        compiler::driver::CompileOptions linuxOpts;
        linuxOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        linuxOpts.targetTriple = "x86_64-unknown-linux-gnu";
        linuxOpts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        linuxOpts.inputPath    = "host_posix_probe.cpp";
        const auto linuxRes    = compiler::driver::CompilerDriver::compileSource(
            "#if !__has_include(<unistd.h>) || !__has_include(<dirent.h>)\n#error missing_posix\n#endif\n"
               "int posix_ok() { return 1; }\n",
            linuxOpts);
        COMPILER_EXPECT_TRUE(linuxRes.success);

        // Freestanding kernel mode remains strictly isolated from host POSIX headers.
        compiler::driver::CompileOptions kernelOpts;
        kernelOpts.mode       = compiler::target::TargetMode::FreestandingKernel;
        kernelOpts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        kernelOpts.inputPath  = "kernel_posix_isolation.cpp";
        const auto kernelRes  = compiler::driver::CompilerDriver::compileSource(
            "#include <unistd.h>\nint kbad() { return 0; }\n", kernelOpts);
        COMPILER_EXPECT_FALSE(kernelRes.success);
        COMPILER_EXPECT_TRUE(!kernelRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(kernelRes.diagnostics[0].id == compiler::diag::DiagnosticId::IncludeNotFound);

        std::error_code ec;
        std::filesystem::remove_all(tmpRoot, ec);
    }

    return 0;
}
