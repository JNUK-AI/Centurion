cmake_minimum_required(VERSION 3.24)
project(Centurion LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(COMPILER_ENABLE_DOC_WARNINGS "Enable Clang documentation warnings" OFF)
option(COMPILER_ENABLE_COVERAGE "Enable GCC gcov line and branch coverage instrumentation" OFF)

# Trusted shared-workspace launcher. Keep instrumented compilation and tests local.
if(NOT COMPILER_ENABLE_COVERAGE AND NOT "$ENV{CENTURION_WORKER_LAUNCHER}" STREQUAL "")
    if(CMAKE_VERSION VERSION_LESS 3.29)
        message(FATAL_ERROR "Worker test launchers require CMake 3.29 or later")
    endif()
    set(worker_launcher "$ENV{CENTURION_WORKER_LAUNCHER}")
    if(NOT IS_ABSOLUTE "${worker_launcher}" OR NOT EXISTS "${worker_launcher}")
        message(FATAL_ERROR "Set CENTURION_WORKER_LAUNCHER to an absolute launcher path")
    endif()
    set(CMAKE_CXX_COMPILER_LAUNCHER "${worker_launcher}")
endif()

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

add_library(compiler_target STATIC src/compiler/target/TargetInfo.cpp)
target_link_libraries(compiler_target PUBLIC compiler_options)

add_library(compiler_diag STATIC
    src/compiler/diag/SourceManager.cpp
    src/compiler/diag/Diagnostics.cpp
)
target_link_libraries(compiler_diag PUBLIC compiler_options)

add_library(compiler_lex STATIC
    src/compiler/lex/Lexer.cpp
    src/compiler/lex/LexerEscapes.cpp
    src/compiler/lex/LexerLiterals.cpp
    src/compiler/lex/LexerTables.cpp
    src/compiler/lex/LexerUnicode.cpp
    src/compiler/lex/LexerXidStart.cpp
    src/compiler/lex/Preprocessor.cpp
    src/compiler/lex/PreprocessorCondExpr.cpp
    src/compiler/lex/PreprocessorDirectives.cpp
    src/compiler/lex/PreprocessorLines.cpp
    src/compiler/lex/PreprocessorMacro.cpp
    src/compiler/lex/PreprocessorProbes.cpp
    src/compiler/lex/PreprocessorText.cpp
)
target_link_libraries(compiler_lex PUBLIC compiler_options compiler_diag)

add_library(compiler_parse STATIC
    src/compiler/parse/AST.cpp
    src/compiler/parse/TypeSystem.cpp
    src/compiler/parse/TypeSystemQueries.cpp
    src/compiler/parse/Parser.cpp
    src/compiler/parse/ParserModules.cpp
    src/compiler/parse/ParserTopLevel.cpp
    src/compiler/parse/ParserDecl.cpp
    src/compiler/parse/ParserDeclAttr.cpp
    src/compiler/parse/ParserDeclDeclarator.cpp
    src/compiler/parse/ParserDeclEnumUsing.cpp
    src/compiler/parse/ParserDeclMember.cpp
    src/compiler/parse/ParserDeclTemplate.cpp
    src/compiler/parse/ParserDeclTemplateBody.cpp
    src/compiler/parse/ParserDeclType.cpp
    src/compiler/parse/ParserStmt.cpp
    src/compiler/parse/ParserStmtControl.cpp
    src/compiler/parse/ParserStmtVar.cpp
    src/compiler/parse/ParserExpr.cpp
    src/compiler/parse/ParserExprUnary.cpp
    src/compiler/parse/ParserExprPostfix.cpp
    src/compiler/parse/ParserExprPrimary.cpp
    src/compiler/parse/ParserInit.cpp
    src/compiler/parse/ASTVerifier.cpp
    src/compiler/parse/ASTVerifierExpr.cpp
)
target_link_libraries(compiler_parse PUBLIC compiler_options compiler_lex compiler_diag)

add_library(compiler_sema STATIC
    src/compiler/sema/Sema.cpp
    src/compiler/sema/SemaCoreHelpers.cpp
    src/compiler/sema/SemaCoreFreeVars.cpp
    src/compiler/sema/SemaCoreCore1.cpp
    src/compiler/sema/SemaCoreCore2.cpp
    src/compiler/sema/SemaCoreCore3.cpp
    src/compiler/sema/SemaCoreAnalyse1.cpp
    src/compiler/sema/SemaCoreAnalyse2.cpp
    src/compiler/sema/SemaCoreAnalyse3.cpp
    src/compiler/sema/SemaCoreAnalyse4.cpp
    src/compiler/sema/SemaCoreAnalyse5.cpp
    src/compiler/sema/SemaCoreType1.cpp
    src/compiler/sema/SemaCoreType2.cpp
    src/compiler/sema/SemaCoreType3.cpp
    src/compiler/sema/SemaCoreStmt1.cpp
    src/compiler/sema/SemaCoreStmt2.cpp
    src/compiler/sema/SemaCoreStmt3.cpp
    src/compiler/sema/SemaCoreStmt4.cpp
    src/compiler/sema/SemaCoreExpr1.cpp
    src/compiler/sema/SemaCoreExpr2.cpp
    src/compiler/sema/SemaCoreExpr3.cpp
    src/compiler/sema/SemaCoreExpr4.cpp
    src/compiler/sema/SemaCoreExpr5.cpp
    src/compiler/sema/SemaCoreExpr6.cpp
    src/compiler/sema/SemaCoreBinaryExpr1.cpp
    src/compiler/sema/SemaCoreBinaryExpr2.cpp
    src/compiler/sema/SemaCoreCall1.cpp
    src/compiler/sema/SemaCoreCall2.cpp
    src/compiler/sema/SemaCoreCall3.cpp
    src/compiler/sema/SemaCoreCall4.cpp
    src/compiler/sema/SemaCoreCall5.cpp
    src/compiler/sema/SemaCoreCall6.cpp
    src/compiler/sema/SemaLookup.cpp
    src/compiler/sema/SemaLookupADL.cpp
    src/compiler/sema/SemaLookupNames.cpp
    src/compiler/sema/SemaOverload.cpp
    src/compiler/sema/SemaOverloadICS.cpp
    src/compiler/sema/SemaOverloadConvert.cpp
    src/compiler/sema/SemaOverloadCompare.cpp
    src/compiler/sema/SemaOverloadDefaulted.cpp
    src/compiler/sema/SemaClass.cpp
    src/compiler/sema/SemaClassTraits.cpp
    src/compiler/sema/SemaClassTraitsConv.cpp
    src/compiler/sema/SemaClassBases.cpp
    src/compiler/sema/SemaClassLayout.cpp
    src/compiler/sema/SemaClassVtable.cpp
    src/compiler/sema/SemaClassSpecial.cpp
    src/compiler/sema/SemaTemplateDeduct.cpp
    src/compiler/sema/SemaTemplateDeductCloneExpr.cpp
    src/compiler/sema/SemaTemplateDeductCloneStmt.cpp
    src/compiler/sema/SemaTemplateDeductGuide.cpp
    src/compiler/sema/SemaTemplateDeductMatch.cpp
    src/compiler/sema/SemaTemplateDeductOverload.cpp
    src/compiler/sema/SemaTemplateDeductPattern.cpp
    src/compiler/sema/SemaTemplateDeductSubst.cpp
    src/compiler/sema/SemaTemplateDeductTraits.cpp
    src/compiler/sema/SemaTemplateInstantiate.cpp
    src/compiler/sema/SemaTemplateInstantiateClass.cpp
    src/compiler/sema/SemaTemplateInstantiateFunc.cpp
    src/compiler/sema/SemaTemplateInstantiateHelpers.cpp
    src/compiler/sema/SemaTemplateInstantiateLookup.cpp
    src/compiler/sema/SemaTemplateInstantiateMembers.cpp
    src/compiler/sema/SemaConcepts.cpp
    src/compiler/sema/SemaConstEval.cpp
    src/compiler/sema/SemaConstEvalAlloc.cpp
    src/compiler/sema/SemaConstEvalBinary.cpp
    src/compiler/sema/SemaConstEvalCall.cpp
    src/compiler/sema/SemaConstEvalCtor.cpp
    src/compiler/sema/SemaConstEvalExpr.cpp
    src/compiler/sema/SemaConstEvalHelpers.cpp
    src/compiler/sema/SemaConstEvalLifetime.cpp
    src/compiler/sema/SemaConstEvalMath.cpp
    src/compiler/sema/SemaConstEvalObject.cpp
    src/compiler/sema/SemaConstEvalStmt.cpp
)
target_link_libraries(compiler_sema PUBLIC compiler_options compiler_parse compiler_target compiler_diag)

add_library(compiler_hir STATIC
    src/compiler/hir/ABIInfo.cpp
    src/compiler/hir/ABIInfoCanonical.cpp
    src/compiler/hir/ABIInfoMangle.cpp
    src/compiler/hir/HIRClassABI.cpp
    src/compiler/hir/HIRClassCopy.cpp
    src/compiler/hir/HIRClassNSDMI.cpp
    src/compiler/hir/HIRClassRTTI.cpp
    src/compiler/hir/HIRExpr.cpp
    src/compiler/hir/HIRExprBinary.cpp
    src/compiler/hir/HIRExprBuiltins.cpp
    src/compiler/hir/HIRExprCall.cpp
    src/compiler/hir/HIRExprCastUnary.cpp
    src/compiler/hir/HIRExprInitList.cpp
    src/compiler/hir/HIRExprLValue.cpp
    src/compiler/hir/HIRExprRuntime.cpp
    src/compiler/hir/HIRStmt.cpp
    src/compiler/hir/HIRStmtControl.cpp
    src/compiler/hir/HIRStmtCoroAwait.cpp
    src/compiler/hir/HIRStmtCoroFunc.cpp
    src/compiler/hir/HIRStmtCoroUtil.cpp
    src/compiler/hir/HIRStmtStatic.cpp
    src/compiler/hir/HIRStmtVarDecl.cpp
    src/compiler/hir/HIRDecl.cpp
    src/compiler/hir/HIRDeclFunc.cpp
    src/compiler/hir/HIRDeclGlobal.cpp
    src/compiler/hir/HIRDeclVtable.cpp
    src/compiler/hir/HIRVerifier.cpp
)
target_link_libraries(compiler_hir PUBLIC compiler_options compiler_parse compiler_target compiler_diag)

add_library(compiler_ssa STATIC
    src/compiler/ssa/SSA.cpp
    src/compiler/ssa/SSAEH.cpp
    src/compiler/ssa/SSAExpr.cpp
    src/compiler/ssa/SSAStmt.cpp
    src/compiler/ssa/SSAOptimizer.cpp
    src/compiler/ssa/SSAOptimizerConstFold.cpp
    src/compiler/ssa/SSAOptimizerMem2RegInline.cpp
    src/compiler/ssa/SSAVerifier.cpp
)
target_link_libraries(compiler_ssa PUBLIC compiler_options compiler_hir compiler_diag)

add_library(compiler_x64 STATIC
    src/compiler/x64/X64Machine.cpp
    src/compiler/x64/X64RegAlloc.cpp
    src/compiler/x64/X64LowerExpr.cpp
    src/compiler/x64/X64LowerMemAndCall.cpp
    src/compiler/x64/X64LowerEhAndAtomic.cpp
    src/compiler/x64/X64LowerInlineAsm.cpp
    src/compiler/x64/MIRVerifier.cpp
    src/compiler/x64/X64Encoder.cpp
    src/compiler/x64/X64EncoderInsts.cpp
    src/compiler/x64/ELF64Writer.cpp
    src/compiler/x64/ELF64EhAndSections.cpp
    src/compiler/x64/ELF64Symbols.cpp
)
target_link_libraries(compiler_x64 PUBLIC compiler_options compiler_ssa compiler_target compiler_diag)

add_library(compiler_driver STATIC
    src/compiler/driver/CompilerDriver.cpp
    src/compiler/driver/CompilerDriverModules.cpp
    src/compiler/driver/CompilerDriverPipeline.cpp
)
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
    COMPILER_RUNTIME_OBJ_PATH="${CMAKE_CURRENT_BINARY_DIR}/ccc_cxxabi.o"
)

