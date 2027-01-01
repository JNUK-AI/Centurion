/**
 * @file SSAExpr.cpp
 * @brief HIR expression lowering methods for FunctionSSABuilder.
 */
#include "SSAInternal.hpp"

#include <algorithm>
#include <bit>
#include <optional>
#include <utility>

namespace compiler::ssa {
namespace detail {

/// @cond INTERNAL

std::optional<uint32_t> FunctionSSABuilder::tryLowerConstExpr(const compiler::hir::HIRExpr* expr)
{
    const auto* intConst = dynamic_cast<const compiler::hir::HIRIntConst*>(expr);
    if (intConst != nullptr) {
        const uint32_t id = nextId();
        SSAInstruction inst { id, SSAOpcode::ConstInt, intConst->type, intConst->value, {}, {}, {}, "", 0, 0, true };
        inst.sizeBytes  = sizeOfRich(intConst->richType);
        inst.isUnsigned = isUnsignedRich(intConst->richType);
        emit(std::move(inst));
        return id;
    }
    const auto* floatConst = dynamic_cast<const compiler::hir::HIRFloatConst*>(expr);
    if (floatConst != nullptr) {
        const uint32_t id = nextId();
        const compiler::parse::TypeKind kind
            = floatConst->isFloat32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64;
        const int64_t rawBits = floatConst->isFloat32
            ? static_cast<int64_t>(std::bit_cast<uint32_t>(static_cast<float>(floatConst->value)))
            : std::bit_cast<int64_t>(floatConst->value);
        SSAInstruction inst { id, SSAOpcode::ConstFloat, kind, rawBits, {}, {}, {}, "", 0, 0, true };
        inst.sizeBytes = static_cast<uint64_t>(floatConst->isFloat32 ? 4 : 8);
        inst.isFloat   = true;
        emit(std::move(inst));
        return id;
    }
    const auto* boolConst = dynamic_cast<const compiler::hir::HIRBoolConst*>(expr);
    if (boolConst != nullptr) {
        const uint32_t id = nextId();
        SSAInstruction inst { id, SSAOpcode::ConstInt, compiler::parse::TypeKind::Bool, boolConst->value ? 1 : 0, {},
            {}, {}, "", 0, 0, true };
        inst.sizeBytes  = 1;
        inst.isUnsigned = true;
        emit(std::move(inst));
        return id;
    }
    return std::nullopt;
}

std::optional<uint32_t> FunctionSSABuilder::tryLowerRefExpr(const compiler::hir::HIRExpr* expr)
{
    const auto* localRef = dynamic_cast<const compiler::hir::HIRLocalRef*>(expr);
    if (localRef != nullptr) {
        const uint32_t id = nextId();
        SSAInstruction inst { id, SSAOpcode::Load, localRef->type, 0, {}, {}, { slotValues_[localRef->localIndex] }, "",
            0, 0, true };
        applySlotAttrs(inst, localRef->localIndex, localRef->richType);
        emit(std::move(inst));
        return id;
    }
    const auto* addrOfLocal = dynamic_cast<const compiler::hir::HIRAddrOfLocalExpr*>(expr);
    if (addrOfLocal != nullptr) {
        const uint32_t id = nextId();
        SSAInstruction inst { id, SSAOpcode::AddrOf, compiler::parse::TypeKind::Int64, 0, {}, {},
            { slotValues_[addrOfLocal->localIndex] }, "", 0, 0, true };
        inst.sizeBytes  = 8;
        inst.isUnsigned = true;
        emit(std::move(inst));
        return id;
    }
    const auto* globalAddr = dynamic_cast<const compiler::hir::HIRGlobalAddrExpr*>(expr);
    if (globalAddr != nullptr) {
        const uint32_t id = nextId();
        SSAInstruction inst { id, SSAOpcode::GlobalAddr, compiler::parse::TypeKind::Int64, 0, {}, {}, {},
            globalAddr->symbolName, 0, 0, true };
        inst.sizeBytes     = 8;
        inst.isUnsigned    = true;
        inst.isThreadLocal = globalAddr->isThreadLocal;
        emit(std::move(inst));
        return id;
    }
    return std::nullopt;
}

uint32_t FunctionSSABuilder::lowerCastExpr(const compiler::hir::HIRCastExpr* castExpr)
{
    const uint32_t srcId = lowerExpr(castExpr->value.get());
    if (srcId == 0u) {
        return 0u;
    }
    const uint32_t id = nextId();
    SSAInstruction inst { id, SSAOpcode::Cast, castExpr->type, 0, {}, {}, { srcId }, "", 0, 0, true };
    inst.sizeBytes  = sizeOfRich(castExpr->richType);
    inst.isUnsigned = isUnsignedRich(castExpr->richType);
    if (castExpr->value != nullptr) {
        inst.srcSizeBytes = sizeOfRich(castExpr->value->richType);
        inst.srcUnsigned  = isUnsignedRich(castExpr->value->richType);
        inst.srcIsFloat   = castExpr->value->richType.isFloatingPoint();
    } else {
        inst.srcSizeBytes = static_cast<uint8_t>(inst.sizeBytes);
    }
    inst.isFloat = castExpr->richType.isFloatingPoint();
    emit(std::move(inst));
    return id;
}

uint32_t FunctionSSABuilder::lowerBinaryExpr(const compiler::hir::HIRBinaryExpr* binary)
{
    const uint32_t lhsVal = lowerExpr(binary->lhs.get());
    const uint32_t rhsVal = lowerExpr(binary->rhs.get());
    const uint32_t id     = nextId();
    SSAInstruction inst { id, SSAOpcode::Binary, binary->type, 0, {}, binary->op, { lhsVal, rhsVal }, "", 0, 0, true };
    if (isComparisonOp(binary->op)) {
        const uint8_t lSz = static_cast<uint8_t>(binary->lhs != nullptr ? sizeOfRich(binary->lhs->richType) : 8u);
        const uint8_t rSz = static_cast<uint8_t>(binary->rhs != nullptr ? sizeOfRich(binary->rhs->richType) : 8u);
        inst.sizeBytes    = std::max(lSz, rSz);
        inst.isUnsigned   = ((binary->lhs != nullptr) && isUnsignedRich(binary->lhs->richType))
            || ((binary->rhs != nullptr) && isUnsignedRich(binary->rhs->richType));
        inst.srcIsFloat = ((binary->lhs != nullptr) && binary->lhs->richType.isFloatingPoint())
            || ((binary->rhs != nullptr) && binary->rhs->richType.isFloatingPoint());
    } else {
        inst.sizeBytes  = sizeOfRich(binary->richType);
        inst.isUnsigned = isUnsignedRich(binary->richType);
        inst.isFloat    = binary->richType.isFloatingPoint();
    }
    emit(std::move(inst));
    return id;
}

std::optional<uint32_t> FunctionSSABuilder::tryLowerMemOrOpExpr(const compiler::hir::HIRExpr* expr)
{
    const auto* loadMem = dynamic_cast<const compiler::hir::HIRLoadMemExpr*>(expr);
    if (loadMem != nullptr) {
        const uint32_t addrId = lowerExpr(loadMem->address.get());
        const uint32_t id     = nextId();
        SSAInstruction inst { id, SSAOpcode::LoadMem, loadMem->type, 0, {}, {}, { addrId }, "", 0, 0, true };
        inst.sizeBytes  = loadMem->sizeBytes;
        inst.isUnsigned = !loadMem->isSigned;
        inst.isVolatile = loadMem->isVolatile;
        inst.isFloat    = loadMem->richType.isFloatingPoint();
        emit(std::move(inst));
        return id;
    }
    const auto* storeMem = dynamic_cast<const compiler::hir::HIRStoreMemExpr*>(expr);
    if (storeMem != nullptr) {
        const uint32_t addrId = lowerExpr(storeMem->address.get());
        const uint32_t valId  = lowerExpr(storeMem->value.get());
        SSAInstruction inst { 0, SSAOpcode::StoreMem, storeMem->type, 0, {}, {}, { addrId, valId }, "", 0, 0, false };
        inst.sizeBytes  = storeMem->sizeBytes;
        inst.isVolatile = storeMem->isVolatile;
        inst.isFloat    = storeMem->richType.isFloatingPoint();
        emit(std::move(inst));
        return valId;
    }
    const auto* castExpr = dynamic_cast<const compiler::hir::HIRCastExpr*>(expr);
    if (castExpr != nullptr) {
        return lowerCastExpr(castExpr);
    }
    const auto* unary = dynamic_cast<const compiler::hir::HIRUnaryExpr*>(expr);
    if (unary != nullptr) {
        const uint32_t opVal = lowerExpr(unary->operand.get());
        const uint32_t id    = nextId();
        SSAInstruction inst { id, SSAOpcode::Unary, unary->type, 0, unary->op, {}, { opVal }, "", 0, 0, true };
        inst.sizeBytes  = sizeOfRich(unary->richType);
        inst.isUnsigned = isUnsignedRich(unary->richType);
        inst.isFloat    = unary->richType.isFloatingPoint();
        emit(std::move(inst));
        return id;
    }
    const auto* binary = dynamic_cast<const compiler::hir::HIRBinaryExpr*>(expr);
    if (binary != nullptr) {
        return lowerBinaryExpr(binary);
    }
    return std::nullopt;
}

void FunctionSSABuilder::emitBoolStoreAndBranch(uint32_t tempSlot, uint32_t boolValId, uint32_t mergeBlock)
{
    SSAInstruction st { 0, SSAOpcode::Store, compiler::parse::TypeKind::Bool, 0, {}, {}, { tempSlot, boolValId }, "", 0,
        0, false };
    st.sizeBytes  = 1;
    st.isUnsigned = true;
    emit(std::move(st));
    emit(SSAInstruction {
        0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", mergeBlock, 0, false });
}

uint32_t FunctionSSABuilder::lowerLogicalExpr(const compiler::hir::HIRLogicalExpr* logical)
{
    // [ISO/IEC 14882:2024 §7.6.14/§7.6.15] Short-circuit logical && and || evaluation.
    const uint32_t tempSlot   = allocateEntryTemp(compiler::parse::TypeKind::Bool, 1);
    const uint32_t lhsVal     = lowerExpr(logical->lhs.get());
    const uint32_t rhsBlock   = createBlock(logical->isOr ? "lor.rhs" : "land.rhs");
    const uint32_t shortBlock = createBlock(logical->isOr ? "lor.true" : "land.false");
    const uint32_t mergeBlock = createBlock(logical->isOr ? "lor.merge" : "land.merge");

    const uint32_t trueTarget  = logical->isOr ? shortBlock : rhsBlock;
    const uint32_t falseTarget = logical->isOr ? rhsBlock : shortBlock;
    emit(SSAInstruction { 0, SSAOpcode::CondBranch, compiler::parse::TypeKind::Bool, 0, {}, {}, { lhsVal }, "",
        trueTarget, falseTarget, false });

    currentBlock_             = shortBlock;
    const uint32_t shortConst = nextId();
    emit(SSAInstruction { shortConst, SSAOpcode::ConstInt, compiler::parse::TypeKind::Bool, logical->isOr ? 1 : 0, {},
        {}, {}, "", 0, 0, true });
    emitBoolStoreAndBranch(tempSlot, shortConst, mergeBlock);

    currentBlock_          = rhsBlock;
    const uint32_t rhsVal  = lowerExpr(logical->rhs.get());
    const uint32_t rhsBool = emitToBool(rhsVal);
    emitBoolStoreAndBranch(tempSlot, rhsBool, mergeBlock);

    currentBlock_        = mergeBlock;
    const uint32_t resId = nextId();
    SSAInstruction resLoad { resId, SSAOpcode::Load, compiler::parse::TypeKind::Bool, 0, {}, {}, { tempSlot }, "", 0, 0,
        true };
    resLoad.sizeBytes  = 1;
    resLoad.isUnsigned = true;
    emit(std::move(resLoad));
    return resId;
}

void FunctionSSABuilder::lowerTernaryArm(const compiler::hir::HIRExpr* armExpr, const TernaryTarget& target)
{
    const uint32_t armVal = lowerExpr(armExpr);
    if (target.hasVal && (armVal != 0u)) {
        SSAInstruction st { 0, SSAOpcode::Store, target.slotKind, 0, {}, {}, { target.tempSlot, armVal }, "", 0, 0,
            false };
        st.sizeBytes  = target.width;
        st.isUnsigned = target.isUnsigned;
        st.isFloat    = target.isFloat;
        emit(std::move(st));
    }
    emit(SSAInstruction {
        0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", target.mergeBlock, 0, false });
}

uint32_t FunctionSSABuilder::lowerTernaryExpr(const compiler::hir::HIRTernaryExpr* tern)
{
    const bool isStructVal = (tern->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !tern->richType.isPointer() && !tern->richType.isReference;
    const compiler::parse::TypeKind slotKind = isStructVal ? compiler::parse::TypeKind::Int64 : tern->type;
    const uint64_t width                     = isStructVal ? 8u : sizeOfRich(tern->richType);
    const bool hasVal                        = (tern->type != compiler::parse::TypeKind::Void);
    const uint32_t tempSlot                  = hasVal ? allocateEntryTemp(slotKind, width) : 0;
    const uint32_t condVal                   = lowerExpr(tern->condition.get());
    const uint32_t thenBlock                 = createBlock("tern.then");
    const uint32_t elseBlock                 = createBlock("tern.else");
    const uint32_t mergeBlock                = createBlock("tern.merge");
    const TernaryTarget target { tempSlot, slotKind, width, isUnsignedRich(tern->richType),
        tern->richType.isFloatingPoint(), hasVal, mergeBlock };

    emit(SSAInstruction { 0, SSAOpcode::CondBranch, compiler::parse::TypeKind::Bool, 0, {}, {}, { condVal }, "",
        thenBlock, elseBlock, false });
    currentBlock_ = thenBlock;
    lowerTernaryArm(tern->thenExpr.get(), target);
    currentBlock_ = elseBlock;
    lowerTernaryArm(tern->elseExpr.get(), target);

    currentBlock_ = mergeBlock;
    if (!hasVal) {
        return 0;
    }
    const uint32_t resId = nextId();
    SSAInstruction ld { resId, SSAOpcode::Load, slotKind, 0, {}, {}, { tempSlot }, "", 0, 0, true };
    ld.sizeBytes  = width;
    ld.isUnsigned = target.isUnsigned;
    ld.isFloat    = target.isFloat;
    emit(std::move(ld));
    return resId;
}

std::optional<uint32_t> FunctionSSABuilder::tryLowerControlOrAssignExpr(const compiler::hir::HIRExpr* expr)
{
    const auto* logical = dynamic_cast<const compiler::hir::HIRLogicalExpr*>(expr);
    if (logical != nullptr) {
        return lowerLogicalExpr(logical);
    }
    const auto* tern = dynamic_cast<const compiler::hir::HIRTernaryExpr*>(expr);
    if (tern != nullptr) {
        return lowerTernaryExpr(tern);
    }
    const auto* assign = dynamic_cast<const compiler::hir::HIRAssignExpr*>(expr);
    if (assign != nullptr) {
        const uint32_t rhsVal = lowerExpr(assign->value.get());
        SSAInstruction st { 0, SSAOpcode::Store, assign->type, 0, {}, {}, { slotValues_[assign->localIndex], rhsVal },
            "", 0, 0, false };
        applySlotAttrs(st, assign->localIndex, assign->richType);
        emit(std::move(st));
        return rhsVal;
    }
    return std::nullopt;
}

uint32_t FunctionSSABuilder::emitCallInst(
    SSAOpcode opcode, CallMetadata meta, std::vector<uint32_t> opIds, std::vector<compiler::parse::TypeKind> argTypes)
{
    const bool returnsValue = (meta.type != compiler::parse::TypeKind::Void) && !meta.hasAggRetDest;
    const uint32_t id       = returnsValue ? nextId() : 0;
    SSAInstruction inst { id, opcode, meta.type, 0, {}, {}, std::move(opIds), std::move(meta.calleeSymbol), 0, 0,
        returnsValue };
    inst.sizeBytes      = sizeOfRich(meta.richType);
    inst.isUnsigned     = isUnsignedRich(meta.richType);
    inst.isFloat        = meta.richType.isFloatingPoint();
    inst.callArgTypes   = std::move(argTypes);
    inst.callArgABIs    = std::move(meta.callArgABIs);
    inst.callReturnABI  = meta.callReturnABI;
    inst.callHasSret    = meta.callHasSret;
    inst.callIsVariadic = meta.callIsVariadic;
    inst.hasAggRetDest  = meta.hasAggRetDest;
    if (!unwindStack_.empty()) {
        inst.unwindBlock = unwindStack_.back().lpadBlock;
    }
    emit(std::move(inst));
    return id;
}

void FunctionSSABuilder::lowerCallArgs(const std::vector<std::unique_ptr<compiler::hir::HIRExpr>>& args,
    const compiler::hir::HIRExpr* aggRetDest, std::vector<uint32_t>& opIds,
    std::vector<compiler::parse::TypeKind>& argTypes)
{
    for (const std::unique_ptr<compiler::hir::HIRExpr>& arg : args) {
        opIds.push_back(lowerExpr(arg.get()));
        argTypes.push_back(arg->richType.toTypeKind());
    }
    if (aggRetDest != nullptr) {
        opIds.push_back(lowerExpr(aggRetDest));
    }
}

uint32_t FunctionSSABuilder::lowerAtomicFetchAddOrSub(
    const compiler::hir::HIRAtomicExpr* at, uint32_t ptrId, uint32_t valId)
{
    uint32_t effValId = valId;
    if (at->op == compiler::hir::HIRAtomicOp::FetchSub) {
        const uint32_t negId = nextId();
        SSAInstruction neg { negId, SSAOpcode::Unary, at->type, 0, compiler::parse::UnaryOp::Negate, {}, { valId }, "",
            0, 0, true };
        neg.sizeBytes = at->sizeBytes;
        emit(std::move(neg));
        effValId = negId;
    }
    const uint32_t id = nextId();
    SSAInstruction inst { id, SSAOpcode::AtomicFetchAdd, at->type, 0, {}, {}, { ptrId, effValId }, "", 0, 0, true };
    inst.sizeBytes      = at->sizeBytes;
    inst.atomicMemOrder = at->memoryOrder;
    emit(std::move(inst));
    return id;
}

uint32_t FunctionSSABuilder::lowerAtomicExpr(const compiler::hir::HIRAtomicExpr* at)
{
    if (at->op == compiler::hir::HIRAtomicOp::Fence) {
        SSAInstruction inst { 0, SSAOpcode::AtomicFence, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", 0, 0,
            false };
        inst.atomicMemOrder = at->memoryOrder;
        emit(std::move(inst));
        return 0;
    }
    const uint32_t ptrId = lowerExpr(at->ptr.get());
    if (at->op == compiler::hir::HIRAtomicOp::Load) {
        const uint32_t id = nextId();
        SSAInstruction inst { id, SSAOpcode::AtomicLoad, at->type, 0, {}, {}, { ptrId }, "", 0, 0, true };
        inst.sizeBytes      = at->sizeBytes;
        inst.atomicMemOrder = at->memoryOrder;
        emit(std::move(inst));
        return id;
    }
    const uint32_t valId = lowerExpr(at->value.get());
    if (at->op == compiler::hir::HIRAtomicOp::Store) {
        SSAInstruction inst { 0, SSAOpcode::AtomicStore, compiler::parse::TypeKind::Void, 0, {}, {}, { ptrId, valId },
            "", 0, 0, false };
        inst.sizeBytes      = at->sizeBytes;
        inst.atomicMemOrder = at->memoryOrder;
        emit(std::move(inst));
        return 0;
    }
    if (at->op == compiler::hir::HIRAtomicOp::Exchange) {
        const uint32_t id = nextId();
        SSAInstruction inst { id, SSAOpcode::AtomicExchange, at->type, 0, {}, {}, { ptrId, valId }, "", 0, 0, true };
        inst.sizeBytes      = at->sizeBytes;
        inst.atomicMemOrder = at->memoryOrder;
        emit(std::move(inst));
        return id;
    }
    if ((at->op == compiler::hir::HIRAtomicOp::FetchAdd) || (at->op == compiler::hir::HIRAtomicOp::FetchSub)) {
        return lowerAtomicFetchAddOrSub(at, ptrId, valId);
    }
    const uint32_t expPtrId = lowerExpr(at->expectedPtr.get());
    const uint32_t id       = nextId();
    SSAInstruction inst { id, SSAOpcode::AtomicCompareExchange, compiler::parse::TypeKind::Bool, 0, {}, {},
        { ptrId, expPtrId, valId }, "", 0, 0, true };
    inst.sizeBytes      = at->sizeBytes;
    inst.atomicMemOrder = at->memoryOrder;
    emit(std::move(inst));
    return id;
}

std::optional<uint32_t> FunctionSSABuilder::tryLowerCallExpr(const compiler::hir::HIRExpr* expr)
{
    const auto* call = dynamic_cast<const compiler::hir::HIRCallExpr*>(expr);
    if (call != nullptr) {
        const bool hasAggDest = (call->aggRetDest != nullptr);
        std::vector<uint32_t> argIds;
        std::vector<compiler::parse::TypeKind> argTypes;
        argIds.reserve(call->args.size() + (hasAggDest ? 1u : 0u));
        argTypes.reserve(call->args.size());
        lowerCallArgs(call->args, call->aggRetDest.get(), argIds, argTypes);
        CallMetadata meta { call->type, call->richType, call->calleeSymbol, call->callArgABIs, call->callReturnABI,
            call->callHasSret, call->callIsVariadic, hasAggDest };
        return emitCallInst(SSAOpcode::Call, std::move(meta), std::move(argIds), std::move(argTypes));
    }
    const auto* icall = dynamic_cast<const compiler::hir::HIRCallIndirectExpr*>(expr);
    if (icall != nullptr) {
        const bool hasAggDest = (icall->aggRetDest != nullptr);
        std::vector<uint32_t> opIds;
        std::vector<compiler::parse::TypeKind> argTypes;
        opIds.reserve(1u + icall->args.size() + (hasAggDest ? 1u : 0u));
        argTypes.reserve(icall->args.size());
        opIds.push_back(lowerExpr(icall->calleeAddr.get()));
        lowerCallArgs(icall->args, icall->aggRetDest.get(), opIds, argTypes);
        CallMetadata meta { icall->type, icall->richType, "", icall->callArgABIs, icall->callReturnABI,
            icall->callHasSret, icall->callIsVariadic, hasAggDest };
        return emitCallInst(SSAOpcode::CallIndirect, std::move(meta), std::move(opIds), std::move(argTypes));
    }
    return std::nullopt;
}

std::optional<uint32_t> FunctionSSABuilder::tryLowerSpecialExpr(const compiler::hir::HIRExpr* expr)
{
    const auto* at = dynamic_cast<const compiler::hir::HIRAtomicExpr*>(expr);
    if (at != nullptr) {
        return lowerAtomicExpr(at);
    }
    const auto* vas = dynamic_cast<const compiler::hir::HIRVaStartExpr*>(expr);
    if (vas != nullptr) {
        const uint32_t addrId = lowerExpr(vas->vaListAddr.get());
        emit(SSAInstruction {
            0, SSAOpcode::VaStart, compiler::parse::TypeKind::Void, 0, {}, {}, { addrId }, "", 0, 0, false });
        return 0u;
    }
    const auto* dc = dynamic_cast<const compiler::hir::HIRDynCastExpr*>(expr);
    if (dc != nullptr) {
        const uint32_t srcId = lowerExpr(dc->srcPtr.get());
        const uint32_t id    = nextId();
        SSAInstruction inst { id, SSAOpcode::DynCast, compiler::parse::TypeKind::Int64, 0, {}, {}, { srcId },
            dc->targetRttiSym, 0, 0, true };
        inst.sizeBytes  = 8;
        inst.isUnsigned = true;
        emit(std::move(inst));
        return id;
    }
    const auto* th = dynamic_cast<const compiler::hir::HIRThrowExpr*>(expr);
    if (th != nullptr) {
        if (th->value != nullptr) {
            [[maybe_unused]] const uint32_t thrownVal = lowerExpr(th->value.get());
        }
        emit(SSAInstruction {
            0, SSAOpcode::Call, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "__cxa_rethrow", 0, 0, false });
        return 0u;
    }
    const auto* seq = dynamic_cast<const compiler::hir::HIRSeqExpr*>(expr);
    if (seq != nullptr) {
        lowerStmtList(seq->stmts);
        return (seq->result != nullptr) ? lowerExpr(seq->result.get()) : 0u;
    }
    return std::nullopt;
}

uint32_t FunctionSSABuilder::lowerExpr(const compiler::hir::HIRExpr* expr)
{
    if (expr == nullptr) {
        return 0;
    }
    std::optional<uint32_t> res = tryLowerConstExpr(expr);
    if (res.has_value()) {
        return *res;
    }
    res = tryLowerRefExpr(expr);
    if (res.has_value()) {
        return *res;
    }
    res = tryLowerMemOrOpExpr(expr);
    if (res.has_value()) {
        return *res;
    }
    res = tryLowerControlOrAssignExpr(expr);
    if (res.has_value()) {
        return *res;
    }
    res = tryLowerCallExpr(expr);
    if (res.has_value()) {
        return *res;
    }
    res = tryLowerSpecialExpr(expr);
    return res.value_or(0u);
}

/// @endcond

} // namespace detail
} // namespace compiler::ssa
