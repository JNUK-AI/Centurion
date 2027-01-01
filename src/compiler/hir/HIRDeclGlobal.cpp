/**
 * @file HIRDeclGlobal.cpp
 * @brief Static global variable layout, encoding, and dynamic global initialiser lowering.
 */
#include "HIRDeclInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

bool lookupStaticSymbol(const ModuleLowerCtx& ctx, const std::string& name, bool isFnHint, std::string& outSym)
{
    if (isFnHint || (!ctx.globalSymbols.contains(name))) {
        const decltype((ctx.module->mangledSymbols).end()) mit = ctx.module->mangledSymbols.find(name);
        if (mit != ctx.module->mangledSymbols.end()) {
            outSym = mit->second;
            return true;
        }
    }
    const decltype((ctx.globalSymbols).end()) git = ctx.globalSymbols.find(name);
    if (git != ctx.globalSymbols.end()) {
        outSym = git->second;
        return true;
    }
    return false;
}

bool resolveStaticRefOperand(
    const ModuleLowerCtx& ctx, const compiler::parse::Expr* expr, bool requireFnOrArr, std::string& outSym)
{
    const bool isFnKind = (expr->richType.base == compiler::parse::BaseTypeKind::Function);
    if (requireFnOrArr && (!isFnKind) && (!expr->richType.isArray())) {
        return false;
    }
    const auto* dref = dynamic_cast<const compiler::parse::DeclRefExpr*>(expr);
    if (dref != nullptr) {
        return lookupStaticSymbol(ctx, dref->name, isFnKind, outSym);
    }
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr);
    if (qref != nullptr) {
        return lookupStaticSymbol(ctx, qref->resolvedQualifiedName, isFnKind, outSym);
    }
    return false;
}

bool resolveStaticAddrExpr(
    const ModuleLowerCtx& ctx, const compiler::parse::Expr* expr, std::string& outSym, int64_t& outAddend)
{
    if (expr == nullptr) {
        return false;
    }
    outAddend      = 0;
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if ((un != nullptr) && (un->op == compiler::parse::UnaryOp::AddressOf)) {
        return (un->operand != nullptr) && resolveStaticRefOperand(ctx, un->operand, false, outSym);
    }
    return resolveStaticRefOperand(ctx, expr, true, outSym);
}

bool isBasicLiteralExpr(const compiler::parse::Expr* expr)
{
    return (dynamic_cast<const compiler::parse::IntLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::FloatLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::BoolLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::StringLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::NullLiteralExpr*>(expr) != nullptr) || expr->hasConstValue;
}

bool isStaticLiteralExpr(const ModuleLowerCtx& ctx, const compiler::parse::Expr* expr, bool allowAddrReloc)
{
    if ((expr == nullptr) || isBasicLiteralExpr(expr)) {
        return true;
    }
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if ((un != nullptr) && (un->op == compiler::parse::UnaryOp::Negate)) {
        return (dynamic_cast<const compiler::parse::IntLiteralExpr*>(un->operand) != nullptr)
            || (dynamic_cast<const compiler::parse::FloatLiteralExpr*>(un->operand) != nullptr);
    }
    if (allowAddrReloc) {
        std::string relSym;
        int64_t relAddend = 0;
        return resolveStaticAddrExpr(ctx, expr, relSym, relAddend);
    }
    return false;
}

uint64_t computeGlobalArrayCount(const compiler::parse::TranslationUnit& tu, const compiler::parse::Type& gvType)
{
    if (gvType.isReference || (gvType.arrayLength == 0u)) {
        return 1u;
    }
    if ((tu.typeSystem == nullptr) || (!gvType.canonicalType.isValid())) {
        return gvType.arrayLength;
    }
    uint64_t totalCount           = 1u;
    bool walkedCanonical          = false;
    bool first                    = true;
    compiler::parse::QualType cur = gvType.canonicalType;
    while (cur.isValid() && (tu.typeSystem->kindOf(cur) == compiler::parse::TypeNodeKind::Array)) {
        walkedCanonical                          = true;
        const compiler::parse::TypeNode& arrNode = tu.typeSystem->nodeOf(cur.id);
        const uint64_t fallbackDim               = first ? gvType.arrayLength : 1u;
        const uint64_t dim                       = (arrNode.arrayLength > 0u) ? arrNode.arrayLength : fallbackDim;
        if (dim > 0u) {
            totalCount *= dim;
        }
        cur   = arrNode.elementType;
        first = false;
    }
    return walkedCanonical ? totalCount : gvType.arrayLength;
}

