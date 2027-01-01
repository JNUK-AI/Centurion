/**
 * @file HIRExprRuntime.cpp
 * @brief Dynamic cast, varargs, typeid, throw, new, and delete lowering.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

std::unique_ptr<HIRExpr> lowerExprDynamicCastVoid(ExprCtx& ctx, const compiler::parse::DynamicCastExpr* dc)
{
    const compiler::parse::Type u64T = exprU64Type();
    const uint32_t ptrSlot           = declareExprTemp(ctx, "__dc_void_", dc->targetType);
    std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
    seq->type                        = compiler::parse::TypeKind::Int64;
    seq->richType                    = dc->targetType;
    seq->stmts.push_back(exprVarDecl(ptrSlot, dc->targetType, ctx.self->lowerExpr(dc->expr)));
    std::unique_ptr<HIRExpr> vptr = exprLoadMem(exprLocalRef(ptrSlot, dc->targetType), u64T, 8u, false);
    std::unique_ptr<HIRExpr> topAddr
        = exprBinary(compiler::parse::BinaryOp::Sub, std::move(vptr), exprIntConst(16, u64T), u64T);
    std::unique_ptr<HIRExpr> offTop = exprLoadMem(std::move(topAddr), exprI64Type(), 8u, true);
    std::unique_ptr<HIRExpr> adj    = exprBinary(
        compiler::parse::BinaryOp::Add, exprLocalRef(ptrSlot, dc->targetType), std::move(offTop), dc->targetType);
    std::unique_ptr<HIRTernaryExpr> tern = std::make_unique<HIRTernaryExpr>();
    tern->type                           = compiler::parse::TypeKind::Int64;
    tern->richType                       = dc->targetType;
    tern->condition                      = exprLocalRef(ptrSlot, dc->targetType);
    tern->thenExpr                       = std::move(adj);
    tern->elseExpr                       = exprIntConst(0, dc->targetType);
    seq->result                          = std::move(tern);
    return seq;
}

std::unique_ptr<HIRExpr> loadVaFieldU32(uint32_t apSlot, uint64_t offBytes)
{
    compiler::parse::Type u32T {};
    u32T.base = compiler::parse::BaseTypeKind::UInt32;
    return exprLoadMem(exprPtrPlusOff(exprLocalRef(apSlot, exprU64Type()), offBytes), u32T, 4u, false);
}

std::unique_ptr<HIRExpr> loadVaFieldU64(uint32_t apSlot, uint64_t offBytes)
{
    return exprLoadMem(exprPtrPlusOff(exprLocalRef(apSlot, exprU64Type()), offBytes), exprU64Type(), 8u, false);
}

void emitVaOverflowAdvance(
    uint32_t apSlot, uint32_t addrSlot, uint64_t stepBytes, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const compiler::parse::Type u64T = exprU64Type();
    out.push_back(exprStmt(exprAssignLocal(addrSlot, loadVaFieldU64(apSlot, 8u), u64T)));
    std::unique_ptr<HIRExpr> nextOvf = exprBinary(compiler::parse::BinaryOp::Add, exprLocalRef(addrSlot, u64T),
        exprIntConst(static_cast<int64_t>(stepBytes), u64T), u64T);
    out.push_back(exprStmt(exprStoreMem(exprPtrPlusOff(exprLocalRef(apSlot, u64T), 8u), std::move(nextOvf), u64T, 8u)));
}

void emitVaRegSaveArg(uint32_t apSlot, uint32_t addrSlot, bool isFp, HIRSeqExpr& seq)
{
    const compiler::parse::Type u64T = exprU64Type();
    compiler::parse::Type u32T {};
    u32T.base                      = compiler::parse::BaseTypeKind::UInt32;
    const uint64_t offFld          = isFp ? 4u : 0u;
    const int64_t limit            = isFp ? 160 : 40;
    const int64_t step             = isFp ? 16 : 8;
    std::unique_ptr<HIRIfStmt> ifs = std::make_unique<HIRIfStmt>();
    ifs->condition                 = exprBinary(
        compiler::parse::BinaryOp::Le, loadVaFieldU32(apSlot, offFld), exprIntConst(limit, u32T), exprBoolType());
    std::unique_ptr<HIRExpr> rsaPlusOff
        = exprBinary(compiler::parse::BinaryOp::Add, loadVaFieldU64(apSlot, 16u), loadVaFieldU32(apSlot, offFld), u64T);
    ifs->thenStmts.push_back(exprStmt(exprAssignLocal(addrSlot, std::move(rsaPlusOff), u64T)));
    std::unique_ptr<HIRExpr> nextOff
        = exprBinary(compiler::parse::BinaryOp::Add, loadVaFieldU32(apSlot, offFld), exprIntConst(step, u32T), u32T);
    ifs->thenStmts.push_back(
        exprStmt(exprStoreMem(exprPtrPlusOff(exprLocalRef(apSlot, u64T), offFld), std::move(nextOff), u32T, 4u)));
    emitVaOverflowAdvance(apSlot, addrSlot, 8u, ifs->elseStmts);
    seq.stmts.push_back(std::move(ifs));
}

struct NewAllocInfo {
    uint64_t elemSz { 1u };
    uint64_t elemAlign { 1u };
    uint64_t cookieSz { 0u };
    bool useAlignedAlloc { false };
};

NewAllocInfo computeNewAllocInfo(ExprCtx& ctx, const compiler::parse::NewExpr* ne)
{
    NewAllocInfo info;
    info.elemSz    = ctx.self->sizeOfType(ne->allocType);
    info.elemAlign = ne->allocType.scalarAlignBytes();
    if ((ne->allocType.base == compiler::parse::BaseTypeKind::Struct) && !ne->allocType.isPointer()) {
        const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, ne->allocType.structName);
        // Itanium ABI 2.7 stores the element count immediately before the first object.
        if ((sd != nullptr) && (sd->destructor != nullptr)) {
            info.cookieSz = std::max<uint64_t>(8u, sd->alignBytes);
        }
        if ((sd != nullptr) && (sd->alignBytes > info.elemAlign)) {
            info.elemAlign = sd->alignBytes;
        }
    }
    info.useAlignedAlloc = (ne->placementAddr == nullptr) && (info.elemAlign > 16u);
    return info;
}

struct NewArrLoopCtx {
    const compiler::parse::NewExpr* ne = nullptr;
    uint32_t ptrSlot                   = 0u;
    uint32_t cntSlot                   = 0u;
    NewAllocInfo info {};
};

void emitNewArrayConstructLoop(ExprCtx& ctx, const NewArrLoopCtx& loopCtx, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const compiler::parse::Type u64T = exprU64Type();
    const std::unordered_map<std::string, std::string>::const_iterator ctorIt
        = ctx.symbols->find(loopCtx.ne->allocType.structName + "::__ctor#0");
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, loopCtx.ne->allocType.structName);
    const uint32_t idxSlot                = declareExprTemp(ctx, "__new_i_", u64T);
    stmts.push_back(exprVarDecl(idxSlot, u64T, exprIntConst(0, u64T)));
    std::unique_ptr<HIRWhileStmt> ws  = std::make_unique<HIRWhileStmt>();
    ws->condition                     = exprBinary(compiler::parse::BinaryOp::Lt, exprLocalRef(idxSlot, u64T),
                            exprLocalRef(loopCtx.cntSlot, u64T), exprBoolType());
    std::unique_ptr<HIRExpr> offMul   = exprBinary(compiler::parse::BinaryOp::Mul, exprLocalRef(idxSlot, u64T),
          exprIntConst(static_cast<int64_t>(loopCtx.info.elemSz), u64T), u64T);
    std::unique_ptr<HIRExpr> elemAddr = exprBinary(compiler::parse::BinaryOp::Add,
        exprLocalRef(loopCtx.ptrSlot, loopCtx.ne->richType), std::move(offMul), loopCtx.ne->richType);
    if (ctorIt != ctx.symbols->end()) {
        std::unique_ptr<HIRCallExpr> ctorCall = exprCall(ctorIt->second, exprVoidType());
        ctorCall->args.push_back(std::move(elemAddr));
        ws->body.push_back(exprStmt(std::move(ctorCall)));
    } else {
        std::unique_ptr<HIRExpr> vptrAdd = exprBinary(compiler::parse::BinaryOp::Add,
            exprGlobalAddr(ctx.abi->mangleVtableSymbol(sd->qualifiedName)), exprIntConst(16, u64T), u64T);
        ws->body.push_back(exprStmt(exprStoreMem(std::move(elemAddr), std::move(vptrAdd), u64T, 8u)));
    }
    std::unique_ptr<HIRExpr> incVal
        = exprBinary(compiler::parse::BinaryOp::Add, exprLocalRef(idxSlot, u64T), exprIntConst(1, u64T), u64T);
    ws->body.push_back(exprStmt(exprAssignLocal(idxSlot, std::move(incVal), u64T)));
    stmts.push_back(std::move(ws));
}

void emitNewArrayZeroLoop(ExprCtx& ctx, const NewArrLoopCtx& loopCtx, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const compiler::parse::Type u64T = exprU64Type();
    const uint32_t zSlot             = declareExprTemp(ctx, "__new_zi_", u64T);
    const uint32_t totSlot           = declareExprTemp(ctx, "__new_tb_", u64T);
    stmts.push_back(exprVarDecl(zSlot, u64T, exprIntConst(0, u64T)));
    std::unique_ptr<HIRExpr> totBytes = exprBinary(compiler::parse::BinaryOp::Mul, exprLocalRef(loopCtx.cntSlot, u64T),
        exprIntConst(static_cast<int64_t>(loopCtx.info.elemSz), u64T), u64T);
    stmts.push_back(exprVarDecl(totSlot, u64T, std::move(totBytes)));
    std::unique_ptr<HIRWhileStmt> zw = std::make_unique<HIRWhileStmt>();
    zw->condition                    = exprBinary(
        compiler::parse::BinaryOp::Lt, exprLocalRef(zSlot, u64T), exprLocalRef(totSlot, u64T), exprBoolType());
    std::unique_ptr<HIRExpr> zAddr = exprBinary(compiler::parse::BinaryOp::Add,
        exprLocalRef(loopCtx.ptrSlot, loopCtx.ne->richType), exprLocalRef(zSlot, u64T), u64T);
    zw->body.push_back(exprStmt(exprStoreMem(std::move(zAddr), exprIntConst(0, u64T), u64T, 1u)));
    std::unique_ptr<HIRExpr> incVal
        = exprBinary(compiler::parse::BinaryOp::Add, exprLocalRef(zSlot, u64T), exprIntConst(1, u64T), u64T);
    zw->body.push_back(exprStmt(exprAssignLocal(zSlot, std::move(incVal), u64T)));
    stmts.push_back(std::move(zw));
}

void emitNewArrayAlloc(ExprCtx& ctx, const NewArrLoopCtx& loopCtx, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const compiler::parse::Type u64T = exprU64Type();
    if (loopCtx.ne->placementAddr != nullptr) {
        std::unique_ptr<HIRExpr> pInit = loopCtx.ne->placementAddr->richType.isArray()
            ? ctx.self->lowerLValueAddr(loopCtx.ne->placementAddr)
            : ctx.self->lowerExpr(loopCtx.ne->placementAddr);
        stmts.push_back(exprVarDecl(loopCtx.ptrSlot, loopCtx.ne->richType, std::move(pInit)));
        return;
    }
    std::unique_ptr<HIRExpr> bytesMul = exprBinary(compiler::parse::BinaryOp::Mul, exprLocalRef(loopCtx.cntSlot, u64T),
        exprIntConst(static_cast<int64_t>(loopCtx.info.elemSz), u64T), u64T);
    std::unique_ptr<HIRExpr> bytesAdd = exprBinary(compiler::parse::BinaryOp::Add, std::move(bytesMul),
        exprIntConst(static_cast<int64_t>(loopCtx.info.cookieSz), u64T), u64T);
    std::unique_ptr<HIRCallExpr> allocCall
        = exprCall(loopCtx.info.useAlignedAlloc ? "_ZnamSt11align_val_t" : "_Znam", loopCtx.ne->richType);
    allocCall->args.push_back(std::move(bytesAdd));
    if (loopCtx.info.useAlignedAlloc) {
        allocCall->args.push_back(exprIntConst(static_cast<int64_t>(loopCtx.info.elemAlign), u64T));
    }
    const uint32_t rawSlot = declareExprTemp(ctx, "__new_raw_", u64T);
    stmts.push_back(exprVarDecl(rawSlot, u64T, std::move(allocCall)));
    if (loopCtx.info.cookieSz != 0u) {
        std::unique_ptr<HIRExpr> countAddr = exprPtrPlusOff(exprLocalRef(rawSlot, u64T), loopCtx.info.cookieSz - 8u);
        stmts.push_back(exprStmt(exprStoreMem(std::move(countAddr), exprLocalRef(loopCtx.cntSlot, u64T), u64T, 8u)));
    }
    stmts.push_back(exprVarDecl(
        loopCtx.ptrSlot, loopCtx.ne->richType, exprPtrPlusOff(exprLocalRef(rawSlot, u64T), loopCtx.info.cookieSz)));
}

std::unique_ptr<HIRExpr> lowerExprNewArray(ExprCtx& ctx, const compiler::parse::NewExpr* ne, const NewAllocInfo& info)
{
    const compiler::parse::Type u64T = exprU64Type();
    std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
    seq->type                        = compiler::parse::TypeKind::Int64;
    seq->richType                    = ne->richType;
    NewArrLoopCtx loopCtx;
    loopCtx.ne      = ne;
    loopCtx.cntSlot = declareExprTemp(ctx, "__new_cnt_", u64T);
    loopCtx.ptrSlot = declareExprTemp(ctx, "__new_arr_", ne->richType);
    loopCtx.info    = info;
    seq->stmts.push_back(exprVarDecl(loopCtx.cntSlot, u64T, ctx.self->lowerExpr(ne->arrayCount)));
    emitNewArrayAlloc(ctx, loopCtx, seq->stmts);
    bool constructedElems = false;
    if ((ne->allocType.base == compiler::parse::BaseTypeKind::Struct) && !ne->allocType.isPointer()) {
        const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, ne->allocType.structName);
        const bool needsCtor
            = ctx.symbols->contains(ne->allocType.structName + "::__ctor#0") || ((sd != nullptr) && sd->isPolymorphic);
        if (needsCtor) {
            constructedElems = true;
            emitNewArrayConstructLoop(ctx, loopCtx, seq->stmts);
        }
    }
    if (!constructedElems && ne->hasValueInit && ne->args.empty()) {
        emitNewArrayZeroLoop(ctx, loopCtx, seq->stmts);
    }
    seq->result = exprLocalRef(loopCtx.ptrSlot, ne->richType);
    return seq;
}

void emitNewScalarStructAggOneField(ExprCtx& ctx, const compiler::parse::StructField& field,
    const compiler::parse::Expr* argExpr, std::unique_ptr<HIRExpr> dst, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const bool fieldIsStruct = (field.type.base == compiler::parse::BaseTypeKind::Struct) && !field.type.isPointer()
        && !field.type.isReference;
    const bool argIsStruct
        = (argExpr->richType.base == compiler::parse::BaseTypeKind::Struct) && !argExpr->richType.isPointer();
    if (fieldIsStruct && argIsStruct) {
        const compiler::parse::StructDecl* fSd = findStructDecl(*ctx.tu, field.type.structName);
        if ((fSd != nullptr) && ctx.abi->isNonTrivialForCalls(fSd, ctx.tu)) {
            const bool preferMove = !argExpr->isLValue || argExpr->richType.isRvalueRef;
            ctx.self->emitStructCopyOrMove(fSd, std::move(dst), ctx.self->lowerStructAddr(argExpr), preferMove, stmts);
        } else {
            ctx.self->emitCopyBytes(
                std::move(dst), ctx.self->lowerStructAddr(argExpr), ctx.self->sizeOfType(field.type), stmts);
        }
        return;
    }
    const bool isRefNonCall
        = field.type.isReference && (dynamic_cast<const compiler::parse::CallExpr*>(argExpr) == nullptr);
    std::unique_ptr<HIRExpr> val = isRefNonCall
        ? ctx.self->adjustStructPtrConversion(ctx.self->lowerLValueAddr(argExpr), argExpr->richType, field.type, false)
        : ctx.self->wrapImplicitCast(ctx.self->lowerExpr(argExpr), field.type);
    const uint8_t stSz
        = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, field.type.scalarSizeBytes())));
    stmts.push_back(exprStmt(exprStoreMem(std::move(dst), std::move(val), field.type, stSz)));
}

void emitNewScalarStructAggFields(ExprCtx& ctx, const compiler::parse::NewExpr* ne,
    const compiler::parse::StructDecl* sd, uint32_t ptrSlot, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const size_t initCount = std::min(ne->args.size(), sd->fields.size());
    for (size_t fi = 0u; fi < initCount; ++fi) {
        if (ne->args[fi] == nullptr) {
            continue;
        }
        const compiler::parse::StructField& field = sd->fields[fi];
        std::unique_ptr<HIRExpr> dst = exprPtrPlusOff(exprLocalRef(ptrSlot, ne->richType), field.offsetBytes);
        emitNewScalarStructAggOneField(ctx, field, ne->args[fi], std::move(dst), stmts);
    }
}

void emitNewScalarStructCtorCall(
    ExprCtx& ctx, const compiler::parse::NewExpr* ne, uint32_t ptrSlot, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    std::string sym = ne->resolvedCtor;
    if (ne->resolvedCtorDecl != nullptr) {
        sym = ctx.abi->mangleItaniumSymbol(*ne->resolvedCtorDecl);
    } else {
        const std::unordered_map<std::string, std::string>::const_iterator cit = ctx.symbols->find(ne->resolvedCtor);
        if (cit != ctx.symbols->end()) {
            sym = cit->second;
        }
    }
    std::unique_ptr<HIRCallExpr> ctorCall = exprCall(sym, exprVoidType());
    ctorCall->args.push_back(exprLocalRef(ptrSlot, ne->richType));
    ctorCall->callArgABIs.push_back(SysVParamABI {});
    for (size_t idx = 0u; idx < ne->args.size(); ++idx) {
        const compiler::parse::Expr* arg = ne->args[idx];
        if ((ne->resolvedCtorDecl != nullptr) && (idx < ne->resolvedCtorDecl->params.size())) {
            ctx.self->appendCallArgWithABI(*ctorCall, arg, ne->resolvedCtorDecl, idx);
        } else {
            compiler::parse::Type valT = arg->richType;
            valT.isReference           = false;
            valT.isRvalueRef           = false;
            ctorCall->args.push_back(ctx.self->wrapImplicitCast(ctx.self->lowerExpr(arg), valT));
            ctorCall->callArgABIs.push_back(ctx.self->classifyCallArgABI(valT));
        }
    }
    stmts.push_back(exprStmt(std::move(ctorCall)));
}

void emitNewScalarStructDefaultInit(ExprCtx& ctx, const compiler::parse::StructDecl* sd, const NewArrLoopCtx& loopCtx,
    std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    ctx.self->emitZeroBytes(exprLocalRef(loopCtx.ptrSlot, loopCtx.ne->richType), loopCtx.info.elemSz, stmts);
    if (sd->isPolymorphic || !sd->virtualBases.empty()) {
        const VtableLayoutInfo vtblInfo = computeVtableLayout(sd, *ctx.tu);
        std::unique_ptr<HIRExpr> vptrAdd
            = exprBinary(compiler::parse::BinaryOp::Add, exprGlobalAddr(ctx.abi->mangleVtableSymbol(sd->qualifiedName)),
                exprIntConst(static_cast<int64_t>(vtblInfo.primaryAddrPoint), exprU64Type()), exprU64Type());
        stmts.push_back(exprStmt(
            exprStoreMem(exprLocalRef(loopCtx.ptrSlot, loopCtx.ne->richType), std::move(vptrAdd), exprU64Type(), 8u)));
    }
    ctx.self->emitStructDefaultMemberInits(sd, loopCtx.ptrSlot, 0u, {}, true, stmts, true);
}

void emitNewScalarStructInit(ExprCtx& ctx, const compiler::parse::NewExpr* ne, uint32_t ptrSlot,
    const NewAllocInfo& info, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    if ((ne->resolvedCtorDecl != nullptr) || !ne->resolvedCtor.empty()) {
        emitNewScalarStructCtorCall(ctx, ne, ptrSlot, stmts);
        return;
    }
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, ne->allocType.structName);
    if (sd == nullptr) {
        return;
    }
    if (ne->args.empty()) {
        NewArrLoopCtx defCtx;
        defCtx.ne      = ne;
        defCtx.ptrSlot = ptrSlot;
        defCtx.info    = info;
        emitNewScalarStructDefaultInit(ctx, sd, defCtx, stmts);
        return;
    }
    const bool isSelfCopy = (ne->args.size() == 1u) && (ne->args[0] != nullptr)
        && (ne->args[0]->richType.base == compiler::parse::BaseTypeKind::Struct) && !ne->args[0]->richType.isPointer()
        && (ne->args[0]->richType.structName == sd->qualifiedName);
    if (isSelfCopy) {
        const bool preferMove = !ne->args[0]->isLValue || ne->args[0]->richType.isRvalueRef;
        ctx.self->emitStructCopyOrMove(
            sd, exprLocalRef(ptrSlot, ne->richType), ctx.self->lowerStructAddr(ne->args[0]), preferMove, stmts);
        return;
    }
    ctx.self->emitZeroBytes(exprLocalRef(ptrSlot, ne->richType), info.elemSz, stmts);
    emitNewScalarStructAggFields(ctx, ne, sd, ptrSlot, stmts);
}

std::unique_ptr<HIRIfStmt> makeNonNullIf(uint32_t ptrSlot, const compiler::parse::Type& ptrT)
{
    std::unique_ptr<HIRIfStmt> ifs = std::make_unique<HIRIfStmt>();
    ifs->condition
        = exprBinary(compiler::parse::BinaryOp::Ne, exprLocalRef(ptrSlot, ptrT), exprIntConst(0, ptrT), exprBoolType());
    return ifs;
}

bool tryEmitDestroyingDelete(ExprCtx& ctx, const compiler::parse::StructDecl* sd, uint32_t ptrSlot,
    const compiler::parse::Type& ptrT, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    for (const compiler::parse::FunctionDecl* m : sd->methods) {
        const bool isDestroying = (m != nullptr) && (m->name == "operator delete") && (m->params.size() == 2u)
            && (m->params[1].richType.structName.find("destroying_delete_t") != std::string::npos);
        if (!isDestroying) {
            continue;
        }
        std::unique_ptr<HIRIfStmt> ifNonNull = makeNonNullIf(ptrSlot, ptrT);
        std::unique_ptr<HIRCallExpr> dcall   = exprCall(ctx.abi->mangleItaniumSymbol(*m), exprVoidType());
        if (!m->isStatic) {
            dcall->args.push_back(exprLocalRef(ptrSlot, ptrT));
        }
        dcall->args.push_back(exprLocalRef(ptrSlot, ptrT));
        dcall->args.push_back(exprIntConst(0, exprU64Type()));
        ifNonNull->thenStmts.push_back(exprStmt(std::move(dcall)));
        stmts.push_back(std::move(ifNonNull));
        return true;
    }
    return false;
}

void emitDeleteArrayLoop(ExprCtx& ctx, const compiler::parse::StructDecl* sd, uint32_t ptrSlot,
    const compiler::parse::Type& ptrT, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const compiler::parse::Type u64T = exprU64Type();
    const uint64_t elemSz            = (sd->sizeBytes == 0u) ? 1u : sd->sizeBytes;
    std::unique_ptr<HIRExpr> hdrAddr
        = exprBinary(compiler::parse::BinaryOp::Sub, exprLocalRef(ptrSlot, ptrT), exprIntConst(8, u64T), u64T);
    const uint32_t idxSlot = declareExprTemp(ctx, "__del_i_", u64T);
    outStmts.push_back(exprVarDecl(idxSlot, u64T, exprLoadMem(std::move(hdrAddr), u64T, 8u, false)));
    std::unique_ptr<HIRWhileStmt> ws = std::make_unique<HIRWhileStmt>();
    ws->condition
        = exprBinary(compiler::parse::BinaryOp::Gt, exprLocalRef(idxSlot, u64T), exprIntConst(0, u64T), exprBoolType());
    std::unique_ptr<HIRExpr> decVal
        = exprBinary(compiler::parse::BinaryOp::Sub, exprLocalRef(idxSlot, u64T), exprIntConst(1, u64T), u64T);
    ws->body.push_back(exprStmt(exprAssignLocal(idxSlot, std::move(decVal), u64T)));
    std::unique_ptr<HIRExpr> offMul = exprBinary(compiler::parse::BinaryOp::Mul, exprLocalRef(idxSlot, u64T),
        exprIntConst(static_cast<int64_t>(elemSz), u64T), u64T);
    std::unique_ptr<HIRExpr> elemAddr
        = exprBinary(compiler::parse::BinaryOp::Add, exprLocalRef(ptrSlot, ptrT), std::move(offMul), ptrT);
    std::unique_ptr<HIRCallExpr> dcall = exprCall(ctx.abi->mangleItaniumSymbol(*sd->destructor), exprVoidType());
    dcall->args.push_back(std::move(elemAddr));
    ws->body.push_back(exprStmt(std::move(dcall)));
    outStmts.push_back(std::move(ws));
}

bool emitDeleteStructDtor(ExprCtx& ctx, const compiler::parse::DeleteExpr* de, const compiler::parse::StructDecl* sd,
    uint32_t ptrSlot, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    compiler::parse::Type ptrT           = de->operand->richType;
    ptrT.isReference                     = false;
    std::unique_ptr<HIRIfStmt> ifNonNull = makeNonNullIf(ptrSlot, ptrT);
    if (de->isArray) {
        emitDeleteArrayLoop(ctx, sd, ptrSlot, ptrT, ifNonNull->thenStmts);
        stmts.push_back(std::move(ifNonNull));
        return false;
    }
    if (sd->destructor->isVirtual && (sd->destructor->vtableSlot >= 0)) {
        const uint64_t d0Off             = static_cast<uint64_t>(sd->destructor->vtableSlot + 1) * 8u;
        std::unique_ptr<HIRExpr> vtblPtr = exprLoadMem(exprLocalRef(ptrSlot, ptrT), exprU64Type(), 8u, false);
        std::unique_ptr<HIRExpr> fnPtr
            = exprLoadMem(exprPtrPlusOff(std::move(vtblPtr), d0Off), exprU64Type(), 8u, false);
        std::unique_ptr<HIRCallIndirectExpr> icall = std::make_unique<HIRCallIndirectExpr>();
        icall->type                                = compiler::parse::TypeKind::Void;
        icall->richType                            = exprVoidType();
        icall->calleeAddr                          = std::move(fnPtr);
        icall->args.push_back(exprLocalRef(ptrSlot, ptrT));
        ifNonNull->thenStmts.push_back(exprStmt(std::move(icall)));
        stmts.push_back(std::move(ifNonNull));
        return true;
    }
    std::unique_ptr<HIRCallExpr> dcall = exprCall(ctx.abi->mangleItaniumSymbol(*sd->destructor), exprVoidType());
    dcall->args.push_back(exprLocalRef(ptrSlot, ptrT));
    ifNonNull->thenStmts.push_back(exprStmt(std::move(dcall)));
    stmts.push_back(std::move(ifNonNull));
    return false;
}

/** @brief Describe the storage layout for scalar and array deletion.
 * @satisfies REQ-CPP23-7.2-01-L06
 */
