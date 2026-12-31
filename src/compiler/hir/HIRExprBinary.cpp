/**
 * @file HIRExprBinary.cpp
 * @brief Binary, overloaded operator, assignment, and pointer arithmetic lowering.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

compiler::parse::BinaryOp mapCompoundBinaryOp(compiler::parse::BinaryOp op)
{
    switch (op) {
    case compiler::parse::BinaryOp::CompoundSub:
        return compiler::parse::BinaryOp::Sub;
    case compiler::parse::BinaryOp::CompoundMul:
        return compiler::parse::BinaryOp::Mul;
    case compiler::parse::BinaryOp::CompoundDiv:
        return compiler::parse::BinaryOp::Div;
    case compiler::parse::BinaryOp::CompoundMod:
        return compiler::parse::BinaryOp::Mod;
    case compiler::parse::BinaryOp::CompoundBitAnd:
        return compiler::parse::BinaryOp::BitAnd;
    case compiler::parse::BinaryOp::CompoundBitOr:
        return compiler::parse::BinaryOp::BitOr;
    case compiler::parse::BinaryOp::CompoundBitXor:
        return compiler::parse::BinaryOp::BitXor;
    case compiler::parse::BinaryOp::CompoundShl:
        return compiler::parse::BinaryOp::Shl;
    case compiler::parse::BinaryOp::CompoundShr:
        return compiler::parse::BinaryOp::Shr;
    case compiler::parse::BinaryOp::CompoundAdd:
        return compiler::parse::BinaryOp::Add;
    default:
        return compiler::parse::BinaryOp::Add;
    }
}

std::unique_ptr<HIRExpr> buildCompoundRhsExpr(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary,
    std::unique_ptr<HIRExpr> curLhs, std::unique_ptr<HIRExpr> rhsVal)
{
    compiler::parse::Type lhsValT = binary->lhs->richType;
    lhsValT.isReference           = false;
    if (binary->op == compiler::parse::BinaryOp::Assign) {
        return ctx.self->wrapImplicitCast(std::move(rhsVal), lhsValT);
    }
    const compiler::parse::BinaryOp arith = mapCompoundBinaryOp(binary->op);
    if (((binary->op == compiler::parse::BinaryOp::CompoundAdd)
            || (binary->op == compiler::parse::BinaryOp::CompoundSub))
        && lhsValT.isPointer()) {
        compiler::parse::Type pointee = lhsValT;
        --pointee.pointerDepth;
        const uint64_t elemSz              = ctx.self->sizeOfType(pointee);
        std::unique_ptr<HIRExpr> scaledRhs = ctx.self->wrapImplicitCast(std::move(rhsVal), exprI64Type());
        if (elemSz > 1u) {
            scaledRhs = exprBinary(compiler::parse::BinaryOp::Mul, std::move(scaledRhs),
                exprIntConst(static_cast<int64_t>(elemSz), exprI64Type()), exprI64Type());
        }
        return exprBinary(arith, std::move(curLhs), std::move(scaledRhs), lhsValT);
    }
    compiler::parse::Type opCommonT = lhsValT;
    if (lhsValT.isFloatingPoint() || binary->rhs->richType.isFloatingPoint()) {
        const bool isWide = (lhsValT.base == compiler::parse::BaseTypeKind::Float64)
            || (lhsValT.base == compiler::parse::BaseTypeKind::LongDouble)
            || (binary->rhs->richType.base == compiler::parse::BaseTypeKind::Float64)
            || (binary->rhs->richType.base == compiler::parse::BaseTypeKind::LongDouble);
        opCommonT = isWide ? exprF64Type() : compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Float32);
    }
    std::unique_ptr<HIRExpr> comb = exprBinary(arith, ctx.self->wrapImplicitCast(std::move(curLhs), opCommonT),
        ctx.self->wrapImplicitCast(std::move(rhsVal), opCommonT), opCommonT);
    return ctx.self->wrapImplicitCast(std::move(comb), lhsValT);
}

std::unique_ptr<HIRExpr> lowerOverloadedBinArg(ExprCtx& ctx, const compiler::parse::FunctionDecl* opDecl,
    const compiler::parse::Expr* argExpr, size_t pIdx, SysVParamABI& outAbi)
{
    if (pIdx < opDecl->params.size()) {
        const compiler::parse::Type& pT = opDecl->params[pIdx].richType;
        outAbi                          = ctx.self->classifyCallArgABI(pT);
        return ctx.self->lowerArgForParam(argExpr, pT);
    }
    outAbi = ctx.abi->classifySysVType(argExpr->richType, ctx.tu);
    return ctx.self->lowerExpr(argExpr);
}

std::unique_ptr<HIRExpr> lowerOverloadedBinLhsMember(ExprCtx& ctx, const compiler::parse::Expr* effLhs)
{
    const bool lhsAddrReady
        = effLhs->richType.isReference && (dynamic_cast<const compiler::parse::SubscriptExpr*>(effLhs) == nullptr);
    if (lhsAddrReady) {
        return ctx.self->lowerExpr(effLhs);
    }
    if (effLhs->isLValue) {
        return ctx.self->lowerLValueAddr(effLhs);
    }
    compiler::parse::Type refPlaceholder;
    refPlaceholder.base        = compiler::parse::BaseTypeKind::Void;
    refPlaceholder.isReference = true;
    return ctx.self->lowerArgForParam(effLhs, refPlaceholder);
}

std::unique_ptr<HIRExpr> lowerOverloadedAssignSeq(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary,
    const compiler::parse::Expr* effLhs, const compiler::parse::Expr* effRhs)
{
    const compiler::parse::FunctionDecl* opDecl = binary->resolvedDecl;
    std::unique_ptr<HIRCallExpr> call = exprCall(ctx.abi->mangleItaniumSymbol(*opDecl), opDecl->returnRichType);
    SysVParamABI rhsAbi {};
    std::unique_ptr<HIRExpr> rhsArg
        = lowerOverloadedBinArg(ctx, opDecl, effRhs, opDecl->params.size() == 1u ? 0u : 1u, rhsAbi);
    if (rhsArg == nullptr) {
        rhsArg = exprIntConst(0, effRhs->richType);
    }
    compiler::parse::Type rhsSlotT = rhsArg->richType;
    if ((rhsArg->type == compiler::parse::TypeKind::Int64)
        && (rhsArg->richType.isReference || (rhsArg->richType.base == compiler::parse::BaseTypeKind::Struct))) {
        rhsSlotT = exprU64Type();
    } else {
        rhsSlotT.isReference = false;
        rhsSlotT.isRvalueRef = false;
    }
    const uint32_t rhsSlot                  = declareExprTemp(ctx, "__op_rhs_", rhsSlotT);
    std::unique_ptr<HIRSeqExpr> seq         = std::make_unique<HIRSeqExpr>();
    seq->type                               = call->type;
    seq->richType                           = call->richType;
    std::unique_ptr<HIRVarDeclStmt> saveRhs = exprVarDecl(rhsSlot, rhsSlotT, std::move(rhsArg));
    saveRhs->type                           = saveRhs->initializer->type;
    seq->stmts.push_back(std::move(saveRhs));
    SysVParamABI lhsAbi {};
    std::unique_ptr<HIRExpr> lhsArg = opDecl->isMemberMethod ? lowerOverloadedBinLhsMember(ctx, effLhs)
                                                             : lowerOverloadedBinArg(ctx, opDecl, effLhs, 0u, lhsAbi);
    call->args.push_back(std::move(lhsArg));
    call->callArgABIs.push_back(lhsAbi);
    call->args.push_back(exprLocalRef(rhsSlot, rhsSlotT));
    call->callArgABIs.push_back(rhsAbi);
    seq->result = ctx.self->wrapCallAggregateReturn(std::move(call), opDecl->returnRichType);
    return seq;
}

std::unique_ptr<HIRExpr> applySynthesizedCompare(
    ExprCtx& ctx, const compiler::parse::BinaryExpr* binary, std::unique_ptr<HIRExpr> resExpr)
{
    if (!binary->usesSynthesizedCompare) {
        return resExpr;
    }
    if (binary->synthesizedRelDecl == nullptr) {
        return exprBinary(
            binary->synthesizedCompareOp, std::move(resExpr), exprIntConst(0, exprI32Type()), exprBoolType());
    }
    const compiler::parse::Type ordT = binary->resolvedDecl->returnRichType;
    if (ctx.abi->classifySysVType(ordT, ctx.tu).isAggregate) {
        std::unique_ptr<HIRCallExpr> relCall
            = exprCall(ctx.abi->mangleItaniumSymbol(*binary->synthesizedRelDecl), exprBoolType());
        relCall->args.push_back(std::move(resExpr));
        relCall->args.push_back(exprIntConst(0, exprI32Type()));
        return relCall;
    }
    const uint32_t tmpOrd           = declareExprTemp(ctx, "__ord_tmp_", ordT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Bool;
    seq->richType                   = exprBoolType();
    seq->stmts.push_back(exprVarDecl(tmpOrd, ordT, std::move(resExpr)));
    std::unique_ptr<HIRCallExpr> relCall
        = exprCall(ctx.abi->mangleItaniumSymbol(*binary->synthesizedRelDecl), exprBoolType());
    relCall->args.push_back(exprAddrOfLocal(tmpOrd));
    relCall->args.push_back(exprIntConst(0, exprI32Type()));
    seq->result = std::move(relCall);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprOverloadedBinary(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary)
{
    const compiler::parse::FunctionDecl* opDecl = binary->resolvedDecl;
    const compiler::parse::Expr* effLhs         = binary->isRewrittenReversed ? binary->rhs : binary->lhs;
    const compiler::parse::Expr* effRhs         = binary->isRewrittenReversed ? binary->lhs : binary->rhs;
    const bool isAssignSeq                      = !binary->isRewrittenReversed
        && ((binary->op == compiler::parse::BinaryOp::Assign)
            || (binary->op >= compiler::parse::BinaryOp::CompoundAdd));
    if (isAssignSeq) {
        return lowerOverloadedAssignSeq(ctx, binary, effLhs, effRhs);
    }
    std::unique_ptr<HIRCallExpr> call = exprCall(ctx.abi->mangleItaniumSymbol(*opDecl), opDecl->returnRichType);
    SysVParamABI argAbi {};
    if (opDecl->isMemberMethod && (opDecl->params.size() == 1u)) {
        call->args.push_back(lowerOverloadedBinLhsMember(ctx, effLhs));
        call->callArgABIs.push_back(SysVParamABI {});
        call->args.push_back(lowerOverloadedBinArg(ctx, opDecl, effRhs, 0u, argAbi));
        call->callArgABIs.push_back(argAbi);
    } else {
        call->args.push_back(lowerOverloadedBinArg(ctx, opDecl, effLhs, 0u, argAbi));
        call->callArgABIs.push_back(argAbi);
        SysVParamABI rhsAbi {};
        call->args.push_back(lowerOverloadedBinArg(ctx, opDecl, effRhs, 1u, rhsAbi));
        call->callArgABIs.push_back(rhsAbi);
    }
    std::unique_ptr<HIRExpr> resExpr = ctx.self->wrapCallAggregateReturn(std::move(call), opDecl->returnRichType);
    resExpr                          = applySynthesizedCompare(ctx, binary, std::move(resExpr));
    if (binary->isRewrittenNegated) {
        std::unique_ptr<HIRUnaryExpr> notNode = std::make_unique<HIRUnaryExpr>();
        notNode->type                         = compiler::parse::TypeKind::Bool;
        notNode->richType                     = exprBoolType();
        notNode->op                           = compiler::parse::UnaryOp::LogicalNot;
        notNode->operand                      = std::move(resExpr);
        return notNode;
    }
    return resExpr;
}

bool isDirectCtorRhs(const compiler::parse::CallExpr* rhsCall)
{
    if ((rhsCall == nullptr) || !rhsCall->args.empty() || rhsCall->isLValue || rhsCall->richType.isReference) {
        return false;
    }
    return (rhsCall->resolvedDecl != nullptr) && rhsCall->resolvedDecl->isConstructor;
}

void emitStructDirectCtorAssign(ExprCtx& ctx, const compiler::parse::CallExpr* rhsCall, uint32_t dstSlot, uint64_t sz,
    std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const compiler::parse::Type ptrT = exprU64Type();
    *ctx.directStructDest            = exprLocalRef(dstSlot, ptrT);
    *ctx.directStructConsumed        = false;
    std::unique_ptr<HIRExpr> rhsExpr = ctx.self->lowerExpr(rhsCall);
    ctx.directStructDest->reset();
    if (*ctx.directStructConsumed) {
        stmts.push_back(exprStmt(std::move(rhsExpr)));
    } else {
        ctx.self->emitCopyBytes(exprLocalRef(dstSlot, ptrT), std::move(rhsExpr), sz, stmts);
    }
}

std::unique_ptr<HIRExpr> lowerExprStructAssign(
    ExprCtx& ctx, const compiler::parse::BinaryExpr* binary, const compiler::parse::Type& lvalT)
{
    const uint64_t sz                = ctx.self->sizeOfType(lvalT);
    const compiler::parse::Type ptrT = exprU64Type();
    std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
    seq->type                        = compiler::parse::TypeKind::Int64;
    seq->richType                    = ptrT;
    const auto* rhsInitList          = dynamic_cast<const compiler::parse::InitListExpr*>(binary->rhs);
    const bool isEmptyInit           = (rhsInitList != nullptr) && rhsInitList->elements.empty();
    const auto* rhsCall              = dynamic_cast<const compiler::parse::CallExpr*>(binary->rhs);
    const bool isDirectCtor          = isDirectCtorRhs(rhsCall);
    uint32_t srcSlot                 = 0u;
    if (!isEmptyInit && !isDirectCtor) {
        srcSlot = declareExprTemp(ctx, "__struct_assign_src_", ptrT);
        seq->stmts.push_back(exprVarDecl(srcSlot, ptrT, ctx.self->lowerStructAddr(binary->rhs)));
    }
    const uint32_t dstSlot = declareExprTemp(ctx, "__struct_assign_dst_", ptrT);
    seq->stmts.push_back(exprVarDecl(dstSlot, ptrT, ctx.self->lowerLValueAddr(binary->lhs)));
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, lvalT.structName);
    if (isEmptyInit) {
        ctx.self->emitZeroBytes(exprLocalRef(dstSlot, ptrT), sz, seq->stmts);
        if (sd != nullptr) {
            ctx.self->emitStructDefaultMemberInits(sd, dstSlot, 0u, {}, true, seq->stmts, true);
        }
    } else if (isDirectCtor) {
        emitStructDirectCtorAssign(ctx, rhsCall, dstSlot, sz, seq->stmts);
    } else if ((sd != nullptr) && ctx.abi->isNonTrivialForCalls(sd, ctx.tu)) {
        const bool preferMove = !binary->rhs->isLValue || binary->rhs->richType.isRvalueRef;
        ctx.self->emitStructCopyOrMoveAssign(
            sd, exprLocalRef(dstSlot, ptrT), exprLocalRef(srcSlot, ptrT), preferMove, seq->stmts);
    } else {
        ctx.self->emitCopyBytes(exprLocalRef(dstSlot, ptrT), exprLocalRef(srcSlot, ptrT), sz, seq->stmts);
    }
    seq->result = exprLocalRef(dstSlot, ptrT);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprBitfieldAssign(
    ExprCtx& ctx, const compiler::parse::BinaryExpr* binary, const compiler::parse::MemberExpr* lhsMem)
{
    const compiler::parse::Type ptrT        = exprU64Type();
    std::unique_ptr<HIRExpr> rhsInit        = ctx.self->lowerExpr(binary->rhs);
    compiler::parse::Type rhsT              = rhsInit->richType;
    rhsT.isReference                        = false;
    const uint32_t rhsSlot                  = declareExprTemp(ctx, "__bf_rhs_", rhsT);
    const uint32_t addrSlot                 = declareExprTemp(ctx, "__bf_addr_", ptrT);
    std::unique_ptr<HIRSeqExpr> seq         = std::make_unique<HIRSeqExpr>();
    seq->type                               = lhsMem->inferredType;
    seq->richType                           = lhsMem->richType;
    std::unique_ptr<HIRVarDeclStmt> saveRhs = exprVarDecl(rhsSlot, rhsT, std::move(rhsInit));
    saveRhs->type                           = saveRhs->initializer->type;
    seq->stmts.push_back(std::move(saveRhs));
    seq->stmts.push_back(exprVarDecl(addrSlot, ptrT, ctx.self->lowerLValueAddr(lhsMem)));
    if (binary->op == compiler::parse::BinaryOp::Assign) {
        seq->result = ctx.self->emitStoreBitfield(exprLocalRef(addrSlot, ptrT), lhsMem->bitStorageSizeBytes,
            lhsMem->bitOffset, lhsMem->bitWidth, lhsMem->richType, exprLocalRef(rhsSlot, rhsT));
        return seq;
    }
    compiler::parse::Type rawT {};
    rawT.base = (lhsMem->bitStorageSizeBytes == 8u) ? compiler::parse::BaseTypeKind::UInt64
                                                    : compiler::parse::BaseTypeKind::UInt32;
    std::unique_ptr<HIRLoadMemExpr> rawLoad
        = exprLoadMem(exprLocalRef(addrSlot, ptrT), rawT, static_cast<uint8_t>(lhsMem->bitStorageSizeBytes), false);
    std::unique_ptr<HIRExpr> curBf
        = ctx.self->emitExtractBitfield(std::move(rawLoad), lhsMem->bitOffset, lhsMem->bitWidth, lhsMem->richType);
    seq->result = ctx.self->emitStoreBitfield(exprLocalRef(addrSlot, ptrT), lhsMem->bitStorageSizeBytes,
        lhsMem->bitOffset, lhsMem->bitWidth, lhsMem->richType,
        buildCompoundRhsExpr(ctx, binary, std::move(curBf), exprLocalRef(rhsSlot, rhsT)));
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprAssignRhs(
    ExprCtx& ctx, const compiler::parse::BinaryExpr* binary, const compiler::parse::Type& lvalT)
{
    const bool isPlainArrAssign = (binary->op == compiler::parse::BinaryOp::Assign) && binary->rhs->richType.isArray()
        && !binary->rhs->richType.isPointer();
    std::unique_ptr<HIRExpr> rhsInit
        = isPlainArrAssign ? ctx.self->lowerLValueAddr(binary->rhs) : ctx.self->lowerExpr(binary->rhs);
    if (binary->op == compiler::parse::BinaryOp::Assign) {
        rhsInit = ctx.self->wrapImplicitCast(std::move(rhsInit), lvalT);
    }
    if (rhsInit != nullptr) {
        return rhsInit;
    }
    return exprIntConst(0, lvalT);
}

std::unique_ptr<HIRExpr> lowerExprLocalAssign(
    ExprCtx& ctx, const compiler::parse::BinaryExpr* binary, uint32_t localIdx)
{
    const bool decayArr = (binary->op == compiler::parse::BinaryOp::Assign) && binary->rhs->richType.isArray();
    std::unique_ptr<HIRExpr> rhsVal
        = decayArr ? ctx.self->lowerLValueAddr(binary->rhs) : ctx.self->lowerExpr(binary->rhs);
    std::unique_ptr<HIRAssignExpr> node = exprAssignLocal(localIdx,
        buildCompoundRhsExpr(ctx, binary, exprLocalRef(localIdx, binary->richType), std::move(rhsVal)),
        binary->richType);
    node->type                          = binary->inferredType;
    return node;
}

std::unique_ptr<HIRExpr> lowerExprMemoryAssign(
    ExprCtx& ctx, const compiler::parse::BinaryExpr* binary, const compiler::parse::Type& lvalT)
{
    const compiler::parse::Type ptrT = exprU64Type();
    std::unique_ptr<HIRExpr> rhsInit = lowerExprAssignRhs(ctx, binary, lvalT);
    compiler::parse::Type rhsSlotT   = rhsInit->richType;
    rhsSlotT.isReference             = false;
    rhsSlotT.isRvalueRef             = false;
    const bool isPtrAssign           = (binary->op == compiler::parse::BinaryOp::Assign)
        && (rhsInit->type == compiler::parse::TypeKind::Int64) && lvalT.isPointer();
    if (isPtrAssign) {
        rhsSlotT = lvalT;
    }
    const uint32_t rhsSlot                  = declareExprTemp(ctx, "__assign_rhs_", rhsSlotT);
    const uint32_t lhsSlot                  = declareExprTemp(ctx, "__assign_lhs_", ptrT);
    std::unique_ptr<HIRSeqExpr> seq         = std::make_unique<HIRSeqExpr>();
    seq->type                               = lvalT.toTypeKind();
    seq->richType                           = lvalT;
    std::unique_ptr<HIRVarDeclStmt> saveRhs = exprVarDecl(rhsSlot, rhsSlotT, std::move(rhsInit));
    saveRhs->type                           = saveRhs->initializer->type;
    seq->stmts.push_back(std::move(saveRhs));
    seq->stmts.push_back(exprVarDecl(lhsSlot, ptrT, ctx.self->lowerLValueAddr(binary->lhs)));
    std::unique_ptr<HIRExpr> storeVal = exprLocalRef(rhsSlot, rhsSlotT);
    if (binary->op != compiler::parse::BinaryOp::Assign) {
        std::unique_ptr<HIRLoadMemExpr> cur = exprLoadMem(
            exprLocalRef(lhsSlot, ptrT), lvalT, static_cast<uint8_t>(lvalT.scalarSizeBytes()), lvalT.isSigned());
        cur->isVolatile = lvalT.isVolatile;
        storeVal        = buildCompoundRhsExpr(ctx, binary, std::move(cur), std::move(storeVal));
    }
    std::unique_ptr<HIRStoreMemExpr> store = exprStoreMem(
        exprLocalRef(lhsSlot, ptrT), std::move(storeVal), lvalT, static_cast<uint8_t>(lvalT.scalarSizeBytes()));
    store->isVolatile = lvalT.isVolatile;
    seq->result       = std::move(store);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprAssign(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary)
{
    compiler::parse::Type lvalT = binary->lhs->richType;
    lvalT.isReference           = false;
    const bool isStructAssign   = (binary->op == compiler::parse::BinaryOp::Assign)
        && (lvalT.base == compiler::parse::BaseTypeKind::Struct) && !lvalT.isPointer() && !lvalT.isArray();
    if (isStructAssign) {
        return lowerExprStructAssign(ctx, binary, lvalT);
    }
    const auto* lhsRef = dynamic_cast<const compiler::parse::DeclRefExpr*>(binary->lhs);
    uint32_t localIdx  = 0u;
    if ((lhsRef != nullptr) && ctx.self->findLocal(lhsRef->name, localIdx) && !lhsRef->richType.isReference) {
        return lowerExprLocalAssign(ctx, binary, localIdx);
    }
    const auto* lhsMem = dynamic_cast<const compiler::parse::MemberExpr*>(binary->lhs);
    if ((lhsMem != nullptr) && lhsMem->isBitfield) {
        return lowerExprBitfieldAssign(ctx, binary, lhsMem);
    }
    return lowerExprMemoryAssign(ctx, binary, lvalT);
}

std::unique_ptr<HIRExpr> lowerExprPtrToMem(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary)
{
    std::unique_ptr<HIRExpr> addr = ctx.self->lowerLValueAddr(binary);
    const bool isStructVal        = (binary->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !binary->richType.isPointer() && !binary->richType.isReference;
    if (isStructVal || binary->richType.isArray()) {
        return addr;
    }
    const uint8_t ldSz = static_cast<uint8_t>(std::max<uint64_t>(1u, binary->richType.scalarSizeBytes()));
    std::unique_ptr<HIRLoadMemExpr> load
        = exprLoadMem(std::move(addr), binary->richType, ldSz, binary->richType.isSigned());
    load->type       = binary->inferredType;
    load->isVolatile = binary->richType.isVolatile;
    return load;
}

uint64_t pointerElemSize(ExprCtx& ctx, const compiler::parse::Type& ptrOrArrType)
{
    compiler::parse::Type pointee = ptrOrArrType;
    pointee.isReference           = false;
    pointee.isRvalueRef           = false;
    pointee.canonicalType         = compiler::parse::QualType {};
    if (pointee.isArray()) {
        pointee.arrayLength = 0;
    } else if (pointee.pointerDepth > 0u) {
        --pointee.pointerDepth;
    } else {
        // Non-pointer fallback.
    }
    return ctx.self->sizeOfType(pointee);
}

std::unique_ptr<HIRExpr> tryLowerPtrArithmetic(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary,
    std::unique_ptr<HIRExpr>& lhs, std::unique_ptr<HIRExpr>& rhs)
{
    const bool lhsPtrOrArr = binary->lhs->richType.isPointer() || binary->lhs->richType.isArray();
    const bool rhsPtrOrArr = binary->rhs->richType.isPointer() || binary->rhs->richType.isArray();
    const bool isAddOrSub
        = (binary->op == compiler::parse::BinaryOp::Add) || (binary->op == compiler::parse::BinaryOp::Sub);
    if (isAddOrSub && lhsPtrOrArr && !rhsPtrOrArr) {
        const uint64_t elemSz = pointerElemSize(ctx, binary->lhs->richType);
        if (elemSz > 1u) {
            rhs = exprBinary(compiler::parse::BinaryOp::Mul, std::move(rhs),
                exprIntConst(static_cast<int64_t>(elemSz), exprI64Type()), exprI64Type());
        }
        return nullptr;
    }
    if ((binary->op == compiler::parse::BinaryOp::Sub) && lhsPtrOrArr && rhsPtrOrArr) {
        const uint64_t elemSz = pointerElemSize(ctx, binary->lhs->richType);
        if (elemSz > 1u) {
            std::unique_ptr<HIRExpr> diff
                = exprBinary(compiler::parse::BinaryOp::Sub, std::move(lhs), std::move(rhs), exprI64Type());
            return exprBinary(compiler::parse::BinaryOp::Div, std::move(diff),
                exprIntConst(static_cast<int64_t>(elemSz), exprI64Type()), exprI64Type());
        }
    }
    return nullptr;
}

void promoteFloatBinaryOperands(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary, std::unique_ptr<HIRExpr>& lhs,
    std::unique_ptr<HIRExpr>& rhs)
{
    const compiler::parse::BaseTypeKind lb = binary->lhs->richType.base;
    const compiler::parse::BaseTypeKind rb = binary->rhs->richType.base;
    const bool lWide
        = (lb == compiler::parse::BaseTypeKind::Float64) || (lb == compiler::parse::BaseTypeKind::LongDouble);
    const bool rWide
        = (rb == compiler::parse::BaseTypeKind::Float64) || (rb == compiler::parse::BaseTypeKind::LongDouble);
    const compiler::parse::Type fpCommon
        = (lWide || rWide) ? exprF64Type() : compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Float32);
    lhs = ctx.self->wrapImplicitCast(std::move(lhs), fpCommon);
    rhs = ctx.self->wrapImplicitCast(std::move(rhs), fpCommon);
}

std::unique_ptr<HIRExpr> lowerExprLogicalBinary(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary)
{
    std::unique_ptr<HIRLogicalExpr> node = std::make_unique<HIRLogicalExpr>();
    node->type                           = compiler::parse::TypeKind::Bool;
    node->richType                       = binary->richType;
    node->isOr                           = (binary->op == compiler::parse::BinaryOp::LogicalOr);
    node->lhs                            = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(binary->lhs), exprBoolType());
    node->rhs                            = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(binary->rhs), exprBoolType());
    return node;
}

std::unique_ptr<HIRExpr> lowerBinaryOperand(ExprCtx& ctx, const compiler::parse::Expr* operand)
{
    return operand->richType.isArray() ? ctx.self->lowerLValueAddr(operand) : ctx.self->lowerExpr(operand);
}

std::unique_ptr<HIRExpr> tryLowerSpecialBinary(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary)
{
    const bool isPtrToMem
        = (binary->op == compiler::parse::BinaryOp::DotStar) || (binary->op == compiler::parse::BinaryOp::ArrowStar);
    if (isPtrToMem && (binary->resolvedDecl == nullptr)) {
        return lowerExprPtrToMem(ctx, binary);
    }
    if (binary->resolvedDecl != nullptr) {
        return lowerExprOverloadedBinary(ctx, binary);
    }
    if ((binary->op == compiler::parse::BinaryOp::LogicalAnd) || (binary->op == compiler::parse::BinaryOp::LogicalOr)) {
        return lowerExprLogicalBinary(ctx, binary);
    }
    if ((binary->op == compiler::parse::BinaryOp::Assign) || (binary->op >= compiler::parse::BinaryOp::CompoundAdd)) {
        return lowerExprAssign(ctx, binary);
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> lowerExprBinary(ExprCtx& ctx, const compiler::parse::BinaryExpr* binary)
{
    std::unique_ptr<HIRExpr> special = tryLowerSpecialBinary(ctx, binary);
    if (special != nullptr) {
        return special;
    }
    std::unique_ptr<HIRExpr> lhsExpr = lowerBinaryOperand(ctx, binary->lhs);
    std::unique_ptr<HIRExpr> rhsExpr = lowerBinaryOperand(ctx, binary->rhs);
    std::unique_ptr<HIRExpr> ptrDiff = tryLowerPtrArithmetic(ctx, binary, lhsExpr, rhsExpr);
    if (ptrDiff != nullptr) {
        return ptrDiff;
    }
    lhsExpr = ctx.self->derefScalarOrPtrRef(std::move(lhsExpr));
    rhsExpr = ctx.self->derefScalarOrPtrRef(std::move(rhsExpr));
    // [expr.arith.conv] Inspect the operands after lvalue conversion [conv.lval].
    if ((lhsExpr != nullptr) && (rhsExpr != nullptr)
        && (lhsExpr->richType.isFloatingPoint() || rhsExpr->richType.isFloatingPoint())) {
        promoteFloatBinaryOperands(ctx, binary, lhsExpr, rhsExpr);
    }
    std::unique_ptr<HIRBinaryExpr> node
        = exprBinary(binary->op, std::move(lhsExpr), std::move(rhsExpr), binary->richType);
    node->type = binary->inferredType;
    return node;
}

std::unique_ptr<HIRExpr> lowerExprLiteralsAndQueries(ExprCtx& ctx, const compiler::parse::Expr* expr)
{
    const auto* lit = dynamic_cast<const compiler::parse::IntLiteralExpr*>(expr);
    if (lit != nullptr) {
        std::unique_ptr<HIRIntConst> node = exprIntConst(lit->value, lit->richType);
        node->type                        = lit->inferredType;
        return node;
    }
    const auto* fl = dynamic_cast<const compiler::parse::FloatLiteralExpr*>(expr);
    if (fl != nullptr) {
        std::unique_ptr<HIRFloatConst> node = std::make_unique<HIRFloatConst>();
        node->type      = fl->isFloat32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64;
        node->richType  = fl->richType;
        node->value     = fl->value;
        node->isFloat32 = fl->isFloat32;
        return node;
    }
    const auto* bl = dynamic_cast<const compiler::parse::BoolLiteralExpr*>(expr);
    if (bl != nullptr) {
        std::unique_ptr<HIRBoolConst> node = std::make_unique<HIRBoolConst>();
        node->type                         = compiler::parse::TypeKind::Bool;
        node->richType                     = bl->richType;
        node->value                        = bl->value;
        return node;
    }
    if (dynamic_cast<const compiler::parse::NullLiteralExpr*>(expr) != nullptr) {
        compiler::parse::Type nullT {};
        nullT.base = compiler::parse::BaseTypeKind::NullPtr;
        return exprIntConst(0, nullT);
    }
    const auto* sl = dynamic_cast<const compiler::parse::StringLiteralExpr*>(expr);
    if (sl != nullptr) {
        std::unique_ptr<HIRGlobalAddrExpr> node = exprGlobalAddr(ctx.self->internString(*sl));
        node->richType                          = sl->richType;
        return node;
    }
    const auto* te = dynamic_cast<const compiler::parse::ThisExpr*>(expr);
    if (te != nullptr) {
        uint32_t thisIdx = 0u;
        ctx.self->findLocal("this", thisIdx);
        return exprLocalRef(thisIdx, te->richType);
    }
    return lowerExprCompileTimeQuery(expr);
}

} // namespace

std::unique_ptr<HIRExpr> lowerExprPart1(ExprCtx& ctx, const compiler::parse::Expr* expr)
{
    std::unique_ptr<HIRExpr> leaf = lowerExprLiteralsAndQueries(ctx, expr);
    if (leaf != nullptr) {
        return leaf;
    }
    const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(expr);
    if (ref != nullptr) {
        return lowerExprDeclRef(ctx, ref);
    }
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr);
    if (qref != nullptr) {
        return lowerExprQualRef(ctx, qref);
    }
    const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(expr);
    if (cast != nullptr) {
        return lowerExprCast(ctx, cast);
    }
    const auto* unary = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if (unary != nullptr) {
        return lowerExprUnary(ctx, unary);
    }
    const auto* inc = dynamic_cast<const compiler::parse::IncDecExpr*>(expr);
    if (inc != nullptr) {
        return lowerExprIncDec(ctx, inc);
    }
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(expr);
    if (mem != nullptr) {
        return lowerExprMember(ctx, mem);
    }
    const auto* sub = dynamic_cast<const compiler::parse::SubscriptExpr*>(expr);
    if (sub != nullptr) {
        return lowerExprSubscript(ctx, sub);
    }
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
    if (tern != nullptr) {
        return lowerExprTernary(ctx, tern);
    }
    const auto* binary = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    if (binary != nullptr) {
        return lowerExprBinary(ctx, binary);
    }
    return nullptr;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
