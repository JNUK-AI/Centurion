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
#include <unordered_set>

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
        case SectionKind::InitArray:
            return X64Section::InitArray;
        case SectionKind::TData:
            return X64Section::TData;
        case SectionKind::TBss:
            return X64Section::TBss;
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

    /**
     * @brief Assigned SysV AMD64 register or stack location for one parameter or call argument.
     */
    struct SysVAssignedLoc {
        bool isAggregate { false }; ///< True for trivially copyable struct/union.
        bool onStack { false }; ///< True when passed on the stack.
        uint64_t sizeBytes { 8 }; ///< Byte size of the parameter/argument.
        uint32_t stackByteOffset { 0 }; ///< Byte offset in outgoing stack area or caller stack.
        uint8_t eightbyteCount { 1 }; ///< Number of register eightbytes (1 or 2).
        SysVArgClass ebClass[2] { SysVArgClass::Integer, SysVArgClass::NoClass }; ///< Class per eightbyte.
        int regIdx[2] { -1, -1 }; ///< Assigned GPR (0..5) or XMM (0..7) index per eightbyte.
    };

    /**
     * @brief Compute SysV AMD64 register and stack assignments for an ordered parameter list.
     * @param abis Ordered SysVParamABI descriptors (may be empty for legacy scalar calls).
     * @param fallbackTypes Fallback scalar TypeKinds when abis is shorter than argCount.
     * @param argCount Total number of arguments or parameters.
     * @param outIntUsed Receives total GPR argument registers consumed (0..6).
     * @param outFpUsed Receives total XMM argument registers consumed (0..8).
     * @param outTotalStackBytes Receives total stack argument byte size (8-byte aligned).
     * @return Vector of SysVAssignedLoc matching argCount.
     */
    std::vector<SysVAssignedLoc> computeSysVLocations(
        const std::vector<SysVParamABI>& abis,
        const std::vector<TypeKind>& fallbackTypes,
        size_t argCount,
        size_t& outIntUsed,
        size_t& outFpUsed,
        uint32_t& outTotalStackBytes)
    {
        std::vector<SysVAssignedLoc> locs(argCount);
        outIntUsed = 0u;
        outFpUsed = 0u;
        outTotalStackBytes = 0u;

        for (size_t i = 0; i < argCount; ++i) {
            SysVParamABI pAbi;
            if (i < abis.size()) {
                pAbi = abis[i];
            } else {
                const TypeKind k = i < fallbackTypes.size() ? fallbackTypes[i] : TypeKind::Int64;
                pAbi.argClass = isFloatKind(k) ? SysVArgClass::SSE : SysVArgClass::Integer;
                pAbi.sizeBytes = (k == TypeKind::Float32) ? 4u : 8u;
                pAbi.alignBytes = pAbi.sizeBytes;
                pAbi.eightbyteCount = 1u;
                pAbi.eightbytes[0] = pAbi.argClass;
            }

            SysVAssignedLoc& loc = locs[i];
            loc.isAggregate = pAbi.isAggregate && !pAbi.isNonTrivialForCalls;
            loc.sizeBytes = std::max<uint64_t>(1u, pAbi.sizeBytes);

            if (pAbi.isAggregate && pAbi.isMemory) {
                const uint32_t alignReq = static_cast<uint32_t>(std::max<uint64_t>(8u, pAbi.alignBytes));
                outTotalStackBytes = (outTotalStackBytes + alignReq - 1u) & ~(alignReq - 1u);
                loc.onStack = true;
                loc.stackByteOffset = outTotalStackBytes;
                outTotalStackBytes += align8(pAbi.sizeBytes);
                continue;
            }

            if (loc.isAggregate) {
                size_t needInt = 0u;
                size_t needFp = 0u;
                for (uint8_t eb = 0; eb < pAbi.eightbyteCount && eb < 2u; ++eb) {
                    if (pAbi.eightbytes[eb] == SysVArgClass::SSE) {
                        ++needFp;
                    } else if (pAbi.eightbytes[eb] == SysVArgClass::Integer) {
                        ++needInt;
                    }
                }
                // [SysV AMD64 ABI §3.2.3] If insufficient registers remain for all eightbytes, pass entire aggregate in MEMORY.
                if (outIntUsed + needInt <= 6u && outFpUsed + needFp <= 8u) {
                    loc.onStack = false;
                    loc.eightbyteCount = pAbi.eightbyteCount;
                    for (uint8_t eb = 0; eb < pAbi.eightbyteCount && eb < 2u; ++eb) {
                        loc.ebClass[eb] = pAbi.eightbytes[eb];
                        if (pAbi.eightbytes[eb] == SysVArgClass::SSE) {
                            loc.regIdx[eb] = static_cast<int>(outFpUsed++);
                        } else {
                            loc.regIdx[eb] = static_cast<int>(outIntUsed++);
                        }
                    }
                } else {
                    const uint32_t alignReq = static_cast<uint32_t>(std::max<uint64_t>(8u, pAbi.alignBytes));
                    outTotalStackBytes = (outTotalStackBytes + alignReq - 1u) & ~(alignReq - 1u);
                    loc.onStack = true;
                    loc.stackByteOffset = outTotalStackBytes;
                    outTotalStackBytes += align8(pAbi.sizeBytes);
                }
                continue;
            }

            const bool isFp = (pAbi.argClass == SysVArgClass::SSE);
            loc.eightbyteCount = 1u;
            loc.ebClass[0] = pAbi.argClass;
            if (isFp) {
                if (outFpUsed < 8u) {
                    loc.onStack = false;
                    loc.regIdx[0] = static_cast<int>(outFpUsed++);
                } else {
                    loc.onStack = true;
                    loc.stackByteOffset = outTotalStackBytes;
                    outTotalStackBytes += 8u;
                }
            } else {
                if (outIntUsed < 6u) {
                    loc.onStack = false;
                    loc.regIdx[0] = static_cast<int>(outIntUsed++);
                } else {
                    loc.onStack = true;
                    loc.stackByteOffset = outTotalStackBytes;
                    outTotalStackBytes += 8u;
                }
            }
        }
        return locs;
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

std::unordered_map<uint32_t, X64Register> LinearScanAllocator::allocate(const SSAFunction& fn)
{
    intervals_.clear();
    usedCalleeSaved_.clear();

    std::unordered_map<uint32_t, X64Register> regMap;
    if (!fn.hasBody || fn.blocks.empty() || fn.hasExceptionHandling) {
        return regMap;
    }

    const size_t numBlocks = fn.blocks.size();
    std::vector<uint32_t> blockStart(numBlocks, 0u);
    std::vector<uint32_t> blockEnd(numBlocks, 0u);
    std::vector<uint32_t> callIndices;
    std::unordered_set<uint32_t> forbidden;

    uint32_t curIdx = 0u;
    for (size_t b = 0; b < numBlocks; ++b) {
        blockStart[b] = curIdx;
        for (const SSAInstruction& inst : fn.blocks[b].instructions) {
            if (inst.opcode == SSAOpcode::InlineAsm) {
                return regMap;
            }
            if (inst.opcode == SSAOpcode::Call || inst.opcode == SSAOpcode::CallIndirect
                || inst.opcode == SSAOpcode::Resume) {
                callIndices.push_back(curIdx);
            }
            if (inst.hasResult) {
                if (inst.opcode == SSAOpcode::Alloca || inst.isFloat || isFloatKind(inst.type)
                    || inst.sizeBytes > 8u) {
                    forbidden.insert(inst.id);
                }
            }
            if (inst.opcode == SSAOpcode::Store && inst.isFloat && inst.operands.size() >= 2u) {
                forbidden.insert(inst.operands[1]);
            } else if (inst.opcode == SSAOpcode::Cast && inst.srcIsFloat && !inst.operands.empty()) {
                forbidden.insert(inst.operands[0]);
            } else if ((inst.opcode == SSAOpcode::Unary || inst.opcode == SSAOpcode::Binary)
                && (inst.isFloat || inst.srcIsFloat)) {
                for (uint32_t op : inst.operands) {
                    forbidden.insert(op);
                }
            } else if (inst.opcode == SSAOpcode::Return && (inst.isFloat || isFloatKind(fn.returnType))) {
                for (uint32_t op : inst.operands) {
                    forbidden.insert(op);
                }
            } else if (inst.opcode == SSAOpcode::Call || inst.opcode == SSAOpcode::CallIndirect) {
                const size_t firstArgOp = (inst.opcode == SSAOpcode::CallIndirect) ? 1u : 0u;
                const size_t tailOps = inst.hasAggRetDest ? 1u : 0u;
                const size_t argCount = inst.operands.size() > (firstArgOp + tailOps)
                    ? (inst.operands.size() - firstArgOp - tailOps)
                    : 0u;
                for (size_t ai = 0; ai < argCount; ++ai) {
                    const bool isSse = (ai < inst.callArgABIs.size())
                        ? (!inst.callArgABIs[ai].isAggregate && inst.callArgABIs[ai].argClass == SysVArgClass::SSE)
                        : (ai < inst.callArgTypes.size() && isFloatKind(inst.callArgTypes[ai]));
                    if (isSse) {
                        forbidden.insert(inst.operands[firstArgOp + ai]);
                    }
                }
            }
            ++curIdx;
        }
        blockEnd[b] = (curIdx > blockStart[b]) ? (curIdx - 1u) : blockStart[b];
    }

    std::unordered_map<uint32_t, size_t> ivIndex;
    curIdx = 0u;
    for (size_t b = 0; b < numBlocks; ++b) {
        for (const SSAInstruction& inst : fn.blocks[b].instructions) {
            if (inst.hasResult && !forbidden.contains(inst.id)) {
                LiveInterval iv;
                iv.vreg = inst.id;
                iv.startIdx = curIdx;
                iv.endIdx = curIdx;
                ivIndex[inst.id] = intervals_.size();
                intervals_.push_back(iv);
            }
            for (uint32_t op : inst.operands) {
                const auto it = ivIndex.find(op);
                if (it != ivIndex.end() && curIdx > intervals_[it->second].endIdx) {
                    intervals_[it->second].endIdx = curIdx;
                }
            }
            ++curIdx;
        }
    }

    // Extend live ranges across loop back-edges so loop-carried values stay live.
    bool extended = true;
    while (extended) {
        extended = false;
        for (size_t b = 0; b < numBlocks; ++b) {
            if (fn.blocks[b].instructions.empty()) {
                continue;
            }
            const SSAInstruction& term = fn.blocks[b].instructions.back();
            auto extendForTarget = [&](uint32_t dstBlock) {
                if (dstBlock < numBlocks && dstBlock <= b) {
                    const uint32_t loopStart = blockStart[dstBlock];
                    const uint32_t loopEnd = blockEnd[b];
                    for (LiveInterval& iv : intervals_) {
                        if (iv.startIdx < loopEnd && iv.endIdx >= loopStart && iv.endIdx < loopEnd) {
                            iv.endIdx = loopEnd;
                            extended = true;
                        }
                    }
                }
            };
            if (term.opcode == SSAOpcode::Branch) {
                extendForTarget(term.targetBlockA);
            } else if (term.opcode == SSAOpcode::CondBranch) {
                extendForTarget(term.targetBlockA);
                extendForTarget(term.targetBlockB);
            }
        }
    }

    std::vector<LiveInterval> activeCandidates;
    activeCandidates.reserve(intervals_.size());
    for (LiveInterval& iv : intervals_) {
        if (iv.startIdx == iv.endIdx) {
            continue;
        }
        for (uint32_t cIdx : callIndices) {
            if (cIdx > iv.startIdx && cIdx < iv.endIdx) {
                iv.crossesCall = true;
                break;
            }
        }
        activeCandidates.push_back(iv);
    }
    intervals_ = std::move(activeCandidates);

    std::sort(intervals_.begin(), intervals_.end(), [](const LiveInterval& a, const LiveInterval& b) {
        if (a.startIdx != b.startIdx) {
            return a.startIdx < b.startIdx;
        }
        return a.vreg < b.vreg;
    });

    std::vector<X64Register> freeRegs {
        X64Register::R15,
        X64Register::R14,
        X64Register::R13,
        X64Register::R12,
        X64Register::RBX
    };
    std::vector<size_t> active;

    for (size_t i = 0; i < intervals_.size(); ++i) {
        LiveInterval& cur = intervals_[i];
        std::vector<size_t> stillActive;
        stillActive.reserve(active.size());
        for (size_t actIdx : active) {
            if (intervals_[actIdx].endIdx < cur.startIdx) {
                freeRegs.push_back(intervals_[actIdx].physReg);
            } else {
                stillActive.push_back(actIdx);
            }
        }
        active = std::move(stillActive);

        if (!freeRegs.empty()) {
            cur.physReg = freeRegs.back();
            freeRegs.pop_back();
            cur.allocated = true;
            active.push_back(i);
        } else if (!active.empty()) {
            size_t spillPos = 0u;
            for (size_t a = 1u; a < active.size(); ++a) {
                if (intervals_[active[a]].endIdx > intervals_[active[spillPos]].endIdx) {
                    spillPos = a;
                }
            }
            LiveInterval& spill = intervals_[active[spillPos]];
            if (spill.endIdx > cur.endIdx) {
                cur.physReg = spill.physReg;
                cur.allocated = true;
                spill.allocated = false;
                active[spillPos] = i;
            }
        }
    }

    static constexpr std::array<X64Register, 5> kCalleeSavedOrder = {
        X64Register::RBX,
        X64Register::R12,
        X64Register::R13,
        X64Register::R14,
        X64Register::R15
    };
    std::unordered_set<uint8_t> usedSet;
    for (const LiveInterval& iv : intervals_) {
        if (iv.allocated) {
            regMap[iv.vreg] = iv.physReg;
            usedSet.insert(static_cast<uint8_t>(iv.physReg));
        }
    }
    for (X64Register r : kCalleeSavedOrder) {
        if (usedSet.contains(static_cast<uint8_t>(r))) {
            usedCalleeSaved_.push_back(r);
        }
    }

    return regMap;
}

const std::vector<X64Register>& LinearScanAllocator::usedCalleeSaved() const
{
    return usedCalleeSaved_;
}

X64Machine::X64Machine(const TargetInfo& target)
    : target_(target)
{
}

X64Module X64Machine::lower(const SSAModule& ssa) const
{
    X64Module mir;
    mir.relocationModel = target_.codeModel;
    mir.functionSections = target_.functionSections;
    mir.weakUndefSymbols = ssa.weakUndefSymbols;
    const std::unordered_set<std::string> weakUndefSet(
        ssa.weakUndefSymbols.begin(), ssa.weakUndefSymbols.end());
    mir.globals.reserve(ssa.globals.size());
    for (const SSAGlobal& g : ssa.globals) {
        mir.globals.push_back(X64Global {
            g.symbolName,
            toX64Section(g.section),
            g.sizeBytes,
            g.alignBytes,
            g.bytes,
            g.relocations,
            g.comdatGroup,
            g.isWeak,
            g.isLocal });
    }

    for (const SSAFunction& ssaFn : ssa.functions) {
        X64Function x64Fn;
        x64Fn.symbolName = ssaFn.symbolName;
        x64Fn.hasBody = ssaFn.hasBody;
        x64Fn.usesRedZone = false;
        x64Fn.comdatGroup = ssaFn.comdatGroup;
        x64Fn.isWeak = ssaFn.isWeak;
        x64Fn.isLocal = ssaFn.isLocal;

        if (!ssaFn.hasBody) {
            mir.functions.push_back(std::move(x64Fn));
            continue;
        }

        LinearScanAllocator regAlloc;
        const std::unordered_map<uint32_t, X64Register> regMap = regAlloc.allocate(ssaFn);
        const std::vector<X64Register>& savedRegs = regAlloc.usedCalleeSaved();

        // Assign RBP-relative stack slots: dedicated slots for Allocas, reused 8-byte slots for spilled temporaries.
        std::unordered_map<uint32_t, int32_t> valueOffsets;
        uint32_t allocatedBelowRbp = 0;

        // Pass 1: dedicate permanent slots for every Alloca so address-taken storage never aliases.
        for (const SSABasicBlock& bb : ssaFn.blocks) {
            for (const SSAInstruction& inst : bb.instructions) {
                if (inst.hasResult && inst.opcode == SSAOpcode::Alloca && !regMap.contains(inst.id)) {
                    const uint32_t slotBytes = (inst.sizeBytes > 8) ? align8(inst.sizeBytes) : 8u;
                    allocatedBelowRbp += slotBytes;
                    valueOffsets[inst.id] = -static_cast<int32_t>(allocatedBelowRbp);
                }
            }
        }

        // Pass 2: linear-scan 8-byte spill-slot coloring for non-Alloca SSA temporaries.
        {
            struct SpillInterval {
                uint32_t vreg { 0 };
                uint32_t startIdx { 0 };
                uint32_t endIdx { 0 };
                bool hasBackwardUse { false };
            };
            const size_t numBlocks = ssaFn.blocks.size();
            std::vector<uint32_t> blockStart(numBlocks, 0u);
            std::vector<uint32_t> blockEnd(numBlocks, 0u);
            std::vector<SpillInterval> spillIntervals;
            std::unordered_map<uint32_t, size_t> spillIdxMap;

            // Pass 2a: record block boundaries and definition sites for every spilled non-Alloca vreg.
            uint32_t curIdx = 0u;
            for (size_t b = 0; b < numBlocks; ++b) {
                blockStart[b] = curIdx;
                for (const SSAInstruction& inst : ssaFn.blocks[b].instructions) {
                    if (inst.hasResult && inst.opcode != SSAOpcode::Alloca && !regMap.contains(inst.id)) {
                        spillIdxMap[inst.id] = spillIntervals.size();
                        spillIntervals.push_back(SpillInterval { inst.id, curIdx, curIdx, false });
                    }
                    ++curIdx;
                }
                blockEnd[b] = (curIdx > blockStart[b]) ? (curIdx - 1u) : blockStart[b];
            }

            // Pass 2b: widen intervals for all uses, including uses earlier in block order than defs.
            curIdx = 0u;
            for (size_t b = 0; b < numBlocks; ++b) {
                for (const SSAInstruction& inst : ssaFn.blocks[b].instructions) {
                    for (uint32_t op : inst.operands) {
                        const auto it = spillIdxMap.find(op);
                        if (it != spillIdxMap.end()) {
                            SpillInterval& iv = spillIntervals[it->second];
                            if (curIdx > iv.endIdx) {
                                iv.endIdx = curIdx;
                            }
                            if (curIdx < iv.startIdx) {
                                iv.startIdx = curIdx;
                                iv.hasBackwardUse = true;
                            }
                        }
                    }
                    ++curIdx;
                }
            }

            // Extend spilled live ranges across backward CFG edges (loops) and unwind edges.
            bool changed = true;
            while (changed && !spillIntervals.empty()) {
                changed = false;
                for (size_t b = 0; b < numBlocks; ++b) {
                    const auto& insts = ssaFn.blocks[b].instructions;
                    if (insts.empty()) {
                        continue;
                    }
                    auto extendEdge = [&](uint32_t dstBlock) {
                        if (dstBlock < numBlocks && dstBlock <= b) {
                            const uint32_t lo = blockStart[dstBlock];
                            const uint32_t hi = blockEnd[b];
                            for (SpillInterval& iv : spillIntervals) {
                                if (((iv.startIdx < lo) || (iv.hasBackwardUse && iv.startIdx <= hi))
                                    && iv.endIdx >= lo && iv.endIdx < hi) {
                                    iv.endIdx = hi;
                                    changed = true;
                                }
                            }
                        } else if (ssaFn.hasExceptionHandling && dstBlock < numBlocks && dstBlock > b) {
                            const uint32_t lo = blockStart[b];
                            const uint32_t hi = blockEnd[dstBlock];
                            for (SpillInterval& iv : spillIntervals) {
                                if (iv.startIdx <= blockEnd[b] && iv.endIdx >= lo && iv.endIdx < hi) {
                                    iv.endIdx = hi;
                                    changed = true;
                                }
                            }
                        }
                    };
                    for (const SSAInstruction& inst : insts) {
                        if (inst.unwindBlock != 0xFFFFFFFFu) {
                            extendEdge(inst.unwindBlock);
                        }
                    }
                    const SSAInstruction& term = insts.back();
                    if (term.opcode == SSAOpcode::Branch) {
                        extendEdge(term.targetBlockA);
                    } else if (term.opcode == SSAOpcode::CondBranch) {
                        extendEdge(term.targetBlockA);
                        extendEdge(term.targetBlockB);
                    }
                }
            }

            std::sort(spillIntervals.begin(), spillIntervals.end(), [](const SpillInterval& a, const SpillInterval& b) {
                if (a.startIdx != b.startIdx) {
                    return a.startIdx < b.startIdx;
                }
                if (a.endIdx != b.endIdx) {
                    return a.endIdx < b.endIdx;
                }
                return a.vreg < b.vreg;
            });

            std::vector<std::pair<uint32_t, int32_t>> activeSlots; // (endIdx, rbpOffset)
            std::vector<int32_t> freeSlots;
            for (const SpillInterval& iv : spillIntervals) {
                // Expire strictly before cur.startIdx so def and last-use in one instruction never alias.
                size_t writeIdx = 0;
                for (size_t i = 0; i < activeSlots.size(); ++i) {
                    if (activeSlots[i].first < iv.startIdx) {
                        freeSlots.push_back(activeSlots[i].second);
                    } else {
                        activeSlots[writeIdx++] = activeSlots[i];
                    }
                }
                activeSlots.resize(writeIdx);

                int32_t offset = 0;
                if (!freeSlots.empty()) {
                    offset = freeSlots.back();
                    freeSlots.pop_back();
                } else {
                    allocatedBelowRbp += 8u;
                    offset = -static_cast<int32_t>(allocatedBelowRbp);
                }
                valueOffsets[iv.vreg] = offset;
                activeSlots.emplace_back(iv.endIdx, offset);
            }
        }

        // [SysV AMD64 ABI §3.5.7] Reserve 176-byte Register Save Area for variadic functions.
        int32_t rsaRbpOffset = 0;
        if (ssaFn.isVariadic) {
            allocatedBelowRbp = align16(allocatedBelowRbp) + 176u;
            rsaRbpOffset = -static_cast<int32_t>(allocatedBelowRbp);
        }

        int32_t ehSelectorOff = 0;
        if (ssaFn.hasExceptionHandling) {
            allocatedBelowRbp += 8u;
            ehSelectorOff = -static_cast<int32_t>(allocatedBelowRbp);
        }

        std::vector<int32_t> calleeSaveOffsets;
        calleeSaveOffsets.reserve(savedRegs.size());
        for (size_t i = 0; i < savedRegs.size(); ++i) {
            allocatedBelowRbp += 8u;
            calleeSaveOffsets.push_back(-static_cast<int32_t>(allocatedBelowRbp));
        }

        x64Fn.frameSizeBytes = align16(allocatedBelowRbp);
        size_t internalLabelSeq = 0;

        auto emitInst = [&](X64Instruction inst) {
            x64Fn.instructions.push_back(std::move(inst));
        };

        auto loadValue = [&](uint32_t id) -> X64Operand {
            const auto it = regMap.find(id);
            if (it != regMap.end()) {
                return X64Operand::makeReg(it->second);
            }
            return X64Operand::makeMem(X64Register::RBP, valueOffsets[id]);
        };

        auto storeValue = [&](uint32_t id, X64Register srcReg) {
            const auto it = regMap.find(id);
            const X64Operand dst = (it != regMap.end())
                ? X64Operand::makeReg(it->second)
                : X64Operand::makeMem(X64Register::RBP, valueOffsets[id]);
            emitInst(X64Instruction {
                X64Mnemonic::Mov,
                X64Width::Bits64,
                { },
                dst,
                X64Operand::makeReg(srcReg),
                RelocationKind::None });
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
            for (size_t i = savedRegs.size(); i-- > 0;) {
                emitInst(X64Instruction {
                    X64Mnemonic::Mov,
                    X64Width::Bits64,
                    { },
                    X64Operand::makeReg(savedRegs[i]),
                    X64Operand::makeMem(X64Register::RBP, calleeSaveOffsets[i]),
                    RelocationKind::None });
            }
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
        for (size_t i = 0; i < savedRegs.size(); ++i) {
            emitInst(X64Instruction {
                X64Mnemonic::Mov,
                X64Width::Bits64,
                { },
                X64Operand::makeMem(X64Register::RBP, calleeSaveOffsets[i]),
                X64Operand::makeReg(savedRegs[i]),
                RelocationKind::None });
        }

        if (ssaFn.isVariadic) {
            // [SysV AMD64 ABI §3.5.7] Save 6 GPRs and conditionally 8 XMM registers into RSA.
            for (size_t ri = 0; ri < 6u; ++ri) {
                emitInst(X64Instruction {
                    X64Mnemonic::Mov,
                    X64Width::Bits64,
                    { },
                    X64Operand::makeMem(X64Register::RBP, rsaRbpOffset + static_cast<int32_t>(ri * 8u)),
                    X64Operand::makeReg(sysVArgRegister(ri)),
                    RelocationKind::None });
            }
            const std::string skipXmmLbl = blockLabel(ssaFn.symbolName, 0) + ".va_skip_xmm";
            emitInst(X64Instruction {
                X64Mnemonic::Test,
                X64Width::Bits32,
                { },
                X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeReg(X64Register::RAX),
                RelocationKind::None });
            emitInst(X64Instruction {
                X64Mnemonic::Jcc,
                X64Width::Bits64,
                X64Condition::Equal,
                X64Operand::makeLabel(skipXmmLbl),
                { },
                RelocationKind::None });
            for (size_t xi = 0; xi < 8u; ++xi) {
                emitInst(X64Instruction {
                    X64Mnemonic::Movsd,
                    X64Width::Bits64,
                    { },
                    X64Operand::makeMem(X64Register::RBP, rsaRbpOffset + 48 + static_cast<int32_t>(xi * 16u)),
                    X64Operand::makeXmm(sysVFloatArgRegister(xi)),
                    RelocationKind::None });
            }
            emitInst(X64Instruction {
                X64Mnemonic::Label,
                X64Width::Bits64,
                { },
                X64Operand::makeLabel(skipXmmLbl),
                { },
                RelocationKind::None });
        }

        // Precompute SysV ABI register/stack slot assignment for every function parameter.
        size_t fixedIntRegs = 0u;
        size_t fixedFpRegs = 0u;
        uint32_t fixedStackBytes = 0u;
        const std::vector<SysVAssignedLoc> paramLocs = computeSysVLocations(
            ssaFn.paramABIs,
            ssaFn.paramTypes,
            ssaFn.paramTypes.size(),
            fixedIntRegs,
            fixedFpRegs,
            fixedStackBytes);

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
                    storeValue(inst.id, X64Register::RAX);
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
                    const SysVAssignedLoc loc = paramIdx < paramLocs.size()
                        ? paramLocs[paramIdx]
                        : SysVAssignedLoc { };
                    if (loc.isAggregate && !inst.hasResult) {
                        const int32_t slotOff = valueOffsets[inst.operands[0]];
                        if (loc.onStack) {
                            const int32_t callerBase = 16 + static_cast<int32_t>(loc.stackByteOffset);
                            const uint64_t copyEnd = align8(loc.sizeBytes);
                            for (uint64_t off = 0u; off < copyEnd; off += 8u) {
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RAX),
                                    X64Operand::makeMem(X64Register::RBP, callerBase + static_cast<int32_t>(off)),
                                    RelocationKind::None });
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeMem(X64Register::RBP, slotOff + static_cast<int32_t>(off)),
                                    X64Operand::makeReg(X64Register::RAX),
                                    RelocationKind::None });
                            }
                        } else {
                            for (uint8_t eb = 0; eb < loc.eightbyteCount && eb < 2u; ++eb) {
                                const int32_t dstOff = slotOff + static_cast<int32_t>(eb * 8u);
                                if (loc.ebClass[eb] == SysVArgClass::SSE) {
                                    emitInst(X64Instruction {
                                        X64Mnemonic::Movsd,
                                        X64Width::Bits64,
                                        { },
                                        X64Operand::makeMem(X64Register::RBP, dstOff),
                                        X64Operand::makeXmm(sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[eb]))),
                                        RelocationKind::None });
                                } else {
                                    emitInst(X64Instruction {
                                        X64Mnemonic::Mov,
                                        X64Width::Bits64,
                                        { },
                                        X64Operand::makeMem(X64Register::RBP, dstOff),
                                        X64Operand::makeReg(sysVArgRegister(static_cast<size_t>(loc.regIdx[eb]))),
                                        RelocationKind::None });
                                }
                            }
                        }
                        break;
                    }
                    const bool isFp = (loc.ebClass[0] == SysVArgClass::SSE);
                    if (isFp) {
                        const X64Mnemonic movFp = (inst.sizeBytes == 4) ? X64Mnemonic::Movss : X64Mnemonic::Movsd;
                        if (!loc.onStack && loc.regIdx[0] >= 0) {
                            const X64XmmReg xmmArg = sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[0]));
                            emitInst(X64Instruction {
                                movFp,
                                widthFromBytes(inst.sizeBytes),
                                { },
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                                X64Operand::makeXmm(xmmArg),
                                RelocationKind::None });
                        } else {
                            const int32_t callerOffset = 16 + static_cast<int32_t>(loc.stackByteOffset);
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
                    if (!loc.onStack && loc.regIdx[0] >= 0) {
                        const X64Register argReg = sysVArgRegister(static_cast<size_t>(loc.regIdx[0]));
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeReg(argReg),
                            RelocationKind::None });
                    } else {
                        const int32_t callerOffset = 16 + static_cast<int32_t>(loc.stackByteOffset);
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeMem(X64Register::RBP, callerOffset),
                            RelocationKind::None });
                    }
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    storeValue(inst.id, X64Register::RAX);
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
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::Store: {
                    const int32_t slotOff = valueOffsets[inst.operands[0]];
                    if (inst.isFloat) {
                        const int32_t valOff = valueOffsets[inst.operands[1]];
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
                        loadValue(inst.operands[1]),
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
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::GlobalAddr:
                    if (inst.isThreadLocal) {
                        // [SysV AMD64 TLS] Local-exec: load %fs:0 thread pointer, then add symbol@TPOFF32.
                        emitInst(X64Instruction {
                            X64Mnemonic::MovFsBase,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            { },
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::AddTpoff32,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeRipSymbol(inst.callee),
                            RelocationKind::Tpoff32 });
                    } else if ((target_.isPic || weakUndefSet.contains(inst.callee)) && inst.callee.rfind(".L", 0) != 0) {
                        emitInst(X64Instruction {
                            X64Mnemonic::LeaRip,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeRipSymbol(inst.callee),
                            RelocationKind::GotPcRel });
                    } else {
                        emitInst(X64Instruction {
                            X64Mnemonic::LeaRip,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RAX),
                            X64Operand::makeRipSymbol(inst.callee),
                            RelocationKind::PC32 });
                    }
                    storeValue(inst.id, X64Register::RAX);
                    break;
                case SSAOpcode::LoadMem: {
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RCX),
                        loadValue(inst.operands[0]),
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
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::StoreMem: {
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RCX),
                        loadValue(inst.operands[0]),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        loadValue(inst.operands[1]),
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
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), loadValue(inst.operands[0]), RelocationKind::None });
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
                        storeValue(inst.id, X64Register::RAX);
                        break;
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        loadValue(inst.operands[0]),
                        RelocationKind::None });
                    if (inst.type == TypeKind::Bool) {
                        emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::NotEqual, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    } else {
                        emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    }
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::Unary: {
                    if (inst.isFloat && inst.unaryOp == UnaryOp::Negate) {
                        const int32_t opOff = valueOffsets[inst.operands[0]];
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
                        loadValue(inst.operands[0]),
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
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::Binary: {
                    if (inst.isFloat || inst.srcIsFloat) {
                        const int32_t lhsOff = valueOffsets[inst.operands[0]];
                        const int32_t rhsOff = valueOffsets[inst.operands[1]];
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
                            storeValue(inst.id, X64Register::RAX);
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
                        loadValue(inst.operands[0]),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RCX),
                        loadValue(inst.operands[1]),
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
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::Call:
                case SSAOpcode::CallIndirect: {
                    const bool isIndirect = (inst.opcode == SSAOpcode::CallIndirect);
                    const size_t firstArgOp = isIndirect ? 1u : 0u;
                    const size_t tailOps = inst.hasAggRetDest ? 1u : 0u;
                    const size_t argCount = inst.operands.size() > (firstArgOp + tailOps)
                        ? (inst.operands.size() - firstArgOp - tailOps)
                        : 0u;

                    // [SysV AMD64 ABI §3.2.2-§3.2.3] Separate GPR/XMM banks + all-or-nothing aggregate spill.
                    size_t callIntUsed = 0u;
                    size_t callFpUsed = 0u;
                    uint32_t rawStackBytes = 0u;
                    const std::vector<SysVAssignedLoc> argLocs = computeSysVLocations(
                        inst.callArgABIs,
                        inst.callArgTypes,
                        argCount,
                        callIntUsed,
                        callFpUsed,
                        rawStackBytes);

                    const uint32_t stackSpace = align16(rawStackBytes);
                    if (stackSpace > 0u) {
                        emitInst(X64Instruction { X64Mnemonic::Sub, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RSP), X64Operand::makeImm(stackSpace), RelocationKind::None });
                        for (size_t i = 0; i < argCount; ++i) {
                            const SysVAssignedLoc& loc = argLocs[i];
                            if (!loc.onStack) {
                                continue;
                            }
                            const uint32_t opId = inst.operands[firstArgOp + i];
                            if (loc.isAggregate) {
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(opId), RelocationKind::None });
                                const uint64_t copyEnd = align8(loc.sizeBytes);
                                for (uint64_t off = 0u; off < copyEnd; off += 8u) {
                                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RCX, static_cast<int32_t>(off)), RelocationKind::None });
                                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RSP, static_cast<int32_t>(loc.stackByteOffset + off)), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                                }
                            } else {
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), loadValue(opId), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RSP, static_cast<int32_t>(loc.stackByteOffset)), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                            }
                        }
                    }

                    for (size_t i = 0; i < argCount; ++i) {
                        const SysVAssignedLoc& loc = argLocs[i];
                        if (loc.onStack) {
                            continue;
                        }
                        const uint32_t opId = inst.operands[firstArgOp + i];
                        if (loc.isAggregate) {
                            emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R10), loadValue(opId), RelocationKind::None });
                            for (uint8_t eb = 0; eb < loc.eightbyteCount && eb < 2u; ++eb) {
                                const int32_t srcOff = static_cast<int32_t>(eb * 8u);
                                if (loc.ebClass[eb] == SysVArgClass::SSE) {
                                    emitInst(X64Instruction {
                                        X64Mnemonic::Movsd,
                                        X64Width::Bits64,
                                        { },
                                        X64Operand::makeXmm(sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[eb]))),
                                        X64Operand::makeMem(X64Register::R10, srcOff),
                                        RelocationKind::None });
                                } else {
                                    emitInst(X64Instruction {
                                        X64Mnemonic::Mov,
                                        X64Width::Bits64,
                                        { },
                                        X64Operand::makeReg(sysVArgRegister(static_cast<size_t>(loc.regIdx[eb]))),
                                        X64Operand::makeMem(X64Register::R10, srcOff),
                                        RelocationKind::None });
                                }
                            }
                        } else if (loc.ebClass[0] == SysVArgClass::SSE) {
                            const bool is32 = (loc.sizeBytes == 4u);
                            emitInst(X64Instruction {
                                is32 ? X64Mnemonic::Movss : X64Mnemonic::Movsd,
                                is32 ? X64Width::Bits32 : X64Width::Bits64,
                                { },
                                X64Operand::makeXmm(sysVFloatArgRegister(static_cast<size_t>(loc.regIdx[0]))),
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[opId]),
                                RelocationKind::None });
                        } else {
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(sysVArgRegister(static_cast<size_t>(loc.regIdx[0]))),
                                loadValue(opId),
                                RelocationKind::None });
                        }
                    }

                    if (callFpUsed == 0u) {
                        emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    } else {
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(static_cast<int64_t>(callFpUsed)), RelocationKind::None });
                    }

                    std::string csStartLbl;
                    std::string csEndLbl;
                    const bool hasUnwindTarget = (inst.unwindBlock < ssaFn.blocks.size());
                    if (hasUnwindTarget || ssaFn.hasExceptionHandling) {
                        const std::string tag = std::to_string(internalLabelSeq++);
                        csStartLbl = blockLabel(ssaFn.symbolName, bb.id) + ".cs_b_" + tag;
                        csEndLbl = blockLabel(ssaFn.symbolName, bb.id) + ".cs_e_" + tag;
                        emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(csStartLbl), { }, RelocationKind::None });
                    }
                    if (isIndirect) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::R11),
                            loadValue(inst.operands[0]),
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
                    if (!csStartLbl.empty()) {
                        emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(csEndLbl), { }, RelocationKind::None });
                        X64CallSite cs;
                        cs.startLabel = csStartLbl;
                        cs.endLabel = csEndLbl;
                        if (hasUnwindTarget) {
                            cs.landingPadLabel = blockLabel(ssaFn.symbolName, inst.unwindBlock);
                            for (const SSALandingPadAction& act : ssaFn.blocks[inst.unwindBlock].lpActions) {
                                cs.actions.push_back(X64CatchAction { act.isCleanup, act.isCatchAll, act.rttiSym, act.ttypeIndex });
                            }
                        }
                        x64Fn.callSites.push_back(std::move(cs));
                    }

                    if (stackSpace > 0u) {
                        emitInst(X64Instruction { X64Mnemonic::Add, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RSP), X64Operand::makeImm(stackSpace), RelocationKind::None });
                    }

                    if (inst.hasAggRetDest && inst.callReturnABI.isAggregate && !inst.callReturnABI.isMemory) {
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(inst.operands.back()), RelocationKind::None });
                        size_t retInt = 0u;
                        size_t retFp = 0u;
                        for (uint8_t eb = 0; eb < inst.callReturnABI.eightbyteCount && eb < 2u; ++eb) {
                            const int32_t dstOff = static_cast<int32_t>(eb * 8u);
                            if (inst.callReturnABI.eightbytes[eb] == SysVArgClass::SSE) {
                                const X64XmmReg xr = (retFp++ == 0u) ? X64XmmReg::XMM0 : X64XmmReg::XMM1;
                                emitInst(X64Instruction { X64Mnemonic::Movsd, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, dstOff), X64Operand::makeXmm(xr), RelocationKind::None });
                            } else {
                                const X64Register gr = (retInt++ == 0u) ? X64Register::RAX : X64Register::RDX;
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, dstOff), X64Operand::makeReg(gr), RelocationKind::None });
                            }
                        }
                    } else if (inst.hasResult) {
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
                            storeValue(inst.id, X64Register::RAX);
                        }
                    }
                    break;
                }
                case SSAOpcode::DynCast: {
                    // [Itanium C++ ABI §2.9.7] Walk _ZTI inheritance pointers via [cur + 16].
                    const std::string tag = std::to_string(internalLabelSeq++);
                    const std::string lblLoop = blockLabel(ssaFn.symbolName, bb.id) + ".dc_loop_" + tag;
                    const std::string lblDone = blockLabel(ssaFn.symbolName, bb.id) + ".dc_done_" + tag;
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), loadValue(inst.operands[0]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::RAX, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::RCX, -8), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LeaRip, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeRipSymbol(inst.callee), target_.isPic ? RelocationKind::GotPcRel : RelocationKind::PC32 });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblLoop), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Cmp, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::RCX, 16), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Test, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::NotEqual, X64Operand::makeLabel(lblLoop), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblDone), { }, RelocationKind::None });
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::LandingPad: {
                    // [DWARF/Itanium ABI] Restore RSP from RBP frame size, capture RAX (ex) and RDX (sel).
                    if (x64Fn.frameSizeBytes > 0u) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Lea,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RSP),
                            X64Operand::makeMem(X64Register::RBP, -static_cast<int32_t>(x64Fn.frameSizeBytes)),
                            RelocationKind::None });
                    } else {
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::RSP),
                            X64Operand::makeReg(X64Register::RBP),
                            RelocationKind::None });
                    }
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.id]),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeMem(X64Register::RBP, ehSelectorOff),
                        X64Operand::makeReg(X64Register::RDX),
                        RelocationKind::None });
                    break;
                }
                case SSAOpcode::EhSelector: {
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeMem(X64Register::RBP, ehSelectorOff),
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
                case SSAOpcode::Resume: {
                    emitInst(X64Instruction {
                        X64Mnemonic::Mov,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeReg(X64Register::RDI),
                        X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                        RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Xor,
                        X64Width::Bits32,
                        { },
                        X64Operand::makeReg(X64Register::RAX),
                        X64Operand::makeReg(X64Register::RAX),
                        RelocationKind::None });
                    const std::string tag = std::to_string(internalLabelSeq++);
                    const std::string csStartLbl = blockLabel(ssaFn.symbolName, bb.id) + ".cs_b_" + tag;
                    const std::string csEndLbl = blockLabel(ssaFn.symbolName, bb.id) + ".cs_e_" + tag;
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(csStartLbl), { }, RelocationKind::None });
                    emitInst(X64Instruction {
                        X64Mnemonic::Call,
                        X64Width::Bits64,
                        { },
                        X64Operand::makeSymbol("_Unwind_Resume"),
                        { },
                        RelocationKind::PLT32 });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(csEndLbl), { }, RelocationKind::None });
                    x64Fn.callSites.push_back(X64CallSite { csStartLbl, csEndLbl, "", { } });
                    break;
                }
                case SSAOpcode::VaStart: {
                    // [SysV AMD64 ABI §3.5.7] Initialize 24-byte struct __va_list_tag at [vaListAddr].
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(inst.operands[0]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(static_cast<int64_t>(fixedIntRegs * 8u)), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits32, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeImm(static_cast<int64_t>(48u + fixedFpRegs * 16u)), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits32, { }, X64Operand::makeMem(X64Register::RCX, 4), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Lea, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, 16 + static_cast<int32_t>(fixedStackBytes)), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, 8), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Lea, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RBP, rsaRbpOffset), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RCX, 16), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    break;
                }
                case SSAOpcode::AtomicFence: {
                    if (inst.atomicMemOrder == 0) {
                        // [ISO/IEC 14882:2024 §4.7 / §33.5.4] Relaxed fence emits no hardware barrier on x86-64 TSO.
                        break;
                    }
                    X64Mnemonic fence = X64Mnemonic::Mfence;
                    if (inst.atomicMemOrder == 1 || inst.atomicMemOrder == 2) {
                        fence = X64Mnemonic::Lfence;
                    } else if (inst.atomicMemOrder == 3) {
                        fence = X64Mnemonic::Sfence;
                    }
                    emitInst(X64Instruction { fence, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                    break;
                }
                case SSAOpcode::AtomicLoad: {
                    const X64Width w = widthFromBytes(inst.sizeBytes);
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(inst.operands[0]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, w, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::RCX, 0), RelocationKind::None });
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    if (inst.atomicMemOrder >= 5) {
                        emitInst(X64Instruction { X64Mnemonic::Mfence, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                    }
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::AtomicStore: {
                    const X64Width w = widthFromBytes(inst.sizeBytes);
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(inst.operands[0]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), loadValue(inst.operands[1]), RelocationKind::None });
                    if (inst.atomicMemOrder >= 5) {
                        emitInst(X64Instruction { X64Mnemonic::Xchg, w, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    } else {
                        emitInst(X64Instruction { X64Mnemonic::Mov, w, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    }
                    break;
                }
                case SSAOpcode::AtomicExchange: {
                    const X64Width w = widthFromBytes(inst.sizeBytes);
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(inst.operands[0]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), loadValue(inst.operands[1]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Xchg, w, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::AtomicFetchAdd: {
                    const X64Width w = widthFromBytes(inst.sizeBytes);
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(inst.operands[0]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), loadValue(inst.operands[1]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LockXadd, w, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitExtendTo64(X64Register::RAX, inst.sizeBytes, inst.isUnsigned);
                    storeValue(inst.id, X64Register::RAX);
                    break;
                }
                case SSAOpcode::AtomicCompareExchange: {
                    const std::string tag = std::to_string(internalLabelSeq++);
                    const std::string lblCasDone = blockLabel(ssaFn.symbolName, bb.id) + ".cas_done_" + tag;
                    if (inst.sizeBytes == 16u) {
                        // [ISO/IEC 14882:2024 §4.7] [Intel SDM Vol. 2A] 128-bit CAS uses RDX:RAX expected and RCX:RBX desired.
                        emitInst(X64Instruction { X64Mnemonic::Push, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RBX), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R10), loadValue(inst.operands[0]), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R8), loadValue(inst.operands[1]), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R9), loadValue(inst.operands[2]), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::R8, 0), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), X64Operand::makeMem(X64Register::R8, 8), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RBX), X64Operand::makeMem(X64Register::R9, 0), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeMem(X64Register::R9, 8), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::LockCmpxchg16b, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::R10, 0), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Equal, X64Operand::makeReg(X64Register::R9), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblCasDone), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::R8, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::R8, 8), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblCasDone), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Pop, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RBX), { }, RelocationKind::None });
                        emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R9), X64Operand::makeReg(X64Register::R9), RelocationKind::None });
                        storeValue(inst.id, X64Register::R9);
                        break;
                    }
                    const X64Width w = widthFromBytes(inst.sizeBytes);
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), loadValue(inst.operands[0]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R8), loadValue(inst.operands[1]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RDX), loadValue(inst.operands[2]), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Xor, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, w, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeMem(X64Register::R8, 0), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::LockCmpxchg, w, { }, X64Operand::makeMem(X64Register::RCX, 0), X64Operand::makeReg(X64Register::RDX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Equal, X64Operand::makeReg(X64Register::R9), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Jcc, X64Width::Bits64, X64Condition::Equal, X64Operand::makeLabel(lblCasDone), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Mov, w, { }, X64Operand::makeMem(X64Register::R8, 0), X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Label, X64Width::Bits64, { }, X64Operand::makeLabel(lblCasDone), { }, RelocationKind::None });
                    emitInst(X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R9), X64Operand::makeReg(X64Register::R9), RelocationKind::None });
                    storeValue(inst.id, X64Register::R9);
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

                    const std::string norm = normalizeAsmText(inst.asmData.asmTemplate);
                    const bool isRepStringAsm = (norm.find("rep movs") != std::string::npos)
                        || (norm.find("rep stos") != std::string::npos);

                    // Load read-write '+' output operands into their constraint registers before emitting assembly.
                    for (size_t i = 0; i < outCount; ++i) {
                        const std::string& c = i < inst.asmData.outputConstraints.size()
                            ? inst.asmData.outputConstraints[i]
                            : std::string("=a");
                        if (c.empty() || c[0] != '+' || c.find('t') != std::string::npos || c.find('m') != std::string::npos) {
                            continue;
                        }
                        const X64Register targetReg = constraintReg(c);
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(X64Register::R11),
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[i]]),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Mov,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(targetReg),
                            X64Operand::makeMem(X64Register::R11, 0),
                            RelocationKind::None });
                    }

                    // Load input operands into their constraint registers before emitting assembly.
                    for (size_t i = 0; i + outCount < inst.operands.size(); ++i) {
                        const std::string& c = i < inst.asmData.inputConstraints.size()
                            ? inst.asmData.inputConstraints[i]
                            : std::string("r");
                        if (c.find('t') != std::string::npos || c.find('u') != std::string::npos
                            || c.find('x') != std::string::npos || c == "0") {
                            continue;
                        }
                        X64Register targetReg = constraintReg(c);
                        if (c.find('m') != std::string::npos) {
                            targetReg = X64Register::RAX;
                        } else if (isRepStringAsm && targetReg == X64Register::RAX && c.find('r') != std::string::npos) {
                            targetReg = X64Register::R8;
                        } else if (targetReg == X64Register::RAX && c.find('r') != std::string::npos) {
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

                    std::istringstream parts(norm);
                    std::string line;
                    uint64_t outStoreWidth = 8;
                    bool outWrittenDirectly = false;
                    auto loadMemInputToX87 = [&](size_t operandIndex, X64Register scratch) {
                        emitInst(X64Instruction {
                            X64Mnemonic::Lea,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(scratch),
                            X64Operand::makeMem(X64Register::RBP, valueOffsets[operandIndex]),
                            RelocationKind::None });
                        emitInst(X64Instruction {
                            X64Mnemonic::Fld64,
                            X64Width::Bits64,
                            { },
                            X64Operand::makeReg(scratch),
                            { },
                            RelocationKind::None });
                    };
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
                            } else if (stmtText == "int3") {
                                emitInst(X64Instruction { X64Mnemonic::Int3, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "pushfq") {
                                emitInst(X64Instruction { X64Mnemonic::Pushfq, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText.rfind("popq", 0) == 0 || stmtText.rfind("pop ", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Pop, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                outStoreWidth = 8;
                            } else if (stmtText == "cld") {
                                emitInst(X64Instruction { X64Mnemonic::Cld, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "rep movsq") {
                                emitInst(X64Instruction { X64Mnemonic::RepMovsq, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "rep movsb") {
                                emitInst(X64Instruction { X64Mnemonic::RepMovsb, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "rep stosq") {
                                emitInst(X64Instruction { X64Mnemonic::RepStosq, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "rep stosb") {
                                emitInst(X64Instruction { X64Mnemonic::RepStosb, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText.rfind("mov ", 0) == 0 && stmtText.find("%rcx") != std::string::npos) {
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RCX), X64Operand::makeReg(X64Register::R8), RelocationKind::None });
                            } else if (stmtText.find("%fs:0") != std::string::npos) {
                                emitInst(X64Instruction { X64Mnemonic::MovFromFs0, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                outStoreWidth = 8;
                            } else if (stmtText.rfind("invlpg", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Invlpg, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                            } else if (stmtText == "xgetbv") {
                                emitInst(X64Instruction { X64Mnemonic::Xgetbv, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                                outStoreWidth = 4;
                            } else if (stmtText == "xsetbv") {
                                emitInst(X64Instruction { X64Mnemonic::Xsetbv, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "fninit") {
                                emitInst(X64Instruction { X64Mnemonic::Fninit, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText == "fnclex") {
                                emitInst(X64Instruction { X64Mnemonic::Fnclex, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                            } else if (stmtText.rfind("ldmxcsr", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Ldmxcsr, X64Width::Bits32, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                            } else if (stmtText.rfind("fxrstor", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Fxrstor, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                            } else if (stmtText.rfind("fldcw", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Fldcw, X64Width::Bits16, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                            } else if (stmtText.rfind("fldenv", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Fldenv, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                            } else if ((stmtText.rfind("stmxcsr", 0) == 0 || stmtText.rfind("fxsave", 0) == 0
                                           || stmtText.rfind("fnstsw", 0) == 0 || stmtText.rfind("fnstcw", 0) == 0
                                           || stmtText.rfind("fnstenv", 0) == 0)
                                && outCount > 0) {
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RAX),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                X64Mnemonic memMnem = X64Mnemonic::Stmxcsr;
                                if (stmtText.rfind("fxsave", 0) == 0) {
                                    memMnem = X64Mnemonic::Fxsave;
                                } else if (stmtText.rfind("fnstsw", 0) == 0) {
                                    memMnem = X64Mnemonic::FnstswMem;
                                } else if (stmtText.rfind("fnstcw", 0) == 0) {
                                    memMnem = X64Mnemonic::Fnstcw;
                                } else if (stmtText.rfind("fnstenv", 0) == 0) {
                                    memMnem = X64Mnemonic::Fnstenv;
                                }
                                emitInst(X64Instruction { memMnem, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if (stmtText.rfind("sqrtsd", 0) == 0 && outCount > 0 && inst.operands.size() > outCount) {
                                emitInst(X64Instruction {
                                    X64Mnemonic::Movsd,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeXmm(X64XmmReg::XMM0),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[outCount]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Sqrtsd, X64Width::Bits64, { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::R11),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction {
                                    X64Mnemonic::Movsd,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeMem(X64Register::R11, 0),
                                    X64Operand::makeXmm(X64XmmReg::XMM0),
                                    RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if (stmtText.rfind("sqrtss", 0) == 0 && outCount > 0 && inst.operands.size() > outCount) {
                                emitInst(X64Instruction {
                                    X64Mnemonic::Movss,
                                    X64Width::Bits32,
                                    { },
                                    X64Operand::makeXmm(X64XmmReg::XMM0),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[outCount]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Sqrtss, X64Width::Bits32, { }, X64Operand::makeXmm(X64XmmReg::XMM0), X64Operand::makeXmm(X64XmmReg::XMM0), RelocationKind::None });
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::R11),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction {
                                    X64Mnemonic::Movss,
                                    X64Width::Bits32,
                                    { },
                                    X64Operand::makeMem(X64Register::R11, 0),
                                    X64Operand::makeXmm(X64XmmReg::XMM0),
                                    RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if ((stmtText == "fsqrt" || stmtText == "f2xm1" || stmtText == "frndint")
                                && outCount > 0 && inst.operands.size() > outCount) {
                                loadMemInputToX87(inst.operands[outCount], X64Register::RAX);
                                X64Mnemonic mn = X64Mnemonic::Fsqrt;
                                if (stmtText == "f2xm1") {
                                    mn = X64Mnemonic::F2xm1;
                                } else if (stmtText == "frndint") {
                                    mn = X64Mnemonic::Frndint;
                                }
                                emitInst(X64Instruction { mn, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RAX),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Fstp64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if ((stmtText == "fpatan" || stmtText == "fyl2x" || stmtText == "fyl2xp1")
                                && outCount > 0 && inst.operands.size() > outCount + 1) {
                                loadMemInputToX87(inst.operands[outCount + 1], X64Register::RCX);
                                loadMemInputToX87(inst.operands[outCount], X64Register::RAX);
                                X64Mnemonic mn = X64Mnemonic::Fpatan;
                                if (stmtText == "fyl2x") {
                                    mn = X64Mnemonic::Fyl2x;
                                } else if (stmtText == "fyl2xp1") {
                                    mn = X64Mnemonic::Fyl2xp1;
                                }
                                emitInst(X64Instruction { mn, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RAX),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Fstp64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if ((stmtText.find("fprem1") != std::string::npos || stmtText.find("fprem") != std::string::npos)
                                && outCount > 0 && inst.operands.size() > outCount) {
                                loadMemInputToX87(inst.operands[outCount], X64Register::RCX);
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RAX),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Fld64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction {
                                    stmtText.find("fprem1") != std::string::npos ? X64Mnemonic::Fprem1Loop : X64Mnemonic::FpremLoop,
                                    X64Width::Bits64,
                                    { },
                                    { },
                                    { },
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Fstp64, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::FstpSt1, X64Width::Bits64, { }, { }, { }, RelocationKind::None });
                                outWrittenDirectly = true;
                                break;
                            } else if (stmtText.rfind("fistpll", 0) == 0 && outCount > 0 && inst.operands.size() > outCount) {
                                loadMemInputToX87(inst.operands[outCount], X64Register::RCX);
                                emitInst(X64Instruction {
                                    X64Mnemonic::Mov,
                                    X64Width::Bits64,
                                    { },
                                    X64Operand::makeReg(X64Register::RAX),
                                    X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[0]]),
                                    RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Fistpll, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), { }, RelocationKind::None });
                                outWrittenDirectly = true;
                            } else if (stmtText.rfind("lock cmpxchg16b", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::LockCmpxchg16b, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RDX, 0), { }, RelocationKind::None });
                                outStoreWidth = 8;
                            } else if (stmtText.rfind("lock cmpxchg", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::LockCmpxchg, X64Width::Bits64, { }, X64Operand::makeMem(X64Register::RDX, 0), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                                outStoreWidth = 8;
                            } else if (stmtText.rfind("mov %rbp", 0) == 0) {
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RBP), RelocationKind::None });
                                outStoreWidth = 8;
                            } else if (stmtText == "unwind_jump") {
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RBP), X64Operand::makeReg(X64Register::RDI), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RSP), X64Operand::makeReg(X64Register::RSI), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::RAX), X64Operand::makeReg(X64Register::RCX), RelocationKind::None });
                                emitInst(X64Instruction { X64Mnemonic::JmpReg, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R8), { }, RelocationKind::None });
                            } else if (stmtText == "call_r10") {
                                emitInst(X64Instruction { X64Mnemonic::CallReg, X64Width::Bits64, { }, X64Operand::makeReg(X64Register::R10), { }, RelocationKind::None });
                                outStoreWidth = 8;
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
                            if (c.find('m') != std::string::npos) {
                                continue;
                            }
                            const X64Register srcReg = constraintReg(c);
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::R11),
                                X64Operand::makeMem(X64Register::RBP, valueOffsets[inst.operands[i]]),
                                RelocationKind::None });
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                widthFromBytes(outStoreWidth),
                                { },
                                X64Operand::makeMem(X64Register::R11, 0),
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
                        loadValue(inst.operands[0]),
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
                        if (ssaFn.returnABI.isAggregate && !ssaFn.returnABI.isMemory) {
                            emitInst(X64Instruction {
                                X64Mnemonic::Mov,
                                X64Width::Bits64,
                                { },
                                X64Operand::makeReg(X64Register::RCX),
                                loadValue(inst.operands[0]),
                                RelocationKind::None });
                            size_t retInt = 0u;
                            size_t retFp = 0u;
                            for (uint8_t eb = 0; eb < ssaFn.returnABI.eightbyteCount && eb < 2u; ++eb) {
                                const int32_t srcOff = static_cast<int32_t>(eb * 8u);
                                if (ssaFn.returnABI.eightbytes[eb] == SysVArgClass::SSE) {
                                    const X64XmmReg xr = (retFp++ == 0u) ? X64XmmReg::XMM0 : X64XmmReg::XMM1;
                                    emitInst(X64Instruction {
                                        X64Mnemonic::Movsd,
                                        X64Width::Bits64,
                                        { },
                                        X64Operand::makeXmm(xr),
                                        X64Operand::makeMem(X64Register::RCX, srcOff),
                                        RelocationKind::None });
                                } else {
                                    const X64Register gr = (retInt++ == 0u) ? X64Register::RAX : X64Register::RDX;
                                    emitInst(X64Instruction {
                                        X64Mnemonic::Mov,
                                        X64Width::Bits64,
                                        { },
                                        X64Operand::makeReg(gr),
                                        X64Operand::makeMem(X64Register::RCX, srcOff),
                                        RelocationKind::None });
                                }
                            }
                        } else if (inst.isFloat || isFloatKind(ssaFn.returnType)) {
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
                                loadValue(inst.operands[0]),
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
