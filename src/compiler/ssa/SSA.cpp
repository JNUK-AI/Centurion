/**
 * @file SSA.cpp
 * @brief HIR-to-SSA control-flow graph construction core and module builder.
 */
#include "SSAInternal.hpp"

#include <utility>

/// @cond INTERNAL
namespace compiler::ssa {
namespace detail {

bool isTerminator(SSAOpcode op)
{
    return (op == SSAOpcode::Return) || (op == SSAOpcode::Branch) || (op == SSAOpcode::CondBranch)
        || (op == SSAOpcode::Resume);
}

uint8_t sizeOfRich(const compiler::parse::Type& t)
{
    // [ISO/IEC 14882:2024 §7.3.3] Decayed array, pointer, and reference SSA values are 64-bit addresses.
    if (t.isArray() || t.isPointer() || t.isReference) {
        return 8;
    }
    const uint64_t sz = t.scalarSizeBytes();
    if ((sz == 0) || (sz > 8)) {
        return 8;
    }
    return static_cast<uint8_t>(sz);
}

bool isUnsignedRich(const compiler::parse::Type& t)
{
    return t.isUnsigned() || t.isPointer() || t.isArray() || t.isReference
        || (t.base == compiler::parse::BaseTypeKind::NullPtr) || (t.base == compiler::parse::BaseTypeKind::Bool);
}

uint8_t sizeOfTypeKind(compiler::parse::TypeKind kind)
{
    switch (kind) {
    case compiler::parse::TypeKind::Bool:
        return 1;
    case compiler::parse::TypeKind::Int32:
    case compiler::parse::TypeKind::Float32:
        return 4;
    case compiler::parse::TypeKind::Int64:
    case compiler::parse::TypeKind::Float64:
    case compiler::parse::TypeKind::Void:
        return 8;
    default:
        break;
    }
    return 8;
}

bool isFloatTypeKind(compiler::parse::TypeKind kind)
{
    return (kind == compiler::parse::TypeKind::Float32) || (kind == compiler::parse::TypeKind::Float64);
}

bool isComparisonOp(compiler::parse::BinaryOp op)
{
    return (op == compiler::parse::BinaryOp::Eq) || (op == compiler::parse::BinaryOp::Ne)
        || (op == compiler::parse::BinaryOp::Lt) || (op == compiler::parse::BinaryOp::Le)
        || (op == compiler::parse::BinaryOp::Gt) || (op == compiler::parse::BinaryOp::Ge)
        || (op == compiler::parse::BinaryOp::Spaceship);
}

void enqueueLoopOrSwitchLabelChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist)
{
    const auto* dw = dynamic_cast<const compiler::hir::HIRDoWhileStmt*>(stmt);
    if (dw != nullptr) {
        for (const std::unique_ptr<compiler::hir::HIRStmt>& s : dw->body) {
            worklist.push_back(s.get());
        }
        return;
    }
    const auto* fs = dynamic_cast<const compiler::hir::HIRForStmt*>(stmt);
    if (fs != nullptr) {
        for (const std::unique_ptr<compiler::hir::HIRStmt>& s : fs->body) {
            worklist.push_back(s.get());
        }
        return;
    }
    const auto* sw = dynamic_cast<const compiler::hir::HIRSwitchStmt*>(stmt);
    if (sw != nullptr) {
        for (const compiler::hir::HIRSwitchCase& sc : sw->cases) {
            for (const std::unique_ptr<compiler::hir::HIRStmt>& s : sc.body) {
                worklist.push_back(s.get());
            }
        }
    }
}

void enqueueLabelSearchChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist)
{
    const auto* blk = dynamic_cast<const compiler::hir::HIRBlockStmt*>(stmt);
    if (blk != nullptr) {
        for (const std::unique_ptr<compiler::hir::HIRStmt>& s : blk->stmts) {
            worklist.push_back(s.get());
        }
        return;
    }
    const auto* ifs = dynamic_cast<const compiler::hir::HIRIfStmt*>(stmt);
    if (ifs != nullptr) {
        for (const std::unique_ptr<compiler::hir::HIRStmt>& s : ifs->thenStmts) {
            worklist.push_back(s.get());
        }
        for (const std::unique_ptr<compiler::hir::HIRStmt>& s : ifs->elseStmts) {
            worklist.push_back(s.get());
        }
        return;
    }
    const auto* ws = dynamic_cast<const compiler::hir::HIRWhileStmt*>(stmt);
    if (ws != nullptr) {
        for (const std::unique_ptr<compiler::hir::HIRStmt>& s : ws->body) {
            worklist.push_back(s.get());
        }
        return;
    }
    enqueueLoopOrSwitchLabelChildren(stmt, worklist);
}