bool resolveSubscriptIndexAndSize(const compiler::parse::TranslationUnit& tu, const compiler::parse::SubscriptExpr* sub,
    int64_t& outIdx, uint64_t& outElemSz)
{
    outIdx = 0;
    if (sub->index != nullptr) {
        const auto* il = dynamic_cast<const compiler::parse::IntLiteralExpr*>(sub->index);
        if (il != nullptr) {
            outIdx = il->value;
        } else if (sub->index->hasConstValue) {
            outIdx = sub->index->constValue;
        } else {
            // Non-constant index leaves offset at zero.
        }
    }
    if ((sub->richType.base == compiler::parse::BaseTypeKind::Struct) && (sub->richType.pointerDepth == 0u)) {
        const compiler::parse::StructDecl* sd = compiler::hir::detail::findStructDecl(tu, sub->richType.structName);
        outElemSz                             = (sd != nullptr) ? sd->sizeBytes : 0u;
    } else {
        outElemSz = sub->richType.scalarSizeBytes();
    }
    return true;
}

bool resolveStaticRefReloc(
    const ModuleLowerCtx& ctx, const compiler::parse::GlobalVarDecl* gv, std::string& outSym, int64_t& outAddend)
{
    if ((!gv->type.isReference) || (gv->initializer == nullptr)) {
        return false;
    }
    const compiler::parse::Expr* refBase = gv->initializer;
    int64_t refIdx                       = 0;
    uint64_t refElemSz                   = 0u;
    const auto* sub                      = dynamic_cast<const compiler::parse::SubscriptExpr*>(gv->initializer);
    if (sub != nullptr) {
        refBase = sub->base;
        resolveSubscriptIndexAndSize(*ctx.tu, sub, refIdx, refElemSz);
    }
    std::string refName;
    const auto* dref = dynamic_cast<const compiler::parse::DeclRefExpr*>(refBase);
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(refBase);
    if (dref != nullptr) {
        refName = dref->name;
    } else if (qref != nullptr) {
        refName = qref->resolvedQualifiedName;
    } else {
        return false;
    }
    const decltype((ctx.globalSymbols).end()) git = ctx.globalSymbols.find(refName);
    if (git == ctx.globalSymbols.end()) {
        return false;
    }
    outSym    = git->second;
    outAddend = refIdx * static_cast<int64_t>(refElemSz);
    return true;
}

uint64_t encodeFloatBits(double value, uint64_t width)
{
    if (width == 4u) {
        return static_cast<uint64_t>(std::bit_cast<uint32_t>(static_cast<float>(value)));
    }
    return std::bit_cast<uint64_t>(value);
}

uint64_t decodeScalarExprValue(const compiler::parse::Expr* expr, uint64_t width)
{
    if (expr == nullptr) {
        return 0ULL;
    }
    const auto* il = dynamic_cast<const compiler::parse::IntLiteralExpr*>(expr);
    if (il != nullptr) {
        return static_cast<uint64_t>(il->value);
    }
    const auto* fl = dynamic_cast<const compiler::parse::FloatLiteralExpr*>(expr);
    if (fl != nullptr) {
        return encodeFloatBits(fl->value, width);
    }
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if ((un != nullptr) && (un->op == compiler::parse::UnaryOp::Negate)) {
        const auto* negIl = dynamic_cast<const compiler::parse::IntLiteralExpr*>(un->operand);
        if (negIl != nullptr) {
            return static_cast<uint64_t>(-negIl->value);
        }
        const auto* negFl = dynamic_cast<const compiler::parse::FloatLiteralExpr*>(un->operand);
        return (negFl != nullptr) ? encodeFloatBits(-negFl->value, width) : 0ULL;
    }
    const auto* bl = dynamic_cast<const compiler::parse::BoolLiteralExpr*>(expr);
    if (bl != nullptr) {
        return bl->value ? 1ULL : 0ULL;
    }
    if (dynamic_cast<const compiler::parse::NullLiteralExpr*>(expr) != nullptr) {
        return 0ULL;
    }
    return expr->hasConstValue ? static_cast<uint64_t>(expr->constValue) : 0ULL;
}

void encodeGlobalScalar(const ModuleLowerCtx& ctx, HIRGlobal& hg, const compiler::parse::Expr* expr, uint64_t width)
{
    if (width == 8u) {
        std::string relSym;
        int64_t relAddend = 0;
        if (resolveStaticAddrExpr(ctx, expr, relSym, relAddend)) {
            hg.relocations.push_back(HIRDataReloc { hg.bytes.size(), std::move(relSym), relAddend });
            compiler::hir::detail::appendIntBytes(hg.bytes, 0ULL, 8u);
            return;
        }
    }
    compiler::hir::detail::appendIntBytes(hg.bytes, decodeScalarExprValue(expr, width), width);
}

bool isAllZeroBytes(const std::vector<uint8_t>& bytes)
{
    for (const uint8_t byteVal : bytes) {
        if (byteVal != 0u) {
            return false;
        }
    }
    return true;
}

