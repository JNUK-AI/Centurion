/**
 * @file SemaConstEval.cpp
 * @brief C++23 constexpr VM entry points, variable initialisation, and object allocation.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::buildDefaultObjectValue;

/// @cond INTERNAL

/**
 * @brief Evaluate a top-level constant expression and verify heap and pointer invariants.
 * @param expr Root expression AST node.
 * @param outValue Receives evaluated APValue on success.
 * @param env Optional scalar environment map from AST evaluator callers.
 * @return True if constant evaluation succeeds without undefined behaviour or leaks.
 * @satisfies REQ-CPP23-7.7-01-L04
 */
bool ConstEvalVM::evalTopLevel(
    compiler::parse::Expr* expr, APValue& outValue, const std::unordered_map<std::string, int64_t>* env)
{
    if (expr == nullptr) {
        return false;
    }
    EvalFrame rootFrame;
    rootFrame.depth = 0;
    rootFrame.scopeStack.emplace_back();
    if (env != nullptr) {
        seedEnvironmentLocals(*env, rootFrame);
    }
    const bool ok        = evalExpr(expr, rootFrame, outValue);
    const bool cleanupOk = destroyScope(rootFrame.scopeStack.back(), rootFrame);
    rootFrame.scopeStack.pop_back();
    if (!ok || !cleanupOk || (outValue.kind == APValueKind::Uninitialized)) {
        return false;
    }
    return verifyNoLeaks(outValue);
}

/**
 * @brief Evaluate initialisation of a constexpr or constinit variable.
 * @param req Variable initialisation descriptor.
 * @param outValue Receives evaluated APValue representing the initialised object.
 * @return True when initialisation completes without errors or leaked allocations.
 * @satisfies REQ-CPP23-7.7-03-L02
 */
bool ConstEvalVM::evalVarInit(const VarInitRequest& req, APValue& outValue)
{
    const compiler::parse::Type varType = sema_.resolveType(*req.rawVarType, sema_.activeNamespaces_);
    EvalFrame frame;
    frame.depth = 0;
    frame.scopeStack.emplace_back();

    if (varType.isReference || varType.isRvalueRef) {
        return evalRefVarInit(varType, req.initialiser, frame, outValue);
    }
    if (varType.arrayLength > 0) {
        return evalArrayVarInit(req, varType, frame, outValue);
    }
    if ((varType.base == compiler::parse::BaseTypeKind::Struct) && !varType.isPointer()) {
        return evalStructVarInit(req, varType, frame, outValue);
    }
    return evalScalarVarInit(req, varType, frame, outValue);
}

void ConstEvalVM::seedEnvironmentLocals(const std::unordered_map<std::string, int64_t>& env, EvalFrame& rootFrame)
{
    for (const auto& [name, val] : env) {
        const compiler::parse::Type intT = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
        const APValue v                  = APValue::makeInt(val, false, 64, intT);
        const uint64_t oid               = allocateObject(v, intT, AllocFlags {});
        rootFrame.localObjects[name]     = oid;
        rootFrame.scopeStack.back().push_back(oid);
    }
}

bool ConstEvalVM::evalRefVarInit(
    const compiler::parse::Type& varType, compiler::parse::Expr* initialiser, EvalFrame& frame, APValue& outValue)
{
    if (initialiser == nullptr) {
        return false;
    }
    ConstEvalLValue refLVal;
    if (!evalLValue(initialiser, frame, refLVal)) {
        return false;
    }
    if ((refLVal.objectId == 0) || (refLVal.objectId >= objects_.size()) || !objects_[refLVal.objectId].isGlobal) {
        return false;
    }
    outValue = APValue::makePointer(refLVal.objectId, refLVal.path, varType);
    stampGlobalPointer(outValue);
    return destroyScope(frame.scopeStack.back(), frame) && verifyNoLeaks(outValue);
}

bool ConstEvalVM::evalArrayVarInit(
    const VarInitRequest& req, const compiler::parse::Type& varType, EvalFrame& frame, APValue& outValue)
{
    APValue arr = initDefaultValue(varType, true);
    for (size_t i = 0; (i < req.initValues->size()) && (i < arr.elements.size()); ++i) {
        if (!evalExpr((*req.initValues)[i], frame, arr.elements[i])) {
            return false;
        }
    }
    if (req.initialiser != nullptr) {
        if (!evalExpr(req.initialiser, frame, arr)) {
            return false;
        }
    } else {
        const compiler::parse::Type elemTy = peelArrayElementType(varType);
        for (size_t i = req.initValues->size(); i < arr.elements.size(); ++i) {
            if (!applyDefaultMemberInits(elemTy, arr.elements[i], frame)) {
                return false;
            }
        }
    }
    outValue = std::move(arr);
    return destroyScope(frame.scopeStack.back(), frame) && verifyNoLeaks(outValue);
}

