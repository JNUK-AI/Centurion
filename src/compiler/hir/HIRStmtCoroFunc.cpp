/**
 * @file HIRStmtCoroFunc.cpp
 * @brief Coroutine final_suspend, dispatch loop, resume, destroy, and entry lowering.
 */
#include "HIRStmtInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

void emitCoroDestroyAndRet(CoroCtx& ctx, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    std::unique_ptr<HIRCallExpr> dCall = makeCall(ctx.destroySym, makeVoidType());
    dCall->args.push_back(makeFramePtrAt(ctx.frameSlot, 0u));
    dCall->callArgABIs.push_back(SysVParamABI {});
    out.push_back(makeStmtExprStmt(std::move(dCall)));
    out.push_back(std::make_unique<HIRReturnStmt>());
}

void emitCoroFinalSuspendBody(CoroCtx& ctx, const compiler::parse::FunctionDecl* suspDecl, const std::string& finAwName,
    uint64_t finAwOff, std::vector<std::unique_ptr<HIRStmt>>& sOut)
{
    if (suspDecl == nullptr) {
        sOut.push_back(std::make_unique<HIRReturnStmt>());
        return;
    }
    CoroCallArgs callArgs;
    emitCoroHandleArg(ctx, *ctx.rs, suspDecl, callArgs, sOut);
    const compiler::parse::Type suspRet = suspDecl->returnRichType;
    if ((suspRet.base == compiler::parse::BaseTypeKind::Bool) && !suspRet.isPointer()) {
        const uint32_t bLocal = ctx.rs->declareLocal("__coro_fin_bool", suspRet);
        CoroCallTarget target { finAwOff, finAwName, "await_suspend", UINT64_MAX, bLocal };
        emitCoroMethodCall(ctx, target, std::move(callArgs), sOut);
        std::unique_ptr<HIRIfStmt> ifRet = std::make_unique<HIRIfStmt>();
        ifRet->condition                 = makeLocalRef(bLocal, suspRet);
        ifRet->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
        emitCoroDestroyAndRet(ctx, ifRet->elseStmts);
        sOut.push_back(std::move(ifRet));
        return;
    }
    if ((suspRet.base == compiler::parse::BaseTypeKind::Struct) && !suspRet.isPointer()
        && (suspRet.structName.rfind("std::coroutine_handle", 0) == 0)) {
        const uint64_t nextHOff = allocCoroSlot(ctx, 8u);
        CoroCallTarget target { finAwOff, finAwName, "await_suspend", nextHOff, UINT32_MAX };
        emitCoroMethodCall(ctx, target, std::move(callArgs), sOut);
        emitCoroSymTransferResume(ctx, *ctx.rs, nextHOff, sOut);
        sOut.push_back(std::make_unique<HIRReturnStmt>());
        return;
    }
    CoroCallTarget target { finAwOff, finAwName, "await_suspend", UINT64_MAX, UINT32_MAX };
    emitCoroMethodCall(ctx, target, std::move(callArgs), sOut);
    sOut.push_back(std::make_unique<HIRReturnStmt>());
}

void emitCoroFinalSuspend(CoroCtx& ctx)
{
    std::vector<std::unique_ptr<HIRStmt>>& finStmts = ctx.states[static_cast<size_t>(ctx.finalSuspendState)].stmts;
    finStmts.push_back(makeFrameStore(ctx.frameSlot, 0u, makeI64Const(0), 8u));
    finStmts.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(-1), 8u));
    const compiler::parse::FunctionDecl* finDecl = findCoroStructMethod(ctx.promiseSd, "final_suspend");
    if ((finDecl == nullptr) || (finDecl->returnRichType.base != compiler::parse::BaseTypeKind::Struct)
        || finDecl->returnRichType.isPointer()) {
        finStmts.push_back(std::make_unique<HIRReturnStmt>());
        return;
    }
    const std::string finAwName                = finDecl->returnRichType.structName;
    const compiler::parse::StructDecl* finAwSd = findStructDecl(*ctx.tu, finAwName);
    const uint64_t finAwOff
        = allocCoroSlot(ctx, (finAwSd != nullptr) ? std::max<uint64_t>(8u, finAwSd->sizeBytes) : 8u);
    CoroCallTarget finTarget { ctx.promiseOff, ctx.fn->promiseStructName, "final_suspend", finAwOff, UINT32_MAX };
    emitCoroMethodCall(ctx, finTarget, {}, finStmts);
    if (finAwName == "std::suspend_never") {
        emitCoroDestroyAndRet(ctx, finStmts);
        return;
    }
    const compiler::parse::FunctionDecl* readyDecl = findCoroStructMethod(finAwSd, "await_ready");
    const compiler::parse::FunctionDecl* suspDecl  = findCoroStructMethod(finAwSd, "await_suspend");
    if (readyDecl == nullptr) {
        emitCoroFinalSuspendBody(ctx, suspDecl, finAwName, finAwOff, finStmts);
        return;
    }
    const uint32_t finReadyLocal = ctx.rs->declareLocal("__coro_fin_ready", makeBoolType());
    CoroCallTarget readyTarget { finAwOff, finAwName, "await_ready", UINT64_MAX, finReadyLocal };
    emitCoroMethodCall(ctx, readyTarget, {}, finStmts);
    std::unique_ptr<HIRIfStmt> ifFinReady = std::make_unique<HIRIfStmt>();
    ifFinReady->condition                 = makeLocalRef(finReadyLocal, makeBoolType());
    emitCoroDestroyAndRet(ctx, ifFinReady->thenStmts);
    emitCoroFinalSuspendBody(ctx, suspDecl, finAwName, finAwOff, ifFinReady->elseStmts);
    finStmts.push_back(std::move(ifFinReady));
}

