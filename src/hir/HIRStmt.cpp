/**
 * @file HIRStmt.cpp
 * @brief Statement, exception-handler, cleanup, and stackless coroutine HIR lowering.
 */
#include "HIRInternal.hpp"

namespace compiler::hir_detail {

std::unique_ptr<HIRExpr> makeFramePtrAt(uint32_t frameLocalIdx, uint64_t byteOffset)
{
    auto base = std::make_unique<HIRLocalRef>();
    base->type = TypeKind::Int64;
    base->richType.base = BaseTypeKind::UInt64;
    base->localIndex = frameLocalIdx;
    if (byteOffset == 0) {
        return base;
    }
    auto off = std::make_unique<HIRIntConst>();
    off->type = TypeKind::Int64;
    off->richType.base = BaseTypeKind::UInt64;
    off->value = static_cast<int64_t>(byteOffset);
    auto add = std::make_unique<HIRBinaryExpr>();
    add->type = TypeKind::Int64;
    add->richType.base = BaseTypeKind::UInt64;
    add->op = BinaryOp::Add;
    add->lhs = std::move(base);
    add->rhs = std::move(off);
    return add;
}

std::unique_ptr<HIRStmt> makeFrameStore(
    uint32_t frameLocalIdx,
    uint64_t byteOffset,
    std::unique_ptr<HIRExpr> valueExpr,
    uint8_t sizeBytes)
{
    auto st = std::make_unique<HIRStoreMemExpr>();
    st->type = (sizeBytes == 8) ? TypeKind::Int64 : TypeKind::Int32;
    st->richType = valueExpr->richType;
    st->address = makeFramePtrAt(frameLocalIdx, byteOffset);
    st->value = std::move(valueExpr);
    st->sizeBytes = sizeBytes;
    auto es = std::make_unique<HIRExprStmt>();
    es->expr = std::move(st);
    return es;
}

std::unique_ptr<HIRExpr> makeI64Const(int64_t val)
{
    auto c = std::make_unique<HIRIntConst>();
    c->type = TypeKind::Int64;
    c->richType.base = BaseTypeKind::Int64;
    c->value = val;
    return c;
}

void collectCoroLocals(
    const Stmt* stmt,
    const LoweringState& state,
    std::vector<std::pair<std::string, uint64_t>>& outLocals)
{
    if (stmt == nullptr) {
        return;
    }
    auto record = [&](const std::string& name, const Type& t) {
        for (const auto& entry : outLocals) {
            if (entry.first == name) {
                return;
            }
        }
        uint64_t sz = state.sizeOfType(t);
        if (sz < 8) {
            sz = 8;
        }
        sz = ((sz + 7u) / 8u) * 8u;
        outLocals.emplace_back(name, sz);
    };
    if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
        for (const Stmt* child : blk->statements) {
            collectCoroLocals(child, state, outLocals);
        }
    } else if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
        record(vd->name, vd->richType);
    } else if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
        collectCoroLocals(ifs->init, state, outLocals);
        collectCoroLocals(ifs->thenBranch, state, outLocals);
        collectCoroLocals(ifs->elseBranch, state, outLocals);
    } else if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
        collectCoroLocals(ws->body, state, outLocals);
    } else if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
        collectCoroLocals(fs->init, state, outLocals);
        collectCoroLocals(fs->body, state, outLocals);
    } else if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
        collectCoroLocals(dw->body, state, outLocals);
    } else if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
        collectCoroLocals(sw->init, state, outLocals);
        for (const Stmt* ls : sw->leadingStmts) {
            collectCoroLocals(ls, state, outLocals);
        }
        for (const SwitchCase& sc : sw->cases) {
            for (const Stmt* s : sc.body) {
                collectCoroLocals(s, state, outLocals);
            }
        }
    } else if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
        collectCoroLocals(ts->tryBody, state, outLocals);
        for (const CatchClause& cc : ts->catches) {
            if (!cc.varName.empty()) {
                record(cc.varName, cc.catchType);
            }
            collectCoroLocals(cc.body, state, outLocals);
        }
    } else if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
        collectCoroLocals(ls->stmt, state, outLocals);
    } else if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
        if (!rf->bindingNames.empty()) {
            for (const std::string& bName : rf->bindingNames) {
                record(bName, rf->elemType);
            }
        } else {
            record(rf->varName, rf->varType);
        }
        collectCoroLocals(rf->body, state, outLocals);
    }
}

/**
 * @brief Check if any statement in a subtree contains a ThrowExpr.
 * @param stmt Root AST statement.
 * @return True if any ThrowExpr exists in the subtree.
 * @satisfies REQ-CPP23-14-03
 */
