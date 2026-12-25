/**
 * @file SSAEH.cpp
 * @brief Exception-handling landing-pad and catch dispatch lowering for FunctionSSABuilder.
 */
#include "SSAInternal.hpp"

#include <utility>

namespace compiler::ssa {
namespace detail {

/// @cond INTERNAL

uint32_t FunctionSSABuilder::emitLoadEhEx()
{
    const uint32_t id = nextId();
    SSAInstruction ld { id, SSAOpcode::Load, compiler::parse::TypeKind::Int64, 0, {}, {}, { ehExSlot_ }, "", 0, 0,
        true };
    ld.sizeBytes = 8u;
    emit(std::move(ld));
    return id;
}

uint32_t FunctionSSABuilder::emitLoadEhSel()
{
    const uint32_t id = nextId();
    SSAInstruction ld { id, SSAOpcode::Load, compiler::parse::TypeKind::Int32, 0, {}, {}, { ehSelSlot_ }, "", 0, 0,
        true };
    ld.sizeBytes = 4u;
    emit(std::move(ld));
    return id;
}

void FunctionSSABuilder::emitEhResumeOrChain(uint32_t outerDispatch)
{
    if (outerDispatch != 0xFFFFFFFFu) {
        emit(SSAInstruction {
            0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", outerDispatch, 0, false });
        return;
    }
    const uint32_t ex = emitLoadEhEx();
    emit(SSAInstruction { 0, SSAOpcode::Resume, compiler::parse::TypeKind::Void, 0, {}, {}, { ex }, "", 0, 0, false });
}

void FunctionSSABuilder::emitLandingPadEntry(uint32_t lpadBlock, uint32_t dispatchBlock)
{
    currentBlock_         = lpadBlock;
    const uint32_t lpExId = nextId();
    emit(SSAInstruction {
        lpExId, SSAOpcode::LandingPad, compiler::parse::TypeKind::Int64, 0, {}, {}, {}, "", 0, 0, true });
    const uint32_t lpSelId = nextId();
    emit(SSAInstruction {
        lpSelId, SSAOpcode::EhSelector, compiler::parse::TypeKind::Int32, 0, {}, {}, {}, "", 0, 0, true });
    SSAInstruction stEx { 0, SSAOpcode::Store, compiler::parse::TypeKind::Int64, 0, {}, {}, { ehExSlot_, lpExId }, "",
        0, 0, false };
    stEx.sizeBytes = 8u;
    emit(std::move(stEx));
    SSAInstruction stSel { 0, SSAOpcode::Store, compiler::parse::TypeKind::Int32, 0, {}, {}, { ehSelSlot_, lpSelId },
        "", 0, 0, false };
    stSel.sizeBytes = 4u;
    emit(std::move(stSel));
    emit(SSAInstruction {
        0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", dispatchBlock, 0, false });
}

void FunctionSSABuilder::buildLandingPadActions(const compiler::hir::HIRTryStmt* tryStmt,
    std::vector<SSALandingPadAction>& myActions, std::vector<SSALandingPadAction>& combinedActions)
{
    if (tryStmt->isNoexceptTerminate) {
        myActions.push_back(SSALandingPadAction { false, true, "", getOrAddEhType("") });
    } else if (tryStmt->isCleanupOnly) {
        myActions.push_back(SSALandingPadAction { true, false, "", 0u });
    } else {
        for (const compiler::hir::HIRCatchHandler& h : tryStmt->handlers) {
            const std::string sym = h.isCatchAll ? "" : h.rttiSym;
            myActions.push_back(SSALandingPadAction { false, h.isCatchAll, sym, getOrAddEhType(sym) });
        }
    }
    combinedActions = myActions;
    if (!unwindStack_.empty() && !tryStmt->isNoexceptTerminate) {
        for (const SSALandingPadAction& act : unwindStack_.back().actions) {
            combinedActions.push_back(act);
        }
    }
}

void FunctionSSABuilder::emitStructChunkCopy(uint32_t objPtr, uint32_t dstAddr, uint64_t totalBytes)
{
    uint64_t off = 0u;
    while (off < totalBytes) {
        const uint64_t rem  = totalBytes - off;
        const uint8_t chunk = static_cast<uint8_t>((rem >= 8u) ? 8u : (rem >= 4u ? 4u : (rem >= 2u ? 2u : 1u)));
        uint32_t sAddr      = objPtr;
        uint32_t dAddr      = dstAddr;
        if (off > 0u) {
            const uint32_t offC = nextId();
            emit(SSAInstruction { offC, SSAOpcode::ConstInt, compiler::parse::TypeKind::Int64,
                static_cast<int64_t>(off), {}, {}, {}, "", 0, 0, true });
            sAddr = nextId();
            emit(SSAInstruction { sAddr, SSAOpcode::Binary, compiler::parse::TypeKind::Int64, 0,
                compiler::parse::UnaryOp::Negate, compiler::parse::BinaryOp::Add, { objPtr, offC }, "", 0, 0, true });
            dAddr = nextId();
            emit(SSAInstruction { dAddr, SSAOpcode::Binary, compiler::parse::TypeKind::Int64, 0,
                compiler::parse::UnaryOp::Negate, compiler::parse::BinaryOp::Add, { dstAddr, offC }, "", 0, 0, true });
        }
        const uint32_t ldChunk = nextId();
        SSAInstruction ldM { ldChunk, SSAOpcode::LoadMem, compiler::parse::TypeKind::Int64, 0, {}, {}, { sAddr }, "", 0,
            0, true };
        ldM.sizeBytes = chunk;
        emit(std::move(ldM));
        SSAInstruction stM { 0, SSAOpcode::StoreMem, compiler::parse::TypeKind::Int64, 0, {}, {}, { dAddr, ldChunk },
            "", 0, 0, false };
        stM.sizeBytes = chunk;
        emit(std::move(stM));
        off += chunk;
    }
}

void FunctionSSABuilder::emitCatchLocalBinding(const compiler::hir::HIRCatchHandler& h, uint32_t objPtr)
{
    if (!h.hasLocal || (h.localIndex >= slotValues_.size())) {
        return;
    }
    if (h.catchByRef) {
        SSAInstruction st { 0, SSAOpcode::Store, compiler::parse::TypeKind::Int64, 0, {}, {},
            { slotValues_[h.localIndex], objPtr }, "", 0, 0, false };
        st.sizeBytes = 8u;
        emit(std::move(st));
        return;
    }
    if (h.catchIsStruct && (h.catchSizeBytes > 0u)) {
        const uint32_t dstAddr = nextId();
        SSAInstruction ao { dstAddr, SSAOpcode::AddrOf, compiler::parse::TypeKind::Int64, 0, {}, {},
            { slotValues_[h.localIndex] }, "", 0, 0, true };
        ao.sizeBytes = 8u;
        emit(std::move(ao));
        emitStructChunkCopy(objPtr, dstAddr, h.catchSizeBytes);
        return;
    }
    const uint32_t ldVal = nextId();
    SSAInstruction ldM { ldVal, SSAOpcode::LoadMem, hirFn_.localTypes[h.localIndex], 0, {}, {}, { objPtr }, "", 0, 0,
        true };
    ldM.sizeBytes  = slotSizes_[h.localIndex];
    ldM.isUnsigned = slotUnsigned_[h.localIndex];
    ldM.isFloat    = slotFloat_[h.localIndex];
    emit(std::move(ldM));
    SSAInstruction st { 0, SSAOpcode::Store, hirFn_.localTypes[h.localIndex], 0, {}, {},
        { slotValues_[h.localIndex], ldVal }, "", 0, 0, false };
    st.sizeBytes  = slotSizes_[h.localIndex];
    st.isUnsigned = slotUnsigned_[h.localIndex];
    st.isFloat    = slotFloat_[h.localIndex];
    emit(std::move(st));
}

uint32_t FunctionSSABuilder::lowerSingleCatchHandler(const compiler::hir::HIRCatchHandler& h, uint32_t tIdx,
    uint32_t checkBlock, std::vector<std::pair<uint32_t, bool>>& handlerEnds)
{
    const uint32_t handlerBlock = createBlock("eh.catch");
    const uint32_t nextCheck    = createBlock("eh.next");

    currentBlock_           = checkBlock;
    const uint32_t selVal   = emitLoadEhSel();
    const uint32_t idxConst = nextId();
    emit(SSAInstruction { idxConst, SSAOpcode::ConstInt, compiler::parse::TypeKind::Int32, static_cast<int64_t>(tIdx),
        {}, {}, {}, "", 0, 0, true });
    const uint32_t cmpId = nextId();
    emit(SSAInstruction { cmpId, SSAOpcode::Binary, compiler::parse::TypeKind::Bool, 0,
        compiler::parse::UnaryOp::Negate, compiler::parse::BinaryOp::Eq, { selVal, idxConst }, "", 0, 0, true });
    emit(SSAInstruction { 0, SSAOpcode::CondBranch, compiler::parse::TypeKind::Void, 0, {}, {}, { cmpId }, "",
        handlerBlock, nextCheck, false });

    currentBlock_         = handlerBlock;
    const uint32_t ex     = emitLoadEhEx();
    const uint32_t objPtr = nextId();
    SSAInstruction beginCall { objPtr, SSAOpcode::Call, compiler::parse::TypeKind::Int64, 0, {}, {}, { ex },
        "__cxa_begin_catch", 0, 0, true };
    beginCall.sizeBytes    = 8u;
    beginCall.callArgTypes = { compiler::parse::TypeKind::Int64 };
    emit(std::move(beginCall));

    emitCatchLocalBinding(h, objPtr);
    lowerStmtList(h.body);
    handlerEnds.emplace_back(currentBlock_, !currentBlockTerminated());
    return nextCheck;
}

void FunctionSSABuilder::emitTryMergeBlock(
    const TryDispatchState& state, const std::vector<std::pair<uint32_t, bool>>& handlerEnds)
{
    bool anyHandlerFallsThrough = false;
    for (const std::pair<uint32_t, bool>& he : handlerEnds) {
        anyHandlerFallsThrough = anyHandlerFallsThrough || he.second;
    }
    if (!state.tryFallsThrough && !anyHandlerFallsThrough) {
        return;
    }
    const uint32_t afterBlock = createBlock("eh.after");
    if (state.tryFallsThrough) {
        ssaFn_.blocks[state.tryEndBlock].instructions.push_back(SSAInstruction {
            0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", afterBlock, 0, false });
    }
    for (const std::pair<uint32_t, bool>& he : handlerEnds) {
        if (he.second) {
            ssaFn_.blocks[he.first].instructions.push_back(SSAInstruction {
                0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", afterBlock, 0, false });
        }
    }
    currentBlock_ = afterBlock;
}

void FunctionSSABuilder::lowerNoexceptTryDispatch(const TryDispatchState& state)
{
    const uint32_t ex = emitLoadEhEx();
    SSAInstruction beginCall { nextId(), SSAOpcode::Call, compiler::parse::TypeKind::Int64, 0, {}, {}, { ex },
        "__cxa_begin_catch", 0, 0, true };
    beginCall.sizeBytes = 8u;
    emit(std::move(beginCall));
    emit(SSAInstruction {
        0, SSAOpcode::Call, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "__centurion_terminate", 0, 0, false });
    emit(SSAInstruction { 0, SSAOpcode::Resume, compiler::parse::TypeKind::Void, 0, {}, {}, { ex }, "", 0, 0, false });
    if (state.tryFallsThrough) {
        currentBlock_ = state.tryEndBlock;
    }
}

void FunctionSSABuilder::lowerTryStmt(const compiler::hir::HIRTryStmt* tryStmt)
{
    ensureEhSlots();
    ssaFn_.hasExceptionHandling = true;

    std::vector<SSALandingPadAction> myActions;
    std::vector<SSALandingPadAction> combinedActions;
    buildLandingPadActions(tryStmt, myActions, combinedActions);
    const uint32_t outerDispatch
        = (!unwindStack_.empty() && !tryStmt->isNoexceptTerminate) ? unwindStack_.back().dispatchBlock : 0xFFFFFFFFu;

    const uint32_t lpadBlock              = createBlock("eh.lpad");
    const uint32_t dispatchBlock          = createBlock("eh.dispatch");
    ssaFn_.blocks[lpadBlock].isLandingPad = true;
    ssaFn_.blocks[lpadBlock].lpActions    = combinedActions;

    unwindStack_.push_back(UnwindFrame { lpadBlock, dispatchBlock, combinedActions });
    lowerStmtList(tryStmt->tryBody);
    unwindStack_.pop_back();
    const TryDispatchState state { outerDispatch, !currentBlockTerminated(), currentBlock_ };

    emitLandingPadEntry(lpadBlock, dispatchBlock);
    currentBlock_ = dispatchBlock;
    if (tryStmt->isNoexceptTerminate) {
        lowerNoexceptTryDispatch(state);
        return;
    }
    if (tryStmt->isCleanupOnly) {
        lowerStmtList(tryStmt->cleanupBody);
        if (!currentBlockTerminated()) {
            emitEhResumeOrChain(state.outerDispatch);
        }
        if (state.tryFallsThrough) {
            currentBlock_ = state.tryEndBlock;
        }
        return;
    }
    std::vector<std::pair<uint32_t, bool>> handlerEnds;
    uint32_t checkBlock = dispatchBlock;
    for (size_t hi = 0; hi < tryStmt->handlers.size(); ++hi) {
        checkBlock = lowerSingleCatchHandler(tryStmt->handlers[hi], myActions[hi].ttypeIndex, checkBlock, handlerEnds);
    }
    currentBlock_ = checkBlock;
    emitEhResumeOrChain(state.outerDispatch);
    emitTryMergeBlock(state, handlerEnds);
}

/// @endcond

} // namespace detail
} // namespace compiler::ssa