std::unique_ptr<HIRWhileStmt> buildCoroDispatchLoop(CoroCtx& ctx, uint32_t curStateLocal)
{
    std::unique_ptr<HIRWhileStmt> loop = std::make_unique<HIRWhileStmt>();
    loop->condition                    = makeBoolConst(true);
    std::unique_ptr<HIRExpr> loadCur
        = makeLoadMem(makeFramePtrAt(ctx.frameSlot, ctx.stateOff), makeStmtI64Type(), 8u, true);
    loop->body.push_back(makeStmtExprStmt(makeAssignLocal(curStateLocal, std::move(loadCur), makeStmtI64Type())));
    std::unique_ptr<HIRStmt> dispatchChain = std::make_unique<HIRReturnStmt>();
    for (size_t idx = ctx.states.size(); idx > 0u; --idx) {
        const size_t stId                 = idx - 1u;
        std::unique_ptr<HIRIfStmt> ifCase = std::make_unique<HIRIfStmt>();
        ifCase->condition = makeBinary(compiler::parse::BinaryOp::Eq, makeLocalRef(curStateLocal, makeStmtI64Type()),
            makeI64Const(static_cast<int64_t>(stId)), makeBoolType());
        ifCase->thenStmts = std::move(ctx.states[stId].stmts);
        ifCase->elseStmts.push_back(std::move(dispatchChain));
        dispatchChain = std::move(ifCase);
    }
    const std::string unhandSym = resolveCoroMethodSym(ctx, ctx.fn->promiseStructName, "unhandled_exception");
    if (unhandSym.empty() || !tuHasThrowExpr(*ctx.tu)) {
        loop->body.push_back(std::move(dispatchChain));
        return loop;
    }
    std::unique_ptr<HIRTryStmt> tryNode = std::make_unique<HIRTryStmt>();
    tryNode->tryBody.push_back(std::move(dispatchChain));
    compiler::parse::CompoundStmt emptyCatchBody;
    compiler::parse::CatchClause catchAll;
    catchAll.isCatchAll                 = true;
    catchAll.body                       = &emptyCatchBody;
    HIRCatchHandler handler             = ctx.rs->lowerCatchClause(catchAll, false);
    std::unique_ptr<HIRCallExpr> uhCall = makeCall(unhandSym, makeVoidType());
    uhCall->args.push_back(makeFramePtrAt(ctx.frameSlot, ctx.promiseOff));
    uhCall->callArgABIs.push_back(SysVParamABI {});
    std::unique_ptr<HIRExprStmt> uhEs = makeStmtExprStmt(std::move(uhCall));
    if (!handler.body.empty()) {
        auto* cw = dynamic_cast<HIRTryStmt*>(handler.body[0].get());
        if (cw != nullptr) {
            cw->tryBody.push_back(std::move(uhEs));
        } else {
            handler.body.insert(handler.body.begin(), std::move(uhEs));
        }
    } else {
        handler.body.push_back(std::move(uhEs));
    }
    handler.body.push_back(makeFrameStore(ctx.frameSlot, ctx.stateOff, makeI64Const(ctx.finalSuspendState), 8u));
    handler.body.push_back(std::make_unique<HIRContinueStmt>());
    tryNode->handlers.push_back(std::move(handler));
    loop->body.push_back(std::move(tryNode));
    return loop;
}

/** @brief Identify the implicit object parameter under [dcl.fct.def.coroutine].
 * @satisfies REQ-CPP23-9.5.4-02-L09
 */
bool needsCoroObject(const compiler::parse::FunctionDecl& fn)
{
    return fn.isMemberMethod && !fn.isStatic && (fn.params.empty() || !fn.params.front().isExplicitObject);
}

/** @brief Prefer the sized usual deallocator under [dcl.fct.def.coroutine].
 * @satisfies REQ-CPP23-9.5.4-02-L09
 */
const compiler::parse::FunctionDecl* coroDeallocator(const CoroCtx& ctx)
{
    if (ctx.promiseSd == nullptr)
        return nullptr;
    const compiler::parse::FunctionDecl* fallback = nullptr;
    for (const compiler::parse::FunctionDecl* method : ctx.promiseSd->methods) {
        if ((method == nullptr) || (method->name != "operator delete"))
            continue;
        if ((method->params.size() == 2u) && (method->params[1].richType == makeStmtU64Type()))
            return method;
        if (method->params.size() == 1u)
            fallback = method;
    }
    return fallback;
}

/** @brief Match direct value parameters for promise allocation.
 * @satisfies REQ-CPP23-9.5.4-02-L09
 */
bool matchesCoroArguments(
    const compiler::parse::FunctionDecl& fn, const compiler::parse::FunctionDecl& method, size_t start)
{
    if (needsCoroObject(fn) || (method.params.size() != fn.params.size() + start))
        return false;
    for (size_t i = 0u; i < fn.params.size(); ++i) {
        if (!(method.params[i + start].richType == fn.params[i].richType))
            return false;
    }
    return true;
}

/** @brief Try the coroutine parameters before size-only allocation.
 * @satisfies REQ-CPP23-9.5.4-02-L09
 */
