/**
 * @file X64Machine.hpp
 * @brief x86-64 Machine IR instructions, registers, and instruction selection.
 */
#pragma once

#include "compiler/ssa/SSA.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace compiler::x64 {

/**
 * @brief 64-bit x86-64 general-purpose registers.
 * @satisfies REQ-SYSV-3.2.2-02-L01
 */
enum class X64Register : uint8_t {
    RAX = 0, ///< Accumulator register.
    RCX = 1, ///< Counter and 4th SysV integer argument register.
    RDX = 2, ///< Data and 3rd SysV integer argument register.
    RBX = 3, ///< Callee-saved base register.
    RSP = 4, ///< Stack pointer register.
    RBP = 5, ///< Frame base pointer register.
    RSI = 6, ///< Source index and 2nd SysV integer argument register.
    RDI = 7, ///< Destination index and 1st SysV integer argument register.
    R8  = 8, ///< 5th SysV integer argument register.
    R9  = 9, ///< 6th SysV integer argument register.
    R10 = 10, ///< Caller-saved scratch register.
    R11 = 11, ///< Caller-saved scratch register.
    R12 = 12, ///< Callee-saved extended register.
    R13 = 13, ///< Callee-saved extended register.
    R14 = 14, ///< Callee-saved extended register.
    R15 = 15 ///< Callee-saved extended register.
};

/**
 * @brief 128-bit x86-64 SSE2 XMM registers.
 * @satisfies REQ-SYSV-3.2.2-02-L01
 */
enum class X64XmmReg : uint8_t {
    XMM0  = 0, ///< 1st SysV floating-point argument and return register.
    XMM1  = 1, ///< 2nd SysV floating-point argument register.
    XMM2  = 2, ///< 3rd SysV floating-point argument register.
    XMM3  = 3, ///< 4th SysV floating-point argument register.
    XMM4  = 4, ///< 5th SysV floating-point argument register.
    XMM5  = 5, ///< 6th SysV floating-point argument register.
    XMM6  = 6, ///< 7th SysV floating-point argument register.
    XMM7  = 7, ///< 8th SysV floating-point argument register.
    XMM8  = 8, ///< Caller-saved extended XMM register.
    XMM9  = 9, ///< Caller-saved extended XMM register.
    XMM10 = 10, ///< Caller-saved extended XMM register.
    XMM11 = 11, ///< Caller-saved extended XMM register.
    XMM12 = 12, ///< Caller-saved extended XMM register.
    XMM13 = 13, ///< Caller-saved extended XMM register.
    XMM14 = 14, ///< Caller-saved extended XMM register.
    XMM15 = 15 ///< Caller-saved extended XMM register.
};

/**
 * @brief ELF64 target section placement for MIR global objects.
 * @satisfies REQ-SYSV-3.2.2-02-L01
 */
enum class X64Section {
    Text, ///< Executable instructions (.text).
    Rodata, ///< Read-only constants and strings (.rodata).
    Data, ///< Initialised mutable global storage (.data).
    Bss, ///< Zero-initialised mutable global storage (.bss).
    InitArray, ///< Dynamic constructor pointer array (.init_array).
    TData, ///< Initialised thread-local storage (.tdata).
    TBss ///< Zero-initialised thread-local storage (.tbss).
};

/**
 * @brief Pointer relocation embedded inside a machine-level global data object.
 */
using X64DataReloc = compiler::hir::HIRDataReloc;

/**
 * @brief Machine-level global data object descriptor.
 * @satisfies REQ-SYSV-3.2.2-02-L01
 */