void assignGlobalLinkage(const compiler::parse::GlobalVarDecl* gv, HIRGlobal& hg)
{
    const bool isTuLocal = (hg.symbolName.find("__lambda_") != std::string::npos)
        || (hg.symbolName.find("__local_") != std::string::npos);
    if ((gv->isStatic && (!gv->isWeak)) || isTuLocal) {
        // [ISO/IEC 14882:2024 §6.6/3, §7.5.5] Static and TU-local globals have internal linkage.
        hg.isLocal = true;
    } else if (gv->isWeak || gv->isInline) {
        // [ISO/IEC 14882:2024 §9.2.8] Inline and weak globals use COMDAT weak linkage.
        hg.isWeak      = true;
        hg.comdatGroup = hg.symbolName;
    } else if ((gv->isConstexpr || gv->type.isConst) && (!gv->isExtern) && (!gv->hasExplicitExtern)) {
        // [ISO/IEC 14882:2024 §6.6/3] Non-inline const/constexpr globals have internal linkage.
        hg.isLocal = true;
    } else {
        // External linkage.
    }
}

void fillGlobalDataBytes(const ModuleLowerCtx& ctx, const compiler::parse::GlobalVarDecl* gv, uint64_t elemSz,
    uint64_t totalSz, HIRGlobal& hg)
{
    const auto* sl = dynamic_cast<const compiler::parse::StringLiteralExpr*>(gv->initializer);
    if (sl != nullptr) {
        hg.bytes.assign(sl->value.begin(), sl->value.end());
        hg.bytes.push_back(0u);
        hg.sizeBytes = std::max<uint64_t>(hg.sizeBytes, hg.bytes.size());
        hg.bytes.resize(hg.sizeBytes, 0u);
        return;
    }
    if (gv->initializer != nullptr) {
        encodeGlobalScalar(ctx, hg, gv->initializer, totalSz);
        return;
    }
    for (const compiler::parse::Expr* elem : gv->initValues) {
        encodeGlobalScalar(ctx, hg, elem, elemSz);
    }
    if (hg.bytes.size() < totalSz) {
        hg.bytes.resize(totalSz, 0u);
    }
}

bool isPolymorphicGlobalStruct(const compiler::parse::TranslationUnit& tu, const compiler::parse::GlobalVarDecl* gv,
    const compiler::parse::StructDecl* gvSd)
{
    if ((gv->type.base != compiler::parse::BaseTypeKind::Struct) || gv->type.isReference || gv->type.isPointer()) {
        return false;
    }
    const compiler::parse::StructDecl* elemSd = (gvSd != nullptr) ? gvSd : findStructDecl(tu, gv->type.structName);
    return structNeedsVptrInit(tu, elemSd, 0);
}

bool isGlobalDynamicInit(const ModuleLowerCtx& ctx, const compiler::parse::GlobalVarDecl* gv,
    const compiler::parse::StructDecl* gvSd, bool allowAddrReloc)
{
    if (gv->hasConstInitBytes) {
        return false;
    }
    if ((gv->resolvedCtorDecl != nullptr) || ((gvSd != nullptr) && gvSd->hasDestructor)
        || isPolymorphicGlobalStruct(*ctx.tu, gv, gvSd)) {
        return true;
    }
    if ((gv->initializer != nullptr) && (!isStaticLiteralExpr(ctx, gv->initializer, allowAddrReloc))) {
        return true;
    }
    for (const compiler::parse::Expr* elem : gv->initValues) {
        if (!isStaticLiteralExpr(ctx, elem, allowAddrReloc)) {
            return true;
        }
    }
    return false;
}

struct GlobalLayoutInfo {
    uint64_t elemSz { 0u };
    uint64_t align { 0u };
    uint64_t totalSz { 0u };
    const compiler::parse::StructDecl* gvSd { nullptr };
};

GlobalLayoutInfo computeGlobalLayout(
    const compiler::parse::TranslationUnit& tu, const compiler::parse::GlobalVarDecl* gv)
{
    GlobalLayoutInfo info {};
    info.elemSz = gv->type.isReference ? 8u : gv->type.scalarSizeBytes();
    info.align  = gv->type.isReference ? 8u : gv->type.scalarAlignBytes();
    if ((!gv->type.isReference) && (gv->type.base == compiler::parse::BaseTypeKind::Struct)
        && (gv->type.pointerDepth == 0u)) {
        info.gvSd = compiler::hir::detail::findStructDecl(tu, gv->type.structName);
        if (info.gvSd != nullptr) {
            info.elemSz = info.gvSd->sizeBytes;
            info.align  = info.gvSd->alignBytes;
        }
    }
    info.totalSz = info.elemSz * computeGlobalArrayCount(tu, gv->type);
    return info;
}

