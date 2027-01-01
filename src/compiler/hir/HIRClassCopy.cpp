/**
 * @file HIRClassCopy.cpp
 * @brief Memberwise copy/move construction, assignment, and constructor matching.
 */
#include "HIRClassABIInternal.hpp"
#include <array>
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

bool hasOptionalTailParams(const compiler::parse::FunctionDecl* method)
{
    for (size_t idx = 1u; idx < method->params.size(); ++idx) {
        if (method->params[idx].defaultValue == nullptr) {
            return false;
        }
    }
    return true;
}

bool isSameClassCopyCandidate(const compiler::parse::StructDecl* bSd, const compiler::parse::FunctionDecl* method)
{
    if ((!isValidCtorCandidate(bSd, method)) || method->params.empty() || (!hasOptionalTailParams(method))) {
        return false;
    }
    const compiler::parse::Type& pt = method->params[0].richType;
    return (pt.base == compiler::parse::BaseTypeKind::Struct) && (!pt.isPointer())
        && (pt.structName == bSd->qualifiedName);
}

bool isNullPtrArgExpr(const compiler::parse::Expr* argExpr)
{
    const compiler::parse::Type& at = argExpr->richType;
    const auto* il                  = dynamic_cast<const compiler::parse::IntLiteralExpr*>(argExpr);
    return (at.base == compiler::parse::BaseTypeKind::NullPtr) || ((il != nullptr) && (il->value == 0))
        || (argExpr->hasConstValue && (argExpr->constValue == 0) && at.isIntegral());
}

bool isCompatibleScalarArg(const compiler::parse::Type& at, const compiler::parse::Type& pt)
{
    return (at.isPointer() == pt.isPointer()) && (!pt.isPointer()) && (at.base != compiler::parse::BaseTypeKind::Struct)
        && (pt.base != compiler::parse::BaseTypeKind::Struct);
}

bool isExactCtorTypeMatch(const compiler::parse::Type& at, const compiler::parse::Type& pt)
{
    const bool sameStruct = (at.base != compiler::parse::BaseTypeKind::Struct) || (at.structName == pt.structName);
    return (at.base == pt.base) && (at.pointerDepth == pt.pointerDepth) && sameStruct;
}

int scoreCtorArgPair(const compiler::parse::Expr* argExpr, const compiler::parse::Type& pt)
{
    if (argExpr == nullptr) {
        return -200;
    }
    if (pt.base == compiler::parse::BaseTypeKind::NullPtr) {
        return isNullPtrArgExpr(argExpr) ? 100 : -200;
    }
    const compiler::parse::Type& at = argExpr->richType;
    if (isExactCtorTypeMatch(at, pt)) {
        return 100;
    }
    if (isCompatibleScalarArg(at, pt)) {
        return 10;
    }
    const bool isArgStruct   = (at.base == compiler::parse::BaseTypeKind::Struct);
    const bool isParamStruct = (pt.base == compiler::parse::BaseTypeKind::Struct);
    if (at.isPointer() && isParamStruct && (!pt.isPointer())) {
        return -50;
    }
    if (isArgStruct && (!at.isPointer()) && pt.isPointer()) {
        return -100;
    }
    return 0;
}

bool isValidSingleParamSpecial(
    const compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* method, bool isCtor, const char* opName)
{
    if (method == nullptr) {
        return false;
    }
    const bool kindMatch = isCtor ? method->isConstructor : (method->name == opName);
    if ((!kindMatch) || method->isDeleted || (method->params.size() != 1u)) {
        return false;
    }
    if (sd->isTemplateInstantiation && method->isDeclarationOnly && (!method->isDefaulted)) {
        return false;
    }
    return !(sd->isTemplateInstantiation && (!method->isAnalyzed));
}

bool isSameStructParam(const compiler::parse::StructDecl* sd, const compiler::parse::Type& paramT, bool requireRef)
{
    const bool refOk = (!requireRef) || paramT.isReference;
    return (paramT.base == compiler::parse::BaseTypeKind::Struct) && (!paramT.isPointer()) && refOk
        && (paramT.structName == sd->qualifiedName);
}

