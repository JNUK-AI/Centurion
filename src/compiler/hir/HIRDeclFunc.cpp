/**
 * @file HIRDeclFunc.cpp
 * @brief Function signature, linkage, parameter ABI, and constructor member-init lowering.
 */
#include "HIRDeclInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

bool hasInlineLikeKind(const compiler::parse::FunctionDecl& fn)
{
    return fn.isInline || fn.isConstexpr || fn.isConsteval || fn.isTemplateInstantiation || fn.isFriend;
}

bool isComdatInlineFunction(const compiler::parse::FunctionDecl& fn)
{
    const bool inClassDefault = fn.isDefaulted && (!fn.isOutOfLineDefaulted);
    const bool specialDefault = (fn.isConstructor || fn.isDestructor) && (inClassDefault || fn.isInline);
    const bool inlineLike     = hasInlineLikeKind(fn) || inClassDefault || specialDefault;
    return inlineLike && (fn.name != "main") && (fn.linkage != compiler::parse::LinkageKind::ExternC);
}

bool hasTuLocalSymbol(const compiler::parse::FunctionDecl& fn, const std::string& symbolName)
{
    return fn.ownerStruct.starts_with("__lambda_") || (symbolName.find("__lambda_") != std::string::npos)
        || (symbolName.find("__local_") != std::string::npos);
}

void appendOneFuncParam(
    const FuncLowerCtx& ctx, LoweringState& state, HIRFunction& hirFn, const compiler::parse::ParamDecl& param)
{
    const compiler::parse::Type defaultI32 = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
    const bool isDefaultRich               = (param.richType == defaultI32);

    const bool useLegacy                = isDefaultRich && (param.type != compiler::parse::TypeKind::Int32);
    const compiler::parse::Type effType = useLegacy ? compiler::parse::Type::fromTypeKind(param.type) : param.richType;
    const SysVParamABI pAbi             = ctx.abi->classifySysVType(effType, ctx.tu);
    if (pAbi.isAggregate && pAbi.isNonTrivialForCalls) {
        const compiler::parse::Type ptrT = makeDeclU64Type();
        hirFn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
        hirFn.paramRichTypes.push_back(ptrT);
        hirFn.paramABIs.push_back(SysVParamABI {});
        state.markNonTrivialParamSlot(state.declareLocal(param.name, ptrT));
    } else {
        hirFn.paramTypes.push_back(param.type);
        hirFn.paramRichTypes.push_back(effType);
        hirFn.paramABIs.push_back(pAbi);
        state.declareLocal(param.name, effType);
    }
}

std::unique_ptr<HIRExprStmt> makeVptrStoreStmt(
    LoweringState& state, const std::string& ztvSym, uint64_t targetOffset, uint64_t ztvAddrPoint)
{
    const compiler::parse::Type u64T = makeDeclU64Type();
    auto ztvAddr                     = std::make_unique<HIRGlobalAddrExpr>();
    ztvAddr->type                    = compiler::parse::TypeKind::Int64;
    ztvAddr->richType                = u64T;
    ztvAddr->symbolName              = ztvSym;

    auto vptrVal      = std::make_unique<HIRBinaryExpr>();
    vptrVal->type     = compiler::parse::TypeKind::Int64;
    vptrVal->richType = u64T;
    vptrVal->op       = compiler::parse::BinaryOp::Add;
    vptrVal->lhs      = std::move(ztvAddr);
    vptrVal->rhs      = makeDeclIntConst(static_cast<int64_t>(ztvAddrPoint), u64T);

    auto store       = std::make_unique<HIRStoreMemExpr>();
    store->type      = compiler::parse::TypeKind::Int64;
    store->richType  = u64T;
    store->address   = state.adjustPtrStatic(makeDeclLocalRef(0u, u64T), static_cast<int64_t>(targetOffset), false);
    store->value     = std::move(vptrVal);
    store->sizeBytes = 8u;
    return makeDeclExprStmt(std::move(store));
}

void emitVptrList(LoweringState& state, const std::string& ztvSym, const VtableLayoutInfo& vtblInfo,
    const std::vector<compiler::parse::BaseSubobjectInfo>& list, std::vector<std::unique_ptr<HIRStmt>>& body)
{
    for (const compiler::parse::BaseSubobjectInfo& sub : list) {
        if (sub.vptrIndex <= 0) {
            continue;
        }
        const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
        if (secIdx < vtblInfo.secAddrPoints.size()) {
            body.push_back(makeVptrStoreStmt(state, ztvSym, sub.offsetBytes, vtblInfo.secAddrPoints[secIdx]));
        }
    }
}

