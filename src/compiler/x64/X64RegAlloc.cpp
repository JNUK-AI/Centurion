/**
 * @file X64RegAlloc.cpp
 * @brief Linear-scan GPR allocation and spilled stack-slot colouring for x86-64.
 */
#include "X64MachineInternal.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Collected liveness pre-pass data for linear-scan register allocation.
 */
struct AllocScanData {
    std::vector<uint32_t> blockStart;
    std::vector<uint32_t> blockEnd;
    std::vector<uint32_t> callIndices;
    std::unordered_set<uint32_t> forbidden;
};

/**
 * @brief Live interval descriptor for 8-byte spilled stack slot colouring.
 */
struct SpillInterval {
    uint32_t vreg { 0 };
    uint32_t startIdx { 0 };
    uint32_t endIdx { 0 };
    bool hasBackwardUse { false };
};

/**
 * @brief State for spilled stack slot assignment across one function.
 */
struct SpillState {
    std::vector<uint32_t> blockStart;
    std::vector<uint32_t> blockEnd;
    std::vector<SpillInterval> intervals;
    std::unordered_map<uint32_t, size_t> idxMap;
};

/**
 * @brief Mark SSE arguments of a call instruction as forbidden for GPR allocation.
 * @param inst Call or CallIndirect instruction.
 * @param forbidden Set of excluded virtual registers.
 */
void markCallForbiddenArgs(const compiler::ssa::SSAInstruction& inst, std::unordered_set<uint32_t>& forbidden)
{
    const size_t firstArgOp = (inst.opcode == compiler::ssa::SSAOpcode::CallIndirect) ? 1u : 0u;
    const size_t tailOps    = inst.hasAggRetDest ? 1u : 0u;
    const size_t argCount
        = inst.operands.size() > (firstArgOp + tailOps) ? (inst.operands.size() - firstArgOp - tailOps) : 0u;
    for (size_t ai = 0u; ai < argCount; ++ai) {
        const bool isSse = (ai < inst.callArgABIs.size())
            ? (!inst.callArgABIs[ai].isAggregate && (inst.callArgABIs[ai].argClass == compiler::hir::SysVArgClass::SSE))
            : ((ai < inst.callArgTypes.size()) && isFloatKind(inst.callArgTypes[ai]));
        if (isSse) {
            forbidden.insert(inst.operands[firstArgOp + ai]);
        }
    }
}

/**
 * @brief Return true when a float/aggregate instruction result cannot reside in a callee-saved GPR.
 * @param inst Instruction to inspect.
 * @return True if inst.id must be excluded from GPR allocation.
 */
bool isForbiddenResult(const compiler::ssa::SSAInstruction& inst)
{
    return inst.hasResult
        && ((inst.opcode == compiler::ssa::SSAOpcode::Alloca) || inst.isFloat || isFloatKind(inst.type)
            || (inst.sizeBytes > 8u));
}

/**
 * @brief Mark float operands of arithmetic or return instructions as forbidden.
 * @param inst Instruction to inspect.
 * @param fnReturnType Enclosing function return type.
 * @param forbidden Set of excluded virtual registers.
 */
void markAllForbiddenIfFp(const compiler::ssa::SSAInstruction& inst, compiler::parse::TypeKind fnReturnType,
    std::unordered_set<uint32_t>& forbidden)
{
    const bool isFpArith
        = (inst.opcode == compiler::ssa::SSAOpcode::Unary) || (inst.opcode == compiler::ssa::SSAOpcode::Binary);
    const bool isFpRet
        = (inst.opcode == compiler::ssa::SSAOpcode::Return) && (inst.isFloat || isFloatKind(fnReturnType));
    if ((isFpArith && (inst.isFloat || inst.srcIsFloat)) || isFpRet) {
        for (const uint32_t op : inst.operands) {
            forbidden.insert(op);
        }
    }
}

/**
 * @brief Mark operands of one SSA instruction that cannot reside in callee-saved GPRs.
 * @param inst Instruction to inspect.
 * @param fnReturnType Enclosing function return type.
 * @param forbidden Set of excluded virtual registers.
 */
