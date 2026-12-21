/**
 * @file SSAOptimizer.cpp
 * @brief SSA Mem2Reg, constant folding, CSE, leaf inlining, DCE, and CFG simplification passes.
 */
#include "compiler/ssa/SSAOptimizer.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler {

namespace {

    /**
     * @brief Truncate or extend a 64-bit integer according to SSA byte width and signedness.
     * @param value Raw 64-bit value.
     * @param sizeBytes Target width (1, 2, 4, or 8 bytes).
     * @param isUnsigned True for zero extension, false for sign extension.
     * @return Masked and extended 64-bit signed integer.
     */
    int64_t maskWidth(int64_t value, uint64_t sizeBytes, bool isUnsigned)
    {
        switch (sizeBytes) {
        case 1:
            return isUnsigned
                ? static_cast<int64_t>(static_cast<uint8_t>(value))
                : static_cast<int64_t>(static_cast<int8_t>(value));
        case 2:
            return isUnsigned
                ? static_cast<int64_t>(static_cast<uint16_t>(value))
                : static_cast<int64_t>(static_cast<int16_t>(value));
        case 4:
            return isUnsigned
                ? static_cast<int64_t>(static_cast<uint32_t>(value))
                : static_cast<int64_t>(static_cast<int32_t>(value));
        default:
            return value;
        }
    }

    /**
     * @brief Follow a value replacement map with path flattening.
     * @param map Map from old SSA value id to replacement SSA value id.
     * @param id SSA value id to resolve.
     * @return Final canonical SSA value id.
     */
    uint32_t resolveReplacement(const std::unordered_map<uint32_t, uint32_t>& map, uint32_t id)
    {
        uint32_t cur = id;
        for (int guard = 0; guard < 64; ++guard) {
            const auto it = map.find(cur);
            if (it == map.end() || it->second == cur) {
                break;
            }
            cur = it->second;
        }
        return cur;
    }

    /**
     * @brief Apply an SSA value replacement map to every instruction operand in a function.
     * @param fn Target SSAFunction.
     * @param replacements Map from replaced SSA id to canonical SSA id.
     */
    void rewriteOperands(SSAFunction& fn, const std::unordered_map<uint32_t, uint32_t>& replacements)
    {
        if (replacements.empty()) {
            return;
        }
        for (SSABasicBlock& bb : fn.blocks) {
            for (SSAInstruction& inst : bb.instructions) {
                for (uint32_t& op : inst.operands) {
                    op = resolveReplacement(replacements, op);
                }
            }
        }
    }

    /**
     * @brief Build a deterministic lookup key for local common subexpression elimination.
     * @param inst Candidate pure SSA instruction.
     * @return Unique string key representing opcode, types, and operands.
     */
    std::string buildCseKey(const SSAInstruction& inst)
    {
        std::ostringstream os;
        os << static_cast<int>(inst.opcode) << '|' << static_cast<int>(inst.type)
           << '|' << inst.immValue << '|' << static_cast<int>(inst.unaryOp)
           << '|' << static_cast<int>(inst.binaryOp) << '|' << inst.callee
           << '|' << inst.sizeBytes << '|' << (inst.isUnsigned ? 1 : 0)
           << '|' << static_cast<int>(inst.srcSizeBytes) << '|' << (inst.srcUnsigned ? 1 : 0)
           << '|' << (inst.isFloat ? 1 : 0) << '|' << (inst.srcIsFloat ? 1 : 0)
           << '|' << (inst.isThreadLocal ? 1 : 0);
        for (uint32_t op : inst.operands) {
            os << '|' << op;
        }
        return os.str();
    }

    /**
     * @brief Check if an instruction can be deduplicated safely by local CSE.
     * @param inst SSA instruction to check.
     * @return True for side-effect-free value computations.
     */
    bool isPureCseCandidate(const SSAInstruction& inst)
    {
        if (!inst.hasResult) {
            return false;
        }
        switch (inst.opcode) {
        case SSAOpcode::ConstInt:
        case SSAOpcode::ConstFloat:
        case SSAOpcode::GlobalAddr:
        case SSAOpcode::Cast:
        case SSAOpcode::Unary:
        case SSAOpcode::Binary:
            return true;
        default:
            return false;
        }
    }

