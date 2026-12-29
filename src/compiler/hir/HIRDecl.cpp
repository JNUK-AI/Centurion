/**
 * @file HIRDecl.cpp
 * @brief Translation-unit HIR lowering driver, symbol registration, and reachability pruning.
 */
#include "HIRDeclInternal.hpp"
#include <type_traits>

namespace compiler::hir {
namespace detail {
/// @cond INTERNAL
namespace {

void registerOneStructSymbols(ModuleLowerCtx& ctx, const compiler::parse::StructDecl* sd)
{
    for (const compiler::parse::FunctionDecl* method : sd->methods) {
        const std::string& qname  = method->qualifiedName.empty() ? method->name : method->qualifiedName;
        const std::string sym     = ctx.abi->mangleItaniumSymbol(*method);
        const std::string argcKey = qname + "#" + std::to_string(method->params.size());
        if (method->isConstMethod) {
            ctx.module->mangledSymbols[qname + "#const"] = sym;
            if (!ctx.module->mangledSymbols.contains(qname)) {
                ctx.module->mangledSymbols[qname] = sym;
            }
            if (!ctx.module->mangledSymbols.contains(argcKey)) {
                ctx.module->mangledSymbols[argcKey] = sym;
            }
        } else {
            ctx.module->mangledSymbols[qname]   = sym;
            ctx.module->mangledSymbols[argcKey] = sym;
        }
        if (method->isConstructor) {
            const std::string ctorKey               = sd->qualifiedName + "::__ctor";
            const std::string ctorArgcKey           = ctorKey + "#" + std::to_string(method->params.size());
            ctx.module->mangledSymbols[ctorKey]     = sym;
            ctx.module->mangledSymbols[ctorArgcKey] = sym;
        }
    }
    for (const compiler::parse::FunctionDecl* friendFn : sd->friendFunctions) {
        const std::string& qname          = friendFn->qualifiedName.empty() ? friendFn->name : friendFn->qualifiedName;
        const std::string sym             = ctx.abi->mangleItaniumSymbol(*friendFn);
        ctx.module->mangledSymbols[qname] = sym;
        if ((friendFn->name != qname) && (!ctx.module->mangledSymbols.contains(friendFn->name))) {
            ctx.module->mangledSymbols[friendFn->name] = sym;
        }
    }
}

void registerAllModuleSymbols(ModuleLowerCtx& ctx)
{
    for (const compiler::parse::FunctionDecl* fn : ctx.tu->functions) {
        const std::string& qname          = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
        const std::string sym             = ctx.abi->mangleItaniumSymbol(*fn);
        ctx.module->mangledSymbols[qname] = sym;
        if ((fn->name != qname) && (!ctx.module->mangledSymbols.contains(fn->name))) {
            ctx.module->mangledSymbols[fn->name] = sym;
        }
    }
    for (const compiler::parse::StructDecl* sd : ctx.tu->structs) {
        registerOneStructSymbols(ctx, sd);
    }
}

bool isDependentNestedStruct(const compiler::parse::TranslationUnit& tu, const compiler::parse::StructDecl* sd)
{
    if (sd->isTemplateInstantiation) {
        return false;
    }
    for (const compiler::parse::TemplateDecl* td : tu.templates) {
        if ((td != nullptr) && (td->templatedStruct != nullptr) && (!td->templatedStruct->qualifiedName.empty())
            && sd->qualifiedName.starts_with(td->templatedStruct->qualifiedName + "::")) {
            return true;
        }
    }
    return false;
}

void lowerAllTuFunctions(ModuleLowerCtx& ctx)
{
    for (const compiler::parse::StructDecl* sd : ctx.tu->structs) {
        if ((sd == nullptr) || isDependentNestedStruct(*ctx.tu, sd)) {
            continue;
        }
        for (const compiler::parse::FunctionDecl* method : sd->methods) {
            if (sd->isTemplateInstantiation && (method != nullptr) && (!method->isAnalyzed)) {
                continue;
            }
            compiler::hir::detail::lowerFunctionDecl(
                method, *ctx.tu, *ctx.module, ctx.globalSymbols, *ctx.abi, ctx.emittedRtti);
        }
        for (const compiler::parse::FunctionDecl* friendFn : sd->friendFunctions) {
            if ((!friendFn->isDeclarationOnly) && (friendFn->body != nullptr)) {
                compiler::hir::detail::lowerFunctionDecl(
                    friendFn, *ctx.tu, *ctx.module, ctx.globalSymbols, *ctx.abi, ctx.emittedRtti);
            }
        }
    }
    for (const compiler::parse::FunctionDecl* fn : ctx.tu->functions) {
        compiler::hir::detail::lowerFunctionDecl(
            fn, *ctx.tu, *ctx.module, ctx.globalSymbols, *ctx.abi, ctx.emittedRtti);
    }
}

void emitGlobalAtexit(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* gvSd)
{
    if ((gvSd == nullptr) || (!gvSd->hasDestructor) || (gvSd->destructor == nullptr)) {
        return;
    }
    auto atexitCall          = std::make_unique<HIRCallExpr>();
    atexitCall->type         = compiler::parse::TypeKind::Int32;
    atexitCall->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
    atexitCall->calleeSymbol = gv->isThreadLocal ? "__cxa_thread_atexit" : "__cxa_atexit";
    atexitCall->args.push_back(
        makeGlobalAddrExpr(dCtx.modCtx->abi->mangleDtorSymbol(*gvSd->destructor, CtorDtorVariant::Complete), false));
    atexitCall->callArgABIs.push_back(SysVParamABI {});
    atexitCall->args.push_back(makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal));
    atexitCall->callArgABIs.push_back(SysVParamABI {});
    atexitCall->args.push_back(compiler::hir::detail::makeDeclIntConst(0, compiler::hir::detail::makeDeclU64Type()));
    atexitCall->callArgABIs.push_back(SysVParamABI {});
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(atexitCall)));
}

