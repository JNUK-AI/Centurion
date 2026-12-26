/**
 * @file X64EncoderInsts.cpp
 * @brief Instruction encoding emitters for GPR, branch, system, atomic, x87, and SSE2 opcodes.
 */
#include "X64EncoderInternal.hpp"

#include <array>
#include <limits>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Fixed byte-sequence encoding entry for operandless x86-64 instructions.
 */
struct FixedEncoding {
    X64Mnemonic mnemonic;
    uint8_t len;
    std::array<uint8_t, 9> bytes;
};

/**
 * @brief Table entry for ALU register/immediate opcode pairs.
 */
struct AluSpec {
    X64Mnemonic mnemonic;
    uint8_t regOpcode;
    uint8_t immSlash;
};

/**
 * @brief Table entry for single-operand /shift/reg F7/D3 encodings.
 */
struct SlashRegSpec {
    X64Mnemonic mnemonic;
    uint8_t opcode;
    uint8_t slash;
};

/**
 * @brief Table of fixed byte sequences for operandless x86-64 instructions.
 */
const std::array<FixedEncoding, 68> kFixedEncodings = { {
    { X64Mnemonic::Ret, 1u, { 0xC3u } },
    { X64Mnemonic::Cdq, 1u, { 0x99u } },
    { X64Mnemonic::Cqo, 2u, { 0x48u, 0x99u } },
    { X64Mnemonic::OutDxAl, 1u, { 0xEEu } },
    { X64Mnemonic::OutDxAx, 2u, { 0x66u, 0xEFu } },
    { X64Mnemonic::OutDxEax, 1u, { 0xEFu } },
    { X64Mnemonic::InAlDx, 1u, { 0xECu } },
    { X64Mnemonic::InAxDx, 2u, { 0x66u, 0xEDu } },
    { X64Mnemonic::InEaxDx, 1u, { 0xEDu } },
    { X64Mnemonic::Rdmsr, 2u, { 0x0Fu, 0x32u } },
    { X64Mnemonic::Wrmsr, 2u, { 0x0Fu, 0x30u } },
    { X64Mnemonic::Cli, 1u, { 0xFAu } },
    { X64Mnemonic::Sti, 1u, { 0xFBu } },
    { X64Mnemonic::Hlt, 1u, { 0xF4u } },
    { X64Mnemonic::Nop, 1u, { 0x90u } },
    { X64Mnemonic::Pause, 2u, { 0xF3u, 0x90u } },
    { X64Mnemonic::Mfence, 3u, { 0x0Fu, 0xAEu, 0xF0u } },
    { X64Mnemonic::Lfence, 3u, { 0x0Fu, 0xAEu, 0xE8u } },
    { X64Mnemonic::Sfence, 3u, { 0x0Fu, 0xAEu, 0xF8u } },
    { X64Mnemonic::Faddp, 2u, { 0xDEu, 0xC1u } },
    { X64Mnemonic::Fsubp, 2u, { 0xDEu, 0xE9u } },
    { X64Mnemonic::Fmulp, 2u, { 0xDEu, 0xC9u } },
    { X64Mnemonic::Fdivp, 2u, { 0xDEu, 0xF9u } },
    { X64Mnemonic::Fchs, 2u, { 0xD9u, 0xE0u } },
    { X64Mnemonic::Fucomip, 2u, { 0xDFu, 0xE9u } },
    { X64Mnemonic::Cpuid, 2u, { 0x0Fu, 0xA2u } },
    { X64Mnemonic::Rdtsc, 2u, { 0x0Fu, 0x31u } },
    { X64Mnemonic::Syscall, 2u, { 0x0Fu, 0x05u } },
    { X64Mnemonic::Pushfq, 1u, { 0x9Cu } },
    { X64Mnemonic::Int3, 1u, { 0xCCu } },
    { X64Mnemonic::Cld, 1u, { 0xFCu } },
    { X64Mnemonic::RepMovsq, 3u, { 0xF3u, 0x48u, 0xA5u } },
    { X64Mnemonic::RepMovsb, 2u, { 0xF3u, 0xA4u } },
    { X64Mnemonic::RepStosq, 3u, { 0xF3u, 0x48u, 0xABu } },
    { X64Mnemonic::RepStosb, 2u, { 0xF3u, 0xAAu } },
    { X64Mnemonic::Xgetbv, 3u, { 0x0Fu, 0x01u, 0xD0u } },
    { X64Mnemonic::Xsetbv, 3u, { 0x0Fu, 0x01u, 0xD1u } },
    { X64Mnemonic::MovFromFs0, 9u, { 0x64u, 0x48u, 0x8Bu, 0x04u, 0x25u, 0x00u, 0x00u, 0x00u, 0x00u } },
    { X64Mnemonic::Fninit, 2u, { 0xDBu, 0xE3u } },
    { X64Mnemonic::Fnclex, 2u, { 0xDBu, 0xE2u } },
    { X64Mnemonic::Invlpg, 3u, { 0x0Fu, 0x01u, 0x38u } },
    { X64Mnemonic::Fxsave, 3u, { 0x0Fu, 0xAEu, 0x00u } },
    { X64Mnemonic::Fxrstor, 3u, { 0x0Fu, 0xAEu, 0x08u } },
    { X64Mnemonic::Ldmxcsr, 3u, { 0x0Fu, 0xAEu, 0x10u } },
    { X64Mnemonic::Stmxcsr, 3u, { 0x0Fu, 0xAEu, 0x18u } },
    { X64Mnemonic::Fldenv, 2u, { 0xD9u, 0x20u } },
    { X64Mnemonic::Fldcw, 2u, { 0xD9u, 0x28u } },
    { X64Mnemonic::Fnstenv, 2u, { 0xD9u, 0x30u } },
    { X64Mnemonic::Fnstcw, 2u, { 0xD9u, 0x38u } },
    { X64Mnemonic::FnstswMem, 2u, { 0xDDu, 0x38u } },
    { X64Mnemonic::Fstp64, 2u, { 0xDDu, 0x18u } },
    { X64Mnemonic::Fistpll, 2u, { 0xDFu, 0x38u } },
    { X64Mnemonic::Sqrtsd, 4u, { 0xF2u, 0x0Fu, 0x51u, 0xC0u } },
    { X64Mnemonic::Sqrtss, 4u, { 0xF3u, 0x0Fu, 0x51u, 0xC0u } },
    { X64Mnemonic::Fsqrt, 2u, { 0xD9u, 0xFAu } },
    { X64Mnemonic::Fpatan, 2u, { 0xD9u, 0xF3u } },
    { X64Mnemonic::F2xm1, 2u, { 0xD9u, 0xF0u } },
    { X64Mnemonic::Fyl2x, 2u, { 0xD9u, 0xF1u } },
    { X64Mnemonic::Fyl2xp1, 2u, { 0xD9u, 0xF9u } },
    { X64Mnemonic::Frndint, 2u, { 0xD9u, 0xFCu } },
    { X64Mnemonic::FpremLoop, 9u, { 0xD9u, 0xF8u, 0xDFu, 0xE0u, 0xF6u, 0xC4u, 0x04u, 0x75u, 0xF7u } },
    { X64Mnemonic::Fprem1Loop, 9u, { 0xD9u, 0xF5u, 0xDFu, 0xE0u, 0xF6u, 0xC4u, 0x04u, 0x75u, 0xF7u } },
    { X64Mnemonic::FstpSt1, 2u, { 0xDDu, 0xD9u } },
    { X64Mnemonic::Clts, 2u, { 0x0Fu, 0x06u } },
    { X64Mnemonic::Rdrand, 4u, { 0x48u, 0x0Fu, 0xC7u, 0xF0u } },
    { X64Mnemonic::Rdseed, 4u, { 0x48u, 0x0Fu, 0xC7u, 0xF8u } },
    { X64Mnemonic::Fxsave64, 4u, { 0x48u, 0x0Fu, 0xAEu, 0x00u } },
    { X64Mnemonic::Fxrstor64, 4u, { 0x48u, 0x0Fu, 0xAEu, 0x08u } },
} };