const compiler::parse::FunctionDecl* coroAllocator(const CoroCtx& ctx)
{
    if (ctx.promiseSd == nullptr)
        return nullptr;
    const compiler::parse::FunctionDecl* fallback = nullptr;
    for (const compiler::parse::FunctionDecl* method : ctx.promiseSd->methods) {
        if ((method == nullptr) || (method->name != "operator new"))
            continue;
        if (matchesCoroArguments(*ctx.fn, *method, 1u))
            return method;
        if (method->params.size() == 1u)
            fallback = method;
    }
    return fallback;
}

void emitCoroResumeFunction(CoroCtx& ctx)
{
    HIRFunction resumeFn;
    resumeFn.sourceName                 = ctx.resumeSym;
    resumeFn.symbolName                 = ctx.resumeSym;
    resumeFn.returnType                 = compiler::parse::TypeKind::Void;
    resumeFn.returnRichType             = makeVoidType();
    resumeFn.hasBody                    = true;
    const compiler::parse::Type voidPtr = makeVoidPtrType();
    resumeFn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
    resumeFn.paramRichTypes.push_back(voidPtr);
    LoweringState rs(
        *ctx.tu, *ctx.module, ctx.module->mangledSymbols, *ctx.globalSymbols, resumeFn, *ctx.abi, *ctx.emittedRtti);
    ctx.rs        = &rs;
    ctx.frameSlot = rs.declareLocal("__coro_frame", voidPtr);
    rs.enableCoroutineFrame(ctx.frameSlot, ctx.frameOffsets);
    if (needsCoroObject(*ctx.fn)) {
        rs.setOwnerStruct(ctx.fn->ownerStruct);
        const uint32_t self = rs.declareLocal("this", voidPtr);
        resumeFn.body.push_back(makeStmtExprStmt(makeAssignLocal(self,
            makeLoadMem(makeFramePtrAt(ctx.frameSlot, ctx.frameOffsets.at("this")), voidPtr, 8u, false), voidPtr)));
    }
    const uint32_t curStateLocal = rs.declareLocal("__cur_coro_state", makeStmtI64Type());
    const int64_t entryState     = newCoroState(ctx);
    ctx.finalSuspendState        = newCoroState(ctx);
    int64_t activeState          = entryState;
    bool bodyTerm                = false;
    buildCoroSeqIterative(ctx, ctx.fn->body, activeState, bodyTerm);
    if (!bodyTerm) {
        emitCoroPromiseCall(ctx, "return_void", nullptr, ctx.states[static_cast<size_t>(activeState)].stmts);
        emitCoroJumpState(ctx, activeState, ctx.finalSuspendState);
    }
    emitCoroFinalSuspend(ctx);
    resumeFn.body.push_back(buildCoroDispatchLoop(ctx, curStateLocal));
    ctx.module->functions.push_back(std::move(resumeFn));
    ctx.rs = nullptr;
}

void emitCoroDestroyFunction(CoroCtx& ctx, uint64_t frameSize)
{
    HIRFunction destroyFn;
    destroyFn.sourceName                = ctx.destroySym;
    destroyFn.symbolName                = ctx.destroySym;
    destroyFn.returnType                = compiler::parse::TypeKind::Void;
    destroyFn.returnRichType            = makeVoidType();
    destroyFn.hasBody                   = true;
    const compiler::parse::Type voidPtr = makeVoidPtrType();
    destroyFn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
    destroyFn.paramRichTypes.push_back(voidPtr);
    destroyFn.localTypes.push_back(compiler::parse::TypeKind::Int64);
    destroyFn.localRichTypes.push_back(voidPtr);
    destroyFn.localSizes.push_back(8u);

    std::unique_ptr<HIRIfStmt> nullGuard = std::make_unique<HIRIfStmt>();
    nullGuard->condition
        = makeBinary(compiler::parse::BinaryOp::Eq, makeLocalRef(0u, voidPtr), makeI64Const(0), makeBoolType());
    nullGuard->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
    destroyFn.body.push_back(std::move(nullGuard));
    destroyFn.body.push_back(makeFrameStore(0u, 0u, makeI64Const(0), 8u));
    if ((ctx.promiseSd != nullptr) && ctx.promiseSd->hasDestructor && (ctx.promiseSd->destructor != nullptr)) {
        const std::string dtorSym = ctx.abi->mangleDtorSymbol(*ctx.promiseSd->destructor, CtorDtorVariant::Complete);
        std::unique_ptr<HIRCallExpr> dtorCall = makeCall(dtorSym, makeVoidType());
        dtorCall->args.push_back(makeFramePtrAt(0u, ctx.promiseOff));
        dtorCall->callArgABIs.push_back(SysVParamABI {});
        destroyFn.body.push_back(makeStmtExprStmt(std::move(dtorCall)));
    }
    const compiler::parse::FunctionDecl* customDel = coroDeallocator(ctx);
    const std::string freeSym = (customDel != nullptr) ? ctx.abi->mangleItaniumSymbol(*customDel) : "_ZdlPv";

    std::unique_ptr<HIRCallExpr> freeCall = makeCall(freeSym, makeVoidType());
    freeCall->args.push_back(makeLocalRef(0u, voidPtr));
    freeCall->callArgABIs.push_back(SysVParamABI {});
    if ((customDel != nullptr) && (customDel->params.size() >= 2u)) {
        freeCall->args.push_back(makeI64Const(static_cast<int64_t>(frameSize)));
        freeCall->callArgABIs.push_back(SysVParamABI {});
    }
    destroyFn.body.push_back(makeStmtExprStmt(std::move(freeCall)));
    destroyFn.body.push_back(std::make_unique<HIRReturnStmt>());
    ctx.module->functions.push_back(std::move(destroyFn));
}