struct X64Global {
    std::string symbolName; ///< Unique ELF symbol name.
    X64Section section { X64Section::Rodata }; ///< Target ELF section.
    uint64_t sizeBytes { 0 }; ///< Storage size in bytes.
    uint64_t alignBytes { 1 }; ///< Alignment requirement in bytes.
    std::vector<uint8_t> bytes; ///< Initialised data bytes for .rodata and .data.
    std::vector<X64DataReloc> relocations; ///< 64-bit relocations for vtables and RTTI.
    std::string comdatGroup; ///< Non-empty ELF SHT_GROUP COMDAT signature symbol.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    /**
     * @brief True when hidden symbol visibility (STV_HIDDEN) applies.
     * @satisfies REQ-ELF-4.4-01-L01
     */
    bool isHiddenVisibility { false };
};

/**
 * @brief Operand width in bits for an x86-64 machine instruction.
 * @satisfies REQ-SYSV-3.2.2-02-L01
 */
enum class X64Width : uint8_t {
    Bits8  = 8, ///< 8-bit operand width.
    Bits16 = 16, ///< 16-bit operand width.
    Bits32 = 32, ///< 32-bit operand width.
    Bits64 = 64 ///< 64-bit operand width.
};

/**
 * @brief Condition code suffixes for Jcc and Setcc instructions.
 * @satisfies REQ-SYSV-3.2.2-02-L01
 */
enum class X64Condition : uint8_t {
    Equal, ///< Equal / Zero (ZF == 1).
    NotEqual, ///< Not equal / Non-zero (ZF == 0).
    Less, ///< Signed less (SF != OF).
    LessEqual, ///< Signed less or equal (ZF == 1 or SF != OF).
    Greater, ///< Signed greater (ZF == 0 and SF == OF).
    GreaterEqual, ///< Signed greater or equal (SF == OF).
    Below, ///< Unsigned below (CF == 1).
    BelowEqual, ///< Unsigned below or equal (CF == 1 or ZF == 1).
    Above, ///< Unsigned above (CF == 0 and ZF == 0).
    AboveEqual, ///< Unsigned above or equal (CF == 0).
    Parity, ///< Parity even (PF == 1, unordered NaN).
    NotParity ///< Parity odd (PF == 0, ordered).
};

/**
 * @brief x86-64 MIR operand kind.
 * @satisfies REQ-SYSV-3.2.2-02-L01
 */
enum class X64OperandKind {
    None, ///< Absent operand.
    Register, ///< General-purpose CPU register.
    XmmRegister, ///< SSE2 128-bit XMM register.
    Immediate, ///< Signed 64-bit immediate constant.
    Memory, ///< Base-plus-displacement memory reference.
    Label, ///< Local basic block label reference.
    Symbol, ///< External or local ELF symbol reference.
    RipSymbol ///< RIP-relative PC32 global symbol reference.
};

/**
 * @brief Single operand inside an x86-64 machine instruction.
 * @satisfies REQ-SYSV-3.2.2-02-L02
 */
struct X64Operand {
    X64OperandKind kind { X64OperandKind::None }; ///< Operand kind.
    X64Register reg { X64Register::RAX }; ///< Register or memory base register.
    X64XmmReg xmmReg { X64XmmReg::XMM0 }; ///< SSE2 XMM register identifier.
    int64_t imm { 0 }; ///< Immediate value or memory displacement.
    std::string symbol; ///< Label or ELF symbol name.

    /**
     * @brief Create a register operand.
     * @param r Register identifier.
     * @return Register X64Operand.
     * @satisfies REQ-SYSV-3.2.2-02-L02
     */
    static X64Operand makeReg(X64Register r);

    /**
     * @brief Create an SSE2 XMM register operand.
     * @param r XMM register identifier.
     * @return XmmRegister X64Operand.
     * @satisfies REQ-SYSV-3.2.2-02-L02
     */
    static X64Operand makeXmm(X64XmmReg r);

    /**
     * @brief Create a signed immediate operand.
     * @param value Immediate constant value.
     * @return Immediate X64Operand.
     * @satisfies REQ-SYSV-3.2.2-02-L02
     */
    static X64Operand makeImm(int64_t value);

