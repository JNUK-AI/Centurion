/**
 * @file HIRStmtCoroUtil.cpp
 * @brief Coroutine frame helpers, local scanning, and call/handle utilities.
 */
#include "HIRStmtInternal.hpp"
#include <type_traits>

namespace compiler::hir {
namespace detail {
/// @cond INTERNAL
namespace {

void recordCoroLocal(const std::string& name, const compiler::parse::Type& t, const LoweringState& state,
    std::vector<std::pair<std::string, uint64_t>>& outLocals)
{
    for (const std::pair<std::string, uint64_t>& entry : outLocals) {
        if (entry.first == name) {
            return;
        }
    }
    uint64_t sz = state.sizeOfType(t);
    if (sz < 8u) {
        sz = 8u;
    }
    sz = ((sz + 7u) / 8u) * 8u;
    outLocals.emplace_back(name, sz);
}

void pushCoroStmtChildren(const compiler::parse::Stmt* stmt, std::vector<const compiler::parse::Stmt*>& work)
{
    const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(stmt);
    if (blk != nullptr) {
        for (const compiler::parse::Stmt* child : blk->statements) {
            work.push_back(child);
        }
        return;
    }
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(stmt);
    if (ifs != nullptr) {
        work.push_back(ifs->init);
        work.push_back(ifs->thenBranch);
        work.push_back(ifs->elseBranch);
        return;
    }
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(stmt);
    if (ws != nullptr) {
        work.push_back(ws->body);
        return;
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(stmt);
    if (fs != nullptr) {
        work.push_back(fs->init);
        work.push_back(fs->body);
        return;
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(stmt);
    if (dw != nullptr) {
        work.push_back(dw->body);
        return;
    }
    const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(stmt);
    if (ls != nullptr) {
        work.push_back(ls->stmt);
    }
}

void pushCoroComplexStmtChildren(const compiler::parse::Stmt* stmt, const LoweringState& state,
    std::vector<const compiler::parse::Stmt*>& work, std::vector<std::pair<std::string, uint64_t>>& outLocals)
{
    const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(stmt);
    if (sw != nullptr) {
        work.push_back(sw->init);
        for (const compiler::parse::Stmt* ls : sw->leadingStmts) {
            work.push_back(ls);
        }
        for (const compiler::parse::SwitchCase& sc : sw->cases) {
            for (const compiler::parse::Stmt* bodyStmt : sc.body) {
                work.push_back(bodyStmt);
            }
        }
        return;
    }
    const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(stmt);
    if (ts != nullptr) {
        work.push_back(ts->tryBody);
        for (const compiler::parse::CatchClause& cc : ts->catches) {
            if (!cc.varName.empty()) {
                recordCoroLocal(cc.varName, cc.catchType, state, outLocals);
            }
            work.push_back(cc.body);
        }
        return;
    }
    const auto* rf = dynamic_cast<const compiler::parse::RangeForStmt*>(stmt);
    if (rf != nullptr) {
        if (!rf->bindingNames.empty()) {
            for (const std::string& bName : rf->bindingNames) {
                recordCoroLocal(bName, rf->elemType, state, outLocals);
            }
        } else {
            recordCoroLocal(rf->varName, rf->varType, state, outLocals);
        }
        work.push_back(rf->body);
    }
}

void pushThrowCheckChildren(const compiler::parse::Stmt* stmt, std::vector<const compiler::parse::Stmt*>& work)
{
    const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(stmt);
    if (blk != nullptr) {
        for (const compiler::parse::Stmt* child : blk->statements) {
            work.push_back(child);
        }
        return;
    }
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(stmt);
    if (ifs != nullptr) {
        work.push_back(ifs->thenBranch);
        work.push_back(ifs->elseBranch);
        return;
    }
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(stmt);
    if (ws != nullptr) {
        work.push_back(ws->body);
        return;
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(stmt);
    if (fs != nullptr) {
        work.push_back(fs->init);
        work.push_back(fs->body);
        return;
    }
    const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(stmt);
    if (ts != nullptr) {
        work.push_back(ts->tryBody);
        for (const compiler::parse::CatchClause& cc : ts->catches) {
            work.push_back(cc.body);
        }
    }
}

void finalizeCoroCall(CoroCtx& ctx, std::unique_ptr<HIRCallExpr> call, const CoroCallTarget& target,
    const SysVParamABI& retABI, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    if (retABI.isAggregate && (target.aggDestOff != UINT64_MAX)) {
        if (retABI.isMemory) {
            call->callHasSret = true;
            call->args.insert(call->args.begin(), makeFramePtrAt(ctx.frameSlot, target.aggDestOff));
            call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI {});
        } else {
            call->aggRetDest = makeFramePtrAt(ctx.frameSlot, target.aggDestOff);
        }
        out.push_back(makeStmtExprStmt(std::move(call)));
        return;
    }
    if (!retABI.isAggregate && (target.scalarDestLocal != UINT32_MAX)
        && (call->type != compiler::parse::TypeKind::Void)) {
        const compiler::parse::Type retRich = call->richType;
        out.push_back(makeStmtExprStmt(makeAssignLocal(target.scalarDestLocal, std::move(call), retRich)));
        return;
    }
    out.push_back(makeStmtExprStmt(std::move(call)));
}

} // namespace

std::unique_ptr<HIRExpr> makeFramePtrAt(uint32_t frameLocalIdx, uint64_t byteOffset)
{
    auto base           = std::make_unique<HIRLocalRef>();
    base->type          = compiler::parse::TypeKind::Int64;
    base->richType.base = compiler::parse::BaseTypeKind::UInt64;
    base->localIndex    = frameLocalIdx;
    if (byteOffset == 0) {
        return base;
    }
    auto off           = std::make_unique<HIRIntConst>();
    off->type          = compiler::parse::TypeKind::Int64;
    off->richType.base = compiler::parse::BaseTypeKind::UInt64;
    off->value         = static_cast<int64_t>(byteOffset);
    auto add           = std::make_unique<HIRBinaryExpr>();
    add->type          = compiler::parse::TypeKind::Int64;
    add->richType.base = compiler::parse::BaseTypeKind::UInt64;
    add->op            = compiler::parse::BinaryOp::Add;
    add->lhs           = std::move(base);
    add->rhs           = std::move(off);
    return add;
}

std::unique_ptr<HIRStmt> makeFrameStore(
    uint32_t frameLocalIdx, uint64_t byteOffset, std::unique_ptr<HIRExpr> valueExpr, uint8_t sizeBytes)
{
    auto st       = std::make_unique<HIRStoreMemExpr>();
    st->type      = (sizeBytes == 8) ? compiler::parse::TypeKind::Int64 : compiler::parse::TypeKind::Int32;
    st->richType  = valueExpr->richType;
    st->address   = makeFramePtrAt(frameLocalIdx, byteOffset);
    st->value     = std::move(valueExpr);
    st->sizeBytes = sizeBytes;
    auto es       = std::make_unique<HIRExprStmt>();
    es->expr      = std::move(st);
    return es;
}

std::unique_ptr<HIRExpr> makeI64Const(int64_t val)
{
    auto c           = std::make_unique<HIRIntConst>();
    c->type          = compiler::parse::TypeKind::Int64;
    c->richType.base = compiler::parse::BaseTypeKind::Int64;
    c->value         = val;
    return c;
}

void collectCoroLocals(const compiler::parse::Stmt* stmt, const LoweringState& state,
    std::vector<std::pair<std::string, uint64_t>>& outLocals)
{
    if (stmt == nullptr) {
        return;
    }
    std::vector<const compiler::parse::Stmt*> work;
    work.push_back(stmt);
    while (!work.empty()) {
        const compiler::parse::Stmt* cur = work.back();
        work.pop_back();
        if (cur == nullptr) {
            continue;
        }
        const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(cur);
        if (vd != nullptr) {
            recordCoroLocal(vd->name, vd->richType, state, outLocals);
            continue;
        }
        pushCoroStmtChildren(cur, work);
        pushCoroComplexStmtChildren(cur, state, work, outLocals);
    }
}

/// @endcond

/**
 * @brief Check if any statement in a subtree contains a ThrowExpr.
 * @param stmt Root AST statement.
 * @return True if any ThrowExpr exists in the subtree.
 * @satisfies REQ-CPP23-9.5.4-02-L11
 */
bool stmtHasThrowExpr(const compiler::parse::Stmt* stmt)
{
    if (stmt == nullptr) {
        return false;
    }
    std::vector<const compiler::parse::Stmt*> work;
    work.push_back(stmt);
    while (!work.empty()) {
        const compiler::parse::Stmt* cur = work.back();
        work.pop_back();
        if (cur == nullptr) {
            continue;
        }
        const auto* es = dynamic_cast<const compiler::parse::ExprStmt*>(cur);
        if ((es != nullptr) && (dynamic_cast<const compiler::parse::ThrowExpr*>(es->expr) != nullptr)) {
            return true;
        }
        pushThrowCheckChildren(cur, work);
    }
    return false;
}

/**
 * @brief Check if any function in a translation unit throws an exception.
 * @param tu TranslationUnit to inspect.
 * @return True if any function body contains a ThrowExpr.
 * @satisfies REQ-CPP23-9.5.4-02-L11
 */
bool tuHasThrowExpr(const compiler::parse::TranslationUnit& tu)
{
    for (const compiler::parse::FunctionDecl* f : tu.functions) {
        if ((f != nullptr) && stmtHasThrowExpr(f->body)) {
            return true;
        }
    }
    return false;
}

/// @cond INTERNAL

const compiler::parse::FunctionDecl* findCoroStructMethod(
    const compiler::parse::StructDecl* sd, const std::string& methodName)
{
    if (sd == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::FunctionDecl* m : sd->methods) {
        if ((m != nullptr) && (m->name == methodName)) {
            return m;
        }
    }
    return nullptr;
}

compiler::parse::Type makeVoidPtrType()
{
    compiler::parse::Type t {};
    t.base         = compiler::parse::BaseTypeKind::Void;
    t.pointerDepth = 1;
    return t;
}

compiler::parse::Type makeStmtU64Type()
{
    compiler::parse::Type t {};
    t.base = compiler::parse::BaseTypeKind::UInt64;
    return t;
}

compiler::parse::Type makeU8Type()
{
    compiler::parse::Type t {};
    t.base = compiler::parse::BaseTypeKind::UInt8;
    return t;
}

compiler::parse::Type makeBoolType()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
}

compiler::parse::Type makeI32Type()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
}

compiler::parse::Type makeStmtI64Type()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
}

compiler::parse::Type makeVoidType()
{
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
}

std::unique_ptr<HIRLocalRef> makeLocalRef(uint32_t slot, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRLocalRef> ref = std::make_unique<HIRLocalRef>();
    ref->type                        = type.isPointer() ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    ref->richType                    = type;
    ref->localIndex                  = slot;
    return ref;
}

std::unique_ptr<HIRAddrOfLocalExpr> makeAddrOfLocal(uint32_t slot)
{
    std::unique_ptr<HIRAddrOfLocalExpr> addr = std::make_unique<HIRAddrOfLocalExpr>();
    addr->type                               = compiler::parse::TypeKind::Int64;
    addr->richType                           = makeStmtU64Type();
    addr->localIndex                         = slot;
    return addr;
}

std::unique_ptr<HIRGlobalAddrExpr> makeGlobalAddr(const std::string& sym, bool isTls)
{
    std::unique_ptr<HIRGlobalAddrExpr> addr = std::make_unique<HIRGlobalAddrExpr>();
    addr->type                              = compiler::parse::TypeKind::Int64;
    addr->richType                          = makeStmtU64Type();
    addr->symbolName                        = sym;
    addr->isThreadLocal                     = isTls;
    return addr;
}

std::unique_ptr<HIRIntConst> makeStmtTypedIntConst(int64_t val, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRIntConst> c = std::make_unique<HIRIntConst>();
    c->type                        = type.toTypeKind();
    c->richType                    = type;
    c->value                       = val;
    return c;
}

std::unique_ptr<HIRBoolConst> makeBoolConst(bool val)
{
    std::unique_ptr<HIRBoolConst> c = std::make_unique<HIRBoolConst>();
    c->type                         = compiler::parse::TypeKind::Bool;
    c->richType                     = makeBoolType();
    c->value                        = val;
    return c;
}

std::unique_ptr<HIRBinaryExpr> makeBinary(compiler::parse::BinaryOp op, std::unique_ptr<HIRExpr> lhs,
    std::unique_ptr<HIRExpr> rhs, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRBinaryExpr> bin = std::make_unique<HIRBinaryExpr>();
    bin->type                          = type.isPointer() ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    bin->richType                      = type;
    bin->op                            = op;
    bin->lhs                           = std::move(lhs);
    bin->rhs                           = std::move(rhs);
    return bin;
}

std::unique_ptr<HIRExpr> makePtrPlusOffset(
    std::unique_ptr<HIRExpr> base, uint64_t off, const compiler::parse::Type& ptrType)
{
    if (off == 0u) {
        return base;
    }
    return makeBinary(
        compiler::parse::BinaryOp::Add, std::move(base), makeI64Const(static_cast<int64_t>(off)), ptrType);
}

std::unique_ptr<HIRLoadMemExpr> makeLoadMem(
    std::unique_ptr<HIRExpr> addr, const compiler::parse::Type& type, uint8_t sizeBytes, bool isSigned)
{
    std::unique_ptr<HIRLoadMemExpr> ld = std::make_unique<HIRLoadMemExpr>();
    ld->type                           = type.isPointer() ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    ld->richType                       = type;
    ld->address                        = std::move(addr);
    ld->sizeBytes                      = sizeBytes;
    ld->isSigned                       = isSigned;
    return ld;
}

std::unique_ptr<HIRStoreMemExpr> makeStoreMem(
    std::unique_ptr<HIRExpr> addr, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type, uint8_t sizeBytes)
{
    std::unique_ptr<HIRStoreMemExpr> st = std::make_unique<HIRStoreMemExpr>();
    st->type                            = type.isPointer() ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    st->richType                        = type;
    st->address                         = std::move(addr);
    st->value                           = std::move(val);
    st->sizeBytes                       = sizeBytes;
    return st;
}

std::unique_ptr<HIRAssignExpr> makeAssignLocal(
    uint32_t slot, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type)
{
    std::unique_ptr<HIRAssignExpr> assign = std::make_unique<HIRAssignExpr>();
    assign->type                          = type.isPointer() ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    assign->richType                      = type;
    assign->localIndex                    = slot;
    assign->value                         = std::move(val);
    return assign;
}

std::unique_ptr<HIRExprStmt> makeStmtExprStmt(std::unique_ptr<HIRExpr> expr)
{
    std::unique_ptr<HIRExprStmt> es = std::make_unique<HIRExprStmt>();
    es->expr                        = std::move(expr);
    return es;
}

std::unique_ptr<HIRCallExpr> makeCall(const std::string& sym, const compiler::parse::Type& retType)
{
    std::unique_ptr<HIRCallExpr> call = std::make_unique<HIRCallExpr>();
    call->type                        = retType.isPointer() ? compiler::parse::TypeKind::Int64 : retType.toTypeKind();
    call->richType                    = retType;
    call->calleeSymbol                = sym;
    return call;
}

std::unique_ptr<HIRVarDeclStmt> makeVarDecl(
    uint32_t slot, const compiler::parse::Type& type, std::unique_ptr<HIRExpr> init)
{
    std::unique_ptr<HIRVarDeclStmt> decl = std::make_unique<HIRVarDeclStmt>();
    decl->localIndex                     = slot;
    decl->type        = (type.isReference || type.isPointer()) ? compiler::parse::TypeKind::Int64 : type.toTypeKind();
    decl->richType    = type;
    decl->initializer = std::move(init);
    return decl;
}

std::unique_ptr<HIRBlockStmt> makeEmptyBlock()
{
    return std::make_unique<HIRBlockStmt>();
}

SysVAggregateABI toAggABI(const SysVParamABI& param)
{
    SysVAggregateABI out;
    out.isAggregate          = param.isAggregate;
    out.isMemory             = param.isMemory;
    out.isNonTrivialForCalls = param.isNonTrivialForCalls;
    out.sizeBytes            = param.sizeBytes;
    out.alignBytes           = param.alignBytes;
    out.eightbyteCount       = param.eightbyteCount;
    out.eightbytes[0]        = param.eightbytes[0];
    out.eightbytes[1]        = param.eightbytes[1];
    return out;
}

uint64_t allocCoroSlot(CoroCtx& ctx, uint64_t sz)
{
    const uint64_t off = ctx.cursor;
    ctx.cursor += std::max<uint64_t>(8u, ((sz + 7u) / 8u) * 8u);
    return off;
}

int64_t newCoroState(CoroCtx& ctx)
{
    const int64_t id = static_cast<int64_t>(ctx.states.size());
    ctx.states.emplace_back();
    return id;
}

std::string resolveCoroMethodSym(const CoroCtx& ctx, const std::string& structName, const std::string& methodName)
{
    const std::string qName                                                  = structName + "::" + methodName;
    const std::unordered_map<std::string, std::string>::const_iterator symIt = ctx.module->mangledSymbols.find(qName);
    if (symIt != ctx.module->mangledSymbols.end()) {
        return symIt->second;
    }
    const compiler::parse::StructDecl* sd  = findStructDecl(*ctx.tu, structName);
    const compiler::parse::FunctionDecl* m = findCoroStructMethod(sd, methodName);
    if (m != nullptr) {
        return ctx.abi->mangleItaniumSymbol(*m);
    }
    return "";
}

const compiler::parse::FunctionDecl* emitCoroMethodCall(
    CoroCtx& ctx, const CoroCallTarget& target, CoroCallArgs extra, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const compiler::parse::StructDecl* sd      = findStructDecl(*ctx.tu, target.structName);
    const compiler::parse::FunctionDecl* mDecl = findCoroStructMethod(sd, target.methodName);
    const std::string sym                      = resolveCoroMethodSym(ctx, target.structName, target.methodName);
    if (sym.empty()) {
        return nullptr;
    }
    const compiler::parse::Type retRich = (mDecl != nullptr) ? mDecl->returnRichType : makeVoidType();
    std::unique_ptr<HIRCallExpr> call   = makeCall(sym, retRich);
    call->args.push_back(makeFramePtrAt(ctx.frameSlot, target.objOff));
    call->callArgABIs.push_back(SysVParamABI {});
    for (size_t idx = 0; idx < extra.exprs.size(); ++idx) {
        call->args.push_back(std::move(extra.exprs[idx]));
        if (idx < extra.abis.size()) {
            call->callArgABIs.push_back(extra.abis[idx]);
        } else {
            call->callArgABIs.push_back(SysVParamABI {});
        }
    }
    const SysVParamABI retABI = ctx.abi->classifySysVType(retRich, ctx.tu);
    call->callReturnABI       = toAggABI(retABI);
    finalizeCoroCall(ctx, std::move(call), target, retABI, out);
    return mDecl;
}

void emitCoroHandleArg(CoroCtx& ctx, LoweringState& ls, const compiler::parse::FunctionDecl* suspDecl,
    CoroCallArgs& callArgs, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    if ((suspDecl == nullptr) || suspDecl->params.empty()) {
        return;
    }
    const compiler::parse::Type& hType = suspDecl->params[0].richType;
    const SysVParamABI hAbi            = ctx.abi->classifySysVType(hType, ctx.tu);
    if (hAbi.isAggregate) {
        const uint32_t hSlot = ls.declareLocal("__coro_h_arg", hType);
        out.push_back(makeStmtExprStmt(
            makeStoreMem(makeAddrOfLocal(hSlot), makeFramePtrAt(ctx.frameSlot, 0u), makeStmtU64Type(), 8u)));
        callArgs.exprs.push_back(makeAddrOfLocal(hSlot));
        callArgs.abis.push_back(hAbi);
    } else {
        callArgs.exprs.push_back(makeFramePtrAt(ctx.frameSlot, 0u));
        callArgs.abis.push_back(hAbi);
    }
}

void emitCoroSymTransferResume(
    CoroCtx& ctx, LoweringState& ls, uint64_t nextHandleOff, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const compiler::parse::Type voidPtr = makeVoidPtrType();
    const uint32_t nextFrameLocal       = ls.declareLocal("__coro_sym_frame", voidPtr);
    const uint32_t nextFnLocal          = ls.declareLocal("__coro_sym_fn", voidPtr);
    std::unique_ptr<HIRExpr> loadFrame  = makeLoadMem(makeFramePtrAt(ctx.frameSlot, nextHandleOff), voidPtr, 8u, false);
    out.push_back(makeStmtExprStmt(makeAssignLocal(nextFrameLocal, std::move(loadFrame), voidPtr)));

    std::unique_ptr<HIRIfStmt> ifNonNull = std::make_unique<HIRIfStmt>();
    ifNonNull->condition                 = makeBinary(
        compiler::parse::BinaryOp::Ne, makeLocalRef(nextFrameLocal, voidPtr), makeI64Const(0), makeBoolType());
    std::unique_ptr<HIRExpr> loadFn = makeLoadMem(makeLocalRef(nextFrameLocal, voidPtr), voidPtr, 8u, false);
    ifNonNull->thenStmts.push_back(makeStmtExprStmt(makeAssignLocal(nextFnLocal, std::move(loadFn), voidPtr)));

    std::unique_ptr<HIRIfStmt> ifFnValid = std::make_unique<HIRIfStmt>();
    ifFnValid->condition                 = makeBinary(
        compiler::parse::BinaryOp::Ne, makeLocalRef(nextFnLocal, voidPtr), makeI64Const(0), makeBoolType());
    std::unique_ptr<HIRCallIndirectExpr> icall = std::make_unique<HIRCallIndirectExpr>();
    icall->type                                = compiler::parse::TypeKind::Void;
    icall->richType                            = makeVoidType();
    icall->calleeAddr                          = makeLocalRef(nextFnLocal, voidPtr);
    icall->args.push_back(makeLocalRef(nextFrameLocal, voidPtr));
    icall->callArgABIs.push_back(SysVParamABI {});
    ifFnValid->thenStmts.push_back(makeStmtExprStmt(std::move(icall)));
    ifNonNull->thenStmts.push_back(std::move(ifFnValid));
    out.push_back(std::move(ifNonNull));
}

/// @endcond

/**
 * @brief Copy an object into the frame in chunks of up to eight bytes.
 * @param ctx Coroutine lowering context.
 * @param srcPtrLocal Local index of the source pointer.
 * @param dstOff Destination offset in bytes.
 * @param byteSize Object size in bytes.
 * @param out Output statement list.
 * @satisfies REQ-CPP23-9.5.4-02-L11
 */
void copyPtrToFrameChunks(
    CoroCtx& ctx, uint32_t srcPtrLocal, uint64_t dstOff, uint64_t byteSize, std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const compiler::parse::Type voidPtr = makeVoidPtrType();
    uint64_t off                        = 0u;
    while (off < byteSize) {
        const uint64_t rem = byteSize - off;
        uint8_t chunk      = 1u;
        if (rem >= 8u) {
            chunk = 8u;
        } else if (rem >= 4u) {
            chunk = 4u;
        } else if (rem >= 2u) {
            chunk = 2u;
        } else {
            chunk = 1u;
        }
        std::unique_ptr<HIRExpr> loadAddr = makePtrPlusOffset(makeLocalRef(srcPtrLocal, voidPtr), off, voidPtr);
        std::unique_ptr<HIRExpr> ld       = makeLoadMem(std::move(loadAddr), makeStmtU64Type(), chunk, false);
        out.push_back(makeFrameStore(ctx.frameSlot, dstOff + off, std::move(ld), chunk));
        off += chunk;
    }
}

/**
 * @brief Evaluate the source address once and copy its object into the frame.
 * @param ctx Coroutine lowering context.
 * @param srcExpr Source address expression.
 * @param dstOff Destination offset in bytes.
 * @param byteSize Object size in bytes.
 * @param out Output statement list.
 * @satisfies REQ-CPP23-9.5.4-02-L11
 */
void storeStructExprToFrame(CoroCtx& ctx, std::unique_ptr<HIRExpr> srcExpr, uint64_t dstOff, uint64_t byteSize,
    std::vector<std::unique_ptr<HIRStmt>>& out)
{
    const compiler::parse::Type voidPtr = makeVoidPtrType();
    const uint32_t srcPtrLocal          = ctx.rs->declareLocal("__coro_op_ptr", voidPtr);
    out.push_back(makeStmtExprStmt(makeAssignLocal(srcPtrLocal, std::move(srcExpr), voidPtr)));
    copyPtrToFrameChunks(ctx, srcPtrLocal, dstOff, byteSize, out);
}

/**
 * @brief Store each explicit field value at its offset in the frame.
 * @param ctx Coroutine lowering context.
 * @param vSd Structure layout.
 * @param elems Field initialisers.
 * @param slotOff Frame slot offset in bytes.
 * @param curId Current state index.
 * @satisfies REQ-CPP23-9.5.4-02-L11
 */
void emitCoroStructFieldInits(CoroCtx& ctx, const compiler::parse::StructDecl* vSd,
    const std::vector<compiler::parse::Expr*>& elems, uint64_t slotOff, int64_t curId)
{
    std::vector<std::unique_ptr<HIRStmt>>& curStmts = ctx.states[static_cast<size_t>(curId)].stmts;
    for (size_t fi = 0u; (fi < elems.size()) && (fi < vSd->fields.size()); ++fi) {
        std::unique_ptr<HIRExpr> eVal = ctx.rs->lowerExpr(elems[fi]);
        if (eVal != nullptr) {
            const uint8_t fSz = static_cast<uint8_t>(std::max<uint64_t>(1u, vSd->fields[fi].type.scalarSizeBytes()));
            curStmts.push_back(
                makeFrameStore(ctx.frameSlot, slotOff + vSd->fields[fi].offsetBytes, std::move(eVal), fSz));
        }
    }
}

/**
 * @brief Initialise a structure in the coroutine frame.
 * @param ctx Coroutine lowering context.
 * @param vd Variable declaration.
 * @param slotOff Frame slot offset in bytes.
 * @param curId Current state index.
 * @satisfies REQ-CPP23-9.5.4-02-L11
 */
void initCoroStructVarDecl(CoroCtx& ctx, const compiler::parse::VarDeclStmt* vd, uint64_t slotOff, int64_t curId)
{
    std::vector<std::unique_ptr<HIRStmt>>& curStmts = ctx.states[static_cast<size_t>(curId)].stmts;
    const compiler::parse::StructDecl* vSd          = findStructDecl(*ctx.tu, vd->richType.structName);
    const uint64_t baseSz                           = (vSd != nullptr) ? std::max<uint64_t>(8u, vSd->sizeBytes) : 8u;
    const uint64_t vPad                             = ((baseSz + 7u) / 8u) * 8u;
    for (uint64_t off = 0u; off < vPad; off += 8u) {
        curStmts.push_back(makeFrameStore(ctx.frameSlot, slotOff + off, makeI64Const(0), 8u));
    }
    if (!vd->initValues.empty() && (vSd != nullptr)) {
        emitCoroStructFieldInits(ctx, vSd, vd->initValues, slotOff, curId);
        return;
    }
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(vd->initializer);
    if ((il != nullptr) && (vSd != nullptr)) {
        emitCoroStructFieldInits(ctx, vSd, il->elements, slotOff, curId);
        return;
    }
    std::unique_ptr<HIRExpr> srcExpr = ctx.rs->lowerExpr(vd->initializer);
    if (srcExpr != nullptr) {
        storeStructExprToFrame(ctx, std::move(srcExpr), slotOff, vPad, curStmts);
    }
}

/**
 * @brief Initialise an array in the coroutine frame.
 * @param ctx Coroutine lowering context.
 * @param vd Variable declaration.
 * @param slotOff Frame slot offset in bytes.
 * @param curId Current state index.
 * @satisfies REQ-CPP23-9.5.4-02-L11
 */
void initCoroArrayVarDecl(CoroCtx& ctx, const compiler::parse::VarDeclStmt* vd, uint64_t slotOff, int64_t curId)
{
    std::vector<std::unique_ptr<HIRStmt>>& curStmts = ctx.states[static_cast<size_t>(curId)].stmts;
    compiler::parse::Type elemT                     = vd->richType;
    elemT.arrayLength                               = 0u;
    elemT.isUnboundedArray                          = false;
    elemT.canonicalType                             = compiler::parse::QualType {};
    const uint64_t elemSz                           = std::max<uint64_t>(1u, ctx.rs->sizeOfType(elemT));
    const uint64_t totalSz                          = ((ctx.rs->sizeOfType(vd->richType) + 7u) / 8u) * 8u;
    for (uint64_t off = 0u; off < totalSz; off += 8u) {
        curStmts.push_back(makeFrameStore(ctx.frameSlot, slotOff + off, makeI64Const(0), 8u));
    }
    const size_t maxCount = (vd->richType.arrayLength != 0u) ? static_cast<size_t>(vd->richType.arrayLength) : SIZE_MAX;
    const auto* strLit    = dynamic_cast<const compiler::parse::StringLiteralExpr*>(vd->initializer);
    if ((strLit != nullptr) && (elemSz == 1u)) {
        const size_t copyLen = std::min<size_t>(strLit->value.size(), maxCount);
        for (size_t i = 0u; i < copyLen; ++i) {
            const int64_t ch = static_cast<int64_t>(static_cast<unsigned char>(strLit->value[i]));
            curStmts.push_back(makeFrameStore(ctx.frameSlot, slotOff + i, makeI64Const(ch), 1u));
        }
        return;
    }
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(vd->initializer);
    if (il != nullptr) {
        // Explicit brace-init list overrides initValues.
    }
    const std::vector<compiler::parse::Expr*>& vals = (il != nullptr) ? il->elements : vd->initValues;
    const size_t count                              = std::min<size_t>(vals.size(), maxCount);
    for (size_t idx = 0u; idx < count; ++idx) {
        if (vals[idx] == nullptr) {
            continue;
        }
        const uint64_t elemOff = slotOff + (static_cast<uint64_t>(idx) * elemSz);
        if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && !elemT.isPointer()) {
            storeStructExprToFrame(ctx, ctx.rs->lowerExpr(vals[idx]), elemOff, elemSz, curStmts);
        } else {
            const uint8_t sz             = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemSz)));
            std::unique_ptr<HIRExpr> val = ctx.rs->wrapImplicitCast(ctx.rs->lowerExpr(vals[idx]), elemT);
            curStmts.push_back(makeFrameStore(ctx.frameSlot, elemOff, std::move(val), sz));
        }
    }
}

} // namespace detail

} // namespace compiler::hir
