/**
 * @file HIRExprCall.cpp
 * @brief Virtual, constructor, member, direct, and consteval call lowering.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

std::unique_ptr<HIRExpr> lowerCallTypeInfoName(ExprCtx& ctx, const compiler::parse::CallExpr* call)
{
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(call->calleeExpr);
    if (mem == nullptr) {
        return nullptr;
    }
    std::unique_ptr<HIRExpr> rttiPtr = (mem->isArrow || mem->base->richType.isReference)
        ? ctx.self->lowerExpr(mem->base)
        : ctx.self->lowerLValueAddr(mem->base);
    if (mem->isArrow) {
        rttiPtr = ctx.self->derefScalarOrPtrRef(std::move(rttiPtr));
    }
    return exprLoadMem(exprPtrPlusOff(std::move(rttiPtr), 8u), call->richType, 8u, false);
}

const compiler::parse::FunctionDecl* findVirtualTargetMethod(
    const ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if (call->resolvedDecl != nullptr) {
        return call->resolvedDecl;
    }
    for (const compiler::parse::StructDecl* sd : ctx.tu->structs) {
        for (const compiler::parse::FunctionDecl* m : sd->methods) {
            if (m->qualifiedName == targetName) {
                return m;
            }
        }
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> makeMemberBasePtr(ExprCtx& ctx, const compiler::parse::MemberExpr* mem)
{
    if (mem->resolvedDecl != nullptr) {
        std::unique_ptr<HIRCallExpr> ac
            = exprCall(ctx.abi->mangleItaniumSymbol(*mem->resolvedDecl), mem->resolvedDecl->returnRichType);
        ac->type     = compiler::parse::TypeKind::Int64;
        const bool h = mem->base->richType.isReference
            && (dynamic_cast<const compiler::parse::SubscriptExpr*>(mem->base) == nullptr);
        ac->args.push_back(h ? ctx.self->lowerExpr(mem->base) : ctx.self->lowerLValueAddr(mem->base));
        return ac;
    }
    std::unique_ptr<HIRExpr> bp = ctx.self->lowerExpr(mem->base);
    if (mem->isArrow) {
        return ctx.self->derefScalarOrPtrRef(std::move(bp));
    }
    return bp;
}

struct MethodCallArgsBuf {
    std::vector<std::unique_ptr<HIRExpr>>* args = nullptr;
    std::vector<SysVParamABI>* argABIs          = nullptr;
    size_t paramOffset                          = 0u;
};

void appendMethodCallArgs(ExprCtx& ctx, const MethodCallArgsBuf& buf, const compiler::parse::CallExpr* call,
    const compiler::parse::FunctionDecl* targetMethod)
{
    for (size_t idx = 0u; idx < call->args.size(); ++idx) {
        const compiler::parse::Expr* arg = call->args[idx];
        const size_t paramIdx            = idx + buf.paramOffset;
        if ((targetMethod != nullptr) && (paramIdx < targetMethod->params.size())) {
            const compiler::parse::Type& pT = targetMethod->params[paramIdx].richType;
            buf.args->push_back(ctx.self->lowerArgForParam(arg, pT));
            buf.argABIs->push_back(ctx.self->classifyCallArgABI(pT));
        } else {
            std::pair<std::unique_ptr<HIRExpr>, compiler::parse::Type> prom = ctx.self->lowerVariadicEllipsisArg(arg);
            buf.args->push_back(std::move(prom.first));
            buf.argABIs->push_back(ctx.abi->classifySysVType(prom.second, ctx.tu));
        }
    }
}

bool setupVirtualCallAggRet(ExprCtx& ctx, HIRCallIndirectExpr& icall, const compiler::parse::Type& retType,
    std::unique_ptr<HIRExpr>& outerDest, uint32_t& outAggSlot)
{
    if (icall.callHasSret && (outerDest != nullptr)) {
        icall.args.push_back(std::move(outerDest));
        icall.callArgABIs.push_back(SysVParamABI {});
        *ctx.directStructConsumed = true;
        return false;
    }
    compiler::parse::Type retObjT = retType;
    retObjT.isReference           = false;
    outAggSlot                    = declareExprTemp(ctx, "__vcall_ret_", retObjT);
    ctx.self->registerTempDestructorIfExtended(outAggSlot, retObjT);
    if (icall.callHasSret) {
        icall.args.push_back(exprAddrOfLocal(outAggSlot));
        icall.callArgABIs.push_back(SysVParamABI {});
    } else {
        icall.aggRetDest = exprAddrOfLocal(outAggSlot);
    }
    return true;
}

std::unique_ptr<HIRExpr> tryLowerVirtualCall(ExprCtx& ctx, const compiler::parse::CallExpr* call,
    const std::string& targetName, std::unique_ptr<HIRExpr>& outerDest)
{
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(call->calleeExpr);
    if (mem == nullptr) {
        return nullptr;
    }
    const bool isRefNonSub = mem->base->richType.isReference
        && (dynamic_cast<const compiler::parse::SubscriptExpr*>(mem->base) == nullptr);
    if (!mem->isArrow && !isRefNonSub) {
        return nullptr;
    }
    const compiler::parse::FunctionDecl* targetMethod = findVirtualTargetMethod(ctx, call, targetName);
    if ((targetMethod == nullptr) || (targetMethod->vtableSlot < 0)
        || (mem->memberName.find("::") != std::string::npos)) {
        return nullptr;
    }
    std::unique_ptr<HIRExpr> vtableBase = exprLoadMem(makeMemberBasePtr(ctx, mem), exprU64Type(), 8u, false);
    const uint64_t slotOff              = static_cast<uint64_t>(targetMethod->vtableSlot) * 8u;
    std::unique_ptr<HIRExpr> fnPtr
        = exprLoadMem(exprPtrPlusOff(std::move(vtableBase), slotOff), exprU64Type(), 8u, false);
    std::unique_ptr<HIRCallIndirectExpr> icall = std::make_unique<HIRCallIndirectExpr>();
    icall->type                                = call->inferredType;
    icall->richType                            = call->richType;
    icall->calleeAddr                          = std::move(fnPtr);
    const SysVAggregateABI retAggABI           = exprToAggABI(ctx.abi->classifySysVType(call->richType, ctx.tu));
    icall->callReturnABI                       = retAggABI;
    icall->callHasSret                         = retAggABI.isAggregate && retAggABI.isMemory;
    icall->callIsVariadic                      = targetMethod->isVariadic;
    uint32_t aggRetSlot                        = 0u;
    const bool hasAggRet
        = retAggABI.isAggregate && setupVirtualCallAggRet(ctx, *icall, call->richType, outerDest, aggRetSlot);
    icall->args.push_back(makeMemberBasePtr(ctx, mem));
    icall->callArgABIs.push_back(SysVParamABI {});
    MethodCallArgsBuf argBuf;
    argBuf.args    = &icall->args;
    argBuf.argABIs = &icall->callArgABIs;
    appendMethodCallArgs(ctx, argBuf, call, targetMethod);
    if (!hasAggRet) {
        return icall;
    }
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = call->richType;
    seq->stmts.push_back(exprVarDecl(aggRetSlot, call->richType));
    seq->stmts.push_back(exprStmt(std::move(icall)));
    seq->result = exprAddrOfLocal(aggRetSlot);
    return seq;
}

std::unique_ptr<HIRExpr> lowerCtorCallIntoOuterDest(ExprCtx& ctx, const compiler::parse::CallExpr* call,
    const compiler::parse::FunctionDecl* calleeDecl, bool isImplicitCopy, std::unique_ptr<HIRExpr> outerDest)
{
    if (calleeDecl != nullptr) {
        std::unique_ptr<HIRCallExpr> ccall = exprCall(ctx.abi->mangleItaniumSymbol(*calleeDecl), exprVoidType());
        ccall->args.push_back(std::move(outerDest));
        ccall->callArgABIs.push_back(SysVParamABI {});
        for (size_t idx = 0u; idx < call->args.size(); ++idx) {
            ctx.self->appendCallArgWithABI(*ccall, call->args[idx], calleeDecl, idx);
        }
        *ctx.directStructConsumed = true;
        return ccall;
    }
    const compiler::parse::StructDecl* cSd = findStructDecl(*ctx.tu, call->richType.structName);
    if (isImplicitCopy) {
        std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
        seq->type                       = compiler::parse::TypeKind::Int32;
        seq->richType                   = exprI32Type();
        if ((cSd != nullptr) && ctx.abi->isNonTrivialForCalls(cSd, ctx.tu)) {
            const bool preferMove = !call->args[0]->isLValue || call->args[0]->richType.isRvalueRef;
            ctx.self->emitStructCopyOrMove(
                cSd, std::move(outerDest), ctx.self->lowerStructAddr(call->args[0]), preferMove, seq->stmts);
        } else {
            ctx.self->emitCopyBytes(std::move(outerDest), ctx.self->lowerStructAddr(call->args[0]),
                ctx.self->sizeOfType(call->richType), seq->stmts);
        }
        seq->result               = exprIntConst(0, exprI32Type());
        *ctx.directStructConsumed = true;
        return seq;
    }
    if ((cSd != nullptr) && call->args.empty()) {
        const compiler::parse::Type ptrT = exprU64Type();
        const uint32_t dstPtrSlot        = declareExprTemp(ctx, "__dst_ctor_", ptrT);
        std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
        seq->type                        = compiler::parse::TypeKind::Int32;
        seq->richType                    = exprI32Type();
        seq->stmts.push_back(exprVarDecl(dstPtrSlot, ptrT, std::move(outerDest)));
        ctx.self->emitZeroBytes(exprLocalRef(dstPtrSlot, ptrT), ctx.self->sizeOfType(call->richType), seq->stmts);
        ctx.self->emitStructDefaultMemberInits(cSd, dstPtrSlot, 0u, {}, true, seq->stmts, true);
        seq->result               = exprIntConst(0, exprI32Type());
        *ctx.directStructConsumed = true;
        return seq;
    }
    *ctx.directStructConsumed = true;
    return exprIntConst(0, exprI32Type());
}

std::unique_ptr<HIRExpr> lowerCallCtor(ExprCtx& ctx, const compiler::parse::CallExpr* call,
    const compiler::parse::FunctionDecl* calleeDecl, const std::string& targetName, std::unique_ptr<HIRExpr> outerDest)
{
    const bool isImplicitCopy = targetName.starts_with("__ctor_copy:") && !call->args.empty();
    if (outerDest != nullptr) {
        return lowerCtorCallIntoOuterDest(ctx, call, calleeDecl, isImplicitCopy, std::move(outerDest));
    }
    const uint32_t tmpSlot = declareExprTemp(ctx, "__tmp_ctor_", call->richType);
    ctx.self->registerTempDestructorIfExtended(tmpSlot, call->richType);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = call->inferredType;
    seq->richType                   = call->richType;
    seq->stmts.push_back(exprVarDecl(tmpSlot, call->richType));
    const compiler::parse::StructDecl* cSd = findStructDecl(*ctx.tu, call->richType.structName);
    if (calleeDecl != nullptr) {
        std::unique_ptr<HIRCallExpr> ccall = exprCall(ctx.abi->mangleItaniumSymbol(*calleeDecl), exprVoidType());
        ccall->args.push_back(exprAddrOfLocal(tmpSlot));
        ccall->callArgABIs.push_back(SysVParamABI {});
        for (size_t idx = 0u; idx < call->args.size(); ++idx) {
            ctx.self->appendCallArgWithABI(*ccall, call->args[idx], calleeDecl, idx);
        }
        seq->stmts.push_back(exprStmt(std::move(ccall)));
    } else if (isImplicitCopy) {
        if ((cSd != nullptr) && ctx.abi->isNonTrivialForCalls(cSd, ctx.tu)) {
            const bool preferMove = !call->args[0]->isLValue || call->args[0]->richType.isRvalueRef;
            ctx.self->emitStructCopyOrMove(
                cSd, exprAddrOfLocal(tmpSlot), ctx.self->lowerStructAddr(call->args[0]), preferMove, seq->stmts);
        } else {
            ctx.self->emitCopyBytes(exprAddrOfLocal(tmpSlot), ctx.self->lowerStructAddr(call->args[0]),
                ctx.self->sizeOfType(call->richType), seq->stmts);
        }
    } else if ((cSd != nullptr) && call->args.empty()) {
        ctx.self->emitZeroBytes(exprAddrOfLocal(tmpSlot), ctx.self->sizeOfType(call->richType), seq->stmts);
        ctx.self->emitStructDefaultMemberInits(cSd, tmpSlot, 0u, {}, true, seq->stmts);
    } else {
        // Default-initialised temporary with no user constructor.
    }
    std::unique_ptr<HIRAddrOfLocalExpr> outAddr = exprAddrOfLocal(tmpSlot);
    outAddr->richType                           = call->richType;
    seq->result                                 = std::move(outAddr);
    return seq;
}

struct MemberCallTarget {
    const compiler::parse::CallExpr* call           = nullptr;
    const compiler::parse::MemberExpr* mem          = nullptr;
    const compiler::parse::FunctionDecl* calleeDecl = nullptr;
};

std::unique_ptr<HIRExpr> computeMemberReceiverPtr(
    ExprCtx& ctx, const MemberCallTarget& tgt, compiler::parse::Type& recPtrT, std::unique_ptr<HIRSeqExpr>& lamSeq)
{
    const compiler::parse::MemberExpr* mem = tgt.mem;
    if (mem->resolvedDecl != nullptr) {
        recPtrT = mem->resolvedDecl->returnRichType;
        return makeMemberBasePtr(ctx, mem);
    }
    const bool isRefNonSub = mem->base->richType.isReference
        && (dynamic_cast<const compiler::parse::SubscriptExpr*>(mem->base) == nullptr);
    if (mem->isArrow || isRefNonSub) {
        std::unique_ptr<HIRExpr> recPtr = ctx.self->lowerExpr(mem->base);
        if (mem->isArrow) {
            return ctx.self->derefScalarOrPtrRef(std::move(recPtr));
        }
        return recPtr;
    }
    if (mem->base->isLValue) {
        return ctx.self->lowerLValueAddr(mem->base);
    }
    const bool isStructVal
        = (mem->base->richType.base == compiler::parse::BaseTypeKind::Struct) && !mem->base->richType.isPointer();
    if (isStructVal) {
        return ctx.self->lowerExpr(mem->base);
    }
    compiler::parse::Type tmpT = mem->base->richType;
    tmpT.isReference           = false;
    const uint32_t tmpSlot     = declareExprTemp(ctx, "__mem_tmp_", tmpT);
    lamSeq                     = std::make_unique<HIRSeqExpr>();
    lamSeq->type               = tgt.call->inferredType;
    lamSeq->richType           = tgt.call->richType;
    lamSeq->stmts.push_back(exprVarDecl(tmpSlot, tmpT, ctx.self->lowerExpr(mem->base)));
    std::unique_ptr<HIRAddrOfLocalExpr> selfAddr = exprAddrOfLocal(tmpSlot);
    selfAddr->richType                           = recPtrT;
    return selfAddr;
}

void attachMemberCallReceiver(
    ExprCtx& ctx, const MemberCallTarget& tgt, HIRCallExpr& node, std::unique_ptr<HIRSeqExpr>& lamSeq)
{
    const bool isStaticMemberCall
        = (tgt.calleeDecl != nullptr) && (tgt.calleeDecl->isStatic || !tgt.calleeDecl->isMemberMethod);
    if (isStaticMemberCall) {
        return;
    }
    // [expr.call] Pass a by-value explicit object according to its parameter type.
    if ((tgt.calleeDecl != nullptr) && !tgt.calleeDecl->params.empty()
        && tgt.calleeDecl->params.front().isExplicitObject) {
        const compiler::parse::Type& type = tgt.calleeDecl->params.front().richType;
        if (!type.isReference && !tgt.mem->isArrow) {
            node.args.push_back(ctx.self->lowerArgForParam(tgt.mem->base, type));
            node.callArgABIs.push_back(ctx.self->classifyCallArgABI(type));
            return;
        }
    }
    compiler::parse::Type recPtrT = tgt.mem->base->richType;
    recPtrT.isReference           = false;

    const uint8_t nextDepth         = static_cast<uint8_t>(recPtrT.pointerDepth + 1u);
    recPtrT.pointerDepth            = recPtrT.isPointer() ? recPtrT.pointerDepth : nextDepth;
    std::unique_ptr<HIRExpr> recPtr = computeMemberReceiverPtr(ctx, tgt, recPtrT, lamSeq);
    if ((tgt.call->resolvedDecl != nullptr) && !tgt.call->resolvedDecl->ownerStruct.empty()) {
        compiler::parse::Type ownerPtrT {};
        ownerPtrT.base         = compiler::parse::BaseTypeKind::Struct;
        ownerPtrT.structName   = tgt.call->resolvedDecl->ownerStruct;
        ownerPtrT.pointerDepth = 1;
        recPtr                 = ctx.self->adjustStructPtrConversion(std::move(recPtr), recPtrT, ownerPtrT, false);
    }
    node.args.push_back(std::move(recPtr));
    node.callArgABIs.push_back(SysVParamABI {});
}

void attachNonMemberCallReceiver(ExprCtx& ctx, const compiler::parse::CallExpr* call,
    const compiler::parse::FunctionDecl* calleeDecl, HIRCallExpr& node, std::unique_ptr<HIRSeqExpr>& lamSeq)
{
    const auto* lamCallee = dynamic_cast<const compiler::parse::LambdaExpr*>(call->calleeExpr);
    if (lamCallee != nullptr) {
        const uint32_t lamSlot = ctx.self->declareLocal(
            "__lambda_call_" + std::to_string(ctx.func->localTypes.size()), lamCallee->richType);
        lamSeq           = std::make_unique<HIRSeqExpr>();
        lamSeq->type     = call->inferredType;
        lamSeq->richType = call->richType;
        lamSeq->stmts.push_back(exprVarDecl(lamSlot, lamCallee->richType));
        ctx.self->emitLambdaCaptures(lamCallee, lamSlot, lamSeq->stmts);
        node.args.push_back(exprAddrOfLocal(lamSlot));
        node.callArgABIs.push_back(SysVParamABI {});
        return;
    }
    const auto* refCallee = dynamic_cast<const compiler::parse::DeclRefExpr*>(call->calleeExpr);
    if (refCallee != nullptr) {
        if ((calleeDecl != nullptr) && calleeDecl->isMemberMethod) {
            node.args.push_back(ctx.self->lowerLValueAddr(refCallee));
            node.callArgABIs.push_back(SysVParamABI {});
        }
        return;
    }
    if ((call->calleeExpr == nullptr) || (calleeDecl == nullptr) || !calleeDecl->isMemberMethod) {
        return;
    }
    if (call->calleeExpr->isLValue) {
        node.args.push_back(ctx.self->lowerLValueAddr(call->calleeExpr));
        node.callArgABIs.push_back(SysVParamABI {});
        return;
    }
    if ((call->calleeExpr->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !call->calleeExpr->richType.isPointer()) {
        node.args.push_back(ctx.self->lowerExpr(call->calleeExpr));
        node.callArgABIs.push_back(SysVParamABI {});
        return;
    }
    compiler::parse::Type tmpT = call->calleeExpr->richType;
    tmpT.isReference           = false;
    const uint32_t tmpSlot     = declareExprTemp(ctx, "__functor_tmp_", tmpT);
    lamSeq                     = std::make_unique<HIRSeqExpr>();
    lamSeq->type               = call->inferredType;
    lamSeq->richType           = call->richType;
    lamSeq->stmts.push_back(exprVarDecl(tmpSlot, tmpT, ctx.self->lowerExpr(call->calleeExpr)));
    node.args.push_back(exprAddrOfLocal(tmpSlot));
    node.callArgABIs.push_back(SysVParamABI {});
}

std::string resolveDirectCallSymbol(
    const ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if (call->resolvedDecl != nullptr) {
        return ctx.abi->mangleItaniumSymbol(*call->resolvedDecl);
    }
    const std::unordered_map<std::string, std::string>::const_iterator symIt = ctx.symbols->find(targetName);
    return (symIt != ctx.symbols->end()) ? symIt->second : targetName;
}

struct DirectCallAggOut {
    std::unique_ptr<HIRSeqExpr> lamSeq;
    uint32_t aggRetSlot = 0u;
};

void setupDirectCallAggRet(ExprCtx& ctx, HIRCallExpr& node, const compiler::parse::Type& callRetT,
    std::unique_ptr<HIRExpr>& outerDest, DirectCallAggOut& out)
{
    if (node.callHasSret && (outerDest != nullptr)) {
        node.args.push_back(std::move(outerDest));
        node.callArgABIs.push_back(SysVParamABI {});
        *ctx.directStructConsumed = true;
        return;
    }
    compiler::parse::Type retObjT = callRetT;
    retObjT.isReference           = false;
    out.aggRetSlot                = declareExprTemp(ctx, "__call_ret_", retObjT);
    ctx.self->registerTempDestructorIfExtended(out.aggRetSlot, retObjT);
    out.lamSeq           = std::make_unique<HIRSeqExpr>();
    out.lamSeq->type     = compiler::parse::TypeKind::Int64;
    out.lamSeq->richType = callRetT;
    out.lamSeq->stmts.push_back(exprVarDecl(out.aggRetSlot, retObjT));
    if (node.callHasSret) {
        node.args.push_back(exprAddrOfLocal(out.aggRetSlot));
        node.callArgABIs.push_back(SysVParamABI {});
    } else {
        node.aggRetDest = exprAddrOfLocal(out.aggRetSlot);
    }
}

/**
 * @brief Pass the enclosing object for a qualified call to a base method.
 * @satisfies REQ-CPP23-12-01-L06
 */