/**
 * @brief Encode a register-to-immediate MOV instruction.
 * @param inst MIR instruction.
 * @param is64 True for 64-bit operand width.
 * @param out Destination byte buffer.
 */
void encodeMovImm(const X64Instruction& inst, bool is64, std::vector<uint8_t>& out)
{
    const int64_t imm = inst.src.imm;
    const bool fits32 = (imm >= std::numeric_limits<int32_t>::min()) && (imm <= std::numeric_limits<int32_t>::max());
    if (is64 && fits32) {
        emitRex(out, RexFlags { true, false, false, isExt(inst.dst.reg), false });
        out.push_back(0xC7u);
        out.push_back(makeModRM(3, 0, regCode(inst.dst.reg)));
        appendLE<int32_t>(out, static_cast<int32_t>(imm));
        return;
    }
    if (is64) {
        emitRex(out, RexFlags { true, false, false, isExt(inst.dst.reg), false });
        out.push_back(static_cast<uint8_t>(0xB8u + regCode(inst.dst.reg)));
        appendLE<int64_t>(out, imm);
        return;
    }
    emitRex(out, RexFlags { false, false, false, isExt(inst.dst.reg), false });
    out.push_back(static_cast<uint8_t>(0xB8u + regCode(inst.dst.reg)));
    appendLE<int32_t>(out, static_cast<int32_t>(imm));
}