void markInstForbidden(const compiler::ssa::SSAInstruction& inst, compiler::parse::TypeKind fnReturnType,
    std::unordered_set<uint32_t>& forbidden)
{
    if (isForbiddenResult(inst)) {
        forbidden.insert(inst.id);
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::Store) {
        if (inst.isFloat && (inst.operands.size() >= 2u)) {
            forbidden.insert(inst.operands[1]);
        }
        return;
    }
    if (inst.opcode == compiler::ssa::SSAOpcode::Cast) {
        if (inst.srcIsFloat && !inst.operands.empty()) {
            forbidden.insert(inst.operands[0]);
        }
        return;
    }
    if ((inst.opcode == compiler::ssa::SSAOpcode::Call) || (inst.opcode == compiler::ssa::SSAOpcode::CallIndirect)) {
        markCallForbiddenArgs(inst, forbidden);
        return;
    }
    markAllForbiddenIfFp(inst, fnReturnType, forbidden);
}

/**
 * @brief Scan basic blocks for boundaries, call indices, and forbidden virtual registers.
 * @param fn SSA function.
 * @param scan Destination scan summary.
 * @return False if inline assembly forces skipping GPR allocation.
 */
bool collectAllocScan(const compiler::ssa::SSAFunction& fn, AllocScanData& scan)
{
    const size_t numBlocks = fn.blocks.size();
    scan.blockStart.assign(numBlocks, 0u);
    scan.blockEnd.assign(numBlocks, 0u);
    uint32_t curIdx = 0u;
    for (size_t b = 0u; b < numBlocks; ++b) {
        scan.blockStart[b] = curIdx;
        for (const compiler::ssa::SSAInstruction& inst : fn.blocks[b].instructions) {
            if (inst.opcode == compiler::ssa::SSAOpcode::InlineAsm) {
                return false;
            }
            if ((inst.opcode == compiler::ssa::SSAOpcode::Call)
                || (inst.opcode == compiler::ssa::SSAOpcode::CallIndirect)
                || (inst.opcode == compiler::ssa::SSAOpcode::Resume)) {
                scan.callIndices.push_back(curIdx);
            }
            markInstForbidden(inst, fn.returnType, scan.forbidden);
            ++curIdx;
        }
        scan.blockEnd[b] = (curIdx > scan.blockStart[b]) ? (curIdx - 1u) : scan.blockStart[b];
    }
    return true;
}

/**
 * @brief Build raw live intervals from instruction definitions and uses.
 * @param fn SSA function.
 * @param forbidden Excluded virtual registers.
 * @param intervals Destination interval vector.
 */
void buildRawIntervals(const compiler::ssa::SSAFunction& fn, const std::unordered_set<uint32_t>& forbidden,
    std::vector<LiveInterval>& intervals)
{
    std::unordered_map<uint32_t, size_t> ivIndex;
    uint32_t curIdx = 0u;
    for (const compiler::ssa::SSABasicBlock& bb : fn.blocks) {
        for (const compiler::ssa::SSAInstruction& inst : bb.instructions) {
            if (inst.hasResult && !forbidden.contains(inst.id)) {
                LiveInterval iv { inst.id, curIdx, curIdx, false, X64Register::RAX, false };
                ivIndex[inst.id] = intervals.size();
                intervals.push_back(iv);
            }
            for (uint32_t op : inst.operands) {
                const decltype((ivIndex).end()) it = ivIndex.find(op);
                if ((it != ivIndex.end()) && (curIdx > intervals[it->second].endIdx)) {
                    intervals[it->second].endIdx = curIdx;
                }
            }
            ++curIdx;
        }
    }
}

/**
 * @brief Extend live intervals across one backward CFG edge.
 * @param dstBlock Destination block index.
 * @param srcBlock Source block index.
 * @param scan Block boundaries.
 * @param intervals Intervals to extend.
 * @return True if any interval was extended.
 */
