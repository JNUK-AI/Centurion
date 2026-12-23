/**
 * @file HIRExpr.cpp
 * @brief Expression, call ABI, lambda capture, and lvalue-address HIR lowering.
 */
#include "HIRInternal.hpp"

namespace compiler::hir_detail {

std::unique_ptr<HIRExpr> LoweringState::lowerStructAddr(const Expr* expr)
{
    if (expr == nullptr) {
        return nullptr;
    }
    if (expr->isLValue || dynamic_cast<const DeclRefExpr*>(expr) != nullptr
        || dynamic_cast<const MemberExpr*>(expr) != nullptr
        || dynamic_cast<const SubscriptExpr*>(expr) != nullptr) {
        if (auto addr = lowerLValueAddr(expr)) {
            return addr;
        }
    }
    return lowerExpr(expr);
}

std::pair<std::unique_ptr<HIRExpr>, Type> LoweringState::lowerVariadicEllipsisArg(const Expr* argExpr)
{
    Type at = argExpr->richType;
    at.isReference = false;
    if (at.base == BaseTypeKind::Float32 && !at.isPointer()) {
        Type dblT = Type::fromTypeKind(TypeKind::Float64);
        return { wrapImplicitCast(lowerExpr(argExpr), dblT), dblT };
    }
    if (!at.isPointer() && !at.isArray()
        && (at.base == BaseTypeKind::Bool || at.base == BaseTypeKind::Int8
            || at.base == BaseTypeKind::UInt8 || at.base == BaseTypeKind::Int16
            || at.base == BaseTypeKind::UInt16 || at.base == BaseTypeKind::Char8
            || at.base == BaseTypeKind::Char16)) {
        Type intT = Type::fromTypeKind(TypeKind::Int32);
        return { wrapImplicitCast(lowerExpr(argExpr), intT), intT };
    }
    if (at.base == BaseTypeKind::Struct && !at.isPointer()) {
        return { lowerStructAddr(argExpr), at };
    }
    if (at.isArray() && !at.isPointer()) {
        Type ptrT = at;
        ptrT.arrayLength = 0;
        ++ptrT.pointerDepth;
        return { lowerLValueAddr(argExpr), ptrT };
    }
    return { lowerExpr(argExpr), at };
}

std::unique_ptr<HIRExpr> LoweringState::lowerArgForParam(const Expr* argExpr, const Type& paramType)
{
    if (const auto* il = dynamic_cast<const InitListExpr*>(argExpr);
        il != nullptr && paramType.base == BaseTypeKind::Struct && !paramType.isPointer()
        && paramType.structName.rfind("std::initializer_list", 0) == 0) {
        Type ilStructT = paramType;
        ilStructT.isReference = false;
        ilStructT.isRvalueRef = false;
        ilStructT.isConst = false;
        ilStructT.isPointeeConst = false;

        Type elemT = !il->elements.empty()
            ? il->elements[0]->richType
            : Type::fromTypeKind(TypeKind::Int32);
        if (const StructDecl* ilSd = findStructDecl(tu_, ilStructT.structName);
            ilSd != nullptr && !ilSd->fields.empty() && ilSd->fields[0].type.pointerDepth > 0) {
            elemT = ilSd->fields[0].type;
            --elemT.pointerDepth;
            elemT.isPointeeConst = false;
            elemT.isConst = false;
        }
        elemT.isReference = false;
        elemT.isRvalueRef = false;
        const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));

        auto seq = std::make_unique<HIRSeqExpr>();
        uint32_t arrSlot = 0;
        const uint64_t elemCount = static_cast<uint64_t>(il->elements.size());
        if (elemCount > 0) {
            Type arrT = elemT;
            arrT.arrayLength = elemCount;
            arrSlot = declareLocal("__init_arr_" + std::to_string(func_.localTypes.size()), arrT);
            auto arrDecl = std::make_unique<HIRVarDeclStmt>();
            arrDecl->localIndex = arrSlot;
            arrDecl->type = TypeKind::Int64;
            arrDecl->richType = arrT;
            seq->stmts.push_back(std::move(arrDecl));

            for (size_t i = 0; i < il->elements.size(); ++i) {
                auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                baseAddr->type = TypeKind::Int64;
                baseAddr->richType.base = BaseTypeKind::UInt64;
                baseAddr->localIndex = arrSlot;
                std::unique_ptr<HIRExpr> elemAddr = std::move(baseAddr);
                if (i > 0) {
                    auto off = std::make_unique<HIRIntConst>();
                    off->type = TypeKind::Int64;
                    off->richType.base = BaseTypeKind::UInt64;
                    off->value = static_cast<int64_t>(i * elemSz);
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType.base = BaseTypeKind::UInt64;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(elemAddr);
                    add->rhs = std::move(off);
                    elemAddr = std::move(add);
                }
                if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                    const StructDecl* elemSd = findStructDecl(tu_, elemT.structName);
                    if (elemSd != nullptr && abi_.isNonTrivialForCalls(elemSd, &tu_)) {
                        const bool preferMove = !il->elements[i]->isLValue || il->elements[i]->richType.isRvalueRef;
                        emitStructCopyOrMove(elemSd, std::move(elemAddr), lowerStructAddr(il->elements[i]), preferMove, seq->stmts);
                    } else {
                        emitCopyBytes(std::move(elemAddr), lowerStructAddr(il->elements[i]), elemSz, seq->stmts);
                    }
                    continue;
                }
                auto st = std::make_unique<HIRStoreMemExpr>();
                st->type = elemT.toTypeKind();
                st->richType = elemT;
                st->address = std::move(elemAddr);
                st->value = wrapImplicitCast(lowerExpr(il->elements[i]), elemT);
                st->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(st);
                seq->stmts.push_back(std::move(es));
            }
        }

        const uint32_t ilSlot = declareLocal("__init_list_" + std::to_string(func_.localTypes.size()), ilStructT);
        auto ilDecl = std::make_unique<HIRVarDeclStmt>();
        ilDecl->localIndex = ilSlot;
        ilDecl->type = TypeKind::Int64;
        ilDecl->richType = ilStructT;
        seq->stmts.push_back(std::move(ilDecl));

        // Field 0: const E* begin_
        {
            auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
            dstAddr->type = TypeKind::Int64;
            dstAddr->richType.base = BaseTypeKind::UInt64;
            dstAddr->localIndex = ilSlot;
            std::unique_ptr<HIRExpr> beginVal;
            if (elemCount > 0) {
                auto arrAddr = std::make_unique<HIRAddrOfLocalExpr>();
                arrAddr->type = TypeKind::Int64;
                arrAddr->richType.base = BaseTypeKind::UInt64;
                arrAddr->localIndex = arrSlot;
                beginVal = std::move(arrAddr);
            } else {
                auto nullPtr = std::make_unique<HIRIntConst>();
                nullPtr->type = TypeKind::Int64;
                nullPtr->richType.base = BaseTypeKind::UInt64;
                nullPtr->value = 0;
                beginVal = std::move(nullPtr);
            }
            auto stBegin = std::make_unique<HIRStoreMemExpr>();
            stBegin->type = TypeKind::Int64;
            stBegin->richType.base = BaseTypeKind::UInt64;
            stBegin->address = std::move(dstAddr);
            stBegin->value = std::move(beginVal);
            stBegin->sizeBytes = 8;
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(stBegin);
            seq->stmts.push_back(std::move(es));
        }

        // Field 1: size_t size_ at offset 8
        {
            auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
            dstAddr->type = TypeKind::Int64;
            dstAddr->richType.base = BaseTypeKind::UInt64;
            dstAddr->localIndex = ilSlot;
            auto off = std::make_unique<HIRIntConst>();
            off->type = TypeKind::Int64;
            off->richType.base = BaseTypeKind::UInt64;
            off->value = 8;
            auto add = std::make_unique<HIRBinaryExpr>();
            add->type = TypeKind::Int64;
            add->richType.base = BaseTypeKind::UInt64;
            add->op = BinaryOp::Add;
            add->lhs = std::move(dstAddr);
            add->rhs = std::move(off);

            auto szConst = std::make_unique<HIRIntConst>();
            szConst->type = TypeKind::Int64;
            szConst->richType.base = BaseTypeKind::UInt64;
            szConst->value = static_cast<int64_t>(elemCount);

            auto stSize = std::make_unique<HIRStoreMemExpr>();
            stSize->type = TypeKind::Int64;
            stSize->richType.base = BaseTypeKind::UInt64;
            stSize->address = std::move(add);
            stSize->value = std::move(szConst);
            stSize->sizeBytes = 8;
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(stSize);
            seq->stmts.push_back(std::move(es));
        }

        auto ilAddr = std::make_unique<HIRAddrOfLocalExpr>();
        ilAddr->type = TypeKind::Int64;
        ilAddr->richType.base = BaseTypeKind::UInt64;
        ilAddr->localIndex = ilSlot;
        // [System V AMD64 ABI §3.2.3] Return the initializer_list address for both reference and aggregate-by-value calls.
        seq->type = TypeKind::Int64;
        seq->richType.base = BaseTypeKind::UInt64;
        seq->result = std::move(ilAddr);
        return seq;
    }
    if (!paramType.isReference) {
        if (paramType.base == BaseTypeKind::Struct && !paramType.isPointer() && !paramType.isArray()) {
            const StructDecl* sd = findStructDecl(tu_, paramType.structName);
            if (sd != nullptr && abi_.isNonTrivialForCalls(sd, &tu_)) {
                // [ISO/IEC 14882:2024 §11.9.3] Pass prvalue struct temporary directly without redundant copy.
                if (!argExpr->isLValue && !argExpr->richType.isReference
                    && argExpr->richType.base == BaseTypeKind::Struct
                    && argExpr->richType.structName == paramType.structName) {
                    return lowerStructAddr(argExpr);
                }
                // [Itanium C++ ABI §3.1.1] Copy-construct non-trivial struct into caller temp and pass address.
                Type tmpT = paramType;
                tmpT.isConst = false;
                const uint32_t tmpSlot = declareLocal("__nt_arg_" + std::to_string(func_.localTypes.size()), tmpT);
                registerTempDestructorIfExtended(tmpSlot, tmpT);
                auto decl = std::make_unique<HIRVarDeclStmt>();
                decl->localIndex = tmpSlot;
                decl->type = tmpT.toTypeKind();
                decl->richType = tmpT;

                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Int64;
                seq->richType.base = BaseTypeKind::UInt64;
                seq->stmts.push_back(std::move(decl));

                // [Itanium C++ ABI §3.1.1] Prefer non-deleted move ctor for xvalue/rvalue arguments.
                const bool preferMove = argExpr->richType.isRvalueRef || !argExpr->isLValue;
                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                selfAddr->type = TypeKind::Int64;
                selfAddr->richType.base = BaseTypeKind::UInt64;
                selfAddr->localIndex = tmpSlot;
                emitStructCopyOrMove(sd, std::move(selfAddr), lowerStructAddr(argExpr), preferMove, seq->stmts);
                auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                outAddr->type = TypeKind::Int64;
                outAddr->richType.base = BaseTypeKind::UInt64;
                outAddr->localIndex = tmpSlot;
                seq->result = std::move(outAddr);
                return seq;
            }
            return lowerStructAddr(argExpr);
        }
        return wrapImplicitCast(lowerExpr(argExpr), paramType);
    }
    const bool returnsRefAddr = argExpr->richType.isReference
        && (dynamic_cast<const CallExpr*>(argExpr) != nullptr
            || dynamic_cast<const CastExpr*>(argExpr) != nullptr
            || dynamic_cast<const BinaryExpr*>(argExpr) != nullptr
            || dynamic_cast<const IncDecExpr*>(argExpr) != nullptr);
    if (returnsRefAddr) {
        return adjustStructPtrConversion(lowerExpr(argExpr), argExpr->richType, paramType, false);
    }
    // [ISO/IEC 14882:2024 §7.5.4.1] Named array expressions are lvalues and bind directly to T (&)[N].
    if (argExpr->isLValue || argExpr->richType.isArray()) {
        return adjustStructPtrConversion(lowerLValueAddr(argExpr), argExpr->richType, paramType, false);
    }
    if (argExpr->richType.base == BaseTypeKind::Struct && !argExpr->richType.isPointer() && !argExpr->richType.isArray()) {
        return adjustStructPtrConversion(lowerStructAddr(argExpr), argExpr->richType, paramType, false);
    }
    Type tmpT = argExpr->richType;
    tmpT.isReference = false;
    const uint32_t tmpSlot = declareLocal(
        "__reftmp_" + std::to_string(func_.localTypes.size()),
        tmpT);
    auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
    tmpDecl->localIndex = tmpSlot;
    tmpDecl->type = tmpT.toTypeKind();
    tmpDecl->richType = tmpT;
    tmpDecl->initializer = lowerExpr(argExpr);

    auto seq = std::make_unique<HIRSeqExpr>();
    seq->type = TypeKind::Int64;
    seq->richType.base = BaseTypeKind::UInt64;
    seq->stmts.push_back(std::move(tmpDecl));
    auto addr = std::make_unique<HIRAddrOfLocalExpr>();
    addr->type = TypeKind::Int64;
    addr->richType.base = BaseTypeKind::UInt64;
    addr->localIndex = tmpSlot;
    seq->result = std::move(addr);
    return adjustStructPtrConversion(std::move(seq), argExpr->richType, paramType, false);
}

SysVParamABI LoweringState::classifyCallArgABI(const Type& paramType) const
{
    SysVParamABI argABI = abi_.classifySysVType(paramType, &tu_);
    if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
        // [SysV AMD64 ABI §3.2.3] Pass non-trivial aggregates indirectly by pointer.
        argABI = SysVParamABI { };
    }
    return argABI;
}

void LoweringState::appendCallArgWithABI(
    HIRCallExpr& call,
    const Expr* argExpr,
    const FunctionDecl* calleeDecl,
    size_t paramIdx)
{
    if (calleeDecl != nullptr && paramIdx < calleeDecl->params.size()) {
        const Type& pT = calleeDecl->params[paramIdx].richType;
        call.args.push_back(lowerArgForParam(argExpr, pT));
        call.callArgABIs.push_back(classifyCallArgABI(pT));
    } else {
        call.args.push_back(lowerExpr(argExpr));
        call.callArgABIs.push_back(classifyCallArgABI(argExpr->richType));
    }
}

std::unique_ptr<HIRExpr> LoweringState::wrapCallAggregateReturn(
    std::unique_ptr<HIRCallExpr> call,
    const Type& retType)
{
    const SysVParamABI retParamABI = abi_.classifySysVType(retType, &tu_);
    if (!retParamABI.isAggregate) {
        return call;
    }
    SysVAggregateABI retAggABI;
    retAggABI.isAggregate = retParamABI.isAggregate;
    retAggABI.isMemory = retParamABI.isMemory;
    retAggABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
    retAggABI.sizeBytes = retParamABI.sizeBytes;
    retAggABI.alignBytes = retParamABI.alignBytes;
    retAggABI.eightbyteCount = retParamABI.eightbyteCount;
    retAggABI.eightbytes[0] = retParamABI.eightbytes[0];
    retAggABI.eightbytes[1] = retParamABI.eightbytes[1];
    call->callReturnABI = retAggABI;
    call->callHasSret = retAggABI.isMemory;

    Type retObjT = retType;
    retObjT.isReference = false;
    const uint32_t aggSlot = declareLocal("__op_ret_" + std::to_string(func_.localTypes.size()), retObjT);
    registerTempDestructorIfExtended(aggSlot, retObjT);
    auto seq = std::make_unique<HIRSeqExpr>();
    seq->type = TypeKind::Int64;
    seq->richType = retType;
    auto retDecl = std::make_unique<HIRVarDeclStmt>();
    retDecl->localIndex = aggSlot;
    retDecl->type = TypeKind::Int64;
    retDecl->richType = retObjT;
    seq->stmts.push_back(std::move(retDecl));

    auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
    retAddr->type = TypeKind::Int64;
    retAddr->richType.base = BaseTypeKind::UInt64;
    retAddr->localIndex = aggSlot;
    if (call->callHasSret) {
        call->args.insert(call->args.begin(), std::move(retAddr));
        if (!call->callArgABIs.empty()) {
            call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI { });
        }
    } else {
        call->aggRetDest = std::move(retAddr);
    }
    auto es = std::make_unique<HIRExprStmt>();
    es->expr = std::move(call);
    seq->stmts.push_back(std::move(es));

    auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
    outAddr->type = TypeKind::Int64;
    outAddr->richType.base = BaseTypeKind::UInt64;
    outAddr->localIndex = aggSlot;
    seq->result = std::move(outAddr);
    return seq;
}

void LoweringState::emitLambdaCaptures(
    const LambdaExpr* lam,
    uint32_t targetSlot,
    std::vector<std::unique_ptr<HIRStmt>>& stmtsOut)
{
    const StructDecl* sd = findStructDecl(tu_, lam->synthesizedStructName);
    if (sd == nullptr) {
        return;
    }
    for (size_t i = 0; i < lam->resolvedCaptureNames.size() && i < sd->fields.size(); ++i) {
        const std::string& capName = lam->resolvedCaptureNames[i];
        const bool byRef = (i < lam->resolvedCaptureByRef.size()) ? lam->resolvedCaptureByRef[i] : false;
        const StructField& sf = sd->fields[i];
        uint32_t outerIdx = 0;
        const Expr* explicitInitExpr = nullptr;
        for (const LambdaCapture& lc : lam->captures) {
            if (lc.name == capName && lc.initExpr != nullptr) {
                explicitInitExpr = lc.initExpr;
                break;
            }
        }
        if (explicitInitExpr != nullptr) {
            auto makeInitFieldAddr = [&](uint64_t extraOff) -> std::unique_ptr<HIRExpr> {
                auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                dstAddr->type = TypeKind::Int64;
                dstAddr->richType.base = BaseTypeKind::UInt64;
                dstAddr->localIndex = targetSlot;
                const uint64_t totalOff = sf.offsetBytes + extraOff;
                if (totalOff == 0) {
                    return dstAddr;
                }
                auto off = std::make_unique<HIRIntConst>();
                off->type = TypeKind::Int64;
                off->richType.base = BaseTypeKind::UInt64;
                off->value = static_cast<int64_t>(totalOff);
                auto add = std::make_unique<HIRBinaryExpr>();
                add->type = TypeKind::Int64;
                add->richType.base = BaseTypeKind::UInt64;
                add->op = BinaryOp::Add;
                add->lhs = std::move(dstAddr);
                add->rhs = std::move(off);
                return add;
            };
            Type initT = explicitInitExpr->richType;
            initT.isReference = false;
            const uint64_t initSz = sizeOfType(initT);
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = initT.toTypeKind();
            st->richType = initT;
            st->address = makeInitFieldAddr(0);
            st->value = byRef ? lowerLValueAddr(explicitInitExpr) : lowerExpr(explicitInitExpr);
            st->sizeBytes = static_cast<uint8_t>(byRef ? 8 : (initSz > 8 ? 8 : (initSz == 0 ? 1 : initSz)));
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            stmtsOut.push_back(std::move(es));
            continue;
        }
        Type outerT { };
        if (findLocal(capName, outerIdx)) {
            outerT = func_.localRichTypes[outerIdx];
        } else {
            // [ISO/IEC 14882:2024 §7.5.5.2] Initialize implicit member captures from enclosing `this`.
            bool foundField = false;
            uint32_t thisIdx = 0;
            if (findLocal("this", thisIdx) && thisIdx < func_.localRichTypes.size()) {
                const Type& thisT = func_.localRichTypes[thisIdx];
                if (const StructDecl* outerSd = findStructDecl(tu_, thisT.structName)) {
                    for (const StructField& f : outerSd->fields) {
                        if (f.name == capName) {
                            outerT = f.type;
                            foundField = true;
                            break;
                        }
                    }
                }
            }
            if (!foundField) {
                continue;
            }
        }
        DeclRefExpr capRef;
        capRef.name = capName;
        capRef.richType = outerT;
        capRef.inferredType = outerT.toTypeKind();
        capRef.isLValue = !outerT.isArray();

        auto makeFieldAddr = [&](uint64_t extraOff) -> std::unique_ptr<HIRExpr> {
            auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
            dstAddr->type = TypeKind::Int64;
            dstAddr->richType.base = BaseTypeKind::UInt64;
            dstAddr->localIndex = targetSlot;
            const uint64_t totalOff = sf.offsetBytes + extraOff;
            if (totalOff == 0) {
                return dstAddr;
            }
            auto off = std::make_unique<HIRIntConst>();
            off->type = TypeKind::Int64;
            off->richType.base = BaseTypeKind::UInt64;
            off->value = static_cast<int64_t>(totalOff);
            auto add = std::make_unique<HIRBinaryExpr>();
            add->type = TypeKind::Int64;
            add->richType.base = BaseTypeKind::UInt64;
            add->op = BinaryOp::Add;
            add->lhs = std::move(dstAddr);
            add->rhs = std::move(off);
            return add;
        };

        if (byRef) {
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = TypeKind::Int64;
            st->richType.base = BaseTypeKind::UInt64;
            st->address = makeFieldAddr(0);
            st->value = lowerLValueAddr(&capRef);
            st->sizeBytes = 8;
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            stmtsOut.push_back(std::move(es));
            continue;
        }

        const uint64_t sz = sizeOfType(outerT);
        if (outerT.base == BaseTypeKind::Struct && !outerT.isPointer() && sz > 0) {
            for (uint64_t w = 0; w < sz; w += 8) {
                const uint8_t chunk = static_cast<uint8_t>((sz - w >= 8) ? 8 : (sz - w));
                auto srcBase = lowerLValueAddr(&capRef);
                if (w > 0) {
                    auto off = std::make_unique<HIRIntConst>();
                    off->type = TypeKind::Int64;
                    off->richType.base = BaseTypeKind::UInt64;
                    off->value = static_cast<int64_t>(w);
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType.base = BaseTypeKind::UInt64;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(srcBase);
                    add->rhs = std::move(off);
                    srcBase = std::move(add);
                }
                auto ld = std::make_unique<HIRLoadMemExpr>();
                ld->type = TypeKind::Int64;
                ld->richType.base = BaseTypeKind::UInt64;
                ld->address = std::move(srcBase);
                ld->sizeBytes = chunk;
                ld->isSigned = false;

                auto st = std::make_unique<HIRStoreMemExpr>();
                st->type = TypeKind::Int64;
                st->richType.base = BaseTypeKind::UInt64;
                st->address = makeFieldAddr(w);
                st->value = std::move(ld);
                st->sizeBytes = chunk;
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(st);
                stmtsOut.push_back(std::move(es));
            }
            continue;
        }

        auto st = std::make_unique<HIRStoreMemExpr>();
        st->type = outerT.toTypeKind();
        st->richType = outerT;
        st->richType.isReference = false;
        st->address = makeFieldAddr(0);
        st->value = lowerExpr(&capRef);
        st->sizeBytes = static_cast<uint8_t>(sz > 8 ? 8 : (sz == 0 ? 1 : sz));
        auto es = std::make_unique<HIRExprStmt>();
        es->expr = std::move(st);
        stmtsOut.push_back(std::move(es));
    }
}

std::unique_ptr<HIRExpr> LoweringState::lowerLValueAddr(const Expr* expr)
{
    if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
        if (!ref->resolvedGlobalName.empty()) {
            if (const auto gIt = globalSymbols_.find(ref->resolvedGlobalName); gIt != globalSymbols_.end()) {
                auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                gNode->type = TypeKind::Int64;
                gNode->richType.base = BaseTypeKind::UInt64;
                gNode->symbolName = gIt->second;
                return gNode;
            }
        }
        if (const auto stIt = staticLocalSymbols_.find(ref->name); stIt != staticLocalSymbols_.end()) {
            auto gNode = std::make_unique<HIRGlobalAddrExpr>();
            gNode->type = TypeKind::Int64;
            gNode->richType.base = BaseTypeKind::UInt64;
            gNode->symbolName = stIt->second;
            for (const HIRGlobal& g : module_.globals) {
                if (g.symbolName == gNode->symbolName
                    && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                    gNode->isThreadLocal = true;
                    break;
                }
            }
            return gNode;
        }
        uint32_t localIdx = 0;
        if (findLocal(ref->name, localIdx)) {
            if (ref->richType.isReference
                || (localIdx < func_.localRichTypes.size() && func_.localRichTypes[localIdx].isReference)
                || isNonTrivialParamSlot(localIdx)) {
                auto node = std::make_unique<HIRLocalRef>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::UInt64;
                node->localIndex = localIdx;
                return node;
            }
            auto node = std::make_unique<HIRAddrOfLocalExpr>();
            node->type = TypeKind::Int64;
            node->richType.base = BaseTypeKind::UInt64;
            node->localIndex = localIdx;
            return node;
        }
        const auto coroIt = coroFrameOffsets_.find(ref->name);
        if (inCoroResume_ && coroIt != coroFrameOffsets_.end()) {
            auto frameRef = std::make_unique<HIRLocalRef>();
            frameRef->type = TypeKind::Int64;
            frameRef->richType.base = BaseTypeKind::UInt64;
            frameRef->localIndex = coroFrameLocalIdx_;
            if (coroIt->second == 0) {
                return frameRef;
            }
            auto offConst = std::make_unique<HIRIntConst>();
            offConst->type = TypeKind::Int64;
            offConst->richType.base = BaseTypeKind::UInt64;
            offConst->value = static_cast<int64_t>(coroIt->second);
            auto add = std::make_unique<HIRBinaryExpr>();
            add->type = TypeKind::Int64;
            add->richType.base = BaseTypeKind::UInt64;
            add->op = BinaryOp::Add;
            add->lhs = std::move(frameRef);
            add->rhs = std::move(offConst);
            return add;
        }
        // Check implicit this->field inside a struct method.
        uint32_t thisIdx = 0;
        if (findLocal("this", thisIdx)) {
            for (const StructDecl* sd : tu_.structs) {
                if (!sd->isForwardDecl && sd->qualifiedName == currentOwnerStruct_) {
                    for (const StructField& f : sd->fields) {
                        if (f.name == ref->name) {
                            auto basePtr = std::make_unique<HIRLocalRef>();
                            basePtr->type = TypeKind::Int64;
                            basePtr->richType.base = BaseTypeKind::UInt64;
                            basePtr->localIndex = thisIdx;
                            std::unique_ptr<HIRExpr> fieldAddr = std::move(basePtr);
                            if (f.offsetBytes != 0) {
                                auto off = std::make_unique<HIRIntConst>();
                                off->type = TypeKind::Int64;
                                off->richType.base = BaseTypeKind::UInt64;
                                off->value = static_cast<int64_t>(f.offsetBytes);
                                auto add = std::make_unique<HIRBinaryExpr>();
                                add->type = TypeKind::Int64;
                                add->richType.base = BaseTypeKind::UInt64;
                                add->op = BinaryOp::Add;
                                add->lhs = std::move(fieldAddr);
                                add->rhs = std::move(off);
                                fieldAddr = std::move(add);
                            }
                            if (f.type.isReference) {
                                auto deref = std::make_unique<HIRLoadMemExpr>();
                                deref->type = TypeKind::Int64;
                                deref->richType.base = BaseTypeKind::UInt64;
                                deref->address = std::move(fieldAddr);
                                deref->sizeBytes = 8;
                                deref->isSigned = false;
                                return deref;
                            }
                            return fieldAddr;
                        }
                    }
                }
            }
        }
        if (ref->resolvedFuncDecl != nullptr) {
            auto node = std::make_unique<HIRGlobalAddrExpr>();
            node->type = TypeKind::Int64;
            node->richType.base = BaseTypeKind::UInt64;
            node->symbolName = abi_.mangleItaniumSymbol(*ref->resolvedFuncDecl);
            return node;
        }
        const auto git = globalSymbols_.find(ref->name);
        std::string resolvedSym = ref->name;
        if (git != globalSymbols_.end()) {
            resolvedSym = git->second;
        } else if (const auto sit = symbols_.find(ref->name); sit != symbols_.end()) {
            resolvedSym = sit->second;
        } else if (activeFuncDecl_ != nullptr) {
            for (size_t n = activeFuncDecl_->scopeNamespaces.size(); n > 0; --n) {
                std::string prefix;
                if (activeFuncDecl_->scopeNamespaces[n - 1].find("::") != std::string::npos) {
                    prefix = activeFuncDecl_->scopeNamespaces[n - 1] + "::";
                } else {
                    for (size_t i = 0; i < n; ++i) {
                        prefix.append(activeFuncDecl_->scopeNamespaces[i]);
                        prefix.append("::");
                    }
                }
                if (const auto qsit = symbols_.find(prefix + ref->name); qsit != symbols_.end()) {
                    resolvedSym = qsit->second;
                    break;
                }
            }
        }
        auto node = std::make_unique<HIRGlobalAddrExpr>();
        node->type = TypeKind::Int64;
        node->richType.base = BaseTypeKind::UInt64;
        node->symbolName = std::move(resolvedSym);
        for (const HIRGlobal& g : module_.globals) {
            if (g.symbolName == node->symbolName && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                node->isThreadLocal = true;
                break;
            }
        }
        if (ref->richType.isReference) {
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = TypeKind::Int64;
            load->richType.base = BaseTypeKind::UInt64;
            load->address = std::move(node);
            load->sizeBytes = 8u;
            return load;
        }
        return node;
    }
    if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
        if (qref->resolvedFuncDecl != nullptr) {
            auto node = std::make_unique<HIRGlobalAddrExpr>();
            node->type = TypeKind::Int64;
            node->richType.base = BaseTypeKind::UInt64;
            node->symbolName = abi_.mangleItaniumSymbol(*qref->resolvedFuncDecl);
            return node;
        }
        const auto git = globalSymbols_.find(qref->resolvedQualifiedName);
        std::string resolvedSym = qref->resolvedQualifiedName;
        if (git != globalSymbols_.end()) {
            resolvedSym = git->second;
        } else if (const auto sit = symbols_.find(qref->resolvedQualifiedName); sit != symbols_.end()) {
            resolvedSym = sit->second;
        }
        auto node = std::make_unique<HIRGlobalAddrExpr>();
        node->type = TypeKind::Int64;
        node->richType.base = BaseTypeKind::UInt64;
        node->symbolName = std::move(resolvedSym);
        for (const HIRGlobal& g : module_.globals) {
            if (g.symbolName == node->symbolName && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                node->isThreadLocal = true;
                break;
            }
        }
        if (qref->richType.isReference) {
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = TypeKind::Int64;
            load->richType.base = BaseTypeKind::UInt64;
            load->address = std::move(node);
            load->sizeBytes = 8u;
            return load;
        }
        return node;
    }
    if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
        auto node = std::make_unique<HIRTernaryExpr>();
        node->type = TypeKind::Int64;
        node->richType.base = BaseTypeKind::UInt64;
        node->condition = wrapImplicitCast(lowerExpr(tern->condition), Type::fromTypeKind(TypeKind::Bool));
        node->thenExpr = lowerLValueAddr(tern->thenExpr);
        if (node->thenExpr == nullptr) {
            node->thenExpr = lowerStructAddr(tern->thenExpr);
        }
        node->elseExpr = lowerLValueAddr(tern->elseExpr);
        if (node->elseExpr == nullptr) {
            node->elseExpr = lowerStructAddr(tern->elseExpr);
        }
        return node;
    }
    if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
        if (unary->op == UnaryOp::Deref && unary->resolvedDecl != nullptr) {
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Int64;
            call->richType = unary->richType;
            call->calleeSymbol = abi_.mangleItaniumSymbol(*unary->resolvedDecl);
            call->args.push_back(lowerLValueAddr(unary->operand));
            return call;
        }
        if (unary->op == UnaryOp::Deref) {
            return derefScalarOrPtrRef(lowerExpr(unary->operand));
        }
    }
    if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr);
        bin != nullptr && (bin->op == BinaryOp::DotStar || bin->op == BinaryOp::ArrowStar)) {
        // [ISO/IEC 14882:2024 §7.6.4] Sequence left operand before pointer-to-member operand.
        auto basePtr = (bin->op == BinaryOp::DotStar) ? lowerLValueAddr(bin->lhs) : derefScalarOrPtrRef(lowerExpr(bin->lhs));
        auto offset = lowerExpr(bin->rhs);
        auto add = std::make_unique<HIRBinaryExpr>();
        add->type = TypeKind::Int64;
        add->richType.base = BaseTypeKind::UInt64;
        add->op = BinaryOp::Add;
        add->lhs = std::move(basePtr);
        add->rhs = std::move(offset);
        return add;
    }
    if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        std::unique_ptr<HIRExpr> baseAddr;
        if (mem->resolvedDecl != nullptr) {
            auto arrowCall = std::make_unique<HIRCallExpr>();
            arrowCall->type = TypeKind::Int64;
            arrowCall->richType = mem->resolvedDecl->returnRichType;
            arrowCall->calleeSymbol = abi_.mangleItaniumSymbol(*mem->resolvedDecl);
            const bool baseHoldsAddr = mem->base->richType.isReference
                && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr;
            arrowCall->args.push_back(baseHoldsAddr ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
            baseAddr = std::move(arrowCall);
        } else {
            const bool baseHoldsAddr = mem->isArrow
                || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr);
            baseAddr = baseHoldsAddr ? lowerExpr(mem->base) : lowerLValueAddr(mem->base);
            if (mem->isArrow) {
                baseAddr = derefScalarOrPtrRef(std::move(baseAddr));
            }
            if (baseAddr == nullptr) {
                // [ISO/IEC 14882:2024 §7.3.5] Materialize temporary prvalue struct such as InitListExpr.
                baseAddr = lowerExpr(mem->base);
            }
        }
        if (mem->resolvedOffsetBytes == 0) {
            if (baseAddr != nullptr) {
                // [ISO/IEC 14882:2024 §7.6.1.5] Member address is a non-reference pointer value even at offset 0.
                baseAddr->type = TypeKind::Int64;
                baseAddr->richType = Type { };
                baseAddr->richType.base = BaseTypeKind::UInt64;
            }
            return baseAddr;
        }
        auto off = std::make_unique<HIRIntConst>();
        off->type = TypeKind::Int64;
        off->richType.base = BaseTypeKind::UInt64;
        off->value = static_cast<int64_t>(mem->resolvedOffsetBytes);
        auto add = std::make_unique<HIRBinaryExpr>();
        add->type = TypeKind::Int64;
        add->richType.base = BaseTypeKind::UInt64;
        add->op = BinaryOp::Add;
        add->lhs = std::move(baseAddr);
        add->rhs = std::move(off);
        return add;
    }
    if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
        if (sub->resolvedDecl != nullptr || !sub->resolvedOperatorSymbol.empty()) {
            const bool isStaticSub = (sub->resolvedDecl != nullptr && !sub->resolvedDecl->isMemberMethod);
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Int64;
            call->richType = sub->richType;
            if (sub->resolvedDecl != nullptr) {
                call->calleeSymbol = abi_.mangleItaniumSymbol(*sub->resolvedDecl);
            } else {
                const auto symIt = symbols_.find(sub->resolvedOperatorSymbol);
                call->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : sub->resolvedOperatorSymbol;
            }
            std::unique_ptr<HIRExpr> baseEval;
            if (isStaticSub) {
                // [ISO/IEC 14882:2024 §7.6.1.2] Sequence base expression side effects for static operator[].
                baseEval = lowerStructAddr(sub->base);
            } else {
                call->args.push_back(lowerLValueAddr(sub->base));
                call->callArgABIs.push_back(SysVParamABI { });
            }
            if (!sub->indices.empty()) {
                for (size_t i = 0; i < sub->indices.size(); ++i) {
                    appendCallArgWithABI(*call, sub->indices[i], sub->resolvedDecl, i);
                }
            } else if (sub->index != nullptr) {
                appendCallArgWithABI(*call, sub->index, sub->resolvedDecl, 0u);
            }
            auto wrapped = wrapCallAggregateReturn(std::move(call), sub->richType);
            if (isStaticSub && baseEval != nullptr) {
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = wrapped->type;
                seq->richType = wrapped->richType;
                auto evalStmt = std::make_unique<HIRExprStmt>();
                evalStmt->expr = std::move(baseEval);
                seq->stmts.push_back(std::move(evalStmt));
                seq->result = std::move(wrapped);
                return seq;
            }
            return wrapped;
        }
        auto basePtr = (sub->base->richType.isArray()
                           || (tu_.typeSystem != nullptr && sub->base->richType.canonicalType.isValid()
                               && tu_.typeSystem->kindOf(sub->base->richType.canonicalType) == TypeNodeKind::Array))
            ? lowerLValueAddr(sub->base)
            : derefScalarOrPtrRef(lowerExpr(sub->base));
        auto idxExpr = derefScalarOrPtrRef(lowerExpr(sub->index));
        Type elemT = sub->richType;
        elemT.isReference = false;
        elemT.isRvalueRef = false;
        const uint64_t elemSz = sizeOfType(elemT);
        auto scaledIdx = std::move(idxExpr);
        if (elemSz > 1) {
            auto szConst = std::make_unique<HIRIntConst>();
            szConst->type = TypeKind::Int64;
            szConst->richType.base = BaseTypeKind::Int64;
            szConst->value = static_cast<int64_t>(elemSz);
            auto mul = std::make_unique<HIRBinaryExpr>();
            mul->type = TypeKind::Int64;
            mul->richType.base = BaseTypeKind::Int64;
            mul->op = BinaryOp::Mul;
            mul->lhs = std::move(scaledIdx);
            mul->rhs = std::move(szConst);
            scaledIdx = std::move(mul);
        }
        auto add = std::make_unique<HIRBinaryExpr>();
        add->type = TypeKind::Int64;
        add->richType.base = BaseTypeKind::UInt64;
        add->op = BinaryOp::Add;
        add->lhs = std::move(basePtr);
        add->rhs = std::move(scaledIdx);
        return add;
    }
    if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
        if ((cast->kind == CastKind::BitCast || !cast->richType.isReference)
            && !cast->richType.isPointer()
            && (cast->richType.base == BaseTypeKind::Struct || cast->richType.isArray())) {
            return lowerExpr(cast);
        }
        if (cast->expr != nullptr && (cast->richType.isReference || cast->expr->richType.isReference)) {
            auto addr = lowerLValueAddr(cast->expr);
            if (addr != nullptr) {
                if (cast->baseOffsetDelta != 0) {
                    addr = adjustPtrStatic(std::move(addr), cast->baseOffsetDelta, false);
                } else {
                    addr = adjustStructPtrConversion(std::move(addr), cast->expr->richType, cast->targetType, false);
                }
            }
            return addr;
        }
    }
    if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
        if (call->richType.isReference || (call->richType.base == BaseTypeKind::Struct && !call->richType.isPointer())) {
            return lowerExpr(call);
        }
    }
    if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        if (bin->richType.isReference) {
            return lowerExpr(bin);
        }
    }
    if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
        if (unary->richType.isReference) {
            return lowerExpr(unary);
        }
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> LoweringState::wrapImplicitCast(std::unique_ptr<HIRExpr> expr, const Type& targetType)
{
    if (expr == nullptr) {
        return nullptr;
    }
    if (expr->richType.isReference && !targetType.isReference && !expr->richType.isArray()) {
        Type valT = expr->richType;
        valT.isReference = false;
        const uint64_t sz = (valT.base == BaseTypeKind::Struct && !valT.isPointer())
            ? sizeOfType(targetType)
            : sizeOfType(valT);
        auto load = std::make_unique<HIRLoadMemExpr>();
        load->type = (targetType.base == BaseTypeKind::Struct && !targetType.isPointer())
            ? TypeKind::Int64
            : valT.toTypeKind();
        load->richType = (targetType.base == BaseTypeKind::Struct && !targetType.isPointer())
            ? targetType
            : valT;
        load->address = std::move(expr);
        load->sizeBytes = static_cast<uint8_t>(sz > 8 ? 8 : (sz == 0 ? 1 : sz));
        load->isSigned = (targetType.base != BaseTypeKind::Struct || targetType.isPointer()) && valT.isSigned();
        load->isVolatile = valT.isVolatile;
        if (targetType.base == BaseTypeKind::Struct && !targetType.isPointer()) {
            return load;
        }
        expr = std::move(load);
    }
    const bool srcFp = expr->richType.isFloatingPoint();
    const bool dstFp = targetType.isFloatingPoint();
    const bool needCast = (srcFp != dstFp)
        || (srcFp && dstFp && expr->richType.base != targetType.base)
        || (srcFp && targetType.base == BaseTypeKind::Bool);
    if (needCast) {
        auto castNode = std::make_unique<HIRCastExpr>();
        castNode->type = targetType.toTypeKind();
        castNode->richType = targetType;
        castNode->value = std::move(expr);
        return castNode;
    }
    const Type srcType = expr->richType;
    return adjustStructPtrConversion(std::move(expr), srcType, targetType, targetType.isPointer());
}

