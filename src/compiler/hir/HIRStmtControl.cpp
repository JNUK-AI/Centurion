/**
 * @file HIRStmtControl.cpp
 * @brief Return, branch, loop, switch, structured-binding, and inline-asm lowering.
 */
#include "HIRStmtInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

bool isImplicitMoveEligibleReturn(StmtCtx& ctx, const compiler::parse::Expr* retVal)
{
    const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(retVal);
    if (ref == nullptr) {
        return false;
    }
    uint32_t locIdx = 0u;
    if (!ctx.self->findLocal(ref->name, locIdx) || ctx.staticLocalSymbols->contains(ref->name)) {
        return false;
    }
    const compiler::parse::Type& slotT
        = (locIdx < ctx.func->localRichTypes.size()) ? ctx.func->localRichTypes[locIdx] : ref->richType;
    const bool isLvalRef
        = (ref->richType.isReference && !ref->richType.isRvalueRef) || (slotT.isReference && !slotT.isRvalueRef);
    const bool isConstObj
        = ref->richType.isConst || ref->richType.isPointeeConst || slotT.isConst || slotT.isPointeeConst;
    return !isLvalRef && !isConstObj;
}

void emitScopeAndDtorCleanup(StmtCtx& ctx, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    ctx.self->emitDestroyScopesDownTo(0u, outStmts);
    if (ctx.currentDtorStruct != nullptr) {
        ctx.self->emitDestroyStructMembersAndBase(ctx.currentDtorStruct, outStmts);
    }
}

std::unique_ptr<HIRExpr> lowerScalarOrRefReturnValue(StmtCtx& ctx, const compiler::parse::Expr* retVal)
{
    if (ctx.func->returnRichType.isReference && (dynamic_cast<const compiler::parse::CallExpr*>(retVal) == nullptr)) {
        std::unique_ptr<HIRExpr> addr = ctx.self->lowerLValueAddr(retVal);
        if (addr == nullptr) {
            addr = ctx.self->lowerExpr(retVal);
        }
        return ctx.self->adjustStructPtrConversion(std::move(addr), retVal->richType, ctx.func->returnRichType, false);
    }
    return ctx.self->wrapImplicitCast(ctx.self->lowerExpr(retVal), ctx.func->returnRichType);
}

std::unique_ptr<HIRStmt> lowerReturnSret(StmtCtx& ctx, const compiler::parse::ReturnStmt* ret)
{
    std::unique_ptr<HIRBlockStmt> block      = makeEmptyBlock();
    const compiler::parse::StructDecl* retSd = findStructDecl(*ctx.tu, ctx.func->returnRichType.structName);
    const uint64_t retSz                     = ctx.self->sizeOfType(ctx.func->returnRichType);
    const bool isPrvalueCall                 = !ret->value->isLValue && !ret->value->richType.isReference
        && (dynamic_cast<const compiler::parse::CallExpr*>(ret->value) != nullptr);
    if (isPrvalueCall) {
        StructDestPair dsts { makeLocalRef(ctx.sretLocalSlot, makeStmtU64Type()),
            makeLocalRef(ctx.sretLocalSlot, makeStmtU64Type()), retSz, false };
        emitPrvalueOrCopyToDest(ctx, retSd, ret->value, std::move(dsts), block->stmts);
    } else if ((retSd != nullptr) && ctx.abi->isNonTrivialForCalls(retSd, ctx.tu)) {
        const bool preferMove = isImplicitMoveEligibleReturn(ctx, ret->value) || !ret->value->isLValue
            || ret->value->richType.isRvalueRef;
        ctx.self->emitStructCopyOrMove(retSd, makeLocalRef(ctx.sretLocalSlot, makeStmtU64Type()),
            ctx.self->lowerStructAddr(ret->value), preferMove, block->stmts);
    } else {
        ctx.self->emitCopyBytes(makeLocalRef(ctx.sretLocalSlot, makeStmtU64Type()),
            ctx.self->lowerStructAddr(ret->value), retSz, block->stmts);
    }
    emitScopeAndDtorCleanup(ctx, block->stmts);
    std::unique_ptr<HIRReturnStmt> node = std::make_unique<HIRReturnStmt>();
    node->value                         = makeLocalRef(ctx.sretLocalSlot, makeStmtU64Type());
    block->stmts.push_back(std::move(node));
    return block;
}