void attachQualifiedReceiver(ExprCtx& ctx, const compiler::parse::FunctionDecl* method, HIRCallExpr& node)
{
    uint32_t slot = 0u;
    if ((method == nullptr) || !method->isMemberMethod || method->isStatic || !ctx.self->findLocal("this", slot)
        || (slot >= ctx.func->localRichTypes.size())) {
        return;
    }
    const compiler::parse::Type& source = ctx.func->localRichTypes[slot];
    compiler::parse::Type target {};
    target.base         = compiler::parse::BaseTypeKind::Struct;
    target.pointerDepth = 1u;
    target.structName   = method->ownerStruct;
    node.args.push_back(ctx.self->adjustStructPtrConversion(exprLocalRef(slot, source), source, target, false));
    node.callArgABIs.push_back(SysVParamABI {});
}

void attachDirectCallReceiver(ExprCtx& ctx, const compiler::parse::CallExpr* call,
    const compiler::parse::FunctionDecl* calleeDecl, HIRCallExpr& node, std::unique_ptr<HIRSeqExpr>& lamSeq)
{
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(call->calleeExpr);
    if (mem != nullptr) {
        MemberCallTarget tgt;
        tgt.call       = call;
        tgt.mem        = mem;
        tgt.calleeDecl = calleeDecl;
        attachMemberCallReceiver(ctx, tgt, node, lamSeq);
    } else if (dynamic_cast<const compiler::parse::QualifiedRefExpr*>(call->calleeExpr) != nullptr) {
        attachQualifiedReceiver(ctx, calleeDecl, node);
    } else {
        attachNonMemberCallReceiver(ctx, call, calleeDecl, node, lamSeq);
    }
}