bool isZeroTlsGlobalInit(const compiler::parse::GlobalVarDecl* gv, bool isDynamic)
{
    if ((!gv->isThreadLocal) || (gv->initializer == nullptr) || isDynamic) {
        return false;
    }
    const auto* tlsZeroInt = dynamic_cast<const compiler::parse::IntLiteralExpr*>(gv->initializer);
    return (gv->initializer->hasConstValue && (gv->initializer->constValue == 0))
        || ((tlsZeroInt != nullptr) && (tlsZeroInt->value == 0));
}

bool allowsStaticAddrReloc(const compiler::parse::GlobalVarDecl* gv, const GlobalLayoutInfo& info)
{
    const bool isPtrOrFn = gv->type.isPointer() || (gv->type.base == compiler::parse::BaseTypeKind::Function)
        || (gv->type.isArray() && (info.elemSz == 8u));
    return (info.gvSd == nullptr) && (!gv->isThreadLocal) && isPtrOrFn;
}

SectionKind chooseGlobalDataSection(const compiler::parse::GlobalVarDecl* gv)
{
    if (gv->isThreadLocal) {
        return SectionKind::TData;
    }
    return (gv->isConstexpr || gv->type.isConst) ? SectionKind::Rodata : SectionKind::Data;
}

bool isZeroInitGlobal(const compiler::parse::GlobalVarDecl* gv, bool isDynamic)
{
    const bool noInit       = (gv->initializer == nullptr) && gv->initValues.empty() && (!gv->hasConstInitBytes);
    const bool constAllZero = gv->hasConstInitBytes && isAllZeroBytes(gv->constInitBytes);
    return noInit || isDynamic || isZeroTlsGlobalInit(gv, isDynamic) || constAllZero;
}

void emitGlobalRefArrayTemp(DynInitCtx& dCtx, const compiler::parse::Type& refObjT,
    const compiler::parse::CastExpr* initCast, const std::string& backingSym)
{
    compiler::parse::Type elemT = refObjT;
    if (elemT.canonicalType.isValid() && (dCtx.modCtx->tu->typeSystem != nullptr)
        && (dCtx.modCtx->tu->typeSystem->kindOf(elemT.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
        elemT = dCtx.modCtx->tu->typeSystem->toLegacyType(
            dCtx.modCtx->tu->typeSystem->nodeOf(elemT.canonicalType.id).elementType);
    } else {
        elemT.arrayLength      = 0u;
        elemT.isUnboundedArray = false;
        elemT.canonicalType    = compiler::parse::QualType {};
    }
    if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && (!elemT.isPointer()) && (!elemT.isReference)) {
        dCtx.state->emitCopyBytes(makeGlobalAddrExpr(backingSym, false), dCtx.state->lowerStructAddr(initCast->expr),
            std::max<uint64_t>(1u, dCtx.state->sizeOfType(elemT)), dCtx.initFn->body);
        return;
    }
    auto st       = std::make_unique<HIRStoreMemExpr>();
    st->type      = elemT.toTypeKind();
    st->richType  = elemT;
    st->address   = makeGlobalAddrExpr(backingSym, false);
    st->value     = dCtx.state->wrapImplicitCast(dCtx.state->lowerExpr(initCast->expr), elemT);
    st->sizeBytes = compiler::hir::detail::clampStoreWidth(elemT.scalarSizeBytes());
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(st)));
}

void emitGlobalRefStructTemp(DynInitCtx& dCtx, const compiler::parse::Type& refObjT,
    const compiler::parse::CastExpr* initCast, const std::string& backingSym)
{
    const compiler::parse::StructDecl* tmpSd
        = compiler::hir::detail::findStructDecl(*dCtx.modCtx->tu, refObjT.structName);
    if (tmpSd == nullptr) {
        return;
    }
    const compiler::parse::Type ptrT = compiler::hir::detail::makeDeclU64Type();
    const uint32_t bgSlot
        = dCtx.state->declareLocal("__gref_tmp_" + std::to_string(dCtx.initFn->localTypes.size()), ptrT);
    auto saveBg         = std::make_unique<HIRVarDeclStmt>();
    saveBg->type        = compiler::parse::TypeKind::Int64;
    saveBg->richType    = ptrT;
    saveBg->localIndex  = bgSlot;
    saveBg->initializer = makeGlobalAddrExpr(backingSym, false);
    dCtx.initFn->body.push_back(std::move(saveBg));
    compiler::parse::MemberInit synMi;
    synMi.memberName = tmpSd->qualifiedName;
    synMi.value      = initCast->expr;
    synMi.args.push_back(initCast->expr);
    const compiler::parse::FunctionDecl* ctor = compiler::hir::detail::findMatchingBaseCtorDecl(tmpSd, &synMi);
    if (ctor == nullptr) {
        dCtx.state->emitAggregateInitToPtr(tmpSd, bgSlot, { initCast->expr }, dCtx.initFn->body);
        return;
    }
    std::unique_ptr<HIRCallExpr> ccall = compiler::hir::detail::makeDeclVoidCall(
        dCtx.modCtx->abi->mangleCtorSymbol(*ctor, CtorDtorVariant::Complete), makeGlobalAddrExpr(backingSym, false));
    if (!ctor->params.empty()) {
        const compiler::hir::detail::CallABICtx aCtx { dCtx.state, dCtx.modCtx->abi, dCtx.modCtx->tu };
        compiler::hir::detail::appendCallArgWithDeclABI(*ccall, aCtx, initCast->expr, ctor, 0u);
    }
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(ccall)));
}

