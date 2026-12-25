/**
 * @file X64EncoderInternal.hpp
 * @brief Internal encoding state and low-level byte emission helpers for X64Encoder.
 */
#pragma once

/// @cond INTERNAL

#include "compiler/x64/X64Encoder.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace compiler::x64 {

/**
 * @brief Flags controlling emission of an x86-64 REX prefix byte.
 */
struct RexFlags {
    bool w { false }; ///< 64-bit operand size flag.
    bool r { false }; ///< Extension of ModR/M reg field.
    bool x { false }; ///< Extension of SIB index field.
    bool b { false }; ///< Extension of ModR/M r/m or opcode reg field.
    bool forceEmit { false }; ///< Emit REX 0x40 even when all flags are zero.
};

/**
 * @brief Recorded branch or call patch awaiting offset resolution.
 */
struct PendingFixup {
    size_t rel32Offset; ///< Byte offset of the 4-byte displacement inside textBytes.
    std::string target; ///< Local label or ELF symbol name.
    bool isLocalLabel; ///< True for local Jmp/Jcc labels, false for Call symbols.
    RelocationKind relocKind; ///< Relocation kind if target remains external.
};

/**
 * @brief Encoding state for a single function or module text stream.
 */
struct EncodeCtx {
    std::vector<uint8_t>& out;
    std::unordered_map<std::string, uint64_t>& lblMap;
    std::vector<PendingFixup>& fixupList;
    compiler::diag::DiagnosticsEngine& diag;
};

/**
 * @brief Append an integer value in little-endian byte order.
 * @tparam T Unsigned or signed fixed-width integer type.
 * @param out Destination byte buffer.
 * @param val Value to serialise.
 */
template <typename T> inline void appendLE(std::vector<uint8_t>& out, T val)
{
    for (size_t idx = 0; idx < sizeof(T); ++idx) {
        out.push_back(static_cast<uint8_t>((static_cast<uint64_t>(val) >> (idx * 8u)) & 0xFFu));
    }
}

/**
 * @brief Patch a signed 32-bit little-endian displacement at offset.
 * @param out Target byte buffer.
 * @param offset Byte index in out.
 * @param value Signed 32-bit value to write.
 */
inline void patchLE32(std::vector<uint8_t>& out, size_t offset, int32_t value)
{
    const uint32_t bits = static_cast<uint32_t>(value);
    out[offset + 0]     = static_cast<uint8_t>(bits & 0xFFu);
    out[offset + 1]     = static_cast<uint8_t>((bits >> 8u) & 0xFFu);
    out[offset + 2]     = static_cast<uint8_t>((bits >> 16u) & 0xFFu);
    out[offset + 3]     = static_cast<uint8_t>((bits >> 24u) & 0xFFu);
}

/**
 * @brief Return the low 3-bit hardware register code.
 * @param reg Target X64Register.
 * @return Value in 0..7.
 */
inline uint8_t regCode(X64Register reg)
{
    return static_cast<uint8_t>(static_cast<uint8_t>(reg) & 0x07u);
}

/**
 * @brief Check if a register requires REX extension bit (R8..R15).
 * @param reg Target X64Register.
 * @return True for R8 through R15.
 */
inline bool isExt(X64Register reg)
{
    return static_cast<uint8_t>(reg) >= 8u;
}

/**
 * @brief Return the low 3-bit hardware XMM register code.
 * @param reg Target X64XmmReg.
 * @return Value in 0..7.
 */
inline uint8_t xmmCode(X64XmmReg reg)
{
    return static_cast<uint8_t>(static_cast<uint8_t>(reg) & 0x07u);
}

/**
 * @brief Check if an XMM register requires REX extension bit (XMM8..XMM15).
 * @param reg Target X64XmmReg.
 * @return True for XMM8 through XMM15.
 */
inline bool isXmmExt(X64XmmReg reg)
{
    return static_cast<uint8_t>(reg) >= 8u;
}

/**
 * @brief Check if an 8-bit register operand needs a REX byte to select SPL/BPL/SIL/DIL.
 * @param reg Target X64Register.
 * @return True for RSP, RBP, RSI, and RDI.
 */
inline bool needsByteRex(X64Register reg)
{
    const uint8_t code = static_cast<uint8_t>(reg);
    return (code >= 4u) && (code <= 7u);
}

/**
 * @brief Emit an x86-64 REX prefix byte when any flag bit is active or forced.
 * @param out Destination byte buffer.
 * @param flags REX flag bundle.
 */
