/**
 * @file HIRStmtStatic.cpp
 * @brief Static local variable initialisation and guarded dynamic init lowering.
 */
#include "HIRStmtInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

void writeFloatBits(double value, uint64_t width, uint64_t& bits)
{
    if (width == 4u) {
        const float fv = static_cast<float>(value);
        uint32_t u32   = 0u;
        std::memcpy(&u32, &fv, sizeof(u32));
        bits = u32;
    } else {
        std::memcpy(&bits, &value, sizeof(bits));
    }
}

bool decodeStaticScalarBits(const compiler::parse::Expr* expr, uint64_t width, uint64_t& bits)
{
    const auto* il = dynamic_cast<const compiler::parse::IntLiteralExpr*>(expr);
    if (il != nullptr) {
        bits = static_cast<uint64_t>(il->value);
        return true;
    }
    const auto* bl = dynamic_cast<const compiler::parse::BoolLiteralExpr*>(expr);
    if (bl != nullptr) {
        bits = bl->value ? 1u : 0u;
        return true;
    }
    const auto* fl = dynamic_cast<const compiler::parse::FloatLiteralExpr*>(expr);
    if (fl != nullptr) {
        writeFloatBits(fl->value, width, bits);
        return true;
    }
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if (un != nullptr) {
        if (un->op == compiler::parse::UnaryOp::Negate) {
            const auto* uil = dynamic_cast<const compiler::parse::IntLiteralExpr*>(un->operand);
            if (uil != nullptr) {
                bits = static_cast<uint64_t>(-uil->value);
                return true;
            }
            const auto* ufl = dynamic_cast<const compiler::parse::FloatLiteralExpr*>(un->operand);
            if (ufl != nullptr) {
                writeFloatBits(-ufl->value, width, bits);
                return true;
            }
        }
    }
    if ((expr != nullptr) && expr->hasConstValue) {
        bits = static_cast<uint64_t>(expr->constValue);
        return true;
    }
    return false;
}

bool appendStaticScalar(std::vector<uint8_t>& outBytes, const compiler::parse::Expr* expr, uint64_t width)
{
    uint64_t bits = 0u;
    if (!decodeStaticScalarBits(expr, width, bits)) {
        return false;
    }
    for (uint64_t byteIdx = 0u; byteIdx < width; ++byteIdx) {
        outBytes.push_back(static_cast<uint8_t>((bits >> (byteIdx * 8u)) & 0xFFu));
    }
    return true;
}

void padOrTrimBytes(std::vector<uint8_t>& bytes, uint64_t targetSz)
{
    while (bytes.size() < targetSz) {
        bytes.push_back(0u);
    }
    if (bytes.size() > targetSz) {
        bytes.resize(targetSz);
    }
}

bool isWeakStaticOwnerFn(const compiler::parse::FunctionDecl* fn, bool fnIsLocal)
{
    // [Itanium C++ ABI §3.3.2] Emit weak COMDAT linkage for static locals and guards in weak functions.
    // @satisfies REQ-ITAN-3.3.2-02-L01
    if (fnIsLocal) {
        return false;
    }
    const bool isInlineOrConst = fn->isInline || fn->isConstexpr || fn->isConsteval;
    const bool isSpecial       = fn->isTemplateInstantiation || fn->isConstructor || fn->isDestructor;
    return fn->isWeak || isInlineOrConst || isSpecial || !fn->ownerStruct.empty();
}

const compiler::parse::StructDecl* resolveStaticAlignStruct(
    const compiler::parse::TranslationUnit& tu, const compiler::parse::Type& richType)
{
    if ((richType.base != compiler::parse::BaseTypeKind::Struct) || richType.isPointer() || richType.isReference) {
        return nullptr;
    }
    return findStructDecl(tu, richType.structName);
}

uint64_t computeStaticNaturalAlign(const compiler::parse::Type& richType, const compiler::parse::StructDecl* alignSd)
{
    if ((alignSd != nullptr) && (alignSd->alignBytes > 0u)) {
        return alignSd->alignBytes;
    }
    return std::max<uint64_t>(1u, richType.scalarAlignBytes());
}

bool staticStructNeedsVptrInit(const compiler::parse::TranslationUnit& tu, const compiler::parse::StructDecl* sd)
{
    if (sd == nullptr) {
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
            const bool isPlain = (field.type.base == compiler::parse::BaseTypeKind::Struct) && !field.type.isPointer()
                && !field.type.isReference;
            const compiler::parse::StructDecl* fSd = isPlain ? findStructDecl(tu, field.type.structName) : nullptr;
            if ((fSd != nullptr) && visited.insert(fSd).second) {
                stack.push_back(fSd);
            }
        }
    }
    return false;
}