bool extendIntervalsForEdge(
    uint32_t dstBlock, size_t srcBlock, const AllocScanData& scan, std::vector<LiveInterval>& intervals)
{
    if ((dstBlock >= scan.blockStart.size()) || (dstBlock > srcBlock)) {
        return false;
    }
    bool changed             = false;
    const uint32_t loopStart = scan.blockStart[dstBlock];
    const uint32_t loopEnd   = scan.blockEnd[srcBlock];
    for (size_t i = 0u; i < intervals.size(); ++i) {
        LiveInterval& iv = intervals[i];
        if ((iv.startIdx < loopEnd) && (iv.endIdx >= loopStart) && (iv.endIdx < loopEnd)) {
            iv.endIdx = loopEnd;
            changed   = true;
        }
    }
    return changed;
}

/**
 * @brief Extend live intervals across all loop back-edges until fixed point.
 * @param fn SSA function.
 * @param scan Block boundaries.
 * @param intervals Intervals to extend.
 */
void extendLoopIntervals(
    const compiler::ssa::SSAFunction& fn, const AllocScanData& scan, std::vector<LiveInterval>& intervals)
{
    bool extended = true;
    while (extended) {
        extended = false;
        for (size_t b = 0u; b < fn.blocks.size(); ++b) {
            if (fn.blocks[b].instructions.empty()) {
                continue;
            }
            const compiler::ssa::SSAInstruction& term = fn.blocks[b].instructions.back();
            if (term.opcode == compiler::ssa::SSAOpcode::Branch) {
                extended = extendIntervalsForEdge(term.targetBlockA, b, scan, intervals) || extended;
            } else if (term.opcode == compiler::ssa::SSAOpcode::CondBranch) {
                extended = extendIntervalsForEdge(term.targetBlockA, b, scan, intervals) || extended;
                extended = extendIntervalsForEdge(term.targetBlockB, b, scan, intervals) || extended;
            }
            // No action required for remaining cases.
        }
    }
}

/**
 * @brief Filter trivial intervals, mark call crossings, and sort by start index.
 * @param callIndices Instruction indices of call sites.
 * @param intervals Intervals vector modified in place.
 */
void filterAndSortIntervals(const std::vector<uint32_t>& callIndices, std::vector<LiveInterval>& intervals)
{
    std::vector<LiveInterval> activeCandidates;
    activeCandidates.reserve(intervals.size());
    for (LiveInterval& iv : intervals) {
        if (iv.startIdx == iv.endIdx) {
            continue;
        }
        for (uint32_t cIdx : callIndices) {
            if ((cIdx > iv.startIdx) && (cIdx < iv.endIdx)) {
                iv.crossesCall = true;
                break;
            }
        }
        activeCandidates.push_back(iv);
    }
    intervals = std::move(activeCandidates);
    std::sort(intervals.begin(), intervals.end(), [](const LiveInterval& a, const LiveInterval& b) {
        if (a.startIdx != b.startIdx) {
            return a.startIdx < b.startIdx;
        }
        return a.vreg < b.vreg;
    });
}

/**
 * @brief Run linear-scan assignment using the 5 callee-saved GPRs.
 * @param intervals Sorted live intervals.
 */
void assignLinearScanRegs(std::vector<LiveInterval>& intervals)
{
    std::vector<X64Register> freeRegs { X64Register::R15, X64Register::R14, X64Register::R13, X64Register::R12,
        X64Register::RBX };
    std::vector<size_t> active;
    for (size_t i = 0u; i < intervals.size(); ++i) {
        LiveInterval& cur = intervals[i];
        std::vector<size_t> stillActive;
        stillActive.reserve(active.size());
        for (size_t actIdx : active) {
            if (intervals[actIdx].endIdx < cur.startIdx) {
                freeRegs.push_back(intervals[actIdx].physReg);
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
                if (intervals[active[a]].endIdx > intervals[active[spillPos]].endIdx) {
                    spillPos = a;
                }
            }
            LiveInterval& spill = intervals[active[spillPos]];
            if (spill.endIdx > cur.endIdx) {
                cur.physReg      = spill.physReg;
                cur.allocated    = true;
                spill.allocated  = false;
                active[spillPos] = i;
            }
        }
        // No action required for remaining cases.
    }
}

/**
 * @brief Record block boundaries and definitions for spilled non-Alloca vregs.
 * @param fn SSA function.
 * @param regMap Register-allocated vregs to skip.
 * @param st Spill state populated in place.
 */
