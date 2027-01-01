/**
 * @file HIRStmtCoroAwait.cpp
 * @brief Coroutine co_await, co_yield, co_return, and statement sequencing.
 */
#include "HIRStmtInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

void emitCoroAwaitSuspendBody(CoroCtx& ctx, const compiler::parse::FunctionDecl* suspDecl, const CoroAwaitSpec& spec,
    int64_t nextId, std::vector<std::unique_ptr<HIRStmt>>& suspOut)
{
    suspOut.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(nextId), 8u));
    if (suspDecl == nullptr) {
        suspOut.push_back(std::make_unique<HIRReturnStmt>());
        return;
    }
    CoroCallArgs callArgs;
    emitCoroHandleArg(ctx, *ctx.rs, suspDecl, callArgs, suspOut);
    const compiler::parse::Type suspRet = suspDecl->returnRichType;
    if ((suspRet.base == compiler::parse::BaseTypeKind::Bool) && !suspRet.isPointer()) {
        const uint32_t boolLocal = ctx.rs->declareLocal("__coro_susp_bool", suspRet);
        CoroCallTarget target { spec.awaiterOff, spec.awaiterStructName, "await_suspend", UINT64_MAX, boolLocal };
        emitCoroMethodCall(ctx, target, std::move(callArgs), suspOut);
        std::unique_ptr<HIRIfStmt> ifRet = std::make_unique<HIRIfStmt>();
        ifRet->condition                 = makeLocalRef(boolLocal, suspRet);
        ifRet->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
        ifRet->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
        suspOut.push_back(std::move(ifRet));
        return;
    }
    if ((suspRet.base == compiler::parse::BaseTypeKind::Struct) && !suspRet.isPointer()
        && (suspRet.structName.rfind("std::coroutine_handle", 0) == 0)) {
        const uint64_t nextHOff = allocCoroSlot(ctx, 8u);
        CoroCallTarget target { spec.awaiterOff, spec.awaiterStructName, "await_suspend", nextHOff, UINT32_MAX };
        emitCoroMethodCall(ctx, target, std::move(callArgs), suspOut);
        emitCoroSymTransferResume(ctx, *ctx.rs, nextHOff, suspOut);
        suspOut.push_back(std::make_unique<HIRReturnStmt>());
        return;
    }
    CoroCallTarget target { spec.awaiterOff, spec.awaiterStructName, "await_suspend", UINT64_MAX, UINT32_MAX };
    emitCoroMethodCall(ctx, target, std::move(callArgs), suspOut);
    suspOut.push_back(std::make_unique<HIRReturnStmt>());
}

void emitCoroAwaitResume(CoroCtx& ctx, const CoroAwaitSpec& spec, std::vector<std::unique_ptr<HIRStmt>>& nextStmts)
{
    const SysVParamABI resAbi = ctx.abi->classifySysVType(spec.resultRichType, ctx.tu);
    if ((spec.resultSlotOff == UINT64_MAX) || (spec.resultRichType.base == compiler::parse::BaseTypeKind::Void)) {
        CoroCallTarget target { spec.awaiterOff, spec.awaiterStructName, "await_resume", UINT64_MAX, UINT32_MAX };
        emitCoroMethodCall(ctx, target, {}, nextStmts);
        return;
    }
    if (resAbi.isAggregate) {
        CoroCallTarget target { spec.awaiterOff, spec.awaiterStructName, "await_resume", spec.resultSlotOff,
            UINT32_MAX };
        emitCoroMethodCall(ctx, target, {}, nextStmts);
        return;
    }
    const uint32_t resLocal = ctx.rs->declareLocal("__coro_await_res", spec.resultRichType);
    CoroCallTarget target { spec.awaiterOff, spec.awaiterStructName, "await_resume", UINT64_MAX, resLocal };
    emitCoroMethodCall(ctx, target, {}, nextStmts);
    const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, spec.resultRichType.scalarSizeBytes()));
    nextStmts.push_back(
        makeFrameStore(ctx.frameSlot, spec.resultSlotOff, makeLocalRef(resLocal, spec.resultRichType), sz));
}