void populateStaticStructMeta(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl,
    const compiler::parse::StructDecl* alignSd, StaticGlobalMeta& meta)
{
    const bool isStructOrArr = (varDecl->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !varDecl->richType.isPointer() && !varDecl->richType.isReference;
    meta.staticSd      = isStructValueType(varDecl->richType) ? alignSd : nullptr;
    meta.needsVptrInit = staticStructNeedsVptrInit(*ctx.tu, isStructOrArr ? alignSd : nullptr);
    if (meta.staticSd != nullptr) {
        meta.needsDtor      = meta.staticSd->hasDestructor && (meta.staticSd->destructor != nullptr);
        meta.hasDefaultCtor = ctx.symbols->contains(meta.staticSd->qualifiedName + "::__ctor#0");
        meta.hasNsdmi       = ctx.self->structHasAnyNsdmi(meta.staticSd);
    }
}

StaticGlobalMeta buildStaticGlobalMeta(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl)
{
    const compiler::parse::StructDecl* alignSd = resolveStaticAlignStruct(*ctx.tu, varDecl->richType);
    const uint64_t naturalAlign                = computeStaticNaturalAlign(varDecl->richType, alignSd);

    StaticGlobalMeta meta;
    meta.disambig    = (*ctx.staticLocalDisambig)[varDecl->name]++;
    meta.varSym      = ctx.abi->mangleStaticLocalSymbol(*ctx.activeFuncDecl, varDecl->name, meta.disambig);
    meta.guardSym    = ctx.abi->mangleGuardSymbol(*ctx.activeFuncDecl, varDecl->name, meta.disambig);
    meta.isTls       = varDecl->isThreadLocal;
    meta.bssSec      = meta.isTls ? SectionKind::TBss : SectionKind::Bss;
    meta.dataSec     = meta.isTls ? SectionKind::TData : SectionKind::Data;
    meta.rodataSec   = meta.isTls ? SectionKind::TData : SectionKind::Rodata;
    meta.objSz       = std::max<uint64_t>(1u, ctx.self->sizeOfType(varDecl->richType));
    meta.objAlign    = std::max<uint64_t>(naturalAlign, varDecl->alignAsBytes);
    meta.fnIsLocal   = ctx.activeFuncDecl->isStatic && ctx.activeFuncDecl->ownerStruct.empty();
    meta.fnIsWeak    = isWeakStaticOwnerFn(ctx.activeFuncDecl, meta.fnIsLocal);
    meta.varComdat   = meta.fnIsWeak ? meta.varSym : std::string {};
    meta.guardComdat = meta.fnIsWeak ? meta.guardSym : std::string {};

    (*ctx.staticLocalSymbols)[varDecl->name] = meta.varSym;
    populateStaticStructMeta(ctx, varDecl, alignSd, meta);
    return meta;
}

bool tryEmitStaticCharArray(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, const StaticGlobalMeta& meta)
{
    if (!varDecl->richType.isArray() || (varDecl->richType.pointerDepth != 0)) {
        return false;
    }
    const compiler::parse::BaseTypeKind base = varDecl->richType.base;
    if ((base != compiler::parse::BaseTypeKind::Int8) && (base != compiler::parse::BaseTypeKind::UInt8)
        && (base != compiler::parse::BaseTypeKind::Char8)) {
        return false;
    }
    const auto* sl = dynamic_cast<const compiler::parse::StringLiteralExpr*>(varDecl->initializer);
    if (sl == nullptr) {
        return false;
    }
    std::vector<uint8_t> initBytes(sl->value.begin(), sl->value.end());
    initBytes.push_back(0u);
    padOrTrimBytes(initBytes, meta.objSz);
    const SectionKind sec = varDecl->richType.isConst ? meta.rodataSec : meta.dataSec;
    pushStaticGlobal(*ctx.module, meta, sec, std::move(initBytes));
    return true;
}

bool tryEmitStaticArrayConst(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, const StaticGlobalMeta& meta,
    const std::vector<compiler::parse::Expr*>& elems)
{
    if (!varDecl->richType.isArray() || (varDecl->richType.pointerDepth != 0)) {
        return false;
    }
    compiler::parse::Type elemT = varDecl->richType;
    elemT.arrayLength           = 0;
    if (!elemT.isIntegral() && (elemT.base != compiler::parse::BaseTypeKind::Bool)) {
        return false;
    }
    const uint64_t elemW = std::max<uint64_t>(1u, varDecl->richType.scalarSizeBytes());
    std::vector<uint8_t> initBytes;
    initBytes.reserve(meta.objSz);
    for (const compiler::parse::Expr* el : elems) {
        if (!appendStaticScalar(initBytes, el, elemW)) {
            return false;
        }
    }
    padOrTrimBytes(initBytes, meta.objSz);
    const SectionKind sec = varDecl->richType.isConst ? meta.rodataSec : meta.dataSec;
    pushStaticGlobal(*ctx.module, meta, sec, std::move(initBytes));
    return true;
}

bool tryEmitStaticConstScalar(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl,
    const compiler::parse::Expr* initExpr, const StaticGlobalMeta& meta)
{
    std::vector<uint8_t> initBytes;
    const uint64_t width = std::max<uint64_t>(1u, std::min<uint64_t>(8u, meta.objSz));
    if (!appendStaticScalar(initBytes, initExpr, width)) {
        return false;
    }
    bool allZero = true;
    for (uint8_t b : initBytes) {
        if (b != 0u) {
            allZero = false;
            break;
        }
    }
    if (allZero) {
        pushStaticGlobal(*ctx.module, meta, meta.bssSec, {});
    } else {
        padOrTrimBytes(initBytes, meta.objSz);
        const SectionKind sec = varDecl->richType.isConst ? meta.rodataSec : meta.dataSec;
        pushStaticGlobal(*ctx.module, meta, sec, std::move(initBytes));
    }
    return true;
}

bool isConstStaticCandidate(const compiler::parse::VarDeclStmt* varDecl, const StaticGlobalMeta& meta)
{
    if ((varDecl->resolvedDecl != nullptr) || meta.needsDtor || meta.needsVptrInit) {
        return false;
    }
    return !meta.hasDefaultCtor && !meta.hasNsdmi;
}

bool tryEmitStaticConstInit(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, const StaticGlobalMeta& meta)
{
    if (!isConstStaticCandidate(varDecl, meta)) {
        return false;
    }
    if ((varDecl->initializer == nullptr) && varDecl->initValues.empty()) {
        pushStaticGlobal(*ctx.module, meta, meta.bssSec, {});
        return true;
    }
    if (varDecl->initializer == nullptr)
        return isSingleScalarBraceInit(varDecl) ? tryEmitStaticConstScalar(ctx, varDecl, varDecl->initValues[0], meta)
                                                : tryEmitStaticArrayConst(ctx, varDecl, meta, varDecl->initValues);
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(varDecl->initializer);
    if (il != nullptr) {
        if (il->elements.empty()) {
            pushStaticGlobal(*ctx.module, meta, meta.bssSec, {});
            return true;
        }
        return tryEmitStaticArrayConst(ctx, varDecl, meta, il->elements);
    }
    const bool scalarCandidate = varDecl->initValues.empty() && !varDecl->richType.isArray()
        && (varDecl->richType.base != compiler::parse::BaseTypeKind::Struct);
    return scalarCandidate ? tryEmitStaticConstScalar(ctx, varDecl, varDecl->initializer, meta) : false;
}

std::unique_ptr<HIRExpr> buildStaticGuardCondition(
    StmtCtx& ctx, const StaticGlobalMeta& meta, std::vector<std::unique_ptr<HIRStmt>>& outerThen)
{
    // [Itanium C++ ABI §3.3.2] Suppress __cxa_guard and atomic CAS when -fno-threadsafe-statics is active.
    // @satisfies REQ-ITAN-3.3.2-01-L01
    if (meta.isTls || ctx.abi->noThreadsafeStatics()) {
        return makeStmtTypedIntConst(1, makeI32Type());
    }
    if (ctx.abi->target().isFreestanding) {
        const uint32_t expSlot
            = ctx.self->declareLocal("__centurion_guard_exp_" + std::to_string(meta.disambig), makeStmtI64Type());
        outerThen.push_back(makeVarDecl(expSlot, makeStmtI64Type(), makeI64Const(0)));
        std::unique_ptr<HIRAtomicExpr> cas = std::make_unique<HIRAtomicExpr>();
        cas->type                          = compiler::parse::TypeKind::Bool;
        cas->richType                      = makeBoolType();
        cas->op                            = HIRAtomicOp::CompareExchange;
        cas->ptr                           = makeGlobalAddr(meta.guardSym, meta.isTls);
        cas->expectedPtr                   = makeAddrOfLocal(expSlot);
        cas->value                         = makeI64Const(2);
        cas->memoryOrder                   = 5;
        cas->sizeBytes                     = 8u;
        return cas;
    }
    std::unique_ptr<HIRCallExpr> acq = makeCall("__cxa_guard_acquire", makeI32Type());
    acq->args.push_back(makeGlobalAddr(meta.guardSym, meta.isTls));
    acq->callArgABIs.push_back(SysVParamABI {});
    return makeBinary(
        compiler::parse::BinaryOp::Ne, std::move(acq), makeStmtTypedIntConst(0, makeI32Type()), makeBoolType());
}

void emitStaticDynamicCtorCall(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, const StaticGlobalMeta& meta,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const std::string sym              = varDecl->resolvedDecl->isConstructor
                     ? ctx.abi->mangleCtorSymbol(*varDecl->resolvedDecl, CtorDtorVariant::Complete)
                     : ctx.abi->mangleItaniumSymbol(*varDecl->resolvedDecl);
    std::unique_ptr<HIRCallExpr> ccall = makeCall(sym, makeVoidType());
    ccall->args.push_back(makeGlobalAddr(meta.varSym, meta.isTls));
    ccall->callArgABIs.push_back(SysVParamABI {});
    if ((varDecl->initializer != nullptr) && !varDecl->resolvedDecl->params.empty()) {
        const compiler::parse::Type& pT = varDecl->resolvedDecl->params[0].richType;
        ccall->args.push_back(ctx.self->lowerArgForParam(varDecl->initializer, pT));
        ccall->callArgABIs.push_back(ctx.self->classifyCallArgABI(pT));
    } else if (!varDecl->initValues.empty()) {
        for (size_t ai = 0u; ai < varDecl->initValues.size(); ++ai) {
            if (ai < varDecl->resolvedDecl->params.size()) {
                const compiler::parse::Type& pT = varDecl->resolvedDecl->params[ai].richType;
                ccall->args.push_back(ctx.self->lowerArgForParam(varDecl->initValues[ai], pT));
                ccall->callArgABIs.push_back(ctx.self->classifyCallArgABI(pT));
            } else {
                ccall->args.push_back(ctx.self->lowerExpr(varDecl->initValues[ai]));
                ccall->callArgABIs.push_back(SysVParamABI {});
            }
        }
        for (size_t ai = varDecl->initValues.size(); ai < varDecl->resolvedDecl->params.size(); ++ai) {
            const compiler::parse::ParamDecl& pd = varDecl->resolvedDecl->params[ai];
            if (pd.defaultValue == nullptr) {
                break;
            }
            ccall->args.push_back(ctx.self->lowerArgForParam(pd.defaultValue, pd.richType));
            ccall->callArgABIs.push_back(ctx.self->classifyCallArgABI(pd.richType));
        }
    } else {
        // No explicit arguments beyond 'this'.
    }
    outStmts.push_back(makeStmtExprStmt(std::move(ccall)));
}

struct StaticElemTarget {
    uint64_t byteOff { 0u };
    compiler::parse::Type elemT;
    const compiler::parse::Expr* valExpr { nullptr };
};

void emitStaticDynamicElemInit(StmtCtx& ctx, const StaticGlobalMeta& meta, const StaticElemTarget& target,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const uint64_t elemSz = std::max<uint64_t>(1u, ctx.self->sizeOfType(target.elemT));
    if (isStructValueType(target.elemT)) {
        const compiler::parse::StructDecl* eSd = findStructDecl(*ctx.tu, target.elemT.structName);
        StructDestPair dsts {
            makePtrPlusOffset(makeGlobalAddr(meta.varSym, meta.isTls), target.byteOff, makeStmtU64Type()),
            makePtrPlusOffset(makeGlobalAddr(meta.varSym, meta.isTls), target.byteOff, makeStmtU64Type()), elemSz, false
        };
        emitStructInitToDest(ctx, eSd, target.valExpr, std::move(dsts), outStmts);
        return;
    }
    const uint8_t storeSz = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemSz)));
    std::unique_ptr<HIRExpr> addr
        = makePtrPlusOffset(makeGlobalAddr(meta.varSym, meta.isTls), target.byteOff, makeStmtU64Type());
    std::unique_ptr<HIRExpr> val = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(target.valExpr), target.elemT);
    outStmts.push_back(makeStmtExprStmt(makeStoreMem(std::move(addr), std::move(val), target.elemT, storeSz)));
}