void collectSpillDefs(
    const compiler::ssa::SSAFunction& fn, const std::unordered_map<uint32_t, X64Register>& regMap, SpillState& st)
{
    const size_t numBlocks = fn.blocks.size();
    st.blockStart.assign(numBlocks, 0u);
    st.blockEnd.assign(numBlocks, 0u);
    uint32_t curIdx = 0u;
    for (size_t b = 0u; b < numBlocks; ++b) {
        st.blockStart[b] = curIdx;
        for (const compiler::ssa::SSAInstruction& inst : fn.blocks[b].instructions) {
            if (inst.hasResult && (inst.opcode != compiler::ssa::SSAOpcode::Alloca) && !regMap.contains(inst.id)) {
                st.idxMap[inst.id] = st.intervals.size();
                st.intervals.push_back(SpillInterval { inst.id, curIdx, curIdx, false });
            }
            ++curIdx;
        }
        st.blockEnd[b] = (curIdx > st.blockStart[b]) ? (curIdx - 1u) : st.blockStart[b];
    }
}

/**
 * @brief Widen spilled live intervals for all uses, including backward uses.
 * @param fn SSA function.
 * @param st Spill state updated in place.
 */
void widenSpillUses(const compiler::ssa::SSAFunction& fn, SpillState& st)
{
    uint32_t curIdx = 0u;
    for (const compiler::ssa::SSABasicBlock& bb : fn.blocks) {
        for (const compiler::ssa::SSAInstruction& inst : bb.instructions) {
            for (uint32_t op : inst.operands) {
                const decltype((st.idxMap).end()) it = st.idxMap.find(op);
                if (it == st.idxMap.end()) {
                    continue;
                }
                SpillInterval& iv = st.intervals[it->second];
                if (curIdx > iv.endIdx) {
                    iv.endIdx = curIdx;
                }
                if (curIdx < iv.startIdx) {
                    iv.startIdx       = curIdx;
                    iv.hasBackwardUse = true;
                }
            }
            ++curIdx;
        }
    }
}

/**
 * @brief Extend spilled live intervals covering a backward loop edge.
 * @param lo Loop header start index.
 * @param hi Back-edge source end index.
 * @param intervals Spill intervals updated in place.
 * @return True if any interval was extended.
 */
bool extendSpillBackward(uint32_t lo, uint32_t hi, std::vector<SpillInterval>& intervals)
{
    bool changed = false;
    for (size_t i = 0u; i < intervals.size(); ++i) {
        SpillInterval& iv = intervals[i];
        const bool covers = (iv.startIdx < lo) || (iv.hasBackwardUse && (iv.startIdx <= hi));
        if (covers && (iv.endIdx >= lo) && (iv.endIdx < hi)) {
            iv.endIdx = hi;
            changed   = true;
        }
    }
    return changed;
}

/**
 * @brief Extend spilled live intervals across one backward or unwind CFG edge.
 * @param dstBlock Destination block index.
 * @param srcBlock Source block index.
 * @param hasEh True if function has exception handling unwind edges.
 * @param st Spill state updated in place.
 * @return True if any interval was extended.
 */
bool extendSpillForEdge(uint32_t dstBlock, size_t srcBlock, bool hasEh, SpillState& st)
{
    const size_t numBlocks = st.blockStart.size();
    if (dstBlock >= numBlocks) {
        return false;
    }
    if (dstBlock <= srcBlock) {
        return extendSpillBackward(st.blockStart[dstBlock], st.blockEnd[srcBlock], st.intervals);
    }
    if (!hasEh) {
        return false;
    }
    bool changed      = false;
    const uint32_t lo = st.blockStart[srcBlock];
    const uint32_t hi = st.blockEnd[dstBlock];
    for (SpillInterval& iv : st.intervals) {
        if ((iv.startIdx <= st.blockEnd[srcBlock]) && (iv.endIdx >= lo) && (iv.endIdx < hi)) {
            iv.endIdx = hi;
            changed   = true;
        }
    }
    return changed;
}