void emitCoroAwaitSequence(CoroCtx& ctx, const CoroAwaitSpec& spec, int64_t& curId)
{
    if (spec.awaiterStructName == "std::suspend_never") {
        return;
    }
    const compiler::parse::StructDecl* awaiterSd    = findStructDecl(*ctx.tu, spec.awaiterStructName);
    const compiler::parse::FunctionDecl* readyDecl  = findCoroStructMethod(awaiterSd, "await_ready");
    const compiler::parse::FunctionDecl* suspDecl   = findCoroStructMethod(awaiterSd, "await_suspend");
    const compiler::parse::FunctionDecl* resumeDecl = findCoroStructMethod(awaiterSd, "await_resume");
    const int64_t nextId                            = newCoroState(ctx);
    std::vector<std::unique_ptr<HIRStmt>>& curStmts = ctx.states[static_cast<size_t>(curId)].stmts;

    if (readyDecl != nullptr) {
        const uint32_t readyLocal = ctx.rs->declareLocal("__coro_ready", makeBoolType());
        CoroCallTarget target { spec.awaiterOff, spec.awaiterStructName, "await_ready", UINT64_MAX, readyLocal };
        emitCoroMethodCall(ctx, target, {}, curStmts);
        std::unique_ptr<HIRIfStmt> ifReady = std::make_unique<HIRIfStmt>();
        ifReady->condition                 = makeLocalRef(readyLocal, makeBoolType());
        ifReady->thenStmts.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(nextId), 8u));
        ifReady->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
        emitCoroAwaitSuspendBody(ctx, suspDecl, spec, nextId, ifReady->elseStmts);
        curStmts.push_back(std::move(ifReady));
    } else {
        emitCoroAwaitSuspendBody(ctx, suspDecl, spec, nextId, curStmts);
    }
    if (resumeDecl != nullptr) {
        emitCoroAwaitResume(ctx, spec, ctx.states[static_cast<size_t>(nextId)].stmts);
    }
    curId = nextId;
}

uint64_t getOrAllocCoroSlot(CoroCtx& ctx, const std::string& name, const compiler::parse::Type& t)
{
    const std::unordered_map<std::string, uint64_t>& offsets              = ctx.rs->coroFrameOffsets();
    const std::unordered_map<std::string, uint64_t>::const_iterator found = offsets.find(name);
    if (found != offsets.end()) {
        return found->second;
    }
    const uint64_t off = allocCoroSlot(ctx, std::max<uint64_t>(8u, ctx.rs->sizeOfType(t)));
    ctx.rs->setCoroFrameOffset(name, off);
    return off;
}

std::unique_ptr<HIRExpr> loadCoroSlotArg(CoroCtx& ctx, uint64_t slotOff, const compiler::parse::Type& paramType)
{
    const bool isAggOrRef = paramType.isReference
        || ((paramType.base == compiler::parse::BaseTypeKind::Struct) && !paramType.isPointer());
    if (isAggOrRef) {
        return makeFramePtrAt(ctx.frameSlot, slotOff);
    }
    const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, paramType.scalarSizeBytes()));
    return makeLoadMem(makeFramePtrAt(ctx.frameSlot, slotOff), paramType, sz, paramType.isSigned());
}

struct CoroAwaitOpTarget {
    uint64_t innerResOff { UINT64_MAX };
    uint64_t opOff { 0u };
    uint64_t opSz { 8u };
    int64_t curId { 0 };
};

void emitCoroAwaitTransform(CoroCtx& ctx, const compiler::parse::CoAwaitExpr* ca, const CoroAwaitOpTarget& opTarget)
{
    const compiler::parse::Type retRich = ca->awaitTransformDecl->returnRichType;
    std::unique_ptr<HIRCallExpr> atCall = makeCall(ctx.abi->mangleItaniumSymbol(*ca->awaitTransformDecl), retRich);
    atCall->args.push_back(makeFramePtrAt(ctx.frameSlot, ctx.promiseOff));
    atCall->callArgABIs.push_back(SysVParamABI {});
    if (!ca->awaitTransformDecl->params.empty()) {
        const compiler::parse::Type& pT = ca->awaitTransformDecl->params[0].richType;
        std::unique_ptr<HIRExpr> arg    = (opTarget.innerResOff != UINT64_MAX)
               ? loadCoroSlotArg(ctx, opTarget.innerResOff, pT)
               : ctx.rs->lowerArgForParam(ca->operand, pT);
        atCall->args.push_back(std::move(arg));
        atCall->callArgABIs.push_back(ctx.abi->classifySysVType(pT, ctx.tu));
    } else {
        atCall->args.push_back(ctx.rs->lowerExpr(ca->operand));
        atCall->callArgABIs.push_back(SysVParamABI {});
    }
    std::vector<std::unique_ptr<HIRStmt>>& curStmts = ctx.states[static_cast<size_t>(opTarget.curId)].stmts;
    const SysVParamABI retABI                       = ctx.abi->classifySysVType(retRich, ctx.tu);
    atCall->callReturnABI                           = toAggABI(retABI);
    if (retABI.isAggregate) {
        if (retABI.isMemory) {
            atCall->callHasSret = true;
            atCall->args.insert(atCall->args.begin(), makeFramePtrAt(ctx.frameSlot, opTarget.opOff));
            atCall->callArgABIs.insert(atCall->callArgABIs.begin(), SysVParamABI {});
        } else {
            atCall->aggRetDest = makeFramePtrAt(ctx.frameSlot, opTarget.opOff);
        }
        curStmts.push_back(makeStmtExprStmt(std::move(atCall)));
    } else if (retRich.isReference && (retRich.base == compiler::parse::BaseTypeKind::Struct)) {
        storeStructExprToFrame(ctx, std::move(atCall), opTarget.opOff, opTarget.opSz, curStmts);
    } else {
        curStmts.push_back(makeFrameStore(ctx.frameSlot, opTarget.opOff, std::move(atCall), 8u));
    }
}