void pushStmtsReverse(const std::vector<std::unique_ptr<compiler::hir::HIRStmt>>& stmts,
    std::vector<const compiler::hir::HIRStmt*>& worklist)
{
    for (size_t idx = stmts.size(); idx > 0; --idx) {
        worklist.push_back(stmts[idx - 1].get());
    }
}

void enqueuePrecollectControlChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist)
{
    const auto* blk = dynamic_cast<const compiler::hir::HIRBlockStmt*>(stmt);
    if (blk != nullptr) {
        pushStmtsReverse(blk->stmts, worklist);
        return;
    }
    const auto* ifs = dynamic_cast<const compiler::hir::HIRIfStmt*>(stmt);
    if (ifs != nullptr) {
        pushStmtsReverse(ifs->elseStmts, worklist);
        pushStmtsReverse(ifs->thenStmts, worklist);
        return;
    }
    const auto* ws = dynamic_cast<const compiler::hir::HIRWhileStmt*>(stmt);
    if (ws != nullptr) {
        pushStmtsReverse(ws->body, worklist);
        return;
    }
    const auto* dw = dynamic_cast<const compiler::hir::HIRDoWhileStmt*>(stmt);
    if (dw != nullptr) {
        pushStmtsReverse(dw->body, worklist);
        return;
    }
    const auto* fs = dynamic_cast<const compiler::hir::HIRForStmt*>(stmt);
    if (fs != nullptr) {
        pushStmtsReverse(fs->body, worklist);
        worklist.push_back(fs->init.get());
    }
}

void enqueuePrecollectSwitchOrTryChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist)
{
    const auto* sw = dynamic_cast<const compiler::hir::HIRSwitchStmt*>(stmt);
    if (sw != nullptr) {
        for (size_t idx = sw->cases.size(); idx > 0; --idx) {
            pushStmtsReverse(sw->cases[idx - 1].body, worklist);
        }
        return;
    }
    const auto* ts = dynamic_cast<const compiler::hir::HIRTryStmt*>(stmt);
    if (ts != nullptr) {
        pushStmtsReverse(ts->cleanupBody, worklist);
        for (size_t idx = ts->handlers.size(); idx > 0; --idx) {
            pushStmtsReverse(ts->handlers[idx - 1].body, worklist);
        }
        pushStmtsReverse(ts->tryBody, worklist);
    }
}

FunctionSSABuilder::FunctionSSABuilder(const compiler::hir::HIRFunction& hirFn)
    : hirFn_(hirFn)
{
    ssaFn_.symbolName     = hirFn.symbolName;
    ssaFn_.returnType     = hirFn.returnType;
    ssaFn_.paramTypes     = hirFn.paramTypes;
    ssaFn_.hasBody        = hirFn.hasBody;
    ssaFn_.isVariadic     = hirFn.isVariadic;
    ssaFn_.hasSretParam   = hirFn.hasSretParam;
    ssaFn_.returnABI      = hirFn.returnABI;
    ssaFn_.paramABIs      = hirFn.paramABIs;
    ssaFn_.comdatGroup    = hirFn.comdatGroup;
    ssaFn_.isWeak         = hirFn.isWeak;
    ssaFn_.isExplicitWeak = hirFn.isExplicitWeak;
    ssaFn_.isLocal        = hirFn.isLocal;
    // @satisfies REQ-ARCH-SSA-02-L02
    ssaFn_.noStackProtector = hirFn.noStackProtector;
    // @satisfies REQ-ELF-4.3-02-L04
    ssaFn_.isHiddenVisibility = hirFn.isHiddenVisibility;
}

