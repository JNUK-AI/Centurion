/**
 * @file HIRStmt.cpp
 * @brief Range-for lowering and LoweringState statement/exception entry points.
 */
#include "HIRStmtInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

const compiler::parse::FunctionDecl* findCopyCtor(const compiler::parse::StructDecl* sd)
{
    if (sd == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::FunctionDecl* m : sd->methods) {
        if ((m != nullptr) && m->isConstructor && !m->isDeleted && (m->params.size() == 1u)) {
            const compiler::parse::Type& cp0 = m->params[0].richType;
            if ((cp0.base == compiler::parse::BaseTypeKind::Struct) && !cp0.isPointer()
                && (cp0.structName == sd->qualifiedName) && cp0.isReference && !cp0.isRvalueRef) {
                return m;
            }
        }
    }
    return nullptr;
}

struct RangeCallCtx {
    const compiler::parse::RangeForStmt* rf { nullptr };
    const compiler::parse::FunctionDecl* freeDecl { nullptr };
    uint32_t rangePtrSlot { 0u };
};

void appendRangeArgForBeginEnd(
    StmtCtx& ctx, const RangeCallCtx& rctx, HIRCallExpr& call, std::vector<std::unique_ptr<HIRStmt>>& outerStmts)
{
    const compiler::parse::RangeForStmt* rf       = rctx.rf;
    const compiler::parse::FunctionDecl* freeDecl = rctx.freeDecl;
    const compiler::parse::Type rangePtrT         = makeStmtU64Type();
    if (!rf->beginEndAreFree || (freeDecl == nullptr) || freeDecl->params.empty()
        || freeDecl->params[0].richType.isReference || freeDecl->params[0].richType.isPointer()
        || (freeDecl->params[0].richType.base != compiler::parse::BaseTypeKind::Struct)) {
        call.args.push_back(makeLocalRef(rctx.rangePtrSlot, rangePtrT));
        call.callArgABIs.push_back(SysVParamABI {});
        return;
    }
    const compiler::parse::Type& p0 = freeDecl->params[0].richType;
    const SysVParamABI argAbi       = ctx.abi->classifySysVType(p0, ctx.tu);
    if (!argAbi.isAggregate || !argAbi.isNonTrivialForCalls) {
        call.args.push_back(makeLocalRef(rctx.rangePtrSlot, rangePtrT));
        call.callArgABIs.push_back(argAbi);
        return;
    }
    const uint32_t tmpSlot = ctx.self->declareLocal("__rf_arg_" + std::to_string(ctx.func->localTypes.size()), p0);
    outerStmts.push_back(makeVarDecl(tmpSlot, p0));
    const compiler::parse::StructDecl* p0Sd       = findStructDecl(*ctx.tu, p0.structName);
    const compiler::parse::FunctionDecl* copyCtor = findCopyCtor(p0Sd);
    if (copyCtor != nullptr) {
        std::unique_ptr<HIRCallExpr> cc
            = makeCall(ctx.abi->mangleCtorSymbol(*copyCtor, CtorDtorVariant::Complete), makeVoidType());
        cc->args.push_back(makeAddrOfLocal(tmpSlot));
        cc->args.push_back(makeLocalRef(rctx.rangePtrSlot, rangePtrT));
        cc->callArgABIs.push_back(SysVParamABI {});
        cc->callArgABIs.push_back(SysVParamABI {});
        outerStmts.push_back(makeStmtExprStmt(std::move(cc)));
    } else {
        ctx.self->emitCopyBytes(
            makeAddrOfLocal(tmpSlot), makeLocalRef(rctx.rangePtrSlot, rangePtrT), ctx.self->sizeOfType(p0), outerStmts);
    }
    trackStructDestructor(ctx, tmpSlot, p0, false);
    call.args.push_back(makeAddrOfLocal(tmpSlot));
    call.callArgABIs.push_back(SysVParamABI {});
}

struct RangeIterInitSpec {
    uint32_t dstSlot { 0u };
    uint32_t rangePtrSlot { 0u };
    std::string calleeKey;
    const compiler::parse::FunctionDecl* freeDecl { nullptr };
};