struct StaticFieldArrayArgs {
    const compiler::parse::VarDeclStmt* varDecl { nullptr };
    const compiler::parse::StructField* field { nullptr };
    size_t* idx { nullptr };
};

void emitStaticDynamicStructFieldArray(StmtCtx& ctx, const StaticGlobalMeta& meta, const StaticFieldArrayArgs& args,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    compiler::parse::Type elemT = args.field->type;
    elemT.arrayLength           = 0;
    const uint64_t elemSz       = std::max<uint64_t>(1u, ctx.self->sizeOfType(elemT));
    const uint64_t arrLen       = args.field->type.arrayLength;

    const auto* subIl = dynamic_cast<const compiler::parse::InitListExpr*>(args.varDecl->initValues[*args.idx]);
    if (subIl != nullptr) {
        for (size_t ai = 0u; (ai < subIl->elements.size()) && (ai < arrLen); ++ai) {
            if (subIl->elements[ai] != nullptr) {
                const StaticElemTarget target { args.field->offsetBytes + (ai * elemSz), elemT, subIl->elements[ai] };
                emitStaticDynamicElemInit(ctx, meta, target, outStmts);
            }
        }
        return;
    }
    size_t consumed = 0u;
    for (size_t ai = 0u; (ai < arrLen) && ((*args.idx + ai) < args.varDecl->initValues.size()); ++ai) {
        const size_t cur = *args.idx + ai;
        if ((ai > 0u) && (cur < args.varDecl->initDesignators.size()) && !args.varDecl->initDesignators[cur].empty()) {
            break;
        }
        if (args.varDecl->initValues[cur] != nullptr) {
            const StaticElemTarget target { args.field->offsetBytes + (ai * elemSz), elemT,
                args.varDecl->initValues[cur] };
            emitStaticDynamicElemInit(ctx, meta, target, outStmts);
        }
        ++consumed;
    }
    if (consumed > 1u) {
        *args.idx += consumed - 1u;
    }
}