add_executable(ccc src/compiler/driver/main.cpp)
target_link_libraries(ccc PRIVATE compiler_driver)

add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ccc_cxxabi.o"
    COMMAND $<TARGET_FILE:ccc>
        --mode=hosted
        --target=x86_64-unknown-victorios
        -mno-red-zone
        -nostdlibinc
        -O2
        -c "${CMAKE_CURRENT_SOURCE_DIR}/runtime/cxxabi_runtime.cpp"
        -o "${CMAKE_CURRENT_BINARY_DIR}/ccc_cxxabi.o"
    DEPENDS ccc "${CMAKE_CURRENT_SOURCE_DIR}/runtime/cxxabi_runtime.cpp"
    COMMENT "Building Centurion C++23 ABI runtime object (ccc_cxxabi.o)"
    VERBATIM
)
add_custom_target(ccc_runtime ALL
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ccc_cxxabi.o"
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
add_dependencies(test_sema_lookup_overload ccc_runtime)
add_test(NAME unit.sema_lookup_overload COMMAND test_sema_lookup_overload)

add_executable(test_sema_class_model tests/unit/test_sema_class_model.cpp)
target_link_libraries(test_sema_class_model PRIVATE compiler_driver)
target_compile_definitions(test_sema_class_model PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_sema_class_model ccc_runtime)
add_test(NAME unit.sema_class_model COMMAND test_sema_class_model)

add_executable(test_sema_templates_concepts tests/unit/test_sema_templates_concepts.cpp)
target_link_libraries(test_sema_templates_concepts PRIVATE compiler_driver)
target_compile_definitions(test_sema_templates_concepts PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_sema_templates_concepts ccc_runtime)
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
add_dependencies(test_phase2_itanium_abi ccc_runtime)
add_test(NAME unit.phase2_itanium_abi COMMAND test_phase2_itanium_abi)

add_executable(test_phase3_ssa_optimizer tests/unit/test_phase3_ssa_optimizer.cpp)
target_link_libraries(test_phase3_ssa_optimizer PRIVATE compiler_driver)
add_dependencies(test_phase3_ssa_optimizer ccc_runtime)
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
add_dependencies(test_phase4_core_cpp23 ccc_runtime)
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
add_dependencies(test_victorios_libc_link ccc_runtime)
add_test(NAME unit.victorios_libc_link COMMAND test_victorios_libc_link)

add_executable(test_victorios_regressions tests/unit/test_victorios_regressions.cpp)
target_link_libraries(test_victorios_regressions PRIVATE compiler_driver)
add_dependencies(test_victorios_regressions ccc_runtime)
add_test(NAME unit.victorios_regressions COMMAND test_victorios_regressions)

add_executable(test_victorios_kernel_bringup tests/unit/test_victorios_kernel_bringup.cpp)
target_link_libraries(test_victorios_kernel_bringup PRIVATE compiler_driver)
target_compile_definitions(test_victorios_kernel_bringup PRIVATE
    COMPILER_CCC_BIN_PATH="$<TARGET_FILE:ccc>"
)
add_dependencies(test_victorios_kernel_bringup ccc ccc_runtime)
add_test(NAME unit.victorios_kernel_bringup COMMAND test_victorios_kernel_bringup)

add_executable(test_victorios_ring3_servers tests/unit/test_victorios_ring3_servers.cpp)
target_link_libraries(test_victorios_ring3_servers PRIVATE compiler_driver)
target_compile_definitions(test_victorios_ring3_servers PRIVATE
    COMPILER_CCC_BIN_PATH="$<TARGET_FILE:ccc>"
)
add_dependencies(test_victorios_ring3_servers ccc ccc_runtime)
add_test(NAME unit.victorios_ring3_servers COMMAND test_victorios_ring3_servers)

add_executable(test_victorios_libc_loader tests/unit/test_victorios_libc_loader.cpp)
target_link_libraries(test_victorios_libc_loader PRIVATE compiler_driver)
target_compile_definitions(test_victorios_libc_loader PRIVATE
    COMPILER_CCC_BIN_PATH="$<TARGET_FILE:ccc>"
)
add_dependencies(test_victorios_libc_loader ccc ccc_runtime)
add_test(NAME unit.victorios_libc_loader COMMAND test_victorios_libc_loader)

add_executable(test_victorios_native_ccc tests/unit/test_victorios_native_ccc.cpp)
target_link_libraries(test_victorios_native_ccc PRIVATE compiler_driver)
add_dependencies(test_victorios_native_ccc ccc_runtime)
add_test(NAME unit.victorios_native_ccc COMMAND test_victorios_native_ccc)

add_executable(test_resilience_fault_injection tests/unit/test_resilience_fault_injection.cpp)
target_link_libraries(test_resilience_fault_injection PRIVATE compiler_driver)
target_compile_definitions(test_resilience_fault_injection PRIVATE
    COMPILER_CCC_BIN_PATH="$<TARGET_FILE:ccc>"
)
add_dependencies(test_resilience_fault_injection ccc ccc_runtime)
add_test(NAME resilience.fault_injection COMMAND test_resilience_fault_injection)

add_executable(test_stage4_abi tests/unit/test_stage4_abi.cpp)
target_link_libraries(test_stage4_abi PRIVATE compiler_driver)
target_compile_definitions(test_stage4_abi PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_stage4_abi ccc_runtime)
add_test(NAME unit.stage4_abi COMMAND test_stage4_abi)

add_executable(test_stage4_exceptions tests/unit/test_stage4_exceptions.cpp)
target_link_libraries(test_stage4_exceptions PRIVATE compiler_driver)
target_compile_definitions(test_stage4_exceptions PRIVATE COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
add_dependencies(test_stage4_exceptions ccc_runtime)
add_test(NAME unit.stage4_exceptions COMMAND test_stage4_exceptions)

add_executable(test_stage4_coroutines_modules tests/unit/test_stage4_coroutines_modules.cpp)
target_link_libraries(test_stage4_coroutines_modules PRIVATE compiler_driver)
target_compile_definitions(test_stage4_coroutines_modules PRIVATE
    COMPILER_TEST_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib"
    COMPILER_RUNTIME_OBJ_PATH="${CMAKE_CURRENT_BINARY_DIR}/ccc_cxxabi.o"
)
add_dependencies(test_stage4_coroutines_modules ccc_runtime)
add_test(NAME unit.stage4_coroutines_modules COMMAND test_stage4_coroutines_modules)

add_executable(test_stage4_x64_backend tests/unit/test_stage4_x64_backend.cpp)
target_link_libraries(test_stage4_x64_backend PRIVATE compiler_driver)
target_compile_definitions(test_stage4_x64_backend PRIVATE
    COMPILER_RUNTIME_OBJ_PATH="${CMAKE_CURRENT_BINARY_DIR}/ccc_cxxabi.o"
)
add_dependencies(test_stage4_x64_backend ccc_runtime)
add_test(NAME unit.stage4_x64_backend COMMAND test_stage4_x64_backend)

add_test(
    NAME differential.clang_gcc_oracle
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/differential/run_differential.py $<TARGET_FILE:ccc>
)

add_test(
    NAME freestanding.victorios_kernel_smoke
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/freestanding/test_freestanding_smoke.py $<TARGET_FILE:ccc>
)

add_test(
    NAME smoke.victorios_kernel_sources
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/freestanding/test_kernel_sources.py
)

add_test(
    NAME smoke.victorios_ring3_sources
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/freestanding/test_ring3_sources.py
)

add_test(
    NAME smoke.victorios_libc_sources
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/freestanding/test_libc_sources.py
)

add_test(
    NAME smoke.victorios_native_ccc_plan
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/freestanding/test_native_ccc_plan.py
)

add_test(
    NAME smoke.victorios_live_kernel
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_victorios_kernel.py --ccc $<TARGET_FILE:ccc>
)

set_tests_properties(smoke.victorios_live_kernel PROPERTIES RUN_SERIAL TRUE)

add_test(
    NAME smoke.victorios_live_ring3
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_victorios_ring3.py
            --ccc $<TARGET_FILE:ccc> --require-victorios --mode all
)
set_tests_properties(smoke.victorios_live_ring3 PROPERTIES
    LABELS "smoke_ring3_live" RUN_SERIAL TRUE TIMEOUT 900)

add_test(
    NAME smoke.victorios_live_libc
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_victorios_libc.py
            --ccc $<TARGET_FILE:ccc> --require-victorios --mode all
)
set_tests_properties(smoke.victorios_live_libc PROPERTIES
    LABELS "smoke_libc_live" RUN_SERIAL TRUE TIMEOUT 900)

add_test(
    NAME smoke.victorios_live_native_ccc
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_victorios_native_ccc.py
            --ccc $<TARGET_FILE:ccc> --require-victorios --mode all
)
set_tests_properties(smoke.victorios_live_native_ccc PROPERTIES
    LABELS "smoke_native_ccc_live" RUN_SERIAL TRUE TIMEOUT 1200)

add_test(
    NAME conformance.runner_unit
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/test_conformance_runner.py $<TARGET_FILE:ccc>
)

add_test(
    NAME formal.sysml_verify
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/vanguard/vanguard.py sysml-verify ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR} --config ${CMAKE_CURRENT_SOURCE_DIR}/vanguard.toml
)

set(bootstrap_options "")
if(COMPILER_ENABLE_COVERAGE)
    list(APPEND bootstrap_options --coverage)
endif()
add_test(
    NAME selfhost.three_stage_bootstrap
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/selfhost/test_three_stage_bootstrap.py --stage1 $<TARGET_FILE:ccc> --jobs 8 ${bootstrap_options}
)
# Each stage already runs eight compiler workers and consumes the previous stage.
set_tests_properties(selfhost.three_stage_bootstrap PROPERTIES RUN_SERIAL TRUE TIMEOUT 1800)

add_test(NAME verification.gate_schedule
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/verification/test_gate_schedule.py)
set_tests_properties(verification.gate_schedule PROPERTIES LABELS "unit")

set_tests_properties(unit.target_and_diag PROPERTIES LABELS "unit")
set_tests_properties(unit.lexer_parser PROPERTIES LABELS "unit")
set_tests_properties(unit.type_system PROPERTIES LABELS "unit")
set_tests_properties(unit.parser_cpp23 PROPERTIES LABELS "unit")
set_tests_properties(unit.preprocessor PROPERTIES LABELS "unit")
set_tests_properties(unit.sema_hir PROPERTIES LABELS "unit")
set_tests_properties(unit.sema_lookup_overload PROPERTIES LABELS "unit")
set_tests_properties(unit.sema_class_model PROPERTIES LABELS "unit")
set_tests_properties(unit.sema_templates_concepts PROPERTIES LABELS "unit")
set_tests_properties(unit.sema_consteval PROPERTIES LABELS "unit")
set_tests_properties(unit.ssa_verifier PROPERTIES LABELS "unit")
set_tests_properties(unit.x64_mir_elf PROPERTIES LABELS "unit")
set_tests_properties(unit.driver PROPERTIES LABELS "unit;performance")
set_tests_properties(unit.phase1_frontend PROPERTIES LABELS "unit")
set_tests_properties(unit.phase1_backend PROPERTIES LABELS "unit")
set_tests_properties(unit.phase2_cpp23_frontend PROPERTIES LABELS "unit")
set_tests_properties(unit.phase2_itanium_abi PROPERTIES LABELS "unit")
set_tests_properties(unit.phase3_ssa_optimizer PROPERTIES LABELS "unit")
set_tests_properties(unit.phase3_modules_coroutines PROPERTIES LABELS "unit")
set_tests_properties(unit.phase3_selfhost_hosted PROPERTIES LABELS "unit")
set_tests_properties(unit.phase4_fp_sse2 PROPERTIES LABELS "unit")
set_tests_properties(unit.phase4_core_cpp23 PROPERTIES LABELS "unit")
set_tests_properties(unit.phase5_stdlib PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_foundation PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_metaprog PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_utility_tuple PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_iterator PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_lang_support PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_functional PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_memory PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_algorithms PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_ranges_p1 PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_contiguous PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_strings PROPERTIES LABELS "unit")
set_tests_properties(unit.stage5_vocab PROPERTIES LABELS "unit")
set_tests_properties(unit.phase8_support_concepts_diag PROPERTIES LABELS "unit")
set_tests_properties(unit.phase8_memory_traits_ratio PROPERTIES LABELS "unit")
set_tests_properties(unit.phase8_charconv_format_strings PROPERTIES LABELS "unit")
set_tests_properties(unit.phase8_containers PROPERTIES LABELS "unit")
set_tests_properties(unit.phase8_ranges_generator_numerics PROPERTIES LABELS "unit")
set_tests_properties(unit.phase9_memory_model PROPERTIES LABELS "unit")
set_tests_properties(unit.phase9_chrono_locale PROPERTIES LABELS "unit")
set_tests_properties(unit.phase9_iostreams_print_annex_d PROPERTIES LABELS "unit")
set_tests_properties(unit.phase9_filesystem PROPERTIES LABELS "unit")
set_tests_properties(unit.phase9_regex PROPERTIES LABELS "unit")
set_tests_properties(unit.phase9_concurrency PROPERTIES LABELS "unit")
set_tests_properties(unit.phase17_stdlib_conformance PROPERTIES LABELS "unit")
set_tests_properties(unit.phase10_selfhost_conformance PROPERTIES LABELS "unit")
set_tests_properties(unit.coverage_boost PROPERTIES LABELS "unit")
set_tests_properties(unit.victorios_libc_link PROPERTIES LABELS "unit")
set_tests_properties(unit.victorios_regressions PROPERTIES LABELS "unit")
set_tests_properties(unit.victorios_kernel_bringup PROPERTIES LABELS "unit")
set_tests_properties(unit.victorios_ring3_servers PROPERTIES LABELS "unit")
set_tests_properties(unit.victorios_libc_loader PROPERTIES LABELS "unit")
set_tests_properties(unit.victorios_native_ccc PROPERTIES LABELS "unit")
set_tests_properties(unit.stage4_abi PROPERTIES LABELS "unit")
set_tests_properties(unit.stage4_exceptions PROPERTIES LABELS "unit")
set_tests_properties(unit.stage4_coroutines_modules PROPERTIES LABELS "unit")
set_tests_properties(unit.stage4_x64_backend PROPERTIES LABELS "unit")
set_tests_properties(freestanding.victorios_kernel_smoke PROPERTIES LABELS "smoke")
set_tests_properties(smoke.victorios_kernel_sources smoke.victorios_ring3_sources smoke.victorios_libc_sources smoke.victorios_native_ccc_plan smoke.victorios_live_kernel
    PROPERTIES LABELS "smoke")
set_tests_properties(differential.clang_gcc_oracle PROPERTIES LABELS "integration")
set_tests_properties(conformance.runner_unit PROPERTIES LABELS "system")
set_tests_properties(clauses.iso14882_2024 PROPERTIES LABELS "resilience")
set_tests_properties(resilience.fault_injection PROPERTIES LABELS "resilience;resilience_fault")

if(worker_launcher)
    get_property(centurion_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(candidate IN LISTS centurion_targets)
        if(candidate MATCHES "^test_" AND NOT candidate MATCHES "victorios")
            set_property(TARGET ${candidate} PROPERTY TEST_LAUNCHER "${worker_launcher}")
        endif()
    endforeach()
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/tools/vanguard/cmake/VanguardGates.cmake)
vanguard_register_gates(
    VANGUARD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/vanguard"
    ENABLE_DAG
    ENABLE_TEST_MATRIX
    ENABLE_COMMIT_REPORT
    ENABLE_CODE_STANDARDS
)