void emitRangeIterInit(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf, const RangeIterInitSpec& spec,
    std::vector<std::unique_ptr<HIRStmt>>& outerStmts)
{
    const compiler::parse::Type iterT = rf->iteratorType;
    const SysVAggregateABI iterRetABI = toAggABI(ctx.abi->classifySysVType(iterT, ctx.tu));
    const bool iterSret               = iterRetABI.isAggregate && iterRetABI.isMemory;
    outerStmts.push_back(makeVarDecl(spec.dstSlot, iterT));
    const std::string sym             = (rf->beginEndAreFree && (spec.freeDecl != nullptr))
                    ? ctx.abi->mangleItaniumSymbol(*spec.freeDecl)
                    : lookupSymbolWithBase(*ctx.symbols, spec.calleeKey);
    std::unique_ptr<HIRCallExpr> call = makeCall(sym, iterT);
    call->type                        = compiler::parse::TypeKind::Int64;
    call->callReturnABI               = iterRetABI;
    call->callHasSret                 = iterSret;
    if (iterSret) {
        call->args.push_back(makeAddrOfLocal(spec.dstSlot));
        call->callArgABIs.push_back(SysVParamABI {});
    } else if (iterRetABI.isAggregate) {
        call->aggRetDest = makeAddrOfLocal(spec.dstSlot);
    } else {
        // Scalar iterator returned in register.
    }
    const RangeCallCtx rctx { rf, spec.freeDecl, spec.rangePtrSlot };
    appendRangeArgForBeginEnd(ctx, rctx, *call, outerStmts);
    outerStmts.push_back(makeStmtExprStmt(std::move(call)));
    trackStructDestructor(ctx, spec.dstSlot, iterT, false);
}

const compiler::parse::FunctionDecl* findRangeConvOp(
    const compiler::parse::StructDecl* elemSd, const compiler::parse::Type& varType)
{
    const compiler::parse::FunctionDecl* fallback = nullptr;
    if (elemSd == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::FunctionDecl* m : elemSd->methods) {
        if ((m == nullptr) || !m->params.empty() || (m->name.rfind("operator ", 0) != 0)) {
            continue;
        }
        if ((m->returnRichType.base == varType.base) && (m->returnRichType.pointerDepth == varType.pointerDepth)) {
            return m;
        }
        if ((fallback == nullptr) && (m->returnRichType.isArithmetic() || m->returnRichType.isPointer())) {
            fallback = m;
        }
    }
    return fallback;
}

void emitRangeForClassBindings(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf,
    std::unique_ptr<HIRCallExpr> derefCall, std::vector<std::unique_ptr<HIRStmt>>& body)
{
    compiler::parse::Type elemT = rf->elemType;
    elemT.isReference           = false;
    elemT.isRvalueRef           = false;
    const compiler::parse::StructDecl* sd
        = ((elemT.base == compiler::parse::BaseTypeKind::Struct) && !elemT.isPointer())
        ? findStructDecl(*ctx.tu, elemT.structName)
        : nullptr;
    const compiler::parse::Type ptrT = makeStmtU64Type();
    const uint32_t ptrSlot = ctx.self->declareLocal("__rf_sb_ptr_" + std::to_string(ctx.func->localTypes.size()), ptrT);
    if (rf->elemType.isReference) {
        body.push_back(makeVarDecl(ptrSlot, ptrT, std::move(derefCall)));
    } else {
        const uint32_t tmpSlot
            = ctx.self->declareLocal("__rf_sb_tmp_" + std::to_string(ctx.func->localTypes.size()), elemT);
        body.push_back(makeVarDecl(tmpSlot, elemT, std::move(derefCall)));
        body.push_back(makeVarDecl(ptrSlot, ptrT, makeAddrOfLocal(tmpSlot)));
    }
    const bool isRefBind = rf->isRef || rf->varType.isReference;
    for (size_t idx = 0u; idx < rf->bindingNames.size(); ++idx) {
        compiler::parse::Type fType = elemT;
        uint64_t offBytes           = 0u;
        if ((sd != nullptr) && (idx < sd->fields.size())) {
            fType    = sd->fields[idx].type;
            offBytes = sd->fields[idx].offsetBytes;
        }
        const BindingEmitSpec spec { rf->bindingNames[idx], fType, rf->varType, ptrT, ptrSlot, offBytes, isRefBind,
            true };
        emitSingleBinding(ctx, spec, body);
    }
}

