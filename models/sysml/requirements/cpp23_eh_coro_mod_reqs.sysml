package CenturionCpp23EhCoroModRequirements {
    doc /* Normative requirements for coroutines, modules, exceptions, and compiler driver. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-9.5.4-01'> StacklessCoroutinesLowering {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* Compiler lowering shall validate promise_type contracts and lower stackless coroutine frames. */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-10-01'> Cpp23ModulesAndBmiInterface {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10";
            normType = "shall";
        }
        doc /* CompilerDriver shall serialise BMI1 module interfaces and enforce exported symbol visibility. */
        subject driver : DriverModule;
    }

    requirement def <'REQ-CPP23-14-01'> ExceptionHandlingAndUnwindTables {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* The compiler shall lower throw, try, catch, landing pads, and Itanium unwind metadata. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ARCH-DRV-01'> DriverCliAndPipelineOrchestration {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "1";
            normType = "shall";
        }
        doc /* CompilerDriver shall parse CLI flags, run compiler stages, and write requested artefacts. */
        subject driver : DriverModule;
    }

    requirement def <'REQ-CPP23-9.5.4-02'> FullCpp23CoroutineProtocolAndTransfer {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HirModule shall implement await_transform, symmetric transfer, coroutine yields, and promise allocators. */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-10-02'> FullCpp23ModulesPartitionsHeaderUnitsAndStdModule {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 10.7";
            normType = "shall";
        }
        doc /* DriverModule shall support module fragments, partitions, header units, reachability, and standard modules. */
        subject driver : DriverModule;
    }

    requirement def <'REQ-CPP23-14-02'> FullCpp23ExceptionsNoexceptTypeAndFreestandingHygiene {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* HirModule and runtime shall support noexcept termination, exception_ptr, and zero-overhead freestanding modes. */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-10-03'> MultiTuModulesAndLinkageSpecs {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 9.11";
            normType = "shall";
        }
        doc /* DriverModule and Parser shall support multi-TU modules, linkage blocks, and template defaults. */
        subject driver : DriverModule;
    }

    requirement def <'REQ-CPP23-14-03'> ExceptionSpecsAndCoroutineSema {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.5 / 9.5.4";
            normType = "shall";
        }
        doc /* HirModule, Parser, and Sema shall enforce exception specifications and coroutine trait lookup. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ARCH-DRV-02'> VictoriosKernelCliAndDepfileDriver {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "2";
            normType = "shall";
        }
        doc /* CompilerDriver shall parse Victorios kernel flags, emit dependency files, and locate sibling Victorios sysroots. */
        subject driver : DriverModule;
    }

    requirement def <'REQ-ARCH-DRV-03'> StackProtectorGuardModeAndPieDriver {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "3";
            normType = "shall";
        }
        doc /* CompilerDriver shall parse stack-protector guard mode flags and resolve freestanding global versus thread-local canary modes. */
        subject driver : DriverModule;
    }
}