SSAFunction FunctionSSABuilder::build()
{
    if (!hirFn_.hasBody) {
        return std::move(ssaFn_);
    }
    currentBlock_ = createBlock("entry");
    emitEntryAllocas();
    emitParamStores();
    precollectLabelBlocks(hirFn_.body);
    lowerStmtList(hirFn_.body);
    if (!currentBlockTerminated()) {
        emitImplicitReturn();
    }
    rebuildBlockCfgEdges();
    return std::move(ssaFn_);
}

void FunctionSSABuilder::emitEntryAllocas()
{
    slotValues_.reserve(hirFn_.localTypes.size());
    slotSizes_.reserve(hirFn_.localTypes.size());
    slotUnsigned_.reserve(hirFn_.localTypes.size());
    for (size_t idx = 0; idx < hirFn_.localTypes.size(); ++idx) {
        const uint32_t allocaId = nextId();
        uint64_t slotSize       = sizeOfTypeKind(hirFn_.localTypes[idx]);
        bool slotUns            = (hirFn_.localTypes[idx] == compiler::parse::TypeKind::Bool);
        if ((idx < hirFn_.localSizes.size()) && (hirFn_.localSizes[idx] > 0)) {
            slotSize = hirFn_.localSizes[idx];
        }
        if (idx < hirFn_.localRichTypes.size()) {
            slotUns = isUnsignedRich(hirFn_.localRichTypes[idx]);
        }
        SSAInstruction allocInst { allocaId, SSAOpcode::Alloca, hirFn_.localTypes[idx], static_cast<int64_t>(idx), {},
            {}, {}, "", 0, 0, true };
        allocInst.sizeBytes  = slotSize;
        allocInst.isUnsigned = slotUns;
        allocInst.isFloat    = isFloatTypeKind(hirFn_.localTypes[idx]);
        emit(std::move(allocInst));
        slotValues_.push_back(allocaId);
        slotSizes_.push_back(static_cast<uint8_t>(slotSize > 8 ? 8 : slotSize));
        slotUnsigned_.push_back(slotUns);
        slotFloat_.push_back(allocInst.isFloat && (slotSize <= 8));
    }
    nextSlotIndex_        = static_cast<uint32_t>(hirFn_.localTypes.size());
    entryAllocaInsertPos_ = ssaFn_.blocks[0].instructions.size();
}

void FunctionSSABuilder::emitParamStores()
{
    for (size_t idx = 0; idx < hirFn_.paramTypes.size(); ++idx) {
        const bool isAggParam = (idx < hirFn_.paramABIs.size()) && hirFn_.paramABIs[idx].isAggregate
            && !hirFn_.paramABIs[idx].isNonTrivialForCalls;
        if (isAggParam) {
            SSAInstruction pInst { 0, SSAOpcode::Param, hirFn_.paramTypes[idx], static_cast<int64_t>(idx), {}, {},
                { slotValues_[idx] }, "", 0, 0, false };
            pInst.sizeBytes = hirFn_.paramABIs[idx].sizeBytes;
            emit(std::move(pInst));
            continue;
        }
        const uint32_t paramVal = nextId();
        SSAInstruction pInst { paramVal, SSAOpcode::Param, hirFn_.paramTypes[idx], static_cast<int64_t>(idx), {}, {},
            {}, "", 0, 0, true };
        pInst.sizeBytes  = slotSizes_[idx];
        pInst.isUnsigned = slotUnsigned_[idx];
        pInst.isFloat    = slotFloat_[idx];
        emit(std::move(pInst));

        SSAInstruction sInst { 0, SSAOpcode::Store, hirFn_.paramTypes[idx], 0, {}, {}, { slotValues_[idx], paramVal },
            "", 0, 0, false };
        sInst.sizeBytes  = slotSizes_[idx];
        sInst.isUnsigned = slotUnsigned_[idx];
        sInst.isFloat    = slotFloat_[idx];
        emit(std::move(sInst));
    }
}