void emitCoroAwaitOperand(CoroCtx& ctx, const compiler::parse::CoAwaitExpr* ca, const CoroAwaitOpTarget& opTarget)
{
    std::unique_ptr<HIRExpr> opLowered = ctx.rs->lowerExpr(ca->operand);
    if (opLowered == nullptr) {
        return;
    }
    std::vector<std::unique_ptr<HIRStmt>>& curStmts = ctx.states[static_cast<size_t>(opTarget.curId)].stmts;
    const compiler::parse::Type opType              = ca->operand->richType;
    if ((opType.base == compiler::parse::BaseTypeKind::Struct) && !opType.isPointer()) {
        storeStructExprToFrame(ctx, std::move(opLowered), opTarget.opOff, opTarget.opSz, curStmts);
    } else {
        curStmts.push_back(makeFrameStore(ctx.frameSlot, opTarget.opOff, std::move(opLowered), 8u));
    }
}

uint64_t emitCoroCoAwaitOpIfPresent(
    CoroCtx& ctx, const compiler::parse::StructDecl* opSd, uint64_t opOff, int64_t curId, std::string& awaiterStruct)
{
    const compiler::parse::FunctionDecl* coOp = findCoroStructMethod(opSd, "operator co_await");
    if ((coOp == nullptr) || (coOp->returnRichType.base != compiler::parse::BaseTypeKind::Struct)
        || coOp->returnRichType.isPointer()) {
        return opOff;
    }
    awaiterStruct                           = coOp->returnRichType.structName;
    const compiler::parse::StructDecl* awSd = findStructDecl(*ctx.tu, awaiterStruct);
    const uint64_t awSz                     = (awSd != nullptr) ? std::max<uint64_t>(8u, awSd->sizeBytes) : 8u;
    const uint64_t awaiterOff               = allocCoroSlot(ctx, awSz);
    CoroCallTarget target { opOff, opSd->qualifiedName, "operator co_await", awaiterOff, UINT32_MAX };
    emitCoroMethodCall(ctx, target, {}, ctx.states[static_cast<size_t>(curId)].stmts);
    return awaiterOff;
}

/** @brief Keep frame-resident lvalue awaiters alive across repeated suspension.
 * @satisfies REQ-CPP23-9.5.4-02-L10
 */
uint64_t prepareCoroOperand(
    CoroCtx& ctx, const compiler::parse::CoAwaitExpr* ca, uint64_t innerResOff, uint64_t opSz, int64_t curId)
{
    if (ca->awaitTransformDecl == nullptr) {
        if (innerResOff != UINT64_MAX)
            return innerResOff;
        const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(ca->operand);
        if ((ref != nullptr) && !ref->richType.isReference && ctx.rs->coroFrameOffsets().contains(ref->name)) {
            return ctx.rs->coroFrameOffsets().at(ref->name);
        }
    }
    const uint64_t opOff = allocCoroSlot(ctx, opSz);
    const CoroAwaitOpTarget target { innerResOff, opOff, opSz, curId };
    if (ca->awaitTransformDecl != nullptr) {
        emitCoroAwaitTransform(ctx, ca, target);
    } else {
        emitCoroAwaitOperand(ctx, ca, target);
    }
    return opOff;
}

