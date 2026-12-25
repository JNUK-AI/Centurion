/**
 * @file HIRDeclVtable.cpp
 * @brief Constructor prologue, deleting destructor, vtable, thunk, and VTT emission.
 */
#include "HIRDeclInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

void lowerFuncBodyInto(const FuncLowerCtx& ctx, LoweringState& state, std::vector<std::unique_ptr<HIRStmt>>& bodyOut)
{
    const compiler::parse::StructDecl* dtorOwner
        = ctx.fn->isDestructor ? findStructDecl(*ctx.tu, ctx.fn->ownerStruct) : nullptr;
    state.setDestructorStruct(dtorOwner, ctx.emitVirtualBases);
    state.pushDtorScope();
    state.lowerStmtListWithCleanup(ctx.fn->body->statements, 0u, bodyOut);
    state.popAndDestroyScope(bodyOut);
    const bool endsWithRet
        = (!bodyOut.empty()) && (dynamic_cast<const HIRReturnStmt*>(bodyOut.back().get()) != nullptr);
    if ((dtorOwner != nullptr) && (!endsWithRet)) {
        state.emitDestroyStructMembersAndBase(dtorOwner, bodyOut);
    }
}

void emitMemberInitsAndBodyIterative(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn)
{
    const size_t ownStart = std::min(ownerSd->ownFieldStartIndex, ownerSd->fields.size());
    const size_t ownEnd   = std::min(ownerSd->ownFieldEndIndex, ownerSd->fields.size());
    MemberInitCtx mCtx {};
    mCtx.fnCtx = &ctx;
    mCtx.state = &state;
    mCtx.hirFn = &hirFn;

    std::vector<MemberInitResult> steps;
    steps.reserve(ctx.fn->memberInits.size());
    for (const compiler::parse::MemberInit& mi : ctx.fn->memberInits) {
        MemberInitResult res {};
        for (size_t fi = ownStart; fi < ownEnd; ++fi) {
            if (ownerSd->fields[fi].name == mi.memberName) {
                emitOneMemberInitField(mCtx, ownerSd->fields[fi], mi, res);
                break;
            }
        }
        steps.push_back(std::move(res));
    }

    std::vector<std::unique_ptr<HIRStmt>> tail;
    lowerFuncBodyInto(ctx, state, tail);
    for (size_t idx = steps.size(); idx > 0u; --idx) {
        MemberInitResult& step = steps[idx - 1u];
        if ((!ctx.abi->target().noExceptions) && (!step.dtorSym.empty())) {
            auto cleanup                     = std::make_unique<HIRTryStmt>();
            cleanup->isCleanupOnly           = true;
            std::unique_ptr<HIRExpr> thisArg = state.adjustPtrStatic(
                makeDeclLocalRef(0u, makeDeclU64Type()), static_cast<int64_t>(step.offset), false);
            std::unique_ptr<HIRCallExpr> dCall = makeDeclVoidCall(step.dtorSym, std::move(thisArg));
            dCall->callArgABIs.clear();
            cleanup->cleanupBody.push_back(makeDeclExprStmt(std::move(dCall)));
            cleanup->tryBody = std::move(tail);
            tail.clear();
            tail = std::move(step.stmts);
            tail.push_back(std::move(cleanup));
        } else {
            for (std::unique_ptr<HIRStmt>& st : tail) {
                step.stmts.push_back(std::move(st));
            }
            tail = std::move(step.stmts);
        }
    }
    for (std::unique_ptr<HIRStmt>& st : tail) {
        hirFn.body.push_back(std::move(st));
    }
}