    /**
     * @brief Check if an instruction has no observable side effects and may be erased if unused.
     * @param inst SSA instruction to check.
     * @return True when removing unused inst preserves program behavior.
     */
    bool isDeadCodeCandidate(const SSAInstruction& inst)
    {
        if (!inst.hasResult || inst.isVolatile) {
            // [ISO/IEC 14882:2024 §4.6/7] Volatile reads are observable side effects.
            return false;
        }
        switch (inst.opcode) {
        case SSAOpcode::ConstInt:
        case SSAOpcode::ConstFloat:
        case SSAOpcode::Param:
        case SSAOpcode::Alloca:
        case SSAOpcode::Load:
        case SSAOpcode::AddrOf:
        case SSAOpcode::GlobalAddr:
        case SSAOpcode::Cast:
        case SSAOpcode::Unary:
        case SSAOpcode::Binary:
            return true;
        default:
            return false;
        }
    }

    /**
     * @brief Check if a function body is eligible for single-block leaf inlining.
     * @param fn Candidate callee SSAFunction.
     * @return True if small, defined, single-block, and free of calls/allocas/EH/asm.
     */
    bool isInlineCandidate(const SSAFunction& fn)
    {
        if (!fn.hasBody || fn.hasExceptionHandling || fn.symbolName == "main" || fn.blocks.size() != 1u
            || fn.hasSretParam || fn.isVariadic || fn.returnABI.isAggregate) {
            return false;
        }
        for (const SysVParamABI& pAbi : fn.paramABIs) {
            if (pAbi.isAggregate) {
                return false;
            }
        }
        const SSABasicBlock& bb = fn.blocks[0];
        if (bb.instructions.empty() || bb.instructions.size() > 24u) {
            return false;
        }
        for (size_t idx = 0; idx < bb.instructions.size(); ++idx) {
            const SSAInstruction& inst = bb.instructions[idx];
            switch (inst.opcode) {
            case SSAOpcode::ConstInt:
            case SSAOpcode::ConstFloat:
            case SSAOpcode::Param:
            case SSAOpcode::GlobalAddr:
            case SSAOpcode::LoadMem:
            case SSAOpcode::StoreMem:
            case SSAOpcode::Cast:
            case SSAOpcode::Unary:
            case SSAOpcode::Binary:
                break;
            case SSAOpcode::Return:
                if (idx + 1 != bb.instructions.size()) {
                    return false;
                }
                break;
            default:
                return false;
            }
        }
        return true;
    }

} // namespace

SSAOptStats SSAOptimizer::optimize(SSAModule& module, OptLevel level)
{
    SSAOptStats stats;
    if (level == OptLevel::O0) {
        return stats;
    }

    const int maxRounds = (level == OptLevel::O2) ? 4 : 2;
    for (int round = 0; round < maxRounds; ++round) {
        bool changed = false;
        for (SSAFunction& fn : module.functions) {
            if (!fn.hasBody || fn.blocks.empty()) {
                continue;
            }
            changed = runMem2Reg(fn, stats) || changed;
            changed = runConstFold(fn, stats) || changed;
            changed = runLocalCSE(fn, stats) || changed;
            changed = runDCE(fn, stats) || changed;
            changed = runCFGSimplify(fn, stats) || changed;
        }
        if (level == OptLevel::O2) {
            changed = runInline(module, stats) || changed;
        }
        if (!changed) {
            break;
        }
    }
    return stats;
}