void emitRangeForClassStructConv(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf, uint32_t varSlot,
    std::unique_ptr<HIRCallExpr> derefCall, std::vector<std::unique_ptr<HIRStmt>>& body)
{
    std::unique_ptr<HIRExpr> srcAddr          = rf->elemType.isReference
                 ? std::unique_ptr<HIRExpr>(std::move(derefCall))
                 : ctx.self->wrapCallAggregateReturn(std::move(derefCall), rf->elemType);
    const compiler::parse::StructDecl* elemSd = findStructDecl(*ctx.tu, rf->elemType.structName);
    const compiler::parse::FunctionDecl* convDecl
        = (rf->elemConvDecl != nullptr) ? rf->elemConvDecl : findRangeConvOp(elemSd, rf->varType);
    if (convDecl != nullptr) {
        std::unique_ptr<HIRCallExpr> convCall
            = makeCall(ctx.abi->mangleItaniumSymbol(*convDecl), convDecl->returnRichType);
        convCall->args.push_back(std::move(srcAddr));
        convCall->callArgABIs.push_back(SysVParamABI {});
        body.push_back(makeVarDecl(varSlot, rf->varType, ctx.self->wrapImplicitCast(std::move(convCall), rf->varType)));
    } else {
        body.push_back(makeVarDecl(varSlot, rf->varType, ctx.self->wrapImplicitCast(std::move(srcAddr), rf->varType)));
    }
}

void emitRangeForClassVar(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf, std::unique_ptr<HIRCallExpr> derefCall,
    std::vector<std::unique_ptr<HIRStmt>>& body)
{
    if (!rf->bindingNames.empty()) {
        emitRangeForClassBindings(ctx, rf, std::move(derefCall), body);
        return;
    }
    const uint32_t varSlot = ctx.self->declareLocal(rf->varName, rf->varType);
    if (rf->isRef || rf->varType.isReference) {
        body.push_back(makeVarDecl(varSlot, rf->varType, std::move(derefCall)));
    } else if ((rf->varType.base == compiler::parse::BaseTypeKind::Struct) && !rf->varType.isPointer()) {
        body.push_back(makeVarDecl(varSlot, rf->varType));
        std::unique_ptr<HIRExpr> srcAddr         = rf->elemType.isReference
                    ? std::unique_ptr<HIRExpr>(std::move(derefCall))
                    : ctx.self->wrapCallAggregateReturn(std::move(derefCall), rf->elemType);
        const compiler::parse::StructDecl* varSd = findStructDecl(*ctx.tu, rf->varType.structName);
        if ((varSd != nullptr) && ctx.abi->isNonTrivialForCalls(varSd, ctx.tu)) {
            ctx.self->emitStructCopyOrMove(
                varSd, makeAddrOfLocal(varSlot), std::move(srcAddr), !rf->elemType.isReference, body);
        } else {
            ctx.self->emitCopyBytes(
                makeAddrOfLocal(varSlot), std::move(srcAddr), ctx.self->sizeOfType(rf->varType), body);
        }
        trackStructDestructor(ctx, varSlot, rf->varType, false);
    } else if ((rf->elemType.base == compiler::parse::BaseTypeKind::Struct) && !rf->elemType.isPointer()) {
        emitRangeForClassStructConv(ctx, rf, varSlot, std::move(derefCall), body);
    } else if (rf->elemType.isReference) {
        compiler::parse::Type valT = rf->elemType;
        valT.isReference           = false;
        const uint8_t ldSz         = static_cast<uint8_t>(std::min<uint64_t>(8u, ctx.self->sizeOfType(rf->elemType)));

        std::unique_ptr<HIRLoadMemExpr> ld = makeLoadMem(std::move(derefCall), valT, ldSz, rf->elemType.isSigned());
        body.push_back(makeVarDecl(varSlot, rf->varType, ctx.self->wrapImplicitCast(std::move(ld), rf->varType)));
    } else {
        body.push_back(
            makeVarDecl(varSlot, rf->varType, ctx.self->wrapImplicitCast(std::move(derefCall), rf->varType)));
    }
}