void emitStaticDynamicStructFields(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl,
    const StaticGlobalMeta& meta, std::unordered_set<size_t>& initializedFields,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    size_t fieldCursor = 0u;
    for (size_t idx = 0u; idx < varDecl->initValues.size(); ++idx) {
        const compiler::parse::StructField* field
            = findStaticFieldByDesignator(meta.staticSd, varDecl, idx, fieldCursor);
        if ((field == nullptr) || (varDecl->initValues[idx] == nullptr)) {
            continue;
        }
        initializedFields.insert(static_cast<size_t>(field - meta.staticSd->fields.data()));
        if (field->type.isArray() && !field->type.isReference) {
            const StaticFieldArrayArgs args { varDecl, field, &idx };
            emitStaticDynamicStructFieldArray(ctx, meta, args, outStmts);
        } else if (field->type.isReference) {
            std::unique_ptr<HIRExpr> addr
                = makePtrPlusOffset(makeGlobalAddr(meta.varSym, meta.isTls), field->offsetBytes, makeStmtU64Type());
            outStmts.push_back(makeStmtExprStmt(makeStoreMem(
                std::move(addr), ctx.self->lowerLValueAddr(varDecl->initValues[idx]), makeStmtU64Type(), 8u)));
        } else {
            const StaticElemTarget target { field->offsetBytes, field->type, varDecl->initValues[idx] };
            emitStaticDynamicElemInit(ctx, meta, target, outStmts);
        }
    }
}

