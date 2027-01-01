/**
 * @file HIRStmtVarDecl.cpp
 * @brief Local variable declaration, aggregate init, and struct init lowering.
 */
#include "HIRStmtInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

std::unique_ptr<HIRStmt> tryLowerLocalLambdaOrCtorInit(
    StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::unique_ptr<HIRVarDeclStmt>& node)
{
    const auto* lamInit = dynamic_cast<const compiler::parse::LambdaExpr*>(varDecl->initializer);
    if ((lamInit != nullptr) && (varDecl->resolvedDecl == nullptr)
        && (varDecl->richType.structName == lamInit->synthesizedStructName)) {
        std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
        block->stmts.push_back(std::move(node));
        ctx.self->emitLambdaCaptures(lamInit, slotIdx, block->stmts);
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return block;
    }
    if ((varDecl->resolvedDecl != nullptr) && !isGuaranteedCopyElisionInit(varDecl)) {
        std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
        block->stmts.push_back(std::move(node));
        std::unique_ptr<HIRCallExpr> ccall
            = makeCall(ctx.abi->mangleItaniumSymbol(*varDecl->resolvedDecl), makeVoidType());
        ccall->args.push_back(makeAddrOfLocal(slotIdx));
        ccall->callArgABIs.push_back(SysVParamABI {});
        ctx.self->appendCallArgWithABI(*ccall, varDecl->initializer, varDecl->resolvedDecl, 0u);
        for (size_t idx = 0u; idx < varDecl->initValues.size(); ++idx) {
            ctx.self->appendCallArgWithABI(*ccall, varDecl->initValues[idx], varDecl->resolvedDecl, idx + 1u);
        }
        block->stmts.push_back(makeStmtExprStmt(std::move(ccall)));
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return block;
    }
    return nullptr;
}

std::unique_ptr<HIRStmt> lowerLocalDirectInit(
    StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::unique_ptr<HIRVarDeclStmt> node)
{
    std::unique_ptr<HIRStmt> special = tryLowerLocalLambdaOrCtorInit(ctx, varDecl, slotIdx, node);
    if (special != nullptr) {
        return special;
    }
    if (isStructValueType(varDecl->richType)) {
        std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
        block->stmts.push_back(std::move(node));
        const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, varDecl->richType.structName);
        StructDestPair dsts { makeAddrOfLocal(slotIdx), makeAddrOfLocal(slotIdx),
            ctx.self->sizeOfType(varDecl->richType), false };
        emitStructInitToDest(ctx, sd, varDecl->initializer, std::move(dsts), block->stmts);
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return block;
    }
    if (varDecl->richType.isArray() && !varDecl->richType.isReference && (varDecl->richType.pointerDepth == 0)) {
        const auto* strLit = dynamic_cast<const compiler::parse::StringLiteralExpr*>(varDecl->initializer);
        if (strLit != nullptr) {
            std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
            block->stmts.push_back(std::move(node));
            emitZeroAndCopyString(ctx, slotIdx, varDecl->richType, strLit, block->stmts);
            return block;
        }
    }
    node->initializer = varDecl->richType.isReference
        ? ctx.self->lowerArgForParam(varDecl->initializer, varDecl->richType)
        : ctx.self->wrapImplicitCast(ctx.self->lowerExpr(varDecl->initializer), varDecl->richType);
    trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
    return node;
}

void emitPolymorphicVptrInit(StmtCtx& ctx, const compiler::parse::StructDecl* sd, uint32_t slotIdx,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    std::unique_ptr<HIRExpr> vptrVal = makeBinary(compiler::parse::BinaryOp::Add,
        makeGlobalAddr(ctx.abi->mangleVtableSymbol(sd->qualifiedName)), makeI64Const(16), makeStmtU64Type());
    outStmts.push_back(
        makeStmtExprStmt(makeStoreMem(makeAddrOfLocal(slotIdx), std::move(vptrVal), makeStmtU64Type(), 8u)));
}