void emitGlobalVptrAtOffset(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const std::string& ztvSym,
    uint64_t targetOffset, uint64_t addrPoint)
{
    const compiler::parse::Type u64T           = compiler::hir::detail::makeDeclU64Type();
    std::unique_ptr<HIRGlobalAddrExpr> ztvAddr = makeGlobalAddrExpr(ztvSym, false);
    auto vptrVal                               = std::make_unique<HIRBinaryExpr>();
    vptrVal->type                              = compiler::parse::TypeKind::Int64;
    vptrVal->richType                          = u64T;
    vptrVal->op                                = compiler::parse::BinaryOp::Add;
    vptrVal->lhs                               = std::move(ztvAddr);
    vptrVal->rhs = compiler::hir::detail::makeDeclIntConst(static_cast<int64_t>(addrPoint), u64T);

    auto store       = std::make_unique<HIRStoreMemExpr>();
    store->type      = compiler::parse::TypeKind::Int64;
    store->richType  = u64T;
    store->address   = (targetOffset == 0u)
          ? std::unique_ptr<HIRExpr>(makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal))
          : dCtx.state->adjustPtrStatic(
              makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal), static_cast<int64_t>(targetOffset), false);
    store->value     = std::move(vptrVal);
    store->sizeBytes = 8u;
    dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(store)));
}

struct GlobalSubobjVptrCtx {
    DynInitCtx* dCtx { nullptr };
    const compiler::parse::GlobalVarDecl* gv { nullptr };
    const std::string* ztvSym { nullptr };
    uint64_t baseOffset { 0u };
};

void emitGlobalSubobjectVptrs(const GlobalSubobjVptrCtx& vCtx,
    const std::vector<compiler::parse::BaseSubobjectInfo>& list, const std::vector<uint64_t>& secAddrPoints)
{
    for (const compiler::parse::BaseSubobjectInfo& sub : list) {
        if ((sub.vptrIndex > 0) && (static_cast<size_t>(sub.vptrIndex - 1) < secAddrPoints.size())) {
            emitGlobalVptrAtOffset(*vCtx.dCtx, vCtx.gv, *vCtx.ztvSym, vCtx.baseOffset + sub.offsetBytes,
                secAddrPoints[static_cast<size_t>(sub.vptrIndex - 1)]);
        }
    }
}