std::string_view stripTemplateAndQual(std::string_view text)
{
    const size_t ltPos = text.find('<');
    if (ltPos != std::string_view::npos) {
        text = text.substr(0u, ltPos);
    }
    const size_t sep = text.rfind("::");
    if (sep != std::string_view::npos) {
        text = text.substr(sep + 2u);
    }
    return text;
}

const compiler::parse::MemberInit* findBaseMemberInit(
    const compiler::parse::FunctionDecl& fn, const compiler::parse::StructDecl* bSd)
{
    const std::string_view baseStem = stripTemplateAndQual(bSd->name);
    for (const compiler::parse::MemberInit& mi : fn.memberInits) {
        const bool matchStem = (!baseStem.empty()) && (stripTemplateAndQual(mi.memberName) == baseStem);
        if ((mi.memberName == bSd->qualifiedName) || (mi.memberName == bSd->name) || matchStem) {
            return &mi;
        }
    }
    return nullptr;
}

bool unwrapScalarNsdmi(const compiler::parse::Expr* rawExpr, const compiler::parse::Expr*& outExpr, bool& outZero)
{
    outExpr        = rawExpr;
    outZero        = false;
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(rawExpr);
    if (il == nullptr) {
        return true;
    }
    if (il->elements.empty()) {
        outZero = true;
        return true;
    }
    if (il->elements.size() == 1u) {
        outExpr = il->elements[0];
        return true;
    }
    return false;
}

struct ScalarStoreSpec {
    uint64_t byteOff { 0u };
    bool zeroInit { false };
    const compiler::parse::Expr* initExpr { nullptr };
};

void emitScalarFieldStore(LoweringState& state, const compiler::parse::StructField& field, const ScalarStoreSpec& spec,
    std::vector<std::unique_ptr<HIRStmt>>& outVec)
{
    auto store      = std::make_unique<HIRStoreMemExpr>();
    store->type     = field.type.toTypeKind();
    store->richType = field.type;
    store->address
        = state.adjustPtrStatic(makeDeclLocalRef(0u, makeDeclU64Type()), static_cast<int64_t>(spec.byteOff), false);
    store->value     = spec.zeroInit ? state.wrapImplicitCast(makeDeclIntConst(0, makeDeclI64Type()), field.type)
                                     : state.wrapImplicitCast(state.lowerExpr(spec.initExpr), field.type);
    store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
    outVec.push_back(makeDeclExprStmt(std::move(store)));
}

void emitBaseOwnNsdmis(LoweringState& state, const compiler::parse::StructDecl* bSd, uint64_t bOff,
    std::vector<std::unique_ptr<HIRStmt>>& outVec)
{
    // [ISO/IEC 14882:2024 §11.9.3] Initialise base own NSDMIs when base has no user constructor.
    const size_t bOwnStart = std::min(bSd->ownFieldStartIndex, bSd->fields.size());
    const size_t bOwnEnd   = std::min(bSd->ownFieldEndIndex, bSd->fields.size());
    for (size_t fi = bOwnStart; fi < bOwnEnd; ++fi) {
        const compiler::parse::StructField& bf = bSd->fields[fi];
        const bool skipStruct = (bf.type.base == compiler::parse::BaseTypeKind::Struct) && (!bf.type.isPointer());
        if ((bf.defaultInit == nullptr) || bf.type.isArray() || skipStruct) {
            continue;
        }
        const compiler::parse::Expr* initExpr = nullptr;
        bool zeroInit                         = false;
        if (unwrapScalarNsdmi(bf.defaultInit, initExpr, zeroInit)) {
            const ScalarStoreSpec spec { bOff + bf.offsetBytes, zeroInit, initExpr };
            emitScalarFieldStore(state, bf, spec, outVec);
        }
    }
}

struct OmittedStructSpec {
    const compiler::parse::StructDecl* ownerSd { nullptr };
    const compiler::parse::StructDecl* mSd { nullptr };
    const compiler::parse::StructField* field { nullptr };
};