void emitGlobalRefLifetimeTemp(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::CastExpr* initCast)
{
    // [ISO/IEC 14882:2024 §6.7.7/6] Lifetime-extend namespace-scope reference temporary in static storage.
    compiler::parse::Type refObjT = gv->type;
    refObjT.isReference           = false;
    refObjT.isRvalueRef           = false;
    const std::string backingSym  = "__ref_tmp_" + gv->qualifiedName;
    HIRGlobal backing;
    backing.symbolName = backingSym;
    backing.section    = SectionKind::Bss;
    backing.sizeBytes  = std::max<uint64_t>(1u, dCtx.state->sizeOfType(refObjT));
    backing.alignBytes = 8u;
    backing.isLocal    = true;
    dCtx.modCtx->module->globals.push_back(std::move(backing));
    if (refObjT.isArray()) {
        emitGlobalRefArrayTemp(dCtx, refObjT, initCast, backingSym);
    } else {
        emitGlobalRefStructTemp(dCtx, refObjT, initCast, backingSym);
    }
    auto bindSt       = std::make_unique<HIRStoreMemExpr>();
    bindSt->type      = compiler::parse::TypeKind::Int64;
    bindSt->richType  = gv->type;
    bindSt->address   = makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal);
    bindSt->value     = makeGlobalAddrExpr(backingSym, false);
    bindSt->sizeBytes = 8u;
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(bindSt)));
}

size_t findDesignatedFieldIndex(const compiler::parse::StructDecl* gvSd, const compiler::parse::GlobalVarDecl* gv,
    size_t idx, size_t& fieldCursor, bool& outOk)
{
    outOk = true;
    if ((idx >= gv->initDesignators.size()) || gv->initDesignators[idx].empty()) {
        const size_t fi = fieldCursor;
        ++fieldCursor;
        return fi;
    }
    for (size_t k = 0u; k < gvSd->fields.size(); ++k) {
        if (gvSd->fields[k].name == gv->initDesignators[idx]) {
            fieldCursor = k + 1u;
            return k;
        }
    }
    outOk = false;
    return idx;
}

struct GlobalArrayFieldArg {
    const compiler::parse::GlobalVarDecl* gv { nullptr };
    uint32_t gDstSlot { 0u };
    const compiler::parse::StructField* field { nullptr };
    size_t* idx { nullptr };
};

void emitGlobalStructArrayField(DynInitCtx& dCtx, const GlobalArrayFieldArg& arg)
{
    const auto* subIl = dynamic_cast<const compiler::parse::InitListExpr*>(arg.gv->initValues[*arg.idx]);
    if (subIl != nullptr) {
        const DynArrayInitSpec aSpec { &arg.field->type, arg.gDstSlot, arg.field->offsetBytes, &subIl->elements, false,
            arg.gv };
        emitDynamicGlobalArrayElems(dCtx, aSpec);
        return;
    }
    const size_t avail = arg.gv->initValues.size() - *arg.idx;
    const size_t maxAi = std::min(arg.field->type.arrayLength, avail);
    std::vector<compiler::parse::Expr*> slice;
    for (size_t ai = 0u; ai < maxAi; ++ai) {
        const size_t cur = *arg.idx + ai;
        if ((ai > 0u) && (cur < arg.gv->initDesignators.size()) && !arg.gv->initDesignators[cur].empty()) {
            break;
        }
        slice.push_back(arg.gv->initValues[cur]);
    }
    const DynArrayInitSpec aSpec { &arg.field->type, arg.gDstSlot, arg.field->offsetBytes, &slice, false, arg.gv };
    emitDynamicGlobalArrayElems(dCtx, aSpec);
    if (slice.size() > 1u) {
        *arg.idx += slice.size() - 1u;
    }
}