std::unique_ptr<HIRStmt> lowerLocalDefaultStructArray(
    StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::unique_ptr<HIRVarDeclStmt>& node)
{
    const std::unordered_map<std::string, std::string>::const_iterator ctorIt
        = ctx.symbols->find(varDecl->richType.structName + "::__ctor#0");
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, varDecl->richType.structName);
    if ((ctorIt == ctx.symbols->end()) || (sd == nullptr)) {
        return nullptr;
    }
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    block->stmts.push_back(std::move(node));
    const uint64_t elemSz = (sd->sizeBytes == 0u) ? 1u : sd->sizeBytes;
    for (uint64_t idx = 0u; idx < varDecl->richType.arrayLength; ++idx) {
        std::unique_ptr<HIRCallExpr> call = makeCall(ctorIt->second, makeVoidType());
        call->args.push_back(ctx.self->makeElemPtr(slotIdx, idx * elemSz));
        block->stmts.push_back(makeStmtExprStmt(std::move(call)));
    }
    trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
    return block;
}

std::unique_ptr<HIRStmt> lowerLocalDefaultStructObj(
    StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::unique_ptr<HIRVarDeclStmt>& node)
{
    const std::unordered_map<std::string, std::string>::const_iterator ctorIt
        = ctx.symbols->find(varDecl->richType.structName + "::__ctor#0");
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, varDecl->richType.structName);
    if (ctorIt != ctx.symbols->end()) {
        std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
        block->stmts.push_back(std::move(node));
        std::unique_ptr<HIRCallExpr> call = makeCall(ctorIt->second, makeVoidType());
        call->args.push_back(makeAddrOfLocal(slotIdx));
        block->stmts.push_back(makeStmtExprStmt(std::move(call)));
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return block;
    }
    const bool needsAggInit
        = varDecl->hasBraceInit || ctx.self->structHasAnyNsdmi(sd) || ((sd != nullptr) && sd->isPolymorphic);
    if (!needsAggInit) {
        return nullptr;
    }
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    block->stmts.push_back(std::move(node));
    if (varDecl->hasBraceInit) {
        ctx.self->emitZeroBytes(makeAddrOfLocal(slotIdx), ctx.self->sizeOfType(varDecl->richType), block->stmts);
    }
    if (sd != nullptr) {
        ctx.self->emitStructDefaultMemberInits(sd, slotIdx, 0u, {}, varDecl->hasBraceInit, block->stmts);
        if (sd->isPolymorphic) {
            emitPolymorphicVptrInit(ctx, sd, slotIdx, block->stmts);
        }
    }
    trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
    return block;
}

std::unique_ptr<HIRExpr> makeZeroInitExpr(const compiler::parse::Type& type)
{
    if ((type.base == compiler::parse::BaseTypeKind::Bool) && !type.isPointer()) {
        return makeBoolConst(false);
    }
    if (type.isFloatingPoint()) {
        std::unique_ptr<HIRFloatConst> fl = std::make_unique<HIRFloatConst>();
        fl->type                          = type.toTypeKind();
        fl->richType                      = type;
        fl->value                         = 0.0;
        fl->isFloat32                     = (type.base == compiler::parse::BaseTypeKind::Float32);
        return fl;
    }
    return makeStmtTypedIntConst(0, type);
}

bool isStructObjectType(const compiler::parse::Type& type)
{
    return (type.base == compiler::parse::BaseTypeKind::Struct) && !type.isPointer() && !type.isReference;
}

bool needsScalarZeroInit(const compiler::parse::VarDeclStmt* varDecl)
{
    if (!varDecl->hasBraceInit || varDecl->richType.isArray() || varDecl->richType.isReference) {
        return false;
    }
    return varDecl->richType.isPointer() || (varDecl->richType.base != compiler::parse::BaseTypeKind::Struct);
}

std::unique_ptr<HIRStmt> lowerLocalEmptyInitValues(
    StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::unique_ptr<HIRVarDeclStmt> node)
{
    const bool isStructObj = isStructObjectType(varDecl->richType);
    if (isStructObj && varDecl->richType.isArray()) {
        std::unique_ptr<HIRStmt> arrRes = lowerLocalDefaultStructArray(ctx, varDecl, slotIdx, node);
        if (arrRes != nullptr) {
            return arrRes;
        }
    }
    if (varDecl->richType.isArray() && !varDecl->richType.isReference && varDecl->hasBraceInit) {
        std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
        block->stmts.push_back(std::move(node));
        ctx.self->emitZeroBytes(makeAddrOfLocal(slotIdx), ctx.self->sizeOfType(varDecl->richType), block->stmts);
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return block;
    }
    if (isStructObj && !varDecl->richType.isArray()) {
        std::unique_ptr<HIRStmt> objRes = lowerLocalDefaultStructObj(ctx, varDecl, slotIdx, node);
        if (objRes != nullptr) {
            return objRes;
        }
    }
    if (needsScalarZeroInit(varDecl)) {
        node->initializer = makeZeroInitExpr(varDecl->richType);
    }
    trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
    return node;
}