struct GlobalVptrWork {
    const compiler::parse::StructDecl* sd;
    uint64_t baseOffset;
    int depth;
};

void enqueueGlobalVptrFields(
    const compiler::parse::TranslationUnit& tu, const GlobalVptrWork& cur, std::vector<GlobalVptrWork>& work)
{
    for (const compiler::parse::StructField& field : cur.sd->fields) {
        if ((field.type.base != compiler::parse::BaseTypeKind::Struct) || field.type.isPointer()
            || field.type.isReference) {
            continue;
        }
        const compiler::parse::StructDecl* fSd = compiler::hir::detail::findStructDecl(tu, field.type.structName);
        if (!structNeedsVptrInit(tu, fSd, 0)) {
            continue;
        }
        const uint64_t fOff = cur.baseOffset + field.offsetBytes;
        const size_t count  = field.type.isArray() ? static_cast<size_t>(field.type.arrayLength) : 1u;
        for (size_t idx = 0u; idx < count; ++idx) {
            work.push_back({ fSd, fOff + (idx * std::max<uint64_t>(1u, fSd->sizeBytes)), cur.depth + 1 });
        }
    }
}

void emitGlobalStructVptrsAt(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* rootSd, uint64_t off)
{
    std::vector<GlobalVptrWork> work { { rootSd, off, 0 } };
    while (!work.empty()) {
        const GlobalVptrWork cur = work.back();
        work.pop_back();
        if ((cur.sd == nullptr) || (cur.depth > 16)) {
            continue;
        }
        if (cur.sd->isPolymorphic || (!cur.sd->virtualBases.empty())) {
            const VtableLayoutInfo vtblInfo = computeVtableLayout(cur.sd, *dCtx.modCtx->tu);
            const std::string ztvSym        = dCtx.modCtx->abi->mangleVtableSymbol(cur.sd->qualifiedName);
            emitGlobalVptrAtOffset(dCtx, gv, ztvSym, cur.baseOffset, vtblInfo.primaryAddrPoint);
            const GlobalSubobjVptrCtx vCtx { &dCtx, gv, &ztvSym, cur.baseOffset };
            emitGlobalSubobjectVptrs(vCtx, cur.sd->baseSubobjects, vtblInfo.secAddrPoints);
            emitGlobalSubobjectVptrs(vCtx, cur.sd->virtualBases, vtblInfo.secAddrPoints);
        }
        enqueueGlobalVptrFields(*dCtx.modCtx->tu, cur, work);
    }
}

void emitGlobalVptrStores(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* elemSd)
{
    if ((elemSd == nullptr) || gv->type.isReference || gv->type.isPointer()
        || !structNeedsVptrInit(*dCtx.modCtx->tu, elemSd, 0)) {
        return;
    }
    if (gv->type.isArray()) {
        const uint64_t elemSz = std::max<uint64_t>(1u, elemSd->sizeBytes);
        const size_t count    = (gv->type.arrayLength > 0u) ? static_cast<size_t>(gv->type.arrayLength) : 0u;
        for (size_t idx = 0u; idx < count; ++idx) {
            emitGlobalStructVptrsAt(dCtx, gv, elemSd, idx * elemSz);
        }
        return;
    }
    emitGlobalStructVptrsAt(dCtx, gv, elemSd, 0u);
}

