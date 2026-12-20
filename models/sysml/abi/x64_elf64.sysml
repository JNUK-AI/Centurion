package CenturionX64ElfAbi {
    doc /* x86-64 machine register, width, condition, relocation, and ELF64 output constants. */
    private import ScalarValues::*;

    part def X64RegisterValues {
        doc /* Enumerator values for compiler::X64Register. */
        attribute RAX : Integer = 0;
        attribute RCX : Integer = 1;
        attribute RDX : Integer = 2;
        attribute RBX : Integer = 3;
        attribute RSP : Integer = 4;
        attribute RBP : Integer = 5;
        attribute RSI : Integer = 6;
        attribute RDI : Integer = 7;
        attribute R8 : Integer = 8;
        attribute R9 : Integer = 9;
        attribute R10 : Integer = 10;
        attribute R11 : Integer = 11;
        attribute R12 : Integer = 12;
        attribute R13 : Integer = 13;
        attribute R14 : Integer = 14;
        attribute R15 : Integer = 15;
    }

    part def X64XmmRegValues {
        doc /* Enumerator values for compiler::X64XmmReg. */
        attribute XMM0 : Integer = 0;
        attribute XMM1 : Integer = 1;
        attribute XMM2 : Integer = 2;
        attribute XMM3 : Integer = 3;
        attribute XMM4 : Integer = 4;
        attribute XMM5 : Integer = 5;
        attribute XMM6 : Integer = 6;
        attribute XMM7 : Integer = 7;
        attribute XMM8 : Integer = 8;
        attribute XMM9 : Integer = 9;
        attribute XMM10 : Integer = 10;
        attribute XMM11 : Integer = 11;
        attribute XMM12 : Integer = 12;
        attribute XMM13 : Integer = 13;
        attribute XMM14 : Integer = 14;
        attribute XMM15 : Integer = 15;
    }

    part def X64WidthValues {
        doc /* Enumerator values for compiler::X64Width. */
        attribute Bits8 : Integer = 8;
        attribute Bits16 : Integer = 16;
        attribute Bits32 : Integer = 32;
        attribute Bits64 : Integer = 64;
    }

    part def X64ConditionValues {
        doc /* Enumerator ordinals for compiler::X64Condition. */
        attribute Equal : Integer = 0;
        attribute NotEqual : Integer = 1;
        attribute Less : Integer = 2;
        attribute LessEqual : Integer = 3;
        attribute Greater : Integer = 4;
        attribute GreaterEqual : Integer = 5;
        attribute Below : Integer = 6;
        attribute BelowEqual : Integer = 7;
        attribute Above : Integer = 8;
        attribute AboveEqual : Integer = 9;
        attribute Parity : Integer = 10;
        attribute NotParity : Integer = 11;
    }

    part def RelocationKindValues {
        doc /* Enumerator ordinals for compiler::RelocationKind. */
        attribute None : Integer = 0;
        attribute PLT32 : Integer = 1;
        attribute PC32 : Integer = 2;
        attribute Abs32S : Integer = 3;
        attribute Abs32 : Integer = 4;
        attribute Abs64 : Integer = 5;
        attribute GotPcRel : Integer = 6;
        attribute Tpoff32 : Integer = 7;
    }

    part def ELFOutputKindValues {
        doc /* Enumerator ordinals for compiler::ELFOutputKind. */
        attribute RelocatableObject : Integer = 0;
        attribute StaticExecutable : Integer = 1;
        attribute SharedLibrary : Integer = 2;
    }

    part x64RegisterValues : X64RegisterValues;
    part x64XmmRegValues : X64XmmRegValues;
    part x64WidthValues : X64WidthValues;
    part x64ConditionValues : X64ConditionValues;
    part relocationKindValues : RelocationKindValues;
    part elfOutputKindValues : ELFOutputKindValues;
}