/**
 * @brief Encode a register/memory MOV load or store instruction.
 * @param inst MIR instruction.
 * @param regOp Register operand.
 * @param memOp Memory operand.
 * @param isStore True for memory destination, false for register destination.
 * @param out Destination byte buffer.
 */
void encodeMovMem(const X64Instruction& inst, const X64Operand& regOp, const X64Operand& memOp, bool isStore,
    std::vector<uint8_t>& out)
{
    const bool is64 = (inst.width == X64Width::Bits64);
    const bool is16 = (inst.width == X64Width::Bits16);
    const bool is8  = (inst.width == X64Width::Bits8);
    if (is8) {
        emitRex(out, RexFlags { false, isExt(regOp.reg), false, isExt(memOp.reg), needsByteRex(regOp.reg) });
        out.push_back(static_cast<uint8_t>(isStore ? 0x88u : 0x8Au));
    } else {
        if (is16) {
            out.push_back(0x66u);
        }
        emitRex(out, RexFlags { is64, isExt(regOp.reg), false, isExt(memOp.reg), false });
        out.push_back(static_cast<uint8_t>(isStore ? 0x89u : 0x8Bu));
    }
    emitMemModRM(out, regCode(regOp.reg), memOp.reg, memOp.imm);
}

/**
 * @brief Encode a RIP-relative LEA or GOT load instruction.
 * @param inst MIR instruction.
 * @param ctx Encoding context.
 */
void emitRipLea(const X64Instruction& inst, EncodeCtx& ctx)
{
    // [Intel SDM Vol. 2A §2.1.5] RIP-relative disp32 encoding: Mod=00, R/M=101 (0x8B for GOTPCREL).
    const bool isLabel = (inst.mnemonic == X64Mnemonic::LeaLabelRip);
    const uint8_t op   = (!isLabel && (inst.relocKind == RelocationKind::GotPcRel)) ? static_cast<uint8_t>(0x8Bu)
                                                                                    : static_cast<uint8_t>(0x8Du);
    emitRex(ctx.out, RexFlags { true, isExt(inst.dst.reg), false, false, false });
    ctx.out.insert(ctx.out.end(), { op, makeModRM(0, regCode(inst.dst.reg), 5u) });
    const RelocationKind rk = isLabel ? RelocationKind::None : inst.relocKind;
    ctx.fixupList.push_back(PendingFixup { ctx.out.size(), inst.src.symbol, isLabel, rk });
    appendLE<int32_t>(ctx.out, 0);
}

/**
 * @brief Encode LOCK CMPXCHG, LOCK XADD, or XCHG memory/register instructions.
 * @param inst MIR instruction.
 * @param out Destination byte buffer.
 */
void emitLockOrXchg(const X64Instruction& inst, std::vector<uint8_t>& out)
{
    const bool is64   = (inst.width == X64Width::Bits64);
    const bool is16   = (inst.width == X64Width::Bits16);
    const bool is8    = (inst.width == X64Width::Bits8);
    const bool isXchg = (inst.mnemonic == X64Mnemonic::Xchg);
    if (!isXchg) {
        out.push_back(0xF0u);
    }
    if (is16) {
        out.push_back(0x66u);
    }
    emitRex(out, RexFlags { is64, isExt(inst.src.reg), false, isExt(inst.dst.reg), is8 && needsByteRex(inst.src.reg) });
    if (!isXchg) {
        out.push_back(0x0Fu);
    }
    uint8_t baseOp = 0x86u;
    if (inst.mnemonic == X64Mnemonic::LockCmpxchg) {
        baseOp = 0xB0u;
    } else if (inst.mnemonic == X64Mnemonic::LockXadd) {
        baseOp = 0xC0u;
    }
    // No action required for remaining cases.
    out.push_back(static_cast<uint8_t>(is8 ? baseOp : (baseOp + 1u)));
    emitMemModRM(out, regCode(inst.src.reg), inst.dst.reg, inst.dst.imm);
}

