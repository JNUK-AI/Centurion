/**
 * @file HIRClassNSDMI.cpp
 * @brief Default member initialiser (NSDMI) and aggregate initialisation lowering.
 */
#include "HIRClassABIInternal.hpp"
#include <array>
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

bool isTrivialZeroInitExpr(const compiler::parse::Expr* root)
{
    const compiler::parse::Expr* cur = root;
    while (cur != nullptr) {
        const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(cur);
        if (il != nullptr) {
            if (il->elements.empty()) {
                return true;
            }
            if (il->elements.size() == 1u) {
                cur = il->elements[0];
                continue;
            }
            return false;
        }
        if (dynamic_cast<const compiler::parse::NullLiteralExpr*>(cur) != nullptr) {
            return true;
        }
        const auto* bl = dynamic_cast<const compiler::parse::BoolLiteralExpr*>(cur);
        if (bl != nullptr) {
            return !bl->value;
        }
        const auto* iv = dynamic_cast<const compiler::parse::IntLiteralExpr*>(cur);
        return (iv != nullptr) && (iv->value == 0);
    }
    return true;
}

const compiler::parse::FunctionDecl* findDefaultCtorDecl(const compiler::parse::StructDecl* mSd)
{
    for (const compiler::parse::FunctionDecl* method : mSd->methods) {
        if ((method != nullptr) && method->isConstructor && (!method->isDeleted) && method->params.empty()) {
            return method;
        }
    }
    return nullptr;
}

bool canCallDefaultCtor(const compiler::parse::StructDecl* mSd,
    const std::unordered_map<std::string, std::string>& symbols, std::string& outSym)
{
    const decltype((symbols).end()) ctorIt = symbols.find(mSd->qualifiedName + "::__ctor#0");
    if (ctorIt == symbols.end()) {
        return false;
    }
    const compiler::parse::FunctionDecl* defaultCtor = findDefaultCtorDecl(mSd);
    if ((defaultCtor != nullptr)
        && (defaultCtor->isDeleted || (mSd->isTemplateInstantiation && (!defaultCtor->isAnalyzed)))) {
        return false;
    }
    outSym = ctorIt->second;
    return true;
}

bool isPlainStructValueField(const compiler::parse::StructField& field)
{
    return (field.type.base == compiler::parse::BaseTypeKind::Struct) && (!field.type.isPointer())
        && (!field.type.isReference) && (!field.type.isArray());
}

struct NsdmiTarget {
    const compiler::parse::StructDecl* ownerSd { nullptr };
    uint32_t baseSlot { 0u };
    uint64_t fieldOff { 0u };
    bool alreadyZeroed { false };
    bool baseIsPtr { false };
    const std::unordered_map<std::string, std::string>* symbols { nullptr };
};

std::unique_ptr<HIRExpr> buildNsdmiFieldPtr(LoweringState& state, const NsdmiTarget& target)
{
    if (target.baseIsPtr) {
        return state.adjustPtrStatic(
            makeLocalSlotRef(target.baseSlot, makeClassU64Type()), static_cast<int64_t>(target.fieldOff), false);
    }
    return state.makeElemPtr(target.baseSlot, target.fieldOff);
}

void emitMemberDefaultCtorCall(LoweringState& state, const std::string& ctorSym, const NsdmiTarget& target,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    outStmts.push_back(makeClassExprStmt(makeVoidCall(ctorSym, buildNsdmiFieldPtr(state, target))));
}

void emitStructNsdmiWithEmptyInit(LoweringState& state, const compiler::parse::StructField& field,
    const compiler::parse::StructDecl* mSd, const NsdmiTarget& target, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (!target.alreadyZeroed) {
        state.emitZeroBytes(buildNsdmiFieldPtr(state, target), state.sizeOfType(field.type), outStmts);
    }
    if ((mSd == nullptr) || (mSd == target.ownerSd)) {
        return;
    }
    std::string ctorSym;
    if (canCallDefaultCtor(mSd, *target.symbols, ctorSym)) {
        emitMemberDefaultCtorCall(state, ctorSym, target, outStmts);
    } else {
        state.emitStructDefaultMemberInits(mSd, target.baseSlot, target.fieldOff, {}, true, outStmts, target.baseIsPtr);
    }
}

