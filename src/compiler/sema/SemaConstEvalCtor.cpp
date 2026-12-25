/**
 * @file SemaConstEvalCtor.cpp
 * @brief ConstEvalVM constructor member initialisation and function call execution.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::memberLeafName;
using detail::returnsReference;

/// @cond INTERNAL

bool ConstEvalVM::evalDefaultedCtor(const compiler::parse::StructDecl* sd, const ConstEvalLValue& dstLVal,
    const std::vector<compiler::parse::Expr*>& argExprs, EvalFrame& callerFrame)
{
    if (sd == nullptr) {
        return true;
    }
    if (argExprs.size() == 1) {
        APValue rhs;
        APValue* dstPtr = nullptr;
        if (!evalExpr(argExprs[0], callerFrame, rhs) || (rhs.kind != APValueKind::Struct)
            || !resolvePath(dstLVal, true, dstPtr)) {
            return false;
        }
        const std::string savedDyn = dstPtr->dynamicStructName;
        dstPtr->fields             = rhs.fields;
        dstPtr->activeUnionMember  = rhs.activeUnionMember;
        if (!savedDyn.empty()) {
            dstPtr->dynamicStructName = savedDyn;
        }
        return true;
    }
    EvalFrame defFrame;
    defFrame.depth             = callerFrame.depth + 1;
    defFrame.thisLVal          = dstLVal;
    defFrame.currentStructName = sd->qualifiedName;
    defFrame.scopeStack.emplace_back();
    for (const compiler::parse::StructField& f : sd->fields) {
        if (f.defaultInit == nullptr) {
            continue;
        }
        APValue fv;
        ConstEvalLValue fLV = dstLVal;
        fLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, f.name });
        if (!evalFieldDefaultInit(f, defFrame, fv) || !writeLValue(fLV, fv)) {
            return false;
        }
    }
    return destroyScope(defFrame.scopeStack.back(), defFrame);
}

bool ConstEvalVM::bindFunctionParams(const compiler::parse::FunctionDecl* fn,
    const std::vector<compiler::parse::Expr*>& argExprs, EvalFrame& callerFrame, EvalFrame& calleeFrame)
{
    for (size_t i = 0; i < fn->params.size(); ++i) {
        const bool isDefaultArg        = (i >= argExprs.size());
        compiler::parse::Expr* argExpr = isDefaultArg ? fn->params[i].defaultValue : argExprs[i];
        if (argExpr == nullptr) {
            return false;
        }
        RestoreNs nsGuard { sema_.activeNamespaces_, sema_.activeNamespaces_ };
        if (isDefaultArg && !fn->scopeNamespaces.empty()) {
            sema_.activeNamespaces_ = fn->scopeNamespaces;
        }
        if (fn->params[i].richType.isReference || fn->params[i].richType.isRvalueRef) {
            ConstEvalLValue argLV;
            if (!resolveObjectOrTempLValue(argExpr, false, callerFrame, argLV)) {
                return false;
            }
            calleeFrame.refBindings[fn->params[i].name] = argLV;
        } else {
            APValue argVal;
            if (!evalExpr(argExpr, callerFrame, argVal) || !convertAPValue(argVal, fn->params[i].richType, argVal)) {
                return false;
            }
            AllocFlags flags;
            flags.frameDepth   = calleeFrame.depth;
            const uint64_t pid = allocateObject(std::move(argVal), fn->params[i].richType, flags);
            calleeFrame.localObjects[fn->params[i].name] = pid;
            calleeFrame.scopeStack.back().push_back(pid);
        }
    }
    return true;
}

const compiler::parse::StructDecl* ConstEvalVM::findBaseMatch(
    const compiler::parse::StructDecl* sd, const std::string& memberName) const
{
    if (sd == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
        if ((bs.baseName == memberName) || (memberLeafName(bs.baseName) == memberName)) {
            return findStruct(bs.baseName);
        }
    }
    return nullptr;
}

compiler::parse::FunctionDecl* ConstEvalVM::findCtorByArgCount(const std::string& qualName, size_t argCount) const
{
    const decltype((sema_.overloads_).end()) ovIt = sema_.overloads_.find(qualName + "::__ctor");
    if (ovIt == sema_.overloads_.end()) {
        return nullptr;
    }
    for (const Sema::FunctionSignature& sig : ovIt->second) {
        if ((sig.decl != nullptr) && !sig.decl->isDeleted && (sig.decl->params.size() == argCount)) {
            return sig.decl;
        }
    }
    return nullptr;
}

std::vector<compiler::parse::Expr*> ConstEvalVM::memberInitArgs(const compiler::parse::MemberInit& mi)
{
    if (!mi.args.empty()) {
        return mi.args;
    }
    if (mi.value != nullptr) {
        return std::vector<compiler::parse::Expr*> { mi.value };
    }
    return {};
}

bool ConstEvalVM::initStructFieldMember(const compiler::parse::Type& fldType, const compiler::parse::MemberInit& mi,
    const ConstEvalLValue& memLV, EvalFrame& ctorFrame, bool& handled)
{
    handled                                           = true;
    const std::vector<compiler::parse::Expr*> memArgs = memberInitArgs(mi);
    if (memArgs.size() == 1) {
        APValue argV;
        if (evalExpr(memArgs[0], ctorFrame, argV) && (argV.kind == APValueKind::Struct)) {
            return writeLValue(memLV, argV);
        }
    }
    const compiler::parse::StructDecl* fsd = findStruct(fldType.structName);
    compiler::parse::FunctionDecl* fCtor
        = (fsd != nullptr) ? findCtorByArgCount(fsd->qualifiedName, memArgs.size()) : nullptr;
    if (fCtor != nullptr) {
        return evalCtor(fCtor, memLV, memArgs, ctorFrame, false);
    }
    handled = false;
    return false;
}

compiler::parse::Type ConstEvalVM::lookupStructFieldType(
    const compiler::parse::StructDecl* sd, const std::string& fieldName)
{
    if (sd != nullptr) {
        for (const compiler::parse::StructField& sf : sd->fields) {
            if (sf.name == fieldName) {
                return sf.type;
            }
        }
    }
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
}

bool ConstEvalVM::initCtorRefField(const compiler::parse::Type& fldType, compiler::parse::Expr* refExpr,
    const ConstEvalLValue& memLV, EvalFrame& ctorFrame)
{
    ConstEvalLValue refLV;
    if (!evalLValue(refExpr, ctorFrame, refLV)) {
        return false;
    }
    APValue ptrV = APValue::makePointer(refLV.objectId, refLV.path, fldType);
    stampGlobalPointer(ptrV);
    return writeLValue(memLV, ptrV);
}

compiler::parse::Expr* ConstEvalVM::firstMemberInitExpr(const compiler::parse::MemberInit& mi)
{
    if (mi.value != nullptr) {
        return mi.value;
    }
    return mi.args.empty() ? nullptr : mi.args[0];
}

bool ConstEvalVM::initCtorFieldValue(const compiler::parse::Type& fldType, const compiler::parse::MemberInit& mi,
    const ConstEvalLValue& memLV, EvalFrame& ctorFrame)
{
    if ((fldType.isReference || fldType.isRvalueRef) && (mi.value != nullptr)) {
        return initCtorRefField(fldType, mi.value, memLV, ctorFrame);
    }
    if ((fldType.base == compiler::parse::BaseTypeKind::Struct) && !fldType.isPointer()) {
        bool handled  = false;
        const bool ok = initStructFieldMember(fldType, mi, memLV, ctorFrame, handled);
        if (handled) {
            return ok;
        }
    }
    if (fldType.isArray() && mi.args.empty()) {
        return writeLValue(memLV, initDefaultValue(fldType, true));
    }
    compiler::parse::Expr* valExpr = firstMemberInitExpr(mi);
    if (valExpr == nullptr) {
        return writeLValue(memLV, initDefaultValue(fldType, true));
    }
    APValue val;
    return evalExpr(valExpr, ctorFrame, val) && writeLValue(memLV, val);
}

bool ConstEvalVM::initOneCtorMember(const compiler::parse::StructDecl* sd, const compiler::parse::MemberInit& mi,
    const ConstEvalLValue& dstLVal, EvalFrame& ctorFrame, std::unordered_set<std::string>& initializedMembers)
{
    const compiler::parse::StructDecl* baseMatch = findBaseMatch(sd, mi.memberName);
    if (baseMatch != nullptr) {
        const std::vector<compiler::parse::Expr*> baseArgs = memberInitArgs(mi);
        compiler::parse::FunctionDecl* baseCtor = findCtorByArgCount(baseMatch->qualifiedName, baseArgs.size());
        return (baseCtor == nullptr) || evalCtor(baseCtor, dstLVal, baseArgs, ctorFrame, true);
    }
    initializedMembers.insert(mi.memberName);
    ConstEvalLValue memLV = dstLVal;
    memLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, mi.memberName });
    const compiler::parse::Type fldType = lookupStructFieldType(sd, mi.memberName);
    return initCtorFieldValue(fldType, mi, memLV, ctorFrame);
}

bool ConstEvalVM::initCtorMembers(const compiler::parse::FunctionDecl* ctor, const compiler::parse::StructDecl* sd,
    const ConstEvalLValue& dstLVal, EvalFrame& ctorFrame, bool isBaseSubobject)
{
    if (ctor->isDelegatingCtor && (ctor->delegatingTargetDecl != nullptr)) {
        const std::vector<compiler::parse::Expr*> delegArgs
            = ctor->memberInits.empty() ? std::vector<compiler::parse::Expr*> {} : memberInitArgs(ctor->memberInits[0]);
        return evalCtor(ctor->delegatingTargetDecl, dstLVal, delegArgs, ctorFrame, isBaseSubobject);
    }
    std::unordered_set<std::string> initializedMembers;
    for (const compiler::parse::MemberInit& mi : ctor->memberInits) {
        if (!initOneCtorMember(sd, mi, dstLVal, ctorFrame, initializedMembers)) {
            return false;
        }
    }
    if (sd == nullptr) {
        return true;
    }
    const size_t ownFieldEnd = std::min(sd->ownFieldEndIndex, sd->fields.size());
    for (size_t fi = sd->ownFieldStartIndex; fi < ownFieldEnd; ++fi) {
        const compiler::parse::StructField& f = sd->fields[fi];
        if ((f.defaultInit == nullptr) || initializedMembers.contains(f.name)) {
            continue;
        }
        APValue fv;
        ConstEvalLValue memLV = dstLVal;
        memLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, f.name });
        if (!evalFieldDefaultInit(f, ctorFrame, fv) || !writeLValue(memLV, fv)) {
            return false;
        }
    }
    return true;
}

bool ConstEvalVM::canExecuteCtor(compiler::parse::FunctionDecl* ctor, const ConstEvalLValue& dstLVal, size_t argCount)
{
    if ((ctor == nullptr) || (callDepth_ >= kMaxCallDepth) || !tick() || ctor->isDeleted) {
        return false;
    }
    if (!ctor->isConstexpr && !ctor->isConsteval && !ctor->isDefaulted) {
        return false;
    }
    if (!ensureAnalyzed(ctor) || (argCount > ctor->params.size())) {
        return false;
    }
    return (dstLVal.objectId != 0) && (dstLVal.objectId < objects_.size()) && objects_[dstLVal.objectId].isAlive;
}

void ConstEvalVM::stampDynamicStructName(const ConstEvalLValue& dstLVal, const compiler::parse::StructDecl* sd)
{
    if (sd == nullptr) {
        return;
    }
    APValue* objPtr = nullptr;
    if (resolvePath(dstLVal, true, objPtr) && (objPtr->kind == APValueKind::Struct)) {
        objPtr->dynamicStructName = sd->qualifiedName;
    }
}

bool ConstEvalVM::evalCtor(compiler::parse::FunctionDecl* ctor, const ConstEvalLValue& dstLVal,
    const std::vector<compiler::parse::Expr*>& argExprs, EvalFrame& callerFrame, bool isBaseSubobject)
{
    if (!canExecuteCtor(ctor, dstLVal, argExprs.size())) {
        return false;
    }
    const bool wasConstructing = !constructingIds_.insert(dstLVal.objectId).second;
    ScopedConstructFlag constructGuard { constructingIds_, dstLVal.objectId, wasConstructing };
    const compiler::parse::StructDecl* sd = findStruct(ctor->ownerStruct);
    if (!isBaseSubobject) {
        stampDynamicStructName(dstLVal, sd);
    }
    if (ctor->isDefaulted && (ctor->body == nullptr)) {
        return evalDefaultedCtor(sd, dstLVal, argExprs, callerFrame);
    }
    EvalFrame ctorFrame;
    ctorFrame.depth             = callerFrame.depth + 1;
    ctorFrame.thisLVal          = dstLVal;
    ctorFrame.currentStructName = ctor->ownerStruct;
    ctorFrame.scopeStack.emplace_back();
    ++callDepth_;
    ScopedCallDepth depthGuard { callDepth_ };
    if (!bindFunctionParams(ctor, argExprs, callerFrame, ctorFrame)
        || !initCtorMembers(ctor, sd, dstLVal, ctorFrame, isBaseSubobject)) {
        return false;
    }
    if (ctor->body != nullptr) {
        APValue dummyRet;
        ConstEvalLValue dummyRetLV;
        StmtContext sctx { &dummyRet, &dummyRetLV,
            compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void) };
        if (!evalStmt(ctor->body, ctorFrame, sctx)) {
            return false;
        }
    }
    return destroyScope(ctorFrame.scopeStack.back(), ctorFrame);
}

bool ConstEvalVM::evalDefaultedCopyAssign(const CallArgs& req, EvalFrame& callerFrame, APValue& outRet)
{
    APValue rhs;
    APValue* dstPtr = nullptr;
    if (!evalExpr((*req.argExprs)[0], callerFrame, rhs) || (rhs.kind != APValueKind::Struct)
        || !resolvePath(*req.thisLVal, true, dstPtr)) {
        return false;
    }
    const std::string savedDyn = dstPtr->dynamicStructName;
    dstPtr->fields             = rhs.fields;
    dstPtr->activeUnionMember  = rhs.activeUnionMember;
    if (!savedDyn.empty()) {
        dstPtr->dynamicStructName = savedDyn;
    }
    if (returnsReference(req.fn) && (req.outRetLVal != nullptr)) {
        *req.outRetLVal = *req.thisLVal;
        outRet          = APValue::makePointer(req.thisLVal->objectId, req.thisLVal->path, req.fn->returnRichType);
    } else {
        outRet = APValue::makeVoid();
    }
    return true;
}

bool ConstEvalVM::canExecuteCall(compiler::parse::FunctionDecl* fn, size_t argCount)
{
    if ((fn == nullptr) || (callDepth_ >= kMaxCallDepth) || !tick()) {
        return false;
    }
    if (fn->isPureVirtual || fn->isDeleted) {
        return false;
    }
    if (!fn->isConstexpr && !fn->isConsteval && !fn->isDefaulted) {
        return false;
    }
    return ensureAnalyzed(fn) && (argCount <= fn->params.size());
}

bool ConstEvalVM::finalizeCallReturn(const compiler::parse::Type& retType, FlowState flow, APValue& outRet)
{
    const bool isVoid = (retType.base == compiler::parse::BaseTypeKind::Void) && !retType.isPointer();
    if (flow != FlowState::Return) {
        if (!isVoid) {
            return false;
        }
        outRet = APValue::makeVoid();
        return true;
    }
    if (isVoid) {
        outRet = APValue::makeVoid();
    }
    return true;
}

bool ConstEvalVM::evalCall(const CallArgs& req, EvalFrame& callerFrame, APValue& outRet)
{
    compiler::parse::FunctionDecl* fn = req.fn;
    if (!canExecuteCall(fn, req.argExprs->size())) {
        return false;
    }
    const bool isDefaultAssign = fn->isDefaulted && (fn->body == nullptr) && (fn->name == "operator=")
        && (req.thisLVal != nullptr) && (req.argExprs->size() == 1);
    if (isDefaultAssign) {
        return evalDefaultedCopyAssign(req, callerFrame, outRet);
    }
    if (fn->body == nullptr) {
        return false;
    }
    EvalFrame calleeFrame;
    calleeFrame.depth = callerFrame.depth + 1;
    calleeFrame.scopeStack.emplace_back();
    if (req.thisLVal != nullptr) {
        calleeFrame.thisLVal          = *req.thisLVal;
        calleeFrame.currentStructName = fn->ownerStruct;
    }
    ++callDepth_;
    ScopedCallDepth depthGuard { callDepth_ };
    if (!bindFunctionParams(fn, *req.argExprs, callerFrame, calleeFrame)) {
        return false;
    }
    const compiler::parse::Type retType = sema_.resolveType(fn->returnRichType, fn->scopeNamespaces);
    StmtContext sctx { &outRet, req.outRetLVal, retType };
    if (!evalStmt(fn->body, calleeFrame, sctx) || !popAndDestroyScope(calleeFrame)) {
        return false;
    }
    return finalizeCallReturn(retType, sctx.flow, outRet);
}

/// @endcond

} // namespace compiler::sema