struct DeleteLayout {
    uint64_t alignment; ///< Alignment of one element.
    uint64_t cookieSize; ///< Array prefix for elements with a destructor.
};

void emitDeleteFreeCall(const compiler::parse::DeleteExpr* de, uint32_t ptrSlot, const compiler::parse::Type& ptrT,
    DeleteLayout layout, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    std::unique_ptr<HIRIfStmt> ifFree   = makeNonNullIf(ptrSlot, ptrT);
    std::unique_ptr<HIRExpr> rawFreePtr = exprLocalRef(ptrSlot, ptrT);
    const bool useAlignedFree           = (layout.alignment > 16u);
    if (de->isArray && (layout.cookieSize != 0u)) {
        rawFreePtr = exprBinary(compiler::parse::BinaryOp::Sub, std::move(rawFreePtr),
            exprIntConst(static_cast<int64_t>(layout.cookieSize), exprU64Type()), ptrT);
    }
    const char* const alignedSym          = de->isArray ? "_ZdaPvSt11align_val_t" : "_ZdlPvSt11align_val_t";
    const char* const plainSym            = de->isArray ? "_ZdaPv" : "_ZdlPv";
    std::unique_ptr<HIRCallExpr> freeCall = exprCall(useAlignedFree ? alignedSym : plainSym, exprVoidType());
    freeCall->args.push_back(std::move(rawFreePtr));
    if (useAlignedFree) {
        freeCall->args.push_back(exprIntConst(static_cast<int64_t>(layout.alignment), exprU64Type()));
    }
    ifFree->thenStmts.push_back(exprStmt(std::move(freeCall)));
    stmts.push_back(std::move(ifFree));
}

} // namespace