const compiler::parse::FunctionDecl* findSpecialSingleParamOp(
    const compiler::parse::StructDecl* sd, bool isCtor, const char* opName, bool preferMove)
{
    const compiler::parse::FunctionDecl* moveOp = nullptr;
    const compiler::parse::FunctionDecl* copyOp = nullptr;
    for (const compiler::parse::FunctionDecl* method : sd->methods) {
        if (!isValidSingleParamSpecial(sd, method, isCtor, opName)) {
            continue;
        }
        const compiler::parse::Type& paramT = method->params[0].richType;
        if (!isSameStructParam(sd, paramT, isCtor)) {
            continue;
        }
        if (paramT.isRvalueRef) {
            moveOp = method;
        } else {
            copyOp = method;
        }
    }
    if (preferMove && (moveOp != nullptr)) {
        return moveOp;
    }
    return (copyOp != nullptr) ? copyOp : moveOp;
}

struct MemberCopyCtx {
    LoweringState* state { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
    const ABIInfo* abi { nullptr };
    uint32_t dstSlot { 0u };
    uint32_t srcSlot { 0u };
    bool preferMove { false };
    std::vector<std::unique_ptr<HIRStmt>>* outStmts { nullptr };
};

struct OwnFieldRange {
    size_t start { 0u };
    size_t end { 0u };
};

OwnFieldRange ownFieldRange(const compiler::parse::StructDecl* sd)
{
    if ((sd->ownFieldStartIndex == 0u) && (sd->ownFieldEndIndex == 0u) && sd->bases.empty()
        && sd->virtualBases.empty()) {
        return OwnFieldRange { 0u, sd->fields.size() };
    }
    const size_t end   = std::min(sd->ownFieldEndIndex, sd->fields.size());
    const size_t start = std::min(sd->ownFieldStartIndex, end);
    return OwnFieldRange { start, end };
}

void emitSlotVptrStore(
    const MemberCopyCtx& ctx, const std::string& ztvSym, uint64_t targetOffset, uint64_t ztvAddrPoint)
{
    const compiler::parse::Type u64T = makeClassU64Type();
    auto ztvAddr                     = std::make_unique<HIRGlobalAddrExpr>();
    ztvAddr->type                    = compiler::parse::TypeKind::Int64;
    ztvAddr->richType                = u64T;
    ztvAddr->symbolName              = ztvSym;

    std::unique_ptr<HIRExpr> vptrVal = makeBinaryI64(compiler::parse::BinaryOp::Add, std::move(ztvAddr),
        makeClassTypedIntConst(static_cast<int64_t>(ztvAddrPoint), u64T), u64T);

    auto store       = std::make_unique<HIRStoreMemExpr>();
    store->type      = compiler::parse::TypeKind::Int64;
    store->richType  = u64T;
    store->address   = makeSlotOffsetPtr(ctx.dstSlot, targetOffset);
    store->value     = std::move(vptrVal);
    store->sizeBytes = 8u;
    ctx.outStmts->push_back(makeClassExprStmt(std::move(store)));
}

void emitSlotVptrList(const MemberCopyCtx& ctx, const std::string& ztvSym, const VtableLayoutInfo& vtblInfo,
    const std::vector<compiler::parse::BaseSubobjectInfo>& list)
{
    for (const compiler::parse::BaseSubobjectInfo& sub : list) {
        if (sub.vptrIndex <= 0) {
            continue;
        }
        const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
        if (secIdx < vtblInfo.secAddrPoints.size()) {
            emitSlotVptrStore(ctx, ztvSym, sub.offsetBytes, vtblInfo.secAddrPoints[secIdx]);
        }
    }
}

void emitMemberwiseCopyVptrs(const MemberCopyCtx& ctx, const compiler::parse::StructDecl* sd)
{
    if ((!sd->isPolymorphic) && sd->virtualBases.empty()) {
        return;
    }
    const VtableLayoutInfo vtblInfo = computeVtableLayout(sd, *ctx.tu);
    const std::string ztvSym        = ctx.abi->mangleVtableSymbol(sd->qualifiedName);
    emitSlotVptrStore(ctx, ztvSym, 0u, vtblInfo.primaryAddrPoint);
    emitSlotVptrList(ctx, ztvSym, vtblInfo, sd->baseSubobjects);
    emitSlotVptrList(ctx, ztvSym, vtblInfo, sd->virtualBases);
}

void emitMemberwiseCopyBases(const MemberCopyCtx& ctx, const compiler::parse::StructDecl* sd)
{
    for (const compiler::parse::BaseClassSpec& base : sd->bases) {
        if (base.isVirtual) {
            continue;
        }
        const compiler::parse::StructDecl* bsd = findStructDecl(*ctx.tu, base.baseName);
        if ((bsd != nullptr) && ctx.abi->isNonTrivialForCalls(bsd, ctx.tu)) {
            const uint64_t bOff = findDirectBaseSubobjOffset(sd, bsd->qualifiedName);
            ctx.state->emitStructCopyOrMove(bsd, makeSlotOffsetPtr(ctx.dstSlot, bOff),
                makeSlotOffsetPtr(ctx.srcSlot, bOff), ctx.preferMove, *ctx.outStmts);
        }
    }
    for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
        const compiler::parse::StructDecl* vbsd = findStructDecl(*ctx.tu, vb.baseQualifiedName);
        if ((vbsd != nullptr) && ctx.abi->isNonTrivialForCalls(vbsd, ctx.tu)) {
            ctx.state->emitStructCopyOrMove(vbsd, makeSlotOffsetPtr(ctx.dstSlot, vb.offsetBytes),
                makeSlotOffsetPtr(ctx.srcSlot, vb.offsetBytes), ctx.preferMove, *ctx.outStmts);
        }
    }
}