/**
 * @brief Encode scalar MOVSS/MOVSD instructions.
 * @param inst MIR instruction.
 * @param ctx Encoding context.
 */
void emitMovScalarSse(const X64Instruction& inst, EncodeCtx& ctx)
{
    // [Intel SDM Vol. 2B] Scalar SSE2 moves: F3/F2 [REX] 0F 10 (load/reg) or 11 (store).
    ctx.out.push_back(static_cast<uint8_t>(inst.mnemonic == X64Mnemonic::Movss ? 0xF3u : 0xF2u));
    if ((inst.dst.kind == X64OperandKind::XmmRegister) && (inst.src.kind == X64OperandKind::XmmRegister)) {
        emitRex(ctx.out, RexFlags { false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg), false });
        ctx.out.insert(ctx.out.end(), { 0x0Fu, 0x10u });
        ctx.out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
    } else if ((inst.dst.kind == X64OperandKind::XmmRegister) && (inst.src.kind == X64OperandKind::Memory)) {
        emitRex(ctx.out, RexFlags { false, isXmmExt(inst.dst.xmmReg), false, isExt(inst.src.reg), false });
        ctx.out.insert(ctx.out.end(), { 0x0Fu, 0x10u });
        emitMemModRM(ctx.out, xmmCode(inst.dst.xmmReg), inst.src.reg, inst.src.imm);
    } else if ((inst.dst.kind == X64OperandKind::Memory) && (inst.src.kind == X64OperandKind::XmmRegister)) {
        emitRex(ctx.out, RexFlags { false, isXmmExt(inst.src.xmmReg), false, isExt(inst.dst.reg), false });
        ctx.out.insert(ctx.out.end(), { 0x0Fu, 0x11u });
        emitMemModRM(ctx.out, xmmCode(inst.src.xmmReg), inst.dst.reg, inst.dst.imm);
    } else {
        ctx.diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Unsupported scalar SSE move operand form");
    }
}

/**
 * @brief Return prefix and opcode for scalar SSE2 arithmetic instructions.
 * @param mnem Instruction mnemonic.
 * @param outPrefix Receives 0xF3 (single) or 0xF2 (double).
 * @param outOp Receives 0x58/0x5C/0x59/0x5E.
 * @return True if mnem is a scalar SSE2 arithmetic instruction.
 */
bool lookupSseArith(X64Mnemonic mnem, uint8_t& outPrefix, uint8_t& outOp)
{
    struct Entry {
        X64Mnemonic m;
        uint8_t pfx;
        uint8_t op;
    };
    static const std::array<Entry, 8> kTable = { {
        { X64Mnemonic::Addss, 0xF3u, 0x58u },
        { X64Mnemonic::Subss, 0xF3u, 0x5Cu },
        { X64Mnemonic::Mulss, 0xF3u, 0x59u },
        { X64Mnemonic::Divss, 0xF3u, 0x5Eu },
        { X64Mnemonic::Addsd, 0xF2u, 0x58u },
        { X64Mnemonic::Subsd, 0xF2u, 0x5Cu },
        { X64Mnemonic::Mulsd, 0xF2u, 0x59u },
        { X64Mnemonic::Divsd, 0xF2u, 0x5Eu },
    } };
    for (const Entry& e : kTable) {
        if (e.m == mnem) {
            outPrefix = e.pfx;
            outOp     = e.op;
            return true;
        }
    }
    return false;
}

} // namespace

bool tryEmitFixedInst(X64Mnemonic mnem, std::vector<uint8_t>& out)
{
    for (const FixedEncoding& entry : kFixedEncodings) {
        if (entry.mnemonic == mnem) {
            for (uint8_t i = 0u; i < entry.len; ++i) {
                out.push_back(entry.bytes[i]);
            }
            return true;
        }
    }
    return false;
}

void encodeMov(const X64Instruction& inst, EncodeCtx& ctx)
{
    const bool is64 = (inst.width == X64Width::Bits64);
    if ((inst.dst.kind == X64OperandKind::Register) && (inst.src.kind == X64OperandKind::Register)) {
        emitRex(ctx.out, RexFlags { is64, isExt(inst.src.reg), false, isExt(inst.dst.reg), false });
        ctx.out.push_back(0x89u);
        ctx.out.push_back(makeModRM(3, regCode(inst.src.reg), regCode(inst.dst.reg)));
        return;
    }
    if ((inst.dst.kind == X64OperandKind::Register) && (inst.src.kind == X64OperandKind::Immediate)) {
        encodeMovImm(inst, is64, ctx.out);
        return;
    }
    if ((inst.dst.kind == X64OperandKind::Register) && (inst.src.kind == X64OperandKind::Memory)) {
        encodeMovMem(inst, inst.dst, inst.src, false, ctx.out);
        return;
    }
    if ((inst.dst.kind == X64OperandKind::Memory) && (inst.src.kind == X64OperandKind::Register)) {
        encodeMovMem(inst, inst.src, inst.dst, true, ctx.out);
        return;
    }
    ctx.diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
        "Unsupported Mov operand form");
}