void emitConstructorPrologueAndBody(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn)
{
    if (isDefaultedCopyOrMoveCtor(*ctx.fn, *ownerSd)) {
        emitDefaultedCopyOrMoveCtor(ctx, state, ownerSd, hirFn);
        return;
    }
    if (ctx.fn->isDelegatingCtor && (ctx.fn->delegatingTargetDecl != nullptr)) {
        emitDelegatingCtorCall(ctx, state, hirFn);
        return;
    }
    if (ctx.emitVirtualBases) {
        for (const compiler::parse::BaseSubobjectInfo& vb : ownerSd->virtualBases) {
            const BaseCtorCallSpec bSpec { findStructDecl(*ctx.tu, vb.baseQualifiedName), vb.offsetBytes, false };
            emitBaseCtorCall(ctx, state, bSpec, hirFn);
        }
        // [Itanium C++ ABI §2.6.2] Install complete-object vptrs before direct non-virtual base C2 calls.
        emitAllVptrStores(ctx, state, ownerSd, hirFn);
    }
    for (const compiler::parse::BaseClassSpec& bs : ownerSd->bases) {
        if (bs.isVirtual) {
            continue;
        }
        const compiler::parse::StructDecl* bSd = findStructDecl(*ctx.tu, bs.baseName);
        if (bSd != nullptr) {
            const BaseCtorCallSpec bSpec { bSd, findDirectBaseSubobjOffset(ownerSd, bSd->qualifiedName), true };
            emitBaseCtorCall(ctx, state, bSpec, hirFn);
        }
    }
    if (ctx.emitVirtualBases || ownerSd->virtualBases.empty()) {
        emitAllVptrStores(ctx, state, ownerSd, hirFn);
    }
    emitOmittedMemberNsdmis(ctx, state, ownerSd, hirFn);
    emitMemberInitsAndBodyIterative(ctx, state, ownerSd, hirFn);
}

void wrapTryAndNoexcept(const FuncLowerCtx& ctx, LoweringState& state, HIRFunction& hirFn)
{
    const compiler::parse::FunctionDecl& fn = *ctx.fn;
    if (fn.isFunctionTryBlock && (!fn.functionTryCatches.empty())) {
        auto ftb     = std::make_unique<HIRTryStmt>();
        ftb->tryBody = std::move(hirFn.body);
        for (const compiler::parse::CatchClause& cc : fn.functionTryCatches) {
            ftb->handlers.push_back(state.lowerCatchClause(cc, fn.isConstructor || fn.isDestructor));
        }
        hirFn.body.clear();
        hirFn.body.push_back(std::move(ftb));
    }
    if (hirFn.isNoexcept && (!ctx.abi->target().noExceptions) && (!ctx.abi->target().isFreestanding)) {
        // [ISO/IEC 14882:2024 §14.5] Omit noexcept terminate landing pads under -fno-exceptions / freestanding.
        auto noexcWrap                 = std::make_unique<HIRTryStmt>();
        noexcWrap->isNoexceptTerminate = true;
        noexcWrap->tryBody             = std::move(hirFn.body);
        hirFn.body.clear();
        hirFn.body.push_back(std::move(noexcWrap));
    }
}

void lowerSingleFunctionVariant(const FuncLowerCtx& ctx)
{
    HIRFunction hirFn;
    assignFunctionSymbol(ctx, hirFn);
    assignFunctionLinkage(ctx, hirFn);
    copyReturnABI(ctx, hirFn);

    LoweringState state(
        *ctx.tu, *ctx.module, ctx.module->mangledSymbols, *ctx.globalSymbols, hirFn, *ctx.abi, *ctx.emittedRtti);
    state.setActiveFuncDecl(ctx.fn);
    state.setOwnerStruct(ctx.fn->ownerStruct);
    state.setIsConstevalFunc(ctx.fn->isConsteval);
    setupSretAndParams(ctx, state, hirFn);

    if (hirFn.hasBody) {
        const compiler::parse::StructDecl* ownerSd = (ctx.fn->isConstructor && (!ctx.fn->ownerStruct.empty()))
            ? findStructDecl(*ctx.tu, ctx.fn->ownerStruct)
            : nullptr;
        if (ownerSd != nullptr) {
            emitConstructorPrologueAndBody(ctx, state, ownerSd, hirFn);
        }
        if ((ownerSd == nullptr) || ctx.fn->isDelegatingCtor) {
            lowerFuncBodyInto(ctx, state, hirFn.body);
        }
        wrapTryAndNoexcept(ctx, state, hirFn);
    }
    ctx.module->functions.push_back(std::move(hirFn));
}