void buildRangeIterCondAndInc(
    StmtCtx& ctx, const compiler::parse::RangeForStmt* rf, uint32_t itSlot, uint32_t endSlot, HIRForStmt& fs)
{
    std::unique_ptr<HIRCallExpr> neCall
        = makeCall(lookupSymbolWithBase(*ctx.symbols, rf->iterNeCallee), makeBoolType());
    neCall->args.push_back(makeAddrOfLocal(itSlot));
    neCall->args.push_back(makeAddrOfLocal(endSlot));
    neCall->callArgABIs.push_back(SysVParamABI {});
    neCall->callArgABIs.push_back(SysVParamABI {});
    if (rf->iterNeNegated) {
        std::unique_ptr<HIRUnaryExpr> neg = std::make_unique<HIRUnaryExpr>();
        neg->type                         = compiler::parse::TypeKind::Bool;
        neg->richType                     = makeBoolType();
        neg->op                           = compiler::parse::UnaryOp::LogicalNot;
        neg->operand                      = std::move(neCall);
        fs.condition                      = std::move(neg);
    } else {
        fs.condition = std::move(neCall);
    }
    const std::string incSym             = (rf->iterIncDecl != nullptr) ? ctx.abi->mangleItaniumSymbol(*rf->iterIncDecl)
                                                                        : lookupSymbolWithBase(*ctx.symbols, rf->iterIncCallee);
    std::unique_ptr<HIRCallExpr> incCall = makeCall(incSym, makeStmtU64Type());
    incCall->args.push_back(makeAddrOfLocal(itSlot));
    incCall->callArgABIs.push_back(SysVParamABI {});
    fs.increment = std::move(incCall);
}

void lowerRangeForClassIterator(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf, HIRBlockStmt& outer)
{
    const bool savedExtend           = *ctx.extendRangeForTemps;
    *ctx.extendRangeForTemps         = true;
    const compiler::parse::Type ptrT = makeStmtU64Type();
    const uint32_t rangePtrSlot
        = ctx.self->declareLocal("__rf_ref_" + std::to_string(ctx.func->localTypes.size()), ptrT);
    std::unique_ptr<HIRExpr> rangeInit
        = rf->rangeExpr->isLValue ? ctx.self->lowerLValueAddr(rf->rangeExpr) : ctx.self->lowerStructAddr(rf->rangeExpr);
    outer.stmts.push_back(makeVarDecl(rangePtrSlot, ptrT, std::move(rangeInit)));
    *ctx.extendRangeForTemps = savedExtend;

    const uint32_t itSlot
        = ctx.self->declareLocal("__rf_it_" + std::to_string(ctx.func->localTypes.size()), rf->iteratorType);
    const uint32_t endSlot
        = ctx.self->declareLocal("__rf_end_" + std::to_string(ctx.func->localTypes.size()), rf->iteratorType);
    emitRangeIterInit(ctx, rf, RangeIterInitSpec { itSlot, rangePtrSlot, rf->beginCallee, rf->beginDecl }, outer.stmts);
    emitRangeIterInit(ctx, rf, RangeIterInitSpec { endSlot, rangePtrSlot, rf->endCallee, rf->endDecl }, outer.stmts);

    std::unique_ptr<HIRForStmt> fs = std::make_unique<HIRForStmt>();
    buildRangeIterCondAndInc(ctx, rf, itSlot, endSlot, *fs);
    std::unique_ptr<HIRCallExpr> derefCall
        = makeCall(lookupSymbolWithBase(*ctx.symbols, rf->iterDerefCallee), rf->elemType);
    if (rf->elemType.isReference) {
        derefCall->type = compiler::parse::TypeKind::Int64;
    }
    derefCall->args.push_back(makeAddrOfLocal(itSlot));
    derefCall->callArgABIs.push_back(SysVParamABI {});
    ctx.loopScopeBase->push_back(ctx.dtorScopes->size());
    ctx.scopes->emplace_back();
    ctx.self->pushDtorScope();
    emitRangeForClassVar(ctx, rf, std::move(derefCall), fs->body);
    ctx.self->lowerBranchInto(rf->body, fs->body);
    ctx.self->popAndDestroyScope(fs->body);
    ctx.scopes->pop_back();
    ctx.loopScopeBase->pop_back();
    outer.stmts.push_back(std::move(fs));
}

