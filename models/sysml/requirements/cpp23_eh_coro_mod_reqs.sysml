package CenturionCpp23EhCoroModRequirements {
    doc /* Normative requirements for coroutines, modules, exceptions, and compiler driver. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-9.5.4-01'> StacklessCoroutinesLowering {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /*
         * Compiler lowering shall validate promise_type contracts and lower
         * stackless coroutine frames, suspension points, and resume paths.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-10-01'> Cpp23ModulesAndBmiInterface {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10";
            normType = "shall";
        }
        doc /*
         * CompilerDriver shall serialize and load BMI1 module interfaces and
         * enforce exported symbol visibility across translation units.
         */
        subject driver : DriverModule;
    }

    requirement def <'REQ-CPP23-14-01'> ExceptionHandlingAndUnwindTables {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /*
         * HIR, SSA, x64, and runtime support shall lower throw/try/catch,
         * landing pads, LSDA actions, and Itanium .eh_frame unwind metadata.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-ARCH-DRV-01'> DriverCliAndPipelineOrchestration {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * CompilerDriver and main shall parse CLI flags, select TargetInfo,
         * execute all verified compiler stages, and write requested artifacts.
         */
        subject driver : DriverModule;
    }
}