void lowerCoroAwaitChain(
    CoroCtx& ctx, const compiler::parse::CoAwaitExpr* rootCa, uint64_t resultSlotOff, int64_t& curId)
{
    std::vector<const compiler::parse::CoAwaitExpr*> chain;
    const compiler::parse::CoAwaitExpr* node = rootCa;
    while ((node != nullptr) && (node->operand != nullptr)) {
        chain.push_back(node);
        node = dynamic_cast<const compiler::parse::CoAwaitExpr*>(node->operand);
    }
    uint64_t innerResOff = UINT64_MAX;
    for (size_t idx = chain.size(); idx > 0u; --idx) {
        const compiler::parse::CoAwaitExpr* ca = chain[idx - 1u];
        const bool hasTransform                = (ca->awaitTransformDecl != nullptr);
        std::string awaiterStruct
            = hasTransform ? ca->awaitTransformDecl->returnRichType.structName : ca->operand->richType.structName;
        const compiler::parse::StructDecl* opSd = findStructDecl(*ctx.tu, awaiterStruct);
        const uint64_t opSz                     = (opSd != nullptr) ? std::max<uint64_t>(8u, opSd->sizeBytes) : 8u;

        const uint64_t opOff      = prepareCoroOperand(ctx, ca, innerResOff, opSz, curId);
        const uint64_t awaiterOff = emitCoroCoAwaitOpIfPresent(ctx, opSd, opOff, curId, awaiterStruct);
        const uint64_t nextOutOff = (idx == 1u) ? resultSlotOff : allocCoroSlot(ctx, opSz);
        CoroAwaitSpec spec { awaiterStruct, awaiterOff, ca->richType, nextOutOff };
        emitCoroAwaitSequence(ctx, spec, curId);
        innerResOff = nextOutOff;
    }
}

void lowerCoroYieldExpr(CoroCtx& ctx, const compiler::parse::CoYieldExpr* cy, uint64_t resultSlotOff, int64_t& curId)
{
    const compiler::parse::FunctionDecl* yvDecl = findCoroStructMethod(ctx.promiseSd, "yield_value");
    if ((yvDecl == nullptr) || (yvDecl->returnRichType.base != compiler::parse::BaseTypeKind::Struct)
        || yvDecl->returnRichType.isPointer()) {
        emitCoroPromiseCall(ctx, "yield_value", cy->value, ctx.states[static_cast<size_t>(curId)].stmts);
        const int64_t nextId                            = newCoroState(ctx);
        std::vector<std::unique_ptr<HIRStmt>>& curStmts = ctx.states[static_cast<size_t>(curId)].stmts;
        curStmts.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(nextId), 8u));
        curStmts.push_back(std::make_unique<HIRReturnStmt>());
        curId = nextId;
        return;
    }
    const std::string awStruct              = yvDecl->returnRichType.structName;
    const compiler::parse::StructDecl* awSd = findStructDecl(*ctx.tu, awStruct);

    const uint64_t awSize = (awSd != nullptr) ? std::max<uint64_t>(8u, awSd->sizeBytes) : 8u;
    const uint64_t awOff  = allocCoroSlot(ctx, awSize);
    CoroCallArgs callArgs;
    if (cy->value != nullptr) {
        const auto* innerCa = dynamic_cast<const compiler::parse::CoAwaitExpr*>(cy->value);
        if (innerCa != nullptr) {
            const compiler::parse::Type resT = innerCa->richType;
            const uint64_t resOff            = allocCoroSlot(ctx, std::max<uint64_t>(8u, resT.scalarSizeBytes()));
            lowerCoroAwaitChain(ctx, innerCa, resOff, curId);
            if (resT.base != compiler::parse::BaseTypeKind::Void) {
                callArgs.exprs.push_back(loadCoroSlotArg(ctx, resOff, resT));
                callArgs.abis.push_back(ctx.abi->classifySysVType(resT, ctx.tu));
            }
        } else {
            std::unique_ptr<HIRExpr> vExpr = ctx.rs->lowerExpr(cy->value);
            if (vExpr != nullptr) {
                callArgs.abis.push_back(ctx.abi->classifySysVType(vExpr->richType, ctx.tu));
                callArgs.exprs.push_back(std::move(vExpr));
            }
        }
    }
    CoroCallTarget target { ctx.promiseOff, ctx.fn->promiseStructName, "yield_value", awOff, UINT32_MAX };
    emitCoroMethodCall(ctx, target, std::move(callArgs), ctx.states[static_cast<size_t>(curId)].stmts);
    CoroAwaitSpec spec { awStruct, awOff, cy->richType, resultSlotOff };
    emitCoroAwaitSequence(ctx, spec, curId);
}