std::unique_ptr<HIRExpr> lowerExprDynamicCast(ExprCtx& ctx, const compiler::parse::DynamicCastExpr* dc)
{
    compiler::parse::Type srcCore = dc->expr->richType;
    srcCore.isReference           = false;
    srcCore.pointerDepth          = 0;
    compiler::parse::Type dstCore = dc->targetType;
    dstCore.isReference           = false;
    dstCore.pointerDepth          = 0;
    if (dstCore.base == compiler::parse::BaseTypeKind::Void) {
        return lowerExprDynamicCastVoid(ctx, dc);
    }
    const std::string srcRttiSym = ensureTypeInfoGlobals(srcCore, *ctx.tu, *ctx.module, *ctx.emittedRtti, *ctx.abi);
    const std::string dstRttiSym = ensureTypeInfoGlobals(dstCore, *ctx.tu, *ctx.module, *ctx.emittedRtti, *ctx.abi);

    std::unique_ptr<HIRCallExpr> call = exprCall("__dynamic_cast", dc->targetType);
    call->type                        = compiler::parse::TypeKind::Int64;
    call->args.push_back(ctx.self->lowerExpr(dc->expr));
    call->args.push_back(exprGlobalAddr(srcRttiSym));
    call->args.push_back(exprGlobalAddr(dstRttiSym));
    call->args.push_back(exprIntConst(-1, exprI64Type()));
    return call;
}

