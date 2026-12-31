/**
 * @file SemaConstEvalCall.cpp
 * @brief ConstEvalVM builtin calls, allocation calls, and callee dispatch.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::argCountFitsMethod;
using detail::asConstNode;

/// @cond INTERNAL

bool ConstEvalVM::tryEvalSimpleBuiltin(
    const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled)
{
    handled                = true;
    const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
    if ((sym == "__builtin_is_constant_evaluated") && call->args.empty()) {
        outRet = APValue::makeBool(true);
        return true;
    }
    if ((sym == "__builtin_launder") && (call->args.size() == 1)) {
        return evalExpr(call->args[0], frame, outRet);
    }
    if ((sym == "__builtin_constant_p") && (call->args.size() == 1)) {
        APValue probe;
        outRet = APValue::makeInt(evalExpr(call->args[0], frame, probe) ? 1 : 0, true, 32, call->richType);
        return true;
    }
    if ((sym == "__builtin_assume") && (call->args.size() == 1)) {
        outRet = APValue {};
        return true;
    }
    handled = false;
    return false;
}

bool ConstEvalVM::isSourceLocIntBuiltin(const std::string& name)
{
    return (name == "__builtin_LINE") || (name == "__builtin_COLUMN");
}

bool ConstEvalVM::isSourceLocStrBuiltin(const std::string& name)
{
    return (name == "__builtin_FILE") || (name == "__builtin_FUNCTION");
}

bool ConstEvalVM::tryEvalMetaBuiltin(
    const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled)
{
    handled                = true;
    const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
    if ((sym == "__builtin_source_location") && call->args.empty()) {
        outRet = APValue::makeNullPtr(call->richType);
        return true;
    }
    if ((sym == "__builtin_addressof") && (call->args.size() == 1)) {
        ConstEvalLValue lv;
        if (!evalLValue(call->args[0], frame, lv)) {
            return false;
        }
        outRet = APValue::makePointer(lv.objectId, lv.path, call->richType);
        return true;
    }
    if (call->args.empty() && isSourceLocIntBuiltin(call->resolvedCallee)) {
        outRet = APValue::makeInt(static_cast<int64_t>(call->builtinIntValue), true, 32, call->richType);
        return true;
    }
    if (call->args.empty() && isSourceLocStrBuiltin(call->resolvedCallee)) {
        compiler::parse::StringLiteralExpr tmpStr;
        tmpStr.value    = call->builtinStringValue;
        tmpStr.richType = call->richType;
        return evalExpr(&tmpStr, frame, outRet);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::evalPseudoDtorCall(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet)
{
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(call->calleeExpr);
    if (mem != nullptr) {
        ConstEvalLValue recvLV;
        bool haveLV = false;
        if (mem->isArrow) {
            APValue ptrV;
            if (evalExpr(mem->base, frame, ptrV) && (ptrV.kind == APValueKind::Pointer) && (ptrV.objectId != 0)) {
                recvLV = ConstEvalLValue { ptrV.objectId, ptrV.path, false };
                haveLV = true;
            }
        } else {
            haveLV = evalLValue(mem->base, frame, recvLV);
        }
        if (haveLV && (recvLV.objectId != 0) && !destroySubobject(recvLV, frame)) {
            return false;
        }
    }
    outRet = APValue::makeVoid();
    return true;
}

bool ConstEvalVM::evalOperatorNewCall(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet)
{
    if (call->args.empty()) {
        return false;
    }
    APValue szV;
    if (!evalExpr(call->args[0], frame, szV) || (szV.kind != APValueKind::Int) || (szV.intVal < 0)) {
        return false;
    }
    const uint64_t byteCount = static_cast<uint64_t>(szV.intVal);
    if (byteCount > 65536ULL) {
        return false;
    }
    compiler::parse::Type byteT;
    byteT.base        = compiler::parse::BaseTypeKind::UInt8;
    byteT.arrayLength = byteCount;
    std::vector<APValue> rawBytes(byteCount, APValue::makeUninitialized());
    AllocFlags flags;
    flags.isHeap          = true;
    flags.isArr           = (call->resolvedCallee == "operator new[]") || (call->callee == "operator new[]");
    flags.frameDepth      = frame.depth;
    const uint64_t heapId = allocateObject(APValue::makeArray(std::move(rawBytes), byteT), byteT, flags);
    outRet                = APValue::makePointer(heapId, {}, call->richType);
    return true;
}

bool ConstEvalVM::isValidOpDeleteTarget(const APValue& ptrV) const
{
    if (ptrV.objectId >= objects_.size()) {
        return false;
    }
    const ConstEvalObject& obj = objects_[ptrV.objectId];
    if (!obj.isHeapAllocated || !obj.isAlive) {
        return false;
    }
    if (ptrV.path.empty()) {
        return true;
    }
    return (ptrV.path.size() == 1) && (ptrV.path[0].kind == SubobjectStepKind::ArrayIndex) && (ptrV.path[0].index == 0);
}

bool ConstEvalVM::evalOperatorDeleteCall(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet)
{
    if (call->args.empty()) {
        return false;
    }
    APValue ptrV;
    if (!evalExpr(call->args[0], frame, ptrV) || (ptrV.kind != APValueKind::Pointer) || ptrV.isFunctionPtr) {
        return false;
    }
    if (ptrV.objectId == 0) {
        outRet = APValue::makeVoid();
        return true;
    }
    if (!isValidOpDeleteTarget(ptrV) || !destroyObject(ptrV.objectId, frame)) {
        return false;
    }
    outRet = APValue::makeVoid();
    return true;
}

compiler::parse::FunctionDecl* ConstEvalVM::lookupMemberPtrMethod(const APValue& mpVal, size_t argCount) const
{
    std::vector<const compiler::parse::StructDecl*> queue;
    std::unordered_set<const compiler::parse::StructDecl*> visited;
    const compiler::parse::StructDecl* root = findStruct(mpVal.memberOwner);
    if (root != nullptr) {
        queue.push_back(root);
        visited.insert(root);
    }
    for (size_t qi = 0; qi < queue.size(); ++qi) {
        const compiler::parse::StructDecl* cur = queue[qi];
        for (compiler::parse::FunctionDecl* m : cur->methods) {
            if ((m == nullptr) || m->isConstructor || m->isDestructor || (m->name != mpVal.memberName)) {
                continue;
            }
            if (argCountFitsMethod(m, argCount)) {
                return m;
            }
        }
        enqueueBaseStructs(cur, queue, visited);
    }
    return nullptr;
}

bool ConstEvalVM::evalPtrToMemberCall(const compiler::parse::CallExpr* call, const compiler::parse::BinaryExpr* bin,
    EvalFrame& frame, const CallOutcome& outcome)
{
    // [ISO/IEC 14882:2024 §7.6.4] Evaluate pointer-to-member-function call with virtual dispatch.
    ConstEvalLValue recvLV;
    const bool isArrow = (bin->op == compiler::parse::BinaryOp::ArrowStar);
    APValue mpVal;
    if (!resolveObjectOrTempLValue(bin->lhs, isArrow, frame, recvLV) || !evalExpr(bin->rhs, frame, mpVal)) {
        return false;
    }
    compiler::parse::FunctionDecl* calleeFn = nullptr;
    if ((mpVal.kind == APValueKind::Pointer) && mpVal.isFunctionPtr && (mpVal.fnTarget != nullptr)) {
        calleeFn = mpVal.fnTarget;
    } else if ((mpVal.kind == APValueKind::MemberPointer) && !mpVal.memberName.empty()) {
        calleeFn = lookupMemberPtrMethod(mpVal, call->args.size());
    } else {
        return false;
    }
    if (calleeFn == nullptr) {
        return false;
    }
    if (calleeFn->isVirtual || calleeFn->isOverride) {
        APValue recvObj;
        if (readLValue(recvLV, recvObj)) {
            calleeFn = resolveVirtualDispatch(calleeFn, recvObj.dynamicStructName);
        }
    }
    const CallArgs args { calleeFn, &recvLV, &call->args, outcome.outRetLVal };
    return evalCall(args, frame, *outcome.outRet);
}

bool ConstEvalVM::evalMemberMethodCall(const compiler::parse::CallExpr* call, const compiler::parse::MemberExpr* mem,
    EvalFrame& frame, const CallOutcome& outcome)
{
    ConstEvalLValue recvLV;
    if (!resolveObjectOrTempLValue(mem->base, mem->isArrow, frame, recvLV)) {
        return false;
    }
    compiler::parse::FunctionDecl* calleeFn = call->resolvedDecl;
    if (calleeFn == nullptr) {
        const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
        const decltype((sema_.functions_).end()) it = sema_.functions_.find(sym);
        if (it != sema_.functions_.end()) {
            calleeFn = it->second.decl;
        }
    }
    if ((calleeFn != nullptr) && (calleeFn->isVirtual || calleeFn->isOverride)) {
        APValue recvObj;
        if (readLValue(recvLV, recvObj)) {
            calleeFn = resolveVirtualDispatch(calleeFn, recvObj.dynamicStructName);
        }
    }
    const ConstEvalLValue* thisArg = ((calleeFn != nullptr) && calleeFn->isStatic) ? nullptr : &recvLV;
    const CallArgs args { calleeFn, thisArg, &call->args, outcome.outRetLVal };
    return evalCall(args, frame, *outcome.outRet);
}

compiler::parse::FunctionDecl* ConstEvalVM::resolveDirectCallee(const compiler::parse::CallExpr* call, EvalFrame& frame)
{
    if (call->resolvedDecl != nullptr) {
        return call->resolvedDecl;
    }
    const std::string& sym                      = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
    const decltype((sema_.functions_).end()) it = sema_.functions_.find(sym);
    if (it != sema_.functions_.end()) {
        return it->second.decl;
    }
    APValue calleePtr;
    if (call->calleeExpr != nullptr) {
        if (evalExpr(call->calleeExpr, frame, calleePtr) && (calleePtr.kind == APValueKind::Pointer)
            && calleePtr.isFunctionPtr) {
            return calleePtr.fnTarget;
        }
        return nullptr;
    }
    if (!call->callee.empty()) {
        compiler::parse::DeclRefExpr tmpRef;
        tmpRef.name     = call->callee;
        tmpRef.richType = call->richType;
        if (evalExpr(&tmpRef, frame, calleePtr) && (calleePtr.kind == APValueKind::Pointer)
            && calleePtr.isFunctionPtr) {
            return calleePtr.fnTarget;
        }
    }
    return nullptr;
}

bool ConstEvalVM::evalCtorCallExpr(
    const compiler::parse::CallExpr* call, compiler::parse::FunctionDecl* fn, EvalFrame& frame, APValue& outRet)
{
    const compiler::parse::Type objT = sema_.resolveType(call->richType, sema_.activeNamespaces_);
    APValue objVal                   = initDefaultValue(objT, false);
    if (!fn->ownerStruct.empty()) {
        objVal.dynamicStructName = fn->ownerStruct;
    }
    AllocFlags tmpFlags;
    tmpFlags.frameDepth  = frame.depth;
    const uint64_t tmpId = allocateObject(std::move(objVal), objT, tmpFlags);
    const ConstEvalLValue tmpLV { tmpId, {}, false };
    if (!evalCtor(fn, tmpLV, call->args, frame, false)) {
        objects_[tmpId].isAlive = false;
        return false;
    }
    outRet = std::move(objects_[tmpId].value);
    // [ISO/IEC 14882:2024 §11.9.3] Record temporary object ID for guaranteed copy elision.
    outRet.objectId         = tmpId;
    objects_[tmpId].isAlive = false;
    return true;
}

bool ConstEvalVM::tryEvalBuiltinOrAllocCall(
    const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled)
{
    handled = true;
    bool ok = tryEvalSimpleBuiltin(call, frame, outRet, handled);
    if (handled) {
        return ok;
    }
    ok = tryEvalMetaBuiltin(call, frame, outRet, handled);
    if (handled) {
        return ok;
    }
    handled = true;
    if (call->resolvedCallee == "__pseudo_dtor") {
        return evalPseudoDtorCall(call, frame, outRet);
    }
    const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
    if ((sym == "operator new") || (sym == "operator new[]")) {
        return evalOperatorNewCall(call, frame, outRet);
    }
    if ((sym == "operator delete") || (sym == "operator delete[]")) {
        return evalOperatorDeleteCall(call, frame, outRet);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::evalSyntheticCtorCall(
    const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled)
{
    handled = true;
    if (call->resolvedCallee.starts_with("__ctor_default:")) {
        const std::string sName    = call->resolvedCallee.substr(15);
        compiler::parse::Type objT = sema_.resolveType(call->richType, sema_.activeNamespaces_);
        if (objT.structName.empty()) {
            objT.base       = compiler::parse::BaseTypeKind::Struct;
            objT.structName = sName;
        }
        outRet = initDefaultValue(objT, true);
        if (!sName.empty()) {
            outRet.dynamicStructName = sName;
        }
        return applyDefaultMemberInits(objT, outRet, frame);
    }
    if (call->resolvedCallee.starts_with("__ctor_copy:") && (call->args.size() == 1)) {
        return evalExpr(call->args[0], frame, outRet);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::tryEvalCalleeExprCall(
    const compiler::parse::CallExpr* call, EvalFrame& frame, const CallOutcome& outcome, bool& handled)
{
    handled = false;
    if (call->calleeExpr == nullptr) {
        return false;
    }
    const compiler::parse::BinaryExpr* bin = asConstNode<compiler::parse::BinaryExpr>(call->calleeExpr);
    const bool isMemberPtrCall             = (bin != nullptr)
        && ((bin->op == compiler::parse::BinaryOp::DotStar) || (bin->op == compiler::parse::BinaryOp::ArrowStar));
    if (isMemberPtrCall) {
        handled = true;
        return evalPtrToMemberCall(call, bin, frame, outcome);
    }
    const compiler::parse::MemberExpr* mem = asConstNode<compiler::parse::MemberExpr>(call->calleeExpr);
    if (mem != nullptr) {
        handled = true;
        return evalMemberMethodCall(call, mem, frame, outcome);
    }
    return false;
}

bool ConstEvalVM::evalCallExprNode(compiler::parse::CallExpr* call, EvalFrame& frame, const CallOutcome& outcome)
{
    // [expr.type.conv] Apply the resolved scalar conversion for an alias.
    // @satisfies REQ-CPP23-7.7-01-L11
    if (call->resolvedCallee == "__functional_cast") {
        APValue operand = APValue::makeInt(0, false, 32, compiler::parse::Type {});
        if (!call->args.empty() && !evalExpr(call->args.front(), frame, operand)) {
            return false;
        }
        return convertAPValue(operand, call->richType, *outcome.outRet);
    }
    bool handled = false;
    bool ok      = tryEvalBuiltinOrAllocCall(call, frame, *outcome.outRet, handled);
    if (handled) {
        return ok;
    }
    ok = tryEvalCalleeExprCall(call, frame, outcome, handled);
    if (handled) {
        return ok;
    }
    ok = evalSyntheticCtorCall(call, frame, *outcome.outRet, handled);
    if (handled) {
        return ok;
    }
    compiler::parse::FunctionDecl* fn = resolveDirectCallee(call, frame);
    if (fn == nullptr) {
        return false;
    }
    if (fn->isConstructor) {
        return evalCtorCallExpr(call, fn, frame, *outcome.outRet);
    }
    const ConstEvalLValue* thisArg
        = (fn->isMemberMethod && !fn->isStatic && frame.thisLVal.has_value()) ? &(*frame.thisLVal) : nullptr;
    const CallArgs args { fn, thisArg, &call->args, outcome.outRetLVal };
    return evalCall(args, frame, *outcome.outRet);
}

/// @endcond

} // namespace compiler::sema