void emitMemberwiseCopyFields(const MemberCopyCtx& ctx, const compiler::parse::StructDecl* sd)
{
    const OwnFieldRange range = ownFieldRange(sd);
    for (size_t fi = range.start; fi < range.end; ++fi) {
        const compiler::parse::StructField& field = sd->fields[fi];
        if (!isStructNonPtrField(field)) {
            continue;
        }
        const compiler::parse::StructDecl* fsd = findStructDecl(*ctx.tu, field.type.structName);
        if ((fsd == nullptr) || (fsd == sd) || (!ctx.abi->isNonTrivialForCalls(fsd, ctx.tu))) {
            continue;
        }
        const uint64_t count  = (field.type.isArray() && (field.type.arrayLength > 0u)) ? field.type.arrayLength : 1u;
        const uint64_t elemSz = (fsd->sizeBytes == 0u) ? 1u : fsd->sizeBytes;
        for (uint64_t idx = 0u; idx < count; ++idx) {
            const uint64_t off = field.offsetBytes + (idx * elemSz);
            ctx.state->emitStructCopyOrMove(fsd, makeSlotOffsetPtr(ctx.dstSlot, off),
                makeSlotOffsetPtr(ctx.srcSlot, off), ctx.preferMove, *ctx.outStmts);
        }
    }
}

void emitDirectAssignCall(const ABIInfo& abi, const compiler::parse::FunctionDecl* chosen,
    std::unique_ptr<HIRExpr> dstPtr, std::unique_ptr<HIRExpr> srcPtr, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    auto ac          = std::make_unique<HIRCallExpr>();
    ac->type         = chosen->returnRichType.toTypeKind();
    ac->richType     = chosen->returnRichType;
    ac->calleeSymbol = abi.mangleItaniumSymbol(*chosen);
    ac->args.push_back(std::move(dstPtr));
    ac->args.push_back(std::move(srcPtr));
    ac->callArgABIs.push_back(SysVParamABI {});
    ac->callArgABIs.push_back(SysVParamABI {});
    outStmts.push_back(makeClassExprStmt(std::move(ac)));
}

struct ByValAssignCtx {
    LoweringState* state { nullptr };
    const ABIInfo* abi { nullptr };
    const compiler::parse::StructDecl* sd { nullptr };
    const compiler::parse::FunctionDecl* chosen { nullptr };
    uint32_t tmpSlot { 0u };
    bool preferMove { false };
    std::vector<std::unique_ptr<HIRStmt>>* outStmts { nullptr };
};