    /**
     * @brief Create a [base + disp] memory operand.
     * @param base Base register.
     * @param disp Signed byte displacement.
     * @return Memory X64Operand.
     * @satisfies REQ-SYSV-3.2.2-02-L02
     */
    static X64Operand makeMem(X64Register base, int32_t disp);

    /**
     * @brief Create a local basic block label operand.
     * @param name Block label string.
     * @return Label X64Operand.
     * @satisfies REQ-SYSV-3.2.2-02-L02
     */
    static X64Operand makeLabel(std::string name);

    /**
     * @brief Create a function symbol operand.
     * @param name ELF symbol name.
     * @return Symbol X64Operand.
     * @satisfies REQ-SYSV-3.2.2-02-L02
     */
    static X64Operand makeSymbol(std::string name);

    /**
     * @brief Create a RIP-relative global symbol operand.
     * @param name ELF global or rodata symbol name.
     * @return RipSymbol X64Operand.
     * @satisfies REQ-SYSV-3.2.2-02-L03
     */
    static X64Operand makeRipSymbol(std::string name);
};

/**
 * @brief Supported x86-64 machine instruction mnemonics.
 * @satisfies REQ-SYSV-3.2.2-02-L03
 * @satisfies REQ-SDM-2.2-02-L01
 */
enum class X64Mnemonic {
    Label, ///< Local basic block label marker.
    Push, ///< Push 64-bit register onto stack.
    Pop, ///< Pop 64-bit register from stack.
    Mov, ///< Move register, immediate, or memory value.
    Lea, ///< Load effective stack or base-relative address.
    LeaRip, ///< Load RIP-relative address of global symbol.
    LeaLabelRip, ///< Load RIP-relative address of internal basic block label.
    Movsxd, ///< Sign-extend 32-bit value to 64-bit register.
    Movzx8To64, ///< Zero-extend 8-bit register to 64-bit register.
    Movzx16To64, ///< Zero-extend 16-bit register to 64-bit register.
    Movsx8To64, ///< Sign-extend 8-bit register to 64-bit register.
    Movsx16To64, ///< Sign-extend 16-bit register to 64-bit register.
    Add, ///< Add source to destination.
    Sub, ///< Subtract source from destination.
    Imul, ///< Signed multiply destination by source.
    Cdq, ///< Sign-extend EAX into EDX:EAX.
    Cqo, ///< Sign-extend RAX into RDX:RAX.
    Idiv, ///< Signed divide RDX:RAX or EDX:EAX by register.
    Div, ///< Unsigned divide RDX:RAX or EDX:EAX by register.
    And, ///< Bitwise AND destination with source.
    Or, ///< Bitwise OR destination with source.
    Xor, ///< Bitwise XOR destination with source.
    Not, ///< Bitwise one's complement.
    Neg, ///< Arithmetic two's complement negation.
    ShlCl, ///< Shift left by CL register.
    SarCl, ///< Arithmetic shift right by CL register.
    ShrCl, ///< Logical shift right by CL register.
    Cmp, ///< Compare destination and source, setting RFLAGS.
    Setcc, ///< Set byte register on condition code.
    Test, ///< Bitwise test setting RFLAGS.
    Jmp, ///< Unconditional relative jump to label.
    Jcc, ///< Conditional relative jump to label.
    Call, ///< Direct call to ELF symbol.
    CallReg, ///< Indirect call through a 64-bit register.
    JmpReg, ///< Indirect jump through a 64-bit register.
    OutDxAl, ///< Output byte from AL to I/O port DX.
    OutDxAx, ///< Output word from AX to I/O port DX.
    OutDxEax, ///< Output dword from EAX to I/O port DX.
    InAlDx, ///< Input byte from I/O port DX to AL.
    InAxDx, ///< Input word from I/O port DX to AX.
    InEaxDx, ///< Input dword from I/O port DX to EAX.
    MovFromCr, ///< Read control register CRn into general register.
    MovToCr, ///< Write general register into control register CRn.
    Rdmsr, ///< Read MSR indexed by ECX into EDX:EAX.
    Wrmsr, ///< Write EDX:EAX into MSR indexed by ECX.
    Lgdt, ///< Load Global Descriptor Table Register from memory.
    Lidt, ///< Load Interrupt Descriptor Table Register from memory.
    Sgdt, ///< Store Global Descriptor Table Register into memory.
    Sidt, ///< Store Interrupt Descriptor Table Register into memory.
    Cli, ///< Clear interrupt flag.
    Sti, ///< Set interrupt flag.
    Hlt, ///< Halt processor until next interrupt.
    Nop, ///< Single-byte no-operation.
    Pause, ///< Spin-loop pause hint.
    Mfence, ///< Full memory fence barrier.
    Lfence, ///< Load memory fence barrier.
    Sfence, ///< Store memory fence barrier.
    LockCmpxchg, ///< Atomic compare-and-exchange (LOCK CMPXCHG [mem], reg).
    LockXadd, ///< Atomic fetch-and-add (LOCK XADD [mem], reg).
    Xchg, ///< Atomic exchange (XCHG [mem], reg).
    MovFsBase, ///< Load thread pointer from FS:0 (mov dst, fs:0).
    AddTpoff32, ///< Add TLS local-exec TPOFF32 symbol offset.
    Fld80, ///< x87 load 80-bit extended-precision float from memory.
    Fstp80, ///< x87 store 80-bit extended-precision float to memory and pop.
    Fild64, ///< x87 load 64-bit signed integer and push onto FPU stack.
    Fistp64, ///< x87 store 64-bit signed integer to memory and pop.
    Faddp, ///< x87 add ST(1) and ST(0), store in ST(1), and pop.
    Fsubp, ///< x87 subtract ST(0) from ST(1), store in ST(1), and pop.
    Fmulp, ///< x87 multiply ST(1) by ST(0), store in ST(1), and pop.
    Fdivp, ///< x87 divide ST(1) by ST(0), store in ST(1), and pop.
    Fchs, ///< x87 negate ST(0) sign bit.
    Fucomip, ///< x87 unordered compare ST(0) and ST(1), set RFLAGS, and pop.
    Cpuid, ///< CPU identification leaf query.
    Rdtsc, ///< Read 64-bit time-stamp counter into EDX:EAX.
    Syscall, ///< Fast system call instruction (0F 05).
    Movss, ///< Move scalar single-precision float.
    Movsd, ///< Move scalar double-precision float.
    MovqXmmGpr, ///< Move 64-bit bit pattern between XMM and GPR.
    MovdXmmGpr, ///< Move 32-bit bit pattern between XMM and GPR.
    Addss, ///< Add scalar single-precision float.
    Subss, ///< Subtract scalar single-precision float.
    Mulss, ///< Multiply scalar single-precision float.
    Divss, ///< Divide scalar single-precision float.
    Addsd, ///< Add scalar double-precision float.
    Subsd, ///< Subtract scalar double-precision float.
    Mulsd, ///< Multiply scalar double-precision float.
    Divsd, ///< Divide scalar double-precision float.
    Xorps, ///< Bitwise XOR packed single-precision XMM registers.
    Xorpd, ///< Bitwise XOR packed double-precision XMM registers.
    Ucomiss, ///< Unordered compare scalar single-precision floats.
    Ucomisd, ///< Unordered compare scalar double-precision floats.
    Cvtsi2ss, ///< Convert signed integer to scalar single-precision float.
    Cvtsi2sd, ///< Convert signed integer to scalar double-precision float.
    Cvttss2si, ///< Convert scalar single-precision float to integer with truncation.
    Cvttsd2si, ///< Convert scalar double-precision float to integer with truncation.
    Cvtss2sd, ///< Convert scalar single-precision float to double-precision.
    Cvtsd2ss, ///< Convert scalar double-precision float to single-precision.
    Pushfq, ///< Push 64-bit RFLAGS register onto the stack.
    Int3, ///< Trigger software breakpoint exception (vector 3).
    Invlpg, ///< Invalidate TLB entry for operand memory address.
    Xgetbv, ///< Read extended control register ECX into EDX:EAX.
    Xsetbv, ///< Write EDX:EAX into extended control register ECX.
    Cld, ///< Clear direction flag for forward string operations.
    RepMovsq, ///< Copy RCX quadwords from RSI to RDI.
    RepMovsb, ///< Copy RCX bytes from RSI to RDI.
    RepStosq, ///< Store RAX to RCX quadwords at RDI.
    RepStosb, ///< Store AL to RCX bytes at RDI.
    MovFromFs0, ///< Load 64-bit value from FS base offset zero into RAX.
    Fninit, ///< Initialise x87 FPU state without checking pending exceptions.
    Fnclex, ///< Clear x87 floating-point exception status flags.
    Ldmxcsr, ///< Load 32-bit MXCSR control and status register from memory.
    Stmxcsr, ///< Store 32-bit MXCSR control and status register to memory.
    Fxsave, ///< Save x87, MMX, and SSE state to 512-byte memory area.
    Fxrstor, ///< Restore x87, MMX, and SSE state from 512-byte memory area.
    FnstswMem, ///< Store x87 status word to 16-bit memory operand.
    Fnstcw, ///< Store x87 control word to 16-bit memory operand.
    Fldcw, ///< Load x87 control word from 16-bit memory operand.
    Fnstenv, ///< Store x87 operating environment to 28-byte memory operand.
    Fldenv, ///< Load x87 operating environment from 28-byte memory operand.
    Sqrtsd, ///< Compute square root of scalar double-precision float in XMM0.
    Sqrtss, ///< Compute square root of scalar single-precision float in XMM0.
    Fld64, ///< Push 64-bit IEEE double from memory onto x87 stack.
    Fstp64, ///< Store ST(0) as 64-bit IEEE double to memory and pop.
    Fsqrt, ///< Replace ST(0) with its square root on x87 stack.
    Fpatan, ///< Compute atan2(ST(1), ST(0)) and pop x87 stack.
    F2xm1, ///< Compute 2^ST(0) minus 1 on x87 stack.
    Fyl2x, ///< Compute ST(1) times log2(ST(0)) and pop x87 stack.
    Fyl2xp1, ///< Compute ST(1) times log2(ST(0) + 1) and pop x87 stack.
    Frndint, ///< Round ST(0) to integer according to x87 control word.
    FpremLoop, ///< Loop partial remainder fprem until C2 status bit clears.
    Fprem1Loop, ///< Loop IEEE partial remainder fprem1 until C2 status bit clears.
    FstpSt1, ///< Copy ST(0) to ST(1) and pop x87 stack.
    Fistpll, ///< Store ST(0) as signed 64-bit integer to memory and pop.
    Ret, ///< Near return from procedure.
    LockCmpxchg16b, ///< Atomic 128-bit compare-and-exchange (LOCK CMPXCHG16B [mem]).
    Clts, ///< Clear task-switched flag in control register zero.
    MovFromGsDisp, ///< Load 64-bit value from segment base displacement into RAX.
    Rdrand, ///< Read hardware random integer into RAX and set carry flag.
    Rdseed, ///< Read hardware random seed into RAX and set carry flag.
    Fxsave64, ///< Save 64-bit x87 and SSE state to 512-byte memory area.
    Fxrstor64, ///< Restore 64-bit x87 and SSE state from 512-byte memory area.
    /**
     * @brief Load 64-bit value from FS-segment base displacement into a GPR.
     * @satisfies REQ-SYSV-3.2.2-04-L01
     */
    MovFromFsDisp
};