void lowerCoroVarDecl(CoroCtx& ctx, const compiler::parse::VarDeclStmt* vd, int64_t& curId)
{
    const uint64_t slotOff = getOrAllocCoroSlot(ctx, vd->name, vd->richType);
    const auto* ca         = dynamic_cast<const compiler::parse::CoAwaitExpr*>(vd->initializer);
    if (ca != nullptr) {
        lowerCoroAwaitChain(ctx, ca, slotOff, curId);
        return;
    }
    const auto* cy = dynamic_cast<const compiler::parse::CoYieldExpr*>(vd->initializer);
    if (cy != nullptr) {
        lowerCoroYieldExpr(ctx, cy, slotOff, curId);
        return;
    }
    if ((vd->initializer == nullptr) && vd->initValues.empty()) {
        return;
    }
    if (vd->richType.isArray() && !vd->richType.isReference && !vd->richType.isPointer()) {
        initCoroArrayVarDecl(ctx, vd, slotOff, curId);
        return;
    }
    if ((vd->richType.base == compiler::parse::BaseTypeKind::Struct) && !vd->richType.isPointer()) {
        initCoroStructVarDecl(ctx, vd, slotOff, curId);
        return;
    }
    if (vd->initializer == nullptr) {
        return;
    }
    const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, vd->richType.scalarSizeBytes()));
    ctx.states[static_cast<size_t>(curId)].stmts.push_back(
        makeFrameStore(ctx.frameSlot, slotOff, ctx.rs->lowerExpr(vd->initializer), sz));
}

/** @brief Bind a resumed value to a frame slot.
 * @satisfies REQ-CPP23-9.5.4-02-L10
 */
std::unique_ptr<compiler::parse::Expr> bindCoroResult(
    CoroCtx& ctx, const compiler::parse::CoAwaitExpr* ca, int64_t& curId)
{
    const uint64_t off = allocCoroSlot(ctx, std::max<uint64_t>(8u, ctx.rs->sizeOfType(ca->richType)));
    lowerCoroAwaitChain(ctx, ca, off, curId);
    auto ref          = std::make_unique<compiler::parse::DeclRefExpr>();
    ref->name         = "__coro_result_" + std::to_string(off);
    ref->richType     = ca->richType;
    ref->inferredType = ca->inferredType;
    ref->isLValue     = true;
    ctx.rs->setCoroFrameOffset(ref->name, off);
    return ref;
}

/** @brief Keep temporary expression nodes alive during iterative lowering.
 * @satisfies REQ-CPP23-9.5.4-02-L10
 */
std::unique_ptr<HIRExpr> lowerCoroExpression(CoroCtx& ctx, compiler::parse::Expr* expr, int64_t& curId)
{
    std::vector<std::unique_ptr<compiler::parse::Expr>> storage;
    std::vector<compiler::parse::Expr**> work { &expr };
    while (!work.empty()) {
        compiler::parse::Expr** dest = work.back();
        work.pop_back();
        const auto* ca   = dynamic_cast<const compiler::parse::CoAwaitExpr*>(*dest);
        const auto* bin  = dynamic_cast<const compiler::parse::BinaryExpr*>(*dest);
        const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(*dest);
        if (ca != nullptr) {
            storage.push_back(bindCoroResult(ctx, ca, curId));
            *dest = storage.back().get();
            continue;
        }
        if ((bin != nullptr) && (bin->op != compiler::parse::BinaryOp::LogicalAnd)
            && (bin->op != compiler::parse::BinaryOp::LogicalOr)) {
            auto copy = std::make_unique<compiler::parse::BinaryExpr>(*bin);
            work.push_back(&copy->lhs);
            work.push_back(&copy->rhs);
            storage.push_back(std::move(copy));
        } else if (cast != nullptr) {
            auto copy = std::make_unique<compiler::parse::CastExpr>(*cast);
            work.push_back(&copy->expr);
            storage.push_back(std::move(copy));
        } else {
            continue;
        }
        *dest = storage.back().get();
    }
    return ctx.rs->lowerExpr(expr);
}

void lowerCoroExprStmt(CoroCtx& ctx, const compiler::parse::ExprStmt* es, int64_t& curId)
{
    const auto* cy = dynamic_cast<const compiler::parse::CoYieldExpr*>(es->expr);
    if (cy != nullptr) {
        lowerCoroYieldExpr(ctx, cy, UINT64_MAX, curId);
        return;
    }
    const auto* ca = dynamic_cast<const compiler::parse::CoAwaitExpr*>(es->expr);
    if (ca != nullptr) {
        lowerCoroAwaitChain(ctx, ca, UINT64_MAX, curId);
        return;
    }
    std::unique_ptr<HIRExpr> value = lowerCoroExpression(ctx, es->expr, curId);
    if (value != nullptr) {
        ctx.states[static_cast<size_t>(curId)].stmts.push_back(makeStmtExprStmt(std::move(value)));
    }
}