struct CoroRetSlots {
    uint32_t frameSlot { 0u };
    uint32_t sretSlot { 0u };
    uint32_t retSlot { 0u };
};

struct CoroFailCallCtx {
    CoroCtx* ctx { nullptr };
    HIRFunction* hirFn { nullptr };
    LoweringState* es { nullptr };
    const CoroRetSlots* slots { nullptr };
};

void emitCoroAllocFailReturn(const CoroFailCallCtx& fc, const compiler::parse::FunctionDecl* allocFailHook);

void emitCoroFrameAllocAndInit(const CoroFailCallCtx& fc, uint64_t frameSize)
{
    CoroCtx& ctx                                   = *fc.ctx;
    HIRFunction& hirFn                             = *fc.hirFn;
    const CoroRetSlots& slots                      = *fc.slots;
    const compiler::parse::Type voidPtr            = makeVoidPtrType();
    const compiler::parse::FunctionDecl* customNew = coroAllocator(ctx);
    const compiler::parse::FunctionDecl* allocFailHook
        = findCoroStructMethod(ctx.promiseSd, "get_return_object_on_allocation_failure");
    const std::string newSym = (customNew != nullptr) ? ctx.abi->mangleItaniumSymbol(*customNew) : "_Znwm";
    std::unique_ptr<HIRCallExpr> allocCall = makeCall(newSym, voidPtr);
    allocCall->args.push_back(makeI64Const(static_cast<int64_t>(frameSize)));
    allocCall->callArgABIs.push_back(SysVParamABI {});
    if (customNew != nullptr) {
        for (size_t i = 1u; i < customNew->params.size(); ++i) {
            const uint32_t slot = static_cast<uint32_t>(i - 1u) + (hirFn.hasSretParam ? 1u : 0u);
            allocCall->args.push_back(makeLocalRef(slot, hirFn.paramRichTypes[slot]));
            allocCall->callArgABIs.push_back(hirFn.paramABIs[slot]);
        }
    }
    hirFn.body.push_back(makeStmtExprStmt(makeAssignLocal(slots.frameSlot, std::move(allocCall), voidPtr)));
    if (allocFailHook != nullptr) {
        emitCoroAllocFailReturn(fc, allocFailHook);
    }
    hirFn.body.push_back(makeFrameStore(slots.frameSlot, 0u, makeGlobalAddr(ctx.resumeSym), 8u));
    hirFn.body.push_back(makeFrameStore(slots.frameSlot, 8u, makeGlobalAddr(ctx.destroySym), 8u));
    for (uint64_t pOff = 0u; pOff < ctx.promisePadded; pOff += 8u) {
        hirFn.body.push_back(makeFrameStore(slots.frameSlot, ctx.promiseOff + pOff, makeI64Const(0), 8u));
    }
    hirFn.body.push_back(makeFrameStore(slots.frameSlot, ctx.stateOff, makeI64Const(0), 8u));
}

std::unique_ptr<HIRExpr> makeCoroRetDestPtr(const HIRFunction& hirFn, uint32_t sretSlot, uint32_t retSlot)
{
    if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
        return makeLocalRef(sretSlot, makeStmtU64Type());
    }
    return makeAddrOfLocal(retSlot);
}

const compiler::parse::FunctionDecl* findCoroConvertingCtor(
    const compiler::parse::StructDecl* retSd, const std::string& groStructName)
{
    const compiler::parse::FunctionDecl* fallback = nullptr;
    if (retSd == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::FunctionDecl* m : retSd->methods) {
        if ((m != nullptr) && m->isConstructor && (m->params.size() == 1u)) {
            if (m->params[0].richType.structName == groStructName) {
                return m;
            }
            if (fallback == nullptr) {
                fallback = m;
            }
        }
    }
    return fallback;
}

struct CoroConvCtorArgs {
    uint32_t sretSlot { 0u };
    uint32_t retSlot { 0u };
    uint32_t groSlot { 0u };
    compiler::parse::Type groRetType;
};

void emitCoroConvertingCtor(
    CoroCtx& ctx, HIRFunction& hirFn, const CoroConvCtorArgs& conv, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const SysVParamABI groRetParamABI             = ctx.abi->classifySysVType(conv.groRetType, ctx.tu);
    const SysVAggregateABI groRetABI              = toAggABI(groRetParamABI);
    const compiler::parse::StructDecl* retSd      = findStructDecl(*ctx.tu, ctx.fn->returnRichType.structName);
    const compiler::parse::FunctionDecl* convCtor = findCoroConvertingCtor(retSd, conv.groRetType.structName);
    if (convCtor != nullptr) {
        std::unique_ptr<HIRCallExpr> ctorCall = makeCall(ctx.abi->mangleItaniumSymbol(*convCtor), makeVoidType());
        ctorCall->args.push_back(makeCoroRetDestPtr(hirFn, conv.sretSlot, conv.retSlot));
        ctorCall->callArgABIs.push_back(SysVParamABI {});
        if (groRetABI.isAggregate || convCtor->params[0].richType.isReference) {
            ctorCall->args.push_back(makeAddrOfLocal(conv.groSlot));
        } else {
            ctorCall->args.push_back(makeLocalRef(conv.groSlot, conv.groRetType));
        }
        const bool passIndirect = convCtor->params[0].richType.isReference
            || (groRetParamABI.isAggregate && groRetParamABI.isNonTrivialForCalls);
        ctorCall->callArgABIs.push_back(passIndirect ? SysVParamABI {} : groRetParamABI);
        out.push_back(makeStmtExprStmt(std::move(ctorCall)));
        return;
    }
    const compiler::parse::Type voidPtr = makeVoidPtrType();
    const uint64_t copySz               = std::max<uint64_t>(8u, ((groRetABI.sizeBytes + 7u) / 8u) * 8u);
    for (uint64_t off = 0u; off < copySz; off += 8u) {
        std::unique_ptr<HIRExpr> loadAddr = makePtrPlusOffset(makeAddrOfLocal(conv.groSlot), off, voidPtr);
        std::unique_ptr<HIRExpr> ld       = makeLoadMem(std::move(loadAddr), makeStmtU64Type(), 8u, false);
        std::unique_ptr<HIRExpr> dstAddr
            = makePtrPlusOffset(makeCoroRetDestPtr(hirFn, conv.sretSlot, conv.retSlot), off, voidPtr);
        out.push_back(makeStmtExprStmt(makeStoreMem(std::move(dstAddr), std::move(ld), makeStmtU64Type(), 8u)));
    }
}