std::unique_ptr<HIRExpr> lowerExprBuiltinVa(ExprCtx& ctx, const compiler::parse::BuiltinVaExpr* bva)
{
    auto lowerVaListPtr = [&](const compiler::parse::Expr* item) -> std::unique_ptr<HIRExpr> {
        return item->richType.isArray() ? ctx.self->lowerLValueAddr(item) : ctx.self->lowerExpr(item);
    };
    if (bva->kind == compiler::parse::VaBuiltinKind::Start) {
        std::unique_ptr<HIRVaStartExpr> node = std::make_unique<HIRVaStartExpr>();
        node->type                           = compiler::parse::TypeKind::Void;
        node->richType                       = exprVoidType();
        node->vaListAddr                     = lowerVaListPtr(bva->listExpr);
        return node;
    }
    if (bva->kind == compiler::parse::VaBuiltinKind::End) {
        return exprIntConst(0, exprVoidType());
    }
    if (bva->kind == compiler::parse::VaBuiltinKind::Copy) {
        std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
        seq->type                       = compiler::parse::TypeKind::Void;
        seq->richType                   = exprVoidType();
        ctx.self->emitCopyBytes(lowerVaListPtr(bva->listExpr), lowerVaListPtr(bva->secondExpr), 24u, seq->stmts);
        seq->result = exprIntConst(0, exprVoidType());
        return seq;
    }
    const compiler::parse::Type u64T = exprU64Type();
    const uint32_t apSlot            = declareExprTemp(ctx, "__va_ap_", u64T);
    const uint32_t addrSlot          = declareExprTemp(ctx, "__va_ptr_", u64T);
    const SysVParamABI vabi          = ctx.abi->classifySysVType(bva->targetType, ctx.tu);
    std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
    seq->type                        = bva->inferredType;
    seq->richType                    = bva->targetType;
    seq->stmts.push_back(exprVarDecl(apSlot, u64T, lowerVaListPtr(bva->listExpr)));
    seq->stmts.push_back(exprVarDecl(addrSlot, u64T));
    if (!vabi.isMemory && !vabi.isAggregate) {
        emitVaRegSaveArg(apSlot, addrSlot, vabi.argClass == SysVArgClass::SSE, *seq);
        const uint8_t ldSz = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, vabi.sizeBytes)));
        std::unique_ptr<HIRLoadMemExpr> resLd
            = exprLoadMem(exprLocalRef(addrSlot, u64T), bva->targetType, ldSz, bva->targetType.isSigned());
        resLd->type = bva->inferredType;
        seq->result = std::move(resLd);
        return seq;
    }
    const uint64_t alignedSz = (vabi.sizeBytes + 7u) & ~7u;
    emitVaOverflowAdvance(apSlot, addrSlot, (alignedSz == 0u) ? 8u : alignedSz, seq->stmts);
    seq->result = exprLocalRef(addrSlot, u64T);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprTypeid(ExprCtx& ctx, const compiler::parse::TypeidExpr* ti)
{
    if (!ti->isType && (ti->queryExpr != nullptr)) {
        compiler::parse::Type qT = ti->queryExpr->richType;
        qT.isReference           = false;
        qT.pointerDepth          = 0;
        const compiler::parse::StructDecl* sd
            = (qT.base == compiler::parse::BaseTypeKind::Struct) ? findStructDecl(*ctx.tu, qT.structName) : nullptr;
        if ((sd != nullptr) && sd->isPolymorphic) {
            std::unique_ptr<HIRExpr> objAddr  = ti->queryExpr->richType.isReference
                 ? ctx.self->lowerExpr(ti->queryExpr)
                 : ctx.self->lowerLValueAddr(ti->queryExpr);
            std::unique_ptr<HIRExpr> vptr     = exprLoadMem(std::move(objAddr), exprU64Type(), 8u, false);
            std::unique_ptr<HIRExpr> rttiSlot = exprBinary(
                compiler::parse::BinaryOp::Sub, std::move(vptr), exprIntConst(8, exprU64Type()), exprU64Type());
            return exprLoadMem(std::move(rttiSlot), ti->richType, 8u, false);
        }
    }
    const compiler::parse::Type targetT = ti->isType ? ti->queryType : ti->queryExpr->richType;
    std::unique_ptr<HIRGlobalAddrExpr> addr
        = exprGlobalAddr(ensureTypeInfoGlobals(targetT, *ctx.tu, *ctx.module, *ctx.emittedRtti, *ctx.abi));
    addr->richType = ti->richType;
    return addr;
}