std::unique_ptr<HIRExpr> lowerCallDirect(ExprCtx& ctx, const compiler::parse::CallExpr* call,
    const compiler::parse::FunctionDecl* calleeDecl, const std::string& targetName, std::unique_ptr<HIRExpr> outerDest)
{
    const bool useDeclRet = (call->richType.base == compiler::parse::BaseTypeKind::Auto) && (calleeDecl != nullptr)
        && (calleeDecl->returnRichType.base != compiler::parse::BaseTypeKind::Auto);
    const compiler::parse::Type& callRetT = useDeclRet ? calleeDecl->returnRichType : call->richType;
    std::unique_ptr<HIRCallExpr> node     = exprCall(resolveDirectCallSymbol(ctx, call, targetName), callRetT);
    const SysVAggregateABI retAggABI      = exprToAggABI(ctx.abi->classifySysVType(callRetT, ctx.tu));
    node->callReturnABI                   = retAggABI;
    node->callHasSret                     = retAggABI.isAggregate && retAggABI.isMemory;
    node->callIsVariadic                  = (calleeDecl != nullptr) && calleeDecl->isVariadic;
    DirectCallAggOut aggOut;
    if (retAggABI.isAggregate) {
        setupDirectCallAggRet(ctx, *node, callRetT, outerDest, aggOut);
    }
    attachDirectCallReceiver(ctx, call, calleeDecl, *node, aggOut.lamSeq);
    MethodCallArgsBuf argBuf;
    argBuf.args    = &node->args;
    argBuf.argABIs = &node->callArgABIs;
    const bool hasExplicitObj
        = (calleeDecl != nullptr) && !calleeDecl->params.empty() && calleeDecl->params[0].isExplicitObject;
    argBuf.paramOffset = hasExplicitObj ? 1u : 0u;
    appendMethodCallArgs(ctx, argBuf, call, calleeDecl);
    if (aggOut.lamSeq == nullptr) {
        return node;
    }
    if (retAggABI.isAggregate) {
        aggOut.lamSeq->stmts.push_back(exprStmt(std::move(node)));
        aggOut.lamSeq->result = exprAddrOfLocal(aggOut.aggRetSlot);
    } else {
        aggOut.lamSeq->result = std::move(node);
    }
    return std::move(aggOut.lamSeq);
}