void emitOneGlobalStructField(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, uint32_t gDstSlot,
    const compiler::parse::StructField& field, compiler::parse::Expr* initExpr)
{
    (void)gv;
    const compiler::parse::Type ptrT   = compiler::hir::detail::makeDeclU64Type();
    std::unique_ptr<HIRExpr> fieldAddr = dCtx.state->adjustPtrStatic(
        compiler::hir::detail::makeDeclLocalRef(gDstSlot, ptrT), static_cast<int64_t>(field.offsetBytes), false);
    if ((field.type.base == compiler::parse::BaseTypeKind::Struct) && (!field.type.isPointer())
        && (!field.type.isReference) && (!field.type.isArray())) {
        dCtx.state->emitCopyBytes(std::move(fieldAddr), dCtx.state->lowerStructAddr(initExpr),
            dCtx.state->sizeOfType(field.type), dCtx.initFn->body);
        return;
    }
    auto st       = std::make_unique<HIRStoreMemExpr>();
    st->type      = field.type.toTypeKind();
    st->richType  = field.type;
    st->address   = std::move(fieldAddr);
    st->value     = dCtx.state->wrapImplicitCast(dCtx.state->lowerExpr(initExpr), field.type);
    st->sizeBytes = compiler::hir::detail::clampStoreWidth(field.type.scalarSizeBytes());
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(st)));
}

} // namespace

bool structNeedsVptrInit(const compiler::parse::TranslationUnit& tu, const compiler::parse::StructDecl* sd, int depth)
{
    if ((sd == nullptr) || (depth > 16)) {
        return false;
    }
    std::vector<const compiler::parse::StructDecl*> stack;
    stack.push_back(sd);
    std::unordered_set<const compiler::parse::StructDecl*> visited;
    visited.insert(sd);
    while (!stack.empty()) {
        const compiler::parse::StructDecl* cur = stack.back();
        stack.pop_back();
        if (cur->isPolymorphic || (!cur->virtualBases.empty())) {
            return true;
        }
        for (const compiler::parse::StructField& field : cur->fields) {
            if ((field.type.base != compiler::parse::BaseTypeKind::Struct) || field.type.isPointer()
                || field.type.isReference) {
                continue;
            }
            const compiler::parse::StructDecl* fSd = findStructDecl(tu, field.type.structName);
            if ((fSd != nullptr) && visited.insert(fSd).second) {
                stack.push_back(fSd);
            }
        }
    }
    return false;
}

struct GlobalSectionArg {
    const compiler::parse::GlobalVarDecl* gv { nullptr };
    const GlobalLayoutInfo* info { nullptr };
    std::string staticRefTargetSym;
    int64_t staticRefAddend { 0 };
    bool hasStaticRefRel { false };
    bool constPoly { false };
    bool isDynamic { false };
};

void assignGlobalSectionAndBytes(ModuleLowerCtx& ctx, const GlobalSectionArg& arg, HIRGlobal& hg)
{
    const compiler::parse::GlobalVarDecl* gv = arg.gv;
    if (isZeroInitGlobal(gv, arg.isDynamic)) {
        hg.section = gv->isThreadLocal ? SectionKind::TBss : SectionKind::Bss;
        if (arg.isDynamic) {
            ctx.dynamicGlobals.push_back(gv);
        }
    } else if (gv->hasConstInitBytes) {
        const SectionKind polySec = gv->isThreadLocal ? SectionKind::TData : SectionKind::Data;
        hg.section                = arg.constPoly ? polySec : chooseGlobalDataSection(gv);
        hg.bytes                  = gv->constInitBytes;
        hg.bytes.resize(std::max<uint64_t>(hg.bytes.size(), arg.info->totalSz), 0u);
        if (arg.constPoly) {
            ctx.dynamicGlobals.push_back(gv);
        }
    } else if (arg.hasStaticRefRel) {
        hg.section = SectionKind::Data;
        hg.bytes.assign(8u, 0u);
        hg.relocations.push_back(HIRDataReloc { 0u, arg.staticRefTargetSym, arg.staticRefAddend });
    } else {
        hg.section = chooseGlobalDataSection(gv);
        fillGlobalDataBytes(ctx, gv, arg.info->elemSz, arg.info->totalSz, hg);
    }
    if ((!hg.relocations.empty()) && (hg.section == SectionKind::Rodata)) {
        hg.section = SectionKind::Data;
    }
}