bool stmtHasThrowExpr(const Stmt* stmt)
{
    if (stmt == nullptr) {
        return false;
    }
    if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
        for (const Stmt* s : blk->statements) {
            if (stmtHasThrowExpr(s)) {
                return true;
            }
        }
        return false;
    }
    if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
        return dynamic_cast<const ThrowExpr*>(es->expr) != nullptr;
    }
    if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
        return stmtHasThrowExpr(ifs->thenBranch) || stmtHasThrowExpr(ifs->elseBranch);
    }
    if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
        return stmtHasThrowExpr(ws->body);
    }
    if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
        return stmtHasThrowExpr(fs->init) || stmtHasThrowExpr(fs->body);
    }
    if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
        if (stmtHasThrowExpr(ts->tryBody)) {
            return true;
        }
        for (const CatchClause& cc : ts->catches) {
            if (stmtHasThrowExpr(cc.body)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Check if any function in a translation unit throws an exception.
 * @param tu TranslationUnit to inspect.
 * @return True if any function body contains a ThrowExpr.
 * @satisfies REQ-CPP23-14-03
 */
bool tuHasThrowExpr(const TranslationUnit& tu)
{
    for (const FunctionDecl* f : tu.functions) {
        if (f != nullptr && stmtHasThrowExpr(f->body)) {
            return true;
        }
    }
    return false;
}

const FunctionDecl* findCoroStructMethod(const StructDecl* sd, const std::string& methodName)
{
    if (sd == nullptr) {
        return nullptr;
    }
    for (const FunctionDecl* m : sd->methods) {
        if (m != nullptr && m->name == methodName) {
            return m;
        }
    }
    return nullptr;
}

void lowerCoroutineFunction(
    const FunctionDecl* fn,
    const TranslationUnit& tu,
    HIRModule& module,
    const std::unordered_map<std::string, std::string>& globalSymbols,
    const ABIInfo& abi,
    std::unordered_set<std::string>& emittedRtti)
{
    const std::string entrySym = abi.mangleItaniumSymbol(*fn);
    const std::string resumeSym = entrySym + ".__coro_resume";
    const std::string destroySym = entrySym + ".__coro_destroy";

    // [ISO/IEC 14882:2024 §9.5.4] Frame layout: [0]=resume_fn, [8]=destroy_fn, [16]=promise, [16+P]=state, params+locals+awaiters.
    const StructDecl* promiseSd = findStructDecl(tu, fn->promiseStructName);
    const uint64_t promiseSize = (promiseSd != nullptr) ? promiseSd->sizeBytes : 8u;
    const uint64_t promisePadded = ((promiseSize + 7u) / 8u) * 8u;
    const uint64_t promiseOff = 16u;
    const uint64_t stateOff = promiseOff + promisePadded;
    uint64_t cursor = stateOff + 8u;

    std::unordered_map<std::string, uint64_t> frameOffsets;
    std::vector<uint64_t> paramOffsets;
    for (const ParamDecl& p : fn->params) {
        frameOffsets[p.name] = cursor;
        paramOffsets.push_back(cursor);
        const uint64_t pSz = std::max<uint64_t>(8u, ((p.richType.scalarSizeBytes() + 7u) / 8u) * 8u);
        cursor += pSz;
    }

    HIRFunction dummyFn;
    LoweringState sizeHelper(tu, module, module.mangledSymbols, globalSymbols, dummyFn, abi, emittedRtti);
    std::vector<std::pair<std::string, uint64_t>> bodyLocals;
    collectCoroLocals(fn->body, sizeHelper, bodyLocals);
    for (const auto& [name, sz] : bodyLocals) {
        if (!frameOffsets.contains(name)) {
            frameOffsets[name] = cursor;
            cursor += std::max<uint64_t>(8u, ((sz + 7u) / 8u) * 8u);
        }
    }

    auto allocFrameSlot = [&](uint64_t sz) -> uint64_t {
        const uint64_t off = cursor;
        cursor += std::max<uint64_t>(8u, ((sz + 7u) / 8u) * 8u);
        return off;
    };

    auto toAggABI = [](const SysVParamABI& p) -> SysVAggregateABI {
        SysVAggregateABI out;
        out.isAggregate = p.isAggregate;
        out.isMemory = p.isMemory;
        out.isNonTrivialForCalls = p.isNonTrivialForCalls;
        out.sizeBytes = p.sizeBytes;
        out.alignBytes = p.alignBytes;
        out.eightbyteCount = p.eightbyteCount;
        out.eightbytes[0] = p.eightbytes[0];
        out.eightbytes[1] = p.eightbytes[1];
        return out;
    };

    auto resolveMethodSym = [&](const std::string& structName, const std::string& methodName) -> std::string {
        const std::string qName = structName + "::" + methodName;
        const auto symIt = module.mangledSymbols.find(qName);
        if (symIt != module.mangledSymbols.end()) {
            return symIt->second;
        }
        const StructDecl* sd = findStructDecl(tu, structName);
        if (const FunctionDecl* m = findCoroStructMethod(sd, methodName)) {
            return abi.mangleItaniumSymbol(*m);
        }
        return "";
    };

    auto emitMethodCallStmts = [&](
                                   uint32_t frameSlot,
                                   uint64_t objOff,
                                   const std::string& structName,
                                   const std::string& methodName,
                                   std::vector<std::unique_ptr<HIRExpr>> extraArgs,
                                   std::vector<SysVParamABI> extraArgABIs,
                                   uint64_t aggDestOff,
                                   uint32_t scalarDestLocal,
                                   std::vector<std::unique_ptr<HIRStmt>>& out) -> const FunctionDecl* {
        const StructDecl* sd = findStructDecl(tu, structName);
        const FunctionDecl* mDecl = findCoroStructMethod(sd, methodName);
        const std::string sym = resolveMethodSym(structName, methodName);
        if (sym.empty()) {
            return nullptr;
        }
        auto call = std::make_unique<HIRCallExpr>();
        const Type retRich = (mDecl != nullptr) ? mDecl->returnRichType : Type::fromTypeKind(TypeKind::Void);
        call->type = retRich.toTypeKind();
        call->richType = retRich;
        call->calleeSymbol = sym;
        call->args.push_back(makeFramePtrAt(frameSlot, objOff));
        call->callArgABIs.push_back(SysVParamABI { });
        for (size_t i = 0; i < extraArgs.size(); ++i) {
            call->args.push_back(std::move(extraArgs[i]));
            if (i < extraArgABIs.size()) {
                call->callArgABIs.push_back(extraArgABIs[i]);
            } else {
                call->callArgABIs.push_back(SysVParamABI { });
            }
        }
        const SysVParamABI retABI = abi.classifySysVType(retRich, &tu);
        call->callReturnABI = toAggABI(retABI);
        if (retABI.isAggregate && aggDestOff != UINT64_MAX) {
            if (retABI.isMemory) {
                call->callHasSret = true;
                call->args.insert(call->args.begin(), makeFramePtrAt(frameSlot, aggDestOff));
                call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI { });
            } else {
                call->aggRetDest = makeFramePtrAt(frameSlot, aggDestOff);
            }
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(call);
            out.push_back(std::move(es));
        } else if (!retABI.isAggregate && scalarDestLocal != UINT32_MAX && call->type != TypeKind::Void) {
            auto assign = std::make_unique<HIRAssignExpr>();
            assign->type = call->type;
            assign->richType = call->richType;
            assign->localIndex = scalarDestLocal;
            assign->value = std::move(call);
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(assign);
            out.push_back(std::move(es));
        } else {
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(call);
            out.push_back(std::move(es));
        }
        return mDecl;
    };

    auto emitHandleArg = [&](
                             LoweringState& ls,
                             uint32_t frameSlot,
                             const FunctionDecl* suspDecl,
                             std::vector<std::unique_ptr<HIRExpr>>& args,
                             std::vector<SysVParamABI>& argABIs,
                             std::vector<std::unique_ptr<HIRStmt>>& out) {
        if (suspDecl == nullptr || suspDecl->params.empty()) {
            return;
        }
        const Type& hType = suspDecl->params[0].richType;
        const SysVParamABI hAbi = abi.classifySysVType(hType, &tu);
        if (hAbi.isAggregate) {
            const uint32_t hSlot = ls.declareLocal("__coro_h_arg", hType);
            auto hAddr = std::make_unique<HIRAddrOfLocalExpr>();
            hAddr->type = TypeKind::Int64;
            hAddr->richType.base = BaseTypeKind::UInt64;
            hAddr->localIndex = hSlot;
            auto frameRef = makeFramePtrAt(frameSlot, 0u);
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = TypeKind::Int64;
            st->richType.base = BaseTypeKind::UInt64;
            st->address = std::move(hAddr);
            st->value = std::move(frameRef);
            st->sizeBytes = 8u;
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            out.push_back(std::move(es));

            auto hRef = std::make_unique<HIRAddrOfLocalExpr>();
            hRef->type = TypeKind::Int64;
            hRef->richType.base = BaseTypeKind::UInt64;
            hRef->localIndex = hSlot;
            args.push_back(std::move(hRef));
            argABIs.push_back(hAbi);
        } else {
            args.push_back(makeFramePtrAt(frameSlot, 0u));
            argABIs.push_back(hAbi);
        }
    };

    auto emitSymTransferResume = [&](
                                     LoweringState& ls,
                                     uint32_t frameSlot,
                                     uint64_t nextHandleOff,
                                     std::vector<std::unique_ptr<HIRStmt>>& out) {
        Type voidPtr { };
        voidPtr.base = BaseTypeKind::Void;
        voidPtr.pointerDepth = 1;
        const uint32_t nextFrameLocal = ls.declareLocal("__coro_sym_frame", voidPtr);
        const uint32_t nextFnLocal = ls.declareLocal("__coro_sym_fn", voidPtr);

        auto loadFrame = std::make_unique<HIRLoadMemExpr>();
        loadFrame->type = TypeKind::Int64;
        loadFrame->richType = voidPtr;
        loadFrame->address = makeFramePtrAt(frameSlot, nextHandleOff);
        loadFrame->sizeBytes = 8u;
        auto assignF = std::make_unique<HIRAssignExpr>();
        assignF->type = TypeKind::Int64;
        assignF->richType = voidPtr;
        assignF->localIndex = nextFrameLocal;
        assignF->value = std::move(loadFrame);
        auto esF = std::make_unique<HIRExprStmt>();
        esF->expr = std::move(assignF);
        out.push_back(std::move(esF));

        auto fRef1 = std::make_unique<HIRLocalRef>();
        fRef1->type = TypeKind::Int64;
        fRef1->richType = voidPtr;
        fRef1->localIndex = nextFrameLocal;
        auto nzFrame = std::make_unique<HIRBinaryExpr>();
        nzFrame->type = TypeKind::Bool;
        nzFrame->richType = Type::fromTypeKind(TypeKind::Bool);
        nzFrame->op = BinaryOp::Ne;
        nzFrame->lhs = std::move(fRef1);
        nzFrame->rhs = makeI64Const(0);

        auto ifNonNull = std::make_unique<HIRIfStmt>();
        ifNonNull->condition = std::move(nzFrame);

        auto fRef2 = std::make_unique<HIRLocalRef>();
        fRef2->type = TypeKind::Int64;
        fRef2->richType = voidPtr;
        fRef2->localIndex = nextFrameLocal;
        auto loadFn = std::make_unique<HIRLoadMemExpr>();
        loadFn->type = TypeKind::Int64;
        loadFn->richType = voidPtr;
        loadFn->address = std::move(fRef2);
        loadFn->sizeBytes = 8u;
        auto assignFn = std::make_unique<HIRAssignExpr>();
        assignFn->type = TypeKind::Int64;
        assignFn->richType = voidPtr;
        assignFn->localIndex = nextFnLocal;
        assignFn->value = std::move(loadFn);
        auto esFn = std::make_unique<HIRExprStmt>();
        esFn->expr = std::move(assignFn);
        ifNonNull->thenStmts.push_back(std::move(esFn));

        auto fnRef1 = std::make_unique<HIRLocalRef>();
        fnRef1->type = TypeKind::Int64;
        fnRef1->richType = voidPtr;
        fnRef1->localIndex = nextFnLocal;
        auto nzFn = std::make_unique<HIRBinaryExpr>();
        nzFn->type = TypeKind::Bool;
        nzFn->richType = Type::fromTypeKind(TypeKind::Bool);
        nzFn->op = BinaryOp::Ne;
        nzFn->lhs = std::move(fnRef1);
        nzFn->rhs = makeI64Const(0);

        auto ifFnValid = std::make_unique<HIRIfStmt>();
        ifFnValid->condition = std::move(nzFn);
        auto icall = std::make_unique<HIRCallIndirectExpr>();
        icall->type = TypeKind::Void;
        icall->richType = Type::fromTypeKind(TypeKind::Void);
        auto fnRef2 = std::make_unique<HIRLocalRef>();
        fnRef2->type = TypeKind::Int64;
        fnRef2->richType = voidPtr;
        fnRef2->localIndex = nextFnLocal;
        icall->calleeAddr = std::move(fnRef2);
        auto fRef3 = std::make_unique<HIRLocalRef>();
        fRef3->type = TypeKind::Int64;
        fRef3->richType = voidPtr;
        fRef3->localIndex = nextFrameLocal;
        icall->args.push_back(std::move(fRef3));
        icall->callArgABIs.push_back(SysVParamABI { });
        auto esCall = std::make_unique<HIRExprStmt>();
        esCall->expr = std::move(icall);
        ifFnValid->thenStmts.push_back(std::move(esCall));

        ifNonNull->thenStmts.push_back(std::move(ifFnValid));
        out.push_back(std::move(ifNonNull));
    };

    // 1. Emit resume state machine helper: fn.__coro_resume(void* __coro_frame).
    {
        HIRFunction resumeFn;
        resumeFn.sourceName = resumeSym;
        resumeFn.symbolName = resumeSym;
        resumeFn.returnType = TypeKind::Void;
        resumeFn.returnRichType = Type::fromTypeKind(TypeKind::Void);
        resumeFn.hasBody = true;
        Type voidPtr { };
        voidPtr.base = BaseTypeKind::Void;
        voidPtr.pointerDepth = 1;
        resumeFn.paramTypes.push_back(TypeKind::Int64);
        resumeFn.paramRichTypes.push_back(voidPtr);

        LoweringState rs(tu, module, module.mangledSymbols, globalSymbols, resumeFn, abi, emittedRtti);
        const uint32_t frameSlot = rs.declareLocal("__coro_frame", voidPtr);
        rs.enableCoroutineFrame(frameSlot, frameOffsets);
        const uint32_t curStateLocal = rs.declareLocal("__cur_coro_state", Type::fromTypeKind(TypeKind::Int64));

        struct CoroStateBlock {
            std::vector<std::unique_ptr<HIRStmt>> stmts;
        };
        std::vector<CoroStateBlock> states;
        auto newState = [&]() -> int64_t {
            const int64_t id = static_cast<int64_t>(states.size());
            states.emplace_back();
            return id;
        };
        auto emitPromiseCall = [&](const std::string& methodName, const Expr* argExpr, std::vector<std::unique_ptr<HIRStmt>>& out) {
            const std::string sym = resolveMethodSym(fn->promiseStructName, methodName);
            if (sym.empty()) {
                return;
            }
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Void;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->calleeSymbol = sym;
            call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
            call->callArgABIs.push_back(SysVParamABI { });
            if (argExpr != nullptr) {
                auto loweredArg = rs.lowerExpr(argExpr);
                if (loweredArg != nullptr) {
                    call->callArgABIs.push_back(abi.classifySysVType(loweredArg->richType, &tu));
                    call->args.push_back(std::move(loweredArg));
                }
            }
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(call);
            out.push_back(std::move(es));
        };

        auto emitJumpState = [&](int64_t curId, int64_t targetId) {
            states[static_cast<size_t>(curId)].stmts.push_back(
                makeFrameStore(frameSlot, stateOff, makeI64Const(targetId), 8u));
            states[static_cast<size_t>(curId)].stmts.push_back(std::make_unique<HIRContinueStmt>());
        };

        const int64_t entryState = newState();
        const int64_t finalSuspendState = newState();

        // Emit full awaiter protocol at curId, advancing curId to resume state.
        auto emitAwaitSequence = [&](
                                     const std::string& awaiterStructName,
                                     uint64_t awaiterOff,
                                     const Type& resultRichType,
                                     uint64_t resultSlotOff,
                                     int64_t& curId) {
            if (awaiterStructName == "std::suspend_never") {
                return;
            }
            const StructDecl* awaiterSd = findStructDecl(tu, awaiterStructName);
            const FunctionDecl* readyDecl = findCoroStructMethod(awaiterSd, "await_ready");
            const FunctionDecl* suspDecl = findCoroStructMethod(awaiterSd, "await_suspend");
            const FunctionDecl* resumeDecl = findCoroStructMethod(awaiterSd, "await_resume");

            const int64_t nextId = newState();
            std::vector<std::unique_ptr<HIRStmt>>& curStmts = states[static_cast<size_t>(curId)].stmts;

            uint32_t readyLocal = UINT32_MAX;
            if (readyDecl != nullptr) {
                readyLocal = rs.declareLocal("__coro_ready", Type::fromTypeKind(TypeKind::Bool));
                emitMethodCallStmts(
                    frameSlot, awaiterOff, awaiterStructName, "await_ready",
                    { }, { }, UINT64_MAX, readyLocal, curStmts);
            }

            auto buildSuspendBranch = [&](std::vector<std::unique_ptr<HIRStmt>>& suspOut) {
                suspOut.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                if (suspDecl != nullptr) {
                    std::vector<std::unique_ptr<HIRExpr>> args;
                    std::vector<SysVParamABI> argABIs;
                    emitHandleArg(rs, frameSlot, suspDecl, args, argABIs, suspOut);

                    const Type suspRet = suspDecl->returnRichType;
                    if (suspRet.base == BaseTypeKind::Bool && !suspRet.isPointer()) {
                        const uint32_t boolLocal = rs.declareLocal("__coro_susp_bool", suspRet);
                        emitMethodCallStmts(
                            frameSlot, awaiterOff, awaiterStructName, "await_suspend",
                            std::move(args), std::move(argABIs), UINT64_MAX, boolLocal, suspOut);
                        auto bRef = std::make_unique<HIRLocalRef>();
                        bRef->type = TypeKind::Bool;
                        bRef->richType = suspRet;
                        bRef->localIndex = boolLocal;
                        auto ifRet = std::make_unique<HIRIfStmt>();
                        ifRet->condition = std::move(bRef);
                        ifRet->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
                        ifRet->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                        suspOut.push_back(std::move(ifRet));
                        return;
                    }
                    if (suspRet.base == BaseTypeKind::Struct && !suspRet.isPointer()
                        && suspRet.structName.rfind("std::coroutine_handle", 0) == 0) {
                        const uint64_t nextHOff = allocFrameSlot(8u);
                        emitMethodCallStmts(
                            frameSlot, awaiterOff, awaiterStructName, "await_suspend",
                            std::move(args), std::move(argABIs), nextHOff, UINT32_MAX, suspOut);
                        emitSymTransferResume(rs, frameSlot, nextHOff, suspOut);
                        suspOut.push_back(std::make_unique<HIRReturnStmt>());
                        return;
                    }
                    emitMethodCallStmts(
                        frameSlot, awaiterOff, awaiterStructName, "await_suspend",
                        std::move(args), std::move(argABIs), UINT64_MAX, UINT32_MAX, suspOut);
                }
                suspOut.push_back(std::make_unique<HIRReturnStmt>());
            };

            if (readyLocal != UINT32_MAX) {
                auto rRef = std::make_unique<HIRLocalRef>();
                rRef->type = TypeKind::Bool;
                rRef->richType = Type::fromTypeKind(TypeKind::Bool);
                rRef->localIndex = readyLocal;
                auto ifReady = std::make_unique<HIRIfStmt>();
                ifReady->condition = std::move(rRef);
                ifReady->thenStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                ifReady->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                buildSuspendBranch(ifReady->elseStmts);
                curStmts.push_back(std::move(ifReady));
            } else {
                buildSuspendBranch(curStmts);
            }

            // At nextId, invoke await_resume() and store result if requested.
            if (resumeDecl != nullptr) {
                std::vector<std::unique_ptr<HIRStmt>>& nextStmts = states[static_cast<size_t>(nextId)].stmts;
                const SysVParamABI resAbi = abi.classifySysVType(resultRichType, &tu);
                if (resultSlotOff != UINT64_MAX && resultRichType.base != BaseTypeKind::Void) {
                    if (resAbi.isAggregate) {
                        emitMethodCallStmts(
                            frameSlot, awaiterOff, awaiterStructName, "await_resume",
                            { }, { }, resultSlotOff, UINT32_MAX, nextStmts);
                    } else {
                        const uint32_t resLocal = rs.declareLocal("__coro_await_res", resultRichType);
                        emitMethodCallStmts(
                            frameSlot, awaiterOff, awaiterStructName, "await_resume",
                            { }, { }, UINT64_MAX, resLocal, nextStmts);
                        auto resRef = std::make_unique<HIRLocalRef>();
                        resRef->type = resultRichType.toTypeKind();
                        resRef->richType = resultRichType;
                        resRef->localIndex = resLocal;
                        const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, resultRichType.scalarSizeBytes()));
                        nextStmts.push_back(makeFrameStore(frameSlot, resultSlotOff, std::move(resRef), sz));
                    }
                } else {
                    emitMethodCallStmts(
                        frameSlot, awaiterOff, awaiterStructName, "await_resume",
                        { }, { }, UINT64_MAX, UINT32_MAX, nextStmts);
                }
            }
            curId = nextId;
        };

        auto getOrAllocCoroSlot = [&](const std::string& name, const Type& t) -> uint64_t {
            const auto& offsets = rs.coroFrameOffsets();
            if (const auto it = offsets.find(name); it != offsets.end()) {
                return it->second;
            }
            const uint64_t sz = std::max<uint64_t>(8u, t.scalarSizeBytes());
            const uint64_t off = allocFrameSlot(sz);
            rs.setCoroFrameOffset(name, off);
            return off;
        };

        auto lowerAwaitExpr = [&](auto& selfAwait, const CoAwaitExpr* ca, uint64_t resultSlotOff, int64_t& curId) -> void {
            if (ca == nullptr || ca->operand == nullptr) {
                return;
            }
            std::string awaiterStruct = (ca->awaitTransformDecl != nullptr)
                ? ca->awaitTransformDecl->returnRichType.structName
                : ca->operand->richType.structName;
            const StructDecl* opSd = findStructDecl(tu, awaiterStruct);
            const uint64_t opSz = (opSd != nullptr) ? std::max<uint64_t>(8u, opSd->sizeBytes) : 8u;
            uint64_t opOff = allocFrameSlot(opSz);
            const CoAwaitExpr* innerCa = dynamic_cast<const CoAwaitExpr*>(ca->operand);
            uint64_t innerResOff = UINT64_MAX;
            if (innerCa != nullptr) {
                innerResOff = allocFrameSlot(opSz);
                selfAwait(selfAwait, innerCa, innerResOff, curId);
                if (ca->awaitTransformDecl == nullptr) {
                    opOff = innerResOff;
                }
            }

            // Evaluate operand (or promise.await_transform(operand)) into frame slot opOff.
            if (ca->awaitTransformDecl != nullptr) {
                // [ISO/IEC 14882:2024 §7.6.2.4] Lower promise_type::await_transform(operand).
                const Type retRich = ca->awaitTransformDecl->returnRichType;
                auto atCall = std::make_unique<HIRCallExpr>();
                atCall->type = retRich.toTypeKind();
                atCall->richType = retRich;
                atCall->calleeSymbol = abi.mangleItaniumSymbol(*ca->awaitTransformDecl);
                atCall->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                atCall->callArgABIs.push_back(SysVParamABI { });
                if (!ca->awaitTransformDecl->params.empty()) {
                    const Type& pT = ca->awaitTransformDecl->params[0].richType;
                    if (innerCa != nullptr) {
                        const bool isAggOrRef = pT.isReference || (pT.base == BaseTypeKind::Struct && !pT.isPointer());
                        if (isAggOrRef) {
                            atCall->args.push_back(makeFramePtrAt(frameSlot, innerResOff));
                        } else {
                            auto ld = std::make_unique<HIRLoadMemExpr>();
                            ld->type = pT.toTypeKind();
                            ld->richType = pT;
                            ld->address = makeFramePtrAt(frameSlot, innerResOff);
                            ld->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, pT.scalarSizeBytes()));
                            atCall->args.push_back(std::move(ld));
                        }
                    } else {
                        atCall->args.push_back(rs.lowerArgForParam(ca->operand, pT));
                    }
                    atCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                } else {
                    atCall->args.push_back(rs.lowerExpr(ca->operand));
                    atCall->callArgABIs.push_back(SysVParamABI { });
                }
                const SysVParamABI retABI = abi.classifySysVType(retRich, &tu);
                atCall->callReturnABI = toAggABI(retABI);
                if (retABI.isAggregate) {
                    if (retABI.isMemory) {
                        atCall->callHasSret = true;
                        atCall->args.insert(atCall->args.begin(), makeFramePtrAt(frameSlot, opOff));
                        atCall->callArgABIs.insert(atCall->callArgABIs.begin(), SysVParamABI { });
                    } else {
                        atCall->aggRetDest = makeFramePtrAt(frameSlot, opOff);
                    }
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(atCall);
                    states[static_cast<size_t>(curId)].stmts.push_back(std::move(es));
                } else if (retRich.isReference && retRich.base == BaseTypeKind::Struct) {
                    Type voidPtrT { };
                    voidPtrT.base = BaseTypeKind::Void;
                    voidPtrT.pointerDepth = 1;
                    const uint32_t srcPtrLocal = rs.declareLocal("__coro_op_ptr", voidPtrT);
                    auto opAssign = std::make_unique<HIRAssignExpr>();
                    opAssign->type = TypeKind::Int64;
                    opAssign->richType = voidPtrT;
                    opAssign->localIndex = srcPtrLocal;
                    opAssign->value = std::move(atCall);
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(opAssign);
                    states[static_cast<size_t>(curId)].stmts.push_back(std::move(es));

                    for (uint64_t off = 0; off < opSz; off += 8u) {
                        auto srcAddr = std::make_unique<HIRLocalRef>();
                        srcAddr->type = TypeKind::Int64;
                        srcAddr->richType = voidPtrT;
                        srcAddr->localIndex = srcPtrLocal;
                        std::unique_ptr<HIRExpr> loadAddr = std::move(srcAddr);
                        if (off > 0u) {
                            auto ptrOff = std::make_unique<HIRBinaryExpr>();
                            ptrOff->type = TypeKind::Int64;
                            ptrOff->richType = voidPtrT;
                            ptrOff->op = BinaryOp::Add;
                            ptrOff->lhs = std::move(loadAddr);
                            ptrOff->rhs = makeI64Const(static_cast<int64_t>(off));
                            loadAddr = std::move(ptrOff);
                        }
                        auto ld = std::make_unique<HIRLoadMemExpr>();
                        ld->type = TypeKind::Int64;
                        ld->richType.base = BaseTypeKind::UInt64;
                        ld->address = std::move(loadAddr);
                        ld->sizeBytes = 8u;
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, opOff + off, std::move(ld), 8u));
                    }
                } else {
                    states[static_cast<size_t>(curId)].stmts.push_back(
                        makeFrameStore(frameSlot, opOff, std::move(atCall), 8u));
                }
            } else if (innerCa == nullptr) {
                std::unique_ptr<HIRExpr> opLowered = rs.lowerExpr(ca->operand);
                if (opLowered == nullptr) {
                    return;
                }
                const Type opType = ca->operand->richType;
                if (opType.base == BaseTypeKind::Struct && !opType.isPointer()) {
                    Type voidPtrT { };
                    voidPtrT.base = BaseTypeKind::Void;
                    voidPtrT.pointerDepth = 1;
                    const uint32_t srcPtrLocal = rs.declareLocal("__coro_op_ptr", voidPtrT);
                    auto opAssign = std::make_unique<HIRAssignExpr>();
                    opAssign->type = TypeKind::Int64;
                    opAssign->richType = voidPtrT;
                    opAssign->localIndex = srcPtrLocal;
                    opAssign->value = std::move(opLowered);
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(opAssign);
                    states[static_cast<size_t>(curId)].stmts.push_back(std::move(es));

                    for (uint64_t off = 0; off < opSz; off += 8u) {
                        auto srcAddr = std::make_unique<HIRLocalRef>();
                        srcAddr->type = TypeKind::Int64;
                        srcAddr->richType = voidPtrT;
                        srcAddr->localIndex = srcPtrLocal;
                        std::unique_ptr<HIRExpr> loadAddr = std::move(srcAddr);
                        if (off > 0u) {
                            auto ptrOff = std::make_unique<HIRBinaryExpr>();
                            ptrOff->type = TypeKind::Int64;
                            ptrOff->richType = voidPtrT;
                            ptrOff->op = BinaryOp::Add;
                            ptrOff->lhs = std::move(loadAddr);
                            ptrOff->rhs = makeI64Const(static_cast<int64_t>(off));
                            loadAddr = std::move(ptrOff);
                        }
                        auto ld = std::make_unique<HIRLoadMemExpr>();
                        ld->type = TypeKind::Int64;
                        ld->richType.base = BaseTypeKind::UInt64;
                        ld->address = std::move(loadAddr);
                        ld->sizeBytes = 8u;
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, opOff + off, std::move(ld), 8u));
                    }
                } else {
                    states[static_cast<size_t>(curId)].stmts.push_back(
                        makeFrameStore(frameSlot, opOff, std::move(opLowered), 8u));
                }
            }

            uint64_t awaiterOff = opOff;
            if (const FunctionDecl* coOp = findCoroStructMethod(opSd, "operator co_await")) {
                if (coOp->returnRichType.base == BaseTypeKind::Struct && !coOp->returnRichType.isPointer()) {
                    awaiterStruct = coOp->returnRichType.structName;
                    const StructDecl* awSd = findStructDecl(tu, awaiterStruct);
                    const uint64_t awSz = (awSd != nullptr) ? std::max<uint64_t>(8u, awSd->sizeBytes) : 8u;
                    awaiterOff = allocFrameSlot(awSz);
                    emitMethodCallStmts(
                        frameSlot, opOff, opSd->qualifiedName, "operator co_await",
                        { }, { }, awaiterOff, UINT32_MAX, states[static_cast<size_t>(curId)].stmts);
                }
            }

            emitAwaitSequence(awaiterStruct, awaiterOff, ca->richType, resultSlotOff, curId);
        };

        auto lowerYieldExpr = [&](const CoYieldExpr* cy, uint64_t resultSlotOff, int64_t& curId) {
            const FunctionDecl* yvDecl = findCoroStructMethod(promiseSd, "yield_value");
            if (yvDecl != nullptr && yvDecl->returnRichType.base == BaseTypeKind::Struct
                && !yvDecl->returnRichType.isPointer()) {
                const std::string awStruct = yvDecl->returnRichType.structName;
                const StructDecl* awSd = findStructDecl(tu, awStruct);
                const uint64_t awSz = (awSd != nullptr) ? std::max<uint64_t>(8u, awSd->sizeBytes) : 8u;
                const uint64_t awOff = allocFrameSlot(awSz);
                std::vector<std::unique_ptr<HIRExpr>> args;
                std::vector<SysVParamABI> argABIs;
                if (cy->value != nullptr) {
                    if (const auto* innerCa = dynamic_cast<const CoAwaitExpr*>(cy->value)) {
                        const Type resT = innerCa->richType;
                        const uint64_t resOff = allocFrameSlot(std::max<uint64_t>(8u, resT.scalarSizeBytes()));
                        lowerAwaitExpr(lowerAwaitExpr, innerCa, resOff, curId);
                        if (resT.base != BaseTypeKind::Void) {
                            const bool isAgg = resT.base == BaseTypeKind::Struct && !resT.isPointer();
                            if (isAgg) {
                                args.push_back(makeFramePtrAt(frameSlot, resOff));
                            } else {
                                auto ld = std::make_unique<HIRLoadMemExpr>();
                                ld->type = resT.toTypeKind();
                                ld->richType = resT;
                                ld->address = makeFramePtrAt(frameSlot, resOff);
                                ld->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, resT.scalarSizeBytes()));
                                args.push_back(std::move(ld));
                            }
                            argABIs.push_back(abi.classifySysVType(resT, &tu));
                        }
                    } else {
                        auto vExpr = rs.lowerExpr(cy->value);
                        if (vExpr != nullptr) {
                            argABIs.push_back(abi.classifySysVType(vExpr->richType, &tu));
                            args.push_back(std::move(vExpr));
                        }
                    }
                }
                emitMethodCallStmts(
                    frameSlot, promiseOff, fn->promiseStructName, "yield_value",
                    std::move(args), std::move(argABIs), awOff, UINT32_MAX,
                    states[static_cast<size_t>(curId)].stmts);
                emitAwaitSequence(awStruct, awOff, cy->richType, resultSlotOff, curId);
            } else {
                emitPromiseCall("yield_value", cy->value, states[static_cast<size_t>(curId)].stmts);
                const int64_t nextId = newState();
                states[static_cast<size_t>(curId)].stmts.push_back(
                    makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                states[static_cast<size_t>(curId)].stmts.push_back(std::make_unique<HIRReturnStmt>());
                curId = nextId;
            }
        };

        auto buildSeq = [&](auto& self, const Stmt* s, int64_t& curId, int64_t brkId, int64_t contId, bool& term) -> void {
            if (s == nullptr || term) {
                return;
            }
            if (const auto* blk = dynamic_cast<const CompoundStmt*>(s)) {
                for (const Stmt* child : blk->statements) {
                    if (term) {
                        break;
                    }
                    self(self, child, curId, brkId, contId, term);
                }
                return;
            }
            if (const auto* vd = dynamic_cast<const VarDeclStmt*>(s)) {
                const uint64_t slotOff = getOrAllocCoroSlot(vd->name, vd->richType);
                if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(vd->initializer)) {
                    lowerAwaitExpr(lowerAwaitExpr, ca, slotOff, curId);
                    return;
                }
                if (const auto* cy = dynamic_cast<const CoYieldExpr*>(vd->initializer)) {
                    lowerYieldExpr(cy, slotOff, curId);
                    return;
                }
                if (vd->initializer != nullptr || !vd->initValues.empty()) {
                    if (vd->richType.base == BaseTypeKind::Struct && !vd->richType.isPointer()) {
                        const StructDecl* vSd = findStructDecl(tu, vd->richType.structName);
                        const uint64_t vSz = (vSd != nullptr) ? std::max<uint64_t>(8u, vSd->sizeBytes) : 8u;
                        const uint64_t vPad = ((vSz + 7u) / 8u) * 8u;
                        for (uint64_t off = 0; off < vPad; off += 8u) {
                            states[static_cast<size_t>(curId)].stmts.push_back(
                                makeFrameStore(frameSlot, slotOff + off, makeI64Const(0), 8u));
                        }
                        if (!vd->initValues.empty() && vSd != nullptr) {
                            for (size_t fi = 0; fi < vd->initValues.size() && fi < vSd->fields.size(); ++fi) {
                                auto eVal = rs.lowerExpr(vd->initValues[fi]);
                                if (eVal != nullptr) {
                                    const uint8_t fSz = static_cast<uint8_t>(std::max<uint64_t>(1u, vSd->fields[fi].type.scalarSizeBytes()));
                                    states[static_cast<size_t>(curId)].stmts.push_back(
                                        makeFrameStore(frameSlot, slotOff + vSd->fields[fi].offsetBytes, std::move(eVal), fSz));
                                }
                            }
                        } else if (const auto* il = dynamic_cast<const InitListExpr*>(vd->initializer); il != nullptr && vSd != nullptr) {
                            for (size_t fi = 0; fi < il->elements.size() && fi < vSd->fields.size(); ++fi) {
                                auto eVal = rs.lowerExpr(il->elements[fi]);
                                if (eVal != nullptr) {
                                    const uint8_t fSz = static_cast<uint8_t>(std::max<uint64_t>(1u, vSd->fields[fi].type.scalarSizeBytes()));
                                    states[static_cast<size_t>(curId)].stmts.push_back(
                                        makeFrameStore(frameSlot, slotOff + vSd->fields[fi].offsetBytes, std::move(eVal), fSz));
                                }
                            }
                        } else {
                            auto srcExpr = rs.lowerExpr(vd->initializer);
                            if (srcExpr != nullptr) {
                                Type voidPtrT { };
                                voidPtrT.base = BaseTypeKind::Void;
                                voidPtrT.pointerDepth = 1;
                                const uint32_t srcPtrLocal = rs.declareLocal("__coro_init_src", voidPtrT);
                                auto assignSrc = std::make_unique<HIRAssignExpr>();
                                assignSrc->type = TypeKind::Int64;
                                assignSrc->richType = voidPtrT;
                                assignSrc->localIndex = srcPtrLocal;
                                assignSrc->value = std::move(srcExpr);
                                auto esSrc = std::make_unique<HIRExprStmt>();
                                esSrc->expr = std::move(assignSrc);
                                states[static_cast<size_t>(curId)].stmts.push_back(std::move(esSrc));
                                for (uint64_t off = 0; off < vPad; off += 8u) {
                                    auto srcAddr = std::make_unique<HIRLocalRef>();
                                    srcAddr->type = TypeKind::Int64;
                                    srcAddr->richType = voidPtrT;
                                    srcAddr->localIndex = srcPtrLocal;
                                    std::unique_ptr<HIRExpr> loadAddr = std::move(srcAddr);
                                    if (off > 0u) {
                                        auto ptrOff = std::make_unique<HIRBinaryExpr>();
                                        ptrOff->type = TypeKind::Int64;
                                        ptrOff->richType = voidPtrT;
                                        ptrOff->op = BinaryOp::Add;
                                        ptrOff->lhs = std::move(loadAddr);
                                        ptrOff->rhs = makeI64Const(static_cast<int64_t>(off));
                                        loadAddr = std::move(ptrOff);
                                    }
                                    auto ld = std::make_unique<HIRLoadMemExpr>();
                                    ld->type = TypeKind::Int64;
                                    ld->richType.base = BaseTypeKind::UInt64;
                                    ld->address = std::move(loadAddr);
                                    ld->sizeBytes = 8u;
                                    states[static_cast<size_t>(curId)].stmts.push_back(
                                        makeFrameStore(frameSlot, slotOff + off, std::move(ld), 8u));
                                }
                            }
                        }
                    } else {
                        const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, vd->richType.scalarSizeBytes()));
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, slotOff, rs.lowerExpr(vd->initializer), sz));
                    }
                }
                return;
            }
            if (const auto* es = dynamic_cast<const ExprStmt*>(s)) {
                if (const auto* cy = dynamic_cast<const CoYieldExpr*>(es->expr)) {
                    lowerYieldExpr(cy, UINT64_MAX, curId);
                    return;
                }
                if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(es->expr)) {
                    lowerAwaitExpr(lowerAwaitExpr, ca, UINT64_MAX, curId);
                    return;
                }
                if (const auto* bin = dynamic_cast<const BinaryExpr*>(es->expr)) {
                    if (bin->op == BinaryOp::Assign) {
                        if (const auto* lhsVar = dynamic_cast<const DeclRefExpr*>(bin->lhs)) {
                            if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(bin->rhs)) {
                                const auto& offsets = rs.coroFrameOffsets();
                                if (const auto it = offsets.find(lhsVar->name); it != offsets.end()) {
                                    lowerAwaitExpr(lowerAwaitExpr, ca, it->second, curId);
                                } else {
                                    const uint64_t tmpOff = allocFrameSlot(std::max<uint64_t>(8u, ca->richType.scalarSizeBytes()));
                                    lowerAwaitExpr(lowerAwaitExpr, ca, tmpOff, curId);
                                }
                                return;
                            }
                        }
                    }
                }
                states[static_cast<size_t>(curId)].stmts.push_back(rs.lowerStmt(es));
                return;
            }
            if (const auto* cr = dynamic_cast<const CoReturnStmt*>(s)) {
                if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(cr->value)) {
                    const Type resT = ca->richType;
                    const uint64_t resOff = allocFrameSlot(std::max<uint64_t>(8u, resT.scalarSizeBytes()));
                    lowerAwaitExpr(lowerAwaitExpr, ca, resOff, curId);
                    if (resT.base != BaseTypeKind::Void) {
                        const std::string sym = resolveMethodSym(fn->promiseStructName, "return_value");
                        if (!sym.empty()) {
                            std::vector<std::unique_ptr<HIRExpr>> args;
                            std::vector<SysVParamABI> argABIs;
                            const bool isAgg = resT.base == BaseTypeKind::Struct && !resT.isPointer();
                            if (isAgg) {
                                args.push_back(makeFramePtrAt(frameSlot, resOff));
                            } else {
                                auto ld = std::make_unique<HIRLoadMemExpr>();
                                ld->type = resT.toTypeKind();
                                ld->richType = resT;
                                ld->address = makeFramePtrAt(frameSlot, resOff);
                                ld->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, resT.scalarSizeBytes()));
                                args.push_back(std::move(ld));
                            }
                            argABIs.push_back(abi.classifySysVType(resT, &tu));
                            emitMethodCallStmts(
                                frameSlot, promiseOff, fn->promiseStructName, "return_value",
                                std::move(args), std::move(argABIs), UINT64_MAX, UINT32_MAX,
                                states[static_cast<size_t>(curId)].stmts);
                        }
                    } else {
                        emitPromiseCall("return_void", nullptr, states[static_cast<size_t>(curId)].stmts);
                    }
                } else if (cr->value != nullptr) {
                    emitPromiseCall("return_value", cr->value, states[static_cast<size_t>(curId)].stmts);
                } else {
                    emitPromiseCall("return_void", nullptr, states[static_cast<size_t>(curId)].stmts);
                }
                emitJumpState(curId, finalSuspendState);
                term = true;
                return;
            }
            if (dynamic_cast<const BreakStmt*>(s) != nullptr) {
                if (brkId >= 0) {
                    emitJumpState(curId, brkId);
                    term = true;
                }
                return;
            }
            if (dynamic_cast<const ContinueStmt*>(s) != nullptr) {
                if (contId >= 0) {
                    emitJumpState(curId, contId);
                    term = true;
                }
                return;
            }
            if (const auto* ifs = dynamic_cast<const IfStmt*>(s)) {
                const int64_t thenId = newState();
                const int64_t elseId = (ifs->elseBranch != nullptr) ? newState() : -1;
                const int64_t joinId = newState();

                auto ifNode = std::make_unique<HIRIfStmt>();
                ifNode->condition = rs.lowerExpr(ifs->condition);
                {
                    auto setT = makeFrameStore(frameSlot, stateOff, makeI64Const(thenId), 8u);
                    ifNode->thenStmts.push_back(std::move(setT));
                    ifNode->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                }
                {
                    const int64_t falseTarget = (elseId >= 0) ? elseId : joinId;
                    auto setF = makeFrameStore(frameSlot, stateOff, makeI64Const(falseTarget), 8u);
                    ifNode->elseStmts.push_back(std::move(setF));
                    ifNode->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                }
                states[static_cast<size_t>(curId)].stmts.push_back(std::move(ifNode));

                int64_t tCur = thenId;
                bool tTerm = false;
                self(self, ifs->thenBranch, tCur, brkId, contId, tTerm);
                if (!tTerm) {
                    emitJumpState(tCur, joinId);
                }

                bool eTerm = false;
                if (elseId >= 0) {
                    int64_t eCur = elseId;
                    self(self, ifs->elseBranch, eCur, brkId, contId, eTerm);
                    if (!eTerm) {
                        emitJumpState(eCur, joinId);
                    }
                }

                if (elseId >= 0 && tTerm && eTerm) {
                    term = true;
                } else {
                    curId = joinId;
                }
                return;
            }
            if (const auto* ws = dynamic_cast<const WhileStmt*>(s)) {
                const int64_t condId = newState();
                const int64_t bodyId = newState();
                const int64_t afterId = newState();
                emitJumpState(curId, condId);

                auto ifNode = std::make_unique<HIRIfStmt>();
                ifNode->condition = rs.lowerExpr(ws->condition);
                ifNode->thenStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(bodyId), 8u));
                ifNode->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                ifNode->elseStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(afterId), 8u));
                ifNode->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                states[static_cast<size_t>(condId)].stmts.push_back(std::move(ifNode));

                int64_t bCur = bodyId;
                bool bTerm = false;
                self(self, ws->body, bCur, afterId, condId, bTerm);
                if (!bTerm) {
                    emitJumpState(bCur, condId);
                }
                curId = afterId;
                return;
            }
            if (const auto* fs = dynamic_cast<const ForStmt*>(s)) {
                if (fs->init != nullptr) {
                    self(self, fs->init, curId, brkId, contId, term);
                    if (term) {
                        return;
                    }
                }
                const int64_t condId = newState();
                const int64_t bodyId = newState();
                const int64_t incrId = newState();
                const int64_t afterId = newState();
                emitJumpState(curId, condId);

                if (fs->condition != nullptr) {
                    auto ifNode = std::make_unique<HIRIfStmt>();
                    ifNode->condition = rs.lowerExpr(fs->condition);
                    ifNode->thenStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(bodyId), 8u));
                    ifNode->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                    ifNode->elseStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(afterId), 8u));
                    ifNode->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                    states[static_cast<size_t>(condId)].stmts.push_back(std::move(ifNode));
                } else {
                    emitJumpState(condId, bodyId);
                }

                int64_t bCur = bodyId;
                bool bTerm = false;
                self(self, fs->body, bCur, afterId, incrId, bTerm);
                if (!bTerm) {
                    emitJumpState(bCur, incrId);
                }

                if (fs->increment != nullptr) {
                    auto incStmt = std::make_unique<HIRExprStmt>();
                    incStmt->expr = rs.lowerExpr(fs->increment);
                    states[static_cast<size_t>(incrId)].stmts.push_back(std::move(incStmt));
                }
                emitJumpState(incrId, condId);
                curId = afterId;
                return;
            }
            states[static_cast<size_t>(curId)].stmts.push_back(rs.lowerStmt(s));
        };

        int64_t activeState = entryState;
        bool bodyTerm = false;
        buildSeq(buildSeq, fn->body, activeState, -1, -1, bodyTerm);
        if (!bodyTerm) {
            emitPromiseCall("return_void", nullptr, states[static_cast<size_t>(activeState)].stmts);
            emitJumpState(activeState, finalSuspendState);
        }

        // Build final_suspend state: mark done ([frame+0]=0), invoke promise.final_suspend().
        {
            std::vector<std::unique_ptr<HIRStmt>>& finStmts = states[static_cast<size_t>(finalSuspendState)].stmts;
            finStmts.push_back(makeFrameStore(frameSlot, 0u, makeI64Const(0), 8u));
            finStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(-1), 8u));

            const FunctionDecl* finDecl = findCoroStructMethod(promiseSd, "final_suspend");
            if (finDecl != nullptr && finDecl->returnRichType.base == BaseTypeKind::Struct
                && !finDecl->returnRichType.isPointer()) {
                const std::string finAwName = finDecl->returnRichType.structName;
                const StructDecl* finAwSd = findStructDecl(tu, finAwName);
                const uint64_t finAwSz = (finAwSd != nullptr) ? std::max<uint64_t>(8u, finAwSd->sizeBytes) : 8u;
                const uint64_t finAwOff = allocFrameSlot(finAwSz);

                emitMethodCallStmts(
                    frameSlot, promiseOff, fn->promiseStructName, "final_suspend",
                    { }, { }, finAwOff, UINT32_MAX, finStmts);

                auto emitDestroyCall = [&](std::vector<std::unique_ptr<HIRStmt>>& dOut) {
                    auto dCall = std::make_unique<HIRCallExpr>();
                    dCall->type = TypeKind::Void;
                    dCall->richType = Type::fromTypeKind(TypeKind::Void);
                    dCall->calleeSymbol = destroySym;
                    dCall->args.push_back(makeFramePtrAt(frameSlot, 0u));
                    dCall->callArgABIs.push_back(SysVParamABI { });
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(dCall);
                    dOut.push_back(std::move(es));
                    dOut.push_back(std::make_unique<HIRReturnStmt>());
                };

                if (finAwName == "std::suspend_never") {
                    emitDestroyCall(finStmts);
                } else {
                    const FunctionDecl* readyDecl = findCoroStructMethod(finAwSd, "await_ready");
                    const FunctionDecl* suspDecl = findCoroStructMethod(finAwSd, "await_suspend");
                    uint32_t finReadyLocal = UINT32_MAX;
                    if (readyDecl != nullptr) {
                        finReadyLocal = rs.declareLocal("__coro_fin_ready", Type::fromTypeKind(TypeKind::Bool));
                        emitMethodCallStmts(
                            frameSlot, finAwOff, finAwName, "await_ready",
                            { }, { }, UINT64_MAX, finReadyLocal, finStmts);
                    }

                    auto buildFinSuspend = [&](std::vector<std::unique_ptr<HIRStmt>>& sOut) {
                        if (suspDecl != nullptr) {
                            std::vector<std::unique_ptr<HIRExpr>> args;
                            std::vector<SysVParamABI> argABIs;
                            emitHandleArg(rs, frameSlot, suspDecl, args, argABIs, sOut);
                            const Type suspRet = suspDecl->returnRichType;
                            if (suspRet.base == BaseTypeKind::Bool && !suspRet.isPointer()) {
                                const uint32_t bLocal = rs.declareLocal("__coro_fin_bool", suspRet);
                                emitMethodCallStmts(
                                    frameSlot, finAwOff, finAwName, "await_suspend",
                                    std::move(args), std::move(argABIs), UINT64_MAX, bLocal, sOut);
                                auto bRef = std::make_unique<HIRLocalRef>();
                                bRef->type = TypeKind::Bool;
                                bRef->richType = suspRet;
                                bRef->localIndex = bLocal;
                                auto ifRet = std::make_unique<HIRIfStmt>();
                                ifRet->condition = std::move(bRef);
                                ifRet->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
                                emitDestroyCall(ifRet->elseStmts);
                                sOut.push_back(std::move(ifRet));
                                return;
                            }
                            if (suspRet.base == BaseTypeKind::Struct && !suspRet.isPointer()
                                && suspRet.structName.rfind("std::coroutine_handle", 0) == 0) {
                                const uint64_t nextHOff = allocFrameSlot(8u);
                                emitMethodCallStmts(
                                    frameSlot, finAwOff, finAwName, "await_suspend",
                                    std::move(args), std::move(argABIs), nextHOff, UINT32_MAX, sOut);
                                emitSymTransferResume(rs, frameSlot, nextHOff, sOut);
                                sOut.push_back(std::make_unique<HIRReturnStmt>());
                                return;
                            }
                            emitMethodCallStmts(
                                frameSlot, finAwOff, finAwName, "await_suspend",
                                std::move(args), std::move(argABIs), UINT64_MAX, UINT32_MAX, sOut);
                        }
                        sOut.push_back(std::make_unique<HIRReturnStmt>());
                    };

                    if (finReadyLocal != UINT32_MAX) {
                        auto rRef = std::make_unique<HIRLocalRef>();
                        rRef->type = TypeKind::Bool;
                        rRef->richType = Type::fromTypeKind(TypeKind::Bool);
                        rRef->localIndex = finReadyLocal;
                        auto ifFinReady = std::make_unique<HIRIfStmt>();
                        ifFinReady->condition = std::move(rRef);
                        emitDestroyCall(ifFinReady->thenStmts);
                        buildFinSuspend(ifFinReady->elseStmts);
                        finStmts.push_back(std::move(ifFinReady));
                    } else {
                        buildFinSuspend(finStmts);
                    }
                }
            } else {
                finStmts.push_back(std::make_unique<HIRReturnStmt>());
            }
        }

        // Build dispatch loop: while (true) { cur = frame[stateOff]; if (cur == 0) ... else return; }
        auto loop = std::make_unique<HIRWhileStmt>();
        auto trueCond = std::make_unique<HIRBoolConst>();
        trueCond->type = TypeKind::Bool;
        trueCond->richType = Type::fromTypeKind(TypeKind::Bool);
        trueCond->value = true;
        loop->condition = std::move(trueCond);

        auto loadCur = std::make_unique<HIRLoadMemExpr>();
        loadCur->type = TypeKind::Int64;
        loadCur->richType = Type::fromTypeKind(TypeKind::Int64);
        loadCur->address = makeFramePtrAt(frameSlot, stateOff);
        loadCur->sizeBytes = 8u;
        loadCur->isSigned = true;
        auto assignCur = std::make_unique<HIRAssignExpr>();
        assignCur->type = TypeKind::Int64;
        assignCur->richType = Type::fromTypeKind(TypeKind::Int64);
        assignCur->localIndex = curStateLocal;
        assignCur->value = std::move(loadCur);
        auto assignStmt = std::make_unique<HIRExprStmt>();
        assignStmt->expr = std::move(assignCur);
        loop->body.push_back(std::move(assignStmt));

        std::unique_ptr<HIRStmt> dispatchChain = std::make_unique<HIRReturnStmt>();
        for (size_t idx = states.size(); idx > 0; --idx) {
            const size_t stId = idx - 1;
            auto ifCase = std::make_unique<HIRIfStmt>();
            auto lhs = std::make_unique<HIRLocalRef>();
            lhs->type = TypeKind::Int64;
            lhs->richType = Type::fromTypeKind(TypeKind::Int64);
            lhs->localIndex = curStateLocal;
            auto cmp = std::make_unique<HIRBinaryExpr>();
            cmp->type = TypeKind::Bool;
            cmp->richType = Type::fromTypeKind(TypeKind::Bool);
            cmp->op = BinaryOp::Eq;
            cmp->lhs = std::move(lhs);
            cmp->rhs = makeI64Const(static_cast<int64_t>(stId));
            ifCase->condition = std::move(cmp);
            ifCase->thenStmts = std::move(states[stId].stmts);
            ifCase->elseStmts.push_back(std::move(dispatchChain));
            dispatchChain = std::move(ifCase);
        }

        // [ISO/IEC 14882:2024 §9.5.4] Wrap body dispatch in try/catch(...) -> promise.unhandled_exception() when TU throws.
        const std::string unhandSym = resolveMethodSym(fn->promiseStructName, "unhandled_exception");
        if (!unhandSym.empty() && tuHasThrowExpr(tu)) {
            auto tryNode = std::make_unique<HIRTryStmt>();
            tryNode->tryBody.push_back(std::move(dispatchChain));

            CompoundStmt emptyCatchBody;
            CatchClause catchAll;
            catchAll.isCatchAll = true;
            catchAll.body = &emptyCatchBody;
            HIRCatchHandler handler = rs.lowerCatchClause(catchAll, false);
            // Insert promise.unhandled_exception() inside the __cxa_end_catch RAII wrapper.
            auto uhCall = std::make_unique<HIRCallExpr>();
            uhCall->type = TypeKind::Void;
            uhCall->richType = Type::fromTypeKind(TypeKind::Void);
            uhCall->calleeSymbol = unhandSym;
            uhCall->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
            uhCall->callArgABIs.push_back(SysVParamABI { });
            auto uhEs = std::make_unique<HIRExprStmt>();
            uhEs->expr = std::move(uhCall);
            if (!handler.body.empty()) {
                if (auto* cw = dynamic_cast<HIRTryStmt*>(handler.body[0].get())) {
                    cw->tryBody.push_back(std::move(uhEs));
                } else {
                    handler.body.insert(handler.body.begin(), std::move(uhEs));
                }
            } else {
                handler.body.push_back(std::move(uhEs));
            }
            handler.body.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(finalSuspendState), 8u));
            handler.body.push_back(std::make_unique<HIRContinueStmt>());
            tryNode->handlers.push_back(std::move(handler));
            loop->body.push_back(std::move(tryNode));
        } else {
            loop->body.push_back(std::move(dispatchChain));
        }
        resumeFn.body.push_back(std::move(loop));
        module.functions.push_back(std::move(resumeFn));
    }

    const uint64_t frameSize = ((cursor + 15u) / 16u) * 16u;

    // 2. Emit destroy helper: clear [frame+0], call promise.~promise_type(), and deallocate via _ZdlPv.
    {
        HIRFunction destroyFn;
        destroyFn.sourceName = destroySym;
        destroyFn.symbolName = destroySym;
        destroyFn.returnType = TypeKind::Void;
        destroyFn.returnRichType = Type::fromTypeKind(TypeKind::Void);
        destroyFn.hasBody = true;
        Type voidPtr { };
        voidPtr.base = BaseTypeKind::Void;
        voidPtr.pointerDepth = 1;
        destroyFn.paramTypes.push_back(TypeKind::Int64);
        destroyFn.paramRichTypes.push_back(voidPtr);
        destroyFn.localTypes.push_back(TypeKind::Int64);
        destroyFn.localRichTypes.push_back(voidPtr);
        destroyFn.localSizes.push_back(8u);

        auto fRef = std::make_unique<HIRLocalRef>();
        fRef->type = TypeKind::Int64;
        fRef->richType = voidPtr;
        fRef->localIndex = 0u;
        auto isNull = std::make_unique<HIRBinaryExpr>();
        isNull->type = TypeKind::Bool;
        isNull->richType = Type::fromTypeKind(TypeKind::Bool);
        isNull->op = BinaryOp::Eq;
        isNull->lhs = std::move(fRef);
        isNull->rhs = makeI64Const(0);
        auto nullGuard = std::make_unique<HIRIfStmt>();
        nullGuard->condition = std::move(isNull);
        nullGuard->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
        destroyFn.body.push_back(std::move(nullGuard));

        destroyFn.body.push_back(makeFrameStore(0u, 0u, makeI64Const(0), 8u));

        if (promiseSd != nullptr && promiseSd->hasDestructor && promiseSd->destructor != nullptr) {
            auto dtorCall = std::make_unique<HIRCallExpr>();
            dtorCall->type = TypeKind::Void;
            dtorCall->richType = Type::fromTypeKind(TypeKind::Void);
            dtorCall->calleeSymbol = abi.mangleDtorSymbol(*promiseSd->destructor, CtorDtorVariant::Complete);
            dtorCall->args.push_back(makeFramePtrAt(0u, promiseOff));
            dtorCall->callArgABIs.push_back(SysVParamABI { });
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(dtorCall);
            destroyFn.body.push_back(std::move(es));
        }

        const FunctionDecl* customDel = nullptr;
        if (promiseSd != nullptr) {
            for (const FunctionDecl* m : promiseSd->methods) {
                if (m != nullptr && m->name == "operator delete") {
                    customDel = m;
                    break;
                }
            }
        }
        auto freeCall = std::make_unique<HIRCallExpr>();
        freeCall->type = TypeKind::Void;
        freeCall->richType = Type::fromTypeKind(TypeKind::Void);
        freeCall->calleeSymbol = (customDel != nullptr) ? abi.mangleItaniumSymbol(*customDel) : "_ZdlPv";
        auto fArg = std::make_unique<HIRLocalRef>();
        fArg->type = TypeKind::Int64;
        fArg->richType = voidPtr;
        fArg->localIndex = 0u;
        freeCall->args.push_back(std::move(fArg));
        freeCall->callArgABIs.push_back(SysVParamABI { });
        if (customDel != nullptr && customDel->params.size() >= 2u) {
            freeCall->args.push_back(makeI64Const(static_cast<int64_t>(frameSize)));
            freeCall->callArgABIs.push_back(SysVParamABI { });
        }
        auto freeStmt = std::make_unique<HIRExprStmt>();
        freeStmt->expr = std::move(freeCall);
        destroyFn.body.push_back(std::move(freeStmt));
        destroyFn.body.push_back(std::make_unique<HIRReturnStmt>());
        module.functions.push_back(std::move(destroyFn));
    }

    // 3. Emit coroutine entry ramp function heap-allocating and initializing the frame.
    {
        HIRFunction hirFn;
        hirFn.sourceName = fn->name;
        hirFn.symbolName = entrySym;
        hirFn.returnType = fn->returnType;
        hirFn.returnRichType = fn->returnRichType;
        hirFn.hasBody = true;

        const SysVParamABI retParamABI = abi.classifySysVType(fn->returnRichType, &tu);
        hirFn.returnABI.isAggregate = retParamABI.isAggregate;
        hirFn.returnABI.isMemory = retParamABI.isMemory;
        hirFn.returnABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
        hirFn.returnABI.sizeBytes = retParamABI.sizeBytes;
        hirFn.returnABI.alignBytes = retParamABI.alignBytes;
        hirFn.returnABI.eightbyteCount = retParamABI.eightbyteCount;
        hirFn.returnABI.eightbytes[0] = retParamABI.eightbytes[0];
        hirFn.returnABI.eightbytes[1] = retParamABI.eightbytes[1];

        LoweringState es(tu, module, module.mangledSymbols, globalSymbols, hirFn, abi, emittedRtti);
        es.setOwnerStruct(fn->ownerStruct);
        uint32_t sretSlot = 0u;
        size_t paramSlotBase = 0u;
        if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
            hirFn.hasSretParam = true;
            Type sretPtrType { };
            sretPtrType.base = BaseTypeKind::Void;
            sretPtrType.pointerDepth = 1;
            hirFn.paramTypes.push_back(TypeKind::Int64);
            hirFn.paramRichTypes.push_back(sretPtrType);
            hirFn.paramABIs.push_back(SysVParamABI { });
            sretSlot = es.declareLocal("__sret", sretPtrType);
            paramSlotBase = 1u;
        }
        for (const ParamDecl& param : fn->params) {
            const Type effType = (param.richType == Type::fromTypeKind(TypeKind::Int32) && param.type != TypeKind::Int32)
                ? Type::fromTypeKind(param.type)
                : param.richType;
            hirFn.paramTypes.push_back(param.type);
            hirFn.paramRichTypes.push_back(effType);
            const SysVParamABI pAbi = abi.classifySysVType(effType, &tu);
            hirFn.paramABIs.push_back(pAbi);
            es.declareLocal(param.name, effType);
        }

        Type voidPtr { };
        voidPtr.base = BaseTypeKind::Void;
        voidPtr.pointerDepth = 1;
        const uint32_t frameSlot = es.declareLocal("__coro_entry_frame", voidPtr);
        const uint32_t retSlot = es.declareLocal("__coro_ret_obj", fn->returnRichType);

        // Heap-allocate coroutine frame via promise_type::operator new or _Znwm(frameSize).
        const FunctionDecl* customNew = nullptr;
        const FunctionDecl* allocFailHook = nullptr;
        if (promiseSd != nullptr) {
            for (const FunctionDecl* m : promiseSd->methods) {
                if (m != nullptr && m->name == "operator new") {
                    customNew = m;
                } else if (m != nullptr && m->name == "get_return_object_on_allocation_failure") {
                    allocFailHook = m;
                }
            }
        }
        auto allocCall = std::make_unique<HIRCallExpr>();
        allocCall->type = TypeKind::Int64;
        allocCall->richType = voidPtr;
        allocCall->calleeSymbol = (customNew != nullptr) ? abi.mangleItaniumSymbol(*customNew) : "_Znwm";
        allocCall->args.push_back(makeI64Const(static_cast<int64_t>(frameSize)));
        allocCall->callArgABIs.push_back(SysVParamABI { });
        auto assignFrame = std::make_unique<HIRAssignExpr>();
        assignFrame->type = TypeKind::Int64;
        assignFrame->richType = voidPtr;
        assignFrame->localIndex = frameSlot;
        assignFrame->value = std::move(allocCall);
        auto assignFrameStmt = std::make_unique<HIRExprStmt>();
        assignFrameStmt->expr = std::move(assignFrame);
        hirFn.body.push_back(std::move(assignFrameStmt));

        if (allocFailHook != nullptr) {
            // [ISO/IEC 14882:2024 §9.5.4/10] Handle coroutine frame allocation failure hook.
            auto fChk = std::make_unique<HIRLocalRef>();
            fChk->type = TypeKind::Int64;
            fChk->richType = voidPtr;
            fChk->localIndex = frameSlot;
            auto isNull = std::make_unique<HIRBinaryExpr>();
            isNull->type = TypeKind::Bool;
            isNull->richType = Type::fromTypeKind(TypeKind::Bool);
            isNull->op = BinaryOp::Eq;
            isNull->lhs = std::move(fChk);
            isNull->rhs = makeI64Const(0);
            auto failIf = std::make_unique<HIRIfStmt>();
            failIf->condition = std::move(isNull);
            auto failCall = std::make_unique<HIRCallExpr>();
            failCall->type = fn->returnRichType.toTypeKind();
            failCall->richType = fn->returnRichType;
            failCall->calleeSymbol = abi.mangleItaniumSymbol(*allocFailHook);
            auto failRet = std::make_unique<HIRReturnStmt>();
            failRet->value = es.wrapCallAggregateReturn(std::move(failCall), fn->returnRichType);
            failIf->thenStmts.push_back(std::move(failRet));
            hirFn.body.push_back(std::move(failIf));
        }

        // Store resume and destroy pointers into [frame + 0] and [frame + 8].
        auto resAddr = std::make_unique<HIRGlobalAddrExpr>();
        resAddr->type = TypeKind::Int64;
        resAddr->richType = voidPtr;
        resAddr->symbolName = resumeSym;
        hirFn.body.push_back(makeFrameStore(frameSlot, 0u, std::move(resAddr), 8u));

        auto dstAddr = std::make_unique<HIRGlobalAddrExpr>();
        dstAddr->type = TypeKind::Int64;
        dstAddr->richType = voidPtr;
        dstAddr->symbolName = destroySym;
        hirFn.body.push_back(makeFrameStore(frameSlot, 8u, std::move(dstAddr), 8u));

        // Zero promise storage and invoke default constructor when present.
        for (uint64_t p = 0; p < promisePadded; p += 8u) {
            hirFn.body.push_back(makeFrameStore(frameSlot, promiseOff + p, makeI64Const(0), 8u));
        }
        if (const auto ctorIt = module.mangledSymbols.find(fn->promiseStructName + "::__ctor#0");
            ctorIt != module.mangledSymbols.end()) {
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Void;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->calleeSymbol = ctorIt->second;
            call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
            call->callArgABIs.push_back(SysVParamABI { });
            auto esStmt = std::make_unique<HIRExprStmt>();
            esStmt->expr = std::move(call);
            hirFn.body.push_back(std::move(esStmt));
        }

        // Initialize state = 0 and copy parameters into frame slots.
        hirFn.body.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(0), 8u));
        for (size_t i = 0; i < fn->params.size(); ++i) {
            auto paramRef = std::make_unique<HIRLocalRef>();
            paramRef->type = hirFn.paramTypes[i + paramSlotBase];
            paramRef->richType = hirFn.paramRichTypes[i + paramSlotBase];
            paramRef->localIndex = static_cast<uint32_t>(i + paramSlotBase);
            const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, hirFn.paramRichTypes[i + paramSlotBase].scalarSizeBytes()));
            hirFn.body.push_back(makeFrameStore(frameSlot, paramOffsets[i], std::move(paramRef), sz));
        }

        // Call promise.get_return_object(), converting via 1-arg constructor when return types differ.
        const FunctionDecl* groDecl = findCoroStructMethod(promiseSd, "get_return_object");
        const std::string groSym = resolveMethodSym(fn->promiseStructName, "get_return_object");
        if (!groSym.empty()) {
            const Type groRetType = (groDecl != nullptr && groDecl->returnRichType.base != BaseTypeKind::Void)
                ? groDecl->returnRichType
                : fn->returnRichType;
            const SysVParamABI groRetParamABI = abi.classifySysVType(groRetType, &tu);
            const SysVAggregateABI groRetABI = toAggABI(groRetParamABI);
            const bool needsConvertingCtor = (groRetType.base == BaseTypeKind::Struct
                && fn->returnRichType.base == BaseTypeKind::Struct
                && groRetType.structName != fn->returnRichType.structName);

            auto call = std::make_unique<HIRCallExpr>();
            call->type = groRetType.toTypeKind();
            call->richType = groRetType;
            call->callReturnABI = groRetABI;
            call->calleeSymbol = groSym;
            call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
            call->callArgABIs.push_back(SysVParamABI { });

            if (!needsConvertingCtor) {
                if (hirFn.returnABI.isAggregate) {
                    if (hirFn.returnABI.isMemory) {
                        auto sretRef = std::make_unique<HIRLocalRef>();
                        sretRef->type = TypeKind::Int64;
                        sretRef->richType.base = BaseTypeKind::UInt64;
                        sretRef->localIndex = sretSlot;
                        call->callHasSret = true;
                        call->args.insert(call->args.begin(), std::move(sretRef));
                        call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI { });
                    } else {
                        auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        retAddr->type = TypeKind::Int64;
                        retAddr->richType.base = BaseTypeKind::UInt64;
                        retAddr->localIndex = retSlot;
                        call->aggRetDest = std::move(retAddr);
                    }
                    auto esStmt = std::make_unique<HIRExprStmt>();
                    esStmt->expr = std::move(call);
                    hirFn.body.push_back(std::move(esStmt));
                } else {
                    auto assignRet = std::make_unique<HIRAssignExpr>();
                    assignRet->type = fn->returnType;
                    assignRet->richType = fn->returnRichType;
                    assignRet->localIndex = retSlot;
                    assignRet->value = std::move(call);
                    auto esStmt = std::make_unique<HIRExprStmt>();
                    esStmt->expr = std::move(assignRet);
                    hirFn.body.push_back(std::move(esStmt));
                }
            } else {
                const uint32_t groSlot = es.declareLocal("__coro_gro_tmp", groRetType);
                if (groRetABI.isAggregate) {
                    auto groAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    groAddr->type = TypeKind::Int64;
                    groAddr->richType.base = BaseTypeKind::UInt64;
                    groAddr->localIndex = groSlot;
                    if (groRetABI.isMemory) {
                        call->callHasSret = true;
                        call->args.insert(call->args.begin(), std::move(groAddr));
                        call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI { });
                    } else {
                        call->aggRetDest = std::move(groAddr);
                    }
                    auto esStmt = std::make_unique<HIRExprStmt>();
                    esStmt->expr = std::move(call);
                    hirFn.body.push_back(std::move(esStmt));
                } else {
                    auto assignGro = std::make_unique<HIRAssignExpr>();
                    assignGro->type = groRetType.toTypeKind();
                    assignGro->richType = groRetType;
                    assignGro->localIndex = groSlot;
                    assignGro->value = std::move(call);
                    auto esStmt = std::make_unique<HIRExprStmt>();
                    esStmt->expr = std::move(assignGro);
                    hirFn.body.push_back(std::move(esStmt));
                }

                auto makeDestPtr = [&]() -> std::unique_ptr<HIRExpr> {
                    if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
                        auto sretRef = std::make_unique<HIRLocalRef>();
                        sretRef->type = TypeKind::Int64;
                        sretRef->richType.base = BaseTypeKind::UInt64;
                        sretRef->localIndex = sretSlot;
                        return sretRef;
                    }
                    auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    retAddr->type = TypeKind::Int64;
                    retAddr->richType.base = BaseTypeKind::UInt64;
                    retAddr->localIndex = retSlot;
                    return retAddr;
                };

                const StructDecl* retSd = findStructDecl(tu, fn->returnRichType.structName);
                const FunctionDecl* convCtor = nullptr;
                if (retSd != nullptr) {
                    for (const FunctionDecl* m : retSd->methods) {
                        if (m != nullptr && m->isConstructor && m->params.size() == 1) {
                            if (m->params[0].richType.structName == groRetType.structName) {
                                convCtor = m;
                                break;
                            }
                            if (convCtor == nullptr) {
                                convCtor = m;
                            }
                        }
                    }
                }
                if (convCtor != nullptr) {
                    auto ctorCall = std::make_unique<HIRCallExpr>();
                    ctorCall->type = TypeKind::Void;
                    ctorCall->richType = Type::fromTypeKind(TypeKind::Void);
                    ctorCall->calleeSymbol = abi.mangleItaniumSymbol(*convCtor);
                    ctorCall->args.push_back(makeDestPtr());
                    ctorCall->callArgABIs.push_back(SysVParamABI { });
                    if (groRetABI.isAggregate || convCtor->params[0].richType.isReference) {
                        auto groAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        groAddr->type = TypeKind::Int64;
                        groAddr->richType.base = BaseTypeKind::UInt64;
                        groAddr->localIndex = groSlot;
                        ctorCall->args.push_back(std::move(groAddr));
                    } else {
                        auto groRef = std::make_unique<HIRLocalRef>();
                        groRef->type = groRetType.toTypeKind();
                        groRef->richType = groRetType;
                        groRef->localIndex = groSlot;
                        ctorCall->args.push_back(std::move(groRef));
                    }
                    // [Itanium C++ ABI §3.1.1] Non-trivial-for-calls aggregates and references pass by hidden pointer.
                    ctorCall->callArgABIs.push_back(
                        (convCtor->params[0].richType.isReference
                            || (groRetParamABI.isAggregate && groRetParamABI.isNonTrivialForCalls))
                            ? SysVParamABI { }
                            : groRetParamABI);
                    auto esCtor = std::make_unique<HIRExprStmt>();
                    esCtor->expr = std::move(ctorCall);
                    hirFn.body.push_back(std::move(esCtor));
                } else {
                    const uint64_t copySz = std::max<uint64_t>(8u, ((groRetABI.sizeBytes + 7u) / 8u) * 8u);
                    for (uint64_t off = 0; off < copySz; off += 8u) {
                        auto groAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        groAddr->type = TypeKind::Int64;
                        groAddr->richType.base = BaseTypeKind::UInt64;
                        groAddr->localIndex = groSlot;
                        std::unique_ptr<HIRExpr> loadAddr = std::move(groAddr);
                        if (off > 0u) {
                            auto addL = std::make_unique<HIRBinaryExpr>();
                            addL->type = TypeKind::Int64;
                            addL->richType = voidPtr;
                            addL->op = BinaryOp::Add;
                            addL->lhs = std::move(loadAddr);
                            addL->rhs = makeI64Const(static_cast<int64_t>(off));
                            loadAddr = std::move(addL);
                        }
                        auto ld = std::make_unique<HIRLoadMemExpr>();
                        ld->type = TypeKind::Int64;
                        ld->richType.base = BaseTypeKind::UInt64;
                        ld->address = std::move(loadAddr);
                        ld->sizeBytes = 8u;
                        std::unique_ptr<HIRExpr> dstAddr = makeDestPtr();
                        if (off > 0u) {
                            auto addD = std::make_unique<HIRBinaryExpr>();
                            addD->type = TypeKind::Int64;
                            addD->richType = voidPtr;
                            addD->op = BinaryOp::Add;
                            addD->lhs = std::move(dstAddr);
                            addD->rhs = makeI64Const(static_cast<int64_t>(off));
                            dstAddr = std::move(addD);
                        }
                        auto st = std::make_unique<HIRStoreMemExpr>();
                        st->type = TypeKind::Int64;
                        st->richType.base = BaseTypeKind::UInt64;
                        st->address = std::move(dstAddr);
                        st->value = std::move(ld);
                        st->sizeBytes = 8u;
                        auto esCopy = std::make_unique<HIRExprStmt>();
                        esCopy->expr = std::move(st);
                        hirFn.body.push_back(std::move(esCopy));
                    }
                }
            }
        }

        // Evaluate initial_suspend(); resume immediately when await_ready() is true or await_suspend() returns false.
        const FunctionDecl* initDecl = findCoroStructMethod(promiseSd, "initial_suspend");
        if (initDecl != nullptr && initDecl->returnRichType.base == BaseTypeKind::Struct
            && !initDecl->returnRichType.isPointer()) {
            const std::string initAwName = initDecl->returnRichType.structName;
            const StructDecl* initAwSd = findStructDecl(tu, initAwName);
            const uint64_t initAwSz = (initAwSd != nullptr) ? std::max<uint64_t>(8u, initAwSd->sizeBytes) : 8u;
            const uint32_t initAwLocal = es.declareLocal("__coro_init_aw", initDecl->returnRichType);

            const std::string initSym = resolveMethodSym(fn->promiseStructName, "initial_suspend");
            if (!initSym.empty()) {
                auto isCall = std::make_unique<HIRCallExpr>();
                isCall->type = initDecl->returnRichType.toTypeKind();
                isCall->richType = initDecl->returnRichType;
                isCall->callReturnABI = toAggABI(abi.classifySysVType(initDecl->returnRichType, &tu));
                isCall->calleeSymbol = initSym;
                isCall->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                isCall->callArgABIs.push_back(SysVParamABI { });
                if (isCall->callReturnABI.isAggregate) {
                    auto awAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    awAddr->type = TypeKind::Int64;
                    awAddr->richType.base = BaseTypeKind::UInt64;
                    awAddr->localIndex = initAwLocal;
                    isCall->aggRetDest = std::move(awAddr);
                }
                auto esStmt = std::make_unique<HIRExprStmt>();
                esStmt->expr = std::move(isCall);
                hirFn.body.push_back(std::move(esStmt));
            }

            auto emitRampResume = [&](std::vector<std::unique_ptr<HIRStmt>>& rOut) {
                auto resCall = std::make_unique<HIRCallExpr>();
                resCall->type = TypeKind::Void;
                resCall->richType = Type::fromTypeKind(TypeKind::Void);
                resCall->calleeSymbol = resumeSym;
                resCall->args.push_back(makeFramePtrAt(frameSlot, 0u));
                resCall->callArgABIs.push_back(SysVParamABI { });
                auto resStmt = std::make_unique<HIRExprStmt>();
                resStmt->expr = std::move(resCall);
                rOut.push_back(std::move(resStmt));
            };

            if (initAwName == "std::suspend_never") {
                emitRampResume(hirFn.body);
            } else {
                const FunctionDecl* readyDecl = findCoroStructMethod(initAwSd, "await_ready");
                const FunctionDecl* suspDecl = findCoroStructMethod(initAwSd, "await_suspend");
                const std::string readySym = resolveMethodSym(initAwName, "await_ready");
                const std::string suspSym = resolveMethodSym(initAwName, "await_suspend");
                if (readyDecl != nullptr && !readySym.empty()) {
                    const uint32_t rLocal = es.declareLocal("__coro_init_ready", Type::fromTypeKind(TypeKind::Bool));
                    auto rCall = std::make_unique<HIRCallExpr>();
                    rCall->type = TypeKind::Bool;
                    rCall->richType = Type::fromTypeKind(TypeKind::Bool);
                    rCall->calleeSymbol = readySym;
                    auto awAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    awAddr->type = TypeKind::Int64;
                    awAddr->richType.base = BaseTypeKind::UInt64;
                    awAddr->localIndex = initAwLocal;
                    rCall->args.push_back(std::move(awAddr));
                    rCall->callArgABIs.push_back(SysVParamABI { });
                    auto rAssign = std::make_unique<HIRAssignExpr>();
                    rAssign->type = TypeKind::Bool;
                    rAssign->richType = Type::fromTypeKind(TypeKind::Bool);
                    rAssign->localIndex = rLocal;
                    rAssign->value = std::move(rCall);
                    auto rEs = std::make_unique<HIRExprStmt>();
                    rEs->expr = std::move(rAssign);
                    hirFn.body.push_back(std::move(rEs));

                    auto rRef = std::make_unique<HIRLocalRef>();
                    rRef->type = TypeKind::Bool;
                    rRef->richType = Type::fromTypeKind(TypeKind::Bool);
                    rRef->localIndex = rLocal;
                    auto ifReady = std::make_unique<HIRIfStmt>();
                    ifReady->condition = std::move(rRef);
                    emitRampResume(ifReady->thenStmts);

                    if (suspDecl != nullptr && !suspSym.empty()) {
                        std::vector<std::unique_ptr<HIRExpr>> sArgs;
                        std::vector<SysVParamABI> sABIs;
                        auto awAddr2 = std::make_unique<HIRAddrOfLocalExpr>();
                        awAddr2->type = TypeKind::Int64;
                        awAddr2->richType.base = BaseTypeKind::UInt64;
                        awAddr2->localIndex = initAwLocal;
                        sArgs.push_back(std::move(awAddr2));
                        sABIs.push_back(SysVParamABI { });
                        emitHandleArg(es, frameSlot, suspDecl, sArgs, sABIs, ifReady->elseStmts);
                        auto sCall = std::make_unique<HIRCallExpr>();
                        sCall->type = suspDecl->returnRichType.toTypeKind();
                        sCall->richType = suspDecl->returnRichType;
                        sCall->callReturnABI = toAggABI(abi.classifySysVType(suspDecl->returnRichType, &tu));
                        sCall->calleeSymbol = suspSym;
                        sCall->args = std::move(sArgs);
                        sCall->callArgABIs = std::move(sABIs);
                        if (suspDecl->returnRichType.base == BaseTypeKind::Bool && !suspDecl->returnRichType.isPointer()) {
                            const uint32_t bLocal = es.declareLocal("__coro_init_b", Type::fromTypeKind(TypeKind::Bool));
                            auto bAssign = std::make_unique<HIRAssignExpr>();
                            bAssign->type = TypeKind::Bool;
                            bAssign->richType = Type::fromTypeKind(TypeKind::Bool);
                            bAssign->localIndex = bLocal;
                            bAssign->value = std::move(sCall);
                            auto bEs = std::make_unique<HIRExprStmt>();
                            bEs->expr = std::move(bAssign);
                            ifReady->elseStmts.push_back(std::move(bEs));
                            auto bRef = std::make_unique<HIRLocalRef>();
                            bRef->type = TypeKind::Bool;
                            bRef->richType = Type::fromTypeKind(TypeKind::Bool);
                            bRef->localIndex = bLocal;
                            auto ifNotSusp = std::make_unique<HIRIfStmt>();
                            ifNotSusp->condition = std::move(bRef);
                            emitRampResume(ifNotSusp->elseStmts);
                            ifReady->elseStmts.push_back(std::move(ifNotSusp));
                        } else {
                            auto sEs = std::make_unique<HIRExprStmt>();
                            sEs->expr = std::move(sCall);
                            ifReady->elseStmts.push_back(std::move(sEs));
                        }
                    }
                    hirFn.body.push_back(std::move(ifReady));
                }
            }
            (void)initAwSz;
        }

        auto retStmt = std::make_unique<HIRReturnStmt>();
        if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
            auto retSret = std::make_unique<HIRLocalRef>();
            retSret->type = TypeKind::Int64;
            retSret->richType.base = BaseTypeKind::UInt64;
            retSret->localIndex = sretSlot;
            retStmt->value = std::move(retSret);
        } else if (hirFn.returnABI.isAggregate) {
            auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
            retAddr->type = TypeKind::Int64;
            retAddr->richType.base = BaseTypeKind::UInt64;
            retAddr->localIndex = retSlot;
            retStmt->value = std::move(retAddr);
        } else {
            auto retVal = std::make_unique<HIRLocalRef>();
            retVal->type = fn->returnType;
            retVal->richType = fn->returnRichType;
            retVal->localIndex = retSlot;
            retStmt->value = std::move(retVal);
        }
        hirFn.body.push_back(std::move(retStmt));
        module.functions.push_back(std::move(hirFn));
    }
}