void emitByValueAssignCall(const ByValAssignCtx& ctx, std::unique_ptr<HIRExpr> dstPtr, std::unique_ptr<HIRExpr> srcPtr)
{
    compiler::parse::Type valT {};
    valT.base       = compiler::parse::BaseTypeKind::Struct;
    valT.structName = ctx.sd->qualifiedName;
    auto td         = std::make_unique<HIRVarDeclStmt>();
    td->localIndex  = ctx.tmpSlot;
    td->type        = valT.toTypeKind();
    td->richType    = valT;
    ctx.outStmts->push_back(std::move(td));
    ctx.state->emitStructCopyOrMove(
        ctx.sd, makeAddrOfSlot(ctx.tmpSlot), std::move(srcPtr), ctx.preferMove, *ctx.outStmts);
    emitDirectAssignCall(*ctx.abi, ctx.chosen, std::move(dstPtr), makeAddrOfSlot(ctx.tmpSlot), *ctx.outStmts);
    if (ctx.sd->destructor != nullptr) {
        std::unique_ptr<HIRCallExpr> dtorCall
            = makeVoidCall(ctx.abi->mangleItaniumSymbol(*ctx.sd->destructor), makeAddrOfSlot(ctx.tmpSlot));
        ctx.outStmts->push_back(makeClassExprStmt(std::move(dtorCall)));
    }
}

void emitMemberwiseAssignBases(const MemberCopyCtx& ctx, const compiler::parse::StructDecl* sd)
{
    for (const compiler::parse::BaseClassSpec& base : sd->bases) {
        if (base.isVirtual) {
            continue;
        }
        const compiler::parse::StructDecl* bsd = findStructDecl(*ctx.tu, base.baseName);
        if (bsd != nullptr) {
            const uint64_t bOff = findDirectBaseSubobjOffset(sd, bsd->qualifiedName);
            ctx.state->emitStructCopyOrMoveAssign(bsd, makeSlotOffsetPtr(ctx.dstSlot, bOff),
                makeSlotOffsetPtr(ctx.srcSlot, bOff), ctx.preferMove, *ctx.outStmts);
        }
    }
    for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
        const compiler::parse::StructDecl* vbsd = findStructDecl(*ctx.tu, vb.baseQualifiedName);
        if (vbsd != nullptr) {
            ctx.state->emitStructCopyOrMoveAssign(vbsd, makeSlotOffsetPtr(ctx.dstSlot, vb.offsetBytes),
                makeSlotOffsetPtr(ctx.srcSlot, vb.offsetBytes), ctx.preferMove, *ctx.outStmts);
        }
    }
}

void emitMemberwiseAssignFields(const MemberCopyCtx& ctx, const compiler::parse::StructDecl* sd)
{
    const OwnFieldRange range = ownFieldRange(sd);
    for (size_t fi = range.start; fi < range.end; ++fi) {
        const compiler::parse::StructField& field = sd->fields[fi];
        const compiler::parse::StructDecl* fsd
            = isStructNonPtrField(field) ? findStructDecl(*ctx.tu, field.type.structName) : nullptr;
        if ((fsd != nullptr) && (fsd != sd) && ctx.abi->isNonTrivialForCalls(fsd, ctx.tu)) {
            const uint64_t count
                = (field.type.isArray() && (field.type.arrayLength > 0u)) ? field.type.arrayLength : 1u;
            const uint64_t elemSz = (fsd->sizeBytes == 0u) ? 1u : fsd->sizeBytes;
            for (uint64_t idx = 0u; idx < count; ++idx) {
                const uint64_t off = field.offsetBytes + (idx * elemSz);
                ctx.state->emitStructCopyOrMoveAssign(fsd, makeSlotOffsetPtr(ctx.dstSlot, off),
                    makeSlotOffsetPtr(ctx.srcSlot, off), ctx.preferMove, *ctx.outStmts);
            }
            continue;
        }
        ctx.state->emitCopyBytes(makeSlotOffsetPtr(ctx.dstSlot, field.offsetBytes),
            makeSlotOffsetPtr(ctx.srcSlot, field.offsetBytes), ctx.state->sizeOfType(field.type), *ctx.outStmts);
    }
}

} // namespace