void lowerOneGlobalVar(ModuleLowerCtx& ctx, const compiler::parse::GlobalVarDecl* gv)
{
    ctx.globalSymbols[gv->qualifiedName] = gv->qualifiedName;
    ctx.globalSymbols[gv->name]          = gv->qualifiedName;
    if (gv->isExtern) {
        if (gv->isWeak) {
            ctx.module->weakUndefSymbols.push_back(gv->qualifiedName);
        }
        return;
    }
    const GlobalLayoutInfo info = computeGlobalLayout(*ctx.tu, gv);
    GlobalSectionArg sArg {};
    sArg.gv              = gv;
    sArg.info            = &info;
    sArg.hasStaticRefRel = resolveStaticRefReloc(ctx, gv, sArg.staticRefTargetSym, sArg.staticRefAddend);
    sArg.constPoly       = gv->hasConstInitBytes && isPolymorphicGlobalStruct(*ctx.tu, gv, info.gvSd);
    sArg.isDynamic
        = (!sArg.hasStaticRefRel) && isGlobalDynamicInit(ctx, gv, info.gvSd, allowsStaticAddrReloc(gv, info));

    HIRGlobal hg;
    hg.symbolName         = gv->qualifiedName;
    hg.sizeBytes          = info.totalSz;
    hg.alignBytes         = info.align;
    hg.isHiddenVisibility = gv->isHiddenVisibility;
    assignGlobalLinkage(gv, hg);
    assignGlobalSectionAndBytes(ctx, sArg, hg);
    ctx.module->globals.push_back(std::move(hg));
}

std::unique_ptr<HIRGlobalAddrExpr> makeGlobalAddrExpr(const std::string& sym, bool isThreadLocal)
{
    auto addr           = std::make_unique<HIRGlobalAddrExpr>();
    addr->type          = compiler::parse::TypeKind::Int64;
    addr->richType      = compiler::hir::detail::makeDeclU64Type();
    addr->symbolName    = sym;
    addr->isThreadLocal = isThreadLocal;
    return addr;
}

void emitDynamicGlobalCtor(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv)
{
    std::unique_ptr<HIRCallExpr> ccall = compiler::hir::detail::makeDeclVoidCall(
        dCtx.modCtx->abi->mangleCtorSymbol(*gv->resolvedCtorDecl, CtorDtorVariant::Complete),
        makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal));
    const compiler::hir::detail::CallABICtx aCtx { dCtx.state, dCtx.modCtx->abi, dCtx.modCtx->tu };
    if (gv->initializer != nullptr) {
        compiler::hir::detail::appendCallArgWithDeclABI(*ccall, aCtx, gv->initializer, gv->resolvedCtorDecl, 0u);
    } else {
        for (size_t ai = 0u; ai < gv->initValues.size(); ++ai) {
            compiler::hir::detail::appendCallArgWithDeclABI(*ccall, aCtx, gv->initValues[ai], gv->resolvedCtorDecl, ai);
        }
    }
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(ccall)));
}

/**
 * @brief Bind a global reference by address before applying any value conversion [dcl.init.ref].
 * @param dCtx Dynamic initialisation context.
 * @param gv Global declaration with an initialiser.
 * @return Address of the referenced object or converted scalar value.
 * @satisfies REQ-CPP23-6.9.3.2-01-L05
 */
std::unique_ptr<HIRExpr> lowerGlobalInitialiser(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv)
{
    if (gv->type.isReference && gv->initializer->isLValue) {
        return dCtx.state->adjustStructPtrConversion(
            dCtx.state->lowerLValueAddr(gv->initializer), gv->initializer->richType, gv->type, false);
    }
    return dCtx.state->wrapImplicitCast(dCtx.state->lowerExpr(gv->initializer), gv->type);
}

void emitGlobalDirectInit(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* gvSd)
{
    const auto* initCast = dynamic_cast<const compiler::parse::CastExpr*>(gv->initializer);
    const bool isRefTemp = gv->type.isReference && (initCast != nullptr) && (initCast->expr != nullptr)
        && (!initCast->richType.isReference) && (!initCast->richType.isPointer())
        && (initCast->richType.isArray() || (initCast->richType.base == compiler::parse::BaseTypeKind::Struct));
    if (isRefTemp) {
        emitGlobalRefLifetimeTemp(dCtx, gv, initCast);
        return;
    }
    if ((gvSd != nullptr) && (!gv->type.isReference) && (!gv->type.isArray())) {
        dCtx.state->emitCopyBytes(makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal),
            dCtx.state->lowerStructAddr(gv->initializer), gvSd->sizeBytes, dCtx.initFn->body);
        return;
    }
    auto st       = std::make_unique<HIRStoreMemExpr>();
    st->type      = gv->type.toTypeKind();
    st->richType  = gv->type;
    st->address   = makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal);
    st->value     = lowerGlobalInitialiser(dCtx, gv);
    st->sizeBytes = compiler::hir::detail::clampStoreWidth(gv->type.scalarSizeBytes());
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(st)));
}