void emitStaticVptrAtOffset(const StaticGlobalMeta& meta, const std::string& ztvSym, uint64_t targetOffset,
    uint64_t addrPoint, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const compiler::parse::Type u64T = makeStmtU64Type();
    std::unique_ptr<HIRExpr> vptrVal = makeBinary(compiler::parse::BinaryOp::Add, makeGlobalAddr(ztvSym),
        makeStmtTypedIntConst(static_cast<int64_t>(addrPoint), u64T), u64T);
    std::unique_ptr<HIRExpr> addr    = (targetOffset == 0u)
           ? std::unique_ptr<HIRExpr>(makeGlobalAddr(meta.varSym, meta.isTls))
           : makePtrPlusOffset(makeGlobalAddr(meta.varSym, meta.isTls), targetOffset, u64T);
    outStmts.push_back(makeStmtExprStmt(makeStoreMem(std::move(addr), std::move(vptrVal), u64T, 8u)));
}

struct StaticVptrEmitCtx {
    StmtCtx* sCtx { nullptr };
    const StaticGlobalMeta* meta { nullptr };
    std::vector<std::unique_ptr<HIRStmt>>* outStmts { nullptr };
};

void emitStaticSubobjectVptrs(const StaticVptrEmitCtx& vCtx, const std::string& ztvSym, uint64_t baseOffset,
    const std::vector<compiler::parse::BaseSubobjectInfo>& list, const std::vector<uint64_t>& secAddrPoints)
{
    for (const compiler::parse::BaseSubobjectInfo& sub : list) {
        const size_t secIdx = (sub.vptrIndex > 0) ? static_cast<size_t>(sub.vptrIndex - 1) : secAddrPoints.size();
        if (secIdx < secAddrPoints.size()) {
            emitStaticVptrAtOffset(
                *vCtx.meta, ztvSym, baseOffset + sub.offsetBytes, secAddrPoints[secIdx], *vCtx.outStmts);
        }
    }
}

struct StaticVptrWork {
    const compiler::parse::StructDecl* sd;
    uint64_t offset;
    int depth;
};
void enqueueStaticVptrFields(
    const compiler::parse::TranslationUnit& tu, const StaticVptrWork& cur, std::vector<StaticVptrWork>& work)
{
    for (const compiler::parse::StructField& field : cur.sd->fields) {
        const bool plain = (field.type.base == compiler::parse::BaseTypeKind::Struct) && !field.type.isPointer()
            && !field.type.isReference;
        const compiler::parse::StructDecl* fSd = plain ? findStructDecl(tu, field.type.structName) : nullptr;
        if (!staticStructNeedsVptrInit(tu, fSd)) {
            continue;
        }
        const uint64_t step = std::max<uint64_t>(1u, fSd->sizeBytes);
        const size_t cnt    = field.type.isArray() ? static_cast<size_t>(field.type.arrayLength) : 1u;
        for (size_t idx = 0u; idx < cnt; ++idx) {
            work.push_back({ fSd, cur.offset + field.offsetBytes + (idx * step), cur.depth + 1 });
        }
    }
}

void emitStaticStructVptrsAt(
    const StaticVptrEmitCtx& vCtx, const compiler::parse::StructDecl* rootSd, uint64_t baseOffset)
{
    std::vector<StaticVptrWork> work;
    work.push_back(StaticVptrWork { rootSd, baseOffset, 0 });
    while (!work.empty()) {
        const StaticVptrWork cur = work.back();
        work.pop_back();
        if ((cur.sd == nullptr) || (cur.depth > 16)) {
            continue;
        }
        if (cur.sd->isPolymorphic || (!cur.sd->virtualBases.empty())) {
            const VtableLayoutInfo vInfo = computeVtableLayout(cur.sd, *vCtx.sCtx->tu);
            const std::string ztvSym     = vCtx.sCtx->abi->mangleVtableSymbol(cur.sd->qualifiedName);
            emitStaticVptrAtOffset(*vCtx.meta, ztvSym, cur.offset, vInfo.primaryAddrPoint, *vCtx.outStmts);
            emitStaticSubobjectVptrs(vCtx, ztvSym, cur.offset, cur.sd->baseSubobjects, vInfo.secAddrPoints);
            emitStaticSubobjectVptrs(vCtx, ztvSym, cur.offset, cur.sd->virtualBases, vInfo.secAddrPoints);
        }
        enqueueStaticVptrFields(*vCtx.sCtx->tu, cur, work);
    }
}