bool tryEmitAlu(const X64Instruction& inst, std::vector<uint8_t>& out)
{
    static const std::array<AluSpec, 6> kAluTable = { {
        { X64Mnemonic::Add, 0x01u, 0u },
        { X64Mnemonic::Sub, 0x29u, 5u },
        { X64Mnemonic::And, 0x21u, 4u },
        { X64Mnemonic::Or, 0x09u, 1u },
        { X64Mnemonic::Xor, 0x31u, 6u },
        { X64Mnemonic::Cmp, 0x39u, 7u },
    } };
    const AluSpec* spec                           = nullptr;
    for (const AluSpec& entry : kAluTable) {
        if (entry.mnemonic == inst.mnemonic) {
            spec = &entry;
            break;
        }
    }
    if (spec == nullptr) {
        return false;
    }
    const bool is64 = (inst.width == X64Width::Bits64);
    if (inst.src.kind == X64OperandKind::Register) {
        emitRex(out, RexFlags { is64, isExt(inst.src.reg), false, isExt(inst.dst.reg), false });
        out.push_back(spec->regOpcode);
        out.push_back(makeModRM(3, regCode(inst.src.reg), regCode(inst.dst.reg)));
        return true;
    }
    emitRex(out, RexFlags { is64, false, false, isExt(inst.dst.reg), false });
    if ((inst.src.imm >= -128) && (inst.src.imm <= 127)) {
        out.push_back(0x83u);
        out.push_back(makeModRM(3, spec->immSlash, regCode(inst.dst.reg)));
        out.push_back(static_cast<uint8_t>(static_cast<int8_t>(inst.src.imm)));
    } else {
        out.push_back(0x81u);
        out.push_back(makeModRM(3, spec->immSlash, regCode(inst.dst.reg)));
        appendLE<int32_t>(out, static_cast<int32_t>(inst.src.imm));
    }
    return true;
}

bool tryEmitGprMisc(const X64Instruction& inst, std::vector<uint8_t>& out)
{
    static const std::array<SlashRegSpec, 7> kSlashTable = { {
        { X64Mnemonic::Idiv, 0xF7u, 7u },
        { X64Mnemonic::Div, 0xF7u, 6u },
        { X64Mnemonic::Not, 0xF7u, 2u },
        { X64Mnemonic::Neg, 0xF7u, 3u },
        { X64Mnemonic::ShlCl, 0xD3u, 4u },
        { X64Mnemonic::SarCl, 0xD3u, 7u },
        { X64Mnemonic::ShrCl, 0xD3u, 5u },
    } };
    const bool is64                                      = (inst.width == X64Width::Bits64);
    for (const SlashRegSpec& entry : kSlashTable) {
        if (entry.mnemonic == inst.mnemonic) {
            emitRex(out, RexFlags { is64, false, false, isExt(inst.dst.reg), false });
            out.push_back(entry.opcode);
            out.push_back(makeModRM(3, entry.slash, regCode(inst.dst.reg)));
            return true;
        }
    }
    if ((inst.mnemonic == X64Mnemonic::Push) || (inst.mnemonic == X64Mnemonic::Pop)) {
        const uint8_t baseOp
            = (inst.mnemonic == X64Mnemonic::Push) ? static_cast<uint8_t>(0x50u) : static_cast<uint8_t>(0x58u);
        emitRex(out, RexFlags { false, false, false, isExt(inst.dst.reg), false });
        out.push_back(static_cast<uint8_t>(baseOp + regCode(inst.dst.reg)));
        return true;
    }
    if ((inst.mnemonic == X64Mnemonic::CallReg) || (inst.mnemonic == X64Mnemonic::JmpReg)) {
        const uint8_t slash
            = (inst.mnemonic == X64Mnemonic::CallReg) ? static_cast<uint8_t>(2u) : static_cast<uint8_t>(4u);
        emitRex(out, RexFlags { false, false, false, isExt(inst.dst.reg), false });
        out.push_back(0xFFu);
        out.push_back(makeModRM(3, slash, regCode(inst.dst.reg)));
        return true;
    }
    return false;
}