/**
 * @brief Relocation kinds tracked by MIR and emitted into ELF64.
 * @satisfies REQ-SYSV-3.2.2-02-L03
 */
enum class RelocationKind {
    None, ///< No relocation required.
    PLT32, ///< 32-bit PC-relative call/branch relocation (R_X86_64_PLT32).
    PC32, ///< 32-bit PC-relative data relocation (R_X86_64_PC32).
    Abs32S, ///< 32-bit signed absolute kernel relocation (R_X86_64_32S).
    Abs32, ///< 32-bit unsigned relocation (disallowed in kernel code model).
    Abs64, ///< 64-bit absolute relocation (R_X86_64_64).
    GotPcRel, ///< 32-bit PC-relative GOT slot relocation (R_X86_64_GOTPCREL).
    Tpoff32 ///< 32-bit local-exec TLS offset relocation (R_X86_64_TPOFF32).
};

/**
 * @brief Single x86-64 machine instruction in MIR.
 * @satisfies REQ-SYSV-3.2.2-02-L03
 */
struct X64Instruction {
    X64Mnemonic mnemonic { X64Mnemonic::Ret }; ///< Instruction mnemonic.
    X64Width width { X64Width::Bits64 }; ///< Operand width in bits.
    X64Condition condition { X64Condition::Equal }; ///< Condition code for Jcc/Setcc.
    X64Operand dst; ///< Destination or primary operand.
    X64Operand src; ///< Source or secondary operand.
    RelocationKind relocKind { RelocationKind::None }; ///< Optional relocation tag.
    uint8_t crIndex { 0 }; ///< Control register index for MovFromCr/MovToCr.
};

