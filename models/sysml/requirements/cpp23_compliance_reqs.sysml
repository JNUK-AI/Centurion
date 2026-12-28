package CenturionCpp23ComplianceRequirements {
    doc /* Normative ISO/IEC 14882:2024 Clause 4 and full conformance closure requirements. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-4.1-01'> ImplementationComplianceAndDiagnostics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerSystem shall support hosted and freestanding modes, emit diagnostics, and enforce limits. */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.6-01'> ProgramExecutionAndSequencingOrder {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /* HirModule and SSA lowering shall preserve C++23 evaluation order and observable effects. */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-4.7-01'> MemoryModelAndAtomicLowering {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7";
            normType = "shall";
        }
        doc /* X64Module shall lower C++23 atomic memory orderings to hardware synchronisation instructions. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-CPP23-4.1-02'> ExternalConformanceSuiteAndSelfHostClosure {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerSystem shall pass external C++23 conformance suites with zero ICEs and self-hosting. */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-03'> HostedPosixSysrootSearchOrder {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1 / 15.3";
            normType = "shall";
        }
        doc /* CompilerDriver shall search hosted sysroot headers strictly after sovereign stdlib headers. */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-04'> DeterministicThreeStageBootstrap {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerSystem shall bootstrap three compiler stages to matching stage2 and stage3 digests. */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-05'> VictoriosFreestandingKernelClosure {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerSystem shall compile all freestanding VictoriOS microkernel units from the CMake configuration at O2 into bootable ELF64 objects. */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-06'> VictoriosFreestandingRing3PieClosure {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerSystem shall compile all CMake-configured freestanding VictoriOS Ring-3 PIE servers at -O2 into bootable ELF64 executables. */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-07'> VictoriosInTreeLibcAndLoaderClosure {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerSystem shall compile all VictoriOS C++23 libc, libm, and dynamic-loader units at -O2 into verified ELF64 libraries. */
        subject compiler : CompilerSystem;
    }

    requirement def <'REQ-CPP23-4.1-08'> VictoriosNativeHostedCompilerClosure {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerSystem shall cross-compile itself targeting VictoriOS at -O2 and compile C++23 sources natively inside VictoriOS into verified ELF64 outputs. */
        subject compiler : CompilerSystem;
    }
}