void emitDynamicGlobalInitValues(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* gvSd)
{
    if ((gvSd != nullptr) && (!gv->type.isReference) && (!gv->type.isArray())) {
        emitDynamicGlobalStructBrace(dCtx, gv, gvSd);
        emitGlobalVptrStores(dCtx, gv, gvSd);
        return;
    }
    if (gv->type.isArray() && (!gv->type.isReference)) {
        const DynArrayInitSpec aSpec { &gv->type, 0u, 0u, &gv->initValues, true, gv };
        emitDynamicGlobalArrayElems(dCtx, aSpec);
        emitGlobalVptrStores(dCtx, gv, gvSd);
        return;
    }
    if (gv->initValues.size() == 1u) {
        auto st       = std::make_unique<HIRStoreMemExpr>();
        st->type      = gv->type.toTypeKind();
        st->richType  = gv->type;
        st->address   = makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal);
        st->value     = dCtx.state->wrapImplicitCast(dCtx.state->lowerExpr(gv->initValues[0]), gv->type);
        st->sizeBytes = compiler::hir::detail::clampStoreWidth(gv->type.scalarSizeBytes());
        dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(st)));
    }
}

void emitGlobalArrayDefaultInits(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv,
    const compiler::parse::StructDecl* elemSd, const std::string& ctorKey, bool hasCtor)
{
    const uint64_t elemSz            = std::max<uint64_t>(1u, elemSd->sizeBytes);
    const size_t count               = (gv->type.arrayLength > 0u) ? static_cast<size_t>(gv->type.arrayLength) : 0u;
    const compiler::parse::Type ptrT = compiler::hir::detail::makeDeclU64Type();
    const uint32_t baseSlot
        = dCtx.state->declareLocal("__ginit_arr_" + std::to_string(dCtx.initFn->localTypes.size()), ptrT);
    auto saveBase         = std::make_unique<HIRVarDeclStmt>();
    saveBase->type        = compiler::parse::TypeKind::Int64;
    saveBase->richType    = ptrT;
    saveBase->localIndex  = baseSlot;
    saveBase->initializer = makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal);
    dCtx.initFn->body.push_back(std::move(saveBase));
    for (size_t idx = 0u; idx < count; ++idx) {
        if (hasCtor) {
            std::unique_ptr<HIRExpr> elemAddr = dCtx.state->adjustPtrStatic(
                compiler::hir::detail::makeDeclLocalRef(baseSlot, ptrT), static_cast<int64_t>(idx * elemSz), false);
            std::unique_ptr<HIRCallExpr> ccall = compiler::hir::detail::makeDeclVoidCall(
                dCtx.modCtx->module->mangledSymbols.at(ctorKey), std::move(elemAddr));
            dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(ccall)));
        } else {
            dCtx.state->emitStructDefaultMemberInits(elemSd, baseSlot, idx * elemSz, {}, true, dCtx.initFn->body, true);
        }
    }
    if (!hasCtor) {
        emitGlobalVptrStores(dCtx, gv, elemSd);
    }
}

void emitGlobalDefaultOrVptr(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* elemSd)
{
    const std::string ctorKey = elemSd->qualifiedName + "::__ctor#0";
    const bool hasCtor        = dCtx.modCtx->module->mangledSymbols.contains(ctorKey);
    if (gv->type.isArray()) {
        emitGlobalArrayDefaultInits(dCtx, gv, elemSd, ctorKey, hasCtor);
        return;
    }
    if (hasCtor) {
        std::unique_ptr<HIRCallExpr> ccall = compiler::hir::detail::makeDeclVoidCall(
            dCtx.modCtx->module->mangledSymbols.at(ctorKey), makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal));
        dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(ccall)));
        return;
    }
    emitDynamicGlobalStructBrace(dCtx, gv, elemSd);
    emitGlobalVptrStores(dCtx, gv, elemSd);
}

void emitDynamicGlobalBody(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv,
    const compiler::parse::StructDecl* gvSd, const compiler::parse::StructDecl* elemSd, bool needsGlobalVptr)
{
    if (gv->resolvedCtorDecl != nullptr) {
        emitDynamicGlobalCtor(dCtx, gv);
    } else if (gv->initializer != nullptr) {
        const auto* initList = dynamic_cast<const compiler::parse::InitListExpr*>(gv->initializer);
        if ((initList != nullptr) && initList->elements.empty() && needsGlobalVptr) {
            emitGlobalDefaultOrVptr(dCtx, gv, elemSd);
        } else {
            emitGlobalDirectInit(dCtx, gv, gvSd);
        }
    } else if (!gv->initValues.empty()) {
        emitDynamicGlobalInitValues(dCtx, gv, elemSd);
    } else if (needsGlobalVptr) {
        emitGlobalDefaultOrVptr(dCtx, gv, elemSd);
    } else {
        // No initializer payload.
    }
}