bool ConstEvalVM::evalStructVarInitFromExpr(
    const VarInitRequest& req, const compiler::parse::StructDecl* sd, uint64_t oid, EvalFrame& frame, APValue& outValue)
{
    // [dcl.init] A conversion between class types must initialise the destination.
    if ((sd != nullptr) && (req.ctorDecl != nullptr) && (req.initialiser->richType.structName != sd->qualifiedName)) {
        const ConstEvalLValue dstLVal { oid, {}, false };
        const std::vector<compiler::parse::Expr*> oneArg { req.initialiser };
        if (!evalCtor(req.ctorDecl, dstLVal, oneArg, frame, false)) {
            return false;
        }
        outValue = objects_[oid].value;
        return true;
    }
    return evalExpr(req.initialiser, frame, outValue);
}

bool ConstEvalVM::evalStructVarDefaultInit(const compiler::parse::Type& varType, const compiler::parse::StructDecl* sd,
    uint64_t oid, EvalFrame& frame, APValue& outValue)
{
    const ConstEvalLValue dstLVal { oid, {}, false };
    compiler::parse::FunctionDecl* defCtor = findDefaultCtor(sd);
    if (defCtor != nullptr) {
        if (!evalCtor(defCtor, dstLVal, {}, frame, false)) {
            return false;
        }
        outValue = objects_[oid].value;
        return true;
    }
    if ((sd != nullptr) && (sd->defaultCtorDeleted || sd->hasUserDeclaredCtor)) {
        return false;
    }
    APValue initStruct = objects_[oid].value;
    if (!applyDefaultMemberInits(varType, initStruct, frame, 0, &dstLVal)) {
        return false;
    }
    objects_[oid].value = initStruct;
    outValue            = std::move(initStruct);
    return true;
}

bool isSingleSameStructInit(
    const std::vector<compiler::parse::Expr*>& initValues, const compiler::parse::Type& targetType)
{
    return (initValues.size() == 1u) && (initValues[0] != nullptr)
        && (initValues[0]->richType.base == compiler::parse::BaseTypeKind::Struct)
        && (initValues[0]->richType.structName == targetType.structName) && !initValues[0]->richType.isPointer();
}

bool ConstEvalVM::evalStructVarInitBody(
    const VarInitRequest& req, const compiler::parse::Type& varType, uint64_t oid, EvalFrame& frame, APValue& outValue)
{
    const compiler::parse::StructDecl* sd = findStruct(varType.structName);
    if (req.initialiser != nullptr) {
        return evalStructVarInitFromExpr(req, sd, oid, frame, outValue);
    }
    if (req.ctorDecl != nullptr) {
        const ConstEvalLValue dstLVal { oid, {}, false };
        if (!evalCtor(req.ctorDecl, dstLVal, *req.initValues, frame, false)) {
            return false;
        }
        outValue = objects_[oid].value;
        return true;
    }
    if (isSingleSameStructInit(*req.initValues, varType)) {
        APValue rhs;
        if (!evalExpr((*req.initValues)[0], frame, rhs)) {
            return false;
        }
        if (rhs.kind == APValueKind::Struct) {
            const uint64_t srcId = rhs.objectId;
            outValue             = std::move(rhs);
            if (srcId != 0) {
                rebindPrvalueSelfPointers(outValue, srcId, oid);
                outValue.objectId = 0;
            }
            return true;
        }
    }
    if (!req.initValues->empty()) {
        APValue objVal = objects_[oid].value;
        if (!applyAggregateInit(sd, varType, *req.initValues, frame, objVal)) {
            return false;
        }
        outValue = std::move(objVal);
        return true;
    }
    return evalStructVarDefaultInit(varType, sd, oid, frame, outValue);
}

bool ConstEvalVM::evalStructVarInit(
    const VarInitRequest& req, const compiler::parse::Type& varType, EvalFrame& frame, APValue& outValue)
{
    const bool zeroDef    = (req.initialiser == nullptr) && (req.ctorDecl == nullptr);
    APValue objVal        = initDefaultValue(varType, zeroDef);
    const uint64_t oid    = allocateObject(std::move(objVal), varType, AllocFlags {});
    const bool ok         = evalStructVarInitBody(req, varType, oid, frame, outValue);
    objects_[oid].isAlive = false;
    if (!ok || !destroyScope(frame.scopeStack.back(), frame)) {
        return false;
    }
    return verifyNoLeaks(outValue);
}