struct RangePtrBoundsSpec {
    compiler::parse::Type ptrT;
    uint32_t beginSlot { 0u };
    uint64_t elemSz { 1u };
};

std::pair<std::unique_ptr<HIRExpr>, std::unique_ptr<HIRExpr>> buildRangePtrBounds(StmtCtx& ctx,
    const compiler::parse::RangeForStmt* rf, const RangePtrBoundsSpec& spec,
    std::vector<std::unique_ptr<HIRStmt>>& outerStmts)
{
    const bool savedExtend   = *ctx.extendRangeForTemps;
    *ctx.extendRangeForTemps = true;
    if (rf->rangeExpr->richType.isArray()) {
        const uint32_t baseSlot
            = ctx.self->declareLocal("__rf_base_" + std::to_string(ctx.func->localTypes.size()), spec.ptrT);
        outerStmts.push_back(makeVarDecl(baseSlot, spec.ptrT, ctx.self->lowerLValueAddr(rf->rangeExpr)));
        *ctx.extendRangeForTemps  = savedExtend;
        const uint64_t totalBytes = rf->rangeExpr->richType.arrayLength * spec.elemSz;
        return { makeLocalRef(baseSlot, spec.ptrT),
            makePtrPlusOffset(makeLocalRef(baseSlot, spec.ptrT), totalBytes, spec.ptrT) };
    }
    const compiler::parse::Type rangePtrT = makeStmtU64Type();
    const uint32_t rangePtrSlot
        = ctx.self->declareLocal("__rf_ref_" + std::to_string(ctx.func->localTypes.size()), rangePtrT);
    std::unique_ptr<HIRExpr> rangeInit
        = rf->rangeExpr->isLValue ? ctx.self->lowerLValueAddr(rf->rangeExpr) : ctx.self->lowerStructAddr(rf->rangeExpr);
    outerStmts.push_back(makeVarDecl(rangePtrSlot, rangePtrT, std::move(rangeInit)));
    *ctx.extendRangeForTemps = savedExtend;
    if (rf->hasBeginEnd) {
        std::unique_ptr<HIRCallExpr> c1 = makeCall(lookupSymbolWithBase(*ctx.symbols, rf->beginCallee), spec.ptrT);
        c1->args.push_back(makeLocalRef(rangePtrSlot, rangePtrT));
        std::unique_ptr<HIRCallExpr> c2 = makeCall(lookupSymbolWithBase(*ctx.symbols, rf->endCallee), spec.ptrT);
        c2->args.push_back(makeLocalRef(rangePtrSlot, rangePtrT));
        return { std::move(c1), std::move(c2) };
    }
    std::unique_ptr<HIRCallExpr> cData = makeCall(lookupSymbolWithBase(*ctx.symbols, rf->dataCallee), spec.ptrT);
    cData->args.push_back(makeLocalRef(rangePtrSlot, rangePtrT));
    std::unique_ptr<HIRCallExpr> cSize = makeCall(lookupSymbolWithBase(*ctx.symbols, rf->sizeCallee), rangePtrT);
    cSize->args.push_back(makeLocalRef(rangePtrSlot, rangePtrT));
    std::unique_ptr<HIRExpr> bytesMul = makeBinary(
        compiler::parse::BinaryOp::Mul, std::move(cSize), makeI64Const(static_cast<int64_t>(spec.elemSz)), rangePtrT);
    std::unique_ptr<HIRExpr> endExpr = makeBinary(
        compiler::parse::BinaryOp::Add, makeLocalRef(spec.beginSlot, spec.ptrT), std::move(bytesMul), spec.ptrT);
    return { std::move(cData), std::move(endExpr) };
}

