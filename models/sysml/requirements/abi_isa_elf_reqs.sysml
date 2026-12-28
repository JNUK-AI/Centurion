package CenturionAbiIsaElfRequirements {
    doc /* Normative ABI, HIR, SSA, x86-64 ISA encoding, and ELF64 requirements. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-SYSV-3.2.3-01'> SysVAmd64ParameterAndAggregateAbi {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.3";
            normType = "shall";
        }
        doc /* ABIInfo shall classify scalar and aggregate arguments into SysV ABI classes. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ITAN-2.5-01'> ItaniumAbiLayoutVtablesMangling {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 5.1";
            normType = "shall";
        }
        doc /* ABIInfo shall compute Itanium layouts, virtual tables, RTTI, and mangled names. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ITAN-3.1-01'> ItaniumCxxAbiRuntimeSupport {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Runtime";
            clause = "3.1";
            normType = "shall";
        }
        doc /*
         * cxxabi_runtime.cpp shall implement sovereign ABI helpers for object
         * allocation, guards, virtual dispatch traps, and exception unwinding.
         */
        subject runtime : RuntimeModule;
    }

    requirement def <'REQ-ARCH-HIR-01'> HirLoweringAndStructuralVerifier {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR and HIRVerifier shall lower verified AST nodes and reject malformed IR. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ARCH-SSA-01'> SsaConstructionAndDominanceVerifier {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "1";
            normType = "shall";
        }
        doc /* SSA and SSAVerifier shall build basic blocks enforcing single-definition and dominance rules. */
        subject ssa : SsaModule;
    }

    requirement def <'REQ-ARCH-OPT-01'> SsaOptimisationPassesRefinement {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSAOptimizer";
            clause = "1";
            normType = "shall";
        }
        doc /* SSAOptimizer shall preserve observable semantics while removing redundant IR operations. */
        subject ssa : SsaModule;
    }

    requirement def <'REQ-SYSV-3.2.2-02'> MirKernelRedZoneAndFrameVerifier {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine and MIRVerifier shall enforce alignment, red-zone, and kernel relocation rules. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-SDM-2.2-01'> X64InstructionEncodingAccuracy {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.2";
            normType = "shall";
        }
        doc /* X64Encoder shall encode accurate x86-64 opcodes, prefixes, displacements, and immediates. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ELF-1.2-01'> Elf64ObjectExecutableAndRelocations {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "1.2 / 4.4";
            normType = "shall";
        }
        doc /* ELF64Writer and ELFValidator shall process relocatable objects and executables. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-SDM-2.2-02'> X64KernelAndFpuMnemonicSet {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A / Vol. 1";
            clause = "2.2 / 8";
            normType = "shall";
        }
        doc /* X64Machine and X64Encoder shall encode system, SSE2, and x87 mnemonics. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ELF-4.3-01'> Elf64SymbolLinkageAndFunctionSections {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* The backend shall emit local, weak, and per-function ELF64 section symbols. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ABI-ITANIUM-03'> ModularHirLoweringAndSsaO2Refinement {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HirModule shall split AST-to-HIR lowering into modular units with verified SSA optimisation refinement. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ITAN-3.3.2-01'> GuardlessStaticLocalsAndBuiltinSuppression {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "3.3.2";
            normType = "shall";
        }
        doc /* HirModule shall emit guardless static-local initialisation when threadsafe statics are disabled and honour builtin suppression. */
        subject hir : HirModule;
    }

    requirement def <'REQ-SYSV-3.2.2-03'> GlobalStackProtectorCanaryFrames {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Module shall emit global stack-protector canary checks around protected stack frames while preserving 16-byte stack alignment. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-SDM-2.2-03'> StrictNoSseCodegenAndMirVerification {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 1";
            clause = "13.1";
            normType = "shall";
        }
        doc /* X64Module shall suppress XMM register emission and reject SSE operands when target SSE generation is disabled. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ITAN-3.3.2-02'> WeakFunctionStaticLocalAndNoStackProtectorHir {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "3.3.2";
            normType = "shall";
        }
        doc /* HIRModule shall assign weak COMDAT linkage to static locals in weak functions and lower no_stack_protector function attributes. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ARCH-SSA-02'> SsaNoStackProtectorAndInlineGuard {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "2";
            normType = "shall";
        }
        doc /* SSAModule shall preserve no_stack_protector function attributes on lowered SSA functions and block unsafe cross-attribute inlining. */
        subject ssa : SsaModule;
    }

    requirement def <'REQ-SYSV-3.2.2-04'> Ring3NoStackProtectorAndTlsCanaryLowering {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Module shall suppress stack canaries on no_stack_protector functions and support thread-local %fs:0x28 stack-protector guards. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-SDM-2.2-04'> FsSegmentDispLoadEncodingAndMirCanaryCheck {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.1.5";
            normType = "shall";
        }
        doc /* X64Module shall encode FS-segment displacement loads and verify stack-canary frame invariants in MIR. */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ELF-4.3-02'> HiddenVisibilityPropagationAcrossIr {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3";
            normType = "shall";
        }
        doc /* HirModule, SsaModule, and X64Module shall propagate hidden visibility metadata to ELF64 symbol st_other fields. */
        subject hir : HirModule;
    }

    requirement def <'REQ-ELF-4.4-01'> Elf64HiddenVisibilityAndPicGotPcRel {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.4";
            normType = "shall";
        }
        doc /* X64Module shall emit STV_HIDDEN symbol visibility and GOT-relative PIC relocations for preemptible globals in shared objects. */
        subject x64 : X64Module;
    }
}