void appendStructArrayInitLoop(uint32_t idxSlot, uint32_t elemPtrSlot, uint64_t arrLen, uint64_t elemSz,
    std::vector<std::unique_ptr<HIRStmt>>& elemStmts)
{
    const compiler::parse::Type u64T = makeClassU64Type();
    auto ws                          = std::make_unique<HIRWhileStmt>();
    auto cond                        = std::make_unique<HIRBinaryExpr>();
    cond->type                       = compiler::parse::TypeKind::Bool;
    cond->richType                   = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
    cond->op                         = compiler::parse::BinaryOp::Lt;
    cond->lhs                        = makeLocalSlotRef(idxSlot, u64T);
    cond->rhs                        = makeClassTypedIntConst(static_cast<int64_t>(arrLen), u64T);
    ws->condition                    = std::move(cond);
    for (std::unique_ptr<HIRStmt>& st : elemStmts) {
        ws->body.push_back(std::move(st));
    }
    auto nextPtr        = std::make_unique<HIRAssignExpr>();
    nextPtr->type       = compiler::parse::TypeKind::Int64;
    nextPtr->richType   = u64T;
    nextPtr->localIndex = elemPtrSlot;
    nextPtr->value      = makeBinaryI64(compiler::parse::BinaryOp::Add, makeLocalSlotRef(elemPtrSlot, u64T),
             makeClassTypedIntConst(static_cast<int64_t>(elemSz), u64T), u64T);
    ws->body.push_back(makeClassExprStmt(std::move(nextPtr)));
    auto nextIdx        = std::make_unique<HIRAssignExpr>();
    nextIdx->type       = compiler::parse::TypeKind::Int64;
    nextIdx->richType   = u64T;
    nextIdx->localIndex = idxSlot;
    nextIdx->value      = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(idxSlot, u64T), makeClassTypedIntConst(1, u64T), u64T);
    ws->body.push_back(makeClassExprStmt(std::move(nextIdx)));
    elemStmts.clear();
    elemStmts.push_back(std::move(ws));
}

void emitStructArrayDefaultElements(LoweringState& state, const compiler::parse::TranslationUnit& tu,
    const compiler::parse::StructField& field, const NsdmiTarget& target,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (!field.type.isArray() || (field.type.arrayLength == 0u) || !isStructNonPtrField(field)) {
        return;
    }
    const compiler::parse::StructDecl* mSd = findStructDecl(tu, field.type.structName);
    if ((mSd == nullptr) || (mSd == target.ownerSd)) {
        return;
    }
    const compiler::parse::Type u64T = makeClassU64Type();
    const std::string tag            = std::to_string(target.baseSlot) + "_" + std::to_string(target.fieldOff);
    const uint32_t elemPtrSlot       = state.declareLocal("__nsdmi_eptr_" + tag, u64T);
    std::vector<std::unique_ptr<HIRStmt>> elemStmts;
    std::string ctorSym;
    if (canCallDefaultCtor(mSd, *target.symbols, ctorSym)) {
        elemStmts.push_back(makeClassExprStmt(makeVoidCall(ctorSym, makeLocalSlotRef(elemPtrSlot, u64T))));
    } else {
        state.emitStructDefaultMemberInits(mSd, elemPtrSlot, 0u, {}, target.alreadyZeroed, elemStmts, true);
    }
    if (elemStmts.empty()) {
        return;
    }
    const uint32_t idxSlot = state.declareLocal("__nsdmi_aidx_" + tag, u64T);
    outStmts.push_back(makePtrSlotDecl(idxSlot, makeClassTypedIntConst(0, u64T)));
    outStmts.push_back(makePtrSlotDecl(elemPtrSlot, buildNsdmiFieldPtr(state, target)));
    appendStructArrayInitLoop(
        idxSlot, elemPtrSlot, field.type.arrayLength, std::max<uint64_t>(1u, mSd->sizeBytes), elemStmts);
    outStmts.push_back(std::move(elemStmts.front()));
}

void emitOmittedStructFieldInit(LoweringState& state, const compiler::parse::TranslationUnit& tu,
    const compiler::parse::StructField& field, const NsdmiTarget& target,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (field.type.isArray() && !field.type.isReference) {
        emitStructArrayDefaultElements(state, tu, field, target, outStmts);
        return;
    }
    if (!isPlainStructValueField(field)) {
        return;
    }
    const compiler::parse::StructDecl* mSd = findStructDecl(tu, field.type.structName);
    if ((mSd == nullptr) || (mSd == target.ownerSd)) {
        return;
    }
    std::string ctorSym;
    if (canCallDefaultCtor(mSd, *target.symbols, ctorSym)) {
        emitMemberDefaultCtorCall(state, ctorSym, target, outStmts);
    } else {
        state.emitStructDefaultMemberInits(
            mSd, target.baseSlot, target.fieldOff, {}, target.alreadyZeroed, outStmts, target.baseIsPtr);
    }
}

