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

    part def X64MnemonicValues {
        doc /* Enumerator ordinals for compiler::X64Mnemonic including kernel, SSE2, and x87 FPU operations. */
        attribute Label : Integer = 0;
        attribute Push : Integer = 1;
        attribute Pop : Integer = 2;
        attribute Mov : Integer = 3;
        attribute Lea : Integer = 4;
        attribute LeaRip : Integer = 5;
        attribute LeaLabelRip : Integer = 6;
        attribute Movsxd : Integer = 7;
        attribute Movzx8To64 : Integer = 8;
        attribute Movzx16To64 : Integer = 9;
        attribute Movsx8To64 : Integer = 10;
        attribute Movsx16To64 : Integer = 11;
        attribute Add : Integer = 12;
        attribute Sub : Integer = 13;
        attribute Imul : Integer = 14;
        attribute Cdq : Integer = 15;
        attribute Cqo : Integer = 16;
        attribute Idiv : Integer = 17;
        attribute Div : Integer = 18;
        attribute And : Integer = 19;
        attribute Or : Integer = 20;
        attribute Xor : Integer = 21;
        attribute Not : Integer = 22;
        attribute Neg : Integer = 23;
        attribute ShlCl : Integer = 24;
        attribute SarCl : Integer = 25;
        attribute ShrCl : Integer = 26;
        attribute Cmp : Integer = 27;
        attribute Setcc : Integer = 28;
        attribute Test : Integer = 29;
        attribute Jmp : Integer = 30;
        attribute Jcc : Integer = 31;
        attribute Call : Integer = 32;
        attribute CallReg : Integer = 33;
        attribute JmpReg : Integer = 34;
        attribute OutDxAl : Integer = 35;
        attribute OutDxAx : Integer = 36;
        attribute OutDxEax : Integer = 37;
        attribute InAlDx : Integer = 38;
        attribute InAxDx : Integer = 39;
        attribute InEaxDx : Integer = 40;
        attribute MovFromCr : Integer = 41;
        attribute MovToCr : Integer = 42;
        attribute Rdmsr : Integer = 43;
        attribute Wrmsr : Integer = 44;
        attribute Lgdt : Integer = 45;
        attribute Lidt : Integer = 46;
        attribute Sgdt : Integer = 47;
        attribute Sidt : Integer = 48;
        attribute Cli : Integer = 49;
        attribute Sti : Integer = 50;
        attribute Hlt : Integer = 51;
        attribute Nop : Integer = 52;
        attribute Pause : Integer = 53;
        attribute Mfence : Integer = 54;
        attribute Lfence : Integer = 55;
        attribute Sfence : Integer = 56;
        attribute LockCmpxchg : Integer = 57;
        attribute LockXadd : Integer = 58;
        attribute Xchg : Integer = 59;
        attribute MovFsBase : Integer = 60;
        attribute AddTpoff32 : Integer = 61;
        attribute Fld80 : Integer = 62;
        attribute Fstp80 : Integer = 63;
        attribute Fild64 : Integer = 64;
        attribute Fistp64 : Integer = 65;
        attribute Faddp : Integer = 66;
        attribute Fsubp : Integer = 67;
        attribute Fmulp : Integer = 68;
        attribute Fdivp : Integer = 69;
        attribute Fchs : Integer = 70;
        attribute Fucomip : Integer = 71;
        attribute Cpuid : Integer = 72;
        attribute Rdtsc : Integer = 73;
        attribute Syscall : Integer = 74;
        attribute Movss : Integer = 75;
        attribute Movsd : Integer = 76;
        attribute MovqXmmGpr : Integer = 77;
        attribute MovdXmmGpr : Integer = 78;
        attribute Addss : Integer = 79;
        attribute Subss : Integer = 80;
        attribute Mulss : Integer = 81;
        attribute Divss : Integer = 82;
        attribute Addsd : Integer = 83;
        attribute Subsd : Integer = 84;
        attribute Mulsd : Integer = 85;
        attribute Divsd : Integer = 86;
        attribute Xorps : Integer = 87;
        attribute Xorpd : Integer = 88;
        attribute Ucomiss : Integer = 89;
        attribute Ucomisd : Integer = 90;
        attribute Cvtsi2ss : Integer = 91;
        attribute Cvtsi2sd : Integer = 92;
        attribute Cvttss2si : Integer = 93;
        attribute Cvttsd2si : Integer = 94;
        attribute Cvtss2sd : Integer = 95;
        attribute Cvtsd2ss : Integer = 96;
        attribute Pushfq : Integer = 97;
        attribute Int3 : Integer = 98;
        attribute Invlpg : Integer = 99;
        attribute Xgetbv : Integer = 100;
        attribute Xsetbv : Integer = 101;
        attribute Cld : Integer = 102;
        attribute RepMovsq : Integer = 103;
        attribute RepMovsb : Integer = 104;
        attribute RepStosq : Integer = 105;
        attribute RepStosb : Integer = 106;
        attribute MovFromFs0 : Integer = 107;
        attribute Fninit : Integer = 108;
        attribute Fnclex : Integer = 109;
        attribute Ldmxcsr : Integer = 110;
        attribute Stmxcsr : Integer = 111;
        attribute Fxsave : Integer = 112;
        attribute Fxrstor : Integer = 113;
        attribute FnstswMem : Integer = 114;
        attribute Fnstcw : Integer = 115;
        attribute Fldcw : Integer = 116;
        attribute Fnstenv : Integer = 117;
        attribute Fldenv : Integer = 118;
        attribute Sqrtsd : Integer = 119;
        attribute Sqrtss : Integer = 120;
        attribute Fld64 : Integer = 121;
        attribute Fstp64 : Integer = 122;
        attribute Fsqrt : Integer = 123;
        attribute Fpatan : Integer = 124;
        attribute F2xm1 : Integer = 125;
        attribute Fyl2x : Integer = 126;
        attribute Fyl2xp1 : Integer = 127;
        attribute Frndint : Integer = 128;
        attribute FpremLoop : Integer = 129;
        attribute Fprem1Loop : Integer = 130;
        attribute FstpSt1 : Integer = 131;
        attribute Fistpll : Integer = 132;
        attribute Ret : Integer = 133;
        attribute LockCmpxchg16b : Integer = 134;
        attribute Clts : Integer = 135;
        attribute MovFromGsDisp : Integer = 136;
        attribute Rdrand : Integer = 137;
        attribute Rdseed : Integer = 138;
        attribute Fxsave64 : Integer = 139;
        attribute Fxrstor64 : Integer = 140;
        attribute MovFromFsDisp : Integer = 141;
    }

    part x64RegisterValues : X64RegisterValues;
    part x64XmmRegValues : X64XmmRegValues;
    part x64WidthValues : X64WidthValues;
    part x64ConditionValues : X64ConditionValues;
    part relocationKindValues : RelocationKindValues;
    part elfOutputKindValues : ELFOutputKindValues;
    part x64MnemonicValues : X64MnemonicValues;
}