/**
 * @brief Exception catch or cleanup action associated with an X64CallSite.
 * @satisfies REQ-SYSV-3.2.2-02-L03
 * @satisfies REQ-CPP23-14-01-L10
 */
struct X64CatchAction {
    bool isCleanup { false }; ///< True for RAII cleanup action.
    bool isCatchAll { false }; ///< True for catch(...) handler.
    std::string rttiSym; ///< Matched _ZTI symbol name, or empty for cleanup/catch-all.
    uint32_t ttypeIndex { 0 }; ///< Positive 1-based LSDA type-table index.
};

/**
 * @brief Protected call-site range and landing-pad target in MIR.
 * @satisfies REQ-SYSV-3.2.2-02-L03
 * @satisfies REQ-CPP23-14-01-L10
 */
struct X64CallSite {
    std::string startLabel; ///< Local MIR label immediately before call instruction.
    std::string endLabel; ///< Local MIR label immediately after call instruction.
    std::string landingPadLabel; ///< Local MIR label of target landing-pad block.
    std::vector<X64CatchAction> actions; ///< Ordered catch and cleanup actions.
};

/**
 * @brief Machine-level representation of one lowered x86-64 function.
 * @satisfies REQ-SYSV-3.2.2-02-L03
 */
struct X64Function {
    std::string symbolName; ///< Mangled or extern "C" ELF symbol name.
    uint32_t frameSizeBytes { 0 }; ///< Allocated stack frame bytes below saved RBP.
    bool hasBody { false }; ///< True for defined functions.
    bool usesRedZone { false }; ///< True if any instruction accesses negative RSP offsets.
    /**
     * @brief True when the stack frame includes a global stack-protector canary slot.
     * @satisfies REQ-SYSV-3.2.2-03-L01
     */
    bool hasStackCanary { false };
    /**
     * @brief Signed RBP-relative byte offset of the 8-byte stack canary slot.
     * @satisfies REQ-SYSV-3.2.2-03-L01
     */
    int32_t canaryRbpOffset { 0 };
    /**
     * @brief True when marked with no_stack_protector to omit stack canaries.
     * @satisfies REQ-SYSV-3.2.2-04-L01
     */
    bool noStackProtector { false };
    /**
     * @brief True when hidden symbol visibility (STV_HIDDEN) applies.
     * @satisfies REQ-ELF-4.4-01-L01
     */
    bool isHiddenVisibility { false };
    std::string comdatGroup; ///< Non-empty ELF SHT_GROUP COMDAT signature symbol.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    std::vector<X64Instruction> instructions; ///< Ordered machine instructions.
    std::vector<X64CallSite> callSites; ///< Exception call-site descriptors for LSDA emission.
};