void emitRangeForPtrBindings(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf, const RangePtrBoundsSpec& spec,
    std::vector<std::unique_ptr<HIRStmt>>& body)
{
    const compiler::parse::StructDecl* sd
        = ((rf->elemType.base == compiler::parse::BaseTypeKind::Struct) && !rf->elemType.isPointer())
        ? findStructDecl(*ctx.tu, rf->elemType.structName)
        : nullptr;
    const bool isRefBind = rf->isRef || rf->varType.isReference;
    for (size_t idx = 0u; idx < rf->bindingNames.size(); ++idx) {
        compiler::parse::Type bType = rf->elemType;
        uint64_t offBytes           = 0u;
        if ((sd != nullptr) && (idx < sd->fields.size())) {
            bType    = sd->fields[idx].type;
            offBytes = sd->fields[idx].offsetBytes;
        }
        const BindingEmitSpec bSpec { rf->bindingNames[idx], bType, rf->varType, spec.ptrT, spec.beginSlot, offBytes,
            isRefBind, true };
        emitSingleBinding(ctx, bSpec, body);
    }
}

void emitRangeForPtrVar(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf, const RangePtrBoundsSpec& spec,
    std::vector<std::unique_ptr<HIRStmt>>& body)
{
    if (!rf->bindingNames.empty()) {
        emitRangeForPtrBindings(ctx, rf, spec, body);
        return;
    }
    const uint32_t varSlot = ctx.self->declareLocal(rf->varName, rf->varType);
    if (rf->isRef || rf->varType.isReference) {
        body.push_back(makeVarDecl(varSlot, rf->varType, makeLocalRef(spec.beginSlot, spec.ptrT)));
    } else if ((rf->varType.base == compiler::parse::BaseTypeKind::Struct) && !rf->varType.isPointer()) {
        body.push_back(makeVarDecl(varSlot, rf->varType));
        const compiler::parse::StructDecl* varSd = findStructDecl(*ctx.tu, rf->varType.structName);
        if ((varSd != nullptr) && ctx.abi->isNonTrivialForCalls(varSd, ctx.tu)) {
            ctx.self->emitStructCopyOrMove(
                varSd, makeAddrOfLocal(varSlot), makeLocalRef(spec.beginSlot, spec.ptrT), false, body);
        } else {
            ctx.self->emitCopyBytes(makeAddrOfLocal(varSlot), makeLocalRef(spec.beginSlot, spec.ptrT),
                ctx.self->sizeOfType(rf->varType), body);
        }
        trackStructDestructor(ctx, varSlot, rf->varType, false);
    } else {
        const uint8_t ldSz = static_cast<uint8_t>((spec.elemSz > 8u) ? 8u : spec.elemSz);
        std::unique_ptr<HIRLoadMemExpr> ld
            = makeLoadMem(makeLocalRef(spec.beginSlot, spec.ptrT), rf->elemType, ldSz, rf->elemType.isSigned());
        body.push_back(makeVarDecl(varSlot, rf->varType, ctx.self->wrapImplicitCast(std::move(ld), rf->varType)));
    }
}

} // namespace

std::unique_ptr<HIRStmt> lowerRangeForStmtNode(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf)
{
    std::unique_ptr<HIRBlockStmt> outer = makeEmptyBlock();
    ctx.scopes->emplace_back();
    ctx.self->pushDtorScope();
    if (rf->init != nullptr) {
        outer->stmts.push_back(ctx.self->lowerStmt(rf->init));
    }
    if (rf->hasClassIterator) {
        lowerRangeForClassIterator(ctx, rf, *outer);
        ctx.self->popAndDestroyScope(outer->stmts);
        ctx.scopes->pop_back();
        return outer;
    }
    compiler::parse::Type ptrT = rf->elemType;
    ptrT.isReference           = false;
    ptrT.isConst               = false;
    ++ptrT.pointerDepth;
    const uint64_t elemSz    = ctx.self->sizeOfType(rf->elemType);
    const uint32_t beginSlot = ctx.self->declareLocal("__rf_cur_" + std::to_string(ctx.func->localTypes.size()), ptrT);
    const uint32_t endSlot   = ctx.self->declareLocal("__rf_end_" + std::to_string(ctx.func->localTypes.size()), ptrT);
    const RangePtrBoundsSpec spec { ptrT, beginSlot, elemSz };
    std::pair<std::unique_ptr<HIRExpr>, std::unique_ptr<HIRExpr>> bounds
        = buildRangePtrBounds(ctx, rf, spec, outer->stmts);
    outer->stmts.push_back(makeVarDecl(beginSlot, ptrT, std::move(bounds.first)));
    outer->stmts.push_back(makeVarDecl(endSlot, ptrT, std::move(bounds.second)));

    std::unique_ptr<HIRForStmt> fs = std::make_unique<HIRForStmt>();
    fs->condition                  = makeBinary(
        compiler::parse::BinaryOp::Ne, makeLocalRef(beginSlot, ptrT), makeLocalRef(endSlot, ptrT), makeBoolType());
    fs->increment = makeAssignLocal(beginSlot, makePtrPlusOffset(makeLocalRef(beginSlot, ptrT), elemSz, ptrT), ptrT);
    ctx.loopScopeBase->push_back(ctx.dtorScopes->size());
    ctx.scopes->emplace_back();
    ctx.self->pushDtorScope();
    emitRangeForPtrVar(ctx, rf, spec, fs->body);
    ctx.self->lowerBranchInto(rf->body, fs->body);
    ctx.self->popAndDestroyScope(fs->body);
    ctx.scopes->pop_back();
    ctx.loopScopeBase->pop_back();
    outer->stmts.push_back(std::move(fs));
    ctx.self->popAndDestroyScope(outer->stmts);
    ctx.scopes->pop_back();
    return outer;
}