void emitDeletingDtorD0(const FuncLowerCtx& ctx)
{
    // [Itanium C++ ABI §2.5.2] Emit D0 deleting destructor: calls D1(this) then _ZdlPv(this).
    HIRFunction d0Fn;
    d0Fn.sourceName     = ctx.fn->name;
    d0Fn.symbolName     = ctx.abi->mangleDtorSymbol(*ctx.fn, CtorDtorVariant::Deleting);
    d0Fn.returnType     = compiler::parse::TypeKind::Void;
    d0Fn.returnRichType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
    d0Fn.hasBody        = true;
    d0Fn.comdatGroup    = d0Fn.symbolName;
    d0Fn.isWeak         = true;

    const compiler::parse::Type u64T = makeDeclU64Type();
    d0Fn.paramTypes.push_back(compiler::parse::TypeKind::Int64);
    d0Fn.paramRichTypes.push_back(u64T);
    d0Fn.paramABIs.push_back(SysVParamABI {});
    d0Fn.localTypes.push_back(compiler::parse::TypeKind::Int64);
    d0Fn.localRichTypes.push_back(u64T);
    d0Fn.localSizes.push_back(8u);

    d0Fn.body.push_back(makeDeclExprStmt(
        makeDeclVoidCall(ctx.abi->mangleDtorSymbol(*ctx.fn, CtorDtorVariant::Complete), makeDeclLocalRef(0u, u64T))));
    d0Fn.body.push_back(makeDeclExprStmt(makeDeclVoidCall("_ZdlPv", makeDeclLocalRef(0u, u64T))));
    d0Fn.body.push_back(std::make_unique<HIRReturnStmt>());
    ctx.module->functions.push_back(std::move(d0Fn));
}

bool hasVirtualBasesForCtorDtor(const compiler::parse::FunctionDecl* fn, const compiler::parse::TranslationUnit& tu)
{
    if ((!fn->isConstructor) && (!fn->isDestructor)) {
        return false;
    }
    const compiler::parse::StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
    return (ownerSd != nullptr) && (!ownerSd->virtualBases.empty());
}

int64_t computeMethodOwnerOffset(const compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* vm)
{
    if ((vm->ownerStruct == sd->qualifiedName) || vm->ownerStruct.empty()) {
        return 0;
    }
    const int64_t directOff
        = static_cast<int64_t>(compiler::hir::detail::findDirectBaseSubobjOffset(sd, vm->ownerStruct));
    if (directOff != 0) {
        return directOff;
    }
    for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
        if (vb.baseQualifiedName == vm->ownerStruct) {
            return static_cast<int64_t>(vb.offsetBytes);
        }
    }
    return 0;
}

std::unique_ptr<HIRExpr> makeThisDeltaExpr(int64_t adjVal)
{
    const compiler::parse::Type u64T = compiler::hir::detail::makeDeclU64Type();
    auto bin                         = std::make_unique<HIRBinaryExpr>();
    bin->type                        = compiler::parse::TypeKind::Int64;
    bin->richType                    = u64T;
    bin->op                          = compiler::parse::BinaryOp::Add;
    bin->lhs                         = compiler::hir::detail::makeDeclLocalRef(0u, u64T);
    bin->rhs = compiler::hir::detail::makeDeclIntConst(adjVal, compiler::hir::detail::makeDeclI64Type());
    return bin;
}