void emitScalarOrRefNsdmi(LoweringState& state, const compiler::parse::StructField& field, const NsdmiTarget& target,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const compiler::parse::Expr* initExpr = field.defaultInit;
    bool zeroInit                         = false;
    const auto* il                        = dynamic_cast<const compiler::parse::InitListExpr*>(initExpr);
    if (il != nullptr) {
        if (il->elements.empty()) {
            zeroInit = true;
        } else if (il->elements.size() == 1u) {
            initExpr = il->elements[0];
        } else {
            return;
        }
    }
    std::unique_ptr<HIRExpr> valExpr;
    if (zeroInit) {
        valExpr = state.wrapImplicitCast(makeClassTypedIntConst(0, makeClassI64Type()), field.type);
    } else if (field.type.isReference && (dynamic_cast<const compiler::parse::CallExpr*>(initExpr) == nullptr)) {
        valExpr
            = state.adjustStructPtrConversion(state.lowerLValueAddr(initExpr), initExpr->richType, field.type, false);
    } else {
        valExpr = state.wrapImplicitCast(state.lowerExpr(initExpr), field.type);
    }
    if (field.isBitfield) {
        std::unique_ptr<HIRExpr> bfExpr = state.emitStoreBitfield(buildNsdmiFieldPtr(state, target),
            std::max<uint64_t>(1u, state.sizeOfType(field.type)), field.bitOffset, field.bitfieldWidthBits, field.type,
            std::move(valExpr));
        outStmts.push_back(makeClassExprStmt(std::move(bfExpr)));
        return;
    }
    auto store       = std::make_unique<HIRStoreMemExpr>();
    store->type      = field.type.toTypeKind();
    store->richType  = field.type;
    store->address   = buildNsdmiFieldPtr(state, target);
    store->value     = std::move(valExpr);
    store->sizeBytes = clampScalarStoreBytes(field.type.scalarSizeBytes());
    outStmts.push_back(makeClassExprStmt(std::move(store)));
}

compiler::parse::Type peelAggArrayElemType(
    const compiler::parse::TranslationUnit& tu, const compiler::parse::Type& arrT);

void emitScalarArrayListNsdmi(LoweringState& state, const compiler::parse::TranslationUnit& tu,
    const compiler::parse::StructField& field, const NsdmiTarget& target,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(field.defaultInit);
    if (il == nullptr) {
        return;
    }
    const compiler::parse::Type elemT = peelAggArrayElemType(tu, field.type);
    const uint64_t elemSz             = std::max<uint64_t>(1u, elemT.scalarSizeBytes());
    if (!target.alreadyZeroed && (il->elements.size() < field.type.arrayLength)) {
        state.emitZeroBytes(buildNsdmiFieldPtr(state, target), state.sizeOfType(field.type), outStmts);
    }
    for (size_t ei = 0u; (ei < il->elements.size()) && (ei < field.type.arrayLength); ++ei) {
        if ((il->elements[ei] == nullptr) || (target.alreadyZeroed && isTrivialZeroInitExpr(il->elements[ei]))) {
            continue;
        }
        NsdmiTarget elemTarget = target;
        elemTarget.fieldOff    = target.fieldOff + (ei * elemSz);
        auto st                = std::make_unique<HIRStoreMemExpr>();
        st->type               = elemT.toTypeKind();
        st->richType           = elemT;
        st->address            = buildNsdmiFieldPtr(state, elemTarget);
        st->value              = state.wrapImplicitCast(state.lowerExpr(il->elements[ei]), elemT);
        st->sizeBytes          = clampScalarStoreBytes(elemSz);
        outStmts.push_back(makeClassExprStmt(std::move(st)));
    }
}

void emitArrayEmptyNsdmi(LoweringState& state, const compiler::parse::TranslationUnit& tu,
    const compiler::parse::StructField& field, const NsdmiTarget& target,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(field.defaultInit);
    if ((il != nullptr) && !il->elements.empty() && !isStructNonPtrField(field)) {
        emitScalarArrayListNsdmi(state, tu, field, target, outStmts);
        return;
    }
    const bool zeroNow = (il != nullptr) && il->elements.empty() && (!target.alreadyZeroed);
    if (zeroNow) {
        state.emitZeroBytes(buildNsdmiFieldPtr(state, target), state.sizeOfType(field.type), outStmts);
    }
    NsdmiTarget elemTarget   = target;
    elemTarget.alreadyZeroed = target.alreadyZeroed || zeroNow;
    emitStructArrayDefaultElements(state, tu, field, elemTarget, outStmts);
}

void emitStructNsdmiValue(LoweringState& state, const compiler::parse::StructDecl* mSd,
    const compiler::parse::Expr* initVal, const NsdmiTarget& target, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const bool preferMove = (!initVal->isLValue) || initVal->richType.isRvalueRef;
    state.emitStructCopyOrMove(
        mSd, buildNsdmiFieldPtr(state, target), state.lowerStructAddr(initVal), preferMove, outStmts);
}

bool isStructPrvalueCall(const compiler::parse::Expr* initVal)
{
    return (!initVal->isLValue) && (!initVal->richType.isReference)
        && (dynamic_cast<const compiler::parse::CallExpr*>(initVal) != nullptr);
}

