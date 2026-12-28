/**
 * @file SemaConstEvalLifetime.cpp
 * @brief ConstEvalVM virtual dispatch, temp materialisation, destruction, and lvalue evaluation.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::asConstNode;
using detail::asMutNode;
using detail::canonicalTypeIdKey;
using detail::containsOnlyGlobalPointers;
using detail::isAssignOp;
using detail::matchesVirtualSignature;
using detail::memberLeafName;
using detail::returnsReference;

/// @cond INTERNAL

void ConstEvalVM::enqueueBaseStructs(const compiler::parse::StructDecl* cur,
    std::vector<const compiler::parse::StructDecl*>& queue,
    std::unordered_set<const compiler::parse::StructDecl*>& visited) const
{
    for (const compiler::parse::BaseClassSpec& bs : cur->bases) {
        const compiler::parse::StructDecl* bsd = findStruct(bs.baseName);
        if ((bsd != nullptr) && !visited.contains(bsd)) {
            visited.insert(bsd);
            queue.push_back(bsd);
        }
    }
}

compiler::parse::FunctionDecl* ConstEvalVM::resolveVirtualDispatch(
    compiler::parse::FunctionDecl* baseMethod, const std::string& dynamicClass) const
{
    if ((baseMethod == nullptr) || (!baseMethod->isVirtual && !baseMethod->isOverride)) {
        return baseMethod;
    }
    if (dynamicClass.empty() || (dynamicClass == baseMethod->ownerStruct)) {
        return baseMethod;
    }
    std::vector<const compiler::parse::StructDecl*> queue;
    std::unordered_set<const compiler::parse::StructDecl*> visited;
    const compiler::parse::StructDecl* root = findStruct(dynamicClass);
    if (root != nullptr) {
        queue.push_back(root);
        visited.insert(root);
    }
    for (size_t qi = 0; qi < queue.size(); ++qi) {
        const compiler::parse::StructDecl* cur = queue[qi];
        for (compiler::parse::FunctionDecl* m : cur->methods) {
            if (matchesVirtualSignature(m, baseMethod)) {
                return m;
            }
        }
        enqueueBaseStructs(cur, queue, visited);
    }
    return baseMethod;
}

bool ConstEvalVM::ensureAnalyzed(compiler::parse::FunctionDecl* fn)
{
    if (fn == nullptr) {
        return false;
    }
    if ((fn->body == nullptr) || sema_.analyzedFunctions_.contains(fn) || fn->isDeclarationOnly) {
        return true;
    }
    const auto savedScopes                       = sema_.scopes_;
    const auto savedLocalConsts                  = sema_.localConstValues_;
    const auto savedBlockUsings                  = sema_.blockUsings_;
    const auto savedNamespaces                   = sema_.activeNamespaces_;
    const std::string savedStruct                = sema_.activeStruct_;
    const std::string savedFunc                  = sema_.activeFunction_;
    compiler::parse::FunctionDecl* savedFuncDecl = sema_.activeFuncDecl_;
    const int savedLoopDepth                     = sema_.loopDepth_;
    const int savedSwitchDepth                   = sema_.switchDepth_;
    const auto savedLabels                       = sema_.functionLabels_;
    const bool savedConstEval                    = sema_.inConstEvalContext_;
    compiler::parse::Type* savedDeduced          = sema_.activeDeducedReturn_;

    const bool okAnalyze = sema_.analyzeFunction(fn);

    sema_.scopes_              = savedScopes;
    sema_.localConstValues_    = savedLocalConsts;
    sema_.blockUsings_         = savedBlockUsings;
    sema_.activeNamespaces_    = savedNamespaces;
    sema_.activeStruct_        = savedStruct;
    sema_.activeFunction_      = savedFunc;
    sema_.activeFuncDecl_      = savedFuncDecl;
    sema_.loopDepth_           = savedLoopDepth;
    sema_.switchDepth_         = savedSwitchDepth;
    sema_.functionLabels_      = savedLabels;
    sema_.inConstEvalContext_  = savedConstEval;
    sema_.activeDeducedReturn_ = savedDeduced;
    return okAnalyze;
}

bool ConstEvalVM::isPrvalueExpr(const compiler::parse::Expr* expr)
{
    if ((expr == nullptr) || expr->isLValue || expr->richType.isReference || expr->richType.isRvalueRef) {
        return false;
    }
    const auto* b = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    if (b != nullptr) {
        if (isAssignOp(b->op) || returnsReference(b->resolvedDecl)) {
            return false;
        }
    }
    const auto* c = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if ((c != nullptr) && returnsReference(c->resolvedDecl)) {
        return false;
    }
    return true;
}

bool ConstEvalVM::materializeTemp(compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    APValue val;
    if (!evalExpr(expr, frame, val)) {
        return false;
    }
    const compiler::parse::Type resolvedT = sema_.resolveType(expr->richType, sema_.activeNamespaces_);
    AllocFlags flags;
    flags.frameDepth   = frame.depth;
    const uint64_t oid = allocateObject(val, resolvedT, flags);
    if (!frame.scopeStack.empty()) {
        frame.scopeStack.back().push_back(oid);
    }
    outLVal = ConstEvalLValue { oid, {}, false };
    return true;
}

bool ConstEvalVM::destroyScope(const std::vector<uint64_t>& objectIds, EvalFrame& frame)
{
    using itIter = decltype((objectIds).rbegin());
    for (itIter it = objectIds.rbegin(); it != objectIds.rend(); ++it) {
        const uint64_t oid = *it;
        if ((oid == 0) || (oid >= objects_.size()) || !objects_[oid].isAlive) {
            continue;
        }
        if (!destroyObject(oid, frame)) {
            return false;
        }
    }
    return true;
}

bool ConstEvalVM::destroyObject(uint64_t oid, EvalFrame& frame)
{
    if ((oid == 0) || (oid >= objects_.size())) {
        return false;
    }
    if (!objects_[oid].isAlive) {
        return true;
    }
    if (objects_[oid].value.kind == APValueKind::Array) {
        const size_t n = objects_[oid].value.elements.size();
        for (size_t i = n; i > 0; --i) {
            const ConstEvalLValue elemLV { oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, i - 1, "" } }, false };
            if (!destroySubobject(elemLV, frame)) {
                return false;
            }
        }
        objects_[oid].isAlive = false;
        return true;
    }
    if (objects_[oid].value.kind == APValueKind::Struct) {
        const ConstEvalLValue rootLV { oid, {}, false };
        const bool ok         = destroySubobject(rootLV, frame);
        objects_[oid].isAlive = false;
        return ok;
    }
    objects_[oid].isAlive = false;
    return true;
}

bool ConstEvalVM::destroyArraySubobject(const ConstEvalLValue& targetLVal, size_t count, EvalFrame& frame)
{
    for (size_t i = count; i > 0; --i) {
        ConstEvalLValue child = targetLVal;
        child.path.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, i - 1, "" });
        if (!destroySubobject(child, frame)) {
            return false;
        }
    }
    return true;
}

bool ConstEvalVM::runSubobjectDestructor(
    const compiler::parse::StructDecl* sd, const ConstEvalLValue& targetLVal, EvalFrame& frame)
{
    compiler::parse::FunctionDecl* dtor = sd->destructor;
    if ((dtor == nullptr) || dtor->isDefaulted) {
        return true;
    }
    if (dtor->isDeleted) {
        return false;
    }
    if (dtor->body != nullptr) {
        if (!dtor->isConstexpr && !dtor->isConsteval) {
            return false;
        }
        APValue dummyRet;
        const std::vector<compiler::parse::Expr*> noArgs;
        const CallArgs args { dtor, &targetLVal, &noArgs, nullptr };
        return evalCall(args, frame, dummyRet);
    }
    return !(sd->hasUserDeclaredDtor && !dtor->isConstexpr);
}

bool ConstEvalVM::destroyStructFields(
    const compiler::parse::StructDecl* sd, const ConstEvalLValue& targetLVal, EvalFrame& frame)
{
    if (sd->isUnion) {
        return true;
    }
    using fitIter = decltype((sd->fields).rbegin());
    for (fitIter fit = sd->fields.rbegin(); fit != sd->fields.rend(); ++fit) {
        ConstEvalLValue fldLV = targetLVal;
        fldLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, fit->name });
        if (!destroySubobject(fldLV, frame)) {
            return false;
        }
    }
    return true;
}

bool ConstEvalVM::destroySubobject(const ConstEvalLValue& targetLVal, EvalFrame& frame)
{
    APValue* subPtr = nullptr;
    if (!resolvePath(targetLVal, false, subPtr)) {
        return true;
    }
    if (subPtr->kind == APValueKind::Array) {
        return destroyArraySubobject(targetLVal, subPtr->elements.size(), frame);
    }
    if (subPtr->kind != APValueKind::Struct) {
        return true;
    }
    const compiler::parse::StructDecl* sd = findStruct(subPtr->dynamicStructName);
    if (sd == nullptr) {
        sd = findStruct(subPtr->valueType.structName);
    }
    if (sd == nullptr) {
        return true;
    }
    if (!runSubobjectDestructor(sd, targetLVal, frame)) {
        return false;
    }
    return destroyStructFields(sd, targetLVal, frame);
}

bool ConstEvalVM::verifyNoLeaks(const APValue& result) const
{
    for (size_t i = 1; i < objects_.size(); ++i) {
        if (objects_[i].isHeapAllocated && objects_[i].isAlive) {
            return false;
        }
    }
    return containsOnlyGlobalPointers(result, objects_);
}

bool ConstEvalVM::rebindRefAPValue(const APValue& refVal, ConstEvalLValue& outLVal)
{
    const bool isRefPtr = (refVal.kind == APValueKind::Pointer) && !refVal.isFunctionPtr
        && (refVal.valueType.isReference || refVal.valueType.isRvalueRef);
    if (!isRefPtr) {
        return false;
    }
    const uint64_t targetOid = rebindGlobalPointer(refVal);
    if (targetOid == 0) {
        return false;
    }
    outLVal = ConstEvalLValue { targetOid, refVal.path, refVal.valueType.isPointeeConst };
    return true;
}

bool ConstEvalVM::readRefAPValue(const APValue& refVal, APValue& outValue)
{
    ConstEvalLValue refLV;
    if (!rebindRefAPValue(refVal, refLV)) {
        return false;
    }
    return readLValue(refLV, outValue);
}

bool ConstEvalVM::resolveArrowBaseLValue(compiler::parse::Expr* baseExpr, EvalFrame& frame, ConstEvalLValue& outLV)
{
    APValue ptrVal;
    if (!evalExpr(baseExpr, frame, ptrVal) || (ptrVal.kind != APValueKind::Pointer) || ptrVal.isFunctionPtr
        || (ptrVal.objectId == 0)) {
        return false;
    }
    const uint64_t targetOid = rebindGlobalPointer(ptrVal);
    outLV                    = ConstEvalLValue { targetOid, ptrVal.path, baseExpr->richType.isPointeeConst };
    return true;
}

bool ConstEvalVM::resolveObjectOrTempLValue(
    compiler::parse::Expr* baseExpr, bool isArrow, EvalFrame& frame, ConstEvalLValue& outLV)
{
    if (isArrow) {
        return resolveArrowBaseLValue(baseExpr, frame, outLV);
    }
    return evalLValue(baseExpr, frame, outLV) || materializeTemp(baseExpr, frame, outLV);
}

bool ConstEvalVM::evalDeclRefLValue(const compiler::parse::DeclRefExpr* ref, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    const decltype((frame.refBindings).end()) rit = frame.refBindings.find(ref->name);
    if (rit != frame.refBindings.end()) {
        outLVal = rit->second;
        return true;
    }
    const decltype((frame.localObjects).end()) lit = frame.localObjects.find(ref->name);
    if (lit != frame.localObjects.end()) {
        outLVal = ConstEvalLValue { lit->second, {}, false };
        return true;
    }
    if (frame.thisLVal.has_value()) {
        APValue* thisObj = nullptr;
        if (resolvePath(*frame.thisLVal, false, thisObj) && (thisObj->kind == APValueKind::Struct)
            && thisObj->fields.contains(ref->name)) {
            outLVal = *frame.thisLVal;
            outLVal.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, ref->name });
            return true;
        }
    }
    return evalConstOrGlobalDeclRefLValue(ref, outLVal);
}

bool ConstEvalVM::evalConstOrGlobalDeclRefLValue(const compiler::parse::DeclRefExpr* ref, ConstEvalLValue& outLVal)
{
    using RevLcit = decltype((sema_.localConstValues_).rbegin());
    for (RevLcit lcit = sema_.localConstValues_.rbegin(); lcit != sema_.localConstValues_.rend(); ++lcit) {
        const decltype((*lcit).end()) found = lcit->find(ref->name);
        if (found != lcit->end()) {
            const std::string key
                = "__local_" + std::to_string(lcit - sema_.localConstValues_.rbegin()) + "_" + ref->name;
            outLVal = ConstEvalLValue { materializeGlobalValue(key, found->second, ref->richType), {}, true };
            return true;
        }
    }
    std::string cvKey;
    if (findConstValueKey(ref->name, cvKey)) {
        const decltype((sema_.constValues_).end()) cit = sema_.constValues_.find(cvKey);
        if (rebindRefAPValue(cit->second, outLVal)) {
            return true;
        }
        outLVal = ConstEvalLValue { materializeGlobalValue(cvKey, cit->second, ref->richType), {}, true };
        return true;
    }
    // [ISO/IEC 14882:2024 §7.7] Allow binding references and taking addresses of static-duration globals.
    const decltype((sema_.globals_).end()) git = sema_.globals_.find(ref->name);
    if (git != sema_.globals_.end()) {
        const uint64_t oid = materializeGlobalValue(ref->name, initDefaultValue(git->second, false), git->second);
        outLVal            = ConstEvalLValue { oid, {}, true };
        return true;
    }
    return false;
}

bool ConstEvalVM::evalQualifiedRefLValue(const compiler::parse::QualifiedRefExpr* qref, ConstEvalLValue& outLVal)
{
    if (qref->resolvedQualifiedName.empty()) {
        return false;
    }
    const decltype((sema_.constValues_).end()) cit = sema_.constValues_.find(qref->resolvedQualifiedName);
    if (cit == sema_.constValues_.end()) {
        return false;
    }
    if (rebindRefAPValue(cit->second, outLVal)) {
        return true;
    }
    const uint64_t oid = materializeGlobalValue(qref->resolvedQualifiedName, cit->second, qref->richType);
    outLVal            = ConstEvalLValue { oid, {}, true };
    return true;
}

bool ConstEvalVM::evalDerefLValue(const compiler::parse::UnaryExpr* un, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    if (un->op != compiler::parse::UnaryOp::Deref) {
        return false;
    }
    if (!resolveArrowBaseLValue(un->operand, frame, outLVal)) {
        return false;
    }
    APValue* dummy = nullptr;
    // [ISO/IEC 14882:2024 §7.7] Permit lvalue formation for uninitialized mutable targets (e.g. *new int = 1).
    return resolvePath(outLVal, false, dummy) || resolvePath(outLVal, true, dummy);
}

bool ConstEvalVM::evalMemberLValue(const compiler::parse::MemberExpr* mem, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    ConstEvalLValue baseLV;
    if (mem->isArrow && (mem->resolvedDecl != nullptr)) {
        ConstEvalLValue proxyLV;
        if (!resolveObjectOrTempLValue(mem->base, false, frame, proxyLV)) {
            return false;
        }
        APValue ptrVal;
        const std::vector<compiler::parse::Expr*> noArgs;
        const CallArgs args { mem->resolvedDecl, &proxyLV, &noArgs, nullptr };
        if (!evalCall(args, frame, ptrVal) || (ptrVal.kind != APValueKind::Pointer) || ptrVal.isFunctionPtr
            || (ptrVal.objectId == 0)) {
            return false;
        }
        baseLV = ConstEvalLValue { rebindGlobalPointer(ptrVal), ptrVal.path, mem->base->richType.isPointeeConst };
    } else if (!resolveObjectOrTempLValue(mem->base, mem->isArrow, frame, baseLV)) {
        return false;
    } else {
        // Arrow or dot base resolved cleanly.
    }
    baseLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, memberLeafName(mem->memberName) });
    APValue* fieldVal = nullptr;
    if (resolvePath(baseLV, false, fieldVal) && (fieldVal != nullptr)) {
        const APValue refCopy = *fieldVal;
        if (rebindRefAPValue(refCopy, outLVal)) {
            return true;
        }
    }
    outLVal = std::move(baseLV);
    return true;
}

bool ConstEvalVM::evalOverloadedSubscriptLValue(
    const compiler::parse::SubscriptExpr* sub, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    ConstEvalLValue thisLV;
    if (!resolveObjectOrTempLValue(sub->base, false, frame, thisLV)) {
        return false;
    }
    const std::vector<compiler::parse::Expr*> callArgs = (sub->indices.empty() && (sub->index != nullptr))
        ? std::vector<compiler::parse::Expr*> { sub->index }
        : sub->indices;
    APValue dummyRet;
    ConstEvalLValue retLV;
    const CallArgs args { sub->resolvedDecl, &thisLV, &callArgs, &retLV };
    if (!evalCall(args, frame, dummyRet) || (retLV.objectId == 0)) {
        return false;
    }
    outLVal = std::move(retLV);
    return true;
}

bool ConstEvalVM::evalSubscriptLValue(
    const compiler::parse::SubscriptExpr* sub, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    if (sub->resolvedDecl != nullptr) {
        return evalOverloadedSubscriptLValue(sub, frame, outLVal);
    }
    APValue basePtr;
    compiler::parse::Expr* idxExpr
        = (sub->index != nullptr) ? sub->index : (!sub->indices.empty() ? sub->indices[0] : nullptr);
    APValue idxVal;
    APValue elemPtr;
    const bool okEval
        = evalExpr(sub->base, frame, basePtr) && evalExpr(idxExpr, frame, idxVal) && (idxVal.kind == APValueKind::Int);
    if (!okEval || !offsetPointer(basePtr, idxVal.intVal, elemPtr) || (elemPtr.objectId == 0)) {
        return false;
    }
    ConstEvalLValue cand { elemPtr.objectId, elemPtr.path, basePtr.valueType.isPointeeConst };
    APValue* check = nullptr;
    if (!resolvePath(cand, false, check) && !resolvePath(cand, true, check)) {
        return false;
    }
    outLVal = std::move(cand);
    return true;
}

bool ConstEvalVM::evalBinaryLValue(compiler::parse::BinaryExpr* bin, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    if ((bin->op == compiler::parse::BinaryOp::DotStar) || (bin->op == compiler::parse::BinaryOp::ArrowStar)) {
        ConstEvalLValue baseLV;
        const bool isArrow = (bin->op == compiler::parse::BinaryOp::ArrowStar);
        if (!resolveObjectOrTempLValue(bin->lhs, isArrow, frame, baseLV)) {
            return false;
        }
        APValue mpVal;
        if (!evalExpr(bin->rhs, frame, mpVal) || (mpVal.kind != APValueKind::MemberPointer)
            || mpVal.memberName.empty()) {
            return false;
        }
        baseLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, mpVal.memberName });
        outLVal = std::move(baseLV);
        return true;
    }
    if (isAssignOp(bin->op)) {
        APValue val;
        return evalExpr(bin, frame, val) && evalLValue(bin->lhs, frame, outLVal);
    }
    return false;
}

bool ConstEvalVM::evalTypeidLValue(const compiler::parse::TypeidExpr* ti, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    std::string typeKey;
    if (ti->isType) {
        typeKey = canonicalTypeIdKey(sema_.resolveType(ti->queryType, sema_.activeNamespaces_));
    } else {
        const compiler::parse::Type staticT = sema_.resolveType(ti->queryExpr->richType, sema_.activeNamespaces_);
        typeKey                             = canonicalTypeIdKey(staticT);
        // [ISO/IEC 14882:2024 §7.6.1.8] Only polymorphic glvalues are evaluated by typeid.
        if ((staticT.base == compiler::parse::BaseTypeKind::Struct) && !staticT.isPointer()) {
            const compiler::parse::StructDecl* sd = findStruct(staticT.structName);
            ConstEvalLValue glv;
            APValue objV;
            if ((sd != nullptr) && sd->isPolymorphic && evalLValue(ti->queryExpr, frame, glv) && readLValue(glv, objV)
                && !objV.dynamicStructName.empty()) {
                compiler::parse::Type dynT = staticT;
                dynT.structName            = objV.dynamicStructName;
                typeKey                    = canonicalTypeIdKey(dynT);
            }
        }
    }
    compiler::parse::Type tiObjT;
    tiObjT.base       = compiler::parse::BaseTypeKind::Struct;
    tiObjT.structName = "std::type_info";
    const uint64_t oid
        = materializeGlobalValue("__typeid::" + typeKey, APValue::makeStruct("std::type_info", false, tiObjT), tiObjT);
    outLVal = ConstEvalLValue { oid, {}, true };
    return true;
}

bool ConstEvalVM::evalDynamicCastLValue(
    const compiler::parse::DynamicCastExpr* dc, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    const compiler::parse::Type targetT = sema_.resolveType(dc->targetType, sema_.activeNamespaces_);
    if (!targetT.isReference && !targetT.isRvalueRef) {
        return false;
    }
    ConstEvalLValue srcLV;
    APValue srcObj;
    if (!evalLValue(dc->expr, frame, srcLV) || !readLValue(srcLV, srcObj)) {
        return false;
    }
    const std::string& dynName
        = !srcObj.dynamicStructName.empty() ? srcObj.dynamicStructName : srcObj.valueType.structName;
    const std::string srcStaticName = sema_.resolveType(dc->expr->richType, sema_.activeNamespaces_).structName;
    const bool validSrc
        = srcStaticName.empty() || (srcStaticName == dynName) || isUnambiguousPublicBase(dynName, srcStaticName);
    if (!isUnambiguousPublicBase(dynName, targetT.structName) || !validSrc) {
        return false;
    }
    outLVal = srcLV;
    return true;
}

bool ConstEvalVM::evalCastLValue(const compiler::parse::CastExpr* cast, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    if (cast->kind == compiler::parse::CastKind::Reinterpret) {
        // [ISO/IEC 14882:2024 §7.7/5] reinterpret_cast is not permitted in constant evaluation.
        return false;
    }
    const compiler::parse::Type targetT = sema_.resolveType(cast->targetType, sema_.activeNamespaces_);
    if (!targetT.isReference && !targetT.isRvalueRef) {
        return false;
    }
    if (!resolveObjectOrTempLValue(cast->expr, false, frame, outLVal)) {
        return false;
    }
    outLVal.isConstAccess = (cast->kind == compiler::parse::CastKind::Const)
        ? targetT.isConst
        : (outLVal.isConstAccess || targetT.isConst);
    return true;
}

bool ConstEvalVM::tryEvalPrimaryLValue(
    const compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal, bool& handled)
{
    handled                                 = true;
    const compiler::parse::DeclRefExpr* ref = asConstNode<compiler::parse::DeclRefExpr>(expr);
    if (ref != nullptr) {
        return evalDeclRefLValue(ref, frame, outLVal);
    }
    const compiler::parse::QualifiedRefExpr* qref = asConstNode<compiler::parse::QualifiedRefExpr>(expr);
    if (qref != nullptr) {
        return evalQualifiedRefLValue(qref, outLVal);
    }
    const compiler::parse::UnaryExpr* un = asConstNode<compiler::parse::UnaryExpr>(expr);
    if (un != nullptr) {
        return evalDerefLValue(un, frame, outLVal);
    }
    const compiler::parse::MemberExpr* mem = asConstNode<compiler::parse::MemberExpr>(expr);
    if (mem != nullptr) {
        return evalMemberLValue(mem, frame, outLVal);
    }
    const compiler::parse::SubscriptExpr* sub = asConstNode<compiler::parse::SubscriptExpr>(expr);
    if (sub != nullptr) {
        return evalSubscriptLValue(sub, frame, outLVal);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::evalCallLValue(compiler::parse::CallExpr* call, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    if (!call->richType.isReference && !call->richType.isRvalueRef) {
        return false;
    }
    APValue dummyRet;
    ConstEvalLValue retLV;
    const CallOutcome outcome { &dummyRet, &retLV };
    if (!evalCallExprNode(call, frame, outcome) || (retLV.objectId == 0)) {
        return false;
    }
    outLVal = std::move(retLV);
    return true;
}

bool ConstEvalVM::tryEvalPostfixOrCastLValue(
    compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal, bool& handled)
{
    handled                          = true;
    compiler::parse::BinaryExpr* bin = asMutNode<compiler::parse::BinaryExpr>(expr);
    if (bin != nullptr) {
        return evalBinaryLValue(bin, frame, outLVal);
    }
    compiler::parse::CallExpr* call = asMutNode<compiler::parse::CallExpr>(expr);
    if (call != nullptr) {
        return evalCallLValue(call, frame, outLVal);
    }
    const compiler::parse::TypeidExpr* ti = asConstNode<compiler::parse::TypeidExpr>(expr);
    if (ti != nullptr) {
        return evalTypeidLValue(ti, frame, outLVal);
    }
    const compiler::parse::DynamicCastExpr* dc = asConstNode<compiler::parse::DynamicCastExpr>(expr);
    if (dc != nullptr) {
        return evalDynamicCastLValue(dc, frame, outLVal);
    }
    const compiler::parse::CastExpr* cast = asConstNode<compiler::parse::CastExpr>(expr);
    if (cast != nullptr) {
        return evalCastLValue(cast, frame, outLVal);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::evalLValue(compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal)
{
    if ((expr == nullptr) || !tick()) {
        return false;
    }
    bool handled          = false;
    const bool primaryRes = tryEvalPrimaryLValue(expr, frame, outLVal, handled);
    if (handled) {
        return primaryRes;
    }
    const bool postfixRes = tryEvalPostfixOrCastLValue(expr, frame, outLVal, handled);
    return handled && postfixRes;
}

/// @endcond

} // namespace compiler::sema