bool SSAOptimizer::runMem2Reg(SSAFunction& fn, SSAOptStats& stats)
{
    if (fn.hasExceptionHandling) {
        return false;
    }
    bool changed = false;
    std::unordered_set<uint32_t> scalarSlots;
    std::unordered_set<uint32_t> escapedSlots;
    std::unordered_map<uint32_t, std::unordered_set<uint32_t>> slotBlocks;

    for (const SSABasicBlock& bb : fn.blocks) {
        for (const SSAInstruction& inst : bb.instructions) {
            if (inst.opcode == SSAOpcode::Alloca && inst.sizeBytes <= 8u) {
                scalarSlots.insert(inst.id);
            } else if ((inst.opcode == SSAOpcode::AddrOf || inst.opcode == SSAOpcode::InlineAsm
                           || inst.opcode == SSAOpcode::VaStart
                           || (inst.opcode == SSAOpcode::Param && !inst.hasResult))
                && !inst.operands.empty()) {
                escapedSlots.insert(inst.operands[0]);
            }
            if ((inst.opcode == SSAOpcode::Load || inst.opcode == SSAOpcode::Store) && !inst.operands.empty()) {
                if (inst.isVolatile) {
                    // [ISO/IEC 14882:2024 §4.6/7] Preserve volatile local slot accesses across Mem2Reg.
                    escapedSlots.insert(inst.operands[0]);
                }
                slotBlocks[inst.operands[0]].insert(bb.id);
            }
        }
    }

    for (uint32_t esc : escapedSlots) {
        scalarSlots.erase(esc);
    }

    std::unordered_map<uint32_t, uint32_t> replacements;
    for (SSABasicBlock& bb : fn.blocks) {
        std::unordered_map<uint32_t, uint32_t> reaching;
        std::vector<SSAInstruction> rewritten;
        rewritten.reserve(bb.instructions.size());

        for (SSAInstruction inst : bb.instructions) {
            if (inst.opcode == SSAOpcode::Store && inst.operands.size() >= 2u
                && scalarSlots.contains(inst.operands[0])) {
                const uint32_t slot = inst.operands[0];
                const uint32_t val = resolveReplacement(replacements, inst.operands[1]);
                reaching[slot] = val;
                if (slotBlocks[slot].size() <= 1u) {
                    changed = true;
                    continue;
                }
            } else if (inst.opcode == SSAOpcode::Load && !inst.operands.empty()
                && scalarSlots.contains(inst.operands[0])) {
                const uint32_t slot = inst.operands[0];
                const auto rit = reaching.find(slot);
                if (rit != reaching.end()) {
                    replacements[inst.id] = rit->second;
                    changed = true;
                    continue;
                }
            }
            rewritten.push_back(std::move(inst));
        }
        bb.instructions = std::move(rewritten);
    }

    rewriteOperands(fn, replacements);

    // Count promoted allocas whose stores and loads were completely eliminated.
    std::unordered_set<uint32_t> remainingSlotUses;
    for (const SSABasicBlock& bb : fn.blocks) {
        for (const SSAInstruction& inst : bb.instructions) {
            if (inst.opcode != SSAOpcode::Alloca) {
                for (uint32_t op : inst.operands) {
                    remainingSlotUses.insert(op);
                }
            }
        }
    }
    for (SSABasicBlock& bb : fn.blocks) {
        std::vector<SSAInstruction> kept;
        kept.reserve(bb.instructions.size());
        for (SSAInstruction& inst : bb.instructions) {
            if (inst.opcode == SSAOpcode::Alloca && scalarSlots.contains(inst.id)
                && !remainingSlotUses.contains(inst.id)) {
                ++stats.promotedAllocas;
                changed = true;
                continue;
            }
            kept.push_back(std::move(inst));
        }
        bb.instructions = std::move(kept);
    }
    return changed;
}