void emitDynamicGlobalArrayElems(DynInitCtx& dCtx, const DynArrayInitSpec& spec)
{
    compiler::parse::Type elemT = *spec.arrType;
    elemT.arrayLength           = 0u;
    elemT.canonicalType         = compiler::parse::QualType {};
    const uint64_t elemSz       = std::max<uint64_t>(1u, dCtx.state->sizeOfType(elemT));
    const size_t maxCount       = (spec.arrType->arrayLength == 0u)
              ? spec.elems->size()
              : std::min<size_t>(spec.elems->size(), spec.arrType->arrayLength);
    for (size_t idx = 0u; idx < maxCount; ++idx) {
        std::unique_ptr<HIRExpr> basePtr  = spec.useGlobalAddr
             ? std::unique_ptr<HIRExpr>(makeGlobalAddrExpr(spec.gv->qualifiedName, spec.gv->isThreadLocal))
             : std::unique_ptr<HIRExpr>(
                  compiler::hir::detail::makeDeclLocalRef(spec.baseSlot, compiler::hir::detail::makeDeclU64Type()));
        std::unique_ptr<HIRExpr> elemAddr = dCtx.state->adjustPtrStatic(
            std::move(basePtr), static_cast<int64_t>(spec.baseOffset + (idx * elemSz)), false);
        if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && (!elemT.isPointer()) && (!elemT.isReference)) {
            dCtx.state->emitCopyBytes(
                std::move(elemAddr), dCtx.state->lowerStructAddr((*spec.elems)[idx]), elemSz, dCtx.initFn->body);
        } else {
            auto st       = std::make_unique<HIRStoreMemExpr>();
            st->type      = elemT.toTypeKind();
            st->richType  = elemT;
            st->address   = std::move(elemAddr);
            st->value     = dCtx.state->wrapImplicitCast(dCtx.state->lowerExpr((*spec.elems)[idx]), elemT);
            st->sizeBytes = compiler::hir::detail::clampStoreWidth(elemT.scalarSizeBytes());
            dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(st)));
        }
    }
}

bool tryEmitGlobalSingleSameStructBrace(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* gvSd)
{
    if ((gv->initValues.size() != 1u) || (gv->initValues[0] == nullptr)) {
        return false;
    }
    if (!gv->initDesignators.empty() && !gv->initDesignators[0].empty()) {
        return false;
    }
    const compiler::parse::Expr* initExpr = gv->initValues[0];
    const compiler::parse::Type& initT    = initExpr->richType;
    if ((initT.base != compiler::parse::BaseTypeKind::Struct) || initT.isPointer() || initT.isArray()
        || (initT.structName != gv->type.structName)) {
        return false;
    }
    std::unique_ptr<HIRExpr> dst = makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal);
    if (dCtx.modCtx->abi->isNonTrivialForCalls(gvSd, dCtx.modCtx->tu)) {
        const bool preferMove = !initExpr->isLValue || initExpr->richType.isRvalueRef;
        dCtx.state->emitStructCopyOrMove(
            gvSd, std::move(dst), dCtx.state->lowerStructAddr(initExpr), preferMove, dCtx.initFn->body);
    } else {
        dCtx.state->emitCopyBytes(
            std::move(dst), dCtx.state->lowerStructAddr(initExpr), gvSd->sizeBytes, dCtx.initFn->body);
    }
    return true;
}

void emitDynamicGlobalStructBrace(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* gvSd)
{
    if (tryEmitGlobalSingleSameStructBrace(dCtx, gv, gvSd)) {
        return;
    }
    const compiler::parse::Type ptrT = compiler::hir::detail::makeDeclU64Type();
    const uint32_t gDstSlot
        = dCtx.state->declareLocal("__ginit_dst_" + std::to_string(dCtx.initFn->localTypes.size()), ptrT);
    auto saveDst         = std::make_unique<HIRVarDeclStmt>();
    saveDst->type        = compiler::parse::TypeKind::Int64;
    saveDst->richType    = ptrT;
    saveDst->localIndex  = gDstSlot;
    saveDst->initializer = makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal);
    dCtx.initFn->body.push_back(std::move(saveDst));
    std::unordered_set<size_t> initializedFields;
    size_t fieldCursor = 0u;
    for (size_t idx = 0u; idx < gv->initValues.size(); ++idx) {
        bool ok         = true;
        const size_t fi = findDesignatedFieldIndex(gvSd, gv, idx, fieldCursor, ok);
        if (!ok) {
            continue;
        }
        if (fi >= gvSd->fields.size()) {
            break;
        }
        initializedFields.insert(fi);
        if (gvSd->fields[fi].type.isArray()) {
            emitGlobalStructArrayField(dCtx, GlobalArrayFieldArg { gv, gDstSlot, &gvSd->fields[fi], &idx });
        } else {
            emitOneGlobalStructField(dCtx, gv, gDstSlot, gvSd->fields[fi], gv->initValues[idx]);
        }
    }
    dCtx.state->emitStructDefaultMemberInits(gvSd, gDstSlot, 0u, initializedFields, true, dCtx.initFn->body, true);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