std::unique_ptr<HIRStmt> LoweringState::lowerStmt(const Stmt* stmt)
{
    if (dynamic_cast<const StaticAssertDecl*>(stmt) != nullptr) {
        return std::make_unique<HIRBlockStmt>();
    }
    if (const auto* varDecl = dynamic_cast<const VarDeclStmt*>(stmt)) {
        if ((varDecl->isStatic || varDecl->isThreadLocal) && activeFuncDecl_ != nullptr) {
            const uint32_t disambig = staticLocalDisambig_[varDecl->name]++;
            const std::string varSym = abi_.mangleStaticLocalSymbol(*activeFuncDecl_, varDecl->name, disambig);
            const std::string guardSym = abi_.mangleGuardSymbol(*activeFuncDecl_, varDecl->name, disambig);
            const bool isTls = varDecl->isThreadLocal;
            const SectionKind bssSec = isTls ? SectionKind::TBss : SectionKind::Bss;
            const SectionKind dataSec = isTls ? SectionKind::TData : SectionKind::Data;
            const SectionKind rodataSec = isTls ? SectionKind::TData : SectionKind::Rodata;
            const uint64_t objSz = std::max<uint64_t>(1u, sizeOfType(varDecl->richType));
            const uint64_t objAlign = varDecl->alignAsBytes > 0 ? varDecl->alignAsBytes : std::max<uint64_t>(1u, varDecl->richType.scalarAlignBytes());
            const bool fnIsLocal = activeFuncDecl_->isStatic && activeFuncDecl_->ownerStruct.empty();
            const bool fnIsWeak = !fnIsLocal
                && (activeFuncDecl_->isInline || activeFuncDecl_->isConstexpr || activeFuncDecl_->isConsteval
                    || activeFuncDecl_->isTemplateInstantiation || activeFuncDecl_->isConstructor
                    || activeFuncDecl_->isDestructor || !activeFuncDecl_->ownerStruct.empty());
            const std::string varComdat = fnIsWeak ? varSym : std::string { };
            const std::string guardComdat = fnIsWeak ? guardSym : std::string { };
            staticLocalSymbols_[varDecl->name] = varSym;
            const StructDecl* staticSd = (!varDecl->richType.isPointer()
                                             && !varDecl->richType.isReference
                                             && !varDecl->richType.isArray()
                                             && varDecl->richType.base == BaseTypeKind::Struct)
                ? findStructDecl(tu_, varDecl->richType.structName)
                : nullptr;
            const bool needsDtor = (staticSd != nullptr && staticSd->hasDestructor && staticSd->destructor != nullptr);
            const bool hasDefaultCtor = (staticSd != nullptr
                && symbols_.find(staticSd->qualifiedName + "::__ctor#0") != symbols_.end());
            const bool hasNsdmi = (staticSd != nullptr && structHasAnyNsdmi(staticSd));

            auto makeEmptyBlock = []() { return std::make_unique<HIRBlockStmt>(); };

            auto appendStaticScalar = [&](std::vector<uint8_t>& outBytes, const Expr* e, uint64_t width) -> bool {
                uint64_t bits = 0u;
                bool ok = false;
                if (const auto* il = dynamic_cast<const IntLiteralExpr*>(e)) {
                    bits = static_cast<uint64_t>(il->value);
                    ok = true;
                } else if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(e)) {
                    bits = bl->value ? 1u : 0u;
                    ok = true;
                } else if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(e)) {
                    if (width == 4u) {
                        const float fv = static_cast<float>(fl->value);
                        uint32_t u32 = 0u;
                        std::memcpy(&u32, &fv, sizeof(u32));
                        bits = u32;
                    } else {
                        std::memcpy(&bits, &fl->value, sizeof(bits));
                    }
                    ok = true;
                } else if (const auto* un = dynamic_cast<const UnaryExpr*>(e);
                    un != nullptr && un->op == UnaryOp::Negate) {
                    if (const auto* uil = dynamic_cast<const IntLiteralExpr*>(un->operand)) {
                        bits = static_cast<uint64_t>(-uil->value);
                        ok = true;
                    } else if (const auto* ufl = dynamic_cast<const FloatLiteralExpr*>(un->operand)) {
                        const double dv = -ufl->value;
                        if (width == 4u) {
                            const float fv = static_cast<float>(dv);
                            uint32_t u32 = 0u;
                            std::memcpy(&u32, &fv, sizeof(u32));
                            bits = u32;
                        } else {
                            std::memcpy(&bits, &dv, sizeof(bits));
                        }
                        ok = true;
                    }
                } else if (e != nullptr && e->hasConstValue) {
                    bits = static_cast<uint64_t>(e->constValue);
                    ok = true;
                }
                if (!ok) {
                    return false;
                }
                for (uint64_t b = 0u; b < width; ++b) {
                    outBytes.push_back(static_cast<uint8_t>((bits >> (b * 8u)) & 0xFFu));
                }
                return true;
            };

            // Case A: static [const] char/uint8_t arr[] = "literal";
            if (varDecl->richType.isArray() && varDecl->richType.pointerDepth == 0
                && (varDecl->richType.base == BaseTypeKind::Int8
                    || varDecl->richType.base == BaseTypeKind::UInt8
                    || varDecl->richType.base == BaseTypeKind::Char8)) {
                if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(varDecl->initializer)) {
                    std::vector<uint8_t> initBytes(sl->value.begin(), sl->value.end());
                    initBytes.push_back(0u);
                    while (initBytes.size() < objSz) {
                        initBytes.push_back(0u);
                    }
                    if (initBytes.size() > objSz) {
                        initBytes.resize(objSz);
                    }
                    const SectionKind sec = varDecl->richType.isConst ? rodataSec : dataSec;
                    module_.globals.push_back(HIRGlobal { varSym, sec, objSz, objAlign, std::move(initBytes), { }, varComdat, fnIsWeak, fnIsLocal });
                    return makeEmptyBlock();
                }
            }

            // Case B & C: compile-time constant zero, scalar, or integral/char array InitListExpr.
            if (varDecl->resolvedDecl == nullptr && !needsDtor && !hasDefaultCtor && !hasNsdmi) {
                if (varDecl->initializer == nullptr && varDecl->initValues.empty()) {
                    module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
                    return makeEmptyBlock();
                }
                const auto emitStaticArrayInit = [&](const std::vector<Expr*>& elems) -> bool {
                    if (!varDecl->richType.isArray() || varDecl->richType.pointerDepth != 0) {
                        return false;
                    }
                    Type elemT = varDecl->richType;
                    elemT.arrayLength = 0;
                    if (!elemT.isIntegral() && elemT.base != BaseTypeKind::Bool) {
                        return false;
                    }
                    const uint64_t elemW = std::max<uint64_t>(1u, varDecl->richType.scalarSizeBytes());
                    std::vector<uint8_t> initBytes;
                    initBytes.reserve(objSz);
                    for (const Expr* el : elems) {
                        if (!appendStaticScalar(initBytes, el, elemW)) {
                            return false;
                        }
                    }
                    while (initBytes.size() < objSz) {
                        initBytes.push_back(0u);
                    }
                    if (initBytes.size() > objSz) {
                        initBytes.resize(objSz);
                    }
                    const SectionKind sec = varDecl->richType.isConst ? rodataSec : dataSec;
                    module_.globals.push_back(HIRGlobal { varSym, sec, objSz, objAlign, std::move(initBytes), { }, varComdat, fnIsWeak, fnIsLocal });
                    return true;
                };
                if (varDecl->initializer == nullptr && !varDecl->initValues.empty()) {
                    if (emitStaticArrayInit(varDecl->initValues)) {
                        return makeEmptyBlock();
                    }
                } else if (const auto* il = dynamic_cast<const InitListExpr*>(varDecl->initializer)) {
                    if (il->elements.empty()) {
                        module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
                        return makeEmptyBlock();
                    }
                    if (emitStaticArrayInit(il->elements)) {
                        return makeEmptyBlock();
                    }
                } else if (varDecl->initValues.empty() && !varDecl->richType.isArray() && varDecl->richType.base != BaseTypeKind::Struct) {
                    std::vector<uint8_t> initBytes;
                    const uint64_t width = std::max<uint64_t>(1u, std::min<uint64_t>(8u, objSz));
                    if (appendStaticScalar(initBytes, varDecl->initializer, width)) {
                        bool allZero = true;
                        for (uint8_t b : initBytes) {
                            if (b != 0u) {
                                allZero = false;
                                break;
                            }
                        }
                        if (allZero) {
                            module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
                        } else {
                            while (initBytes.size() < objSz) {
                                initBytes.push_back(0u);
                            }
                            const SectionKind sec = varDecl->richType.isConst ? rodataSec : dataSec;
                            module_.globals.push_back(HIRGlobal { varSym, sec, objSz, objAlign, std::move(initBytes), { }, varComdat, fnIsWeak, fnIsLocal });
                        }
                        return makeEmptyBlock();
                    }
                }
            }

            // Case D: dynamic static local initialization.
            module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
            module_.globals.push_back(HIRGlobal { guardSym, bssSec, 8u, 8u, { }, { }, guardComdat, fnIsWeak, fnIsLocal });

            auto block = std::make_unique<HIRBlockStmt>();
            // [Itanium C++ ABI §3.3.2] Fast-path guard byte check + acquire/release (atomic CAS in freestanding mode).
            auto makeGuardAddr = [&]() {
                auto g = std::make_unique<HIRGlobalAddrExpr>();
                g->type = TypeKind::Int64;
                g->richType.base = BaseTypeKind::UInt64;
                g->symbolName = guardSym;
                g->isThreadLocal = isTls;
                return g;
            };
            auto makeGuardByteLoad = [&]() {
                auto gb = std::make_unique<HIRLoadMemExpr>();
                gb->type = TypeKind::Int32;
                gb->richType.base = BaseTypeKind::UInt8;
                gb->address = makeGuardAddr();
                gb->sizeBytes = 1u;
                gb->isSigned = false;
                return gb;
            };
            auto gByte = makeGuardByteLoad();
            auto zero1 = std::make_unique<HIRIntConst>();
            zero1->type = TypeKind::Int32;
            zero1->richType.base = BaseTypeKind::UInt8;
            zero1->value = 0;
            auto needCheck = std::make_unique<HIRBinaryExpr>();
            needCheck->type = TypeKind::Bool;
            needCheck->richType = Type::fromTypeKind(TypeKind::Bool);
            needCheck->op = BinaryOp::Eq;
            needCheck->lhs = std::move(gByte);
            needCheck->rhs = std::move(zero1);

            auto outerIf = std::make_unique<HIRIfStmt>();
            outerIf->condition = std::move(needCheck);

            auto innerIf = std::make_unique<HIRIfStmt>();
            if (isTls) {
                auto oneConst = std::make_unique<HIRIntConst>();
                oneConst->type = TypeKind::Int32;
                oneConst->richType = Type::fromTypeKind(TypeKind::Int32);
                oneConst->value = 1;
                innerIf->condition = std::move(oneConst);
            } else if (abi_.target().isFreestanding) {
                const uint32_t expSlot = declareLocal("__centurion_guard_exp_" + std::to_string(disambig), Type::fromTypeKind(TypeKind::Int64));
                auto expDecl = std::make_unique<HIRVarDeclStmt>();
                expDecl->localIndex = expSlot;
                expDecl->type = TypeKind::Int64;
                expDecl->richType = Type::fromTypeKind(TypeKind::Int64);
                auto zeroExp = std::make_unique<HIRIntConst>();
                zeroExp->type = TypeKind::Int64;
                zeroExp->richType = Type::fromTypeKind(TypeKind::Int64);
                zeroExp->value = 0;
                expDecl->initializer = std::move(zeroExp);
                outerIf->thenStmts.push_back(std::move(expDecl));

                auto expAddr = std::make_unique<HIRAddrOfLocalExpr>();
                expAddr->type = TypeKind::Int64;
                expAddr->richType.base = BaseTypeKind::UInt64;
                expAddr->localIndex = expSlot;
                auto twoVal = std::make_unique<HIRIntConst>();
                twoVal->type = TypeKind::Int64;
                twoVal->richType = Type::fromTypeKind(TypeKind::Int64);
                twoVal->value = 2;
                auto cas = std::make_unique<HIRAtomicExpr>();
                cas->type = TypeKind::Bool;
                cas->richType = Type::fromTypeKind(TypeKind::Bool);
                cas->op = HIRAtomicOp::CompareExchange;
                cas->ptr = makeGuardAddr();
                cas->expectedPtr = std::move(expAddr);
                cas->value = std::move(twoVal);
                cas->memoryOrder = 5;
                cas->sizeBytes = 8u;
                innerIf->condition = std::move(cas);
            } else {
                auto acq = std::make_unique<HIRCallExpr>();
                acq->type = TypeKind::Int32;
                acq->richType = Type::fromTypeKind(TypeKind::Int32);
                acq->calleeSymbol = "__cxa_guard_acquire";
                acq->args.push_back(makeGuardAddr());
                acq->callArgABIs.push_back(SysVParamABI { });

                auto zeroAcq = std::make_unique<HIRIntConst>();
                zeroAcq->type = TypeKind::Int32;
                zeroAcq->richType = Type::fromTypeKind(TypeKind::Int32);
                zeroAcq->value = 0;
                auto acqOk = std::make_unique<HIRBinaryExpr>();
                acqOk->type = TypeKind::Bool;
                acqOk->richType = Type::fromTypeKind(TypeKind::Bool);
                acqOk->op = BinaryOp::Ne;
                acqOk->lhs = std::move(acq);
                acqOk->rhs = std::move(zeroAcq);
                innerIf->condition = std::move(acqOk);
            }

            auto makeVarAddr = [&]() {
                auto a = std::make_unique<HIRGlobalAddrExpr>();
                a->type = TypeKind::Int64;
                a->richType.base = BaseTypeKind::UInt64;
                a->symbolName = varSym;
                a->isThreadLocal = isTls;
                return a;
            };

            const bool isGuaranteedCopyElision = varDecl->resolvedDecl != nullptr
                && varDecl->resolvedDecl->isConstructor
                && varDecl->resolvedDecl->params.size() == 1u
                && varDecl->initializer != nullptr
                && !varDecl->initializer->isLValue
                && !varDecl->initializer->richType.isReference
                && varDecl->initializer->richType.base == BaseTypeKind::Struct
                && varDecl->initializer->richType.structName == varDecl->richType.structName;
            if (varDecl->resolvedDecl != nullptr && !isGuaranteedCopyElision) {
                auto ccall = std::make_unique<HIRCallExpr>();
                ccall->type = TypeKind::Void;
                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                ccall->calleeSymbol = varDecl->resolvedDecl->isConstructor
                    ? abi_.mangleCtorSymbol(*varDecl->resolvedDecl, CtorDtorVariant::Complete)
                    : abi_.mangleItaniumSymbol(*varDecl->resolvedDecl);
                ccall->args.push_back(makeVarAddr());
                ccall->callArgABIs.push_back(SysVParamABI { });
                if (varDecl->initializer != nullptr && !varDecl->resolvedDecl->params.empty()) {
                    ccall->args.push_back(lowerArgForParam(varDecl->initializer, varDecl->resolvedDecl->params[0].richType));
                    ccall->callArgABIs.push_back(classifyCallArgABI(varDecl->resolvedDecl->params[0].richType));
                } else if (!varDecl->initValues.empty()) {
                    for (size_t ai = 0; ai < varDecl->initValues.size(); ++ai) {
                        if (ai < varDecl->resolvedDecl->params.size()) {
                            const Type& pT = varDecl->resolvedDecl->params[ai].richType;
                            ccall->args.push_back(lowerArgForParam(varDecl->initValues[ai], pT));
                            ccall->callArgABIs.push_back(classifyCallArgABI(pT));
                        } else {
                            ccall->args.push_back(lowerExpr(varDecl->initValues[ai]));
                            ccall->callArgABIs.push_back(SysVParamABI { });
                        }
                    }
                    for (size_t ai = varDecl->initValues.size(); ai < varDecl->resolvedDecl->params.size(); ++ai) {
                        const ParamDecl& pd = varDecl->resolvedDecl->params[ai];
                        if (pd.defaultValue == nullptr) {
                            break;
                        }
                        ccall->args.push_back(lowerArgForParam(pd.defaultValue, pd.richType));
                        ccall->callArgABIs.push_back(classifyCallArgABI(pd.richType));
                    }
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(ccall);
                innerIf->thenStmts.push_back(std::move(es));
            } else if (varDecl->initializer == nullptr && varDecl->initValues.empty() && hasDefaultCtor) {
                auto ccall = std::make_unique<HIRCallExpr>();
                ccall->type = TypeKind::Void;
                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                ccall->calleeSymbol = symbols_.at(staticSd->qualifiedName + "::__ctor#0");
                ccall->args.push_back(makeVarAddr());
                ccall->callArgABIs.push_back(SysVParamABI { });
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(ccall);
                innerIf->thenStmts.push_back(std::move(es));
            } else if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                && !varDecl->richType.isReference && varDecl->initializer != nullptr) {
                if (staticSd != nullptr && abi_.isNonTrivialForCalls(staticSd, &tu_)) {
                    const bool preferMove = !varDecl->initializer->isLValue || varDecl->initializer->richType.isRvalueRef;
                    emitStructCopyOrMove(staticSd, makeVarAddr(), lowerStructAddr(varDecl->initializer), preferMove, innerIf->thenStmts);
                } else {
                    emitCopyBytes(makeVarAddr(), lowerStructAddr(varDecl->initializer), objSz, innerIf->thenStmts);
                }
            } else if (varDecl->initializer != nullptr) {
                auto st = std::make_unique<HIRStoreMemExpr>();
                st->type = varDecl->type;
                st->richType = varDecl->richType;
                st->address = makeVarAddr();
                st->value = wrapImplicitCast(lowerExpr(varDecl->initializer), varDecl->richType);
                st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, objSz)));
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(st);
                innerIf->thenStmts.push_back(std::move(es));
            } else if (varDecl->richType.isArray() && !varDecl->initValues.empty()) {
                // [ISO/IEC 14882:2024 §8.8] Dynamically initialize block-scope static array elements under the ABI guard.
                Type elemT = varDecl->richType;
                elemT.arrayLength = 0;
                const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
                auto makeElemDst = [&](size_t idx) -> std::unique_ptr<HIRExpr> {
                    auto baseAddr = makeVarAddr();
                    if (idx == 0) {
                        return baseAddr;
                    }
                    auto off = std::make_unique<HIRIntConst>();
                    off->type = TypeKind::Int64;
                    off->richType.base = BaseTypeKind::UInt64;
                    off->value = static_cast<int64_t>(idx * elemSz);
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType.base = BaseTypeKind::UInt64;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(baseAddr);
                    add->rhs = std::move(off);
                    return add;
                };
                for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                    if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                        const StructDecl* eSd = findStructDecl(tu_, elemT.structName);
                        if (varDecl->initValues[i] != nullptr && !varDecl->initValues[i]->isLValue
                            && !varDecl->initValues[i]->richType.isReference
                            && dynamic_cast<const CallExpr*>(varDecl->initValues[i]) != nullptr) {
                            directStructDest_ = makeElemDst(i);
                            directStructConsumed_ = false;
                            auto initExpr = lowerExpr(varDecl->initValues[i]);
                            directStructDest_.reset();
                            if (directStructConsumed_) {
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(initExpr);
                                innerIf->thenStmts.push_back(std::move(es));
                            } else if (eSd != nullptr && abi_.isNonTrivialForCalls(eSd, &tu_)) {
                                emitStructCopyOrMove(eSd, makeElemDst(i), std::move(initExpr), true, innerIf->thenStmts);
                            } else {
                                emitCopyBytes(makeElemDst(i), std::move(initExpr), elemSz, innerIf->thenStmts);
                            }
                        } else if (eSd != nullptr && abi_.isNonTrivialForCalls(eSd, &tu_)) {
                            const bool preferMove = varDecl->initValues[i] != nullptr
                                && (!varDecl->initValues[i]->isLValue || varDecl->initValues[i]->richType.isRvalueRef);
                            emitStructCopyOrMove(eSd, makeElemDst(i), lowerStructAddr(varDecl->initValues[i]), preferMove, innerIf->thenStmts);
                        } else {
                            emitCopyBytes(makeElemDst(i), lowerStructAddr(varDecl->initValues[i]), elemSz, innerIf->thenStmts);
                        }
                        continue;
                    }
                    auto store = std::make_unique<HIRStoreMemExpr>();
                    store->type = elemT.toTypeKind();
                    store->richType = elemT;
                    store->address = makeElemDst(i);
                    store->value = wrapImplicitCast(lowerExpr(varDecl->initValues[i]), elemT);
                    store->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(store);
                    innerIf->thenStmts.push_back(std::move(es));
                }
            } else if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                && !varDecl->richType.isReference && !varDecl->initValues.empty() && staticSd != nullptr) {
                size_t fieldCursor = 0;
                for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                    const StructField* fPtr = nullptr;
                    if (i < varDecl->initDesignators.size() && !varDecl->initDesignators[i].empty()) {
                        for (size_t k = 0; k < staticSd->fields.size(); ++k) {
                            if (staticSd->fields[k].name == varDecl->initDesignators[i]) {
                                fPtr = &staticSd->fields[k];
                                fieldCursor = k + 1u;
                                break;
                            }
                        }
                    } else if (fieldCursor < staticSd->fields.size()) {
                        fPtr = &staticSd->fields[fieldCursor++];
                    }
                    if (fPtr == nullptr || varDecl->initValues[i] == nullptr) {
                        continue;
                    }
                    auto makeFieldDst = [&]() -> std::unique_ptr<HIRExpr> {
                        auto baseAddr = makeVarAddr();
                        if (fPtr->offsetBytes == 0) {
                            return baseAddr;
                        }
                        auto off = std::make_unique<HIRIntConst>();
                        off->type = TypeKind::Int64;
                        off->richType.base = BaseTypeKind::UInt64;
                        off->value = static_cast<int64_t>(fPtr->offsetBytes);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType.base = BaseTypeKind::UInt64;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(baseAddr);
                        add->rhs = std::move(off);
                        return add;
                    };
                    if (fPtr->type.isArray()) {
                        Type elemT = fPtr->type;
                        elemT.arrayLength = 0;
                        const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
                        const uint64_t arrLen = fPtr->type.arrayLength;
                        auto emitStaticArrElem = [&](size_t ai, const Expr* valExpr) {
                            if (valExpr == nullptr) {
                                return;
                            }
                            auto makeElemDst = [&]() -> std::unique_ptr<HIRExpr> {
                                auto baseAddr = makeVarAddr();
                                const uint64_t byteOff = fPtr->offsetBytes + ai * elemSz;
                                if (byteOff == 0) {
                                    return baseAddr;
                                }
                                auto off = std::make_unique<HIRIntConst>();
                                off->type = TypeKind::Int64;
                                off->richType.base = BaseTypeKind::UInt64;
                                off->value = static_cast<int64_t>(byteOff);
                                auto add = std::make_unique<HIRBinaryExpr>();
                                add->type = TypeKind::Int64;
                                add->richType.base = BaseTypeKind::UInt64;
                                add->op = BinaryOp::Add;
                                add->lhs = std::move(baseAddr);
                                add->rhs = std::move(off);
                                return add;
                            };
                            if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                const StructDecl* eSd = findStructDecl(tu_, elemT.structName);
                                if (!valExpr->isLValue && !valExpr->richType.isReference
                                    && dynamic_cast<const CallExpr*>(valExpr) != nullptr) {
                                    directStructDest_ = makeElemDst();
                                    directStructConsumed_ = false;
                                    auto initExpr = lowerExpr(valExpr);
                                    directStructDest_.reset();
                                    if (directStructConsumed_) {
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(initExpr);
                                        innerIf->thenStmts.push_back(std::move(es));
                                    } else if (eSd != nullptr && abi_.isNonTrivialForCalls(eSd, &tu_)) {
                                        emitStructCopyOrMove(eSd, makeElemDst(), std::move(initExpr), true, innerIf->thenStmts);
                                    } else {
                                        emitCopyBytes(makeElemDst(), std::move(initExpr), elemSz, innerIf->thenStmts);
                                    }
                                } else if (eSd != nullptr && abi_.isNonTrivialForCalls(eSd, &tu_)) {
                                    const bool preferMove = !valExpr->isLValue || valExpr->richType.isRvalueRef;
                                    emitStructCopyOrMove(eSd, makeElemDst(), lowerStructAddr(valExpr), preferMove, innerIf->thenStmts);
                                } else {
                                    emitCopyBytes(makeElemDst(), lowerStructAddr(valExpr), elemSz, innerIf->thenStmts);
                                }
                                return;
                            }
                            auto store = std::make_unique<HIRStoreMemExpr>();
                            store->type = elemT.toTypeKind();
                            store->richType = elemT;
                            store->address = makeElemDst();
                            store->value = wrapImplicitCast(lowerExpr(valExpr), elemT);
                            store->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemSz)));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(store);
                            innerIf->thenStmts.push_back(std::move(es));
                        };
                        if (const auto* subIl = dynamic_cast<const InitListExpr*>(varDecl->initValues[i])) {
                            for (size_t ai = 0; ai < subIl->elements.size() && ai < arrLen; ++ai) {
                                emitStaticArrElem(ai, subIl->elements[ai]);
                            }
                        } else {
                            // [ISO/IEC 14882:2024 §9.4.2] Consume brace-elided array elements for aggregate initialization.
                            size_t consumed = 0;
                            for (size_t ai = 0; ai < arrLen && (i + ai) < varDecl->initValues.size(); ++ai) {
                                if (ai > 0 && (i + ai) < varDecl->initDesignators.size()
                                    && !varDecl->initDesignators[i + ai].empty()) {
                                    break;
                                }
                                emitStaticArrElem(ai, varDecl->initValues[i + ai]);
                                ++consumed;
                            }
                            if (consumed > 1u) {
                                i += consumed - 1u;
                            }
                        }
                        continue;
                    }
                    if (fPtr->type.isReference) {
                        auto store = std::make_unique<HIRStoreMemExpr>();
                        store->type = TypeKind::Int64;
                        store->richType.base = BaseTypeKind::UInt64;
                        store->address = makeFieldDst();
                        store->value = lowerLValueAddr(varDecl->initValues[i]);
                        store->sizeBytes = 8u;
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(store);
                        innerIf->thenStmts.push_back(std::move(es));
                    } else if (fPtr->type.base == BaseTypeKind::Struct && !fPtr->type.isPointer()
                        && !fPtr->type.isArray()) {
                        const StructDecl* fSd = findStructDecl(tu_, fPtr->type.structName);
                        const uint64_t fieldSz = std::max<uint64_t>(1u, sizeOfType(fPtr->type));
                        if (!varDecl->initValues[i]->isLValue && !varDecl->initValues[i]->richType.isReference
                            && dynamic_cast<const CallExpr*>(varDecl->initValues[i]) != nullptr) {
                            directStructDest_ = makeFieldDst();
                            directStructConsumed_ = false;
                            auto initExpr = lowerExpr(varDecl->initValues[i]);
                            directStructDest_.reset();
                            if (directStructConsumed_) {
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(initExpr);
                                innerIf->thenStmts.push_back(std::move(es));
                            } else if (fSd != nullptr && abi_.isNonTrivialForCalls(fSd, &tu_)) {
                                emitStructCopyOrMove(fSd, makeFieldDst(), std::move(initExpr), true, innerIf->thenStmts);
                            } else {
                                emitCopyBytes(makeFieldDst(), std::move(initExpr), fieldSz, innerIf->thenStmts);
                            }
                        } else if (fSd != nullptr && abi_.isNonTrivialForCalls(fSd, &tu_)) {
                            const bool preferMove = !varDecl->initValues[i]->isLValue
                                || varDecl->initValues[i]->richType.isRvalueRef;
                            emitStructCopyOrMove(fSd, makeFieldDst(), lowerStructAddr(varDecl->initValues[i]), preferMove, innerIf->thenStmts);
                        } else {
                            emitCopyBytes(makeFieldDst(), lowerStructAddr(varDecl->initValues[i]), fieldSz, innerIf->thenStmts);
                        }
                    } else {
                        auto store = std::make_unique<HIRStoreMemExpr>();
                        store->type = fPtr->type.toTypeKind();
                        store->richType = fPtr->type;
                        store->address = makeFieldDst();
                        store->value = wrapImplicitCast(lowerExpr(varDecl->initValues[i]), fPtr->type);
                        store->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, fPtr->type.scalarSizeBytes())));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(store);
                        innerIf->thenStmts.push_back(std::move(es));
                    }
                }
            }

            if (needsDtor && !abi_.target().isFreestanding) {
                // [ISO/IEC 14882:2024 §6.9.3.4] Register block-scope static or TLS destructor for reverse-order exit.
                auto atexitCall = std::make_unique<HIRCallExpr>();
                atexitCall->type = TypeKind::Int32;
                atexitCall->richType = Type::fromTypeKind(TypeKind::Int32);
                atexitCall->calleeSymbol = isTls ? "__cxa_thread_atexit" : "__cxa_atexit";
                auto dtorAddr = std::make_unique<HIRGlobalAddrExpr>();
                dtorAddr->type = TypeKind::Int64;
                dtorAddr->richType.base = BaseTypeKind::UInt64;
                dtorAddr->symbolName = abi_.mangleDtorSymbol(*staticSd->destructor, CtorDtorVariant::Complete);
                atexitCall->args.push_back(std::move(dtorAddr));
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                atexitCall->args.push_back(makeVarAddr());
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                auto nullDso = std::make_unique<HIRIntConst>();
                nullDso->type = TypeKind::Int64;
                nullDso->richType.base = BaseTypeKind::UInt64;
                nullDso->value = 0;
                atexitCall->args.push_back(std::move(nullDso));
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(atexitCall);
                innerIf->thenStmts.push_back(std::move(es));
            }

            if (isTls) {
                auto doneVal = std::make_unique<HIRIntConst>();
                doneVal->type = TypeKind::Int32;
                doneVal->richType.base = BaseTypeKind::UInt8;
                doneVal->value = 1;
                auto relSt = std::make_unique<HIRStoreMemExpr>();
                relSt->type = TypeKind::Int32;
                relSt->richType.base = BaseTypeKind::UInt8;
                relSt->address = makeGuardAddr();
                relSt->value = std::move(doneVal);
                relSt->sizeBytes = 1u;
                auto relS = std::make_unique<HIRExprStmt>();
                relS->expr = std::move(relSt);
                innerIf->thenStmts.push_back(std::move(relS));
            } else if (abi_.target().isFreestanding) {
                auto doneVal = std::make_unique<HIRIntConst>();
                doneVal->type = TypeKind::Int64;
                doneVal->richType = Type::fromTypeKind(TypeKind::Int64);
                doneVal->value = 1;
                auto relSt = std::make_unique<HIRStoreMemExpr>();
                relSt->type = TypeKind::Int64;
                relSt->richType = Type::fromTypeKind(TypeKind::Int64);
                relSt->address = makeGuardAddr();
                relSt->value = std::move(doneVal);
                relSt->sizeBytes = 8u;
                auto relS = std::make_unique<HIRExprStmt>();
                relS->expr = std::move(relSt);
                innerIf->thenStmts.push_back(std::move(relS));

                auto spinCond = std::make_unique<HIRBinaryExpr>();
                spinCond->type = TypeKind::Bool;
                spinCond->richType = Type::fromTypeKind(TypeKind::Bool);
                spinCond->op = BinaryOp::Ne;
                spinCond->lhs = makeGuardByteLoad();
                auto oneByte = std::make_unique<HIRIntConst>();
                oneByte->type = TypeKind::Int32;
                oneByte->richType.base = BaseTypeKind::UInt8;
                oneByte->value = 1;
                spinCond->rhs = std::move(oneByte);
                auto spinLoop = std::make_unique<HIRWhileStmt>();
                spinLoop->condition = std::move(spinCond);
                innerIf->elseStmts.push_back(std::move(spinLoop));
            } else {
                auto rel = std::make_unique<HIRCallExpr>();
                rel->type = TypeKind::Void;
                rel->richType = Type::fromTypeKind(TypeKind::Void);
                rel->calleeSymbol = "__cxa_guard_release";
                rel->args.push_back(makeGuardAddr());
                rel->callArgABIs.push_back(SysVParamABI { });
                auto relS = std::make_unique<HIRExprStmt>();
                relS->expr = std::move(rel);
                innerIf->thenStmts.push_back(std::move(relS));
            }

            outerIf->thenStmts.push_back(std::move(innerIf));
            block->stmts.push_back(std::move(outerIf));
            return block;
        }

        auto node = std::make_unique<HIRVarDeclStmt>();
        node->type = varDecl->type;
        node->richType = varDecl->richType;
        const uint32_t slotIdx = declareLocal(varDecl->name, varDecl->richType);
        node->localIndex = slotIdx;
        if (!varDecl->asmRegister.empty()) {
            asmRegBindings_[varDecl->name] = varDecl->asmRegister;
        }

        auto trackDestructor = [&]() {
            if (!varDecl->richType.isPointer() && !varDecl->richType.isReference
                && varDecl->richType.base == BaseTypeKind::Struct && !dtorScopes_.empty()) {
                const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                if (sd != nullptr && sd->hasDestructor) {
                    dtorScopes_.back().push_back(ScopeDtorEntry {
                        slotIdx,
                        sd->qualifiedName,
                        varDecl->richType.arrayLength });
                }
            }
        };

        if (varDecl->initializer != nullptr) {
            // [ISO/IEC 14882:2024 §7.5.5] Only initialize closure captures directly when the variable has the lambda's own closure type.
            if (const auto* lamInit = dynamic_cast<const LambdaExpr*>(varDecl->initializer);
                lamInit != nullptr && varDecl->resolvedDecl == nullptr
                && varDecl->richType.structName == lamInit->synthesizedStructName) {
                auto block = std::make_unique<HIRBlockStmt>();
                block->stmts.push_back(std::move(node));
                emitLambdaCaptures(lamInit, slotIdx, block->stmts);
                trackDestructor();
                return block;
            }
            const bool isGuaranteedCopyElision = varDecl->resolvedDecl != nullptr
                && varDecl->resolvedDecl->isConstructor
                && varDecl->resolvedDecl->params.size() == 1u
                && varDecl->initializer != nullptr
                && !varDecl->initializer->isLValue
                && !varDecl->initializer->richType.isReference
                && varDecl->initializer->richType.base == BaseTypeKind::Struct
                && varDecl->initializer->richType.structName == varDecl->richType.structName;
            if (varDecl->resolvedDecl != nullptr && !isGuaranteedCopyElision) {
                const FunctionDecl* ctorDecl = varDecl->resolvedDecl;
                auto block = std::make_unique<HIRBlockStmt>();
                block->stmts.push_back(std::move(node));
                auto ccall = std::make_unique<HIRCallExpr>();
                ccall->type = TypeKind::Void;
                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                ccall->calleeSymbol = abi_.mangleItaniumSymbol(*ctorDecl);
                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                selfAddr->type = TypeKind::Int64;
                selfAddr->richType.base = BaseTypeKind::UInt64;
                selfAddr->localIndex = slotIdx;
                ccall->args.push_back(std::move(selfAddr));
                ccall->callArgABIs.push_back(SysVParamABI { });
                appendCallArgWithABI(*ccall, varDecl->initializer, ctorDecl, 0u);
                for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                    appendCallArgWithABI(*ccall, varDecl->initValues[i], ctorDecl, i + 1u);
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(ccall);
                block->stmts.push_back(std::move(es));
                trackDestructor();
                return block;
            }
            if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                && !varDecl->richType.isReference && !varDecl->richType.isArray()) {
                auto block = std::make_unique<HIRBlockStmt>();
                block->stmts.push_back(std::move(node));
                auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                dstAddr->type = TypeKind::Int64;
                dstAddr->richType.base = BaseTypeKind::UInt64;
                dstAddr->localIndex = slotIdx;
                if (!varDecl->initializer->isLValue && !varDecl->initializer->richType.isReference
                    && dynamic_cast<const CallExpr*>(varDecl->initializer) != nullptr) {
                    // [ISO/IEC 14882:2024 §11.9.3] Construct prvalue directly into local slot.
                    directStructDest_ = std::move(dstAddr);
                    directStructConsumed_ = false;
                    auto initExpr = lowerExpr(varDecl->initializer);
                    directStructDest_.reset();
                    if (directStructConsumed_) {
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(initExpr);
                        block->stmts.push_back(std::move(es));
                        trackDestructor();
                        return block;
                    }
                    dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType.base = BaseTypeKind::UInt64;
                    dstAddr->localIndex = slotIdx;
                    emitCopyBytes(
                        std::move(dstAddr),
                        std::move(initExpr),
                        sizeOfType(varDecl->richType),
                        block->stmts);
                    trackDestructor();
                    return block;
                }
                const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                if (sd != nullptr && abi_.isNonTrivialForCalls(sd, &tu_)) {
                    const bool preferMove = !varDecl->initializer->isLValue
                        || varDecl->initializer->richType.isRvalueRef;
                    emitStructCopyOrMove(sd, std::move(dstAddr), lowerStructAddr(varDecl->initializer), preferMove, block->stmts);
                } else {
                    emitCopyBytes(
                        std::move(dstAddr),
                        lowerStructAddr(varDecl->initializer),
                        sizeOfType(varDecl->richType),
                        block->stmts);
                }
                trackDestructor();
                return block;
            }
            if (varDecl->richType.isArray() && !varDecl->richType.isReference
                && varDecl->richType.pointerDepth == 0) {
                if (const auto* strLit = dynamic_cast<const StringLiteralExpr*>(varDecl->initializer);
                    strLit != nullptr) {
                    // [ISO/IEC 14882:2024 §9.4.3] Copy string literal bytes into local character array storage and zero-pad remainder.
                    auto block = std::make_unique<HIRBlockStmt>();
                    block->stmts.push_back(std::move(node));
                    const uint64_t totalSz = sizeOfType(varDecl->richType);
                    const uint64_t copyLen = std::min<uint64_t>(
                        totalSz, static_cast<uint64_t>(strLit->value.size()) + 1u);
                    auto makeLocalAddr = [&]() {
                        auto a = std::make_unique<HIRAddrOfLocalExpr>();
                        a->type = TypeKind::Int64;
                        a->richType.base = BaseTypeKind::UInt64;
                        a->localIndex = slotIdx;
                        return a;
                    };
                    if (totalSz > copyLen) {
                        emitZeroBytes(makeLocalAddr(), totalSz, block->stmts);
                    }
                    emitCopyBytes(makeLocalAddr(), lowerExpr(strLit), copyLen, block->stmts);
                    return block;
                }
            }
            node->initializer = (varDecl->richType.isReference
                                    && dynamic_cast<const CallExpr*>(varDecl->initializer) == nullptr)
                ? adjustStructPtrConversion(
                      lowerLValueAddr(varDecl->initializer),
                      varDecl->initializer->richType,
                      varDecl->richType,
                      false)
                : wrapImplicitCast(lowerExpr(varDecl->initializer), varDecl->richType);
            trackDestructor();
            return node;
        }
        if (varDecl->initValues.empty()) {
            if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                && !varDecl->richType.isReference && varDecl->richType.isArray()) {
                const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                const auto ctorItExact = symbols_.find(varDecl->richType.structName + "::__ctor#0");
                if (ctorItExact != symbols_.end() && sd != nullptr) {
                    auto block = std::make_unique<HIRBlockStmt>();
                    block->stmts.push_back(std::move(node));
                    const uint64_t elemSz = sd->sizeBytes == 0 ? 1u : sd->sizeBytes;
                    for (uint64_t idx = 0; idx < varDecl->richType.arrayLength; ++idx) {
                        auto call = std::make_unique<HIRCallExpr>();
                        call->type = TypeKind::Void;
                        call->richType = Type::fromTypeKind(TypeKind::Void);
                        call->calleeSymbol = ctorItExact->second;
                        call->args.push_back(makeElemPtr(slotIdx, idx * elemSz));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(call);
                        block->stmts.push_back(std::move(es));
                    }
                    trackDestructor();
                    return block;
                }
            }
            if (varDecl->richType.isArray() && !varDecl->richType.isReference && varDecl->hasBraceInit) {
                auto block = std::make_unique<HIRBlockStmt>();
                block->stmts.push_back(std::move(node));
                auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                zeroBase->type = TypeKind::Int64;
                zeroBase->richType.base = BaseTypeKind::UInt64;
                zeroBase->localIndex = slotIdx;
                emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
                trackDestructor();
                return block;
            }
            if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                && !varDecl->richType.isReference && !varDecl->richType.isArray()) {
                const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                const auto ctorItExact = symbols_.find(varDecl->richType.structName + "::__ctor#0");
                if (ctorItExact != symbols_.end()) {
                    auto block = std::make_unique<HIRBlockStmt>();
                    block->stmts.push_back(std::move(node));
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = TypeKind::Void;
                    call->richType = Type::fromTypeKind(TypeKind::Void);
                    call->calleeSymbol = ctorItExact->second;
                    auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    selfAddr->type = TypeKind::Int64;
                    selfAddr->richType.base = BaseTypeKind::UInt64;
                    selfAddr->localIndex = slotIdx;
                    call->args.push_back(std::move(selfAddr));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(call);
                    block->stmts.push_back(std::move(es));
                    trackDestructor();
                    return block;
                }
                const bool hasNsdmi = structHasAnyNsdmi(sd);
                if (varDecl->hasBraceInit || hasNsdmi || (sd != nullptr && sd->isPolymorphic)) {
                    auto block = std::make_unique<HIRBlockStmt>();
                    block->stmts.push_back(std::move(node));
                    if (varDecl->hasBraceInit) {
                        // [ISO/IEC 14882:2024 §9.4.1] Value-initialize aggregate storage to zero.
                        auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                        zeroBase->type = TypeKind::Int64;
                        zeroBase->richType.base = BaseTypeKind::UInt64;
                        zeroBase->localIndex = slotIdx;
                        emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
                    }
                    if (sd != nullptr) {
                        emitStructDefaultMemberInits(sd, slotIdx, 0u, { }, varDecl->hasBraceInit, block->stmts);
                    }
                    if (sd != nullptr && sd->isPolymorphic) {
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = slotIdx;

                        auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                        ztvAddr->type = TypeKind::Int64;
                        ztvAddr->richType.base = BaseTypeKind::UInt64;
                        ztvAddr->symbolName = abi_.mangleVtableSymbol(sd->qualifiedName);

                        auto off = std::make_unique<HIRIntConst>();
                        off->type = TypeKind::Int64;
                        off->richType.base = BaseTypeKind::UInt64;
                        off->value = 16;

                        auto vptrVal = std::make_unique<HIRBinaryExpr>();
                        vptrVal->type = TypeKind::Int64;
                        vptrVal->richType.base = BaseTypeKind::UInt64;
                        vptrVal->op = BinaryOp::Add;
                        vptrVal->lhs = std::move(ztvAddr);
                        vptrVal->rhs = std::move(off);

                        auto store = std::make_unique<HIRStoreMemExpr>();
                        store->type = TypeKind::Int64;
                        store->richType.base = BaseTypeKind::UInt64;
                        store->address = std::move(selfAddr);
                        store->value = std::move(vptrVal);
                        store->sizeBytes = 8;

                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(store);
                        block->stmts.push_back(std::move(es));
                    }
                    trackDestructor();
                    return block;
                }
            }
            if (varDecl->hasBraceInit && !varDecl->richType.isArray() && !varDecl->richType.isReference
                && (varDecl->richType.isPointer() || varDecl->richType.base != BaseTypeKind::Struct)) {
                if (varDecl->richType.base == BaseTypeKind::Bool && !varDecl->richType.isPointer()) {
                    auto b = std::make_unique<HIRBoolConst>();
                    b->type = TypeKind::Bool;
                    b->richType = varDecl->richType;
                    b->value = false;
                    node->initializer = std::move(b);
                } else if (varDecl->richType.isFloatingPoint()) {
                    auto f = std::make_unique<HIRFloatConst>();
                    f->type = varDecl->richType.toTypeKind();
                    f->richType = varDecl->richType;
                    f->value = 0.0;
                    f->isFloat32 = (varDecl->richType.base == BaseTypeKind::Float32);
                    node->initializer = std::move(f);
                } else {
                    auto z = std::make_unique<HIRIntConst>();
                    z->type = varDecl->richType.toTypeKind();
                    z->richType = varDecl->richType;
                    z->value = 0;
                    node->initializer = std::move(z);
                }
            }
            trackDestructor();
            return node;
        }

        if (!varDecl->richType.isArray() && !varDecl->richType.isReference
            && (varDecl->richType.isPointer() || varDecl->richType.base != BaseTypeKind::Struct)
            && varDecl->initValues.size() == 1u && varDecl->initValues[0] != nullptr) {
            // [ISO/IEC 14882:2024 §9.4.5] Lower single-element scalar brace-initialization.
            node->initializer = wrapImplicitCast(lowerExpr(varDecl->initValues[0]), varDecl->richType);
            trackDestructor();
            return node;
        }

        auto block = std::make_unique<HIRBlockStmt>();
        block->stmts.push_back(std::move(node));

        if (varDecl->richType.isArray()) {
            Type elemT = varDecl->richType;
            elemT.arrayLength = 0;
            elemT.canonicalType = QualType { };
            const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
            if (elemSz == 1u && varDecl->initValues.size() == 1u) {
                if (const auto* strLit = dynamic_cast<const StringLiteralExpr*>(varDecl->initValues[0]);
                    strLit != nullptr) {
                    // [ISO/IEC 14882:2024 §9.4.3] Copy string literal bytes into brace-initialized local character array.
                    const uint64_t totalSz = sizeOfType(varDecl->richType);
                    const uint64_t copyLen = std::min<uint64_t>(
                        totalSz, static_cast<uint64_t>(strLit->value.size()) + 1u);
                    auto makeLocalAddr = [&]() {
                        auto a = std::make_unique<HIRAddrOfLocalExpr>();
                        a->type = TypeKind::Int64;
                        a->richType.base = BaseTypeKind::UInt64;
                        a->localIndex = slotIdx;
                        return a;
                    };
                    if (totalSz > copyLen) {
                        emitZeroBytes(makeLocalAddr(), totalSz, block->stmts);
                    }
                    emitCopyBytes(makeLocalAddr(), lowerExpr(strLit), copyLen, block->stmts);
                    return block;
                }
            }
            if (varDecl->initValues.size() < varDecl->richType.arrayLength) {
                auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                zeroBase->type = TypeKind::Int64;
                zeroBase->richType.base = BaseTypeKind::UInt64;
                zeroBase->localIndex = slotIdx;
                emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
            }
            auto makeElemDst = [&](size_t idx) -> std::unique_ptr<HIRExpr> {
                auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                baseAddr->type = TypeKind::Int64;
                baseAddr->richType.base = BaseTypeKind::UInt64;
                baseAddr->localIndex = slotIdx;
                if (idx == 0) {
                    return baseAddr;
                }
                auto off = std::make_unique<HIRIntConst>();
                off->type = TypeKind::Int64;
                off->richType.base = BaseTypeKind::UInt64;
                off->value = static_cast<int64_t>(idx * elemSz);
                auto add = std::make_unique<HIRBinaryExpr>();
                add->type = TypeKind::Int64;
                add->richType.base = BaseTypeKind::UInt64;
                add->op = BinaryOp::Add;
                add->lhs = std::move(baseAddr);
                add->rhs = std::move(off);
                return add;
            };
            for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                    // [ISO/IEC 14882:2024 §9.4.2] Construct or copy struct array elements into their element slots.
                    if (varDecl->initValues[i] != nullptr && !varDecl->initValues[i]->isLValue
                        && !varDecl->initValues[i]->richType.isReference
                        && dynamic_cast<const CallExpr*>(varDecl->initValues[i]) != nullptr) {
                        directStructDest_ = makeElemDst(i);
                        directStructConsumed_ = false;
                        auto initExpr = lowerExpr(varDecl->initValues[i]);
                        directStructDest_.reset();
                        if (directStructConsumed_) {
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(initExpr);
                            block->stmts.push_back(std::move(es));
                        } else {
                            const StructDecl* eSd = findStructDecl(tu_, elemT.structName);
                            if (eSd != nullptr && abi_.isNonTrivialForCalls(eSd, &tu_)) {
                                emitStructCopyOrMove(eSd, makeElemDst(i), std::move(initExpr), true, block->stmts);
                            } else {
                                emitCopyBytes(makeElemDst(i), std::move(initExpr), elemSz, block->stmts);
                            }
                        }
                    } else {
                        const StructDecl* eSd = findStructDecl(tu_, elemT.structName);
                        if (eSd != nullptr && abi_.isNonTrivialForCalls(eSd, &tu_)) {
                            const bool preferMove = varDecl->initValues[i] != nullptr
                                && (!varDecl->initValues[i]->isLValue || varDecl->initValues[i]->richType.isRvalueRef);
                            emitStructCopyOrMove(eSd, makeElemDst(i), lowerStructAddr(varDecl->initValues[i]), preferMove, block->stmts);
                        } else {
                            emitCopyBytes(makeElemDst(i), lowerStructAddr(varDecl->initValues[i]), elemSz, block->stmts);
                        }
                    }
                    continue;
                }
                auto store = std::make_unique<HIRStoreMemExpr>();
                store->type = elemT.toTypeKind();
                store->richType = elemT;
                store->address = makeElemDst(i);
                store->value = wrapImplicitCast(lowerExpr(varDecl->initValues[i]), elemT);
                store->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(store);
                block->stmts.push_back(std::move(es));
            }
            trackDestructor();
            return block;
        }

        if (varDecl->richType.base == BaseTypeKind::Struct) {
            const std::string argSuffix = "#" + std::to_string(varDecl->initValues.size());
            const std::string shortName = varDecl->richType.structName.substr(
                varDecl->richType.structName.rfind("::") == std::string::npos
                    ? 0
                    : varDecl->richType.structName.rfind("::") + 2);
            const std::string candidates[4] = {
                varDecl->richType.structName + "::__ctor" + argSuffix,
                varDecl->richType.structName + "::__ctor",
                varDecl->richType.structName + "::" + shortName + argSuffix,
                varDecl->richType.structName + "::" + shortName
            };
            std::string matchedKey;
            std::string matchedSym;
            for (const std::string& cand : candidates) {
                const auto it = symbols_.find(cand);
                if (it != symbols_.end()) {
                    matchedKey = cand;
                    matchedSym = it->second;
                    break;
                }
            }
            const bool isGuaranteedCopyElision = varDecl->resolvedDecl != nullptr
                && varDecl->resolvedDecl->isConstructor
                && varDecl->resolvedDecl->params.size() == 1u
                && varDecl->initializer != nullptr
                && !varDecl->initializer->isLValue
                && !varDecl->initializer->richType.isReference
                && varDecl->initializer->richType.base == BaseTypeKind::Struct
                && varDecl->initializer->richType.structName == varDecl->richType.structName;
            if (varDecl->resolvedDecl != nullptr && !isGuaranteedCopyElision) {
                const FunctionDecl* ctorDecl = varDecl->resolvedDecl;
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Void;
                call->richType = Type::fromTypeKind(TypeKind::Void);
                call->calleeSymbol = abi_.mangleItaniumSymbol(*ctorDecl);
                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                selfAddr->type = TypeKind::Int64;
                selfAddr->richType.base = BaseTypeKind::UInt64;
                selfAddr->localIndex = slotIdx;
                call->args.push_back(std::move(selfAddr));
                call->callArgABIs.push_back(SysVParamABI { });
                for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                    appendCallArgWithABI(*call, varDecl->initValues[i], ctorDecl, i);
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(call);
                block->stmts.push_back(std::move(es));
                trackDestructor();
                return block;
            }
            if (!matchedSym.empty()) {
                const FunctionDecl* ctorDecl = findFunctionDecl(tu_, matchedKey);
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Void;
                call->richType = Type::fromTypeKind(TypeKind::Void);
                call->calleeSymbol = matchedSym;
                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                selfAddr->type = TypeKind::Int64;
                selfAddr->richType.base = BaseTypeKind::UInt64;
                selfAddr->localIndex = slotIdx;
                call->args.push_back(std::move(selfAddr));
                call->callArgABIs.push_back(SysVParamABI { });
                for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                    appendCallArgWithABI(*call, varDecl->initValues[i], ctorDecl, i);
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(call);
                block->stmts.push_back(std::move(es));
                trackDestructor();
                return block;
            }

            if (const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName); sd != nullptr) {
                auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                zeroBase->type = TypeKind::Int64;
                zeroBase->richType.base = BaseTypeKind::UInt64;
                zeroBase->localIndex = slotIdx;
                emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
                std::unordered_set<size_t> initializedFields;
                size_t fieldCursor = 0;
                for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                    size_t fi = fieldCursor;
                    if (i < varDecl->initDesignators.size() && !varDecl->initDesignators[i].empty()) {
                        bool matched = false;
                        for (size_t k = 0; k < sd->fields.size(); ++k) {
                            if (sd->fields[k].name == varDecl->initDesignators[i]) {
                                fi = k;
                                fieldCursor = k + 1u;
                                matched = true;
                                break;
                            }
                        }
                        if (!matched) {
                            continue;
                        }
                    } else if (fi >= sd->fields.size()) {
                        break;
                    } else {
                        ++fieldCursor;
                    }
                    initializedFields.insert(fi);
                    auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    baseAddr->type = TypeKind::Int64;
                    baseAddr->richType.base = BaseTypeKind::UInt64;
                    baseAddr->localIndex = slotIdx;
                    std::unique_ptr<HIRExpr> dst = std::move(baseAddr);
                    if (sd->fields[fi].offsetBytes > 0) {
                        auto off = std::make_unique<HIRIntConst>();
                        off->type = TypeKind::Int64;
                        off->richType.base = BaseTypeKind::UInt64;
                        off->value = static_cast<int64_t>(sd->fields[fi].offsetBytes);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType.base = BaseTypeKind::UInt64;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(dst);
                        add->rhs = std::move(off);
                        dst = std::move(add);
                    }
                    if (sd->fields[fi].isBitfield) {
                        auto bfExpr = emitStoreBitfield(
                            std::move(dst),
                            std::max<uint64_t>(1u, sizeOfType(sd->fields[fi].type)),
                            sd->fields[fi].bitOffset,
                            sd->fields[fi].bitfieldWidthBits,
                            sd->fields[fi].type,
                            lowerExpr(varDecl->initValues[i]));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(bfExpr);
                        block->stmts.push_back(std::move(es));
                        continue;
                    }
                    if (sd->fields[fi].type.isArray()) {
                        Type elemT = sd->fields[fi].type;
                        elemT.arrayLength = 0;
                        const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
                        if (const auto* subIl = dynamic_cast<const InitListExpr*>(varDecl->initValues[i])) {
                            for (size_t ai = 0; ai < subIl->elements.size() && ai < sd->fields[fi].type.arrayLength; ++ai) {
                                if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                    emitCopyBytes(
                                        makeElemPtr(slotIdx, sd->fields[fi].offsetBytes + ai * elemSz),
                                        lowerStructAddr(subIl->elements[ai]),
                                        elemSz,
                                        block->stmts);
                                    continue;
                                }
                                auto st = std::make_unique<HIRStoreMemExpr>();
                                st->type = elemT.toTypeKind();
                                st->richType = elemT;
                                st->address = makeElemPtr(slotIdx, sd->fields[fi].offsetBytes + ai * elemSz);
                                st->value = wrapImplicitCast(lowerExpr(subIl->elements[ai]), elemT);
                                st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemSz)));
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(st);
                                block->stmts.push_back(std::move(es));
                            }
                        } else {
                            // [ISO/IEC 14882:2024 §9.4.2] Consume brace-elided array elements for aggregate initialization.
                            size_t consumed = 0;
                            for (size_t ai = 0; ai < sd->fields[fi].type.arrayLength && (i + ai) < varDecl->initValues.size(); ++ai) {
                                if (ai > 0 && (i + ai) < varDecl->initDesignators.size()
                                    && !varDecl->initDesignators[i + ai].empty()) {
                                    break;
                                }
                                if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                    emitCopyBytes(
                                        makeElemPtr(slotIdx, sd->fields[fi].offsetBytes + ai * elemSz),
                                        lowerStructAddr(varDecl->initValues[i + ai]),
                                        elemSz,
                                        block->stmts);
                                } else {
                                    auto st = std::make_unique<HIRStoreMemExpr>();
                                    st->type = elemT.toTypeKind();
                                    st->richType = elemT;
                                    st->address = makeElemPtr(slotIdx, sd->fields[fi].offsetBytes + ai * elemSz);
                                    st->value = wrapImplicitCast(lowerExpr(varDecl->initValues[i + ai]), elemT);
                                    st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemSz)));
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(st);
                                    block->stmts.push_back(std::move(es));
                                }
                                ++consumed;
                            }
                            if (consumed > 1u) {
                                i += consumed - 1u;
                            }
                        }
                        continue;
                    }
                    if (sd->fields[fi].type.base == BaseTypeKind::Struct
                        && !sd->fields[fi].type.isPointer() && !sd->fields[fi].type.isReference
                        && findStructDecl(tu_, sd->fields[fi].type.structName) != nullptr) {
                        const StructDecl* fSd = findStructDecl(tu_, sd->fields[fi].type.structName);
                        auto makeFieldDst = [&]() {
                            auto base = std::make_unique<HIRAddrOfLocalExpr>();
                            base->type = TypeKind::Int64;
                            base->richType.base = BaseTypeKind::UInt64;
                            base->localIndex = slotIdx;
                            return adjustPtrStatic(std::move(base), static_cast<int64_t>(sd->fields[fi].offsetBytes), false);
                        };
                        if (varDecl->initValues[i] != nullptr
                            && varDecl->initValues[i]->richType.base == BaseTypeKind::Struct
                            && !varDecl->initValues[i]->richType.isPointer()) {
                            if (!varDecl->initValues[i]->isLValue && !varDecl->initValues[i]->richType.isReference
                                && dynamic_cast<const CallExpr*>(varDecl->initValues[i]) != nullptr) {
                                // [ISO/IEC 14882:2024 §11.9.3] Construct prvalue directly into aggregate field storage.
                                std::unique_ptr<HIRExpr> savedDest = std::move(directStructDest_);
                                const bool savedConsumed = directStructConsumed_;
                                directStructDest_ = makeFieldDst();
                                directStructConsumed_ = false;
                                auto lowered = lowerExpr(varDecl->initValues[i]);
                                const bool consumed = directStructConsumed_;
                                directStructDest_ = std::move(savedDest);
                                directStructConsumed_ = savedConsumed;
                                if (consumed) {
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(lowered);
                                    block->stmts.push_back(std::move(es));
                                } else if (abi_.isNonTrivialForCalls(fSd, &tu_)) {
                                    emitStructCopyOrMove(fSd, makeFieldDst(), std::move(lowered), true, block->stmts);
                                } else {
                                    emitCopyBytes(makeFieldDst(), std::move(lowered), sizeOfType(sd->fields[fi].type), block->stmts);
                                }
                            } else if (abi_.isNonTrivialForCalls(fSd, &tu_)) {
                                const bool preferMove = !varDecl->initValues[i]->isLValue
                                    || varDecl->initValues[i]->richType.isRvalueRef;
                                emitStructCopyOrMove(
                                    fSd,
                                    makeFieldDst(),
                                    lowerStructAddr(varDecl->initValues[i]),
                                    preferMove,
                                    block->stmts);
                            } else {
                                emitCopyBytes(
                                    makeFieldDst(),
                                    lowerStructAddr(varDecl->initValues[i]),
                                    sizeOfType(sd->fields[fi].type),
                                    block->stmts);
                            }
                            continue;
                        }
                        if (dynamic_cast<const InitListExpr*>(varDecl->initValues[i]) != nullptr) {
                            // [ISO/IEC 14882:2024 §9.4.2] Defer empty or uncoerced braced-init-list to member default ctor.
                            initializedFields.erase(fi);
                            continue;
                        }
                    }
                    auto store = std::make_unique<HIRStoreMemExpr>();
                    store->type = sd->fields[fi].type.toTypeKind();
                    store->richType = sd->fields[fi].type;
                    store->address = std::move(dst);
                    if (sd->fields[fi].type.isReference && dynamic_cast<const CallExpr*>(varDecl->initValues[i]) == nullptr) {
                        // [ISO/IEC 14882:2024 §9.4.2] Reference aggregate field binds to the lvalue address.
                        store->value = adjustStructPtrConversion(
                            lowerLValueAddr(varDecl->initValues[i]),
                            varDecl->initValues[i]->richType,
                            sd->fields[fi].type,
                            false);
                    } else {
                        store->value = lowerExpr(varDecl->initValues[i]);
                    }
                    store->sizeBytes = static_cast<uint8_t>(sd->fields[fi].type.scalarSizeBytes());
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(store);
                    block->stmts.push_back(std::move(es));
                }
                emitStructDefaultMemberInits(sd, slotIdx, 0u, initializedFields, true, block->stmts);
            }
        }
        if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
            && !varDecl->richType.isReference && !dtorScopes_.empty()) {
            const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
            if (sd != nullptr && sd->hasDestructor) {
                dtorScopes_.back().push_back(ScopeDtorEntry {
                    slotIdx,
                    sd->qualifiedName,
                    varDecl->richType.arrayLength });
            }
        }
        return block;
    }
    if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
        const bool needScopeCleanup = hasActiveDtors() || (currentDtorStruct_ != nullptr);
        if (hasSretLocal_ && ret->value != nullptr) {
            auto block = std::make_unique<HIRBlockStmt>();
            auto makeSretPtr = [&]() {
                auto p = std::make_unique<HIRLocalRef>();
                p->type = TypeKind::Int64;
                p->richType.base = BaseTypeKind::UInt64;
                p->localIndex = sretLocalSlot_;
                return p;
            };
            bool emittedSret = false;
            if (!ret->value->isLValue && !ret->value->richType.isReference
                && dynamic_cast<const CallExpr*>(ret->value) != nullptr) {
                // [ISO/IEC 14882:2024 §11.9.3] Guaranteed copy elision constructs prvalue into sret slot.
                directStructDest_ = makeSretPtr();
                directStructConsumed_ = false;
                auto retExpr = lowerExpr(ret->value);
                directStructDest_.reset();
                if (directStructConsumed_) {
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(retExpr);
                    block->stmts.push_back(std::move(es));
                    emittedSret = true;
                } else {
                    const StructDecl* retSd = findStructDecl(tu_, func_.returnRichType.structName);
                    if (retSd != nullptr && abi_.isNonTrivialForCalls(retSd, &tu_)) {
                        emitStructCopyOrMove(retSd, makeSretPtr(), std::move(retExpr), true, block->stmts);
                    } else {
                        emitCopyBytes(
                            makeSretPtr(),
                            std::move(retExpr),
                            sizeOfType(func_.returnRichType),
                            block->stmts);
                    }
                    emittedSret = true;
                }
            } else {
                const StructDecl* retSd = findStructDecl(tu_, func_.returnRichType.structName);
                if (retSd != nullptr && abi_.isNonTrivialForCalls(retSd, &tu_)) {
                    // [ISO/IEC 14882:2024 §11.9.5.3] Only automatic non-const non-lvalue-ref local objects are implicitly move-eligible.
                    bool isMoveEligibleLocal = false;
                    if (const auto* ref = dynamic_cast<const DeclRefExpr*>(ret->value)) {
                        uint32_t locIdx = 0;
                        if (findLocal(ref->name, locIdx) && !staticLocalSymbols_.contains(ref->name)) {
                            const Type& slotT = (locIdx < func_.localRichTypes.size())
                                ? func_.localRichTypes[locIdx]
                                : ref->richType;
                            const bool isLvalRef = (ref->richType.isReference && !ref->richType.isRvalueRef)
                                || (slotT.isReference && !slotT.isRvalueRef);
                            const bool isConstObj = ref->richType.isConst || ref->richType.isPointeeConst
                                || slotT.isConst || slotT.isPointeeConst;
                            isMoveEligibleLocal = !isLvalRef && !isConstObj;
                        }
                    }
                    const bool preferMove = isMoveEligibleLocal || !ret->value->isLValue || ret->value->richType.isRvalueRef;
                    emitStructCopyOrMove(retSd, makeSretPtr(), lowerStructAddr(ret->value), preferMove, block->stmts);
                    emittedSret = true;
                }
            }
            if (!emittedSret) {
                emitCopyBytes(
                    makeSretPtr(),
                    lowerStructAddr(ret->value),
                    sizeOfType(func_.returnRichType),
                    block->stmts);
            }
            emitDestroyScopesDownTo(0u, block->stmts);
            if (currentDtorStruct_ != nullptr) {
                emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
            }
            auto retSret = std::make_unique<HIRLocalRef>();
            retSret->type = TypeKind::Int64;
            retSret->richType.base = BaseTypeKind::UInt64;
            retSret->localIndex = sretLocalSlot_;
            auto node = std::make_unique<HIRReturnStmt>();
            node->value = std::move(retSret);
            block->stmts.push_back(std::move(node));
            return block;
        }
        if (func_.returnABI.isAggregate && !func_.returnABI.isMemory && ret->value != nullptr) {
            if (!needScopeCleanup) {
                auto node = std::make_unique<HIRReturnStmt>();
                node->value = lowerStructAddr(ret->value);
                return node;
            }
            auto block = std::make_unique<HIRBlockStmt>();
            const uint32_t tmpSlot = declareLocal("__ret_agg_" + std::to_string(func_.localTypes.size()), func_.returnRichType);
            auto td = std::make_unique<HIRVarDeclStmt>();
            td->localIndex = tmpSlot;
            td->type = TypeKind::Int64;
            td->richType = func_.returnRichType;
            block->stmts.push_back(std::move(td));
            auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
            dstAddr->type = TypeKind::Int64;
            dstAddr->richType.base = BaseTypeKind::UInt64;
            dstAddr->localIndex = tmpSlot;
            emitCopyBytes(std::move(dstAddr), lowerStructAddr(ret->value), func_.returnABI.sizeBytes, block->stmts);
            emitDestroyScopesDownTo(0u, block->stmts);
            if (currentDtorStruct_ != nullptr) {
                emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
            }
            auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
            outAddr->type = TypeKind::Int64;
            outAddr->richType.base = BaseTypeKind::UInt64;
            outAddr->localIndex = tmpSlot;
            auto node = std::make_unique<HIRReturnStmt>();
            node->value = std::move(outAddr);
            block->stmts.push_back(std::move(node));
            return block;
        }
        if (func_.returnRichType.base == BaseTypeKind::Void && !func_.returnRichType.isPointer()
            && ret->value != nullptr) {
            // [ISO/IEC 14882:2024 §8.7.4/2] Lower void return expression as statement before empty return.
            auto block = std::make_unique<HIRBlockStmt>();
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = lowerExpr(ret->value);
            block->stmts.push_back(std::move(es));
            if (needScopeCleanup) {
                emitDestroyScopesDownTo(0u, block->stmts);
                if (currentDtorStruct_ != nullptr) {
                    emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
                }
            }
            block->stmts.push_back(std::make_unique<HIRReturnStmt>());
            return block;
        }
        if (!needScopeCleanup) {
            auto node = std::make_unique<HIRReturnStmt>();
            if (ret->value != nullptr) {
                if (func_.returnRichType.isReference && dynamic_cast<const CallExpr*>(ret->value) == nullptr) {
                    auto addr = lowerLValueAddr(ret->value);
                    if (addr == nullptr) {
                        addr = lowerExpr(ret->value);
                    }
                    node->value = adjustStructPtrConversion(std::move(addr), ret->value->richType, func_.returnRichType, false);
                } else {
                    node->value = wrapImplicitCast(lowerExpr(ret->value), func_.returnRichType);
                }
            }
            return node;
        }
        auto block = std::make_unique<HIRBlockStmt>();
        std::unique_ptr<HIRExpr> retExpr;
        if (ret->value != nullptr) {
            const uint32_t tmpSlot = declareLocal("__ret_tmp_" + std::to_string(func_.localTypes.size()), func_.returnRichType);
            auto td = std::make_unique<HIRVarDeclStmt>();
            td->localIndex = tmpSlot;
            td->type = func_.returnType;
            td->richType = func_.returnRichType;
            if (func_.returnRichType.isReference && dynamic_cast<const CallExpr*>(ret->value) == nullptr) {
                auto addr = lowerLValueAddr(ret->value);
                if (addr == nullptr) {
                    addr = lowerExpr(ret->value);
                }
                td->initializer = adjustStructPtrConversion(std::move(addr), ret->value->richType, func_.returnRichType, false);
            } else {
                td->initializer = wrapImplicitCast(lowerExpr(ret->value), func_.returnRichType);
            }
            block->stmts.push_back(std::move(td));
            auto lr = std::make_unique<HIRLocalRef>();
            lr->type = func_.returnType;
            lr->richType = func_.returnRichType;
            lr->localIndex = tmpSlot;
            retExpr = std::move(lr);
        }
        emitDestroyScopesDownTo(0u, block->stmts);
        if (currentDtorStruct_ != nullptr) {
            emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
        }
        auto node = std::make_unique<HIRReturnStmt>();
        node->value = std::move(retExpr);
        block->stmts.push_back(std::move(node));
        return block;
    }
    if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt)) {
        const Stmt* rt = isConstevalFunc_
            ? (ic->isNegated ? ic->runtimeBranch : ic->constevalBranch)
            : (ic->isNegated ? ic->constevalBranch : ic->runtimeBranch);
        if (rt == nullptr) {
            return std::make_unique<HIRBlockStmt>();
        }
        return lowerStmt(rt);
    }
    if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
        if (ts->catches.empty()) {
            return lowerStmt(ts->tryBody);
        }
        auto tryNode = std::make_unique<HIRTryStmt>();
        lowerBranchInto(ts->tryBody, tryNode->tryBody);
        for (const CatchClause& cc : ts->catches) {
            tryNode->handlers.push_back(lowerCatchClause(cc, false));
        }
        return tryNode;
    }
    if (const auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
        auto node = std::make_unique<HIRExprStmt>();
        node->expr = lowerExpr(exprStmt->expr);
        return node;
    }
    if (const auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
        if (ifStmt->isConstexpr && ifStmt->condition->hasConstValue) {
            auto block = std::make_unique<HIRBlockStmt>();
            scopes_.emplace_back();
            if (ifStmt->init != nullptr) {
                block->stmts.push_back(lowerStmt(ifStmt->init));
            }
            if (ifStmt->condition->constValue != 0) {
                lowerBranchInto(ifStmt->thenBranch, block->stmts);
            } else if (ifStmt->elseBranch != nullptr) {
                lowerBranchInto(ifStmt->elseBranch, block->stmts);
            }
            scopes_.pop_back();
            return block;
        }
        if (ifStmt->init != nullptr) {
            auto block = std::make_unique<HIRBlockStmt>();
            scopes_.emplace_back();
            block->stmts.push_back(lowerStmt(ifStmt->init));
            auto node = std::make_unique<HIRIfStmt>();
            node->condition = wrapImplicitCast(lowerExpr(ifStmt->condition), Type::fromTypeKind(TypeKind::Bool));
            lowerBranchInto(ifStmt->thenBranch, node->thenStmts);
            if (ifStmt->elseBranch != nullptr) {
                lowerBranchInto(ifStmt->elseBranch, node->elseStmts);
            }
            block->stmts.push_back(std::move(node));
            scopes_.pop_back();
            return block;
        }
        auto node = std::make_unique<HIRIfStmt>();
        node->condition = wrapImplicitCast(lowerExpr(ifStmt->condition), Type::fromTypeKind(TypeKind::Bool));
        lowerBranchInto(ifStmt->thenBranch, node->thenStmts);
        if (ifStmt->elseBranch != nullptr) {
            lowerBranchInto(ifStmt->elseBranch, node->elseStmts);
        }
        return node;
    }
    if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
        auto node = std::make_unique<HIRWhileStmt>();
        node->condition = wrapImplicitCast(lowerExpr(ws->condition), Type::fromTypeKind(TypeKind::Bool));
        loopScopeBase_.push_back(dtorScopes_.size());
        lowerBranchInto(ws->body, node->body);
        loopScopeBase_.pop_back();
        return node;
    }
    if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
        auto node = std::make_unique<HIRForStmt>();
        scopes_.emplace_back();
        dtorScopes_.emplace_back();
        if (fs->init != nullptr) {
            node->init = lowerStmt(fs->init);
        }
        if (fs->condition != nullptr) {
            node->condition = wrapImplicitCast(lowerExpr(fs->condition), Type::fromTypeKind(TypeKind::Bool));
        }
        if (fs->increment != nullptr) {
            node->increment = lowerExpr(fs->increment);
        }
        loopScopeBase_.push_back(dtorScopes_.size());
        lowerBranchInto(fs->body, node->body);
        loopScopeBase_.pop_back();
        if (dtorScopes_.back().empty()) {
            dtorScopes_.pop_back();
            scopes_.pop_back();
            return node;
        }
        auto outer = std::make_unique<HIRBlockStmt>();
        outer->stmts.push_back(std::move(node));
        popAndDestroyScope(outer->stmts);
        scopes_.pop_back();
        return outer;
    }
    if (dynamic_cast<const BreakStmt*>(stmt) != nullptr) {
        const size_t base = loopScopeBase_.empty() ? dtorScopes_.size() : loopScopeBase_.back();
        if (!hasActiveDtorsFrom(base)) {
            return std::make_unique<HIRBreakStmt>();
        }
        auto block = std::make_unique<HIRBlockStmt>();
        emitDestroyScopesDownTo(base, block->stmts);
        block->stmts.push_back(std::make_unique<HIRBreakStmt>());
        return block;
    }
    if (dynamic_cast<const ContinueStmt*>(stmt) != nullptr) {
        const size_t base = loopScopeBase_.empty() ? dtorScopes_.size() : loopScopeBase_.back();
        if (!hasActiveDtorsFrom(base)) {
            return std::make_unique<HIRContinueStmt>();
        }
        auto block = std::make_unique<HIRBlockStmt>();
        emitDestroyScopesDownTo(base, block->stmts);
        block->stmts.push_back(std::make_unique<HIRContinueStmt>());
        return block;
    }
    if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
        auto node = std::make_unique<HIRDoWhileStmt>();
        loopScopeBase_.push_back(dtorScopes_.size());
        lowerBranchInto(dw->body, node->body);
        loopScopeBase_.pop_back();
        node->condition = wrapImplicitCast(lowerExpr(dw->condition), Type::fromTypeKind(TypeKind::Bool));
        return node;
    }
    if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
        std::unique_ptr<HIRBlockStmt> wrapper;
        if (sw->init != nullptr) {
            wrapper = std::make_unique<HIRBlockStmt>();
            scopes_.emplace_back();
            wrapper->stmts.push_back(lowerStmt(sw->init));
        }
        auto node = std::make_unique<HIRSwitchStmt>();
        // [ISO/IEC 14882:2024 §8.5.3] Apply lvalue-to-rvalue conversion to reference switch conditions.
        Type condValT = sw->condition->richType;
        condValT.isReference = false;
        condValT.isRvalueRef = false;
        node->condition = wrapImplicitCast(lowerExpr(sw->condition), condValT);
        scopes_.emplace_back();
        dtorScopes_.emplace_back();
        loopScopeBase_.push_back(dtorScopes_.size());
        for (const SwitchCase& sc : sw->cases) {
            HIRSwitchCase hc;
            hc.isDefault = sc.isDefault;
            hc.value = sc.evaluatedValue;
            for (const Stmt* s : sc.body) {
                hc.body.push_back(lowerStmt(s));
            }
            node->cases.push_back(std::move(hc));
        }
        loopScopeBase_.pop_back();
        dtorScopes_.pop_back();
        scopes_.pop_back();
        if (wrapper != nullptr) {
            wrapper->stmts.push_back(std::move(node));
            scopes_.pop_back();
            return wrapper;
        }
        return node;
    }
    if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
        auto node = std::make_unique<HIRLabelStmt>();
        node->labelName = ls->labelName;
        node->stmt = lowerStmt(ls->stmt);
        return node;
    }
    if (const auto* sb = dynamic_cast<const StructuredBindingStmt*>(stmt)) {
        // [ISO/IEC 14882:2024 §9.6] Lower structured bindings with single initializer evaluation and reference preservation.
        auto block = std::make_unique<HIRBlockStmt>();
        Type initT = sb->initializer->richType;
        initT.isReference = false;
        initT.isRvalueRef = false;
        const StructDecl* sd = (initT.base == BaseTypeKind::Struct && !initT.isPointer())
            ? findStructDecl(tu_, initT.structName)
            : nullptr;

        Type u64T { };
        u64T.base = BaseTypeKind::UInt64;
        const uint32_t ptrSlot = declareLocal("__sb_ptr_" + std::to_string(func_.localTypes.size()), u64T);
        auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
        ptrDecl->localIndex = ptrSlot;
        ptrDecl->type = TypeKind::Int64;
        ptrDecl->richType = u64T;
        if (initT.isArray() || sb->initializer->isLValue) {
            ptrDecl->initializer = lowerLValueAddr(sb->initializer);
        } else {
            ptrDecl->initializer = lowerStructAddr(sb->initializer);
        }
        block->stmts.push_back(std::move(ptrDecl));

        const bool isRefBind = sb->declType.isReference;
        for (size_t i = 0; i < sb->names.size(); ++i) {
            Type elemT = initT;
            uint64_t offBytes = 0;
            if (sd != nullptr && i < sd->fields.size()) {
                elemT = sd->fields[i].type;
                offBytes = sd->fields[i].offsetBytes;
            } else if (initT.isArray()) {
                elemT.arrayLength = 0;
                elemT.canonicalType = QualType { };
                offBytes = i * sizeOfType(elemT);
            }
            std::unique_ptr<HIRExpr> elemAddr = std::make_unique<HIRLocalRef>();
            elemAddr->type = TypeKind::Int64;
            elemAddr->richType = u64T;
            static_cast<HIRLocalRef*>(elemAddr.get())->localIndex = ptrSlot;
            if (offBytes > 0) {
                auto c = std::make_unique<HIRIntConst>();
                c->type = TypeKind::Int64;
                c->richType = u64T;
                c->value = static_cast<int64_t>(offBytes);
                auto add = std::make_unique<HIRBinaryExpr>();
                add->type = TypeKind::Int64;
                add->richType = u64T;
                add->op = BinaryOp::Add;
                add->lhs = std::move(elemAddr);
                add->rhs = std::move(c);
                elemAddr = std::move(add);
            }

            Type bindT = elemT;
            bindT.isConst = bindT.isConst || sb->declType.isConst;
            bindT.isReference = isRefBind;
            const uint32_t bSlot = declareLocal(sb->names[i], bindT);
            auto vDecl = std::make_unique<HIRVarDeclStmt>();
            vDecl->localIndex = bSlot;
            if (isRefBind) {
                vDecl->type = TypeKind::Int64;
                vDecl->richType = bindT;
                vDecl->initializer = std::move(elemAddr);
                block->stmts.push_back(std::move(vDecl));
            } else if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer()) {
                vDecl->type = elemT.toTypeKind();
                vDecl->richType = bindT;
                block->stmts.push_back(std::move(vDecl));
                auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                dstAddr->type = TypeKind::Int64;
                dstAddr->richType = u64T;
                dstAddr->localIndex = bSlot;
                const StructDecl* eSd = findStructDecl(tu_, elemT.structName);
                if (eSd != nullptr && abi_.isNonTrivialForCalls(eSd, &tu_)) {
                    emitStructCopyOrMove(eSd, std::move(dstAddr), std::move(elemAddr), false, block->stmts);
                } else {
                    emitCopyBytes(std::move(dstAddr), std::move(elemAddr), sizeOfType(elemT), block->stmts);
                }
            } else {
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = elemT.toTypeKind();
                load->richType = elemT;
                load->address = std::move(elemAddr);
                load->sizeBytes = static_cast<uint8_t>(elemT.scalarSizeBytes());
                load->isSigned = elemT.isSigned();
                vDecl->type = elemT.toTypeKind();
                vDecl->richType = bindT;
                vDecl->initializer = std::move(load);
                block->stmts.push_back(std::move(vDecl));
            }
        }
        return block;
    }
    if (dynamic_cast<const AssumeStmt*>(stmt) != nullptr
        || dynamic_cast<const UsingDecl*>(stmt) != nullptr) {
        return std::make_unique<HIRBlockStmt>();
    }
    if (const auto* gs = dynamic_cast<const GotoStmt*>(stmt)) {
        auto node = std::make_unique<HIRGotoStmt>();
        node->targetLabel = gs->targetLabel;
        return node;
    }
    if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
        auto outer = std::make_unique<HIRBlockStmt>();
        scopes_.emplace_back();
        dtorScopes_.emplace_back();
        if (rf->init != nullptr) {
            outer->stmts.push_back(lowerStmt(rf->init));
        }

        if (rf->hasClassIterator) {
            // [ISO/IEC 14882:2024 §8.6.5] Lower class-type iterator range-for via begin/end/operator*/++/!=.
            const bool savedExtendTemps = extendRangeForTemps_;
            extendRangeForTemps_ = true;
            Type rangePtrT { };
            rangePtrT.base = BaseTypeKind::UInt64;
            const uint32_t rangePtrSlot = declareLocal("__rf_ref_" + std::to_string(func_.localTypes.size()), rangePtrT);
            auto rangeRefDecl = std::make_unique<HIRVarDeclStmt>();
            rangeRefDecl->localIndex = rangePtrSlot;
            rangeRefDecl->type = TypeKind::Int64;
            rangeRefDecl->richType = rangePtrT;
            rangeRefDecl->initializer = rf->rangeExpr->isLValue
                ? lowerLValueAddr(rf->rangeExpr)
                : lowerStructAddr(rf->rangeExpr);
            outer->stmts.push_back(std::move(rangeRefDecl));
            extendRangeForTemps_ = savedExtendTemps;

            const Type iterT = rf->iteratorType;
            const uint32_t itSlot = declareLocal("__rf_it_" + std::to_string(func_.localTypes.size()), iterT);
            const uint32_t endSlot = declareLocal("__rf_end_" + std::to_string(func_.localTypes.size()), iterT);

            auto symOf = [&](const std::string& key) -> std::string {
                if (const auto s = symbols_.find(key); s != symbols_.end()) {
                    return s->second;
                }
                if (const size_t hashPos = key.find('#'); hashPos != std::string::npos) {
                    const std::string base = key.substr(0, hashPos);
                    if (const auto s2 = symbols_.find(base); s2 != symbols_.end()) {
                        return s2->second;
                    }
                }
                return key;
            };

            const SysVParamABI iterParamABI = abi_.classifySysVType(iterT, &tu_);
            SysVAggregateABI iterRetABI;
            iterRetABI.isAggregate = iterParamABI.isAggregate;
            iterRetABI.isMemory = iterParamABI.isMemory;
            iterRetABI.isNonTrivialForCalls = iterParamABI.isNonTrivialForCalls;
            iterRetABI.sizeBytes = iterParamABI.sizeBytes;
            iterRetABI.alignBytes = iterParamABI.alignBytes;
            iterRetABI.eightbyteCount = iterParamABI.eightbyteCount;
            iterRetABI.eightbytes[0] = iterParamABI.eightbytes[0];
            iterRetABI.eightbytes[1] = iterParamABI.eightbytes[1];
            const bool iterSret = iterRetABI.isAggregate && iterRetABI.isMemory;

            auto emitIterInit = [&](uint32_t dstSlot, const std::string& calleeKey, const FunctionDecl* freeDecl) {
                auto slotDecl = std::make_unique<HIRVarDeclStmt>();
                slotDecl->localIndex = dstSlot;
                slotDecl->type = TypeKind::Int64;
                slotDecl->richType = iterT;
                outer->stmts.push_back(std::move(slotDecl));

                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Int64;
                call->richType = iterT;
                call->calleeSymbol = (rf->beginEndAreFree && freeDecl != nullptr)
                    ? abi_.mangleItaniumSymbol(*freeDecl)
                    : symOf(calleeKey);
                call->callReturnABI = iterRetABI;
                call->callHasSret = iterSret;

                auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                dstAddr->type = TypeKind::Int64;
                dstAddr->richType = rangePtrT;
                dstAddr->localIndex = dstSlot;
                if (iterSret) {
                    call->args.push_back(std::move(dstAddr));
                    call->callArgABIs.push_back(SysVParamABI { });
                } else if (iterRetABI.isAggregate) {
                    call->aggRetDest = std::move(dstAddr);
                }
                if (rf->beginEndAreFree && freeDecl != nullptr && !freeDecl->params.empty()
                    && !freeDecl->params[0].richType.isReference && !freeDecl->params[0].richType.isPointer()
                    && freeDecl->params[0].richType.base == BaseTypeKind::Struct) {
                    const Type& p0 = freeDecl->params[0].richType;
                    const SysVParamABI argAbi = abi_.classifySysVType(p0, &tu_);
                    if (argAbi.isAggregate && argAbi.isNonTrivialForCalls) {
                        // [SysV AMD64 ABI §3.2.3] Copy-construct non-trivial by-value range argument for ADL begin/end.
                        const uint32_t tmpSlot = declareLocal("__rf_arg_" + std::to_string(func_.localTypes.size()), p0);
                        auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
                        tmpDecl->localIndex = tmpSlot;
                        tmpDecl->type = TypeKind::Int64;
                        tmpDecl->richType = p0;
                        outer->stmts.push_back(std::move(tmpDecl));
                        const StructDecl* p0Sd = findStructDecl(tu_, p0.structName);
                        const FunctionDecl* copyCtor = nullptr;
                        if (p0Sd != nullptr) {
                            for (const FunctionDecl* m : p0Sd->methods) {
                                if (m != nullptr && m->isConstructor && !m->isDeleted && m->params.size() == 1u) {
                                    const Type& cp0 = m->params[0].richType;
                                    if (cp0.base == BaseTypeKind::Struct && !cp0.isPointer()
                                        && cp0.structName == p0Sd->qualifiedName && cp0.isReference && !cp0.isRvalueRef) {
                                        copyCtor = m;
                                        break;
                                    }
                                }
                            }
                        }
                        auto tmpDst = std::make_unique<HIRAddrOfLocalExpr>();
                        tmpDst->type = TypeKind::Int64;
                        tmpDst->richType = rangePtrT;
                        tmpDst->localIndex = tmpSlot;
                        auto srcRef = std::make_unique<HIRLocalRef>();
                        srcRef->type = TypeKind::Int64;
                        srcRef->richType = rangePtrT;
                        srcRef->localIndex = rangePtrSlot;
                        if (copyCtor != nullptr) {
                            auto cc = std::make_unique<HIRCallExpr>();
                            cc->type = TypeKind::Void;
                            cc->richType = Type::fromTypeKind(TypeKind::Void);
                            cc->calleeSymbol = abi_.mangleCtorSymbol(*copyCtor, CtorDtorVariant::Complete);
                            cc->args.push_back(std::move(tmpDst));
                            cc->args.push_back(std::move(srcRef));
                            cc->callArgABIs.push_back(SysVParamABI { });
                            cc->callArgABIs.push_back(SysVParamABI { });
                            auto ces = std::make_unique<HIRExprStmt>();
                            ces->expr = std::move(cc);
                            outer->stmts.push_back(std::move(ces));
                        } else {
                            emitCopyBytes(std::move(tmpDst), std::move(srcRef), sizeOfType(p0), outer->stmts);
                        }
                        if (p0Sd != nullptr && p0Sd->hasDestructor && !dtorScopes_.empty()) {
                            dtorScopes_.back().push_back(ScopeDtorEntry { tmpSlot, p0Sd->qualifiedName, 0u });
                        }
                        auto argAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        argAddr->type = TypeKind::Int64;
                        argAddr->richType = rangePtrT;
                        argAddr->localIndex = tmpSlot;
                        call->args.push_back(std::move(argAddr));
                        call->callArgABIs.push_back(SysVParamABI { });
                    } else {
                        auto rArg = std::make_unique<HIRLocalRef>();
                        rArg->type = TypeKind::Int64;
                        rArg->richType = rangePtrT;
                        rArg->localIndex = rangePtrSlot;
                        call->args.push_back(std::move(rArg));
                        call->callArgABIs.push_back(argAbi);
                    }
                } else {
                    auto rArg = std::make_unique<HIRLocalRef>();
                    rArg->type = TypeKind::Int64;
                    rArg->richType = rangePtrT;
                    rArg->localIndex = rangePtrSlot;
                    call->args.push_back(std::move(rArg));
                    call->callArgABIs.push_back(SysVParamABI { });
                }

                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(call);
                outer->stmts.push_back(std::move(es));
                if (!dtorScopes_.empty()) {
                    const StructDecl* iterSd = findStructDecl(tu_, iterT.structName);
                    if (iterSd != nullptr && iterSd->hasDestructor) {
                        dtorScopes_.back().push_back(ScopeDtorEntry { dstSlot, iterSd->qualifiedName, 0u });
                    }
                }
            };

            emitIterInit(itSlot, rf->beginCallee, rf->beginDecl);
            emitIterInit(endSlot, rf->endCallee, rf->endDecl);

            auto fs = std::make_unique<HIRForStmt>();
            auto neCall = std::make_unique<HIRCallExpr>();
            neCall->type = TypeKind::Bool;
            neCall->richType = Type::fromTypeKind(TypeKind::Bool);
            neCall->calleeSymbol = symOf(rf->iterNeCallee);
            auto itAddrC = std::make_unique<HIRAddrOfLocalExpr>();
            itAddrC->type = TypeKind::Int64;
            itAddrC->richType = rangePtrT;
            itAddrC->localIndex = itSlot;
            auto endAddrC = std::make_unique<HIRAddrOfLocalExpr>();
            endAddrC->type = TypeKind::Int64;
            endAddrC->richType = rangePtrT;
            endAddrC->localIndex = endSlot;
            neCall->args.push_back(std::move(itAddrC));
            neCall->args.push_back(std::move(endAddrC));
            neCall->callArgABIs.push_back(SysVParamABI { });
            neCall->callArgABIs.push_back(SysVParamABI { });
            if (rf->iterNeNegated) {
                auto neg = std::make_unique<HIRUnaryExpr>();
                neg->type = TypeKind::Bool;
                neg->richType = Type::fromTypeKind(TypeKind::Bool);
                neg->op = UnaryOp::LogicalNot;
                neg->operand = std::move(neCall);
                fs->condition = std::move(neg);
            } else {
                fs->condition = std::move(neCall);
            }

            auto incCall = std::make_unique<HIRCallExpr>();
            incCall->type = TypeKind::Int64;
            incCall->richType = rangePtrT;
            incCall->calleeSymbol = (rf->iterIncDecl != nullptr)
                ? abi_.mangleItaniumSymbol(*rf->iterIncDecl)
                : symOf(rf->iterIncCallee);
            auto itAddrI = std::make_unique<HIRAddrOfLocalExpr>();
            itAddrI->type = TypeKind::Int64;
            itAddrI->richType = rangePtrT;
            itAddrI->localIndex = itSlot;
            incCall->args.push_back(std::move(itAddrI));
            incCall->callArgABIs.push_back(SysVParamABI { });
            fs->increment = std::move(incCall);

            auto derefCall = std::make_unique<HIRCallExpr>();
            derefCall->type = rf->elemType.isReference ? TypeKind::Int64 : rf->elemType.toTypeKind();
            derefCall->richType = rf->elemType;
            derefCall->calleeSymbol = symOf(rf->iterDerefCallee);
            auto itAddrD = std::make_unique<HIRAddrOfLocalExpr>();
            itAddrD->type = TypeKind::Int64;
            itAddrD->richType = rangePtrT;
            itAddrD->localIndex = itSlot;
            derefCall->args.push_back(std::move(itAddrD));
            derefCall->callArgABIs.push_back(SysVParamABI { });

            loopScopeBase_.push_back(dtorScopes_.size());
            scopes_.emplace_back();
            dtorScopes_.emplace_back();

            if (!rf->bindingNames.empty()) {
                // [ISO/IEC 14882:2024 §8.6.5 / §9.6] Lower structured bindings in class-iterator range-for loops.
                Type elemT = rf->elemType;
                elemT.isReference = false;
                elemT.isRvalueRef = false;
                const StructDecl* sd = (elemT.base == BaseTypeKind::Struct && !elemT.isPointer())
                    ? findStructDecl(tu_, elemT.structName)
                    : nullptr;
                const uint32_t ptrSlot = declareLocal("__rf_sb_ptr_" + std::to_string(func_.localTypes.size()), rangePtrT);
                auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                ptrDecl->localIndex = ptrSlot;
                ptrDecl->type = TypeKind::Int64;
                ptrDecl->richType = rangePtrT;
                if (rf->elemType.isReference) {
                    ptrDecl->initializer = std::move(derefCall);
                } else {
                    const uint32_t tmpSlot = declareLocal("__rf_sb_tmp_" + std::to_string(func_.localTypes.size()), elemT);
                    auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
                    tmpDecl->localIndex = tmpSlot;
                    tmpDecl->type = elemT.toTypeKind();
                    tmpDecl->richType = elemT;
                    tmpDecl->initializer = std::move(derefCall);
                    fs->body.push_back(std::move(tmpDecl));
                    auto tmpAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    tmpAddr->type = TypeKind::Int64;
                    tmpAddr->richType = rangePtrT;
                    tmpAddr->localIndex = tmpSlot;
                    ptrDecl->initializer = std::move(tmpAddr);
                }
                fs->body.push_back(std::move(ptrDecl));

                const bool isRefBind = rf->isRef || rf->varType.isReference;
                for (size_t i = 0; i < rf->bindingNames.size(); ++i) {
                    Type fType = elemT;
                    uint64_t offBytes = 0;
                    if (sd != nullptr && i < sd->fields.size()) {
                        fType = sd->fields[i].type;
                        offBytes = sd->fields[i].offsetBytes;
                    }
                    std::unique_ptr<HIRExpr> elemAddr = std::make_unique<HIRLocalRef>();
                    elemAddr->type = TypeKind::Int64;
                    elemAddr->richType = rangePtrT;
                    static_cast<HIRLocalRef*>(elemAddr.get())->localIndex = ptrSlot;
                    if (offBytes > 0) {
                        auto c = std::make_unique<HIRIntConst>();
                        c->type = TypeKind::Int64;
                        c->richType = rangePtrT;
                        c->value = static_cast<int64_t>(offBytes);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType = rangePtrT;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(elemAddr);
                        add->rhs = std::move(c);
                        elemAddr = std::move(add);
                    }
                    Type bindT = fType;
                    bindT.isConst = bindT.isConst || rf->varType.isConst;
                    bindT.isReference = isRefBind;
                    const uint32_t bSlot = declareLocal(rf->bindingNames[i], bindT);
                    auto bDecl = std::make_unique<HIRVarDeclStmt>();
                    bDecl->localIndex = bSlot;
                    if (isRefBind) {
                        bDecl->type = TypeKind::Int64;
                        bDecl->richType = bindT;
                        bDecl->initializer = std::move(elemAddr);
                        fs->body.push_back(std::move(bDecl));
                    } else if (fType.base == BaseTypeKind::Struct && !fType.isPointer()) {
                        bDecl->type = fType.toTypeKind();
                        bDecl->richType = bindT;
                        fs->body.push_back(std::move(bDecl));
                        auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        dstAddr->type = TypeKind::Int64;
                        dstAddr->richType = rangePtrT;
                        dstAddr->localIndex = bSlot;
                        const StructDecl* fSd = findStructDecl(tu_, fType.structName);
                        if (fSd != nullptr && abi_.isNonTrivialForCalls(fSd, &tu_)) {
                            emitStructCopyOrMove(fSd, std::move(dstAddr), std::move(elemAddr), false, fs->body);
                        } else {
                            emitCopyBytes(std::move(dstAddr), std::move(elemAddr), sizeOfType(fType), fs->body);
                        }
                        if (fSd != nullptr && fSd->hasDestructor) {
                            dtorScopes_.back().push_back(ScopeDtorEntry { bSlot, fSd->qualifiedName, 0u });
                        }
                    } else {
                        auto load = std::make_unique<HIRLoadMemExpr>();
                        load->type = fType.toTypeKind();
                        load->richType = fType;
                        load->address = std::move(elemAddr);
                        load->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, fType.scalarSizeBytes())));
                        load->isSigned = fType.isSigned();
                        bDecl->type = fType.toTypeKind();
                        bDecl->richType = bindT;
                        bDecl->initializer = std::move(load);
                        fs->body.push_back(std::move(bDecl));
                    }
                }
            } else {
                const uint32_t varSlot = declareLocal(rf->varName, rf->varType);
                auto varDecl = std::make_unique<HIRVarDeclStmt>();
                varDecl->localIndex = varSlot;
                varDecl->type = rf->varType.isReference ? TypeKind::Int64 : rf->varType.toTypeKind();
                varDecl->richType = rf->varType;
                if (rf->isRef || rf->varType.isReference) {
                    varDecl->initializer = std::move(derefCall);
                    fs->body.push_back(std::move(varDecl));
                } else if (rf->varType.base == BaseTypeKind::Struct && !rf->varType.isPointer()) {
                    // [ISO/IEC 14882:2024 §8.6.5] Copy-construct by-value class loop variables and destroy them per iteration.
                    fs->body.push_back(std::move(varDecl));
                    auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType = rangePtrT;
                    dstAddr->localIndex = varSlot;
                    std::unique_ptr<HIRExpr> srcAddr = rf->elemType.isReference
                        ? std::unique_ptr<HIRExpr>(std::move(derefCall))
                        : wrapCallAggregateReturn(std::move(derefCall), rf->elemType);
                    const StructDecl* varSd = findStructDecl(tu_, rf->varType.structName);
                    if (varSd != nullptr && abi_.isNonTrivialForCalls(varSd, &tu_)) {
                        emitStructCopyOrMove(varSd, std::move(dstAddr), std::move(srcAddr), !rf->elemType.isReference, fs->body);
                    } else {
                        emitCopyBytes(std::move(dstAddr), std::move(srcAddr), sizeOfType(rf->varType), fs->body);
                    }
                    if (varSd != nullptr && varSd->hasDestructor) {
                        dtorScopes_.back().push_back(ScopeDtorEntry { varSlot, varSd->qualifiedName, 0u });
                    }
                } else if (rf->elemType.base == BaseTypeKind::Struct && !rf->elemType.isPointer()) {
                    // [ISO/IEC 14882:2024 §8.6.5 / §11.4.8.3] Invoke class conversion operator (e.g. vector<bool>::bit_reference::operator bool()).
                    std::unique_ptr<HIRExpr> srcAddr = rf->elemType.isReference
                        ? std::unique_ptr<HIRExpr>(std::move(derefCall))
                        : wrapCallAggregateReturn(std::move(derefCall), rf->elemType);
                    const StructDecl* elemSd = findStructDecl(tu_, rf->elemType.structName);
                    const FunctionDecl* convDecl = rf->elemConvDecl;
                    if (convDecl == nullptr && elemSd != nullptr) {
                        for (const FunctionDecl* m : elemSd->methods) {
                            if (m == nullptr || !m->params.empty() || m->name.rfind("operator ", 0) != 0) {
                                continue;
                            }
                            if (m->returnRichType.base == rf->varType.base
                                && m->returnRichType.pointerDepth == rf->varType.pointerDepth) {
                                convDecl = m;
                                break;
                            }
                            if (convDecl == nullptr && (m->returnRichType.isArithmetic() || m->returnRichType.isPointer())) {
                                convDecl = m;
                            }
                        }
                    }
                    if (convDecl != nullptr) {
                        auto convCall = std::make_unique<HIRCallExpr>();
                        convCall->type = convDecl->returnRichType.toTypeKind();
                        convCall->richType = convDecl->returnRichType;
                        convCall->calleeSymbol = abi_.mangleItaniumSymbol(*convDecl);
                        convCall->args.push_back(std::move(srcAddr));
                        convCall->callArgABIs.push_back(SysVParamABI { });
                        varDecl->initializer = wrapImplicitCast(std::move(convCall), rf->varType);
                    } else {
                        varDecl->initializer = wrapImplicitCast(std::move(srcAddr), rf->varType);
                    }
                    fs->body.push_back(std::move(varDecl));
                } else if (rf->elemType.isReference) {
                    const uint64_t esz = sizeOfType(rf->elemType);
                    auto ld = std::make_unique<HIRLoadMemExpr>();
                    ld->type = rf->elemType.toTypeKind();
                    ld->richType = rf->elemType;
                    ld->richType.isReference = false;
                    ld->address = std::move(derefCall);
                    ld->sizeBytes = static_cast<uint8_t>(esz > 8 ? 8 : esz);
                    ld->isSigned = rf->elemType.isSigned();
                    varDecl->initializer = wrapImplicitCast(std::move(ld), rf->varType);
                    fs->body.push_back(std::move(varDecl));
                } else {
                    varDecl->initializer = wrapImplicitCast(std::move(derefCall), rf->varType);
                    fs->body.push_back(std::move(varDecl));
                }
            }

            lowerBranchInto(rf->body, fs->body);
            popAndDestroyScope(fs->body);
            scopes_.pop_back();
            loopScopeBase_.pop_back();

            outer->stmts.push_back(std::move(fs));
            popAndDestroyScope(outer->stmts);
            scopes_.pop_back();
            return outer;
        }

        Type ptrT = rf->elemType;
        ptrT.isReference = false;
        ptrT.isConst = false;
        ++ptrT.pointerDepth;
        const uint64_t elemSz = sizeOfType(rf->elemType);
        const uint32_t beginSlot = declareLocal("__rf_cur_" + std::to_string(func_.localTypes.size()), ptrT);
        const uint32_t endSlot = declareLocal("__rf_end_" + std::to_string(func_.localTypes.size()), ptrT);

        std::unique_ptr<HIRExpr> beginExpr;
        std::unique_ptr<HIRExpr> endExpr;

        // [ISO/IEC 14882:2024 §8.6.5] Evaluate range-for initializer once and extend temporaries (P2718R2).
        const bool savedExtendTemps = extendRangeForTemps_;
        extendRangeForTemps_ = true;

        if (rf->rangeExpr->richType.isArray()) {
            const uint32_t baseSlot = declareLocal("__rf_base_" + std::to_string(func_.localTypes.size()), ptrT);
            auto baseDecl = std::make_unique<HIRVarDeclStmt>();
            baseDecl->localIndex = baseSlot;
            baseDecl->type = TypeKind::Int64;
            baseDecl->richType = ptrT;
            baseDecl->initializer = lowerLValueAddr(rf->rangeExpr);
            outer->stmts.push_back(std::move(baseDecl));

            auto b1 = std::make_unique<HIRLocalRef>();
            b1->type = TypeKind::Int64;
            b1->richType = ptrT;
            b1->localIndex = baseSlot;
            auto b2 = std::make_unique<HIRLocalRef>();
            b2->type = TypeKind::Int64;
            b2->richType = ptrT;
            b2->localIndex = baseSlot;
            auto totalBytes = std::make_unique<HIRIntConst>();
            totalBytes->type = TypeKind::Int64;
            totalBytes->richType.base = BaseTypeKind::UInt64;
            totalBytes->value = static_cast<int64_t>(rf->rangeExpr->richType.arrayLength * elemSz);
            auto eAdd = std::make_unique<HIRBinaryExpr>();
            eAdd->type = TypeKind::Int64;
            eAdd->richType = ptrT;
            eAdd->op = BinaryOp::Add;
            eAdd->lhs = std::move(b2);
            eAdd->rhs = std::move(totalBytes);
            beginExpr = std::move(b1);
            endExpr = std::move(eAdd);
            extendRangeForTemps_ = savedExtendTemps;
        } else {
            Type rangePtrT { };
            rangePtrT.base = BaseTypeKind::UInt64;
            const uint32_t rangePtrSlot = declareLocal("__rf_ref_" + std::to_string(func_.localTypes.size()), rangePtrT);
            auto rangeRefDecl = std::make_unique<HIRVarDeclStmt>();
            rangeRefDecl->localIndex = rangePtrSlot;
            rangeRefDecl->type = TypeKind::Int64;
            rangeRefDecl->richType = rangePtrT;
            rangeRefDecl->initializer = rf->rangeExpr->isLValue
                ? lowerLValueAddr(rf->rangeExpr)
                : lowerStructAddr(rf->rangeExpr);
            outer->stmts.push_back(std::move(rangeRefDecl));
            extendRangeForTemps_ = savedExtendTemps;

            auto rangeAddr1 = std::make_unique<HIRLocalRef>();
            rangeAddr1->type = TypeKind::Int64;
            rangeAddr1->richType = rangePtrT;
            rangeAddr1->localIndex = rangePtrSlot;
            auto rangeAddr2 = std::make_unique<HIRLocalRef>();
            rangeAddr2->type = TypeKind::Int64;
            rangeAddr2->richType = rangePtrT;
            rangeAddr2->localIndex = rangePtrSlot;
            if (rf->hasBeginEnd) {
                auto c1 = std::make_unique<HIRCallExpr>();
                c1->type = TypeKind::Int64;
                c1->richType = ptrT;
                const auto s1 = symbols_.find(rf->beginCallee);
                c1->calleeSymbol = (s1 != symbols_.end()) ? s1->second : rf->beginCallee;
                c1->args.push_back(std::move(rangeAddr1));
                beginExpr = std::move(c1);

                auto c2 = std::make_unique<HIRCallExpr>();
                c2->type = TypeKind::Int64;
                c2->richType = ptrT;
                const auto s2 = symbols_.find(rf->endCallee);
                c2->calleeSymbol = (s2 != symbols_.end()) ? s2->second : rf->endCallee;
                c2->args.push_back(std::move(rangeAddr2));
                endExpr = std::move(c2);
            } else {
                auto cData = std::make_unique<HIRCallExpr>();
                cData->type = TypeKind::Int64;
                cData->richType = ptrT;
                const auto sd = symbols_.find(rf->dataCallee);
                cData->calleeSymbol = (sd != symbols_.end()) ? sd->second : rf->dataCallee;
                cData->args.push_back(std::move(rangeAddr1));
                beginExpr = std::move(cData);

                auto cSize = std::make_unique<HIRCallExpr>();
                cSize->type = TypeKind::Int64;
                cSize->richType.base = BaseTypeKind::UInt64;
                const auto ss = symbols_.find(rf->sizeCallee);
                cSize->calleeSymbol = (ss != symbols_.end()) ? ss->second : rf->sizeCallee;
                cSize->args.push_back(std::move(rangeAddr2));

                auto elemSzConst = std::make_unique<HIRIntConst>();
                elemSzConst->type = TypeKind::Int64;
                elemSzConst->richType.base = BaseTypeKind::UInt64;
                elemSzConst->value = static_cast<int64_t>(elemSz);

                auto bytesMul = std::make_unique<HIRBinaryExpr>();
                bytesMul->type = TypeKind::Int64;
                bytesMul->richType.base = BaseTypeKind::UInt64;
                bytesMul->op = BinaryOp::Mul;
                bytesMul->lhs = std::move(cSize);
                bytesMul->rhs = std::move(elemSzConst);

                auto baseRef = std::make_unique<HIRLocalRef>();
                baseRef->type = TypeKind::Int64;
                baseRef->richType = ptrT;
                baseRef->localIndex = beginSlot;

                auto endAdd = std::make_unique<HIRBinaryExpr>();
                endAdd->type = TypeKind::Int64;
                endAdd->richType = ptrT;
                endAdd->op = BinaryOp::Add;
                endAdd->lhs = std::move(baseRef);
                endAdd->rhs = std::move(bytesMul);
                endExpr = std::move(endAdd);
            }
        }

        auto initCur = std::make_unique<HIRVarDeclStmt>();
        initCur->localIndex = beginSlot;
        initCur->type = TypeKind::Int64;
        initCur->richType = ptrT;
        initCur->initializer = std::move(beginExpr);
        outer->stmts.push_back(std::move(initCur));

        auto initEnd = std::make_unique<HIRVarDeclStmt>();
        initEnd->localIndex = endSlot;
        initEnd->type = TypeKind::Int64;
        initEnd->richType = ptrT;
        initEnd->initializer = std::move(endExpr);
        outer->stmts.push_back(std::move(initEnd));

        auto fs = std::make_unique<HIRForStmt>();
        auto curCondRef = std::make_unique<HIRLocalRef>();
        curCondRef->type = TypeKind::Int64;
        curCondRef->richType = ptrT;
        curCondRef->localIndex = beginSlot;
        auto endCondRef = std::make_unique<HIRLocalRef>();
        endCondRef->type = TypeKind::Int64;
        endCondRef->richType = ptrT;
        endCondRef->localIndex = endSlot;
        auto condNe = std::make_unique<HIRBinaryExpr>();
        condNe->type = TypeKind::Bool;
        condNe->richType = Type::fromTypeKind(TypeKind::Bool);
        condNe->op = BinaryOp::Ne;
        condNe->lhs = std::move(curCondRef);
        condNe->rhs = std::move(endCondRef);
        fs->condition = std::move(condNe);

        auto curIncRef = std::make_unique<HIRLocalRef>();
        curIncRef->type = TypeKind::Int64;
        curIncRef->richType = ptrT;
        curIncRef->localIndex = beginSlot;
        auto stepConst = std::make_unique<HIRIntConst>();
        stepConst->type = TypeKind::Int64;
        stepConst->richType.base = BaseTypeKind::UInt64;
        stepConst->value = static_cast<int64_t>(elemSz);
        auto nextPtr = std::make_unique<HIRBinaryExpr>();
        nextPtr->type = TypeKind::Int64;
        nextPtr->richType = ptrT;
        nextPtr->op = BinaryOp::Add;
        nextPtr->lhs = std::move(curIncRef);
        nextPtr->rhs = std::move(stepConst);
        auto incAssign = std::make_unique<HIRAssignExpr>();
        incAssign->type = TypeKind::Int64;
        incAssign->richType = ptrT;
        incAssign->localIndex = beginSlot;
        incAssign->value = std::move(nextPtr);
        fs->increment = std::move(incAssign);

        loopScopeBase_.push_back(dtorScopes_.size());
        scopes_.emplace_back();
        dtorScopes_.emplace_back();

        if (!rf->bindingNames.empty()) {
            const StructDecl* sd = (rf->elemType.base == BaseTypeKind::Struct && !rf->elemType.isPointer())
                ? findStructDecl(tu_, rf->elemType.structName)
                : nullptr;
            const bool isRefBind = rf->isRef || rf->varType.isReference;
            for (size_t i = 0; i < rf->bindingNames.size(); ++i) {
                Type bType = rf->elemType;
                uint64_t offBytes = 0;
                if (sd != nullptr && i < sd->fields.size()) {
                    bType = sd->fields[i].type;
                    offBytes = sd->fields[i].offsetBytes;
                }
                std::unique_ptr<HIRExpr> bAddr = std::make_unique<HIRLocalRef>();
                static_cast<HIRLocalRef*>(bAddr.get())->type = TypeKind::Int64;
                static_cast<HIRLocalRef*>(bAddr.get())->richType = ptrT;
                static_cast<HIRLocalRef*>(bAddr.get())->localIndex = beginSlot;
                if (offBytes > 0) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = TypeKind::Int64;
                    c->richType.base = BaseTypeKind::UInt64;
                    c->value = static_cast<int64_t>(offBytes);
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType = ptrT;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(bAddr);
                    add->rhs = std::move(c);
                    bAddr = std::move(add);
                }
                Type bindT = bType;
                bindT.isConst = bindT.isConst || rf->varType.isConst;
                bindT.isReference = isRefBind;
                const uint32_t bSlot = declareLocal(rf->bindingNames[i], bindT);
                auto bDecl = std::make_unique<HIRVarDeclStmt>();
                bDecl->localIndex = bSlot;
                if (isRefBind) {
                    bDecl->type = TypeKind::Int64;
                    bDecl->richType = bindT;
                    bDecl->initializer = std::move(bAddr);
                    fs->body.push_back(std::move(bDecl));
                } else if (bType.base == BaseTypeKind::Struct && !bType.isPointer()) {
                    bDecl->type = bType.toTypeKind();
                    bDecl->richType = bindT;
                    fs->body.push_back(std::move(bDecl));
                    auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType = ptrT;
                    dstAddr->localIndex = bSlot;
                    const StructDecl* bSd = findStructDecl(tu_, bType.structName);
                    if (bSd != nullptr && abi_.isNonTrivialForCalls(bSd, &tu_)) {
                        emitStructCopyOrMove(bSd, std::move(dstAddr), std::move(bAddr), false, fs->body);
                    } else {
                        emitCopyBytes(std::move(dstAddr), std::move(bAddr), sizeOfType(bType), fs->body);
                    }
                    if (bSd != nullptr && bSd->hasDestructor) {
                        dtorScopes_.back().push_back(ScopeDtorEntry { bSlot, bSd->qualifiedName, 0u });
                    }
                } else {
                    auto elemLoad = std::make_unique<HIRLoadMemExpr>();
                    elemLoad->type = bType.toTypeKind();
                    elemLoad->richType = bType;
                    elemLoad->address = std::move(bAddr);
                    elemLoad->sizeBytes = static_cast<uint8_t>(bType.scalarSizeBytes());
                    elemLoad->isSigned = bType.isSigned();
                    bDecl->type = bType.toTypeKind();
                    bDecl->richType = bindT;
                    bDecl->initializer = std::move(elemLoad);
                    fs->body.push_back(std::move(bDecl));
                }
            }
        } else {
            const uint32_t varSlot = declareLocal(rf->varName, rf->varType);
            auto varDecl = std::make_unique<HIRVarDeclStmt>();
            varDecl->localIndex = varSlot;
            varDecl->type = (rf->isRef || rf->varType.isReference) ? TypeKind::Int64 : rf->varType.toTypeKind();
            varDecl->richType = rf->varType;
            auto curElemPtr = std::make_unique<HIRLocalRef>();
            curElemPtr->type = TypeKind::Int64;
            curElemPtr->richType = ptrT;
            curElemPtr->localIndex = beginSlot;
            if (rf->isRef || rf->varType.isReference) {
                varDecl->initializer = std::move(curElemPtr);
                fs->body.push_back(std::move(varDecl));
            } else if (rf->varType.base == BaseTypeKind::Struct && !rf->varType.isPointer()) {
                // [ISO/IEC 14882:2024 §8.6.5] Copy-construct by-value class loop variables and destroy them per iteration.
                fs->body.push_back(std::move(varDecl));
                auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                dstAddr->type = TypeKind::Int64;
                dstAddr->richType = ptrT;
                dstAddr->localIndex = varSlot;
                const StructDecl* varSd = findStructDecl(tu_, rf->varType.structName);
                if (varSd != nullptr && abi_.isNonTrivialForCalls(varSd, &tu_)) {
                    emitStructCopyOrMove(varSd, std::move(dstAddr), std::move(curElemPtr), false, fs->body);
                } else {
                    emitCopyBytes(std::move(dstAddr), std::move(curElemPtr), sizeOfType(rf->varType), fs->body);
                }
                if (varSd != nullptr && varSd->hasDestructor) {
                    dtorScopes_.back().push_back(ScopeDtorEntry { varSlot, varSd->qualifiedName, 0u });
                }
            } else {
                auto elemLoad = std::make_unique<HIRLoadMemExpr>();
                elemLoad->type = rf->elemType.toTypeKind();
                elemLoad->richType = rf->elemType;
                elemLoad->address = std::move(curElemPtr);
                elemLoad->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                elemLoad->isSigned = rf->elemType.isSigned();
                varDecl->initializer = wrapImplicitCast(std::move(elemLoad), rf->varType);
                fs->body.push_back(std::move(varDecl));
            }
        }
        lowerBranchInto(rf->body, fs->body);
        popAndDestroyScope(fs->body);
        scopes_.pop_back();
        loopScopeBase_.pop_back();

        outer->stmts.push_back(std::move(fs));
        popAndDestroyScope(outer->stmts);
        scopes_.pop_back();
        return outer;
    }
    if (const auto* asms = dynamic_cast<const AsmStmt*>(stmt)) {
        auto node = std::make_unique<HIRAsmStmt>();
        node->isVolatile = asms->isVolatile;
        node->asmTemplate = asms->asmTemplate;
        auto resolveAsmConstraint = [&](const AsmOperand& op) -> std::string {
            if (const auto* vr = dynamic_cast<const DeclRefExpr*>(op.expr)) {
                const auto it = asmRegBindings_.find(vr->name);
                if (it != asmRegBindings_.end()
                    && (op.constraint == "r" || op.constraint == "+r" || op.constraint == "=r")) {
                    std::string out = op.constraint.substr(0, op.constraint.size() - 1);
                    out.append(it->second);
                    return out;
                }
            }
            return op.constraint;
        };
        for (const AsmOperand& op : asms->outputs) {
            node->outputConstraints.push_back(resolveAsmConstraint(op));
            node->outputAddrs.push_back(lowerLValueAddr(op.expr));
        }
        for (const AsmOperand& op : asms->inputs) {
            const std::string resolved = resolveAsmConstraint(op);
            node->inputConstraints.push_back(resolved);
            if (resolved.find('m') != std::string::npos) {
                node->inputs.push_back(lowerLValueAddr(op.expr));
            } else {
                node->inputs.push_back(lowerExpr(op.expr));
            }
        }
        node->clobbers = asms->clobbers;
        return node;
    }
    if (const auto* block = dynamic_cast<const CompoundStmt*>(stmt)) {
        auto node = std::make_unique<HIRBlockStmt>();
        scopes_.emplace_back();
        dtorScopes_.emplace_back();
        lowerStmtListWithCleanup(block->statements, 0u, node->stmts);
        popAndDestroyScope(node->stmts);
        scopes_.pop_back();
        return node;
    }
    return nullptr;
}