void emitOmittedStructEmptyInit(
    const FuncLowerCtx& ctx, LoweringState& state, const OmittedStructSpec& spec, HIRFunction& hirFn)
{
    auto makeMemberPtr = [&]() -> std::unique_ptr<HIRExpr> {
        return state.adjustPtrStatic(
            makeDeclLocalRef(0u, makeDeclU64Type()), static_cast<int64_t>(spec.field->offsetBytes), false);
    };
    const decltype((ctx.module->mangledSymbols).end()) ctorIt = (spec.mSd != nullptr)
        ? ctx.module->mangledSymbols.find(spec.mSd->qualifiedName + "::__ctor#0")
        : ctx.module->mangledSymbols.end();
    if ((spec.mSd != nullptr) && (ctorIt != ctx.module->mangledSymbols.end())) {
        hirFn.body.push_back(makeDeclExprStmt(makeDeclVoidCall(ctorIt->second, makeMemberPtr())));
        return;
    }
    state.emitZeroBytes(makeMemberPtr(), state.sizeOfType(spec.field->type), hirFn.body);
    if ((spec.mSd != nullptr) && (spec.mSd != spec.ownerSd)) {
        state.emitStructDefaultMemberInits(spec.mSd, 0u, spec.field->offsetBytes, {}, true, hirFn.body, true);
    }
}

void emitOmittedStructFieldNsdmi(const FuncLowerCtx& ctx, LoweringState& state,
    const compiler::parse::StructDecl* ownerSd, const compiler::parse::StructField& field, HIRFunction& hirFn)
{
    const compiler::parse::StructDecl* mSd = findStructDecl(*ctx.tu, field.type.structName);
    auto makeMemberPtr                     = [&]() -> std::unique_ptr<HIRExpr> {
        return state.adjustPtrStatic(
            makeDeclLocalRef(0u, makeDeclU64Type()), static_cast<int64_t>(field.offsetBytes), false);
    };
    if (field.defaultInit == nullptr) {
        if ((mSd == nullptr) || (mSd == ownerSd)) {
            return;
        }
        const decltype((ctx.module->mangledSymbols).end()) ctorIt
            = ctx.module->mangledSymbols.find(mSd->qualifiedName + "::__ctor#0");
        if (ctorIt != ctx.module->mangledSymbols.end()) {
            hirFn.body.push_back(makeDeclExprStmt(makeDeclVoidCall(ctorIt->second, makeMemberPtr())));
        } else if (state.structHasAnyNsdmi(mSd)) {
            state.emitStructDefaultMemberInits(mSd, 0u, field.offsetBytes, {}, false, hirFn.body, true);
        } else {
            // Trivial omitted struct member needs no explicit default init.
        }
        return;
    }
    const auto* il   = dynamic_cast<const compiler::parse::InitListExpr*>(field.defaultInit);
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(field.defaultInit);
    // [class.base.init] Sema can replace empty braces with a constructor expression.
    const bool defaultCtor = (call != nullptr) && call->args.empty() && (call->resolvedDecl != nullptr)
        && call->resolvedDecl->isConstructor;
    if (((il != nullptr) && il->elements.empty()) || defaultCtor) {
        const OmittedStructSpec spec { ownerSd, mSd, &field };
        emitOmittedStructEmptyInit(ctx, state, spec, hirFn);
    } else {
        state.emitCopyBytes(
            makeMemberPtr(), state.lowerStructAddr(field.defaultInit), state.sizeOfType(field.type), hirFn.body);
    }
}

bool isSameOrDerivedArgStruct(const compiler::parse::TranslationUnit& tu, const compiler::parse::Expr* arg0,
    const compiler::parse::StructDecl* fSd)
{
    if ((arg0 == nullptr) || (fSd == nullptr) || (arg0->richType.base != compiler::parse::BaseTypeKind::Struct)
        || arg0->richType.isPointer()) {
        return false;
    }
    if (arg0->richType.structName == fSd->qualifiedName) {
        return true;
    }
    const compiler::parse::StructDecl* argSd = findStructDecl(tu, arg0->richType.structName);
    if (argSd == nullptr) {
        return false;
    }
    for (const compiler::parse::BaseSubobjectInfo& sub : argSd->baseSubobjects) {
        if (sub.baseQualifiedName == fSd->qualifiedName) {
            return true;
        }
    }
    return false;
}

struct MemberStructFallbackSpec {
    const compiler::parse::StructField* field { nullptr };
    const compiler::parse::StructDecl* fSd { nullptr };
    const compiler::parse::MemberInit* mi { nullptr };
};