/**
 * @brief Complete x86-64 Machine IR module.
 * @satisfies REQ-SYSV-3.2.2-02-L04
 * @satisfies REQ-ELF-4.3-01-L05
 */
struct X64Module {
    std::vector<X64Function> functions; ///< Lowered functions in module order.
    compiler::target::CodeModel relocationModel { compiler::target::CodeModel::Small }; ///< Target code model.
    std::vector<X64Global> globals; ///< Global variables and read-only literals.
    std::vector<std::string> weakUndefSymbols; ///< Undefined external symbols declared with weak linkage.
    bool functionSections { false }; ///< Emit each defined function in its own .text section.
};

/**
 * @brief Live range interval for one SSA virtual register.
 * @satisfies REQ-SYSV-3.2.2-02-L04
 */
struct LiveInterval {
    uint32_t vreg { 0 }; ///< SSA value identifier.
    uint32_t startIdx { 0 }; ///< First instruction index of definition.
    uint32_t endIdx { 0 }; ///< Last instruction index of use.
    bool crossesCall { false }; ///< True if interval spans a call instruction.
    X64Register physReg { X64Register::RBX }; ///< Assigned callee-saved physical register.
    bool allocated { false }; ///< True when register assignment succeeded.
};

/**
 * @brief Linear-scan register allocator over callee-saved x86-64 registers.
 * @satisfies REQ-SYSV-3.2.2-02-L04
 */