void emitOneDynamicGlobal(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv)
{
    const bool isStructObj = (gv->type.base == compiler::parse::BaseTypeKind::Struct) && (gv->type.pointerDepth == 0u)
        && !gv->type.isReference;
    const compiler::parse::StructDecl* elemSd
        = isStructObj ? compiler::hir::detail::findStructDecl(*dCtx.modCtx->tu, gv->type.structName) : nullptr;
    const compiler::parse::StructDecl* gvSd = (isStructObj && !gv->type.isArray()) ? elemSd : nullptr;
    const bool needsGlobalVptr              = structNeedsVptrInit(*dCtx.modCtx->tu, elemSd, 0);
    if (gv->hasConstInitBytes && needsGlobalVptr) {
        emitGlobalVptrStores(dCtx, gv, elemSd);
        emitGlobalAtexit(dCtx, gv, gvSd);
        return;
    }
    emitDynamicGlobalBody(dCtx, gv, gvSd, elemSd, needsGlobalVptr);
    emitGlobalAtexit(dCtx, gv, gvSd);
}

void lowerDynamicGlobalInits(ModuleLowerCtx& ctx)
{
    if (ctx.dynamicGlobals.empty()) {
        return;
    }
    HIRFunction initFn;
    initFn.sourceName     = "__centurion_global_init";
    initFn.symbolName     = "__centurion_global_init";
    initFn.returnType     = compiler::parse::TypeKind::Void;
    initFn.returnRichType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
    initFn.hasBody        = true;
    compiler::hir::detail::LoweringState initState(
        *ctx.tu, *ctx.module, ctx.module->mangledSymbols, ctx.globalSymbols, initFn, *ctx.abi, ctx.emittedRtti);
    DynInitCtx dCtx { &ctx, &initState, &initFn };
    for (const compiler::parse::GlobalVarDecl* gv : ctx.dynamicGlobals) {
        emitOneDynamicGlobal(dCtx, gv);
    }
    initFn.body.push_back(std::make_unique<HIRReturnStmt>());
    ctx.module->functions.push_back(std::move(initFn));

    HIRGlobal initArr;
    initArr.symbolName = ".Linit_array_0";
    initArr.section    = SectionKind::InitArray;
    initArr.sizeBytes  = 8u;
    initArr.alignBytes = 8u;
    initArr.bytes.assign(8u, 0u);
    initArr.relocations.push_back(HIRDataReloc { 0u, "__centurion_global_init", 0 });
    ctx.module->globals.push_back(std::move(initArr));
}

struct RefCollectStack {
    std::vector<const HIRExpr*> exprs;
    std::vector<const HIRStmt*> stmts;
    std::unordered_set<std::string> refs;
};

void pushOptExpr(std::vector<const HIRExpr*>& exprs, const HIRExpr* expr)
{
    if (expr != nullptr) {
        exprs.push_back(expr);
    }
}

void pushOptStmt(std::vector<const HIRStmt*>& stmts, const HIRStmt* stmt)
{
    if (stmt != nullptr) {
        stmts.push_back(stmt);
    }
}

void pushStmtList(std::vector<const HIRStmt*>& out, const std::vector<std::unique_ptr<HIRStmt>>& list)
{
    for (const std::unique_ptr<HIRStmt>& st : list) {
        pushOptStmt(out, st.get());
    }
}

void pushExprList(std::vector<const HIRExpr*>& out, const std::vector<std::unique_ptr<HIRExpr>>& list)
{
    for (const std::unique_ptr<HIRExpr>& ex : list) {
        pushOptExpr(out, ex.get());
    }
}