void emitStaticVptrStores(const StaticVptrEmitCtx& vCtx, const compiler::parse::VarDeclStmt* varDecl)
{
    if (!vCtx.meta->needsVptrInit) {
        return;
    }
    const compiler::parse::StructDecl* elemSd = findStructDecl(*vCtx.sCtx->tu, varDecl->richType.structName);
    const uint64_t elemSz                     = std::max<uint64_t>(1u, (elemSd != nullptr) ? elemSd->sizeBytes : 1u);
    const uint64_t count                      = varDecl->richType.isArray() ? varDecl->richType.arrayLength : 1u;
    for (uint64_t idx = 0u; idx < count; ++idx) {
        emitStaticStructVptrsAt(vCtx, elemSd, idx * elemSz);
    }
}

void emitStaticDynamicAggregateInit(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl,
    const StaticGlobalMeta& meta, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (varDecl->richType.isArray()) {
        compiler::parse::Type elemT = varDecl->richType;
        elemT.arrayLength           = 0;
        const uint64_t elemSz       = std::max<uint64_t>(1u, ctx.self->sizeOfType(elemT));
        for (size_t idx = 0u; idx < varDecl->initValues.size(); ++idx) {
            const StaticElemTarget target { idx * elemSz, elemT, varDecl->initValues[idx] };
            emitStaticDynamicElemInit(ctx, meta, target, outStmts);
        }
        if (meta.needsVptrInit) {
            const StaticVptrEmitCtx vCtx { &ctx, &meta, &outStmts };
            emitStaticVptrStores(vCtx, varDecl);
        }
        return;
    }
    if (isStructValueType(varDecl->richType) && (meta.staticSd != nullptr)) {
        std::unordered_set<size_t> initializedFields;
        if (!varDecl->initValues.empty()) {
            emitStaticDynamicStructFields(ctx, varDecl, meta, initializedFields, outStmts);
        }
        if (meta.hasNsdmi) {
            const compiler::parse::Type u64T = makeStmtU64Type();
            const uint32_t ptrSlot
                = ctx.self->declareLocal("__static_nsdmi_ptr_" + std::to_string(meta.disambig), u64T);
            outStmts.push_back(makeVarDecl(ptrSlot, u64T, makeGlobalAddr(meta.varSym, meta.isTls)));
            ctx.self->emitStructDefaultMemberInits(meta.staticSd, ptrSlot, 0u, initializedFields, true, outStmts, true);
        }
        if (meta.needsVptrInit) {
            const StaticVptrEmitCtx vCtx { &ctx, &meta, &outStmts };
            emitStaticVptrStores(vCtx, varDecl);
        }
    }
}

void emitStaticDynamicInitExpr(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl,
    const compiler::parse::Expr* initExpr, const StaticGlobalMeta& meta,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (isStructValueType(varDecl->richType)) {
        StructDestPair dsts { makeGlobalAddr(meta.varSym, meta.isTls), makeGlobalAddr(meta.varSym, meta.isTls),
            meta.objSz, false };
        emitStructInitToDest(ctx, meta.staticSd, initExpr, std::move(dsts), outStmts);
        return;
    }
    const uint8_t storeSz        = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, meta.objSz)));
    std::unique_ptr<HIRExpr> val = ctx.self->wrapImplicitCast(ctx.self->lowerExpr(initExpr), varDecl->richType);
    outStmts.push_back(makeStmtExprStmt(
        makeStoreMem(makeGlobalAddr(meta.varSym, meta.isTls), std::move(val), varDecl->richType, storeSz)));
}

void emitStaticDynamicInitBody(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl, const StaticGlobalMeta& meta,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if ((varDecl->resolvedDecl != nullptr) && !isGuaranteedCopyElisionInit(varDecl)) {
        emitStaticDynamicCtorCall(ctx, varDecl, meta, outStmts);
        return;
    }
    const bool emptyInit = isEmptyStaticVarInit(varDecl);
    if (emptyInit && varDecl->initValues.empty() && meta.hasDefaultCtor) {
        std::unique_ptr<HIRCallExpr> ccall
            = makeCall(ctx.symbols->at(meta.staticSd->qualifiedName + "::__ctor#0"), makeVoidType());
        ccall->args.push_back(makeGlobalAddr(meta.varSym, meta.isTls));
        ccall->callArgABIs.push_back(SysVParamABI {});
        outStmts.push_back(makeStmtExprStmt(std::move(ccall)));
        return;
    }
    if (isDirectStaticInitExpr(varDecl, emptyInit, meta.needsVptrInit)) {
        const bool hasBrace = isSingleSameStructBraceInit(varDecl) || isSingleScalarBraceInit(varDecl);
        emitStaticDynamicInitExpr(
            ctx, varDecl, hasBrace ? varDecl->initValues[0] : varDecl->initializer, meta, outStmts);
        return;
    }
    emitStaticDynamicAggregateInit(ctx, varDecl, meta, outStmts);
}

