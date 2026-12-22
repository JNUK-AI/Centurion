cmake_minimum_required(VERSION 3.24)
project(Centurion LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(COMPILER_ENABLE_DOC_WARNINGS "Enable Clang documentation warnings" OFF)
option(COMPILER_ENABLE_COVERAGE "Enable GCC gcov line and branch coverage instrumentation" OFF)

add_library(compiler_options INTERFACE)
target_include_directories(compiler_options INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(compiler_options INTERFACE cxx_std_23)
target_compile_options(
    compiler_options
    INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Werror
        $<$<AND:$<BOOL:${COMPILER_ENABLE_DOC_WARNINGS}>,$<CXX_COMPILER_ID:Clang>>:-Wdocumentation;-Wdocumentation-unknown-command;-fcomment-block-commands=satisfies,verifies>
        $<$<AND:$<BOOL:${COMPILER_ENABLE_COVERAGE}>,$<CXX_COMPILER_ID:GNU>>:-O0;-g;--coverage;-fno-exceptions>
)
target_link_options(
    compiler_options
    INTERFACE
        $<$<AND:$<BOOL:${COMPILER_ENABLE_COVERAGE}>,$<CXX_COMPILER_ID:GNU>>:--coverage>
)

add_library(compiler_target STATIC src/target/TargetInfo.cpp)
target_link_libraries(compiler_target PUBLIC compiler_options)

add_library(compiler_diag STATIC
    src/diag/SourceManager.cpp
    src/diag/Diagnostics.cpp
)
target_link_libraries(compiler_diag PUBLIC compiler_options)

add_library(compiler_lex STATIC
    src/lex/Lexer.cpp
    src/lex/Preprocessor.cpp
)
target_link_libraries(compiler_lex PUBLIC compiler_options compiler_diag)

add_library(compiler_parse STATIC
    src/parse/AST.cpp
    src/parse/TypeSystem.cpp
    src/parse/Parser.cpp
    src/parse/ParserDecl.cpp
    src/parse/ParserStmt.cpp
    src/parse/ParserExpr.cpp
    src/parse/ParserInit.cpp
    src/parse/ASTVerifier.cpp
)
target_link_libraries(compiler_parse PUBLIC compiler_options compiler_lex compiler_diag)

add_library(compiler_sema STATIC
    src/sema/Sema.cpp
    src/sema/SemaLookup.cpp
    src/sema/SemaOverload.cpp
    src/sema/SemaClass.cpp
    src/sema/SemaTemplateDeduct.cpp
    src/sema/SemaTemplateInstantiate.cpp
    src/sema/SemaConcepts.cpp
    src/sema/SemaConstEval.cpp
)
target_link_libraries(compiler_sema PUBLIC compiler_options compiler_parse compiler_target compiler_diag)

add_library(compiler_hir STATIC
    src/hir/ABIInfo.cpp
    src/hir/HIRClassABI.cpp
    src/hir/HIRExpr.cpp
    src/hir/HIRStmt.cpp
    src/hir/HIRDecl.cpp
    src/hir/HIRVerifier.cpp
)
target_link_libraries(compiler_hir PUBLIC compiler_options compiler_parse compiler_target compiler_diag)

add_library(compiler_ssa STATIC
    src/ssa/SSA.cpp
    src/ssa/SSAOptimizer.cpp
    src/ssa/SSAVerifier.cpp
)
target_link_libraries(compiler_ssa PUBLIC compiler_options compiler_hir compiler_diag)

add_library(compiler_x64 STATIC
    src/x64/X64Machine.cpp
    src/x64/MIRVerifier.cpp
    src/x64/X64Encoder.cpp
    src/x64/ELF64Writer.cpp
)
target_link_libraries(compiler_x64 PUBLIC compiler_options compiler_ssa compiler_target compiler_diag)

add_library(compiler_driver STATIC src/driver/CompilerDriver.cpp)
target_link_libraries(compiler_driver PUBLIC
    compiler_options
    compiler_target
    compiler_diag
    compiler_lex
    compiler_parse
    compiler_sema
    compiler_hir
    compiler_ssa
    compiler_x64
)
target_compile_definitions(compiler_driver PRIVATE
    COMPILER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    COMPILER_RUNTIME_OBJ_PATH="${CMAKE_CURRENT_BINARY_DIR}/cc23_cxxabi.o"
)

add_executable(cc23 src/driver/main.cpp)
target_link_libraries(cc23 PRIVATE compiler_driver)

add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/cc23_cxxabi.o"
    COMMAND $<TARGET_FILE:cc23>
        --mode=hosted
        --target=x86_64-unknown-victorios
        -mno-red-zone
        -nostdlibinc
        -O2
        -c "${CMAKE_CURRENT_SOURCE_DIR}/runtime/cxxabi_runtime.cpp"
        -o "${CMAKE_CURRENT_BINARY_DIR}/cc23_cxxabi.o"
    DEPENDS cc23 "${CMAKE_CURRENT_SOURCE_DIR}/runtime/cxxabi_runtime.cpp"
    COMMENT "Building Centurion C++23 ABI runtime object (cc23_cxxabi.o)"
    VERBATIM
)
add_custom_target(cc23_runtime ALL
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/cc23_cxxabi.o"
)

enable_testing()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(test_target_and_diag tests/unit/test_target_and_diag.cpp)
target_link_libraries(test_target_and_diag PRIVATE compiler_target compiler_diag)
add_test(NAME unit.target_and_diag COMMAND test_target_and_diag)

add_executable(test_lexer_parser tests/unit/test_lexer_parser.cpp)
target_link_libraries(test_lexer_parser PRIVATE compiler_parse compiler_lex compiler_diag)
add_test(NAME unit.lexer_parser COMMAND test_lexer_parser)

add_executable(test_type_system tests/unit/test_type_system.cpp)
target_link_libraries(test_type_system PRIVATE compiler_hir compiler_parse compiler_lex compiler_target compiler_diag)
add_test(NAME unit.type_system COMMAND test_type_system)

add_executable(test_parser_cpp23 tests/unit/test_parser_cpp23.cpp)
target_link_libraries(test_parser_cpp23 PRIVATE compiler_driver)
add_test(NAME unit.parser_cpp23 COMMAND test_parser_cpp23)

add_executable(test_preprocessor tests/unit/test_preprocessor.cpp)
target_link_libraries(test_preprocessor PRIVATE compiler_lex compiler_diag)
add_test(NAME unit.preprocessor COMMAND test_preprocessor)

add_executable(test_sema_hir tests/unit/test_sema_hir.cpp)
target_link_libraries(test_sema_hir PRIVATE compiler_sema compiler_hir compiler_parse compiler_lex compiler_target compiler_diag)
add_test(NAME unit.sema_hir COMMAND test_sema_hir)

add_executable(test_sema_lookup_overload tests/unit/test_sema_lookup_overload.cpp)
target_link_libraries(test_sema_lookup_overload PRIVATE compiler_driver)
target_compile_definitions(test_sema_lookup_overload PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_sema_lookup_overload cc23_runtime)
add_test(NAME unit.sema_lookup_overload COMMAND test_sema_lookup_overload)

add_executable(test_sema_class_model tests/unit/test_sema_class_model.cpp)
target_link_libraries(test_sema_class_model PRIVATE compiler_driver)
target_compile_definitions(test_sema_class_model PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_sema_class_model cc23_runtime)
add_test(NAME unit.sema_class_model COMMAND test_sema_class_model)

add_executable(test_sema_templates_concepts tests/unit/test_sema_templates_concepts.cpp)
target_link_libraries(test_sema_templates_concepts PRIVATE compiler_driver)
target_compile_definitions(test_sema_templates_concepts PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_sema_templates_concepts cc23_runtime)
add_test(NAME unit.sema_templates_concepts COMMAND test_sema_templates_concepts)

add_executable(test_sema_consteval tests/unit/test_sema_consteval.cpp)
target_link_libraries(test_sema_consteval PRIVATE compiler_driver)
target_compile_definitions(test_sema_consteval PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_test(NAME unit.sema_consteval COMMAND test_sema_consteval)

add_executable(test_ssa_verifier tests/unit/test_ssa_verifier.cpp)
target_link_libraries(test_ssa_verifier PRIVATE compiler_ssa compiler_hir compiler_sema compiler_parse compiler_lex compiler_target compiler_diag)
add_test(NAME unit.ssa_verifier COMMAND test_ssa_verifier)

add_executable(test_x64_mir_elf tests/unit/test_x64_mir_elf.cpp)
target_link_libraries(test_x64_mir_elf PRIVATE compiler_x64 compiler_ssa compiler_hir compiler_sema compiler_parse compiler_lex compiler_target compiler_diag)
add_test(NAME unit.x64_mir_elf COMMAND test_x64_mir_elf)

add_executable(test_driver tests/unit/test_driver.cpp)
target_link_libraries(test_driver PRIVATE compiler_driver)
add_test(NAME unit.driver COMMAND test_driver)

add_executable(test_phase1_frontend tests/unit/test_phase1_frontend.cpp)
target_link_libraries(test_phase1_frontend PRIVATE compiler_driver)
add_test(NAME unit.phase1_frontend COMMAND test_phase1_frontend)

add_executable(test_phase1_backend tests/unit/test_phase1_backend.cpp)
target_link_libraries(test_phase1_backend PRIVATE compiler_driver)
add_test(NAME unit.phase1_backend COMMAND test_phase1_backend)

add_executable(test_phase2_cpp23_frontend tests/unit/test_phase2_cpp23_frontend.cpp)
target_link_libraries(test_phase2_cpp23_frontend PRIVATE compiler_driver)
add_test(NAME unit.phase2_cpp23_frontend COMMAND test_phase2_cpp23_frontend)

add_executable(test_phase2_itanium_abi tests/unit/test_phase2_itanium_abi.cpp)
target_link_libraries(test_phase2_itanium_abi PRIVATE compiler_driver)
add_dependencies(test_phase2_itanium_abi cc23_runtime)
add_test(NAME unit.phase2_itanium_abi COMMAND test_phase2_itanium_abi)

add_executable(test_phase3_ssa_optimizer tests/unit/test_phase3_ssa_optimizer.cpp)
target_link_libraries(test_phase3_ssa_optimizer PRIVATE compiler_driver)
add_dependencies(test_phase3_ssa_optimizer cc23_runtime)
add_test(NAME unit.phase3_ssa_optimizer COMMAND test_phase3_ssa_optimizer)

add_executable(test_phase3_modules_coroutines tests/unit/test_phase3_modules_coroutines.cpp)
target_link_libraries(test_phase3_modules_coroutines PRIVATE compiler_driver)
add_test(NAME unit.phase3_modules_coroutines COMMAND test_phase3_modules_coroutines)

add_executable(test_phase3_selfhost_hosted tests/unit/test_phase3_selfhost_hosted.cpp)
target_link_libraries(test_phase3_selfhost_hosted PRIVATE compiler_driver)
add_test(NAME unit.phase3_selfhost_hosted COMMAND test_phase3_selfhost_hosted)

add_executable(test_phase4_fp_sse2 tests/unit/test_phase4_fp_sse2.cpp)
target_link_libraries(test_phase4_fp_sse2 PRIVATE compiler_driver)
add_test(NAME unit.phase4_fp_sse2 COMMAND test_phase4_fp_sse2)

add_executable(test_phase4_core_cpp23 tests/unit/test_phase4_core_cpp23.cpp)
target_link_libraries(test_phase4_core_cpp23 PRIVATE compiler_driver)
target_compile_definitions(test_phase4_core_cpp23 PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_phase4_core_cpp23 cc23_runtime)
add_test(NAME unit.phase4_core_cpp23 COMMAND test_phase4_core_cpp23)

add_executable(test_phase5_stdlib tests/unit/test_phase5_stdlib.cpp)
target_link_libraries(test_phase5_stdlib PRIVATE compiler_driver)
add_test(NAME unit.phase5_stdlib COMMAND test_phase5_stdlib)

add_executable(test_stage5_foundation tests/unit/test_stage5_foundation.cpp)
target_link_libraries(test_stage5_foundation PRIVATE compiler_options)
add_test(NAME unit.stage5_foundation COMMAND test_stage5_foundation)

add_executable(test_stage5_metaprog tests/unit/test_stage5_metaprog.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_metaprog PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_metaprog COMMAND test_stage5_metaprog)

add_executable(test_stage5_utility_tuple tests/unit/test_stage5_utility_tuple.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_utility_tuple PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_utility_tuple COMMAND test_stage5_utility_tuple)

add_executable(test_stage5_iterator tests/unit/test_stage5_iterator.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_iterator PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_iterator COMMAND test_stage5_iterator)

add_executable(test_stage5_lang_support tests/unit/test_stage5_lang_support.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_lang_support PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_lang_support COMMAND test_stage5_lang_support)

add_executable(test_stage5_functional tests/unit/test_stage5_functional.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_functional PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_functional COMMAND test_stage5_functional)

add_executable(test_stage5_memory tests/unit/test_stage5_memory.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_memory PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_memory COMMAND test_stage5_memory)

add_executable(test_stage5_algorithms tests/unit/test_stage5_algorithms.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_algorithms PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_algorithms COMMAND test_stage5_algorithms)

add_executable(test_stage5_ranges_p1 tests/unit/test_stage5_ranges_p1.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_ranges_p1 PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_ranges_p1 COMMAND test_stage5_ranges_p1)

add_executable(test_stage5_contiguous tests/unit/test_stage5_contiguous.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_contiguous PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_contiguous COMMAND test_stage5_contiguous)

add_executable(test_stage5_strings tests/unit/test_stage5_strings.cpp)

target_compile_options(test_stage5_strings PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_strings COMMAND test_stage5_strings)

add_executable(test_stage5_vocab tests/unit/test_stage5_vocab.cpp)
# Compiled against the sovereign stdlib only so std:: definitions never
# collide with the host C++ library pulled in by other unit tests.
target_compile_options(test_stage5_vocab PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.stage5_vocab COMMAND test_stage5_vocab)

add_executable(test_phase8_support_concepts_diag tests/unit/test_phase8_support_concepts_diag.cpp)
target_compile_options(test_phase8_support_concepts_diag PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.phase8_support_concepts_diag COMMAND test_phase8_support_concepts_diag)

add_executable(test_phase8_memory_traits_ratio tests/unit/test_phase8_memory_traits_ratio.cpp)
target_compile_options(test_phase8_memory_traits_ratio PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.phase8_memory_traits_ratio COMMAND test_phase8_memory_traits_ratio)

add_executable(test_phase8_charconv_format_strings tests/unit/test_phase8_charconv_format_strings.cpp)
target_compile_options(test_phase8_charconv_format_strings PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.phase8_charconv_format_strings COMMAND test_phase8_charconv_format_strings)

add_executable(test_phase8_containers tests/unit/test_phase8_containers.cpp)
target_compile_options(test_phase8_containers PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.phase8_containers COMMAND test_phase8_containers)

add_executable(test_phase8_ranges_generator_numerics tests/unit/test_phase8_ranges_generator_numerics.cpp)
target_compile_options(test_phase8_ranges_generator_numerics PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib)
add_test(NAME unit.phase8_ranges_generator_numerics COMMAND test_phase8_ranges_generator_numerics)

add_executable(test_phase9_memory_model tests/unit/test_phase9_memory_model.cpp)
target_link_libraries(test_phase9_memory_model PRIVATE compiler_driver)
add_test(NAME unit.phase9_memory_model COMMAND test_phase9_memory_model)

add_executable(test_phase9_chrono_locale tests/unit/test_phase9_chrono_locale.cpp)
target_compile_options(test_phase9_chrono_locale PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib -fvisibility=hidden)
add_test(NAME unit.phase9_chrono_locale COMMAND test_phase9_chrono_locale)

add_executable(test_phase9_iostreams_print_annex_d tests/unit/test_phase9_iostreams_print_annex_d.cpp)
target_compile_options(test_phase9_iostreams_print_annex_d PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib -fvisibility=hidden)
add_test(NAME unit.phase9_iostreams_print_annex_d COMMAND test_phase9_iostreams_print_annex_d)

add_executable(test_phase9_filesystem tests/unit/test_phase9_filesystem.cpp)
target_compile_options(test_phase9_filesystem PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib -fvisibility=hidden)
add_test(NAME unit.phase9_filesystem COMMAND test_phase9_filesystem)

add_executable(test_phase9_regex tests/unit/test_phase9_regex.cpp)
target_compile_options(test_phase9_regex PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib -fvisibility=hidden)
add_test(NAME unit.phase9_regex COMMAND test_phase9_regex)

add_executable(test_phase9_concurrency tests/unit/test_phase9_concurrency.cpp)
target_compile_options(test_phase9_concurrency PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib -fvisibility=hidden -pthread)
target_link_options(test_phase9_concurrency PRIVATE -pthread)
add_test(NAME unit.phase9_concurrency COMMAND test_phase9_concurrency)

add_executable(test_phase17_stdlib_conformance tests/unit/test_phase17_stdlib_conformance.cpp)
target_compile_options(test_phase17_stdlib_conformance PRIVATE -nostdinc++ -isystem ${CMAKE_CURRENT_SOURCE_DIR}/stdlib -fvisibility=hidden -pthread)
target_link_options(test_phase17_stdlib_conformance PRIVATE -pthread)
add_test(NAME unit.phase17_stdlib_conformance COMMAND test_phase17_stdlib_conformance)

add_executable(test_phase10_selfhost_conformance tests/unit/test_phase10_selfhost_conformance.cpp)
target_link_libraries(test_phase10_selfhost_conformance PRIVATE compiler_driver)
add_test(NAME unit.phase10_selfhost_conformance COMMAND test_phase10_selfhost_conformance)

add_executable(test_coverage_boost tests/unit/test_coverage_boost.cpp)
target_link_libraries(test_coverage_boost PRIVATE compiler_driver)
add_test(NAME unit.coverage_boost COMMAND test_coverage_boost)

add_executable(test_iso_clauses tests/clauses/test_iso_clauses.cpp)
target_link_libraries(test_iso_clauses PRIVATE compiler_driver)
add_test(NAME clauses.iso14882_2024 COMMAND test_iso_clauses)

add_executable(test_victorios_libc_link tests/unit/test_victorios_libc_link.cpp)
target_link_libraries(test_victorios_libc_link PRIVATE compiler_driver)
add_dependencies(test_victorios_libc_link cc23_runtime)
add_test(NAME unit.victorios_libc_link COMMAND test_victorios_libc_link)

add_executable(test_victorios_regressions tests/unit/test_victorios_regressions.cpp)
target_link_libraries(test_victorios_regressions PRIVATE compiler_driver)
add_dependencies(test_victorios_regressions cc23_runtime)
add_test(NAME unit.victorios_regressions COMMAND test_victorios_regressions)

add_executable(test_stage4_abi tests/unit/test_stage4_abi.cpp)
target_link_libraries(test_stage4_abi PRIVATE compiler_driver)
target_compile_definitions(test_stage4_abi PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_stage4_abi cc23_runtime)
add_test(NAME unit.stage4_abi COMMAND test_stage4_abi)

add_executable(test_stage4_exceptions tests/unit/test_stage4_exceptions.cpp)
target_link_libraries(test_stage4_exceptions PRIVATE compiler_driver)
target_compile_definitions(test_stage4_exceptions PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_stage4_exceptions cc23_runtime)
add_test(NAME unit.stage4_exceptions COMMAND test_stage4_exceptions)

add_executable(test_stage4_coroutines_modules tests/unit/test_stage4_coroutines_modules.cpp)
target_link_libraries(test_stage4_coroutines_modules PRIVATE compiler_driver)
target_compile_definitions(test_stage4_coroutines_modules PRIVATE
    COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib"
    COMPILER_RUNTIME_OBJ_PATH="${CMAKE_CURRENT_BINARY_DIR}/cc23_cxxabi.o"
)
add_dependencies(test_stage4_coroutines_modules cc23_runtime)
add_test(NAME unit.stage4_coroutines_modules COMMAND test_stage4_coroutines_modules)

add_executable(test_stage4_x64_backend tests/unit/test_stage4_x64_backend.cpp)
target_link_libraries(test_stage4_x64_backend PRIVATE compiler_driver)
target_compile_definitions(test_stage4_x64_backend PRIVATE
    COMPILER_RUNTIME_OBJ_PATH="${CMAKE_CURRENT_BINARY_DIR}/cc23_cxxabi.o"
)
add_dependencies(test_stage4_x64_backend cc23_runtime)
add_test(NAME unit.stage4_x64_backend COMMAND test_stage4_x64_backend)

add_test(
    NAME differential.clang_gcc_oracle
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/differential/run_differential.py $<TARGET_FILE:cc23>
)

add_test(
    NAME freestanding.victorios_kernel_smoke
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/freestanding/test_freestanding_smoke.py $<TARGET_FILE:cc23>
)

add_test(
    NAME conformance.runner_unit
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/test_conformance_runner.py $<TARGET_FILE:cc23>
)

add_test(
    NAME formal.sysml_verify
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/vanguard/vanguard.py sysml-verify ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR} --config ${CMAKE_CURRENT_SOURCE_DIR}/vanguard.toml
)

add_test(
    NAME selfhost.three_stage_bootstrap
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/selfhost/test_three_stage_bootstrap.py --stage1 $<TARGET_FILE:cc23> --jobs 8
)
set_tests_properties(selfhost.three_stage_bootstrap PROPERTIES TIMEOUT 900)