void emitMemberStructFallback(MemberInitCtx& mCtx, const MemberStructFallbackSpec& spec,
    std::unique_ptr<HIRExpr> dstAddr, std::vector<std::unique_ptr<HIRStmt>>& outVec)
{
    if (spec.mi->args.empty()) {
        if (spec.fSd != nullptr) {
            mCtx.state->emitZeroBytes(std::move(dstAddr), mCtx.state->sizeOfType(spec.field->type), outVec);
            mCtx.state->emitStructDefaultMemberInits(spec.fSd, 0u, spec.field->offsetBytes, {}, true, outVec, true);
        }
        return;
    }
    const bool sameOrDerived = isSameOrDerivedArgStruct(*mCtx.fnCtx->tu, spec.mi->args[0], spec.fSd);
    const bool isAggField    = (spec.fSd != nullptr) && (!spec.fSd->hasUserDeclaredCtor) && (!spec.fSd->isPolymorphic);
    if ((!sameOrDerived) && isAggField) {
        const compiler::parse::Type ptrT = makeDeclU64Type();
        const uint32_t miDstSlot
            = mCtx.state->declareLocal("__mi_agg_" + std::to_string(mCtx.hirFn->localTypes.size()), ptrT);
        auto saveDst         = std::make_unique<HIRVarDeclStmt>();
        saveDst->type        = compiler::parse::TypeKind::Int64;
        saveDst->richType    = ptrT;
        saveDst->localIndex  = miDstSlot;
        saveDst->initializer = std::move(dstAddr);
        outVec.push_back(std::move(saveDst));
        mCtx.state->emitAggregateInitToPtr(spec.fSd, miDstSlot, spec.mi->args, outVec);
        return;
    }
    std::unique_ptr<HIRExpr> srcAddr = mCtx.state->lowerStructAddr(spec.mi->args[0]);
    if ((srcAddr == nullptr) || (dynamic_cast<const HIRIntConst*>(srcAddr.get()) != nullptr)) {
        return;
    }
    if ((spec.fSd != nullptr) && mCtx.fnCtx->abi->isNonTrivialForCalls(spec.fSd, mCtx.fnCtx->tu)) {
        const bool preferMove = (!spec.mi->args[0]->isLValue) || spec.mi->args[0]->richType.isRvalueRef;
        mCtx.state->emitStructCopyOrMove(spec.fSd, std::move(dstAddr), std::move(srcAddr), preferMove, outVec);
    } else {
        mCtx.state->emitCopyBytes(
            std::move(dstAddr), std::move(srcAddr), mCtx.state->sizeOfType(spec.field->type), outVec);
    }
}

void emitOneStructMemberInit(MemberInitCtx& mCtx, const compiler::parse::StructField& field,
    const compiler::parse::MemberInit& mi, std::unique_ptr<HIRExpr> dstAddr, MemberInitResult& res)
{
    const compiler::parse::StructDecl* fSd = findStructDecl(*mCtx.fnCtx->tu, field.type.structName);
    if ((fSd != nullptr) && (fSd->destructor != nullptr)) {
        res.dtorSym = mCtx.fnCtx->abi->mangleItaniumSymbol(*fSd->destructor);
    }
    const compiler::parse::FunctionDecl* mCtor = (mi.resolvedCtorDecl != nullptr)
        ? mi.resolvedCtorDecl
        : ((fSd != nullptr) ? findMatchingBaseCtorDecl(fSd, &mi) : nullptr);
    if (mCtor == nullptr) {
        const MemberStructFallbackSpec fSpec { &field, fSd, &mi };
        emitMemberStructFallback(mCtx, fSpec, std::move(dstAddr), res.stmts);
        return;
    }
    std::unique_ptr<HIRCallExpr> mCall
        = makeDeclVoidCall(mCtx.fnCtx->abi->mangleCtorSymbol(*mCtor, CtorDtorVariant::Complete), std::move(dstAddr));
    const CallABICtx aCtx { mCtx.state, mCtx.fnCtx->abi, mCtx.fnCtx->tu };
    for (size_t ai = 0u; ai < mi.args.size(); ++ai) {
        appendCallArgWithDeclABI(*mCall, aCtx, mi.args[ai], mCtor, ai);
    }
    res.stmts.push_back(makeDeclExprStmt(std::move(mCall)));
}

} // namespace

compiler::parse::Type makeDeclU64Type()
{
    compiler::parse::Type u64T {};
    u64T.base = compiler::parse::BaseTypeKind::UInt64;
    return u64T;
}

compiler::parse::Type makeDeclI64Type()
{
    compiler::parse::Type i64T {};
    i64T.base = compiler::parse::BaseTypeKind::Int64;
    return i64T;
}

std::unique_ptr<HIRLocalRef> makeDeclLocalRef(uint32_t slot, const compiler::parse::Type& richT)
{
    auto ref        = std::make_unique<HIRLocalRef>();
    ref->type       = compiler::parse::TypeKind::Int64;
    ref->richType   = richT;
    ref->localIndex = slot;
    return ref;
}

