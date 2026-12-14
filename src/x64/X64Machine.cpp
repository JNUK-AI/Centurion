/**
 * @file X64Machine.cpp
 * @brief x86-64 instruction selection and SysV AMD64 stack frame lowering.
 */
#include "compiler/x64/X64Machine.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <sstream>
#include <string>
#include <unordered_map>

namespace compiler {

namespace {

    /**
     * @brief Check if a TypeKind uses IEEE-754 floating-point representation.
     * @param kind Scalar TypeKind.
     * @return True for Float32 and Float64.
     */
    bool isFloatKind(TypeKind kind)
    {
        return kind == TypeKind::Float32 || kind == TypeKind::Float64;
    }

    /**
     * @brief Return the SysV AMD64 SSE argument register for FP index 0..7.
     * @param index Zero-based floating-point parameter index.
     * @return X64XmmReg for the argument slot.
     */
    X64XmmReg sysVFloatArgRegister(size_t index)
    {
        static constexpr std::array<X64XmmReg, 8> kRegs = {
            X64XmmReg::XMM0,
            X64XmmReg::XMM1,
            X64XmmReg::XMM2,
            X64XmmReg::XMM3,
            X64XmmReg::XMM4,
            X64XmmReg::XMM5,
            X64XmmReg::XMM6,
            X64XmmReg::XMM7
        };
        return kRegs[index];
    }

    /**
     * @brief Return the SysV AMD64 integer argument register for parameter index 0..5.
     * @param index Zero-based parameter index.
     * @return X64Register for the argument slot.
     */
    X64Register sysVArgRegister(size_t index)
    {
        static constexpr std::array<X64Register, 6> kRegs = {
            X64Register::RDI,
            X64Register::RSI,
            X64Register::RDX,
            X64Register::RCX,
            X64Register::R8,
            X64Register::R9
        };
        return kRegs[index];
    }

    /**
     * @brief Round a byte size up to an 8-byte alignment boundary.
     * @param bytes Unaligned size in bytes.
     * @return 8-byte aligned size.
     */
    uint32_t align8(uint64_t bytes)
    {
        const uint64_t clamped = bytes == 0 ? 8u : bytes;
        return static_cast<uint32_t>((clamped + 7u) & ~7u);
    }

    /**
     * @brief Round a byte size up to a multiple of 16 bytes.
     * @param bytes Unaligned frame size in bytes.
     * @return 16-byte aligned frame size.
     */
    uint32_t align16(uint32_t bytes)
    {
        return (bytes + 15u) & ~15u;
    }

    /**
     * @brief Map an HIR SectionKind value to an X64Section value.
     * @param sec Source SectionKind enumerator.
     * @return Matching X64Section enumerator.
     */
    X64Section toX64Section(SectionKind sec)
    {
        switch (sec) {
        case SectionKind::Text:
            return X64Section::Text;
        case SectionKind::Rodata:
            return X64Section::Rodata;
        case SectionKind::Data:
            return X64Section::Data;
        case SectionKind::Bss:
            return X64Section::Bss;
        }
        return X64Section::Rodata;
    }

    /**
     * @brief Map a byte size (1, 2, 4, or 8) to an X64Width value.
     * @param sizeBytes Scalar width in bytes.
     * @return Matching X64Width enumerator.
     */
    X64Width widthFromBytes(uint64_t sizeBytes)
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
     * @brief Map a BinaryOp comparison to its X64Condition code.
     * @param op Binary comparison operator.
     * @param isUnsigned True for unsigned comparison condition codes.
     * @return Matching X64Condition.
     */
    X64Condition comparisonToCondition(BinaryOp op, bool isUnsigned)
    {
        switch (op) {
        case BinaryOp::Eq:
            return X64Condition::Equal;
        case BinaryOp::Ne:
            return X64Condition::NotEqual;
        case BinaryOp::Lt:
            return isUnsigned ? X64Condition::Below : X64Condition::Less;
        case BinaryOp::Le:
            return isUnsigned ? X64Condition::BelowEqual : X64Condition::LessEqual;
        case BinaryOp::Gt:
            return isUnsigned ? X64Condition::Above : X64Condition::Greater;
        case BinaryOp::Ge:
            return isUnsigned ? X64Condition::AboveEqual : X64Condition::GreaterEqual;
        default:
            return X64Condition::Equal;
        }
    }

    /**
     * @brief Normalize an inline assembly template string to lowercase with collapsed spaces.
     * @param raw Raw inline assembly template string.
     * @return Lowercase trimmed template string.
     */
    std::string normalizeAsmText(const std::string& raw)
    {
        std::string out;
        out.reserve(raw.size());
        bool prevSpace = true;
        for (char c : raw) {
            if (c == '\t' || c == ' ' || c == '\r') {
                if (!prevSpace) {
                    out.push_back(' ');
                    prevSpace = true;
                }
            } else {
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
                prevSpace = (c == '\n' || c == ';');
            }
        }
        while (!out.empty() && out.back() == ' ') {
            out.pop_back();
        }
        return out;
    }

    /**
     * @brief Parse a control register number from a normalized inline assembly snippet.
     * @param text Lowercase assembly snippet.
     * @return Control register index (0, 2, 3, 4, or 8).
     */
    uint8_t parseCrIndex(const std::string& text)
    {
        const size_t pos = text.find("cr");
        if (pos != std::string::npos && pos + 2 < text.size()) {
            const char digit = text[pos + 2];
            if (digit >= '0' && digit <= '8') {
                return static_cast<uint8_t>(digit - '0');
            }
        }
        return 0;
    }