bool SSAOptimizer::runConstFold(SSAFunction& fn, SSAOptStats& stats)
{
    bool changed = false;
    std::unordered_map<uint32_t, int64_t> constValues;
    std::unordered_map<uint32_t, double> constFloats;
    std::unordered_map<uint32_t, uint32_t> replacements;

    auto decodeConstFloat = [](const SSAInstruction& inst) -> double {
        if (inst.type == TypeKind::Float32) {
            return static_cast<double>(std::bit_cast<float>(static_cast<uint32_t>(inst.immValue)));
        }
        return std::bit_cast<double>(static_cast<uint64_t>(inst.immValue));
    };
    auto encodeConstFloat = [](double v, TypeKind k) -> int64_t {
        if (k == TypeKind::Float32) {
            return static_cast<int64_t>(std::bit_cast<uint32_t>(static_cast<float>(v)));
        }
        return std::bit_cast<int64_t>(v);
    };

    for (SSABasicBlock& bb : fn.blocks) {
        for (SSAInstruction& inst : bb.instructions) {
            for (uint32_t& op : inst.operands) {
                op = resolveReplacement(replacements, op);
            }
            if (inst.opcode == SSAOpcode::ConstInt) {
                constValues[inst.id] = inst.immValue;
                continue;
            }
            if (inst.opcode == SSAOpcode::ConstFloat) {
                constFloats[inst.id] = decodeConstFloat(inst);
                continue;
            }
            if (inst.opcode == SSAOpcode::Cast && !inst.operands.empty()) {
                if (inst.isFloat || inst.srcIsFloat) {
                    if (inst.srcIsFloat && inst.isFloat) {
                        const auto fit = constFloats.find(inst.operands[0]);
                        if (fit != constFloats.end()) {
                            const double v = (inst.type == TypeKind::Float32)
                                ? static_cast<double>(static_cast<float>(fit->second))
                                : fit->second;
                            inst.opcode = SSAOpcode::ConstFloat;
                            inst.immValue = encodeConstFloat(v, inst.type);
                            inst.operands.clear();
                            constFloats[inst.id] = v;
                            ++stats.foldedConstants;
                            changed = true;
                        } else if (inst.sizeBytes == inst.srcSizeBytes) {
                            replacements[inst.id] = inst.operands[0];
                            ++stats.foldedConstants;
                            changed = true;
                        }
                    } else if (!inst.srcIsFloat && inst.isFloat) {
                        const auto iit = constValues.find(inst.operands[0]);
                        if (iit != constValues.end()) {
                            const double v = inst.srcUnsigned
                                ? static_cast<double>(static_cast<uint64_t>(iit->second))
                                : static_cast<double>(iit->second);
                            const double narrowed = (inst.type == TypeKind::Float32)
                                ? static_cast<double>(static_cast<float>(v))
                                : v;
                            inst.opcode = SSAOpcode::ConstFloat;
                            inst.immValue = encodeConstFloat(narrowed, inst.type);
                            inst.operands.clear();
                            constFloats[inst.id] = narrowed;
                            ++stats.foldedConstants;
                            changed = true;
                        }
                    } else if (inst.srcIsFloat && !inst.isFloat) {
                        const auto fit = constFloats.find(inst.operands[0]);
                        if (fit != constFloats.end()) {
                            int64_t iv = 0;
                            if (inst.type == TypeKind::Bool) {
                                iv = (fit->second != 0.0) ? 1 : 0;
                            } else if (inst.isUnsigned) {
                                iv = static_cast<int64_t>(static_cast<uint64_t>(fit->second));
                            } else {
                                iv = static_cast<int64_t>(fit->second);
                            }
                            iv = maskWidth(iv, inst.sizeBytes, inst.isUnsigned);
                            inst.opcode = SSAOpcode::ConstInt;
                            inst.immValue = iv;
                            inst.isFloat = false;
                            inst.srcIsFloat = false;
                            inst.operands.clear();
                            constValues[inst.id] = iv;
                            ++stats.foldedConstants;
                            changed = true;
                        }
                    }
                    continue;
                }
                const auto it = constValues.find(inst.operands[0]);
                if (it != constValues.end()) {
                    const int64_t folded = maskWidth(it->second, inst.sizeBytes, inst.isUnsigned);
                    inst.opcode = SSAOpcode::ConstInt;
                    inst.immValue = folded;
                    inst.operands.clear();
                    constValues[inst.id] = folded;
                    ++stats.foldedConstants;
                    changed = true;
                } else if (inst.operands.size() == 1u && inst.sizeBytes == inst.srcSizeBytes
                    && inst.isUnsigned == inst.srcUnsigned) {
                    replacements[inst.id] = inst.operands[0];
                    ++stats.foldedConstants;
                    changed = true;
                }
                continue;
            }
            if (inst.opcode == SSAOpcode::Unary && !inst.operands.empty()) {
                if (inst.isFloat) {
                    const auto fit = constFloats.find(inst.operands[0]);
                    if (fit != constFloats.end() && inst.unaryOp == UnaryOp::Negate) {
                        const double v = (inst.type == TypeKind::Float32)
                            ? static_cast<double>(-static_cast<float>(fit->second))
                            : -fit->second;
                        inst.opcode = SSAOpcode::ConstFloat;
                        inst.immValue = encodeConstFloat(v, inst.type);
                        inst.operands.clear();
                        constFloats[inst.id] = v;
                        ++stats.foldedConstants;
                        changed = true;
                    }
                    continue;
                }
                const auto it = constValues.find(inst.operands[0]);
                if (it != constValues.end()) {
                    int64_t v = it->second;
                    if (inst.unaryOp == UnaryOp::Negate) {
                        v = -v;
                    } else if (inst.unaryOp == UnaryOp::BitNot) {
                        v = ~v;
                    } else if (inst.unaryOp == UnaryOp::LogicalNot) {
                        v = (v == 0) ? 1 : 0;
                    }
                    v = maskWidth(v, inst.sizeBytes, inst.isUnsigned);
                    inst.opcode = SSAOpcode::ConstInt;
                    inst.immValue = v;
                    inst.operands.clear();
                    constValues[inst.id] = v;
                    ++stats.foldedConstants;
                    changed = true;
                }
                continue;
            }
            if (inst.opcode == SSAOpcode::Binary && inst.operands.size() >= 2u) {
                const uint32_t lhsId = inst.operands[0];
                const uint32_t rhsId = inst.operands[1];
                if (inst.isFloat || inst.srcIsFloat) {
                    const auto flit = constFloats.find(lhsId);
                    const auto frit = constFloats.find(rhsId);
                    if (flit != constFloats.end() && frit != constFloats.end()) {
                        const double lv = flit->second;
                        const double rv = frit->second;
                        if (inst.srcIsFloat) {
                            bool cmpRes = false;
                            bool canCmp = true;
                            switch (inst.binaryOp) {
                            case BinaryOp::Eq:
                                cmpRes = (lv == rv);
                                break;
                            case BinaryOp::Ne:
                                cmpRes = (lv != rv);
                                break;
                            case BinaryOp::Lt:
                                cmpRes = (lv < rv);
                                break;
                            case BinaryOp::Le:
                                cmpRes = (lv <= rv);
                                break;
                            case BinaryOp::Gt:
                                cmpRes = (lv > rv);
                                break;
                            case BinaryOp::Ge:
                                cmpRes = (lv >= rv);
                                break;
                            default:
                                canCmp = false;
                                break;
                            }
                            if (canCmp) {
                                const int64_t iv = cmpRes ? 1 : 0;
                                inst.opcode = SSAOpcode::ConstInt;
                                inst.immValue = iv;
                                inst.isFloat = false;
                                inst.srcIsFloat = false;
                                inst.operands.clear();
                                constValues[inst.id] = iv;
                                ++stats.foldedConstants;
                                changed = true;
                            }
                        } else {
                            double res = 0.0;
                            bool canFold = true;
                            if (inst.type == TypeKind::Float32) {
                                const float fl = static_cast<float>(lv);
                                const float fr = static_cast<float>(rv);
                                switch (inst.binaryOp) {
                                case BinaryOp::Add:
                                    res = static_cast<double>(fl + fr);
                                    break;
                                case BinaryOp::Sub:
                                    res = static_cast<double>(fl - fr);
                                    break;
                                case BinaryOp::Mul:
                                    res = static_cast<double>(fl * fr);
                                    break;
                                case BinaryOp::Div:
                                    if (fr == 0.0f) {
                                        canFold = false;
                                    } else {
                                        res = static_cast<double>(fl / fr);
                                    }
                                    break;
                                default:
                                    canFold = false;
                                    break;
                                }
                            } else {
                                switch (inst.binaryOp) {
                                case BinaryOp::Add:
                                    res = lv + rv;
                                    break;
                                case BinaryOp::Sub:
                                    res = lv - rv;
                                    break;
                                case BinaryOp::Mul:
                                    res = lv * rv;
                                    break;
                                case BinaryOp::Div:
                                    if (rv == 0.0) {
                                        canFold = false;
                                    } else {
                                        res = lv / rv;
                                    }
                                    break;
                                default:
                                    canFold = false;
                                    break;
                                }
                            }
                            if (canFold) {
                                inst.opcode = SSAOpcode::ConstFloat;
                                inst.immValue = encodeConstFloat(res, inst.type);
                                inst.operands.clear();
                                constFloats[inst.id] = res;
                                ++stats.foldedConstants;
                                changed = true;
                            }
                        }
                    }
                    continue;
                }
                const auto lit = constValues.find(lhsId);
                const auto rit = constValues.find(rhsId);
                if (lit != constValues.end() && rit != constValues.end()) {
                    const int64_t lv = lit->second;
                    const int64_t rv = rit->second;
                    const uint64_t ul = static_cast<uint64_t>(lv);
                    const uint64_t ur = static_cast<uint64_t>(rv);
                    bool canFold = true;
                    int64_t res = 0;
                    switch (inst.binaryOp) {
                    case BinaryOp::Add:
                        res = lv + rv;
                        break;
                    case BinaryOp::Sub:
                        res = lv - rv;
                        break;
                    case BinaryOp::Mul:
                        res = lv * rv;
                        break;
                    case BinaryOp::Div:
                        if (rv == 0 || (!inst.isUnsigned && lv == std::numeric_limits<int64_t>::min() && rv == -1)) {
                            canFold = false;
                        } else {
                            res = inst.isUnsigned ? static_cast<int64_t>(ul / ur) : (lv / rv);
                        }
                        break;
                    case BinaryOp::Mod:
                        if (rv == 0 || (!inst.isUnsigned && lv == std::numeric_limits<int64_t>::min() && rv == -1)) {
                            canFold = false;
                        } else {
                            res = inst.isUnsigned ? static_cast<int64_t>(ul % ur) : (lv % rv);
                        }
                        break;
                    case BinaryOp::BitAnd:
                        res = lv & rv;
                        break;
                    case BinaryOp::BitOr:
                        res = lv | rv;
                        break;
                    case BinaryOp::BitXor:
                        res = lv ^ rv;
                        break;
                    case BinaryOp::Shl:
                        res = static_cast<int64_t>(ul << (rv & 63));
                        break;
                    case BinaryOp::Shr:
                        res = inst.isUnsigned ? static_cast<int64_t>(ul >> (rv & 63)) : (lv >> (rv & 63));
                        break;
                    case BinaryOp::Eq:
                        res = (lv == rv) ? 1 : 0;
                        break;
                    case BinaryOp::Ne:
                        res = (lv != rv) ? 1 : 0;
                        break;
                    case BinaryOp::Lt:
                        res = (inst.isUnsigned ? (ul < ur) : (lv < rv)) ? 1 : 0;
                        break;
                    case BinaryOp::Le:
                        res = (inst.isUnsigned ? (ul <= ur) : (lv <= rv)) ? 1 : 0;
                        break;
                    case BinaryOp::Gt:
                        res = (inst.isUnsigned ? (ul > ur) : (lv > rv)) ? 1 : 0;
                        break;
                    case BinaryOp::Ge:
                        res = (inst.isUnsigned ? (ul >= ur) : (lv >= rv)) ? 1 : 0;
                        break;
                    default:
                        canFold = false;
                        break;
                    }
                    if (canFold) {
                        res = maskWidth(res, inst.sizeBytes, inst.isUnsigned);
                        inst.opcode = SSAOpcode::ConstInt;
                        inst.immValue = res;
                        inst.operands.clear();
                        constValues[inst.id] = res;
                        ++stats.foldedConstants;
                        changed = true;
                        continue;
                    }
                }

                // Algebraic simplifications preserve SSA dominance when reusing lhs or rhs.
                const bool lhsConst = (lit != constValues.end());
                const bool rhsConst = (rit != constValues.end());
                if ((inst.binaryOp == BinaryOp::Add && rhsConst && rit->second == 0)
                    || (inst.binaryOp == BinaryOp::Add && lhsConst && lit->second == 0)
                    || (inst.binaryOp == BinaryOp::Sub && rhsConst && rit->second == 0)
                    || (inst.binaryOp == BinaryOp::Mul && rhsConst && rit->second == 1)
                    || (inst.binaryOp == BinaryOp::Mul && lhsConst && lit->second == 1)
                    || (inst.binaryOp == BinaryOp::BitOr && rhsConst && rit->second == 0)
                    || (inst.binaryOp == BinaryOp::BitOr && lhsConst && lit->second == 0)
                    || (inst.binaryOp == BinaryOp::BitXor && rhsConst && rit->second == 0)
                    || (inst.binaryOp == BinaryOp::BitXor && lhsConst && lit->second == 0)
                    || ((inst.binaryOp == BinaryOp::Shl || inst.binaryOp == BinaryOp::Shr) && rhsConst && rit->second == 0)) {
                    const uint32_t keptOp = (rhsConst && ((inst.binaryOp == BinaryOp::Add && rit->second == 0) || (inst.binaryOp == BinaryOp::Sub && rit->second == 0) || (inst.binaryOp == BinaryOp::Mul && rit->second == 1) || (inst.binaryOp == BinaryOp::BitOr && rit->second == 0) || (inst.binaryOp == BinaryOp::BitXor && rit->second == 0) || (inst.binaryOp == BinaryOp::Shl && rit->second == 0) || (inst.binaryOp == BinaryOp::Shr && rit->second == 0)))
                        ? lhsId
                        : rhsId;
                    replacements[inst.id] = keptOp;
                    ++stats.foldedConstants;
                    changed = true;
                } else if (((inst.binaryOp == BinaryOp::Mul || inst.binaryOp == BinaryOp::BitAnd)
                               && ((rhsConst && rit->second == 0) || (lhsConst && lit->second == 0)))
                    || ((inst.binaryOp == BinaryOp::Sub || inst.binaryOp == BinaryOp::BitXor) && lhsId == rhsId)) {
                    inst.opcode = SSAOpcode::ConstInt;
                    inst.immValue = 0;
                    inst.operands.clear();
                    constValues[inst.id] = 0;
                    ++stats.foldedConstants;
                    changed = true;
                }
                continue;
            }
            if (inst.opcode == SSAOpcode::CondBranch && !inst.operands.empty()) {
                const auto it = constValues.find(inst.operands[0]);
                if (it != constValues.end()) {
                    const uint32_t target = (it->second != 0) ? inst.targetBlockA : inst.targetBlockB;
                    inst.opcode = SSAOpcode::Branch;
                    inst.operands.clear();
                    inst.targetBlockA = target;
                    inst.targetBlockB = 0;
                    ++stats.foldedConstants;
                    changed = true;
                }
            }
        }
    }

    rewriteOperands(fn, replacements);
    return changed;
}