std::unique_ptr<HIRStmt> lowerReturnRegAgg(StmtCtx& ctx, const compiler::parse::ReturnStmt* ret, bool needScopeCleanup)
{
    if (!needScopeCleanup) {
        std::unique_ptr<HIRReturnStmt> node = std::make_unique<HIRReturnStmt>();
        node->value                         = ctx.self->lowerStructAddr(ret->value);
        return node;
    }
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    const uint32_t tmpSlot
        = ctx.self->declareLocal("__ret_agg_" + std::to_string(ctx.func->localTypes.size()), ctx.func->returnRichType);
    block->stmts.push_back(makeVarDecl(tmpSlot, ctx.func->returnRichType));
    ctx.self->emitCopyBytes(
        makeAddrOfLocal(tmpSlot), ctx.self->lowerStructAddr(ret->value), ctx.func->returnABI.sizeBytes, block->stmts);
    emitScopeAndDtorCleanup(ctx, block->stmts);
    std::unique_ptr<HIRReturnStmt> node = std::make_unique<HIRReturnStmt>();
    node->value                         = makeAddrOfLocal(tmpSlot);
    block->stmts.push_back(std::move(node));
    return block;
}

std::unique_ptr<HIRStmt> lowerReturnScalarOrVoid(
    StmtCtx& ctx, const compiler::parse::ReturnStmt* ret, bool needScopeCleanup)
{
    if (!needScopeCleanup) {
        std::unique_ptr<HIRReturnStmt> node = std::make_unique<HIRReturnStmt>();
        if (ret->value != nullptr) {
            node->value = lowerScalarOrRefReturnValue(ctx, ret->value);
        }
        return node;
    }
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    std::unique_ptr<HIRExpr> retExpr;
    if (ret->value != nullptr) {
        const uint32_t tmpSlot = ctx.self->declareLocal(
            "__ret_tmp_" + std::to_string(ctx.func->localTypes.size()), ctx.func->returnRichType);
        block->stmts.push_back(
            makeVarDecl(tmpSlot, ctx.func->returnRichType, lowerScalarOrRefReturnValue(ctx, ret->value)));
        retExpr = makeLocalRef(tmpSlot, ctx.func->returnRichType);
    }
    emitScopeAndDtorCleanup(ctx, block->stmts);
    std::unique_ptr<HIRReturnStmt> node = std::make_unique<HIRReturnStmt>();
    node->value                         = std::move(retExpr);
    block->stmts.push_back(std::move(node));
    return block;
}

std::unique_ptr<HIRStmt> lowerReturnStmt(StmtCtx& ctx, const compiler::parse::ReturnStmt* ret)
{
    const bool needScopeCleanup = ctx.self->hasActiveDtors() || (ctx.currentDtorStruct != nullptr);
    if (ctx.hasSretLocal && (ret->value != nullptr)) {
        return lowerReturnSret(ctx, ret);
    }
    if (ctx.func->returnABI.isAggregate && !ctx.func->returnABI.isMemory && (ret->value != nullptr)) {
        return lowerReturnRegAgg(ctx, ret, needScopeCleanup);
    }
    const bool isVoidRet = (ctx.func->returnRichType.base == compiler::parse::BaseTypeKind::Void)
        && !ctx.func->returnRichType.isPointer();
    if (isVoidRet && (ret->value != nullptr)) {
        std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
        block->stmts.push_back(makeStmtExprStmt(ctx.self->lowerExpr(ret->value)));
        if (needScopeCleanup) {
            emitScopeAndDtorCleanup(ctx, block->stmts);
        }
        block->stmts.push_back(std::make_unique<HIRReturnStmt>());
        return block;
    }
    return lowerReturnScalarOrVoid(ctx, ret, needScopeCleanup);
}