std::unique_ptr<HIRIntConst> makeDeclIntConst(int64_t val, const compiler::parse::Type& richT)
{
    auto cst      = std::make_unique<HIRIntConst>();
    cst->type     = compiler::parse::TypeKind::Int64;
    cst->richType = richT;
    cst->value    = val;
    return cst;
}

std::unique_ptr<HIRExprStmt> makeDeclExprStmt(std::unique_ptr<HIRExpr> expr)
{
    auto es  = std::make_unique<HIRExprStmt>();
    es->expr = std::move(expr);
    return es;
}

std::unique_ptr<HIRCallExpr> makeDeclVoidCall(const std::string& symbol, std::unique_ptr<HIRExpr> thisArg)
{
    auto call          = std::make_unique<HIRCallExpr>();
    call->type         = compiler::parse::TypeKind::Void;
    call->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
    call->calleeSymbol = symbol;
    call->args.push_back(std::move(thisArg));
    call->callArgABIs.push_back(SysVParamABI {});
    return call;
}

uint8_t clampStoreWidth(uint64_t sizeBytes)
{
    return static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, sizeBytes)));
}

void appendCallArgWithDeclABI(HIRCallExpr& call, const CallABICtx& aCtx, const compiler::parse::Expr* arg,
    const compiler::parse::FunctionDecl* callee, size_t argIdx)
{
    if ((callee != nullptr) && (argIdx < callee->params.size())) {
        const compiler::parse::Type& paramT = callee->params[argIdx].richType;
        call.args.push_back(aCtx.state->lowerArgForParam(arg, paramT));
        call.callArgABIs.push_back(aCtx.state->classifyCallArgABI(paramT));
    } else {
        call.args.push_back(aCtx.state->lowerExpr(arg));
        call.callArgABIs.push_back(SysVParamABI {});
    }
}

void assignFunctionSymbol(const FuncLowerCtx& ctx, HIRFunction& hirFn)
{
    const compiler::parse::FunctionDecl& fn = *ctx.fn;
    hirFn.sourceName                        = fn.name;
    if (fn.isConstructor && (!fn.ownerStruct.empty())) {
        hirFn.symbolName = ctx.abi->mangleCtorSymbol(fn, ctx.variant);
    } else if (fn.isDestructor && (!fn.ownerStruct.empty())) {
        hirFn.symbolName = ctx.abi->mangleDtorSymbol(fn, ctx.variant);
    } else {
        hirFn.symbolName = ctx.abi->mangleItaniumSymbol(fn);
    }
    hirFn.returnType     = fn.returnType;
    hirFn.returnRichType = fn.returnRichType;
    hirFn.hasBody        = (!fn.isDeclarationOnly) && (fn.body != nullptr);
    hirFn.isVariadic     = fn.isVariadic;
    hirFn.isNoexcept     = fn.isNoexcept;
    // [ISO/IEC 14882:2024 §9.12] Propagate no_stack_protector onto lowered HIRFunction.
    // @satisfies REQ-ITAN-3.3.2-02-L03
    hirFn.noStackProtector = fn.noStackProtector;
    // @satisfies REQ-ELF-4.3-02-L02
    hirFn.isHiddenVisibility = fn.isHiddenVisibility;
}

void assignFunctionLinkage(const FuncLowerCtx& ctx, HIRFunction& hirFn)
{
    const compiler::parse::FunctionDecl& fn = *ctx.fn;
    if (fn.isStatic && fn.ownerStruct.empty() && hirFn.hasBody && (fn.name != "main")) {
        // [ISO/IEC 14882:2024 §6.6/3] File-scope static functions have internal linkage.
        hirFn.isLocal = true;
    } else if (hasTuLocalSymbol(fn, hirFn.symbolName) && hirFn.hasBody) {
        // [ISO/IEC 14882:2024 §6.6/3, §7.5.5] Lambda closures, local types, and specializations over them are TU-local.
        hirFn.isLocal = true;
    } else if (fn.isWeak && (fn.name != "main")) {
        hirFn.comdatGroup    = hirFn.symbolName;
        hirFn.isWeak         = true;
        hirFn.isExplicitWeak = true;
        if (!hirFn.hasBody) {
            ctx.module->weakUndefSymbols.push_back(hirFn.symbolName);
        }
    } else if (isComdatInlineFunction(fn)) {
        // [ISO/IEC 14882:2024 §9.2.6/2] Inline, constexpr, friend, and defaulted functions use COMDAT weak linkage.
        hirFn.comdatGroup = hirFn.symbolName;
        hirFn.isWeak      = true;
        if (fn.isExplicitInstantiation) {
            hirFn.isExplicitWeak = true;
        }
    } else {
        // External strong symbol linkage.
    }
}