    /**
     * @brief Build a unique local MIR basic block label for an SSA function and block.
     * @param fnSymbol Mangled or extern "C" function symbol.
     * @param blockId Basic block index.
     * @return Unique assembler label string.
     */
    std::string blockLabel(const std::string& fnSymbol, uint32_t blockId)
    {
        return ".L" + fnSymbol + "_bb" + std::to_string(blockId);
    }

} // namespace

X64Operand X64Operand::makeReg(X64Register r)
{
    X64Operand op { };
    op.kind = X64OperandKind::Register;
    op.reg = r;
    return op;
}

X64Operand X64Operand::makeXmm(X64XmmReg r)
{
    X64Operand op { };
    op.kind = X64OperandKind::XmmRegister;
    op.xmmReg = r;
    return op;
}

X64Operand X64Operand::makeImm(int64_t value)
{
    X64Operand op { };
    op.kind = X64OperandKind::Immediate;
    op.imm = value;
    return op;
}

X64Operand X64Operand::makeMem(X64Register base, int32_t disp)
{
    X64Operand op { };
    op.kind = X64OperandKind::Memory;
    op.reg = base;
    op.imm = disp;
    return op;
}

X64Operand X64Operand::makeLabel(std::string name)
{
    X64Operand op { };
    op.kind = X64OperandKind::Label;
    op.symbol = std::move(name);
    return op;
}

X64Operand X64Operand::makeSymbol(std::string name)
{
    X64Operand op { };
    op.kind = X64OperandKind::Symbol;
    op.symbol = std::move(name);
    return op;
}

X64Operand X64Operand::makeRipSymbol(std::string name)
{
    X64Operand op { };
    op.kind = X64OperandKind::RipSymbol;
    op.symbol = std::move(name);
    return op;
}

X64Machine::X64Machine(const TargetInfo& target)
    : target_(target)
{
}

X64Module X64Machine::lower(const SSAModule& ssa) const
{
    X64Module mir;
    mir.relocationModel = target_.codeModel;
    mir.globals.reserve(ssa.globals.size());
    for (const SSAGlobal& g : ssa.globals) {
        mir.globals.push_back(X64Global {
            g.symbolName,
            toX64Section(g.section),
            g.sizeBytes,
            g.alignBytes,
            g.bytes,
            g.relocations });
    }

    for (const SSAFunction& ssaFn : ssa.functions) {
        X64Function x64Fn;
        x64Fn.symbolName = ssaFn.symbolName;
        x64Fn.hasBody = ssaFn.hasBody;
        x64Fn.usesRedZone = false;

        if (!ssaFn.hasBody) {
            mir.functions.push_back(std::move(x64Fn));
            continue;
        }

        // Assign RBP-relative stack slots to every Alloca and SSA value id.
        std::unordered_map<uint32_t, int32_t> valueOffsets;
        uint32_t allocatedBelowRbp = 0;

        for (const SSABasicBlock& bb : ssaFn.blocks) {
            for (const SSAInstruction& inst : bb.instructions) {
                if (inst.hasResult) {
                    const uint32_t slotBytes = (inst.opcode == SSAOpcode::Alloca && inst.sizeBytes > 8)
                        ? align8(inst.sizeBytes)
                        : 8u;
                    allocatedBelowRbp += slotBytes;
                    valueOffsets[inst.id] = -static_cast<int32_t>(allocatedBelowRbp);
                }
            }
        }

        x64Fn.frameSizeBytes = align16(allocatedBelowRbp);
        size_t internalLabelSeq = 0;

        auto emitInst = [&](X64Instruction inst) {
            x64Fn.instructions.push_back(std::move(inst));
        };

        auto emitExtendTo64 = [&](X64Register reg, uint64_t sizeBytes, bool isUnsigned) {
            if (sizeBytes == 1) {
                emitInst(X64Instruction {
                    isUnsigned ? X64Mnemonic::Movzx8To64 : X64Mnemonic::Movsx8To64,
                    X64Width::Bits64,
                    { },
                    X64Operand::makeReg(reg),
                    X64Operand::makeReg(reg),
                    RelocationKind::None });
            } else if (sizeBytes == 2) {
                emitInst(X64Instruction {
                    isUnsigned ? X64Mnemonic::Movzx16To64 : X64Mnemonic::Movsx16To64,
                    X64Width::Bits64,
                    { },
                    X64Operand::makeReg(reg),
                    X64Operand::makeReg(reg),
                    RelocationKind::None });
            } else if (sizeBytes == 4) {
                if (isUnsigned) {
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits32,
                        { },
                        X64Operand::makeReg(reg),
                        X64Operand::makeReg(reg),
                        RelocationKind::None });
                } else {
                    emitInst(X64Instruction {
                        X64Mnemonic::Movsxd,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(reg),
                        X64Operand::makeReg(reg),
                        RelocationKind::None });
                }
            }
        };

        auto emitEpilogueAndRet = [&]() {
            emitInst(X64Instruction {
                X64Mnemonic::Mov,
                X64Width::Bits64,
                { },
                X64Operand::makeReg(X64Register::RSP),
                X64Operand::makeReg(X64Register::RBP),
                RelocationKind::None });
            emitInst(X64Instruction {
                X64Mnemonic::Pop,
                X64Width::Bits64,
                { },
                X64Operand::makeReg(X64Register::RBP),
                { },
                RelocationKind::None });
            emitInst(X64Instruction {
                X64Mnemonic::Ret,
                X64Width::Bits64,
                { },
                { },
                { },
                RelocationKind::None });
        };

        // [SysV AMD64 ABI §3.2.2] Establish 16-byte aligned stack frame and never access below RSP.
        emitInst(X64Instruction {
            X64Mnemonic::Push,
            X64Width::Bits64,
            { },
            X64Operand::makeReg(X64Register::RBP),
            { },
            RelocationKind::None });
        emitInst(X64Instruction {
            X64Mnemonic::Mov,
            X64Width::Bits64,
            { },
            X64Operand::makeReg(X64Register::RBP),
            X64Operand::makeReg(X64Register::RSP),
            RelocationKind::None });
        if (x64Fn.frameSizeBytes > 0) {
            emitInst(X64Instruction {
                X64Mnemonic::Sub,
                X64Width::Bits64,
                { },
                X64Operand::makeReg(X64Register::RSP),
                X64Operand::makeImm(x64Fn.frameSizeBytes),
                RelocationKind::None });
        }

        // Precompute SysV ABI register/stack slot assignment for every function parameter.
        struct ParamSlotLoc {
            bool isFloat { false };
            int regIndex { -1 };
            int32_t callerStackIndex { -1 };
        };
        std::vector<ParamSlotLoc> paramLocs(ssaFn.paramTypes.size());
        {
            size_t intIdx = 0;
            size_t fpIdx = 0;
            int32_t stackIdx = 0;
            for (size_t i = 0; i < ssaFn.paramTypes.size(); ++i) {
                const bool fp = isFloatKind(ssaFn.paramTypes[i]);
                paramLocs[i].isFloat = fp;
                if (fp) {
                    if (fpIdx < 8u) {
                        paramLocs[i].regIndex = static_cast<int>(fpIdx++);
                    } else {
                        paramLocs[i].callerStackIndex = stackIdx++;
                    }
                } else {
                    if (intIdx < 6u) {
                        paramLocs[i].regIndex = static_cast<int>(intIdx++);
                    } else {
                        paramLocs[i].callerStackIndex = stackIdx++;
                    }
                }
            }
        }