bool tryEmitExtAndCmp(const X64Instruction& inst, std::vector<uint8_t>& out)
{
    const bool is64 = (inst.width == X64Width::Bits64);
    if (inst.mnemonic == X64Mnemonic::Imul) {
        emitRex(out, RexFlags { is64, isExt(inst.dst.reg), false, isExt(inst.src.reg), false });
        out.insert(out.end(), { 0x0Fu, 0xAFu, makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)) });
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::Test) {
        emitRex(out, RexFlags { is64, isExt(inst.src.reg), false, isExt(inst.dst.reg), false });
        out.insert(out.end(), { 0x85u, makeModRM(3, regCode(inst.src.reg), regCode(inst.dst.reg)) });
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::Setcc) {
        emitRex(out, RexFlags { false, false, false, isExt(inst.dst.reg), needsByteRex(inst.dst.reg) });
        out.insert(out.end(), { 0x0Fu, static_cast<uint8_t>(0x90u + condCode(inst.condition)) });
        out.push_back(makeModRM(3, 0, regCode(inst.dst.reg)));
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::Movsxd) {
        emitRex(out, RexFlags { true, isExt(inst.dst.reg), false, isExt(inst.src.reg), false });
        out.insert(out.end(), { 0x63u, makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)) });
        return true;
    }
    uint8_t extOp = 0u;
    if (inst.mnemonic == X64Mnemonic::Movzx8To64) {
        extOp = 0xB6u;
    } else if (inst.mnemonic == X64Mnemonic::Movzx16To64) {
        extOp = 0xB7u;
    } else if (inst.mnemonic == X64Mnemonic::Movsx8To64) {
        extOp = 0xBEu;
    } else if (inst.mnemonic == X64Mnemonic::Movsx16To64) {
        extOp = 0xBFu;
    } else {
        return false;
    }
    emitRex(out, RexFlags { true, isExt(inst.dst.reg), false, isExt(inst.src.reg), false });
    out.insert(out.end(), { 0x0Fu, extOp, makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)) });
    return true;
}

bool tryEmitSymbolAndBranch(const X64Instruction& inst, EncodeCtx& ctx)
{
    if (inst.mnemonic == X64Mnemonic::Label) {
        ctx.lblMap[inst.dst.symbol] = ctx.out.size();
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::Lea) {
        emitRex(ctx.out, RexFlags { true, isExt(inst.dst.reg), false, isExt(inst.src.reg), false });
        ctx.out.push_back(0x8Du);
        emitMemModRM(ctx.out, regCode(inst.dst.reg), inst.src.reg, inst.src.imm);
        return true;
    }
    if ((inst.mnemonic == X64Mnemonic::LeaRip) || (inst.mnemonic == X64Mnemonic::LeaLabelRip)) {
        emitRipLea(inst, ctx);
        return true;
    }
    if ((inst.mnemonic == X64Mnemonic::Jmp) || (inst.mnemonic == X64Mnemonic::Call)) {
        const bool isJmp = (inst.mnemonic == X64Mnemonic::Jmp);
        ctx.out.push_back(static_cast<uint8_t>(isJmp ? 0xE9u : 0xE8u));
        const RelocationKind rk = isJmp ? RelocationKind::None : inst.relocKind;
        ctx.fixupList.push_back(PendingFixup { ctx.out.size(), inst.dst.symbol, isJmp, rk });
        appendLE<int32_t>(ctx.out, 0);
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::Jcc) {
        ctx.out.insert(ctx.out.end(), { 0x0Fu, static_cast<uint8_t>(0x80u + condCode(inst.condition)) });
        ctx.fixupList.push_back(PendingFixup { ctx.out.size(), inst.dst.symbol, true, RelocationKind::None });
        appendLE<int32_t>(ctx.out, 0);
        return true;
    }
    return false;
}