std::unique_ptr<HIRStmt> LoweringState::lowerStmt(const compiler::parse::Stmt* stmt)
{
    if ((dynamic_cast<const compiler::parse::StaticAssertDecl*>(stmt) != nullptr)
        || (dynamic_cast<const compiler::parse::AssumeStmt*>(stmt) != nullptr)
        || (dynamic_cast<const compiler::parse::UsingDecl*>(stmt) != nullptr)) {
        return makeEmptyBlock();
    }
    const auto* block = dynamic_cast<const compiler::parse::CompoundStmt*>(stmt);
    if (block != nullptr) {
        std::unique_ptr<HIRBlockStmt> node = makeEmptyBlock();
        if (block->isTransparentScope) {
            lowerStmtListWithCleanup(block->statements, 0u, node->stmts);
        } else {
            scopes_.emplace_back();
            pushDtorScope();
            lowerStmtListWithCleanup(block->statements, 0u, node->stmts);
            popAndDestroyScope(node->stmts);
            scopes_.pop_back();
        }
        return node;
    }
    StmtCtx ctx;
    ctx.self                 = this;
    ctx.tu                   = &tu_;
    ctx.module               = &module_;
    ctx.symbols              = &symbols_;
    ctx.func                 = &func_;
    ctx.abi                  = &abi_;
    ctx.scopes               = &scopes_;
    ctx.asmRegBindings       = &asmRegBindings_;
    ctx.loopScopeBase        = &loopScopeBase_;
    ctx.currentDtorStruct    = currentDtorStruct_;
    ctx.isConstevalFunc      = isConstevalFunc_;
    ctx.activeFuncDecl       = activeFuncDecl_;
    ctx.sretLocalSlot        = sretLocalSlot_;
    ctx.hasSretLocal         = hasSretLocal_;
    ctx.directStructDest     = &directStructDest_;
    ctx.directStructConsumed = &directStructConsumed_;
    ctx.staticLocalSymbols   = &staticLocalSymbols_;
    ctx.staticLocalDisambig  = &staticLocalDisambig_;
    ctx.extendRangeForTemps  = &extendRangeForTemps_;
    ctx.dtorScopes           = &dtorScopes_;
    return lowerStmtDispatch(ctx, stmt);
}

