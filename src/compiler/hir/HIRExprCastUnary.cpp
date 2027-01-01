/**
 * @file HIRExprCastUnary.cpp
 * @brief Cast, unary, increment/decrement, member, subscript, and ternary lowering.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

std::unique_ptr<HIRExpr> lowerExprBitCast(ExprCtx& ctx, const compiler::parse::CastExpr* cast)
{
    compiler::parse::Type srcT = cast->expr->richType;
    srcT.isReference           = false;
    srcT.isRvalueRef           = false;
    compiler::parse::Type dstT = cast->targetType;
    dstT.isReference           = false;
    dstT.isRvalueRef           = false;
    const uint64_t srcSz       = std::max<uint64_t>(1u, ctx.self->sizeOfType(srcT));
    const uint64_t dstSz       = std::max<uint64_t>(1u, ctx.self->sizeOfType(dstT));
    const uint64_t tmpSz       = std::max(srcSz, dstSz);
    compiler::parse::Type tmpT = (dstSz >= srcSz) ? dstT : srcT;
    const uint32_t tmpSlot     = declareExprTemp(ctx, "__bitcast_", tmpT);
    if (ctx.func->localSizes[tmpSlot] < tmpSz) {
        ctx.func->localSizes[tmpSlot] = tmpSz;
    }
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = dstT.toTypeKind();
    seq->richType                   = dstT;
    seq->stmts.push_back(exprVarDecl(tmpSlot, tmpT));
    if ((srcT.base == compiler::parse::BaseTypeKind::Struct) && !srcT.isPointer()) {
        ctx.self->emitCopyBytes(exprAddrOfLocal(tmpSlot), ctx.self->lowerStructAddr(cast->expr), srcSz, seq->stmts);
    } else {
        const uint8_t stSz = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, srcSz)));
        seq->stmts.push_back(
            exprStmt(exprStoreMem(exprAddrOfLocal(tmpSlot), ctx.self->lowerExpr(cast->expr), srcT, stSz)));
    }
    if ((dstT.base == compiler::parse::BaseTypeKind::Struct) && !dstT.isPointer()) {
        seq->type   = compiler::parse::TypeKind::Int64;
        seq->result = exprAddrOfLocal(tmpSlot);
    } else {
        const uint8_t ldSz = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, dstSz)));
        seq->result        = exprLoadMem(exprAddrOfLocal(tmpSlot), dstT, ldSz, !dstT.isUnsigned());
    }
    return seq;
}

std::unique_ptr<HIRExpr> applyCastOffsetDelta(
    ExprCtx& ctx, std::unique_ptr<HIRExpr> addr, const compiler::parse::CastExpr* cast, bool nullCheck)
{
    if (cast->baseOffsetDelta != 0) {
        return ctx.self->adjustPtrStatic(std::move(addr), cast->baseOffsetDelta, nullCheck);
    }
    return ctx.self->adjustStructPtrConversion(std::move(addr), cast->expr->richType, cast->targetType, nullCheck);
}

std::unique_ptr<HIRExpr> lowerExprCastAggregate(ExprCtx& ctx, const compiler::parse::CastExpr* cast)
{
    const compiler::parse::StructDecl* cSd = findStructDecl(*ctx.tu, cast->richType.structName);
    const uint32_t tmpSlot                 = declareExprTemp(ctx, "__cast_agg_", cast->richType);
    std::unique_ptr<HIRSeqExpr> seq        = std::make_unique<HIRSeqExpr>();
    seq->type                              = compiler::parse::TypeKind::Int64;
    seq->richType                          = cast->richType;
    seq->stmts.push_back(exprVarDecl(tmpSlot, cast->richType));
    compiler::parse::MemberInit synMi;
    synMi.memberName = cast->richType.structName;
    synMi.value      = cast->expr;
    synMi.args.push_back(cast->expr);
    const compiler::parse::FunctionDecl* ctor = (cSd != nullptr) ? findMatchingBaseCtorDecl(cSd, &synMi) : nullptr;
    if (ctor != nullptr) {
        std::unique_ptr<HIRCallExpr> ccall
            = exprCall(ctx.abi->mangleCtorSymbol(*ctor, CtorDtorVariant::Complete), exprVoidType());
        ccall->args.push_back(exprAddrOfLocal(tmpSlot));
        ccall->callArgABIs.push_back(SysVParamABI {});
        if (!ctor->params.empty()) {
            const compiler::parse::Type& pT = ctor->params[0].richType;
            ccall->args.push_back(ctx.self->lowerArgForParam(cast->expr, pT));
            ccall->callArgABIs.push_back(ctx.self->classifyCallArgABI(pT));
        }
        seq->stmts.push_back(exprStmt(std::move(ccall)));
    } else if ((cSd != nullptr) && !cSd->hasUserDeclaredCtor && !cSd->isPolymorphic) {
        const compiler::parse::Type ptrT = exprU64Type();
        const uint32_t ptrSlot           = declareExprTemp(ctx, "__cast_aggp_", ptrT);
        seq->stmts.push_back(exprVarDecl(ptrSlot, ptrT, exprAddrOfLocal(tmpSlot)));
        ctx.self->emitAggregateInitToPtr(cSd, ptrSlot, { cast->expr }, seq->stmts);
    } else {
        // Unmatched aggregate cast leaves temporary default-initialised.
    }
    seq->result = exprAddrOfLocal(tmpSlot);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprCastArray(ExprCtx& ctx, const compiler::parse::CastExpr* cast)
{
    const uint32_t tmpSlot          = declareExprTemp(ctx, "__cast_arr_", cast->richType);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = cast->richType;
    seq->stmts.push_back(exprVarDecl(tmpSlot, cast->richType));
    ctx.self->emitZeroBytes(
        exprAddrOfLocal(tmpSlot), std::max<uint64_t>(1u, ctx.self->sizeOfType(cast->richType)), seq->stmts);
    compiler::parse::Type elemT = cast->richType;
    if (elemT.canonicalType.isValid() && (ctx.tu->typeSystem != nullptr)
        && (ctx.tu->typeSystem->kindOf(elemT.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
        elemT = ctx.tu->typeSystem->toLegacyType(ctx.tu->typeSystem->nodeOf(elemT.canonicalType.id).elementType);
    } else {
        elemT.arrayLength      = 0;
        elemT.isUnboundedArray = false;
        elemT.canonicalType    = compiler::parse::QualType {};
    }
    if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && !elemT.isPointer() && !elemT.isReference) {
        ctx.self->emitCopyBytes(exprAddrOfLocal(tmpSlot), ctx.self->lowerStructAddr(cast->expr),
            std::max<uint64_t>(1u, ctx.self->sizeOfType(elemT)), seq->stmts);
    } else {
        const uint8_t stSz
            = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
        std::unique_ptr<HIRExpr> val = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(cast->expr), elemT);
        seq->stmts.push_back(exprStmt(exprStoreMem(exprAddrOfLocal(tmpSlot), std::move(val), elemT, stSz)));
    }
    seq->result = exprAddrOfLocal(tmpSlot);
    return seq;
}

std::unique_ptr<HIRExpr> tryLowerStructOrArrayCast(ExprCtx& ctx, const compiler::parse::CastExpr* cast)
{
    const bool dstIsStruct = !cast->richType.isReference && !cast->richType.isPointer() && !cast->richType.isArray()
        && (cast->richType.base == compiler::parse::BaseTypeKind::Struct);
    if (dstIsStruct) {
        const bool srcIsStruct
            = (cast->expr->richType.base == compiler::parse::BaseTypeKind::Struct) && !cast->expr->richType.isPointer();
        std::unique_ptr<HIRExpr> addr = srcIsStruct ? ctx.self->lowerStructAddr(cast->expr) : nullptr;
        if (addr != nullptr) {
            addr           = applyCastOffsetDelta(ctx, std::move(addr), cast, false);
            addr->type     = compiler::parse::TypeKind::Int64;
            addr->richType = cast->richType;
            return addr;
        }
        return lowerExprCastAggregate(ctx, cast);
    }
    if (!cast->richType.isReference && !cast->richType.isPointer() && cast->richType.isArray()) {
        return lowerExprCastArray(ctx, cast);
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> tryLowerSpecialCast(ExprCtx& ctx, const compiler::parse::CastExpr* cast)
{
    if (cast->expr == nullptr) {
        return nullptr;
    }
    if (cast->kind == compiler::parse::CastKind::BitCast) {
        return lowerExprBitCast(ctx, cast);
    }
    if (cast->richType.isReference) {
        std::unique_ptr<HIRExpr> addr = ctx.self->lowerLValueAddr(cast->expr);
        if (addr != nullptr) {
            addr           = applyCastOffsetDelta(ctx, std::move(addr), cast, false);
            addr->type     = compiler::parse::TypeKind::Int64;
            addr->richType = cast->richType;
            return addr;
        }
    }
    return tryLowerStructOrArrayCast(ctx, cast);
}

int64_t findPureVirtualMethodOffset(ExprCtx& ctx, const compiler::parse::FunctionDecl* funcDecl)
{
    const compiler::parse::StructDecl* ownerSd = findStructDecl(*ctx.tu, funcDecl->ownerStruct);
    if (ownerSd == nullptr) {
        return 1;
    }
    for (size_t vi = 0u; vi < ownerSd->vtableMethods.size(); ++vi) {
        if (ownerSd->vtableMethods[vi] == funcDecl) {
            return static_cast<int64_t>((vi * 8u) + 1u);
        }
    }
    return 1;
}

std::string buildQualifiedMemberName(const compiler::parse::QualifiedRefExpr* qref)
{
    if (!qref->resolvedQualifiedName.empty()) {
        return qref->resolvedQualifiedName;
    }
    std::string full;
    for (size_t si = 0u; si < qref->scopes.size(); ++si) {
        full.append((si > 0u) ? "::" : "");
        full.append(qref->scopes[si]);
    }
    full.append(full.empty() ? qref->name : ("::" + qref->name));
    return full;
}

std::unique_ptr<HIRExpr> lowerMemberPointerAddressOf(ExprCtx& ctx, const compiler::parse::UnaryExpr* unary)
{
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(unary->operand);
    if (qref == nullptr) {
        return nullptr;
    }
    if (qref->resolvedFuncDecl != nullptr) {
        if (qref->resolvedFuncDecl->isPureVirtual) {
            return exprIntConst(findPureVirtualMethodOffset(ctx, qref->resolvedFuncDecl), unary->richType);
        }
        std::unique_ptr<HIRGlobalAddrExpr> gNode
            = exprGlobalAddr(ctx.abi->mangleItaniumSymbol(*qref->resolvedFuncDecl));
        gNode->richType = unary->richType;
        return gNode;
    }
    const std::string full                = buildQualifiedMemberName(qref);
    const size_t sep                      = full.rfind("::");
    const std::string clsName             = (sep != std::string::npos) ? full.substr(0u, sep) : std::string {};
    const std::string memName             = (sep != std::string::npos) ? full.substr(sep + 2u) : qref->name;
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, clsName);
    if (sd == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::StructField& f : sd->fields) {
        if (f.name == memName) {
            return exprIntConst(static_cast<int64_t>(f.offsetBytes), unary->richType);
        }
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> lowerExprOverloadedUnary(ExprCtx& ctx, const compiler::parse::UnaryExpr* unary)
{
    std::unique_ptr<HIRCallExpr> call = exprCall(ctx.abi->mangleItaniumSymbol(*unary->resolvedDecl), unary->richType);
    call->type                        = unary->inferredType;
    const bool passAddr               = unary->resolvedDecl->isMemberMethod
        || (!unary->resolvedDecl->params.empty() && unary->resolvedDecl->params[0].richType.isReference
            && unary->operand->isLValue);
    call->args.push_back(passAddr ? ctx.self->lowerLValueAddr(unary->operand) : ctx.self->lowerExpr(unary->operand));
    if (unary->richType.isReference
        && ((unary->richType.base != compiler::parse::BaseTypeKind::Struct) || unary->richType.isPointer())) {
        compiler::parse::Type valT = unary->richType;
        valT.isReference           = false;
        return exprLoadMem(std::move(call), valT, static_cast<uint8_t>(valT.scalarSizeBytes()), valT.isSigned());
    }
    return ctx.self->wrapCallAggregateReturn(std::move(call), unary->richType);
}

std::unique_ptr<HIRExpr> makeIncStepConst(const compiler::parse::Type& incValT, int64_t step)
{
    if (incValT.isFloatingPoint()) {
        std::unique_ptr<HIRFloatConst> fone = std::make_unique<HIRFloatConst>();
        fone->type                          = incValT.toTypeKind();
        fone->richType                      = incValT;
        fone->value                         = 1.0;
        fone->isFloat32                     = (incValT.base == compiler::parse::BaseTypeKind::Float32);
        return fone;
    }
    return exprIntConst(step, incValT);
}

std::unique_ptr<HIRExpr> lowerExprLocalIncDec(ExprCtx& ctx, const compiler::parse::IncDecExpr* inc,
    const compiler::parse::Type& incValT, int64_t step, uint32_t localIdx)
{
    const compiler::parse::BinaryOp binOp
        = inc->isIncrement ? compiler::parse::BinaryOp::Add : compiler::parse::BinaryOp::Sub;
    if (inc->isPrefix) {
        std::unique_ptr<HIRExpr> calc
            = exprBinary(binOp, exprLocalRef(localIdx, incValT), makeIncStepConst(incValT, step), incValT);
        return exprAssignLocal(localIdx, std::move(calc), incValT);
    }
    const uint32_t oldSlot          = declareExprTemp(ctx, "__post_old_", incValT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = incValT.toTypeKind();
    seq->richType                   = incValT;
    seq->stmts.push_back(exprVarDecl(oldSlot, incValT, exprLocalRef(localIdx, incValT)));
    std::unique_ptr<HIRExpr> calc
        = exprBinary(binOp, exprLocalRef(oldSlot, incValT), makeIncStepConst(incValT, step), incValT);
    seq->stmts.push_back(exprStmt(exprAssignLocal(localIdx, std::move(calc), incValT)));
    seq->result = exprLocalRef(oldSlot, incValT);
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprOverloadedIncDec(ExprCtx& ctx, const compiler::parse::IncDecExpr* inc)
{
    std::unique_ptr<HIRCallExpr> call = exprCall(ctx.abi->mangleItaniumSymbol(*inc->resolvedDecl), inc->richType);
    call->type                        = inc->inferredType;
    const bool freeRefParam = !inc->resolvedDecl->params.empty() && inc->resolvedDecl->params[0].richType.isReference
        && inc->operand->isLValue;
    const bool passAddr = inc->resolvedDecl->isMemberMethod || freeRefParam;
    call->args.push_back(passAddr ? ctx.self->lowerLValueAddr(inc->operand) : ctx.self->lowerExpr(inc->operand));
    if (!inc->isPrefix) {
        call->args.push_back(exprIntConst(0, exprI32Type()));
    }
    return ctx.self->wrapCallAggregateReturn(std::move(call), inc->richType);
}

std::unique_ptr<HIRExpr> decayArrayMemberAddr(std::unique_ptr<HIRExpr> addr, const compiler::parse::Type& type)
{
    if (addr != nullptr) {
        addr->type                 = compiler::parse::TypeKind::Int64;
        addr->richType             = type;
        addr->richType.isReference = false;
        addr->richType.isRvalueRef = false;
        addr->richType.arrayLength = 0;
        addr->richType.pointerDepth += 1;
        addr->richType.canonicalType = compiler::parse::QualType {};
    }
    return addr;
}

std::string resolveOverloadedSubscriptSym(const ExprCtx& ctx, const compiler::parse::SubscriptExpr* sub)
{
    if (sub->resolvedDecl != nullptr) {
        return ctx.abi->mangleItaniumSymbol(*sub->resolvedDecl);
    }
    const std::unordered_map<std::string, std::string>::const_iterator symIt
        = ctx.symbols->find(sub->resolvedOperatorSymbol);
    return (symIt != ctx.symbols->end()) ? symIt->second : sub->resolvedOperatorSymbol;
}

std::unique_ptr<HIRExpr> lowerExprOverloadedSubscript(ExprCtx& ctx, const compiler::parse::SubscriptExpr* sub)
{
    const bool isStaticSub            = (sub->resolvedDecl != nullptr) && !sub->resolvedDecl->isMemberMethod;
    std::unique_ptr<HIRCallExpr> call = exprCall(resolveOverloadedSubscriptSym(ctx, sub), sub->richType);
    call->type                        = sub->inferredType;
    std::unique_ptr<HIRExpr> baseEval;
    if (isStaticSub) {
        baseEval = ctx.self->lowerStructAddr(sub->base);
    } else {
        call->args.push_back(ctx.self->lowerLValueAddr(sub->base));
        call->callArgABIs.push_back(SysVParamABI {});
    }
    if (!sub->indices.empty()) {
        for (size_t idx = 0u; idx < sub->indices.size(); ++idx) {
            ctx.self->appendCallArgWithABI(*call, sub->indices[idx], sub->resolvedDecl, idx);
        }
    } else if (sub->index != nullptr) {
        ctx.self->appendCallArgWithABI(*call, sub->index, sub->resolvedDecl, 0u);
    } else {
        // No index arguments.
    }
    const bool loadScalarRef = sub->richType.isReference
        && ((sub->richType.base != compiler::parse::BaseTypeKind::Struct) || sub->richType.isPointer());
    std::unique_ptr<HIRExpr> res;
    if (loadScalarRef) {
        compiler::parse::Type valT = sub->richType;
        valT.isReference           = false;
        const uint8_t loadSz       = static_cast<uint8_t>(valT.scalarSizeBytes());
        res                        = exprLoadMem(std::move(call), valT, loadSz, valT.isSigned());
    } else {
        res = ctx.self->wrapCallAggregateReturn(std::move(call), sub->richType);
    }
    if (isStaticSub && (baseEval != nullptr)) {
        std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
        seq->type                       = res->type;
        seq->richType                   = res->richType;
        seq->stmts.push_back(exprStmt(std::move(baseEval)));
        seq->result = std::move(res);
        return seq;
    }
    return res;
}

struct TernaryArmSpec {
    const compiler::parse::StructDecl* targetStruct;
    uint32_t tmpSlot;
    const compiler::parse::Expr* arm;
    const compiler::parse::Type& targetType;
};

void emitNonTrivialTernaryArm(ExprCtx& ctx, const TernaryArmSpec& spec, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (dynamic_cast<const compiler::parse::ThrowExpr*>(spec.arm) != nullptr) {
        outStmts.push_back(exprStmt(ctx.self->lowerExpr(spec.arm)));
        return;
    }
    const bool useMove = !spec.arm->isLValue || spec.arm->richType.isRvalueRef;
    ctx.self->emitStructCopyOrMove(spec.targetStruct, exprAddrOfLocal(spec.tmpSlot),
        ctx.self->adjustStructPtrConversion(
            ctx.self->lowerStructAddr(spec.arm), spec.arm->richType, spec.targetType, false),
        useMove, outStmts);
}

std::unique_ptr<HIRExpr> lowerExprNonTrivialTernary(
    ExprCtx& ctx, const compiler::parse::TernaryExpr* tern, const compiler::parse::StructDecl* tSd)
{
    compiler::parse::Type tmpT = tern->richType;
    tmpT.isReference           = false;
    tmpT.isRvalueRef           = false;
    tmpT.isConst               = false;
    tmpT.isPointeeConst        = false;
    const uint32_t tmpSlot     = declareExprTemp(ctx, "__tern_tmp_", tmpT);
    ctx.self->registerTempDestructorIfExtended(tmpSlot, tmpT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = compiler::parse::TypeKind::Int64;
    seq->richType                   = tmpT;
    seq->stmts.push_back(exprVarDecl(tmpSlot, tmpT));
    std::unique_ptr<HIRIfStmt> ifStmt = std::make_unique<HIRIfStmt>();
    ifStmt->condition = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(tern->condition), exprBoolType());
    const TernaryArmSpec thenSpec { tSd, tmpSlot, tern->thenExpr, tern->richType };
    const TernaryArmSpec elseSpec { tSd, tmpSlot, tern->elseExpr, tern->richType };
    emitNonTrivialTernaryArm(ctx, thenSpec, ifStmt->thenStmts);
    emitNonTrivialTernaryArm(ctx, elseSpec, ifStmt->elseStmts);
    seq->stmts.push_back(std::move(ifStmt));
    std::unique_ptr<HIRAddrOfLocalExpr> outAddr = exprAddrOfLocal(tmpSlot);
    outAddr->richType                           = tmpT;
    seq->result                                 = std::move(outAddr);
    return seq;
}

} // namespace

std::unique_ptr<HIRExpr> lowerExprCast(ExprCtx& ctx, const compiler::parse::CastExpr* cast)
{
    std::unique_ptr<HIRExpr> special = tryLowerSpecialCast(ctx, cast);
    if (special != nullptr) {
        return special;
    }
    std::unique_ptr<HIRCastExpr> node = std::make_unique<HIRCastExpr>();
    node->type                        = cast->richType.toTypeKind();
    node->richType                    = cast->richType;
    node->richType.isReference        = false;
    node->richType.isRvalueRef        = false;
    std::unique_ptr<HIRExpr> inner    = ctx.self->lowerExpr(cast->expr);
    const bool needRefUnwrap          = (inner != nullptr) && inner->richType.isReference && !cast->richType.isReference
        && ((inner->richType.base != compiler::parse::BaseTypeKind::Struct) || inner->richType.isPointer());
    if (needRefUnwrap) {
        compiler::parse::Type valT = inner->richType;
        valT.isReference           = false;
        inner                      = ctx.self->wrapImplicitCast(std::move(inner), valT);
    }
    node->value = applyCastOffsetDelta(ctx, std::move(inner), cast, cast->targetType.isPointer());
    return node;
}

std::unique_ptr<HIRExpr> lowerExprUnary(ExprCtx& ctx, const compiler::parse::UnaryExpr* unary)
{
    if (unary->resolvedDecl != nullptr) {
        return lowerExprOverloadedUnary(ctx, unary);
    }
    if (unary->op == compiler::parse::UnaryOp::Plus) {
        return ctx.self->lowerExpr(unary->operand);
    }
    if (unary->op == compiler::parse::UnaryOp::AddressOf) {
        if (unary->richType.base == compiler::parse::BaseTypeKind::MemberPointer) {
            std::unique_ptr<HIRExpr> mp = lowerMemberPointerAddressOf(ctx, unary);
            if (mp != nullptr) {
                return mp;
            }
        }
        std::unique_ptr<HIRExpr> addr = ctx.self->lowerLValueAddr(unary->operand);
        if (addr != nullptr) {
            compiler::parse::Type ptrT = unary->richType;
            ptrT.isReference           = false;
            ptrT.isRvalueRef           = false;
            addr->richType             = ptrT;
        }
        return addr;
    }
    if (unary->op == compiler::parse::UnaryOp::Deref) {
        std::unique_ptr<HIRLoadMemExpr> load
            = exprLoadMem(ctx.self->derefScalarOrPtrRef(ctx.self->lowerExpr(unary->operand)), unary->richType,
                static_cast<uint8_t>(unary->richType.scalarSizeBytes()), unary->richType.isSigned());
        load->type       = unary->inferredType;
        load->isVolatile = unary->richType.isVolatile;
        return load;
    }
    std::unique_ptr<HIRUnaryExpr> node = std::make_unique<HIRUnaryExpr>();
    node->type                         = unary->inferredType;
    node->richType                     = unary->richType;
    node->op                           = unary->op;
    node->operand                      = ctx.self->derefScalarOrPtrRef(ctx.self->lowerExpr(unary->operand));
    if ((unary->op == compiler::parse::UnaryOp::LogicalNot) && (node->operand != nullptr)
        && node->operand->richType.isFloatingPoint()) {
        node->operand = ctx.self->wrapImplicitCast(std::move(node->operand), exprBoolType());
    }
    return node;
}

std::unique_ptr<HIRExpr> lowerExprIncDec(ExprCtx& ctx, const compiler::parse::IncDecExpr* inc)
{
    if (inc->resolvedDecl != nullptr) {
        return lowerExprOverloadedIncDec(ctx, inc);
    }
    compiler::parse::Type incValT = inc->richType;
    incValT.isReference           = false;
    int64_t step                  = 1;
    if (incValT.isPointer()) {
        compiler::parse::Type pointee = incValT;
        --pointee.pointerDepth;
        step = static_cast<int64_t>(ctx.self->sizeOfType(pointee));
        step = (step <= 0) ? 1 : step;
    }
    const auto* ref   = dynamic_cast<const compiler::parse::DeclRefExpr*>(inc->operand);
    uint32_t localIdx = 0u;
    if ((ref != nullptr) && ctx.self->findLocal(ref->name, localIdx) && !ref->richType.isReference) {
        return lowerExprLocalIncDec(ctx, inc, incValT, step, localIdx);
    }
    const compiler::parse::Type u64T    = exprU64Type();
    const uint32_t addrSlot             = declareExprTemp(ctx, "__inc_addr_", u64T);
    const uint32_t oldSlot              = declareExprTemp(ctx, "__inc_old_", incValT);
    std::unique_ptr<HIRLoadMemExpr> cur = exprLoadMem(
        exprLocalRef(addrSlot, u64T), incValT, static_cast<uint8_t>(incValT.scalarSizeBytes()), incValT.isSigned());
    cur->isVolatile = inc->operand->richType.isVolatile;
    const compiler::parse::BinaryOp binOp
        = inc->isIncrement ? compiler::parse::BinaryOp::Add : compiler::parse::BinaryOp::Sub;
    std::unique_ptr<HIRExpr> calc
        = exprBinary(binOp, exprLocalRef(oldSlot, incValT), makeIncStepConst(incValT, step), incValT);
    std::unique_ptr<HIRStoreMemExpr> store = exprStoreMem(
        exprLocalRef(addrSlot, u64T), std::move(calc), incValT, static_cast<uint8_t>(incValT.scalarSizeBytes()));
    store->isVolatile               = inc->operand->richType.isVolatile;
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = incValT.toTypeKind();
    seq->richType                   = incValT;
    seq->stmts.push_back(exprVarDecl(addrSlot, u64T, ctx.self->lowerLValueAddr(inc->operand)));
    seq->stmts.push_back(exprVarDecl(oldSlot, incValT, std::move(cur)));
    if (inc->isPrefix) {
        seq->result = std::move(store);
    } else {
        seq->stmts.push_back(exprStmt(std::move(store)));
        seq->result = exprLocalRef(oldSlot, incValT);
    }
    return seq;
}

std::unique_ptr<HIRExpr> lowerExprMember(ExprCtx& ctx, const compiler::parse::MemberExpr* mem)
{
    if (mem->hasConstValue) {
        std::unique_ptr<HIRIntConst> c = exprIntConst(mem->constValue, mem->richType);
        c->type                        = mem->inferredType;
        return c;
    }
    if (mem->isBitfield) {
        const uint8_t ldSz = static_cast<uint8_t>((mem->bitStorageSizeBytes > 0u) ? mem->bitStorageSizeBytes : 4u);
        std::unique_ptr<HIRLoadMemExpr> load = exprLoadMem(ctx.self->lowerLValueAddr(mem), exprU64Type(), ldSz, false);
        load->type                           = mem->inferredType;
        load->isVolatile                     = mem->richType.isVolatile;
        return ctx.self->emitExtractBitfield(std::move(load), mem->bitOffset, mem->bitWidth, mem->richType);
    }
    if (mem->richType.isArray()) {
        return decayArrayMemberAddr(ctx.self->lowerLValueAddr(mem), mem->richType);
    }
    const bool isStructRef = mem->richType.isReference && (mem->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !mem->richType.isPointer();
    if (isStructRef) {
        return ctx.self->lowerLValueAddr(mem);
    }
    compiler::parse::Type loadT          = mem->richType;
    loadT.isReference                    = false;
    loadT.isRvalueRef                    = false;
    std::unique_ptr<HIRLoadMemExpr> load = exprLoadMem(
        ctx.self->lowerLValueAddr(mem), loadT, static_cast<uint8_t>(loadT.scalarSizeBytes()), loadT.isSigned());
    load->type       = loadT.toTypeKind();
    load->isVolatile = loadT.isVolatile;
    return load;
}

std::unique_ptr<HIRExpr> lowerExprSubscript(ExprCtx& ctx, const compiler::parse::SubscriptExpr* sub)
{
    if ((sub->resolvedDecl != nullptr) || !sub->resolvedOperatorSymbol.empty()) {
        return lowerExprOverloadedSubscript(ctx, sub);
    }
    if (sub->richType.isArray()) {
        return decayArrayMemberAddr(ctx.self->lowerLValueAddr(sub), sub->richType);
    }
    std::unique_ptr<HIRLoadMemExpr> load = exprLoadMem(ctx.self->lowerLValueAddr(sub), sub->richType,
        static_cast<uint8_t>(sub->richType.scalarSizeBytes()), sub->richType.isSigned());
    load->type                           = sub->inferredType;
    load->isVolatile                     = sub->richType.isVolatile;
    return load;
}

std::unique_ptr<HIRExpr> lowerExprTernary(ExprCtx& ctx, const compiler::parse::TernaryExpr* tern)
{
    const bool isStructVal = (tern->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !tern->richType.isPointer() && !tern->richType.isArray();
    if (isStructVal && !tern->isLValue) {
        const compiler::parse::StructDecl* tSd = findStructDecl(*ctx.tu, tern->richType.structName);
        if ((tSd != nullptr) && ctx.abi->isNonTrivialForCalls(tSd, ctx.tu)) {
            return lowerExprNonTrivialTernary(ctx, tern, tSd);
        }
    }
    compiler::parse::Type valType        = tern->richType;
    valType.isReference                  = false;
    valType.isRvalueRef                  = false;
    std::unique_ptr<HIRTernaryExpr> node = std::make_unique<HIRTernaryExpr>();
    node->type                           = isStructVal ? compiler::parse::TypeKind::Int64 : valType.toTypeKind();
    node->richType                       = valType;
    node->condition = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(tern->condition), exprBoolType());
    if (isStructVal) {
        node->thenExpr = (dynamic_cast<const compiler::parse::ThrowExpr*>(tern->thenExpr) != nullptr)
            ? ctx.self->lowerExpr(tern->thenExpr)
            : ctx.self->adjustStructPtrConversion(
                  ctx.self->lowerStructAddr(tern->thenExpr), tern->thenExpr->richType, valType, false);
        node->elseExpr = (dynamic_cast<const compiler::parse::ThrowExpr*>(tern->elseExpr) != nullptr)
            ? ctx.self->lowerExpr(tern->elseExpr)
            : ctx.self->adjustStructPtrConversion(
                  ctx.self->lowerStructAddr(tern->elseExpr), tern->elseExpr->richType, valType, false);
    } else {
        node->thenExpr = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(tern->thenExpr), valType);
        node->elseExpr = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(tern->elseExpr), valType);
    }
    return node;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