std::unique_ptr<HIRStmt> lowerLocalArrayInitValues(
    StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::unique_ptr<HIRBlockStmt> block)
{
    compiler::parse::Type elemT = varDecl->richType;
    elemT.arrayLength           = 0;
    elemT.canonicalType         = compiler::parse::QualType {};
    const uint64_t elemSz       = std::max<uint64_t>(1u, ctx.self->sizeOfType(elemT));
    if ((elemSz == 1u) && (varDecl->initValues.size() == 1u)) {
        const auto* strLit = dynamic_cast<const compiler::parse::StringLiteralExpr*>(varDecl->initValues[0]);
        if (strLit != nullptr) {
            emitZeroAndCopyString(ctx, slotIdx, varDecl->richType, strLit, block->stmts);
            return block;
        }
    }
    if (varDecl->initValues.size() < varDecl->richType.arrayLength) {
        ctx.self->emitZeroBytes(makeAddrOfLocal(slotIdx), ctx.self->sizeOfType(varDecl->richType), block->stmts);
    }
    for (size_t idx = 0u; idx < varDecl->initValues.size(); ++idx) {
        const uint64_t byteOff = idx * elemSz;
        if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && !elemT.isPointer() && !elemT.isReference) {
            const compiler::parse::StructDecl* eSd = findStructDecl(*ctx.tu, elemT.structName);
            StructDestPair dsts { ctx.self->makeElemPtr(slotIdx, byteOff), ctx.self->makeElemPtr(slotIdx, byteOff),
                elemSz, false };
            emitStructInitToDest(ctx, eSd, varDecl->initValues[idx], std::move(dsts), block->stmts);
        } else {
            const uint8_t storeSz
                = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
            std::unique_ptr<HIRExpr> val
                = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(varDecl->initValues[idx]), elemT);
            block->stmts.push_back(makeStmtExprStmt(
                makeStoreMem(ctx.self->makeElemPtr(slotIdx, byteOff), std::move(val), elemT, storeSz)));
        }
    }
    trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
    return block;
}

std::pair<std::string, std::string> findStructCtorCandidate(
    const std::unordered_map<std::string, std::string>& symbols, const std::string& structName, size_t argCount)
{
    const std::string argSuffix     = "#" + std::to_string(argCount);
    const size_t scopePos           = structName.rfind("::");
    const std::string shortName     = structName.substr((scopePos == std::string::npos) ? 0u : (scopePos + 2u));
    const std::string candidates[4] = { structName + "::__ctor" + argSuffix, structName + "::__ctor",
        structName + "::" + shortName + argSuffix, structName + "::" + shortName };
    for (const std::string& cand : candidates) {
        const std::unordered_map<std::string, std::string>::const_iterator found = symbols.find(cand);
        if (found != symbols.end()) {
            return { cand, found->second };
        }
    }
    return { "", "" };
}

struct LocalFieldInitArgs {
    const compiler::parse::VarDeclStmt* varDecl { nullptr };
    uint32_t slotIdx { 0u };
    const compiler::parse::StructField* field { nullptr };
    size_t* idx { nullptr };
};

