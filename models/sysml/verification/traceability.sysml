package CenturionTraceability {
    doc /* Verification traceability cases linking every requirement to proofs and tests. */
    private import VanguardNormative::*;
    private import CenturionTargetDiagRequirements::*;
    private import CenturionTcbAssumptions::*;
    private import CenturionCpp23LexPpRequirements::*;
    private import CenturionCpp23ParseTypeRequirements::*;
    private import CenturionCpp23SemaRequirements::*;
    private import CenturionCpp23EhCoroModRequirements::*;
    private import CenturionAbiIsaElfRequirements::*;
    private import CenturionCpp23StdlibRequirements::*;
    private import CenturionCpp23ComplianceRequirements::*;
    private import CenturionCpp23StdlibHostedRequirements::*;

    verification def TraceSysv31201 {
        doc /* Traces REQ-SYSV-3.1.2-01 to target layout code, proofs, and unit tests. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.1.2-01";
            subsystem = "Target";
            status = "verified";
            targetPhase = "Phase 0";
            component = "include/compiler/target/TargetInfo.hpp, src/compiler/target/TargetInfo.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
            testCategories = "unit, coverage";
            testTargets = "unit_ctest, coverage_host";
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
            component = "include/compiler/target/TargetInfo.hpp, src/compiler/target/TargetInfo.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
            testCategories = "unit, coverage";
            testTargets = "unit_ctest, coverage_host";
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
            component = "include/compiler/target/TargetInfo.hpp, src/compiler/target/TargetInfo.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
            testCategories = "unit, coverage";
            testTargets = "unit_ctest, coverage_host";
        }
        objective {
            verify requirement req : CodeModelAndTargetProfiles;
        }
    }

    verification def TraceVerificationTiers {
        doc /* Traces REQ-ARCH-GATES-01 to tools/check_gates.sh evidence. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-GATES-01";
            subsystem = "Architecture";
            status = "runtime";
            targetPhase = "Phase 0";
            component = "tools/check_gates.sh, tools/select_gate_tests.py, tests/selfhost/test_three_stage_bootstrap.py";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/verification/test_gate_schedule.py";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : VerificationTiers;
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
            testCategories = "security";
            testTargets = "security_static";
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
            component = "include/compiler/diag/Diagnostics.hpp, src/compiler/diag/Diagnostics.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
            testCategories = "unit, coverage";
            testTargets = "unit_ctest, coverage_host";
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
            component = "include/compiler/diag/SourceManager.hpp, src/compiler/diag/SourceManager.cpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_target_and_diag.cpp";
            testCategories = "unit, coverage";
            testTargets = "unit_ctest, coverage_host";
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
            component = "include/compiler/x64/X64Machine.hpp, src/compiler/x64/X64Machine.cpp, src/compiler/x64/X64MachineInternal.hpp, src/compiler/x64/X64RegAlloc.cpp, src/compiler/x64/X64LowerExpr.cpp, src/compiler/x64/X64LowerMemAndCall.cpp, src/compiler/x64/X64LowerEhAndAtomic.cpp, src/compiler/x64/X64LowerInlineAsm.cpp, include/compiler/x64/MIRVerifier.hpp, src/compiler/x64/MIRVerifier.cpp";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/mir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_x64_mir_elf.cpp";
            testCategories = "unit, smoke";
            testTargets = "unit_ctest, smoke_freestanding";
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
            component = "include/compiler/x64/X64Encoder.hpp, src/compiler/x64/X64Encoder.cpp, src/compiler/x64/X64EncoderInsts.cpp, src/compiler/x64/X64EncoderInternal.hpp";
            smtProof = "verification/smt/x64_encoder_proof.py";
            bmcProof = "verification/bmc/x64_encoder_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_x64_backend.cpp";
            testCategories = "unit, smoke";
            testTargets = "unit_ctest, smoke_freestanding";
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
            component = "include/compiler/x64/ELF64Writer.hpp, src/compiler/x64/ELF64Writer.cpp, src/compiler/x64/ELF64EhAndSections.cpp, src/compiler/x64/ELF64Symbols.cpp, src/compiler/x64/ELF64Internal.hpp";
            smtProof = "verification/smt/elf64_reloc_proof.py";
            bmcProof = "verification/bmc/elf64_writer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_x64_mir_elf.cpp";
            testCategories = "unit, smoke";
            testTargets = "unit_ctest, smoke_freestanding";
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
            component = "include/compiler/driver/CompilerDriver.hpp, src/compiler/driver/CompilerDriver.cpp, src/compiler/driver/CompilerDriverModules.cpp, src/compiler/driver/CompilerDriverPipeline.cpp, src/compiler/driver/CompilerDriverInternal.hpp, src/compiler/driver/main.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/driver_options_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_driver.cpp";
            testCategories = "unit, performance";
            testTargets = "unit_ctest, performance_driver_budget";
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
            component = "include/compiler/driver/CompilerDriver.hpp, src/compiler/driver/CompilerDriver.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/bmi_module_bmc.cpp";
            tlaModel = "verification/tla/ModuleImportDag.tla";
            runtimeTest = "tests/unit/test_phase3_modules_coroutines.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/hir/ABIInfo.hpp, src/compiler/hir/ABIInfo.cpp, src/compiler/hir/ABIInfoInternal.hpp, src/compiler/hir/ABIInfoCanonical.cpp, src/compiler/hir/ABIInfoMangle.cpp";
            smtProof = "verification/smt/sysv_abi_proof.py";
            bmcProof = "verification/bmc/abi_info_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_abi.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/hir/ABIInfo.hpp, src/compiler/hir/ABIInfo.cpp, src/compiler/hir/ABIInfoInternal.hpp, src/compiler/hir/ABIInfoCanonical.cpp, src/compiler/hir/ABIInfoMangle.cpp";
            smtProof = "verification/smt/itanium_layout_proof.py";
            bmcProof = "verification/bmc/abi_info_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase2_itanium_abi.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/hir/HIR.hpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRDeclInternal.hpp, src/compiler/hir/HIRDeclFunc.cpp, src/compiler/hir/HIRDeclGlobal.cpp, src/compiler/hir/HIRDeclVtable.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRExprInternal.hpp, src/compiler/hir/HIRExprBinary.cpp, src/compiler/hir/HIRExprBuiltins.cpp, src/compiler/hir/HIRExprCall.cpp, src/compiler/hir/HIRExprCastUnary.cpp, src/compiler/hir/HIRExprInitList.cpp, src/compiler/hir/HIRExprLValue.cpp, src/compiler/hir/HIRExprRuntime.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRStmtInternal.hpp, src/compiler/hir/HIRStmtControl.cpp, src/compiler/hir/HIRStmtCoroAwait.cpp, src/compiler/hir/HIRStmtCoroFunc.cpp, src/compiler/hir/HIRStmtCoroUtil.cpp, src/compiler/hir/HIRStmtStatic.cpp, src/compiler/hir/HIRStmtVarDecl.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/hir/HIRClassABIInternal.hpp, src/compiler/hir/HIRClassCopy.cpp, src/compiler/hir/HIRClassNSDMI.cpp, src/compiler/hir/HIRClassRTTI.cpp, include/compiler/hir/HIRVerifier.hpp, src/compiler/hir/HIRVerifier.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/hir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_hir.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/driver/CompilerDriver.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/coroutine_frame_bmc.cpp";
            tlaModel = "verification/tla/CoroutineLifecycle.tla";
            runtimeTest = "tests/unit/test_stage4_coroutines_modules.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/ssa/SSA.cpp, src/compiler/x64/X64Machine.cpp, runtime/cxxabi_runtime.cpp, include/compiler/hir/HIR.hpp, include/compiler/ssa/SSA.hpp, include/compiler/x64/X64Machine.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/eh_unwind_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_exceptions.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/ssa/SSA.hpp, src/compiler/ssa/SSA.cpp, src/compiler/ssa/SSAInternal.hpp, src/compiler/ssa/SSAEH.cpp, src/compiler/ssa/SSAExpr.cpp, src/compiler/ssa/SSAStmt.cpp, include/compiler/ssa/SSAVerifier.hpp, src/compiler/ssa/SSAVerifier.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/ssa_verifier_bmc.cpp";
            tlaModel = "verification/tla/SsaDominance.tla";
            runtimeTest = "tests/unit/test_ssa_verifier.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/ssa/SSAOptimizer.hpp, src/compiler/ssa/SSAOptimizer.cpp, src/compiler/ssa/SSAOptimizerInternal.hpp, src/compiler/ssa/SSAOptimizerConstFold.cpp, src/compiler/ssa/SSAOptimizerMem2RegInline.cpp";
            smtProof = "verification/smt/ssa_translation_validation.py";
            bmcProof = "verification/bmc/ssa_optimizer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase3_ssa_optimizer.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : SsaOptimisationPassesRefinement;
        }
    }

    verification def TraceCpp23501 {
        doc /* Traces REQ-CPP23-5-01 to Token and Lexer Phase 4 proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-5-01";
            subsystem = "Lex";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/lex/Token.hpp, include/compiler/lex/Lexer.hpp, src/compiler/lex/Lexer.cpp, src/compiler/lex/LexerInternal.hpp, src/compiler/lex/LexerEscapes.cpp, src/compiler/lex/LexerLiterals.cpp, src/compiler/lex/LexerTables.cpp, src/compiler/lex/LexerUnicode.cpp, src/compiler/lex/LexerXidStart.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/lexer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_lexer_parser.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            component = "include/compiler/lex/Preprocessor.hpp, src/compiler/lex/Preprocessor.cpp, src/compiler/lex/PreprocessorInternal.hpp, src/compiler/lex/PreprocessorCondExpr.cpp, src/compiler/lex/PreprocessorDirectives.cpp, src/compiler/lex/PreprocessorLines.cpp, src/compiler/lex/PreprocessorMacro.cpp, src/compiler/lex/PreprocessorProbes.cpp, src/compiler/lex/PreprocessorText.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/preprocessor_bmc.cpp";
            tlaModel = "verification/tla/MacroHidingSet.tla";
            runtimeTest = "tests/unit/test_preprocessor.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            component = "include/compiler/parse/Type.hpp, include/compiler/parse/TypeSystem.hpp, src/compiler/parse/TypeSystem.cpp, src/compiler/parse/TypeSystemInternal.hpp, src/compiler/parse/TypeSystemQueries.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/type_system_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_type_system.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            component = "include/compiler/parse/AST.hpp, include/compiler/parse/ASTExpr.hpp, include/compiler/parse/ASTStmt.hpp, include/compiler/parse/ASTDecl.hpp, src/compiler/parse/AST.cpp, include/compiler/parse/Parser.hpp, src/compiler/parse/Parser.cpp, src/compiler/parse/ParserInternal.hpp, src/compiler/parse/ParserModules.cpp, src/compiler/parse/ParserTopLevel.cpp, src/compiler/parse/ParserDeclInternal.hpp, src/compiler/parse/ParserDeclAttr.cpp, src/compiler/parse/ParserDeclDeclarator.cpp, src/compiler/parse/ParserDeclEnumUsing.cpp, src/compiler/parse/ParserDeclMember.cpp, src/compiler/parse/ParserDeclTemplate.cpp, src/compiler/parse/ParserDeclTemplateBody.cpp, src/compiler/parse/ParserDeclType.cpp, src/compiler/parse/ParserStmtInternal.hpp, src/compiler/parse/ParserStmtControl.cpp, src/compiler/parse/ParserStmtVar.cpp, src/compiler/parse/ParserExprInternal.hpp, src/compiler/parse/ParserExprUnary.cpp, src/compiler/parse/ParserExprPostfix.cpp, src/compiler/parse/ParserExprPrimary.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_parser_cpp23.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            component = "include/compiler/parse/ASTVerifier.hpp, src/compiler/parse/ASTVerifier.cpp, src/compiler/parse/ASTVerifierInternal.hpp, src/compiler/parse/ASTVerifierExpr.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/ast_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_lexer_parser.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            component = "include/compiler/sema/ScopeGraph.hpp, src/compiler/sema/SemaLookup.cpp, src/compiler/sema/SemaLookupInternal.hpp, src/compiler/sema/SemaLookupADL.cpp, src/compiler/sema/SemaLookupNames.cpp, include/compiler/sema/Sema.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/scope_graph_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/sema/ConstEval.hpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/sema/SemaConstEvalInternal.hpp, src/compiler/sema/SemaConstEvalAlloc.cpp, src/compiler/sema/SemaConstEvalBinary.cpp, src/compiler/sema/SemaConstEvalCall.cpp, src/compiler/sema/SemaConstEvalCtor.cpp, src/compiler/sema/SemaConstEvalExpr.cpp, src/compiler/sema/SemaConstEvalHelpers.cpp, src/compiler/sema/SemaConstEvalLifetime.cpp, src/compiler/sema/SemaConstEvalMath.cpp, src/compiler/sema/SemaConstEvalObject.cpp, src/compiler/sema/SemaConstEvalStmt.cpp, include/compiler/sema/Sema.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/consteval_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_consteval.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "src/compiler/sema/SemaClass.cpp, src/compiler/sema/SemaClassInternal.hpp, src/compiler/sema/SemaClassBases.cpp, src/compiler/sema/SemaClassLayout.cpp, src/compiler/sema/SemaClassSpecial.cpp, src/compiler/sema/SemaClassTraits.cpp, src/compiler/sema/SemaClassTraitsConv.cpp, src/compiler/sema/SemaClassVtable.cpp, include/compiler/sema/Sema.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/sema_class_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_class_model.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/sema/Overload.hpp, src/compiler/sema/SemaOverload.cpp, src/compiler/sema/SemaOverloadInternal.hpp, src/compiler/sema/SemaOverloadCompare.cpp, src/compiler/sema/SemaOverloadConvert.cpp, src/compiler/sema/SemaOverloadDefaulted.cpp, src/compiler/sema/SemaOverloadICS.cpp, include/compiler/sema/Sema.hpp, src/compiler/sema/SemaClassTraitsConv.cpp";
            smtProof = "verification/smt/overload_ranking_proof.py";
            bmcProof = "verification/bmc/overload_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateDeductInternal.hpp, src/compiler/sema/SemaTemplateDeductCloneExpr.cpp, src/compiler/sema/SemaTemplateDeductCloneStmt.cpp, src/compiler/sema/SemaTemplateDeductGuide.cpp, src/compiler/sema/SemaTemplateDeductMatch.cpp, src/compiler/sema/SemaTemplateDeductOverload.cpp, src/compiler/sema/SemaTemplateDeductPattern.cpp, src/compiler/sema/SemaTemplateDeductSubst.cpp, src/compiler/sema/SemaTemplateDeductTraits.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaTemplateInstantiateInternal.hpp, src/compiler/sema/SemaTemplateInstantiateClass.cpp, src/compiler/sema/SemaTemplateInstantiateFunc.cpp, src/compiler/sema/SemaTemplateInstantiateHelpers.cpp, src/compiler/sema/SemaTemplateInstantiateLookup.cpp, src/compiler/sema/SemaTemplateInstantiateMembers.cpp, src/compiler/sema/SemaConcepts.cpp, include/compiler/sema/Sema.hpp";
            smtProof = "verification/smt/concept_subsumption_proof.py";
            bmcProof = "verification/bmc/sema_template_bmc.cpp";
            tlaModel = "verification/tla/TemplateDepth.tla";
            runtimeTest = "tests/unit/test_sema_templates_concepts.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/sema/Sema.hpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaCoreInternal.hpp, src/compiler/sema/SemaCoreTypeInternal.hpp, src/compiler/sema/SemaCoreExprInternal.hpp, src/compiler/sema/SemaCoreAnalyseInternal.hpp, src/compiler/sema/SemaCoreCallInternal.hpp, src/compiler/sema/SemaCoreStmtInternal.hpp, src/compiler/sema/SemaCoreHelpers.cpp, src/compiler/sema/SemaCoreFreeVars.cpp, src/compiler/sema/SemaCoreCore1.cpp, src/compiler/sema/SemaCoreCore2.cpp, src/compiler/sema/SemaCoreCore3.cpp, src/compiler/sema/SemaCoreAnalyse1.cpp, src/compiler/sema/SemaCoreAnalyse2.cpp, src/compiler/sema/SemaCoreAnalyse3.cpp, src/compiler/sema/SemaCoreAnalyse4.cpp, src/compiler/sema/SemaCoreAnalyse5.cpp, src/compiler/sema/SemaCoreType1.cpp, src/compiler/sema/SemaCoreType2.cpp, src/compiler/sema/SemaCoreType3.cpp, src/compiler/sema/SemaCoreStmt1.cpp, src/compiler/sema/SemaCoreStmt2.cpp, src/compiler/sema/SemaCoreStmt3.cpp, src/compiler/sema/SemaCoreStmt4.cpp, src/compiler/sema/SemaCoreExpr1.cpp, src/compiler/sema/SemaCoreExpr2.cpp, src/compiler/sema/SemaCoreExpr3.cpp, src/compiler/sema/SemaCoreExpr4.cpp, src/compiler/sema/SemaCoreExpr5.cpp, src/compiler/sema/SemaCoreExpr6.cpp, src/compiler/sema/SemaCoreBinaryExpr1.cpp, src/compiler/sema/SemaCoreBinaryExpr2.cpp, src/compiler/sema/SemaCoreCall1.cpp, src/compiler/sema/SemaCoreCall2.cpp, src/compiler/sema/SemaCoreCall3.cpp, src/compiler/sema/SemaCoreCall4.cpp, src/compiler/sema/SemaCoreCall5.cpp, src/compiler/sema/SemaCoreCall6.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/sema_core_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/clauses/test_iso_clauses.cpp";
            testCategories = "resilience";
            testTargets = "resilience_iso_clauses";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "stdlib/version, stdlib/cstddef, stdlib/cstdint, stdlib/__detail/__wide_integer.hpp, stdlib/cfloat, stdlib/climits, stdlib/limits, stdlib/stdfloat, stdlib/new, stdlib/typeinfo, stdlib/source_location, stdlib/exception, stdlib/initializer_list, stdlib/compare, stdlib/coroutine, stdlib/cstdarg, stdlib/cstdlib";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_lang_support_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_lang_support.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StdlibCCompatAndInternalDetail;
        }
    }

    verification def TraceCpp23693201 {
        doc /* Traces REQ-CPP23-6.9.3.2-01 to static constant initialisation, NSDMI, and aggregate coercion checks. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.9.3.2-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/parse/AST.hpp, include/compiler/parse/Type.hpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/hir/HIRDeclGlobal.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/consteval_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_regressions.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StaticConstantInitAndAggregateNsdmi;
        }
    }

    verification def TraceSdm2202 {
        doc /* Traces REQ-SDM-2.2-02 to X64Mnemonic kernel, SSE2, and x87 FPU modelling and encoding proofs. */
        @VerificationTrace {
            requirementId = "REQ-SDM-2.2-02";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 4";
            component = "include/compiler/x64/X64Machine.hpp, src/compiler/x64/X64Machine.cpp, src/compiler/x64/X64Encoder.cpp";
            smtProof = "verification/smt/x64_encoder_proof.py";
            bmcProof = "verification/bmc/x64_encoder_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_regressions.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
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
            component = "include/compiler/target/TargetInfo.hpp, include/compiler/driver/CompilerDriver.hpp, include/compiler/hir/HIR.hpp, include/compiler/ssa/SSA.hpp, include/compiler/x64/X64Machine.hpp, include/compiler/x64/X64Encoder.hpp, src/compiler/x64/ELF64Writer.cpp";
            smtProof = "verification/smt/elf64_reloc_proof.py";
            bmcProof = "verification/bmc/elf64_writer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_regressions.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : Elf64SymbolLinkageAndFunctionSections;
        }
    }

    verification def TraceCpp234101 {
        doc /* Traces REQ-CPP23-4.1-01 to verified hosted/freestanding conformance modes, -Werror diagnostics, and Annex B translation limits. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-01";
            subsystem = "Compliance";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/diag/Diagnostics.hpp, src/compiler/diag/Diagnostics.cpp, include/compiler/driver/CompilerDriver.hpp, src/compiler/driver/CompilerDriver.cpp, src/compiler/driver/main.cpp, include/compiler/parse/Parser.hpp, src/compiler/parse/Parser.cpp, include/compiler/sema/Sema.hpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/lex/Preprocessor.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/driver_options_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_driver.cpp";
            testCategories = "unit, performance";
            testTargets = "unit_ctest, performance_driver_budget";
        }
        objective {
            verify requirement req : ImplementationComplianceAndDiagnostics;
        }
    }

    verification def TraceCpp234601 {
        doc /* Traces REQ-CPP23-4.6-01 to verified sequencing order and volatile preservation proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.6-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 7";
            component = "src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/ssa/SSA.cpp, src/compiler/ssa/SSAOptimizer.cpp";
            smtProof = "verification/smt/ssa_translation_validation.py";
            bmcProof = "verification/bmc/hir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase3_ssa_optimizer.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : ProgramExecutionAndSequencingOrder;
        }
    }

    verification def TraceCpp234701 {
        doc /* Traces REQ-CPP23-4.7-01 to verified Phase 9 memory model and atomic lowering proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.7-01";
            subsystem = "X64";
            status = "verified";
            targetPhase = "";
            component = "src/compiler/x64/X64Machine.cpp, src/compiler/x64/X64Encoder.cpp, include/compiler/x64/X64Machine.hpp";
            smtProof = "verification/smt/x64_encoder_proof.py";
            bmcProof = "verification/bmc/x64_encoder_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_memory_model.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : MemoryModelAndAtomicLowering;
        }
    }

    verification def TraceCpp234102 {
        doc /* Traces REQ-CPP23-4.1-02 to Phase 10 external conformance suite, zero-ICE, zero Layer 1 runtime crashes, Pure-ISO C++23 compliance reporting, differential oracle, and self-host closure. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-02";
            subsystem = "Compliance";
            status = "runtime";
            targetPhase = "";
            component = "include/compiler/driver/CompilerDriver.hpp, src/compiler/driver/CompilerDriver.cpp";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase10_selfhost_conformance.cpp";
            testCategories = "unit, system";
            testTargets = "unit_ctest, system_conformance_runner";
        }
        objective {
            verify requirement req : ExternalConformanceSuiteAndSelfHostClosure;
        }
    }

    verification def TraceCpp23502 {
        doc /* Traces REQ-CPP23-5-02 to Phase 6 Unicode identifier, escape, extended float, and UDL token proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-5-02";
            subsystem = "Lex";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/lex/Token.hpp, include/compiler/lex/Lexer.hpp, src/compiler/lex/Lexer.cpp, src/compiler/parse/Parser.cpp, src/compiler/sema/Sema.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/lexer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_lexer_parser.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : Cpp23UnicodeLiteralsAndUdlTokens;
        }
    }

    verification def TraceCpp231502 {
        doc /* Traces REQ-CPP23-15-02 to Phase 6 preprocessor directives, feature macros, and compiler intrinsics proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-15-02";
            subsystem = "Lex";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/lex/Preprocessor.hpp, src/compiler/lex/Preprocessor.cpp, include/compiler/parse/Type.hpp, include/compiler/parse/AST.hpp, src/compiler/parse/Parser.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaClass.cpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/sema/SemaOverload.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/driver/CompilerDriver.cpp, include/compiler/sema/Sema.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/preprocessor_bmc.cpp";
            tlaModel = "verification/tla/MacroHidingSet.tla";
            runtimeTest = "tests/unit/test_preprocessor.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : Cpp23PreprocessingDirectivesAndIntrinsics;
        }
    }

    verification def TraceCpp23702 {
        doc /* Traces REQ-CPP23-7-02 to verified C++23 expression and declaration grammar, UDL calls, placement new, friend templates, and pack expansions. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7-02";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/parse/AST.hpp, include/compiler/parse/ASTStmt.hpp, include/compiler/parse/Parser.hpp, src/compiler/parse/Parser.cpp, src/compiler/parse/ASTVerifier.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaClass.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/sema/SemaCoreBinaryExpr2.cpp, src/compiler/sema/SemaCoreExpr5.cpp, src/compiler/sema/SemaCoreExpr3.cpp, src/compiler/sema/SemaCoreExpr4.cpp, src/compiler/sema/SemaCoreStmt4.cpp, src/compiler/x64/X64LowerExpr.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_parser_cpp23.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : Cpp23FullExpressionAndDeclarationGrammar;
        }
    }

    verification def TraceCpp23801 {
        doc /* Traces REQ-CPP23-8-01 to verified C++23 statement parsing, init-bypass diagnostics, and P2718 lifetime extension. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-8-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/parse/AST.hpp, include/compiler/parse/Parser.hpp, src/compiler/parse/Parser.cpp, include/compiler/sema/Sema.hpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_parser_cpp23.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : Cpp23StatementsAndLifetimeExtension;
        }
    }

    verification def TraceCpp23901 {
        doc /* Traces REQ-CPP23-9-01 to verified C++23 declarators, CTAD, structured bindings, explicit(bool), and attribute semantics. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-9-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/parse/AST.hpp, include/compiler/parse/Parser.hpp, src/compiler/parse/Parser.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaClass.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/sema/SemaCoreStmt2.cpp, src/compiler/sema/SemaCoreType3.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/sema_core_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_class_model.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : Cpp23DeclaratorsCtadStructuredBindingsAndAttributes;
        }
    }

    verification def TraceCpp236301 {
        doc /* Traces REQ-CPP23-6.3-01 to Phase 6 ODR enforcement, redeclarations, and complete-class context lookup proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.3-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/parse/AST.hpp, include/compiler/parse/Parser.hpp, src/compiler/parse/Parser.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaLookup.cpp, src/compiler/sema/SemaClass.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/scope_graph_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_class_model.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : OdrScopesAndCompleteClassLookup;
        }
    }

    verification def TraceCpp236502 {
        doc /* Traces REQ-CPP23-6.5-02 to Phase 6 qualified using, inherited static, elaborated type, and hidden-friend lookup proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.5-02";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 6";
            component = "include/compiler/parse/Type.hpp, include/compiler/parse/AST.hpp, src/compiler/parse/Parser.cpp, include/compiler/sema/ScopeGraph.hpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaClass.cpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/sema/SemaLookup.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/parse/ParserDeclMember.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/scope_graph_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : QualifiedUsingInheritedStaticAndHiddenFriendLookup;
        }
    }

    verification def TraceCpp236601 {
        doc /* Traces REQ-CPP23-6.6-01 to verified linkage, storage duration, lifetime, and init order proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.6-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 7";
            component = "include/compiler/parse/AST.hpp, src/compiler/parse/Parser.cpp, src/compiler/sema/Sema.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, runtime/cxxabi_runtime.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/hir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase2_itanium_abi.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : LinkageStorageDurationsObjectLifetimesAndInitOrder;
        }
    }

    verification def TraceCpp237201 {
        doc /* Traces REQ-CPP23-7.2-01 to verified value categories, copy elision, and operator semantics proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7.2-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 7";
            component = "include/compiler/parse/AST.hpp, src/compiler/parse/Parser.cpp, include/compiler/sema/Sema.hpp, src/compiler/sema/Sema.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/ssa/SSA.cpp, runtime/cxxabi_runtime.cpp, src/compiler/sema/SemaCoreCall3.cpp, src/compiler/sema/SemaCoreCall4.cpp, src/compiler/sema/SemaCoreAnalyse2.cpp, src/compiler/hir/HIRExprRuntime.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/sema_core_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase4_core_cpp23.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : ValueCategoriesCopyElisionAndOperators;
        }
    }

    verification def TraceCpp237702 {
        doc /* Traces REQ-CPP23-7.7-02 to verified full C++23 constexpr and consteval engine proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7.7-02";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 7";
            component = "include/compiler/sema/ConstEval.hpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, stdlib/type_traits";
            smtProof = "";
            bmcProof = "verification/bmc/consteval_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_consteval.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : FullCpp23ConstexprAndConstevalEngine;
        }
    }

    verification def TraceCpp231102 {
        doc /* Traces REQ-CPP23-11-02 to deducing this, defaulted comparisons, out-of-line statics, virtual bases, friend templates, and constrained triviality. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-11-02";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 7";
            component = "src/compiler/parse/Parser.cpp, src/compiler/sema/SemaClass.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/sema_class_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_class_model.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : Cpp23ClassFeaturesDeducingThisAndComparisons;
        }
    }

    verification def TraceCpp231201 {
        doc /* Traces REQ-CPP23-12-01 to verified overload rewriting, ref-qualifier ranking, and UDL resolution proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-12-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 7";
            component = "include/compiler/parse/AST.hpp, include/compiler/sema/Sema.hpp, include/compiler/sema/Overload.hpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaOverload.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/sema/SemaCoreCall2.cpp";
            smtProof = "verification/smt/overload_ranking_proof.py";
            bmcProof = "verification/bmc/overload_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : FullCpp23OverloadRewritingAndUdlResolution;
        }
    }

    verification def TraceCpp2313701 {
        doc /* Traces REQ-CPP23-13.7-01 to partial specialisations, variadic packs, class/float/auto NTTPs, and explicit instantiation. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-13.7-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 7";
            component = "include/compiler/parse/Type.hpp, src/compiler/parse/Parser.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, include/compiler/parse/AST.hpp, include/compiler/parse/ASTDecl.hpp, include/compiler/parse/Parser.hpp, src/compiler/parse/ParserDeclTemplateBody.cpp, src/compiler/sema/SemaTemplateInstantiateLookup.cpp";
            smtProof = "verification/smt/concept_subsumption_proof.py";
            bmcProof = "verification/bmc/sema_template_bmc.cpp";
            tlaModel = "verification/tla/TemplateDepth.tla";
            runtimeTest = "tests/unit/test_sema_templates_concepts.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : TemplatePartialSpecVariadicPacksAndClassNttps;
        }
    }

    verification def TraceCpp2313801 {
        doc /* Traces REQ-CPP23-13.8-01 to two-phase name lookup, dependent expressions, partial ordering, and constraint caching. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-13.8-01";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 7";
            component = "src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp, src/compiler/sema/SemaConcepts.cpp, src/compiler/sema/SemaLookup.cpp, src/compiler/sema/SemaCoreType3.cpp, src/compiler/sema/SemaTemplateInstantiateClass.cpp";
            smtProof = "verification/smt/concept_subsumption_proof.py";
            bmcProof = "verification/bmc/sema_template_bmc.cpp";
            tlaModel = "verification/tla/TemplateDepth.tla";
            runtimeTest = "tests/unit/test_sema_templates_concepts.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : TwoPhaseTemplateLookupAndDependentExpressions;
        }
    }

    verification def TraceCpp2395402 {
        doc /* Traces REQ-CPP23-9.5.4-02 to coroutine protocol, symmetric transfer, await_transform, and promise allocation hooks. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-9.5.4-02";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 7";
            component = "include/compiler/parse/AST.hpp, src/compiler/sema/Sema.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/parse/ParserDeclDeclarator.cpp, src/compiler/sema/SemaCoreExpr1.cpp, src/compiler/hir/HIRStmtCoroFunc.cpp, src/compiler/hir/HIRStmtCoroAwait.cpp, src/compiler/hir/HIRStmtCoroUtil.cpp, src/compiler/hir/ABIInfoMangle.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/coroutine_frame_bmc.cpp";
            tlaModel = "verification/tla/CoroutineLifecycle.tla";
            runtimeTest = "tests/unit/test_stage4_coroutines_modules.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : FullCpp23CoroutineProtocolAndTransfer;
        }
    }

    verification def TraceCpp231002 {
        doc /* Traces REQ-CPP23-10-02 to module fragments, partitions, header units, ODR isolation, and import std / std.compat. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-10-02";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 7";
            component = "include/compiler/driver/CompilerDriver.hpp, src/compiler/driver/CompilerDriver.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/bmi_module_bmc.cpp";
            tlaModel = "verification/tla/ModuleImportDag.tla";
            runtimeTest = "tests/unit/test_stage4_coroutines_modules.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : FullCpp23ModulesPartitionsHeaderUnitsAndStdModule;
        }
    }

    verification def TraceCpp231402 {
        doc /* Traces REQ-CPP23-14-02 to verified exception handling, noexcept types, and freestanding hygiene proofs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-14-02";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 7";
            component = "src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/ssa/SSA.cpp, src/compiler/x64/X64Machine.cpp, src/compiler/driver/CompilerDriver.cpp, runtime/cxxabi_runtime.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/eh_unwind_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_exceptions.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : FullCpp23ExceptionsNoexceptTypeAndFreestandingHygiene;
        }
    }

    verification def TraceCpp231601 {
        doc /* Traces REQ-CPP23-16-01 to verified Phase 8 library compliance and truthful feature-test macros. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-16-01";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/version, stdlib/__detail/__config.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_lang_support_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_support_concepts_diag.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StdlibComplianceAndFeatureTestMacros;
        }
    }

    verification def TraceCpp231702 {
        doc /* Traces REQ-CPP23-17-02 to verified Phase 8 full language-support stdlib conformance. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-17-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/csetjmp, stdlib/csignal, stdlib/compare, stdlib/source_location, stdlib/stdfloat, stdlib/limits, stdlib/exception, stdlib/typeinfo";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_lang_support_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_support_concepts_diag.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StdlibLanguageSupportFullConformance;
        }
    }

    verification def TraceCpp231802 {
        doc /* Traces REQ-CPP23-18-02 to verified Phase 8 full concepts library conformance. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-18-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/concepts, stdlib/compare";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_concepts_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_support_concepts_diag.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StdlibConceptsFullConformance;
        }
    }

    verification def TraceCpp231902 {
        doc /* Traces REQ-CPP23-19-02 to verified Phase 8 diagnostics and stacktrace capture conformance. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-19-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/stacktrace, stdlib/system_error, stdlib/stdexcept";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_diagnostics_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_support_concepts_diag.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StdlibDiagnosticsAndStacktraceCapture;
        }
    }

    verification def TraceCpp232002 {
        doc /* Traces REQ-CPP23-20-02 to verified Phase 8 full memory management C++23 conformance. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-20-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/memory, stdlib/memory_resource, stdlib/scoped_allocator";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_memory_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_memory_traits_ratio.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StdlibMemoryFullCpp23Conformance;
        }
    }

    verification def TraceCpp232102 {
        doc /* Traces REQ-CPP23-21-02 to verified Phase 8 intrinsic-backed type_traits and ratio. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-21-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/type_traits, stdlib/ratio";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_type_traits_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_memory_traits_ratio.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : StdlibMetaprogrammingIntrinsicsAndRatio;
        }
    }

    verification def TraceCpp232202 {
        doc /* Traces REQ-CPP23-22-02 to verified Phase 8 charconv, format, and vocabulary header conformance. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-22-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/charconv, stdlib/format, stdlib/expected, stdlib/optional, stdlib/variant, stdlib/any, stdlib/tuple, stdlib/utility, stdlib/functional";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_vocab_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_charconv_format_strings.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibCharconvFormatAndVocabConformance;
        }
    }

    verification def TraceCpp232302 {
        doc /* Traces REQ-CPP23-23-02 to verified Phase 8 strings, char classification, and UDLs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-23-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/cctype, stdlib/cwctype, stdlib/cwchar, stdlib/cuchar, stdlib/string, stdlib/string_view, stdlib/cstring";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_strings_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_charconv_format_strings.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibStringsCharClassificationAndUdls;
        }
    }

    verification def TraceCpp232402 {
        doc /* Traces REQ-CPP23-24-02 to verified Phase 8 sequence, associative, unordered, and flat containers. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-24-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/__detail/__from_range.hpp, stdlib/__detail/__rb_tree.hpp, stdlib/array, stdlib/vector, stdlib/deque, stdlib/forward_list, stdlib/list, stdlib/map, stdlib/set, stdlib/unordered_map, stdlib/unordered_set, stdlib/queue, stdlib/stack, stdlib/flat_map, stdlib/flat_set, stdlib/span, stdlib/mdspan";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_contiguous_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_containers.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibSequenceAssociativeUnorderedAndFlatContainers;
        }
    }

    verification def TraceCpp232602 {
        doc /* Traces REQ-CPP23-26-02 to verified Phase 8 full ranges views and coroutine generator. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-26-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/iterator, stdlib/ranges, stdlib/coroutine, stdlib/generator";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_ranges_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_ranges_generator_numerics.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibFullRangesViewsAndGenerator;
        }
    }

    verification def TraceCpp232702 {
        doc /* Traces REQ-CPP23-27-02 to verified Phase 8 execution policies and full numerics. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-27-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "Phase 8";
            component = "stdlib/execution, stdlib/algorithm, stdlib/numeric, stdlib/cmath, stdlib/cfenv, stdlib/complex, stdlib/numbers, stdlib/random, stdlib/valarray";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_algorithms_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase8_ranges_generator_numerics.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibExecutionPoliciesAndFullNumerics;
        }
    }

    verification def TraceCpp23D02 {
        doc /* Traces REQ-CPP23-D-02 to verified Phase 9 full Annex D C compatibility headers. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-D-02";
            subsystem = "Stdlib";
            status = "verified";
            targetPhase = "";
            component = "stdlib/assert.h, stdlib/ctype.h, stdlib/errno.h, stdlib/fenv.h, stdlib/float.h, stdlib/inttypes.h, stdlib/limits.h, stdlib/locale.h, stdlib/math.h, stdlib/setjmp.h, stdlib/signal.h, stdlib/stdarg.h, stdlib/stdbool.h, stdlib/stddef.h, stdlib/stdint.h, stdlib/stdio.h, stdlib/stdlib.h, stdlib/string.h, stdlib/strstream, stdlib/tgmath.h, stdlib/time.h, stdlib/uchar.h, stdlib/wchar.h, stdlib/wctype.h";
            smtProof = "";
            bmcProof = "verification/bmc/stdlib_detail_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_iostreams_print_annex_d.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibFullAnnexDCCompatibilityHeaders;
        }
    }

    verification def TraceCpp232901 {
        doc /* Traces REQ-CPP23-29-01 to verified Phase 9 chrono, calendars, time zones, and ctime. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-29-01";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "";
            component = "models/sysml/architecture/backend_runtime.sysml, stdlib/chrono, stdlib/ctime, stdlib/version";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_chrono_locale.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibTimeChronoAndCalendars;
        }
    }

    verification def TraceCpp233001 {
        doc /* Traces REQ-CPP23-30-01 to verified Phase 9 locale and clocale headers. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-30-01";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "";
            component = "models/sysml/architecture/backend_runtime.sysml, stdlib/clocale, stdlib/locale, stdlib/version";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_chrono_locale.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibLocalisationAndFacets;
        }
    }

    verification def TraceCpp233101 {
        doc /* Traces REQ-CPP23-31-01 to verified Phase 9 iostreams, print, spanstream, and syncstream. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-31-01";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "";
            component = "models/sysml/architecture/backend_runtime.sysml, stdlib/cinttypes, stdlib/cstdio, stdlib/fstream, stdlib/iomanip, stdlib/ios, stdlib/iosfwd, stdlib/iostream, stdlib/istream, stdlib/ostream, stdlib/print, stdlib/spanstream, stdlib/sstream, stdlib/streambuf, stdlib/syncstream, stdlib/version";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_iostreams_print_annex_d.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibIostreamsPrintAndSpanstream;
        }
    }

    verification def TraceCpp23311201 {
        doc /* Traces REQ-CPP23-31.12-01 to verified Phase 9 filesystem library. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-31.12-01";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "";
            component = "models/sysml/architecture/backend_runtime.sysml, stdlib/filesystem, stdlib/version";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_filesystem.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibFilesystemLibrary;
        }
    }

    verification def TraceCpp233201 {
        doc /* Traces REQ-CPP23-32-01 to verified Phase 9 regular expressions library. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-32-01";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "";
            component = "models/sysml/architecture/backend_runtime.sysml, stdlib/regex, stdlib/version";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_regex.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibRegularExpressionsLibrary;
        }
    }

    verification def TraceCpp233301 {
        doc /* Traces REQ-CPP23-33-01 to verified Phase 9 concurrency, atomics, threads, and sync primitives. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-33-01";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "";
            component = "models/sysml/architecture/backend_runtime.sysml, runtime/cxxabi_runtime.cpp, stdlib/atomic, stdlib/barrier, stdlib/condition_variable, stdlib/future, stdlib/latch, stdlib/mutex, stdlib/semaphore, stdlib/shared_mutex, stdlib/stop_token, stdlib/thread, stdlib/version";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase9_concurrency.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibConcurrencyAtomicsThreadsAndSync;
        }
    }

    verification def TraceCpp231503 {
        doc /* Traces REQ-CPP23-15-03 to preprocessor line-map fidelity, FileID tracking, and #line remapping. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-15-03";
            subsystem = "Lex";
            status = "verified";
            targetPhase = "Phase 11";
            component = "include/compiler/diag/SourceManager.hpp, src/compiler/diag/SourceManager.cpp, include/compiler/lex/Preprocessor.hpp, src/compiler/lex/Preprocessor.cpp, include/compiler/diag/Diagnostics.hpp";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_preprocessor.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : PreprocessorSourceMapAndLineDirectiveFidelity;
        }
    }

    verification def TraceCpp234103 {
        doc /* Traces REQ-CPP23-4.1-03 to hosted C/POSIX sysroot search order and freestanding isolation. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-03";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 11";
            component = "include/compiler/driver/CompilerDriver.hpp, src/compiler/driver/CompilerDriver.cpp, src/compiler/driver/CompilerDriverModules.cpp, src/compiler/driver/CompilerDriverPipeline.cpp, src/compiler/driver/CompilerDriverInternal.hpp, src/compiler/driver/main.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/driver_options_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_driver.cpp";
            testCategories = "unit, performance";
            testTargets = "unit_ctest, performance_driver_budget";
        }
        objective {
            verify requirement req : HostedPosixSysrootSearchOrder;
        }
    }

    verification def TraceCpp23503 {
        doc /* Traces REQ-CPP23-5-03 to lexer edge-case handling and preprocessor hardening. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-5-03";
            subsystem = "Lex";
            status = "verified";
            targetPhase = "Phase 12";
            component = "src/compiler/lex/Lexer.cpp, src/compiler/lex/Preprocessor.cpp";
            smtProof = "";
            bmcProof = "verification/bmc/lexer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_lexer_parser.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : LexerEdgeCasesAndPreprocessorHardening;
        }
    }

    verification def TraceCpp23703 {
        doc /* Traces REQ-CPP23-7-03 to parser error recovery nodes and modern initialisation parsing. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7-03";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 12";
            component = "src/compiler/parse/Parser.cpp, src/compiler/parse/ParserInternal.hpp, src/compiler/parse/ParserExpr.cpp, src/compiler/parse/ParserStmt.cpp, src/compiler/parse/ParserInit.cpp, include/compiler/parse/AST.hpp, include/compiler/parse/ASTExpr.hpp, include/compiler/parse/Parser.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_parser_cpp23.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : ParserErrorRecoveryAndModernInitialisation;
        }
    }

    verification def TraceCpp23903 {
        doc /* Traces REQ-CPP23-9-03 to declarators, attributes, GNU sysroot grammar, and refined DiagnosticId codes. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-9-03";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 12";
            component = "include/compiler/diag/Diagnostics.hpp, src/compiler/diag/Diagnostics.cpp, src/compiler/parse/ParserDecl.cpp, include/compiler/parse/Parser.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_parser_cpp23.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : Cpp23DeclaratorsAttributesAndGranularDiagnostics;
        }
    }

    verification def TraceCpp23603 {
        doc /* Traces REQ-CPP23-6-03 to enclosing-class lookup, ADL operator templates, and friend visibility. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6-03";
            subsystem = "Sema";
            status = "runtime";
            targetPhase = "Phase 13";
            component = "include/compiler/sema/ScopeGraph.hpp, src/compiler/sema/SemaLookup.cpp, src/compiler/sema/Sema.cpp";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : EnclosingClassLookupAdlAndFriendVisibility;
        }
    }

    verification def TraceCpp231103 {
        doc /* Traces REQ-CPP23-11-03 to implicit special members, aggregate new-expressions, and static constant scope. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-11-03";
            subsystem = "Sema";
            status = "runtime";
            targetPhase = "Phase 13";
            component = "src/compiler/sema/SemaClass.cpp, src/compiler/sema/Sema.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_class_model.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : ClassImplicitSpecialMembersAndAggregateNew;
        }
    }

    verification def TraceCpp231203 {
        doc /* Traces REQ-CPP23-12-03 to strict weak ordering, template operator rewriting, and bounded operator-> chaining. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-12-03";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 13";
            component = "include/compiler/sema/Overload.hpp, src/compiler/sema/SemaOverload.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaCoreBinaryExpr2.cpp, src/compiler/sema/SemaOverloadCompare.cpp, src/compiler/sema/SemaOverloadDefaulted.cpp, src/compiler/sema/SemaCoreAnalyse2.cpp, src/compiler/sema/SemaCoreCore3.cpp, src/compiler/sema/SemaTemplateInstantiateMembers.cpp";
            smtProof = "verification/smt/overload_ranking_proof.py";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_lookup_overload.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : OverloadStrictWeakOrderArrowChainingAndTemplateOps;
        }
    }

    verification def TraceCpp231303 {
        doc /* Traces REQ-CPP23-13-03 to decomposed template deduction, instantiation, and SFINAE modules. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-13-03";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 14";
            component = "src/compiler/sema/SemaTemplateInternal.hpp, src/compiler/sema/SemaTemplateDeduct.cpp, src/compiler/sema/SemaTemplateDeductCloneExpr.cpp, src/compiler/sema/SemaTemplateInstantiate.cpp";
            smtProof = "";
            bmcProof = "";
            tlaModel = "verification/tla/TemplateDepth.tla";
            runtimeTest = "tests/unit/test_sema_templates_concepts.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : TemplateOverloadSetsDeductionAndSfinae;
        }
    }

    verification def TraceCpp2313703 {
        doc /* Traces REQ-CPP23-13.7-03 to normalised constraint subsumption with parameter mapping and depth bounds. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-13.7-03";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 14";
            component = "src/compiler/sema/SemaConcepts.cpp";
            smtProof = "verification/smt/concept_subsumption_proof.py";
            bmcProof = "";
            tlaModel = "verification/tla/TemplateDepth.tla";
            runtimeTest = "tests/unit/test_sema_templates_concepts.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : ConceptNormalisationParameterMappingAndDepth;
        }
    }

    verification def TraceCpp2321301 {
        doc /* Traces REQ-CPP23-21.3-01 to compiler type-trait intrinsics and core builtin operators. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-21.3-01";
            subsystem = "Sema";
            status = "runtime";
            targetPhase = "Phase 14";
            component = "include/compiler/parse/AST.hpp, src/compiler/lex/Preprocessor.cpp, src/compiler/parse/ParserExpr.cpp, src/compiler/sema/SemaClass.cpp, src/compiler/sema/Sema.cpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/sema/SemaClassTraits.cpp";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage5_metaprog.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : CompilerTypeTraitIntrinsicsAndCoreBuiltins;
        }
    }

    verification def TraceCpp237703 {
        doc /* Traces REQ-CPP23-7.7-03 to Phase 15 ConstEval object-model, lifetime, and constinit checks. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7.7-03";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 15";
            component = "include/compiler/sema/ConstEval.hpp, src/compiler/sema/SemaConstEval.cpp, src/compiler/sema/Sema.cpp, src/compiler/parse/Parser.cpp, src/compiler/parse/ParserExpr.cpp, src/compiler/parse/ParserStmt.cpp, src/compiler/lex/Lexer.cpp, src/compiler/lex/Preprocessor.cpp, include/compiler/sema/Sema.hpp";
            smtProof = "";
            bmcProof = "verification/bmc/consteval_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_sema_consteval.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : ConstEvalObjectModelAndLifetimeSafety;
        }
    }

    verification def TraceCpp231003 {
        doc /* Traces REQ-CPP23-10-03 to Phase 16 multi-TU modules and linkage specifications. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-10-03";
            subsystem = "Driver";
            status = "runtime";
            targetPhase = "Phase 16";
            component = "src/compiler/driver/CompilerDriver.cpp, src/compiler/parse/Parser.cpp, src/compiler/parse/ParserDecl.cpp, tools/run_conformance.py, tools/conformance_specs.py, tools/conformance_report.py";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_coroutines_modules.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : MultiTuModulesAndLinkageSpecs;
        }
    }

    verification def TraceCpp231403 {
        doc /* Traces REQ-CPP23-14-03 to Phase 16 exception specifications and coroutine semantics. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-14-03";
            subsystem = "HIR";
            status = "runtime";
            targetPhase = "Phase 16";
            component = "src/compiler/parse/Parser.cpp, src/compiler/parse/ParserDecl.cpp, src/compiler/sema/Sema.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRStmtCoroUtil.cpp, runtime/cxxabi_runtime.cpp";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_exceptions.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : ExceptionSpecsAndCoroutineSema;
        }
    }

    verification def TraceAbiItanium03 {
        doc /* Traces REQ-ABI-ITANIUM-03 to modular HIR lowering and SSA -O2 Z3 validation. */
        @VerificationTrace {
            requirementId = "REQ-ABI-ITANIUM-03";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 16";
            component = "include/compiler/hir/HIR.hpp, src/compiler/hir/HIRInternal.hpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRExpr.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/hir/HIRClassABI.cpp, src/compiler/ssa/SSAOptimizer.cpp";
            smtProof = "verification/smt/ssa_translation_validation.py";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_stage4_abi.cpp";
            testCategories = "unit";
            testTargets = "unit_ctest";
        }
        objective {
            verify requirement req : ModularHirLoweringAndSsaO2Refinement;
        }
    }

    verification def TraceCpp23Stdlib17A {
        doc /* Traces REQ-CPP23-STDLIB-17A to language support, metaprogramming, and utility headers. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-STDLIB-17A";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "Phase 17";
            component = "stdlib/version, stdlib/__detail/__allocator_arg.hpp, stdlib/__detail/__type_traits_core.hpp, stdlib/type_traits, stdlib/utility, stdlib/memory, stdlib/functional, stdlib/tuple, stdlib/expected, stdlib/cstdlib";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase17_stdlib_conformance.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibLanguageSupportMetaAndUtilitiesConformance;
        }
    }

    verification def TraceCpp23Stdlib17B {
        doc /* Traces REQ-CPP23-STDLIB-17B to strings, containers, iterators, ranges, and algorithms headers. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-STDLIB-17B";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "Phase 17";
            component = "stdlib/string, stdlib/string_view, stdlib/iterator, stdlib/ranges, stdlib/algorithm, stdlib/numeric";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase17_stdlib_conformance.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibStringsContainersIteratorsRangesAlgorithmsConformance;
        }
    }

    verification def TraceCpp23Stdlib17C {
        doc /* Traces REQ-CPP23-STDLIB-17C to numerics, time, locale, I/O, filesystem, regex, and concurrency headers. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-STDLIB-17C";
            subsystem = "Stdlib";
            status = "runtime";
            targetPhase = "Phase 17";
            component = "stdlib/cmath, stdlib/random, stdlib/__detail/__random_engines.hpp, stdlib/__detail/__random.hpp, stdlib/__detail/__random_weights.hpp, stdlib/valarray, stdlib/chrono, stdlib/locale, stdlib/iomanip, stdlib/sstream, stdlib/filesystem, stdlib/regex, stdlib/atomic";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/unit/test_phase17_stdlib_conformance.cpp";
            testCategories = "unit, fuzz";
            testTargets = "unit_ctest, fuzz_and_sanitisers";
        }
        objective {
            verify requirement req : StdlibNumericsTimeLocaleIoFsRegexConcurrencyConformance;
        }
    }

    verification def TraceCpp234104 {
        doc /* Traces REQ-CPP23-4.1-04 to deterministic three-stage self-hosting bootstrap. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-04";
            subsystem = "Driver";
            status = "runtime";
            targetPhase = "Phase 18";
            component = "src/compiler/driver/CompilerDriver.cpp, src/compiler/hir/HIRDecl.cpp, src/compiler/hir/HIRStmt.cpp, src/compiler/sema/Sema.cpp";
            smtProof = "";
            bmcProof = "";
            tlaModel = "";
            runtimeTest = "tests/selfhost/test_three_stage_bootstrap.py";
            testCategories = "unit, integration";
            testTargets = "unit_ctest, integration_differential_oracle";
        }
        objective {
            verify requirement req : DeterministicThreeStageBootstrap;
        }
    }

    verification def TraceSysv35102 {
        doc /* Traces REQ-SYSV-3.5.1-02 to kernel hardening and no-SSE TargetInfo flags. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.5.1-02";
            subsystem = "Target";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/target, src/compiler/target";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, smoke";
            testTargets = "unit_ctest, smoke_freestanding";
        }
        objective {
            verify requirement req : KernelHardeningAndNoSseProfileFlags;
        }
    }

    verification def TraceArchDrv02 {
        doc /* Traces REQ-ARCH-DRV-02 to Victorios CLI flags, depfiles, and sibling root discovery. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-DRV-02";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/driver, src/compiler/driver";
            smtProof = "";
            bmcProof = "verification/bmc/driver_options_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, integration, smoke";
            testTargets = "unit_ctest, integration_differential_oracle, smoke_freestanding";
        }
        objective {
            verify requirement req : VictoriosKernelCliAndDepfileDriver;
        }
    }

    verification def TraceCpp2313802 {
        doc /* Traces REQ-CPP23-13.8-02 to struct-field concept deferral and default/enclosing NTTPs. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-13.8-02";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/sema, src/compiler/sema/SemaConcepts.cpp, src/compiler/sema/SemaTemplateDeductMatch.cpp, src/compiler/sema/SemaTemplateDeductOverload.cpp";
            smtProof = "verification/smt/concept_subsumption_proof.py";
            bmcProof = "verification/bmc/sema_template_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, integration, resilience";
            testTargets = "unit_ctest, integration_differential_oracle, resilience_iso_clauses";
        }
        objective {
            verify requirement req : StructFieldConceptsAndDefaultEnclosingNttps;
        }
    }

    verification def TraceCpp239401 {
        doc /* Traces REQ-CPP23-9.4-01 to direct-brace array bounds and arrow receiver constness. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-9.4-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/parse, src/compiler/sema";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, integration, resilience";
            testTargets = "unit_ctest, integration_differential_oracle, resilience_iso_clauses";
        }
        objective {
            verify requirement req : DirectBraceArrayBoundsAndArrowConstness;
        }
    }

    verification def TraceItan33201 {
        doc /* Traces REQ-ITAN-3.3.2-01 to guardless static-local initialisation and builtin suppression. */
        @VerificationTrace {
            requirementId = "REQ-ITAN-3.3.2-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/hir, src/compiler/hir";
            smtProof = "";
            bmcProof = "verification/bmc/abi_info_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, integration, smoke";
            testTargets = "unit_ctest, integration_differential_oracle, smoke_freestanding";
        }
        objective {
            verify requirement req : GuardlessStaticLocalsAndBuiltinSuppression;
        }
    }

    verification def TraceCpp2333501 {
        doc /* Traces REQ-CPP23-33.5-01 to post-operation atomic fetch builtin validation and lowering. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-33.5-01";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/sema, src/compiler/hir";
            smtProof = "verification/smt/ssa_translation_validation.py";
            bmcProof = "verification/bmc/hir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, integration";
            testTargets = "unit_ctest, integration_differential_oracle";
        }
        objective {
            verify requirement req : PostOperationAtomicFetchBuiltins;
        }
    }

    verification def TraceSysv32203 {
        doc /* Traces REQ-SYSV-3.2.2-03 to global stack-protector canary frame layout and verification. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.2.2-03";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/x64, src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/mir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, security, smoke";
            testTargets = "unit_ctest, security_static, smoke_freestanding";
        }
        objective {
            verify requirement req : GlobalStackProtectorCanaryFrames;
        }
    }

    verification def TraceSdm2203 {
        doc /* Traces REQ-SDM-2.2-03 to strict no-SSE lowering and MIRVerifier rejection. */
        @VerificationTrace {
            requirementId = "REQ-SDM-2.2-03";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/mir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "unit, security, smoke";
            testTargets = "unit_ctest, security_static, smoke_freestanding";
        }
        objective {
            verify requirement req : StrictNoSseCodegenAndMirVerification;
        }
    }

    verification def TraceCpp234105 {
        doc /* The smoke tests check CMake unit discovery and boot the complete freestanding VictoriOS microkernel. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-05";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/driver, src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/mir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_kernel_bringup.cpp";
            testCategories = "smoke, integration, system, performance";
            testTargets = "smoke_freestanding, integration_differential_oracle, system_conformance_runner, performance_driver_budget";
        }
        objective {
            verify requirement req : VictoriosFreestandingKernelClosure;
        }
    }

    verification def TraceSysv35103 {
        doc /* Traces REQ-SYSV-3.5.1-03 to TargetInfo TLS stack-protector guard selection. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.5.1-03";
            subsystem = "Target";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/target, src/compiler/target";
            smtProof = "verification/smt/target_layout_proof.py";
            bmcProof = "verification/bmc/target_diag_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, smoke";
            testTargets = "unit_ctest, smoke_freestanding";
        }
        objective {
            verify requirement req : StackProtectorGuardModeProfileFlags;
        }
    }

    verification def TraceArchDrv03 {
        doc /* Traces REQ-ARCH-DRV-03 to CompilerDriver guard mode and PIE flag resolution. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-DRV-03";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/driver, src/compiler/driver";
            smtProof = "";
            bmcProof = "verification/bmc/driver_options_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, smoke, resilience";
            testTargets = "unit_ctest, smoke_freestanding, resilience_iso_clauses";
        }
        objective {
            verify requirement req : StackProtectorGuardModeAndPieDriver;
        }
    }

    verification def TraceCpp2391201 {
        doc /* Traces REQ-CPP23-9.12-01 to GNU and standard no_stack_protector attribute parsing. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-9.12-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/parse, src/compiler/parse";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, resilience";
            testTargets = "unit_ctest, resilience_iso_clauses";
        }
        objective {
            verify requirement req : NoStackProtectorFunctionAttributeParsing;
        }
    }

    verification def TraceCpp2313803 {
        doc /* Traces REQ-CPP23-13.8-03 to constrained class NTTP instantiation and canonical record refresh. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-13.8-03";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/sema";
            smtProof = "";
            bmcProof = "verification/bmc/sema_template_bmc.cpp";
            tlaModel = "verification/tla/TemplateDepth.tla";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, integration";
            testTargets = "unit_ctest, integration_differential_oracle";
        }
        objective {
            verify requirement req : ConstrainedClassNttpAndCanonicalRecordRefresh;
        }
    }

    verification def TraceItan33202 {
        doc /* Traces REQ-ITAN-3.3.2-02 to weak-function static locals and HIR no_stack_protector lowering. */
        @VerificationTrace {
            requirementId = "REQ-ITAN-3.3.2-02";
            subsystem = "HIR";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/hir, src/compiler/hir";
            smtProof = "";
            bmcProof = "verification/bmc/hir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, integration";
            testTargets = "unit_ctest, integration_differential_oracle";
        }
        objective {
            verify requirement req : WeakFunctionStaticLocalAndNoStackProtectorHir;
        }
    }

    verification def TraceArchSsa02 {
        doc /* Traces REQ-ARCH-SSA-02 to SSA no_stack_protector propagation and inline rejection. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-SSA-02";
            subsystem = "SSA";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/ssa, src/compiler/ssa";
            smtProof = "";
            bmcProof = "verification/bmc/ssa_optimizer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, security";
            testTargets = "unit_ctest, security_static";
        }
        objective {
            verify requirement req : SsaNoStackProtectorAndInlineGuard;
        }
    }

    verification def TraceSysv32204 {
        doc /* Traces REQ-SYSV-3.2.2-04 to Ring-3 no_stack_protector suppression and TLS %fs:0x28 canaries. */
        @VerificationTrace {
            requirementId = "REQ-SYSV-3.2.2-04";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/x64, src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/mir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, security";
            testTargets = "unit_ctest, security_static";
        }
        objective {
            verify requirement req : Ring3NoStackProtectorAndTlsCanaryLowering;
        }
    }

    verification def TraceSdm2204 {
        doc /* Traces REQ-SDM-2.2-04 to MovFromFsDisp encoding and MIR canary verification. */
        @VerificationTrace {
            requirementId = "REQ-SDM-2.2-04";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/x64_encoder_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "unit, security";
            testTargets = "unit_ctest, security_static";
        }
        objective {
            verify requirement req : FsSegmentDispLoadEncodingAndMirCanaryCheck;
        }
    }

    verification def TraceCpp234106 {
        doc /* The smoke gates check source discovery, boot the compiled Ring-3 servers on one and four cores, and run the XCU suite. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-06";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/driver, src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/mir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_ring3_servers.cpp";
            testCategories = "smoke, integration, system, performance";
            testTargets = "smoke_freestanding, smoke_ring3_live, integration_differential_oracle, system_conformance_runner, performance_driver_budget";
        }
        objective {
            verify requirement req : VictoriosFreestandingRing3PieClosure;
        }
    }

    verification def TraceCpp237501 {
        doc /* Traces REQ-CPP23-7.5-01 to primary-expression __builtin_bit_cast postfix parsing. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7.5-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/parse";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "unit, resilience";
            testTargets = "unit_ctest, resilience_iso_clauses";
        }
        objective {
            verify requirement req : BuiltinBitCastPrimaryPostfixParsing;
        }
    }

    verification def TraceCpp239701 {
        doc /* Traces REQ-CPP23-9.7-01 to unnamed fixed-underlying-type enumeration parsing. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-9.7-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/parse";
            smtProof = "";
            bmcProof = "verification/bmc/parser_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "unit, resilience";
            testTargets = "unit_ctest, resilience_iso_clauses";
        }
        objective {
            verify requirement req : UnnamedFixedTypeEnumParsing;
        }
    }

    verification def TraceArchVis01 {
        doc /* Traces REQ-ARCH-VIS-01 to GNU visibility pragma and attribute tracking. */
        @VerificationTrace {
            requirementId = "REQ-ARCH-VIS-01";
            subsystem = "Parse";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/lex, include/compiler/parse, src/compiler/parse";
            smtProof = "";
            bmcProof = "verification/bmc/parser_visibility_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "unit, resilience";
            testTargets = "unit_ctest, resilience_iso_clauses";
        }
        objective {
            verify requirement req : GnuVisibilityPragmaAndAttributeTracking;
        }
    }

    verification def TraceCpp236503 {
        doc /* Traces REQ-CPP23-6.5-03 to Stage 3 Phase 002 semantic name lookup. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-6.5-03";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/sema";
            smtProof = "";
            bmcProof = "verification/bmc/sema_core_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "unit, integration, resilience";
            testTargets = "unit_ctest, integration_differential_oracle, resilience_iso_clauses";
        }
        objective {
            verify requirement req : LinkageBlockUsingAndNamespaceNttpAliasLookup;
        }
    }

    verification def TraceCpp237704 {
        doc /* Traces REQ-CPP23-7.7-04 to Stage 3 Phase 003 ConstEval extensions. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-7.7-04";
            subsystem = "Sema";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/sema";
            smtProof = "";
            bmcProof = "verification/bmc/consteval_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "unit, integration, resilience";
            testTargets = "unit_ctest, integration_differential_oracle, resilience_iso_clauses";
        }
        objective {
            verify requirement req : ConstEvalFuncPtrAggregatesAndLongDouble;
        }
    }

    verification def TraceElf4302 {
        doc /* Traces REQ-ELF-4.3-02 verified for Stage 3 Phase 004 hidden visibility propagation. */
        @VerificationTrace {
            requirementId = "REQ-ELF-4.3-02";
            subsystem = "Hir";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/hir, src/compiler/hir, include/compiler/ssa, src/compiler/ssa";
            smtProof = "";
            bmcProof = "verification/bmc/hir_verifier_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "unit, integration";
            testTargets = "unit_ctest, integration_differential_oracle";
        }
        objective {
            verify requirement req : HiddenVisibilityPropagationAcrossIr;
        }
    }

    verification def TraceElf4401 {
        doc /* Traces REQ-ELF-4.4-01 verified for Stage 3 Phase 004 STV_HIDDEN and PIC GOT relocations. */
        @VerificationTrace {
            requirementId = "REQ-ELF-4.4-01";
            subsystem = "X64";
            status = "verified";
            targetPhase = "Phase 18";
            component = "include/compiler/x64, src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/elf64_writer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "unit, integration";
            testTargets = "unit_ctest, integration_differential_oracle";
        }
        objective {
            verify requirement req : Elf64HiddenVisibilityAndPicGotPcRel;
        }
    }

    verification def TraceCpp234107 {
        doc /* The smoke gates verify CMake libc discovery, link shared objects, boot one and four cores, and run all XCU utilities. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-07";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/driver, src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/elf64_writer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_libc_loader.cpp";
            testCategories = "smoke, integration, system, performance";
            testTargets = "smoke_freestanding, smoke_libc_live, integration_differential_oracle, system_conformance_runner, performance_driver_budget";
        }
        objective {
            verify requirement req : VictoriosInTreeLibcAndLoaderClosure;
        }
    }

    verification def TraceCpp234108 {
        doc /* The Stage 5 gates cross-compile Centurion for VictoriOS and compile C++23 sources natively inside VictoriOS QEMU. */
        @VerificationTrace {
            requirementId = "REQ-CPP23-4.1-08";
            subsystem = "Driver";
            status = "verified";
            targetPhase = "Phase 18";
            component = "src/compiler/driver, src/compiler/x64";
            smtProof = "verification/smt/mir_red_zone_proof.py";
            bmcProof = "verification/bmc/elf64_writer_bmc.cpp";
            tlaModel = "";
            runtimeTest = "tests/unit/test_victorios_native_ccc.cpp";
            testCategories = "smoke, integration, system, performance";
            testTargets = "smoke_freestanding, smoke_native_ccc_live, integration_differential_oracle, system_conformance_runner, performance_driver_budget";
        }
        objective {
            verify requirement req : VictoriosNativeHostedCompilerClosure;
        }
    }
}