void initThunkHeader(HIRFunction& thk, const std::string& thunkSym, compiler::parse::TypeKind retType,
    const compiler::parse::Type& retRichType)
{
    thk.sourceName                   = thunkSym;
    thk.symbolName                   = thunkSym;
    thk.returnType                   = retType;
    thk.returnRichType               = retRichType;
    thk.hasBody                      = true;
    thk.comdatGroup                  = thunkSym;
    thk.isWeak                       = true;
    const compiler::parse::Type u64T = compiler::hir::detail::makeDeclU64Type();
    thk.paramTypes.push_back(compiler::parse::TypeKind::Int64);
    thk.paramRichTypes.push_back(u64T);
    thk.localTypes.push_back(compiler::parse::TypeKind::Int64);
    thk.localRichTypes.push_back(u64T);
    thk.localSizes.push_back(8u);
}

struct ThunkTargetSpec {
    uint64_t slotByteOff { 0u };
    const compiler::parse::FunctionDecl* vm { nullptr };
    std::string targetSym;
    int64_t delta { 0 };
    uint64_t subobjOff { 0u };
};

struct VtableBuildCtx {
    ModuleLowerCtx* modCtx { nullptr };
    const compiler::parse::StructDecl* sd { nullptr };
    const compiler::hir::detail::VtableLayoutInfo* info { nullptr };
    const std::string* rttiSym { nullptr };
    HIRGlobal* vtbl { nullptr };
};

void emitDeletingThunk(VtableBuildCtx& vCtx, const ThunkTargetSpec& spec)
{
    const std::string d1Sym = vCtx.modCtx->abi->mangleDtorSymbol(*spec.vm, CtorDtorVariant::Complete);
    const std::string thunkSym
        = vCtx.modCtx->abi->mangleNonVirtualThunkSymbol(-static_cast<int64_t>(spec.subobjOff), spec.targetSym);
    if (vCtx.modCtx->emittedThunks.insert(thunkSym).second) {
        HIRFunction thk;
        initThunkHeader(thk, thunkSym, compiler::parse::TypeKind::Void,
            compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void));
        std::unique_ptr<HIRCallExpr> d1Call
            = compiler::hir::detail::makeDeclVoidCall(d1Sym, makeThisDeltaExpr(spec.delta));
        d1Call->callArgABIs.clear();
        thk.body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(d1Call)));
        std::unique_ptr<HIRCallExpr> delCall = compiler::hir::detail::makeDeclVoidCall(
            "_ZdlPv", makeThisDeltaExpr(-static_cast<int64_t>(spec.subobjOff)));
        delCall->callArgABIs.clear();
        thk.body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(delCall)));
        thk.body.push_back(std::make_unique<HIRReturnStmt>());
        vCtx.modCtx->module->functions.push_back(std::move(thk));
    }
    vCtx.vtbl->relocations.push_back(HIRDataReloc { spec.slotByteOff, thunkSym, 0 });
}