void emitLocalStructArrayFieldInit(
    StmtCtx& ctx, const LocalFieldInitArgs& args, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    compiler::parse::Type elemT = args.field->type;
    elemT.arrayLength           = 0;
    const uint64_t elemSz       = std::max<uint64_t>(1u, ctx.self->sizeOfType(elemT));
    const uint8_t storeSz       = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemSz)));
    auto emitElem               = [&](size_t ai, const compiler::parse::Expr* expr) {
        std::unique_ptr<HIRExpr> addr = ctx.self->makeElemPtr(args.slotIdx, args.field->offsetBytes + (ai * elemSz));
        if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && !elemT.isPointer() && !elemT.isReference) {
            ctx.self->emitCopyBytes(std::move(addr), ctx.self->lowerStructAddr(expr), elemSz, outStmts);
        } else {
            std::unique_ptr<HIRExpr> val = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(expr), elemT);
            outStmts.push_back(makeStmtExprStmt(makeStoreMem(std::move(addr), std::move(val), elemT, storeSz)));
        }
    };
    const auto* subIl = dynamic_cast<const compiler::parse::InitListExpr*>(args.varDecl->initValues[*args.idx]);
    if (subIl != nullptr) {
        const size_t limit = std::min(subIl->elements.size(), args.field->type.arrayLength);
        for (size_t ai = 0u; ai < limit; ++ai) {
            emitElem(ai, subIl->elements[ai]);
        }
        return;
    }
    const size_t avail = args.varDecl->initValues.size() - *args.idx;
    const size_t maxAi = std::min(args.field->type.arrayLength, avail);
    size_t consumed    = 0u;
    for (size_t ai = 0u; ai < maxAi; ++ai) {
        const size_t cur = *args.idx + ai;
        if ((ai > 0u) && (cur < args.varDecl->initDesignators.size()) && !args.varDecl->initDesignators[cur].empty()) {
            break;
        }
        emitElem(ai, args.varDecl->initValues[cur]);
        ++consumed;
    }
    if (consumed > 1u) {
        *args.idx += consumed - 1u;
    }
}

