package CenturionBackendRuntimeArchitecture {
    doc /* Detailed architectural units and actions for x64, driver, runtime, and stdlib. */
    private import CenturionX64ElfAbi::*;
    private import CenturionSysVItaniumAbi::*;
    private import CenturionCompilerIr::*;

    action def SelectInstructionsAndAllocateRegisters {
        doc /* Select x86-64 MIR instructions, allocate registers, and lower frames. */
    }

    part def X64MachineUnit {
        doc /* x86-64 instruction selection covering kernel, SSE2, x87, and atomic memory-model mnemonics (including LockCmpxchg16b), GotPcRel weak undefs, and function sections. */
        part gprs : X64RegisterValues;
        part xmms : X64XmmRegValues;
        part widths : X64WidthValues;
        part conditions : X64ConditionValues;
        part mnemonics : X64MnemonicValues;
        action lowerMir : SelectInstructionsAndAllocateRegisters;
    }

    action def VerifyKernelAndFrameInvariants {
        doc /* Check -mno-red-zone, stack alignment, and kernel relocation rules. */
    }

    part def MirVerifierUnit {
        doc /* Static verifier for x86-64 MIR frame and kernel code-model invariants. */
        action verifyMir : VerifyKernelAndFrameInvariants;
    }

    action def EncodeX64MachineBytes {
        doc /* Encode MIR instructions into Intel SDM x86-64 machine bytes. */
    }

    part def X64EncoderUnit {
        doc /* Native x86-64 encoder emitting data relocations, per-function sections, and STB_LOCAL or STB_WEAK metadata. */
        part relocs : RelocationKindValues;
        action encodeBytes : EncodeX64MachineBytes;
    }

    action def EmitAndValidateElf64 {
        doc /* Serialise ELF64 objects or executables and validate structural integrity. */
    }

    part def Elf64WriterUnit {
        doc /* ELF64 emitter handling STB_LOCAL, STB_WEAK, weakUndefSymbols, data relocations, and per-function sections. */
        part outputKinds : ELFOutputKindValues;
        part linkagePolicy : SymbolLinkagePolicy;
        action emitElf : EmitAndValidateElf64;
    }

    action def OrchestrateCompilationPipeline {
        doc /* Parse CLI options and execute the end-to-end compilation pipeline. */
    }

    part def CompilerDriverUnit {
        doc /* CLI driver supporting -ffunction-sections, -fhosted/-ffreestanding conformance modes, -Werror/-pedantic-errors warning promotion, -fno-exceptions and freestanding EH registration omission, target profiles, synthesized import std and import std.compat module interfaces, and BMI1 module coordination. */
        part symbolKinds : ModuleSymbolKindValues;
        action compile : OrchestrateCompilationPipeline;
    }

    action def ExecuteRuntimeAbiSupport {
        doc /* Provide Itanium C++ ABI runtime helpers for freestanding and hosted code. */
    }

    part def CxxAbiRuntimeUnit {
        doc /* Sovereign runtime/cxxabi_runtime.cpp implementation unit with over-aligned std::align_val_t operator new/delete hooks and __cxa_thread_atexit TLS destructor support. */
        action runAbi : ExecuteRuntimeAbiSupport;
    }

    action def ProvideSovereignStdlibHeaders {
        doc /* Supply freestanding and hosted ISO C++23 standard library headers. */
    }

    part def StdlibCoreUnit {
        doc /* Sovereign stdlib/ header collection covering ISO clauses 16-33 and Annex D. */
        action provideHeaders : ProvideSovereignStdlibHeaders;
    }
}
