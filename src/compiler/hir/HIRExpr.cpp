/**
 * @file HIRExpr.cpp
 * @brief Core expression builders, lambda captures, call ABI, and LoweringState entry points.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

bool exprIsSmallIntOrBool(compiler::parse::BaseTypeKind base)
{
    switch (base) {
    case compiler::parse::BaseTypeKind::Bool:
    case compiler::parse::BaseTypeKind::Int8:
    case compiler::parse::BaseTypeKind::UInt8:
    case compiler::parse::BaseTypeKind::Int16:
    case compiler::parse::BaseTypeKind::UInt16:
    case compiler::parse::BaseTypeKind::Char8:
    case compiler::parse::BaseTypeKind::Char16:
        return true;
    default:
        return false;
    }
}

const compiler::parse::Expr* findExplicitLambdaCaptureInit(
    const compiler::parse::LambdaExpr* lam, const std::string& capName)
{
    for (const compiler::parse::LambdaCapture& lc : lam->captures) {
        if ((lc.name == capName) && (lc.initExpr != nullptr)) {
            return lc.initExpr;
        }
    }
    return nullptr;
}

bool lookupEnclosingCaptureType(ExprCtx& ctx, const std::string& capName, compiler::parse::Type& outType)
{
    uint32_t outerIdx = 0u;
    if (ctx.self->findLocal(capName, outerIdx)) {
        outType = ctx.func->localRichTypes[outerIdx];
        return true;
    }
    uint32_t thisIdx = 0u;
    if (!ctx.self->findLocal("this", thisIdx) || (thisIdx >= ctx.func->localRichTypes.size())) {
        return false;
    }
    const compiler::parse::StructDecl* outerSd = findStructDecl(*ctx.tu, ctx.func->localRichTypes[thisIdx].structName);
    if (outerSd == nullptr) {
        return false;
    }
    for (const compiler::parse::StructField& f : outerSd->fields) {
        if (f.name == capName) {
            outType = f.type;
            return true;
        }
    }
    return false;
}

struct LambdaCopyDst {
    uint32_t targetSlot = 0u;
    uint64_t fieldOff   = 0u;
    uint64_t sz         = 0u;
};

struct LambdaCapInfo {
    const compiler::parse::LambdaExpr* lam = nullptr;
    uint32_t targetSlot                    = 0u;
    const compiler::parse::StructField* sf = nullptr;
    size_t idx                             = 0u;
};

void emitLambdaStructCaptureCopy(ExprCtx& ctx, const LambdaCopyDst& dst, compiler::parse::DeclRefExpr& capRef,
    std::vector<std::unique_ptr<HIRStmt>>& stmtsOut)
{
    for (uint64_t off = 0u; off < dst.sz; off += 8u) {
        const uint8_t chunk              = static_cast<uint8_t>(((dst.sz - off) >= 8u) ? 8u : (dst.sz - off));
        std::unique_ptr<HIRExpr> srcBase = exprPtrPlusOff(ctx.self->lowerLValueAddr(&capRef), off);
        std::unique_ptr<HIRExpr> ld      = exprLoadMem(std::move(srcBase), exprU64Type(), chunk, false);
        std::unique_ptr<HIRExpr> dstBase = exprPtrPlusOff(exprAddrOfLocal(dst.targetSlot), dst.fieldOff + off);
        stmtsOut.push_back(exprStmt(exprStoreMem(std::move(dstBase), std::move(ld), exprU64Type(), chunk)));
    }
}

void emitExplicitLambdaCapture(ExprCtx& ctx, const compiler::parse::Expr* explicitInitExpr, bool byRef,
    const LambdaCopyDst& dst, std::vector<std::unique_ptr<HIRStmt>>& stmtsOut)
{
    compiler::parse::Type initT = explicitInitExpr->richType;
    initT.isReference           = false;
    const uint64_t initSz       = ctx.self->sizeOfType(initT);
    const uint64_t clampedSz    = (initSz > 8u) ? 8u : ((initSz == 0u) ? 1u : initSz);
    const uint8_t storeSz       = static_cast<uint8_t>(byRef ? 8u : clampedSz);
    std::unique_ptr<HIRExpr> val
        = byRef ? ctx.self->lowerLValueAddr(explicitInitExpr) : ctx.self->lowerExpr(explicitInitExpr);
    std::unique_ptr<HIRExpr> dstAddr = exprPtrPlusOff(exprAddrOfLocal(dst.targetSlot), dst.fieldOff);
    stmtsOut.push_back(exprStmt(exprStoreMem(std::move(dstAddr), std::move(val), initT, storeSz)));
}

void emitSingleLambdaCapture(ExprCtx& ctx, const LambdaCapInfo& cap, std::vector<std::unique_ptr<HIRStmt>>& stmtsOut)
{
    const std::string& capName = cap.lam->resolvedCaptureNames[cap.idx];
    const bool byRef
        = (cap.idx < cap.lam->resolvedCaptureByRef.size()) ? cap.lam->resolvedCaptureByRef[cap.idx] : false;
    const compiler::parse::Expr* explicitInitExpr = findExplicitLambdaCaptureInit(cap.lam, capName);
    LambdaCopyDst dst;
    dst.targetSlot = cap.targetSlot;
    dst.fieldOff   = cap.sf->offsetBytes;
    if (explicitInitExpr != nullptr) {
        emitExplicitLambdaCapture(ctx, explicitInitExpr, byRef, dst, stmtsOut);
        return;
    }
    compiler::parse::Type outerT {};
    if (!lookupEnclosingCaptureType(ctx, capName, outerT)) {
        return;
    }
    compiler::parse::DeclRefExpr capRef;
    capRef.name         = capName;
    capRef.richType     = outerT;
    capRef.inferredType = outerT.toTypeKind();
    capRef.isLValue     = !outerT.isArray();
    if (byRef) {
        std::unique_ptr<HIRExpr> dstAddr = exprPtrPlusOff(exprAddrOfLocal(cap.targetSlot), cap.sf->offsetBytes);
        stmtsOut.push_back(
            exprStmt(exprStoreMem(std::move(dstAddr), ctx.self->lowerLValueAddr(&capRef), exprU64Type(), 8u)));
        return;
    }
    dst.sz = ctx.self->sizeOfType(outerT);
    if ((outerT.base == compiler::parse::BaseTypeKind::Struct) && !outerT.isPointer() && (dst.sz > 0u)) {
        emitLambdaStructCaptureCopy(ctx, dst, capRef, stmtsOut);
        return;
    }
    compiler::parse::Type storeT     = outerT;
    storeT.isReference               = false;
    const uint64_t clampedSz         = (dst.sz > 8u) ? 8u : ((dst.sz == 0u) ? 1u : dst.sz);
    const uint8_t storeSz            = static_cast<uint8_t>(clampedSz);
    std::unique_ptr<HIRExpr> dstAddr = exprPtrPlusOff(exprAddrOfLocal(cap.targetSlot), cap.sf->offsetBytes);
    stmtsOut.push_back(exprStmt(exprStoreMem(std::move(dstAddr), ctx.self->lowerExpr(&capRef), storeT, storeSz)));
}

bool shouldConvertRefArg(const compiler::parse::Type& target, const compiler::parse::Type& source)
{
    const bool bothNonPtrArr = !target.isPointer() && !source.isPointer() && !target.isArray() && !source.isArray();
    const bool srcScalar     = source.isArithmetic() || (source.base == compiler::parse::BaseTypeKind::Enum);
    return bothNonPtrArr && target.isArithmetic() && srcScalar && (source.base != target.base);
}

std::unique_ptr<HIRExpr> tryLowerDirectRefArg(
    ExprCtx& ctx, const compiler::parse::Expr* argExpr, const compiler::parse::Type& paramType)
{
    if (returnsRefAddressExpr(argExpr)) {
        return ctx.self->adjustStructPtrConversion(ctx.self->lowerExpr(argExpr), argExpr->richType, paramType, false);
    }
    if (argExpr->isLValue || argExpr->richType.isArray()) {
        return ctx.self->adjustStructPtrConversion(
            ctx.self->lowerLValueAddr(argExpr), argExpr->richType, paramType, false);
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> lowerRefArgForParam(
    ExprCtx& ctx, const compiler::parse::Expr* argExpr, const compiler::parse::Type& paramType)
{
    // [dcl.init.ref] Materialise a converted temporary before binding a floating-point reference.
    compiler::parse::Type target = paramType;
    target.isReference           = false;
    target.isRvalueRef           = false;
    compiler::parse::Type source = argExpr->richType;
    source.isReference           = false;
    const bool convert           = shouldConvertRefArg(target, source);
    if (!convert) {
        std::unique_ptr<HIRExpr> direct = tryLowerDirectRefArg(ctx, argExpr, paramType);
        if (direct != nullptr) {
            return direct;
        }
    }
    const bool isStructVal = (argExpr->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !argExpr->richType.isPointer() && !argExpr->richType.isArray();
    if (isStructVal) {
        return ctx.self->adjustStructPtrConversion(
            ctx.self->lowerStructAddr(argExpr), argExpr->richType, paramType, false);
    }
    compiler::parse::Type tmpT      = convert ? target : argExpr->richType;
    tmpT.isReference                = false;
    const uint32_t tmpSlot          = declareExprTemp(ctx, "__reftmp_", tmpT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = exprU64Type();
    std::unique_ptr<HIRExpr> value  = ctx.self->lowerExpr(argExpr);
    if (convert) {
        value = ctx.self->wrapImplicitCast(ctx.self->derefScalarOrPtrRef(std::move(value)), target);
    }
    seq->stmts.push_back(exprVarDecl(tmpSlot, tmpT, std::move(value)));
    seq->result = exprAddrOfLocal(tmpSlot);
    return ctx.self->adjustStructPtrConversion(std::move(seq), argExpr->richType, paramType, false);
}

} // namespace

compiler::parse::Type exprU64Type()
{
    compiler::parse::Type t {};
    t.base = compiler::parse::BaseTypeKind::UInt64;
    return t;
}

compiler::parse::Type exprI64Type()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
}

compiler::parse::Type exprBoolType()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
}

compiler::parse::Type exprVoidType()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
}

compiler::parse::Type exprI32Type()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
}

compiler::parse::Type exprF64Type()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Float64);
}

std::unique_ptr<HIRIntConst> exprIntConst(int64_t val, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRIntConst> c = std::make_unique<HIRIntConst>();
    c->type                        = type.toTypeKind();
    c->richType                    = type;
    c->value                       = val;
    return c;
}

std::unique_ptr<HIRLocalRef> exprLocalRef(uint32_t slot, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRLocalRef> ref = std::make_unique<HIRLocalRef>();
    ref->type       = (type.isPointer() || type.isReference) ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    ref->richType   = type;
    ref->localIndex = slot;
    return ref;
}

std::unique_ptr<HIRAddrOfLocalExpr> exprAddrOfLocal(uint32_t slot)
{
    std::unique_ptr<HIRAddrOfLocalExpr> addr = std::make_unique<HIRAddrOfLocalExpr>();
    addr->type                               = compiler::parse::TypeKind::Int64;
    addr->richType                           = exprU64Type();
    addr->localIndex                         = slot;
    return addr;
}

std::unique_ptr<HIRGlobalAddrExpr> exprGlobalAddr(const std::string& sym, bool isTls)
{
    std::unique_ptr<HIRGlobalAddrExpr> node = std::make_unique<HIRGlobalAddrExpr>();
    node->type                              = compiler::parse::TypeKind::Int64;
    node->richType                          = exprU64Type();
    node->symbolName                        = sym;
    node->isThreadLocal                     = isTls;
    return node;
}

std::unique_ptr<HIRBinaryExpr> exprBinary(compiler::parse::BinaryOp op, std::unique_ptr<HIRExpr> lhs,
    std::unique_ptr<HIRExpr> rhs, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRBinaryExpr> bin = std::make_unique<HIRBinaryExpr>();
    bin->type     = (type.isPointer() || type.isReference) ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    bin->richType = type;
    bin->op       = op;
    bin->lhs      = std::move(lhs);
    bin->rhs      = std::move(rhs);
    return bin;
}

std::unique_ptr<HIRExpr> exprPtrPlusOff(std::unique_ptr<HIRExpr> base, uint64_t off)
{
    if (off == 0u) {
        return base;
    }
    return exprBinary(compiler::parse::BinaryOp::Add, std::move(base),
        exprIntConst(static_cast<int64_t>(off), exprU64Type()), exprU64Type());
}

std::unique_ptr<HIRLoadMemExpr> exprLoadMem(
    std::unique_ptr<HIRExpr> addr, const compiler::parse::Type& type, uint8_t sizeBytes, bool isSigned)
{
    std::unique_ptr<HIRLoadMemExpr> ld = std::make_unique<HIRLoadMemExpr>();
    ld->type      = (type.isPointer() || type.isReference) ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    ld->richType  = type;
    ld->address   = std::move(addr);
    ld->sizeBytes = sizeBytes;
    ld->isSigned  = isSigned;
    return ld;
}

std::unique_ptr<HIRStoreMemExpr> exprStoreMem(
    std::unique_ptr<HIRExpr> addr, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type, uint8_t sizeBytes)
{
    std::unique_ptr<HIRStoreMemExpr> st = std::make_unique<HIRStoreMemExpr>();
    st->type      = (type.isPointer() || type.isReference) ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    st->richType  = type;
    st->address   = std::move(addr);
    st->value     = std::move(val);
    st->sizeBytes = sizeBytes;
    return st;
}

std::unique_ptr<HIRAssignExpr> exprAssignLocal(
    uint32_t slot, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRAssignExpr> a = std::make_unique<HIRAssignExpr>();
    a->type       = (type.isPointer() || type.isReference) ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    a->richType   = type;
    a->localIndex = slot;
    a->value      = std::move(val);
    return a;
}

std::unique_ptr<HIRExprStmt> exprStmt(std::unique_ptr<HIRExpr> expr)
{
    std::unique_ptr<HIRExprStmt> es = std::make_unique<HIRExprStmt>();
    es->expr                        = std::move(expr);
    return es;
}

std::unique_ptr<HIRVarDeclStmt> exprVarDecl(
    uint32_t slot, const compiler::parse::Type& type, std::unique_ptr<HIRExpr> init)
{
    std::unique_ptr<HIRVarDeclStmt> decl = std::make_unique<HIRVarDeclStmt>();
    decl->localIndex                     = slot;
    decl->type        = (type.isPointer() || type.isReference) ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    decl->richType    = type;
    decl->initializer = std::move(init);
    return decl;
}

std::unique_ptr<HIRCallExpr> exprCall(const std::string& sym, const compiler::parse::Type& retType)
{
    std::unique_ptr<HIRCallExpr> call = std::make_unique<HIRCallExpr>();
    call->type = (retType.isPointer() || retType.isReference) ? compiler::parse::TypeKind::Int64 : retType.toTypeKind();
    call->richType     = retType;
    call->calleeSymbol = sym;
    return call;
}

uint32_t declareExprTemp(ExprCtx& ctx, const char* prefix, const compiler::parse::Type& type)
{
    return ctx.self->declareLocal(std::string(prefix) + std::to_string(ctx.func->localTypes.size()), type);
}

SysVAggregateABI exprToAggABI(const SysVParamABI& param)
{
    SysVAggregateABI out;
    out.isAggregate          = param.isAggregate;
    out.isMemory             = param.isMemory;
    out.isNonTrivialForCalls = param.isNonTrivialForCalls;
    out.sizeBytes            = param.sizeBytes;
    out.alignBytes           = param.alignBytes;
    out.eightbyteCount       = param.eightbyteCount;
    out.eightbytes[0]        = param.eightbytes[0];
    out.eightbytes[1]        = param.eightbytes[1];
    return out;
}

bool exprIsThreadLocalGlobal(const HIRModule& module, const std::string& sym)
{
    for (const HIRGlobal& g : module.globals) {
        if ((g.symbolName == sym) && ((g.section == SectionKind::TData) || (g.section == SectionKind::TBss))) {
            return true;
        }
    }
    return false;
}

std::unique_ptr<HIRExpr> LoweringState::lowerStructAddr(const compiler::parse::Expr* expr)
{
    if (expr == nullptr) {
        return nullptr;
    }
    if (expr->isLValue || (dynamic_cast<const compiler::parse::DeclRefExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::MemberExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::SubscriptExpr*>(expr) != nullptr)) {
        std::unique_ptr<HIRExpr> addr = lowerLValueAddr(expr);
        if (addr != nullptr) {
            return addr;
        }
    }
    return lowerExpr(expr);
}

std::pair<std::unique_ptr<HIRExpr>, compiler::parse::Type> LoweringState::lowerVariadicEllipsisArg(
    const compiler::parse::Expr* argExpr)
{
    compiler::parse::Type at = argExpr->richType;
    at.isReference           = false;
    if ((at.base == compiler::parse::BaseTypeKind::Float32) && !at.isPointer()) {
        const compiler::parse::Type dblT = exprF64Type();
        return { wrapImplicitCast(lowerExpr(argExpr), dblT), dblT };
    }
    if (!at.isPointer() && !at.isArray() && exprIsSmallIntOrBool(at.base)) {
        const compiler::parse::Type intT = exprI32Type();
        return { wrapImplicitCast(lowerExpr(argExpr), intT), intT };
    }
    if ((at.base == compiler::parse::BaseTypeKind::Struct) && !at.isPointer()) {
        return { lowerStructAddr(argExpr), at };
    }
    if (at.isArray() && !at.isPointer()) {
        compiler::parse::Type ptrT = at;
        ptrT.arrayLength           = 0;
        ++ptrT.pointerDepth;
        return { lowerLValueAddr(argExpr), ptrT };
    }
    return { lowerExpr(argExpr), at };
}

std::unique_ptr<HIRExpr> LoweringState::lowerArgForParam(
    const compiler::parse::Expr* argExpr, const compiler::parse::Type& paramType)
{
    ExprCtx ctx;
    ctx.self       = this;
    ctx.tu         = &tu_;
    ctx.func       = &func_;
    ctx.abi        = &abi_;
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(argExpr);
    if ((il != nullptr) && (paramType.base == compiler::parse::BaseTypeKind::Struct) && !paramType.isPointer()
        && (paramType.structName.rfind("std::initializer_list", 0) == 0)) {
        return lowerInitListArg(ctx, il, paramType);
    }
    if (!paramType.isReference) {
        const bool isStructVal = (paramType.base == compiler::parse::BaseTypeKind::Struct) && !paramType.isPointer()
            && !paramType.isArray();
        if (isStructVal) {
            return lowerByValueStructArg(ctx, argExpr, paramType);
        }
        return wrapImplicitCast(lowerExpr(argExpr), paramType);
    }
    return lowerRefArgForParam(ctx, argExpr, paramType);
}

SysVParamABI LoweringState::classifyCallArgABI(const compiler::parse::Type& paramType) const
{
    SysVParamABI argABI = abi_.classifySysVType(paramType, &tu_);
    if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
        argABI = SysVParamABI {};
    }
    return argABI;
}

void LoweringState::appendCallArgWithABI(HIRCallExpr& call, const compiler::parse::Expr* argExpr,
    const compiler::parse::FunctionDecl* calleeDecl, size_t paramIdx)
{
    if ((calleeDecl != nullptr) && (paramIdx < calleeDecl->params.size())) {
        const compiler::parse::Type& pT = calleeDecl->params[paramIdx].richType;
        call.args.push_back(lowerArgForParam(argExpr, pT));
        call.callArgABIs.push_back(classifyCallArgABI(pT));
    } else {
        call.args.push_back(lowerExpr(argExpr));
        call.callArgABIs.push_back(classifyCallArgABI(argExpr->richType));
    }
}

std::unique_ptr<HIRExpr> LoweringState::wrapCallAggregateReturn(
    std::unique_ptr<HIRCallExpr> call, const compiler::parse::Type& retType)
{
    const SysVParamABI retParamABI = abi_.classifySysVType(retType, &tu_);
    if (!retParamABI.isAggregate) {
        return call;
    }
    call->callReturnABI           = exprToAggABI(retParamABI);
    call->callHasSret             = call->callReturnABI.isMemory;
    compiler::parse::Type retObjT = retType;
    retObjT.isReference           = false;
    const uint32_t aggSlot        = declareLocal("__op_ret_" + std::to_string(func_.localTypes.size()), retObjT);
    registerTempDestructorIfExtended(aggSlot, retObjT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = retType;
    seq->stmts.push_back(exprVarDecl(aggSlot, retObjT));
    if (call->callHasSret) {
        call->args.insert(call->args.begin(), exprAddrOfLocal(aggSlot));
        if (!call->callArgABIs.empty()) {
            call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI {});
        }
    } else {
        call->aggRetDest = exprAddrOfLocal(aggSlot);
    }
    seq->stmts.push_back(exprStmt(std::move(call)));
    seq->result = exprAddrOfLocal(aggSlot);
    return seq;
}

void LoweringState::emitLambdaCaptures(
    const compiler::parse::LambdaExpr* lam, uint32_t targetSlot, std::vector<std::unique_ptr<HIRStmt>>& stmtsOut)
{
    const compiler::parse::StructDecl* sd = findStructDecl(tu_, lam->synthesizedStructName);
    if (sd == nullptr) {
        return;
    }
    ExprCtx ctx;
    ctx.self = this;
    ctx.tu   = &tu_;
    ctx.func = &func_;
    for (size_t idx = 0u; (idx < lam->resolvedCaptureNames.size()) && (idx < sd->fields.size()); ++idx) {
        const compiler::parse::Expr* explicitInit = findExplicitLambdaCaptureInit(lam, lam->resolvedCaptureNames[idx]);
        const bool byRef = (idx < lam->resolvedCaptureByRef.size()) ? lam->resolvedCaptureByRef[idx] : false;
        if ((explicitInit != nullptr) && byRef) {
            std::unique_ptr<HIRExpr> dstAddr = exprPtrPlusOff(exprAddrOfLocal(targetSlot), sd->fields[idx].offsetBytes);
            stmtsOut.push_back(
                exprStmt(exprStoreMem(std::move(dstAddr), lowerLValueAddr(explicitInit), explicitInit->richType, 8u)));
            continue;
        }
        LambdaCapInfo cap;
        cap.lam        = lam;
        cap.targetSlot = targetSlot;
        cap.sf         = &sd->fields[idx];
        cap.idx        = idx;
        emitSingleLambdaCapture(ctx, cap, stmtsOut);
    }
}

std::unique_ptr<HIRExpr> LoweringState::lowerLValueAddr(const compiler::parse::Expr* expr)
{
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        const bool isStructRet
            = (call->richType.base == compiler::parse::BaseTypeKind::Struct) && !call->richType.isPointer();
        return (call->richType.isReference || isStructRet) ? lowerExpr(call) : nullptr;
    }
    ExprCtx ctx;
    ctx.self               = this;
    ctx.tu                 = &tu_;
    ctx.module             = &module_;
    ctx.symbols            = &symbols_;
    ctx.globalSymbols      = &globalSymbols_;
    ctx.func               = &func_;
    ctx.abi                = &abi_;
    ctx.currentOwnerStruct = &currentOwnerStruct_;
    ctx.inCoroResume       = inCoroResume_;
    ctx.coroFrameLocalIdx  = coroFrameLocalIdx_;
    ctx.coroFrameOffsets   = &coroFrameOffsets_;
    ctx.activeFuncDecl     = activeFuncDecl_;
    ctx.staticLocalSymbols = &staticLocalSymbols_;
    return lowerLValueAddrDispatch(ctx, expr);
}

std::unique_ptr<HIRExpr> LoweringState::wrapImplicitCast(
    std::unique_ptr<HIRExpr> expr, const compiler::parse::Type& targetType)
{
    if ((expr == nullptr) || (expr->type == compiler::parse::TypeKind::Void)) {
        return expr;
    }
    if (expr->richType.isReference && !targetType.isReference && !expr->richType.isArray()) {
        ExprCtx ctx;
        ctx.self                = this;
        bool returnedStructLoad = false;
        expr                    = unwrapRefLoadForCast(ctx, std::move(expr), targetType, returnedStructLoad);
        if (returnedStructLoad) {
            return expr;
        }
    }
    if (needsFloatOrBoolCast(expr->richType, targetType)) {
        std::unique_ptr<HIRCastExpr> castNode = std::make_unique<HIRCastExpr>();
        castNode->type                        = targetType.toTypeKind();
        castNode->richType                    = targetType;
        castNode->value                       = std::move(expr);
        return castNode;
    }
    const compiler::parse::Type srcType = expr->richType;
    return adjustStructPtrConversion(std::move(expr), srcType, targetType, targetType.isPointer());
}

std::unique_ptr<HIRExpr> LoweringState::derefScalarOrPtrRef(std::unique_ptr<HIRExpr> expr)
{
    if ((expr != nullptr) && expr->richType.isReference && !expr->richType.isArray()
        && ((expr->richType.base != compiler::parse::BaseTypeKind::Struct) || expr->richType.isPointer())) {
        compiler::parse::Type valT = expr->richType;
        valT.isReference           = false;
        valT.isRvalueRef           = false;
        return wrapImplicitCast(std::move(expr), valT);
    }
    return expr;
}

std::unique_ptr<HIRExpr> LoweringState::lowerExpr(const compiler::parse::Expr* expr)
{
    ExprCtx ctx;
    ctx.self                       = this;
    ctx.tu                         = &tu_;
    ctx.module                     = &module_;
    ctx.symbols                    = &symbols_;
    ctx.globalSymbols              = &globalSymbols_;
    ctx.func                       = &func_;
    ctx.abi                        = &abi_;
    ctx.emittedRtti                = &emittedRtti_;
    ctx.currentOwnerStruct         = &currentOwnerStruct_;
    ctx.inCoroResume               = inCoroResume_;
    ctx.coroFrameLocalIdx          = coroFrameLocalIdx_;
    ctx.coroFrameOffsets           = &coroFrameOffsets_;
    ctx.activeFuncDecl             = activeFuncDecl_;
    ctx.directStructDest           = &directStructDest_;
    ctx.directStructConsumed       = &directStructConsumed_;
    ctx.staticLocalSymbols         = &staticLocalSymbols_;
    std::unique_ptr<HIRExpr> part1 = lowerExprPart1(ctx, expr);
    if (part1 != nullptr) {
        return part1;
    }
    std::unique_ptr<HIRExpr> part2 = lowerExprPart2(ctx, expr);
    if (part2 != nullptr) {
        return part2;
    }
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        return lowerExprCall(ctx, call);
    }
    const auto* ca = dynamic_cast<const compiler::parse::CoAwaitExpr*>(expr);
    if (ca != nullptr) {
        if ((ca->operand != nullptr) && (ca->richType.base != compiler::parse::BaseTypeKind::Void)) {
            return lowerExpr(ca->operand);
        }
        return exprIntConst(0, ca->richType);
    }
    const auto* cy = dynamic_cast<const compiler::parse::CoYieldExpr*>(expr);
    if (cy != nullptr) {
        if ((cy->value != nullptr) && (cy->richType.base != compiler::parse::BaseTypeKind::Void)) {
            return lowerExpr(cy->value);
        }
        return exprIntConst(0, cy->richType);
    }
    return nullptr;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