/**
 * @brief Extend spilled live intervals for all unwind and terminator edges of one block.
 * @param fn SSA function.
 * @param b Block index.
 * @param st Spill state updated in place.
 * @return True if any interval was extended.
 */
bool extendSpillForBlock(const compiler::ssa::SSAFunction& fn, size_t b, SpillState& st)
{
    const std::vector<compiler::ssa::SSAInstruction>& insts = fn.blocks[b].instructions;
    if (insts.empty()) {
        return false;
    }
    bool changed = false;
    for (const compiler::ssa::SSAInstruction& inst : insts) {
        if (inst.unwindBlock != 0xFFFFFFFFu) {
            changed = extendSpillForEdge(inst.unwindBlock, b, fn.hasExceptionHandling, st) || changed;
        }
    }
    const compiler::ssa::SSAInstruction& term = insts.back();
    if (term.opcode == compiler::ssa::SSAOpcode::Branch) {
        changed = extendSpillForEdge(term.targetBlockA, b, fn.hasExceptionHandling, st) || changed;
    } else if (term.opcode == compiler::ssa::SSAOpcode::CondBranch) {
        changed = extendSpillForEdge(term.targetBlockA, b, fn.hasExceptionHandling, st) || changed;
        changed = extendSpillForEdge(term.targetBlockB, b, fn.hasExceptionHandling, st) || changed;
    }
    // No action required for remaining cases.
    return changed;
}

/**
 * @brief Extend spilled live intervals across all loops and unwind edges.
 * @param fn SSA function.
 * @param st Spill state updated in place.
 */
void extendSpillEdges(const compiler::ssa::SSAFunction& fn, SpillState& st)
{
    bool changed = true;
    while (changed && !st.intervals.empty()) {
        changed = false;
        for (size_t b = 0u; b < fn.blocks.size(); ++b) {
            changed = extendSpillForBlock(fn, b, st) || changed;
        }
    }
}

} // namespace

void assignSpillSlots(const compiler::ssa::SSAFunction& fn, const std::unordered_map<uint32_t, X64Register>& regMap,
    std::unordered_map<uint32_t, int32_t>& valueOffsets, uint32_t& allocatedBelowRbp)
{
    SpillState st;
    collectSpillDefs(fn, regMap, st);
    widenSpillUses(fn, st);
    extendSpillEdges(fn, st);

    std::sort(st.intervals.begin(), st.intervals.end(), [](const SpillInterval& a, const SpillInterval& b) {
        if (a.startIdx != b.startIdx) {
            return a.startIdx < b.startIdx;
        }
        if (a.endIdx != b.endIdx) {
            return a.endIdx < b.endIdx;
        }
        return a.vreg < b.vreg;
    });

    std::vector<std::pair<uint32_t, int32_t>> activeSlots;
    std::vector<int32_t> freeSlots;
    for (const SpillInterval& iv : st.intervals) {
        size_t writeIdx = 0u;
        for (size_t i = 0u; i < activeSlots.size(); ++i) {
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

std::unordered_map<uint32_t, X64Register> LinearScanAllocator::allocate(const compiler::ssa::SSAFunction& fn)
{
    intervals_.clear();
    usedCalleeSaved_.clear();

    std::unordered_map<uint32_t, X64Register> regMap;
    static constexpr std::array<X64Register, 5> kCalleeSavedOrder
        = { X64Register::RBX, X64Register::R12, X64Register::R13, X64Register::R14, X64Register::R15 };
    if (!fn.hasBody || fn.blocks.empty()) {
        return regMap;
    }
    // [except.handle] The landing pad resumes without the unwound callees' epilogues.
    if (fn.hasExceptionHandling) {
        usedCalleeSaved_.assign(kCalleeSavedOrder.begin(), kCalleeSavedOrder.end());
        return regMap;
    }

    AllocScanData scan;
    if (!collectAllocScan(fn, scan)) {
        return regMap;
    }
    buildRawIntervals(fn, scan.forbidden, intervals_);
    extendLoopIntervals(fn, scan, intervals_);
    filterAndSortIntervals(scan.callIndices, intervals_);
    assignLinearScanRegs(intervals_);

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

} // namespace compiler::x64
/// @endcond
