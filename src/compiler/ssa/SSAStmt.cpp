/**
 * @file SSAStmt.cpp
 * @brief HIR statement, control-flow, and label-collection lowering methods for FunctionSSABuilder.
 */
#include "SSAInternal.hpp"

#include <utility>

namespace compiler::ssa {
namespace detail {

/// @cond INTERNAL

void FunctionSSABuilder::lowerStmtList(const std::vector<std::unique_ptr<compiler::hir::HIRStmt>>& stmts)
{
    for (const std::unique_ptr<compiler::hir::HIRStmt>& stmt : stmts) {
        if (currentBlockTerminated() && !containsLabelStmt(stmt.get())) {
            continue;
        }
        lowerStmt(stmt.get());
    }
}

void FunctionSSABuilder::lowerAsmStmt(const compiler::hir::HIRAsmStmt* asmStmt)
{
    std::vector<uint32_t> operands;
    operands.reserve(asmStmt->outputAddrs.size() + asmStmt->inputs.size());
    for (const std::unique_ptr<compiler::hir::HIRExpr>& outAddr : asmStmt->outputAddrs) {
        operands.push_back(lowerExpr(outAddr.get()));
    }
    for (const std::unique_ptr<compiler::hir::HIRExpr>& inExpr : asmStmt->inputs) {
        operands.push_back(lowerExpr(inExpr.get()));
    }
    SSAInstruction inst;
    inst.opcode     = SSAOpcode::InlineAsm;
    inst.type       = compiler::parse::TypeKind::Void;
    inst.immValue   = static_cast<int64_t>(asmStmt->outputAddrs.size());
    inst.operands   = std::move(operands);
    inst.hasResult  = false;
    inst.isVolatile = asmStmt->isVolatile;
    inst.asmData    = SSAAsmPayload { asmStmt->isVolatile, asmStmt->asmTemplate, asmStmt->outputConstraints,
        asmStmt->inputConstraints, asmStmt->clobbers };
    emit(std::move(inst));
}

void FunctionSSABuilder::lowerSwitchStmt(const compiler::hir::HIRSwitchStmt* sw)
{
    const uint32_t condVal   = lowerExpr(sw->condition.get());
    const uint32_t exitBlock = createBlock("sw.exit");
    uint32_t defaultBlock    = exitBlock;
    std::vector<uint32_t> armBlocks;
    armBlocks.reserve(sw->cases.size());
    for (const compiler::hir::HIRSwitchCase& sc : sw->cases) {
        const uint32_t blk = createBlock(sc.isDefault ? "sw.default" : "sw.case");
        armBlocks.push_back(blk);
        if (sc.isDefault) {
            defaultBlock = blk;
        }
    }
    for (size_t i = 0; i < sw->cases.size(); ++i) {
        if (sw->cases[i].isDefault) {
            continue;
        }
        const uint32_t nextCheck = createBlock("sw.next");
        const uint32_t caseConst = nextId();
        SSAInstruction cInst { caseConst, SSAOpcode::ConstInt, compiler::parse::TypeKind::Int64, sw->cases[i].value, {},
            {}, {}, "", 0, 0, true };
        cInst.sizeBytes = 8;
        emit(std::move(cInst));
        const uint32_t eqId = nextId();
        SSAInstruction cmpInst { eqId, SSAOpcode::Binary, compiler::parse::TypeKind::Bool, 0, {},
            compiler::parse::BinaryOp::Eq, { condVal, caseConst }, "", 0, 0, true };
        cmpInst.sizeBytes = 8;
        emit(std::move(cmpInst));
        emit(SSAInstruction { 0, SSAOpcode::CondBranch, compiler::parse::TypeKind::Bool, 0, {}, {}, { eqId }, "",
            armBlocks[i], nextCheck, false });
        currentBlock_ = nextCheck;
    }
    emit(SSAInstruction {
        0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", defaultBlock, 0, false });

    const uint32_t enclosingContinue = loopStack_.empty() ? 0u : loopStack_.back().continueBlock;
    loopStack_.push_back(LoopTargets { enclosingContinue, exitBlock });
    for (size_t i = 0; i < sw->cases.size(); ++i) {
        currentBlock_ = armBlocks[i];
        lowerStmtList(sw->cases[i].body);
        if (!currentBlockTerminated()) {
            const uint32_t fallTarget = ((i + 1u) < armBlocks.size()) ? armBlocks[i + 1u] : exitBlock;
            emit(SSAInstruction {
                0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", fallTarget, 0, false });
        }
    }
    loopStack_.pop_back();
    currentBlock_ = exitBlock;
}

void FunctionSSABuilder::lowerDoWhileStmt(const compiler::hir::HIRDoWhileStmt* dw)
{
    const uint32_t bodyBlock = createBlock("do.body");
    const uint32_t condBlock = createBlock("do.cond");
    const uint32_t exitBlock = createBlock("do.exit");
    emit(SSAInstruction {
        0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", bodyBlock, 0, false });

    loopStack_.push_back(LoopTargets { condBlock, exitBlock });
    currentBlock_ = bodyBlock;
    lowerStmtList(dw->body);
    if (!currentBlockTerminated()) {
        emit(SSAInstruction {
            0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", condBlock, 0, false });
    }
    loopStack_.pop_back();

    currentBlock_          = condBlock;
    const uint32_t condVal = lowerExpr(dw->condition.get());
    emit(SSAInstruction { 0, SSAOpcode::CondBranch, compiler::parse::TypeKind::Bool, 0, {}, {}, { condVal }, "",
        bodyBlock, exitBlock, false });
    currentBlock_ = exitBlock;
}

void FunctionSSABuilder::lowerWhileStmt(const compiler::hir::HIRWhileStmt* whileStmt)
{
    const uint32_t condBlock = createBlock("while.cond");
    const uint32_t bodyBlock = createBlock("while.body");
    const uint32_t exitBlock = createBlock("while.exit");
    emit(SSAInstruction {
        0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", condBlock, 0, false });

    currentBlock_          = condBlock;
    const uint32_t condVal = lowerExpr(whileStmt->condition.get());
    emit(SSAInstruction { 0, SSAOpcode::CondBranch, compiler::parse::TypeKind::Bool, 0, {}, {}, { condVal }, "",
        bodyBlock, exitBlock, false });

    loopStack_.push_back(LoopTargets { condBlock, exitBlock });
    currentBlock_ = bodyBlock;
    lowerStmtList(whileStmt->body);
    if (!currentBlockTerminated()) {
        emit(SSAInstruction {
            0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", condBlock, 0, false });
    }
    loopStack_.pop_back();
    currentBlock_ = exitBlock;
}

void FunctionSSABuilder::lowerForStmt(const compiler::hir::HIRForStmt* forStmt)
{
    if (forStmt->init != nullptr) {
        lowerStmt(forStmt->init.get());
        if (currentBlockTerminated()) {
            return;
        }
    }
    const uint32_t condBlock = createBlock("for.cond");
    const uint32_t bodyBlock = createBlock("for.body");
    const uint32_t incBlock  = createBlock("for.inc");
    const uint32_t exitBlock = createBlock("for.exit");
    emit(SSAInstruction {
        0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", condBlock, 0, false });

    currentBlock_ = condBlock;
    if (forStmt->condition != nullptr) {
        const uint32_t condVal = lowerExpr(forStmt->condition.get());
        emit(SSAInstruction { 0, SSAOpcode::CondBranch, compiler::parse::TypeKind::Bool, 0, {}, {}, { condVal }, "",
            bodyBlock, exitBlock, false });
    } else {
        emit(SSAInstruction {
            0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", bodyBlock, 0, false });
    }

    loopStack_.push_back(LoopTargets { incBlock, exitBlock });
    currentBlock_ = bodyBlock;
    lowerStmtList(forStmt->body);
    if (!currentBlockTerminated()) {
        emit(SSAInstruction {
            0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", incBlock, 0, false });
    }
    loopStack_.pop_back();

    currentBlock_ = incBlock;
    if (forStmt->increment != nullptr) {
        lowerExpr(forStmt->increment.get());
    }
    if (!currentBlockTerminated()) {
        emit(SSAInstruction {
            0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", condBlock, 0, false });
    }
    currentBlock_ = exitBlock;
}

void FunctionSSABuilder::lowerIfStmt(const compiler::hir::HIRIfStmt* ifStmt)
{
    const uint32_t condVal   = lowerExpr(ifStmt->condition.get());
    const uint32_t condBlock = currentBlock_;
    const uint32_t thenBlock = createBlock("if.then");

    if (ifStmt->elseStmts.empty()) {
        const uint32_t mergeBlock = createBlock("if.merge");
        ssaFn_.blocks[condBlock].instructions.push_back(SSAInstruction { 0, SSAOpcode::CondBranch,
            compiler::parse::TypeKind::Bool, 0, {}, {}, { condVal }, "", thenBlock, mergeBlock, false });
        currentBlock_ = thenBlock;
        lowerStmtList(ifStmt->thenStmts);
        if (!currentBlockTerminated()) {
            emit(SSAInstruction {
                0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", mergeBlock, 0, false });
        }
        currentBlock_ = mergeBlock;
        return;
    }

    const uint32_t elseBlock = createBlock("if.else");
    ssaFn_.blocks[condBlock].instructions.push_back(SSAInstruction { 0, SSAOpcode::CondBranch,
        compiler::parse::TypeKind::Bool, 0, {}, {}, { condVal }, "", thenBlock, elseBlock, false });
    currentBlock_ = thenBlock;
    lowerStmtList(ifStmt->thenStmts);
    const bool thenFallsThrough = !currentBlockTerminated();
    const uint32_t thenEndBlock = currentBlock_;

    currentBlock_ = elseBlock;
    lowerStmtList(ifStmt->elseStmts);
    const bool elseFallsThrough = !currentBlockTerminated();
    const uint32_t elseEndBlock = currentBlock_;

    if (thenFallsThrough || elseFallsThrough) {
        const uint32_t mergeBlock = createBlock("if.merge");
        if (thenFallsThrough) {
            ssaFn_.blocks[thenEndBlock].instructions.push_back(SSAInstruction {
                0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", mergeBlock, 0, false });
        }
        if (elseFallsThrough) {
            ssaFn_.blocks[elseEndBlock].instructions.push_back(SSAInstruction {
                0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", mergeBlock, 0, false });
        }
        currentBlock_ = mergeBlock;
    }
}

bool FunctionSSABuilder::tryLowerSimpleStmt(const compiler::hir::HIRStmt* stmt)
{
    const auto* varDecl = dynamic_cast<const compiler::hir::HIRVarDeclStmt*>(stmt);
    if (varDecl != nullptr) {
        if (varDecl->initializer != nullptr) {
            const uint32_t initVal = lowerExpr(varDecl->initializer.get());
            SSAInstruction st { 0, SSAOpcode::Store, varDecl->type, 0, {}, {},
                { slotValues_[varDecl->localIndex], initVal }, "", 0, 0, false };
            applySlotAttrs(st, varDecl->localIndex, varDecl->richType);
            emit(std::move(st));
        }
        return true;
    }
    const auto* ret = dynamic_cast<const compiler::hir::HIRReturnStmt*>(stmt);
    if (ret != nullptr) {
        if (ret->value != nullptr) {
            const uint32_t val = lowerExpr(ret->value.get());
            SSAInstruction retInst { 0, SSAOpcode::Return, hirFn_.returnType, 0, {}, {}, { val }, "", 0, 0, false };
            retInst.isFloat = isFloatTypeKind(hirFn_.returnType);
            emit(std::move(retInst));
        } else {
            emit(SSAInstruction {
                0, SSAOpcode::Return, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", 0, 0, false });
        }
        return true;
    }
    const auto* exprStmt = dynamic_cast<const compiler::hir::HIRExprStmt*>(stmt);
    if (exprStmt != nullptr) {
        lowerExpr(exprStmt->expr.get());
        return true;
    }
    const auto* block = dynamic_cast<const compiler::hir::HIRBlockStmt*>(stmt);
    if (block != nullptr) {
        lowerStmtList(block->stmts);
        return true;
    }
    const auto* asmStmt = dynamic_cast<const compiler::hir::HIRAsmStmt*>(stmt);
    if (asmStmt != nullptr) {
        lowerAsmStmt(asmStmt);
        return true;
    }
    return false;
}

bool FunctionSSABuilder::tryLowerJumpStmt(const compiler::hir::HIRStmt* stmt)
{
    const auto* brk = dynamic_cast<const compiler::hir::HIRBreakStmt*>(stmt);
    if (brk != nullptr) {
        (void)brk;
        if (!loopStack_.empty() && !currentBlockTerminated()) {
            emit(SSAInstruction { 0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "",
                loopStack_.back().breakBlock, 0, false });
        }
        return true;
    }
    const auto* cont = dynamic_cast<const compiler::hir::HIRContinueStmt*>(stmt);
    if (cont != nullptr) {
        (void)cont;
        if (!loopStack_.empty() && !currentBlockTerminated()) {
            emit(SSAInstruction { 0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "",
                loopStack_.back().continueBlock, 0, false });
        }
        return true;
    }
    const auto* ls = dynamic_cast<const compiler::hir::HIRLabelStmt*>(stmt);
    if (ls != nullptr) {
        const uint32_t targetBlk = labelBlocks_[ls->labelName];
        if (!currentBlockTerminated()) {
            emit(SSAInstruction {
                0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", targetBlk, 0, false });
        }
        currentBlock_ = targetBlk;
        lowerStmt(ls->stmt.get());
        return true;
    }
    const auto* gs = dynamic_cast<const compiler::hir::HIRGotoStmt*>(stmt);
    if (gs != nullptr) {
        const decltype((labelBlocks_).end()) it = labelBlocks_.find(gs->targetLabel);
        if ((it != labelBlocks_.end()) && !currentBlockTerminated()) {
            emit(SSAInstruction {
                0, SSAOpcode::Branch, compiler::parse::TypeKind::Void, 0, {}, {}, {}, "", it->second, 0, false });
        }
        return true;
    }
    return false;
}

bool FunctionSSABuilder::tryLowerControlStmt(const compiler::hir::HIRStmt* stmt)
{
    const auto* tryStmt = dynamic_cast<const compiler::hir::HIRTryStmt*>(stmt);
    if (tryStmt != nullptr) {
        lowerTryStmt(tryStmt);
        return true;
    }
    const auto* dw = dynamic_cast<const compiler::hir::HIRDoWhileStmt*>(stmt);
    if (dw != nullptr) {
        lowerDoWhileStmt(dw);
        return true;
    }
    const auto* sw = dynamic_cast<const compiler::hir::HIRSwitchStmt*>(stmt);
    if (sw != nullptr) {
        lowerSwitchStmt(sw);
        return true;
    }
    const auto* whileStmt = dynamic_cast<const compiler::hir::HIRWhileStmt*>(stmt);
    if (whileStmt != nullptr) {
        lowerWhileStmt(whileStmt);
        return true;
    }
    const auto* forStmt = dynamic_cast<const compiler::hir::HIRForStmt*>(stmt);
    if (forStmt != nullptr) {
        lowerForStmt(forStmt);
        return true;
    }
    const auto* ifStmt = dynamic_cast<const compiler::hir::HIRIfStmt*>(stmt);
    if (ifStmt != nullptr) {
        lowerIfStmt(ifStmt);
        return true;
    }
    return false;
}

void FunctionSSABuilder::lowerStmt(const compiler::hir::HIRStmt* stmt)
{
    if (tryLowerSimpleStmt(stmt) || tryLowerControlStmt(stmt)) {
        return;
    }
    if (!tryLowerJumpStmt(stmt)) {
        return;
    }
}

bool FunctionSSABuilder::containsLabelStmt(const compiler::hir::HIRStmt* stmt)
{
    std::vector<const compiler::hir::HIRStmt*> worklist;
    worklist.push_back(stmt);
    while (!worklist.empty()) {
        const compiler::hir::HIRStmt* cur = worklist.back();
        worklist.pop_back();
        if (cur == nullptr) {
            continue;
        }
        if (dynamic_cast<const compiler::hir::HIRLabelStmt*>(cur) != nullptr) {
            return true;
        }
        enqueueLabelSearchChildren(cur, worklist);
    }
    return false;
}

void FunctionSSABuilder::precollectLabelBlocks(const std::vector<std::unique_ptr<compiler::hir::HIRStmt>>& stmts)
{
    std::vector<const compiler::hir::HIRStmt*> worklist;
    pushStmtsReverse(stmts, worklist);
    while (!worklist.empty()) {
        const compiler::hir::HIRStmt* cur = worklist.back();
        worklist.pop_back();
        if (cur == nullptr) {
            continue;
        }
        const auto* ls = dynamic_cast<const compiler::hir::HIRLabelStmt*>(cur);
        if (ls != nullptr) {
            if (!labelBlocks_.contains(ls->labelName)) {
                labelBlocks_[ls->labelName] = createBlock("lbl." + ls->labelName);
            }
            worklist.push_back(ls->stmt.get());
            continue;
        }
        enqueuePrecollectControlChildren(cur, worklist);
        enqueuePrecollectSwitchOrTryChildren(cur, worklist);
    }
}

/// @endcond

} // namespace detail
} // namespace compiler::ssa