std::unique_ptr<HIRStmt> lowerIfStmtNode(StmtCtx& ctx, const compiler::parse::IfStmt* ifStmt)
{
    if (ifStmt->isConstexpr && ifStmt->condition->hasConstValue) {
        std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
        ctx.scopes->emplace_back();
        if (ifStmt->init != nullptr) {
            block->stmts.push_back(ctx.self->lowerStmt(ifStmt->init));
        }
        if (ifStmt->condition->constValue != 0) {
            ctx.self->lowerBranchInto(ifStmt->thenBranch, block->stmts);
        } else if (ifStmt->elseBranch != nullptr) {
            ctx.self->lowerBranchInto(ifStmt->elseBranch, block->stmts);
        } else {
            // Discarded constexpr branch produces no HIR.
        }
        ctx.scopes->pop_back();
        return block;
    }
    std::unique_ptr<HIRBlockStmt> wrapper;
    if (ifStmt->init != nullptr) {
        wrapper = makeEmptyBlock();
        ctx.scopes->emplace_back();
        wrapper->stmts.push_back(ctx.self->lowerStmt(ifStmt->init));
    }
    std::unique_ptr<HIRIfStmt> node = std::make_unique<HIRIfStmt>();
    node->condition = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(ifStmt->condition), makeBoolType());
    ctx.self->lowerBranchInto(ifStmt->thenBranch, node->thenStmts);
    if (ifStmt->elseBranch != nullptr) {
        ctx.self->lowerBranchInto(ifStmt->elseBranch, node->elseStmts);
    }
    if (wrapper != nullptr) {
        wrapper->stmts.push_back(std::move(node));
        ctx.scopes->pop_back();
        return wrapper;
    }
    return node;
}

std::unique_ptr<HIRStmt> lowerForStmtNode(StmtCtx& ctx, const compiler::parse::ForStmt* fs)
{
    std::unique_ptr<HIRForStmt> node = std::make_unique<HIRForStmt>();
    ctx.scopes->emplace_back();
    ctx.self->pushDtorScope();
    if (fs->init != nullptr) {
        node->init = ctx.self->lowerStmt(fs->init);
    }
    if (fs->condition != nullptr) {
        node->condition = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(fs->condition), makeBoolType());
    }
    if (fs->increment != nullptr) {
        node->increment = ctx.self->lowerExpr(fs->increment);
    }
    ctx.loopScopeBase->push_back(ctx.dtorScopes->size());
    ctx.self->lowerBranchInto(fs->body, node->body);
    ctx.loopScopeBase->pop_back();
    if (ctx.dtorScopes->back().empty()) {
        ctx.dtorScopes->pop_back();
        ctx.scopes->pop_back();
        return node;
    }
    std::unique_ptr<HIRBlockStmt> outer = makeEmptyBlock();
    outer->stmts.push_back(std::move(node));
    ctx.self->popAndDestroyScope(outer->stmts);
    ctx.scopes->pop_back();
    return outer;
}

std::unique_ptr<HIRStmt> lowerSwitchStmtNode(StmtCtx& ctx, const compiler::parse::SwitchStmt* sw)
{
    std::unique_ptr<HIRBlockStmt> wrapper;
    if (sw->init != nullptr) {
        wrapper = makeEmptyBlock();
        ctx.scopes->emplace_back();
        wrapper->stmts.push_back(ctx.self->lowerStmt(sw->init));
    }
    std::unique_ptr<HIRSwitchStmt> node = std::make_unique<HIRSwitchStmt>();
    compiler::parse::Type condValT      = sw->condition->richType;
    condValT.isReference                = false;
    condValT.isRvalueRef                = false;
    node->condition                     = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(sw->condition), condValT);
    ctx.scopes->emplace_back();
    ctx.self->pushDtorScope();
    ctx.loopScopeBase->push_back(ctx.dtorScopes->size());
    for (const compiler::parse::SwitchCase& sc : sw->cases) {
        HIRSwitchCase hc;
        hc.isDefault = sc.isDefault;
        hc.value     = sc.evaluatedValue;
        for (const compiler::parse::Stmt* child : sc.body) {
            hc.body.push_back(ctx.self->lowerStmt(child));
        }
        node->cases.push_back(std::move(hc));
    }
    ctx.loopScopeBase->pop_back();
    ctx.dtorScopes->pop_back();
    ctx.scopes->pop_back();
    if (wrapper != nullptr) {
        wrapper->stmts.push_back(std::move(node));
        ctx.scopes->pop_back();
        return wrapper;
    }
    return node;
}