std::unique_ptr<HIRExpr> lowerExprThrow(ExprCtx& ctx, const compiler::parse::ThrowExpr* th)
{
    if (th->isRethrow || (th->value == nullptr)) {
        return exprCall("__cxa_rethrow", exprVoidType());
    }
    compiler::parse::Type thrownT    = th->value->richType;
    thrownT.isReference              = false;
    thrownT.isRvalueRef              = false;
    thrownT.isConst                  = false;
    thrownT.isVolatile               = false;
    const uint64_t sz                = std::max<uint64_t>(1u, ctx.self->sizeOfType(thrownT));
    const std::string rttiSym        = ensureTypeInfoGlobals(thrownT, *ctx.tu, *ctx.module, *ctx.emittedRtti, *ctx.abi);
    const compiler::parse::Type u64T = exprU64Type();
    std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
    seq->type                        = compiler::parse::TypeKind::Void;
    seq->richType                    = exprVoidType();
    const uint32_t exSlot            = declareExprTemp(ctx, "__cxa_ex_", u64T);
    const bool isStructVal           = (thrownT.base == compiler::parse::BaseTypeKind::Struct) && !thrownT.isPointer();
    uint32_t tmpValSlot              = 0u;
    std::unique_ptr<HIRExpr> scalarVal;
    if (isStructVal) {
        tmpValSlot = declareExprTemp(ctx, "__throw_obj_", thrownT);
        seq->stmts.push_back(exprVarDecl(tmpValSlot, thrownT));
        ctx.self->emitCopyBytes(exprAddrOfLocal(tmpValSlot), ctx.self->lowerStructAddr(th->value), sz, seq->stmts);
    } else {
        scalarVal = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(th->value), thrownT);
    }
    std::unique_ptr<HIRCallExpr> allocCall = exprCall("__cxa_allocate_exception", u64T);
    allocCall->args.push_back(exprIntConst(static_cast<int64_t>(sz), u64T));
    seq->stmts.push_back(exprVarDecl(exSlot, u64T, std::move(allocCall)));
    std::string dtorSym;
    if (isStructVal) {
        const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, thrownT.structName);
        if ((sd != nullptr) && (sd->destructor != nullptr)) {
            dtorSym = ctx.abi->mangleDtorSymbol(*sd->destructor, CtorDtorVariant::Complete);
        }
        ctx.self->emitCopyBytes(exprLocalRef(exSlot, u64T), exprAddrOfLocal(tmpValSlot), sz, seq->stmts);
    } else {
        const uint8_t stSz = static_cast<uint8_t>(std::max<uint64_t>(1u, thrownT.scalarSizeBytes()));
        seq->stmts.push_back(exprStmt(exprStoreMem(exprLocalRef(exSlot, u64T), std::move(scalarVal), thrownT, stSz)));
    }
    std::unique_ptr<HIRCallExpr> throwCall = exprCall("__cxa_throw", exprVoidType());
    throwCall->args.push_back(exprLocalRef(exSlot, u64T));
    throwCall->args.push_back(exprGlobalAddr(rttiSym));
    throwCall->args.push_back(dtorSym.empty() ? std::unique_ptr<HIRExpr>(exprIntConst(0, u64T))
                                              : std::unique_ptr<HIRExpr>(exprGlobalAddr(dtorSym)));
    seq->result = std::move(throwCall);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprNew(ExprCtx& ctx, const compiler::parse::NewExpr* ne)
{
    const NewAllocInfo info = computeNewAllocInfo(ctx, ne);
    if (ne->isArray) {
        return lowerExprNewArray(ctx, ne, info);
    }
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = ne->richType;
    const uint32_t ptrSlot          = declareExprTemp(ctx, "__new_ptr_", ne->richType);
    std::unique_ptr<HIRExpr> ptrInit;
    if (ne->placementAddr != nullptr) {
        ptrInit = ne->placementAddr->richType.isArray() ? ctx.self->lowerLValueAddr(ne->placementAddr)
                                                        : ctx.self->lowerExpr(ne->placementAddr);
    } else {
        std::unique_ptr<HIRCallExpr> allocCall
            = exprCall(info.useAlignedAlloc ? "_ZnwmSt11align_val_t" : "_Znwm", ne->richType);
        allocCall->args.push_back(exprIntConst(static_cast<int64_t>(info.elemSz), exprU64Type()));
        if (info.useAlignedAlloc) {
            allocCall->args.push_back(exprIntConst(static_cast<int64_t>(info.elemAlign), exprU64Type()));
        }
        ptrInit = std::move(allocCall);
    }
    seq->stmts.push_back(exprVarDecl(ptrSlot, ne->richType, std::move(ptrInit)));
    if ((ne->allocType.base == compiler::parse::BaseTypeKind::Struct) && !ne->allocType.isPointer()) {
        emitNewScalarStructInit(ctx, ne, ptrSlot, info, seq->stmts);
    } else if (ne->args.size() == 1u) {
        const uint8_t stSz           = static_cast<uint8_t>((info.elemSz > 8u) ? 8u : info.elemSz);
        std::unique_ptr<HIRExpr> val = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(ne->args[0]), ne->allocType);
        seq->stmts.push_back(
            exprStmt(exprStoreMem(exprLocalRef(ptrSlot, ne->richType), std::move(val), ne->allocType, stSz)));
    } else {
        // Default-initialised scalar allocation.
    }
    seq->result = exprLocalRef(ptrSlot, ne->richType);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprDelete(ExprCtx& ctx, const compiler::parse::DeleteExpr* de)
{
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Void;
    seq->richType                   = exprVoidType();
    compiler::parse::Type ptrT      = de->operand->richType;
    ptrT.isReference                = false;
    compiler::parse::Type pointee   = ptrT;
    if (pointee.pointerDepth > 0) {
        --pointee.pointerDepth;
    }
    const uint32_t ptrSlot = declareExprTemp(ctx, "__del_ptr_", ptrT);
    seq->stmts.push_back(exprVarDecl(ptrSlot, ptrT, ctx.self->lowerExpr(de->operand)));
    bool usedDeletingDtor = false;
    DeleteLayout layout { pointee.scalarAlignBytes(), 0u };
    if ((pointee.base == compiler::parse::BaseTypeKind::Struct) && !pointee.isPointer()) {
        const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, pointee.structName);
        if ((sd != nullptr) && (sd->alignBytes > layout.alignment)) {
            layout.alignment = sd->alignBytes;
        }
        if (!de->isArray && (sd != nullptr)) {
            usedDeletingDtor = tryEmitDestroyingDelete(ctx, sd, ptrSlot, ptrT, seq->stmts);
        }
        if (!usedDeletingDtor && (sd != nullptr) && (sd->destructor != nullptr)) {
            layout.cookieSize = std::max<uint64_t>(8u, sd->alignBytes);
            usedDeletingDtor  = emitDeleteStructDtor(ctx, de, sd, ptrSlot, seq->stmts);
        }
    }
    if (!usedDeletingDtor) {
        emitDeleteFreeCall(de, ptrSlot, ptrT, layout, seq->stmts);
    }
    seq->result = exprIntConst(0, exprU64Type());
    return seq;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
