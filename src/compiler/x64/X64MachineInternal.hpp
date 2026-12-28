/**
 * @file X64MachineInternal.hpp
 * @brief Internal lowering state, SysV ABI descriptors, and shared helpers for X64Machine.
 */
#pragma once

/// @cond INTERNAL

#include "compiler/x64/X64Machine.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler::x64 {

/**
 * @brief Assigned SysV AMD64 register or stack location for one parameter or call argument.
 */
struct SysVAssignedLoc {
    bool isAggregate { false };
    bool onStack { false };
    uint64_t sizeBytes { 8 };
    uint32_t stackByteOffset { 0 };
    uint8_t eightbyteCount { 1 };
    compiler::hir::SysVArgClass ebClass[2] { compiler::hir::SysVArgClass::Integer,
        compiler::hir::SysVArgClass::NoClass };
    int regIdx[2] { -1, -1 };
};

/**
 * @brief Input bundle for SysV AMD64 location computation.
 */
struct SysVLocInput {
    const std::vector<compiler::hir::SysVParamABI>& abis;
    const std::vector<compiler::parse::TypeKind>& fallbackTypes;
    size_t argCount { 0 };
};

/**
 * @brief Output bundle for SysV AMD64 location computation.
 */
struct SysVLocResult {
    std::vector<SysVAssignedLoc> locs;
    size_t intUsed { 0 };
    size_t fpUsed { 0 };
    uint32_t totalStackBytes { 0 };
};

/**
 * @brief Shared lowering state for one SSA function.
 */
struct LowerCtx {
    const compiler::target::TargetInfo& target;
    const std::unordered_set<std::string>& weakUndefSet;
    const std::unordered_set<std::string>& hiddenOrLocalSet;
    const compiler::ssa::SSAFunction& ssaFn;
    X64Function& x64Fn;
    const std::unordered_map<uint32_t, X64Register>& regMap;
    const std::vector<X64Register>& savedRegs;
    std::unordered_map<uint32_t, int32_t> valueOffsets;
    std::vector<int32_t> calleeSaveOffsets;
    int32_t rsaRbpOffset { 0 };
    int32_t ehSelectorOff { 0 };
    size_t internalLabelSeq { 0 };
    size_t fixedIntRegs { 0 };
    size_t fixedFpRegs { 0 };
    uint32_t fixedStackBytes { 0 };
    std::vector<SysVAssignedLoc> paramLocs;
    bool emittedCanaryCheck { false };
};

/**
 * @brief Check if a TypeKind uses IEEE-754 floating-point representation.
 * @param kind Scalar TypeKind.
 * @return True for Float32 and Float64.
 */
inline bool isFloatKind(compiler::parse::TypeKind kind)
{
    return (kind == compiler::parse::TypeKind::Float32) || (kind == compiler::parse::TypeKind::Float64);
}

/**
 * @brief Return the SysV AMD64 SSE argument register for FP index 0..7.
 * @param index Zero-based floating-point parameter index.
 * @return X64XmmReg for the argument slot.
 */
inline X64XmmReg sysVFloatArgRegister(size_t index)
{
    static const std::array<X64XmmReg, 8> kRegs = { { X64XmmReg::XMM0, X64XmmReg::XMM1, X64XmmReg::XMM2,
        X64XmmReg::XMM3, X64XmmReg::XMM4, X64XmmReg::XMM5, X64XmmReg::XMM6, X64XmmReg::XMM7 } };
    return kRegs[index];
}

/**
 * @brief Return the SysV AMD64 integer argument register for parameter index 0..5.
 * @param index Zero-based parameter index.
 * @return X64Register for the argument slot.
 */
inline X64Register sysVArgRegister(size_t index)
{
    static constexpr std::array<X64Register, 6> kRegs
        = { X64Register::RDI, X64Register::RSI, X64Register::RDX, X64Register::RCX, X64Register::R8, X64Register::R9 };
    return kRegs[index];
}

/**
 * @brief Round a byte size up to an 8-byte alignment boundary.
 * @param bytes Unaligned size in bytes.
 * @return 8-byte aligned size.
 */
inline uint32_t align8(uint64_t bytes)
{
    const uint64_t clamped = bytes == 0u ? 8u : bytes;
    return static_cast<uint32_t>((clamped + 7u) & ~7u);
}

/**
 * @brief Round a byte size up to a multiple of 16 bytes.
 * @param bytes Unaligned frame size in bytes.
 * @return 16-byte aligned frame size.
 */
inline uint32_t align16(uint32_t bytes)
{
    return (bytes + 15u) & ~15u;
}

