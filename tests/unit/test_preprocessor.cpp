/**
 * @file test_preprocessor.cpp
 * @brief TDD unit tests for Phase 1 Preprocessor directives, guards, and macros.
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/lex/Preprocessor.hpp"

#include <filesystem>
#include <fstream>

int main()
{
    const auto tmpRoot = std::filesystem::temp_directory_path() / "posixcc_pp_test";
    std::filesystem::create_directories(tmpRoot / "sys");

    {
        std::ofstream h1(tmpRoot / "local.hpp");
        h1 << "#pragma once\n"
           << "#define MAGIC_NUM 42\n"
           << "int from_local() { return MAGIC_NUM; }\n";
        std::ofstream h2(tmpRoot / "sys" / "cstdint");
        h2 << "#pragma once\n"
           << "using u64 = unsigned long;\n";
    }

    {
        compiler::DiagnosticsEngine diag;
        compiler::Preprocessor pp(diag, true);
        pp.addIncludeDir(tmpRoot.string());
        pp.addSystemIncludeDir((tmpRoot / "sys").string());
        pp.defineMacro("ENABLE_BRANCH", "1");

        const std::string src = "#include <cstdint>\n"
                                "#include \"local.hpp\"\n"
                                "#include \"local.hpp\"\n"
                                "#ifdef ENABLE_BRANCH\n"
                                "int ok = __STDC_HOSTED__;\n"
                                "#else\n"
                                "int bad = 999;\n"
                                "#endif\n"
                                "#ifndef UNDEF_ONE\n"
                                "long cppver = __cplusplus;\n"
                                "#endif\n";

        const std::string out = pp.preprocess((tmpRoot / "main.cpp").string(), src);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(out.find("using u64 = unsigned long;") != std::string::npos);
        // local.hpp must expand exactly once due to #pragma once.
        const size_t first = out.find("int from_local()");
        COMPILER_EXPECT_TRUE(first != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int from_local()", first + 1) == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("return 42;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok = 0;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad = 999;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("long cppver = 202302L;") != std::string::npos);
    }

    {
        // Missing include file must emit IncludeNotFound error.
        compiler::DiagnosticsEngine diag;
        compiler::Preprocessor pp(diag, false);
        pp.preprocess("input.cpp", "#include <no_such_header>\n");
        COMPILER_EXPECT_TRUE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(diag.diagnostics()[0].id == compiler::DiagnosticId::IncludeNotFound);
    }

    std::filesystem::remove_all(tmpRoot);
    return 0;
}