        for (const SSABasicBlock& bb : ssaFn.blocks) {
            if (bb.id > 0) {
                emitInst(X64Instruction {
                    X64Mnemonic::Label,
                    X64Width::Bits64,
                    { },
                    X64Operand::makeLabel(blockLabel(ssaFn.symbolName, bb.id)),
                    { },
                    RelocationKind::None });
            }

            for (const SSAInstruction& inst : bb.instructions) {
                switch (inst.opcode) {
                case SSAOpcode::ConstInt: {
                    int64_t val = inst.immValue;
                    if (inst.type == TypeKind::Int32 && !inst.isUnsigned) {
                        val = static_cast<int64_t>(static_cast<int32_t>(val));
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeImm(val),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::ConstFloat: {
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeImm(inst.immValue),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Param: {
                    const size_t paramIdx = static_cast<size_t>(inst.immValue);
                    const ParamSlotLoc loc = paramIdx < paramLocs.size()
                        ? paramLocs[paramIdx]
                        : ParamSlotLoc { inst.isFloat, paramIdx < 6 ? static_cast<int>(paramIdx) : -1, paramIdx >= 6 ? static_cast<int32_t>(paramIdx - 6) : -1 };
                    if (loc.isFloat) {
                        const X64Mnemonic movFp = (inst.sizeBytes == 4) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        if (loc.regIndex >= 0) {
                            const X64XmmReg xmmArg = sysVFloatArgRegister(static_cast<size_t>(loc.regIndex));
                            emitInst(X64Instruction {
                                movFp,
                                widthFromBytes(inst.sizeBytes),
                                { },
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                                X64Operand::makeXmm(xmmArg),
                                RelocationKind::None });
                        } else {
                            const int32_t callerOffset = 16 + loc.callerStackIndex * 8;
                            emitInst(X64Instruction {
                                movFp,
                                widthFromBytes(inst.sizeBytes),
                                { },
                                X64Operand::makeXmm(X64XmmReg::XMM0),
                                X64Operand::makeMem(X64Register::RBP, callerOffset),
                                RelocationKind::None });
                            emitInst(X64Instruction {
                                movFp,
                                widthFromBytes(inst.sizeBytes),
                                { },
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                                X64Operand::makeXmm(X64XmmReg::XMM0),
                                RelocationKind::None });
                        }
                        break;
                    }
                    if (loc.regIndex >= 0) {
                        const X64Register argReg = sysVArgRegister(static_cast<size_t>(loc.regIndex));
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(argReg),
                            RelocationKind::None });
                    } else {
                        const int32_t callerOffset = 16 + loc.callerStackIndex * 8;
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeMem(X64Register::RBP, callerOffset),
                            RelocationKind::None });
                    }
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Alloca:
                    // Alloca reserves stack slot valueOffsets[inst.id] directly.
                    break;
                case SSAOpcode::Load: {
                    const int32_t slotOff = valueOffsets[inst.operands[0]];
                    if (inst.isFloat) {
                        const X64Mnemonic movFp = (inst.sizeBytes == 4) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        emitInst(X64Instruction {
                            movFp,
                            widthFromBytes(inst.sizeBytes),
                            { },
                            X64Operand::makeXmm(X64XmmReg::XMM0),
                            X64Operand::makeMem(X64Register::RBP, slotOff),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            movFp,
                            widthFromBytes(inst.sizeBytes),
                            { },
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                            X64Operand::makeXmm(X64XmmReg::XMM0),
                            RelocationKind::None });
                        break;
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        widthFromBytes(inst.sizeBytes),
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, slotOff),
                        RelocationKind::None });
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Store: {
                    const int32_t slotOff = valueOffsets[inst.operands[0]];
                    const int32_t valOff = valueOffsets[inst.operands[1]];
                    if (inst.isFloat) {
                        const X64Mnemonic movFp = (inst.sizeBytes == 4) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        emitInst(X64Instruction {
                            movFp,
                            widthFromBytes(inst.sizeBytes),
                            { },
                            X64Operand::makeXmm(X64XmmReg::XMM0),
                            X64Operand::makeMem(X64Register::RBP, valOff),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            movFp,
                            widthFromBytes(inst.sizeBytes),
                            { },
                            X64Operand::makeMem(X64Register::RBP, slotOff),
                            X64Operand::makeXmm(X64XmmReg::XMM0),
                            RelocationKind::None });
                        break;
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, valOff),
                        RelocationKind::None });
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, slotOff),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::AddrOf: {
                    const int32_t slotOff = valueOffsets[inst.operands[0]];
                    emitInst(X64Instruction {
                        X64Mnemonic::Lea,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, slotOff),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::GlobalAddr:
                    emitInst(X64Instruction {
                        X64Mnemonic::LeaRip,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeRipSymbol(inst.callee),
                        RelocationKind::PC32 });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                case SSAOpcode::LoadMem: {
                    const int32_t addrOff = valueOffsets[inst.operands[0]];
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RCX),
                        X64Operand::makeMem(X64Register::RBP, addrOff),
                        RelocationKind::None });
                    if (inst.isFloat) {
                        const X64Mnemonic movFp = (inst.sizeBytes == 4) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        emitInst(X64Instruction {
                            movFp,
                            widthFromBytes(inst.sizeBytes),
                            { },
                            X64Operand::makeXmm(X64XmmReg::XMM0),
                            X64Operand::makeMem(X64Register::RCX, 0),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            movFp,
                            widthFromBytes(inst.sizeBytes),
                            { },
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                            X64Operand::makeXmm(X64XmmReg::XMM0),
                            RelocationKind::None });
                        break;
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        widthFromBytes(inst.sizeBytes),
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RCX, 0),
                        RelocationKind::None });
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::StoreMem: {
                    const int32_t addrOff = valueOffsets[inst.operands[0]];
                    const int32_t valOff = valueOffsets[inst.operands[1]];
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RCX),
                        X64Operand::makeMem(X64Register::RBP, addrOff),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, valOff),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        widthFromBytes(inst.sizeBytes),
                        { },
                        X64Operand::makeMem(X64Register::RCX, 0),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Cast: {
                    const int32_t srcOff = valueOffsets[inst.operands[0]];
                    const int32_t dstOff = valueOffsets[inst.id];
                    if (inst.srcIsFloat && inst.isFloat) {
                        const X64Mnemonic srcLoad = (inst.srcSizeBytes == 4) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        const X64Mnemonic dstStore = (inst.sizeBytes == 4) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        emitInst(X64Instruction { srcLoad, widthFromBytes(inst.srcSizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeMem(X64Register::RBP, srcOff), RelocationKind::None });
                        if (inst.srcSizeBytes == 4 && inst.sizeBytes == 8) {
                            emitInst(X64Instruction { X64Mnemonic::Cvtss2sd, X64Width::Bits64, { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                        } else if (inst.srcSizeBytes == 8 && inst.sizeBytes == 4) {
                            emitInst(X64Instruction { X64Mnemonic::Cvtsd2ss, X64Width::Bits32, { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                        }
                        emitInst(X64Instruction { dstStore, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeMem(X64Register::RBP, dstOff), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                        break;
                    }
                    if (!inst.srcIsFloat && inst.isFloat) {
                        const bool dst32 = (inst.sizeBytes == 4);
                        const X64Mnemonic cvt = dst32 ? X64Mnemonic::Cvtsi2ss : X64Mnemonic::Cvtsi2sd;
                        const X64Mnemonic dstStore = dst32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, srcOff), RelocationKind::None });
                        if (inst.srcSizeBytes == 8 && inst.srcUnsigned) {
                            // [Intel SDM] Unsigned 64-bit to SSE float/double via conditional halving.
                            const std::string tag = std::to_string(internalLabelSeq++);
                            const std::string lblBig = blockLabel(ssaFn.symbolName, bb.id) + ".u64f_big_" + tag;
                            const std::string lblDone = blockLabel(ssaFn.symbolName, bb.id) + ".u64f_done_" + tag;
                            emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Less, X64Operand::makeLabel(lblBig), { }, RelocationKind::None });
                            emitInst(X64Instruction { cvt, X64Width::Bits64, { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Jmp, X64Width::Bits64, { }, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblBig), { }, RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeImm(1), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::ShrCl, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), { }, RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::And, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(1), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Or, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                            emitInst(X64Instruction { cvt, X64Width::Bits64, { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                            emitInst(X64Instruction { dst32 ? X64Mnemonic::Addss : X64Mnemonic::Addsd, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                        } else {
                            emitExtendTo64(X64Register::RAX, inst.srcSizeBytes, inst.srcUnsigned);
                            emitInst(X64Instruction { cvt, X64Width::Bits64, { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        }
                        emitInst(X64Instruction { dstStore, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeMem(X64Register::RBP, dstOff), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                        break;
                    }
                    if (inst.srcIsFloat && !inst.isFloat) {
                        const bool src32 = (inst.srcSizeBytes == 4);
                        const X64Mnemonic srcLoad = src32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        const X64Mnemonic cvt = src32 ? X64Mnemonic::Cvttss2si : X64Mnemonic::Cvttsd2si;
                        emitInst(X64Instruction { srcLoad, widthFromBytes(inst.srcSizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeMem(X64Register::RBP, srcOff), RelocationKind::None });
                        if (inst.type == TypeKind::Bool) {
                            emitInst(X64Instruction { src32 ? X64Mnemonic::Xorps : X64Mnemonic::Xorpd, widthFromBytes(inst.srcSizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                            emitInst(X64Instruction { src32 ? X64Mnemonic::Ucomiss : X64Mnemonic::Ucomisd, widthFromBytes(inst.srcSizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::NotEqual, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Parity, X64Operand::makeReg(X64Register::RDX), { }, RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Or, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        } else if (inst.sizeBytes == 8 && inst.isUnsigned) {
                            const std::string tag = std::to_string(internalLabelSeq++);
                            const std::string lblBig = blockLabel(ssaFn.symbolName, bb.id) + ".fu64_big_" + tag;
                            const std::string lblDone = blockLabel(ssaFn.symbolName, bb.id) + ".fu64_done_" + tag;
                            const int64_t pow2_63Bits = src32
                                ? static_cast<int64_t>(0x5F000000ULL)
                                : static_cast<int64_t>(0x43E0000000000000ULL);
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeImm(pow2_63Bits), RelocationKind::None });
                            emitInst(X64Instruction { src32 ? X64Mnemonic::MovdXmmGpr : X64Mnemonic::MovqXmmGpr, widthFromBytes(inst.srcSizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                            emitInst(X64Instruction { src32 ? X64Mnemonic::Ucomiss : X64Mnemonic::Ucomisd, widthFromBytes(inst.srcSizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::AboveEqual, X64Operand::makeLabel(lblBig), { }, RelocationKind::None });
                            emitInst(X64Instruction { cvt, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Jmp, X64Width::Bits64, { }, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblBig), { }, RelocationKind::None });
                            emitInst(X64Instruction { src32 ? X64Mnemonic::Subss : X64Mnemonic::Subsd, widthFromBytes(inst.srcSizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                            emitInst(X64Instruction { cvt, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeImm(static_cast<int64_t>(1ULL << 63)), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Or, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                        } else {
                            emitInst(X64Instruction { cvt, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                            emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                        }
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RBP, dstOff), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        break;
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, srcOff),
                        RelocationKind::None });
                    if (inst.type == TypeKind::Bool) {
                        emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::NotEqual, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    } else {
                        emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, dstOff),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Unary: {
                    const int32_t opOff = valueOffsets[inst.operands[0]];
                    if (inst.isFloat && inst.unaryOp == UnaryOp::Negate) {
                        const bool is32 = (inst.sizeBytes == 4);
                        const int64_t signBit = is32 ? static_cast<int64_t>(0x80000000ULL) : static_cast<int64_t>(0x8000000000000000ULL);
                        emitInst(X64Instruction { is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeMem(X64Register::RBP, opOff), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(signBit), RelocationKind::None });
                        emitInst(X64Instruction { is32 ? X64Mnemonic::MovdXmmGpr : X64Mnemonic::MovqXmmGpr, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        emitInst(X64Instruction { is32 ? X64Mnemonic::Xorps : X64Mnemonic::Xorpd, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                        emitInst(X64Instruction { is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                        break;
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, opOff),
                        RelocationKind::None });
                    const X64Width opWidth = (inst.sizeBytes <= 4 && inst.type != TypeKind::Int64) ? X64Width::Bits32 : X64Width::Bits64;
                    if (inst.unaryOp == UnaryOp::Negate) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Neg,
                            opWidth,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            { },
                            RelocationKind::None });
                    } else if (inst.unaryOp == UnaryOp::BitNot) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Not,
                            opWidth,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            { },
                            RelocationKind::None });
                    } else if (inst.unaryOp == UnaryOp::Plus) {
                        // Unary '+' promotes without mutating the loaded value.
                    } else {
                        emitInst(X64Instruction {
                            X64Mnemonic::Test,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Setcc,
                            X64Width::Bits8,
                            X64Condition::Equal,
                            X64Operand::makeReg(X64Register::RAX),
                            { },
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Movzx8To64,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
                    }
                    if (inst.unaryOp == UnaryOp::Negate || inst.unaryOp == UnaryOp::BitNot) {
                        emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Binary: {
                    const int32_t lhsOff = valueOffsets[inst.operands[0]];
                    const int32_t rhsOff = valueOffsets[inst.operands[1]];
                    if (inst.isFloat || inst.srcIsFloat) {
                        const bool is32 = (inst.sizeBytes == 4);
                        const X64Mnemonic movFp = is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        const X64Mnemonic ucomi = is32 ? X64Mnemonic::Ucomiss : X64Mnemonic::Ucomisd;
                        emitInst(X64Instruction { movFp, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeMem(X64Register::RBP, lhsOff), RelocationKind::None });
                        emitInst(X64Instruction { movFp, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeMem(X64Register::RBP, rhsOff), RelocationKind::None });
                        if (inst.srcIsFloat) {
                            // [IEEE-754 / Intel SDM] NaN-safe scalar floating-point comparisons.
                            switch (inst.binaryOp) {
                            case BinaryOp::Lt:
                                emitInst(X64Instruction { ucomi, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Above, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                break;
                            case BinaryOp::Le:
                                emitInst(X64Instruction { ucomi, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM1), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::AboveEqual, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                break;
                            case BinaryOp::Gt:
                                emitInst(X64Instruction { ucomi, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Above, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                break;
                            case BinaryOp::Ge:
                                emitInst(X64Instruction { ucomi, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::AboveEqual, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                break;
                            case BinaryOp::Eq:
                                emitInst(X64Instruction { ucomi, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Equal, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::NotParity, X64Operand::makeReg(X64Register::RDX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::And, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                break;
                            case BinaryOp::Ne:
                                emitInst(X64Instruction { ucomi, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::NotEqual, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Parity, X64Operand::makeReg(X64Register::RDX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Or, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                break;
                            default:
                                break;
                            }
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        } else {
                            X64Mnemonic arith = is32 ? X64Mnemonic::Addss : X64Mnemonic::Addsd;
                            switch (inst.binaryOp) {
                            case BinaryOp::Sub:
                            case BinaryOp::CompoundSub:
                                arith = is32 ? X64Mnemonic::Subss : X64Mnemonic::Subsd;
                                break;
                            case BinaryOp::Mul:
                            case BinaryOp::CompoundMul:
                                arith = is32 ? X64Mnemonic::Mulss : X64Mnemonic::Mulsd;
                                break;
                            case BinaryOp::Div:
                            case BinaryOp::CompoundDiv:
                                arith = is32 ? X64Mnemonic::Divss : X64Mnemonic::Divsd;
                                break;
                            default:
                                break;
                            }
                            emitInst(X64Instruction { arith, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM1), RelocationKind::None });
                            emitInst(X64Instruction { movFp, widthFromBytes(inst.sizeBytes), { }, X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                        }
                        break;
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, lhsOff),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RCX),
                        X64Operand::makeMem(X64Register::RBP, rhsOff),
                        RelocationKind::None });

                    const X64Width opWidth = (inst.sizeBytes <= 4 && inst.type != TypeKind::Int64) ? X64Width::Bits32 : X64Width::Bits64;
                    bool isCmp = false;

                    switch (inst.binaryOp) {
                    case BinaryOp::Add:
                    case BinaryOp::CompoundAdd:
                        emitInst(X64Instruction { X64Mnemonic::Add, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Sub:
                    case BinaryOp::CompoundSub:
                        emitInst(X64Instruction { X64Mnemonic::Sub, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Mul:
                    case BinaryOp::CompoundMul:
                        emitInst(X64Instruction { X64Mnemonic::Imul, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Div:
                    case BinaryOp::Mod:
                    case BinaryOp::CompoundDiv:
                    case BinaryOp::CompoundMod:
                        if (inst.isUnsigned) {
                            emitInst(X64Instruction {
                                X64Mnemonic::Xor,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::RDX),
                                X64Operand::makeReg(X64Register::RDX),
                                RelocationKind::None });
                            emitInst(X64Instruction {
                                X64Mnemonic::Div,
                                opWidth,
                                { },
                                X64Operand::makeReg(X64Register::RCX),
                                { },
                                RelocationKind::None });
                        } else {
                            emitInst(X64Instruction {
                                opWidth == X64Width::Bits32 ? X64Mnemonic::Cdq : X64Mnemonic::Cqo,
                                opWidth,
                                { },
                                { },
                                { },
                                RelocationKind::None });
                            emitInst(X64Instruction {
                                X64Mnemonic::Idiv,
                                opWidth,
                                { },
                                X64Operand::makeReg(X64Register::RCX),
                                { },
                                RelocationKind::None });
                        }
                        if (inst.binaryOp == BinaryOp::Mod || inst.binaryOp == BinaryOp::CompoundMod) {
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                opWidth,
                                { },
                                X64Operand::makeReg(X64Register::RAX),
                                X64Operand::makeReg(X64Register::RDX),
                                RelocationKind::None });
                        }
                        break;
                    case BinaryOp::BitAnd:
                    case BinaryOp::CompoundBitAnd:
                        emitInst(X64Instruction { X64Mnemonic::And, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::BitOr:
                    case BinaryOp::CompoundBitOr:
                        emitInst(X64Instruction { X64Mnemonic::Or, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::BitXor:
                    case BinaryOp::CompoundBitXor:
                        emitInst(X64Instruction { X64Mnemonic::Xor, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Shl:
                    case BinaryOp::CompoundShl:
                        emitInst(X64Instruction { X64Mnemonic::ShlCl, opWidth, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                        break;
                    case BinaryOp::Shr:
                    case BinaryOp::CompoundShr:
                        emitInst(X64Instruction {
                            inst.isUnsigned ? X64Mnemonic::ShrCl : X64Mnemonic::SarCl,
                            opWidth,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            { },
                            RelocationKind::None });
                        break;
                    case BinaryOp::Eq:
                    case BinaryOp::Ne:
                    case BinaryOp::Lt:
                    case BinaryOp::Le:
                    case BinaryOp::Gt:
                    case BinaryOp::Ge:
                        isCmp = true;
                        emitInst(X64Instruction {
                            X64Mnemonic::Cmp,
                            opWidth,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RCX),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Setcc,
                            X64Width::Bits8,
                            comparisonToCondition(inst.binaryOp, inst.isUnsigned),
                            X64Operand::makeReg(X64Register::RAX),
                            { },
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Movzx8To64,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
                        break;
                    case BinaryOp::Spaceship:
                        isCmp = true;
                        emitInst(X64Instruction {
                            X64Mnemonic::Cmp,
                            opWidth,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RCX),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Setcc,
                            X64Width::Bits8,
                            inst.isUnsigned ? X64Condition::Above : X64Condition::Greater,
                            X64Operand::makeReg(X64Register::RAX),
                            { },
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Movzx8To64,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Setcc,
                            X64Width::Bits8,
                            inst.isUnsigned ? X64Condition::Below : X64Condition::Less,
                            X64Operand::makeReg(X64Register::RCX),
                            { },
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Movzx8To64,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RCX),
                            X64Operand::makeReg(X64Register::RCX),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Sub,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RCX),
                            RelocationKind::None });
                        break;
                    case BinaryOp::Comma:
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RCX),
                            RelocationKind::None });
                        break;
                    case BinaryOp::DotStar:
                    case BinaryOp::ArrowStar:
                    case BinaryOp::LogicalAnd:
                    case BinaryOp::LogicalOr:
                    case BinaryOp::Assign:
                        break;
                    }

                    if (!isCmp) {
                        emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Call:
                case SSAOpcode::CallIndirect: {
                    const bool isIndirect = (inst.opcode == SSAOpcode::CallIndirect);
                    const size_t firstArgOp = isIndirect ? 1u : 0u;
                    const size_t argCount = inst.operands.size() > firstArgOp ? (inst.operands.size() - firstArgOp) : 0u;
                    // [SysV AMD64 ABI §3.2.2-§3.2.3] Separate GPR/XMM banks + 16-byte aligned stack overflow args.
                    std::vector<uint32_t> stackOperands;
                    struct RegArgAssign {
                        bool isFloat;
                        size_t regIdx;
                        uint32_t ssaId;
                        TypeKind kind;
                    };
                    std::vector<RegArgAssign> regAssigns;
                    size_t intIdx = 0;
                    size_t fpIdx = 0;
                    for (size_t i = 0; i < argCount; ++i) {
                        const TypeKind argKind = i < inst.callArgTypes.size() ? inst.callArgTypes[i] : TypeKind::Int64;
                        const uint32_t opId = inst.operands[firstArgOp + i];
                        if (isFloatKind(argKind)) {
                            if (fpIdx < 8u) {
                                regAssigns.push_back(RegArgAssign { true, fpIdx++, opId, argKind });
                            } else {
                                stackOperands.push_back(opId);
                            }
                        } else {
                            if (intIdx < 6u) {
                                regAssigns.push_back(RegArgAssign { false, intIdx++, opId, argKind });
                            } else {
                                stackOperands.push_back(opId);
                            }
                        }
                    }

                    const uint32_t stackSpace = align16(static_cast<uint32_t>(stackOperands.size() * 8u));
                    if (stackSpace > 0u) {
                        emitInst(X64Instruction { X64Mnemonic::Sub, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RSP), X64Operand::makeImm(stackSpace), RelocationKind::None });
                        for (size_t k = 0; k < stackOperands.size(); ++k) {
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, valueOffsets[stackOperands[k]]), RelocationKind::None });
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RSP, static_cast<int32_t>(k * 8u)), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        }
                    }

                    for (const RegArgAssign& ra : regAssigns) {
                        if (ra.isFloat) {
                            const bool is32 = (ra.kind == TypeKind::Float32);
                            emitInst(X64Instruction {
                                is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd,
                                is32 ? X64Width::Bits32 : X64Width::Bits64,
                                { },
                                X64Operand::makeXmm(sysVFloatArgRegister(ra.regIdx)),
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[ra.ssaId]),
                                RelocationKind::None });
                        } else {
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(sysVArgRegister(ra.regIdx)),
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[ra.ssaId]),
                                RelocationKind::None });
                        }
                    }

                    if (fpIdx == 0u) {
                        emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    } else {
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(static_cast<int64_t>(fpIdx)), RelocationKind::None });
                    }

                    if (isIndirect) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::R11),
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::CallReg,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::R11),
                            { },
                            RelocationKind::None });
                    } else {
                        emitInst(X64Instruction {
                            X64Mnemonic::Call,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeSymbol(inst.callee),
                            { },
                            RelocationKind::PLT32 });
                    }

                    if (stackSpace > 0u) {
                        emitInst(X64Instruction { X64Mnemonic::Add, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RSP), X64Operand::makeImm(stackSpace), RelocationKind::None });
                    }

                    if (inst.hasResult) {
                        if (inst.isFloat) {
                            const bool is32 = (inst.sizeBytes == 4);
                            emitInst(X64Instruction {
                                is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd,
                                widthFromBytes(inst.sizeBytes),
                                { },
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                                X64Operand::makeXmm(X64XmmReg::XMM0),
                                RelocationKind::None });
                        } else {
                            emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                                X64Operand::makeReg(X64Register::RAX),
                                RelocationKind::None });
                        }
                    }
                    break;
                }
                case SSAOpcode::DynCast: {
                    // [Itanium C++ ABI §2.9.7] Walk _ZTI inheritance pointers via [cur + 16].
                    const std::string tag = std::to_string(internalLabelSeq++);
                    const std::string lblLoop = blockLabel(ssaFn.symbolName, bb.id) + ".dc_loop_" + tag;
                    const std::string lblDone = blockLabel(ssaFn.symbolName, bb.id) + ".dc_done_" + tag;
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::RAX, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::RCX, -8), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeRipSymbol(inst.callee), RelocationKind::PC32 });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblLoop), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Cmp, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::RCX, 16), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::NotEqual, X64Operand::makeLabel(lblLoop), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    break;
                }
                case SSAOpcode::EhPush: {
                    const int32_t frameOff = valueOffsets[inst.operands[0]];
                    const std::string catchLbl = blockLabel(ssaFn.symbolName, inst.targetBlockA);
                    emitInst(X64Instruction { X64Mnemonic::Lea, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, frameOff), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeRipSymbol("__posixcc_eh_head"), RelocationKind::PC32 });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeMem(X64Register::RCX, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RAX, 0), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RAX, 8), X64Operand::makeReg(X64Register::RBP), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RAX, 16), X64Operand::makeReg(X64Register::RSP), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LeaLabelRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeLabel(catchLbl), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RAX, 24), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    if (inst.immValue != 0 || inst.callee.empty()) {
                        emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    } else {
                        emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeRipSymbol(inst.callee), RelocationKind::PC32 });
                    }
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RAX, 32), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    break;
                }
                case SSAOpcode::EhPop: {
                    const int32_t frameOff = valueOffsets[inst.operands[0]];
                    emitInst(X64Instruction { X64Mnemonic::Lea, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, frameOff), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeMem(X64Register::RAX, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeRipSymbol("__posixcc_eh_head"), RelocationKind::PC32 });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    break;
                }
                case SSAOpcode::EhThrow: {
                    if (inst.immValue == 0) {
                        if (!inst.operands.empty()) {
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]), RelocationKind::None });
                        } else {
                            emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        }
                        emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeRipSymbol("__posixcc_eh_val"), RelocationKind::PC32 });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        if (inst.callee.empty()) {
                            emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                        } else {
                            emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeRipSymbol(inst.callee), RelocationKind::PC32 });
                        }
                        emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeRipSymbol("__posixcc_eh_rtti"), RelocationKind::PC32 });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    }
                    const std::string tag = std::to_string(internalLabelSeq++);
                    const std::string lblUnw = blockLabel(ssaFn.symbolName, bb.id) + ".eh_unw_" + tag;
                    const std::string lblRtti = blockLabel(ssaFn.symbolName, bb.id) + ".eh_rtti_" + tag;
                    const std::string lblMatch = blockLabel(ssaFn.symbolName, bb.id) + ".eh_match_" + tag;
                    const std::string lblFail = blockLabel(ssaFn.symbolName, bb.id) + ".eh_fail_" + tag;

                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblUnw), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R8), X64Operand::makeRipSymbol("__posixcc_eh_head"), RelocationKind::PC32 });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R10), X64Operand::makeMem(X64Register::R8, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R10), X64Operand::makeReg(X64Register::R10), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblFail), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R9), X64Operand::makeMem(X64Register::R10, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::R8, 0), X64Operand::makeReg(X64Register::R9), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeMem(X64Register::R10, 32), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblMatch), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R8), X64Operand::makeRipSymbol("__posixcc_eh_rtti"), RelocationKind::PC32 });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::R8, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblUnw), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblRtti), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Cmp, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblMatch), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::RCX, 16), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::NotEqual, X64Operand::makeLabel(lblRtti), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jmp, X64Width::Bits64, { }, X64Operand::makeLabel(lblUnw), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblFail), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Hlt, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblMatch), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RBP), X64Operand::makeMem(X64Register::R10, 8), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RSP), X64Operand::makeMem(X64Register::R10, 16), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::R10, 24), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::JmpReg, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                    break;
                }
                case SSAOpcode::EhLoadValue: {
                    emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeRipSymbol("__posixcc_eh_val"), RelocationKind::PC32 });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RCX, 0), RelocationKind::None });
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    break;
                }
                case SSAOpcode::InlineAsm: {
                    const size_t outCount = static_cast<size_t>(inst.immValue);
                    const auto constraintReg = [](const std::string& c) -> X64Register {
                        if (c.find("r10") != std::string::npos) {
                            return X64Register::R10;
                        }
                        if (c.find("r8") != std::string::npos) {
                            return X64Register::R8;
                        }
                        if (c.find("r9") != std::string::npos) {
                            return X64Register::R9;
                        }
                        if (c.find('D') != std::string::npos) {
                            return X64Register::RDI;
                        }
                        if (c.find('S') != std::string::npos) {
                            return X64Register::RSI;
                        }
                        if (c.find('a') != std::string::npos) {
                            return X64Register::RAX;
                        }
                        if (c.find('d') != std::string::npos) {
                            return X64Register::RDX;
                        }
                        if (c.find('c') != std::string::npos) {
                            return X64Register::RCX;
                        }
                        if (c.find('b') != std::string::npos) {
                            return X64Register::R8;
                        }
                        return X64Register::RAX;
                    };

                    // Load input operands into their constraint registers before emitting assembly.
                    for (size_t i = 0; i + outCount < inst.operands.size(); ++i) {
                        const std::string& c = i < inst.asmData.inputConstraints.size()
                            ? inst.asmData.inputConstraints[i]
                            : std::string("r");
                        X64Register targetReg = constraintReg(c);
                        if (targetReg == X64Register::RAX && c.find('r') != std::string::npos) {
                            targetReg = (i == 0) ? X64Register::RAX : X64Register::RCX;
                        }
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(targetReg),
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[outCount + i]]),
                            RelocationKind::None });
                    }

                    const std::string norm = normalizeAsmText(inst.asmData.asmTemplate);
                    std::istringstream parts(norm);
                    std::string line;
                    uint64_t outStoreWidth = 8;
                    bool outWrittenDirectly = false;
                    while (std::getline(parts, line, '\n')) {
                        std::istringstream semis(line);
                        std::string stmtText;
                        while (std::getline(semis, stmtText, ';')) {
                            while (!stmtText.empty() && stmtText.front() == ' ') {
                                stmtText.erase(stmtText.begin());
                            }
                            if (stmtText.empty()) {
                                continue;
                            }
                            if (stmtText == "cli") {
                                emitInst(X64Instruction { X64Mnemonic::Cli, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "sti") {
                                emitInst(X64Instruction { X64Mnemonic::Sti, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "hlt") {
                                emitInst(X64Instruction { X64Mnemonic::Hlt, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "nop") {
                                emitInst(X64Instruction { X64Mnemonic::Nop, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "pause") {
                                emitInst(X64Instruction { X64Mnemonic::Pause, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "mfence") {
                                emitInst(X64Instruction { X64Mnemonic::Mfence, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "syscall") {
                                emitInst(X64Instruction { X64Mnemonic::Syscall, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "rdtsc") {
                                emitInst(X64Instruction { X64Mnemonic::Rdtsc, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                                outStoreWidth = 4;
                            } else if (stmtText == "rdmsr") {
                                emitInst(X64Instruction { X64Mnemonic::Rdmsr, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                                outStoreWidth = 4;
                            } else if (stmtText == "wrmsr") {
                                emitInst(X64Instruction { X64Mnemonic::Wrmsr, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "cpuid") {
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R11), X64Operand::makeReg(X64Register::RBX), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Cpuid, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R8), X64Operand::makeReg(X64Register::RBX), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RBX), X64Operand::makeReg(X64Register::R11), RelocationKind::None });
                                outStoreWidth = 4;
                            } else if (stmtText.rfind("outb", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::OutDxAl, X64Width::Bits8, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText.rfind("outw", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::OutDxAx, X64Width::Bits16, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText.rfind("outl", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::OutDxEax, X64Width::Bits32, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText.rfind("inb", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::InAlDx, X64Width::Bits8, { }, { }, { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                outStoreWidth = 1;
                            } else if (stmtText.rfind("inw", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::InAxDx, X64Width::Bits16, { }, { }, { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Movzx16To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                outStoreWidth = 2;
                            } else if (stmtText.rfind("inl", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::InEaxDx, X64Width::Bits32, { }, { }, { }, RelocationKind::None });
                                outStoreWidth = 4;
                            } else if (stmtText.rfind("lgdt", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Lgdt, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RAX, 0), { }, RelocationKind::None });
                            } else if (stmtText.rfind("lidt", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Lidt, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RAX, 0), { }, RelocationKind::None });
                            } else if (stmtText.rfind("sgdt", 0) == 0 && outCount > 0) {
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RSI),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Sgdt, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RSI, 0), { }, RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if (stmtText.rfind("sidt", 0) == 0 && outCount > 0) {
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RSI),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Sidt, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RSI, 0), { }, RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if (stmtText.find("cr") != std::string::npos) {
                                const uint8_t crIdx = parseCrIndex(stmtText);
                                if (outCount > 0) {
                                    X64Instruction crInst { X64Mnemonic::MovFromCr, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None };
                                    crInst.crIndex = crIdx;
                                    emitInst(std::move(crInst));
                                    outStoreWidth = 8;
                                } else {
                                    X64Instruction crInst { X64Mnemonic::MovToCr, X64Width::Bits64, { }, { }, X64Operand::makeReg(X64Register::RAX), RelocationKind::None };
                                    crInst.crIndex = crIdx;
                                    emitInst(std::move(crInst));
                                }
                            }
                        }
                    }

                    if (!outWrittenDirectly) {
                        for (size_t i = 0; i < outCount; ++i) {
                            const std::string& c = i < inst.asmData.outputConstraints.size()
                                ? inst.asmData.outputConstraints[i]
                                : std::string("=a");
                            const X64Register srcReg = constraintReg(c);
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::RSI),
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[i]]),
                                RelocationKind::None });
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                widthFromBytes(outStoreWidth),
                                { },
                                X64Operand::makeMem(X64Register::RSI, 0),
                                X64Operand::makeReg(srcReg),
                                RelocationKind::None });
                        }
                    }
                    break;
                }
                case SSAOpcode::Branch:
                    emitInst(X64Instruction {
                        X64Mnemonic::Jmp,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeLabel(blockLabel(ssaFn.symbolName, inst.targetBlockA)),
                        { },
                        RelocationKind::None });
                    break;
                case SSAOpcode::CondBranch:
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Test,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Jcc,
                        X64Width::Bits64,
                        X64Condition::NotEqual,
                        X64Operand::makeLabel(blockLabel(ssaFn.symbolName, inst.targetBlockA)),
                        { },
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Jmp,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeLabel(blockLabel(ssaFn.symbolName, inst.targetBlockB)),
                        { },
                        RelocationKind::None });
                    break;
                case SSAOpcode::Return:
                    if (!inst.operands.empty()) {
                        if (inst.isFloat || isFloatKind(ssaFn.returnType)) {
                            const bool is32 = (ssaFn.returnType == TypeKind::Float32);
                            emitInst(X64Instruction {
                                is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd,
                                is32 ? X64Width::Bits32 : X64Width::Bits64,
                                { },
                                X64Operand::makeXmm(X64XmmReg::XMM0),
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                RelocationKind::None });
                        } else {
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::RAX),
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                RelocationKind::None });
                        }
                    }
                    emitEpilogueAndRet();
                    break;
                }
            }
        }

        mir.functions.push_back(std::move(x64Fn));
    }

    return mir;
}