bool collectExprRefsBasic(const HIRExpr* expr, RefCollectStack& stk)
{
    const auto* g = dynamic_cast<const HIRGlobalAddrExpr*>(expr);
    if (g != nullptr) {
        stk.refs.insert(g->symbolName);
        return true;
    }
    const auto* c = dynamic_cast<const HIRCallExpr*>(expr);
    if (c != nullptr) {
        stk.refs.insert(c->calleeSymbol);
        pushExprList(stk.exprs, c->args);
        pushOptExpr(stk.exprs, c->aggRetDest.get());
        return true;
    }
    const auto* ci = dynamic_cast<const HIRCallIndirectExpr*>(expr);
    if (ci != nullptr) {
        pushOptExpr(stk.exprs, ci->calleeAddr.get());
        pushExprList(stk.exprs, ci->args);
        pushOptExpr(stk.exprs, ci->aggRetDest.get());
        return true;
    }
    const auto* at = dynamic_cast<const HIRAtomicExpr*>(expr);
    if (at != nullptr) {
        pushOptExpr(stk.exprs, at->ptr.get());
        pushOptExpr(stk.exprs, at->value.get());
        pushOptExpr(stk.exprs, at->expectedPtr.get());
        return true;
    }
    return false;
}

bool collectExprRefsOps(const HIRExpr* expr, RefCollectStack& stk)
{
    const auto* ld = dynamic_cast<const HIRLoadMemExpr*>(expr);
    if (ld != nullptr) {
        pushOptExpr(stk.exprs, ld->address.get());
        return true;
    }
    const auto* st = dynamic_cast<const HIRStoreMemExpr*>(expr);
    if (st != nullptr) {
        pushOptExpr(stk.exprs, st->address.get());
        pushOptExpr(stk.exprs, st->value.get());
        return true;
    }
    const auto* ca = dynamic_cast<const HIRCastExpr*>(expr);
    if (ca != nullptr) {
        pushOptExpr(stk.exprs, ca->value.get());
        return true;
    }
    const auto* un = dynamic_cast<const HIRUnaryExpr*>(expr);
    if (un != nullptr) {
        pushOptExpr(stk.exprs, un->operand.get());
        return true;
    }
    const auto* bn = dynamic_cast<const HIRBinaryExpr*>(expr);
    if (bn != nullptr) {
        pushOptExpr(stk.exprs, bn->lhs.get());
        pushOptExpr(stk.exprs, bn->rhs.get());
        return true;
    }
    return false;
}

void collectExprRefsMore(const HIRExpr* expr, RefCollectStack& stk)
{
    const auto* lg = dynamic_cast<const HIRLogicalExpr*>(expr);
    if (lg != nullptr) {
        pushOptExpr(stk.exprs, lg->lhs.get());
        pushOptExpr(stk.exprs, lg->rhs.get());
        return;
    }
    const auto* tr = dynamic_cast<const HIRTernaryExpr*>(expr);
    if (tr != nullptr) {
        pushOptExpr(stk.exprs, tr->condition.get());
        pushOptExpr(stk.exprs, tr->thenExpr.get());
        pushOptExpr(stk.exprs, tr->elseExpr.get());
        return;
    }
    const auto* as = dynamic_cast<const HIRAssignExpr*>(expr);
    if (as != nullptr) {
        pushOptExpr(stk.exprs, as->value.get());
        return;
    }
    const auto* va = dynamic_cast<const HIRVaStartExpr*>(expr);
    if (va != nullptr) {
        pushOptExpr(stk.exprs, va->vaListAddr.get());
        return;
    }
    const auto* dc = dynamic_cast<const HIRDynCastExpr*>(expr);
    if (dc != nullptr) {
        pushOptExpr(stk.exprs, dc->srcPtr.get());
        return;
    }
    const auto* th = dynamic_cast<const HIRThrowExpr*>(expr);
    if (th != nullptr) {
        pushOptExpr(stk.exprs, th->value.get());
        return;
    }
    const auto* sq = dynamic_cast<const HIRSeqExpr*>(expr);
    if (sq != nullptr) {
        pushStmtList(stk.stmts, sq->stmts);
        pushOptExpr(stk.exprs, sq->result.get());
    }
}