std::unique_ptr<HIRStmt> lowerStructuredBindingStmt(StmtCtx& ctx, const compiler::parse::StructuredBindingStmt* sb)
{
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    compiler::parse::Type initT         = sb->initializer->richType;
    initT.isReference                   = false;
    initT.isRvalueRef                   = false;
    const compiler::parse::StructDecl* sd
        = ((initT.base == compiler::parse::BaseTypeKind::Struct) && !initT.isPointer())
        ? findStructDecl(*ctx.tu, initT.structName)
        : nullptr;
    const compiler::parse::Type u64T = makeStmtU64Type();
    const uint32_t ptrSlot = ctx.self->declareLocal("__sb_ptr_" + std::to_string(ctx.func->localTypes.size()), u64T);

    std::unique_ptr<HIRExpr> ptrInit = (initT.isArray() || sb->initializer->isLValue)
        ? ctx.self->lowerLValueAddr(sb->initializer)
        : ctx.self->lowerStructAddr(sb->initializer);
    block->stmts.push_back(makeVarDecl(ptrSlot, u64T, std::move(ptrInit)));
    for (size_t idx = 0u; idx < sb->names.size(); ++idx) {
        compiler::parse::Type elemT = initT;
        uint64_t offBytes           = 0u;
        if ((sd != nullptr) && (idx < sd->fields.size())) {
            elemT    = sd->fields[idx].type;
            offBytes = sd->fields[idx].offsetBytes;
        } else if (initT.isArray()) {
            elemT.arrayLength   = 0;
            elemT.canonicalType = compiler::parse::QualType {};
            offBytes            = idx * ctx.self->sizeOfType(elemT);
        } else {
            // Single-element fallback binding.
        }
        const BindingEmitSpec spec { sb->names[idx], elemT, sb->declType, u64T, ptrSlot, offBytes,
            sb->declType.isReference, false };
        emitSingleBinding(ctx, spec, block->stmts);
    }
    return block;
}

std::string resolveAsmConstraint(const StmtCtx& ctx, const compiler::parse::AsmOperand& op)
{
    const auto* vr = dynamic_cast<const compiler::parse::DeclRefExpr*>(op.expr);
    if (vr != nullptr) {
        const std::unordered_map<std::string, std::string>::const_iterator found = ctx.asmRegBindings->find(vr->name);
        if ((found != ctx.asmRegBindings->end())
            && ((op.constraint == "r") || (op.constraint == "+r") || (op.constraint == "=r"))) {
            std::string out = op.constraint.substr(0u, op.constraint.size() - 1u);
            out.append(found->second);
            return out;
        }
    }
    return op.constraint;
}

std::unique_ptr<HIRStmt> lowerAsmStmtNode(StmtCtx& ctx, const compiler::parse::AsmStmt* asms)
{
    std::unique_ptr<HIRAsmStmt> node = std::make_unique<HIRAsmStmt>();
    node->isVolatile                 = asms->isVolatile;
    node->asmTemplate                = asms->asmTemplate;
    for (const compiler::parse::AsmOperand& op : asms->outputs) {
        node->outputConstraints.push_back(resolveAsmConstraint(ctx, op));
        node->outputAddrs.push_back(ctx.self->lowerLValueAddr(op.expr));
    }
    for (const compiler::parse::AsmOperand& op : asms->inputs) {
        const std::string resolved = resolveAsmConstraint(ctx, op);
        node->inputConstraints.push_back(resolved);
        if (resolved.find('m') != std::string::npos) {
            node->inputs.push_back(ctx.self->lowerLValueAddr(op.expr));
        } else {
            node->inputs.push_back(ctx.self->lowerExpr(op.expr));
        }
    }
    node->clobbers = asms->clobbers;
    return node;
}