HIRCatchHandler LoweringState::lowerCatchClause(const CatchClause& cc, bool appendRethrow)
{
    HIRCatchHandler handler;
    handler.isCatchAll = cc.isCatchAll;
    if (!cc.isCatchAll) {
        Type rttiT = cc.catchType;
        rttiT.isReference = false;
        rttiT.isRvalueRef = false;
        rttiT.isConst = false;
        rttiT.isVolatile = false;
        handler.rttiSym = ensureTypeInfoGlobals(rttiT, tu_, module_, emittedRtti_, abi_);
        handler.catchByRef = cc.catchType.isReference
            || (cc.catchType.pointerDepth > 0 && !cc.catchType.isRvalueRef);
        handler.catchIsStruct = (rttiT.base == BaseTypeKind::Struct && !rttiT.isPointer());
        handler.catchSizeBytes = sizeOfType(rttiT);
    }
    scopes_.emplace_back();
    dtorScopes_.emplace_back();
    dtorScopes_.back().push_back(ScopeDtorEntry { 0u, "", 0u, true });
    if (!cc.isCatchAll && !cc.varName.empty()) {
        handler.hasLocal = true;
        handler.localIndex = declareLocal(cc.varName, cc.catchType);
        if (handler.catchByRef) {
            func_.localTypes[handler.localIndex] = TypeKind::Int64;
        }
    }
    auto cleanupWrap = std::make_unique<HIRTryStmt>();
    cleanupWrap->isCleanupOnly = true;
    auto endCall = std::make_unique<HIRCallExpr>();
    endCall->type = TypeKind::Void;
    endCall->richType = Type::fromTypeKind(TypeKind::Void);
    endCall->calleeSymbol = "__cxa_end_catch";
    auto endStmt = std::make_unique<HIRExprStmt>();
    endStmt->expr = std::move(endCall);
    cleanupWrap->cleanupBody.push_back(std::move(endStmt));

    lowerBranchInto(cc.body, cleanupWrap->tryBody);
    if (appendRethrow) {
        auto rethrowCall = std::make_unique<HIRCallExpr>();
        rethrowCall->type = TypeKind::Void;
        rethrowCall->richType = Type::fromTypeKind(TypeKind::Void);
        rethrowCall->calleeSymbol = "__cxa_rethrow";
        auto rStmt = std::make_unique<HIRExprStmt>();
        rStmt->expr = std::move(rethrowCall);
        cleanupWrap->tryBody.push_back(std::move(rStmt));
    }
    handler.body.push_back(std::move(cleanupWrap));
    popAndDestroyScope(handler.body);
    scopes_.pop_back();
    return handler;
}

