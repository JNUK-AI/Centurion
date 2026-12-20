package CenturionBackendRuntimeArchitecture {
    doc /* Detailed architectural units and actions for x64, driver, runtime, and stdlib. */
    private import CenturionX64ElfAbi::*;
    private import CenturionSysVItaniumAbi::*;

    action def SelectInstructionsAndAllocateRegisters {
        doc /* Select x86-64 MIR instructions, allocate registers, and lower frames. */
    }

    part def X64MachineUnit {
        doc /* x86-64 instruction selection, register allocation, and frame unit. */
        part gprs : X64RegisterValues;
        part xmms : X64XmmRegValues;
        part widths : X64WidthValues;
        part conditions : X64ConditionValues;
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
        doc /* Native x86-64 REX/VEX/ModR/M/SIB machine-code encoder. */
        part relocs : RelocationKindValues;
        action encodeBytes : EncodeX64MachineBytes;
    }

    action def EmitAndValidateElf64 {
        doc /* Serialize ELF64 objects or executables and validate structural integrity. */
    }

    part def Elf64WriterUnit {
        doc /* ELF64 emitter and structural validator component. */
        part outputKinds : ELFOutputKindValues;
        action emitElf : EmitAndValidateElf64;
    }

    action def OrchestrateCompilationPipeline {
        doc /* Parse CLI options and execute the end-to-end compilation pipeline. */
    }

    part def CompilerDriverUnit {
        doc /* CLI driver and BMI1 module interface coordinator. */
        part symbolKinds : ModuleSymbolKindValues;
        action compile : OrchestrateCompilationPipeline;
    }

    action def ExecuteRuntimeAbiSupport {
        doc /* Provide Itanium C++ ABI runtime helpers for freestanding and hosted code. */
    }

    part def CxxAbiRuntimeUnit {
        doc /* Sovereign runtime/cxxabi_runtime.cpp implementation unit. */
        action runAbi : ExecuteRuntimeAbiSupport;
    }

    action def ProvideSovereignStdlibHeaders {
        doc /* Supply freestanding and hosted ISO C++23 standard library headers. */
    }

    part def StdlibCoreUnit {
        doc /* Sovereign stdlib/ header collection covering ISO clauses 17-28 and Annex D. */
        action provideHeaders : ProvideSovereignStdlibHeaders;
    }
}