void emitStaticGuardReleaseAndDtor(StmtCtx& ctx, const StaticGlobalMeta& meta, HIRIfStmt& innerIf)
{
    if (meta.needsDtor && !ctx.abi->target().isFreestanding) {
        const std::string sym                   = meta.isTls ? "__cxa_thread_atexit" : "__cxa_atexit";
        std::unique_ptr<HIRCallExpr> atexitCall = makeCall(sym, makeI32Type());
        atexitCall->args.push_back(
            makeGlobalAddr(ctx.abi->mangleDtorSymbol(*meta.staticSd->destructor, CtorDtorVariant::Complete)));
        atexitCall->callArgABIs.push_back(SysVParamABI {});
        atexitCall->args.push_back(makeGlobalAddr(meta.varSym, meta.isTls));
        atexitCall->callArgABIs.push_back(SysVParamABI {});
        atexitCall->args.push_back(makeStmtTypedIntConst(0, makeStmtU64Type()));
        atexitCall->callArgABIs.push_back(SysVParamABI {});
        innerIf.thenStmts.push_back(makeStmtExprStmt(std::move(atexitCall)));
    }
    if (meta.isTls || ctx.abi->noThreadsafeStatics()) {
        innerIf.thenStmts.push_back(makeStmtExprStmt(makeStoreMem(
            makeGlobalAddr(meta.guardSym, meta.isTls), makeStmtTypedIntConst(1, makeU8Type()), makeU8Type(), 1u)));
    } else if (ctx.abi->target().isFreestanding) {
        innerIf.thenStmts.push_back(makeStmtExprStmt(
            makeStoreMem(makeGlobalAddr(meta.guardSym, meta.isTls), makeI64Const(1), makeStmtI64Type(), 8u)));
        std::unique_ptr<HIRWhileStmt> spinLoop = std::make_unique<HIRWhileStmt>();
        std::unique_ptr<HIRExpr> gb = makeLoadMem(makeGlobalAddr(meta.guardSym, meta.isTls), makeU8Type(), 1u, false);
        spinLoop->condition         = makeBinary(
            compiler::parse::BinaryOp::Ne, std::move(gb), makeStmtTypedIntConst(1, makeU8Type()), makeBoolType());
        innerIf.elseStmts.push_back(std::move(spinLoop));
    } else {
        std::unique_ptr<HIRCallExpr> rel = makeCall("__cxa_guard_release", makeVoidType());
        rel->args.push_back(makeGlobalAddr(meta.guardSym, meta.isTls));
        rel->callArgABIs.push_back(SysVParamABI {});
        innerIf.thenStmts.push_back(makeStmtExprStmt(std::move(rel)));
    }
}

} // namespace

bool isGuaranteedCopyElisionInit(const compiler::parse::VarDeclStmt* varDecl)
{
    if ((varDecl->resolvedDecl == nullptr) || !varDecl->resolvedDecl->isConstructor
        || (varDecl->resolvedDecl->params.size() != 1u) || (varDecl->initializer == nullptr)) {
        return false;
    }
    if (varDecl->initializer->isLValue || varDecl->initializer->richType.isReference
        || (varDecl->initializer->richType.base != compiler::parse::BaseTypeKind::Struct)) {
        return false;
    }
    return (varDecl->initializer->richType.structName == varDecl->richType.structName);
}

bool isStructValueType(const compiler::parse::Type& type)
{
    return (type.base == compiler::parse::BaseTypeKind::Struct) && !type.isPointer() && !type.isReference
        && !type.isArray();
}

std::string lookupSymbolWithBase(const std::unordered_map<std::string, std::string>& symbols, const std::string& key)
{
    const std::unordered_map<std::string, std::string>::const_iterator found = symbols.find(key);
    if (found != symbols.end()) {
        return found->second;
    }
    const size_t hashPos = key.find('#');
    if (hashPos != std::string::npos) {
        const std::string base                                                    = key.substr(0u, hashPos);
        const std::unordered_map<std::string, std::string>::const_iterator found2 = symbols.find(base);
        if (found2 != symbols.end()) {
            return found2->second;
        }
    }
    return key;
}

void trackStructDestructor(StmtCtx& ctx, uint32_t slotIdx, const compiler::parse::Type& type, bool allowArray)
{
    if (type.isPointer() || type.isReference || (type.base != compiler::parse::BaseTypeKind::Struct)
        || (ctx.dtorScopes->size() == 0u)) {
        return;
    }
    const compiler::parse::StructDecl* sd = findStructDecl(*ctx.tu, type.structName);
    if ((sd != nullptr) && sd->hasDestructor) {
        const uint64_t arrLen = allowArray ? type.arrayLength : 0u;
        ctx.dtorScopes->back().push_back(LoweringState::ScopeDtorEntry { slotIdx, sd->qualifiedName, arrLen, false });
    }
}

void emitZeroAndCopyString(StmtCtx& ctx, uint32_t slotIdx, const compiler::parse::Type& arrType,
    const compiler::parse::StringLiteralExpr* sl, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const uint64_t totalSz = ctx.self->sizeOfType(arrType);
    const uint64_t copyLen = std::min<uint64_t>(totalSz, static_cast<uint64_t>(sl->value.size()) + 1u);
    if (totalSz > copyLen) {
        ctx.self->emitZeroBytes(makeAddrOfLocal(slotIdx), totalSz, outStmts);
    }
    ctx.self->emitCopyBytes(makeAddrOfLocal(slotIdx), ctx.self->lowerExpr(sl), copyLen, outStmts);
}