void copyReturnABI(const FuncLowerCtx& ctx, HIRFunction& hirFn)
{
    const SysVParamABI retParamABI       = ctx.abi->classifySysVType(ctx.fn->returnRichType, ctx.tu);
    hirFn.returnABI.isAggregate          = retParamABI.isAggregate;
    hirFn.returnABI.isMemory             = retParamABI.isMemory;
    hirFn.returnABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
    hirFn.returnABI.sizeBytes            = retParamABI.sizeBytes;
    hirFn.returnABI.alignBytes           = retParamABI.alignBytes;
    hirFn.returnABI.eightbyteCount       = retParamABI.eightbyteCount;
    hirFn.returnABI.eightbytes[0]        = retParamABI.eightbytes[0];
    hirFn.returnABI.eightbytes[1]        = retParamABI.eightbytes[1];
}

void setupSretAndParams(const FuncLowerCtx& ctx, LoweringState& state, HIRFunction& hirFn)
{
    if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
        hirFn.hasSretParam              = true;
        hirFn.returnType                = compiler::parse::TypeKind::Int64;
        const compiler::parse::Type u64 = makeDeclU64Type();
        hirFn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
        hirFn.paramRichTypes.push_back(u64);
        hirFn.paramABIs.push_back(SysVParamABI {});
        state.setSretLocalSlot(state.declareLocal("__sret", u64));
    } else if (hirFn.returnABI.isAggregate) {
        hirFn.returnType = compiler::parse::TypeKind::Int64;
    } else {
        // Scalar or void return uses native register ABI.
    }
    const compiler::parse::FunctionDecl& fn = *ctx.fn;
    const bool needThis
        = fn.isMemberMethod && (!fn.isStatic) && (fn.params.empty() || (!fn.params[0].isExplicitObject));
    if (needThis) {
        compiler::parse::Type thisPtr {};
        thisPtr.base         = compiler::parse::BaseTypeKind::Struct;
        thisPtr.structName   = fn.ownerStruct;
        thisPtr.pointerDepth = 1u;
        hirFn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
        hirFn.paramRichTypes.push_back(thisPtr);
        hirFn.paramABIs.push_back(SysVParamABI {});
        state.declareLocal("this", thisPtr);
    }
    for (const compiler::parse::ParamDecl& param : fn.params) {
        appendOneFuncParam(ctx, state, hirFn, param);
    }
}

void emitAllVptrStores(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn)
{
    if ((!ownerSd->isPolymorphic) && ownerSd->virtualBases.empty()) {
        return;
    }
    const VtableLayoutInfo vtblInfo = computeVtableLayout(ownerSd, *ctx.tu);
    const std::string ztvSym        = ctx.abi->mangleVtableSymbol(ownerSd->qualifiedName);
    hirFn.body.push_back(makeVptrStoreStmt(state, ztvSym, 0u, vtblInfo.primaryAddrPoint));
    emitVptrList(state, ztvSym, vtblInfo, ownerSd->baseSubobjects, hirFn.body);
    emitVptrList(state, ztvSym, vtblInfo, ownerSd->virtualBases, hirFn.body);
}

bool isDefaultedCopyOrMoveCtor(const compiler::parse::FunctionDecl& fn, const compiler::parse::StructDecl& ownerSd)
{
    if ((!fn.isDefaulted) || (fn.params.size() != 1u)) {
        return false;
    }
    const compiler::parse::Type& p0 = fn.params[0].richType;
    return (p0.base == compiler::parse::BaseTypeKind::Struct) && (!p0.isPointer()) && p0.isReference
        && (p0.structName == ownerSd.qualifiedName);
}

void emitDefaultedCopyOrMoveCtor(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn)
{
    // [ISO/IEC 14882:2024 §11.4.5.3] Synthesize memberwise copy/move for defaulted copy/move constructors.
    const compiler::parse::Type u64T = makeDeclU64Type();
    state.emitStructCopyOrMove(ownerSd, makeDeclLocalRef(0u, u64T), makeDeclLocalRef(1u, u64T),
        ctx.fn->params[0].richType.isRvalueRef, hirFn.body, true);
    if (ctx.emitVirtualBases || ownerSd->virtualBases.empty()) {
        emitAllVptrStores(ctx, state, ownerSd, hirFn);
    }
}