bool tryEmitSysAndX87Mem(const X64Instruction& inst, std::vector<uint8_t>& out)
{
    if ((inst.mnemonic == X64Mnemonic::MovFromCr) || (inst.mnemonic == X64Mnemonic::MovToCr)) {
        const bool fromCr   = (inst.mnemonic == X64Mnemonic::MovFromCr);
        const X64Register r = fromCr ? inst.dst.reg : inst.src.reg;
        emitRex(out, RexFlags { false, inst.crIndex >= 8u, false, isExt(r), false });
        out.insert(out.end(), { 0x0Fu, static_cast<uint8_t>(fromCr ? 0x20u : 0x22u) });
        out.push_back(makeModRM(3, static_cast<uint8_t>(inst.crIndex & 7u), regCode(r)));
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::Fld64) {
        out.insert(out.end(), { 0xDDu, static_cast<uint8_t>(inst.dst.reg == X64Register::RCX ? 0x01u : 0x00u) });
        return true;
    }
    struct MemSlashEntry {
        X64Mnemonic m;
        uint8_t op;
        uint8_t slash;
    };
    static const std::array<MemSlashEntry, 8> kTable = { {
        { X64Mnemonic::Sgdt, 0x01u, 0u },
        { X64Mnemonic::Sidt, 0x01u, 1u },
        { X64Mnemonic::Lgdt, 0x01u, 2u },
        { X64Mnemonic::Lidt, 0x01u, 3u },
        { X64Mnemonic::Fld80, 0xDBu, 5u },
        { X64Mnemonic::Fstp80, 0xDBu, 7u },
        { X64Mnemonic::Fild64, 0xDFu, 5u },
        { X64Mnemonic::Fistp64, 0xDFu, 7u },
    } };
    for (const MemSlashEntry& e : kTable) {
        if (e.m == inst.mnemonic) {
            emitRex(out, RexFlags { false, false, false, isExt(inst.dst.reg), false });
            if (e.op == 0x01u) {
                out.push_back(0x0Fu);
            }
            out.push_back(e.op);
            emitMemModRM(out, e.slash, inst.dst.reg, inst.dst.imm);
            return true;
        }
    }
    return false;
}

static void emitSegDispLoad(uint8_t segPfx, X64Register dst, int32_t disp, std::vector<uint8_t>& out)
{
    // [Intel SDM Vol. 2A §2.1.5] FS (0x64) or GS (0x65) segment override + REX.W MOV r64, disp32.
    // @satisfies REQ-SDM-2.2-04-L01
    out.push_back(segPfx);
    emitRex(out, RexFlags { true, isExt(dst), false, false, false });
    out.insert(out.end(), { 0x8Bu, makeModRM(0u, regCode(dst), 4u), 0x25u });
    appendLE<int32_t>(out, disp);
}

bool tryEmitAtomicAndTls(const X64Instruction& inst, EncodeCtx& ctx)
{
    if (inst.mnemonic == X64Mnemonic::LockCmpxchg16b) {
        // [Intel SDM Vol. 2A] LOCK CMPXCHG16B m128: F0 REX.W 0F C7 /1.
        ctx.out.push_back(0xF0u);
        emitRex(ctx.out, RexFlags { true, false, false, isExt(inst.dst.reg), false });
        ctx.out.insert(ctx.out.end(), { 0x0Fu, 0xC7u });
        emitMemModRM(ctx.out, 1u, inst.dst.reg, inst.dst.imm);
        return true;
    }
    if ((inst.mnemonic == X64Mnemonic::LockCmpxchg) || (inst.mnemonic == X64Mnemonic::LockXadd)
        || (inst.mnemonic == X64Mnemonic::Xchg)) {
        emitLockOrXchg(inst, ctx.out);
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::MovFsBase) {
        emitSegDispLoad(0x64u, inst.dst.reg, 0, ctx.out);
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::MovFromFsDisp) {
        emitSegDispLoad(0x64u, inst.dst.reg, static_cast<int32_t>(inst.src.imm), ctx.out);
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::MovFromGsDisp) {
        emitSegDispLoad(0x65u, inst.dst.reg, static_cast<int32_t>(inst.src.imm), ctx.out);
        return true;
    }
    if (inst.mnemonic == X64Mnemonic::AddTpoff32) {
        emitRex(ctx.out, RexFlags { true, isExt(inst.dst.reg), false, isExt(inst.dst.reg), false });
        ctx.out.insert(ctx.out.end(), { 0x8Du, makeModRM(2u, regCode(inst.dst.reg), regCode(inst.dst.reg)) });
        if (regCode(inst.dst.reg) == 4u) {
            ctx.out.push_back(0x24u);
        }
        ctx.fixupList.push_back(PendingFixup { ctx.out.size(), inst.src.symbol, false, RelocationKind::Tpoff32 });
        appendLE<int32_t>(ctx.out, 0);
        return true;
    }
    return false;
}

