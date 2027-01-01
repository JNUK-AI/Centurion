/**
 * @file HIRExprLValue.cpp
 * @brief Lvalue address lowering, declaration references, and compile-time queries.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

const compiler::parse::StructField* findFieldInStruct(
    const compiler::parse::TranslationUnit& tu, const std::string& structName, const std::string& fieldName)
{
    for (const compiler::parse::StructDecl* sd : tu.structs) {
        if ((sd == nullptr) || sd->isForwardDecl || (sd->qualifiedName != structName)) {
            continue;
        }
        for (const compiler::parse::StructField& f : sd->fields) {
            if (f.name == fieldName) {
                return &f;
            }
        }
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> resolveImplicitThisFieldAddr(ExprCtx& ctx, const std::string& name)
{
    uint32_t thisIdx = 0u;
    if (!ctx.self->findLocal("this", thisIdx)) {
        return nullptr;
    }
    std::string curStruct           = *ctx.currentOwnerStruct;
    std::unique_ptr<HIRExpr> curPtr = exprLocalRef(thisIdx, exprU64Type());
    for (uint32_t depth = 0u; depth < 16u; ++depth) {
        const compiler::parse::StructField* f = findFieldInStruct(*ctx.tu, curStruct, name);
        if (f != nullptr) {
            std::unique_ptr<HIRExpr> fieldAddr = exprPtrPlusOff(std::move(curPtr), f->offsetBytes);
            if (f->type.isReference) {
                return exprLoadMem(std::move(fieldAddr), exprU64Type(), 8u, false);
            }
            return fieldAddr;
        }
        if (!curStruct.starts_with("__lambda_")) {
            break;
        }
        const compiler::parse::StructField* enc = findFieldInStruct(*ctx.tu, curStruct, "__enclosing_this");
        if ((enc == nullptr) || !enc->type.isPointer() || enc->type.structName.empty()) {
            break;
        }
        curPtr    = exprLoadMem(exprPtrPlusOff(std::move(curPtr), enc->offsetBytes), exprU64Type(), 8u, false);
        curStruct = enc->type.structName;
    }
    return nullptr;
}

std::string resolveScopedSymbol(const ExprCtx& ctx, const std::string& name)
{
    const std::unordered_map<std::string, std::string>::const_iterator git = ctx.globalSymbols->find(name);
    if (git != ctx.globalSymbols->end()) {
        return git->second;
    }
    const std::unordered_map<std::string, std::string>::const_iterator sit = ctx.symbols->find(name);
    if (sit != ctx.symbols->end()) {
        return sit->second;
    }
    if (ctx.activeFuncDecl == nullptr) {
        return name;
    }
    for (size_t n = ctx.activeFuncDecl->scopeNamespaces.size(); n > 0u; --n) {
        std::string prefix;
        if (ctx.activeFuncDecl->scopeNamespaces[n - 1u].find("::") != std::string::npos) {
            prefix = ctx.activeFuncDecl->scopeNamespaces[n - 1u] + "::";
        } else {
            for (size_t i = 0u; i < n; ++i) {
                prefix.append(ctx.activeFuncDecl->scopeNamespaces[i]);
                prefix.append("::");
            }
        }
        const std::unordered_map<std::string, std::string>::const_iterator qsit = ctx.symbols->find(prefix + name);
        if (qsit != ctx.symbols->end()) {
            return qsit->second;
        }
    }
    return name;
}

std::unique_ptr<HIRExpr> wrapGlobalAddrIfRef(const HIRModule& module, const std::string& sym, bool isRef)
{
    std::unique_ptr<HIRGlobalAddrExpr> node = exprGlobalAddr(sym, exprIsThreadLocalGlobal(module, sym));
    if (isRef) {
        return exprLoadMem(std::move(node), exprU64Type(), 8u, false);
    }
    return node;
}

std::unique_ptr<HIRExpr> lowerLValueDeclRefGlobalOrLocal(ExprCtx& ctx, const compiler::parse::DeclRefExpr* ref)
{
    if (!ref->resolvedGlobalName.empty()) {
        const std::unordered_map<std::string, std::string>::const_iterator gIt
            = ctx.globalSymbols->find(ref->resolvedGlobalName);
        if (gIt != ctx.globalSymbols->end()) {
            return exprGlobalAddr(gIt->second);
        }
    }
    const std::unordered_map<std::string, std::string>::const_iterator stIt = ctx.staticLocalSymbols->find(ref->name);
    if (stIt != ctx.staticLocalSymbols->end()) {
        return exprGlobalAddr(stIt->second, exprIsThreadLocalGlobal(*ctx.module, stIt->second));
    }
    uint32_t localIdx = 0u;
    if (ctx.self->findLocal(ref->name, localIdx)) {
        const bool inBounds  = localIdx < ctx.func->localRichTypes.size();
        const bool slotIsRef = inBounds && ctx.func->localRichTypes[localIdx].isReference;
        const bool isRefSlot = ref->richType.isReference || slotIsRef || ctx.self->isNonTrivialParamSlot(localIdx);
        return isRefSlot ? std::unique_ptr<HIRExpr>(exprLocalRef(localIdx, exprU64Type()))
                         : std::unique_ptr<HIRExpr>(exprAddrOfLocal(localIdx));
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> lowerLValueDeclRef(ExprCtx& ctx, const compiler::parse::DeclRefExpr* ref)
{
    std::unique_ptr<HIRExpr> res = lowerLValueDeclRefGlobalOrLocal(ctx, ref);
    if (res != nullptr) {
        return res;
    }
    const std::unordered_map<std::string, uint64_t>::const_iterator coroIt = ctx.coroFrameOffsets->find(ref->name);
    if (ctx.inCoroResume && (coroIt != ctx.coroFrameOffsets->end())) {
        return exprPtrPlusOff(exprLocalRef(ctx.coroFrameLocalIdx, exprU64Type()), coroIt->second);
    }
    std::unique_ptr<HIRExpr> fieldAddr = resolveImplicitThisFieldAddr(ctx, ref->name);
    if (fieldAddr != nullptr) {
        return fieldAddr;
    }
    if (ref->resolvedFuncDecl != nullptr) {
        return exprGlobalAddr(ctx.abi->mangleItaniumSymbol(*ref->resolvedFuncDecl));
    }
    return wrapGlobalAddrIfRef(*ctx.module, resolveScopedSymbol(ctx, ref->name), ref->richType.isReference);
}

std::unique_ptr<HIRExpr> lowerLValueQualRef(ExprCtx& ctx, const compiler::parse::QualifiedRefExpr* qref)
{
    if (qref->resolvedFuncDecl != nullptr) {
        return exprGlobalAddr(ctx.abi->mangleItaniumSymbol(*qref->resolvedFuncDecl));
    }
    const std::unordered_map<std::string, std::string>::const_iterator git
        = ctx.globalSymbols->find(qref->resolvedQualifiedName);
    const std::unordered_map<std::string, std::string>::const_iterator sit
        = ctx.symbols->find(qref->resolvedQualifiedName);
    std::string resolvedSym = qref->resolvedQualifiedName;
    if (git != ctx.globalSymbols->end()) {
        resolvedSym = git->second;
    } else if (sit != ctx.symbols->end()) {
        resolvedSym = sit->second;
    } else {
        // Keep qualified name unchanged.
    }
    return wrapGlobalAddrIfRef(*ctx.module, resolvedSym, qref->richType.isReference);
}

std::unique_ptr<HIRExpr> applyMemberFieldOffset(
    std::unique_ptr<HIRExpr> baseAddr, uint64_t offsetBytes, bool isReference)
{
    std::unique_ptr<HIRExpr> fieldAddr;
    if (offsetBytes == 0u) {
        if (baseAddr != nullptr) {
            baseAddr->type     = compiler::parse::TypeKind::Int64;
            baseAddr->richType = exprU64Type();
        }
        fieldAddr = std::move(baseAddr);
    } else {
        fieldAddr = exprPtrPlusOff(std::move(baseAddr), offsetBytes);
    }
    if (isReference && (fieldAddr != nullptr)) {
        return exprLoadMem(std::move(fieldAddr), exprU64Type(), 8u, false);
    }
    return fieldAddr;
}

std::unique_ptr<HIRExpr> lowerLValueMember(ExprCtx& ctx, const compiler::parse::MemberExpr* mem)
{
    std::unique_ptr<HIRExpr> baseAddr;
    if (mem->resolvedDecl != nullptr) {
        std::unique_ptr<HIRCallExpr> arrowCall
            = exprCall(ctx.abi->mangleItaniumSymbol(*mem->resolvedDecl), mem->resolvedDecl->returnRichType);
        arrowCall->type          = compiler::parse::TypeKind::Int64;
        const bool baseHoldsAddr = mem->base->richType.isReference
            && (dynamic_cast<const compiler::parse::SubscriptExpr*>(mem->base) == nullptr);
        arrowCall->args.push_back(
            baseHoldsAddr ? ctx.self->lowerExpr(mem->base) : ctx.self->lowerLValueAddr(mem->base));
        baseAddr = std::move(arrowCall);
    } else {
        const bool baseHoldsAddr = mem->isArrow
            || (mem->base->richType.isReference
                && (dynamic_cast<const compiler::parse::SubscriptExpr*>(mem->base) == nullptr));
        baseAddr = baseHoldsAddr ? ctx.self->lowerExpr(mem->base) : ctx.self->lowerLValueAddr(mem->base);
        if (mem->isArrow) {
            baseAddr = ctx.self->derefScalarOrPtrRef(std::move(baseAddr));
        }
        if (baseAddr == nullptr) {
            baseAddr = ctx.self->lowerExpr(mem->base);
        }
    }
    return applyMemberFieldOffset(std::move(baseAddr), mem->resolvedOffsetBytes, mem->richType.isReference);
}

std::unique_ptr<HIRExpr> lowerLValueOverloadedSubscript(ExprCtx& ctx, const compiler::parse::SubscriptExpr* sub)
{
    const bool isStaticSub = (sub->resolvedDecl != nullptr) && !sub->resolvedDecl->isMemberMethod;
    std::string sym        = sub->resolvedOperatorSymbol;
    if (sub->resolvedDecl != nullptr) {
        sym = ctx.abi->mangleItaniumSymbol(*sub->resolvedDecl);
    } else {
        const std::unordered_map<std::string, std::string>::const_iterator symIt
            = ctx.symbols->find(sub->resolvedOperatorSymbol);
        if (symIt != ctx.symbols->end()) {
            sym = symIt->second;
        }
    }
    std::unique_ptr<HIRCallExpr> call = exprCall(sym, sub->richType);
    call->type                        = compiler::parse::TypeKind::Int64;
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
        // No subscript index arguments.
    }
    std::unique_ptr<HIRExpr> wrapped = ctx.self->wrapCallAggregateReturn(std::move(call), sub->richType);
    if (isStaticSub && (baseEval != nullptr)) {
        std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
        seq->type                       = wrapped->type;
        seq->richType                   = wrapped->richType;
        seq->stmts.push_back(exprStmt(std::move(baseEval)));
        seq->result = std::move(wrapped);
        return seq;
    }
    return wrapped;
}

std::unique_ptr<HIRExpr> lowerLValueSubscript(ExprCtx& ctx, const compiler::parse::SubscriptExpr* sub)
{
    if ((sub->resolvedDecl != nullptr) || !sub->resolvedOperatorSymbol.empty()) {
        return lowerLValueOverloadedSubscript(ctx, sub);
    }
    const bool isCanonicalArray = (ctx.tu->typeSystem != nullptr) && sub->base->richType.canonicalType.isValid()
        && (ctx.tu->typeSystem->kindOf(sub->base->richType.canonicalType) == compiler::parse::TypeNodeKind::Array);
    std::unique_ptr<HIRExpr> basePtr = (sub->base->richType.isArray() || isCanonicalArray)
        ? ctx.self->lowerLValueAddr(sub->base)
        : ctx.self->derefScalarOrPtrRef(ctx.self->lowerExpr(sub->base));
    std::unique_ptr<HIRExpr> idxExpr = ctx.self->derefScalarOrPtrRef(ctx.self->lowerExpr(sub->index));
    compiler::parse::Type elemT      = sub->richType;
    elemT.isReference                = false;
    elemT.isRvalueRef                = false;
    const uint64_t elemSz            = ctx.self->sizeOfType(elemT);
    std::unique_ptr<HIRExpr> scaled  = std::move(idxExpr);
    if (elemSz > 1u) {
        scaled = exprBinary(compiler::parse::BinaryOp::Mul, std::move(scaled),
            exprIntConst(static_cast<int64_t>(elemSz), exprI64Type()), exprI64Type());
    }
    return exprBinary(compiler::parse::BinaryOp::Add, std::move(basePtr), std::move(scaled), exprU64Type());
}

std::unique_ptr<HIRExpr> lowerLValueCast(ExprCtx& ctx, const compiler::parse::CastExpr* cast)
{
    const bool isStruct        = cast->richType.base == compiler::parse::BaseTypeKind::Struct;
    const bool isAggKind       = (cast->kind == compiler::parse::CastKind::BitCast) || !cast->richType.isReference;
    const bool isAggType       = isStruct || cast->richType.isArray();
    const bool isStructArrCast = isAggKind && !cast->richType.isPointer() && isAggType;
    if (isStructArrCast) {
        return ctx.self->lowerExpr(cast);
    }
    const bool hasRef = (cast->expr != nullptr) && (cast->richType.isReference || cast->expr->richType.isReference);
    if (!hasRef) {
        return nullptr;
    }
    std::unique_ptr<HIRExpr> addr = ctx.self->lowerLValueAddr(cast->expr);
    if (addr == nullptr) {
        return nullptr;
    }
    return (cast->baseOffsetDelta != 0)
        ? ctx.self->adjustPtrStatic(std::move(addr), cast->baseOffsetDelta, false)
        : ctx.self->adjustStructPtrConversion(std::move(addr), cast->expr->richType, cast->targetType, false);
}

std::unique_ptr<HIRExpr> lowerLValueCastOrFallback(ExprCtx& ctx, const compiler::parse::Expr* expr)
{
    const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(expr);
    if (cast != nullptr) {
        return lowerLValueCast(ctx, cast);
    }
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        const bool isStructRet
            = (call->richType.base == compiler::parse::BaseTypeKind::Struct) && !call->richType.isPointer();
        if (call->richType.isReference || isStructRet) {
            return ctx.self->lowerExpr(call);
        }
    }
    const auto* binRef = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    if ((binRef != nullptr) && binRef->richType.isReference) {
        return ctx.self->lowerExpr(binRef);
    }
    const auto* unRef = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if ((unRef != nullptr) && unRef->richType.isReference) {
        return ctx.self->lowerExpr(unRef);
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> lowerLValueTernary(ExprCtx& ctx, const compiler::parse::TernaryExpr* tern)
{
    std::unique_ptr<HIRTernaryExpr> node = std::make_unique<HIRTernaryExpr>();
    node->type                           = compiler::parse::TypeKind::Int64;
    node->richType                       = exprU64Type();
    node->condition = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(tern->condition), exprBoolType());
    node->thenExpr  = ctx.self->lowerLValueAddr(tern->thenExpr);
    if (node->thenExpr == nullptr) {
        node->thenExpr = ctx.self->lowerStructAddr(tern->thenExpr);
    }
    node->elseExpr = ctx.self->lowerLValueAddr(tern->elseExpr);
    if (node->elseExpr == nullptr) {
        node->elseExpr = ctx.self->lowerStructAddr(tern->elseExpr);
    }
    return node;
}

std::unique_ptr<HIRExpr> lowerLValueUnaryDeref(ExprCtx& ctx, const compiler::parse::UnaryExpr* unary)
{
    if (unary->resolvedDecl != nullptr) {
        std::unique_ptr<HIRCallExpr> call
            = exprCall(ctx.abi->mangleItaniumSymbol(*unary->resolvedDecl), unary->richType);
        call->type = compiler::parse::TypeKind::Int64;
        call->args.push_back(ctx.self->lowerLValueAddr(unary->operand));
        return call;
    }
    return ctx.self->derefScalarOrPtrRef(ctx.self->lowerExpr(unary->operand));
}

bool exprIsCanonicalArray(const ExprCtx& ctx, const compiler::parse::Type& type)
{
    if (type.isArray()) {
        return true;
    }
    return (ctx.tu->typeSystem != nullptr) && type.canonicalType.isValid()
        && (ctx.tu->typeSystem->kindOf(type.canonicalType) == compiler::parse::TypeNodeKind::Array);
}

std::unique_ptr<HIRExpr> loadGlobalOrStaticSym(
    const HIRModule& module, const std::string& sym, const compiler::parse::DeclRefExpr* ref, bool checkTls)
{
    const bool isTls                        = checkTls && exprIsThreadLocalGlobal(module, sym);
    std::unique_ptr<HIRGlobalAddrExpr> addr = exprGlobalAddr(sym, isTls);
    if (ref->richType.isArray()
        || ((ref->richType.base == compiler::parse::BaseTypeKind::Struct) && !ref->richType.isPointer())) {
        return addr;
    }
    const uint8_t ldSz
        = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, ref->richType.scalarSizeBytes())));
    std::unique_ptr<HIRLoadMemExpr> load = exprLoadMem(std::move(addr), ref->richType, ldSz, ref->richType.isSigned());
    load->type                           = ref->inferredType;
    load->isVolatile                     = ref->richType.isVolatile;
    return load;
}

std::unique_ptr<HIRExpr> lowerExprLocalDeclRef(ExprCtx& ctx, const compiler::parse::DeclRefExpr* ref, uint32_t localIdx)
{
    const bool localIsRef = ref->richType.isReference
        || ((localIdx < ctx.func->localRichTypes.size()) && ctx.func->localRichTypes[localIdx].isReference);
    if (ref->richType.isArray()) {
        if (localIsRef) {
            std::unique_ptr<HIRLocalRef> ptrRef = exprLocalRef(localIdx, ref->richType);
            ptrRef->type                        = compiler::parse::TypeKind::Int64;
            return ptrRef;
        }
        std::unique_ptr<HIRAddrOfLocalExpr> addr = exprAddrOfLocal(localIdx);
        addr->richType                           = ref->richType;
        return addr;
    }
    const bool isStructVal
        = (ref->richType.base == compiler::parse::BaseTypeKind::Struct) && !ref->richType.isPointer();
    if ((localIsRef || ctx.self->isNonTrivialParamSlot(localIdx)) && !isStructVal) {
        compiler::parse::Type valT = ref->richType;
        valT.isReference           = false;
        valT.isRvalueRef           = false;
        return exprLoadMem(
            exprLocalRef(localIdx, exprU64Type()), valT, static_cast<uint8_t>(valT.scalarSizeBytes()), valT.isSigned());
    }
    std::unique_ptr<HIRLocalRef> node = exprLocalRef(localIdx, ref->richType);
    node->type                        = ref->inferredType;
    return node;
}

std::unique_ptr<HIRExpr> lowerExprCoroFrameRef(ExprCtx& ctx, const compiler::parse::DeclRefExpr* ref)
{
    const bool isStructVal = (ref->richType.base == compiler::parse::BaseTypeKind::Struct) && !ref->richType.isPointer()
        && !ref->richType.isReference;
    if (ref->richType.isArray() || isStructVal) {
        return ctx.self->lowerLValueAddr(ref);
    }
    std::unique_ptr<HIRLoadMemExpr> load = exprLoadMem(ctx.self->lowerLValueAddr(ref), ref->richType,
        static_cast<uint8_t>(ref->richType.scalarSizeBytes()), ref->richType.isSigned());
    load->type                           = ref->inferredType;
    return load;
}

std::unique_ptr<HIRExpr> lowerExprDeclRefFallback(ExprCtx& ctx, const compiler::parse::DeclRefExpr* ref)
{
    if (ctx.inCoroResume && ctx.coroFrameOffsets->contains(ref->name)) {
        return lowerExprCoroFrameRef(ctx, ref);
    }
    if (exprIsCanonicalArray(ctx, ref->richType)) {
        return ctx.self->lowerLValueAddr(ref);
    }
    if (ref->isLValue) {
        const bool isStructRef = ref->richType.isReference
            && (ref->richType.base == compiler::parse::BaseTypeKind::Struct) && !ref->richType.isPointer();
        if (isStructRef) {
            return ctx.self->lowerLValueAddr(ref);
        }
        compiler::parse::Type loadT          = ref->richType;
        loadT.isReference                    = false;
        std::unique_ptr<HIRLoadMemExpr> load = exprLoadMem(
            ctx.self->lowerLValueAddr(ref), loadT, static_cast<uint8_t>(loadT.scalarSizeBytes()), loadT.isSigned());
        load->isVolatile = loadT.isVolatile;
        return load;
    }
    if (!ref->hasConstValue) {
        if (ref->resolvedFuncDecl != nullptr) {
            return exprGlobalAddr(ctx.abi->mangleItaniumSymbol(*ref->resolvedFuncDecl));
        }
        const std::unordered_map<std::string, std::string>::const_iterator symIt = ctx.symbols->find(ref->name);
        if (symIt != ctx.symbols->end()) {
            return exprGlobalAddr(symIt->second);
        }
    }
    std::unique_ptr<HIRIntConst> cnode = exprIntConst(ref->constValue, ref->richType);
    cnode->type                        = ref->inferredType;
    return cnode;
}

} // namespace

std::unique_ptr<HIRExpr> lowerLValueAddrDispatch(ExprCtx& ctx, const compiler::parse::Expr* expr)
{
    const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(expr);
    if (ref != nullptr) {
        return lowerLValueDeclRef(ctx, ref);
    }
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr);
    if (qref != nullptr) {
        return lowerLValueQualRef(ctx, qref);
    }
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
    if (tern != nullptr) {
        return lowerLValueTernary(ctx, tern);
    }
    const auto* unary = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if ((unary != nullptr) && (unary->op == compiler::parse::UnaryOp::Deref)) {
        return lowerLValueUnaryDeref(ctx, unary);
    }
    const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    if ((bin != nullptr)
        && ((bin->op == compiler::parse::BinaryOp::DotStar) || (bin->op == compiler::parse::BinaryOp::ArrowStar))) {
        std::unique_ptr<HIRExpr> basePtr = (bin->op == compiler::parse::BinaryOp::DotStar)
            ? ctx.self->lowerLValueAddr(bin->lhs)
            : ctx.self->derefScalarOrPtrRef(ctx.self->lowerExpr(bin->lhs));
        return exprBinary(
            compiler::parse::BinaryOp::Add, std::move(basePtr), ctx.self->lowerExpr(bin->rhs), exprU64Type());
    }
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(expr);
    if (mem != nullptr) {
        return lowerLValueMember(ctx, mem);
    }
    const auto* sub = dynamic_cast<const compiler::parse::SubscriptExpr*>(expr);
    if (sub != nullptr) {
        return lowerLValueSubscript(ctx, sub);
    }
    return lowerLValueCastOrFallback(ctx, expr);
}

bool needsFloatOrBoolCast(const compiler::parse::Type& src, const compiler::parse::Type& dst)
{
    const bool srcFp = src.isFloatingPoint();
    const bool dstFp = dst.isFloatingPoint();
    if (srcFp != dstFp) {
        return true;
    }
    if (srcFp && dstFp && (src.base != dst.base)) {
        return true;
    }
    return srcFp && (dst.base == compiler::parse::BaseTypeKind::Bool);
}

std::unique_ptr<HIRExpr> unwrapRefLoadForCast(
    ExprCtx& ctx, std::unique_ptr<HIRExpr> expr, const compiler::parse::Type& targetType, bool& returnedStructLoad)
{
    compiler::parse::Type valT = expr->richType;
    valT.isReference           = false;
    const bool targetStruct    = (targetType.base == compiler::parse::BaseTypeKind::Struct) && !targetType.isPointer();
    const bool valStruct       = (valT.base == compiler::parse::BaseTypeKind::Struct) && !valT.isPointer();
    const uint64_t sz          = valStruct ? ctx.self->sizeOfType(targetType) : ctx.self->sizeOfType(valT);
    const uint8_t ldSz         = static_cast<uint8_t>((sz > 8u) ? 8u : ((sz == 0u) ? 1u : sz));
    std::unique_ptr<HIRLoadMemExpr> load
        = exprLoadMem(std::move(expr), targetStruct ? targetType : valT, ldSz, !targetStruct && valT.isSigned());
    if (targetStruct) {
        load->type = compiler::parse::TypeKind::Int64;
    }
    load->isVolatile   = valT.isVolatile;
    returnedStructLoad = targetStruct;
    return load;
}

std::unique_ptr<HIRExpr> lowerExprDeclRef(ExprCtx& ctx, const compiler::parse::DeclRefExpr* ref)
{
    if (!ref->resolvedGlobalName.empty()) {
        const std::unordered_map<std::string, std::string>::const_iterator gIt
            = ctx.globalSymbols->find(ref->resolvedGlobalName);
        if (gIt != ctx.globalSymbols->end()) {
            return loadGlobalOrStaticSym(*ctx.module, gIt->second, ref, false);
        }
    }
    const std::unordered_map<std::string, std::string>::const_iterator stIt = ctx.staticLocalSymbols->find(ref->name);
    if (stIt != ctx.staticLocalSymbols->end()) {
        return loadGlobalOrStaticSym(*ctx.module, stIt->second, ref, true);
    }
    uint32_t localIdx = 0u;
    if (ctx.self->findLocal(ref->name, localIdx)) {
        return lowerExprLocalDeclRef(ctx, ref, localIdx);
    }
    return lowerExprDeclRefFallback(ctx, ref);
}

std::unique_ptr<HIRExpr> lowerExprQualRef(ExprCtx& ctx, const compiler::parse::QualifiedRefExpr* qref)
{
    if (qref->isConceptId) {
        std::unique_ptr<HIRBoolConst> b = std::make_unique<HIRBoolConst>();
        b->type                         = compiler::parse::TypeKind::Bool;
        b->richType                     = qref->richType;
        b->value                        = qref->conceptValue;
        return b;
    }
    if (exprIsCanonicalArray(ctx, qref->richType)) {
        return ctx.self->lowerLValueAddr(qref);
    }
    if (qref->isLValue) {
        std::unique_ptr<HIRLoadMemExpr> load = exprLoadMem(ctx.self->lowerLValueAddr(qref), qref->richType,
            static_cast<uint8_t>(qref->richType.scalarSizeBytes()), qref->richType.isSigned());
        load->type                           = qref->inferredType;
        load->isVolatile                     = qref->richType.isVolatile;
        return load;
    }
    if (!qref->hasConstValue) {
        if (qref->resolvedFuncDecl != nullptr) {
            return exprGlobalAddr(ctx.abi->mangleItaniumSymbol(*qref->resolvedFuncDecl));
        }
        const std::string& qKey = qref->resolvedQualifiedName.empty() ? qref->name : qref->resolvedQualifiedName;
        const std::unordered_map<std::string, std::string>::const_iterator symIt = ctx.symbols->find(qKey);
        if (symIt != ctx.symbols->end()) {
            return exprGlobalAddr(symIt->second);
        }
    }
    std::unique_ptr<HIRIntConst> cnode = exprIntConst(qref->constValue, qref->richType);
    cnode->type                        = qref->inferredType;
    return cnode;
}

std::unique_ptr<HIRExpr> lowerExprCompileTimeQuery(const compiler::parse::Expr* expr)
{
    const auto* sz = dynamic_cast<const compiler::parse::SizeofExpr*>(expr);
    if (sz != nullptr) {
        return exprIntConst(static_cast<int64_t>(sz->computedSize), sz->richType);
    }
    const auto* nx = dynamic_cast<const compiler::parse::NoexceptExpr*>(expr);
    if (nx != nullptr) {
        std::unique_ptr<HIRBoolConst> node = std::make_unique<HIRBoolConst>();
        node->type                         = compiler::parse::TypeKind::Bool;
        node->richType                     = exprBoolType();
        node->value                        = nx->evaluatedValue;
        return node;
    }
    const auto* al = dynamic_cast<const compiler::parse::AlignofExpr*>(expr);
    if (al != nullptr) {
        return exprIntConst(static_cast<int64_t>(al->computedAlign), al->richType);
    }
    const auto* tt = dynamic_cast<const compiler::parse::TypeTraitExpr*>(expr);
    if (tt != nullptr) {
        return exprIntConst(tt->computedValue ? 1 : 0, tt->richType);
    }
    const auto* off = dynamic_cast<const compiler::parse::OffsetofExpr*>(expr);
    if (off != nullptr) {
        return exprIntConst(static_cast<int64_t>(off->computedOffset), off->richType);
    }
    return nullptr;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