void emitNonDeletingThunk(VtableBuildCtx& vCtx, const ThunkTargetSpec& spec)
{
    const std::string thunkSym = vCtx.modCtx->abi->mangleNonVirtualThunkSymbol(spec.delta, spec.targetSym);
    if (vCtx.modCtx->emittedThunks.insert(thunkSym).second) {
        HIRFunction thk;
        initThunkHeader(thk, thunkSym, spec.vm->returnType, spec.vm->returnRichType);
        for (const compiler::parse::ParamDecl& param : spec.vm->params) {
            thk.paramTypes.push_back(param.type);
            thk.paramRichTypes.push_back(param.richType);
            thk.localTypes.push_back(param.type);
            thk.localRichTypes.push_back(param.richType);
            const uint64_t pSz
                = (param.richType.isPointer() || param.richType.isReference) ? 8u : param.richType.scalarSizeBytes();
            thk.localSizes.push_back(pSz);
        }
        auto fwd          = std::make_unique<HIRCallExpr>();
        fwd->type         = spec.vm->returnType;
        fwd->richType     = spec.vm->returnRichType;
        fwd->calleeSymbol = spec.targetSym;
        fwd->args.push_back(makeThisDeltaExpr(spec.delta));
        for (size_t pi = 0u; pi < spec.vm->params.size(); ++pi) {
            auto pr        = std::make_unique<HIRLocalRef>();
            pr->type       = spec.vm->params[pi].type;
            pr->richType   = spec.vm->params[pi].richType;
            pr->localIndex = static_cast<uint32_t>(pi + 1u);
            fwd->args.push_back(std::move(pr));
        }
        const bool isVoid = (spec.vm->returnType == compiler::parse::TypeKind::Void)
            && (!spec.vm->returnRichType.isPointer()) && (!spec.vm->returnRichType.isReference);
        if (isVoid) {
            thk.body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(fwd)));
            thk.body.push_back(std::make_unique<HIRReturnStmt>());
        } else {
            auto ret   = std::make_unique<HIRReturnStmt>();
            ret->value = std::move(fwd);
            thk.body.push_back(std::move(ret));
        }
        vCtx.modCtx->module->functions.push_back(std::move(thk));
    }
    vCtx.vtbl->relocations.push_back(HIRDataReloc { spec.slotByteOff, thunkSym, 0 });
}

void emitThunkAndReloc(VtableBuildCtx& vCtx, uint64_t slotByteOff, const compiler::parse::FunctionDecl* vm,
    uint64_t subobjOff, bool isDeletingSlot)
{
    const CtorDtorVariant dVar = isDeletingSlot ? CtorDtorVariant::Deleting : CtorDtorVariant::Complete;
    const std::string targetSym
        = vm->isDestructor ? vCtx.modCtx->abi->mangleDtorSymbol(*vm, dVar) : vCtx.modCtx->abi->mangleItaniumSymbol(*vm);
    const int64_t delta = computeMethodOwnerOffset(vCtx.sd, vm) - static_cast<int64_t>(subobjOff);
    if ((delta == 0) && (!(isDeletingSlot && (subobjOff != 0u)))) {
        vCtx.vtbl->relocations.push_back(HIRDataReloc { slotByteOff, targetSym, 0 });
        return;
    }
    const ThunkTargetSpec spec { slotByteOff, vm, targetSym, delta, subobjOff };
    if (isDeletingSlot && (subobjOff != 0u)) {
        emitDeletingThunk(vCtx, spec);
    } else {
        emitNonDeletingThunk(vCtx, spec);
    }
}

void writeSecondaryVbaseOffsets(VtableBuildCtx& vCtx, const compiler::parse::BaseSubobjectInfo& sub, uint64_t addrPt)
{
    const compiler::parse::StructDecl* subSd
        = compiler::hir::detail::findStructDecl(*vCtx.modCtx->tu, sub.baseQualifiedName);
    if (subSd == nullptr) {
        return;
    }
    for (size_t vk = 0u; vk < subSd->virtualBases.size(); ++vk) {
        int64_t vbOff = 0;
        for (const compiler::parse::BaseSubobjectInfo& vb : vCtx.sd->virtualBases) {
            if (vb.baseQualifiedName == subSd->virtualBases[vk].baseQualifiedName) {
                vbOff = static_cast<int64_t>(vb.offsetBytes);
                break;
            }
        }
        compiler::hir::detail::writeInt64LE(
            vCtx.vtbl->bytes, addrPt - (24u + (vk * 8u)), vbOff - static_cast<int64_t>(sub.offsetBytes));
    }
}

