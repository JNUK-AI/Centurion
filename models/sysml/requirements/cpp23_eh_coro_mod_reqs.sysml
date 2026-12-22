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

    requirement def <'REQ-CPP23-9.5.4-02'> FullCpp23CoroutineProtocolAndTransfer {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /*
         * HirModule shall implement await_transform, symmetric transfer tail-calls,
         * co_yield and co_return value and void dispatch, unhandled_exception,
         * promise allocator hooks (operator new and
         * get_return_object_on_allocation_failure), and coroutine parameter copy
         * lifetimes.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-10-02'> FullCpp23ModulesPartitionsHeaderUnitsAndStdModule {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 10.7";
            normType = "shall";
        }
        doc /*
         * DriverModule shall support the global module fragment, private module
         * fragment, module interface and implementation partitions, header units,
         * reachability versus visibility rules, module ownership attachment, and
         * import std and import std.compat.
         */
        subject driver : DriverModule;
    }

    requirement def <'REQ-CPP23-14-02'> FullCpp23ExceptionsNoexceptTypeAndFreestandingHygiene {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /*
         * HirModule and runtime support shall implement function-try-blocks, rethrow,
         * noexcept(bool-expr) in function types, std::terminate on noexcept violations,
         * full std::exception_ptr, current_exception, rethrow_exception, and
         * uncaught_exceptions, and emit zero exception-runtime references in
         * -fno-exceptions or freestanding translation units.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-10-03'> MultiTuModulesAndLinkageSpecs {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 9.11";
            normType = "shall";
        }
        doc /*
         * DriverModule and Parser shall support multi-TU module interfaces and
         * partitions, extern C and C++ linkage blocks, and unnamed defaulted
         * template parameters.
         */
        subject driver : DriverModule;
    }

    requirement def <'REQ-CPP23-14-03'> ExceptionSpecsAndCoroutineSema {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.5 / 9.5.4";
            normType = "shall";
        }
        doc /*
         * HirModule, Parser, and Sema shall enforce dynamic throw and noexcept
         * function-pointer exception specifications, noexcept override checks,
         * qualified coroutine_traits specializations, enclosing-class alias
         * lookup in promise types, and coroutine syntax diagnostics.
         */
        subject hir : HirModule;
    }
}