void storeCoroCallResult(std::vector<std::unique_ptr<HIRStmt>>& out, std::unique_ptr<HIRCallExpr> call,
    uint32_t destSlot, bool destIsSret, const compiler::parse::Type& retType)
{
    if (call->callReturnABI.isAggregate) {
        if (call->callReturnABI.isMemory) {
            call->callHasSret            = true;
            std::unique_ptr<HIRExpr> dst = destIsSret
                ? std::unique_ptr<HIRExpr>(makeLocalRef(destSlot, makeStmtU64Type()))
                : std::unique_ptr<HIRExpr>(makeAddrOfLocal(destSlot));
            call->args.insert(call->args.begin(), std::move(dst));
            call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI {});
        } else {
            call->aggRetDest = makeAddrOfLocal(destSlot);
        }
        out.push_back(makeStmtExprStmt(std::move(call)));
    } else {
        out.push_back(makeStmtExprStmt(makeAssignLocal(destSlot, std::move(call), retType)));
    }
}

void emitCoroAllocFailReturn(const CoroFailCallCtx& fc, const compiler::parse::FunctionDecl* allocFailHook)
{
    CoroCtx& ctx                        = *fc.ctx;
    HIRFunction& hirFn                  = *fc.hirFn;
    LoweringState& es                   = *fc.es;
    const CoroRetSlots& slots           = *fc.slots;
    const compiler::parse::Type voidPtr = makeVoidPtrType();
    std::unique_ptr<HIRIfStmt> failIf   = std::make_unique<HIRIfStmt>();
    failIf->condition                   = makeBinary(
        compiler::parse::BinaryOp::Eq, makeLocalRef(slots.frameSlot, voidPtr), makeI64Const(0), makeBoolType());
    const compiler::parse::Type failRetType
        = (allocFailHook->returnRichType.base != compiler::parse::BaseTypeKind::Void) ? allocFailHook->returnRichType
                                                                                      : ctx.fn->returnRichType;
    const bool needsConv = (failRetType.base == compiler::parse::BaseTypeKind::Struct)
        && (ctx.fn->returnRichType.base == compiler::parse::BaseTypeKind::Struct)
        && (failRetType.structName != ctx.fn->returnRichType.structName);
    std::unique_ptr<HIRCallExpr> failCall = makeCall(ctx.abi->mangleItaniumSymbol(*allocFailHook), failRetType);
    failCall->callReturnABI               = toAggABI(ctx.abi->classifySysVType(failRetType, ctx.tu));
    if (!needsConv) {
        const bool useSret = hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory;
        storeCoroCallResult(failIf->thenStmts, std::move(failCall), useSret ? slots.sretSlot : slots.retSlot, useSret,
            ctx.fn->returnRichType);
    } else {
        const uint32_t tmpSlot = es.declareLocal("__coro_alloc_fail_tmp", failRetType);
        storeCoroCallResult(failIf->thenStmts, std::move(failCall), tmpSlot, false, failRetType);
        const CoroConvCtorArgs conv { slots.sretSlot, slots.retSlot, tmpSlot, failRetType };
        emitCoroConvertingCtor(ctx, hirFn, conv, failIf->thenStmts);
    }
    std::unique_ptr<HIRReturnStmt> failRet = std::make_unique<HIRReturnStmt>();
    if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
        failRet->value = makeLocalRef(slots.sretSlot, makeStmtU64Type());
    } else if (hirFn.returnABI.isAggregate) {
        failRet->value = makeAddrOfLocal(slots.retSlot);
    } else {
        failRet->value = makeLocalRef(slots.retSlot, ctx.fn->returnRichType);
    }
    failIf->thenStmts.push_back(std::move(failRet));
    hirFn.body.push_back(std::move(failIf));
}

