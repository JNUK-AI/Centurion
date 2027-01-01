/**
 * @file SemaConstEvalStmt.cpp
 * @brief ConstEvalVM statement, loop, range-for, switch, and structured-binding evaluation.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::asConstStmt;
using detail::findGotoTargetIndex;

/// @cond INTERNAL

bool ConstEvalVM::popAndDestroyScope(EvalFrame& frame)
{
    const std::vector<uint64_t> scopeIds = std::move(frame.scopeStack.back());
    frame.scopeStack.pop_back();
    return destroyScope(scopeIds, frame);
}

bool ConstEvalVM::evalCompoundStmt(const compiler::parse::CompoundStmt* blk, EvalFrame& frame, StmtContext& ctx)
{
    const bool pushScope = !blk->isTransparentScope;
    if (pushScope) {
        frame.scopeStack.emplace_back();
    }
    size_t idx = 0;
    while (idx < blk->statements.size()) {
        if (!evalStmt(blk->statements[idx], frame, ctx)) {
            return false;
        }
        if (ctx.flow == FlowState::Goto) {
            // [ISO/IEC 14882:2024 P2242R3] Resolve goto target labels in the active block.
            const size_t targetIdx = findGotoTargetIndex(blk, frame.gotoTarget);
            if (targetIdx == blk->statements.size()) {
                return pushScope ? popAndDestroyScope(frame) : true;
            }
            if (!tick()) {
                return false;
            }
            ctx.flow = FlowState::Normal;
            frame.gotoTarget.clear();
            idx = targetIdx;
            continue;
        }
        if (ctx.flow != FlowState::Normal) {
            return pushScope ? popAndDestroyScope(frame) : true;
        }
        ++idx;
    }
    return pushScope ? popAndDestroyScope(frame) : true;
}

bool ConstEvalVM::evalVarDeclStructFromInit(
    const compiler::parse::VarDeclStmt* vd, const ConstEvalLValue& objLV, uint64_t oid, EvalFrame& frame)
{
    if ((vd->resolvedDecl != nullptr) && vd->resolvedDecl->isConstructor) {
        return evalCtor(vd->resolvedDecl, objLV, { vd->initializer }, frame, false);
    }
    APValue rhs;
    if (!evalExpr(vd->initializer, frame, rhs)) {
        return false;
    }
    if (rhs.kind == APValueKind::Struct) {
        const uint64_t srcId = rhs.objectId;
        objects_[oid].value  = std::move(rhs);
        if (srcId != 0) {
            rebindPrvalueSelfPointers(objects_[oid].value, srcId, oid);
            objects_[oid].value.objectId = 0;
        }
        return true;
    }
    return (vd->resolvedDecl != nullptr) && evalCtor(vd->resolvedDecl, objLV, { vd->initializer }, frame, false);
}

bool ConstEvalVM::evalVarDeclStructDefault(const compiler::parse::StructDecl* sd, const compiler::parse::Type& declT,
    const ConstEvalLValue& objLV, uint64_t oid, EvalFrame& frame)
{
    compiler::parse::FunctionDecl* defCtor = findDefaultCtor(sd);
    if (defCtor != nullptr) {
        return evalCtor(defCtor, objLV, {}, frame, false);
    }
    if ((sd != nullptr) && (sd->defaultCtorDeleted || sd->hasUserDeclaredCtor)) {
        return false;
    }
    if (sd == nullptr) {
        return true;
    }
    constructingIds_.insert(oid);
    APValue initStruct = objects_[oid].value;
    const bool initOk  = applyDefaultMemberInits(declT, initStruct, frame, 0, &objLV);
    if (initOk) {
        objects_[oid].value = std::move(initStruct);
    }
    constructingIds_.erase(oid);
    return initOk;
}

bool isSingleSameStructVarInit(
    const std::vector<compiler::parse::Expr*>& initValues, const compiler::parse::Type& targetType)
{
    return (initValues.size() == 1u) && (initValues[0] != nullptr)
        && (initValues[0]->richType.base == compiler::parse::BaseTypeKind::Struct)
        && (initValues[0]->richType.structName == targetType.structName) && !initValues[0]->richType.isPointer();
}

bool ConstEvalVM::evalVarDeclStructInit(
    const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT, uint64_t oid, EvalFrame& frame)
{
    const ConstEvalLValue objLV { oid, {}, false };
    if (vd->initializer != nullptr) {
        return evalVarDeclStructFromInit(vd, objLV, oid, frame);
    }
    if (vd->resolvedDecl != nullptr) {
        return evalCtor(vd->resolvedDecl, objLV, vd->initValues, frame, false);
    }
    const compiler::parse::StructDecl* sd = findStruct(declT.structName);
    if (isSingleSameStructVarInit(vd->initValues, declT)) {
        APValue rhs;
        if (!evalExpr(vd->initValues[0], frame, rhs)) {
            return false;
        }
        if (rhs.kind == APValueKind::Struct) {
            const uint64_t srcId = rhs.objectId;
            objects_[oid].value  = std::move(rhs);
            if (srcId != 0) {
                rebindPrvalueSelfPointers(objects_[oid].value, srcId, oid);
                objects_[oid].value.objectId = 0;
            }
            return true;
        }
    }
    if (!vd->initValues.empty()) {
        APValue initStruct = objects_[oid].value;
        if (!applyAggregateInit(sd, declT, vd->initValues, frame, initStruct)) {
            return false;
        }
        objects_[oid].value = std::move(initStruct);
        return true;
    }
    return evalVarDeclStructDefault(sd, declT, objLV, oid, frame);
}

bool ConstEvalVM::evalVarDeclArrayInit(
    const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT, EvalFrame& frame)
{
    APValue arr = initDefaultValue(declT, !vd->initValues.empty() || (vd->initializer != nullptr));
    for (size_t i = 0; (i < vd->initValues.size()) && (i < arr.elements.size()); ++i) {
        if (!evalExpr(vd->initValues[i], frame, arr.elements[i])) {
            return false;
        }
    }
    if ((vd->initializer != nullptr) && !evalExpr(vd->initializer, frame, arr)) {
        return false;
    }
    AllocFlags flags;
    flags.isConst                = vd->isConstexpr || declT.isConst;
    flags.frameDepth             = frame.depth;
    const uint64_t oid           = allocateObject(std::move(arr), declT, flags);
    frame.localObjects[vd->name] = oid;
    frame.scopeStack.back().push_back(oid);
    return true;
}

bool ConstEvalVM::evalVarDeclLocalStruct(const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT,
    const AllocFlags& flags, EvalFrame& frame)
{
    const bool zeroDef = (vd->initializer == nullptr) && (vd->resolvedDecl == nullptr) && !vd->initValues.empty();
    const uint64_t oid = allocateObject(initDefaultValue(declT, zeroDef), declT, flags);
    if (!evalVarDeclStructInit(vd, declT, oid, frame)) {
        return false;
    }
    frame.localObjects[vd->name] = oid;
    frame.scopeStack.back().push_back(oid);
    return true;
}

bool ConstEvalVM::evalVarDeclLocalScalar(const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT,
    const AllocFlags& flags, EvalFrame& frame)
{
    APValue initVal = initDefaultValue(declT, false);
    compiler::parse::Expr* initExpr
        = (vd->initializer != nullptr) ? vd->initializer : (!vd->initValues.empty() ? vd->initValues[0] : nullptr);
    if (initExpr != nullptr) {
        if (!evalExpr(initExpr, frame, initVal) || !convertAPValue(initVal, declT, initVal)) {
            return false;
        }
    }
    const uint64_t oid           = allocateObject(std::move(initVal), declT, flags);
    frame.localObjects[vd->name] = oid;
    frame.scopeStack.back().push_back(oid);
    return true;
}

bool ConstEvalVM::evalVarDeclStmt(const compiler::parse::VarDeclStmt* vd, EvalFrame& frame)
{
    if ((vd->isStatic || vd->isThreadLocal) && !vd->isConstexpr) {
        // [ISO/IEC 14882:2024 P2647R1] Non-constexpr static/thread_local variables are invalid.
        return false;
    }
    const compiler::parse::Type declT = sema_.resolveType(vd->richType, sema_.activeNamespaces_);
    if (declT.isReference || declT.isRvalueRef) {
        ConstEvalLValue refLV;
        if ((vd->initializer == nullptr) || !resolveObjectOrTempLValue(vd->initializer, false, frame, refLV)) {
            return false;
        }
        frame.refBindings[vd->name] = refLV;
        return true;
    }
    if (declT.arrayLength > 0) {
        return evalVarDeclArrayInit(vd, declT, frame);
    }
    AllocFlags flags;
    flags.isConst    = vd->isConstexpr || declT.isConst;
    flags.frameDepth = frame.depth;
    if ((declT.base == compiler::parse::BaseTypeKind::Struct) && !declT.isPointer()) {
        return evalVarDeclLocalStruct(vd, declT, flags, frame);
    }
    return evalVarDeclLocalScalar(vd, declT, flags, frame);
}

bool ConstEvalVM::evalReturnStmt(const compiler::parse::ReturnStmt* rs, EvalFrame& frame, StmtContext& ctx)
{
    if (ctx.expectedRet.isReference || ctx.expectedRet.isRvalueRef) {
        ConstEvalLValue lv;
        if ((rs->value == nullptr) || !evalLValue(rs->value, frame, lv)) {
            return false;
        }
        if (ctx.outRetLVal != nullptr) {
            *ctx.outRetLVal = lv;
        }
        *ctx.outRet = APValue::makePointer(lv.objectId, lv.path, ctx.expectedRet);
        ctx.flow    = FlowState::Return;
        return true;
    }
    if (rs->value != nullptr) {
        if (!evalExpr(rs->value, frame, *ctx.outRet) || !convertAPValue(*ctx.outRet, ctx.expectedRet, *ctx.outRet)) {
            return false;
        }
    } else {
        *ctx.outRet = APValue::makeVoid();
    }
    ctx.flow = FlowState::Return;
    return true;
}

bool ConstEvalVM::evalExprStmt(const compiler::parse::ExprStmt* es, EvalFrame& frame)
{
    if (es->expr == nullptr) {
        return true;
    }
    APValue dummy;
    if (!evalExpr(es->expr, frame, dummy)) {
        return false;
    }
    if ((dummy.kind == APValueKind::Struct) && isPrvalueExpr(es->expr)) {
        AllocFlags tmpFlags;
        tmpFlags.frameDepth             = frame.depth;
        const compiler::parse::Type dTy = dummy.valueType;
        const uint64_t tmpId            = allocateObject(std::move(dummy), dTy, tmpFlags);
        return destroyObject(tmpId, frame);
    }
    return true;
}

bool ConstEvalVM::evalIfStmt(const compiler::parse::IfStmt* ifs, EvalFrame& frame, StmtContext& ctx)
{
    frame.scopeStack.emplace_back();
    if ((ifs->init != nullptr) && !evalStmt(ifs->init, frame, ctx)) {
        popAndDestroyScope(frame);
        return false;
    }
    APValue condVal;
    bool condBool     = false;
    const bool condOk = evalExpr(ifs->condition, frame, condVal) && condVal.toBool(condBool);
    bool branchOk     = condOk;
    if (condOk) {
        if (condBool) {
            branchOk = evalStmt(ifs->thenBranch, frame, ctx);
        } else if (ifs->elseBranch != nullptr) {
            branchOk = evalStmt(ifs->elseBranch, frame, ctx);
        } else {
            // No else branch present.
        }
    }
    return popAndDestroyScope(frame) && branchOk;
}

bool ConstEvalVM::evalWhileStmt(const compiler::parse::WhileStmt* ws, EvalFrame& frame, StmtContext& ctx)
{
    while (tick()) {
        APValue condV;
        bool condB = false;
        if (!evalExpr(ws->condition, frame, condV) || !condV.toBool(condB)) {
            return false;
        }
        if (!condB) {
            return true;
        }
        if (!evalStmt(ws->body, frame, ctx)) {
            return false;
        }
        if (ctx.flow == FlowState::Return) {
            return true;
        }
        if (ctx.flow == FlowState::Break) {
            ctx.flow = FlowState::Normal;
            return true;
        }
        ctx.flow = FlowState::Normal;
    }
    return false;
}

bool ConstEvalVM::evalDoWhileStmt(const compiler::parse::DoWhileStmt* dws, EvalFrame& frame, StmtContext& ctx)
{
    while (tick()) {
        if (!evalStmt(dws->body, frame, ctx)) {
            return false;
        }
        if (ctx.flow == FlowState::Return) {
            return true;
        }
        if (ctx.flow == FlowState::Break) {
            ctx.flow = FlowState::Normal;
            return true;
        }
        ctx.flow = FlowState::Normal;
        APValue condV;
        bool condB = false;
        if (!evalExpr(dws->condition, frame, condV) || !condV.toBool(condB)) {
            return false;
        }
        if (!condB) {
            return true;
        }
    }
    return false;
}

bool ConstEvalVM::checkOptionalCondition(compiler::parse::Expr* cond, EvalFrame& frame, bool& outTrue)
{
    if (cond == nullptr) {
        outTrue = true;
        return true;
    }
    APValue condV;
    return evalExpr(cond, frame, condV) && condV.toBool(outTrue);
}

bool ConstEvalVM::stepForIteration(
    const compiler::parse::ForStmt* fs, EvalFrame& frame, StmtContext& ctx, bool& outDone)
{
    outDone    = false;
    bool condB = true;
    if (!checkOptionalCondition(fs->condition, frame, condB)) {
        return false;
    }
    if (!condB) {
        outDone = true;
        return true;
    }
    if (!evalStmt(fs->body, frame, ctx)) {
        return false;
    }
    if (ctx.flow == FlowState::Return) {
        outDone = true;
        return true;
    }
    if (ctx.flow == FlowState::Break) {
        ctx.flow = FlowState::Normal;
        outDone  = true;
        return true;
    }
    ctx.flow = FlowState::Normal;
    APValue dummy;
    return (fs->increment == nullptr) || evalExpr(fs->increment, frame, dummy);
}

bool ConstEvalVM::evalForStmt(const compiler::parse::ForStmt* fs, EvalFrame& frame, StmtContext& ctx)
{
    frame.scopeStack.emplace_back();
    bool ok   = (fs->init == nullptr) || evalStmt(fs->init, frame, ctx);
    bool done = false;
    while (ok && !done && (ctx.flow == FlowState::Normal) && tick()) {
        ok = stepForIteration(fs, frame, ctx, done);
    }
    if (ok && (steps_ > kMaxSteps)) {
        ok = false;
    }
    return popAndDestroyScope(frame) && ok;
}

bool ConstEvalVM::callRangeMethod(
    const std::string& sym, const ConstEvalLValue& rangeLV, EvalFrame& frame, APValue& outVal)
{
    const decltype((sema_.functions_).end()) it = sema_.functions_.find(sym);
    if (it == sema_.functions_.end()) {
        return false;
    }
    const std::vector<compiler::parse::Expr*> noArgs;
    const CallArgs args { it->second.decl, &rangeLV, &noArgs, nullptr };
    return evalCall(args, frame, outVal);
}

bool ConstEvalVM::resolveCustomRangeBounds(const compiler::parse::RangeForStmt* rfs, const ConstEvalLValue& rangeLV,
    EvalFrame& frame, APValue& beginPtr, APValue& endPtr)
{
    const std::string& bName = rfs->hasDataSize ? rfs->dataCallee : rfs->beginCallee;
    if (!callRangeMethod(bName, rangeLV, frame, beginPtr)) {
        return false;
    }
    if (rfs->hasDataSize) {
        APValue sizeV;
        return callRangeMethod(rfs->sizeCallee, rangeLV, frame, sizeV) && (sizeV.kind == APValueKind::Int)
            && offsetPointer(beginPtr, sizeV.intVal, endPtr);
    }
    return callRangeMethod(rfs->endCallee, rangeLV, frame, endPtr);
}

bool ConstEvalVM::resolveRangeBounds(
    const compiler::parse::RangeForStmt* rfs, EvalFrame& frame, APValue& beginPtr, APValue& endPtr)
{
    ConstEvalLValue rangeLV;
    if (!resolveObjectOrTempLValue(rfs->rangeExpr, false, frame, rangeLV)) {
        return false;
    }
    if (rfs->hasBeginEnd || rfs->hasDataSize) {
        return resolveCustomRangeBounds(rfs, rangeLV, frame, beginPtr, endPtr);
    }
    APValue rangeVal;
    if (!readLValue(rangeLV, rangeVal) || (rangeVal.kind != APValueKind::Array)) {
        return false;
    }
    compiler::parse::Type ptrT = rfs->elemType;
    ptrT.pointerDepth          = 1;
    auto bPath                 = rangeLV.path;
    bPath.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
    auto ePath = rangeLV.path;
    ePath.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, rangeVal.elements.size(), "" });
    beginPtr = APValue::makePointer(rangeLV.objectId, std::move(bPath), ptrT);
    endPtr   = APValue::makePointer(rangeLV.objectId, std::move(ePath), ptrT);
    return true;
}

bool ConstEvalVM::evalRangeForIteration(
    const compiler::parse::RangeForStmt* rfs, const APValue& curPtr, EvalFrame& frame, StmtContext& ctx)
{
    const ConstEvalLValue elemLV { curPtr.objectId, curPtr.path, false };
    frame.scopeStack.emplace_back();
    bool ok = true;
    if (rfs->isRef) {
        frame.refBindings[rfs->varName] = elemLV;
    } else {
        APValue elemVal;
        if (!readLValue(elemLV, elemVal)) {
            ok = false;
        } else {
            AllocFlags flags;
            flags.frameDepth                 = frame.depth;
            const uint64_t vid               = allocateObject(std::move(elemVal), rfs->varType, flags);
            frame.localObjects[rfs->varName] = vid;
            frame.scopeStack.back().push_back(vid);
        }
    }
    if (ok && !evalStmt(rfs->body, frame, ctx)) {
        ok = false;
    }
    return popAndDestroyScope(frame) && ok;
}

bool ConstEvalVM::evalRangeForStmt(const compiler::parse::RangeForStmt* rfs, EvalFrame& frame, StmtContext& ctx)
{
    frame.scopeStack.emplace_back();
    APValue beginPtr;
    APValue endPtr;
    bool ok = ((rfs->init == nullptr) || evalStmt(rfs->init, frame, ctx))
        && resolveRangeBounds(rfs, frame, beginPtr, endPtr);
    APValue curPtr = beginPtr;
    while (ok && (ctx.flow == FlowState::Normal)) {
        APValue eqV;
        const bool hasMore = applyBinaryValues(compiler::parse::BinaryOp::Ne, curPtr, endPtr,
                                 compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool), eqV)
            && (eqV.intVal != 0);
        if (!hasMore) {
            break;
        }
        if (!evalRangeForIteration(rfs, curPtr, frame, ctx)) {
            ok = false;
            break;
        }
        if (ctx.flow == FlowState::Return) {
            break;
        }
        if (ctx.flow == FlowState::Break) {
            ctx.flow = FlowState::Normal;
            break;
        }
        ctx.flow = FlowState::Normal;
        if (!offsetPointer(curPtr, 1, curPtr)) {
            ok = false;
            break;
        }
    }
    return popAndDestroyScope(frame) && ok;
}

bool ConstEvalVM::evalSwitchBody(
    const compiler::parse::SwitchStmt* sw, int64_t condInt, EvalFrame& frame, StmtContext& ctx)
{
    size_t matchIdx   = sw->cases.size();
    size_t defaultIdx = sw->cases.size();
    for (size_t i = 0; i < sw->cases.size(); ++i) {
        if (sw->cases[i].isDefault) {
            defaultIdx = i;
        } else if (sw->cases[i].evaluatedValue == condInt) {
            matchIdx = i;
            break;
        } else {
            // Non-matching case label.
        }
    }
    if (matchIdx == sw->cases.size()) {
        matchIdx = defaultIdx;
    }
    for (size_t i = matchIdx; (i < sw->cases.size()) && (ctx.flow == FlowState::Normal); ++i) {
        for (const compiler::parse::Stmt* cs : sw->cases[i].body) {
            if (!evalStmt(cs, frame, ctx)) {
                return false;
            }
            if (ctx.flow != FlowState::Normal) {
                break;
            }
        }
    }
    if (ctx.flow == FlowState::Break) {
        ctx.flow = FlowState::Normal;
    }
    return true;
}

bool ConstEvalVM::evalSwitchStmt(const compiler::parse::SwitchStmt* sw, EvalFrame& frame, StmtContext& ctx)
{
    frame.scopeStack.emplace_back();
    APValue condV;
    int64_t condInt = 0;
    const bool ok   = ((sw->init == nullptr) || evalStmt(sw->init, frame, ctx)) && evalExpr(sw->condition, frame, condV)
        && condV.toInt64(condInt) && evalSwitchBody(sw, condInt, frame, ctx);
    return popAndDestroyScope(frame) && ok;
}

bool ConstEvalVM::evalStructuredBindingStmt(const compiler::parse::StructuredBindingStmt* sb, EvalFrame& frame)
{
    APValue srcV;
    if (!evalExpr(sb->initializer, frame, srcV)) {
        return false;
    }
    AllocFlags flags;
    flags.frameDepth = frame.depth;
    if (srcV.kind == APValueKind::Array) {
        for (size_t i = 0; (i < sb->names.size()) && (i < srcV.elements.size()); ++i) {
            const compiler::parse::Type elemT = srcV.elements[i].valueType;
            const uint64_t oid                = allocateObject(srcV.elements[i], elemT, flags);
            frame.localObjects[sb->names[i]]  = oid;
            frame.scopeStack.back().push_back(oid);
        }
        return true;
    }
    if (srcV.kind == APValueKind::Struct) {
        const compiler::parse::StructDecl* sd = findStruct(srcV.valueType.structName);
        if (sd != nullptr) {
            for (size_t i = 0; (i < sb->names.size()) && (i < sd->fields.size()); ++i) {
                const decltype((srcV.fields).end()) fit = srcV.fields.find(sd->fields[i].name);
                if (fit == srcV.fields.end()) {
                    return false;
                }
                const uint64_t oid               = allocateObject(fit->second, sd->fields[i].type, flags);
                frame.localObjects[sb->names[i]] = oid;
                frame.scopeStack.back().push_back(oid);
            }
            return true;
        }
    }
    return false;
}

bool ConstEvalVM::tryEvalDeclOrSimpleStmt(
    const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx, bool& handled)
{
    handled                                  = true;
    const compiler::parse::CompoundStmt* blk = asConstStmt<compiler::parse::CompoundStmt>(stmt);
    if (blk != nullptr) {
        return evalCompoundStmt(blk, frame, ctx);
    }
    const compiler::parse::VarDeclStmt* vd = asConstStmt<compiler::parse::VarDeclStmt>(stmt);
    if (vd != nullptr) {
        return evalVarDeclStmt(vd, frame);
    }
    const compiler::parse::ReturnStmt* rs = asConstStmt<compiler::parse::ReturnStmt>(stmt);
    if (rs != nullptr) {
        return evalReturnStmt(rs, frame, ctx);
    }
    const compiler::parse::ExprStmt* es = asConstStmt<compiler::parse::ExprStmt>(stmt);
    if (es != nullptr) {
        return evalExprStmt(es, frame);
    }
    const compiler::parse::StructuredBindingStmt* sb = asConstStmt<compiler::parse::StructuredBindingStmt>(stmt);
    if (sb != nullptr) {
        return evalStructuredBindingStmt(sb, frame);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::tryEvalLoopStmt(const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx, bool& handled)
{
    handled                            = true;
    const compiler::parse::IfStmt* ifs = asConstStmt<compiler::parse::IfStmt>(stmt);
    if (ifs != nullptr) {
        return evalIfStmt(ifs, frame, ctx);
    }
    const compiler::parse::IfConstevalStmt* ic = asConstStmt<compiler::parse::IfConstevalStmt>(stmt);
    if (ic != nullptr) {
        const compiler::parse::Stmt* chosen = ic->isNegated ? ic->runtimeBranch : ic->constevalBranch;
        return (chosen == nullptr) || evalStmt(chosen, frame, ctx);
    }
    const compiler::parse::WhileStmt* ws = asConstStmt<compiler::parse::WhileStmt>(stmt);
    if (ws != nullptr) {
        return evalWhileStmt(ws, frame, ctx);
    }
    const compiler::parse::DoWhileStmt* dws = asConstStmt<compiler::parse::DoWhileStmt>(stmt);
    if (dws != nullptr) {
        return evalDoWhileStmt(dws, frame, ctx);
    }
    const compiler::parse::ForStmt* fs = asConstStmt<compiler::parse::ForStmt>(stmt);
    if (fs != nullptr) {
        return evalForStmt(fs, frame, ctx);
    }
    const compiler::parse::RangeForStmt* rfs = asConstStmt<compiler::parse::RangeForStmt>(stmt);
    if (rfs != nullptr) {
        return evalRangeForStmt(rfs, frame, ctx);
    }
    const compiler::parse::SwitchStmt* sw = asConstStmt<compiler::parse::SwitchStmt>(stmt);
    if (sw != nullptr) {
        return evalSwitchStmt(sw, frame, ctx);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::tryEvalControlStmt(
    const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx, bool& handled)
{
    handled                             = true;
    const compiler::parse::GotoStmt* gs = asConstStmt<compiler::parse::GotoStmt>(stmt);
    if (gs != nullptr) {
        ctx.flow         = FlowState::Goto;
        frame.gotoTarget = gs->targetLabel;
        return true;
    }
    const compiler::parse::LabelStmt* lbl = asConstStmt<compiler::parse::LabelStmt>(stmt);
    if (lbl != nullptr) {
        // [ISO/IEC 14882:2024 P2242R3] Labels are permitted in constexpr functions; evaluate body statement.
        return evalStmt(lbl->stmt, frame, ctx);
    }
    const compiler::parse::StaticAssertDecl* sa = asConstStmt<compiler::parse::StaticAssertDecl>(stmt);
    if (sa != nullptr) {
        APValue condV;
        bool b = false;
        return evalExpr(sa->condition, frame, condV) && condV.toBool(b) && b;
    }
    const compiler::parse::AssumeStmt* as = asConstStmt<compiler::parse::AssumeStmt>(stmt);
    if (as != nullptr) {
        APValue condV;
        bool b = false;
        return evalExpr(as->condition, frame, condV) && condV.toBool(b) && b;
    }
    if (asConstStmt<compiler::parse::UsingDecl>(stmt) != nullptr) {
        return true;
    }
    if (asConstStmt<compiler::parse::BreakStmt>(stmt) != nullptr) {
        ctx.flow = FlowState::Break;
        return true;
    }
    if (asConstStmt<compiler::parse::ContinueStmt>(stmt) != nullptr) {
        ctx.flow = FlowState::Continue;
        return true;
    }
    handled = false;
    return false;
}

bool ConstEvalVM::evalStmt(const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx)
{
    if ((stmt == nullptr) || !tick()) {
        return stmt == nullptr;
    }
    bool handled = false;
    bool ok      = tryEvalDeclOrSimpleStmt(stmt, frame, ctx, handled);
    if (handled) {
        return ok;
    }
    ok = tryEvalLoopStmt(stmt, frame, ctx, handled);
    if (handled) {
        return ok;
    }
    ok = tryEvalControlStmt(stmt, frame, ctx, handled);
    return handled && ok;
}

/// @endcond

} // namespace compiler::sema