void LoweringState::lowerStmtListWithCleanup(
    const std::vector<Stmt*>& stmts,
    size_t startIdx,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    for (size_t i = startIdx; i < stmts.size(); ++i) {
        const size_t beforeCount = dtorScopes_.empty() ? 0u : dtorScopes_.back().size();
        outStmts.push_back(lowerStmt(stmts[i]));
        const size_t afterCount = dtorScopes_.empty() ? 0u : dtorScopes_.back().size();
        if (!abi_.target().noExceptions && afterCount > beforeCount && (i + 1u) < stmts.size()) {
            std::vector<ScopeDtorEntry> newEntries(
                dtorScopes_.back().begin() + static_cast<std::ptrdiff_t>(beforeCount),
                dtorScopes_.back().end());
            auto cleanup = std::make_unique<HIRTryStmt>();
            cleanup->isCleanupOnly = true;
            emitDestroyEntries(newEntries, cleanup->cleanupBody);
            lowerStmtListWithCleanup(stmts, i + 1u, cleanup->tryBody);
            outStmts.push_back(std::move(cleanup));
            return;
        }
    }
}

void LoweringState::lowerBranchInto(const Stmt* branch, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (const auto* block = dynamic_cast<const CompoundStmt*>(branch)) {
        scopes_.emplace_back();
        dtorScopes_.emplace_back();
        lowerStmtListWithCleanup(block->statements, 0u, outStmts);
        popAndDestroyScope(outStmts);
        scopes_.pop_back();
    } else {
        outStmts.push_back(lowerStmt(branch));
    }
}

} // namespace compiler::hir_detail