void emitOneSecondaryVtable(
    VtableBuildCtx& vCtx, const compiler::parse::BaseSubobjectInfo& sub, std::vector<bool>& secEmitted)
{
    if (sub.vptrIndex <= 0) {
        return;
    }
    const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
    if ((secIdx >= vCtx.sd->secondaryVtables.size()) || static_cast<bool>(secEmitted[secIdx])) {
        return;
    }
    secEmitted[secIdx]    = true;
    const uint64_t addrPt = vCtx.info->secAddrPoints[secIdx];
    writeSecondaryVbaseOffsets(vCtx, sub, addrPt);
    compiler::hir::detail::writeInt64LE(vCtx.vtbl->bytes, addrPt - 16u, -static_cast<int64_t>(sub.offsetBytes));
    vCtx.vtbl->relocations.push_back(HIRDataReloc { addrPt - 8u, *vCtx.rttiSym, 0 });
    const std::vector<compiler::parse::FunctionDecl*>& methods = vCtx.sd->secondaryVtables[secIdx];
    for (size_t si = 0u; si < methods.size(); ++si) {
        const compiler::parse::FunctionDecl* vm = methods[si];
        if ((vm != nullptr) && (!vm->isPureVirtual)) {
            const bool isDel = vm->isDestructor && (si > 0u) && (methods[si - 1u] == vm);
            emitThunkAndReloc(vCtx, addrPt + (si * 8u), vm, sub.offsetBytes, isDel);
        }
    }
}

void emitVttForClass(ModuleLowerCtx& ctx, const compiler::parse::StructDecl* sd, const std::string& ztvSym,
    const compiler::hir::detail::VtableLayoutInfo& vtblInfo)
{
    if (sd->virtualBases.empty()) {
        return;
    }
    const std::string zttSym = ctx.abi->mangleVttSymbol(sd->qualifiedName);
    if (ctx.emittedRtti.contains(zttSym)) {
        return;
    }
    ctx.emittedRtti.insert(zttSym);
    HIRGlobal ztt;
    ztt.symbolName  = zttSym;
    ztt.section     = SectionKind::Rodata;
    ztt.alignBytes  = 8u;
    ztt.comdatGroup = zttSym;
    ztt.isWeak      = true;
    ztt.relocations.push_back(HIRDataReloc { 0u, ztvSym, static_cast<int64_t>(vtblInfo.primaryAddrPoint) });
    for (const uint64_t secPt : vtblInfo.secAddrPoints) {
        if (secPt > 0u) {
            ztt.relocations.push_back(
                HIRDataReloc { ztt.relocations.size() * 8u, ztvSym, static_cast<int64_t>(secPt) });
        }
    }
    ztt.sizeBytes = ztt.relocations.size() * 8u;
    ztt.bytes.assign(ztt.sizeBytes, 0u);
    ctx.module->globals.push_back(std::move(ztt));
}

void emitPrimaryVtableSlots(VtableBuildCtx& vCtx)
{
    for (size_t vk = 0u; vk < vCtx.sd->virtualBases.size(); ++vk) {
        const uint64_t slotOff = vCtx.info->primaryAddrPoint - (24u + (vk * 8u));
        compiler::hir::detail::writeInt64LE(
            vCtx.vtbl->bytes, slotOff, static_cast<int64_t>(vCtx.sd->virtualBases[vk].offsetBytes));
    }
    vCtx.vtbl->relocations.push_back(HIRDataReloc { vCtx.info->primaryAddrPoint - 8u, *vCtx.rttiSym, 0 });
    for (size_t idx = 0u; idx < vCtx.sd->vtableMethods.size(); ++idx) {
        const compiler::parse::FunctionDecl* vm = vCtx.sd->vtableMethods[idx];
        if ((vm == nullptr) || vm->isPureVirtual) {
            continue;
        }
        const bool isDel          = vm->isDestructor && (idx > 0u) && (vCtx.sd->vtableMethods[idx - 1u] == vm);
        const std::string slotSym = vm->isDestructor
            ? vCtx.modCtx->abi->mangleDtorSymbol(*vm, isDel ? CtorDtorVariant::Deleting : CtorDtorVariant::Complete)
            : vCtx.modCtx->abi->mangleItaniumSymbol(*vm);
        vCtx.vtbl->relocations.push_back(HIRDataReloc { vCtx.info->primaryAddrPoint + (idx * 8u), slotSym, 0 });
    }
}

} // namespace