bool tryEmitSseMov(const X64Instruction& inst, EncodeCtx& ctx)
{
    if ((inst.mnemonic == X64Mnemonic::Movss) || (inst.mnemonic == X64Mnemonic::Movsd)) {
        emitMovScalarSse(inst, ctx);
        return true;
    }
    if ((inst.mnemonic != X64Mnemonic::MovqXmmGpr) && (inst.mnemonic != X64Mnemonic::MovdXmmGpr)) {
        return false;
    }
    const bool w64 = (inst.mnemonic == X64Mnemonic::MovqXmmGpr);
    ctx.out.push_back(0x66u);
    if ((inst.dst.kind == X64OperandKind::XmmRegister) && (inst.src.kind == X64OperandKind::Register)) {
        emitRex(ctx.out, RexFlags { w64, isXmmExt(inst.dst.xmmReg), false, isExt(inst.src.reg), false });
        ctx.out.insert(ctx.out.end(), { 0x0Fu, 0x6Eu });
        ctx.out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), regCode(inst.src.reg)));
    } else if ((inst.dst.kind == X64OperandKind::Register) && (inst.src.kind == X64OperandKind::XmmRegister)) {
        emitRex(ctx.out, RexFlags { w64, isXmmExt(inst.src.xmmReg), false, isExt(inst.dst.reg), false });
        ctx.out.insert(ctx.out.end(), { 0x0Fu, 0x7Eu });
        ctx.out.push_back(makeModRM(3, xmmCode(inst.src.xmmReg), regCode(inst.dst.reg)));
    }
    // No action required for remaining cases.
    return true;
}

bool tryEmitSseOps(const X64Instruction& inst, std::vector<uint8_t>& out)
{
    uint8_t pfx = 0u;
    uint8_t op  = 0u;
    if (lookupSseArith(inst.mnemonic, pfx, op)) {
        out.push_back(pfx);
        emitRex(out, RexFlags { false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg), false });
        out.insert(out.end(), { 0x0Fu, op, makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)) });
        return true;
    }
    struct XmmPairEntry {
        X64Mnemonic m;
        uint8_t pfx;
        uint8_t op;
    };
    static const std::array<XmmPairEntry, 6> kXmmPairs = { {
        { X64Mnemonic::Xorps, 0x00u, 0x57u },
        { X64Mnemonic::Xorpd, 0x66u, 0x57u },
        { X64Mnemonic::Ucomiss, 0x00u, 0x2Eu },
        { X64Mnemonic::Ucomisd, 0x66u, 0x2Eu },
        { X64Mnemonic::Cvtss2sd, 0xF3u, 0x5Au },
        { X64Mnemonic::Cvtsd2ss, 0xF2u, 0x5Au },
    } };
    for (const XmmPairEntry& e : kXmmPairs) {
        if (e.m == inst.mnemonic) {
            if (e.pfx != 0u) {
                out.push_back(e.pfx);
            }
            emitRex(out, RexFlags { false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg), false });
            out.insert(out.end(), { 0x0Fu, e.op, makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)) });
            return true;
        }
    }
    const bool is64 = (inst.width == X64Width::Bits64);
    if ((inst.mnemonic == X64Mnemonic::Cvtsi2ss) || (inst.mnemonic == X64Mnemonic::Cvtsi2sd)) {
        out.push_back(static_cast<uint8_t>(inst.mnemonic == X64Mnemonic::Cvtsi2ss ? 0xF3u : 0xF2u));
        emitRex(out, RexFlags { is64, isXmmExt(inst.dst.xmmReg), false, isExt(inst.src.reg), false });
        out.insert(out.end(), { 0x0Fu, 0x2Au, makeModRM(3, xmmCode(inst.dst.xmmReg), regCode(inst.src.reg)) });
        return true;
    }
    if ((inst.mnemonic == X64Mnemonic::Cvttss2si) || (inst.mnemonic == X64Mnemonic::Cvttsd2si)) {
        out.push_back(static_cast<uint8_t>(inst.mnemonic == X64Mnemonic::Cvttss2si ? 0xF3u : 0xF2u));
        emitRex(out, RexFlags { is64, isExt(inst.dst.reg), false, isXmmExt(inst.src.xmmReg), false });
        out.insert(out.end(), { 0x0Fu, 0x2Cu, makeModRM(3, regCode(inst.dst.reg), xmmCode(inst.src.xmmReg)) });
        return true;
    }
    return false;
}

} // namespace compiler::x64
/// @endcond