HIRCatchHandler LoweringState::lowerCatchClause(const compiler::parse::CatchClause& cc, bool appendRethrow)
{
    HIRCatchHandler handler;
    handler.isCatchAll = cc.isCatchAll;
    if (!cc.isCatchAll) {
        compiler::parse::Type rttiT = cc.catchType;
        rttiT.isReference           = false;
        rttiT.isRvalueRef           = false;
        rttiT.isConst               = false;
        rttiT.isVolatile            = false;
        const bool isPtrRef         = (cc.catchType.pointerDepth > 0) && !cc.catchType.isRvalueRef;
        const bool byRef            = cc.catchType.isReference || isPtrRef;
        const bool isStructObj      = (rttiT.base == compiler::parse::BaseTypeKind::Struct) && !rttiT.isPointer();
        const uint64_t rttiSz       = sizeOfType(rttiT);
        handler.rttiSym             = ensureTypeInfoGlobals(rttiT, tu_, module_, emittedRtti_, abi_);
        handler.catchByRef          = byRef;
        handler.catchIsStruct       = isStructObj;
        handler.catchSizeBytes      = rttiSz;
    }
    scopes_.emplace_back();
    dtorScopes_.emplace_back();
    dtorScopes_.back().push_back(ScopeDtorEntry { 0u, "", 0u, true });
    if (!cc.isCatchAll && !cc.varName.empty()) {
        handler.hasLocal   = true;
        handler.localIndex = declareLocal(cc.varName, cc.catchType);
        if (handler.catchByRef) {
            func_.localTypes[handler.localIndex] = compiler::parse::TypeKind::Int64;
        }
    }
    std::unique_ptr<HIRTryStmt> cleanupWrap = std::make_unique<HIRTryStmt>();
    cleanupWrap->isCleanupOnly              = true;
    cleanupWrap->cleanupBody.push_back(makeStmtExprStmt(makeCall("__cxa_end_catch", makeVoidType())));
    lowerBranchInto(cc.body, cleanupWrap->tryBody);
    if (appendRethrow) {
        cleanupWrap->tryBody.push_back(makeStmtExprStmt(makeCall("__cxa_rethrow", makeVoidType())));
    }
    handler.body.push_back(std::move(cleanupWrap));
    popAndDestroyScope(handler.body);
    scopes_.pop_back();
    return handler;
}

void LoweringState::lowerStmtListWithCleanup(
    const std::vector<compiler::parse::Stmt*>& stmts, size_t startIdx, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    std::vector<std::unique_ptr<HIRStmt>>* curOut = nullptr;
    std::vector<std::pair<std::unique_ptr<HIRTryStmt>, std::vector<std::unique_ptr<HIRStmt>>*>> pending;
    for (size_t idx = startIdx; idx < stmts.size(); ++idx) {
        const size_t beforeCount             = dtorScopes_.empty() ? 0u : dtorScopes_.back().size();
        std::unique_ptr<HIRStmt> loweredStmt = lowerStmt(stmts[idx]);
        if (curOut == nullptr) {
            outStmts.push_back(std::move(loweredStmt));
        } else {
            curOut->push_back(std::move(loweredStmt));
        }
        const size_t afterCount = dtorScopes_.empty() ? 0u : dtorScopes_.back().size();
        if ((!abi_.target().noExceptions) && (afterCount > beforeCount) && ((idx + 1u) < stmts.size())) {
            std::vector<ScopeDtorEntry> newEntries(
                dtorScopes_.back().begin() + static_cast<std::ptrdiff_t>(beforeCount), dtorScopes_.back().end());
            std::unique_ptr<HIRTryStmt> cleanup = std::make_unique<HIRTryStmt>();
            cleanup->isCleanupOnly              = true;
            emitDestroyEntries(newEntries, cleanup->cleanupBody);
            std::vector<std::unique_ptr<HIRStmt>>* nextOut = &cleanup->tryBody;
            pending.emplace_back(std::move(cleanup), curOut);
            curOut = nextOut;
        }
    }
    while (!pending.empty()) {
        std::unique_ptr<HIRTryStmt> cleanup           = std::move(pending.back().first);
        std::vector<std::unique_ptr<HIRStmt>>* parent = pending.back().second;
        pending.pop_back();
        if (parent == nullptr) {
            outStmts.push_back(std::move(cleanup));
        } else {
            parent->push_back(std::move(cleanup));
        }
    }
}

void LoweringState::lowerBranchInto(
    const compiler::parse::Stmt* branch, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const auto* block = dynamic_cast<const compiler::parse::CompoundStmt*>(branch);
    if (block != nullptr) {
        scopes_.emplace_back();
        dtorScopes_.emplace_back();
        lowerStmtListWithCleanup(block->statements, 0u, outStmts);
        popAndDestroyScope(outStmts);
        scopes_.pop_back();
    } else {
        outStmts.push_back(lowerStmt(branch));
    }
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