/**
 * @brief Map a byte size (1, 2, 4, or 8) to an X64Width value.
 * @param sizeBytes Scalar width in bytes.
 * @return Matching X64Width enumerator.
 */
inline X64Width widthFromBytes(uint64_t sizeBytes)
{
    switch (sizeBytes) {
    case 1:
        return X64Width::Bits8;
    case 2:
        return X64Width::Bits16;
    case 4:
        return X64Width::Bits32;
    default:
        return X64Width::Bits64;
    }
}

/**
 * @brief Build a unique local MIR basic block label for an SSA function and block.
 * @param fnSymbol Mangled or extern "C" function symbol.
 * @param blockId Basic block index.
 * @return Unique assembler label string.
 */
inline std::string blockLabel(const std::string& fnSymbol, uint32_t blockId)
{
    return ".L" + fnSymbol + "_bb" + std::to_string(blockId);
}

/**
 * @brief Compute SysV AMD64 register and stack assignments for an ordered parameter list.
 * @param in Ordered parameter ABI descriptors and fallback types.
 * @param out Receives assigned locations and register/stack usage totals.
 */
void computeSysVLocations(const SysVLocInput& in, SysVLocResult& out);

/**
 * @brief Colour spilled non-Alloca vregs into reusable 8-byte RBP-relative stack slots.
 * @param fn SSA function.
 * @param regMap Register-allocated vregs to skip.
 * @param valueOffsets Destination map of vreg to RBP offset.
 * @param allocatedBelowRbp Running frame size counter below RBP.
 */
void assignSpillSlots(const compiler::ssa::SSAFunction& fn, const std::unordered_map<uint32_t, X64Register>& regMap,
    std::unordered_map<uint32_t, int32_t>& valueOffsets, uint32_t& allocatedBelowRbp);

/**
 * @brief Append one X64Instruction to the function's MIR stream.
 * @param ctx Lowering context.
 * @param inst Instruction to append.
 */
void emitInst(LowerCtx& ctx, X64Instruction inst);

/**
 * @brief Emit a compact instruction with dst and src operands.
 * @param ctx Lowering context.
 * @param mnem Instruction mnemonic.
 * @param width Operand width.
 * @param dst Destination operand.
 * @param src Source operand.
 */
void emitOp(LowerCtx& ctx, X64Mnemonic mnem, X64Width width, X64Operand dst, X64Operand src);

/**
 * @brief Return the register or stack-slot operand holding SSA value id.
 * @param ctx Lowering context.
 * @param id SSA value ID.
 * @return Register or RBP-relative memory operand.
 */
X64Operand loadValue(LowerCtx& ctx, uint32_t id);

/**
 * @brief Store srcReg into the register or stack slot assigned to SSA value id.
 * @param ctx Lowering context.
 * @param id Destination SSA value ID.
 * @param srcReg Source GPR register.
 */
void storeValue(LowerCtx& ctx, uint32_t id, X64Register srcReg);

/**
 * @brief Sign- or zero-extend reg from sizeBytes to 64 bits.
 * @param ctx Lowering context.
 * @param reg Target GPR register.
 * @param sizeBytes Original scalar width in bytes.
 * @param isUnsigned True for zero extension, false for sign extension.
 */
void emitExtendTo64(LowerCtx& ctx, X64Register reg, uint64_t sizeBytes, bool isUnsigned);

/**
 * @brief Lower an SSA Param instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerParam(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower Load, Store, and AddrOf instructions.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 * @return True if inst was handled.
 */
bool lowerMemoryOp(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower GlobalAddr, LoadMem, and StoreMem instructions.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 * @return True if inst was handled.
 */
bool lowerAddrAndIndirectMem(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower an SSA Cast instruction.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerCast(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower an SSA Unary instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerUnary(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower an SSA Binary instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerBinary(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower an SSA Call or CallIndirect instruction.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 */
void lowerCall(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower Itanium ABI dynamic_cast inheritance-chain walk.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA DynCast instruction.
 */
void lowerDynCast(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower LandingPad, EhSelector, Resume, and VaStart instructions.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 * @return True if inst was handled.
 */
bool lowerEhAndVarargs(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower atomic fence, load, store, exchange, fetch-add, and CAS instructions.
 * @param ctx Lowering context.
 * @param bbId Enclosing basic block ID.
 * @param inst SSA instruction.
 * @return True if inst was handled.
 */
bool lowerAtomicOp(LowerCtx& ctx, uint32_t bbId, const compiler::ssa::SSAInstruction& inst);

/**
 * @brief Lower an SSA InlineAsm instruction.
 * @param ctx Lowering context.
 * @param inst SSA instruction.
 */
void lowerInlineAsm(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst);

} // namespace compiler::x64

/// @endcond