bool tryEmitLocalNestedStructField(StmtCtx& ctx, const LocalFieldInitArgs& args, const compiler::parse::Expr* valExpr,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts, bool& outHandledOk)
{
    const compiler::parse::StructField& field = *args.field;
    const compiler::parse::StructDecl* fSd    = findStructDecl(*ctx.tu, field.type.structName);
    if (fSd == nullptr) {
        return false;
    }
    if ((valExpr != nullptr) && (valExpr->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !valExpr->richType.isPointer()) {
        StructDestPair dsts { ctx.self->adjustPtrStatic(
                                  makeAddrOfLocal(args.slotIdx), static_cast<int64_t>(field.offsetBytes), false),
            ctx.self->adjustPtrStatic(makeAddrOfLocal(args.slotIdx), static_cast<int64_t>(field.offsetBytes), false),
            ctx.self->sizeOfType(field.type), true };
        emitStructInitToDest(ctx, fSd, valExpr, std::move(dsts), outStmts);
        outHandledOk = true;
        return true;
    }
    if (dynamic_cast<const compiler::parse::InitListExpr*>(valExpr) != nullptr) {
        outHandledOk = false;
        return true;
    }
    return false;
}

bool emitLocalStructFieldValue(
    StmtCtx& ctx, const LocalFieldInitArgs& args, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const compiler::parse::StructField& field = *args.field;
    const compiler::parse::Expr* valExpr      = args.varDecl->initValues[*args.idx];
    if (field.isBitfield) {
        std::unique_ptr<HIRExpr> dst    = ctx.self->makeElemPtr(args.slotIdx, field.offsetBytes);
        const uint64_t unitBytes        = std::max<uint64_t>(1u, ctx.self->sizeOfType(field.type));
        std::unique_ptr<HIRExpr> bfExpr = ctx.self->emitStoreBitfield(std::move(dst), unitBytes, field.bitOffset,
            field.bitfieldWidthBits, field.type, ctx.self->lowerExpr(valExpr));
        outStmts.push_back(makeStmtExprStmt(std::move(bfExpr)));
        return true;
    }
    if (field.type.isArray() && !field.type.isReference) {
        emitLocalStructArrayFieldInit(ctx, args, outStmts);
        return true;
    }
    bool nestedOk = true;
    if (isStructValueType(field.type) && tryEmitLocalNestedStructField(ctx, args, valExpr, outStmts, nestedOk)) {
        return nestedOk;
    }
    const bool isRefNonCall
        = field.type.isReference && (dynamic_cast<const compiler::parse::CallExpr*>(valExpr) == nullptr);
    std::unique_ptr<HIRExpr> val = isRefNonCall
        ? ctx.self->adjustStructPtrConversion(ctx.self->lowerLValueAddr(valExpr), valExpr->richType, field.type, false)
        : ctx.self->lowerExpr(valExpr);
    outStmts.push_back(makeStmtExprStmt(makeStoreMem(ctx.self->makeElemPtr(args.slotIdx, field.offsetBytes),
        std::move(val), field.type, static_cast<uint8_t>(field.type.scalarSizeBytes()))));
    return true;
}

struct LocalCtorCallSpec {
    uint32_t slotIdx;
    const compiler::parse::FunctionDecl* ctorDecl;
    const std::string& sym;
};

void emitLocalStructCtorCall(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, const LocalCtorCallSpec& spec,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    std::unique_ptr<HIRCallExpr> call = makeCall(spec.sym, makeVoidType());
    call->args.push_back(makeAddrOfLocal(spec.slotIdx));
    call->callArgABIs.push_back(SysVParamABI {});
    for (size_t idx = 0u; idx < varDecl->initValues.size(); ++idx) {
        ctx.self->appendCallArgWithABI(*call, varDecl->initValues[idx], spec.ctorDecl, idx);
    }
    outStmts.push_back(makeStmtExprStmt(std::move(call)));
}

void emitLocalStructFieldInits(StmtCtx& ctx, const compiler::parse::StructDecl* sd,
    const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    ctx.self->emitZeroBytes(makeAddrOfLocal(slotIdx), ctx.self->sizeOfType(varDecl->richType), outStmts);
    std::unordered_set<size_t> initializedFields;
    size_t fieldCursor = 0u;
    for (size_t idx = 0u; idx < varDecl->initValues.size(); ++idx) {
        const compiler::parse::StructField* field = findStaticFieldByDesignator(sd, varDecl, idx, fieldCursor);
        if (field == nullptr) {
            continue;
        }
        const size_t fi = static_cast<size_t>(field - sd->fields.data());
        initializedFields.insert(fi);
        const LocalFieldInitArgs fArgs { varDecl, slotIdx, field, &idx };
        if (!emitLocalStructFieldValue(ctx, fArgs, outStmts)) {
            initializedFields.erase(fi);
        }
    }
    ctx.self->emitStructDefaultMemberInits(sd, slotIdx, 0u, initializedFields, true, outStmts);
}

std::unique_ptr<HIRStmt> lowerLocalStructInitValues(
    StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, uint32_t slotIdx, std::unique_ptr<HIRBlockStmt> block)
{
    const bool useResolved = (varDecl->resolvedDecl != nullptr) && !isGuaranteedCopyElisionInit(varDecl);
    if (!useResolved && isSingleSameStructBraceInit(varDecl)) {
        const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, varDecl->richType.structName);
        StructDestPair dsts { makeAddrOfLocal(slotIdx), makeAddrOfLocal(slotIdx),
            ctx.self->sizeOfType(varDecl->richType), false };
        emitStructInitToDest(ctx, sd, varDecl->initValues[0], std::move(dsts), block->stmts);
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return block;
    }
    const std::pair<std::string, std::string> matched = useResolved
        ? std::pair<std::string, std::string> {}
        : findStructCtorCandidate(*ctx.symbols, varDecl->richType.structName, varDecl->initValues.size());
    if (useResolved || !matched.second.empty()) {
        const compiler::parse::FunctionDecl* ctorDecl
            = useResolved ? varDecl->resolvedDecl : findFunctionDecl(*ctx.tu, matched.first);
        const std::string sym = useResolved ? ctx.abi->mangleItaniumSymbol(*varDecl->resolvedDecl) : matched.second;
        emitLocalStructCtorCall(ctx, varDecl, LocalCtorCallSpec { slotIdx, ctorDecl, sym }, block->stmts);
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return block;
    }
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, varDecl->richType.structName);
    if (sd != nullptr) {
        emitLocalStructFieldInits(ctx, sd, varDecl, slotIdx, block->stmts);
    }
    trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
    return block;
}

} // namespace

bool isEmptyStaticVarInit(const compiler::parse::VarDeclStmt* varDecl)
{
    const auto* initList = dynamic_cast<const compiler::parse::InitListExpr*>(varDecl->initializer);
    return (varDecl->initializer == nullptr) || ((initList != nullptr) && initList->elements.empty());
}

bool isDirectStaticInitExpr(const compiler::parse::VarDeclStmt* varDecl, bool emptyInit, bool needsVptrInit)
{
    const bool hasSingleBrace               = isSingleSameStructBraceInit(varDecl) || isSingleScalarBraceInit(varDecl);
    const compiler::parse::Expr* directExpr = hasSingleBrace ? varDecl->initValues[0] : varDecl->initializer;
    return (directExpr != nullptr) && (hasSingleBrace || !emptyInit || !needsVptrInit);
}