bool ConstEvalVM::evalScalarVarInit(
    const VarInitRequest& req, const compiler::parse::Type& varType, EvalFrame& frame, APValue& outValue)
{
    compiler::parse::Expr* expr = req.initialiser;
    if (expr == nullptr) {
        if (req.initValues->empty()) {
            outValue = initDefaultValue(varType, req.zeroInitDefault);
            return (outValue.kind != APValueKind::Uninitialized) && verifyNoLeaks(outValue);
        }
        expr = (*req.initValues)[0];
    }
    if (!evalExpr(expr, frame, outValue) || !convertAPValue(outValue, varType, outValue)) {
        return false;
    }
    return destroyScope(frame.scopeStack.back(), frame) && verifyNoLeaks(outValue);
}

void ConstEvalVM::rebindPrvalueSelfPointers(APValue& rootVal, uint64_t oldId, uint64_t newId)
{
    if ((oldId == 0) || (oldId == newId)) {
        return;
    }
    std::vector<APValue*> stack;
    stack.push_back(&rootVal);
    while (!stack.empty()) {
        APValue* cur = stack.back();
        stack.pop_back();
        if ((cur->kind == APValueKind::Pointer) && !cur->isFunctionPtr && (cur->objectId == oldId)) {
            cur->objectId = newId;
        } else if (cur->kind == APValueKind::Struct) {
            if (cur->objectId == oldId) {
                cur->objectId = newId;
            }
            for (auto& [k, fieldVal] : cur->fields) {
                (void)k;
                stack.push_back(&fieldVal);
            }
        } else if (cur->kind == APValueKind::Array) {
            for (APValue& elem : cur->elements) {
                stack.push_back(&elem);
            }
        } else {
            // Remaining value kinds do not embed object IDs.
        }
    }
}

uint64_t ConstEvalVM::allocateObject(APValue val, const compiler::parse::Type& declType, const AllocFlags& flags)
{
    const uint64_t id = objects_.size();
    ConstEvalObject obj;
    obj.id    = id;
    obj.value = std::move(val);
    if ((obj.value.kind == APValueKind::Struct) && (obj.value.objectId != 0)) {
        const uint64_t srcId = obj.value.objectId;
        rebindPrvalueSelfPointers(obj.value, srcId, id);
        obj.value.objectId = 0;
    }
    obj.declaredType      = declType;
    obj.isHeapAllocated   = flags.isHeap;
    obj.isArrayAllocation = flags.isArr;
    obj.isAlive           = true;
    obj.isConst           = flags.isConst;
    obj.isGlobal          = flags.isGlobal;
    obj.frameDepth        = flags.frameDepth;
    objects_.push_back(std::move(obj));
    return id;
}

const compiler::parse::StructDecl* ConstEvalVM::findStruct(const std::string& name) const
{
    const decltype((sema_.structs_).end()) it = sema_.structs_.find(name);
    return (it != sema_.structs_.end()) ? it->second : nullptr;
}

compiler::parse::FunctionDecl* ConstEvalVM::findDefaultCtor(const compiler::parse::StructDecl* sd) const
{
    if (sd == nullptr) {
        return nullptr;
    }
    const decltype((sema_.overloads_).end()) ovIt = sema_.overloads_.find(sd->qualifiedName + "::__ctor");
    if (ovIt == sema_.overloads_.end()) {
        return nullptr;
    }
    for (const Sema::FunctionSignature& sig : ovIt->second) {
        if ((sig.decl == nullptr) || sig.decl->isDeleted) {
            continue;
        }
        if (sig.decl->params.empty() || (sig.decl->params[0].defaultValue != nullptr)) {
            return sig.decl;
        }
    }
    return nullptr;
}

