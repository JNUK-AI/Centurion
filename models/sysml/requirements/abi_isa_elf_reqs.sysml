package CenturionAbiIsaElfRequirements {
    doc /* Normative ABI, HIR, SSA, x86-64 ISA encoding, and ELF64 requirements. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-SYSV-3.2.3-01'> SysVAmd64ParameterAndAggregateAbi {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.3";
            normType = "shall";
        }
        doc /*
         * ABIInfo shall classify scalar and aggregate parameters and return
         * values into Integer, SSE, X87, Memory, or hidden sret classes.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-ITAN-2.5-01'> ItaniumAbiLayoutVtablesMangling {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 5.1";
            normType = "shall";
        }
        doc /*
         * ABIInfo shall compute Itanium class layouts, primary and secondary
         * virtual tables, RTTI descriptors, and mangled ELF symbol names.
         */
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
        doc /*
         * HIR and HIRVerifier shall lower verified AST constructs with ABI
         * metadata and reject malformed sections, types, or control flow.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-ARCH-SSA-01'> SsaConstructionAndDominanceVerifier {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * SSA and SSAVerifier shall construct immutable SSA basic blocks and
         * enforce single-definition, dominance, and valid terminator rules.
         */
        subject ssa : SsaModule;
    }

    requirement def <'REQ-ARCH-OPT-01'> SsaOptimizationPassesRefinement {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSAOptimizer";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * SSAOptimizer passes shall preserve observable program semantics
         * while eliminating redundant loads, constants, dead code, and calls.
         */
        subject ssa : SsaModule;
    }

    requirement def <'REQ-SYSV-3.2.2-02'> MirKernelRedZoneAndFrameVerifier {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /*
         * X64Machine and MIRVerifier shall enforce frame alignment, disallow
         * negative RSP accesses under -mno-red-zone, and reject Abs32 in kernel mode.
         */
        subject x64 : X64Module;
    }

    requirement def <'REQ-SDM-2.2-01'> X64InstructionEncodingAccuracy {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.2";
            normType = "shall";
        }
        doc /*
         * X64Encoder shall emit accurate x86-64 opcode, REX, ModR/M, SIB,
         * displacement, and immediate byte encodings matching Intel SDM rules.
         */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ELF-1.2-01'> Elf64ObjectExecutableAndRelocations {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "1.2 / 4.4";
            normType = "shall";
        }
        doc /*
         * ELF64Writer and ELFValidator shall emit and validate structurally
         * sound ET_REL objects, ET_EXEC binaries, sections, symbols, and relocs.
         */
        subject x64 : X64Module;
    }

    requirement def <'REQ-SDM-2.2-02'> X64KernelAndFpuMnemonicSet {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A / Vol. 1";
            clause = "2.2 / 8";
            normType = "shall";
        }
        doc /*
         * X64Machine and X64Encoder shall model and encode kernel system,
         * SSE2, and x87 FPU mnemonics matching X64MnemonicValues ordinals.
         */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ELF-4.3-01'> Elf64SymbolLinkageAndFunctionSections {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /*
         * HIR, SSA, x64, and ELF64Writer shall emit STB_LOCAL internal linkage,
         * explicit and undefined STB_WEAK linkage with GotPcRel, data symbol
         * relocations, and per-function .text sections under -ffunction-sections.
         */
        subject x64 : X64Module;
    }

    requirement def <'REQ-ABI-ITANIUM-03'> ModularHirLoweringAndSsaO2Refinement {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /*
         * HirModule shall split AST-to-HIR lowering across declaration,
         * expression, statement, and class-ABI units and prove refinement
         * across all SSA -O2 optimization passes with Z3 validation.
         */
        subject hir : HirModule;
    }
}