bool SSAOptimizer::runLocalCSE(SSAFunction& fn, SSAOptStats& stats)
{
    bool changed = false;
    std::unordered_map<uint32_t, uint32_t> replacements;

    for (SSABasicBlock& bb : fn.blocks) {
        std::unordered_map<std::string, uint32_t> seen;
        std::vector<SSAInstruction> kept;
        kept.reserve(bb.instructions.size());

        for (SSAInstruction inst : bb.instructions) {
            for (uint32_t& op : inst.operands) {
                op = resolveReplacement(replacements, op);
            }
            if (isPureCseCandidate(inst)) {
                const std::string key = buildCseKey(inst);
                const auto it = seen.find(key);
                if (it != seen.end()) {
                    replacements[inst.id] = it->second;
                    ++stats.cseEliminated;
                    changed = true;
                    continue;
                }
                seen[key] = inst.id;
            }
            kept.push_back(std::move(inst));
        }
        bb.instructions = std::move(kept);
    }

    rewriteOperands(fn, replacements);
    return changed;
}

bool SSAOptimizer::runInline(SSAModule& module, SSAOptStats& stats)
{
    std::unordered_map<std::string, SSAFunction> calleeCopies;
    for (const SSAFunction& fn : module.functions) {
        if (isInlineCandidate(fn)) {
            calleeCopies[fn.symbolName] = fn;
        }
    }
    if (calleeCopies.empty()) {
        return false;
    }

    bool changed = false;
    for (SSAFunction& caller : module.functions) {
        if (!caller.hasBody || caller.hasExceptionHandling || caller.blocks.empty()) {
            continue;
        }
        std::unordered_map<uint32_t, uint32_t> replacements;
        for (SSABasicBlock& bb : caller.blocks) {
            std::vector<SSAInstruction> rewritten;
            rewritten.reserve(bb.instructions.size());

            for (SSAInstruction& inst : bb.instructions) {
                for (uint32_t& op : inst.operands) {
                    op = resolveReplacement(replacements, op);
                }
                if (inst.opcode != SSAOpcode::Call || inst.callee == caller.symbolName) {
                    rewritten.push_back(std::move(inst));
                    continue;
                }
                const auto cit = calleeCopies.find(inst.callee);
                if (cit == calleeCopies.end() || inst.operands.size() != cit->second.paramTypes.size()) {
                    rewritten.push_back(std::move(inst));
                    continue;
                }

                const SSAFunction& callee = cit->second;
                std::unordered_map<uint32_t, uint32_t> localMap;
                uint32_t returnMappedId = 0;
                bool hasReturnVal = false;

                for (const SSABasicBlock& cbb : callee.blocks) {
                    for (const SSAInstruction& cinst : cbb.instructions) {
                        if (cinst.opcode == SSAOpcode::Param) {
                            const size_t pIdx = static_cast<size_t>(cinst.immValue);
                            localMap[cinst.id] = inst.operands[pIdx];
                            continue;
                        }
                        if (cinst.opcode == SSAOpcode::Return) {
                            if (!cinst.operands.empty()) {
                                returnMappedId = localMap.contains(cinst.operands[0])
                                    ? localMap[cinst.operands[0]]
                                    : cinst.operands[0];
                                hasReturnVal = true;
                            }
                            continue;
                        }
                        SSAInstruction cloned = cinst;
                        if (cloned.hasResult) {
                            cloned.id = caller.nextValueId++;
                            localMap[cinst.id] = cloned.id;
                        }
                        for (uint32_t& op : cloned.operands) {
                            if (localMap.contains(op)) {
                                op = localMap[op];
                            }
                        }
                        rewritten.push_back(std::move(cloned));
                    }
                }

                if (inst.hasResult) {
                    if (hasReturnVal) {
                        replacements[inst.id] = returnMappedId;
                    } else {
                        SSAInstruction zeroDef;
                        zeroDef.id = inst.id;
                        zeroDef.opcode = SSAOpcode::ConstInt;
                        zeroDef.type = inst.type;
                        zeroDef.immValue = 0;
                        zeroDef.hasResult = true;
                        zeroDef.sizeBytes = inst.sizeBytes;
                        zeroDef.isUnsigned = inst.isUnsigned;
                        rewritten.push_back(std::move(zeroDef));
                    }
                }
                ++stats.inlinedCalls;
                changed = true;
            }
            bb.instructions = std::move(rewritten);
        }
        rewriteOperands(caller, replacements);
    }
    return changed;
}