void emitCoroGetReturnObject(CoroCtx& ctx, HIRFunction& hirFn, LoweringState& es, const CoroRetSlots& slots)
{
    const compiler::parse::FunctionDecl* groDecl = findCoroStructMethod(ctx.promiseSd, "get_return_object");
    const std::string groSym = resolveCoroMethodSym(ctx, ctx.fn->promiseStructName, "get_return_object");
    if (groSym.empty()) {
        return;
    }
    const compiler::parse::Type groRetType
        = ((groDecl != nullptr) && (groDecl->returnRichType.base != compiler::parse::BaseTypeKind::Void))
        ? groDecl->returnRichType
        : ctx.fn->returnRichType;
    const SysVAggregateABI groRetABI = toAggABI(ctx.abi->classifySysVType(groRetType, ctx.tu));
    const bool needsConvertingCtor   = (groRetType.base == compiler::parse::BaseTypeKind::Struct)
        && (ctx.fn->returnRichType.base == compiler::parse::BaseTypeKind::Struct)
        && (groRetType.structName != ctx.fn->returnRichType.structName);
    std::unique_ptr<HIRCallExpr> call = makeCall(groSym, groRetType);
    call->callReturnABI               = groRetABI;
    call->args.push_back(makeFramePtrAt(slots.frameSlot, ctx.promiseOff));
    call->callArgABIs.push_back(SysVParamABI {});
    if (!needsConvertingCtor) {
        const bool useSret = hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory;
        storeCoroCallResult(
            hirFn.body, std::move(call), useSret ? slots.sretSlot : slots.retSlot, useSret, ctx.fn->returnRichType);
        return;
    }
    const uint32_t groSlot = es.declareLocal("__coro_gro_tmp", groRetType);
    storeCoroCallResult(hirFn.body, std::move(call), groSlot, false, groRetType);
    const CoroConvCtorArgs conv { slots.sretSlot, slots.retSlot, groSlot, groRetType };
    emitCoroConvertingCtor(ctx, hirFn, conv, hirFn.body);
}

void emitCoroRampResumeCall(const CoroCtx& ctx, uint32_t frameSlot, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    std::unique_ptr<HIRCallExpr> resCall = makeCall(ctx.resumeSym, makeVoidType());
    resCall->args.push_back(makeFramePtrAt(frameSlot, 0u));
    resCall->callArgABIs.push_back(SysVParamABI {});
    out.push_back(makeStmtExprStmt(std::move(resCall)));
}

struct CoroInitAwaitInfo {
    uint32_t frameSlot { 0u };
    uint32_t initAwLocal { 0u };
    std::string initAwName;
};

void emitCoroInitialSuspendWait(
    CoroCtx& ctx, LoweringState& es, const CoroInitAwaitInfo& info, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const compiler::parse::StructDecl* initAwSd    = findStructDecl(*ctx.tu, info.initAwName);
    const compiler::parse::FunctionDecl* readyDecl = findCoroStructMethod(initAwSd, "await_ready");
    const compiler::parse::FunctionDecl* suspDecl  = findCoroStructMethod(initAwSd, "await_suspend");
    const std::string readySym                     = resolveCoroMethodSym(ctx, info.initAwName, "await_ready");
    const std::string suspSym                      = resolveCoroMethodSym(ctx, info.initAwName, "await_suspend");
    if ((readyDecl == nullptr) || readySym.empty()) {
        return;
    }
    const uint32_t rLocal              = es.declareLocal("__coro_init_ready", makeBoolType());
    std::unique_ptr<HIRCallExpr> rCall = makeCall(readySym, makeBoolType());
    rCall->args.push_back(makeAddrOfLocal(info.initAwLocal));
    rCall->callArgABIs.push_back(SysVParamABI {});
    out.push_back(makeStmtExprStmt(makeAssignLocal(rLocal, std::move(rCall), makeBoolType())));
    std::unique_ptr<HIRIfStmt> ifReady = std::make_unique<HIRIfStmt>();
    ifReady->condition                 = makeLocalRef(rLocal, makeBoolType());
    emitCoroRampResumeCall(ctx, info.frameSlot, ifReady->thenStmts);
    if ((suspDecl != nullptr) && !suspSym.empty()) {
        CoroCallArgs sArgs;
        sArgs.exprs.push_back(makeAddrOfLocal(info.initAwLocal));
        sArgs.abis.push_back(SysVParamABI {});
        const uint32_t savedFrameSlot = ctx.frameSlot;
        ctx.frameSlot                 = info.frameSlot;
        emitCoroHandleArg(ctx, es, suspDecl, sArgs, ifReady->elseStmts);
        ctx.frameSlot                      = savedFrameSlot;
        std::unique_ptr<HIRCallExpr> sCall = makeCall(suspSym, suspDecl->returnRichType);
        sCall->callReturnABI               = toAggABI(ctx.abi->classifySysVType(suspDecl->returnRichType, ctx.tu));
        sCall->args                        = std::move(sArgs.exprs);
        sCall->callArgABIs                 = std::move(sArgs.abis);
        if ((suspDecl->returnRichType.base == compiler::parse::BaseTypeKind::Bool)
            && !suspDecl->returnRichType.isPointer()) {
            const uint32_t bLocal = es.declareLocal("__coro_init_b", makeBoolType());
            ifReady->elseStmts.push_back(makeStmtExprStmt(makeAssignLocal(bLocal, std::move(sCall), makeBoolType())));
            std::unique_ptr<HIRIfStmt> ifNotSusp = std::make_unique<HIRIfStmt>();
            ifNotSusp->condition                 = makeLocalRef(bLocal, makeBoolType());
            emitCoroRampResumeCall(ctx, info.frameSlot, ifNotSusp->elseStmts);
            ifReady->elseStmts.push_back(std::move(ifNotSusp));
        } else {
            ifReady->elseStmts.push_back(makeStmtExprStmt(std::move(sCall)));
        }
    }
    out.push_back(std::move(ifReady));
}