bool isValidCtorCandidate(const compiler::parse::StructDecl* bSd, const compiler::parse::FunctionDecl* method)
{
    if ((method == nullptr) || (!method->isConstructor) || method->isDeleted) {
        return false;
    }
    if (bSd->isTemplateInstantiation && method->isDeclarationOnly && (!method->isDefaulted)) {
        return false;
    }
    return !(bSd->isTemplateInstantiation && (!method->isAnalyzed));
}

const compiler::parse::FunctionDecl* findSameClassCopyCtor(
    const compiler::parse::StructDecl* bSd, const compiler::parse::Expr* arg0Expr)
{
    const compiler::parse::Type& arg0             = arg0Expr->richType;
    const bool preferMove                         = (!arg0Expr->isLValue) || arg0.isRvalueRef;
    const compiler::parse::FunctionDecl* bestCopy = nullptr;
    int bestCopyScore                             = -1;
    for (const compiler::parse::FunctionDecl* method : bSd->methods) {
        if (!isSameClassCopyCandidate(bSd, method)) {
            continue;
        }
        const compiler::parse::Type& pt = method->params[0].richType;
        int copyScore                   = (method->params.size() == 1u) ? 10 : 1;
        const bool matchRvalue          = preferMove && pt.isRvalueRef;
        const bool matchLvalue          = (!preferMove) && pt.isReference && (!pt.isRvalueRef);
        copyScore += (matchRvalue || matchLvalue) ? 20 : 0;
        if (copyScore > bestCopyScore) {
            bestCopyScore = copyScore;
            bestCopy      = method;
        }
    }
    return bestCopy;
}

int scoreCtorCandidate(
    const compiler::parse::FunctionDecl* method, const std::vector<const compiler::parse::Expr*>& initArgs)
{
    size_t required = 0u;
    for (const compiler::parse::ParamDecl& param : method->params) {
        if (param.defaultValue == nullptr) {
            ++required;
        }
    }
    if ((initArgs.size() < required) || (initArgs.size() > method->params.size())) {
        return -1;
    }
    int score = (method->params.size() == initArgs.size()) ? 10 : 1;
    for (size_t idx = 0u; idx < initArgs.size(); ++idx) {
        score += scoreCtorArgPair(initArgs[idx], method->params[idx].richType);
    }
    return score;
}

bool isSingleSameClassArg(
    const compiler::parse::StructDecl* bSd, const std::vector<const compiler::parse::Expr*>& initArgs)
{
    if ((initArgs.size() != 1u) || (initArgs[0] == nullptr)) {
        return false;
    }
    const compiler::parse::Type& arg0 = initArgs[0]->richType;
    return (arg0.base == compiler::parse::BaseTypeKind::Struct) && (!arg0.isPointer())
        && (arg0.structName == bSd->qualifiedName);
}