// clean-allow: CC-002
void lowerFunctionDecl(const compiler::parse::FunctionDecl* fn, const compiler::parse::TranslationUnit& tu,
    HIRModule& module, const std::unordered_map<std::string, std::string>& globalSymbols, const ABIInfo& abi,
    std::unordered_set<std::string>& emittedRtti)
{
    if (fn->isConsteval && (!fn->isVirtual)) {
        // [ISO/IEC 14882:2024 §7.7] Immediate functions exist only for compile-time evaluation.
        return;
    }
    if (fn->isCoroutine && (!fn->isDeclarationOnly) && (fn->body != nullptr)) {
        lowerCoroutineFunction(fn, tu, module, globalSymbols, abi, emittedRtti);
        return;
    }
    FuncLowerCtx ctx {};
    ctx.fn            = fn;
    ctx.tu            = &tu;
    ctx.module        = &module;
    ctx.globalSymbols = &globalSymbols;
    ctx.abi           = &abi;
    ctx.emittedRtti   = &emittedRtti;
    if (hasVirtualBasesForCtorDtor(fn, tu)) {
        ctx.variant          = CtorDtorVariant::Base;
        ctx.emitVirtualBases = false;
        lowerSingleFunctionVariant(ctx);
    }
    ctx.variant          = CtorDtorVariant::Complete;
    ctx.emitVirtualBases = true;
    lowerSingleFunctionVariant(ctx);
    const bool needDeletingDtor
        = fn->isDestructor && fn->isVirtual && (!fn->isDeclarationOnly) && (fn->body != nullptr);
    if (needDeletingDtor && (!fn->ownerStruct.empty())) {
        emitDeletingDtorD0(ctx);
    }
}

void emitClassVtableAndRtti(ModuleLowerCtx& ctx, const compiler::parse::StructDecl* sd)
{
    if ((!sd->isPolymorphic) && sd->virtualBases.empty()) {
        return;
    }
    compiler::parse::Type stT {};
    stT.base       = compiler::parse::BaseTypeKind::Struct;
    stT.structName = sd->qualifiedName;
    const std::string rttiSym
        = compiler::hir::detail::ensureTypeInfoGlobals(stT, *ctx.tu, *ctx.module, ctx.emittedRtti, *ctx.abi);
    const std::string ztvSym = ctx.abi->mangleVtableSymbol(sd->qualifiedName);
    if (ctx.emittedRtti.contains(ztvSym)) {
        return;
    }
    ctx.emittedRtti.insert(ztvSym);
    const compiler::hir::detail::VtableLayoutInfo vtblInfo = compiler::hir::detail::computeVtableLayout(sd, *ctx.tu);
    HIRGlobal vtbl;
    vtbl.symbolName = ztvSym;
    vtbl.section    = SectionKind::Rodata;
    vtbl.sizeBytes  = vtblInfo.totalBytes;
    vtbl.alignBytes = 8u;
    vtbl.bytes.assign(vtblInfo.totalBytes, 0u);
    vtbl.comdatGroup = ztvSym;
    vtbl.isWeak      = true;
    VtableBuildCtx vCtx { &ctx, sd, &vtblInfo, &rttiSym, &vtbl };
    emitPrimaryVtableSlots(vCtx);
    std::vector<bool> secEmitted(sd->secondaryVtables.size(), false);
    for (const compiler::parse::BaseSubobjectInfo& sub : sd->baseSubobjects) {
        emitOneSecondaryVtable(vCtx, sub, secEmitted);
    }
    for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
        emitOneSecondaryVtable(vCtx, vb, secEmitted);
    }
    ctx.module->globals.push_back(std::move(vtbl));
    emitVttForClass(ctx, sd, ztvSym, vtblInfo);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