std::unique_ptr<HIRExpr> LoweringState::derefScalarOrPtrRef(std::unique_ptr<HIRExpr> expr)
{
    if (expr != nullptr && expr->richType.isReference && !expr->richType.isArray()
        && (expr->richType.base != BaseTypeKind::Struct || expr->richType.isPointer())) {
        // [ISO/IEC 14882:2024 §7.3.2] Load rvalue from reference-typed scalar or pointer expression.
        Type valT = expr->richType;
        valT.isReference = false;
        valT.isRvalueRef = false;
        return wrapImplicitCast(std::move(expr), valT);
    }
    return expr;
}

std::unique_ptr<HIRExpr> LoweringState::lowerExpr(const Expr* expr)
{
    if (const auto* lit = dynamic_cast<const IntLiteralExpr*>(expr)) {
        auto node = std::make_unique<HIRIntConst>();
        node->type = lit->inferredType;
        node->richType = lit->richType;
        node->value = lit->value;
        return node;
    }
    if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(expr)) {
        auto node = std::make_unique<HIRFloatConst>();
        node->type = fl->isFloat32 ? TypeKind::Float32 : TypeKind::Float64;
        node->richType = fl->richType;
        node->value = fl->value;
        node->isFloat32 = fl->isFloat32;
        return node;
    }
    if (const auto* lit = dynamic_cast<const BoolLiteralExpr*>(expr)) {
        auto node = std::make_unique<HIRBoolConst>();
        node->type = TypeKind::Bool;
        node->richType = lit->richType;
        node->value = lit->value;
        return node;
    }
    if (dynamic_cast<const NullLiteralExpr*>(expr) != nullptr) {
        auto node = std::make_unique<HIRIntConst>();
        node->type = TypeKind::Int64;
        node->richType.base = BaseTypeKind::NullPtr;
        node->value = 0;
        return node;
    }
    if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(expr)) {
        auto node = std::make_unique<HIRGlobalAddrExpr>();
        node->type = TypeKind::Int64;
        node->richType = sl->richType;
        node->symbolName = internString(sl->value);
        return node;
    }
    if (const auto* te = dynamic_cast<const ThisExpr*>(expr)) {
        uint32_t thisIdx = 0;
        findLocal("this", thisIdx);
        auto node = std::make_unique<HIRLocalRef>();
        node->type = TypeKind::Int64;
        node->richType = te->richType;
        node->localIndex = thisIdx;
        return node;
    }
    if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
        if (!ref->resolvedGlobalName.empty()) {
            if (const auto gIt = globalSymbols_.find(ref->resolvedGlobalName); gIt != globalSymbols_.end()) {
                auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                gNode->type = TypeKind::Int64;
                gNode->richType.base = BaseTypeKind::UInt64;
                gNode->symbolName = gIt->second;
                if (ref->richType.isArray() || (ref->richType.base == BaseTypeKind::Struct && !ref->richType.isPointer())) {
                    return gNode;
                }
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = ref->inferredType;
                load->richType = ref->richType;
                load->address = std::move(gNode);
                load->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, ref->richType.scalarSizeBytes())));
                load->isSigned = ref->richType.isSigned();
                load->isVolatile = ref->richType.isVolatile;
                return load;
            }
        }
        if (const auto stIt = staticLocalSymbols_.find(ref->name); stIt != staticLocalSymbols_.end()) {
            auto gNode = std::make_unique<HIRGlobalAddrExpr>();
            gNode->type = TypeKind::Int64;
            gNode->richType.base = BaseTypeKind::UInt64;
            gNode->symbolName = stIt->second;
            for (const HIRGlobal& g : module_.globals) {
                if (g.symbolName == gNode->symbolName
                    && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                    gNode->isThreadLocal = true;
                    break;
                }
            }
            if (ref->richType.isArray() || (ref->richType.base == BaseTypeKind::Struct && !ref->richType.isPointer())) {
                return gNode;
            }
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = ref->inferredType;
            load->richType = ref->richType;
            load->address = std::move(gNode);
            load->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, ref->richType.scalarSizeBytes())));
            load->isSigned = ref->richType.isSigned();
            load->isVolatile = ref->richType.isVolatile;
            return load;
        }
        uint32_t localIdx = 0;
        if (findLocal(ref->name, localIdx)) {
            if (ref->richType.isArray()) {
                if (ref->richType.isReference
                    || (localIdx < func_.localRichTypes.size() && func_.localRichTypes[localIdx].isReference)) {
                    auto ptrRef = std::make_unique<HIRLocalRef>();
                    ptrRef->type = TypeKind::Int64;
                    ptrRef->richType = ref->richType;
                    ptrRef->localIndex = localIdx;
                    return ptrRef;
                }
                auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                addr->type = TypeKind::Int64;
                addr->richType = ref->richType;
                addr->localIndex = localIdx;
                return addr;
            }
            const bool localIsRef = ref->richType.isReference
                || (localIdx < func_.localRichTypes.size() && func_.localRichTypes[localIdx].isReference);
            if ((localIsRef || isNonTrivialParamSlot(localIdx))
                && (ref->richType.base != BaseTypeKind::Struct || ref->richType.isPointer())) {
                Type valT = ref->richType;
                valT.isReference = false;
                valT.isRvalueRef = false;
                auto ptr = std::make_unique<HIRLocalRef>();
                ptr->type = TypeKind::Int64;
                ptr->richType.base = BaseTypeKind::UInt64;
                ptr->localIndex = localIdx;
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = valT.toTypeKind();
                load->richType = valT;
                load->address = std::move(ptr);
                load->sizeBytes = static_cast<uint8_t>(valT.scalarSizeBytes());
                load->isSigned = valT.isSigned();
                return load;
            }
            auto node = std::make_unique<HIRLocalRef>();
            node->type = ref->inferredType;
            node->richType = ref->richType;
            node->localIndex = localIdx;
            return node;
        }
        if (inCoroResume_ && coroFrameOffsets_.contains(ref->name)) {
            if (ref->richType.isArray()
                || (ref->richType.base == BaseTypeKind::Struct && !ref->richType.isPointer() && !ref->richType.isReference)) {
                return lowerLValueAddr(ref);
            }
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = ref->inferredType;
            load->richType = ref->richType;
            load->address = lowerLValueAddr(ref);
            load->sizeBytes = static_cast<uint8_t>(ref->richType.scalarSizeBytes());
            load->isSigned = ref->richType.isSigned();
            return load;
        }
        if (ref->richType.isArray()
            || (tu_.typeSystem != nullptr && ref->richType.canonicalType.isValid()
                && tu_.typeSystem->kindOf(ref->richType.canonicalType) == TypeNodeKind::Array)) {
            return lowerLValueAddr(ref);
        }
        if (ref->isLValue) {
            // [ISO/IEC 14882:2024 §7.3.2] Reference to pointer-to-struct must load the stored pointer value.
            if (ref->richType.isReference && ref->richType.base == BaseTypeKind::Struct && !ref->richType.isPointer()) {
                return lowerLValueAddr(ref);
            }
            Type loadT = ref->richType;
            loadT.isReference = false;
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = loadT.toTypeKind();
            load->richType = loadT;
            load->address = lowerLValueAddr(ref);
            load->sizeBytes = static_cast<uint8_t>(loadT.scalarSizeBytes());
            load->isSigned = loadT.isSigned();
            load->isVolatile = loadT.isVolatile;
            return load;
        }
        if (!ref->hasConstValue) {
            if (ref->resolvedFuncDecl != nullptr) {
                auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                gNode->type = TypeKind::Int64;
                gNode->richType.base = BaseTypeKind::UInt64;
                gNode->symbolName = abi_.mangleItaniumSymbol(*ref->resolvedFuncDecl);
                return gNode;
            }
            if (const auto symIt = symbols_.find(ref->name); symIt != symbols_.end()) {
                auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                gNode->type = TypeKind::Int64;
                gNode->richType.base = BaseTypeKind::UInt64;
                gNode->symbolName = symIt->second;
                return gNode;
            }
        }
        // Constexpr or enum constant.
        auto cnode = std::make_unique<HIRIntConst>();
        cnode->type = ref->inferredType;
        cnode->richType = ref->richType;
        cnode->value = ref->constValue;
        return cnode;
    }
    if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
        if (qref->isConceptId) {
            auto b = std::make_unique<HIRBoolConst>();
            b->type = TypeKind::Bool;
            b->richType = qref->richType;
            b->value = qref->conceptValue;
            return b;
        }
        if (qref->richType.isArray()
            || (tu_.typeSystem != nullptr && qref->richType.canonicalType.isValid()
                && tu_.typeSystem->kindOf(qref->richType.canonicalType) == TypeNodeKind::Array)) {
            return lowerLValueAddr(qref);
        }
        if (qref->isLValue) {
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = qref->inferredType;
            load->richType = qref->richType;
            load->address = lowerLValueAddr(qref);
            load->sizeBytes = static_cast<uint8_t>(qref->richType.scalarSizeBytes());
            load->isSigned = qref->richType.isSigned();
            load->isVolatile = qref->richType.isVolatile;
            return load;
        }
        if (!qref->hasConstValue) {
            if (qref->resolvedFuncDecl != nullptr) {
                auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                gNode->type = TypeKind::Int64;
                gNode->richType.base = BaseTypeKind::UInt64;
                gNode->symbolName = abi_.mangleItaniumSymbol(*qref->resolvedFuncDecl);
                return gNode;
            }
            const std::string& qKey = qref->resolvedQualifiedName.empty() ? qref->name : qref->resolvedQualifiedName;
            if (const auto symIt = symbols_.find(qKey); symIt != symbols_.end()) {
                // [ISO/IEC 14882:2024 §7.3.4] Function-to-pointer decay for qualified function identifiers.
                auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                gNode->type = TypeKind::Int64;
                gNode->richType.base = BaseTypeKind::UInt64;
                gNode->symbolName = symIt->second;
                return gNode;
            }
        }
        auto cnode = std::make_unique<HIRIntConst>();
        cnode->type = qref->inferredType;
        cnode->richType = qref->richType;
        cnode->value = qref->constValue;
        return cnode;
    }
    if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
        auto node = std::make_unique<HIRIntConst>();
        node->type = TypeKind::Int64;
        node->richType = sz->richType;
        node->value = static_cast<int64_t>(sz->computedSize);
        return node;
    }
    if (const auto* nx = dynamic_cast<const NoexceptExpr*>(expr)) {
        auto node = std::make_unique<HIRBoolConst>();
        node->type = TypeKind::Bool;
        node->richType = Type::fromTypeKind(TypeKind::Bool);
        node->value = nx->evaluatedValue;
        return node;
    }
    if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
        auto node = std::make_unique<HIRIntConst>();
        node->type = TypeKind::Int64;
        node->richType = al->richType;
        node->value = static_cast<int64_t>(al->computedAlign);
        return node;
    }
    if (const auto* tt = dynamic_cast<const TypeTraitExpr*>(expr)) {
        auto node = std::make_unique<HIRIntConst>();
        node->type = TypeKind::Bool;
        node->richType = tt->richType;
        node->value = tt->computedValue ? 1 : 0;
        return node;
    }
    if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
        auto node = std::make_unique<HIRIntConst>();
        node->type = TypeKind::Int64;
        node->richType = off->richType;
        node->value = static_cast<int64_t>(off->computedOffset);
        return node;
    }
    if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
        if (cast->kind == CastKind::BitCast && cast->expr != nullptr) {
            // [ISO/IEC 14882:2024 §22.15.3] Lower __builtin_bit_cast via a typed stack temporary.
            Type srcT = cast->expr->richType;
            srcT.isReference = false;
            srcT.isRvalueRef = false;
            Type dstT = cast->targetType;
            dstT.isReference = false;
            dstT.isRvalueRef = false;
            const uint64_t srcSz = std::max<uint64_t>(1u, sizeOfType(srcT));
            const uint64_t dstSz = std::max<uint64_t>(1u, sizeOfType(dstT));
            const uint64_t tmpSz = std::max(srcSz, dstSz);
            Type tmpT = (dstSz >= srcSz) ? dstT : srcT;
            const uint32_t tmpSlot = declareLocal("__bitcast_" + std::to_string(func_.localTypes.size()), tmpT);
            if (func_.localSizes[tmpSlot] < tmpSz) {
                func_.localSizes[tmpSlot] = tmpSz;
            }
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = dstT.toTypeKind();
            seq->richType = dstT;
            auto td = std::make_unique<HIRVarDeclStmt>();
            td->localIndex = tmpSlot;
            td->type = tmpT.toTypeKind();
            td->richType = tmpT;
            seq->stmts.push_back(std::move(td));

            auto makeTmpAddr = [&]() {
                auto a = std::make_unique<HIRAddrOfLocalExpr>();
                a->type = TypeKind::Int64;
                a->richType.base = BaseTypeKind::UInt64;
                a->localIndex = tmpSlot;
                return a;
            };

            if (srcT.base == BaseTypeKind::Struct && !srcT.isPointer()) {
                emitCopyBytes(makeTmpAddr(), lowerStructAddr(cast->expr), srcSz, seq->stmts);
            } else {
                auto st = std::make_unique<HIRStoreMemExpr>();
                st->type = srcT.toTypeKind();
                st->richType = srcT;
                st->address = makeTmpAddr();
                st->value = lowerExpr(cast->expr);
                st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, srcSz)));
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(st);
                seq->stmts.push_back(std::move(es));
            }

            if (dstT.base == BaseTypeKind::Struct && !dstT.isPointer()) {
                seq->type = TypeKind::Int64;
                seq->result = makeTmpAddr();
            } else {
                auto ld = std::make_unique<HIRLoadMemExpr>();
                ld->type = dstT.toTypeKind();
                ld->richType = dstT;
                ld->address = makeTmpAddr();
                ld->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, dstSz)));
                ld->isSigned = !dstT.isUnsigned();
                seq->result = std::move(ld);
            }
            return seq;
        }
        // [ISO/IEC 14882:2024 §7.6.1.9] Reference cast of lvalue preserves object address.
        if (cast->richType.isReference && cast->expr != nullptr) {
            if (auto addr = lowerLValueAddr(cast->expr)) {
                if (cast->baseOffsetDelta != 0) {
                    addr = adjustPtrStatic(std::move(addr), cast->baseOffsetDelta, false);
                } else {
                    addr = adjustStructPtrConversion(std::move(addr), cast->expr->richType, cast->targetType, false);
                }
                addr->type = TypeKind::Int64;
                addr->richType = cast->richType;
                return addr;
            }
        }
        // [ISO/IEC 14882:2024 §7.6.1.9] Value-cast of class object yields the object address for struct lowering.
        if (!cast->richType.isReference && cast->richType.base == BaseTypeKind::Struct
            && !cast->richType.isPointer() && !cast->richType.isArray()
            && cast->expr != nullptr && cast->expr->richType.base == BaseTypeKind::Struct
            && !cast->expr->richType.isPointer()) {
            auto addr = lowerStructAddr(cast->expr);
            if (addr != nullptr) {
                if (cast->baseOffsetDelta != 0) {
                    addr = adjustPtrStatic(std::move(addr), cast->baseOffsetDelta, false);
                } else {
                    addr = adjustStructPtrConversion(std::move(addr), cast->expr->richType, cast->targetType, false);
                }
                addr->type = TypeKind::Int64;
                addr->richType = cast->richType;
                return addr;
            }
        }
        // [ISO/IEC 14882:2024 §7.6.1.9/4] Materialize P1975R0 static_cast<Aggregate>(arg) into a temporary object.
        if (!cast->richType.isReference && !cast->richType.isPointer() && !cast->richType.isArray()
            && cast->richType.base == BaseTypeKind::Struct && cast->kind != CastKind::BitCast
            && cast->expr != nullptr) {
            const StructDecl* cSd = findStructDecl(tu_, cast->richType.structName);
            const uint32_t tmpSlot = declareLocal(
                "__cast_agg_" + std::to_string(func_.localTypes.size()),
                cast->richType);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType = cast->richType;
            auto td = std::make_unique<HIRVarDeclStmt>();
            td->type = cast->richType.toTypeKind();
            td->richType = cast->richType;
            td->localIndex = tmpSlot;
            seq->stmts.push_back(std::move(td));
            auto makeTmpAddr = [&]() {
                auto a = std::make_unique<HIRAddrOfLocalExpr>();
                a->type = TypeKind::Int64;
                a->richType.base = BaseTypeKind::UInt64;
                a->localIndex = tmpSlot;
                return a;
            };
            MemberInit synMi;
            synMi.memberName = cast->richType.structName;
            synMi.value = cast->expr;
            synMi.args.push_back(cast->expr);
            if (const FunctionDecl* ctor = (cSd != nullptr) ? findMatchingBaseCtorDecl(cSd, &synMi) : nullptr; ctor != nullptr) {
                auto ccall = std::make_unique<HIRCallExpr>();
                ccall->type = TypeKind::Void;
                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                ccall->calleeSymbol = abi_.mangleCtorSymbol(*ctor, CtorDtorVariant::Complete);
                ccall->args.push_back(makeTmpAddr());
                ccall->callArgABIs.push_back(SysVParamABI { });
                if (!ctor->params.empty()) {
                    const Type& pT = ctor->params[0].richType;
                    ccall->args.push_back(lowerArgForParam(cast->expr, pT));
                    ccall->callArgABIs.push_back(abi_.classifySysVType(pT, &tu_));
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(ccall);
                seq->stmts.push_back(std::move(es));
            } else if (cSd != nullptr && !cSd->hasUserDeclaredCtor && !cSd->isPolymorphic) {
                Type ptrT { };
                ptrT.base = BaseTypeKind::UInt64;
                const uint32_t ptrSlot = declareLocal(
                    "__cast_aggp_" + std::to_string(func_.localTypes.size()),
                    ptrT);
                auto savePtr = std::make_unique<HIRVarDeclStmt>();
                savePtr->type = TypeKind::Int64;
                savePtr->richType = ptrT;
                savePtr->localIndex = ptrSlot;
                savePtr->initializer = makeTmpAddr();
                seq->stmts.push_back(std::move(savePtr));
                emitAggregateInitToPtr(cSd, ptrSlot, { cast->expr }, seq->stmts);
            }
            seq->result = makeTmpAddr();
            return seq;
        }
        // [ISO/IEC 14882:2024 §7.6.1.9/4] Materialize static_cast<T[N]>(arg) and static_cast<T[]>(arg) temporaries.
        if (!cast->richType.isReference && !cast->richType.isPointer()
            && cast->richType.isArray() && cast->expr != nullptr) {
            const uint32_t tmpSlot = declareLocal(
                "__cast_arr_" + std::to_string(func_.localTypes.size()),
                cast->richType);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType = cast->richType;
            auto td = std::make_unique<HIRVarDeclStmt>();
            td->type = cast->richType.toTypeKind();
            td->richType = cast->richType;
            td->localIndex = tmpSlot;
            seq->stmts.push_back(std::move(td));
            auto makeTmpAddr = [&]() {
                auto a = std::make_unique<HIRAddrOfLocalExpr>();
                a->type = TypeKind::Int64;
                a->richType.base = BaseTypeKind::UInt64;
                a->localIndex = tmpSlot;
                return a;
            };
            emitZeroBytes(makeTmpAddr(), std::max<uint64_t>(1u, sizeOfType(cast->richType)), seq->stmts);
            Type elemT = cast->richType;
            if (elemT.canonicalType.isValid() && tu_.typeSystem != nullptr
                && tu_.typeSystem->kindOf(elemT.canonicalType) == TypeNodeKind::Array) {
                elemT = tu_.typeSystem->toLegacyType(tu_.typeSystem->nodeOf(elemT.canonicalType.id).elementType);
            } else {
                elemT.arrayLength = 0;
                elemT.isUnboundedArray = false;
                elemT.canonicalType = QualType { };
            }
            if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                emitCopyBytes(makeTmpAddr(), lowerStructAddr(cast->expr), std::max<uint64_t>(1u, sizeOfType(elemT)), seq->stmts);
            } else {
                auto st0 = std::make_unique<HIRStoreMemExpr>();
                st0->type = elemT.toTypeKind();
                st0->richType = elemT;
                st0->address = makeTmpAddr();
                st0->value = wrapImplicitCast(lowerExpr(cast->expr), elemT);
                st0->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                auto es0 = std::make_unique<HIRExprStmt>();
                es0->expr = std::move(st0);
                seq->stmts.push_back(std::move(es0));
            }
            seq->result = makeTmpAddr();
            return seq;
        }
        auto node = std::make_unique<HIRCastExpr>();
        node->type = cast->richType.toTypeKind();
        node->richType = cast->richType;
        if (cast->richType.isReference) {
            node->richType.isReference = false;
            node->richType.isRvalueRef = false;
        }
        auto inner = lowerExpr(cast->expr);
        if (inner != nullptr && inner->richType.isReference && !cast->richType.isReference
            && (inner->richType.base != BaseTypeKind::Struct || inner->richType.isPointer())) {
            Type valT = inner->richType;
            valT.isReference = false;
            inner = wrapImplicitCast(std::move(inner), valT);
        }
        if (cast->baseOffsetDelta != 0) {
            inner = adjustPtrStatic(std::move(inner), cast->baseOffsetDelta, cast->targetType.isPointer());
        } else {
            inner = adjustStructPtrConversion(std::move(inner), cast->expr->richType, cast->targetType, cast->targetType.isPointer());
        }
        node->value = std::move(inner);
        return node;
    }
    if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
        if (unary->resolvedDecl != nullptr) {
            auto call = std::make_unique<HIRCallExpr>();
            call->type = unary->inferredType;
            call->richType = unary->richType;
            call->calleeSymbol = abi_.mangleItaniumSymbol(*unary->resolvedDecl);
            if (unary->resolvedDecl->isMemberMethod) {
                call->args.push_back(lowerLValueAddr(unary->operand));
            } else if (!unary->resolvedDecl->params.empty() && unary->resolvedDecl->params[0].richType.isReference
                && unary->operand->isLValue) {
                call->args.push_back(lowerLValueAddr(unary->operand));
            } else {
                call->args.push_back(lowerExpr(unary->operand));
            }
            if (unary->richType.isReference
                && (unary->richType.base != BaseTypeKind::Struct || unary->richType.isPointer())) {
                Type valT = unary->richType;
                valT.isReference = false;
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = valT.toTypeKind();
                load->richType = valT;
                load->address = std::move(call);
                load->sizeBytes = static_cast<uint8_t>(valT.scalarSizeBytes());
                load->isSigned = valT.isSigned();
                return load;
            }
            return wrapCallAggregateReturn(std::move(call), unary->richType);
        }
        if (unary->op == UnaryOp::Plus) {
            return lowerExpr(unary->operand);
        }
        if (unary->op == UnaryOp::AddressOf) {
            // [Itanium C++ ABI §2.3] Data-member pointer is byte offset; member-fn pointer resolves to symbol address.
            if (unary->richType.base == BaseTypeKind::MemberPointer) {
                if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(unary->operand)) {
                    if (qref->resolvedFuncDecl != nullptr) {
                        if (qref->resolvedFuncDecl->isPureVirtual) {
                            // [Itanium C++ ABI §2.3] Pure-virtual member-function pointer encodes odd vtable offset without symbol ref.
                            int64_t voff = 1;
                            if (const StructDecl* ownerSd = findStructDecl(tu_, qref->resolvedFuncDecl->ownerStruct);
                                ownerSd != nullptr) {
                                for (size_t vi = 0; vi < ownerSd->vtableMethods.size(); ++vi) {
                                    if (ownerSd->vtableMethods[vi] == qref->resolvedFuncDecl) {
                                        voff = static_cast<int64_t>(vi * 8u + 1u);
                                        break;
                                    }
                                }
                            }
                            auto vNode = std::make_unique<HIRIntConst>();
                            vNode->type = TypeKind::Int64;
                            vNode->richType = unary->richType;
                            vNode->value = voff;
                            return vNode;
                        }
                        auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                        gNode->type = TypeKind::Int64;
                        gNode->richType = unary->richType;
                        gNode->symbolName = abi_.mangleItaniumSymbol(*qref->resolvedFuncDecl);
                        return gNode;
                    }
                    std::string clsName;
                    std::string memName = qref->name;
                    std::string full = qref->resolvedQualifiedName;
                    if (full.empty()) {
                        for (size_t si = 0; si < qref->scopes.size(); ++si) {
                            if (si > 0) {
                                full.append("::");
                            }
                            full.append(qref->scopes[si]);
                        }
                        if (!full.empty()) {
                            full.append("::");
                        }
                        full.append(qref->name);
                    }
                    const size_t sep = full.rfind("::");
                    if (sep != std::string::npos) {
                        clsName = full.substr(0, sep);
                        memName = full.substr(sep + 2);
                    }
                    if (const StructDecl* sd = findStructDecl(tu_, clsName); sd != nullptr) {
                        for (const StructField& f : sd->fields) {
                            if (f.name == memName) {
                                auto offConst = std::make_unique<HIRIntConst>();
                                offConst->type = TypeKind::Int64;
                                offConst->richType = unary->richType;
                                offConst->value = static_cast<int64_t>(f.offsetBytes);
                                return offConst;
                            }
                        }
                    }
                }
            }
            auto addr = lowerLValueAddr(unary->operand);
            if (addr != nullptr) {
                Type ptrT = unary->richType;
                ptrT.isReference = false;
                ptrT.isRvalueRef = false;
                addr->richType = ptrT;
            }
            return addr;
        }
        if (unary->op == UnaryOp::Deref) {
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = unary->inferredType;
            load->richType = unary->richType;
            load->address = derefScalarOrPtrRef(lowerExpr(unary->operand));
            load->sizeBytes = static_cast<uint8_t>(unary->richType.scalarSizeBytes());
            load->isSigned = unary->richType.isSigned();
            load->isVolatile = unary->richType.isVolatile;
            return load;
        }
        auto node = std::make_unique<HIRUnaryExpr>();
        node->type = unary->inferredType;
        node->richType = unary->richType;
        node->op = unary->op;
        node->operand = derefScalarOrPtrRef(lowerExpr(unary->operand));
        if (unary->op == UnaryOp::LogicalNot && node->operand != nullptr && node->operand->richType.isFloatingPoint()) {
            node->operand = wrapImplicitCast(std::move(node->operand), Type::fromTypeKind(TypeKind::Bool));
        }
        return node;
    }
    if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
        if (inc->resolvedDecl != nullptr) {
            auto call = std::make_unique<HIRCallExpr>();
            call->type = inc->inferredType;
            call->richType = inc->richType;
            call->calleeSymbol = abi_.mangleItaniumSymbol(*inc->resolvedDecl);
            if (inc->resolvedDecl->isMemberMethod) {
                call->args.push_back(lowerLValueAddr(inc->operand));
            } else if (!inc->resolvedDecl->params.empty() && inc->resolvedDecl->params[0].richType.isReference
                && inc->operand->isLValue) {
                call->args.push_back(lowerLValueAddr(inc->operand));
            } else {
                call->args.push_back(lowerExpr(inc->operand));
            }
            if (!inc->isPrefix) {
                auto dummy = std::make_unique<HIRIntConst>();
                dummy->type = TypeKind::Int32;
                dummy->richType = Type::fromTypeKind(TypeKind::Int32);
                dummy->value = 0;
                call->args.push_back(std::move(dummy));
            }
            return wrapCallAggregateReturn(std::move(call), inc->richType);
        }
        // Lower ++x / x++ via memory load, add/sub 1 (or pointeeSize), and store.
        Type incValT = inc->richType;
        incValT.isReference = false;
        int64_t step = 1;
        if (incValT.isPointer()) {
            Type pointee = incValT;
            --pointee.pointerDepth;
            step = static_cast<int64_t>(sizeOfType(pointee));
            if (step <= 0) {
                step = 1;
            }
        }
        auto makeStepConst = [&]() -> std::unique_ptr<HIRExpr> {
            if (incValT.isFloatingPoint()) {
                auto fone = std::make_unique<HIRFloatConst>();
                fone->type = incValT.toTypeKind();
                fone->richType = incValT;
                fone->value = 1.0;
                fone->isFloat32 = (incValT.base == BaseTypeKind::Float32);
                return fone;
            }
            auto one = std::make_unique<HIRIntConst>();
            one->type = incValT.toTypeKind();
            one->richType = incValT;
            one->value = step;
            return one;
        };
        const auto* ref = dynamic_cast<const DeclRefExpr*>(inc->operand);
        uint32_t localIdx = 0;
        if (ref != nullptr && findLocal(ref->name, localIdx) && !ref->richType.isReference) {
            if (inc->isPrefix) {
                auto loadOld = std::make_unique<HIRLocalRef>();
                loadOld->type = incValT.toTypeKind();
                loadOld->richType = incValT;
                loadOld->localIndex = localIdx;

                auto calc = std::make_unique<HIRBinaryExpr>();
                calc->type = incValT.toTypeKind();
                calc->richType = incValT;
                calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                calc->lhs = std::move(loadOld);
                calc->rhs = makeStepConst();

                auto assign = std::make_unique<HIRAssignExpr>();
                assign->type = incValT.toTypeKind();
                assign->richType = incValT;
                assign->localIndex = localIdx;
                assign->value = std::move(calc);
                return assign;
            }
            // [ISO/IEC 14882:2024 §7.6.1.6] Postfix increment/decrement yields the previous value.
            const uint32_t oldSlot = declareLocal(
                "__post_old_" + std::to_string(func_.localTypes.size()),
                incValT);
            auto oldDecl = std::make_unique<HIRVarDeclStmt>();
            oldDecl->localIndex = oldSlot;
            oldDecl->type = incValT.toTypeKind();
            oldDecl->richType = incValT;
            auto initRef = std::make_unique<HIRLocalRef>();
            initRef->type = incValT.toTypeKind();
            initRef->richType = incValT;
            initRef->localIndex = localIdx;
            oldDecl->initializer = std::move(initRef);

            auto oldRead = std::make_unique<HIRLocalRef>();
            oldRead->type = incValT.toTypeKind();
            oldRead->richType = incValT;
            oldRead->localIndex = oldSlot;
            auto calc = std::make_unique<HIRBinaryExpr>();
            calc->type = incValT.toTypeKind();
            calc->richType = incValT;
            calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
            calc->lhs = std::move(oldRead);
            calc->rhs = makeStepConst();
            auto assign = std::make_unique<HIRAssignExpr>();
            assign->type = incValT.toTypeKind();
            assign->richType = incValT;
            assign->localIndex = localIdx;
            assign->value = std::move(calc);
            auto assignStmt = std::make_unique<HIRExprStmt>();
            assignStmt->expr = std::move(assign);

            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = incValT.toTypeKind();
            seq->richType = incValT;
            seq->stmts.push_back(std::move(oldDecl));
            seq->stmts.push_back(std::move(assignStmt));
            auto resRef = std::make_unique<HIRLocalRef>();
            resRef->type = incValT.toTypeKind();
            resRef->richType = incValT;
            resRef->localIndex = oldSlot;
            seq->result = std::move(resRef);
            return seq;
        }

        Type u64T { };
        u64T.base = BaseTypeKind::UInt64;
        const uint32_t addrSlot = declareLocal(
            "__inc_addr_" + std::to_string(func_.localTypes.size()),
            u64T);
        auto addrDecl = std::make_unique<HIRVarDeclStmt>();
        addrDecl->localIndex = addrSlot;
        addrDecl->type = TypeKind::Int64;
        addrDecl->richType = u64T;
        addrDecl->initializer = lowerLValueAddr(inc->operand);

        auto addrForLoad = std::make_unique<HIRLocalRef>();
        addrForLoad->type = TypeKind::Int64;
        addrForLoad->richType = u64T;
        addrForLoad->localIndex = addrSlot;
        auto cur = std::make_unique<HIRLoadMemExpr>();
        cur->type = incValT.toTypeKind();
        cur->richType = incValT;
        cur->address = std::move(addrForLoad);
        cur->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
        cur->isSigned = incValT.isSigned();
        cur->isVolatile = inc->operand->richType.isVolatile;

        const uint32_t oldSlot = declareLocal(
            "__inc_old_" + std::to_string(func_.localTypes.size()),
            incValT);
        auto oldDecl = std::make_unique<HIRVarDeclStmt>();
        oldDecl->localIndex = oldSlot;
        oldDecl->type = incValT.toTypeKind();
        oldDecl->richType = incValT;
        oldDecl->initializer = std::move(cur);

        auto oldRead = std::make_unique<HIRLocalRef>();
        oldRead->type = incValT.toTypeKind();
        oldRead->richType = incValT;
        oldRead->localIndex = oldSlot;
        auto calc = std::make_unique<HIRBinaryExpr>();
        calc->type = incValT.toTypeKind();
        calc->richType = incValT;
        calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
        calc->lhs = std::move(oldRead);
        calc->rhs = makeStepConst();

        auto addrForStore = std::make_unique<HIRLocalRef>();
        addrForStore->type = TypeKind::Int64;
        addrForStore->richType = u64T;
        addrForStore->localIndex = addrSlot;
        auto store = std::make_unique<HIRStoreMemExpr>();
        store->type = incValT.toTypeKind();
        store->richType = incValT;
        store->address = std::move(addrForStore);
        store->value = std::move(calc);
        store->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
        store->isVolatile = inc->operand->richType.isVolatile;

        auto seq = std::make_unique<HIRSeqExpr>();
        seq->type = incValT.toTypeKind();
        seq->richType = incValT;
        seq->stmts.push_back(std::move(addrDecl));
        seq->stmts.push_back(std::move(oldDecl));
        if (inc->isPrefix) {
            seq->result = std::move(store);
        } else {
            auto storeStmt = std::make_unique<HIRExprStmt>();
            storeStmt->expr = std::move(store);
            seq->stmts.push_back(std::move(storeStmt));
            auto resRef = std::make_unique<HIRLocalRef>();
            resRef->type = incValT.toTypeKind();
            resRef->richType = incValT;
            resRef->localIndex = oldSlot;
            seq->result = std::move(resRef);
        }
        return seq;
    }
    if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        if (mem->hasConstValue) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = mem->inferredType;
            c->richType = mem->richType;
            c->value = mem->constValue;
            return c;
        }
        if (mem->isBitfield) {
            Type u64T { };
            u64T.base = BaseTypeKind::UInt64;
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = mem->inferredType;
            load->richType = u64T;
            load->address = lowerLValueAddr(mem);
            load->sizeBytes = static_cast<uint8_t>(mem->bitStorageSizeBytes > 0 ? mem->bitStorageSizeBytes : 4u);
            load->isSigned = false;
            load->isVolatile = mem->richType.isVolatile;
            return emitExtractBitfield(std::move(load), mem->bitOffset, mem->bitWidth, mem->richType);
        }
        // [ISO/IEC 14882:2024 §7.3.3] Array member decays to pointer to first element.
        if (mem->richType.isArray()) {
            auto addr = lowerLValueAddr(mem);
            if (addr != nullptr) {
                addr->type = TypeKind::Int64;
                addr->richType = mem->richType;
                addr->richType.isReference = false;
                addr->richType.isRvalueRef = false;
                addr->richType.arrayLength = 0;
                addr->richType.pointerDepth += 1;
                addr->richType.canonicalType = QualType { };
            }
            return addr;
        }
        auto load = std::make_unique<HIRLoadMemExpr>();
        load->type = mem->inferredType;
        load->richType = mem->richType;
        load->address = lowerLValueAddr(mem);
        load->sizeBytes = static_cast<uint8_t>(mem->richType.scalarSizeBytes());
        load->isSigned = mem->richType.isSigned();
        load->isVolatile = mem->richType.isVolatile;
        return load;
    }
    if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
        if (sub->resolvedDecl != nullptr || !sub->resolvedOperatorSymbol.empty()) {
            const bool isStaticSub = (sub->resolvedDecl != nullptr && !sub->resolvedDecl->isMemberMethod);
            auto call = std::make_unique<HIRCallExpr>();
            call->type = sub->inferredType;
            call->richType = sub->richType;
            if (sub->resolvedDecl != nullptr) {
                call->calleeSymbol = abi_.mangleItaniumSymbol(*sub->resolvedDecl);
            } else {
                const auto symIt = symbols_.find(sub->resolvedOperatorSymbol);
                call->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : sub->resolvedOperatorSymbol;
            }
            std::unique_ptr<HIRExpr> baseEval;
            if (isStaticSub) {
                baseEval = lowerStructAddr(sub->base);
            } else {
                call->args.push_back(lowerLValueAddr(sub->base));
                call->callArgABIs.push_back(SysVParamABI { });
            }
            if (!sub->indices.empty()) {
                for (size_t i = 0; i < sub->indices.size(); ++i) {
                    appendCallArgWithABI(*call, sub->indices[i], sub->resolvedDecl, i);
                }
            } else if (sub->index != nullptr) {
                appendCallArgWithABI(*call, sub->index, sub->resolvedDecl, 0u);
            }
            std::unique_ptr<HIRExpr> resultExpr;
            if (sub->richType.isReference
                && (sub->richType.base != BaseTypeKind::Struct || sub->richType.isPointer())) {
                Type valT = sub->richType;
                valT.isReference = false;
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = valT.toTypeKind();
                load->richType = valT;
                load->address = std::move(call);
                load->sizeBytes = static_cast<uint8_t>(valT.scalarSizeBytes());
                load->isSigned = valT.isSigned();
                resultExpr = std::move(load);
            } else {
                resultExpr = wrapCallAggregateReturn(std::move(call), sub->richType);
            }
            if (isStaticSub && baseEval != nullptr) {
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = resultExpr->type;
                seq->richType = resultExpr->richType;
                auto evalStmt = std::make_unique<HIRExprStmt>();
                evalStmt->expr = std::move(baseEval);
                seq->stmts.push_back(std::move(evalStmt));
                seq->result = std::move(resultExpr);
                return seq;
            }
            return resultExpr;
        }
        // [ISO/IEC 14882:2024 §7.3.3] Sub-array subscript decays to pointer to first element.
        if (sub->richType.isArray()) {
            auto addr = lowerLValueAddr(sub);
            if (addr != nullptr) {
                addr->type = TypeKind::Int64;
                addr->richType = sub->richType;
                addr->richType.isReference = false;
                addr->richType.isRvalueRef = false;
                addr->richType.arrayLength = 0;
                addr->richType.pointerDepth += 1;
                addr->richType.canonicalType = QualType { };
            }
            return addr;
        }
        auto load = std::make_unique<HIRLoadMemExpr>();
        load->type = sub->inferredType;
        load->richType = sub->richType;
        load->address = lowerLValueAddr(sub);
        load->sizeBytes = static_cast<uint8_t>(sub->richType.scalarSizeBytes());
        load->isSigned = sub->richType.isSigned();
        load->isVolatile = sub->richType.isVolatile;
        return load;
    }
    if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
        // [ISO/IEC 14882:2024 §7.6.16] Struct-valued conditional expressions yield the selected object address.
        const bool isStructVal = tern->richType.base == BaseTypeKind::Struct
            && !tern->richType.isPointer() && !tern->richType.isArray();
        if (isStructVal && !tern->isLValue) {
            const StructDecl* tSd = findStructDecl(tu_, tern->richType.structName);
            if (tSd != nullptr && abi_.isNonTrivialForCalls(tSd, &tu_)) {
                // [ISO/IEC 14882:2024 §7.6.16/5] Materialize prvalue result per branch so lvalue branches are copied, not moved.
                Type tmpT = tern->richType;
                tmpT.isReference = false;
                tmpT.isRvalueRef = false;
                tmpT.isConst = false;
                tmpT.isPointeeConst = false;
                const uint32_t tmpSlot = declareLocal("__tern_tmp_" + std::to_string(func_.localTypes.size()), tmpT);
                registerTempDestructorIfExtended(tmpSlot, tmpT);
                auto decl = std::make_unique<HIRVarDeclStmt>();
                decl->localIndex = tmpSlot;
                decl->type = tmpT.toTypeKind();
                decl->richType = tmpT;
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Int64;
                seq->richType = tmpT;
                seq->stmts.push_back(std::move(decl));
                auto makeDst = [&]() {
                    auto a = std::make_unique<HIRAddrOfLocalExpr>();
                    a->type = TypeKind::Int64;
                    a->richType.base = BaseTypeKind::UInt64;
                    a->localIndex = tmpSlot;
                    return a;
                };
                auto ifStmt = std::make_unique<HIRIfStmt>();
                ifStmt->condition = wrapImplicitCast(lowerExpr(tern->condition), Type::fromTypeKind(TypeKind::Bool));
                const bool thenMove = !tern->thenExpr->isLValue || tern->thenExpr->richType.isRvalueRef;
                emitStructCopyOrMove(
                    tSd,
                    makeDst(),
                    adjustStructPtrConversion(
                        lowerStructAddr(tern->thenExpr), tern->thenExpr->richType, tern->richType, false),
                    thenMove,
                    ifStmt->thenStmts);
                const bool elseMove = !tern->elseExpr->isLValue || tern->elseExpr->richType.isRvalueRef;
                emitStructCopyOrMove(
                    tSd,
                    makeDst(),
                    adjustStructPtrConversion(
                        lowerStructAddr(tern->elseExpr), tern->elseExpr->richType, tern->richType, false),
                    elseMove,
                    ifStmt->elseStmts);
                seq->stmts.push_back(std::move(ifStmt));
                auto outAddr = makeDst();
                outAddr->richType = tmpT;
                seq->result = std::move(outAddr);
                return seq;
            }
        }
        // [ISO/IEC 14882:2024 §7.6.16] Value-context conditional expression strips reference qualification so callers do not double-dereference.
        Type valType = tern->richType;
        valType.isReference = false;
        valType.isRvalueRef = false;
        auto node = std::make_unique<HIRTernaryExpr>();
        node->type = isStructVal ? TypeKind::Int64 : valType.toTypeKind();
        node->richType = valType;
        node->condition = wrapImplicitCast(lowerExpr(tern->condition), Type::fromTypeKind(TypeKind::Bool));
        if (isStructVal) {
            node->thenExpr = adjustStructPtrConversion(
                lowerStructAddr(tern->thenExpr), tern->thenExpr->richType, valType, false);
            node->elseExpr = adjustStructPtrConversion(
                lowerStructAddr(tern->elseExpr), tern->elseExpr->richType, valType, false);
        } else {
            node->thenExpr = wrapImplicitCast(lowerExpr(tern->thenExpr), valType);
            node->elseExpr = wrapImplicitCast(lowerExpr(tern->elseExpr), valType);
        }
        return node;
    }
    if (const auto* binary = dynamic_cast<const BinaryExpr*>(expr)) {
        if ((binary->op == BinaryOp::DotStar || binary->op == BinaryOp::ArrowStar)
            && binary->resolvedDecl == nullptr) {
            auto addr = lowerLValueAddr(binary);
            if ((binary->richType.base == BaseTypeKind::Struct && !binary->richType.isPointer()
                    && !binary->richType.isReference)
                || binary->richType.isArray()) {
                return addr;
            }
            auto load = std::make_unique<HIRLoadMemExpr>();
            load->type = binary->inferredType;
            load->richType = binary->richType;
            load->address = std::move(addr);
            load->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, binary->richType.scalarSizeBytes()));
            load->isSigned = binary->richType.isSigned();
            load->isVolatile = binary->richType.isVolatile;
            return load;
        }
        if (binary->resolvedDecl != nullptr) {
            const FunctionDecl* opDecl = binary->resolvedDecl;
            const Expr* effLhs = binary->isRewrittenReversed ? binary->rhs : binary->lhs;
            const Expr* effRhs = binary->isRewrittenReversed ? binary->lhs : binary->rhs;
            const bool isAssignSeq = !binary->isRewrittenReversed
                && (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd);
            auto call = std::make_unique<HIRCallExpr>();
            call->type = opDecl->returnRichType.toTypeKind();
            call->richType = opDecl->returnRichType;
            call->calleeSymbol = abi_.mangleItaniumSymbol(*opDecl);
            auto lowerArgWithAbi = [&](const Expr* argExpr, size_t pIdx, SysVParamABI& outAbi) -> std::unique_ptr<HIRExpr> {
                if (pIdx < opDecl->params.size()) {
                    const Type& pT = opDecl->params[pIdx].richType;
                    SysVParamABI argABI = abi_.classifySysVType(pT, &tu_);
                    if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
                        argABI = SysVParamABI { };
                    }
                    outAbi = argABI;
                    return lowerArgForParam(argExpr, pT);
                }
                outAbi = abi_.classifySysVType(argExpr->richType, &tu_);
                return lowerExpr(argExpr);
            };
            auto lowerArg = [&](const Expr* argExpr, size_t pIdx) -> std::unique_ptr<HIRExpr> {
                SysVParamABI argABI { };
                auto lowered = lowerArgWithAbi(argExpr, pIdx, argABI);
                call->callArgABIs.push_back(argABI);
                return lowered;
            };
            if (isAssignSeq) {
                // [ISO/IEC 14882:2024 §12.2.2.3/2] Evaluate RHS before LHS for overloaded assignment operators.
                SysVParamABI rhsAbi { };
                auto rhsArg = lowerArgWithAbi(effRhs, opDecl->isMemberMethod ? 0 : 1, rhsAbi);
                if (rhsArg == nullptr) {
                    auto zero = std::make_unique<HIRIntConst>();
                    zero->type = effRhs->richType.toTypeKind();
                    zero->richType = effRhs->richType;
                    zero->value = 0;
                    rhsArg = std::move(zero);
                }
                Type rhsSlotT = rhsArg->richType;
                if (rhsArg->type == TypeKind::Int64
                    && (rhsArg->richType.isReference || rhsArg->richType.base == BaseTypeKind::Struct)) {
                    rhsSlotT = Type { };
                    rhsSlotT.base = BaseTypeKind::UInt64;
                } else {
                    rhsSlotT.isReference = false;
                    rhsSlotT.isRvalueRef = false;
                }
                const uint32_t rhsSlot = declareLocal(
                    "__op_rhs_" + std::to_string(func_.localTypes.size()),
                    rhsSlotT);
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = call->type;
                seq->richType = call->richType;
                auto saveRhs = std::make_unique<HIRVarDeclStmt>();
                saveRhs->type = rhsArg->type;
                saveRhs->richType = rhsSlotT;
                saveRhs->localIndex = rhsSlot;
                saveRhs->initializer = std::move(rhsArg);
                seq->stmts.push_back(std::move(saveRhs));

                SysVParamABI lhsAbi { };
                std::unique_ptr<HIRExpr> lhsArg;
                if (opDecl->isMemberMethod) {
                    const bool lhsAddrReady = effLhs->richType.isReference
                        && dynamic_cast<const SubscriptExpr*>(effLhs) == nullptr;
                    if (lhsAddrReady) {
                        lhsArg = lowerExpr(effLhs);
                    } else if (effLhs->isLValue) {
                        lhsArg = lowerLValueAddr(effLhs);
                    } else {
                        Type refPlaceholder;
                        refPlaceholder.base = BaseTypeKind::Void;
                        refPlaceholder.isReference = true;
                        lhsArg = lowerArgForParam(effLhs, refPlaceholder);
                    }
                } else {
                    lhsArg = lowerArgWithAbi(effLhs, 0, lhsAbi);
                }
                call->args.push_back(std::move(lhsArg));
                call->callArgABIs.push_back(lhsAbi);
                auto rhsRef = std::make_unique<HIRLocalRef>();
                rhsRef->type = rhsSlotT.toTypeKind();
                rhsRef->richType = rhsSlotT;
                rhsRef->localIndex = rhsSlot;
                call->args.push_back(std::move(rhsRef));
                call->callArgABIs.push_back(rhsAbi);
                seq->result = wrapCallAggregateReturn(std::move(call), opDecl->returnRichType);
                return seq;
            }
            if (opDecl->isMemberMethod) {
                const bool lhsAddrReady = effLhs->richType.isReference
                    && dynamic_cast<const SubscriptExpr*>(effLhs) == nullptr;
                if (lhsAddrReady) {
                    call->args.push_back(lowerExpr(effLhs));
                } else if (effLhs->isLValue) {
                    call->args.push_back(lowerLValueAddr(effLhs));
                } else {
                    Type refPlaceholder;
                    refPlaceholder.base = BaseTypeKind::Void;
                    refPlaceholder.isReference = true;
                    call->args.push_back(lowerArgForParam(effLhs, refPlaceholder));
                }
                call->callArgABIs.push_back(SysVParamABI { });
                call->args.push_back(lowerArg(effRhs, 0));
            } else {
                call->args.push_back(lowerArg(effLhs, 0));
                call->args.push_back(lowerArg(effRhs, 1));
            }

            std::unique_ptr<HIRExpr> resExpr = wrapCallAggregateReturn(std::move(call), opDecl->returnRichType);
            if (binary->usesSynthesizedCompare) {
                if (binary->synthesizedRelDecl != nullptr) {
                    const Type ordT = opDecl->returnRichType;
                    if (abi_.classifySysVType(ordT, &tu_).isAggregate) {
                        auto zero = std::make_unique<HIRIntConst>();
                        zero->type = TypeKind::Int32;
                        zero->richType = Type::fromTypeKind(TypeKind::Int32);
                        zero->value = 0;

                        auto relCall = std::make_unique<HIRCallExpr>();
                        relCall->type = TypeKind::Bool;
                        relCall->richType = Type::fromTypeKind(TypeKind::Bool);
                        relCall->calleeSymbol = abi_.mangleItaniumSymbol(*binary->synthesizedRelDecl);
                        relCall->args.push_back(std::move(resExpr));
                        relCall->args.push_back(std::move(zero));
                        resExpr = std::move(relCall);
                    } else {
                        const uint32_t tmpOrd = declareLocal(
                            "__ord_tmp_" + std::to_string(func_.localTypes.size()),
                            ordT);
                        auto decl = std::make_unique<HIRVarDeclStmt>();
                        decl->localIndex = tmpOrd;
                        decl->type = ordT.toTypeKind();
                        decl->richType = ordT;
                        decl->initializer = std::move(resExpr);

                        auto seq = std::make_unique<HIRSeqExpr>();
                        seq->type = TypeKind::Bool;
                        seq->richType = Type::fromTypeKind(TypeKind::Bool);
                        seq->stmts.push_back(std::move(decl));

                        auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                        addr->type = TypeKind::Int64;
                        addr->richType.base = BaseTypeKind::UInt64;
                        addr->localIndex = tmpOrd;

                        auto zero = std::make_unique<HIRIntConst>();
                        zero->type = TypeKind::Int32;
                        zero->richType = Type::fromTypeKind(TypeKind::Int32);
                        zero->value = 0;

                        auto relCall = std::make_unique<HIRCallExpr>();
                        relCall->type = TypeKind::Bool;
                        relCall->richType = Type::fromTypeKind(TypeKind::Bool);
                        relCall->calleeSymbol = abi_.mangleItaniumSymbol(*binary->synthesizedRelDecl);
                        relCall->args.push_back(std::move(addr));
                        relCall->args.push_back(std::move(zero));
                        seq->result = std::move(relCall);
                        resExpr = std::move(seq);
                    }
                } else {
                    auto zero = std::make_unique<HIRIntConst>();
                    zero->type = TypeKind::Int32;
                    zero->richType = Type::fromTypeKind(TypeKind::Int32);
                    zero->value = 0;
                    auto cmpNode = std::make_unique<HIRBinaryExpr>();
                    cmpNode->type = TypeKind::Bool;
                    cmpNode->richType = Type::fromTypeKind(TypeKind::Bool);
                    cmpNode->op = binary->synthesizedCompareOp;
                    cmpNode->lhs = std::move(resExpr);
                    cmpNode->rhs = std::move(zero);
                    resExpr = std::move(cmpNode);
                }
            }
            if (binary->isRewrittenNegated) {
                auto notNode = std::make_unique<HIRUnaryExpr>();
                notNode->type = TypeKind::Bool;
                notNode->richType = Type::fromTypeKind(TypeKind::Bool);
                notNode->op = UnaryOp::LogicalNot;
                notNode->operand = std::move(resExpr);
                resExpr = std::move(notNode);
            }
            return resExpr;
        }
        if (binary->op == BinaryOp::LogicalAnd || binary->op == BinaryOp::LogicalOr) {
            auto node = std::make_unique<HIRLogicalExpr>();
            node->type = TypeKind::Bool;
            node->richType = binary->richType;
            node->isOr = (binary->op == BinaryOp::LogicalOr);
            node->lhs = wrapImplicitCast(lowerExpr(binary->lhs), Type::fromTypeKind(TypeKind::Bool));
            node->rhs = wrapImplicitCast(lowerExpr(binary->rhs), Type::fromTypeKind(TypeKind::Bool));
            return node;
        }
        if (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd) {
            auto buildAssignRhs = [&](std::unique_ptr<HIRExpr> curLhs,
                                      std::unique_ptr<HIRExpr> rhsVal) -> std::unique_ptr<HIRExpr> {
                Type lhsValT = binary->lhs->richType;
                lhsValT.isReference = false;
                if (binary->op == BinaryOp::Assign) {
                    return wrapImplicitCast(std::move(rhsVal), lhsValT);
                }
                BinaryOp arith = BinaryOp::Add;
                switch (binary->op) {
                case BinaryOp::CompoundAdd:
                    arith = BinaryOp::Add;
                    break;
                case BinaryOp::CompoundSub:
                    arith = BinaryOp::Sub;
                    break;
                case BinaryOp::CompoundMul:
                    arith = BinaryOp::Mul;
                    break;
                case BinaryOp::CompoundDiv:
                    arith = BinaryOp::Div;
                    break;
                case BinaryOp::CompoundMod:
                    arith = BinaryOp::Mod;
                    break;
                case BinaryOp::CompoundBitAnd:
                    arith = BinaryOp::BitAnd;
                    break;
                case BinaryOp::CompoundBitOr:
                    arith = BinaryOp::BitOr;
                    break;
                case BinaryOp::CompoundBitXor:
                    arith = BinaryOp::BitXor;
                    break;
                case BinaryOp::CompoundShl:
                    arith = BinaryOp::Shl;
                    break;
                case BinaryOp::CompoundShr:
                    arith = BinaryOp::Shr;
                    break;
                default:
                    break;
                }
                Type opCommonT = lhsValT;
                if ((binary->op == BinaryOp::CompoundAdd || binary->op == BinaryOp::CompoundSub)
                    && lhsValT.isPointer()) {
                    // [ISO/IEC 14882:2024 §7.6.19] Pointer arithmetic scaling on compound assignment.
                    Type pointee = lhsValT;
                    --pointee.pointerDepth;
                    const uint64_t elemSz = sizeOfType(pointee);
                    auto scaledRhs = wrapImplicitCast(std::move(rhsVal), Type::fromTypeKind(TypeKind::Int64));
                    if (elemSz > 1) {
                        auto szConst = std::make_unique<HIRIntConst>();
                        szConst->type = TypeKind::Int64;
                        szConst->richType.base = BaseTypeKind::Int64;
                        szConst->value = static_cast<int64_t>(elemSz);
                        auto mul = std::make_unique<HIRBinaryExpr>();
                        mul->type = TypeKind::Int64;
                        mul->richType.base = BaseTypeKind::Int64;
                        mul->op = BinaryOp::Mul;
                        mul->lhs = std::move(scaledRhs);
                        mul->rhs = std::move(szConst);
                        scaledRhs = std::move(mul);
                    }
                    auto comb = std::make_unique<HIRBinaryExpr>();
                    comb->type = lhsValT.toTypeKind();
                    comb->richType = lhsValT;
                    comb->op = arith;
                    comb->lhs = std::move(curLhs);
                    comb->rhs = std::move(scaledRhs);
                    return comb;
                }
                if (lhsValT.isFloatingPoint() || binary->rhs->richType.isFloatingPoint()) {
                    const bool isWide = (lhsValT.base == BaseTypeKind::Float64 || lhsValT.base == BaseTypeKind::LongDouble
                        || binary->rhs->richType.base == BaseTypeKind::Float64 || binary->rhs->richType.base == BaseTypeKind::LongDouble);
                    opCommonT = isWide
                        ? Type::fromTypeKind(TypeKind::Float64)
                        : Type::fromTypeKind(TypeKind::Float32);
                }
                auto comb = std::make_unique<HIRBinaryExpr>();
                comb->type = opCommonT.toTypeKind();
                comb->richType = opCommonT;
                comb->op = arith;
                comb->lhs = wrapImplicitCast(std::move(curLhs), opCommonT);
                comb->rhs = wrapImplicitCast(std::move(rhsVal), opCommonT);
                return wrapImplicitCast(std::move(comb), lhsValT);
            };
            auto makeRhs = [&](std::unique_ptr<HIRExpr> curLhs) -> std::unique_ptr<HIRExpr> {
                // [ISO/IEC 14882:2024 §7.3.3] Array-to-pointer conversion on assignment rhs.
                auto rhsVal = (binary->op == BinaryOp::Assign && binary->rhs->richType.isArray())
                    ? lowerLValueAddr(binary->rhs)
                    : lowerExpr(binary->rhs);
                return buildAssignRhs(std::move(curLhs), std::move(rhsVal));
            };

            Type lvalT = binary->lhs->richType;
            lvalT.isReference = false;
            // [ISO/IEC 14882:2024 §11.4.6] Copy-assign local and memory struct values bytewise instead of storing a temporary address.
            if (binary->op == BinaryOp::Assign && lvalT.base == BaseTypeKind::Struct
                && !lvalT.isPointer() && !lvalT.isArray()) {
                const uint64_t sz = sizeOfType(lvalT);
                Type ptrT { };
                ptrT.base = BaseTypeKind::UInt64;
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Int64;
                seq->richType = ptrT;

                const bool isEmptyInit = (dynamic_cast<const InitListExpr*>(binary->rhs) != nullptr
                    && static_cast<const InitListExpr*>(binary->rhs)->elements.empty());
                const auto* rhsCall = dynamic_cast<const CallExpr*>(binary->rhs);
                const bool isDirectCtor = (rhsCall != nullptr && rhsCall->args.empty()
                    && !rhsCall->isLValue && !rhsCall->richType.isReference
                    && rhsCall->resolvedDecl != nullptr && rhsCall->resolvedDecl->isConstructor);

                uint32_t srcSlot = 0;
                bool hasSavedSrc = false;
                if (!isEmptyInit && !isDirectCtor) {
                    // [ISO/IEC 14882:2024 §7.6.19] Sequence right operand before left operand.
                    srcSlot = declareLocal(
                        "__struct_assign_src_" + std::to_string(func_.localTypes.size()),
                        ptrT);
                    auto saveSrc = std::make_unique<HIRVarDeclStmt>();
                    saveSrc->type = TypeKind::Int64;
                    saveSrc->richType = ptrT;
                    saveSrc->localIndex = srcSlot;
                    saveSrc->initializer = lowerStructAddr(binary->rhs);
                    seq->stmts.push_back(std::move(saveSrc));
                    hasSavedSrc = true;
                }

                const uint32_t dstSlot = declareLocal(
                    "__struct_assign_dst_" + std::to_string(func_.localTypes.size()),
                    ptrT);
                auto saveDst = std::make_unique<HIRVarDeclStmt>();
                saveDst->type = TypeKind::Int64;
                saveDst->richType = ptrT;
                saveDst->localIndex = dstSlot;
                saveDst->initializer = lowerLValueAddr(binary->lhs);
                seq->stmts.push_back(std::move(saveDst));
                auto makeDstRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                    auto ref = std::make_unique<HIRLocalRef>();
                    ref->type = TypeKind::Int64;
                    ref->richType = ptrT;
                    ref->localIndex = dstSlot;
                    return ref;
                };
                if (isEmptyInit) {
                    // [ISO/IEC 14882:2024 §9.4.2] Value-initialize target struct storage in place to avoid large stack temporaries.
                    emitZeroBytes(makeDstRef(), sz, seq->stmts);
                    if (const StructDecl* sd = findStructDecl(tu_, lvalT.structName); sd != nullptr) {
                        emitStructDefaultMemberInits(sd, dstSlot, 0u, { }, true, seq->stmts, true);
                    }
                } else if (isDirectCtor) {
                    directStructDest_ = makeDstRef();
                    directStructConsumed_ = false;
                    auto rhsExpr = lowerExpr(rhsCall);
                    directStructDest_.reset();
                    if (directStructConsumed_) {
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(rhsExpr);
                        seq->stmts.push_back(std::move(es));
                    } else {
                        emitCopyBytes(makeDstRef(), std::move(rhsExpr), sz, seq->stmts);
                    }
                } else if (hasSavedSrc) {
                    auto srcRef = std::make_unique<HIRLocalRef>();
                    srcRef->type = TypeKind::Int64;
                    srcRef->richType = ptrT;
                    srcRef->localIndex = srcSlot;
                    const StructDecl* sd = findStructDecl(tu_, lvalT.structName);
                    if (sd != nullptr && abi_.isNonTrivialForCalls(sd, &tu_)) {
                        const bool preferMove = !binary->rhs->isLValue || binary->rhs->richType.isRvalueRef;
                        emitStructCopyOrMoveAssign(sd, makeDstRef(), std::move(srcRef), preferMove, seq->stmts);
                    } else {
                        emitCopyBytes(makeDstRef(), std::move(srcRef), sz, seq->stmts);
                    }
                }
                seq->result = makeDstRef();
                return seq;
            }
            if (const auto* lhsRef = dynamic_cast<const DeclRefExpr*>(binary->lhs)) {
                uint32_t localIdx = 0;
                if (findLocal(lhsRef->name, localIdx) && !lhsRef->richType.isReference) {
                    auto cur = std::make_unique<HIRLocalRef>();
                    cur->type = binary->inferredType;
                    cur->richType = binary->richType;
                    cur->localIndex = localIdx;
                    auto node = std::make_unique<HIRAssignExpr>();
                    node->type = binary->inferredType;
                    node->richType = binary->richType;
                    node->localIndex = localIdx;
                    node->value = makeRhs(std::move(cur));
                    return node;
                }
            }
            if (const auto* lhsMem = dynamic_cast<const MemberExpr*>(binary->lhs);
                lhsMem != nullptr && lhsMem->isBitfield) {
                // [ISO/IEC 14882:2024 §7.6.19] Sequence right operand before left operand and evaluate left operand once.
                Type ptrT { };
                ptrT.base = BaseTypeKind::UInt64;
                auto rhsInit = lowerExpr(binary->rhs);
                Type rhsT = rhsInit->richType;
                rhsT.isReference = false;
                const uint32_t rhsSlot = declareLocal(
                    "__bf_rhs_" + std::to_string(func_.localTypes.size()),
                    rhsT);
                const uint32_t addrSlot = declareLocal(
                    "__bf_addr_" + std::to_string(func_.localTypes.size()),
                    ptrT);
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = lhsMem->inferredType;
                seq->richType = lhsMem->richType;
                auto saveRhs = std::make_unique<HIRVarDeclStmt>();
                saveRhs->type = rhsInit->type;
                saveRhs->richType = rhsT;
                saveRhs->localIndex = rhsSlot;
                saveRhs->initializer = std::move(rhsInit);
                seq->stmts.push_back(std::move(saveRhs));
                auto saveAddr = std::make_unique<HIRVarDeclStmt>();
                saveAddr->type = TypeKind::Int64;
                saveAddr->richType = ptrT;
                saveAddr->localIndex = addrSlot;
                saveAddr->initializer = lowerLValueAddr(lhsMem);
                seq->stmts.push_back(std::move(saveAddr));
                auto makeAddrRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                    auto r = std::make_unique<HIRLocalRef>();
                    r->type = TypeKind::Int64;
                    r->richType = ptrT;
                    r->localIndex = addrSlot;
                    return r;
                };
                auto rhsRef = std::make_unique<HIRLocalRef>();
                rhsRef->type = rhsT.toTypeKind();
                rhsRef->richType = rhsT;
                rhsRef->localIndex = rhsSlot;
                if (binary->op == BinaryOp::Assign) {
                    seq->result = emitStoreBitfield(
                        makeAddrRef(),
                        lhsMem->bitStorageSizeBytes,
                        lhsMem->bitOffset,
                        lhsMem->bitWidth,
                        lhsMem->richType,
                        std::move(rhsRef));
                    return seq;
                }
                auto rawLoad = std::make_unique<HIRLoadMemExpr>();
                rawLoad->type = (lhsMem->bitStorageSizeBytes == 8u) ? TypeKind::Int64 : TypeKind::Int32;
                rawLoad->richType.base = (lhsMem->bitStorageSizeBytes == 8u) ? BaseTypeKind::UInt64 : BaseTypeKind::UInt32;
                rawLoad->address = makeAddrRef();
                rawLoad->sizeBytes = lhsMem->bitStorageSizeBytes;
                rawLoad->isSigned = false;
                auto curBf = emitExtractBitfield(
                    std::move(rawLoad), lhsMem->bitOffset, lhsMem->bitWidth, lhsMem->richType);
                seq->result = emitStoreBitfield(
                    makeAddrRef(),
                    lhsMem->bitStorageSizeBytes,
                    lhsMem->bitOffset,
                    lhsMem->bitWidth,
                    lhsMem->richType,
                    buildAssignRhs(std::move(curBf), std::move(rhsRef)));
                return seq;
            }
            // [ISO/IEC 14882:2024 §7.6.19] Sequence right operand before left operand and evaluate left operand once.
            Type ptrT { };
            ptrT.base = BaseTypeKind::UInt64;
            auto rhsInit = (binary->op == BinaryOp::Assign && binary->rhs->richType.isArray()
                               && !binary->rhs->richType.isPointer())
                ? lowerLValueAddr(binary->rhs)
                : lowerExpr(binary->rhs);
            if (binary->op == BinaryOp::Assign) {
                rhsInit = wrapImplicitCast(std::move(rhsInit), lvalT);
            }
            if (rhsInit == nullptr) {
                auto zero = std::make_unique<HIRIntConst>();
                zero->type = lvalT.toTypeKind();
                zero->richType = lvalT;
                zero->value = 0;
                rhsInit = std::move(zero);
            }
            Type rhsSlotT = rhsInit->richType;
            rhsSlotT.isReference = false;
            rhsSlotT.isRvalueRef = false;
            if (binary->op == BinaryOp::Assign && rhsInit->type == TypeKind::Int64 && lvalT.isPointer()) {
                rhsSlotT = lvalT;
            }
            const uint32_t rhsSlot = declareLocal(
                "__assign_rhs_" + std::to_string(func_.localTypes.size()),
                rhsSlotT);
            const uint32_t lhsSlot = declareLocal(
                "__assign_lhs_" + std::to_string(func_.localTypes.size()),
                ptrT);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = lvalT.toTypeKind();
            seq->richType = lvalT;
            auto saveRhs = std::make_unique<HIRVarDeclStmt>();
            saveRhs->type = rhsInit->type;
            saveRhs->richType = rhsSlotT;
            saveRhs->localIndex = rhsSlot;
            saveRhs->initializer = std::move(rhsInit);
            seq->stmts.push_back(std::move(saveRhs));
            auto saveLhs = std::make_unique<HIRVarDeclStmt>();
            saveLhs->type = TypeKind::Int64;
            saveLhs->richType = ptrT;
            saveLhs->localIndex = lhsSlot;
            saveLhs->initializer = lowerLValueAddr(binary->lhs);
            seq->stmts.push_back(std::move(saveLhs));
            auto makeLhsRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                auto r = std::make_unique<HIRLocalRef>();
                r->type = TypeKind::Int64;
                r->richType = ptrT;
                r->localIndex = lhsSlot;
                return r;
            };
            auto rhsRef = std::make_unique<HIRLocalRef>();
            rhsRef->type = rhsSlotT.toTypeKind();
            rhsRef->richType = rhsSlotT;
            rhsRef->localIndex = rhsSlot;

            auto store = std::make_unique<HIRStoreMemExpr>();
            store->type = lvalT.toTypeKind();
            store->richType = lvalT;
            store->address = makeLhsRef();
            if (binary->op == BinaryOp::Assign) {
                store->value = std::move(rhsRef);
            } else {
                auto cur = std::make_unique<HIRLoadMemExpr>();
                cur->type = lvalT.toTypeKind();
                cur->richType = lvalT;
                cur->address = makeLhsRef();
                cur->sizeBytes = static_cast<uint8_t>(lvalT.scalarSizeBytes());
                cur->isSigned = lvalT.isSigned();
                cur->isVolatile = lvalT.isVolatile;
                store->value = buildAssignRhs(std::move(cur), std::move(rhsRef));
            }
            store->sizeBytes = static_cast<uint8_t>(lvalT.scalarSizeBytes());
            store->isVolatile = lvalT.isVolatile;
            seq->result = std::move(store);
            return seq;
        }

        // Pointer arithmetic scaling: ptr + idx -> ptr + idx * pointeeSize.
        auto lhsExpr = binary->lhs->richType.isArray() ? lowerLValueAddr(binary->lhs) : lowerExpr(binary->lhs);
        auto rhsExpr = binary->rhs->richType.isArray() ? lowerLValueAddr(binary->rhs) : lowerExpr(binary->rhs);
        if ((binary->op == BinaryOp::Add || binary->op == BinaryOp::Sub)
            && (binary->lhs->richType.isPointer() || binary->lhs->richType.isArray())
            && !binary->rhs->richType.isPointer() && !binary->rhs->richType.isArray()) {
            Type pointee = binary->lhs->richType;
            if (pointee.isArray()) {
                pointee.arrayLength = 0;
            } else {
                --pointee.pointerDepth;
            }
            const uint64_t elemSz = sizeOfType(pointee);
            if (elemSz > 1) {
                auto szConst = std::make_unique<HIRIntConst>();
                szConst->type = TypeKind::Int64;
                szConst->richType.base = BaseTypeKind::Int64;
                szConst->value = static_cast<int64_t>(elemSz);
                auto mul = std::make_unique<HIRBinaryExpr>();
                mul->type = TypeKind::Int64;
                mul->richType.base = BaseTypeKind::Int64;
                mul->op = BinaryOp::Mul;
                mul->lhs = std::move(rhsExpr);
                mul->rhs = std::move(szConst);
                rhsExpr = std::move(mul);
            }
        }
        if (binary->op == BinaryOp::Sub
            && (binary->lhs->richType.isPointer() || binary->lhs->richType.isArray())
            && (binary->rhs->richType.isPointer() || binary->rhs->richType.isArray())) {
            Type pointee = binary->lhs->richType;
            if (pointee.isArray()) {
                pointee.arrayLength = 0;
            } else {
                --pointee.pointerDepth;
            }
            const uint64_t elemSz = sizeOfType(pointee);
            if (elemSz > 1) {
                auto subNode = std::make_unique<HIRBinaryExpr>();
                subNode->type = TypeKind::Int64;
                subNode->richType.base = BaseTypeKind::Int64;
                subNode->op = BinaryOp::Sub;
                subNode->lhs = std::move(lhsExpr);
                subNode->rhs = std::move(rhsExpr);
                auto szConst = std::make_unique<HIRIntConst>();
                szConst->type = TypeKind::Int64;
                szConst->richType.base = BaseTypeKind::Int64;
                szConst->value = static_cast<int64_t>(elemSz);
                auto divNode = std::make_unique<HIRBinaryExpr>();
                divNode->type = TypeKind::Int64;
                divNode->richType.base = BaseTypeKind::Int64;
                divNode->op = BinaryOp::Div;
                divNode->lhs = std::move(subNode);
                divNode->rhs = std::move(szConst);
                return divNode;
            }
        }
        auto node = std::make_unique<HIRBinaryExpr>();
        node->type = binary->inferredType;
        node->richType = binary->richType;
        node->op = binary->op;
        if (lhsExpr != nullptr && lhsExpr->richType.isReference
            && (lhsExpr->richType.base != BaseTypeKind::Struct || lhsExpr->richType.isPointer())) {
            Type lvalT = lhsExpr->richType;
            lvalT.isReference = false;
            lhsExpr = wrapImplicitCast(std::move(lhsExpr), lvalT);
        }
        if (rhsExpr != nullptr && rhsExpr->richType.isReference
            && (rhsExpr->richType.base != BaseTypeKind::Struct || rhsExpr->richType.isPointer())) {
            Type rvalT = rhsExpr->richType;
            rvalT.isReference = false;
            rhsExpr = wrapImplicitCast(std::move(rhsExpr), rvalT);
        }
        if (binary->lhs->richType.isFloatingPoint() || binary->rhs->richType.isFloatingPoint()) {
            const bool isWide = (binary->lhs->richType.base == BaseTypeKind::Float64
                || binary->lhs->richType.base == BaseTypeKind::LongDouble
                || binary->rhs->richType.base == BaseTypeKind::Float64
                || binary->rhs->richType.base == BaseTypeKind::LongDouble);
            const Type fpCommon = isWide
                ? Type::fromTypeKind(TypeKind::Float64)
                : Type::fromTypeKind(TypeKind::Float32);
            lhsExpr = wrapImplicitCast(std::move(lhsExpr), fpCommon);
            rhsExpr = wrapImplicitCast(std::move(rhsExpr), fpCommon);
        }
        node->lhs = std::move(lhsExpr);
        node->rhs = std::move(rhsExpr);
        return node;
    }
    if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(expr)) {
        Type srcCore = dc->expr->richType;
        srcCore.isReference = false;
        srcCore.pointerDepth = 0;
        Type dstCore = dc->targetType;
        dstCore.isReference = false;
        dstCore.pointerDepth = 0;
        if (dstCore.base == BaseTypeKind::Void) {
            // [Itanium C++ ABI §2.9.7] dynamic_cast<void*>(p) adds vptr[-2] (offset_to_top).
            Type u64T { };
            u64T.base = BaseTypeKind::UInt64;
            const uint32_t ptrSlot = declareLocal("__dc_void_" + std::to_string(func_.localTypes.size()), dc->targetType);
            auto decl = std::make_unique<HIRVarDeclStmt>();
            decl->localIndex = ptrSlot;
            decl->type = TypeKind::Int64;
            decl->richType = dc->targetType;
            decl->initializer = lowerExpr(dc->expr);

            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType = dc->targetType;
            seq->stmts.push_back(std::move(decl));

            auto makePtrRef = [&]() {
                auto r = std::make_unique<HIRLocalRef>();
                r->type = TypeKind::Int64;
                r->richType = dc->targetType;
                r->localIndex = ptrSlot;
                return r;
            };
            auto vptr = std::make_unique<HIRLoadMemExpr>();
            vptr->type = TypeKind::Int64;
            vptr->richType = u64T;
            vptr->address = makePtrRef();
            vptr->sizeBytes = 8u;
            vptr->isSigned = false;

            auto off16 = std::make_unique<HIRIntConst>();
            off16->type = TypeKind::Int64;
            off16->richType = u64T;
            off16->value = 16;
            auto topAddr = std::make_unique<HIRBinaryExpr>();
            topAddr->type = TypeKind::Int64;
            topAddr->richType = u64T;
            topAddr->op = BinaryOp::Sub;
            topAddr->lhs = std::move(vptr);
            topAddr->rhs = std::move(off16);

            auto offTop = std::make_unique<HIRLoadMemExpr>();
            offTop->type = TypeKind::Int64;
            offTop->richType = Type::fromTypeKind(TypeKind::Int64);
            offTop->address = std::move(topAddr);
            offTop->sizeBytes = 8u;
            offTop->isSigned = true;

            auto adj = std::make_unique<HIRBinaryExpr>();
            adj->type = TypeKind::Int64;
            adj->richType = dc->targetType;
            adj->op = BinaryOp::Add;
            adj->lhs = makePtrRef();
            adj->rhs = std::move(offTop);

            auto nullC = std::make_unique<HIRIntConst>();
            nullC->type = TypeKind::Int64;
            nullC->richType = dc->targetType;
            nullC->value = 0;

            auto tern = std::make_unique<HIRTernaryExpr>();
            tern->type = TypeKind::Int64;
            tern->richType = dc->targetType;
            tern->condition = makePtrRef();
            tern->thenExpr = std::move(adj);
            tern->elseExpr = std::move(nullC);
            seq->result = std::move(tern);
            return seq;
        }

        // [Itanium C++ ABI §2.9.7] Lower class dynamic_cast to __dynamic_cast(sub, src_ti, dst_ti, -1).
        const std::string srcRttiSym = ensureTypeInfoGlobals(srcCore, tu_, module_, emittedRtti_, abi_);
        const std::string dstRttiSym = ensureTypeInfoGlobals(dstCore, tu_, module_, emittedRtti_, abi_);
        auto call = std::make_unique<HIRCallExpr>();
        call->type = TypeKind::Int64;
        call->richType = dc->targetType;
        call->calleeSymbol = "__dynamic_cast";
        call->args.push_back(lowerExpr(dc->expr));

        auto srcTi = std::make_unique<HIRGlobalAddrExpr>();
        srcTi->type = TypeKind::Int64;
        srcTi->richType.base = BaseTypeKind::UInt64;
        srcTi->symbolName = srcRttiSym;
        call->args.push_back(std::move(srcTi));

        auto dstTi = std::make_unique<HIRGlobalAddrExpr>();
        dstTi->type = TypeKind::Int64;
        dstTi->richType.base = BaseTypeKind::UInt64;
        dstTi->symbolName = dstRttiSym;
        call->args.push_back(std::move(dstTi));

        auto hint = std::make_unique<HIRIntConst>();
        hint->type = TypeKind::Int64;
        hint->richType.base = BaseTypeKind::Int64;
        hint->value = -1;
        call->args.push_back(std::move(hint));
        return call;
    }
    if (const auto* bva = dynamic_cast<const BuiltinVaExpr*>(expr)) {
        auto lowerVaListPtr = [&](const Expr* e) -> std::unique_ptr<HIRExpr> {
            if (e->richType.isArray()) {
                return lowerLValueAddr(e);
            }
            return lowerExpr(e);
        };
        if (bva->kind == VaBuiltinKind::Start) {
            auto node = std::make_unique<HIRVaStartExpr>();
            node->type = TypeKind::Void;
            node->richType = Type::fromTypeKind(TypeKind::Void);
            node->vaListAddr = lowerVaListPtr(bva->listExpr);
            return node;
        }
        if (bva->kind == VaBuiltinKind::End) {
            auto node = std::make_unique<HIRIntConst>();
            node->type = TypeKind::Void;
            node->richType = Type::fromTypeKind(TypeKind::Void);
            node->value = 0;
            return node;
        }
        if (bva->kind == VaBuiltinKind::Copy) {
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Void;
            seq->richType = Type::fromTypeKind(TypeKind::Void);
            emitCopyBytes(lowerVaListPtr(bva->listExpr), lowerVaListPtr(bva->secondExpr), 24u, seq->stmts);
            auto z = std::make_unique<HIRIntConst>();
            z->type = TypeKind::Void;
            z->richType = Type::fromTypeKind(TypeKind::Void);
            z->value = 0;
            seq->result = std::move(z);
            return seq;
        }
        // [SysV AMD64 ABI §3.5.7] va_arg(ap, T) reads from reg_save_area or overflow_arg_area.
        Type u64T { };
        u64T.base = BaseTypeKind::UInt64;
        const uint32_t apSlot = declareLocal("__va_ap_" + std::to_string(func_.localTypes.size()), u64T);
        auto apDecl = std::make_unique<HIRVarDeclStmt>();
        apDecl->localIndex = apSlot;
        apDecl->type = TypeKind::Int64;
        apDecl->richType = u64T;
        apDecl->initializer = lowerVaListPtr(bva->listExpr);

        const SysVParamABI vabi = abi_.classifySysVType(bva->targetType, &tu_);
        const bool isFp = !vabi.isAggregate && vabi.argClass == SysVArgClass::SSE;
        const uint32_t addrSlot = declareLocal("__va_ptr_" + std::to_string(func_.localTypes.size()), u64T);
        auto addrDecl = std::make_unique<HIRVarDeclStmt>();
        addrDecl->localIndex = addrSlot;
        addrDecl->type = TypeKind::Int64;
        addrDecl->richType = u64T;

        auto seq = std::make_unique<HIRSeqExpr>();
        seq->type = bva->inferredType;
        seq->richType = bva->targetType;
        seq->stmts.push_back(std::move(apDecl));
        seq->stmts.push_back(std::move(addrDecl));

        auto makeApFieldAddr = [&](int64_t offBytes) -> std::unique_ptr<HIRExpr> {
            auto base = std::make_unique<HIRLocalRef>();
            base->type = TypeKind::Int64;
            base->richType = u64T;
            base->localIndex = apSlot;
            if (offBytes == 0) {
                return base;
            }
            auto c = std::make_unique<HIRIntConst>();
            c->type = TypeKind::Int64;
            c->richType = u64T;
            c->value = offBytes;
            auto add = std::make_unique<HIRBinaryExpr>();
            add->type = TypeKind::Int64;
            add->richType = u64T;
            add->op = BinaryOp::Add;
            add->lhs = std::move(base);
            add->rhs = std::move(c);
            return add;
        };

        auto loadU32 = [&](int64_t offBytes) {
            auto ld = std::make_unique<HIRLoadMemExpr>();
            ld->type = TypeKind::Int32;
            ld->richType.base = BaseTypeKind::UInt32;
            ld->address = makeApFieldAddr(offBytes);
            ld->sizeBytes = 4u;
            ld->isSigned = false;
            return ld;
        };
        auto loadU64 = [&](int64_t offBytes) {
            auto ld = std::make_unique<HIRLoadMemExpr>();
            ld->type = TypeKind::Int64;
            ld->richType = u64T;
            ld->address = makeApFieldAddr(offBytes);
            ld->sizeBytes = 8u;
            ld->isSigned = false;
            return ld;
        };

        if (!vabi.isMemory && !vabi.isAggregate) {
            const int64_t offField = isFp ? 4 : 0;
            const int64_t limit = isFp ? 160 : 40;
            const int64_t step = isFp ? 16 : 8;

            auto limC = std::make_unique<HIRIntConst>();
            limC->type = TypeKind::Int32;
            limC->richType.base = BaseTypeKind::UInt32;
            limC->value = limit;
            auto cond = std::make_unique<HIRBinaryExpr>();
            cond->type = TypeKind::Bool;
            cond->richType = Type::fromTypeKind(TypeKind::Bool);
            cond->op = BinaryOp::Le;
            cond->lhs = loadU32(offField);
            cond->rhs = std::move(limC);

            auto ifs = std::make_unique<HIRIfStmt>();
            ifs->condition = std::move(cond);

            // Then: addr = reg_save_area + offset; offset += step;
            {
                auto rsaPlusOff = std::make_unique<HIRBinaryExpr>();
                rsaPlusOff->type = TypeKind::Int64;
                rsaPlusOff->richType = u64T;
                rsaPlusOff->op = BinaryOp::Add;
                rsaPlusOff->lhs = loadU64(16);
                rsaPlusOff->rhs = loadU32(offField);

                auto asgn = std::make_unique<HIRAssignExpr>();
                asgn->type = TypeKind::Int64;
                asgn->richType = u64T;
                asgn->localIndex = addrSlot;
                asgn->value = std::move(rsaPlusOff);
                auto es1 = std::make_unique<HIRExprStmt>();
                es1->expr = std::move(asgn);
                ifs->thenStmts.push_back(std::move(es1));

                auto stepC = std::make_unique<HIRIntConst>();
                stepC->type = TypeKind::Int32;
                stepC->richType.base = BaseTypeKind::UInt32;
                stepC->value = step;
                auto nextOff = std::make_unique<HIRBinaryExpr>();
                nextOff->type = TypeKind::Int32;
                nextOff->richType.base = BaseTypeKind::UInt32;
                nextOff->op = BinaryOp::Add;
                nextOff->lhs = loadU32(offField);
                nextOff->rhs = std::move(stepC);
                auto stOff = std::make_unique<HIRStoreMemExpr>();
                stOff->type = TypeKind::Int32;
                stOff->richType.base = BaseTypeKind::UInt32;
                stOff->address = makeApFieldAddr(offField);
                stOff->value = std::move(nextOff);
                stOff->sizeBytes = 4u;
                auto es2 = std::make_unique<HIRExprStmt>();
                es2->expr = std::move(stOff);
                ifs->thenStmts.push_back(std::move(es2));
            }
            // Else: addr = overflow_arg_area; overflow_arg_area = addr + 8;
            {
                auto asgn = std::make_unique<HIRAssignExpr>();
                asgn->type = TypeKind::Int64;
                asgn->richType = u64T;
                asgn->localIndex = addrSlot;
                asgn->value = loadU64(8);
                auto es1 = std::make_unique<HIRExprStmt>();
                es1->expr = std::move(asgn);
                ifs->elseStmts.push_back(std::move(es1));

                auto refAddr = std::make_unique<HIRLocalRef>();
                refAddr->type = TypeKind::Int64;
                refAddr->richType = u64T;
                refAddr->localIndex = addrSlot;
                auto c8 = std::make_unique<HIRIntConst>();
                c8->type = TypeKind::Int64;
                c8->richType = u64T;
                c8->value = 8;
                auto nextOvf = std::make_unique<HIRBinaryExpr>();
                nextOvf->type = TypeKind::Int64;
                nextOvf->richType = u64T;
                nextOvf->op = BinaryOp::Add;
                nextOvf->lhs = std::move(refAddr);
                nextOvf->rhs = std::move(c8);
                auto stOvf = std::make_unique<HIRStoreMemExpr>();
                stOvf->type = TypeKind::Int64;
                stOvf->richType = u64T;
                stOvf->address = makeApFieldAddr(8);
                stOvf->value = std::move(nextOvf);
                stOvf->sizeBytes = 8u;
                auto es2 = std::make_unique<HIRExprStmt>();
                es2->expr = std::move(stOvf);
                ifs->elseStmts.push_back(std::move(es2));
            }
            seq->stmts.push_back(std::move(ifs));

            auto refPtr = std::make_unique<HIRLocalRef>();
            refPtr->type = TypeKind::Int64;
            refPtr->richType = u64T;
            refPtr->localIndex = addrSlot;
            auto resLd = std::make_unique<HIRLoadMemExpr>();
            resLd->type = bva->inferredType;
            resLd->richType = bva->targetType;
            resLd->address = std::move(refPtr);
            resLd->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, vabi.sizeBytes)));
            resLd->isSigned = bva->targetType.isSigned();
            seq->result = std::move(resLd);
            return seq;
        }

        // Overflow-area fallback for MEMORY aggregates.
        const uint64_t alignedSz = (vabi.sizeBytes + 7u) & ~7u;
        auto asgn = std::make_unique<HIRAssignExpr>();
        asgn->type = TypeKind::Int64;
        asgn->richType = u64T;
        asgn->localIndex = addrSlot;
        asgn->value = loadU64(8);
        auto es1 = std::make_unique<HIRExprStmt>();
        es1->expr = std::move(asgn);
        seq->stmts.push_back(std::move(es1));

        auto refAddr = std::make_unique<HIRLocalRef>();
        refAddr->type = TypeKind::Int64;
        refAddr->richType = u64T;
        refAddr->localIndex = addrSlot;
        auto cSz = std::make_unique<HIRIntConst>();
        cSz->type = TypeKind::Int64;
        cSz->richType = u64T;
        cSz->value = static_cast<int64_t>(alignedSz == 0 ? 8u : alignedSz);
        auto nextOvf = std::make_unique<HIRBinaryExpr>();
        nextOvf->type = TypeKind::Int64;
        nextOvf->richType = u64T;
        nextOvf->op = BinaryOp::Add;
        nextOvf->lhs = std::move(refAddr);
        nextOvf->rhs = std::move(cSz);
        auto stOvf = std::make_unique<HIRStoreMemExpr>();
        stOvf->type = TypeKind::Int64;
        stOvf->richType = u64T;
        stOvf->address = makeApFieldAddr(8);
        stOvf->value = std::move(nextOvf);
        stOvf->sizeBytes = 8u;
        auto es2 = std::make_unique<HIRExprStmt>();
        es2->expr = std::move(stOvf);
        seq->stmts.push_back(std::move(es2));

        auto outPtr = std::make_unique<HIRLocalRef>();
        outPtr->type = TypeKind::Int64;
        outPtr->richType = u64T;
        outPtr->localIndex = addrSlot;
        seq->result = std::move(outPtr);
        return seq;
    }
    if (const auto* ti = dynamic_cast<const TypeidExpr*>(expr)) {
        if (!ti->isType && ti->queryExpr != nullptr) {
            Type qT = ti->queryExpr->richType;
            qT.isReference = false;
            qT.pointerDepth = 0;
            const StructDecl* sd = (qT.base == BaseTypeKind::Struct) ? findStructDecl(tu_, qT.structName) : nullptr;
            if (sd != nullptr && sd->isPolymorphic) {
                auto objAddr = ti->queryExpr->richType.isReference ? lowerExpr(ti->queryExpr) : lowerLValueAddr(ti->queryExpr);
                auto vptr = std::make_unique<HIRLoadMemExpr>();
                vptr->type = TypeKind::Int64;
                vptr->richType.base = BaseTypeKind::UInt64;
                vptr->address = std::move(objAddr);
                vptr->sizeBytes = 8;
                vptr->isSigned = false;

                auto eight = std::make_unique<HIRIntConst>();
                eight->type = TypeKind::Int64;
                eight->richType.base = BaseTypeKind::UInt64;
                eight->value = 8;

                auto rttiSlot = std::make_unique<HIRBinaryExpr>();
                rttiSlot->type = TypeKind::Int64;
                rttiSlot->richType.base = BaseTypeKind::UInt64;
                rttiSlot->op = BinaryOp::Sub;
                rttiSlot->lhs = std::move(vptr);
                rttiSlot->rhs = std::move(eight);

                auto rttiPtr = std::make_unique<HIRLoadMemExpr>();
                rttiPtr->type = TypeKind::Int64;
                rttiPtr->richType = ti->richType;
                rttiPtr->address = std::move(rttiSlot);
                rttiPtr->sizeBytes = 8;
                rttiPtr->isSigned = false;
                return rttiPtr;
            }
        }
        const Type targetT = ti->isType ? ti->queryType : ti->queryExpr->richType;
        auto gaddr = std::make_unique<HIRGlobalAddrExpr>();
        gaddr->type = TypeKind::Int64;
        gaddr->richType = ti->richType;
        gaddr->symbolName = ensureTypeInfoGlobals(targetT, tu_, module_, emittedRtti_, abi_);
        return gaddr;
    }
    if (const auto* th = dynamic_cast<const ThrowExpr*>(expr)) {
        if (th->isRethrow || th->value == nullptr) {
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Void;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->calleeSymbol = "__cxa_rethrow";
            return call;
        }

        Type thrownT = th->value->richType;
        thrownT.isReference = false;
        thrownT.isRvalueRef = false;
        thrownT.isConst = false;
        thrownT.isVolatile = false;
        const uint64_t sz = std::max<uint64_t>(1u, sizeOfType(thrownT));
        const std::string rttiSym = ensureTypeInfoGlobals(thrownT, tu_, module_, emittedRtti_, abi_);

        auto seq = std::make_unique<HIRSeqExpr>();
        seq->type = TypeKind::Void;
        seq->richType = Type::fromTypeKind(TypeKind::Void);

        Type u64T { };
        u64T.base = BaseTypeKind::UInt64;
        const uint32_t exSlot = declareLocal("__cxa_ex_" + std::to_string(func_.localTypes.size()), u64T);
        auto exDecl = std::make_unique<HIRVarDeclStmt>();
        exDecl->localIndex = exSlot;
        exDecl->type = TypeKind::Int64;
        exDecl->richType = u64T;

        const bool isStructVal = (thrownT.base == BaseTypeKind::Struct && !thrownT.isPointer());
        uint32_t tmpValSlot = 0;
        std::unique_ptr<HIRExpr> scalarVal;
        if (isStructVal) {
            tmpValSlot = declareLocal("__throw_obj_" + std::to_string(func_.localTypes.size()), thrownT);
            auto td = std::make_unique<HIRVarDeclStmt>();
            td->localIndex = tmpValSlot;
            td->type = TypeKind::Int64;
            td->richType = thrownT;
            seq->stmts.push_back(std::move(td));
            auto tmpAddr = std::make_unique<HIRAddrOfLocalExpr>();
            tmpAddr->type = TypeKind::Int64;
            tmpAddr->richType = u64T;
            tmpAddr->localIndex = tmpValSlot;
            emitCopyBytes(std::move(tmpAddr), lowerStructAddr(th->value), sz, seq->stmts);
        } else {
            scalarVal = wrapImplicitCast(lowerExpr(th->value), thrownT);
        }

        auto allocCall = std::make_unique<HIRCallExpr>();
        allocCall->type = TypeKind::Int64;
        allocCall->richType = u64T;
        allocCall->calleeSymbol = "__cxa_allocate_exception";
        auto szConst = std::make_unique<HIRIntConst>();
        szConst->type = TypeKind::Int64;
        szConst->richType = u64T;
        szConst->value = static_cast<int64_t>(sz);
        allocCall->args.push_back(std::move(szConst));
        exDecl->initializer = std::move(allocCall);
        seq->stmts.push_back(std::move(exDecl));

        std::string dtorSym;
        if (isStructVal) {
            const StructDecl* sd = findStructDecl(tu_, thrownT.structName);
            if (sd != nullptr && sd->destructor != nullptr) {
                dtorSym = abi_.mangleDtorSymbol(*sd->destructor, CtorDtorVariant::Complete);
            }
            auto dstEx = std::make_unique<HIRLocalRef>();
            dstEx->type = TypeKind::Int64;
            dstEx->richType = u64T;
            dstEx->localIndex = exSlot;
            auto srcAddr = std::make_unique<HIRAddrOfLocalExpr>();
            srcAddr->type = TypeKind::Int64;
            srcAddr->richType = u64T;
            srcAddr->localIndex = tmpValSlot;
            emitCopyBytes(std::move(dstEx), std::move(srcAddr), sz, seq->stmts);
        } else {
            auto dstEx = std::make_unique<HIRLocalRef>();
            dstEx->type = TypeKind::Int64;
            dstEx->richType = u64T;
            dstEx->localIndex = exSlot;
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = thrownT.toTypeKind();
            st->richType = thrownT;
            st->address = std::move(dstEx);
            st->value = std::move(scalarVal);
            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, thrownT.scalarSizeBytes()));
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            seq->stmts.push_back(std::move(es));
        }

        auto throwCall = std::make_unique<HIRCallExpr>();
        throwCall->type = TypeKind::Void;
        throwCall->richType = Type::fromTypeKind(TypeKind::Void);
        throwCall->calleeSymbol = "__cxa_throw";
        auto exArg = std::make_unique<HIRLocalRef>();
        exArg->type = TypeKind::Int64;
        exArg->richType = u64T;
        exArg->localIndex = exSlot;
        throwCall->args.push_back(std::move(exArg));
        auto rttiArg = std::make_unique<HIRGlobalAddrExpr>();
        rttiArg->type = TypeKind::Int64;
        rttiArg->richType = u64T;
        rttiArg->symbolName = rttiSym;
        throwCall->args.push_back(std::move(rttiArg));
        if (!dtorSym.empty()) {
            auto dtorArg = std::make_unique<HIRGlobalAddrExpr>();
            dtorArg->type = TypeKind::Int64;
            dtorArg->richType = u64T;
            dtorArg->symbolName = dtorSym;
            throwCall->args.push_back(std::move(dtorArg));
        } else {
            auto nullDtor = std::make_unique<HIRIntConst>();
            nullDtor->type = TypeKind::Int64;
            nullDtor->richType = u64T;
            nullDtor->value = 0;
            throwCall->args.push_back(std::move(nullDtor));
        }
        seq->result = std::move(throwCall);
        return seq;
    }
    if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
        auto seq = std::make_unique<HIRSeqExpr>();
        seq->type = TypeKind::Int64;
        seq->richType = ne->richType;

        Type u64T { };
        u64T.base = BaseTypeKind::UInt64;
        const uint64_t elemSz = sizeOfType(ne->allocType);
        uint64_t elemAlign = ne->allocType.scalarAlignBytes();
        if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
            if (const StructDecl* sd = findStructDecl(tu_, ne->allocType.structName); sd != nullptr && sd->alignBytes > elemAlign) {
                elemAlign = sd->alignBytes;
            }
        }
        const bool useAlignedAlloc = (ne->placementAddr == nullptr && elemAlign > 16u);
        const uint64_t cookieSz = useAlignedAlloc ? elemAlign : 16u;

        auto makeU64 = [](uint64_t v) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = TypeKind::Int64;
            c->richType.base = BaseTypeKind::UInt64;
            c->value = static_cast<int64_t>(v);
            return c;
        };

        if (ne->isArray) {
            const uint32_t cntSlot = declareLocal("__new_cnt_" + std::to_string(func_.localTypes.size()), u64T);
            auto cntDecl = std::make_unique<HIRVarDeclStmt>();
            cntDecl->localIndex = cntSlot;
            cntDecl->type = TypeKind::Int64;
            cntDecl->richType = u64T;
            cntDecl->initializer = lowerExpr(ne->arrayCount);
            seq->stmts.push_back(std::move(cntDecl));

            const uint32_t ptrSlot = declareLocal("__new_arr_" + std::to_string(func_.localTypes.size()), ne->richType);
            if (ne->placementAddr != nullptr) {
                // [ISO/IEC 14882:2024 §7.6.2.8] Placement new[] uses caller storage without cookie overhead.
                auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                ptrDecl->localIndex = ptrSlot;
                ptrDecl->type = TypeKind::Int64;
                ptrDecl->richType = ne->richType;
                ptrDecl->initializer = ne->placementAddr->richType.isArray()
                    ? lowerLValueAddr(ne->placementAddr)
                    : lowerExpr(ne->placementAddr);
                seq->stmts.push_back(std::move(ptrDecl));
            } else {
                auto cntRef1 = std::make_unique<HIRLocalRef>();
                cntRef1->type = TypeKind::Int64;
                cntRef1->richType = u64T;
                cntRef1->localIndex = cntSlot;
                auto bytesMul = std::make_unique<HIRBinaryExpr>();
                bytesMul->type = TypeKind::Int64;
                bytesMul->richType = u64T;
                bytesMul->op = BinaryOp::Mul;
                bytesMul->lhs = std::move(cntRef1);
                bytesMul->rhs = makeU64(elemSz);
                auto bytesAdd = std::make_unique<HIRBinaryExpr>();
                bytesAdd->type = TypeKind::Int64;
                bytesAdd->richType = u64T;
                bytesAdd->op = BinaryOp::Add;
                bytesAdd->lhs = std::move(bytesMul);
                bytesAdd->rhs = makeU64(cookieSz);

                auto allocCall = std::make_unique<HIRCallExpr>();
                allocCall->type = TypeKind::Int64;
                allocCall->richType = ne->richType;
                if (useAlignedAlloc) {
                    allocCall->calleeSymbol = "_ZnamSt11align_val_t";
                    allocCall->args.push_back(std::move(bytesAdd));
                    allocCall->args.push_back(makeU64(elemAlign));
                } else {
                    allocCall->calleeSymbol = "_Znam";
                    allocCall->args.push_back(std::move(bytesAdd));
                }

                const uint32_t rawSlot = declareLocal("__new_raw_" + std::to_string(func_.localTypes.size()), u64T);
                auto rawDecl = std::make_unique<HIRVarDeclStmt>();
                rawDecl->localIndex = rawSlot;
                rawDecl->type = TypeKind::Int64;
                rawDecl->richType = u64T;
                rawDecl->initializer = std::move(allocCall);
                seq->stmts.push_back(std::move(rawDecl));

                auto rawRef1 = std::make_unique<HIRLocalRef>();
                rawRef1->type = TypeKind::Int64;
                rawRef1->richType = u64T;
                rawRef1->localIndex = rawSlot;
                auto cntRef2 = std::make_unique<HIRLocalRef>();
                cntRef2->type = TypeKind::Int64;
                cntRef2->richType = u64T;
                cntRef2->localIndex = cntSlot;
                auto storeCnt = std::make_unique<HIRStoreMemExpr>();
                storeCnt->type = TypeKind::Int64;
                storeCnt->richType = u64T;
                storeCnt->address = std::move(rawRef1);
                storeCnt->value = std::move(cntRef2);
                storeCnt->sizeBytes = 8u;
                auto storeCntStmt = std::make_unique<HIRExprStmt>();
                storeCntStmt->expr = std::move(storeCnt);
                seq->stmts.push_back(std::move(storeCntStmt));

                auto rawRef2 = std::make_unique<HIRLocalRef>();
                rawRef2->type = TypeKind::Int64;
                rawRef2->richType = u64T;
                rawRef2->localIndex = rawSlot;
                auto userPtrExpr = std::make_unique<HIRBinaryExpr>();
                userPtrExpr->type = TypeKind::Int64;
                userPtrExpr->richType = ne->richType;
                userPtrExpr->op = BinaryOp::Add;
                userPtrExpr->lhs = std::move(rawRef2);
                userPtrExpr->rhs = makeU64(cookieSz);

                auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                ptrDecl->localIndex = ptrSlot;
                ptrDecl->type = TypeKind::Int64;
                ptrDecl->richType = ne->richType;
                ptrDecl->initializer = std::move(userPtrExpr);
                seq->stmts.push_back(std::move(ptrDecl));
            }

            bool constructedElems = false;
            if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
                const auto ctorIt = symbols_.find(ne->allocType.structName + "::__ctor#0");
                const StructDecl* sd = findStructDecl(tu_, ne->allocType.structName);
                if (ctorIt != symbols_.end() || (sd != nullptr && sd->isPolymorphic)) {
                    constructedElems = true;
                    const uint32_t idxSlot = declareLocal("__new_i_" + std::to_string(func_.localTypes.size()), u64T);
                    auto initIdx = std::make_unique<HIRVarDeclStmt>();
                    initIdx->localIndex = idxSlot;
                    initIdx->type = TypeKind::Int64;
                    initIdx->richType = u64T;
                    initIdx->initializer = makeU64(0u);
                    seq->stmts.push_back(std::move(initIdx));

                    auto ws = std::make_unique<HIRWhileStmt>();
                    auto iRefC = std::make_unique<HIRLocalRef>();
                    iRefC->type = TypeKind::Int64;
                    iRefC->richType = u64T;
                    iRefC->localIndex = idxSlot;
                    auto cRefC = std::make_unique<HIRLocalRef>();
                    cRefC->type = TypeKind::Int64;
                    cRefC->richType = u64T;
                    cRefC->localIndex = cntSlot;
                    auto condLt = std::make_unique<HIRBinaryExpr>();
                    condLt->type = TypeKind::Bool;
                    condLt->richType = Type::fromTypeKind(TypeKind::Bool);
                    condLt->op = BinaryOp::Lt;
                    condLt->lhs = std::move(iRefC);
                    condLt->rhs = std::move(cRefC);
                    ws->condition = std::move(condLt);

                    auto pRef = std::make_unique<HIRLocalRef>();
                    pRef->type = TypeKind::Int64;
                    pRef->richType = ne->richType;
                    pRef->localIndex = ptrSlot;
                    auto iRefB = std::make_unique<HIRLocalRef>();
                    iRefB->type = TypeKind::Int64;
                    iRefB->richType = u64T;
                    iRefB->localIndex = idxSlot;
                    auto offMul = std::make_unique<HIRBinaryExpr>();
                    offMul->type = TypeKind::Int64;
                    offMul->richType = u64T;
                    offMul->op = BinaryOp::Mul;
                    offMul->lhs = std::move(iRefB);
                    offMul->rhs = makeU64(elemSz);
                    auto elemAddr = std::make_unique<HIRBinaryExpr>();
                    elemAddr->type = TypeKind::Int64;
                    elemAddr->richType = ne->richType;
                    elemAddr->op = BinaryOp::Add;
                    elemAddr->lhs = std::move(pRef);
                    elemAddr->rhs = std::move(offMul);

                    if (ctorIt != symbols_.end()) {
                        auto ctorCall = std::make_unique<HIRCallExpr>();
                        ctorCall->type = TypeKind::Void;
                        ctorCall->richType = Type::fromTypeKind(TypeKind::Void);
                        ctorCall->calleeSymbol = ctorIt->second;
                        ctorCall->args.push_back(std::move(elemAddr));
                        auto cs = std::make_unique<HIRExprStmt>();
                        cs->expr = std::move(ctorCall);
                        ws->body.push_back(std::move(cs));
                    } else {
                        auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                        ztvAddr->type = TypeKind::Int64;
                        ztvAddr->richType = u64T;
                        ztvAddr->symbolName = abi_.mangleVtableSymbol(sd->qualifiedName);
                        auto vptrAdd = std::make_unique<HIRBinaryExpr>();
                        vptrAdd->type = TypeKind::Int64;
                        vptrAdd->richType = u64T;
                        vptrAdd->op = BinaryOp::Add;
                        vptrAdd->lhs = std::move(ztvAddr);
                        vptrAdd->rhs = makeU64(16u);
                        auto stV = std::make_unique<HIRStoreMemExpr>();
                        stV->type = TypeKind::Int64;
                        stV->richType = u64T;
                        stV->address = std::move(elemAddr);
                        stV->value = std::move(vptrAdd);
                        stV->sizeBytes = 8u;
                        auto vs = std::make_unique<HIRExprStmt>();
                        vs->expr = std::move(stV);
                        ws->body.push_back(std::move(vs));
                    }

                    auto iRefInc = std::make_unique<HIRLocalRef>();
                    iRefInc->type = TypeKind::Int64;
                    iRefInc->richType = u64T;
                    iRefInc->localIndex = idxSlot;
                    auto iPlus1 = std::make_unique<HIRBinaryExpr>();
                    iPlus1->type = TypeKind::Int64;
                    iPlus1->richType = u64T;
                    iPlus1->op = BinaryOp::Add;
                    iPlus1->lhs = std::move(iRefInc);
                    iPlus1->rhs = makeU64(1u);
                    auto iAssign = std::make_unique<HIRAssignExpr>();
                    iAssign->type = TypeKind::Int64;
                    iAssign->richType = u64T;
                    iAssign->localIndex = idxSlot;
                    iAssign->value = std::move(iPlus1);
                    auto incS = std::make_unique<HIRExprStmt>();
                    incS->expr = std::move(iAssign);
                    ws->body.push_back(std::move(incS));
                    seq->stmts.push_back(std::move(ws));
                }
            }
            if (!constructedElems && ne->hasValueInit && ne->args.empty()) {
                // [ISO/IEC 14882:2024 §7.6.2.8] Zero-initialize value-initialized new T[n]() storage.
                const uint32_t zSlot = declareLocal("__new_zi_" + std::to_string(func_.localTypes.size()), u64T);
                auto zInit = std::make_unique<HIRVarDeclStmt>();
                zInit->localIndex = zSlot;
                zInit->type = TypeKind::Int64;
                zInit->richType = u64T;
                zInit->initializer = makeU64(0u);
                seq->stmts.push_back(std::move(zInit));

                auto totalRef = std::make_unique<HIRLocalRef>();
                totalRef->type = TypeKind::Int64;
                totalRef->richType = u64T;
                totalRef->localIndex = cntSlot;
                auto totalBytes = std::make_unique<HIRBinaryExpr>();
                totalBytes->type = TypeKind::Int64;
                totalBytes->richType = u64T;
                totalBytes->op = BinaryOp::Mul;
                totalBytes->lhs = std::move(totalRef);
                totalBytes->rhs = makeU64(elemSz);
                const uint32_t totSlot = declareLocal("__new_tb_" + std::to_string(func_.localTypes.size()), u64T);
                auto totDecl = std::make_unique<HIRVarDeclStmt>();
                totDecl->localIndex = totSlot;
                totDecl->type = TypeKind::Int64;
                totDecl->richType = u64T;
                totDecl->initializer = std::move(totalBytes);
                seq->stmts.push_back(std::move(totDecl));

                auto zw = std::make_unique<HIRWhileStmt>();
                auto zRefC = std::make_unique<HIRLocalRef>();
                zRefC->type = TypeKind::Int64;
                zRefC->richType = u64T;
                zRefC->localIndex = zSlot;
                auto tRefC = std::make_unique<HIRLocalRef>();
                tRefC->type = TypeKind::Int64;
                tRefC->richType = u64T;
                tRefC->localIndex = totSlot;
                auto zCond = std::make_unique<HIRBinaryExpr>();
                zCond->type = TypeKind::Bool;
                zCond->richType = Type::fromTypeKind(TypeKind::Bool);
                zCond->op = BinaryOp::Lt;
                zCond->lhs = std::move(zRefC);
                zCond->rhs = std::move(tRefC);
                zw->condition = std::move(zCond);

                auto zpRef = std::make_unique<HIRLocalRef>();
                zpRef->type = TypeKind::Int64;
                zpRef->richType = ne->richType;
                zpRef->localIndex = ptrSlot;
                auto ziRef = std::make_unique<HIRLocalRef>();
                ziRef->type = TypeKind::Int64;
                ziRef->richType = u64T;
                ziRef->localIndex = zSlot;
                auto zAddr = std::make_unique<HIRBinaryExpr>();
                zAddr->type = TypeKind::Int64;
                zAddr->richType = u64T;
                zAddr->op = BinaryOp::Add;
                zAddr->lhs = std::move(zpRef);
                zAddr->rhs = std::move(ziRef);
                auto stZ = std::make_unique<HIRStoreMemExpr>();
                stZ->type = TypeKind::Int64;
                stZ->richType = u64T;
                stZ->address = std::move(zAddr);
                stZ->value = makeU64(0u);
                stZ->sizeBytes = 1u;
                auto zEs = std::make_unique<HIRExprStmt>();
                zEs->expr = std::move(stZ);
                zw->body.push_back(std::move(zEs));

                auto zRefInc = std::make_unique<HIRLocalRef>();
                zRefInc->type = TypeKind::Int64;
                zRefInc->richType = u64T;
                zRefInc->localIndex = zSlot;
                auto zPlus1 = std::make_unique<HIRBinaryExpr>();
                zPlus1->type = TypeKind::Int64;
                zPlus1->richType = u64T;
                zPlus1->op = BinaryOp::Add;
                zPlus1->lhs = std::move(zRefInc);
                zPlus1->rhs = makeU64(1u);
                auto zAssign = std::make_unique<HIRAssignExpr>();
                zAssign->type = TypeKind::Int64;
                zAssign->richType = u64T;
                zAssign->localIndex = zSlot;
                zAssign->value = std::move(zPlus1);
                auto zIncS = std::make_unique<HIRExprStmt>();
                zIncS->expr = std::move(zAssign);
                zw->body.push_back(std::move(zIncS));
                seq->stmts.push_back(std::move(zw));
            }

            auto resRef = std::make_unique<HIRLocalRef>();
            resRef->type = TypeKind::Int64;
            resRef->richType = ne->richType;
            resRef->localIndex = ptrSlot;
            seq->result = std::move(resRef);
            return seq;
        }

        const uint32_t ptrSlot = declareLocal("__new_ptr_" + std::to_string(func_.localTypes.size()), ne->richType);
        auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
        ptrDecl->localIndex = ptrSlot;
        ptrDecl->type = TypeKind::Int64;
        ptrDecl->richType = ne->richType;
        if (ne->placementAddr != nullptr) {
            ptrDecl->initializer = ne->placementAddr->richType.isArray()
                ? lowerLValueAddr(ne->placementAddr)
                : lowerExpr(ne->placementAddr);
        } else {
            auto allocCall = std::make_unique<HIRCallExpr>();
            allocCall->type = TypeKind::Int64;
            allocCall->richType = ne->richType;
            if (useAlignedAlloc) {
                // [ISO/IEC 14882:2024 §7.6.2.8] Route over-aligned new to aligned operator new.
                allocCall->calleeSymbol = "_ZnwmSt11align_val_t";
                allocCall->args.push_back(makeU64(elemSz));
                allocCall->args.push_back(makeU64(elemAlign));
            } else {
                allocCall->calleeSymbol = "_Znwm";
                allocCall->args.push_back(makeU64(elemSz));
            }
            ptrDecl->initializer = std::move(allocCall);
        }
        seq->stmts.push_back(std::move(ptrDecl));

        if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
            const StructDecl* sd = findStructDecl(tu_, ne->allocType.structName);
            if (ne->resolvedCtorDecl != nullptr || !ne->resolvedCtor.empty()) {
                auto ctorCall = std::make_unique<HIRCallExpr>();
                ctorCall->type = TypeKind::Void;
                ctorCall->richType = Type::fromTypeKind(TypeKind::Void);
                if (ne->resolvedCtorDecl != nullptr) {
                    ctorCall->calleeSymbol = abi_.mangleItaniumSymbol(*ne->resolvedCtorDecl);
                } else {
                    const auto cit = symbols_.find(ne->resolvedCtor);
                    ctorCall->calleeSymbol = (cit != symbols_.end()) ? cit->second : ne->resolvedCtor;
                }
                auto selfRef = std::make_unique<HIRLocalRef>();
                selfRef->type = TypeKind::Int64;
                selfRef->richType = ne->richType;
                selfRef->localIndex = ptrSlot;
                ctorCall->args.push_back(std::move(selfRef));
                ctorCall->callArgABIs.push_back(SysVParamABI { });
                for (size_t i = 0; i < ne->args.size(); ++i) {
                    const Expr* arg = ne->args[i];
                    if (ne->resolvedCtorDecl != nullptr && i < ne->resolvedCtorDecl->params.size()) {
                        appendCallArgWithABI(*ctorCall, arg, ne->resolvedCtorDecl, i);
                    } else {
                        Type valT = arg->richType;
                        valT.isReference = false;
                        valT.isRvalueRef = false;
                        ctorCall->args.push_back(wrapImplicitCast(lowerExpr(arg), valT));
                        ctorCall->callArgABIs.push_back(classifyCallArgABI(valT));
                    }
                }
                auto cs = std::make_unique<HIRExprStmt>();
                cs->expr = std::move(ctorCall);
                seq->stmts.push_back(std::move(cs));
            } else if (sd != nullptr && ne->args.empty()) {
                auto makePtrRef = [&]() {
                    auto p = std::make_unique<HIRLocalRef>();
                    p->type = TypeKind::Int64;
                    p->richType = ne->richType;
                    p->localIndex = ptrSlot;
                    return p;
                };
                // [ISO/IEC 14882:2024 §7.6.2.8 / §9.4.1] Zero-initialize storage, install vptr, and run default member inits.
                emitZeroBytes(makePtrRef(), elemSz, seq->stmts);
                if (sd->isPolymorphic || !sd->virtualBases.empty()) {
                    const VtableLayoutInfo vtblInfo = computeVtableLayout(sd, tu_);
                    auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                    ztvAddr->type = TypeKind::Int64;
                    ztvAddr->richType = u64T;
                    ztvAddr->symbolName = abi_.mangleVtableSymbol(sd->qualifiedName);
                    auto vptrAdd = std::make_unique<HIRBinaryExpr>();
                    vptrAdd->type = TypeKind::Int64;
                    vptrAdd->richType = u64T;
                    vptrAdd->op = BinaryOp::Add;
                    vptrAdd->lhs = std::move(ztvAddr);
                    vptrAdd->rhs = makeU64(vtblInfo.primaryAddrPoint);
                    auto stV = std::make_unique<HIRStoreMemExpr>();
                    stV->type = TypeKind::Int64;
                    stV->richType = u64T;
                    stV->address = makePtrRef();
                    stV->value = std::move(vptrAdd);
                    stV->sizeBytes = 8u;
                    auto vs = std::make_unique<HIRExprStmt>();
                    vs->expr = std::move(stV);
                    seq->stmts.push_back(std::move(vs));
                }
                emitStructDefaultMemberInits(sd, ptrSlot, 0u, { }, true, seq->stmts, true);
            } else if (sd != nullptr && !ne->args.empty()) {
                auto makePtrRef = [&]() {
                    auto p = std::make_unique<HIRLocalRef>();
                    p->type = TypeKind::Int64;
                    p->richType = ne->richType;
                    p->localIndex = ptrSlot;
                    return p;
                };
                if (ne->args.size() == 1u && ne->args[0] != nullptr
                    && ne->args[0]->richType.base == BaseTypeKind::Struct
                    && !ne->args[0]->richType.isPointer()
                    && ne->args[0]->richType.structName == sd->qualifiedName) {
                    // [ISO/IEC 14882:2024 §11.4.5.3] Implicit copy/move construction in new-expression.
                    const bool preferMove = !ne->args[0]->isLValue || ne->args[0]->richType.isRvalueRef;
                    emitStructCopyOrMove(sd, makePtrRef(), lowerStructAddr(ne->args[0]), preferMove, seq->stmts);
                } else {
                    // [ISO/IEC 14882:2024 §9.4.1 / §7.6.2.8] C++20 parenthesized aggregate initialization in new-expression.
                    emitZeroBytes(makePtrRef(), elemSz, seq->stmts);
                    const size_t initCount = std::min(ne->args.size(), sd->fields.size());
                    for (size_t fi = 0; fi < initCount; ++fi) {
                        if (ne->args[fi] == nullptr) {
                            continue;
                        }
                        std::unique_ptr<HIRExpr> dst = makePtrRef();
                        if (sd->fields[fi].offsetBytes > 0) {
                            auto add = std::make_unique<HIRBinaryExpr>();
                            add->type = TypeKind::Int64;
                            add->richType = u64T;
                            add->op = BinaryOp::Add;
                            add->lhs = std::move(dst);
                            add->rhs = makeU64(sd->fields[fi].offsetBytes);
                            dst = std::move(add);
                        }
                        if (sd->fields[fi].type.base == BaseTypeKind::Struct
                            && !sd->fields[fi].type.isPointer() && !sd->fields[fi].type.isReference
                            && ne->args[fi]->richType.base == BaseTypeKind::Struct
                            && !ne->args[fi]->richType.isPointer()) {
                            const StructDecl* fSd = findStructDecl(tu_, sd->fields[fi].type.structName);
                            if (fSd != nullptr && abi_.isNonTrivialForCalls(fSd, &tu_)) {
                                const bool preferMove = !ne->args[fi]->isLValue || ne->args[fi]->richType.isRvalueRef;
                                emitStructCopyOrMove(fSd, std::move(dst), lowerStructAddr(ne->args[fi]), preferMove, seq->stmts);
                            } else {
                                emitCopyBytes(std::move(dst), lowerStructAddr(ne->args[fi]), sizeOfType(sd->fields[fi].type), seq->stmts);
                            }
                        } else {
                            auto st = std::make_unique<HIRStoreMemExpr>();
                            st->type = sd->fields[fi].type.toTypeKind();
                            st->richType = sd->fields[fi].type;
                            st->address = std::move(dst);
                            if (sd->fields[fi].type.isReference && dynamic_cast<const CallExpr*>(ne->args[fi]) == nullptr) {
                                // [ISO/IEC 14882:2024 §9.4.2] Reference aggregate field binds to the lvalue address.
                                st->value = adjustStructPtrConversion(
                                    lowerLValueAddr(ne->args[fi]),
                                    ne->args[fi]->richType,
                                    sd->fields[fi].type,
                                    false);
                            } else {
                                st->value = wrapImplicitCast(lowerExpr(ne->args[fi]), sd->fields[fi].type);
                            }
                            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, sd->fields[fi].type.scalarSizeBytes())));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(st);
                            seq->stmts.push_back(std::move(es));
                        }
                    }
                }
            }
        } else if (ne->args.size() == 1u) {
            auto selfRef = std::make_unique<HIRLocalRef>();
            selfRef->type = TypeKind::Int64;
            selfRef->richType = ne->richType;
            selfRef->localIndex = ptrSlot;
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = ne->allocType.toTypeKind();
            st->richType = ne->allocType;
            st->address = std::move(selfRef);
            st->value = wrapImplicitCast(lowerExpr(ne->args[0]), ne->allocType);
            st->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            seq->stmts.push_back(std::move(es));
        }

        auto resRef = std::make_unique<HIRLocalRef>();
        resRef->type = TypeKind::Int64;
        resRef->richType = ne->richType;
        resRef->localIndex = ptrSlot;
        seq->result = std::move(resRef);
        return seq;
    }
    if (const auto* de = dynamic_cast<const DeleteExpr*>(expr)) {
        auto seq = std::make_unique<HIRSeqExpr>();
        seq->type = TypeKind::Void;
        seq->richType = Type::fromTypeKind(TypeKind::Void);

        Type ptrT = de->operand->richType;
        ptrT.isReference = false;
        Type pointee = ptrT;
        if (pointee.pointerDepth > 0) {
            --pointee.pointerDepth;
        }
        const uint32_t ptrSlot = declareLocal("__del_ptr_" + std::to_string(func_.localTypes.size()), ptrT);
        auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
        ptrDecl->localIndex = ptrSlot;
        ptrDecl->type = TypeKind::Int64;
        ptrDecl->richType = ptrT;
        ptrDecl->initializer = lowerExpr(de->operand);
        seq->stmts.push_back(std::move(ptrDecl));

        bool usedDeletingDtor = false;
        uint64_t delAlign = pointee.scalarAlignBytes();
        if (pointee.base == BaseTypeKind::Struct && !pointee.isPointer()) {
            const StructDecl* sd = findStructDecl(tu_, pointee.structName);
            if (sd != nullptr && sd->alignBytes > delAlign) {
                delAlign = sd->alignBytes;
            }
            // [ISO/IEC 14882:2024 §7.6.2.9/9] Destroying operator delete skips destructor and global delete.
            if (!de->isArray && sd != nullptr) {
                for (const FunctionDecl* m : sd->methods) {
                    if (m != nullptr && m->name == "operator delete" && m->params.size() == 2u
                        && m->params[1].richType.structName.find("destroying_delete_t") != std::string::npos) {
                        auto pCond = std::make_unique<HIRLocalRef>();
                        pCond->type = TypeKind::Int64;
                        pCond->richType = ptrT;
                        pCond->localIndex = ptrSlot;
                        auto zero = std::make_unique<HIRIntConst>();
                        zero->type = TypeKind::Int64;
                        zero->richType = ptrT;
                        zero->value = 0;
                        auto neZero = std::make_unique<HIRBinaryExpr>();
                        neZero->type = TypeKind::Bool;
                        neZero->richType = Type::fromTypeKind(TypeKind::Bool);
                        neZero->op = BinaryOp::Ne;
                        neZero->lhs = std::move(pCond);
                        neZero->rhs = std::move(zero);
                        auto ifNonNull = std::make_unique<HIRIfStmt>();
                        ifNonNull->condition = std::move(neZero);
                        auto dcall = std::make_unique<HIRCallExpr>();
                        dcall->type = TypeKind::Void;
                        dcall->richType = Type::fromTypeKind(TypeKind::Void);
                        dcall->calleeSymbol = abi_.mangleItaniumSymbol(*m);
                        auto pArg = std::make_unique<HIRLocalRef>();
                        pArg->type = TypeKind::Int64;
                        pArg->richType = ptrT;
                        pArg->localIndex = ptrSlot;
                        if (!m->isStatic) {
                            dcall->args.push_back(std::move(pArg));
                            auto pArg2 = std::make_unique<HIRLocalRef>();
                            pArg2->type = TypeKind::Int64;
                            pArg2->richType = ptrT;
                            pArg2->localIndex = ptrSlot;
                            dcall->args.push_back(std::move(pArg2));
                        } else {
                            dcall->args.push_back(std::move(pArg));
                        }
                        auto tagZero = std::make_unique<HIRIntConst>();
                        tagZero->type = TypeKind::Int64;
                        tagZero->richType.base = BaseTypeKind::UInt64;
                        tagZero->value = 0;
                        dcall->args.push_back(std::move(tagZero));
                        auto ds = std::make_unique<HIRExprStmt>();
                        ds->expr = std::move(dcall);
                        ifNonNull->thenStmts.push_back(std::move(ds));
                        seq->stmts.push_back(std::move(ifNonNull));
                        usedDeletingDtor = true;
                        break;
                    }
                }
            }
            if (!usedDeletingDtor && sd != nullptr && sd->destructor != nullptr) {
                auto pCond = std::make_unique<HIRLocalRef>();
                pCond->type = TypeKind::Int64;
                pCond->richType = ptrT;
                pCond->localIndex = ptrSlot;
                auto zero = std::make_unique<HIRIntConst>();
                zero->type = TypeKind::Int64;
                zero->richType = ptrT;
                zero->value = 0;
                auto neZero = std::make_unique<HIRBinaryExpr>();
                neZero->type = TypeKind::Bool;
                neZero->richType = Type::fromTypeKind(TypeKind::Bool);
                neZero->op = BinaryOp::Ne;
                neZero->lhs = std::move(pCond);
                neZero->rhs = std::move(zero);

                auto ifNonNull = std::make_unique<HIRIfStmt>();
                ifNonNull->condition = std::move(neZero);

                if (!de->isArray) {
                    if (sd->destructor->isVirtual && sd->destructor->vtableSlot >= 0) {
                        // [Itanium C++ ABI §2.5.2] Virtual deleting destructor D0 sits at vtableSlot + 1.
                        const int32_t d0Slot = sd->destructor->vtableSlot + 1;
                        auto p1 = std::make_unique<HIRLocalRef>();
                        p1->type = TypeKind::Int64;
                        p1->richType = ptrT;
                        p1->localIndex = ptrSlot;
                        auto vtblPtr = std::make_unique<HIRLoadMemExpr>();
                        vtblPtr->type = TypeKind::Int64;
                        vtblPtr->richType.base = BaseTypeKind::UInt64;
                        vtblPtr->address = std::move(p1);
                        vtblPtr->sizeBytes = 8u;
                        vtblPtr->isSigned = false;
                        std::unique_ptr<HIRExpr> slotAddr = std::move(vtblPtr);
                        if (d0Slot > 0) {
                            auto off = std::make_unique<HIRIntConst>();
                            off->type = TypeKind::Int64;
                            off->richType.base = BaseTypeKind::UInt64;
                            off->value = static_cast<int64_t>(d0Slot * 8);
                            auto add = std::make_unique<HIRBinaryExpr>();
                            add->type = TypeKind::Int64;
                            add->richType.base = BaseTypeKind::UInt64;
                            add->op = BinaryOp::Add;
                            add->lhs = std::move(slotAddr);
                            add->rhs = std::move(off);
                            slotAddr = std::move(add);
                        }
                        auto fnPtr = std::make_unique<HIRLoadMemExpr>();
                        fnPtr->type = TypeKind::Int64;
                        fnPtr->richType.base = BaseTypeKind::UInt64;
                        fnPtr->address = std::move(slotAddr);
                        fnPtr->sizeBytes = 8u;
                        fnPtr->isSigned = false;

                        auto icall = std::make_unique<HIRCallIndirectExpr>();
                        icall->type = TypeKind::Void;
                        icall->richType = Type::fromTypeKind(TypeKind::Void);
                        icall->calleeAddr = std::move(fnPtr);
                        auto p2 = std::make_unique<HIRLocalRef>();
                        p2->type = TypeKind::Int64;
                        p2->richType = ptrT;
                        p2->localIndex = ptrSlot;
                        icall->args.push_back(std::move(p2));
                        auto ds = std::make_unique<HIRExprStmt>();
                        ds->expr = std::move(icall);
                        ifNonNull->thenStmts.push_back(std::move(ds));
                        usedDeletingDtor = true;
                    } else {
                        auto dcall = std::make_unique<HIRCallExpr>();
                        dcall->type = TypeKind::Void;
                        dcall->richType = Type::fromTypeKind(TypeKind::Void);
                        dcall->calleeSymbol = abi_.mangleItaniumSymbol(*sd->destructor);
                        auto pArg = std::make_unique<HIRLocalRef>();
                        pArg->type = TypeKind::Int64;
                        pArg->richType = ptrT;
                        pArg->localIndex = ptrSlot;
                        dcall->args.push_back(std::move(pArg));
                        auto ds = std::make_unique<HIRExprStmt>();
                        ds->expr = std::move(dcall);
                        ifNonNull->thenStmts.push_back(std::move(ds));
                    }
                } else {
                    Type u64T { };
                    u64T.base = BaseTypeKind::UInt64;
                    const uint64_t elemSz = sd->sizeBytes == 0 ? 1u : sd->sizeBytes;
                    auto pHdr = std::make_unique<HIRLocalRef>();
                    pHdr->type = TypeKind::Int64;
                    pHdr->richType = ptrT;
                    pHdr->localIndex = ptrSlot;
                    auto sub16 = std::make_unique<HIRIntConst>();
                    sub16->type = TypeKind::Int64;
                    sub16->richType = u64T;
                    sub16->value = 16;
                    auto hdrAddr = std::make_unique<HIRBinaryExpr>();
                    hdrAddr->type = TypeKind::Int64;
                    hdrAddr->richType = u64T;
                    hdrAddr->op = BinaryOp::Sub;
                    hdrAddr->lhs = std::move(pHdr);
                    hdrAddr->rhs = std::move(sub16);
                    auto loadCnt = std::make_unique<HIRLoadMemExpr>();
                    loadCnt->type = TypeKind::Int64;
                    loadCnt->richType = u64T;
                    loadCnt->address = std::move(hdrAddr);
                    loadCnt->sizeBytes = 8u;
                    loadCnt->isSigned = false;

                    const uint32_t idxSlot = declareLocal("__del_i_" + std::to_string(func_.localTypes.size()), u64T);
                    auto idxDecl = std::make_unique<HIRVarDeclStmt>();
                    idxDecl->localIndex = idxSlot;
                    idxDecl->type = TypeKind::Int64;
                    idxDecl->richType = u64T;
                    idxDecl->initializer = std::move(loadCnt);
                    ifNonNull->thenStmts.push_back(std::move(idxDecl));

                    auto ws = std::make_unique<HIRWhileStmt>();
                    auto iRefC = std::make_unique<HIRLocalRef>();
                    iRefC->type = TypeKind::Int64;
                    iRefC->richType = u64T;
                    iRefC->localIndex = idxSlot;
                    auto zC = std::make_unique<HIRIntConst>();
                    zC->type = TypeKind::Int64;
                    zC->richType = u64T;
                    zC->value = 0;
                    auto gtZero = std::make_unique<HIRBinaryExpr>();
                    gtZero->type = TypeKind::Bool;
                    gtZero->richType = Type::fromTypeKind(TypeKind::Bool);
                    gtZero->op = BinaryOp::Gt;
                    gtZero->lhs = std::move(iRefC);
                    gtZero->rhs = std::move(zC);
                    ws->condition = std::move(gtZero);

                    auto iRefDec = std::make_unique<HIRLocalRef>();
                    iRefDec->type = TypeKind::Int64;
                    iRefDec->richType = u64T;
                    iRefDec->localIndex = idxSlot;
                    auto oneC = std::make_unique<HIRIntConst>();
                    oneC->type = TypeKind::Int64;
                    oneC->richType = u64T;
                    oneC->value = 1;
                    auto iMinus1 = std::make_unique<HIRBinaryExpr>();
                    iMinus1->type = TypeKind::Int64;
                    iMinus1->richType = u64T;
                    iMinus1->op = BinaryOp::Sub;
                    iMinus1->lhs = std::move(iRefDec);
                    iMinus1->rhs = std::move(oneC);
                    auto iAssign = std::make_unique<HIRAssignExpr>();
                    iAssign->type = TypeKind::Int64;
                    iAssign->richType = u64T;
                    iAssign->localIndex = idxSlot;
                    iAssign->value = std::move(iMinus1);
                    auto decS = std::make_unique<HIRExprStmt>();
                    decS->expr = std::move(iAssign);
                    ws->body.push_back(std::move(decS));

                    auto pRefB = std::make_unique<HIRLocalRef>();
                    pRefB->type = TypeKind::Int64;
                    pRefB->richType = ptrT;
                    pRefB->localIndex = ptrSlot;
                    auto iRefB = std::make_unique<HIRLocalRef>();
                    iRefB->type = TypeKind::Int64;
                    iRefB->richType = u64T;
                    iRefB->localIndex = idxSlot;
                    auto szC = std::make_unique<HIRIntConst>();
                    szC->type = TypeKind::Int64;
                    szC->richType = u64T;
                    szC->value = static_cast<int64_t>(elemSz);
                    auto offMul = std::make_unique<HIRBinaryExpr>();
                    offMul->type = TypeKind::Int64;
                    offMul->richType = u64T;
                    offMul->op = BinaryOp::Mul;
                    offMul->lhs = std::move(iRefB);
                    offMul->rhs = std::move(szC);
                    auto elemAddr = std::make_unique<HIRBinaryExpr>();
                    elemAddr->type = TypeKind::Int64;
                    elemAddr->richType = ptrT;
                    elemAddr->op = BinaryOp::Add;
                    elemAddr->lhs = std::move(pRefB);
                    elemAddr->rhs = std::move(offMul);

                    auto dcall = std::make_unique<HIRCallExpr>();
                    dcall->type = TypeKind::Void;
                    dcall->richType = Type::fromTypeKind(TypeKind::Void);
                    dcall->calleeSymbol = abi_.mangleItaniumSymbol(*sd->destructor);
                    dcall->args.push_back(std::move(elemAddr));
                    auto ds = std::make_unique<HIRExprStmt>();
                    ds->expr = std::move(dcall);
                    ws->body.push_back(std::move(ds));

                    ifNonNull->thenStmts.push_back(std::move(ws));
                }
                seq->stmts.push_back(std::move(ifNonNull));
            }
        }
        if (!usedDeletingDtor) {
            auto pFreeCond = std::make_unique<HIRLocalRef>();
            pFreeCond->type = TypeKind::Int64;
            pFreeCond->richType = ptrT;
            pFreeCond->localIndex = ptrSlot;
            auto zeroFree = std::make_unique<HIRIntConst>();
            zeroFree->type = TypeKind::Int64;
            zeroFree->richType = ptrT;
            zeroFree->value = 0;
            auto neZeroFree = std::make_unique<HIRBinaryExpr>();
            neZeroFree->type = TypeKind::Bool;
            neZeroFree->richType = Type::fromTypeKind(TypeKind::Bool);
            neZeroFree->op = BinaryOp::Ne;
            neZeroFree->lhs = std::move(pFreeCond);
            neZeroFree->rhs = std::move(zeroFree);

            auto ifFree = std::make_unique<HIRIfStmt>();
            ifFree->condition = std::move(neZeroFree);

            auto pFreeArg = std::make_unique<HIRLocalRef>();
            pFreeArg->type = TypeKind::Int64;
            pFreeArg->richType = ptrT;
            pFreeArg->localIndex = ptrSlot;
            std::unique_ptr<HIRExpr> rawFreePtr = std::move(pFreeArg);
            const bool useAlignedFree = (delAlign > 16u);
            const uint64_t delCookieSz = useAlignedFree ? delAlign : 16u;
            if (de->isArray) {
                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                auto subCookieFree = std::make_unique<HIRIntConst>();
                subCookieFree->type = TypeKind::Int64;
                subCookieFree->richType = u64T;
                subCookieFree->value = static_cast<int64_t>(delCookieSz);
                auto baseAddr = std::make_unique<HIRBinaryExpr>();
                baseAddr->type = TypeKind::Int64;
                baseAddr->richType = ptrT;
                baseAddr->op = BinaryOp::Sub;
                baseAddr->lhs = std::move(rawFreePtr);
                baseAddr->rhs = std::move(subCookieFree);
                rawFreePtr = std::move(baseAddr);
            }
            auto freeCall = std::make_unique<HIRCallExpr>();
            freeCall->type = TypeKind::Void;
            freeCall->richType = Type::fromTypeKind(TypeKind::Void);
            if (useAlignedFree) {
                freeCall->calleeSymbol = de->isArray ? "_ZdaPvSt11align_val_t" : "_ZdlPvSt11align_val_t";
                freeCall->args.push_back(std::move(rawFreePtr));
                auto alArg = std::make_unique<HIRIntConst>();
                alArg->type = TypeKind::Int64;
                alArg->richType.base = BaseTypeKind::UInt64;
                alArg->value = static_cast<int64_t>(delAlign);
                freeCall->args.push_back(std::move(alArg));
            } else {
                freeCall->calleeSymbol = de->isArray ? "_ZdaPv" : "_ZdlPv";
                freeCall->args.push_back(std::move(rawFreePtr));
            }
            auto freeStmt = std::make_unique<HIRExprStmt>();
            freeStmt->expr = std::move(freeCall);
            ifFree->thenStmts.push_back(std::move(freeStmt));
            seq->stmts.push_back(std::move(ifFree));
        }
        auto zRet = std::make_unique<HIRIntConst>();
        zRet->type = TypeKind::Int64;
        zRet->richType.base = BaseTypeKind::UInt64;
        zRet->value = 0;
        seq->result = std::move(zRet);
        return seq;
    }
    if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
        return lowerExpr(ad->operand);
    }
    if (const auto* rq = dynamic_cast<const RequiresExpr*>(expr)) {
        auto b = std::make_unique<HIRBoolConst>();
        b->type = TypeKind::Bool;
        b->richType = Type::fromTypeKind(TypeKind::Bool);
        b->value = rq->cachedResult;
        return b;
    }
    if (const auto* init = dynamic_cast<const InitListExpr*>(expr)) {
        if (init->richType.base == BaseTypeKind::Struct && !init->richType.isPointer() && !init->richType.isReference) {
            const StructDecl* sd = findStructDecl(tu_, init->richType.structName);
            const uint32_t tmpSlot = declareLocal("__init_struct_" + std::to_string(func_.localTypes.size()), init->richType);
            registerTempDestructorIfExtended(tmpSlot, init->richType);
            auto decl = std::make_unique<HIRVarDeclStmt>();
            decl->localIndex = tmpSlot;
            decl->type = TypeKind::Int64;
            decl->richType = init->richType;
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType.base = BaseTypeKind::UInt64;
            seq->stmts.push_back(std::move(decl));
            if (sd != nullptr) {
                if (init->elements.empty()) {
                    if (const auto ctorIt = symbols_.find(sd->qualifiedName + "::__ctor#0"); ctorIt != symbols_.end()) {
                        // [ISO/IEC 14882:2024 §9.4.1] Value-initialize empty class braced-init-list temporary via default constructor.
                        auto ctorCall = std::make_unique<HIRCallExpr>();
                        ctorCall->type = TypeKind::Void;
                        ctorCall->richType = Type::fromTypeKind(TypeKind::Void);
                        ctorCall->calleeSymbol = ctorIt->second;
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = tmpSlot;
                        ctorCall->args.push_back(std::move(selfAddr));
                        ctorCall->callArgABIs.push_back(SysVParamABI { });
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ctorCall);
                        seq->stmts.push_back(std::move(es));
                        auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        outAddr->type = TypeKind::Int64;
                        outAddr->richType.base = BaseTypeKind::UInt64;
                        outAddr->localIndex = tmpSlot;
                        seq->result = std::move(outAddr);
                        return seq;
                    }
                }
                // [ISO/IEC 14882:2024 §9.4.2] Zero-initialize aggregate storage before element stores.
                auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                zeroBase->type = TypeKind::Int64;
                zeroBase->richType.base = BaseTypeKind::UInt64;
                zeroBase->localIndex = tmpSlot;
                emitZeroBytes(std::move(zeroBase), sizeOfType(init->richType), seq->stmts);
                std::unordered_set<size_t> initializedFields;
                for (size_t i = 0; i < init->elements.size(); ++i) {
                    const StructField* fPtr = nullptr;
                    size_t fi = 0u;
                    if (i < init->designators.size() && !init->designators[i].empty()) {
                        for (size_t k = 0; k < sd->fields.size(); ++k) {
                            if (sd->fields[k].name == init->designators[i]) {
                                fPtr = &sd->fields[k];
                                fi = k;
                                break;
                            }
                        }
                    } else if (i < sd->fields.size()) {
                        fPtr = &sd->fields[i];
                        fi = i;
                    }
                    if (fPtr == nullptr) {
                        continue;
                    }
                    initializedFields.insert(fi);
                    const StructField& f = *fPtr;
                    auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType.base = BaseTypeKind::UInt64;
                    dstAddr->localIndex = tmpSlot;
                    if (f.type.isArray()) {
                        Type elemT = f.type;
                        elemT.arrayLength = 0;
                        const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
                        if (const auto* subIl = dynamic_cast<const InitListExpr*>(init->elements[i])) {
                            for (size_t ai = 0; ai < subIl->elements.size() && ai < f.type.arrayLength; ++ai) {
                                if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                    emitCopyBytes(
                                        makeElemPtr(tmpSlot, f.offsetBytes + ai * elemSz),
                                        lowerStructAddr(subIl->elements[ai]),
                                        elemSz,
                                        seq->stmts);
                                    continue;
                                }
                                auto st = std::make_unique<HIRStoreMemExpr>();
                                st->type = elemT.toTypeKind();
                                st->richType = elemT;
                                st->address = adjustPtrStatic(makeElemPtr(tmpSlot, f.offsetBytes + ai * elemSz), 0, false);
                                st->value = wrapImplicitCast(lowerExpr(subIl->elements[ai]), elemT);
                                st->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(st);
                                seq->stmts.push_back(std::move(es));
                            }
                        }
                    } else if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference
                        && findStructDecl(tu_, f.type.structName) != nullptr) {
                        const StructDecl* fSd = findStructDecl(tu_, f.type.structName);
                        auto makeFieldDst = [&]() {
                            auto base = std::make_unique<HIRAddrOfLocalExpr>();
                            base->type = TypeKind::Int64;
                            base->richType.base = BaseTypeKind::UInt64;
                            base->localIndex = tmpSlot;
                            return adjustPtrStatic(std::move(base), static_cast<int64_t>(f.offsetBytes), false);
                        };
                        if (init->elements[i] != nullptr
                            && init->elements[i]->richType.base == BaseTypeKind::Struct
                            && !init->elements[i]->richType.isPointer()) {
                            if (!init->elements[i]->isLValue && !init->elements[i]->richType.isReference
                                && dynamic_cast<const CallExpr*>(init->elements[i]) != nullptr) {
                                // [ISO/IEC 14882:2024 §11.9.3] Construct prvalue directly into aggregate field storage.
                                std::unique_ptr<HIRExpr> savedDest = std::move(directStructDest_);
                                const bool savedConsumed = directStructConsumed_;
                                directStructDest_ = makeFieldDst();
                                directStructConsumed_ = false;
                                auto lowered = lowerExpr(init->elements[i]);
                                const bool consumed = directStructConsumed_;
                                directStructDest_ = std::move(savedDest);
                                directStructConsumed_ = savedConsumed;
                                if (consumed) {
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(lowered);
                                    seq->stmts.push_back(std::move(es));
                                } else if (abi_.isNonTrivialForCalls(fSd, &tu_)) {
                                    emitStructCopyOrMove(fSd, makeFieldDst(), std::move(lowered), true, seq->stmts);
                                } else {
                                    emitCopyBytes(makeFieldDst(), std::move(lowered), sizeOfType(f.type), seq->stmts);
                                }
                            } else if (abi_.isNonTrivialForCalls(fSd, &tu_)) {
                                const bool preferMove = !init->elements[i]->isLValue
                                    || init->elements[i]->richType.isRvalueRef;
                                emitStructCopyOrMove(
                                    fSd,
                                    makeFieldDst(),
                                    lowerStructAddr(init->elements[i]),
                                    preferMove,
                                    seq->stmts);
                            } else {
                                emitCopyBytes(
                                    makeFieldDst(),
                                    lowerStructAddr(init->elements[i]),
                                    sizeOfType(f.type),
                                    seq->stmts);
                            }
                        } else if (dynamic_cast<const InitListExpr*>(init->elements[i]) != nullptr) {
                            // [ISO/IEC 14882:2024 §9.4.2] Defer empty or uncoerced braced-init-list to member default ctor.
                            initializedFields.erase(fi);
                        } else {
                            auto st = std::make_unique<HIRStoreMemExpr>();
                            st->type = f.type.toTypeKind();
                            st->richType = f.type;
                            st->address = makeFieldDst();
                            st->value = wrapImplicitCast(lowerExpr(init->elements[i]), f.type);
                            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, f.type.scalarSizeBytes())));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(st);
                            seq->stmts.push_back(std::move(es));
                        }
                    } else {
                        auto st = std::make_unique<HIRStoreMemExpr>();
                        st->type = f.type.toTypeKind();
                        st->richType = f.type;
                        st->address = adjustPtrStatic(std::move(dstAddr), static_cast<int64_t>(f.offsetBytes), false);
                        if (f.type.isReference && dynamic_cast<const CallExpr*>(init->elements[i]) == nullptr) {
                            // [ISO/IEC 14882:2024 §9.4.2] Reference aggregate field binds to the lvalue address.
                            st->value = adjustStructPtrConversion(
                                lowerLValueAddr(init->elements[i]),
                                init->elements[i]->richType,
                                f.type,
                                false);
                        } else {
                            st->value = wrapImplicitCast(lowerExpr(init->elements[i]), f.type);
                        }
                        st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, f.type.scalarSizeBytes())));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(st);
                        seq->stmts.push_back(std::move(es));
                    }
                }
                emitStructDefaultMemberInits(sd, tmpSlot, 0u, initializedFields, true, seq->stmts);
            }
            auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
            outAddr->type = TypeKind::Int64;
            outAddr->richType.base = BaseTypeKind::UInt64;
            outAddr->localIndex = tmpSlot;
            seq->result = std::move(outAddr);
            return seq;
        }
        if (init->elements.size() == 1) {
            return lowerExpr(init->elements[0]);
        }
        auto z = std::make_unique<HIRIntConst>();
        z->type = init->inferredType == TypeKind::Void ? TypeKind::Int64 : init->inferredType;
        z->richType = init->richType;
        z->value = 0;
        return z;
    }
    if (const auto* lam = dynamic_cast<const LambdaExpr*>(expr)) {
        const uint32_t tmpSlot = declareLocal(
            "__lambda_tmp_" + std::to_string(func_.localTypes.size()),
            lam->richType);
        auto decl = std::make_unique<HIRVarDeclStmt>();
        decl->localIndex = tmpSlot;
        decl->type = lam->inferredType;
        decl->richType = lam->richType;

        auto seq = std::make_unique<HIRSeqExpr>();
        seq->type = lam->inferredType;
        seq->richType = lam->richType;
        seq->stmts.push_back(std::move(decl));
        emitLambdaCaptures(lam, tmpSlot, seq->stmts);

        auto addr = std::make_unique<HIRAddrOfLocalExpr>();
        addr->type = TypeKind::Int64;
        addr->richType.base = BaseTypeKind::UInt64;
        addr->localIndex = tmpSlot;
        seq->result = std::move(addr);
        return seq;
    }
    if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
        // [ISO/IEC 14882:2024 §11.9.3] Claim destination address before lowering nested args.
        std::unique_ptr<HIRExpr> outerDest = std::move(directStructDest_);
        if (call->hasConstevalValue) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = call->inferredType;
            c->richType = call->richType;
            c->value = call->constevalValue;
            return c;
        }
        if (call->hasConstevalFloat) {
            auto fc = std::make_unique<HIRFloatConst>();
            fc->type = call->inferredType;
            fc->richType = call->richType;
            fc->value = call->constevalFloat;
            fc->isFloat32 = (call->richType.base == BaseTypeKind::Float32);
            return fc;
        }
        const std::string& targetName = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
        if (targetName == "__pseudo_dtor") {
            auto u = std::make_unique<HIRIntConst>();
            u->type = TypeKind::Void;
            u->richType = Type::fromTypeKind(TypeKind::Void);
            u->value = 0;
            return u;
        }
        if (targetName == "__functional_cast") {
            if (call->args.empty()) {
                if (call->richType.isFloatingPoint()) {
                    auto fc = std::make_unique<HIRFloatConst>();
                    fc->type = call->inferredType;
                    fc->richType = call->richType;
                    fc->value = 0.0;
                    fc->isFloat32 = (call->richType.base == BaseTypeKind::Float32);
                    return fc;
                }
                if (call->richType.base == BaseTypeKind::Bool) {
                    auto bc = std::make_unique<HIRBoolConst>();
                    bc->type = TypeKind::Bool;
                    bc->richType = call->richType;
                    bc->value = false;
                    return bc;
                }
                auto ic = std::make_unique<HIRIntConst>();
                ic->type = call->inferredType;
                ic->richType = call->richType;
                ic->value = 0;
                return ic;
            }
            return wrapImplicitCast(lowerExpr(call->args[0]), call->richType);
        }
        if (targetName == "__centurion_fp_call" && call->calleeExpr != nullptr) {
            auto wrapIndirectAggregateReturn = [&](std::unique_ptr<HIRCallIndirectExpr> icall) -> std::unique_ptr<HIRExpr> {
                const SysVParamABI retParamABI = abi_.classifySysVType(call->richType, &tu_);
                if (!retParamABI.isAggregate) {
                    return icall;
                }
                icall->callReturnABI.isAggregate = retParamABI.isAggregate;
                icall->callReturnABI.isMemory = retParamABI.isMemory;
                icall->callReturnABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
                icall->callReturnABI.sizeBytes = retParamABI.sizeBytes;
                icall->callReturnABI.alignBytes = retParamABI.alignBytes;
                icall->callReturnABI.eightbyteCount = retParamABI.eightbyteCount;
                icall->callReturnABI.eightbytes[0] = retParamABI.eightbytes[0];
                icall->callReturnABI.eightbytes[1] = retParamABI.eightbytes[1];
                icall->callHasSret = retParamABI.isMemory;
                if (directStructDest_ != nullptr && icall->callHasSret) {
                    icall->args.insert(icall->args.begin(), std::move(directStructDest_));
                    if (!icall->callArgABIs.empty()) {
                        icall->callArgABIs.insert(icall->callArgABIs.begin(), SysVParamABI { });
                    }
                    directStructConsumed_ = true;
                    return icall;
                }
                Type retObjT = call->richType;
                retObjT.isReference = false;
                const uint32_t aggSlot = declareLocal("__fp_ret_" + std::to_string(func_.localTypes.size()), retObjT);
                registerTempDestructorIfExtended(aggSlot, retObjT);
                auto retSeq = std::make_unique<HIRSeqExpr>();
                retSeq->type = TypeKind::Int64;
                retSeq->richType = call->richType;
                auto retDecl = std::make_unique<HIRVarDeclStmt>();
                retDecl->localIndex = aggSlot;
                retDecl->type = TypeKind::Int64;
                retDecl->richType = retObjT;
                retSeq->stmts.push_back(std::move(retDecl));
                auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                retAddr->type = TypeKind::Int64;
                retAddr->richType.base = BaseTypeKind::UInt64;
                retAddr->localIndex = aggSlot;
                if (icall->callHasSret) {
                    icall->args.insert(icall->args.begin(), std::move(retAddr));
                    if (!icall->callArgABIs.empty()) {
                        icall->callArgABIs.insert(icall->callArgABIs.begin(), SysVParamABI { });
                    }
                } else {
                    icall->aggRetDest = std::move(retAddr);
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(icall);
                retSeq->stmts.push_back(std::move(es));
                auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                outAddr->type = TypeKind::Int64;
                outAddr->richType.base = BaseTypeKind::UInt64;
                outAddr->localIndex = aggSlot;
                retSeq->result = std::move(outAddr);
                return retSeq;
            };
            if (const auto* pmfBin = dynamic_cast<const BinaryExpr*>(call->calleeExpr);
                pmfBin != nullptr && (pmfBin->op == BinaryOp::DotStar || pmfBin->op == BinaryOp::ArrowStar)
                && pmfBin->resolvedDecl == nullptr) {
                // [ISO/IEC 14882:2024 §7.6.4] Sequence object before PMF expression, then pass object as implicit this.
                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                const uint32_t objSlot = declareLocal("__pmf_obj_" + std::to_string(func_.localTypes.size()), u64T);
                const uint32_t fnSlot = declareLocal("__pmf_fn_" + std::to_string(func_.localTypes.size()), u64T);
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = call->inferredType;
                seq->richType = call->richType;
                auto saveObj = std::make_unique<HIRVarDeclStmt>();
                saveObj->type = TypeKind::Int64;
                saveObj->richType = u64T;
                saveObj->localIndex = objSlot;
                saveObj->initializer = (pmfBin->op == BinaryOp::DotStar)
                    ? lowerLValueAddr(pmfBin->lhs)
                    : lowerExpr(pmfBin->lhs);
                seq->stmts.push_back(std::move(saveObj));
                auto saveFn = std::make_unique<HIRVarDeclStmt>();
                saveFn->type = TypeKind::Int64;
                saveFn->richType = u64T;
                saveFn->localIndex = fnSlot;
                saveFn->initializer = lowerExpr(pmfBin->rhs);
                seq->stmts.push_back(std::move(saveFn));

                auto icall = std::make_unique<HIRCallIndirectExpr>();
                icall->type = call->inferredType;
                icall->richType = call->richType;
                auto fnRef = std::make_unique<HIRLocalRef>();
                fnRef->type = TypeKind::Int64;
                fnRef->richType = u64T;
                fnRef->localIndex = fnSlot;
                icall->calleeAddr = std::move(fnRef);

                auto objRef = std::make_unique<HIRLocalRef>();
                objRef->type = TypeKind::Int64;
                objRef->richType = u64T;
                objRef->localIndex = objSlot;
                icall->args.push_back(std::move(objRef));
                icall->callArgABIs.push_back(SysVParamABI { });

                std::vector<QualType> paramQts;
                if (tu_.typeSystem != nullptr && pmfBin->rhs->richType.canonicalType.isValid()) {
                    const auto& ts = *tu_.typeSystem;
                    QualType fnQt = pmfBin->rhs->richType.canonicalType;
                    if (ts.kindOf(fnQt) == TypeNodeKind::MemberPointer && ts.nodeOf(fnQt.id).memberType.isValid()) {
                        fnQt = ts.nodeOf(fnQt.id).memberType;
                    }
                    if (fnQt.isValid() && ts.kindOf(fnQt) == TypeNodeKind::Function) {
                        paramQts = ts.nodeOf(fnQt.id).paramTypes;
                    }
                }
                for (size_t i = 0; i < call->args.size(); ++i) {
                    if (i < paramQts.size() && paramQts[i].isValid()) {
                        const Type paramT = tu_.typeSystem->toLegacyType(paramQts[i]);
                        icall->args.push_back(lowerArgForParam(call->args[i], paramT));
                        icall->callArgABIs.push_back(classifyCallArgABI(paramT));
                    } else {
                        icall->args.push_back(lowerExpr(call->args[i]));
                        icall->callArgABIs.push_back(classifyCallArgABI(call->args[i]->richType));
                    }
                }
                auto wrapped = wrapIndirectAggregateReturn(std::move(icall));
                if (wrapped != nullptr && abi_.classifySysVType(call->richType, &tu_).isAggregate) {
                    seq->type = TypeKind::Int64;
                }
                seq->result = std::move(wrapped);
                return seq;
            }
            auto icall = std::make_unique<HIRCallIndirectExpr>();
            icall->type = call->inferredType;
            icall->richType = call->richType;
            icall->calleeAddr = lowerExpr(call->calleeExpr);
            std::vector<QualType> paramQts;
            if (tu_.typeSystem != nullptr && call->calleeExpr->richType.canonicalType.isValid()) {
                const auto& ts = *tu_.typeSystem;
                QualType fnQt = call->calleeExpr->richType.canonicalType;
                if (ts.kindOf(fnQt) == TypeNodeKind::LValueRef || ts.kindOf(fnQt) == TypeNodeKind::RValueRef) {
                    fnQt = ts.nodeOf(fnQt.id).pointee;
                }
                if (ts.kindOf(fnQt) == TypeNodeKind::Pointer && ts.nodeOf(fnQt.id).pointee.isValid()) {
                    fnQt = ts.nodeOf(fnQt.id).pointee;
                }
                if (fnQt.isValid() && ts.kindOf(fnQt) == TypeNodeKind::Function) {
                    paramQts = ts.nodeOf(fnQt.id).paramTypes;
                }
            }
            for (size_t i = 0; i < call->args.size(); ++i) {
                if (i < paramQts.size() && paramQts[i].isValid()) {
                    // [ISO/IEC 14882:2024 §7.6.1.3] Lower indirect call arguments against the function pointer parameter types.
                    const Type paramT = tu_.typeSystem->toLegacyType(paramQts[i]);
                    icall->args.push_back(lowerArgForParam(call->args[i], paramT));
                    icall->callArgABIs.push_back(classifyCallArgABI(paramT));
                } else {
                    icall->args.push_back(lowerExpr(call->args[i]));
                    icall->callArgABIs.push_back(classifyCallArgABI(call->args[i]->richType));
                }
            }
            return wrapIndirectAggregateReturn(std::move(icall));
        }
        if (targetName == "__centurion_coro_call" && call->args.size() == 2) {
            auto icall = std::make_unique<HIRCallIndirectExpr>();
            icall->type = TypeKind::Void;
            icall->richType = Type::fromTypeKind(TypeKind::Void);
            icall->calleeAddr = lowerExpr(call->args[0]);
            icall->args.push_back(lowerExpr(call->args[1]));
            return icall;
        }
        // [ISO/IEC 14882:2024 §17.12] Lower coroutine frame builtins for [0]=resume,[8]=destroy,[16]=promise.
        if (targetName == "__builtin_coro_promise" && call->args.size() == 3) {
            Type voidPtrT;
            voidPtrT.base = BaseTypeKind::Void;
            voidPtrT.pointerDepth = 1;
            auto ptrExpr = lowerExpr(call->args[0]);
            auto makeOff16 = []() {
                auto c = std::make_unique<HIRIntConst>();
                c->type = TypeKind::Int64;
                c->richType = Type::fromTypeKind(TypeKind::Int64);
                c->value = 16;
                return c;
            };
            bool isConstFrom = false;
            bool constFromVal = false;
            if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(call->args[2])) {
                isConstFrom = true;
                constFromVal = bl->value;
            } else if (const auto* il = dynamic_cast<const IntLiteralExpr*>(call->args[2])) {
                isConstFrom = true;
                constFromVal = (il->value != 0);
            } else if (call->args[2]->hasConstValue) {
                isConstFrom = true;
                constFromVal = (call->args[2]->constValue != 0);
            }
            if (isConstFrom) {
                auto bin = std::make_unique<HIRBinaryExpr>();
                bin->type = TypeKind::Int64;
                bin->richType = voidPtrT;
                bin->op = constFromVal ? BinaryOp::Sub : BinaryOp::Add;
                bin->lhs = std::move(ptrExpr);
                bin->rhs = makeOff16();
                return bin;
            }
            const uint32_t pSlot = declareLocal("__coro_p_tmp", voidPtrT);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType = voidPtrT;
            auto assignP = std::make_unique<HIRAssignExpr>();
            assignP->type = TypeKind::Int64;
            assignP->richType = voidPtrT;
            assignP->localIndex = pSlot;
            assignP->value = std::move(ptrExpr);
            auto esP = std::make_unique<HIRExprStmt>();
            esP->expr = std::move(assignP);
            seq->stmts.push_back(std::move(esP));
            auto makeRef = [&]() {
                auto r = std::make_unique<HIRLocalRef>();
                r->type = TypeKind::Int64;
                r->richType = voidPtrT;
                r->localIndex = pSlot;
                return r;
            };
            auto subE = std::make_unique<HIRBinaryExpr>();
            subE->type = TypeKind::Int64;
            subE->richType = voidPtrT;
            subE->op = BinaryOp::Sub;
            subE->lhs = makeRef();
            subE->rhs = makeOff16();
            auto addE = std::make_unique<HIRBinaryExpr>();
            addE->type = TypeKind::Int64;
            addE->richType = voidPtrT;
            addE->op = BinaryOp::Add;
            addE->lhs = makeRef();
            addE->rhs = makeOff16();
            auto tern = std::make_unique<HIRTernaryExpr>();
            tern->type = TypeKind::Int64;
            tern->richType = voidPtrT;
            tern->condition = lowerExpr(call->args[2]);
            tern->thenExpr = std::move(subE);
            tern->elseExpr = std::move(addE);
            seq->result = std::move(tern);
            return seq;
        }
        if (targetName == "__builtin_coro_done" && call->args.size() == 1) {
            Type voidPtrT;
            voidPtrT.base = BaseTypeKind::Void;
            voidPtrT.pointerDepth = 1;
            const uint32_t fSlot = declareLocal("__coro_done_f", voidPtrT);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Bool;
            seq->richType = Type::fromTypeKind(TypeKind::Bool);
            auto assignF = std::make_unique<HIRAssignExpr>();
            assignF->type = TypeKind::Int64;
            assignF->richType = voidPtrT;
            assignF->localIndex = fSlot;
            assignF->value = lowerExpr(call->args[0]);
            auto esF = std::make_unique<HIRExprStmt>();
            esF->expr = std::move(assignF);
            seq->stmts.push_back(std::move(esF));
            auto makeFRef = [&]() {
                auto r = std::make_unique<HIRLocalRef>();
                r->type = TypeKind::Int64;
                r->richType = voidPtrT;
                r->localIndex = fSlot;
                return r;
            };
            auto zeroC = std::make_unique<HIRIntConst>();
            zeroC->type = TypeKind::Int64;
            zeroC->richType = Type::fromTypeKind(TypeKind::Int64);
            zeroC->value = 0;
            auto isNull = std::make_unique<HIRBinaryExpr>();
            isNull->type = TypeKind::Bool;
            isNull->richType = Type::fromTypeKind(TypeKind::Bool);
            isNull->op = BinaryOp::Eq;
            isNull->lhs = makeFRef();
            isNull->rhs = std::move(zeroC);
            auto trueC = std::make_unique<HIRBoolConst>();
            trueC->type = TypeKind::Bool;
            trueC->richType = Type::fromTypeKind(TypeKind::Bool);
            trueC->value = true;
            auto ldFn = std::make_unique<HIRLoadMemExpr>();
            ldFn->type = TypeKind::Int64;
            ldFn->richType = voidPtrT;
            ldFn->address = makeFRef();
            ldFn->sizeBytes = 8u;
            auto zeroC2 = std::make_unique<HIRIntConst>();
            zeroC2->type = TypeKind::Int64;
            zeroC2->richType = Type::fromTypeKind(TypeKind::Int64);
            zeroC2->value = 0;
            auto fnNull = std::make_unique<HIRBinaryExpr>();
            fnNull->type = TypeKind::Bool;
            fnNull->richType = Type::fromTypeKind(TypeKind::Bool);
            fnNull->op = BinaryOp::Eq;
            fnNull->lhs = std::move(ldFn);
            fnNull->rhs = std::move(zeroC2);
            auto tern = std::make_unique<HIRTernaryExpr>();
            tern->type = TypeKind::Bool;
            tern->richType = Type::fromTypeKind(TypeKind::Bool);
            tern->condition = std::move(isNull);
            tern->thenExpr = std::move(trueC);
            tern->elseExpr = std::move(fnNull);
            seq->result = std::move(tern);
            return seq;
        }
        if ((targetName == "__builtin_coro_resume" || targetName == "__builtin_coro_destroy")
            && call->args.size() == 1) {
            const bool isDestroy = (targetName == "__builtin_coro_destroy");
            Type voidPtrT;
            voidPtrT.base = BaseTypeKind::Void;
            voidPtrT.pointerDepth = 1;
            const uint32_t fSlot = declareLocal("__coro_op_f", voidPtrT);
            const uint32_t fnSlot = declareLocal("__coro_op_fn", voidPtrT);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Void;
            seq->richType = Type::fromTypeKind(TypeKind::Void);
            auto assignF = std::make_unique<HIRAssignExpr>();
            assignF->type = TypeKind::Int64;
            assignF->richType = voidPtrT;
            assignF->localIndex = fSlot;
            assignF->value = lowerExpr(call->args[0]);
            auto esF = std::make_unique<HIRExprStmt>();
            esF->expr = std::move(assignF);
            seq->stmts.push_back(std::move(esF));
            auto makeRef = [&](uint32_t slot) {
                auto r = std::make_unique<HIRLocalRef>();
                r->type = TypeKind::Int64;
                r->richType = voidPtrT;
                r->localIndex = slot;
                return r;
            };
            auto zeroC = std::make_unique<HIRIntConst>();
            zeroC->type = TypeKind::Int64;
            zeroC->richType = Type::fromTypeKind(TypeKind::Int64);
            zeroC->value = 0;
            auto fNonNull = std::make_unique<HIRBinaryExpr>();
            fNonNull->type = TypeKind::Bool;
            fNonNull->richType = Type::fromTypeKind(TypeKind::Bool);
            fNonNull->op = BinaryOp::Ne;
            fNonNull->lhs = makeRef(fSlot);
            fNonNull->rhs = std::move(zeroC);
            auto ifF = std::make_unique<HIRIfStmt>();
            ifF->condition = std::move(fNonNull);
            std::unique_ptr<HIRExpr> loadAddr = makeRef(fSlot);
            if (isDestroy) {
                auto off8 = std::make_unique<HIRIntConst>();
                off8->type = TypeKind::Int64;
                off8->richType = Type::fromTypeKind(TypeKind::Int64);
                off8->value = 8;
                auto addAddr = std::make_unique<HIRBinaryExpr>();
                addAddr->type = TypeKind::Int64;
                addAddr->richType = voidPtrT;
                addAddr->op = BinaryOp::Add;
                addAddr->lhs = std::move(loadAddr);
                addAddr->rhs = std::move(off8);
                loadAddr = std::move(addAddr);
            }
            auto ldFn = std::make_unique<HIRLoadMemExpr>();
            ldFn->type = TypeKind::Int64;
            ldFn->richType = voidPtrT;
            ldFn->address = std::move(loadAddr);
            ldFn->sizeBytes = 8u;
            auto assignFn = std::make_unique<HIRAssignExpr>();
            assignFn->type = TypeKind::Int64;
            assignFn->richType = voidPtrT;
            assignFn->localIndex = fnSlot;
            assignFn->value = std::move(ldFn);
            auto esFn = std::make_unique<HIRExprStmt>();
            esFn->expr = std::move(assignFn);
            ifF->thenStmts.push_back(std::move(esFn));
            auto zeroC2 = std::make_unique<HIRIntConst>();
            zeroC2->type = TypeKind::Int64;
            zeroC2->richType = Type::fromTypeKind(TypeKind::Int64);
            zeroC2->value = 0;
            auto fnNonNull = std::make_unique<HIRBinaryExpr>();
            fnNonNull->type = TypeKind::Bool;
            fnNonNull->richType = Type::fromTypeKind(TypeKind::Bool);
            fnNonNull->op = BinaryOp::Ne;
            fnNonNull->lhs = makeRef(fnSlot);
            fnNonNull->rhs = std::move(zeroC2);
            auto ifFn = std::make_unique<HIRIfStmt>();
            ifFn->condition = std::move(fnNonNull);
            auto icall = std::make_unique<HIRCallIndirectExpr>();
            icall->type = TypeKind::Void;
            icall->richType = Type::fromTypeKind(TypeKind::Void);
            icall->calleeAddr = makeRef(fnSlot);
            icall->args.push_back(makeRef(fSlot));
            auto esCall = std::make_unique<HIRExprStmt>();
            esCall->expr = std::move(icall);
            ifFn->thenStmts.push_back(std::move(esCall));
            ifF->thenStmts.push_back(std::move(ifFn));
            seq->stmts.push_back(std::move(ifF));
            return seq;
        }
        if (targetName == "__builtin_huge_val" || targetName == "__builtin_inf"
            || targetName == "__builtin_huge_vall" || targetName == "__builtin_infl"
            || targetName == "__builtin_huge_valf" || targetName == "__builtin_inff") {
            auto fc = std::make_unique<HIRFloatConst>();
            const bool isF32 = (targetName == "__builtin_huge_valf" || targetName == "__builtin_inff");
            fc->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            fc->richType = Type::fromTypeKind(fc->type);
            fc->value = std::numeric_limits<double>::infinity();
            fc->isFloat32 = isF32;
            return fc;
        }
        if (targetName == "__builtin_nan" || targetName == "__builtin_nanl"
            || targetName == "__builtin_nanf") {
            auto fc = std::make_unique<HIRFloatConst>();
            const bool isF32 = (targetName == "__builtin_nanf");
            fc->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            fc->richType = Type::fromTypeKind(fc->type);
            fc->value = std::numeric_limits<double>::quiet_NaN();
            fc->isFloat32 = isF32;
            return fc;
        }
        if (targetName == "__builtin_isnan" && call->args.size() == 1) {
            auto b = std::make_unique<HIRBinaryExpr>();
            b->type = TypeKind::Int32;
            b->richType = Type::fromTypeKind(TypeKind::Int32);
            b->op = BinaryOp::Ne;
            b->lhs = lowerExpr(call->args[0]);
            b->rhs = lowerExpr(call->args[0]);
            return b;
        }
        if (targetName == "__builtin_isfinite" && call->args.size() == 1) {
            auto diff = std::make_unique<HIRBinaryExpr>();
            diff->type = call->args[0]->inferredType;
            diff->richType = call->args[0]->richType;
            diff->op = BinaryOp::Sub;
            diff->lhs = lowerExpr(call->args[0]);
            diff->rhs = lowerExpr(call->args[0]);
            auto z = std::make_unique<HIRFloatConst>();
            z->type = diff->type;
            z->richType = diff->richType;
            z->value = 0.0;
            z->isFloat32 = (diff->richType.base == BaseTypeKind::Float32);
            auto b = std::make_unique<HIRBinaryExpr>();
            b->type = TypeKind::Int32;
            b->richType = Type::fromTypeKind(TypeKind::Int32);
            b->op = BinaryOp::Eq;
            b->lhs = std::move(diff);
            b->rhs = std::move(z);
            return b;
        }
        if (targetName == "__builtin_unreachable" || targetName == "__builtin_assume") {
            auto u = std::make_unique<HIRIntConst>();
            u->type = TypeKind::Void;
            u->richType = Type::fromTypeKind(TypeKind::Void);
            u->value = 0;
            return u;
        }
        if (targetName == "__builtin_launder" && call->args.size() == 1) {
            return lowerExpr(call->args[0]);
        }
        if (targetName == "__builtin_constant_p" && call->args.size() == 1) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = TypeKind::Int32;
            c->richType = Type::fromTypeKind(TypeKind::Int32);
            c->value = static_cast<int64_t>(call->builtinIntValue);
            return c;
        }
        if (targetName == "__builtin_source_location" && call->args.empty()) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = call->richType.toTypeKind();
            c->richType = call->richType;
            c->value = 0;
            return c;
        }
        if (targetName == "__builtin_is_constant_evaluated") {
            auto c = std::make_unique<HIRIntConst>();
            c->type = TypeKind::Bool;
            c->richType = Type::fromTypeKind(TypeKind::Bool);
            c->value = 0;
            return c;
        }
        if (targetName == "__builtin_addressof" && call->args.size() == 1) {
            UnaryExpr tmpAddr;
            tmpAddr.location = call->location;
            tmpAddr.op = UnaryOp::AddressOf;
            tmpAddr.operand = call->args[0];
            tmpAddr.resolvedDecl = nullptr;
            tmpAddr.richType = call->richType;
            tmpAddr.inferredType = call->inferredType;
            return lowerExpr(&tmpAddr);
        }
        if ((targetName == "__builtin_LINE" || targetName == "__builtin_COLUMN") && call->args.empty()) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = call->richType.toTypeKind();
            c->richType = call->richType;
            c->value = static_cast<int64_t>(call->builtinIntValue);
            return c;
        }
        if ((targetName == "__builtin_FILE" || targetName == "__builtin_FUNCTION") && call->args.empty()) {
            StringLiteralExpr tmpStr;
            tmpStr.location = call->location;
            tmpStr.value = call->builtinStringValue;
            tmpStr.richType = call->richType;
            tmpStr.inferredType = call->inferredType;
            return lowerExpr(&tmpStr);
        }
        auto makePrimType = [](BaseTypeKind b) {
            Type t { };
            t.base = b;
            return t;
        };
        auto makeIntConst = [](int64_t val, const Type& t) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = t.toTypeKind();
            c->richType = t;
            c->value = val;
            return c;
        };
        auto makeLocalRef = [](uint32_t slot, const Type& t) {
            auto r = std::make_unique<HIRLocalRef>();
            r->type = t.toTypeKind();
            r->richType = t;
            r->localIndex = slot;
            return r;
        };
        auto makeBin = [](BinaryOp op, std::unique_ptr<HIRExpr> lhs, std::unique_ptr<HIRExpr> rhs, const Type& t) {
            auto b = std::make_unique<HIRBinaryExpr>();
            b->type = t.toTypeKind();
            b->richType = t;
            b->op = op;
            b->lhs = std::move(lhs);
            b->rhs = std::move(rhs);
            return b;
        };
        auto emitFloatToBits = [&](const Expr* fExpr, bool isF32, std::vector<std::unique_ptr<HIRStmt>>& stmts) -> std::unique_ptr<HIRExpr> {
            Type fpT = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
            const uint32_t slot = declareLocal("__fpbits_" + std::to_string(func_.localTypes.size()), bitT);
            if (func_.localSizes[slot] < (isF32 ? 4u : 8u)) {
                func_.localSizes[slot] = isF32 ? 4u : 8u;
            }
            auto vd = std::make_unique<HIRVarDeclStmt>();
            vd->localIndex = slot;
            vd->type = bitT.toTypeKind();
            vd->richType = bitT;
            stmts.push_back(std::move(vd));
            auto addr = std::make_unique<HIRAddrOfLocalExpr>();
            addr->type = TypeKind::Int64;
            addr->richType.base = BaseTypeKind::UInt64;
            addr->localIndex = slot;
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = TypeKind::Void;
            st->richType = Type::fromTypeKind(TypeKind::Void);
            st->address = std::move(addr);
            st->value = wrapImplicitCast(lowerExpr(fExpr), fpT);
            st->sizeBytes = isF32 ? 4u : 8u;
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            stmts.push_back(std::move(es));
            auto ldAddr = std::make_unique<HIRAddrOfLocalExpr>();
            ldAddr->type = TypeKind::Int64;
            ldAddr->richType.base = BaseTypeKind::UInt64;
            ldAddr->localIndex = slot;
            auto ld = std::make_unique<HIRLoadMemExpr>();
            ld->type = bitT.toTypeKind();
            ld->richType = bitT;
            ld->address = std::move(ldAddr);
            ld->sizeBytes = isF32 ? 4u : 8u;
            return ld;
        };
        auto emitBitsToFloat = [&](std::unique_ptr<HIRExpr> bitsExpr, bool isF32, std::vector<std::unique_ptr<HIRStmt>>& stmts) -> std::unique_ptr<HIRExpr> {
            Type fpT = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
            const uint32_t slot = declareLocal("__bitsfp_" + std::to_string(func_.localTypes.size()), bitT);
            if (func_.localSizes[slot] < (isF32 ? 4u : 8u)) {
                func_.localSizes[slot] = isF32 ? 4u : 8u;
            }
            auto vd = std::make_unique<HIRVarDeclStmt>();
            vd->localIndex = slot;
            vd->type = bitT.toTypeKind();
            vd->richType = bitT;
            vd->initializer = wrapImplicitCast(std::move(bitsExpr), bitT);
            stmts.push_back(std::move(vd));
            auto ldAddr = std::make_unique<HIRAddrOfLocalExpr>();
            ldAddr->type = TypeKind::Int64;
            ldAddr->richType.base = BaseTypeKind::UInt64;
            ldAddr->localIndex = slot;
            auto ld = std::make_unique<HIRLoadMemExpr>();
            ld->type = fpT.toTypeKind();
            ld->richType = fpT;
            ld->address = std::move(ldAddr);
            ld->sizeBytes = isF32 ? 4u : 8u;
            return ld;
        };
        if ((targetName == "__builtin_creal" || targetName == "__builtin_crealf" || targetName == "__builtin_creall")
            && call->args.size() == 1) {
            return wrapImplicitCast(lowerExpr(call->args[0]), call->richType);
        }
        if ((targetName == "__builtin_cimag" || targetName == "__builtin_cimagf" || targetName == "__builtin_cimagl")
            && call->args.size() == 1) {
            auto fc = std::make_unique<HIRFloatConst>();
            fc->type = call->inferredType;
            fc->richType = call->richType;
            fc->value = 0.0;
            fc->isFloat32 = (call->richType.base == BaseTypeKind::Float32);
            return fc;
        }
        if ((targetName == "__builtin_fabs" || targetName == "__builtin_fabsf" || targetName == "__builtin_fabsl")
            && call->args.size() == 1) {
            const bool isF32 = (targetName == "__builtin_fabsf");
            Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            seq->richType = Type::fromTypeKind(seq->type);
            auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
            auto mask = makeIntConst(isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL, bitT);
            seq->result = emitBitsToFloat(makeBin(BinaryOp::BitAnd, std::move(bits), std::move(mask), bitT), isF32, seq->stmts);
            return seq;
        }
        if ((targetName == "__builtin_copysign" || targetName == "__builtin_copysignf" || targetName == "__builtin_copysignl")
            && call->args.size() == 2) {
            const bool isF32 = (targetName == "__builtin_copysignf");
            Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            seq->richType = Type::fromTypeKind(seq->type);
            auto xBits = emitFloatToBits(call->args[0], isF32, seq->stmts);
            auto yBits = emitFloatToBits(call->args[1], isF32, seq->stmts);
            auto mag = makeBin(BinaryOp::BitAnd, std::move(xBits), makeIntConst(isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL, bitT), bitT);
            auto sgn = makeBin(BinaryOp::BitAnd, std::move(yBits), makeIntConst(isF32 ? static_cast<int64_t>(0x80000000ULL) : static_cast<int64_t>(0x8000000000000000ULL), bitT), bitT);
            seq->result = emitBitsToFloat(makeBin(BinaryOp::BitOr, std::move(mag), std::move(sgn), bitT), isF32, seq->stmts);
            return seq;
        }
        if ((targetName == "__builtin_signbit" || targetName == "__builtin_signbitf" || targetName == "__builtin_signbitl")
            && call->args.size() == 1) {
            const bool isF32 = (targetName == "__builtin_signbitf") || (targetName == "__builtin_signbit" && call->args[0]->richType.base == BaseTypeKind::Float32);
            Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
            Type i32T = Type::fromTypeKind(TypeKind::Int32);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int32;
            seq->richType = i32T;
            auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
            auto sh = makeBin(BinaryOp::Shr, std::move(bits), makeIntConst(isF32 ? 31 : 63, bitT), bitT);
            seq->result = wrapImplicitCast(makeBin(BinaryOp::BitAnd, std::move(sh), makeIntConst(1, bitT), bitT), i32T);
            return seq;
        }
        if ((targetName == "__builtin_isinf" || targetName == "__builtin_isinff" || targetName == "__builtin_isinfl")
            && call->args.size() == 1) {
            const bool isF32 = (targetName == "__builtin_isinff") || (targetName == "__builtin_isinf" && call->args[0]->richType.base == BaseTypeKind::Float32);
            Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
            Type i32T = Type::fromTypeKind(TypeKind::Int32);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int32;
            seq->richType = i32T;
            auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
            auto mag = makeBin(BinaryOp::BitAnd, std::move(bits), makeIntConst(isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL, bitT), bitT);
            auto infBits = makeIntConst(isF32 ? 0x7F800000LL : 0x7FF0000000000000LL, bitT);
            seq->result = wrapImplicitCast(makeBin(BinaryOp::Eq, std::move(mag), std::move(infBits), Type::fromTypeKind(TypeKind::Bool)), i32T);
            return seq;
        }
        if ((targetName == "__builtin_isnormal" || targetName == "__builtin_isnormalf" || targetName == "__builtin_isnormall")
            && call->args.size() == 1) {
            const bool isF32 = (targetName == "__builtin_isnormalf") || (targetName == "__builtin_isnormal" && call->args[0]->richType.base == BaseTypeKind::Float32);
            Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
            Type i32T = Type::fromTypeKind(TypeKind::Int32);
            Type boolT = Type::fromTypeKind(TypeKind::Bool);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int32;
            seq->richType = i32T;
            auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
            const uint32_t expSlot = declareLocal("__expbits_" + std::to_string(func_.localTypes.size()), bitT);
            auto vd = std::make_unique<HIRVarDeclStmt>();
            vd->localIndex = expSlot;
            vd->type = bitT.toTypeKind();
            vd->richType = bitT;
            vd->initializer = makeBin(BinaryOp::BitAnd, std::move(bits), makeIntConst(isF32 ? 0x7F800000LL : 0x7FF0000000000000LL, bitT), bitT);
            seq->stmts.push_back(std::move(vd));
            auto nz = makeBin(BinaryOp::Ne, makeLocalRef(expSlot, bitT), makeIntConst(0, bitT), boolT);
            auto ni = makeBin(BinaryOp::Ne, makeLocalRef(expSlot, bitT), makeIntConst(isF32 ? 0x7F800000LL : 0x7FF0000000000000LL, bitT), boolT);
            seq->result = wrapImplicitCast(makeBin(BinaryOp::LogicalAnd, std::move(nz), std::move(ni), boolT), i32T);
            return seq;
        }
        if ((targetName == "__builtin_bswap16" || targetName == "__builtin_bswap32" || targetName == "__builtin_bswap64")
            && call->args.size() == 1) {
            const uint64_t bits = (targetName == "__builtin_bswap16") ? 16u : ((targetName == "__builtin_bswap32") ? 32u : 64u);
            Type uT = makePrimType(bits == 16u ? BaseTypeKind::UInt16 : (bits == 32u ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64));
            Type u64T = makePrimType(BaseTypeKind::UInt64);
            const uint32_t xSlot = declareLocal("__bswap_" + std::to_string(func_.localTypes.size()), u64T);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = uT.toTypeKind();
            seq->richType = uT;
            auto vd = std::make_unique<HIRVarDeclStmt>();
            vd->localIndex = xSlot;
            vd->type = TypeKind::Int64;
            vd->richType = u64T;
            vd->initializer = wrapImplicitCast(lowerExpr(call->args[0]), u64T);
            seq->stmts.push_back(std::move(vd));
            std::unique_ptr<HIRExpr> acc;
            const uint64_t nBytes = bits / 8u;
            for (uint64_t b = 0; b < nBytes; ++b) {
                auto shifted = makeBin(BinaryOp::Shr, makeLocalRef(xSlot, u64T), makeIntConst(static_cast<int64_t>(b * 8u), u64T), u64T);
                auto masked = makeBin(BinaryOp::BitAnd, std::move(shifted), makeIntConst(0xFF, u64T), u64T);
                auto placed = makeBin(BinaryOp::Shl, std::move(masked), makeIntConst(static_cast<int64_t>((nBytes - 1u - b) * 8u), u64T), u64T);
                acc = (acc == nullptr) ? std::move(placed) : makeBin(BinaryOp::BitOr, std::move(acc), std::move(placed), u64T);
            }
            seq->result = wrapImplicitCast(std::move(acc), uT);
            return seq;
        }
        if ((targetName == "__builtin_ctz" || targetName == "__builtin_ctzl" || targetName == "__builtin_ctzll"
                || targetName == "__builtin_clz" || targetName == "__builtin_clzl" || targetName == "__builtin_clzll"
                || targetName == "__builtin_popcount" || targetName == "__builtin_popcountl" || targetName == "__builtin_popcountll")
            && call->args.size() == 1) {
            const bool is64 = targetName.ends_with('l');
            const int64_t width = is64 ? 64 : 32;
            Type uT = makePrimType(is64 ? BaseTypeKind::UInt64 : BaseTypeKind::UInt32);
            Type i32T = Type::fromTypeKind(TypeKind::Int32);
            Type boolT = Type::fromTypeKind(TypeKind::Bool);
            const uint32_t uSlot = declareLocal("__bit_u_" + std::to_string(func_.localTypes.size()), uT);
            const uint32_t cSlot = declareLocal("__bit_c_" + std::to_string(func_.localTypes.size()), i32T);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int32;
            seq->richType = i32T;
            auto vdu = std::make_unique<HIRVarDeclStmt>();
            vdu->localIndex = uSlot;
            vdu->type = uT.toTypeKind();
            vdu->richType = uT;
            vdu->initializer = wrapImplicitCast(lowerExpr(call->args[0]), uT);
            seq->stmts.push_back(std::move(vdu));
            auto vdc = std::make_unique<HIRVarDeclStmt>();
            vdc->localIndex = cSlot;
            vdc->type = TypeKind::Int32;
            vdc->richType = i32T;
            vdc->initializer = makeIntConst(0, i32T);
            seq->stmts.push_back(std::move(vdc));
            auto wh = std::make_unique<HIRWhileStmt>();
            if (targetName.starts_with("__builtin_ctz")) {
                auto cLt = makeBin(BinaryOp::Lt, makeLocalRef(cSlot, i32T), makeIntConst(width, i32T), boolT);
                auto low0 = makeBin(BinaryOp::Eq, makeBin(BinaryOp::BitAnd, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT), makeIntConst(0, uT), boolT);
                wh->condition = makeBin(BinaryOp::LogicalAnd, std::move(cLt), std::move(low0), boolT);
                auto su = std::make_unique<HIRAssignExpr>();
                su->localIndex = uSlot;
                su->type = uT.toTypeKind();
                su->richType = uT;
                su->value = makeBin(BinaryOp::Shr, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT);
                auto esu = std::make_unique<HIRExprStmt>();
                esu->expr = std::move(su);
                wh->body.push_back(std::move(esu));
                auto sc = std::make_unique<HIRAssignExpr>();
                sc->localIndex = cSlot;
                sc->type = TypeKind::Int32;
                sc->richType = i32T;
                sc->value = makeBin(BinaryOp::Add, makeLocalRef(cSlot, i32T), makeIntConst(1, i32T), i32T);
                auto esc = std::make_unique<HIRExprStmt>();
                esc->expr = std::move(sc);
                wh->body.push_back(std::move(esc));
            } else if (targetName.starts_with("__builtin_clz")) {
                const int64_t hiMask = is64 ? static_cast<int64_t>(0x8000000000000000ULL) : static_cast<int64_t>(0x80000000U);
                auto cLt = makeBin(BinaryOp::Lt, makeLocalRef(cSlot, i32T), makeIntConst(width, i32T), boolT);
                auto hi0 = makeBin(BinaryOp::Eq, makeBin(BinaryOp::BitAnd, makeLocalRef(uSlot, uT), makeIntConst(hiMask, uT), uT), makeIntConst(0, uT), boolT);
                wh->condition = makeBin(BinaryOp::LogicalAnd, std::move(cLt), std::move(hi0), boolT);
                auto su = std::make_unique<HIRAssignExpr>();
                su->localIndex = uSlot;
                su->type = uT.toTypeKind();
                su->richType = uT;
                su->value = makeBin(BinaryOp::Shl, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT);
                auto esu = std::make_unique<HIRExprStmt>();
                esu->expr = std::move(su);
                wh->body.push_back(std::move(esu));
                auto sc = std::make_unique<HIRAssignExpr>();
                sc->localIndex = cSlot;
                sc->type = TypeKind::Int32;
                sc->richType = i32T;
                sc->value = makeBin(BinaryOp::Add, makeLocalRef(cSlot, i32T), makeIntConst(1, i32T), i32T);
                auto esc = std::make_unique<HIRExprStmt>();
                esc->expr = std::move(sc);
                wh->body.push_back(std::move(esc));
            } else {
                wh->condition = makeBin(BinaryOp::Ne, makeLocalRef(uSlot, uT), makeIntConst(0, uT), boolT);
                auto sc = std::make_unique<HIRAssignExpr>();
                sc->localIndex = cSlot;
                sc->type = TypeKind::Int32;
                sc->richType = i32T;
                auto bit1 = wrapImplicitCast(makeBin(BinaryOp::BitAnd, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT), i32T);
                sc->value = makeBin(BinaryOp::Add, makeLocalRef(cSlot, i32T), std::move(bit1), i32T);
                auto esc = std::make_unique<HIRExprStmt>();
                esc->expr = std::move(sc);
                wh->body.push_back(std::move(esc));
                auto su = std::make_unique<HIRAssignExpr>();
                su->localIndex = uSlot;
                su->type = uT.toTypeKind();
                su->richType = uT;
                su->value = makeBin(BinaryOp::Shr, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT);
                auto esu = std::make_unique<HIRExprStmt>();
                esu->expr = std::move(su);
                wh->body.push_back(std::move(esu));
            }
            seq->stmts.push_back(std::move(wh));
            seq->result = makeLocalRef(cSlot, i32T);
            return seq;
        }
        if ((targetName == "__atomic_and_fetch" || targetName == "__atomic_or_fetch"
                || targetName == "__atomic_xor_fetch" || targetName == "__atomic_add_fetch"
                || targetName == "__atomic_fetch_and" || targetName == "__atomic_fetch_or"
                || targetName == "__atomic_fetch_xor")
            && call->args.size() == 3) {
            const bool returnNew = (targetName.find("_fetch") == targetName.size() - 6u);
            BinaryOp bop = BinaryOp::BitAnd;
            if (targetName.find("or") != std::string::npos) {
                bop = (targetName.find("xor") != std::string::npos) ? BinaryOp::BitXor : BinaryOp::BitOr;
            } else if (targetName.find("add") != std::string::npos) {
                bop = BinaryOp::Add;
            }
            Type ptrT = call->args[0]->richType;
            Type valT = call->richType;
            const uint64_t sz = std::max<uint64_t>(1u, std::min<uint64_t>(8u, valT.scalarSizeBytes()));
            const int64_t memOrd = call->args[2]->hasConstValue ? call->args[2]->constValue : 5;
            const uint32_t ptrSlot = declareLocal("__at_ptr_" + std::to_string(func_.localTypes.size()), ptrT);
            const uint32_t valSlot = declareLocal("__at_val_" + std::to_string(func_.localTypes.size()), valT);
            const uint32_t oldSlot = declareLocal("__at_old_" + std::to_string(func_.localTypes.size()), valT);
            const uint32_t newSlot = declareLocal("__at_new_" + std::to_string(func_.localTypes.size()), valT);
            const uint32_t doneSlot = declareLocal("__at_done_" + std::to_string(func_.localTypes.size()), Type::fromTypeKind(TypeKind::Bool));
            Type boolT = Type::fromTypeKind(TypeKind::Bool);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = call->inferredType;
            seq->richType = valT;
            auto vdp = std::make_unique<HIRVarDeclStmt>();
            vdp->localIndex = ptrSlot;
            vdp->type = ptrT.toTypeKind();
            vdp->richType = ptrT;
            vdp->initializer = lowerExpr(call->args[0]);
            seq->stmts.push_back(std::move(vdp));
            auto vdv = std::make_unique<HIRVarDeclStmt>();
            vdv->localIndex = valSlot;
            vdv->type = valT.toTypeKind();
            vdv->richType = valT;
            vdv->initializer = wrapImplicitCast(lowerExpr(call->args[1]), valT);
            seq->stmts.push_back(std::move(vdv));
            auto initLoad = std::make_unique<HIRAtomicExpr>();
            initLoad->type = valT.toTypeKind();
            initLoad->richType = valT;
            initLoad->op = HIRAtomicOp::Load;
            initLoad->ptr = makeLocalRef(ptrSlot, ptrT);
            initLoad->memoryOrder = memOrd;
            initLoad->sizeBytes = sz;
            auto vdo = std::make_unique<HIRVarDeclStmt>();
            vdo->localIndex = oldSlot;
            vdo->type = valT.toTypeKind();
            vdo->richType = valT;
            vdo->initializer = std::move(initLoad);
            seq->stmts.push_back(std::move(vdo));
            auto vdn = std::make_unique<HIRVarDeclStmt>();
            vdn->localIndex = newSlot;
            vdn->type = valT.toTypeKind();
            vdn->richType = valT;
            vdn->initializer = makeIntConst(0, valT);
            seq->stmts.push_back(std::move(vdn));
            auto vdd = std::make_unique<HIRVarDeclStmt>();
            vdd->localIndex = doneSlot;
            vdd->type = TypeKind::Bool;
            vdd->richType = boolT;
            vdd->initializer = std::make_unique<HIRBoolConst>();
            seq->stmts.push_back(std::move(vdd));
            auto wh = std::make_unique<HIRWhileStmt>();
            auto notDone = std::make_unique<HIRUnaryExpr>();
            notDone->type = TypeKind::Bool;
            notDone->richType = boolT;
            notDone->op = UnaryOp::LogicalNot;
            notDone->operand = makeLocalRef(doneSlot, boolT);
            wh->condition = std::move(notDone);
            auto sn = std::make_unique<HIRAssignExpr>();
            sn->localIndex = newSlot;
            sn->type = valT.toTypeKind();
            sn->richType = valT;
            sn->value = makeBin(bop, makeLocalRef(oldSlot, valT), makeLocalRef(valSlot, valT), valT);
            auto esn = std::make_unique<HIRExprStmt>();
            esn->expr = std::move(sn);
            wh->body.push_back(std::move(esn));
            auto oldAddr = std::make_unique<HIRAddrOfLocalExpr>();
            oldAddr->type = TypeKind::Int64;
            oldAddr->richType.base = BaseTypeKind::UInt64;
            oldAddr->localIndex = oldSlot;
            auto cas = std::make_unique<HIRAtomicExpr>();
            cas->type = TypeKind::Bool;
            cas->richType = boolT;
            cas->op = HIRAtomicOp::CompareExchange;
            cas->ptr = makeLocalRef(ptrSlot, ptrT);
            cas->expectedPtr = std::move(oldAddr);
            cas->value = makeLocalRef(newSlot, valT);
            cas->memoryOrder = memOrd;
            cas->sizeBytes = sz;
            auto sd = std::make_unique<HIRAssignExpr>();
            sd->localIndex = doneSlot;
            sd->type = TypeKind::Bool;
            sd->richType = boolT;
            sd->value = std::move(cas);
            auto esd = std::make_unique<HIRExprStmt>();
            esd->expr = std::move(sd);
            wh->body.push_back(std::move(esd));
            seq->stmts.push_back(std::move(wh));
            seq->result = makeLocalRef(returnNew ? newSlot : oldSlot, valT);
            return seq;
        }
        if (targetName == "__atomic_sub_fetch" && call->args.size() == 3) {
            auto at = std::make_unique<HIRAtomicExpr>();
            at->type = call->inferredType;
            at->richType = call->richType;
            at->op = HIRAtomicOp::FetchSub;
            at->ptr = lowerExpr(call->args[0]);
            at->value = wrapImplicitCast(lowerExpr(call->args[1]), call->richType);
            at->memoryOrder = (call->args[2]->hasConstValue) ? call->args[2]->constValue : 5;
            at->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, call->richType.scalarSizeBytes())));
            auto sub = std::make_unique<HIRBinaryExpr>();
            sub->type = call->inferredType;
            sub->richType = call->richType;
            sub->op = BinaryOp::Sub;
            sub->lhs = std::move(at);
            sub->rhs = wrapImplicitCast(lowerExpr(call->args[1]), call->richType);
            return sub;
        }
        if (targetName == "__atomic_load_n" || targetName == "__atomic_store_n"
            || targetName == "__atomic_exchange_n" || targetName == "__atomic_fetch_add"
            || targetName == "__atomic_fetch_sub" || targetName == "__atomic_compare_exchange_n"
            || targetName == "__atomic_thread_fence") {
            auto at = std::make_unique<HIRAtomicExpr>();
            at->type = call->inferredType;
            at->richType = call->richType;
            auto extractMemOrder = [](const Expr* e) -> int64_t {
                if (const auto* il = dynamic_cast<const IntLiteralExpr*>(e)) {
                    return il->value;
                }
                return (e != nullptr && e->hasConstValue) ? e->constValue : 5;
            };
            auto pointeeWidth = [](const Expr* ptrArg) -> uint64_t {
                if (ptrArg == nullptr) {
                    return 8u;
                }
                Type pt = ptrArg->richType;
                if (pt.pointerDepth > 0) {
                    --pt.pointerDepth;
                }
                const uint64_t sz = pt.scalarSizeBytes();
                return (sz == 1u || sz == 2u || sz == 4u || sz == 8u) ? sz : 8u;
            };
            if (targetName == "__atomic_load_n") {
                at->op = HIRAtomicOp::Load;
                at->ptr = lowerExpr(call->args[0]);
                at->memoryOrder = extractMemOrder(call->args[1]);
                at->sizeBytes = pointeeWidth(call->args[0]);
            } else if (targetName == "__atomic_store_n") {
                at->op = HIRAtomicOp::Store;
                at->ptr = lowerExpr(call->args[0]);
                at->value = lowerExpr(call->args[1]);
                at->memoryOrder = extractMemOrder(call->args[2]);
                at->sizeBytes = pointeeWidth(call->args[0]);
            } else if (targetName == "__atomic_exchange_n") {
                at->op = HIRAtomicOp::Exchange;
                at->ptr = lowerExpr(call->args[0]);
                at->value = lowerExpr(call->args[1]);
                at->memoryOrder = extractMemOrder(call->args[2]);
                at->sizeBytes = pointeeWidth(call->args[0]);
            } else if (targetName == "__atomic_fetch_add") {
                at->op = HIRAtomicOp::FetchAdd;
                at->ptr = lowerExpr(call->args[0]);
                at->value = lowerExpr(call->args[1]);
                at->memoryOrder = extractMemOrder(call->args[2]);
                at->sizeBytes = pointeeWidth(call->args[0]);
            } else if (targetName == "__atomic_fetch_sub") {
                at->op = HIRAtomicOp::FetchSub;
                at->ptr = lowerExpr(call->args[0]);
                at->value = lowerExpr(call->args[1]);
                at->memoryOrder = extractMemOrder(call->args[2]);
                at->sizeBytes = pointeeWidth(call->args[0]);
            } else if (targetName == "__atomic_compare_exchange_n") {
                at->op = HIRAtomicOp::CompareExchange;
                at->ptr = lowerExpr(call->args[0]);
                at->expectedPtr = lowerExpr(call->args[1]);
                at->value = lowerExpr(call->args[2]);
                at->memoryOrder = extractMemOrder(call->args[4]);
                at->sizeBytes = pointeeWidth(call->args[0]);
            } else {
                at->op = HIRAtomicOp::Fence;
                at->memoryOrder = extractMemOrder(call->args[0]);
                at->sizeBytes = 8u;
            }
            return at;
        }
        if (targetName == "std::type_info::name") {
            if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                auto rttiPtr = (mem->isArrow || mem->base->richType.isReference) ? lowerExpr(mem->base) : lowerLValueAddr(mem->base);
                if (mem->isArrow) {
                    rttiPtr = derefScalarOrPtrRef(std::move(rttiPtr));
                }
                auto eight = std::make_unique<HIRIntConst>();
                eight->type = TypeKind::Int64;
                eight->richType.base = BaseTypeKind::UInt64;
                eight->value = 8;

                auto slotAddr = std::make_unique<HIRBinaryExpr>();
                slotAddr->type = TypeKind::Int64;
                slotAddr->richType.base = BaseTypeKind::UInt64;
                slotAddr->op = BinaryOp::Add;
                slotAddr->lhs = std::move(rttiPtr);
                slotAddr->rhs = std::move(eight);

                auto namePtr = std::make_unique<HIRLoadMemExpr>();
                namePtr->type = TypeKind::Int64;
                namePtr->richType = call->richType;
                namePtr->address = std::move(slotAddr);
                namePtr->sizeBytes = 8;
                namePtr->isSigned = false;
                return namePtr;
            }
        }

        // Check for virtual method dispatch through pointer or reference.
        if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
            if (mem->isArrow
                || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr)) {
                const FunctionDecl* targetMethod = call->resolvedDecl;
                if (targetMethod == nullptr) {
                    for (const StructDecl* sd : tu_.structs) {
                        for (const FunctionDecl* m : sd->methods) {
                            if (m->qualifiedName == targetName) {
                                targetMethod = m;
                                break;
                            }
                        }
                        if (targetMethod != nullptr) {
                            break;
                        }
                    }
                }
                // [ISO/IEC 14882:2024 §11.7.3/15] Qualified member call suppresses virtual dispatch.
                if (targetMethod != nullptr && targetMethod->vtableSlot >= 0
                    && mem->memberName.find("::") == std::string::npos) {
                    auto basePtr = [&]() -> std::unique_ptr<HIRExpr> {
                        if (mem->resolvedDecl != nullptr) {
                            auto ac = std::make_unique<HIRCallExpr>();
                            ac->type = TypeKind::Int64;
                            ac->richType = mem->resolvedDecl->returnRichType;
                            ac->calleeSymbol = abi_.mangleItaniumSymbol(*mem->resolvedDecl);
                            const bool h = mem->base->richType.isReference
                                && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr;
                            ac->args.push_back(h ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
                            return ac;
                        }
                        auto bp = lowerExpr(mem->base);
                        return mem->isArrow ? derefScalarOrPtrRef(std::move(bp)) : std::move(bp);
                    };
                    auto vtableBase = std::make_unique<HIRLoadMemExpr>();
                    vtableBase->type = TypeKind::Int64;
                    vtableBase->richType.base = BaseTypeKind::UInt64;
                    vtableBase->address = basePtr();
                    vtableBase->sizeBytes = 8;
                    vtableBase->isSigned = false;

                    std::unique_ptr<HIRExpr> slotAddr = std::move(vtableBase);
                    if (targetMethod->vtableSlot > 0) {
                        auto off = std::make_unique<HIRIntConst>();
                        off->type = TypeKind::Int64;
                        off->richType.base = BaseTypeKind::UInt64;
                        off->value = static_cast<int64_t>(targetMethod->vtableSlot * 8);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType.base = BaseTypeKind::UInt64;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(slotAddr);
                        add->rhs = std::move(off);
                        slotAddr = std::move(add);
                    }

                    auto fnPtr = std::make_unique<HIRLoadMemExpr>();
                    fnPtr->type = TypeKind::Int64;
                    fnPtr->richType.base = BaseTypeKind::UInt64;
                    fnPtr->address = std::move(slotAddr);
                    fnPtr->sizeBytes = 8;
                    fnPtr->isSigned = false;

                    auto icall = std::make_unique<HIRCallIndirectExpr>();
                    icall->type = call->inferredType;
                    icall->richType = call->richType;
                    icall->calleeAddr = std::move(fnPtr);
                    const SysVParamABI retParamABI = abi_.classifySysVType(call->richType, &tu_);
                    SysVAggregateABI retAggABI;
                    retAggABI.isAggregate = retParamABI.isAggregate;
                    retAggABI.isMemory = retParamABI.isMemory;
                    retAggABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
                    retAggABI.sizeBytes = retParamABI.sizeBytes;
                    retAggABI.alignBytes = retParamABI.alignBytes;
                    retAggABI.eightbyteCount = retParamABI.eightbyteCount;
                    retAggABI.eightbytes[0] = retParamABI.eightbytes[0];
                    retAggABI.eightbytes[1] = retParamABI.eightbytes[1];
                    icall->callReturnABI = retAggABI;
                    icall->callHasSret = retAggABI.isAggregate && retAggABI.isMemory;
                    icall->callIsVariadic = targetMethod->isVariadic;

                    uint32_t aggRetSlot = 0;
                    bool hasAggRet = false;
                    if (retAggABI.isAggregate) {
                        if (icall->callHasSret && outerDest != nullptr) {
                            icall->args.push_back(std::move(outerDest));
                            icall->callArgABIs.push_back(SysVParamABI { });
                            directStructConsumed_ = true;
                        } else {
                            hasAggRet = true;
                            Type retObjT = call->richType;
                            retObjT.isReference = false;
                            aggRetSlot = declareLocal("__vcall_ret_" + std::to_string(func_.localTypes.size()), retObjT);
                            registerTempDestructorIfExtended(aggRetSlot, retObjT);
                            auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                            retAddr->type = TypeKind::Int64;
                            retAddr->richType.base = BaseTypeKind::UInt64;
                            retAddr->localIndex = aggRetSlot;
                            if (icall->callHasSret) {
                                icall->args.push_back(std::move(retAddr));
                                SysVParamABI ptrAbi;
                                icall->callArgABIs.push_back(ptrAbi);
                            } else {
                                icall->aggRetDest = std::move(retAddr);
                            }
                        }
                    }

                    icall->args.push_back(basePtr());
                    icall->callArgABIs.push_back(SysVParamABI { });
                    for (size_t ai = 0; ai < call->args.size(); ++ai) {
                        const Expr* arg = call->args[ai];
                        if (ai < targetMethod->params.size()) {
                            const Type& pT = targetMethod->params[ai].richType;
                            icall->args.push_back(lowerArgForParam(arg, pT));
                            SysVParamABI argABI = abi_.classifySysVType(pT, &tu_);
                            if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
                                argABI = SysVParamABI { };
                            }
                            icall->callArgABIs.push_back(argABI);
                        } else {
                            auto [promoted, promT] = lowerVariadicEllipsisArg(arg);
                            icall->args.push_back(std::move(promoted));
                            icall->callArgABIs.push_back(abi_.classifySysVType(promT, &tu_));
                        }
                    }
                    if (hasAggRet) {
                        auto seq = std::make_unique<HIRSeqExpr>();
                        seq->type = TypeKind::Int64;
                        seq->richType = call->richType;
                        auto retDecl = std::make_unique<HIRVarDeclStmt>();
                        retDecl->localIndex = aggRetSlot;
                        retDecl->type = TypeKind::Int64;
                        retDecl->richType = call->richType;
                        seq->stmts.push_back(std::move(retDecl));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(icall);
                        seq->stmts.push_back(std::move(es));
                        auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        outAddr->type = TypeKind::Int64;
                        outAddr->richType.base = BaseTypeKind::UInt64;
                        outAddr->localIndex = aggRetSlot;
                        seq->result = std::move(outAddr);
                        return seq;
                    }
                    return icall;
                }
            }
        }

        const FunctionDecl* calleeDecl = (call->resolvedDecl != nullptr)
            ? call->resolvedDecl
            : findFunctionDecl(tu_, targetName);

        if ((calleeDecl != nullptr && calleeDecl->isConstructor)
            || targetName.starts_with("__ctor_default:")
            || targetName.starts_with("__ctor_copy:")) {
            const bool isImplicitCopy = targetName.starts_with("__ctor_copy:") && !call->args.empty();
            if (outerDest != nullptr) {
                // [ISO/IEC 14882:2024 §11.9.3] Guaranteed copy elision constructs directly into outerDest.
                if (calleeDecl != nullptr) {
                    auto ccall = std::make_unique<HIRCallExpr>();
                    ccall->type = TypeKind::Void;
                    ccall->richType = Type::fromTypeKind(TypeKind::Void);
                    ccall->calleeSymbol = abi_.mangleItaniumSymbol(*calleeDecl);
                    ccall->args.push_back(std::move(outerDest));
                    ccall->callArgABIs.push_back(SysVParamABI { });
                    for (size_t i = 0; i < call->args.size(); ++i) {
                        appendCallArgWithABI(*ccall, call->args[i], calleeDecl, i);
                    }
                    directStructConsumed_ = true;
                    return ccall;
                }
                const StructDecl* cSd = findStructDecl(tu_, call->richType.structName);
                if (isImplicitCopy) {
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int32;
                    seq->richType = Type::fromTypeKind(TypeKind::Int32);
                    if (cSd != nullptr && abi_.isNonTrivialForCalls(cSd, &tu_)) {
                        const bool preferMove = !call->args[0]->isLValue || call->args[0]->richType.isRvalueRef;
                        emitStructCopyOrMove(cSd, std::move(outerDest), lowerStructAddr(call->args[0]), preferMove, seq->stmts);
                    } else {
                        emitCopyBytes(std::move(outerDest), lowerStructAddr(call->args[0]), sizeOfType(call->richType), seq->stmts);
                    }
                    auto dummy = std::make_unique<HIRIntConst>();
                    dummy->type = TypeKind::Int32;
                    dummy->richType = Type::fromTypeKind(TypeKind::Int32);
                    dummy->value = 0;
                    seq->result = std::move(dummy);
                    directStructConsumed_ = true;
                    return seq;
                }
                if (cSd != nullptr && call->args.empty()) {
                    // [ISO/IEC 14882:2024 §9.4.1] Value-initialize temporary struct directly into destination slot.
                    Type ptrT { };
                    ptrT.base = BaseTypeKind::UInt64;
                    const uint32_t dstPtrSlot = declareLocal("__dst_ctor_" + std::to_string(func_.localTypes.size()), ptrT);
                    auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                    ptrDecl->localIndex = dstPtrSlot;
                    ptrDecl->type = TypeKind::Int64;
                    ptrDecl->richType = ptrT;
                    ptrDecl->initializer = std::move(outerDest);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int32;
                    seq->richType = Type::fromTypeKind(TypeKind::Int32);
                    seq->stmts.push_back(std::move(ptrDecl));
                    auto makeDstPtr = [&]() {
                        auto r = std::make_unique<HIRLocalRef>();
                        r->type = TypeKind::Int64;
                        r->richType = ptrT;
                        r->localIndex = dstPtrSlot;
                        return r;
                    };
                    emitZeroBytes(makeDstPtr(), sizeOfType(call->richType), seq->stmts);
                    emitStructDefaultMemberInits(cSd, dstPtrSlot, 0u, { }, true, seq->stmts, true);
                    auto dummy = std::make_unique<HIRIntConst>();
                    dummy->type = TypeKind::Int32;
                    dummy->richType = Type::fromTypeKind(TypeKind::Int32);
                    dummy->value = 0;
                    seq->result = std::move(dummy);
                    directStructConsumed_ = true;
                    return seq;
                }
                auto dummy = std::make_unique<HIRIntConst>();
                dummy->type = TypeKind::Int32;
                dummy->richType = Type::fromTypeKind(TypeKind::Int32);
                dummy->value = 0;
                directStructConsumed_ = true;
                return dummy;
            }
            const uint32_t tmpSlot = declareLocal(
                "__tmp_ctor_" + std::to_string(func_.localTypes.size()),
                call->richType);
            registerTempDestructorIfExtended(tmpSlot, call->richType);
            auto decl = std::make_unique<HIRVarDeclStmt>();
            decl->localIndex = tmpSlot;
            decl->type = call->inferredType;
            decl->richType = call->richType;

            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = call->inferredType;
            seq->richType = call->richType;
            seq->stmts.push_back(std::move(decl));

            const StructDecl* cSd = findStructDecl(tu_, call->richType.structName);
            if (calleeDecl != nullptr) {
                auto ccall = std::make_unique<HIRCallExpr>();
                ccall->type = TypeKind::Void;
                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                ccall->calleeSymbol = abi_.mangleItaniumSymbol(*calleeDecl);
                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                selfAddr->type = TypeKind::Int64;
                selfAddr->richType.base = BaseTypeKind::UInt64;
                selfAddr->localIndex = tmpSlot;
                ccall->args.push_back(std::move(selfAddr));
                ccall->callArgABIs.push_back(SysVParamABI { });
                for (size_t i = 0; i < call->args.size(); ++i) {
                    appendCallArgWithABI(*ccall, call->args[i], calleeDecl, i);
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(ccall);
                seq->stmts.push_back(std::move(es));
            } else if (isImplicitCopy) {
                auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                dstAddr->type = TypeKind::Int64;
                dstAddr->richType.base = BaseTypeKind::UInt64;
                dstAddr->localIndex = tmpSlot;
                if (cSd != nullptr && abi_.isNonTrivialForCalls(cSd, &tu_)) {
                    const bool preferMove = !call->args[0]->isLValue || call->args[0]->richType.isRvalueRef;
                    emitStructCopyOrMove(cSd, std::move(dstAddr), lowerStructAddr(call->args[0]), preferMove, seq->stmts);
                } else {
                    emitCopyBytes(std::move(dstAddr), lowerStructAddr(call->args[0]), sizeOfType(call->richType), seq->stmts);
                }
            } else if (cSd != nullptr && call->args.empty()) {
                // [ISO/IEC 14882:2024 §9.4.1] Value-initialize temporary struct with no user default constructor.
                auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                dstAddr->type = TypeKind::Int64;
                dstAddr->richType.base = BaseTypeKind::UInt64;
                dstAddr->localIndex = tmpSlot;
                emitZeroBytes(std::move(dstAddr), sizeOfType(call->richType), seq->stmts);
                emitStructDefaultMemberInits(cSd, tmpSlot, 0u, { }, true, seq->stmts);
            }

            auto addr = std::make_unique<HIRAddrOfLocalExpr>();
            addr->type = TypeKind::Int64;
            addr->richType = call->richType;
            addr->localIndex = tmpSlot;
            seq->result = std::move(addr);
            return seq;
        }

        const Type& callRetT = (call->richType.base == BaseTypeKind::Auto
                                   && calleeDecl != nullptr
                                   && calleeDecl->returnRichType.base != BaseTypeKind::Auto)
            ? calleeDecl->returnRichType
            : call->richType;

        auto node = std::make_unique<HIRCallExpr>();
        node->type = callRetT.toTypeKind();
        node->richType = callRetT;
        if (call->resolvedDecl != nullptr) {
            node->calleeSymbol = abi_.mangleItaniumSymbol(*call->resolvedDecl);
        } else {
            const auto symIt = symbols_.find(targetName);
            node->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : targetName;
        }

        const SysVParamABI retParamABI = abi_.classifySysVType(callRetT, &tu_);
        SysVAggregateABI retAggABI;
        retAggABI.isAggregate = retParamABI.isAggregate;
        retAggABI.isMemory = retParamABI.isMemory;
        retAggABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
        retAggABI.sizeBytes = retParamABI.sizeBytes;
        retAggABI.alignBytes = retParamABI.alignBytes;
        retAggABI.eightbyteCount = retParamABI.eightbyteCount;
        retAggABI.eightbytes[0] = retParamABI.eightbytes[0];
        retAggABI.eightbytes[1] = retParamABI.eightbytes[1];
        node->callReturnABI = retAggABI;
        node->callHasSret = retAggABI.isAggregate && retAggABI.isMemory;
        node->callIsVariadic = (calleeDecl != nullptr && calleeDecl->isVariadic);

        std::unique_ptr<HIRSeqExpr> lamSeq;
        uint32_t aggRetSlot = 0;
        if (retAggABI.isAggregate) {
            if (node->callHasSret && outerDest != nullptr) {
                // [ISO/IEC 14882:2024 §11.9.3] Forward caller sret pointer directly without temp copy.
                node->args.push_back(std::move(outerDest));
                node->callArgABIs.push_back(SysVParamABI { });
                directStructConsumed_ = true;
            } else {
                Type retObjT = callRetT;
                retObjT.isReference = false;
                aggRetSlot = declareLocal("__call_ret_" + std::to_string(func_.localTypes.size()), retObjT);
                registerTempDestructorIfExtended(aggRetSlot, retObjT);
                lamSeq = std::make_unique<HIRSeqExpr>();
                lamSeq->type = TypeKind::Int64;
                lamSeq->richType = callRetT;
                auto retDecl = std::make_unique<HIRVarDeclStmt>();
                retDecl->localIndex = aggRetSlot;
                retDecl->type = TypeKind::Int64;
                retDecl->richType = retObjT;
                lamSeq->stmts.push_back(std::move(retDecl));

                auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                retAddr->type = TypeKind::Int64;
                retAddr->richType.base = BaseTypeKind::UInt64;
                retAddr->localIndex = aggRetSlot;
                if (node->callHasSret) {
                    node->args.push_back(std::move(retAddr));
                    node->callArgABIs.push_back(SysVParamABI { });
                } else {
                    node->aggRetDest = std::move(retAddr);
                }
            }
        }

        if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
            // [ISO/IEC 14882:2024 §11.4.9.1] Static member functions have no implicit this parameter.
            const bool isStaticMemberCall = calleeDecl != nullptr
                && (calleeDecl->isStatic || !calleeDecl->isMemberMethod);
            if (!isStaticMemberCall) {
                std::unique_ptr<HIRExpr> recPtr;
                Type recPtrT = mem->base->richType;
                recPtrT.isReference = false;
                if (!recPtrT.isPointer()) {
                    ++recPtrT.pointerDepth;
                }
                if (mem->resolvedDecl != nullptr) {
                    auto ac = std::make_unique<HIRCallExpr>();
                    ac->type = TypeKind::Int64;
                    ac->richType = mem->resolvedDecl->returnRichType;
                    ac->calleeSymbol = abi_.mangleItaniumSymbol(*mem->resolvedDecl);
                    const bool h = mem->base->richType.isReference
                        && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr;
                    ac->args.push_back(h ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
                    recPtrT = mem->resolvedDecl->returnRichType;
                    recPtr = std::move(ac);
                } else {
                    const bool baseHoldsAddr = mem->isArrow
                        || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr);
                    if (baseHoldsAddr) {
                        recPtr = lowerExpr(mem->base);
                        if (mem->isArrow) {
                            recPtr = derefScalarOrPtrRef(std::move(recPtr));
                        }
                    } else if (mem->base->isLValue) {
                        recPtr = lowerLValueAddr(mem->base);
                    } else if (mem->base->richType.base == BaseTypeKind::Struct && !mem->base->richType.isPointer()) {
                        // [ISO/IEC 14882:2024 §7.3.5] Struct prvalue already lowers to its materialized storage address.
                        recPtr = lowerExpr(mem->base);
                    } else {
                        Type tmpT = mem->base->richType;
                        tmpT.isReference = false;
                        const uint32_t tmpSlot = declareLocal(
                            "__mem_tmp_" + std::to_string(func_.localTypes.size()),
                            tmpT);
                        auto decl = std::make_unique<HIRVarDeclStmt>();
                        decl->localIndex = tmpSlot;
                        decl->type = tmpT.toTypeKind();
                        decl->richType = tmpT;
                        decl->initializer = lowerExpr(mem->base);
                        lamSeq = std::make_unique<HIRSeqExpr>();
                        lamSeq->type = call->inferredType;
                        lamSeq->richType = call->richType;
                        lamSeq->stmts.push_back(std::move(decl));
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType = recPtrT;
                        selfAddr->localIndex = tmpSlot;
                        recPtr = std::move(selfAddr);
                    }
                }
                if (call->resolvedDecl != nullptr && !call->resolvedDecl->ownerStruct.empty()) {
                    Type ownerPtrT { };
                    ownerPtrT.base = BaseTypeKind::Struct;
                    ownerPtrT.structName = call->resolvedDecl->ownerStruct;
                    ownerPtrT.pointerDepth = 1;
                    recPtr = adjustStructPtrConversion(std::move(recPtr), recPtrT, ownerPtrT, false);
                }
                node->args.push_back(std::move(recPtr));
                node->callArgABIs.push_back(SysVParamABI { });
            }
        } else if (const auto* lamCallee = dynamic_cast<const LambdaExpr*>(call->calleeExpr)) {
            const uint32_t lamSlot = declareLocal(
                "__lambda_call_" + std::to_string(func_.localTypes.size()),
                lamCallee->richType);
            auto decl = std::make_unique<HIRVarDeclStmt>();
            decl->localIndex = lamSlot;
            decl->type = lamCallee->inferredType;
            decl->richType = lamCallee->richType;
            lamSeq = std::make_unique<HIRSeqExpr>();
            lamSeq->type = call->inferredType;
            lamSeq->richType = call->richType;
            lamSeq->stmts.push_back(std::move(decl));
            emitLambdaCaptures(lamCallee, lamSlot, lamSeq->stmts);
            auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
            selfAddr->type = TypeKind::Int64;
            selfAddr->richType.base = BaseTypeKind::UInt64;
            selfAddr->localIndex = lamSlot;
            node->args.push_back(std::move(selfAddr));
            node->callArgABIs.push_back(SysVParamABI { });
        } else if (const auto* refCallee = dynamic_cast<const DeclRefExpr*>(call->calleeExpr)) {
            if (calleeDecl != nullptr && calleeDecl->isMemberMethod) {
                node->args.push_back(lowerLValueAddr(refCallee));
                node->callArgABIs.push_back(SysVParamABI { });
            }
        } else if (call->calleeExpr != nullptr && calleeDecl != nullptr && calleeDecl->isMemberMethod) {
            if (call->calleeExpr->isLValue) {
                node->args.push_back(lowerLValueAddr(call->calleeExpr));
                node->callArgABIs.push_back(SysVParamABI { });
            } else {
                Type tmpT = call->calleeExpr->richType;
                tmpT.isReference = false;
                const uint32_t tmpSlot = declareLocal(
                    "__functor_tmp_" + std::to_string(func_.localTypes.size()),
                    tmpT);
                auto decl = std::make_unique<HIRVarDeclStmt>();
                decl->localIndex = tmpSlot;
                decl->type = tmpT.toTypeKind();
                decl->richType = tmpT;
                decl->initializer = lowerExpr(call->calleeExpr);
                lamSeq = std::make_unique<HIRSeqExpr>();
                lamSeq->type = call->inferredType;
                lamSeq->richType = call->richType;
                lamSeq->stmts.push_back(std::move(decl));
                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                selfAddr->type = TypeKind::Int64;
                selfAddr->richType.base = BaseTypeKind::UInt64;
                selfAddr->localIndex = tmpSlot;
                node->args.push_back(std::move(selfAddr));
                node->callArgABIs.push_back(SysVParamABI { });
            }
        }

        const size_t paramOffset = (calleeDecl != nullptr && !calleeDecl->params.empty()
                                       && calleeDecl->params[0].isExplicitObject)
            ? 1u
            : 0u;
        for (size_t i = 0; i < call->args.size(); ++i) {
            const Expr* arg = call->args[i];
            const size_t paramIdx = i + paramOffset;
            if (calleeDecl != nullptr && paramIdx < calleeDecl->params.size()) {
                const Type& pT = calleeDecl->params[paramIdx].richType;
                node->args.push_back(lowerArgForParam(arg, pT));
                SysVParamABI argABI = abi_.classifySysVType(pT, &tu_);
                if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
                    argABI = SysVParamABI { };
                }
                node->callArgABIs.push_back(argABI);
            } else {
                auto [promoted, promT] = lowerVariadicEllipsisArg(arg);
                node->args.push_back(std::move(promoted));
                node->callArgABIs.push_back(abi_.classifySysVType(promT, &tu_));
            }
        }
        if (lamSeq != nullptr) {
            if (retAggABI.isAggregate) {
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(node);
                lamSeq->stmts.push_back(std::move(es));
                auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                outAddr->type = TypeKind::Int64;
                outAddr->richType.base = BaseTypeKind::UInt64;
                outAddr->localIndex = aggRetSlot;
                lamSeq->result = std::move(outAddr);
            } else {
                lamSeq->result = std::move(node);
            }
            return lamSeq;
        }
        return node;
    }
    if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(expr)) {
        if (ca->operand != nullptr && ca->richType.base != BaseTypeKind::Void) {
            return lowerExpr(ca->operand);
        }
        auto z = std::make_unique<HIRIntConst>();
        z->type = ca->richType.toTypeKind();
        z->richType = ca->richType;
        z->value = 0;
        return z;
    }
    if (const auto* cy = dynamic_cast<const CoYieldExpr*>(expr)) {
        if (cy->value != nullptr && cy->richType.base != BaseTypeKind::Void) {
            return lowerExpr(cy->value);
        }
        auto z = std::make_unique<HIRIntConst>();
        z->type = cy->richType.toTypeKind();
        z->richType = cy->richType;
        z->value = 0;
        return z;
    }
    return nullptr;
}

} // namespace compiler::hir_detail