void lowerCoroReturnStmt(CoroCtx& ctx, const compiler::parse::CoReturnStmt* cr, int64_t& curId, bool& term)
{
    const auto* ca = dynamic_cast<const compiler::parse::CoAwaitExpr*>(cr->value);
    if (ca != nullptr) {
        const compiler::parse::Type resT = ca->richType;
        const uint64_t resOff            = allocCoroSlot(ctx, std::max<uint64_t>(8u, resT.scalarSizeBytes()));
        lowerCoroAwaitChain(ctx, ca, resOff, curId);
        if (resT.base != compiler::parse::BaseTypeKind::Void) {
            CoroCallArgs callArgs;
            callArgs.exprs.push_back(loadCoroSlotArg(ctx, resOff, resT));
            callArgs.abis.push_back(ctx.abi->classifySysVType(resT, ctx.tu));
            CoroCallTarget target { ctx.promiseOff, ctx.fn->promiseStructName, "return_value", UINT64_MAX, UINT32_MAX };
            emitCoroMethodCall(ctx, target, std::move(callArgs), ctx.states[static_cast<size_t>(curId)].stmts);
        } else {
            emitCoroPromiseCall(ctx, "return_void", nullptr, ctx.states[static_cast<size_t>(curId)].stmts);
        }
    } else if (cr->value != nullptr) {
        emitCoroPromiseCall(ctx, "return_value", cr->value, ctx.states[static_cast<size_t>(curId)].stmts);
    } else {
        emitCoroPromiseCall(ctx, "return_void", nullptr, ctx.states[static_cast<size_t>(curId)].stmts);
    }
    emitCoroJumpState(ctx, curId, ctx.finalSuspendState);
    term = true;
}

void emitCoroBranchIf(CoroCtx& ctx, compiler::parse::Expr* cond, int64_t trueId, int64_t falseId, int64_t curId)
{
    // [expr.log.and] and [expr.log.or] suspend only on the selected path.
    struct Branch {
        compiler::parse::Expr* test;
        int64_t yes;
        int64_t no;
        int64_t state;
    };
    std::vector<Branch> work { { cond, trueId, falseId, curId } };
    while (!work.empty()) {
        Branch item = work.back();
        work.pop_back();
        const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(item.test);
        if ((bin != nullptr) && (bin->resolvedDecl == nullptr)) {
            const bool isAnd = bin->op == compiler::parse::BinaryOp::LogicalAnd;
            if (isAnd || (bin->op == compiler::parse::BinaryOp::LogicalOr)) {
                const int64_t rhs = newCoroState(ctx);
                work.push_back({ bin->rhs, item.yes, item.no, rhs });
                work.push_back({ bin->lhs, isAnd ? rhs : item.yes, isAnd ? item.no : rhs, item.state });
                continue;
            }
        }
        std::unique_ptr<HIRIfStmt> ifNode = std::make_unique<HIRIfStmt>();
        ifNode->condition                 = lowerCoroExpression(ctx, item.test, item.state);
        ifNode->thenStmts.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(item.yes), 8u));
        ifNode->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
        ifNode->elseStmts.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(item.no), 8u));
        ifNode->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
        ctx.states[static_cast<size_t>(item.state)].stmts.push_back(std::move(ifNode));
    }
}

void pushCoroIfTask(CoroCtx& ctx, const compiler::parse::IfStmt* ifs, const CoroSeqTask& task,
    std::vector<CoroSeqTask>& stack, int64_t& curId)
{
    const int64_t thenId = newCoroState(ctx);
    const int64_t elseId = (ifs->elseBranch != nullptr) ? newCoroState(ctx) : -1;
    const int64_t joinId = newCoroState(ctx);
    emitCoroBranchIf(ctx, ifs->condition, thenId, (elseId >= 0) ? elseId : joinId, curId);
    stack.push_back(
        CoroSeqTask { CoroSeqKind::IfThenDone, ifs->elseBranch, task.brkId, task.contId, elseId, joinId, -1 });
    stack.push_back(CoroSeqTask { CoroSeqKind::Stmt, ifs->thenBranch, task.brkId, task.contId, -1, -1, -1 });
    curId = thenId;
}

template <typename Loop>
void pushCoroWhileTask(CoroCtx& ctx, const Loop* ws, std::vector<CoroSeqTask>& stack, int64_t& curId)
{
    const int64_t condId  = newCoroState(ctx);
    const int64_t bodyId  = newCoroState(ctx);
    const int64_t afterId = newCoroState(ctx);
    emitCoroJumpState(ctx, curId, std::is_same_v<Loop, compiler::parse::DoWhileStmt> ? bodyId : condId);
    emitCoroBranchIf(ctx, ws->condition, bodyId, afterId, condId);
    stack.push_back(CoroSeqTask { CoroSeqKind::WhileDone, nullptr, -1, -1, condId, afterId, -1 });
    stack.push_back(CoroSeqTask { CoroSeqKind::Stmt, ws->body, afterId, condId, -1, -1, -1 });
    curId = bodyId;
}