std::unique_ptr<HIRExpr> tryLowerConstevalCall(const compiler::parse::CallExpr* call)
{
    if (call->hasConstevalValue) {
        std::unique_ptr<HIRIntConst> c = exprIntConst(call->constevalValue, call->richType);
        c->type                        = call->inferredType;
        return c;
    }
    if (call->hasConstevalFloat) {
        std::unique_ptr<HIRFloatConst> fc = std::make_unique<HIRFloatConst>();
        fc->type                          = call->inferredType;
        fc->richType                      = call->richType;
        fc->value                         = call->constevalFloat;
        fc->isFloat32                     = (call->richType.base == compiler::parse::BaseTypeKind::Float32);
        return fc;
    }
    return nullptr;
}

} // namespace

std::unique_ptr<HIRExpr> lowerExprCall(ExprCtx& ctx, const compiler::parse::CallExpr* call)
{
    std::unique_ptr<HIRExpr> outerDest = std::move(*ctx.directStructDest);
    std::unique_ptr<HIRExpr> ceRes     = tryLowerConstevalCall(call);
    if (ceRes != nullptr) {
        return ceRes;
    }
    const std::string& targetName       = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
    std::unique_ptr<HIRExpr> builtinRes = tryLowerCallAllBuiltins(ctx, call, targetName);
    if (builtinRes != nullptr) {
        return builtinRes;
    }
    if (targetName == "std::type_info::name") {
        std::unique_ptr<HIRExpr> tiName = lowerCallTypeInfoName(ctx, call);
        if (tiName != nullptr) {
            return tiName;
        }
    }
    std::unique_ptr<HIRExpr> vcall = tryLowerVirtualCall(ctx, call, targetName, outerDest);
    if (vcall != nullptr) {
        return vcall;
    }
    const compiler::parse::FunctionDecl* calleeDecl
        = (call->resolvedDecl != nullptr) ? call->resolvedDecl : findFunctionDecl(*ctx.tu, targetName);
    const bool isCtor = ((calleeDecl != nullptr) && calleeDecl->isConstructor)
        || targetName.starts_with("__ctor_default:") || targetName.starts_with("__ctor_copy:");
    if (isCtor) {
        return lowerCallCtor(ctx, call, calleeDecl, targetName, std::move(outerDest));
    }
    return lowerCallDirect(ctx, call, calleeDecl, targetName, std::move(outerDest));
}

