package CenturionTraceability {
    doc /* Verification traceability cases linking every requirement to proofs and tests. */
    private import CenturionNormativeRef::*;
    private import CenturionTargetDiagRequirements::*;
    private import CenturionTcbAssumptions::*;
    private import CenturionCpp23LexPpRequirements::*;
    private import CenturionCpp23ParseTypeRequirements::*;
    private import CenturionCpp23SemaRequirements::*;
    private import CenturionCpp23EhCoroModRequirements::*;
    private import CenturionAbiIsaElfRequirements::*;
    private import CenturionCpp23StdlibRequirements::*;

    verification def TraceSysv31201 {
        doc /* Traces REQ-SYSV-3.1.2-01 to target layout code, proofs, and unit tests. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.1.2-01";
            subsystem = "Target";
            status = "verified";
            targetPhase = "Phase 0";
            component = "include/compiler/target/TargetInfo.hpp, src/target/TargetInfo.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
        }
        objective {
            verify requirement req : Lp64PrimitiveDataLayout;
        }
    }

    verification def TraceSysv32201 {
        doc /* Traces REQ-SYSV-3.2.2-01 to red-zone and stack alignment code, proofs, and tests. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.2.2-01";
            subsystem = "Target";
            status = "verified";
            targetPhase = "Phase 0";
            component = "include/compiler/target/TargetInfo.hpp, src/target/TargetInfo.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
        }
        objective {
            verify requirement req : StackAlignmentAndRedZonePolicy;
        }
    }

    verification def TraceSysv35101 {
        doc /* Traces REQ-SYSV-3.5.1-01 to target profile constructors, proofs, and unit tests. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.5.1-01";
            subsystem = "Target";
            status = "verified";
            targetPhase = "Phase 0";
            component = "include/compiler/target/TargetInfo.hpp, src/target/TargetInfo.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
        }
        objective {
            verify requirement req : CodeModelAndTargetProfiles;
        }
    }

    verification def TraceArchDag01 {
        doc /* Traces REQ-ARCH-DAG-01 to pipeline.sysml, TLC DAG model check, and Vanguard dag_check.py. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-DAG-01";
            subsystem = "Architecture";
            status = "verified";
            targetPhase = "Phase 0";
            component = "models/sysml/architecture/pipeline.sysml, tools/vanguard/vanguard/dag_check.py";
            smtProof = "";
            bmcProof = "";
            tlaModel = "verification/tla/PipelineDag.tla";
            runtimeTest = "tools/vanguard/vanguard/dag_check.py";
        }
        objective {
            verify requirement req : StrictModuleDependencyDag;
        }
    }

    verification def TraceArchDiag01 {
        doc /* Traces REQ-ARCH-DIAG-01 to DiagnosticsEngine code, proofs, and unit tests. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-DIAG-01";
            subsystem = "Diagnostics";
            status = "verified";
            targetPhase = "Phase 0";
            component = "include/compiler/diag/Diagnostics.hpp, src/diag/Diagnostics.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
        }
        objective {
            verify requirement req : Ste100DiagnosticEngineAndRollback;
        }
    }

    verification def TraceArchSrc01 {
        doc /* Traces REQ-ARCH-SRC-01 to SourceManager code, proofs, and unit tests. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-SRC-01";
            subsystem = "Diagnostics";
            status = "verified";
            targetPhase = "Phase 0";
            component = "include/compiler/diag/SourceManager.hpp, src/diag/SourceManager.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
        }
        objective {
            verify requirement req : SourceBufferRegistryAndLocationResolution;
        }
    }

    verification def TraceTcb001 {
        doc /* Traces CENTURION-TCB-001 host bootstrap toolchain assumption. */
        @VerificationTrace {
            requirementId = "CENTURION-TCB-001";
            subsystem = "TCB";
            status = "audited_tcb";
            targetPhase = "Phase 0";
            component = "verification/tcb_assumptions.md";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "";
        }
        objective {
            verify requirement req : HostBootstrapToolchainTcb;
        }
    }

    verification def TraceTcb002 {
        doc /* Traces CENTURION-TCB-002 target hardware and QEMU assumption. */
        @VerificationTrace {
            requirementId = "CENTURION-TCB-002";
            subsystem = "TCB";
            status = "audited_tcb";
            targetPhase = "Phase 0";
            component = "verification/tcb_assumptions.md";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "";
        }
        objective {
            verify requirement req : TargetHardwareAndQemuTcb;
        }
    }

    verification def TraceTcb003 {
        doc /* Traces CENTURION-TCB-003 external differential oracle assumption. */
        @VerificationTrace {
            requirementId = "CENTURION-TCB-003";
            subsystem = "TCB";
            status = "audited_tcb";
            targetPhase = "Phase 0";
            component = "verification/tcb_assumptions.md";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "";
        }
        objective {
            verify requirement req : ExternalDifferentialOraclesTcb;
        }
    }

    verification def TraceTcb004 {
        doc /* Traces CENTURION-TCB-004 normative prose-to-model fidelity assumption. */
        @VerificationTrace {
            requirementId = "CENTURION-TCB-004";
            subsystem = "TCB";
            status = "audited_tcb";
            targetPhase = "Phase 0";
            component = "verification/tcb_assumptions.md";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "";
        }
        objective {
            verify requirement req : NormativeProseTranslationTcb;
        }
    }

    verification def TraceSysv32202 {
        doc /* Traces REQ-SYSV-3.2.2-02 to X64Machine and MIRVerifier Phase 2 proofs. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.2.2-02";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 2";
            component = "include/compiler/x64/X64Machine.hpp, src/x64/X64Machine.cpp, include/compiler/x64/MIRVerifier.hpp, src/x64/MIRVerifier.cpp";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/mir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_x64_mir_elf.cpp";
        }
        objective {
            verify requirement req : MirKernelRedZoneAndFrameVerifier;
        }
    }

    verification def TraceSdm2201 {
        doc /* Traces REQ-SDM-2.2-01 to X64Encoder Phase 2 proofs. */
        @VerificationTrace {
            requirementId = "REQ-SDM-2.2-01";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 2";
            component = "include/compiler/x64/X64Encoder.hpp, src/x64/X64Encoder.cpp";
            smtProof = "verification/smt/x64_encoder_proof.py";
            bmcProof = "verification/bmc/x64_encoder_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_x64_backend.cpp";
        }
        objective {
            verify requirement req : X64InstructionEncodingAccuracy;
        }
    }

    verification def TraceElf1201 {
        doc /* Traces REQ-ELF-1.2-01 to ELF64Writer Phase 2 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ELF-1.2-01";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 2";
            component = "include/compiler/x64/ELF64Writer.hpp, src/x64/ELF64Writer.cpp";
            smtProof = "verification/smt/elf64_reloc_proof.py";
            bmcProof = "verification/bmc/elf64_writer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_x64_mir_elf.cpp";
        }
        objective {
            verify requirement req : Elf64ObjectExecutableAndRelocations;
        }
    }

    verification def TraceArchDrv01 {
        doc /* Traces REQ-ARCH-DRV-01 to CompilerDriver and main Phase 2 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-DRV-01";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 2";
            component = "include/compiler/driver/CompilerDriver.hpp, src/driver/CompilerDriver.cpp, src/driver/main.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/driver_options_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_driver.cpp";
        }
        objective {
            verify requirement req : DriverCliAndPipelineOrchestration;
        }
    }

    verification def TraceCpp231001 {
        doc /* Traces REQ-CPP23-10-01 to CompilerDriver BMI1 module handling Phase 2 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-10-01";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 2";
            component = "include/compiler/driver/CompilerDriver.hpp, src/driver/CompilerDriver.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/bmi_module_bmc.cpp";
            tlaModel = "verification/tla/ModuleImportDag.tla";
            runtimeTest = "tests/unit/test_phase3_modules_coroutines.cpp";
        }
        objective {
            verify requirement req : Cpp23ModulesAndBmiInterface;
        }
    }

    verification def TraceSysv32301 {
        doc /* Traces REQ-SYSV-3.2.3-01 to ABIInfo SysV classification Phase 3 proofs. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.2.3-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 3";
            component = "include/compiler/hir/ABIInfo.hpp, src/hir/ABIInfo.cpp";
            smtProof = "verification/smt/sysv_abi_proof.py";
            bmcProof = "verification/bmc/abi_info_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_abi.cpp";
        }
        objective {
            verify requirement req : SysVAmd64ParameterAndAggregateAbi;
        }
    }

    verification def TraceItan2501 {
        doc /* Traces REQ-ITAN-2.5-01 to ABIInfo Itanium layout and mangling Phase 3 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ITAN-2.5-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 3";
            component = "include/compiler/hir/ABIInfo.hpp, src/hir/ABIInfo.cpp";
            smtProof = "verification/smt/itanium_layout_proof.py";
            bmcProof = "verification/bmc/abi_info_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase2_itanium_abi.cpp";
        }
        objective {
            verify requirement req : ItaniumAbiLayoutVtablesMangling;
        }
    }

    verification def TraceArchHir01 {
        doc /* Traces REQ-ARCH-HIR-01 to HIR and HIRVerifier Phase 3 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-HIR-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 3";
            component = "include/compiler/hir/HIR.hpp, src/hir/HIR.cpp, include/compiler/hir/HIRVerifier.hpp, src/hir/HIRVerifier.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/hir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_hir.cpp";
        }
        objective {
            verify requirement req : HirLoweringAndStructuralVerifier;
        }
    }

    verification def TraceCpp2395401 {
        doc /* Traces REQ-CPP23-9.5.4-01 to coroutine lowering Phase 3 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-9.5.4-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 3";
            component = "src/hir/HIR.cpp, src/driver/CompilerDriver.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/coroutine_frame_bmc.cpp";
            tlaModel = "verification/tla/CoroutineLifecycle.tla";
            runtimeTest = "tests/unit/test_stage4_coroutines_modules.cpp";
        }
        objective {
            verify requirement req : StacklessCoroutinesLowering;
        }
    }

    verification def TraceCpp231401 {
        doc /* Traces REQ-CPP23-14-01 to exception unwinding Phase 3 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-14-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 3";
            component = "src/hir/HIR.cpp, src/ssa/SSA.cpp, src/x64/X64Machine.cpp, runtime/cxxabi_runtime.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/eh_unwind_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_exceptions.cpp";
        }
        objective {
            verify requirement req : ExceptionHandlingAndUnwindTables;
        }
    }

    verification def TraceArchSsa01 {
        doc /* Traces REQ-ARCH-SSA-01 to SSA and SSAVerifier Phase 3 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-SSA-01";
            subsystem = "SSA";
            status = "verified";
            targetPhase = "Phase 3";
            component = "include/compiler/ssa/SSA.hpp, src/ssa/SSA.cpp, include/compiler/ssa/SSAVerifier.hpp, src/ssa/SSAVerifier.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/ssa_verifier_bmc.cpp";
            tlaModel = "verification/tla/SsaDominance.tla";
            runtimeTest = "tests/unit/test_ssa_verifier.cpp";
        }
        objective {
            verify requirement req : SsaConstructionAndDominanceVerifier;
        }
    }

    verification def TraceArchOpt01 {
        doc /* Traces REQ-ARCH-OPT-01 to SSAOptimizer translation validation Phase 3 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-OPT-01";
            subsystem = "SSA";
            status = "verified";
            targetPhase = "Phase 3";
            component = "include/compiler/ssa/SSAOptimizer.hpp, src/ssa/SSAOptimizer.cpp";
            smtProof = "verification/smt/ssa_translation_validation.py";
            bmcProof = "verification/bmc/ssa_optimizer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase3_ssa_optimizer.cpp";
        }
        objective {
            verify requirement req : SsaOptimizationPassesRefinement;
        }
    }

    verification def TraceCpp23501 {
        doc /* Traces REQ-CPP23-5-01 to Token and Lexer Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-5-01";
            subsystem = "Lex";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/lex/Token.hpp, include/compiler/lex/Lexer.hpp, src/lex/Lexer.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/lexer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_lexer_parser.cpp";
        }
        objective {
            verify requirement req : LexicalPhasesAndTokenization;
        }
    }

    verification def TraceCpp231501 {
        doc /* Traces REQ-CPP23-15-01 to Preprocessor Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-15-01";
            subsystem = "Lex";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/lex/Preprocessor.hpp, src/lex/Preprocessor.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/preprocessor_bmc.cpp";
            tlaModel = "verification/tla/MacroHidingSet.tla";
            runtimeTest = "tests/unit/test_preprocessor.cpp";
        }
        objective {
            verify requirement req : PreprocessingDirectivesAndMacros;
        }
    }

    verification def TraceCpp236801 {
        doc /* Traces REQ-CPP23-6.8-01 to Type and TypeSystem Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.8-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/parse/Type.hpp, include/compiler/parse/TypeSystem.hpp, src/parse/TypeSystem.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/type_system_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_type_system.cpp";
        }
        objective {
            verify requirement req : CanonicalRecursiveTypeSystem;
        }
    }

    verification def TraceCpp23701 {
        doc /* Traces REQ-CPP23-7-01 to AST and Parser Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/parse/AST.hpp, src/parse/AST.cpp, include/compiler/parse/Parser.hpp, src/parse/Parser.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_parser_cpp23.cpp";
        }
        objective {
            verify requirement req : Cpp23GrammarAndAstConstruction;
        }
    }

    verification def TraceArchAst01 {
        doc /* Traces REQ-ARCH-AST-01 to ASTVerifier Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-AST-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/parse/ASTVerifier.hpp, src/parse/ASTVerifier.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/ast_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_lexer_parser.cpp";
        }
        objective {
            verify requirement req : AstStructuralVerifier;
        }
    }

    verification def TraceCpp236501 {
        doc /* Traces REQ-CPP23-6.5-01 to ScopeGraph and SemaLookup Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.5-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/sema/ScopeGraph.hpp, src/sema/SemaLookup.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/scope_graph_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
        }
        objective {
            verify requirement req : ScopeGraphAndQualifiedAdlLookup;
        }
    }

    verification def TraceCpp237701 {
        doc /* Traces REQ-CPP23-7.7-01 to ConstEval Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7.7-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/sema/ConstEval.hpp, src/sema/SemaConstEval.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/consteval_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_consteval.cpp";
        }
        objective {
            verify requirement req : ConstantExpressionEvaluation;
        }
    }

    verification def TraceCpp231101 {
        doc /* Traces REQ-CPP23-11-01 to SemaClass Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-11-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "src/sema/SemaClass.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/sema_class_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_class_model.cpp";
        }
        objective {
            verify requirement req : ClassHierarchyAccessAndSpecialMembers;
        }
    }

    verification def TraceCpp2312201 {
        doc /* Traces REQ-CPP23-12.2-01 to Overload and SemaOverload Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-12.2-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/sema/Overload.hpp, src/sema/SemaOverload.cpp";
            smtProof = "verification/smt/overload_ranking_proof.py";
            bmcProof = "verification/bmc/overload_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
        }
        objective {
            verify requirement req : OverloadResolutionAndConversionRanking;
        }
    }

    verification def TraceCpp231377301 {
        doc /* Traces REQ-CPP23-13.7.7.3-01 to SemaTemplate Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-13.7.7.3-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "src/sema/SemaTemplate.cpp";
            smtProof = "verification/smt/concept_subsumption_proof.py";
            bmcProof = "verification/bmc/sema_template_bmc.cpp";
            tlaModel = "verification/tla/TemplateDepth.tla";
            runtimeTest = "tests/unit/test_sema_templates_concepts.cpp";
        }
        objective {
            verify requirement req : TemplatesSfinaeAndConceptSubsumption;
        }
    }

    verification def TraceArchSema01 {
        doc /* Traces REQ-ARCH-SEMA-01 to Sema coordinator Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-SEMA-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/sema/Sema.hpp, src/sema/Sema.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/sema_core_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/clauses/test_iso_clauses.cpp";
        }
        objective {
            verify requirement req : SemanticAnalysisCoordinator;
        }
    }

    verification def TraceItan3101 {
        doc /* Traces REQ-ITAN-3.1-01 to runtime/cxxabi_runtime.cpp Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-ITAN-3.1-01";
            subsystem = "Runtime";
            status = "verified";
            targetPhase = "Phase 5";
            component = "runtime/cxxabi_runtime.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/cxxabi_runtime_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_link.cpp";
        }
        objective {
            verify requirement req : ItaniumCxxAbiRuntimeSupport;
        }
    }

    verification def TraceCpp231701 {
        doc /* Traces REQ-CPP23-17-01 to language-support stdlib headers Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-17-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/version, stdlib/cstddef, stdlib/cstdint, stdlib/cfloat, stdlib/climits, stdlib/limits, stdlib/stdfloat, stdlib/new, stdlib/typeinfo, stdlib/source_location, stdlib/exception, stdlib/initializer_list, stdlib/compare, stdlib/coroutine, stdlib/cstdarg, stdlib/cstdlib";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_lang_support_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_lang_support.cpp";
        }
        objective {
            verify requirement req : StdlibLanguageSupport;
        }
    }

    verification def TraceCpp231801 {
        doc /* Traces REQ-CPP23-18-01 to stdlib/concepts Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-18-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/concepts";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_concepts_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_metaprog.cpp";
        }
        objective {
            verify requirement req : StdlibConceptsLibrary;
        }
    }

    verification def TraceCpp231901 {
        doc /* Traces REQ-CPP23-19-01 to diagnostics stdlib headers Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-19-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/cassert, stdlib/cerrno, stdlib/stdexcept, stdlib/system_error, stdlib/stacktrace";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_diagnostics_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_lang_support.cpp";
        }
        objective {
            verify requirement req : StdlibDiagnosticsLibrary;
        }
    }

    verification def TraceCpp232001 {
        doc /* Traces REQ-CPP23-20-01 to memory stdlib headers Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-20-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/memory, stdlib/memory_resource, stdlib/scoped_allocator";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_memory_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_memory.cpp";
        }
        objective {
            verify requirement req : StdlibMemoryManagement;
        }
    }

    verification def TraceCpp232101 {
        doc /* Traces REQ-CPP23-21-01 to stdlib/type_traits Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-21-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/type_traits";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_type_traits_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_metaprog.cpp";
        }
        objective {
            verify requirement req : StdlibMetaprogramming;
        }
    }

    verification def TraceCpp232201 {
        doc /* Traces REQ-CPP23-22-01 to utility and vocab stdlib headers Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-22-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/utility, stdlib/tuple, stdlib/optional, stdlib/variant, stdlib/any, stdlib/expected, stdlib/bitset, stdlib/bit, stdlib/functional, stdlib/typeindex";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_vocab_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_vocab.cpp";
        }
        objective {
            verify requirement req : StdlibGeneralUtilitiesAndVocab;
        }
    }

    verification def TraceCpp232301 {
        doc /* Traces REQ-CPP23-23-01 to string stdlib headers Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-23-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/string, stdlib/string_view, stdlib/cstring";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_strings_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_strings.cpp";
        }
        objective {
            verify requirement req : StdlibStringsLibrary;
        }
    }

    verification def TraceCpp232401 {
        doc /* Traces REQ-CPP23-24-01 to container and view stdlib headers Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-24-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/array, stdlib/vector, stdlib/span, stdlib/mdspan";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_contiguous_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_contiguous.cpp";
        }
        objective {
            verify requirement req : StdlibContainersAndViews;
        }
    }

    verification def TraceCpp232501 {
        doc /* Traces REQ-CPP23-25-01 to stdlib/iterator Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-25-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/iterator";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_iterator_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_iterator.cpp";
        }
        objective {
            verify requirement req : StdlibIteratorsLibrary;
        }
    }

    verification def TraceCpp232601 {
        doc /* Traces REQ-CPP23-26-01 to stdlib/ranges Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-26-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/ranges";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_ranges_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_ranges_p1.cpp";
        }
        objective {
            verify requirement req : StdlibRangesLibrary;
        }
    }

    verification def TraceCpp232701 {
        doc /* Traces REQ-CPP23-27-01 to algorithm, numeric, cmath, and cstdio Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-27-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/algorithm, stdlib/numeric, stdlib/cmath, stdlib/cstdio";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_algorithms_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_algorithms.cpp";
        }
        objective {
            verify requirement req : StdlibAlgorithmsAndNumerics;
        }
    }

    verification def TraceCpp23D01 {
        doc /* Traces REQ-CPP23-D-01 to Annex D C headers and stdlib/__detail helpers Phase 5 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-D-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 5";
            component = "stdlib/stdarg.h, stdlib/stddef.h, stdlib/stdint.h, stdlib/__detail/__addressof.hpp, stdlib/__detail/__char_traits.hpp, stdlib/__detail/__compressed_pair.hpp, stdlib/__detail/__config.hpp, stdlib/__detail/__string_fwd.hpp, stdlib/__detail/__swap.hpp, stdlib/__detail/__type_traits_core.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_detail_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_foundation.cpp";
        }
        objective {
            verify requirement req : StdlibCCompatAndInternalDetail;
        }
    }

    verification def TraceCpp23693201 {
        doc /* Traces REQ-CPP23-6.9.3.2-01 to static constant initialization, NSDMI, and aggregate coercion checks. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.9.3.2-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/parse/AST.hpp, include/compiler/parse/Type.hpp, src/sema/Sema.cpp, src/sema/SemaConstEval.cpp, src/hir/HIR.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/consteval_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_regressions.cpp";
        }
        objective {
            verify requirement req : StaticConstantInitAndAggregateNsdmi;
        }
    }

    verification def TraceSdm2202 {
        doc /* Traces REQ-SDM-2.2-02 to X64Mnemonic kernel, SSE2, and x87 FPU modeling and encoding proofs. */
        @VerificationTrace {
            requirementId = "REQ-SDM-2.2-02";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/x64/X64Machine.hpp, src/x64/X64Machine.cpp, src/x64/X64Encoder.cpp";
            smtProof = "verification/smt/x64_encoder_proof.py";
            bmcProof = "verification/bmc/x64_encoder_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_regressions.cpp";
        }
        objective {
            verify requirement req : X64KernelAndFpuMnemonicSet;
        }
    }

    verification def TraceElf4301 {
        doc /* Traces REQ-ELF-4.3-01 to ELF64 linkage, weak undefined symbols, data relocations, and function sections. */
        @VerificationTrace {
            requirementId = "REQ-ELF-4.3-01";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/target/TargetInfo.hpp, include/compiler/driver/CompilerDriver.hpp, include/compiler/hir/HIR.hpp, include/compiler/ssa/SSA.hpp, include/compiler/x64/X64Machine.hpp, include/compiler/x64/X64Encoder.hpp, src/x64/ELF64Writer.cpp";
            smtProof = "verification/smt/elf64_reloc_proof.py";
            bmcProof = "verification/bmc/elf64_writer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_regressions.cpp";
        }
        objective {
            verify requirement req : Elf64SymbolLinkageAndFunctionSections;
        }
    }
}