class LinearScanAllocator {
public:
    /**
     * @brief Assign callee-saved GPRs to eligible SSA values in one function.
     * @param fn Input SSA function body.
     * @return Map from SSA value id to assigned X64Register.
     * @satisfies REQ-SYSV-3.2.2-02-L04
     */
    std::unordered_map<uint32_t, X64Register> allocate(const compiler::ssa::SSAFunction& fn);

    /**
     * @brief Return ordered callee-saved registers used in the last allocation.
     * @return Distinct callee-saved X64Register list.
     * @satisfies REQ-SYSV-3.2.2-02-L04
     */
    const std::vector<X64Register>& usedCalleeSaved() const;

private:
    std::vector<LiveInterval> intervals_; ///< Computed live intervals for diagnostics and spilling.
    std::vector<X64Register> usedCalleeSaved_; ///< Distinct callee-saved registers to preserve.
};

/**
 * @brief Lowers SSA modules into x86-64 MIR following SysV AMD64 ABI rules.
 * @satisfies REQ-SYSV-3.2.2-02-L04
 * @satisfies REQ-CPP23-4.7-01-L03
 */
class X64Machine {
public:
    /**
     * @brief Construct X64Machine for a target configuration.
     * @param target Target ABI and kernel/userspace constraints.
     * @satisfies REQ-SYSV-3.2.2-02-L04
     */
    explicit X64Machine(const compiler::target::TargetInfo& target);

    /**
     * @brief Select instructions and assign stack slots for an SSAModule.
     * @param ssa Verified SSA module.
     * @return Lowered X64Module ready for MIRVerifier.
     * @satisfies REQ-SYSV-3.2.2-02-L05
     */
    X64Module lower(const compiler::ssa::SSAModule& ssa) const;

    /**
     * @brief Run target-specific x86-64 MIR peephole optimisations.
     * @param mir Lowered X64Module to optimise in place.
     * @param level Optimisation level (O0, O1, or O2).
     * @return Count of eliminated or compacted machine instructions.
     * @satisfies REQ-SYSV-3.2.2-02-L05
     */
    static uint32_t optimizeMIR(X64Module& mir, compiler::target::OptLevel level);

private:
    const compiler::target::TargetInfo& target_; ///< Active target configuration.
};

} // namespace compiler::x64