uint32_t X64Machine::optimizeMIR(X64Module& mir, OptLevel level)
{
    if (level == OptLevel::O0) {
        return 0;
    }

    uint32_t removed = 0;
    for (X64Function& fn : mir.functions) {
        if (!fn.hasBody || fn.instructions.size() < 2u) {
            continue;
        }
        std::vector<X64Instruction> out;
        out.reserve(fn.instructions.size());
        for (size_t i = 0; i < fn.instructions.size(); ++i) {
            X64Instruction cur = fn.instructions[i];

            // Eliminate 64-bit identity register moves (mov r, r).
            if (cur.mnemonic == X64Mnemonic::Mov && cur.width == X64Width::Bits64
                && cur.dst.kind == X64OperandKind::Register && cur.src.kind == X64OperandKind::Register
                && cur.dst.reg == cur.src.reg) {
                ++removed;
                continue;
            }

            // Eliminate redundant immediate reload right after storing the same register.
            if (!out.empty() && cur.mnemonic == X64Mnemonic::Mov && cur.width == X64Width::Bits64
                && cur.dst.kind == X64OperandKind::Register && cur.src.kind == X64OperandKind::Memory
                && cur.src.reg == X64Register::RBP) {
                const X64Instruction& prev = out.back();
                if (prev.mnemonic == X64Mnemonic::Mov && prev.width == X64Width::Bits64
                    && prev.dst.kind == X64OperandKind::Memory && prev.dst.reg == X64Register::RBP
                    && prev.dst.imm == cur.src.imm && prev.src.kind == X64OperandKind::Register
                    && prev.src.reg == cur.dst.reg) {
                    ++removed;
                    continue;
                }
            }

            // Compact `mov reg, 0` (7 bytes) into `xor reg, reg` (3 bytes) when RFLAGS is dead.
            if (cur.mnemonic == X64Mnemonic::Mov && cur.width == X64Width::Bits64
                && cur.dst.kind == X64OperandKind::Register && cur.src.kind == X64OperandKind::Immediate
                && cur.src.imm == 0 && (i + 1u) < fn.instructions.size()) {
                const X64Mnemonic nextMnem = fn.instructions[i + 1u].mnemonic;
                if (nextMnem != X64Mnemonic::Jcc && nextMnem != X64Mnemonic::Setcc) {
                    cur.mnemonic = X64Mnemonic::Xor;
                    cur.src = cur.dst;
                }
            }

            out.push_back(std::move(cur));
        }
        fn.instructions = std::move(out);
    }
    return removed;
}

} // namespace compiler