void emitDelegatingCtorCall(const FuncLowerCtx& ctx, LoweringState& state, HIRFunction& hirFn)
{
    const compiler::parse::FunctionDecl& fn = *ctx.fn;
    std::unique_ptr<HIRCallExpr> dCall      = makeDeclVoidCall(
        ctx.abi->mangleCtorSymbol(*fn.delegatingTargetDecl, ctx.variant), makeDeclLocalRef(0u, makeDeclU64Type()));
    if (!fn.memberInits.empty()) {
        const compiler::parse::MemberInit& di = fn.memberInits[0];
        for (size_t ai = 0u; ai < di.args.size(); ++ai) {
            state.appendCallArgWithABI(*dCall, di.args[ai], fn.delegatingTargetDecl, ai);
        }
    }
    hirFn.body.push_back(makeDeclExprStmt(std::move(dCall)));
}

void emitBaseCtorCall(const FuncLowerCtx& ctx, LoweringState& state, const BaseCtorCallSpec& spec, HIRFunction& hirFn)
{
    if (spec.bSd == nullptr) {
        return;
    }
    const compiler::parse::MemberInit* baseInit   = findBaseMemberInit(*ctx.fn, spec.bSd);
    const compiler::parse::FunctionDecl* ctorDecl = ((baseInit != nullptr) && (baseInit->resolvedCtorDecl != nullptr))
        ? baseInit->resolvedCtorDecl
        : findMatchingBaseCtorDecl(spec.bSd, baseInit);
    if (ctorDecl == nullptr) {
        emitBaseOwnNsdmis(state, spec.bSd, spec.bOff, hirFn.body);
        return;
    }
    const CtorDtorVariant bVar
        = (spec.asBaseSubobj && (!spec.bSd->virtualBases.empty())) ? CtorDtorVariant::Base : CtorDtorVariant::Complete;
    std::unique_ptr<HIRExpr> thisArg
        = state.adjustPtrStatic(makeDeclLocalRef(0u, makeDeclU64Type()), static_cast<int64_t>(spec.bOff), false);
    std::unique_ptr<HIRCallExpr> bCall
        = makeDeclVoidCall(ctx.abi->mangleCtorSymbol(*ctorDecl, bVar), std::move(thisArg));
    if (baseInit != nullptr) {
        const CallABICtx aCtx { &state, ctx.abi, ctx.tu };
        for (size_t ai = 0u; ai < baseInit->args.size(); ++ai) {
            appendCallArgWithDeclABI(*bCall, aCtx, baseInit->args[ai], ctorDecl, ai);
        }
    }
    hirFn.body.push_back(makeDeclExprStmt(std::move(bCall)));
}