void handleCoroForAfterInit(CoroCtx& ctx, const CoroSeqTask& task, std::vector<CoroSeqTask>& stack, int64_t& curId)
{
    const auto* fs        = static_cast<const compiler::parse::ForStmt*>(task.stmt);
    const int64_t condId  = newCoroState(ctx);
    const int64_t bodyId  = newCoroState(ctx);
    const int64_t incrId  = newCoroState(ctx);
    const int64_t afterId = newCoroState(ctx);
    emitCoroJumpState(ctx, curId, condId);
    if (fs->condition != nullptr) {
        emitCoroBranchIf(ctx, fs->condition, bodyId, afterId, condId);
    } else {
        emitCoroJumpState(ctx, condId, bodyId);
    }
    stack.push_back(CoroSeqTask {
        CoroSeqKind::ForDone, (fs->increment != nullptr) ? fs : nullptr, -1, -1, condId, incrId, afterId });
    stack.push_back(CoroSeqTask { CoroSeqKind::Stmt, fs->body, afterId, incrId, -1, -1, -1 });
    curId = bodyId;
}

bool dispatchCoroControlStmt(
    CoroCtx& ctx, const CoroSeqTask& task, std::vector<CoroSeqTask>& stack, int64_t& curId, bool& term)
{
    if (dynamic_cast<const compiler::parse::BreakStmt*>(task.stmt) != nullptr) {
        if (task.brkId >= 0) {
            emitCoroJumpState(ctx, curId, task.brkId);
            term = true;
        }
        return true;
    }
    if (dynamic_cast<const compiler::parse::ContinueStmt*>(task.stmt) != nullptr) {
        if (task.contId >= 0) {
            emitCoroJumpState(ctx, curId, task.contId);
            term = true;
        }
        return true;
    }
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(task.stmt);
    if (ifs != nullptr) {
        pushCoroIfTask(ctx, ifs, task, stack, curId);
        return true;
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(task.stmt);
    if (dw != nullptr) {
        pushCoroWhileTask(ctx, dw, stack, curId);
        return true;
    }
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(task.stmt);
    if (ws != nullptr) {
        pushCoroWhileTask(ctx, ws, stack, curId);
        return true;
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(task.stmt);
    if (fs != nullptr) {
        stack.push_back(CoroSeqTask { CoroSeqKind::ForAfterInit, fs, task.brkId, task.contId, -1, -1, -1 });
        if (fs->init != nullptr) {
            stack.push_back(CoroSeqTask { CoroSeqKind::Stmt, fs->init, task.brkId, task.contId, -1, -1, -1 });
        }
        return true;
    }
    return false;
}

void dispatchCoroLeafStmt(
    CoroCtx& ctx, const CoroSeqTask& task, std::vector<CoroSeqTask>& stack, int64_t& curId, bool& term)
{
    const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(task.stmt);
    if (blk != nullptr) {
        for (size_t idx = blk->statements.size(); idx > 0u; --idx) {
            stack.push_back(
                CoroSeqTask { CoroSeqKind::Stmt, blk->statements[idx - 1u], task.brkId, task.contId, -1, -1, -1 });
        }
        return;
    }
    const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(task.stmt);
    if (vd != nullptr) {
        lowerCoroVarDecl(ctx, vd, curId);
        return;
    }
    const auto* es = dynamic_cast<const compiler::parse::ExprStmt*>(task.stmt);
    if (es != nullptr) {
        lowerCoroExprStmt(ctx, es, curId);
        return;
    }
    const auto* cr = dynamic_cast<const compiler::parse::CoReturnStmt*>(task.stmt);
    if (cr != nullptr) {
        lowerCoroReturnStmt(ctx, cr, curId, term);
        return;
    }
    if (!dispatchCoroControlStmt(ctx, task, stack, curId, term)) {
        ctx.states[static_cast<size_t>(curId)].stmts.push_back(ctx.rs->lowerStmt(task.stmt));
    }
}

struct CoroSeqRunner {
    std::vector<CoroSeqTask> stack;
    std::vector<uint8_t> ifThenTerms;
    int64_t* curId { nullptr };
    bool* term { nullptr };
};

void processCoroIfTask(CoroCtx& ctx, const CoroSeqTask& task, CoroSeqRunner& run)
{
    if (task.kind == CoroSeqKind::IfThenDone) {
        if (!*run.term) {
            emitCoroJumpState(ctx, *run.curId, task.idB);
        }
        if (task.idA >= 0) {
            run.ifThenTerms.push_back(static_cast<uint8_t>(*run.term));
            *run.term = false;
            run.stack.push_back(CoroSeqTask { CoroSeqKind::IfElseDone, nullptr, -1, -1, task.idB, -1, -1 });
            run.stack.push_back(CoroSeqTask { CoroSeqKind::Stmt, task.stmt, task.brkId, task.contId, -1, -1, -1 });
            *run.curId = task.idA;
        } else {
            *run.curId = task.idB;
            *run.term  = false;
        }
        return;
    }
    if (!*run.term) {
        emitCoroJumpState(ctx, *run.curId, task.idA);
    }
    const bool tTerm = (run.ifThenTerms.back() != 0u);
    run.ifThenTerms.pop_back();
    *run.term  = tTerm && *run.term;
    *run.curId = task.idA;
}

void processCoroWhileDone(CoroCtx& ctx, const CoroSeqTask& task, CoroSeqRunner& run)
{
    if (!*run.term) {
        emitCoroJumpState(ctx, *run.curId, task.idA);
    }
    *run.curId = task.idB;
    *run.term  = false;
}

void processCoroForAfterInit(CoroCtx& ctx, const CoroSeqTask& task, CoroSeqRunner& run)
{
    if (!*run.term) {
        handleCoroForAfterInit(ctx, task, run.stack, *run.curId);
    }
}

void processCoroForDone(CoroCtx& ctx, const CoroSeqTask& task, CoroSeqRunner& run)
{
    if (!*run.term) {
        emitCoroJumpState(ctx, *run.curId, task.idB);
    }
    const auto* fs = static_cast<const compiler::parse::ForStmt*>(task.stmt);
    int64_t incr   = task.idB;
    if ((fs != nullptr) && (fs->increment != nullptr)) {
        std::unique_ptr<HIRExpr> value = lowerCoroExpression(ctx, fs->increment, incr);
        ctx.states[static_cast<size_t>(incr)].stmts.push_back(makeStmtExprStmt(std::move(value)));
    }
    emitCoroJumpState(ctx, incr, task.idA);
    *run.curId = task.idC;
    *run.term  = false;
}

void processCoroStmtTask(CoroCtx& ctx, const CoroSeqTask& task, CoroSeqRunner& run)
{
    if ((task.stmt != nullptr) && !*run.term) {
        dispatchCoroLeafStmt(ctx, task, run.stack, *run.curId, *run.term);
    }
}

} // namespace

void emitCoroPromiseCall(CoroCtx& ctx, const std::string& methodName, const compiler::parse::Expr* argExpr,
    std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const std::string sym = resolveCoroMethodSym(ctx, ctx.fn->promiseStructName, methodName);
    if (sym.empty()) {
        return;
    }
    std::unique_ptr<HIRCallExpr> call = makeCall(sym, makeVoidType());
    call->args.push_back(makeFramePtrAt(ctx.frameSlot, ctx.promiseOff));
    call->callArgABIs.push_back(SysVParamABI {});
    if (argExpr != nullptr) {
        std::unique_ptr<HIRExpr> loweredArg = ctx.rs->lowerExpr(argExpr);
        if (loweredArg != nullptr) {
            call->callArgABIs.push_back(ctx.abi->classifySysVType(loweredArg->richType, ctx.tu));
            call->args.push_back(std::move(loweredArg));
        }
    }
    out.push_back(makeStmtExprStmt(std::move(call)));
}

void emitCoroJumpState(CoroCtx& ctx, int64_t curId, int64_t targetId)
{
    std::vector<std::unique_ptr<HIRStmt>>& out = ctx.states[static_cast<size_t>(curId)].stmts;
    out.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(targetId), 8u));
    out.push_back(std::make_unique<HIRContinueStmt>());
}

void buildCoroSeqIterative(CoroCtx& ctx, const compiler::parse::Stmt* rootStmt, int64_t& curId, bool& term)
{
    int64_t cur = curId;
    bool isTerm = term;
    CoroSeqRunner run;
    run.curId = &cur;
    run.term  = &isTerm;
    run.stack.push_back(CoroSeqTask { CoroSeqKind::Stmt, rootStmt, -1, -1, -1, -1, -1 });
    while (!run.stack.empty()) {
        const CoroSeqTask task = run.stack.back();
        run.stack.pop_back();
        switch (task.kind) {
        case CoroSeqKind::IfThenDone:
        case CoroSeqKind::IfElseDone:
            processCoroIfTask(ctx, task, run);
            break;
        case CoroSeqKind::WhileDone:
            processCoroWhileDone(ctx, task, run);
            break;
        case CoroSeqKind::ForAfterInit:
            processCoroForAfterInit(ctx, task, run);
            break;
        case CoroSeqKind::ForDone:
            processCoroForDone(ctx, task, run);
            break;
        case CoroSeqKind::Stmt:
            processCoroStmtTask(ctx, task, run);
            break;
        default:
            break;
        }
    }
    curId = cur;
    term  = isTerm;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