void emitCoroInitialSuspend(CoroCtx& ctx, HIRFunction& hirFn, LoweringState& es, uint32_t frameSlot)
{
    const compiler::parse::FunctionDecl* initDecl = findCoroStructMethod(ctx.promiseSd, "initial_suspend");
    if ((initDecl == nullptr) || (initDecl->returnRichType.base != compiler::parse::BaseTypeKind::Struct)
        || initDecl->returnRichType.isPointer()) {
        return;
    }
    const std::string initAwName = initDecl->returnRichType.structName;
    const uint32_t initAwLocal   = es.declareLocal("__coro_init_aw", initDecl->returnRichType);
    const std::string initSym    = resolveCoroMethodSym(ctx, ctx.fn->promiseStructName, "initial_suspend");
    if (!initSym.empty()) {
        std::unique_ptr<HIRCallExpr> isCall = makeCall(initSym, initDecl->returnRichType);
        isCall->callReturnABI               = toAggABI(ctx.abi->classifySysVType(initDecl->returnRichType, ctx.tu));
        isCall->args.push_back(makeFramePtrAt(frameSlot, ctx.promiseOff));
        isCall->callArgABIs.push_back(SysVParamABI {});
        storeCoroCallResult(hirFn.body, std::move(isCall), initAwLocal, false, initDecl->returnRichType);
    }
    if (initAwName == "std::suspend_never") {
        emitCoroRampResumeCall(ctx, frameSlot, hirFn.body);
    } else {
        const CoroInitAwaitInfo info { frameSlot, initAwLocal, initAwName };
        emitCoroInitialSuspendWait(ctx, es, info, hirFn.body);
    }
}

void emitCoroEntryParams(const CoroCtx& ctx, HIRFunction& hirFn, LoweringState& es)
{
    for (const compiler::parse::ParamDecl& param : ctx.fn->params) {
        const compiler::parse::Type effType
            = ((param.richType == makeI32Type()) && (param.type != compiler::parse::TypeKind::Int32))
            ? compiler::parse::Type::fromTypeKind(param.type)
            : param.richType;
        hirFn.paramTypes.push_back(param.type);
        hirFn.paramRichTypes.push_back(effType);
        hirFn.paramABIs.push_back(ctx.abi->classifySysVType(effType, ctx.tu));
        es.declareLocal(param.name, effType);
    }
}

/** @brief Copy the object and argument slots before constructing the promise.
 * @satisfies REQ-CPP23-9.5.4-02-L09
 */
void copyCoroParams(const CoroCtx& ctx, HIRFunction& hirFn, uint32_t frameSlot, size_t paramSlotBase)
{
    if (needsCoroObject(*ctx.fn)) {
        hirFn.body.push_back(makeFrameStore(frameSlot, ctx.frameOffsets.at("this"),
            makeLocalRef(static_cast<uint32_t>(paramSlotBase), makeVoidPtrType()), 8u));
        ++paramSlotBase;
    }
    for (size_t idx = 0u; idx < ctx.fn->params.size(); ++idx) {
        const uint32_t pSlot               = static_cast<uint32_t>(idx + paramSlotBase);
        const compiler::parse::Type& pType = hirFn.paramRichTypes[pSlot];
        const uint8_t sz                   = static_cast<uint8_t>(std::max<uint64_t>(1u, pType.scalarSizeBytes()));
        hirFn.body.push_back(makeFrameStore(frameSlot, ctx.paramOffsets[idx], makeLocalRef(pSlot, pType), sz));
    }
}

/** @brief Select an exact parameter match before the default promise constructor.
 * @satisfies REQ-CPP23-9.5.4-02-L09
 */
void constructCoroPromise(const CoroCtx& ctx, HIRFunction& hirFn, const CoroRetSlots& slots)
{
    if ((ctx.promiseSd != nullptr) && !ctx.fn->params.empty()) {
        for (const compiler::parse::FunctionDecl* method : ctx.promiseSd->methods) {
            if ((method == nullptr) || !method->isConstructor || !matchesCoroArguments(*ctx.fn, *method, 0u)) {
                continue;
            }
            std::unique_ptr<HIRCallExpr> call
                = makeCall(ctx.abi->mangleCtorSymbol(*method, CtorDtorVariant::Complete), makeVoidType());
            call->args.push_back(makeFramePtrAt(slots.frameSlot, ctx.promiseOff));
            call->callArgABIs.push_back(SysVParamABI {});
            for (size_t i = 0u; i < method->params.size(); ++i) {
                const uint32_t slot = static_cast<uint32_t>(i) + (hirFn.hasSretParam ? 1u : 0u);
                call->args.push_back(makeLocalRef(slot, hirFn.paramRichTypes[slot]));
                call->callArgABIs.push_back(hirFn.paramABIs[slot]);
            }
            hirFn.body.push_back(makeStmtExprStmt(std::move(call)));
            return;
        }
    }
    const std::unordered_map<std::string, std::string>::const_iterator ctorIt
        = ctx.module->mangledSymbols.find(ctx.fn->promiseStructName + "::__ctor#0");
    if (ctorIt != ctx.module->mangledSymbols.end()) {
        std::unique_ptr<HIRCallExpr> ctorCall = makeCall(ctorIt->second, makeVoidType());
        ctorCall->args.push_back(makeFramePtrAt(slots.frameSlot, ctx.promiseOff));
        ctorCall->callArgABIs.push_back(SysVParamABI {});
        hirFn.body.push_back(makeStmtExprStmt(std::move(ctorCall)));
    }
}