compiler::parse::Type peelOmittedArrayElemType(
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

void emitOmittedArrayFieldNsdmi(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructField& field, HIRFunction& hirFn)
{
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(field.defaultInit);
    if (il == nullptr) {
        return;
    }
    auto makeFieldAddr = [&](uint64_t off) -> std::unique_ptr<HIRExpr> {
        return state.adjustPtrStatic(makeDeclLocalRef(0u, makeDeclU64Type()), static_cast<int64_t>(off), false);
    };
    if (il->elements.empty()) {
        state.emitZeroBytes(makeFieldAddr(field.offsetBytes), state.sizeOfType(field.type), hirFn.body);
        return;
    }
    if ((field.type.base == compiler::parse::BaseTypeKind::Struct) && (!field.type.isPointer())) {
        return;
    }
    const compiler::parse::Type elemT = peelOmittedArrayElemType(*ctx.tu, field.type);
    if (elemT.isArray()) {
        return;
    }
    const uint64_t elemSz = std::max<uint64_t>(1u, elemT.scalarSizeBytes());
    if (il->elements.size() < field.type.arrayLength) {
        state.emitZeroBytes(makeFieldAddr(field.offsetBytes), state.sizeOfType(field.type), hirFn.body);
    }
    for (size_t ei = 0u; (ei < il->elements.size()) && (ei < field.type.arrayLength); ++ei) {
        if (il->elements[ei] == nullptr) {
            continue;
        }
        auto store       = std::make_unique<HIRStoreMemExpr>();
        store->type      = elemT.toTypeKind();
        store->richType  = elemT;
        store->address   = makeFieldAddr(field.offsetBytes + (ei * elemSz));
        store->value     = state.wrapImplicitCast(state.lowerExpr(il->elements[ei]), elemT);
        store->sizeBytes = static_cast<uint8_t>(std::min<uint64_t>(8u, elemSz));
        hirFn.body.push_back(makeDeclExprStmt(std::move(store)));
    }
}

void emitOneOmittedFieldNsdmi(const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd,
    const compiler::parse::StructField& field, HIRFunction& hirFn)
{
    if (field.type.isArray() && !field.type.isReference) {
        emitOmittedArrayFieldNsdmi(ctx, state, field, hirFn);
        return;
    }
    if ((field.type.base == compiler::parse::BaseTypeKind::Struct) && (!field.type.isPointer())
        && (!field.type.isReference)) {
        emitOmittedStructFieldNsdmi(ctx, state, ownerSd, field, hirFn);
        return;
    }
    if (field.defaultInit == nullptr) {
        return;
    }
    const compiler::parse::Expr* initExpr = nullptr;
    bool zeroInit                         = false;
    if (unwrapScalarNsdmi(field.defaultInit, initExpr, zeroInit)) {
        const ScalarStoreSpec spec { field.offsetBytes, zeroInit, initExpr };
        emitScalarFieldStore(state, field, spec, hirFn.body);
    }
}

void emitOmittedMemberNsdmis(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn)
{
    // [ISO/IEC 14882:2024 §11.9.3] Emit NSDMIs for own fields omitted from member-initialiser list.
    std::unordered_set<std::string> explicitMembers;
    for (const compiler::parse::MemberInit& mi : ctx.fn->memberInits) {
        explicitMembers.insert(mi.memberName);
    }
    const size_t ownStart = std::min(ownerSd->ownFieldStartIndex, ownerSd->fields.size());
    const size_t ownEnd   = std::min(ownerSd->ownFieldEndIndex, ownerSd->fields.size());
    if (ownerSd->isUnion) {
        // [ISO/IEC 14882:2024 §11.9.3/9] A union initializes at most one variant member (explicit or NSDMI).
        if (!explicitMembers.empty()) {
            return;
        }
        for (size_t fi = ownStart; fi < ownEnd; ++fi) {
            if (ownerSd->fields[fi].defaultInit != nullptr) {
                emitOneOmittedFieldNsdmi(ctx, state, ownerSd, ownerSd->fields[fi], hirFn);
                return;
            }
        }
        return;
    }
    for (size_t fi = ownStart; fi < ownEnd; ++fi) {
        const compiler::parse::StructField& field = ownerSd->fields[fi];
        if (!explicitMembers.contains(field.name)) {
            emitOneOmittedFieldNsdmi(ctx, state, ownerSd, field, hirFn);
        }
    }
}

void emitOneMemberInitField(MemberInitCtx& mCtx, const compiler::parse::StructField& field,
    const compiler::parse::MemberInit& mi, MemberInitResult& res)
{
    res.offset                       = field.offsetBytes;
    std::unique_ptr<HIRExpr> dstAddr = mCtx.state->adjustPtrStatic(
        makeDeclLocalRef(0u, makeDeclU64Type()), static_cast<int64_t>(field.offsetBytes), false);
    if (field.isBitfield) {
        std::unique_ptr<HIRExpr> bf
            = mCtx.state->emitStoreBitfield(std::move(dstAddr), std::max<uint64_t>(1u, field.type.scalarSizeBytes()),
                field.bitOffset, field.bitfieldWidthBits, field.type, mCtx.state->lowerExpr(mi.value));
        res.stmts.push_back(makeDeclExprStmt(std::move(bf)));
        return;
    }
    const bool isStructVal = (field.type.base == compiler::parse::BaseTypeKind::Struct) && (!field.type.isPointer())
        && (!field.type.isReference);
    if (isStructVal) {
        emitOneStructMemberInit(mCtx, field, mi, std::move(dstAddr), res);
        return;
    }
    if (mi.value == nullptr) {
        return;
    }
    auto store      = std::make_unique<HIRStoreMemExpr>();
    store->type     = field.type.toTypeKind();
    store->richType = field.type;
    store->address  = std::move(dstAddr);
    if (field.type.isReference && (dynamic_cast<const compiler::parse::CallExpr*>(mi.value) == nullptr)) {
        store->value = mCtx.state->adjustStructPtrConversion(
            mCtx.state->lowerLValueAddr(mi.value), mi.value->richType, field.type, false);
    } else {
        store->value = mCtx.state->wrapImplicitCast(mCtx.state->lowerExpr(mi.value), field.type);
    }
    store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
    res.stmts.push_back(makeDeclExprStmt(std::move(store)));
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