bool collectStmtRefsSimple(const HIRStmt* stmt, RefCollectStack& stk)
{
    const auto* vd = dynamic_cast<const HIRVarDeclStmt*>(stmt);
    if (vd != nullptr) {
        pushOptExpr(stk.exprs, vd->initializer.get());
        pushExprList(stk.exprs, vd->initValues);
        return true;
    }
    const auto* rt = dynamic_cast<const HIRReturnStmt*>(stmt);
    if (rt != nullptr) {
        pushOptExpr(stk.exprs, rt->value.get());
        return true;
    }
    const auto* es = dynamic_cast<const HIRExprStmt*>(stmt);
    if (es != nullptr) {
        pushOptExpr(stk.exprs, es->expr.get());
        return true;
    }
    const auto* ifs = dynamic_cast<const HIRIfStmt*>(stmt);
    if (ifs != nullptr) {
        pushOptExpr(stk.exprs, ifs->condition.get());
        pushStmtList(stk.stmts, ifs->thenStmts);
        pushStmtList(stk.stmts, ifs->elseStmts);
        return true;
    }
    return false;
}

bool collectStmtRefsLoops(const HIRStmt* stmt, RefCollectStack& stk)
{
    const auto* ws = dynamic_cast<const HIRWhileStmt*>(stmt);
    if (ws != nullptr) {
        pushOptExpr(stk.exprs, ws->condition.get());
        pushStmtList(stk.stmts, ws->body);
        return true;
    }
    const auto* fs = dynamic_cast<const HIRForStmt*>(stmt);
    if (fs != nullptr) {
        pushOptStmt(stk.stmts, fs->init.get());
        pushOptExpr(stk.exprs, fs->condition.get());
        pushOptExpr(stk.exprs, fs->increment.get());
        pushStmtList(stk.stmts, fs->body);
        return true;
    }
    const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(stmt);
    if (dw != nullptr) {
        pushStmtList(stk.stmts, dw->body);
        pushOptExpr(stk.exprs, dw->condition.get());
        return true;
    }
    return false;
}

void collectStmtRefsOther(const HIRStmt* stmt, RefCollectStack& stk)
{
    const auto* sw = dynamic_cast<const HIRSwitchStmt*>(stmt);
    if (sw != nullptr) {
        pushOptExpr(stk.exprs, sw->condition.get());
        for (const HIRSwitchCase& sc : sw->cases) {
            pushStmtList(stk.stmts, sc.body);
        }
        return;
    }
    const auto* lb = dynamic_cast<const HIRLabelStmt*>(stmt);
    if (lb != nullptr) {
        pushOptStmt(stk.stmts, lb->stmt.get());
        return;
    }
    const auto* am = dynamic_cast<const HIRAsmStmt*>(stmt);
    if (am != nullptr) {
        pushExprList(stk.exprs, am->outputAddrs);
        pushExprList(stk.exprs, am->inputs);
        return;
    }
    const auto* ts = dynamic_cast<const HIRTryStmt*>(stmt);
    if (ts != nullptr) {
        pushStmtList(stk.stmts, ts->tryBody);
        for (const HIRCatchHandler& handler : ts->handlers) {
            pushStmtList(stk.stmts, handler.body);
        }
        pushStmtList(stk.stmts, ts->cleanupBody);
        return;
    }
    const auto* bl = dynamic_cast<const HIRBlockStmt*>(stmt);
    if (bl != nullptr) {
        pushStmtList(stk.stmts, bl->stmts);
    }
}

void drainRefCollectStack(RefCollectStack& stk)
{
    while ((!stk.exprs.empty()) || (!stk.stmts.empty())) {
        if (!stk.exprs.empty()) {
            const HIRExpr* expr = stk.exprs.back();
            stk.exprs.pop_back();
            if ((!collectExprRefsBasic(expr, stk)) && (!collectExprRefsOps(expr, stk))) {
                collectExprRefsMore(expr, stk);
            }
        } else {
            const HIRStmt* stmt = stk.stmts.back();
            stk.stmts.pop_back();
            if ((!collectStmtRefsSimple(stmt, stk)) && (!collectStmtRefsLoops(stmt, stk))) {
                collectStmtRefsOther(stmt, stk);
            }
        }
    }
}