void emitPrvalueOrCopyToDest(StmtCtx& ctx, const compiler::parse::StructDecl* sd, const compiler::parse::Expr* valExpr,
    StructDestPair dsts, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    std::unique_ptr<HIRExpr> savedDest;
    bool savedConsumed = false;
    if (dsts.savePrevDest) {
        savedDest     = std::move(*ctx.directStructDest);
        savedConsumed = *ctx.directStructConsumed;
    }
    *ctx.directStructDest            = std::move(dsts.first);
    *ctx.directStructConsumed        = false;
    std::unique_ptr<HIRExpr> lowered = ctx.self->lowerExpr(valExpr);
    const bool consumed              = *ctx.directStructConsumed;
    if (dsts.savePrevDest) {
        *ctx.directStructDest     = std::move(savedDest);
        *ctx.directStructConsumed = savedConsumed;
    } else {
        ctx.directStructDest->reset();
    }
    if (consumed) {
        outStmts.push_back(makeStmtExprStmt(std::move(lowered)));
    } else if ((sd != nullptr) && ctx.abi->isNonTrivialForCalls(sd, ctx.tu)) {
        ctx.self->emitStructCopyOrMove(sd, std::move(dsts.second), std::move(lowered), true, outStmts);
    } else {
        ctx.self->emitCopyBytes(std::move(dsts.second), std::move(lowered), dsts.objSz, outStmts);
    }
}

void emitStructInitToDest(StmtCtx& ctx, const compiler::parse::StructDecl* sd, const compiler::parse::Expr* valExpr,
    StructDestPair dsts, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const bool isPrvalueCall = (valExpr != nullptr) && !valExpr->isLValue && !valExpr->richType.isReference
        && (dynamic_cast<const compiler::parse::CallExpr*>(valExpr) != nullptr);
    if (isPrvalueCall) {
        emitPrvalueOrCopyToDest(ctx, sd, valExpr, std::move(dsts), outStmts);
        return;
    }
    if ((sd != nullptr) && ctx.abi->isNonTrivialForCalls(sd, ctx.tu)) {
        const bool preferMove = (valExpr != nullptr) && (!valExpr->isLValue || valExpr->richType.isRvalueRef);
        ctx.self->emitStructCopyOrMove(
            sd, std::move(dsts.first), ctx.self->lowerStructAddr(valExpr), preferMove, outStmts);
    } else {
        ctx.self->emitCopyBytes(std::move(dsts.first), ctx.self->lowerStructAddr(valExpr), dsts.objSz, outStmts);
    }
}

const compiler::parse::StructField* findStaticFieldByDesignator(
    const compiler::parse::StructDecl* sd, const compiler::parse::VarDeclStmt* varDecl, size_t idx, size_t& cursor)
{
    if ((idx < varDecl->initDesignators.size()) && !varDecl->initDesignators[idx].empty()) {
        for (size_t k = 0u; k < sd->fields.size(); ++k) {
            if (sd->fields[k].name == varDecl->initDesignators[idx]) {
                cursor = k + 1u;
                return &sd->fields[k];
            }
        }
        return nullptr;
    }
    if (cursor < sd->fields.size()) {
        return &sd->fields[cursor++];
    }
    return nullptr;
}

std::unique_ptr<HIRStmt> lowerStaticLocalVarDecl(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl)
{
    const StaticGlobalMeta meta = buildStaticGlobalMeta(ctx, varDecl);
    if (tryEmitStaticCharArray(ctx, varDecl, meta) || tryEmitStaticConstInit(ctx, varDecl, meta)) {
        return makeEmptyBlock();
    }
    pushStaticGlobal(*ctx.module, meta, meta.bssSec, {});
    ctx.module->globals.push_back(makeHIRGlobal(
        GlobalEmitSpec { meta.guardSym, meta.bssSec, 8u, 8u, {}, meta.guardComdat, meta.fnIsWeak, meta.fnIsLocal }));
    std::unique_ptr<HIRBlockStmt> block = makeEmptyBlock();
    std::unique_ptr<HIRIfStmt> outerIf  = std::make_unique<HIRIfStmt>();

    std::unique_ptr<HIRExpr> gByte = makeLoadMem(makeGlobalAddr(meta.guardSym, meta.isTls), makeU8Type(), 1u, false);
    outerIf->condition             = makeBinary(
        compiler::parse::BinaryOp::Eq, std::move(gByte), makeStmtTypedIntConst(0, makeU8Type()), makeBoolType());
    std::unique_ptr<HIRIfStmt> innerIf = std::make_unique<HIRIfStmt>();
    innerIf->condition                 = buildStaticGuardCondition(ctx, meta, outerIf->thenStmts);
    emitStaticDynamicInitBody(ctx, varDecl, meta, innerIf->thenStmts);
    emitStaticGuardReleaseAndDtor(ctx, meta, *innerIf);
    outerIf->thenStmts.push_back(std::move(innerIf));
    block->stmts.push_back(std::move(outerIf));
    return block;
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