std::unique_ptr<HIRStmt> lowerLoopJumpStmt(StmtCtx& ctx, bool isBreak)
{
    const size_t base             = ctx.loopScopeBase->empty() ? ctx.dtorScopes->size() : ctx.loopScopeBase->back();
    std::unique_ptr<HIRStmt> jump = isBreak ? std::unique_ptr<HIRStmt>(std::make_unique<HIRBreakStmt>())
                                            : std::unique_ptr<HIRStmt>(std::make_unique<HIRContinueStmt>());
    if (!ctx.self->hasActiveDtorsFrom(base)) {
        return jump;
    }
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    ctx.self->emitDestroyScopesDownTo(base, block->stmts);
    block->stmts.push_back(std::move(jump));
    return block;
}

std::unique_ptr<HIRStmt> lowerLoopStmtNode(StmtCtx& ctx, const compiler::parse::Stmt* stmt)
{
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(stmt);
    if (ws != nullptr) {
        std::unique_ptr<HIRWhileStmt> node = std::make_unique<HIRWhileStmt>();
        node->condition = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(ws->condition), makeBoolType());
        ctx.loopScopeBase->push_back(ctx.dtorScopes->size());
        ctx.self->lowerBranchInto(ws->body, node->body);
        ctx.loopScopeBase->pop_back();
        return node;
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(stmt);
    if (dw != nullptr) {
        std::unique_ptr<HIRDoWhileStmt> node = std::make_unique<HIRDoWhileStmt>();
        ctx.loopScopeBase->push_back(ctx.dtorScopes->size());
        ctx.self->lowerBranchInto(dw->body, node->body);
        ctx.loopScopeBase->pop_back();
        node->condition = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(dw->condition), makeBoolType());
        return node;
    }
    const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(stmt);
    if (ls != nullptr) {
        std::unique_ptr<HIRLabelStmt> node = std::make_unique<HIRLabelStmt>();
        node->labelName                    = ls->labelName;
        node->stmt                         = ctx.self->lowerStmt(ls->stmt);
        return node;
    }
    const auto* gs = dynamic_cast<const compiler::parse::GotoStmt*>(stmt);
    if (gs != nullptr) {
        std::unique_ptr<HIRGotoStmt> node = std::make_unique<HIRGotoStmt>();
        node->targetLabel                 = gs->targetLabel;
        return node;
    }
    return nullptr;
}

std::unique_ptr<HIRStmt> lowerSimpleStmtNode(StmtCtx& ctx, const compiler::parse::Stmt* stmt)
{
    const auto* ic = dynamic_cast<const compiler::parse::IfConstevalStmt*>(stmt);
    if (ic != nullptr) {
        const compiler::parse::Stmt* rt = ctx.isConstevalFunc
            ? (ic->isNegated ? ic->runtimeBranch : ic->constevalBranch)
            : (ic->isNegated ? ic->constevalBranch : ic->runtimeBranch);
        return (rt == nullptr) ? makeEmptyBlock() : ctx.self->lowerStmt(rt);
    }
    const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(stmt);
    if (ts != nullptr) {
        if (ts->catches.empty()) {
            return ctx.self->lowerStmt(ts->tryBody);
        }
        std::unique_ptr<HIRTryStmt> tryNode = std::make_unique<HIRTryStmt>();
        ctx.self->lowerBranchInto(ts->tryBody, tryNode->tryBody);
        for (const compiler::parse::CatchClause& cc : ts->catches) {
            tryNode->handlers.push_back(ctx.self->lowerCatchClause(cc, false));
        }
        return tryNode;
    }
    const auto* exprStmt = dynamic_cast<const compiler::parse::ExprStmt*>(stmt);
    if (exprStmt != nullptr) {
        return makeStmtExprStmt(ctx.self->lowerExpr(exprStmt->expr));
    }
    return lowerLoopStmtNode(ctx, stmt);
}

} // namespace