struct NsdmiDispatchCtx {
    LoweringState* state { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
    const ABIInfo* abi { nullptr };
    const std::unordered_map<std::string, std::string>* symbols { nullptr };
    uint32_t baseSlot { 0u };
    uint64_t baseOffset { 0u };
    bool alreadyZeroed { false };
    bool baseIsPtr { false };
    std::unique_ptr<HIRExpr>* directDest { nullptr };
    bool* directConsumed { nullptr };
    std::vector<std::unique_ptr<HIRStmt>>* outStmts { nullptr };
};

void emitDirectOrMoveNsdmi(NsdmiDispatchCtx& dCtx, const compiler::parse::StructDecl* mSd,
    const compiler::parse::Expr* initVal, const NsdmiTarget& target)
{
    std::unique_ptr<HIRExpr> savedDest = std::move(*dCtx.directDest);
    const bool savedConsumed           = *dCtx.directConsumed;
    *dCtx.directDest                   = buildNsdmiFieldPtr(*dCtx.state, target);
    *dCtx.directConsumed               = false;
    std::unique_ptr<HIRExpr> lowered   = dCtx.state->lowerExpr(initVal);
    const bool consumed                = *dCtx.directConsumed;
    *dCtx.directDest                   = std::move(savedDest);
    *dCtx.directConsumed               = savedConsumed;
    if (consumed) {
        dCtx.outStmts->push_back(makeClassExprStmt(std::move(lowered)));
    } else {
        dCtx.state->emitStructCopyOrMove(
            mSd, buildNsdmiFieldPtr(*dCtx.state, target), std::move(lowered), true, *dCtx.outStmts);
    }
}

bool isZeroArgDefaultStructInit(const compiler::parse::Expr* expr)
{
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    return (call != nullptr) && call->args.empty()
        && (((call->resolvedDecl != nullptr) && call->resolvedDecl->isConstructor)
            || (call->callee == "__functional_cast"));
}

void emitStructNsdmiField(NsdmiDispatchCtx& dCtx, const compiler::parse::StructField& field, const NsdmiTarget& target)
{
    const compiler::parse::StructDecl* mSd = findStructDecl(*dCtx.tu, field.type.structName);
    const auto* il                         = dynamic_cast<const compiler::parse::InitListExpr*>(field.defaultInit);
    const compiler::parse::Expr* initVal
        = ((il != nullptr) && (il->elements.size() == 1u)) ? il->elements[0] : field.defaultInit;
    if (((il != nullptr) && il->elements.empty()) || isZeroArgDefaultStructInit(initVal)) {
        emitStructNsdmiWithEmptyInit(*dCtx.state, field, mSd, target, *dCtx.outStmts);
        return;
    }
    if ((initVal->richType.base != compiler::parse::BaseTypeKind::Struct) || initVal->richType.isPointer()) {
        return;
    }
    if ((mSd == nullptr) || (!dCtx.abi->isNonTrivialForCalls(mSd, dCtx.tu))) {
        dCtx.state->emitCopyBytes(buildNsdmiFieldPtr(*dCtx.state, target), dCtx.state->lowerStructAddr(initVal),
            dCtx.state->sizeOfType(field.type), *dCtx.outStmts);
        return;
    }
    if (!isStructPrvalueCall(initVal)) {
        emitStructNsdmiValue(*dCtx.state, mSd, initVal, target, *dCtx.outStmts);
        return;
    }
    emitDirectOrMoveNsdmi(dCtx, mSd, initVal, target);
}

void emitOneDefaultMemberInit(
    NsdmiDispatchCtx& dCtx, const compiler::parse::StructDecl* sd, const compiler::parse::StructField& field)
{
    NsdmiTarget target {};
    target.ownerSd       = sd;
    target.baseSlot      = dCtx.baseSlot;
    target.fieldOff      = dCtx.baseOffset + field.offsetBytes;
    target.alreadyZeroed = dCtx.alreadyZeroed;
    target.baseIsPtr     = dCtx.baseIsPtr;
    target.symbols       = dCtx.symbols;
    if (field.defaultInit == nullptr) {
        emitOmittedStructFieldInit(*dCtx.state, *dCtx.tu, field, target, *dCtx.outStmts);
        return;
    }
    const bool isStructField = isStructNonPtrField(field);
    if ((!isStructField) && dCtx.alreadyZeroed && isTrivialZeroInitExpr(field.defaultInit)) {
        return;
    }
    if (field.type.isArray() && !field.type.isReference) {
        emitArrayEmptyNsdmi(*dCtx.state, *dCtx.tu, field, target, *dCtx.outStmts);
        return;
    }
    if (!isStructField) {
        emitScalarOrRefNsdmi(*dCtx.state, field, target, *dCtx.outStmts);
        return;
    }
    emitStructNsdmiField(dCtx, field, target);
}

bool isSameOrDerivedStructType(const compiler::parse::TranslationUnit& tu, const compiler::parse::Type& exprTy,
    const compiler::parse::StructDecl* targetSd)
{
    if ((targetSd == nullptr) || (exprTy.base != compiler::parse::BaseTypeKind::Struct) || exprTy.isPointer()) {
        return false;
    }
    if (exprTy.structName == targetSd->qualifiedName) {
        return true;
    }
    const compiler::parse::StructDecl* exprSd = findStructDecl(tu, exprTy.structName);
    if (exprSd == nullptr) {
        return false;
    }
    for (const compiler::parse::BaseSubobjectInfo& sub : exprSd->baseSubobjects) {
        if (sub.baseQualifiedName == targetSd->qualifiedName) {
            return true;
        }
    }
    return false;
}

compiler::parse::Type peelAggArrayElemType(
    const compiler::parse::TranslationUnit& tu, const compiler::parse::Type& arrT)
{
    compiler::parse::Type elemT = arrT;
    if (arrT.canonicalType.isValid() && (tu.typeSystem != nullptr)
        && (tu.typeSystem->kindOf(arrT.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
        const compiler::parse::QualType elemQt = tu.typeSystem->nodeOf(arrT.canonicalType.id).elementType;
        if (elemQt.isValid() && (tu.typeSystem->kindOf(elemQt) == compiler::parse::TypeNodeKind::Array)) {
            elemT.arrayLength      = tu.typeSystem->nodeOf(elemQt.id).arrayLength;
            elemT.arrayLengthParam = tu.typeSystem->nodeOf(elemQt.id).arrayLengthParam;
            elemT.canonicalType    = elemQt;
            return elemT;
        }
    }
    elemT.arrayLength      = 0u;
    elemT.isUnboundedArray = false;
    elemT.arrayLengthParam.clear();
    elemT.arrayLengthExpr = nullptr;
    elemT.canonicalType   = compiler::parse::QualType {};
    return elemT;
}

struct AggCtx {
    LoweringState* state { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
    const ABIInfo* abi { nullptr };
    uint32_t dstPtrSlot { 0u };
    std::vector<std::unique_ptr<HIRStmt>>* outStmts { nullptr };
    size_t* localCount { nullptr };
};

void emitCtorSingleArgCall(AggCtx& ctx, const compiler::parse::FunctionDecl* ctor, std::unique_ptr<HIRExpr> dstAddr,
    compiler::parse::Expr* arg)
{
    std::unique_ptr<HIRCallExpr> call
        = makeVoidCall(ctx.abi->mangleCtorSymbol(*ctor, CtorDtorVariant::Complete), std::move(dstAddr));
    if (!ctor->params.empty()) {
        const compiler::parse::Type& paramT = ctor->params[0].richType;
        call->args.push_back(ctx.state->lowerArgForParam(arg, paramT));
        call->callArgABIs.push_back(ctx.abi->classifySysVType(paramT, ctx.tu));
    } else {
        call->args.push_back(ctx.state->lowerExpr(arg));
        call->callArgABIs.push_back(SysVParamABI {});
    }
    ctx.outStmts->push_back(makeClassExprStmt(std::move(call)));
}

void emitAggScalarStore(
    AggCtx& ctx, const compiler::parse::Type& targetT, std::unique_ptr<HIRExpr> addr, compiler::parse::Expr* val)
{
    auto st       = std::make_unique<HIRStoreMemExpr>();
    st->type      = targetT.toTypeKind();
    st->richType  = targetT;
    st->address   = std::move(addr);
    st->value     = ctx.state->wrapImplicitCast(ctx.state->lowerExpr(val), targetT);
    st->sizeBytes = clampScalarStoreBytes(targetT.scalarSizeBytes());
    ctx.outStmts->push_back(makeClassExprStmt(std::move(st)));
}

void emitAggArrayField(AggCtx& ctx, const compiler::parse::StructField& field, const compiler::parse::Expr* arg)
{
    const compiler::parse::Type elemT = peelAggArrayElemType(*ctx.tu, field.type);
    const uint64_t elemSz             = std::max<uint64_t>(1u, ctx.state->sizeOfType(elemT));
    const auto* strLit                = dynamic_cast<const compiler::parse::StringLiteralExpr*>(arg);
    if (strLit != nullptr) {
        const uint64_t copyLen
            = std::min<uint64_t>(field.type.arrayLength, static_cast<uint64_t>(strLit->value.size()) + 1u);
        std::unique_ptr<HIRExpr> addr = ctx.state->adjustPtrStatic(
            makeLocalSlotRef(ctx.dstPtrSlot, makeClassU64Type()), static_cast<int64_t>(field.offsetBytes), false);
        ctx.state->emitCopyBytes(std::move(addr), ctx.state->lowerExpr(strLit), copyLen, *ctx.outStmts);
        return;
    }
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(arg);
    if (il == nullptr) {
        return;
    }
    for (size_t ei = 0u; (ei < il->elements.size()) && (ei < field.type.arrayLength); ++ei) {
        std::unique_ptr<HIRExpr> elemAddr
            = ctx.state->adjustPtrStatic(makeLocalSlotRef(ctx.dstPtrSlot, makeClassU64Type()),
                static_cast<int64_t>(field.offsetBytes + (ei * elemSz)), false);
        if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && (!elemT.isPointer()) && (!elemT.isReference)) {
            ctx.state->emitCopyBytes(
                std::move(elemAddr), ctx.state->lowerStructAddr(il->elements[ei]), elemSz, *ctx.outStmts);
        } else {
            emitAggScalarStore(ctx, elemT, std::move(elemAddr), il->elements[ei]);
        }
    }
}

void emitAggRefField(AggCtx& ctx, const compiler::parse::StructField& field, compiler::parse::Expr* arg)
{
    std::unique_ptr<HIRExpr> refAddr;
    std::unique_ptr<HIRExpr> lval = ctx.state->lowerLValueAddr(arg);
    if (lval != nullptr) {
        refAddr = ctx.state->adjustStructPtrConversion(std::move(lval), arg->richType, field.type, false);
    } else {
        // [ISO/IEC 14882:2024 §6.7.7] Materialize a temporary object for prvalue bound to reference member.
        compiler::parse::Type valT = field.type;
        valT.isReference           = false;
        valT.isRvalueRef           = false;
        const uint32_t tmpSlot     = ctx.state->declareLocal("__agg_reftmp_" + std::to_string(*ctx.localCount), valT);
        auto tmpDecl               = std::make_unique<HIRVarDeclStmt>();
        tmpDecl->type              = valT.toTypeKind();
        tmpDecl->richType          = valT;
        tmpDecl->localIndex        = tmpSlot;
        if ((valT.base == compiler::parse::BaseTypeKind::Struct) && (!valT.isPointer()) && (!valT.isArray())) {
            ctx.outStmts->push_back(std::move(tmpDecl));
            ctx.state->emitCopyBytes(makeAddrOfSlot(tmpSlot), ctx.state->lowerStructAddr(arg),
                std::max<uint64_t>(1u, ctx.state->sizeOfType(valT)), *ctx.outStmts);
        } else {
            tmpDecl->initializer = ctx.state->wrapImplicitCast(ctx.state->lowerExpr(arg), valT);
            ctx.outStmts->push_back(std::move(tmpDecl));
        }
        refAddr = makeAddrOfSlot(tmpSlot);
    }
    auto st      = std::make_unique<HIRStoreMemExpr>();
    st->type     = compiler::parse::TypeKind::Int64;
    st->richType = field.type;
    st->address  = ctx.state->adjustPtrStatic(
        makeLocalSlotRef(ctx.dstPtrSlot, makeClassU64Type()), static_cast<int64_t>(field.offsetBytes), false);
    st->value     = std::move(refAddr);
    st->sizeBytes = 8u;
    ctx.outStmts->push_back(makeClassExprStmt(std::move(st)));
}

void emitAggCopyOrMoveTarget(AggCtx& ctx, const compiler::parse::StructDecl* targetSd, uint64_t targetSize,
    std::unique_ptr<HIRExpr> dstAddr, compiler::parse::Expr* arg)
{
    std::unique_ptr<HIRExpr> srcAddr = ctx.state->lowerStructAddr(arg);
    if ((srcAddr == nullptr) || (dynamic_cast<const HIRIntConst*>(srcAddr.get()) != nullptr)) {
        return;
    }
    if ((targetSd != nullptr) && ctx.abi->isNonTrivialForCalls(targetSd, ctx.tu)) {
        const bool preferMove = (!arg->isLValue) || arg->richType.isRvalueRef;
        ctx.state->emitStructCopyOrMove(targetSd, std::move(dstAddr), std::move(srcAddr), preferMove, *ctx.outStmts);
    } else {
        ctx.state->emitCopyBytes(std::move(dstAddr), std::move(srcAddr), targetSize, *ctx.outStmts);
    }
}

void emitAggBaseInit(AggCtx& ctx, const compiler::parse::StructDecl* bSd, uint64_t baseOff, compiler::parse::Expr* arg)
{
    std::unique_ptr<HIRExpr> baseAddr = ctx.state->adjustPtrStatic(
        makeLocalSlotRef(ctx.dstPtrSlot, makeClassU64Type()), static_cast<int64_t>(baseOff), false);
    if (isSameOrDerivedStructType(*ctx.tu, arg->richType, bSd)) {
        emitAggCopyOrMoveTarget(ctx, bSd, std::max<uint64_t>(1u, bSd->sizeBytes), std::move(baseAddr), arg);
        return;
    }
    compiler::parse::MemberInit synMi;
    synMi.memberName = bSd->qualifiedName;
    synMi.value      = arg;
    synMi.args.push_back(arg);
    const compiler::parse::FunctionDecl* bCtor = findMatchingBaseCtorDecl(bSd, &synMi);
    if (bCtor != nullptr) {
        emitCtorSingleArgCall(ctx, bCtor, std::move(baseAddr), arg);
        return;
    }
    const uint32_t subPtrSlot
        = ctx.state->declareLocal("__agg_base_" + std::to_string(*ctx.localCount), makeClassU64Type());
    ctx.outStmts->push_back(makePtrSlotDecl(subPtrSlot, std::move(baseAddr)));
    ctx.state->emitAggregateInitToPtr(bSd, subPtrSlot, { arg }, *ctx.outStmts);
}

void emitAggStructField(AggCtx& ctx, const compiler::parse::StructField& field, compiler::parse::Expr* arg)
{
    const compiler::parse::StructDecl* fSd = findStructDecl(*ctx.tu, field.type.structName);
    std::unique_ptr<HIRExpr> fieldAddr     = ctx.state->adjustPtrStatic(
        makeLocalSlotRef(ctx.dstPtrSlot, makeClassU64Type()), static_cast<int64_t>(field.offsetBytes), false);
    if (isSameOrDerivedStructType(*ctx.tu, arg->richType, fSd)) {
        emitAggCopyOrMoveTarget(
            ctx, fSd, std::max<uint64_t>(1u, ctx.state->sizeOfType(field.type)), std::move(fieldAddr), arg);
        return;
    }
    compiler::parse::MemberInit synMi;
    synMi.memberName = field.name;
    synMi.value      = arg;
    synMi.args.push_back(arg);
    const compiler::parse::FunctionDecl* fCtor = (fSd != nullptr) ? findMatchingBaseCtorDecl(fSd, &synMi) : nullptr;
    if (fCtor != nullptr) {
        emitCtorSingleArgCall(ctx, fCtor, std::move(fieldAddr), arg);
        return;
    }
    if (fSd != nullptr) {
        const uint32_t subPtrSlot
            = ctx.state->declareLocal("__agg_fld_" + std::to_string(*ctx.localCount), makeClassU64Type());
        ctx.outStmts->push_back(makePtrSlotDecl(subPtrSlot, std::move(fieldAddr)));
        ctx.state->emitAggregateInitToPtr(fSd, subPtrSlot, { arg }, *ctx.outStmts);
    }
}

void emitAggOneField(AggCtx& ctx, const compiler::parse::StructField& field, compiler::parse::Expr* arg)
{
    std::unique_ptr<HIRExpr> fieldAddr = ctx.state->adjustPtrStatic(
        makeLocalSlotRef(ctx.dstPtrSlot, makeClassU64Type()), static_cast<int64_t>(field.offsetBytes), false);
    if (field.isBitfield) {
        std::unique_ptr<HIRExpr> bf = ctx.state->emitStoreBitfield(std::move(fieldAddr),
            std::max<uint64_t>(1u, field.type.scalarSizeBytes()), field.bitOffset, field.bitfieldWidthBits, field.type,
            ctx.state->wrapImplicitCast(ctx.state->lowerExpr(arg), field.type));
        ctx.outStmts->push_back(makeClassExprStmt(std::move(bf)));
        return;
    }
    if (field.type.isArray() && (!field.type.isPointer()) && (!field.type.isReference)) {
        emitAggArrayField(ctx, field, arg);
    } else if (field.type.isReference) {
        emitAggRefField(ctx, field, arg);
    } else if ((field.type.base == compiler::parse::BaseTypeKind::Struct) && (!field.type.isPointer())) {
        emitAggStructField(ctx, field, arg);
    } else {
        emitAggScalarStore(ctx, field.type, std::move(fieldAddr), arg);
    }
}

void markBaseInitializedFields(const compiler::parse::StructDecl* sd, const compiler::parse::StructDecl* bSd,
    uint64_t baseOff, size_t ownStart, std::unordered_set<size_t>& initializedFields)
{
    const uint64_t bEnd = baseOff + std::max<uint64_t>(1u, bSd->sizeBytes);
    for (size_t fi = 0u; fi < ownStart; ++fi) {
        const uint64_t fOff = sd->fields[fi].offsetBytes;
        if ((fOff >= baseOff) && (fOff < bEnd)) {
            initializedFields.insert(fi);
        }
    }
}

void emitAggAllBases(AggCtx& ctx, const compiler::parse::StructDecl* sd,
    const std::vector<compiler::parse::Expr*>& args, size_t& argIdx, std::unordered_set<size_t>& initializedFields)
{
    const size_t ownStart = std::min(sd->ownFieldStartIndex, sd->fields.size());
    for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
        if (argIdx >= args.size()) {
            break;
        }
        compiler::parse::Expr* arg = args[argIdx++];
        if (arg == nullptr) {
            continue;
        }
        const compiler::parse::StructDecl* bSd = findStructDecl(*ctx.tu, bs.baseName);
        if (bSd == nullptr) {
            continue;
        }
        const uint64_t baseOff = findDirectBaseSubobjOffset(sd, bs.baseName);
        markBaseInitializedFields(sd, bSd, baseOff, ownStart, initializedFields);
        emitAggBaseInit(ctx, bSd, baseOff, arg);
    }
}

} // namespace

const compiler::parse::FunctionDecl* findMethodOrFriendInStruct(
    const compiler::parse::StructDecl* sd, const std::string& funcName)
{
    for (const compiler::parse::FunctionDecl* method : sd->methods) {
        const std::string qname = method->qualifiedName.empty() ? method->name : method->qualifiedName;
        if ((qname == funcName) || ((qname + "#" + std::to_string(method->params.size())) == funcName)) {
            return method;
        }
    }
    for (const compiler::parse::FunctionDecl* friendFn : sd->friendFunctions) {
        const std::string qname = friendFn->qualifiedName.empty() ? friendFn->name : friendFn->qualifiedName;
        if ((qname == funcName) || (friendFn->name == funcName)) {
            return friendFn;
        }
    }
    return nullptr;
}

bool isStructNonPtrField(const compiler::parse::StructField& field)
{
    return (field.type.base == compiler::parse::BaseTypeKind::Struct) && (!field.type.isPointer())
        && (!field.type.isReference);
}

bool LoweringState::structHasAnyNsdmi(const compiler::parse::StructDecl* sd) const
{
    if (sd == nullptr) {
        return false;
    }
    std::vector<const compiler::parse::StructDecl*> work;
    std::unordered_set<const compiler::parse::StructDecl*> visited;
    work.push_back(sd);
    visited.insert(sd);
    while (!work.empty()) {
        const compiler::parse::StructDecl* cur = work.back();
        work.pop_back();
        for (const compiler::parse::StructField& field : cur->fields) {
            if (field.defaultInit != nullptr) {
                return true;
            }
            if (!isStructNonPtrField(field)) {
                continue;
            }
            const compiler::parse::StructDecl* mSd = findStructDecl(tu_, field.type.structName);
            if ((mSd == nullptr) || (mSd == cur)) {
                continue;
            }
            if (symbols_.find(mSd->qualifiedName + "::__ctor#0") != symbols_.end()) {
                return true;
            }
            if (visited.insert(mSd).second) {
                work.push_back(mSd);
            }
        }
    }
    return false;
}

// clean-allow: CC-002
void LoweringState::emitStructDefaultMemberInits(const compiler::parse::StructDecl* sd, uint32_t baseSlot,
    uint64_t baseOffset, const std::unordered_set<size_t>& skippedFields, bool alreadyZeroed,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts, bool baseIsPtr)
{
    if (sd == nullptr) {
        return;
    }
    NsdmiDispatchCtx dCtx {};
    dCtx.state          = this;
    dCtx.tu             = &tu_;
    dCtx.abi            = &abi_;
    dCtx.symbols        = &symbols_;
    dCtx.baseSlot       = baseSlot;
    dCtx.baseOffset     = baseOffset;
    dCtx.alreadyZeroed  = alreadyZeroed;
    dCtx.baseIsPtr      = baseIsPtr;
    dCtx.directDest     = &directStructDest_;
    dCtx.directConsumed = &directStructConsumed_;
    dCtx.outStmts       = &outStmts;
    for (size_t fi = 0u; fi < sd->fields.size(); ++fi) {
        if (!skippedFields.contains(fi)) {
            if (sd->fields[fi].defaultInit == nullptr) {
                NsdmiTarget target {};
                target.ownerSd       = sd;
                target.baseSlot      = baseSlot;
                target.fieldOff      = baseOffset + sd->fields[fi].offsetBytes;
                target.alreadyZeroed = alreadyZeroed;
                target.baseIsPtr     = baseIsPtr;
                target.symbols       = &symbols_;
                emitOmittedStructFieldInit(*this, tu_, sd->fields[fi], target, outStmts);
            } else {
                emitOneDefaultMemberInit(dCtx, sd, sd->fields[fi]);
            }
        }
    }
}

void LoweringState::emitAggregateInitToPtr(const compiler::parse::StructDecl* sd, uint32_t dstPtrSlot,
    const std::vector<compiler::parse::Expr*>& args, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sd == nullptr) {
        return;
    }
    // [ISO/IEC 14882:2024 §9.4.2] Parenthesized aggregate initialisation zeroes storage, then binds bases and fields.
    emitZeroBytes(makeLocalSlotRef(dstPtrSlot, makeClassU64Type()), std::max<uint64_t>(1u, sd->sizeBytes), outStmts);
    size_t localCount = func_.localTypes.size();
    AggCtx ctx { this, &tu_, &abi_, dstPtrSlot, &outStmts, &localCount };

    size_t argIdx = 0u;
    std::unordered_set<size_t> initializedFields;
    emitAggAllBases(ctx, sd, args, argIdx, initializedFields);
    const size_t ownStart = std::min(sd->ownFieldStartIndex, sd->fields.size());
    const size_t ownEnd   = std::min(sd->ownFieldEndIndex, sd->fields.size());
    for (size_t fi = ownStart; (fi < ownEnd) && (argIdx < args.size()); ++fi) {
        compiler::parse::Expr* arg = args[argIdx++];
        if (arg == nullptr) {
            continue;
        }
        initializedFields.insert(fi);
        localCount = func_.localTypes.size();
        emitAggOneField(ctx, sd->fields[fi], arg);
    }
    emitStructDefaultMemberInits(sd, dstPtrSlot, 0u, initializedFields, true, outStmts, true);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
