package StandardTraceability {
    doc /* Verification traceability cases linking every requirement to proofs and tests. */
    private import StandardNormativeRef::*;
    private import StandardTargetDiagRequirements::*;
    private import StandardTcbAssumptions::*;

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
        doc /* Traces STANDARD-TCB-001 host bootstrap toolchain assumption. */
        @VerificationTrace {
            requirementId = "STANDARD-TCB-001";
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
        doc /* Traces STANDARD-TCB-002 target hardware and QEMU assumption. */
        @VerificationTrace {
            requirementId = "STANDARD-TCB-002";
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
        doc /* Traces STANDARD-TCB-003 external differential oracle assumption. */
        @VerificationTrace {
            requirementId = "STANDARD-TCB-003";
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
        doc /* Traces STANDARD-TCB-004 normative prose-to-model fidelity assumption. */
        @VerificationTrace {
            requirementId = "STANDARD-TCB-004";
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
}