bool collectReachableRoots(
    const HIRModule& module, std::unordered_set<std::string>& reachable, std::vector<std::string>& worklist)
{
    bool hasStrongRoot = false;
    auto markRoot      = [&](const std::string& sym) {
        if ((!sym.empty()) && reachable.insert(sym).second) {
            worklist.push_back(sym);
        }
    };
    for (const HIRFunction& fn : module.functions) {
        if (fn.hasBody && ((!fn.isWeak) || fn.isExplicitWeak)) {
            hasStrongRoot = true;
            markRoot(fn.symbolName);
        }
    }
    for (const HIRGlobal& gl : module.globals) {
        for (const HIRDataReloc& rel : gl.relocations) {
            if (!rel.symbolName.empty()) {
                hasStrongRoot = true;
                markRoot(rel.symbolName);
            }
        }
    }
    return hasStrongRoot;
}

void expandReachableSymbol(const std::unordered_map<std::string, std::vector<size_t>>& symToFnIdx,
    const HIRModule& module, const std::string& sym, std::unordered_set<std::string>& reachable,
    std::vector<std::string>& worklist)
{
    const decltype((symToFnIdx).end()) it = symToFnIdx.find(sym);
    if (it == symToFnIdx.end()) {
        return;
    }
    RefCollectStack stk;
    for (const size_t idx : it->second) {
        pushStmtList(stk.stmts, module.functions[idx].body);
    }
    drainRefCollectStack(stk);
    for (const std::string& ref : stk.refs) {
        if ((!ref.empty()) && reachable.insert(ref).second) {
            worklist.push_back(ref);
        }
    }
}

void pruneUnreferencedWeakFunctions(HIRModule& module)
{
    // [ISO/IEC 14882:2024 §6.3] Omit unreferenced inline/comdat functions that are not ODR-used.
    std::unordered_map<std::string, std::vector<size_t>> symToFnIdx;
    for (size_t idx = 0u; idx < module.functions.size(); ++idx) {
        if (module.functions[idx].hasBody) {
            symToFnIdx[module.functions[idx].symbolName].push_back(idx);
        }
    }
    std::unordered_set<std::string> reachable;
    std::vector<std::string> worklist;
    if (!collectReachableRoots(module, reachable, worklist)) {
        return;
    }
    while (!worklist.empty()) {
        const std::string sym = std::move(worklist.back());
        worklist.pop_back();
        expandReachableSymbol(symToFnIdx, module, sym, reachable, worklist);
    }
    std::vector<HIRFunction> kept;
    kept.reserve(module.functions.size());
    for (HIRFunction& fn : module.functions) {
        if ((!fn.hasBody) || (!fn.isWeak) || fn.isExplicitWeak || reachable.contains(fn.symbolName)) {
            kept.push_back(std::move(fn));
        }
    }
    module.functions = std::move(kept);
}

} // namespace
/// @endcond

} // namespace detail

HIRModule HIRLowerer::lower(const compiler::parse::TranslationUnit& tu, const ABIInfo& abi)
{
    HIRModule module;
    detail::ModuleLowerCtx ctx {};
    ctx.tu     = &tu;
    ctx.abi    = &abi;
    ctx.module = &module;

    detail::registerAllModuleSymbols(ctx);
    for (const compiler::parse::GlobalVarDecl* gv : tu.globals) {
        detail::lowerOneGlobalVar(ctx, gv);
    }
    for (const compiler::parse::StructDecl* sd : tu.structs) {
        detail::emitClassVtableAndRtti(ctx, sd);
    }
    detail::lowerAllTuFunctions(ctx);
    detail::lowerDynamicGlobalInits(ctx);
    detail::pruneUnreferencedWeakFunctions(module);
    return module;
}

} // namespace compiler::hir