bool isSingleScalarBraceInit(const compiler::parse::VarDeclStmt* varDecl)
{
    const bool notArrOrRef = !varDecl->richType.isArray() && !varDecl->richType.isReference;
    const bool scalarOrPtr
        = varDecl->richType.isPointer() || (varDecl->richType.base != compiler::parse::BaseTypeKind::Struct);
    return notArrOrRef && scalarOrPtr && (varDecl->initValues.size() == 1u) && (varDecl->initValues[0] != nullptr);
}

bool isSingleSameStructBraceInit(const compiler::parse::VarDeclStmt* varDecl)
{
    if (!isStructValueType(varDecl->richType) || (varDecl->initValues.size() != 1u)
        || (varDecl->initValues[0] == nullptr)) {
        return false;
    }
    if (!varDecl->initDesignators.empty() && !varDecl->initDesignators[0].empty()) {
        return false;
    }
    const compiler::parse::Type& initT = varDecl->initValues[0]->richType;
    return (initT.base == compiler::parse::BaseTypeKind::Struct) && !initT.isPointer() && !initT.isArray()
        && (initT.structName == varDecl->richType.structName);
}

HIRGlobal makeHIRGlobal(GlobalEmitSpec spec)
{
    HIRGlobal glob;
    glob.symbolName  = spec.sym;
    glob.section     = spec.sec;
    glob.sizeBytes   = spec.sz;
    glob.alignBytes  = spec.align;
    glob.bytes       = std::move(spec.bytes);
    glob.comdatGroup = spec.comdat;
    glob.isWeak      = spec.isWeak;
    glob.isLocal     = spec.isLocal;
    return glob;
}

void pushStaticGlobal(HIRModule& module, const StaticGlobalMeta& meta, SectionKind sec, std::vector<uint8_t> initBytes)
{
    module.globals.push_back(makeHIRGlobal(GlobalEmitSpec { meta.varSym, sec, meta.objSz, meta.objAlign,
        std::move(initBytes), meta.varComdat, meta.fnIsWeak, meta.fnIsLocal }));
}

bool isSingleRefBraceInit(const compiler::parse::VarDeclStmt* varDecl)
{
    return varDecl->richType.isReference && (varDecl->initValues.size() == 1u) && (varDecl->initValues[0] != nullptr);
}

std::unique_ptr<HIRStmt> lowerVarDeclStmt(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl)
{
    if ((varDecl->isStatic || varDecl->isThreadLocal) && (ctx.activeFuncDecl != nullptr)) {
        return lowerStaticLocalVarDecl(ctx, varDecl);
    }
    const uint32_t slotIdx               = ctx.self->declareLocal(varDecl->name, varDecl->richType);
    std::unique_ptr<HIRVarDeclStmt> node = std::make_unique<HIRVarDeclStmt>();
    node->type                           = varDecl->type;
    node->richType                       = varDecl->richType;
    node->localIndex                     = slotIdx;
    if (!varDecl->asmRegister.empty()) {
        (*ctx.asmRegBindings)[varDecl->name] = varDecl->asmRegister;
    }
    if (varDecl->initializer != nullptr) {
        return lowerLocalDirectInit(ctx, varDecl, slotIdx, std::move(node));
    }
    if (varDecl->initValues.empty()) {
        return lowerLocalEmptyInitValues(ctx, varDecl, slotIdx, std::move(node));
    }
    if (isSingleRefBraceInit(varDecl)) {
        node->initializer = ctx.self->lowerArgForParam(varDecl->initValues[0], varDecl->richType);
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return node;
    }
    if (isSingleScalarBraceInit(varDecl)) {
        node->initializer = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(varDecl->initValues[0]), varDecl->richType);
        trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
        return node;
    }
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    block->stmts.push_back(std::move(node));
    if (varDecl->richType.isArray()) {
        return lowerLocalArrayInitValues(ctx, varDecl, slotIdx, std::move(block));
    }
    if (varDecl->richType.base == compiler::parse::BaseTypeKind::Struct) {
        return lowerLocalStructInitValues(ctx, varDecl, slotIdx, std::move(block));
    }
    trackStructDestructor(ctx, slotIdx, varDecl->richType, true);
    return block;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
