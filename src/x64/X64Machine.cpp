/**
 * @file X64Machine.cpp
 * @brief x86-64 instruction selection and SysV AMD64 stack frame lowering.
 */
#include "compiler/x64/X64Machine.hpp"

#include <array>
#include <string>
#include <unordered_map>

namespace compiler {

namespace {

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
     * @brief Round a byte size up to a multiple of 16 bytes.
     * @param bytes Unaligned frame size in bytes.
     * @return 16-byte aligned frame size.
     */
    uint32_t align16(uint32_t bytes)
    {
        return (bytes + 15u) & ~15u;
    }

    /**
     * @brief Map a BinaryOp comparison to its X64Condition code.
     * @param op Binary comparison operator.
     * @return Matching X64Condition.
     */
    X64Condition comparisonToCondition(BinaryOp op)
    {
        switch (op) {
        case BinaryOp::Eq:
            return X64Condition::Equal;
        case BinaryOp::Ne:
            return X64Condition::NotEqual;
        case BinaryOp::Lt:
            return X64Condition::Less;
        case BinaryOp::Le:
            return X64Condition::LessEqual;
        case BinaryOp::Gt:
            return X64Condition::Greater;
        case BinaryOp::Ge:
            return X64Condition::GreaterEqual;
        default:
            return X64Condition::Equal;
        }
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

X64Machine::X64Machine(const TargetInfo& target)
    : target_(target)
{
}

X64Module X64Machine::lower(const SSAModule& ssa) const
{
    X64Module mir;
    mir.relocationModel = target_.codeModel;

    for (const SSAFunction& ssaFn : ssa.functions) {
        X64Function x64Fn;
        x64Fn.symbolName = ssaFn.symbolName;
        x64Fn.hasBody = ssaFn.hasBody;
        x64Fn.usesRedZone = false;

        if (!ssaFn.hasBody) {
            mir.functions.push_back(std::move(x64Fn));
            continue;
        }

        // Assign 8-byte RBP-relative stack slots to every Alloca and SSA value id.
        std::unordered_map<uint32_t, int32_t> valueOffsets;
        int32_t nextOffset = 8;

        for (const SSABasicBlock& bb : ssaFn.blocks) {
            for (const SSAInstruction& inst : bb.instructions) {
                if (inst.hasResult) {
                    valueOffsets[inst.id] = -nextOffset;
                    nextOffset += 8;
                }
            }
        }

        const uint32_t rawBytes = static_cast<uint32_t>(nextOffset - 8);
        x64Fn.frameSizeBytes = align16(rawBytes);

        auto emitInst = [&](X64Instruction inst) {
            x64Fn.instructions.push_back(std::move(inst));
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
                    if (inst.type == TypeKind::Int32) {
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
                case SSAOpcode::Param: {
                    const size_t paramIdx = static_cast<size_t>(inst.immValue);
                    if (paramIdx < 6) {
                        const X64Register argReg = sysVArgRegister(paramIdx);
                        if (inst.type == TypeKind::Int32) {
                            emitInst(X64Instruction {
                                X64Mnemonic::Movsxd,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::RAX),
                                X64Operand::makeReg(argReg),
                                RelocationKind::None });
                        } else {
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::RAX),
                                X64Operand::makeReg(argReg),
                                RelocationKind::None });
                        }
                    } else {
                        const int32_t callerOffset = 16 + static_cast<int32_t>((paramIdx - 6) * 8);
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeMem(X64Register::RBP, callerOffset),
                            RelocationKind::None });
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
                case SSAOpcode::Alloca:
                    // Alloca reserves stack slot valueOffsets[inst.id] directly.
                    break;
                case SSAOpcode::Load: {
                    const int32_t slotOff = valueOffsets[inst.operands[0]];
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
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
                case SSAOpcode::Store: {
                    const int32_t slotOff = valueOffsets[inst.operands[0]];
                    const int32_t valOff = valueOffsets[inst.operands[1]];
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, valOff),
                        RelocationKind::None });
                    if (inst.type == TypeKind::Int32) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Movsxd,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, slotOff),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::Unary: {
                    const int32_t opOff = valueOffsets[inst.operands[0]];
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, opOff),
                        RelocationKind::None });
                    const X64Width opWidth = (inst.type == TypeKind::Int32) ? X64Width::Bits32 : X64Width::Bits64;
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
                    if (inst.type == TypeKind::Int32) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Movsxd,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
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

                    const X64Width opWidth = (inst.type == TypeKind::Int32) ? X64Width::Bits32 : X64Width::Bits64;

                    switch (inst.binaryOp) {
                    case BinaryOp::Add:
                        emitInst(X64Instruction { X64Mnemonic::Add, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Sub:
                        emitInst(X64Instruction { X64Mnemonic::Sub, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Mul:
                        emitInst(X64Instruction { X64Mnemonic::Imul, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Div:
                    case BinaryOp::Mod:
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
                        if (inst.binaryOp == BinaryOp::Mod) {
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
                        emitInst(X64Instruction { X64Mnemonic::And, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::BitOr:
                        emitInst(X64Instruction { X64Mnemonic::Or, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::BitXor:
                        emitInst(X64Instruction { X64Mnemonic::Xor, opWidth, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                        break;
                    case BinaryOp::Shl:
                        emitInst(X64Instruction { X64Mnemonic::ShlCl, opWidth, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                        break;
                    case BinaryOp::Shr:
                        emitInst(X64Instruction { X64Mnemonic::SarCl, opWidth, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                        break;
                    case BinaryOp::Eq:
                    case BinaryOp::Ne:
                    case BinaryOp::Lt:
                    case BinaryOp::Le:
                    case BinaryOp::Gt:
                    case BinaryOp::Ge:
                        // All 32-bit slots are sign-extended to 64 bits, so 64-bit cmp handles int and long uniformly.
                        emitInst(X64Instruction {
                            X64Mnemonic::Cmp,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RCX),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Setcc,
                            X64Width::Bits8,
                            comparisonToCondition(inst.binaryOp),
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
                    case BinaryOp::Assign:
                        break;
                    }

                    if (inst.type == TypeKind::Int32) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Movsxd,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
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
                case SSAOpcode::Call: {
                    // [SysV AMD64 ABI §3.2.3] Load up to 6 integer arguments into RDI..R9.
                    const size_t regCount = inst.operands.size() < 6 ? inst.operands.size() : 6;
                    for (size_t idx = 0; idx < regCount; ++idx) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(sysVArgRegister(idx)),
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[idx]]),
                            RelocationKind::None });
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Call,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeSymbol(inst.callee),
                        { },
                        RelocationKind::PLT32 });
                    if (inst.hasResult) {
                        if (inst.type == TypeKind::Int32) {
                            emitInst(X64Instruction {
                                X64Mnemonic::Movsxd,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::RAX),
                                X64Operand::makeReg(X64Register::RAX),
                                RelocationKind::None });
                        }
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                            X64Operand::makeReg(X64Register::RAX),
                            RelocationKind::None });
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
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                            RelocationKind::None });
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

} // namespace compiler