void emitCoroEntryFunction(CoroCtx& ctx, uint64_t frameSize)
{
    HIRFunction hirFn;
    hirFn.sourceName     = ctx.fn->name;
    hirFn.symbolName     = ctx.entrySym;
    hirFn.returnType     = ctx.fn->returnType;
    hirFn.returnRichType = ctx.fn->returnRichType;
    hirFn.hasBody        = true;
    hirFn.returnABI      = toAggABI(ctx.abi->classifySysVType(ctx.fn->returnRichType, ctx.tu));
    LoweringState es(
        *ctx.tu, *ctx.module, ctx.module->mangledSymbols, *ctx.globalSymbols, hirFn, *ctx.abi, *ctx.emittedRtti);
    es.setOwnerStruct(ctx.fn->ownerStruct);
    uint32_t sretSlot    = 0u;
    size_t paramSlotBase = 0u;
    if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
        hirFn.hasSretParam = true;
        hirFn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
        hirFn.paramRichTypes.push_back(makeVoidPtrType());
        hirFn.paramABIs.push_back(SysVParamABI {});
        sretSlot      = es.declareLocal("__sret", makeVoidPtrType());
        paramSlotBase = 1u;
    }
    if (needsCoroObject(*ctx.fn)) {
        hirFn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
        hirFn.paramRichTypes.push_back(makeVoidPtrType());
        hirFn.paramABIs.push_back(SysVParamABI {});
        es.declareLocal("this", makeVoidPtrType());
    }
    emitCoroEntryParams(ctx, hirFn, es);
    const uint32_t frameSlot = es.declareLocal("__coro_entry_frame", makeVoidPtrType());
    const uint32_t retSlot   = es.declareLocal("__coro_ret_obj", ctx.fn->returnRichType);
    const CoroRetSlots retSlots { frameSlot, sretSlot, retSlot };
    const CoroFailCallCtx failCtx { &ctx, &hirFn, &es, &retSlots };
    emitCoroFrameAllocAndInit(failCtx, frameSize);
    copyCoroParams(ctx, hirFn, frameSlot, paramSlotBase);
    constructCoroPromise(ctx, hirFn, retSlots);
    emitCoroGetReturnObject(ctx, hirFn, es, retSlots);
    emitCoroInitialSuspend(ctx, hirFn, es, frameSlot);
    std::unique_ptr<HIRReturnStmt> retStmt = std::make_unique<HIRReturnStmt>();
    if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
        retStmt->value = makeLocalRef(sretSlot, makeStmtU64Type());
    } else if (hirFn.returnABI.isAggregate) {
        retStmt->value = makeAddrOfLocal(retSlot);
    } else {
        retStmt->value = makeLocalRef(retSlot, ctx.fn->returnRichType);
    }
    hirFn.body.push_back(std::move(retStmt));
    ctx.module->functions.push_back(std::move(hirFn));
}

} // namespace

// clean-allow: CC-002
void lowerCoroutineFunction(const compiler::parse::FunctionDecl* fn, const compiler::parse::TranslationUnit& tu,
    HIRModule& module, const std::unordered_map<std::string, std::string>& globalSymbols, const ABIInfo& abi,
    std::unordered_set<std::string>& emittedRtti)
{
    CoroCtx ctx;
    ctx.fn                     = fn;
    ctx.tu                     = &tu;
    ctx.module                 = &module;
    ctx.globalSymbols          = &globalSymbols;
    ctx.abi                    = &abi;
    ctx.emittedRtti            = &emittedRtti;
    ctx.entrySym               = abi.mangleItaniumSymbol(*fn);
    ctx.resumeSym              = ctx.entrySym + ".__coro_resume";
    ctx.destroySym             = ctx.entrySym + ".__coro_destroy";
    ctx.promiseSd              = findStructDecl(tu, fn->promiseStructName);
    const uint64_t promiseSize = (ctx.promiseSd != nullptr) ? ctx.promiseSd->sizeBytes : 8u;
    ctx.promisePadded          = ((promiseSize + 7u) / 8u) * 8u;
    ctx.promiseOff             = 16u;
    ctx.stateOff               = ctx.promiseOff + ctx.promisePadded;
    ctx.cursor                 = ctx.stateOff + 8u;
    if (needsCoroObject(*fn)) {
        ctx.frameOffsets["this"] = ctx.cursor;
        ctx.cursor += 8u;
    }
    for (const compiler::parse::ParamDecl& param : fn->params) {
        ctx.frameOffsets[param.name] = ctx.cursor;
        ctx.paramOffsets.push_back(ctx.cursor);
        ctx.cursor += std::max<uint64_t>(8u, ((param.richType.scalarSizeBytes() + 7u) / 8u) * 8u);
    }
    HIRFunction dummyFn;
    LoweringState sizeHelper(tu, module, module.mangledSymbols, globalSymbols, dummyFn, abi, emittedRtti);
    std::vector<std::pair<std::string, uint64_t>> bodyLocals;
    collectCoroLocals(fn->body, sizeHelper, bodyLocals);
    for (const std::pair<std::string, uint64_t>& item : bodyLocals) {
        if (!ctx.frameOffsets.contains(item.first)) {
            ctx.frameOffsets[item.first] = ctx.cursor;
            ctx.cursor += std::max<uint64_t>(8u, ((item.second + 7u) / 8u) * 8u);
        }
    }
    emitCoroResumeFunction(ctx);
    const uint64_t frameSize = ((ctx.cursor + 15u) / 16u) * 16u;
    emitCoroDestroyFunction(ctx, frameSize);
    emitCoroEntryFunction(ctx, frameSize);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