void FunctionSSABuilder::emitImplicitReturn()
{
    if (hirFn_.returnType == compiler::parse::TypeKind::Void) {
        emit(SSAInstruction { 0, SSAOpcode::Return, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", 0, 0, false });
        return;
    }
    if (isFloatTypeKind(hirFn_.returnType)) {
        const uint32_t zeroId = nextId();
        SSAInstruction zInst { zeroId, SSAOpcode::ConstFloat, hirFn_.returnType, 0, {}, {}, {}, "", 0, 0, true };
        zInst.sizeBytes = static_cast<uint64_t>((hirFn_.returnType == compiler::parse::TypeKind::Float32) ? 4 : 8);
        zInst.isFloat   = true;
        emit(std::move(zInst));
        SSAInstruction rInst { 0, SSAOpcode::Return, hirFn_.returnType, 0, {}, {}, { zeroId }, "", 0, 0, false };
        rInst.isFloat = true;
        emit(std::move(rInst));
        return;
    }
    const uint32_t zeroId = nextId();
    emit(SSAInstruction { zeroId, SSAOpcode::ConstInt, hirFn_.returnType, 0, {}, {}, {}, "", 0, 0, true });
    emit(SSAInstruction { 0, SSAOpcode::Return, hirFn_.returnType, 0, {}, {}, { zeroId }, "", 0, 0, false });
}

void FunctionSSABuilder::rebuildBlockCfgEdges()
{
    for (SSABasicBlock& bb : ssaFn_.blocks) {
        bb.predecessors.clear();
        bb.successors.clear();
    }
    for (SSABasicBlock& bb : ssaFn_.blocks) {
        if (bb.instructions.empty()) {
            continue;
        }
        const SSAInstruction& term = bb.instructions.back();
        if (term.opcode == SSAOpcode::Branch) {
            bb.successors.push_back(term.targetBlockA);
            ssaFn_.blocks[term.targetBlockA].predecessors.push_back(bb.id);
        } else if (term.opcode == SSAOpcode::CondBranch) {
            bb.successors.push_back(term.targetBlockA);
            bb.successors.push_back(term.targetBlockB);
            ssaFn_.blocks[term.targetBlockA].predecessors.push_back(bb.id);
            ssaFn_.blocks[term.targetBlockB].predecessors.push_back(bb.id);
        } else {
            // Return and Resume have no intra-function successors.
        }
    }
}

uint32_t FunctionSSABuilder::nextId()
{
    return ssaFn_.nextValueId++;
}

uint32_t FunctionSSABuilder::allocateEntryTemp(compiler::parse::TypeKind kind, uint64_t bytes)
{
    const uint32_t allocaId = nextId();
    const uint32_t slotIdx  = nextSlotIndex_++;
    SSAInstruction allocInst { allocaId, SSAOpcode::Alloca, kind, static_cast<int64_t>(slotIdx), {}, {}, {}, "", 0, 0,
        true };
    allocInst.sizeBytes                     = bytes == 0 ? 8 : bytes;
    allocInst.isUnsigned                    = (kind == compiler::parse::TypeKind::Bool);
    allocInst.isFloat                       = isFloatTypeKind(kind);
    std::vector<SSAInstruction>& entryInsts = ssaFn_.blocks[0].instructions;
    entryInsts.insert(entryInsts.begin() + static_cast<std::ptrdiff_t>(entryAllocaInsertPos_), std::move(allocInst));
    ++entryAllocaInsertPos_;
    return allocaId;
}

uint32_t FunctionSSABuilder::createBlock(std::string label)
{
    const uint32_t id = static_cast<uint32_t>(ssaFn_.blocks.size());
    ssaFn_.blocks.push_back(SSABasicBlock { id, std::move(label), {}, {}, {}, false, {} });
    return id;
}

bool FunctionSSABuilder::currentBlockTerminated() const
{
    const std::vector<SSAInstruction>& insts = ssaFn_.blocks[currentBlock_].instructions;
    return !insts.empty() && isTerminator(insts.back().opcode);
}

void FunctionSSABuilder::emit(SSAInstruction inst)
{
    ssaFn_.blocks[currentBlock_].instructions.push_back(std::move(inst));
}

void FunctionSSABuilder::applySlotAttrs(
    SSAInstruction& inst, size_t localIndex, const compiler::parse::Type& richType) const
{
    inst.sizeBytes  = (localIndex < slotSizes_.size()) ? slotSizes_[localIndex] : sizeOfRich(richType);
    inst.isUnsigned = (localIndex < slotUnsigned_.size()) ? slotUnsigned_[localIndex] : isUnsignedRich(richType);
    inst.isFloat    = (localIndex < slotFloat_.size()) ? slotFloat_[localIndex] : richType.isFloatingPoint();
    inst.isVolatile = richType.isVolatile;
}

uint32_t FunctionSSABuilder::emitToBool(uint32_t valId)
{
    const uint32_t zeroId = nextId();
    emit(SSAInstruction {
        zeroId, SSAOpcode::ConstInt, compiler::parse::TypeKind::Int64, 0, {}, {}, {}, "", 0, 0, true });
    const uint32_t boolId = nextId();
    SSAInstruction cmpInst { boolId, SSAOpcode::Binary, compiler::parse::TypeKind::Bool, 0, {},
        compiler::parse::BinaryOp::Ne, { valId, zeroId }, "", 0, 0, true };
    cmpInst.sizeBytes  = 8;
    cmpInst.isUnsigned = true;
    emit(std::move(cmpInst));
    return boolId;
}

void FunctionSSABuilder::ensureEhSlots()
{
    if (hasEhSlots_) {
        return;
    }
    hasEhSlots_ = true;
    ehExSlot_   = allocateEntryTemp(compiler::parse::TypeKind::Int64, 8u);
    ehSelSlot_  = allocateEntryTemp(compiler::parse::TypeKind::Int32, 4u);
}

uint32_t FunctionSSABuilder::getOrAddEhType(const std::string& rttiSym)
{
    const decltype((ehTypeIndex_).end()) it = ehTypeIndex_.find(rttiSym);
    if (it != ehTypeIndex_.end()) {
        return it->second;
    }
    const uint32_t idx    = static_cast<uint32_t>(ehTypeIndex_.size() + 1u);
    ehTypeIndex_[rttiSym] = idx;
    return idx;
}

} // namespace detail

SSAModule SSABuilder::build(const compiler::hir::HIRModule& hir)
{
    SSAModule module;
    module.weakUndefSymbols = hir.weakUndefSymbols;
    module.globals.reserve(hir.globals.size());
    for (const compiler::hir::HIRGlobal& g : hir.globals) {
        module.globals.push_back(SSAGlobal { g.symbolName, g.section, g.sizeBytes, g.alignBytes, g.bytes, g.relocations,
            g.comdatGroup, g.isWeak, g.isLocal, g.isHiddenVisibility });
    }
    module.functions.reserve(hir.functions.size());
    for (const compiler::hir::HIRFunction& hirFn : hir.functions) {
        detail::FunctionSSABuilder builder(hirFn);
        module.functions.push_back(builder.build());
    }
    return module;
}

} // namespace compiler::ssa
/// @endcond
