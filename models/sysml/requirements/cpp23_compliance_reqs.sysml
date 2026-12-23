package CenturionCpp23ComplianceRequirements {
    doc /* Normative ISO/IEC 14882:2024 Clause 4 and full conformance closure requirements. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-4.1-01'> ImplementationComplianceAndDiagnostics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /*
         * CompilerSystem shall implement hosted and freestanding conformance modes,
         * emit diagnostics for every diagnosable ill-formed program rule including
         * #error and #warning, and enforce documented translation limits.
         */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.6-01'> ProgramExecutionAndSequencingOrder {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /*
         * HirModule and SSA lowering shall preserve C++23 evaluation order
         * guarantees for postfix, assignment, shift, comma, member-call, and
         * argument sequencing, observable side effects, and forward progress.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-4.7-01'> MemoryModelAndAtomicLowering {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7";
            normType = "shall";
        }
        doc /*
         * X64Module shall lower the C++23 multi-threaded memory model (relaxed,
         * consume, acquire, release, acq_rel, seq_cst), happens-before ordering,
         * and data-race-free accesses to LOCK, XCHG, CMPXCHG, CMPXCHG16B, and MFENCE.
         */
        subject x64 : X64Module;
    }

    requirement def <'REQ-CPP23-4.1-02'> ExternalConformanceSuiteAndSelfHostClosure {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /*
         * CompilerSystem shall pass black-box ISO/IEC 14882:2024 conformance across
         * Clang test/CXX, GCC g++.dg/cpp23, and libc++ suites with zero compiler
         * ICEs (internal compiler errors), zero Layer 1 runtime crashes, zero
         * regressions, Pure-ISO C++23 compliance reporting (separating compiler
         * ICEs from runtime crashes and vendor extensions), differential oracle
         * parity, and full cc23 self-hosting.
         */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-03'> HostedPosixSysrootSearchOrder {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1 / 15.3";
            normType = "shall";
        }
        doc /*
         * CompilerDriver shall search hosted C and POSIX sysroot headers strictly
         * after sovereign stdlib headers in hosted Linux mode while keeping
         * freestanding kernel mode isolated from host headers.
         */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-04'> DeterministicThreeStageBootstrap {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /*
         * CompilerSystem shall compile all Centurion C++23 translation units and
         * the ABI runtime through three stages and produce equal SHA-256 digests
         * for stage2 and stage3 compiler binaries.
         */
        subject compiler : CompilerSystem;
    }
}