// clean-allow: CC-002
void LoweringState::emitStructCopyOrMove(const compiler::parse::StructDecl* sd, std::unique_ptr<HIRExpr> dstPtr,
    std::unique_ptr<HIRExpr> srcPtr, bool preferMove, std::vector<std::unique_ptr<HIRStmt>>& outStmts,
    bool skipSelfCtor)
{
    if (sd == nullptr) {
        return;
    }
    if (!skipSelfCtor) {
        // [ISO/IEC 14882:2024 §11.4.5.3] Prefer move constructor for rvalue/xvalue sources.
        const compiler::parse::FunctionDecl* chosen = findSpecialSingleParamOp(sd, true, "", preferMove);
        if (chosen != nullptr) {
            std::unique_ptr<HIRCallExpr> call
                = makeVoidCall(abi_.mangleCtorSymbol(*chosen, CtorDtorVariant::Complete), std::move(dstPtr));
            call->args.push_back(std::move(srcPtr));
            call->callArgABIs.push_back(SysVParamABI {});
            outStmts.push_back(makeClassExprStmt(std::move(call)));
            return;
        }
    }
    if (!abi_.isNonTrivialForCalls(sd, &tu_)) {
        emitCopyBytes(std::move(dstPtr), std::move(srcPtr), sd->sizeBytes, outStmts);
        return;
    }
    const compiler::parse::Type ptrT = makeClassU64Type();
    const uint32_t dstSlot           = declareLocal("__scpy_dst_" + std::to_string(func_.localTypes.size()), ptrT);
    const uint32_t srcSlot           = declareLocal("__scpy_src_" + std::to_string(func_.localTypes.size()), ptrT);
    outStmts.push_back(makePtrSlotDecl(dstSlot, std::move(dstPtr)));
    outStmts.push_back(makePtrSlotDecl(srcSlot, std::move(srcPtr)));
    emitCopyBytes(makeLocalSlotRef(dstSlot, ptrT), makeLocalSlotRef(srcSlot, ptrT), sd->sizeBytes, outStmts);
    MemberCopyCtx ctx {};
    ctx.state      = this;
    ctx.tu         = &tu_;
    ctx.abi        = &abi_;
    ctx.dstSlot    = dstSlot;
    ctx.srcSlot    = srcSlot;
    ctx.preferMove = preferMove;
    ctx.outStmts   = &outStmts;
    emitMemberwiseCopyBases(ctx, sd);
    if (!skipSelfCtor) {
        emitMemberwiseCopyVptrs(ctx, sd);
    }
    emitMemberwiseCopyFields(ctx, sd);
}

void LoweringState::emitStructCopyOrMoveAssign(const compiler::parse::StructDecl* sd, std::unique_ptr<HIRExpr> dstPtr,
    std::unique_ptr<HIRExpr> srcPtr, bool preferMove, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sd == nullptr) {
        return;
    }
    // [ISO/IEC 14882:2024 §11.4.6] Prefer move assignment for rvalue/xvalue sources.
    const compiler::parse::FunctionDecl* chosen = findSpecialSingleParamOp(sd, false, "operator=", preferMove);
    if (chosen != nullptr) {
        if (chosen->params[0].richType.isReference) {
            emitDirectAssignCall(abi_, chosen, std::move(dstPtr), std::move(srcPtr), outStmts);
            return;
        }
        compiler::parse::Type valT {};
        valT.base       = compiler::parse::BaseTypeKind::Struct;
        valT.structName = sd->qualifiedName;
        ByValAssignCtx bCtx {};
        bCtx.state      = this;
        bCtx.abi        = &abi_;
        bCtx.sd         = sd;
        bCtx.chosen     = chosen;
        bCtx.tmpSlot    = declareLocal("__sass_tmp_" + std::to_string(func_.localTypes.size()), valT);
        bCtx.preferMove = preferMove;
        bCtx.outStmts   = &outStmts;
        emitByValueAssignCall(bCtx, std::move(dstPtr), std::move(srcPtr));
        return;
    }
    if (!abi_.isNonTrivialForCalls(sd, &tu_)) {
        emitCopyBytes(std::move(dstPtr), std::move(srcPtr), sd->sizeBytes, outStmts);
        return;
    }
    const compiler::parse::Type ptrT = makeClassU64Type();
    const uint32_t dstSlot           = declareLocal("__sass_dst_" + std::to_string(func_.localTypes.size()), ptrT);
    const uint32_t srcSlot           = declareLocal("__sass_src_" + std::to_string(func_.localTypes.size()), ptrT);
    outStmts.push_back(makePtrSlotDecl(dstSlot, std::move(dstPtr)));
    outStmts.push_back(makePtrSlotDecl(srcSlot, std::move(srcPtr)));
    MemberCopyCtx ctx {};
    ctx.state      = this;
    ctx.tu         = &tu_;
    ctx.abi        = &abi_;
    ctx.dstSlot    = dstSlot;
    ctx.srcSlot    = srcSlot;
    ctx.preferMove = preferMove;
    ctx.outStmts   = &outStmts;
    emitMemberwiseAssignBases(ctx, sd);
    emitMemberwiseAssignFields(ctx, sd);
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
            if (cur->isUnion || !isStructNonPtrField(field)) {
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

} // namespace detail

} // namespace compiler::hir
/// @endcond
