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

void emitOneDynamicGlobal(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv)
{
    const compiler::parse::StructDecl* gvSd
        = ((gv->type.base == compiler::parse::BaseTypeKind::Struct) && (gv->type.pointerDepth == 0u))
        ? compiler::hir::detail::findStructDecl(*dCtx.modCtx->tu, gv->type.structName)
        : nullptr;
    if (gv->resolvedCtorDecl != nullptr) {
        emitDynamicGlobalCtor(dCtx, gv);
    } else if (gv->initializer != nullptr) {
        emitGlobalDirectInit(dCtx, gv, gvSd);
    } else if (!gv->initValues.empty()) {
        if ((gvSd != nullptr) && (!gv->type.isReference) && (!gv->type.isArray())) {
            emitDynamicGlobalStructBrace(dCtx, gv, gvSd);
        } else if (gv->type.isArray() && (!gv->type.isReference)) {
            const DynArrayInitSpec aSpec { &gv->type, 0u, 0u, &gv->initValues, true, gv };
            emitDynamicGlobalArrayElems(dCtx, aSpec);
        } else if (gv->initValues.size() == 1u) {
            auto st       = std::make_unique<HIRStoreMemExpr>();
            st->type      = gv->type.toTypeKind();
            st->richType  = gv->type;
            st->address   = makeGlobalAddrExpr(gv->qualifiedName, gv->isThreadLocal);
            st->value     = dCtx.state->wrapImplicitCast(dCtx.state->lowerExpr(gv->initValues[0]), gv->type);
            st->sizeBytes = compiler::hir::detail::clampStoreWidth(gv->type.scalarSizeBytes());
            dCtx.initFn->body.push_back(compiler::hir::detail::makeDeclExprStmt(std::move(st)));
        } else {
            // Unsupported dynamic global shape needs no synthetic store.
        }
    } else {
        // No initializer payload.
    }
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