inline void emitRex(std::vector<uint8_t>& out, const RexFlags& flags)
{
    // [Intel SDM Vol. 2A §2.2.1] REX prefix encoding: 0100 W R X B.
    if (!flags.w && !flags.r && !flags.x && !flags.b && !flags.forceEmit) {
        return;
    }
    uint8_t byte = 0x40u;
    if (flags.w) {
        byte |= 0x08u;
    }
    if (flags.r) {
        byte |= 0x04u;
    }
    if (flags.x) {
        byte |= 0x02u;
    }
    if (flags.b) {
        byte |= 0x01u;
    }
    out.push_back(byte);
}

/**
 * @brief Construct an x86-64 ModR/M byte.
 * @param mod Addressing mode bits (0..3).
 * @param reg Register or opcode extension bits (0..7).
 * @param rm Register/memory operand bits (0..7).
 * @return Encoded ModR/M byte.
 */
inline uint8_t makeModRM(uint8_t mod, uint8_t reg, uint8_t rm)
{
    return static_cast<uint8_t>(((mod & 3u) << 6u) | ((reg & 7u) << 3u) | (rm & 7u));
}

/**
 * @brief Emit ModR/M, optional SIB, and displacement for a [base + disp] operand.
 * @param out Destination byte buffer.
 * @param regField 3-bit reg or opcode extension field.
 * @param base Base register.
 * @param disp Signed displacement in bytes.
 */
void emitMemModRM(std::vector<uint8_t>& out, uint8_t regField, X64Register base, int64_t disp);

/**
 * @brief Return the 4-bit condition nibble for Jcc (0x80+cc) and Setcc (0x90+cc).
 * @param cond Condition code.
 * @return x86-64 condition code nibble.
 */
uint8_t condCode(X64Condition cond);

/**
 * @brief Emit fixed byte sequences for operandless x86-64 instructions.
 * @param mnem Instruction mnemonic.
 * @param out Destination byte buffer.
 * @return True if mnem matched a fixed encoding entry.
 */
bool tryEmitFixedInst(X64Mnemonic mnem, std::vector<uint8_t>& out);

/**
 * @brief Encode a GPR MOV instruction across all supported operand forms.
 * @param inst MIR instruction.
 * @param ctx Encoding context.
 */
void encodeMov(const X64Instruction& inst, EncodeCtx& ctx);

/**
 * @brief Encode ADD, SUB, AND, OR, XOR, and CMP instructions.
 * @param inst MIR instruction.
 * @param out Destination byte buffer.
 * @return True if inst was handled as an ALU instruction.
 */
bool tryEmitAlu(const X64Instruction& inst, std::vector<uint8_t>& out);

/**
 * @brief Encode single-operand F7/D3, stack, and indirect branch instructions.
 * @param inst MIR instruction.
 * @param out Destination byte buffer.
 * @return True if inst was handled.
 */
bool tryEmitGprMisc(const X64Instruction& inst, std::vector<uint8_t>& out);

/**
 * @brief Encode Imul, Test, Setcc, and register sign/zero-extension instructions.
 * @param inst MIR instruction.
 * @param out Destination byte buffer.
 * @return True if inst was handled.
 */
bool tryEmitExtAndCmp(const X64Instruction& inst, std::vector<uint8_t>& out);

/**
 * @brief Encode labels, RIP-relative LEAs, Jmp, Jcc, and Call instructions.
 * @param inst MIR instruction.
 * @param ctx Encoding context.
 * @return True if inst was handled.
 */
bool tryEmitSymbolAndBranch(const X64Instruction& inst, EncodeCtx& ctx);

/**
 * @brief Encode control-register moves, descriptor-table ops, and x87 memory ops.
 * @param inst MIR instruction.
 * @param out Destination byte buffer.
 * @return True if inst was handled.
 */
bool tryEmitSysAndX87Mem(const X64Instruction& inst, std::vector<uint8_t>& out);

/**
 * @brief Encode LOCK atomic, XCHG, and TLS FS/TPOFF32 instructions.
 * @param inst MIR instruction.
 * @param ctx Encoding context.
 * @return True if inst was handled.
 */
bool tryEmitAtomicAndTls(const X64Instruction& inst, EncodeCtx& ctx);

/**
 * @brief Encode scalar SSE2 move instructions (Movss, Movsd, MovqXmmGpr, MovdXmmGpr).
 * @param inst MIR instruction.
 * @param ctx Encoding context.
 * @return True if inst was handled.
 */
bool tryEmitSseMov(const X64Instruction& inst, EncodeCtx& ctx);

/**
 * @brief Encode scalar SSE2 arithmetic, logical, compare, and conversion instructions.
 * @param inst MIR instruction.
 * @param out Destination byte buffer.
 * @return True if inst was handled.
 */
bool tryEmitSseOps(const X64Instruction& inst, std::vector<uint8_t>& out);

} // namespace compiler::x64

/// @endcond
