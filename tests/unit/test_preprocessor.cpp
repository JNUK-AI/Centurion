/**
 * @file test_preprocessor.cpp
 * @brief TDD unit tests for Phase 1 Preprocessor directives, guards, and macros.
 * @verifies REQ-CPP23-15-01
 * @verifies REQ-CPP23-15-02
 * @verifies REQ-CPP23-15-03
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/lex/Preprocessor.hpp"

#include <filesystem>
#include <fstream>

int main()
{
    const auto tmpRoot = std::filesystem::temp_directory_path() / "cc23_pp_test";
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

    {
        // Verify __has_include and stdlib/version feature-test macros.
        compiler::DiagnosticsEngine diag;
        compiler::Preprocessor pp(diag, false);
        pp.addIncludeDir(tmpRoot.string());
        pp.addSystemIncludeDir((tmpRoot / "sys").string());
        const auto repoStdlib = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "stdlib";
        pp.addSystemIncludeDir(repoStdlib.string());

        const std::string src = "#ifdef __has_include\n"
                                "int has_macro_ifdef = 1;\n"
                                "#else\n"
                                "int has_macro_ifdef = 0;\n"
                                "#endif\n"
                                "#ifndef __has_include\n"
                                "int bad_ifndef = 1;\n"
                                "#endif\n"
                                "#if defined(__has_include) && __has_include(<cstdint>) && __has_include(\"local.hpp\")\n"
                                "int found_headers = 1;\n"
                                "#else\n"
                                "int found_headers = 0;\n"
                                "#endif\n"
                                "#if __has_include(<no_such_header_xyz>) || __has_include(\"missing_local.hpp\")\n"
                                "int bad_missing = 1;\n"
                                "#else\n"
                                "int ok_missing = 1;\n"
                                "#endif\n"
                                "#if __has_include(<version>)\n"
                                "#include <version>\n"
                                "#endif\n"
                                "long exp_macro = __cpp_lib_expected;\n"
                                "long opt_macro = __cpp_lib_optional;\n"
                                "long bit_macro = __cpp_lib_bit_cast;\n"
                                "long inv_macro = __cpp_lib_invoke_r;\n"
                                "#if defined(__cpp_lib_ranges_zip) || defined(__cpp_lib_algorithms_as_dispensers)\n"
                                "int bad_unimpl_macro = 1;\n"
                                "#else\n"
                                "int ok_unimpl_macro = 1;\n"
                                "#endif\n";

        const std::string out = pp.preprocess((tmpRoot / "check_has_inc.cpp").string(), src);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(out.find("int has_macro_ifdef = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_ifndef = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int found_headers = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_missing = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_missing = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("long exp_macro = 202211L;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("long opt_macro = 202110L;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("long bit_macro = 201806L;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("long inv_macro = 202106L;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_unimpl_macro = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_unimpl_macro = 1;") != std::string::npos);
    }

    {
        // Stage 2 M2.1: #warning, #line, __FILE__, __LINE__, __COUNTER__, __VA_OPT__, __has_cpp_attribute, _Pragma, computed #include, alt ops, raw string #.
        compiler::DiagnosticsEngine diag;
        compiler::Preprocessor pp(diag, false);
        pp.addIncludeDir(tmpRoot.string());
        pp.addSystemIncludeDir((tmpRoot / "sys").string());

        const std::string src = "#warning \"check me\"\n"
                                "#line 200 \"virtual.cpp\"\n"
                                "int line_val = __LINE__;\n"
                                "const char* file_val = __FILE__;\n"
                                "int c0 = __COUNTER__;\n"
                                "int c1 = __COUNTER__;\n"
                                "#define LOG(fmt, ...) call(fmt __VA_OPT__(,) __VA_ARGS__)\n"
                                "int v0 = LOG(\"a\");\n"
                                "int v1 = LOG(\"b\", 1, 2);\n"
                                "#ifdef __has_cpp_attribute\n"
                                "#if __has_cpp_attribute(nodiscard) && __has_cpp_attribute(assume) >= 202207L && !__has_cpp_attribute(unknown_attr)\n"
                                "int attr_ok = 1;\n"
                                "#endif\n"
                                "#endif\n"
                                "_Pragma(\"once\")\n"
                                "_Pragma(\"GCC diagnostic push\")\n"
                                "#define INC_HDR \"local.hpp\"\n"
                                "#include INC_HDR\n"
                                "#if (1 and 1) and (not 0) and ((3 bitand 1) not_eq 0)\n"
                                "int alt_ok = 1;\n"
                                "#endif\n"
                                "const char* raw_hash = R\"(\n#error must not trigger\n)\";\n"
                                "#define STR_NORM(x) #x\n"
                                "#define PASTE(a, b) a ## b\n"
                                "const char* sn = STR_NORM(a   b   c);\n"
                                "int PASTE(var_, 1) = PASTE(0x, FF);\n";

        const std::string out = pp.preprocess((tmpRoot / "m21.cpp").string(), src);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        bool sawWarning = false;
        for (const auto& d : diag.diagnostics()) {
            if (d.id == compiler::DiagnosticId::PreprocessorWarning
                && d.severity == compiler::DiagnosticSeverity::Warning) {
                sawWarning = true;
            }
        }
        COMPILER_EXPECT_TRUE(sawWarning);
        COMPILER_EXPECT_TRUE(out.find("int line_val = 200;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("const char* file_val = \"virtual.cpp\";") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int c0 = 0;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int c1 = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int v0 = call(\"a\" );") != std::string::npos
            || out.find("int v0 = call(\"a\");") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int v1 = call(\"b\" , 1, 2);") != std::string::npos
            || out.find("int v1 = call(\"b\", 1, 2);") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int attr_ok = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int from_local()") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int alt_ok = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("#error must not trigger") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("const char* sn = \"a b c\";") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int var_1 = 0xFF;") != std::string::npos);
    }

    {
        // Verify #include_next and __has_include_next chaining across system include directories.
        std::filesystem::create_directories(tmpRoot / "inc1");
        std::filesystem::create_directories(tmpRoot / "inc2");
        {
            std::ofstream f1(tmpRoot / "inc1" / "chained.h");
            f1 << "#if defined(__has_include_next) && __has_include_next(<chained.h>)\n"
               << "#include_next <chained.h>\n"
               << "int from_inc1 = 1;\n"
               << "#else\n"
               << "int bad_inc1 = 1;\n"
               << "#endif\n";
            std::ofstream f2(tmpRoot / "inc2" / "chained.h");
            f2 << "#if __has_include_next(<chained.h>)\n"
               << "int bad_inc2 = 1;\n"
               << "#else\n"
               << "int from_inc2 = 2;\n"
               << "#endif\n";
            std::ofstream f3(tmpRoot / "inc1" / "only_once.h");
            f3 << "#if __has_include_next(<only_once.h>)\n"
               << "int bad_only_once = 1;\n"
               << "#else\n"
               << "int ok_only_once = 1;\n"
               << "#endif\n";
        }
        compiler::DiagnosticsEngine diag;
        compiler::Preprocessor pp(diag, false);
        pp.addSystemIncludeDir((tmpRoot / "inc1").string());
        pp.addSystemIncludeDir((tmpRoot / "inc2").string());

        const std::string src = "#include <chained.h>\n"
                                "#include <only_once.h>\n";
        const std::string out = pp.preprocess((tmpRoot / "chain_main.cpp").string(), src);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(out.find("int from_inc1 = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int from_inc2 = 2;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_only_once = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("bad_inc1") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("bad_inc2") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("bad_only_once") == std::string::npos);
    }

    {
        // Verify __has_builtin advertises all Phase 6 C++23 compiler intrinsics.
        compiler::DiagnosticsEngine diag;
        compiler::Preprocessor pp(diag, false);
        const std::string src = "#if __has_builtin(__builtin_is_constant_evaluated)"
                                " && __has_builtin(__builtin_addressof)"
                                " && __has_builtin(__underlying_type)"
                                " && __has_builtin(__builtin_unreachable)"
                                " && __has_builtin(__builtin_FILE)"
                                " && __has_builtin(__builtin_LINE)"
                                " && __has_builtin(__builtin_FUNCTION)"
                                " && __has_builtin(__builtin_COLUMN)"
                                " && __has_builtin(__is_trivially_constructible)"
                                " && __has_builtin(__is_trivially_assignable)"
                                " && __has_builtin(__is_trivially_destructible)"
                                " && __has_builtin(__has_unique_object_representations)"
                                " && __has_builtin(__is_layout_compatible)"
                                " && __has_builtin(__is_pointer_interconvertible_base_of)"
                                " && __has_builtin(__builtin_is_implicit_lifetime)"
                                " && __has_builtin(__reference_constructs_from_temporary)"
                                " && __has_builtin(__reference_converts_from_temporary)"
                                " && __has_builtin(__is_function)\n"
                                "int phase6_builtins_ok = 1;\n"
                                "#else\n"
                                "int phase6_builtins_ok = 0;\n"
                                "#endif\n";
        const std::string out = pp.preprocess("builtins_probe.cpp", src);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(out.find("int phase6_builtins_ok = 1;") != std::string::npos);
    }

    {
        // REQ-CPP23-15-02: #elifdef/#elifndef, macro-expanded __has_include/__has_cpp_attribute, and core __cpp_* macros.
        compiler::DiagnosticsEngine diag;
        compiler::Preprocessor pp(diag, false);
        pp.addIncludeDir(tmpRoot.string());
        pp.addSystemIncludeDir((tmpRoot / "sys").string());
        pp.defineMacro("DEF_A", "1");
        pp.defineMacro("TEMP_FLAG", "1");
        pp.undefineMacro("TEMP_FLAG");

        const std::string src = "#ifdef TEMP_FLAG\n"
                                "int bad_undef = 1;\n"
                                "#else\n"
                                "int ok_undef = 1;\n"
                                "#endif\n"
                                "#ifdef UNDEF_X\n"
                                "int bad_c1 = 1;\n"
                                "#elifdef DEF_A\n"
                                "int ok_elifdef = 1;\n"
                                "#elifndef UNDEF_Y\n"
                                "int bad_c1_else = 1;\n"
                                "#else\n"
                                "int bad_c1_final = 1;\n"
                                "#endif\n"
                                "#ifdef UNDEF_1\n"
                                "int bad_c2_a = 1;\n"
                                "#elifdef UNDEF_2\n"
                                "int bad_c2_b = 1;\n"
                                "#elifndef UNDEF_3\n"
                                "int ok_elifndef = 1;\n"
                                "#else\n"
                                "int bad_c2_else = 1;\n"
                                "#endif\n"
                                "#if 0\n"
                                "#ifdef UNDEF_Z\n"
                                "#warning \"must_not_fire\"\n"
                                "#elifndef UNDEF_Z\n"
                                "#warning \"must_not_fire\"\n"
                                "int bad_inactive = 1;\n"
                                "#endif\n"
                                "#endif\n"
                                "#define TEST_SYS_HDR <cstdint>\n"
                                "#define TEST_LOCAL_HDR \"local.hpp\"\n"
                                "#define TEST_MISSING_HDR <missing_xyz_hdr>\n"
                                "#define TEST_ATTR nodiscard\n"
                                "#if __has_include(TEST_SYS_HDR) && __has_include(TEST_LOCAL_HDR) && !__has_include(TEST_MISSING_HDR)\n"
                                "int ok_macro_has_inc = 1;\n"
                                "#else\n"
                                "int bad_macro_has_inc = 1;\n"
                                "#endif\n"
                                "#if __has_cpp_attribute(TEST_ATTR) == 201907L && __has_cpp_attribute(vendor::unknown) == 0\n"
                                "int ok_macro_has_attr = 1;\n"
                                "#else\n"
                                "int bad_macro_has_attr = 1;\n"
                                "#endif\n"
                                "#if __cpp_alias_templates == 200704L"
                                " && __cpp_attributes == 200809L"
                                " && __cpp_binary_literals == 201304L"
                                " && __cpp_char8_t == 201811L"
                                " && __cpp_concepts == 202002L"
                                " && __cpp_consteval == 201811L"
                                " && __cpp_constexpr == 201304L"
                                " && __cpp_constinit == 201907L"
                                " && __cpp_decltype == 200707L"
                                " && __cpp_deduction_guides == 201703L"
                                " && __cpp_delegating_constructors == 200604L"
                                " && __cpp_exceptions == 199711L"
                                " && __cpp_fold_expressions == 201603L"
                                " && __cpp_if_constexpr == 201606L"
                                " && __cpp_if_consteval == 202106L"
                                " && __cpp_impl_coroutine == 201902L"
                                " && __cpp_initializer_lists == 200806L"
                                " && __cpp_inline_variables == 201606L"
                                " && __cpp_lambdas == 200907L"
                                " && __cpp_modules == 201907L"
                                " && __cpp_nested_namespace_definitions == 201411L"
                                " && __cpp_nsdmi == 200809L"
                                " && __cpp_range_based_for == 201603L"
                                " && __cpp_raw_strings == 200710L"
                                " && __cpp_return_type_deduction == 201304L"
                                " && __cpp_rtti == 199711L"
                                " && __cpp_rvalue_references == 200610L"
                                " && __cpp_size_t_suffix == 202011L"
                                " && __cpp_static_assert == 201411L"
                                " && __cpp_structured_bindings == 201606L"
                                " && __cpp_using_enum == 201907L"
                                " && __cpp_variable_templates == 201304L"
                                " && __cpp_variadic_templates == 200704L\n"
                                "int ok_core_macros = 1;\n"
                                "#else\n"
                                "int bad_core_macros = 1;\n"
                                "#endif\n"
                                "#if defined(__cpp_explicit_this_parameter)"
                                " || defined(__cpp_multidimensional_subscript)"
                                " || defined(__cpp_auto_cast)"
                                " || defined(__cpp_static_call_operator)"
                                " || defined(__cpp_conditional_explicit)"
                                " || defined(__cpp_constexpr_dynamic_alloc)"
                                " || defined(__cpp_named_character_escapes)"
                                " || defined(__cpp_noexcept_function_type)\n"
                                "int bad_unimpl_core = 1;\n"
                                "#else\n"
                                "int ok_unimpl_core = 1;\n"
                                "#endif\n";

        const std::string out = pp.preprocess((tmpRoot / "req_15_02.cpp").string(), src);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        for (const auto& d : diag.diagnostics()) {
            COMPILER_EXPECT_FALSE(d.id == compiler::DiagnosticId::PreprocessorWarning);
        }
        COMPILER_EXPECT_TRUE(out.find("int ok_undef = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_undef = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_elifdef = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_c1") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_elifndef = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_c2") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_inactive = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_macro_has_inc = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_macro_has_inc = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_macro_has_attr = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_macro_has_attr = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_core_macros = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_core_macros = 1;") == std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int ok_unimpl_core = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(out.find("int bad_unimpl_core = 1;") == std::string::npos);

        // Freestanding mode must omit __cpp_exceptions and __cpp_rtti while keeping core features.
        compiler::DiagnosticsEngine fsDiag;
        compiler::Preprocessor fsPp(fsDiag, true);
        const std::string fsSrc = "#if !defined(__cpp_exceptions) && !defined(__cpp_rtti)"
                                  " && __cpp_concepts == 202002L && __cpp_if_consteval == 202106L\n"
                                  "int fs_macros_ok = 1;\n"
                                  "#else\n"
                                  "int fs_macros_bad = 1;\n"
                                  "#endif\n";
        const std::string fsOut = fsPp.preprocess("fs_macros.cpp", fsSrc);
        COMPILER_EXPECT_FALSE(fsDiag.hasErrors());
        COMPILER_EXPECT_TRUE(fsOut.find("int fs_macros_ok = 1;") != std::string::npos);
        COMPILER_EXPECT_TRUE(fsOut.find("int fs_macros_bad = 1;") == std::string::npos);
    }

    // REQ-CPP23-15-03: Source-map fidelity across nested #include, line splicing, and #line directives.
    {
        const auto innerHdr = tmpRoot / "inner_map.hpp";
        const auto outerHdr = tmpRoot / "outer_map.hpp";
        {
            std::ofstream inner(innerHdr);
            inner << "// inner line 1\n"
                  << "int inner_sym = 10;\n"
                  << "#error inner_boom\n";
            std::ofstream outer(outerHdr);
            outer << "// outer line 1\n"
                  << "#include \"inner_map.hpp\"\n"
                  << "int outer_sym = 20;\n";
        }
        const std::string rootSrc = "int before_inc = 0;\n"
                                    "#include \"outer_map.hpp\"\n"
                                    "int spliced = \\\n"
                                    "    30;\n"
                                    "int after_splice = 40;\n"
                                    "#line 500 \"gen.cpp\"\n"
                                    "int remapped = 50;\n";

        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        diag.setSourceManager(&sm);
        compiler::Preprocessor pp(diag, false, &sm);
        pp.addIncludeDir(tmpRoot.string());

        const std::string rootPath = (tmpRoot / "root_map.cpp").string();
        const std::string expanded = pp.preprocess(rootPath, rootSrc);
        const uint32_t rootId = sm.addFile(rootPath, expanded);
        pp.populateLineMap(sm, rootId, 0u);

        auto locateSubstr = [&](std::string_view needle) -> compiler::SourceLocation {
            const size_t pos = expanded.find(needle);
            if (pos == std::string::npos) {
                return compiler::SourceLocation { };
            }
            return sm.resolveLocation(rootId, static_cast<uint32_t>(pos));
        };

        const auto locBefore = locateSubstr("int before_inc");
        COMPILER_EXPECT_TRUE(locBefore.isValid());
        COMPILER_EXPECT_EQ(sm.filePath(locBefore.fileId), std::string_view(rootPath));
        COMPILER_EXPECT_EQ(locBefore.line, 1u);

        const auto locInner = locateSubstr("int inner_sym");
        COMPILER_EXPECT_TRUE(locInner.isValid());
        COMPILER_EXPECT_TRUE(sm.filePath(locInner.fileId).find("inner_map.hpp") != std::string::npos);
        COMPILER_EXPECT_EQ(locInner.line, 2u);

        const auto locOuter = locateSubstr("int outer_sym");
        COMPILER_EXPECT_TRUE(locOuter.isValid());
        COMPILER_EXPECT_TRUE(sm.filePath(locOuter.fileId).find("outer_map.hpp") != std::string::npos);
        COMPILER_EXPECT_EQ(locOuter.line, 3u);

        const auto locSpliced = locateSubstr("int spliced");
        COMPILER_EXPECT_TRUE(locSpliced.isValid());
        COMPILER_EXPECT_EQ(sm.filePath(locSpliced.fileId), std::string_view(rootPath));
        COMPILER_EXPECT_EQ(locSpliced.line, 3u);

        const auto locAfterSplice = locateSubstr("int after_splice");
        COMPILER_EXPECT_TRUE(locAfterSplice.isValid());
        COMPILER_EXPECT_EQ(sm.filePath(locAfterSplice.fileId), std::string_view(rootPath));
        COMPILER_EXPECT_EQ(locAfterSplice.line, 5u);

        const auto locRemapped = locateSubstr("int remapped");
        COMPILER_EXPECT_TRUE(locRemapped.isValid());
        COMPILER_EXPECT_EQ(sm.filePath(locRemapped.fileId), std::string_view("gen.cpp"));
        COMPILER_EXPECT_EQ(locRemapped.line, 500u);

        COMPILER_EXPECT_TRUE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(diag.diagnostics()[0].id == compiler::DiagnosticId::PreprocessorError);
        COMPILER_EXPECT_EQ(diag.diagnostics()[0].location.line, 3u);
        COMPILER_EXPECT_TRUE(diag.diagnostics()[0].filePath.find("inner_map.hpp") != std::string::npos);

        // Multiline block comment opened on a #define line must not leak text into output.
        compiler::DiagnosticsEngine comDiag;
        compiler::Preprocessor comPp(comDiag, false);
        const std::string comSrc = "#define FLAG 1 /* comment line 1\n"
                                   "    comment tail */\n"
                                   "/** Doxygen\n"
                                   " * still comment */\n"
                                   "int flag_val = FLAG;\n";
        const std::string comOut = comPp.preprocess("com_test.cpp", comSrc);
        COMPILER_EXPECT_FALSE(comDiag.hasErrors());
        COMPILER_EXPECT_TRUE(comOut.find("comment tail") == std::string::npos);
        COMPILER_EXPECT_TRUE(comOut.find("/** Doxygen") != std::string::npos);
        COMPILER_EXPECT_TRUE(comOut.find("still comment */") != std::string::npos);
        COMPILER_EXPECT_TRUE(comOut.find("int flag_val = 1;") != std::string::npos);
    }

    std::filesystem::remove_all(tmpRoot);
    return 0;
}