namespace {

uint64_t overflowBitWidth(compiler::parse::BaseTypeKind bk)
{
    switch (bk) {
    case compiler::parse::BaseTypeKind::Int8:
    case compiler::parse::BaseTypeKind::UInt8:
    case compiler::parse::BaseTypeKind::Bool:
    case compiler::parse::BaseTypeKind::Char8:
        return 8u;
    case compiler::parse::BaseTypeKind::Int16:
    case compiler::parse::BaseTypeKind::UInt16:
    case compiler::parse::BaseTypeKind::Char16:
        return 16u;
    case compiler::parse::BaseTypeKind::Int32:
    case compiler::parse::BaseTypeKind::UInt32:
    case compiler::parse::BaseTypeKind::Char32:
        return 32u;
    default:
        return 64u;
    }
}

bool isSignedOverflowBase(compiler::parse::BaseTypeKind bk)
{
    return (bk == compiler::parse::BaseTypeKind::Int8) || (bk == compiler::parse::BaseTypeKind::Int16)
        || (bk == compiler::parse::BaseTypeKind::Int32) || (bk == compiler::parse::BaseTypeKind::Int64);
}

struct OverflowBuiltinInfo {
    uint64_t bits { 64u };
    uint64_t byteSz { 8u };
    uint64_t widthMask { ~0ULL };
    uint64_t signBit { 1ULL << 63u };
    bool isSigned { false };
    compiler::parse::Type elemT {};
};

struct OverflowSlots {
    uint32_t aSlot { 0u };
    uint32_t bSlot { 0u };
    uint32_t rSlot { 0u };
    OverflowBuiltinInfo info {};
};

OverflowBuiltinInfo resolveOverflowBuiltinInfo(const compiler::parse::Type& outPtrT)
{
    OverflowBuiltinInfo info;
    info.elemT                   = outPtrT;
    info.elemT.isReference       = false;
    info.elemT.isRvalueRef       = false;
    info.elemT.isConst           = outPtrT.isPointeeConst;
    info.elemT.isPointeeConst    = false;
    info.elemT.isPointeeVolatile = false;
    info.elemT.canonicalType     = compiler::parse::QualType {};
    if (info.elemT.pointerDepth > 0u) {
        info.elemT.pointerDepth = static_cast<uint8_t>(info.elemT.pointerDepth - 1u);
    }
    const compiler::parse::BaseTypeKind bk = info.elemT.base;
    info.bits                              = overflowBitWidth(bk);
    info.byteSz                            = info.bits / 8u;
    info.widthMask                         = (info.bits == 64u) ? ~0ULL : ((1ULL << info.bits) - 1ULL);
    info.signBit                           = 1ULL << (info.bits - 1u);
    info.isSigned                          = isSignedOverflowBase(bk);
    return info;
}

std::unique_ptr<HIRExpr> buildSignedMulOverflow(ExprCtx& ctx, HIRSeqExpr& seq, const OverflowSlots& sl)
{
    const compiler::parse::Type u64T  = exprU64Type();
    const compiler::parse::Type i64T  = exprI64Type();
    const compiler::parse::Type boolT = exprBoolType();
    const uint32_t ovfSlot            = declareExprTemp(ctx, "__ovf_f_", boolT);
    seq.stmts.push_back(exprVarDecl(ovfSlot, boolT, exprIntConst(0, boolT)));
    if (sl.info.bits < 64u) {
        const int64_t sb             = static_cast<int64_t>(sl.info.signBit);
        std::unique_ptr<HIRExpr> sa  = exprBinary(compiler::parse::BinaryOp::Sub,
             exprBinary(compiler::parse::BinaryOp::BitXor, exprLocalRef(sl.aSlot, u64T), exprIntConst(sb, u64T), u64T),
             exprIntConst(sb, u64T), i64T);
        std::unique_ptr<HIRExpr> sbE = exprBinary(compiler::parse::BinaryOp::Sub,
            exprBinary(compiler::parse::BinaryOp::BitXor, exprLocalRef(sl.bSlot, u64T), exprIntConst(sb, u64T), u64T),
            exprIntConst(sb, u64T), i64T);
        const uint32_t pSlot         = declareExprTemp(ctx, "__ovf_p_", i64T);
        seq.stmts.push_back(
            exprVarDecl(pSlot, i64T, exprBinary(compiler::parse::BinaryOp::Mul, std::move(sa), std::move(sbE), i64T)));
        std::unique_ptr<HIRExpr> lo
            = exprBinary(compiler::parse::BinaryOp::Lt, exprLocalRef(pSlot, i64T), exprIntConst(-sb, i64T), boolT);
        std::unique_ptr<HIRExpr> hi
            = exprBinary(compiler::parse::BinaryOp::Gt, exprLocalRef(pSlot, i64T), exprIntConst(sb - 1, i64T), boolT);
        seq.stmts.push_back(exprStmt(exprAssignLocal(
            ovfSlot, exprBinary(compiler::parse::BinaryOp::BitOr, std::move(lo), std::move(hi), boolT), boolT)));
        return exprLocalRef(ovfSlot, boolT);
    }
    const int64_t minI64            = static_cast<int64_t>(1ULL << 63u);
    std::unique_ptr<HIRIfStmt> ifNz = std::make_unique<HIRIfStmt>();
    ifNz->condition
        = exprBinary(compiler::parse::BinaryOp::Ne, exprLocalRef(sl.aSlot, i64T), exprIntConst(0, i64T), boolT);
    std::unique_ptr<HIRIfStmt> ifNeg1 = std::make_unique<HIRIfStmt>();
    ifNeg1->condition
        = exprBinary(compiler::parse::BinaryOp::Eq, exprLocalRef(sl.aSlot, i64T), exprIntConst(-1, i64T), boolT);
    ifNeg1->thenStmts.push_back(exprStmt(exprAssignLocal(ovfSlot,
        exprBinary(compiler::parse::BinaryOp::Eq, exprLocalRef(sl.bSlot, i64T), exprIntConst(minI64, i64T), boolT),
        boolT)));
    ifNeg1->elseStmts.push_back(exprStmt(exprAssignLocal(ovfSlot,
        exprBinary(compiler::parse::BinaryOp::Ne,
            exprBinary(
                compiler::parse::BinaryOp::Div, exprLocalRef(sl.rSlot, i64T), exprLocalRef(sl.aSlot, i64T), i64T),
            exprLocalRef(sl.bSlot, i64T), boolT),
        boolT)));
    ifNz->thenStmts.push_back(std::move(ifNeg1));
    seq.stmts.push_back(std::move(ifNz));
    return exprLocalRef(ovfSlot, boolT);
}

std::unique_ptr<HIRExpr> buildOverflowFlag(
    ExprCtx& ctx, HIRSeqExpr& seq, const std::string& targetName, const OverflowSlots& sl)
{
    const compiler::parse::Type u64T  = exprU64Type();
    const compiler::parse::Type boolT = exprBoolType();
    const int64_t signBitI            = static_cast<int64_t>(sl.info.signBit);
    const bool isAdd                  = (targetName == "__builtin_add_overflow");
    const bool isSub                  = (targetName == "__builtin_sub_overflow");
    if (isAdd || isSub) {
        if (!sl.info.isSigned) {
            return isAdd ? exprBinary(compiler::parse::BinaryOp::Lt, exprLocalRef(sl.rSlot, u64T),
                               exprLocalRef(sl.aSlot, u64T), boolT)
                         : exprBinary(compiler::parse::BinaryOp::Lt, exprLocalRef(sl.aSlot, u64T),
                               exprLocalRef(sl.bSlot, u64T), boolT);
        }
        std::unique_ptr<HIRExpr> x1 = exprBinary(compiler::parse::BinaryOp::BitXor, exprLocalRef(sl.aSlot, u64T),
            exprLocalRef(isAdd ? sl.rSlot : sl.bSlot, u64T), u64T);
        std::unique_ptr<HIRExpr> x2 = exprBinary(compiler::parse::BinaryOp::BitXor,
            exprLocalRef(isAdd ? sl.bSlot : sl.aSlot, u64T), exprLocalRef(sl.rSlot, u64T), u64T);
        std::unique_ptr<HIRExpr> sb = exprBinary(compiler::parse::BinaryOp::BitAnd,
            exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(x1), std::move(x2), u64T),
            exprIntConst(signBitI, u64T), u64T);
        return exprBinary(compiler::parse::BinaryOp::Ne, std::move(sb), exprIntConst(0, u64T), boolT);
    }
    if (sl.info.isSigned) {
        return buildSignedMulOverflow(ctx, seq, sl);
    }
    const uint32_t ovfSlot = declareExprTemp(ctx, "__ovf_f_", boolT);
    seq.stmts.push_back(exprVarDecl(ovfSlot, boolT, exprIntConst(0, boolT)));
    std::unique_ptr<HIRIfStmt> ifNz = std::make_unique<HIRIfStmt>();
    ifNz->condition
        = exprBinary(compiler::parse::BinaryOp::Ne, exprLocalRef(sl.bSlot, u64T), exprIntConst(0, u64T), boolT);
    ifNz->thenStmts.push_back(exprStmt(exprAssignLocal(ovfSlot,
        exprBinary(compiler::parse::BinaryOp::Ne,
            exprBinary(
                compiler::parse::BinaryOp::Div, exprLocalRef(sl.rSlot, u64T), exprLocalRef(sl.bSlot, u64T), u64T),
            exprLocalRef(sl.aSlot, u64T), boolT),
        boolT)));
    seq.stmts.push_back(std::move(ifNz));
    return exprLocalRef(ovfSlot, boolT);
}

} // namespace