compiler::parse::Type ConstEvalVM::peelArrayElementType(const compiler::parse::Type& ty) const
{
    if (ty.canonicalType.isValid() && (sema_.tu_ != nullptr) && (sema_.tu_->typeSystem != nullptr)
        && (sema_.tu_->typeSystem->kindOf(ty.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
        return sema_.tu_->typeSystem->toLegacyType(sema_.tu_->typeSystem->nodeOf(ty.canonicalType.id).elementType);
    }
    compiler::parse::Type elemTy = ty;
    elemTy.arrayLength           = 0;
    elemTy.isUnboundedArray      = false;
    elemTy.arrayLengthParam.clear();
    elemTy.arrayLengthExpr = nullptr;
    elemTy.canonicalType   = compiler::parse::QualType {};
    return elemTy;
}

APValue ConstEvalVM::initDefaultStructValue(const compiler::parse::Type& ty, bool zeroInit) const
{
    const compiler::parse::StructDecl* sd = findStruct(ty.structName);
    APValue sv                            = APValue::makeStruct(ty.structName, (sd != nullptr) && sd->isUnion, ty);
    if (sd == nullptr) {
        return sv;
    }
    for (const compiler::parse::StructField& f : sd->fields) {
        sv.fields[f.name] = sd->isUnion ? APValue::makeUninitialized() : initDefaultValue(f.type, zeroInit);
    }
    if (sd->isUnion && zeroInit && !sd->fields.empty()) {
        sv.activeUnionMember          = sd->fields[0].name;
        sv.fields[sd->fields[0].name] = initDefaultValue(sd->fields[0].type, true);
    }
    return sv;
}

APValue ConstEvalVM::initDefaultValue(const compiler::parse::Type& rawTy, bool zeroInit) const
{
    const compiler::parse::Type ty = sema_.resolveType(rawTy, sema_.activeNamespaces_);
    if (ty.arrayLength > 0) {
        const compiler::parse::Type elemTy = peelArrayElementType(ty);
        std::vector<APValue> elems;
        elems.reserve(ty.arrayLength);
        for (uint64_t i = 0; i < ty.arrayLength; ++i) {
            elems.push_back(initDefaultValue(elemTy, zeroInit));
        }
        return APValue::makeArray(std::move(elems), ty);
    }
    if (ty.isReference || ty.isRvalueRef) {
        return APValue::makeNullPtr(ty);
    }
    if ((ty.base == compiler::parse::BaseTypeKind::Struct) && !ty.isPointer()) {
        return initDefaultStructValue(ty, zeroInit);
    }
    return buildDefaultObjectValue(ty, zeroInit);
}

uint64_t ConstEvalVM::materializeGlobalValue(
    const std::string& name, const APValue& val, const compiler::parse::Type& ty)
{
    const decltype((globalObjectIds_).end()) git = globalObjectIds_.find(name);
    if (git != globalObjectIds_.end()) {
        return git->second;
    }
    AllocFlags flags;
    flags.isConst            = true;
    flags.isGlobal           = true;
    const uint64_t oid       = allocateObject(val, ty, flags);
    objects_[oid].globalName = name;
    globalObjectIds_[name]   = oid;
    return oid;
}

void ConstEvalVM::stampGlobalPointer(APValue& ptr) const
{
    if ((ptr.kind == APValueKind::Pointer) && !ptr.isFunctionPtr && (ptr.objectId != 0)
        && (ptr.objectId < objects_.size()) && !objects_[ptr.objectId].globalName.empty()) {
        ptr.globalObjectName = objects_[ptr.objectId].globalName;
    }
}

uint64_t ConstEvalVM::rebindGlobalPointer(const APValue& ptr)
{
    if (ptr.globalObjectName.empty()) {
        return ptr.objectId;
    }
    const decltype((globalObjectIds_).end()) git = globalObjectIds_.find(ptr.globalObjectName);
    if (git != globalObjectIds_.end()) {
        return git->second;
    }
    if (ptr.globalObjectName.starts_with("__typeid::")) {
        compiler::parse::Type tiObjT;
        tiObjT.base       = compiler::parse::BaseTypeKind::Struct;
        tiObjT.structName = "std::type_info";
        return materializeGlobalValue(
            ptr.globalObjectName, APValue::makeStruct("std::type_info", false, tiObjT), tiObjT);
    }
    const decltype((sema_.constValues_).end()) cit = sema_.constValues_.find(ptr.globalObjectName);
    if (cit != sema_.constValues_.end()) {
        return materializeGlobalValue(ptr.globalObjectName, cit->second, cit->second.valueType);
    }
    const decltype((sema_.globals_).end()) gIt = sema_.globals_.find(ptr.globalObjectName);
    if (gIt != sema_.globals_.end()) {
        return materializeGlobalValue(ptr.globalObjectName, initDefaultValue(gIt->second, false), gIt->second);
    }
    return ptr.objectId;
}

/// @endcond

bool Sema::evalConstValue(
    compiler::parse::Expr* expr, APValue& outValue, const std::unordered_map<std::string, int64_t>* env)
{
    ConstEvalVM vm(*this);
    return vm.evalTopLevel(expr, outValue, env);
}

// clean-allow: CC-002 (header signature fixed in Sema.hpp)
bool Sema::evalConstVarInit(const compiler::parse::Type& varType, compiler::parse::Expr* initialiser,
    const std::vector<compiler::parse::Expr*>& initValues, compiler::parse::FunctionDecl* ctorDecl, APValue& outValue,
    bool zeroInitDefault)
{
    ConstEvalVM vm(*this);
    const ConstEvalVM::VarInitRequest req { &varType, initialiser, &initValues, ctorDecl, zeroInitDefault };
    return vm.evalVarInit(req, outValue);
}

bool Sema::evalConstExpr(
    compiler::parse::Expr* expr, int64_t& outValue, const std::unordered_map<std::string, int64_t>* env)
{
    APValue val;
    if (!evalConstValue(expr, val, env)) {
        return false;
    }
    return val.toInt64(outValue);
}

} // namespace compiler::sema