bool SSAOptimizer::runDCE(SSAFunction& fn, SSAOptStats& stats)
{
    bool changedAny = false;
    while (true) {
        std::unordered_map<uint32_t, uint32_t> uses;
        for (const SSABasicBlock& bb : fn.blocks) {
            for (const SSAInstruction& inst : bb.instructions) {
                for (uint32_t op : inst.operands) {
                    ++uses[op];
                }
            }
        }

        bool roundChanged = false;
        for (SSABasicBlock& bb : fn.blocks) {
            std::vector<SSAInstruction> kept;
            kept.reserve(bb.instructions.size());
            for (SSAInstruction& inst : bb.instructions) {
                if (isDeadCodeCandidate(inst) && !uses.contains(inst.id)) {
                    ++stats.eliminatedInstructions;
                    roundChanged = true;
                    changedAny = true;
                    continue;
                }
                kept.push_back(std::move(inst));
            }
            bb.instructions = std::move(kept);
        }
        if (!roundChanged) {
            break;
        }
    }
    return changedAny;
}

bool SSAOptimizer::runCFGSimplify(SSAFunction& fn, SSAOptStats& stats)
{
    const size_t n = fn.blocks.size();
    if (n == 0) {
        return false;
    }

    std::vector<bool> reachable(n, false);
    std::vector<uint32_t> stack { 0 };
    reachable[0] = true;
    while (!stack.empty()) {
        const uint32_t b = stack.back();
        stack.pop_back();
        if (fn.blocks[b].instructions.empty()) {
            continue;
        }
        for (const SSAInstruction& inst : fn.blocks[b].instructions) {
            if ((inst.opcode == SSAOpcode::Call || inst.opcode == SSAOpcode::CallIndirect)
                && inst.unwindBlock < n && !reachable[inst.unwindBlock]) {
                reachable[inst.unwindBlock] = true;
                stack.push_back(inst.unwindBlock);
            }
        }
        const SSAInstruction& term = fn.blocks[b].instructions.back();
        if ((term.opcode == SSAOpcode::Branch || term.opcode == SSAOpcode::CondBranch)
            && term.targetBlockA < n && !reachable[term.targetBlockA]) {
            reachable[term.targetBlockA] = true;
            stack.push_back(term.targetBlockA);
        }
        if (term.opcode == SSAOpcode::CondBranch && term.targetBlockB < n && !reachable[term.targetBlockB]) {
            reachable[term.targetBlockB] = true;
            stack.push_back(term.targetBlockB);
        }
    }

    size_t keptCount = 0;
    for (bool r : reachable) {
        if (r) {
            ++keptCount;
        }
    }
    if (keptCount == n) {
        return false;
    }

    std::vector<uint32_t> remap(n, 0);
    std::vector<SSABasicBlock> newBlocks;
    newBlocks.reserve(keptCount);
    for (size_t i = 0; i < n; ++i) {
        if (reachable[i]) {
            remap[i] = static_cast<uint32_t>(newBlocks.size());
            newBlocks.push_back(std::move(fn.blocks[i]));
        } else {
            ++stats.removedBlocks;
        }
    }

    for (size_t i = 0; i < newBlocks.size(); ++i) {
        SSABasicBlock& bb = newBlocks[i];
        bb.id = static_cast<uint32_t>(i);
        bb.predecessors.clear();
        bb.successors.clear();
        for (SSAInstruction& inst : bb.instructions) {
            if (inst.opcode == SSAOpcode::Branch) {
                inst.targetBlockA = remap[inst.targetBlockA];
            } else if (inst.opcode == SSAOpcode::CondBranch) {
                inst.targetBlockA = remap[inst.targetBlockA];
                inst.targetBlockB = remap[inst.targetBlockB];
            }
            if ((inst.opcode == SSAOpcode::Call || inst.opcode == SSAOpcode::CallIndirect)
                && inst.unwindBlock < n) {
                inst.unwindBlock = remap[inst.unwindBlock];
            }
        }
    }

    for (SSABasicBlock& bb : newBlocks) {
        if (bb.instructions.empty()) {
            continue;
        }
        const SSAInstruction& term = bb.instructions.back();
        if (term.opcode == SSAOpcode::Branch) {
            bb.successors.push_back(term.targetBlockA);
            newBlocks[term.targetBlockA].predecessors.push_back(bb.id);
        } else if (term.opcode == SSAOpcode::CondBranch) {
            bb.successors.push_back(term.targetBlockA);
            bb.successors.push_back(term.targetBlockB);
            newBlocks[term.targetBlockA].predecessors.push_back(bb.id);
            newBlocks[term.targetBlockB].predecessors.push_back(bb.id);
        }
    }

    fn.blocks = std::move(newBlocks);
    return true;
}

} // namespace compiler