std::unique_ptr<HIRExpr> lowerCallOverflowBuiltin(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    OverflowSlots sl;
    sl.info                          = resolveOverflowBuiltinInfo(call->args[2]->richType);
    const compiler::parse::Type u64T = exprU64Type();
    const compiler::parse::Type ptrT = call->args[2]->richType;
    sl.aSlot                         = declareExprTemp(ctx, "__ovf_a_", u64T);
    sl.bSlot                         = declareExprTemp(ctx, "__ovf_b_", u64T);
    const uint32_t pSlot             = declareExprTemp(ctx, "__ovf_out_", ptrT);
    sl.rSlot                         = declareExprTemp(ctx, "__ovf_r_", u64T);
    const int64_t maskI              = static_cast<int64_t>(sl.info.widthMask);
    std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
    seq->type                        = compiler::parse::TypeKind::Bool;
    seq->richType                    = exprBoolType();
    seq->stmts.push_back(exprVarDecl(sl.aSlot, u64T,
        exprBinary(compiler::parse::BinaryOp::BitAnd,
            ctx.self->wrapImplicitCast(ctx.self->lowerExpr(call->args[0]), u64T), exprIntConst(maskI, u64T), u64T)));
    seq->stmts.push_back(exprVarDecl(sl.bSlot, u64T,
        exprBinary(compiler::parse::BinaryOp::BitAnd,
            ctx.self->wrapImplicitCast(ctx.self->lowerExpr(call->args[1]), u64T), exprIntConst(maskI, u64T), u64T)));
    seq->stmts.push_back(exprVarDecl(pSlot, ptrT, ctx.self->lowerExpr(call->args[2])));
    const compiler::parse::BinaryOp op = (targetName == "__builtin_add_overflow")
        ? compiler::parse::BinaryOp::Add
        : ((targetName == "__builtin_sub_overflow") ? compiler::parse::BinaryOp::Sub : compiler::parse::BinaryOp::Mul);
    std::unique_ptr<HIRExpr> rawRes = exprBinary(op, exprLocalRef(sl.aSlot, u64T), exprLocalRef(sl.bSlot, u64T), u64T);
    seq->stmts.push_back(exprVarDecl(sl.rSlot, u64T,
        exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(rawRes), exprIntConst(maskI, u64T), u64T)));
    seq->stmts.push_back(exprStmt(
        exprStoreMem(exprLocalRef(pSlot, ptrT), ctx.self->wrapImplicitCast(exprLocalRef(sl.rSlot, u64T), sl.info.elemT),
            sl.info.elemT, static_cast<uint8_t>(sl.info.byteSz))));
    seq->result = buildOverflowFlag(ctx, *seq, targetName, sl);
    return seq;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
