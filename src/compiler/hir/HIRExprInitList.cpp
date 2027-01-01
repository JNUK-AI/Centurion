/**
 * @file HIRExprInitList.cpp
 * @brief Initialiser list, indirect call, and coroutine builtin call lowering.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

compiler::parse::Type resolveInitListElemType(
    const ExprCtx& ctx, const compiler::parse::InitListExpr* il, const compiler::parse::Type& ilStructT)
{
    compiler::parse::Type elemT             = !il->elements.empty() ? il->elements[0]->richType : exprI32Type();
    const compiler::parse::StructDecl* ilSd = findStructDecl(*ctx.tu, ilStructT.structName);
    if ((ilSd != nullptr) && !ilSd->fields.empty() && (ilSd->fields[0].type.pointerDepth > 0)) {
        elemT = ilSd->fields[0].type;
        --elemT.pointerDepth;
        elemT.isPointeeConst = false;
        elemT.isConst        = false;
    }
    elemT.isReference = false;
    elemT.isRvalueRef = false;
    return elemT;
}

struct InitListElemCtx {
    uint32_t arrSlot = 0u;
    size_t idx       = 0u;
    compiler::parse::Type elemT {};
};

void emitInitListElem(ExprCtx& ctx, const InitListElemCtx& elemCtx, const compiler::parse::Expr* elemExpr,
    std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const uint64_t elemSz             = std::max<uint64_t>(1u, ctx.self->sizeOfType(elemCtx.elemT));
    std::unique_ptr<HIRExpr> elemAddr = exprPtrPlusOff(exprAddrOfLocal(elemCtx.arrSlot), elemCtx.idx * elemSz);
    const bool isStructBase           = elemCtx.elemT.base == compiler::parse::BaseTypeKind::Struct;
    const bool isStructVal            = isStructBase && !elemCtx.elemT.isPointer() && !elemCtx.elemT.isReference;
    if (isStructVal) {
        const compiler::parse::StructDecl* elemSd = findStructDecl(*ctx.tu, elemCtx.elemT.structName);
        if ((elemSd != nullptr) && ctx.abi->isNonTrivialForCalls(elemSd, ctx.tu)) {
            const bool preferMove = !elemExpr->isLValue || elemExpr->richType.isRvalueRef;
            ctx.self->emitStructCopyOrMove(
                elemSd, std::move(elemAddr), ctx.self->lowerStructAddr(elemExpr), preferMove, stmts);
        } else {
            ctx.self->emitCopyBytes(std::move(elemAddr), ctx.self->lowerStructAddr(elemExpr), elemSz, stmts);
        }
        return;
    }
    const uint8_t storeSz        = static_cast<uint8_t>((elemSz > 8u) ? 8u : elemSz);
    std::unique_ptr<HIRExpr> val = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(elemExpr), elemCtx.elemT);
    stmts.push_back(exprStmt(exprStoreMem(std::move(elemAddr), std::move(val), elemCtx.elemT, storeSz)));
}

const compiler::parse::StructField* findInitListField(const compiler::parse::StructDecl* sd,
    const compiler::parse::InitListExpr* init, size_t idx, size_t& fieldCursor, size_t& outIdx)
{
    if ((idx < init->designators.size()) && !init->designators[idx].empty()) {
        for (size_t k = 0u; k < sd->fields.size(); ++k) {
            if (sd->fields[k].name == init->designators[idx]) {
                outIdx      = k;
                fieldCursor = k + 1u;
                return &sd->fields[k];
            }
        }
        return nullptr;
    }
    if (fieldCursor < sd->fields.size()) {
        outIdx = fieldCursor;
        ++fieldCursor;
        return &sd->fields[outIdx];
    }
    return nullptr;
}

struct InitListArrayCtx {
    uint32_t tmpSlot { 0u };
    uint64_t fieldOffset { 0u };
    compiler::parse::Type elemT {};
    uint64_t elemSz { 1u };
};

void emitInitListArrayElem(ExprCtx& ctx, const InitListArrayCtx& arrCtx, size_t ai,
    const compiler::parse::Expr* elemExpr, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    if (elemExpr == nullptr) {
        return;
    }
    std::unique_ptr<HIRExpr> addr = ctx.self->makeElemPtr(arrCtx.tmpSlot, arrCtx.fieldOffset + (ai * arrCtx.elemSz));
    if ((arrCtx.elemT.base == compiler::parse::BaseTypeKind::Struct) && !arrCtx.elemT.isPointer()
        && !arrCtx.elemT.isReference) {
        ctx.self->emitCopyBytes(std::move(addr), ctx.self->lowerStructAddr(elemExpr), arrCtx.elemSz, stmts);
    } else {
        const uint8_t stSz           = static_cast<uint8_t>((arrCtx.elemSz > 8u) ? 8u : arrCtx.elemSz);
        std::unique_ptr<HIRExpr> val = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(elemExpr), arrCtx.elemT);
        stmts.push_back(exprStmt(exprStoreMem(std::move(addr), std::move(val), arrCtx.elemT, stSz)));
    }
}

struct InitListArrayArg {
    uint32_t tmpSlot { 0u };
    const compiler::parse::StructField* field { nullptr };
    const compiler::parse::InitListExpr* init { nullptr };
    size_t* idx { nullptr };
};

void emitInitListArrayField(ExprCtx& ctx, const InitListArrayArg& arg, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    InitListArrayCtx arrCtx;
    arrCtx.tmpSlot           = arg.tmpSlot;
    arrCtx.fieldOffset       = arg.field->offsetBytes;
    arrCtx.elemT             = arg.field->type;
    arrCtx.elemT.arrayLength = 0;
    arrCtx.elemSz            = std::max<uint64_t>(1u, ctx.self->sizeOfType(arrCtx.elemT));
    const auto* subIl        = dynamic_cast<const compiler::parse::InitListExpr*>(arg.init->elements[*arg.idx]);
    if (subIl != nullptr) {
        const size_t limit = std::min(subIl->elements.size(), arg.field->type.arrayLength);
        for (size_t ai = 0u; ai < limit; ++ai) {
            emitInitListArrayElem(ctx, arrCtx, ai, subIl->elements[ai], stmts);
        }
        return;
    }
    const size_t avail = arg.init->elements.size() - *arg.idx;
    const size_t maxAi = std::min(arg.field->type.arrayLength, avail);
    size_t consumed    = 0u;
    for (size_t ai = 0u; ai < maxAi; ++ai) {
        const size_t cur = *arg.idx + ai;
        if ((ai > 0u) && (cur < arg.init->designators.size()) && !arg.init->designators[cur].empty()) {
            break;
        }
        emitInitListArrayElem(ctx, arrCtx, ai, arg.init->elements[cur], stmts);
        ++consumed;
    }
    if (consumed > 1u) {
        *arg.idx += consumed - 1u;
    }
}

struct FieldCopySpec {
    const compiler::parse::StructDecl* fSd;
    const compiler::parse::Type& fieldType;
    std::unique_ptr<HIRExpr> dst;
    std::unique_ptr<HIRExpr> src;
    bool preferMove;
};

void emitStructFieldCopy(ExprCtx& ctx, FieldCopySpec spec, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    if (ctx.abi->isNonTrivialForCalls(spec.fSd, ctx.tu)) {
        ctx.self->emitStructCopyOrMove(spec.fSd, std::move(spec.dst), std::move(spec.src), spec.preferMove, stmts);
    } else {
        ctx.self->emitCopyBytes(std::move(spec.dst), std::move(spec.src), ctx.self->sizeOfType(spec.fieldType), stmts);
    }
}

bool isInitListPrvalueDirectInit(const compiler::parse::Expr* elemExpr)
{
    const auto* elemInit = dynamic_cast<const compiler::parse::InitListExpr*>(elemExpr);
    return !elemExpr->isLValue && !elemExpr->richType.isReference
        && ((dynamic_cast<const compiler::parse::CallExpr*>(elemExpr) != nullptr)
            || ((elemInit != nullptr) && (elemInit->resolvedCtorDecl != nullptr)));
}

bool emitInitListStructField(ExprCtx& ctx, uint32_t tmpSlot, const compiler::parse::StructField& field,
    const compiler::parse::Expr* elemExpr, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const compiler::parse::StructDecl* fSd = findStructDecl(*ctx.tu, field.type.structName);
    auto makeFieldDst                      = [&]() {
        return ctx.self->adjustPtrStatic(exprAddrOfLocal(tmpSlot), static_cast<int64_t>(field.offsetBytes), false);
    };
    const bool elemIsStruct = (elemExpr != nullptr)
        && (elemExpr->richType.base == compiler::parse::BaseTypeKind::Struct) && !elemExpr->richType.isPointer();
    if (!elemIsStruct) {
        if (dynamic_cast<const compiler::parse::InitListExpr*>(elemExpr) != nullptr) {
            return false;
        }
        const uint8_t stSz
            = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, field.type.scalarSizeBytes())));
        stmts.push_back(exprStmt(exprStoreMem(
            makeFieldDst(), ctx.self->wrapImplicitCast(ctx.self->lowerExpr(elemExpr), field.type), field.type, stSz)));
        return true;
    }
    if (isInitListPrvalueDirectInit(elemExpr)) {
        std::unique_ptr<HIRExpr> savedDest = std::move(*ctx.directStructDest);
        const bool savedConsumed           = *ctx.directStructConsumed;
        *ctx.directStructDest              = makeFieldDst();
        *ctx.directStructConsumed          = false;
        std::unique_ptr<HIRExpr> lowered   = ctx.self->lowerExpr(elemExpr);
        const bool consumed                = *ctx.directStructConsumed;
        *ctx.directStructDest              = std::move(savedDest);
        *ctx.directStructConsumed          = savedConsumed;
        if (consumed) {
            stmts.push_back(exprStmt(std::move(lowered)));
        } else {
            emitStructFieldCopy(
                ctx, FieldCopySpec { fSd, field.type, makeFieldDst(), std::move(lowered), true }, stmts);
        }
        return true;
    }
    const bool preferMove = !elemExpr->isLValue || elemExpr->richType.isRvalueRef;
    emitStructFieldCopy(
        ctx, FieldCopySpec { fSd, field.type, makeFieldDst(), ctx.self->lowerStructAddr(elemExpr), preferMove }, stmts);
    return true;
}

void emitInitListScalarField(ExprCtx& ctx, uint32_t tmpSlot, const compiler::parse::StructField& field,
    const compiler::parse::Expr* elemExpr, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const bool isRefNonCall
        = field.type.isReference && (dynamic_cast<const compiler::parse::CallExpr*>(elemExpr) == nullptr);
    std::unique_ptr<HIRExpr> val = isRefNonCall
        ? ctx.self->adjustStructPtrConversion(
              ctx.self->lowerLValueAddr(elemExpr), elemExpr->richType, field.type, false)
        : ctx.self->wrapImplicitCast(ctx.self->lowerExpr(elemExpr), field.type);
    const uint8_t stSz
        = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, field.type.scalarSizeBytes())));
    std::unique_ptr<HIRExpr> dst
        = ctx.self->adjustPtrStatic(exprAddrOfLocal(tmpSlot), static_cast<int64_t>(field.offsetBytes), false);
    stmts.push_back(exprStmt(exprStoreMem(std::move(dst), std::move(val), field.type, stSz)));
}

void emitInitListStructFields(ExprCtx& ctx, const compiler::parse::StructDecl* sd,
    const compiler::parse::InitListExpr* init, uint32_t tmpSlot, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    std::unordered_set<size_t> initializedFields;
    size_t fieldCursor = 0u;
    for (size_t idx = 0u; idx < init->elements.size(); ++idx) {
        size_t fi                                 = 0u;
        const compiler::parse::StructField* field = findInitListField(sd, init, idx, fieldCursor, fi);
        if (field == nullptr) {
            continue;
        }
        initializedFields.insert(fi);
        const bool isStructVal = (field->type.base == compiler::parse::BaseTypeKind::Struct) && !field->type.isPointer()
            && !field->type.isReference && (findStructDecl(*ctx.tu, field->type.structName) != nullptr);
        if (field->type.isArray() && !field->type.isReference) {
            emitInitListArrayField(ctx, InitListArrayArg { tmpSlot, field, init, &idx }, stmts);
        } else if (isStructVal) {
            if (!emitInitListStructField(ctx, tmpSlot, *field, init->elements[idx], stmts)) {
                initializedFields.erase(fi);
            }
        } else {
            emitInitListScalarField(ctx, tmpSlot, *field, init->elements[idx], stmts);
        }
    }
    ctx.self->emitStructDefaultMemberInits(sd, tmpSlot, 0u, initializedFields, true, stmts);
}

std::unique_ptr<HIRExpr> lowerExprInitListCtor(ExprCtx& ctx, const compiler::parse::InitListExpr* init)
{
    std::unique_ptr<HIRExpr> outerDest = std::move(*ctx.directStructDest);
    const std::string mangledCtor      = ctx.abi->mangleItaniumSymbol(*init->resolvedCtorDecl);
    if (outerDest != nullptr) {
        std::unique_ptr<HIRCallExpr> ctorCall = exprCall(mangledCtor, exprVoidType());
        ctorCall->args.push_back(std::move(outerDest));
        ctorCall->callArgABIs.push_back(SysVParamABI {});
        for (size_t idx = 0u; idx < init->elements.size(); ++idx) {
            ctx.self->appendCallArgWithABI(*ctorCall, init->elements[idx], init->resolvedCtorDecl, idx);
        }
        *ctx.directStructConsumed = true;
        return ctorCall;
    }
    const uint32_t tmpSlot = declareExprTemp(ctx, "__init_struct_", init->richType);
    ctx.self->registerTempDestructorIfExtended(tmpSlot, init->richType);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = exprU64Type();
    seq->stmts.push_back(exprVarDecl(tmpSlot, init->richType));
    std::unique_ptr<HIRCallExpr> ctorCall = exprCall(mangledCtor, exprVoidType());
    ctorCall->args.push_back(exprAddrOfLocal(tmpSlot));
    ctorCall->callArgABIs.push_back(SysVParamABI {});
    for (size_t idx = 0u; idx < init->elements.size(); ++idx) {
        ctx.self->appendCallArgWithABI(*ctorCall, init->elements[idx], init->resolvedCtorDecl, idx);
    }
    seq->stmts.push_back(exprStmt(std::move(ctorCall)));
    seq->result = exprAddrOfLocal(tmpSlot);
    return seq;
}

bool isSameStructSingleInit(const compiler::parse::StructDecl* sd, const compiler::parse::InitListExpr* init)
{
    return (init->elements.size() == 1u) && (init->elements[0] != nullptr)
        && (init->elements[0]->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !init->elements[0]->richType.isPointer() && (init->elements[0]->richType.structName == sd->qualifiedName);
}

void emitInitListStructBody(ExprCtx& ctx, const compiler::parse::StructDecl* sd,
    const compiler::parse::InitListExpr* init, uint32_t tmpSlot, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const std::unordered_map<std::string, std::string>::const_iterator ctorIt
        = init->elements.empty() ? ctx.symbols->find(sd->qualifiedName + "::__ctor#0") : ctx.symbols->end();
    if (ctorIt != ctx.symbols->end()) {
        std::unique_ptr<HIRCallExpr> ctorCall = exprCall(ctorIt->second, exprVoidType());
        ctorCall->args.push_back(exprAddrOfLocal(tmpSlot));
        ctorCall->callArgABIs.push_back(SysVParamABI {});
        stmts.push_back(exprStmt(std::move(ctorCall)));
        return;
    }
    if (isSameStructSingleInit(sd, init)) {
        const bool preferMove = !init->elements[0]->isLValue || init->elements[0]->richType.isRvalueRef;
        emitStructFieldCopy(ctx,
            FieldCopySpec { sd, init->richType, exprAddrOfLocal(tmpSlot), ctx.self->lowerStructAddr(init->elements[0]),
                preferMove },
            stmts);
        return;
    }
    ctx.self->emitZeroBytes(exprAddrOfLocal(tmpSlot), ctx.self->sizeOfType(init->richType), stmts);
    emitInitListStructFields(ctx, sd, init, tmpSlot, stmts);
}

std::unique_ptr<HIRExpr> lowerExprInitListStruct(ExprCtx& ctx, const compiler::parse::InitListExpr* init)
{
    if (init->resolvedCtorDecl != nullptr) {
        return lowerExprInitListCtor(ctx, init);
    }
    std::unique_ptr<HIRExpr> savedDest    = std::move(*ctx.directStructDest);
    const bool savedConsumed              = *ctx.directStructConsumed;
    *ctx.directStructConsumed             = false;
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, init->richType.structName);
    const uint32_t tmpSlot                = declareExprTemp(ctx, "__init_struct_", init->richType);
    ctx.self->registerTempDestructorIfExtended(tmpSlot, init->richType);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = exprU64Type();
    seq->stmts.push_back(exprVarDecl(tmpSlot, init->richType));
    if (sd != nullptr) {
        emitInitListStructBody(ctx, sd, init, tmpSlot, seq->stmts);
    }
    *ctx.directStructDest     = std::move(savedDest);
    *ctx.directStructConsumed = savedConsumed;
    seq->result               = exprAddrOfLocal(tmpSlot);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprInitListOrLambda(ExprCtx& ctx, const compiler::parse::Expr* expr)
{
    const auto* init = dynamic_cast<const compiler::parse::InitListExpr*>(expr);
    if (init != nullptr) {
        const bool isStructInit = (init->richType.base == compiler::parse::BaseTypeKind::Struct)
            && !init->richType.isPointer() && !init->richType.isReference;
        if (isStructInit) {
            return lowerExprInitListStruct(ctx, init);
        }
        if (init->elements.size() == 1u) {
            return ctx.self->lowerExpr(init->elements[0]);
        }
        std::unique_ptr<HIRIntConst> z = exprIntConst(0, init->richType);
        z->type = (init->inferredType == compiler::parse::TypeKind::Void) ? compiler::parse::TypeKind::Int64
                                                                          : init->inferredType;
        return z;
    }
    const auto* lam = dynamic_cast<const compiler::parse::LambdaExpr*>(expr);
    if (lam != nullptr) {
        const uint32_t tmpSlot          = declareExprTemp(ctx, "__lambda_tmp_", lam->richType);
        std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
        seq->type                       = lam->inferredType;
        seq->richType                   = lam->richType;
        seq->stmts.push_back(exprVarDecl(tmpSlot, lam->richType));
        ctx.self->emitLambdaCaptures(lam, tmpSlot, seq->stmts);
        seq->result = exprAddrOfLocal(tmpSlot);
        return seq;
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> wrapIndirectAggRet(ExprCtx& ctx, std::unique_ptr<HIRCallIndirectExpr> icall,
    const compiler::parse::Type& retType, std::unique_ptr<HIRExpr>& directDest)
{
    const SysVParamABI retParamABI = ctx.abi->classifySysVType(retType, ctx.tu);
    if (!retParamABI.isAggregate) {
        return icall;
    }
    icall->callReturnABI = exprToAggABI(retParamABI);
    icall->callHasSret   = retParamABI.isMemory;
    if ((directDest != nullptr) && icall->callHasSret) {
        icall->args.insert(icall->args.begin(), std::move(directDest));
        if (!icall->callArgABIs.empty()) {
            icall->callArgABIs.insert(icall->callArgABIs.begin(), SysVParamABI {});
        }
        *ctx.directStructConsumed = true;
        return icall;
    }
    compiler::parse::Type retObjT = retType;
    retObjT.isReference           = false;
    const uint32_t aggSlot        = declareExprTemp(ctx, "__fp_ret_", retObjT);
    ctx.self->registerTempDestructorIfExtended(aggSlot, retObjT);
    std::unique_ptr<HIRSeqExpr> retSeq = std::make_unique<HIRSeqExpr>();
    retSeq->type                       = compiler::parse::TypeKind::Int64;
    retSeq->richType                   = retType;
    retSeq->stmts.push_back(exprVarDecl(aggSlot, retObjT));
    if (icall->callHasSret) {
        icall->args.insert(icall->args.begin(), exprAddrOfLocal(aggSlot));
        if (!icall->callArgABIs.empty()) {
            icall->callArgABIs.insert(icall->callArgABIs.begin(), SysVParamABI {});
        }
    } else {
        icall->aggRetDest = exprAddrOfLocal(aggSlot);
    }
    retSeq->stmts.push_back(exprStmt(std::move(icall)));
    retSeq->result = exprAddrOfLocal(aggSlot);
    return retSeq;
}

std::vector<compiler::parse::QualType> extractCalleeParamQts(
    const ExprCtx& ctx, const compiler::parse::Expr* callee, bool isMemberPtr)
{
    if ((ctx.tu->typeSystem == nullptr) || !callee->richType.canonicalType.isValid()) {
        return {};
    }
    const compiler::parse::TypeSystem& ts = *ctx.tu->typeSystem;
    compiler::parse::QualType fnQt        = callee->richType.canonicalType;
    if (isMemberPtr) {
        if ((ts.kindOf(fnQt) == compiler::parse::TypeNodeKind::MemberPointer)
            && ts.nodeOf(fnQt.id).memberType.isValid()) {
            fnQt = ts.nodeOf(fnQt.id).memberType;
        }
    } else {
        if ((ts.kindOf(fnQt) == compiler::parse::TypeNodeKind::LValueRef)
            || (ts.kindOf(fnQt) == compiler::parse::TypeNodeKind::RValueRef)) {
            fnQt = ts.nodeOf(fnQt.id).pointee;
        }
        if ((ts.kindOf(fnQt) == compiler::parse::TypeNodeKind::Pointer) && ts.nodeOf(fnQt.id).pointee.isValid()) {
            fnQt = ts.nodeOf(fnQt.id).pointee;
        }
    }
    if (fnQt.isValid() && (ts.kindOf(fnQt) == compiler::parse::TypeNodeKind::Function)) {
        return ts.nodeOf(fnQt.id).paramTypes;
    }
    return {};
}

void appendIndirectCallArgs(ExprCtx& ctx, HIRCallIndirectExpr& icall, const compiler::parse::CallExpr* call,
    const std::vector<compiler::parse::QualType>& paramQts)
{
    for (size_t idx = 0u; idx < call->args.size(); ++idx) {
        if ((idx < paramQts.size()) && paramQts[idx].isValid()) {
            const compiler::parse::Type paramT = ctx.tu->typeSystem->toLegacyType(paramQts[idx]);
            icall.args.push_back(ctx.self->lowerArgForParam(call->args[idx], paramT));
            icall.callArgABIs.push_back(ctx.self->classifyCallArgABI(paramT));
        } else {
            icall.args.push_back(ctx.self->lowerExpr(call->args[idx]));
            icall.callArgABIs.push_back(ctx.self->classifyCallArgABI(call->args[idx]->richType));
        }
    }
}

compiler::parse::Type exprVoidPtrType()
{
    compiler::parse::Type t {};
    t.base         = compiler::parse::BaseTypeKind::Void;
    t.pointerDepth = 1;
    return t;
}

} // namespace

std::unique_ptr<HIRExpr> lowerInitListArg(
    ExprCtx& ctx, const compiler::parse::InitListExpr* il, const compiler::parse::Type& paramType)
{
    compiler::parse::Type ilStructT   = paramType;
    ilStructT.isReference             = false;
    ilStructT.isRvalueRef             = false;
    ilStructT.isConst                 = false;
    ilStructT.isPointeeConst          = false;
    const compiler::parse::Type elemT = resolveInitListElemType(ctx, il, ilStructT);
    std::unique_ptr<HIRSeqExpr> seq   = std::make_unique<HIRSeqExpr>();
    uint32_t arrSlot                  = 0u;
    const uint64_t elemCount          = static_cast<uint64_t>(il->elements.size());
    if (elemCount > 0u) {
        compiler::parse::Type arrT = elemT;
        arrT.arrayLength           = elemCount;
        arrSlot                    = declareExprTemp(ctx, "__init_arr_", arrT);
        seq->stmts.push_back(exprVarDecl(arrSlot, arrT));
        for (size_t idx = 0u; idx < il->elements.size(); ++idx) {
            InitListElemCtx eCtx;
            eCtx.arrSlot = arrSlot;
            eCtx.idx     = idx;
            eCtx.elemT   = elemT;
            emitInitListElem(ctx, eCtx, il->elements[idx], seq->stmts);
        }
    }
    const uint32_t ilSlot = declareExprTemp(ctx, "__init_list_", ilStructT);
    seq->stmts.push_back(exprVarDecl(ilSlot, ilStructT));
    std::unique_ptr<HIRExpr> beginVal = (elemCount > 0u) ? std::unique_ptr<HIRExpr>(exprAddrOfLocal(arrSlot))
                                                         : std::unique_ptr<HIRExpr>(exprIntConst(0, exprU64Type()));
    seq->stmts.push_back(exprStmt(exprStoreMem(exprAddrOfLocal(ilSlot), std::move(beginVal), exprU64Type(), 8u)));
    std::unique_ptr<HIRExpr> sizeAddr = exprPtrPlusOff(exprAddrOfLocal(ilSlot), 8u);
    seq->stmts.push_back(exprStmt(exprStoreMem(
        std::move(sizeAddr), exprIntConst(static_cast<int64_t>(elemCount), exprU64Type()), exprU64Type(), 8u)));
    seq->type          = compiler::parse::TypeKind::Int64;
    seq->richType.base = compiler::parse::BaseTypeKind::UInt64;
    seq->result        = exprAddrOfLocal(ilSlot);
    return seq;
}

std::unique_ptr<HIRExpr> lowerByValueStructArg(
    ExprCtx& ctx, const compiler::parse::Expr* argExpr, const compiler::parse::Type& paramType)
{
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, paramType.structName);
    if ((sd == nullptr) || !ctx.abi->isNonTrivialForCalls(sd, ctx.tu)) {
        return ctx.self->lowerStructAddr(argExpr);
    }
    const bool isSamePrvalue = !argExpr->isLValue && !argExpr->richType.isReference
        && (argExpr->richType.base == compiler::parse::BaseTypeKind::Struct)
        && (argExpr->richType.structName == paramType.structName);
    if (isSamePrvalue) {
        return ctx.self->lowerStructAddr(argExpr);
    }
    compiler::parse::Type tmpT = paramType;
    tmpT.isConst               = false;
    const uint32_t tmpSlot     = declareExprTemp(ctx, "__nt_arg_", tmpT);
    ctx.self->registerTempDestructorIfExtended(tmpSlot, tmpT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType.base              = compiler::parse::BaseTypeKind::UInt64;
    seq->stmts.push_back(exprVarDecl(tmpSlot, tmpT));
    const bool preferMove = argExpr->richType.isRvalueRef || !argExpr->isLValue;
    ctx.self->emitStructCopyOrMove(
        sd, exprAddrOfLocal(tmpSlot), ctx.self->lowerStructAddr(argExpr), preferMove, seq->stmts);
    seq->result = exprAddrOfLocal(tmpSlot);
    return seq;
}

bool returnsRefAddressExpr(const compiler::parse::Expr* argExpr)
{
    if (!argExpr->richType.isReference) {
        return false;
    }
    const bool isCallOrCast = (dynamic_cast<const compiler::parse::CallExpr*>(argExpr) != nullptr)
        || (dynamic_cast<const compiler::parse::CastExpr*>(argExpr) != nullptr);
    const bool isBinOrInc = (dynamic_cast<const compiler::parse::BinaryExpr*>(argExpr) != nullptr)
        || (dynamic_cast<const compiler::parse::IncDecExpr*>(argExpr) != nullptr);
    return isCallOrCast || isBinOrInc;
}

std::unique_ptr<HIRExpr> lowerExprPart2(ExprCtx& ctx, const compiler::parse::Expr* expr)
{
    const auto* dc = dynamic_cast<const compiler::parse::DynamicCastExpr*>(expr);
    if (dc != nullptr) {
        return lowerExprDynamicCast(ctx, dc);
    }
    const auto* bva = dynamic_cast<const compiler::parse::BuiltinVaExpr*>(expr);
    if (bva != nullptr) {
        return lowerExprBuiltinVa(ctx, bva);
    }
    const auto* ti = dynamic_cast<const compiler::parse::TypeidExpr*>(expr);
    if (ti != nullptr) {
        return lowerExprTypeid(ctx, ti);
    }
    const auto* th = dynamic_cast<const compiler::parse::ThrowExpr*>(expr);
    if (th != nullptr) {
        return lowerExprThrow(ctx, th);
    }
    const auto* ne = dynamic_cast<const compiler::parse::NewExpr*>(expr);
    if (ne != nullptr) {
        return lowerExprNew(ctx, ne);
    }
    const auto* de = dynamic_cast<const compiler::parse::DeleteExpr*>(expr);
    if (de != nullptr) {
        return lowerExprDelete(ctx, de);
    }
    const auto* ad = dynamic_cast<const compiler::parse::AutoDecayExpr*>(expr);
    if (ad != nullptr) {
        return ctx.self->lowerExpr(ad->operand);
    }
    const auto* rq = dynamic_cast<const compiler::parse::RequiresExpr*>(expr);
    if (rq != nullptr) {
        std::unique_ptr<HIRBoolConst> b = std::make_unique<HIRBoolConst>();
        b->type                         = compiler::parse::TypeKind::Bool;
        b->richType                     = exprBoolType();
        b->value                        = rq->cachedResult;
        return b;
    }
    return lowerExprInitListOrLambda(ctx, expr);
}

compiler::parse::Type makeExprPrimType(compiler::parse::BaseTypeKind base)
{
    compiler::parse::Type t {};
    t.base = base;
    return t;
}

std::unique_ptr<HIRExpr> lowerCallIndirectFp(ExprCtx& ctx, const compiler::parse::CallExpr* call)
{
    const auto* pmfBin = dynamic_cast<const compiler::parse::BinaryExpr*>(call->calleeExpr);
    const bool isPmf   = (pmfBin != nullptr)
        && ((pmfBin->op == compiler::parse::BinaryOp::DotStar) || (pmfBin->op == compiler::parse::BinaryOp::ArrowStar))
        && (pmfBin->resolvedDecl == nullptr);
    if (isPmf) {
        const compiler::parse::Type u64T = exprU64Type();
        const uint32_t objSlot           = declareExprTemp(ctx, "__pmf_obj_", u64T);
        const uint32_t fnSlot            = declareExprTemp(ctx, "__pmf_fn_", u64T);
        std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
        seq->type                        = call->inferredType;
        seq->richType                    = call->richType;
        std::unique_ptr<HIRExpr> objInit = (pmfBin->op == compiler::parse::BinaryOp::DotStar)
            ? ctx.self->lowerLValueAddr(pmfBin->lhs)
            : ctx.self->lowerExpr(pmfBin->lhs);
        seq->stmts.push_back(exprVarDecl(objSlot, u64T, std::move(objInit)));
        seq->stmts.push_back(exprVarDecl(fnSlot, u64T, ctx.self->lowerExpr(pmfBin->rhs)));
        std::unique_ptr<HIRCallIndirectExpr> icall = std::make_unique<HIRCallIndirectExpr>();
        icall->type                                = call->inferredType;
        icall->richType                            = call->richType;
        icall->calleeAddr                          = exprLocalRef(fnSlot, u64T);
        icall->args.push_back(exprLocalRef(objSlot, u64T));
        icall->callArgABIs.push_back(SysVParamABI {});
        appendIndirectCallArgs(ctx, *icall, call, extractCalleeParamQts(ctx, pmfBin->rhs, true));
        std::unique_ptr<HIRExpr> wrapped
            = wrapIndirectAggRet(ctx, std::move(icall), call->richType, *ctx.directStructDest);
        if ((wrapped != nullptr) && ctx.abi->classifySysVType(call->richType, ctx.tu).isAggregate) {
            seq->type = compiler::parse::TypeKind::Int64;
        }
        seq->result = std::move(wrapped);
        return seq;
    }
    std::unique_ptr<HIRCallIndirectExpr> icall = std::make_unique<HIRCallIndirectExpr>();
    icall->type                                = call->inferredType;
    icall->richType                            = call->richType;
    icall->calleeAddr                          = ctx.self->lowerExpr(call->calleeExpr);
    appendIndirectCallArgs(ctx, *icall, call, extractCalleeParamQts(ctx, call->calleeExpr, false));
    return wrapIndirectAggRet(ctx, std::move(icall), call->richType, *ctx.directStructDest);
}

std::unique_ptr<HIRExpr> lowerCoroPromiseBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call)
{
    const compiler::parse::Type voidPtrT = exprVoidPtrType();
    std::unique_ptr<HIRExpr> ptrExpr     = ctx.self->lowerExpr(call->args[0]);
    bool isConstFrom                     = false;
    bool constFromVal                    = false;
    const auto* bl                       = dynamic_cast<const compiler::parse::BoolLiteralExpr*>(call->args[2]);
    const auto* il                       = dynamic_cast<const compiler::parse::IntLiteralExpr*>(call->args[2]);
    if (bl != nullptr) {
        isConstFrom  = true;
        constFromVal = bl->value;
    } else if (il != nullptr) {
        isConstFrom  = true;
        constFromVal = (il->value != 0);
    } else if (call->args[2]->hasConstValue) {
        isConstFrom  = true;
        constFromVal = (call->args[2]->constValue != 0);
    } else {
        // Dynamic direction flag.
    }
    if (isConstFrom) {
        return exprBinary(constFromVal ? compiler::parse::BinaryOp::Sub : compiler::parse::BinaryOp::Add,
            std::move(ptrExpr), exprIntConst(16, exprI64Type()), voidPtrT);
    }
    const uint32_t pSlot            = ctx.self->declareLocal("__coro_p_tmp", voidPtrT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = voidPtrT;
    seq->stmts.push_back(exprStmt(exprAssignLocal(pSlot, std::move(ptrExpr), voidPtrT)));
    std::unique_ptr<HIRTernaryExpr> tern = std::make_unique<HIRTernaryExpr>();
    tern->type                           = compiler::parse::TypeKind::Int64;
    tern->richType                       = voidPtrT;
    tern->condition                      = ctx.self->lowerExpr(call->args[2]);
    tern->thenExpr                       = exprBinary(
        compiler::parse::BinaryOp::Sub, exprLocalRef(pSlot, voidPtrT), exprIntConst(16, exprI64Type()), voidPtrT);
    tern->elseExpr = exprBinary(
        compiler::parse::BinaryOp::Add, exprLocalRef(pSlot, voidPtrT), exprIntConst(16, exprI64Type()), voidPtrT);
    seq->result = std::move(tern);
    return seq;
}

std::unique_ptr<HIRExpr> lowerCoroDoneBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call)
{
    const compiler::parse::Type voidPtrT = exprVoidPtrType();
    const uint32_t fSlot                 = ctx.self->declareLocal("__coro_done_f", voidPtrT);
    std::unique_ptr<HIRSeqExpr> seq      = std::make_unique<HIRSeqExpr>();
    seq->type                            = compiler::parse::TypeKind::Bool;
    seq->richType                        = exprBoolType();
    seq->stmts.push_back(exprStmt(exprAssignLocal(fSlot, ctx.self->lowerExpr(call->args[0]), voidPtrT)));
    std::unique_ptr<HIRBoolConst> trueC  = std::make_unique<HIRBoolConst>();
    trueC->type                          = compiler::parse::TypeKind::Bool;
    trueC->richType                      = exprBoolType();
    trueC->value                         = true;
    std::unique_ptr<HIRTernaryExpr> tern = std::make_unique<HIRTernaryExpr>();
    tern->type                           = compiler::parse::TypeKind::Bool;
    tern->richType                       = exprBoolType();
    tern->condition                      = exprBinary(
        compiler::parse::BinaryOp::Eq, exprLocalRef(fSlot, voidPtrT), exprIntConst(0, exprI64Type()), exprBoolType());
    tern->thenExpr = std::move(trueC);
    tern->elseExpr
        = exprBinary(compiler::parse::BinaryOp::Eq, exprLoadMem(exprLocalRef(fSlot, voidPtrT), voidPtrT, 8u, false),
            exprIntConst(0, exprI64Type()), exprBoolType());
    seq->result = std::move(tern);
    return seq;
}

std::unique_ptr<HIRExpr> lowerCoroResumeOrDestroyBuiltin(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, bool isDestroy)
{
    const compiler::parse::Type voidPtrT = exprVoidPtrType();
    const uint32_t fSlot                 = ctx.self->declareLocal("__coro_op_f", voidPtrT);
    const uint32_t fnSlot                = ctx.self->declareLocal("__coro_op_fn", voidPtrT);
    std::unique_ptr<HIRSeqExpr> seq      = std::make_unique<HIRSeqExpr>();
    seq->type                            = compiler::parse::TypeKind::Void;
    seq->richType                        = exprVoidType();
    seq->stmts.push_back(exprStmt(exprAssignLocal(fSlot, ctx.self->lowerExpr(call->args[0]), voidPtrT)));
    std::unique_ptr<HIRIfStmt> ifF = std::make_unique<HIRIfStmt>();
    ifF->condition                 = exprBinary(
        compiler::parse::BinaryOp::Ne, exprLocalRef(fSlot, voidPtrT), exprIntConst(0, exprI64Type()), exprBoolType());
    std::unique_ptr<HIRExpr> loadAddr = exprPtrPlusOff(exprLocalRef(fSlot, voidPtrT), isDestroy ? 8u : 0u);
    ifF->thenStmts.push_back(
        exprStmt(exprAssignLocal(fnSlot, exprLoadMem(std::move(loadAddr), voidPtrT, 8u, false), voidPtrT)));
    std::unique_ptr<HIRIfStmt> ifFn = std::make_unique<HIRIfStmt>();
    ifFn->condition                 = exprBinary(
        compiler::parse::BinaryOp::Ne, exprLocalRef(fnSlot, voidPtrT), exprIntConst(0, exprI64Type()), exprBoolType());
    std::unique_ptr<HIRCallIndirectExpr> icall = std::make_unique<HIRCallIndirectExpr>();
    icall->type                                = compiler::parse::TypeKind::Void;
    icall->richType                            = exprVoidType();
    icall->calleeAddr                          = exprLocalRef(fnSlot, voidPtrT);
    icall->args.push_back(exprLocalRef(fSlot, voidPtrT));
    ifFn->thenStmts.push_back(exprStmt(std::move(icall)));
    ifF->thenStmts.push_back(std::move(ifFn));
    seq->stmts.push_back(std::move(ifF));
    return seq;
}

std::unique_ptr<HIRExpr> lowerFunctionalCastBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call)
{
    if (!call->args.empty()) {
        return ctx.self->wrapImplicitCast(ctx.self->lowerExpr(call->args[0]), call->richType);
    }
    if (call->richType.isFloatingPoint()) {
        std::unique_ptr<HIRFloatConst> fc = std::make_unique<HIRFloatConst>();
        fc->type                          = call->inferredType;
        fc->richType                      = call->richType;
        fc->value                         = 0.0;
        fc->isFloat32                     = (call->richType.base == compiler::parse::BaseTypeKind::Float32);
        return fc;
    }
    if (call->richType.base == compiler::parse::BaseTypeKind::Bool) {
        std::unique_ptr<HIRBoolConst> bc = std::make_unique<HIRBoolConst>();
        bc->type                         = compiler::parse::TypeKind::Bool;
        bc->richType                     = call->richType;
        bc->value                        = false;
        return bc;
    }
    return exprIntConst(0, call->richType);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