void emitSingleBinding(StmtCtx& ctx, const BindingEmitSpec& spec, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    std::unique_ptr<HIRExpr> elemAddr
        = makePtrPlusOffset(makeLocalRef(spec.ptrSlot, spec.ptrType), spec.offBytes, spec.ptrType);
    compiler::parse::Type bindT = spec.elemType;
    bindT.isConst               = bindT.isConst || spec.declType.isConst;
    bindT.isReference           = spec.isRefBind;
    const uint32_t bSlot        = ctx.self->declareLocal(spec.name, bindT);
    if (spec.isRefBind) {
        outStmts.push_back(makeVarDecl(bSlot, bindT, std::move(elemAddr)));
        return;
    }
    if ((spec.elemType.base == compiler::parse::BaseTypeKind::Struct) && !spec.elemType.isPointer()) {
        outStmts.push_back(makeVarDecl(bSlot, bindT));
        const compiler::parse::StructDecl* eSd = findStructDecl(*ctx.tu, spec.elemType.structName);
        if ((eSd != nullptr) && ctx.abi->isNonTrivialForCalls(eSd, ctx.tu)) {
            ctx.self->emitStructCopyOrMove(eSd, makeAddrOfLocal(bSlot), std::move(elemAddr), false, outStmts);
        } else {
            ctx.self->emitCopyBytes(
                makeAddrOfLocal(bSlot), std::move(elemAddr), ctx.self->sizeOfType(spec.elemType), outStmts);
        }
        if (spec.trackDtor) {
            trackStructDestructor(ctx, bSlot, spec.elemType, false);
        }
        return;
    }
    const uint8_t ldSz
        = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, spec.elemType.scalarSizeBytes())));
    std::unique_ptr<HIRLoadMemExpr> load
        = makeLoadMem(std::move(elemAddr), spec.elemType, ldSz, spec.elemType.isSigned());
    outStmts.push_back(makeVarDecl(bSlot, bindT, std::move(load)));
}

std::unique_ptr<HIRStmt> lowerStmtDispatch(StmtCtx& ctx, const compiler::parse::Stmt* stmt)
{
    const auto* varDecl = dynamic_cast<const compiler::parse::VarDeclStmt*>(stmt);
    if (varDecl != nullptr) {
        return lowerVarDeclStmt(ctx, varDecl);
    }
    const auto* ret = dynamic_cast<const compiler::parse::ReturnStmt*>(stmt);
    if (ret != nullptr) {
        return lowerReturnStmt(ctx, ret);
    }
    const auto* ifStmt = dynamic_cast<const compiler::parse::IfStmt*>(stmt);
    if (ifStmt != nullptr) {
        return lowerIfStmtNode(ctx, ifStmt);
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(stmt);
    if (fs != nullptr) {
        return lowerForStmtNode(ctx, fs);
    }
    if (dynamic_cast<const compiler::parse::BreakStmt*>(stmt) != nullptr) {
        return lowerLoopJumpStmt(ctx, true);
    }
    if (dynamic_cast<const compiler::parse::ContinueStmt*>(stmt) != nullptr) {
        return lowerLoopJumpStmt(ctx, false);
    }
    const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(stmt);
    if (sw != nullptr) {
        return lowerSwitchStmtNode(ctx, sw);
    }
    const auto* sb = dynamic_cast<const compiler::parse::StructuredBindingStmt*>(stmt);
    if (sb != nullptr) {
        return lowerStructuredBindingStmt(ctx, sb);
    }
    const auto* rf = dynamic_cast<const compiler::parse::RangeForStmt*>(stmt);
    if (rf != nullptr) {
        return lowerRangeForStmtNode(ctx, rf);
    }
    const auto* asms = dynamic_cast<const compiler::parse::AsmStmt*>(stmt);
    if (asms != nullptr) {
        return lowerAsmStmtNode(ctx, asms);
    }
    return lowerSimpleStmtNode(ctx, stmt);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
