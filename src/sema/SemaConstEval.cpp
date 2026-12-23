/**
 * @file SemaConstEval.cpp
 * @brief Object-model C++23 constexpr and consteval virtual machine interpreter.
 */

#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace compiler {

namespace {

    /**
     * @brief Normalize resolved type bit width and signedness for APValue integer math.
     * @param ty Resolved integer, boolean, character, or enum type.
     * @param outUnsigned Receives true for unsigned arithmetic types.
     * @param outBits Receives storage bit width (1, 8, 16, 32, or 64).
     */
    void integerMetrics(const Type& ty, bool& outUnsigned, uint8_t& outBits)
    {
        if (ty.base == BaseTypeKind::Bool) {
            outUnsigned = true;
            outBits = 1;
            return;
        }
        outUnsigned = ty.isUnsigned();
        switch (ty.base) {
        case BaseTypeKind::Int8:
        case BaseTypeKind::UInt8:
        case BaseTypeKind::Char8:
            outBits = 8;
            break;
        case BaseTypeKind::Int16:
        case BaseTypeKind::UInt16:
        case BaseTypeKind::Char16:
            outBits = 16;
            break;
        case BaseTypeKind::Int64:
        case BaseTypeKind::UInt64:
            outBits = 64;
            break;
        default:
            outBits = 32;
            break;
        }
    }

    /**
     * @brief Build a canonical type identity key for constexpr typeid comparisons.
     * @param rawTy Resolved type descriptor.
     * @return Canonical key string ignoring top-level cv-ref qualifiers.
     * @satisfies REQ-CPP23-7.7-03
     */
    std::string canonicalTypeIdKey(const Type& rawTy)
    {
        std::string key = std::to_string(static_cast<int>(rawTy.base));
        if (!rawTy.structName.empty()) {
            key.push_back(':');
            key.append(rawTy.structName);
        }
        if (rawTy.pointerDepth > 0) {
            key.append("*p");
            key.append(std::to_string(rawTy.pointerDepth));
        }
        if (rawTy.arrayLength > 0) {
            key.append("[");
            key.append(std::to_string(rawTy.arrayLength));
            key.append("]");
        }
        return key;
    }

    /**
     * @brief Check if an APValue recursively contains any pointer to a non-global object.
     * @param val Root constant evaluation value to inspect.
     * @param objects Live object table inside the interpreter.
     * @return True when all embedded pointers refer to null, functions, or global storage.
     */
    bool containsOnlyGlobalPointers(const APValue& val, const std::vector<ConstEvalObject>& objects)
    {
        if (val.kind == APValueKind::Pointer) {
            if (val.isFunctionPtr || val.objectId == 0 || !val.globalObjectName.empty()) {
                return true;
            }
            if (val.objectId >= objects.size()) {
                return false;
            }
            const ConstEvalObject& target = objects[val.objectId];
            return target.isGlobal && target.isAlive;
        }
        if (val.kind == APValueKind::Array) {
            for (const APValue& elem : val.elements) {
                if (!containsOnlyGlobalPointers(elem, objects)) {
                    return false;
                }
            }
            return true;
        }
        if (val.kind == APValueKind::Struct) {
            for (const auto& [name, fieldVal] : val.fields) {
                (void)name;
                if (!containsOnlyGlobalPointers(fieldVal, objects)) {
                    return false;
                }
            }
            return true;
        }
        return true;
    }

    /**
     * @brief Build an uninitialized or default-member value tree without executing constructors.
     * @param sema Semantic analyzer holding struct and enum tables.
     * @param rawTy Target C++23 type.
     * @param zeroInit True to zero-initialize scalar fields and omitted aggregate elements.
     * @return Constructed APValue placeholder matching ty.
     */
    APValue buildDefaultObjectValue(const Sema& sema, const Type& rawTy, bool zeroInit)
    {
        const Type ty = rawTy;
        if (ty.arrayLength > 0) {
            Type elemTy = ty;
            elemTy.arrayLength = 0;
            elemTy.arrayLengthParam.clear();
            elemTy.arrayLengthExpr = nullptr;
            elemTy.canonicalType = QualType { };
            std::vector<APValue> elems;
            elems.reserve(ty.arrayLength);
            for (uint64_t i = 0; i < ty.arrayLength; ++i) {
                elems.push_back(buildDefaultObjectValue(sema, elemTy, zeroInit));
            }
            return APValue::makeArray(std::move(elems), ty);
        }
        if (ty.isPointer() || ty.base == BaseTypeKind::NullPtr) {
            return zeroInit ? APValue::makeNullPtr(ty) : APValue::makeUninitialized();
        }
        if (ty.base == BaseTypeKind::MemberPointer) {
            return zeroInit ? APValue::makeMemberPointer(ty.structName, "", ty) : APValue::makeUninitialized();
        }
        if (ty.isFloatingPoint()) {
            const bool isF32 = (ty.base == BaseTypeKind::Float32);
            return zeroInit ? APValue::makeFloat(0.0, isF32, ty) : APValue::makeUninitialized();
        }
        if (ty.isIntegral() || ty.base == BaseTypeKind::Enum) {
            if (!zeroInit) {
                return APValue::makeUninitialized();
            }
            bool isUns = false;
            uint8_t bits = 32;
            integerMetrics(ty, isUns, bits);
            return APValue::makeInt(0, isUns, bits, ty);
        }
        if (ty.base == BaseTypeKind::Struct) {
            const StructDecl* sd = nullptr;
            // Lookup resolved struct definition by qualified name.
            // Access via public ConstEvalVM friend methods happens below; here return bare struct.
            (void)sd;
            APValue sv = APValue::makeStruct(ty.structName, false, ty);
            return sv;
        }
        return APValue::makeUninitialized();
    }

} // namespace

/**
 * @brief Stateful compile-time C++23 object-model interpreter executing expressions and statements.
 * @satisfies REQ-CPP23-7.7-01
 */
class ConstEvalVM {
public:
    /**
     * @brief Execution control state across statements inside one function frame.
     * @satisfies REQ-CPP23-7.7-01
     */
    enum class FlowState {
        Normal, ///< Sequential statement execution continues.
        Break, ///< Loop or switch break requested.
        Continue, ///< Loop iteration continue requested.
        Return, ///< Function return statement executed.
        Goto ///< Jump to named label inside current function requested.
    };

    /**
     * @brief Single activation frame for a constexpr function, constructor, or block call.
     * @satisfies REQ-CPP23-7.7-01
     */
    struct EvalFrame {
        std::unordered_map<std::string, uint64_t> localObjects; ///< Local variable and by-value param object IDs.
        std::unordered_map<std::string, ConstEvalLValue> refBindings; ///< Reference parameter and reference variable targets.
        std::vector<std::vector<uint64_t>> scopeStack; ///< Local objects per active lexical scope.
        std::optional<ConstEvalLValue> thisLVal; ///< Bound receiver object when executing a method.
        std::string currentStructName; ///< Declaring class qualified name inside a method.
        uint32_t depth { 0 }; ///< Call nesting depth.
        std::string gotoTarget; ///< Active label name when flow is Goto.
    };

    /**
     * @brief Construct a ConstEvalVM bound to a Sema instance.
     * @param sema Owning semantic analyzer.
     * @satisfies REQ-CPP23-7.7-01
     */
    explicit ConstEvalVM(Sema& sema)
        : sema_(sema)
    {
        ConstEvalObject nullSlot;
        nullSlot.id = 0;
        nullSlot.isAlive = false;
        objects_.push_back(std::move(nullSlot));
    }

    /**
     * @brief Evaluate a top-level constant expression and verify heap and pointer invariants.
     * @param expr Root expression AST node.
     * @param outValue Receives evaluated APValue on success.
     * @param env Optional scalar environment map from AST evaluator callers.
     * @return True if constant evaluation succeeds without undefined behavior or leaks.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalTopLevel(Expr* expr, APValue& outValue, const std::unordered_map<std::string, int64_t>* env)
    {
        if (expr == nullptr) {
            return false;
        }
        EvalFrame rootFrame;
        rootFrame.depth = 0;
        rootFrame.scopeStack.emplace_back();
        if (env != nullptr) {
            for (const auto& [name, val] : *env) {
                Type intT = Type::fromTypeKind(TypeKind::Int64);
                const APValue v = APValue::makeInt(val, false, 64, intT);
                const uint64_t oid = allocateObject(v, intT, false, false, false, false, 0);
                rootFrame.localObjects[name] = oid;
                rootFrame.scopeStack.back().push_back(oid);
            }
        }
        const bool ok = evalExpr(expr, rootFrame, outValue);
        const bool cleanupOk = destroyScope(rootFrame.scopeStack.back(), rootFrame);
        rootFrame.scopeStack.pop_back();
        if (!ok || !cleanupOk) {
            return false;
        }
        if (outValue.kind == APValueKind::Uninitialized) {
            return false;
        }
        return verifyNoLeaks(outValue);
    }

    /**
     * @brief Evaluate initialization of a constexpr or constinit variable.
     * @param rawVarType Declared variable type.
     * @param initializer Optional single initializer expression.
     * @param initValues Optional brace initializer expressions.
     * @param ctorDecl Optional resolved constructor declaration.
     * @param outValue Receives evaluated APValue representing the initialized object.
     * @param zeroInitDefault True to zero-initialize scalar or aggregate storage when no initializer is given.
     * @return True when initialization completes without errors or leaked allocations.
     * @satisfies REQ-CPP23-7.7-03
     */
    bool evalVarInit(
        const Type& rawVarType,
        Expr* initializer,
        const std::vector<Expr*>& initValues,
        FunctionDecl* ctorDecl,
        APValue& outValue,
        bool zeroInitDefault = false)
    {
        const Type varType = sema_.resolveType(rawVarType, sema_.activeNamespaces_);
        EvalFrame frame;
        frame.depth = 0;
        frame.scopeStack.emplace_back();

        if (varType.isReference || varType.isRvalueRef) {
            if (initializer == nullptr) {
                return false;
            }
            ConstEvalLValue refLVal;
            if (!evalLValue(initializer, frame, refLVal)) {
                return false;
            }
            if (refLVal.objectId == 0 || refLVal.objectId >= objects_.size() || !objects_[refLVal.objectId].isGlobal) {
                return false;
            }
            outValue = APValue::makePointer(refLVal.objectId, refLVal.path, varType);
            stampGlobalPointer(outValue);
            return destroyScope(frame.scopeStack.back(), frame) && verifyNoLeaks(outValue);
        }

        if (varType.arrayLength > 0) {
            APValue arr = initDefaultValue(varType, true);
            for (size_t i = 0; i < initValues.size() && i < arr.elements.size(); ++i) {
                if (!evalExpr(initValues[i], frame, arr.elements[i])) {
                    return false;
                }
            }
            if (initializer != nullptr) {
                if (!evalExpr(initializer, frame, arr)) {
                    return false;
                }
            } else {
                const Type elemTy = peelArrayElementType(varType);
                for (size_t i = initValues.size(); i < arr.elements.size(); ++i) {
                    if (!applyDefaultMemberInits(elemTy, arr.elements[i], frame)) {
                        return false;
                    }
                }
            }
            outValue = std::move(arr);
            return destroyScope(frame.scopeStack.back(), frame) && verifyNoLeaks(outValue);
        }

        if (varType.base == BaseTypeKind::Struct && !varType.isPointer()) {
            const StructDecl* sd = findStruct(varType.structName);
            APValue objVal = initDefaultValue(varType, initializer == nullptr && ctorDecl == nullptr);
            const uint64_t oid = allocateObject(objVal, varType, false, false, false, false, 0);
            ConstEvalLValue dstLVal { oid, { }, false };

            if (initializer != nullptr) {
                APValue rhs;
                if (!evalExpr(initializer, frame, rhs)) {
                    return false;
                }
                if (rhs.kind != APValueKind::Struct && sd != nullptr && ctorDecl != nullptr) {
                    std::vector<Expr*> oneArg { initializer };
                    if (!evalCtor(ctorDecl, dstLVal, oneArg, frame, false)) {
                        return false;
                    }
                    outValue = objects_[oid].value;
                } else {
                    outValue = std::move(rhs);
                }
            } else if (ctorDecl != nullptr) {
                if (!evalCtor(ctorDecl, dstLVal, initValues, frame, false)) {
                    return false;
                }
                outValue = objects_[oid].value;
            } else if (!initValues.empty()) {
                if (!applyAggregateInit(sd, varType, initValues, frame, objVal)) {
                    return false;
                }
                outValue = std::move(objVal);
            } else {
                FunctionDecl* defCtor = findDefaultCtor(sd);
                if (defCtor != nullptr) {
                    if (!evalCtor(defCtor, dstLVal, { }, frame, false)) {
                        return false;
                    }
                    outValue = objects_[oid].value;
                } else if (sd != nullptr && (sd->defaultCtorDeleted || sd->hasUserDeclaredCtor)) {
                    return false;
                } else {
                    APValue initStruct = std::move(objVal);
                    objects_[oid].value = initStruct;
                    if (!applyDefaultMemberInits(varType, initStruct, frame, 0, &dstLVal)) {
                        return false;
                    }
                    objects_[oid].value = initStruct;
                    outValue = std::move(initStruct);
                }
            }
            objects_[oid].isAlive = false;
            if (!destroyScope(frame.scopeStack.back(), frame)) {
                return false;
            }
            return verifyNoLeaks(outValue);
        }

        if (initializer == nullptr) {
            if (!initValues.empty()) {
                if (!evalExpr(initValues[0], frame, outValue)) {
                    return false;
                }
                return convertAPValue(outValue, varType, outValue)
                    && destroyScope(frame.scopeStack.back(), frame)
                    && verifyNoLeaks(outValue);
            }
            outValue = initDefaultValue(varType, zeroInitDefault);
            return outValue.kind != APValueKind::Uninitialized && verifyNoLeaks(outValue);
        }
        if (!evalExpr(initializer, frame, outValue)) {
            return false;
        }
        if (!convertAPValue(outValue, varType, outValue)) {
            return false;
        }
        return destroyScope(frame.scopeStack.back(), frame) && verifyNoLeaks(outValue);
    }

private:
    static constexpr uint64_t kMaxSteps = TranslationLimits::kMaxConstEvalSteps; ///< Instruction evaluation step limit.
    static constexpr uint32_t kMaxCallDepth = TranslationLimits::kMaxConstEvalDepth; ///< Recursive constexpr call limit.

    /**
     * @brief Record one evaluation step and fail when step budget expires.
     * @return True while step count remains within limit.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool tick()
    {
        return ++steps_ <= kMaxSteps;
    }

    /**
     * @brief Rebind self-referential pointer fields from a dead temporary object ID to a live object ID.
     * @param val Value tree whose pointer fields are updated.
     * @param oldId Source temporary object ID.
     * @param newId Destination live object ID.
     * @satisfies REQ-CPP23-7.7-01
     */
    static void rebindPrvalueSelfPointers(APValue& val, uint64_t oldId, uint64_t newId)
    {
        if (oldId == 0 || oldId == newId) {
            return;
        }
        if (val.kind == APValueKind::Pointer && !val.isFunctionPtr && val.objectId == oldId) {
            val.objectId = newId;
            return;
        }
        if (val.kind == APValueKind::Struct) {
            if (val.objectId == oldId) {
                val.objectId = newId;
            }
            for (auto& [k, fieldVal] : val.fields) {
                (void)k;
                rebindPrvalueSelfPointers(fieldVal, oldId, newId);
            }
        } else if (val.kind == APValueKind::Array) {
            for (APValue& elem : val.elements) {
                rebindPrvalueSelfPointers(elem, oldId, newId);
            }
        }
    }

    /**
     * @brief Allocate a tracked object slot in the interpreter store.
     * @param val Initial stored value.
     * @param declType Declared object type.
     * @param isHeap True for new or new[] heap storage.
     * @param isArr True for new[] array heap storage.
     * @param isConst True for read-only objects after construction.
     * @param isGlobal True for static-duration and string-literal storage.
     * @param frameDepth Owning activation depth.
     * @return Allocated non-zero object identifier.
     * @satisfies REQ-CPP23-7.7-01
     */
    uint64_t allocateObject(
        APValue val,
        const Type& declType,
        bool isHeap,
        bool isArr,
        bool isConst,
        bool isGlobal,
        uint32_t frameDepth)
    {
        const uint64_t id = objects_.size();
        ConstEvalObject obj;
        obj.id = id;
        obj.value = std::move(val);
        if (obj.value.kind == APValueKind::Struct && obj.value.objectId != 0) {
            const uint64_t srcId = obj.value.objectId;
            rebindPrvalueSelfPointers(obj.value, srcId, id);
            obj.value.objectId = 0;
        }
        obj.declaredType = declType;
        obj.isHeapAllocated = isHeap;
        obj.isArrayAllocation = isArr;
        obj.isAlive = true;
        obj.isConst = isConst;
        obj.isGlobal = isGlobal;
        obj.frameDepth = frameDepth;
        objects_.push_back(std::move(obj));
        return id;
    }

    /**
     * @brief Look up a StructDecl definition by name using Sema lookup helpers.
     * @param name Unqualified or qualified struct name.
     * @return Matching StructDecl pointer, or nullptr.
     * @satisfies REQ-CPP23-7.7-01
     */
    const StructDecl* findStruct(const std::string& name) const
    {
        const auto it = sema_.structs_.find(name);
        if (it != sema_.structs_.end()) {
            return it->second;
        }
        return nullptr;
    }

    /**
     * @brief Find an explicit or defaulted zero-argument constructor for sd.
     * @param sd Target struct declaration.
     * @return Zero-argument FunctionDecl pointer, or nullptr.
     * @satisfies REQ-CPP23-7.7-01
     */
    FunctionDecl* findDefaultCtor(const StructDecl* sd) const
    {
        if (sd == nullptr) {
            return nullptr;
        }
        const auto ovIt = sema_.overloads_.find(sd->qualifiedName + "::__ctor");
        if (ovIt == sema_.overloads_.end()) {
            return nullptr;
        }
        for (const Sema::FunctionSignature& sig : ovIt->second) {
            if (sig.decl == nullptr || sig.decl->isDeleted) {
                continue;
            }
            if (sig.decl->params.empty() || sig.decl->params[0].defaultValue != nullptr) {
                return sig.decl;
            }
        }
        return nullptr;
    }

    /**
     * @brief Peel the outermost array dimension from a Type while preserving nested bounds.
     * @param ty Array type to peel.
     * @return Direct element Type for single- or multi-dimensional arrays.
     * @satisfies REQ-CPP23-7.7-01
     */
    Type peelArrayElementType(const Type& ty) const
    {
        if (ty.canonicalType.isValid() && sema_.tu_ != nullptr && sema_.tu_->typeSystem != nullptr
            && sema_.tu_->typeSystem->kindOf(ty.canonicalType) == TypeNodeKind::Array) {
            return sema_.tu_->typeSystem->toLegacyType(
                sema_.tu_->typeSystem->nodeOf(ty.canonicalType.id).elementType);
        }
        Type elemTy = ty;
        elemTy.arrayLength = 0;
        elemTy.isUnboundedArray = false;
        elemTy.arrayLengthParam.clear();
        elemTy.arrayLengthExpr = nullptr;
        elemTy.canonicalType = QualType { };
        return elemTy;
    }

    /**
     * @brief Construct a default or zeroed APValue tree including StructDecl fields.
     * @param rawTy Target resolved type.
     * @param zeroInit True to zero-initialize leaf scalars.
     * @return Populated APValue tree.
     * @satisfies REQ-CPP23-7.7-01
     */
    APValue initDefaultValue(const Type& rawTy, bool zeroInit) const
    {
        const Type ty = sema_.resolveType(rawTy, sema_.activeNamespaces_);
        if (ty.arrayLength > 0) {
            const Type elemTy = peelArrayElementType(ty);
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
        if (ty.base == BaseTypeKind::Struct && !ty.isPointer()) {
            const StructDecl* sd = findStruct(ty.structName);
            APValue sv = APValue::makeStruct(ty.structName, sd != nullptr && sd->isUnion, ty);
            if (sd != nullptr) {
                for (const StructField& f : sd->fields) {
                    if (sd->isUnion) {
                        sv.fields[f.name] = APValue::makeUninitialized();
                    } else {
                        sv.fields[f.name] = initDefaultValue(f.type, zeroInit);
                    }
                }
                if (sd->isUnion && zeroInit && !sd->fields.empty()) {
                    sv.activeUnionMember = sd->fields[0].name;
                    sv.fields[sd->fields[0].name] = initDefaultValue(sd->fields[0].type, true);
                }
            }
            return sv;
        }
        return buildDefaultObjectValue(sema_, ty, zeroInit);
    }

    /**
     * @brief Materialize a named constant or APValue global into a global ConstEvalObject.
     * @param name Variable identifier or qualified constant name.
     * @param val Stored APValue payload.
     * @param ty Declared type.
     * @return Object identifier inside objects_.
     * @satisfies REQ-CPP23-7.7-01
     */
    uint64_t materializeGlobalValue(const std::string& name, const APValue& val, const Type& ty)
    {
        const auto git = globalObjectIds_.find(name);
        if (git != globalObjectIds_.end()) {
            return git->second;
        }
        const uint64_t oid = allocateObject(val, ty, false, false, true, true, 0);
        objects_[oid].globalName = name;
        globalObjectIds_[name] = oid;
        return oid;
    }

    /**
     * @brief Record the canonical global object key on a pointer targeting global storage.
     * @param ptr Pointer APValue to annotate when its objectId names a global slot.
     * @satisfies REQ-CPP23-7.7-03
     */
    void stampGlobalPointer(APValue& ptr) const
    {
        if (ptr.kind == APValueKind::Pointer && !ptr.isFunctionPtr && ptr.objectId != 0
            && ptr.objectId < objects_.size() && !objects_[ptr.objectId].globalName.empty()) {
            ptr.globalObjectName = objects_[ptr.objectId].globalName;
        }
    }

    /**
     * @brief Resolve a global pointer APValue to a valid object ID in this ConstEvalVM instance.
     * @param ptr Pointer APValue potentially produced by an earlier ConstEvalVM instance.
     * @return Live object ID in objects_, or original objectId when no global key is set.
     * @satisfies REQ-CPP23-7.7-03
     */
    uint64_t rebindGlobalPointer(const APValue& ptr)
    {
        if (ptr.globalObjectName.empty()) {
            return ptr.objectId;
        }
        if (const auto git = globalObjectIds_.find(ptr.globalObjectName); git != globalObjectIds_.end()) {
            return git->second;
        }
        if (ptr.globalObjectName.starts_with("__typeid::")) {
            Type tiObjT;
            tiObjT.base = BaseTypeKind::Struct;
            tiObjT.structName = "std::type_info";
            return materializeGlobalValue(
                ptr.globalObjectName,
                APValue::makeStruct("std::type_info", false, tiObjT),
                tiObjT);
        }
        if (const auto cit = sema_.constValues_.find(ptr.globalObjectName); cit != sema_.constValues_.end()) {
            return materializeGlobalValue(ptr.globalObjectName, cit->second, cit->second.valueType);
        }
        if (const auto git = sema_.globals_.find(ptr.globalObjectName); git != sema_.globals_.end()) {
            return materializeGlobalValue(ptr.globalObjectName, initDefaultValue(git->second, false), git->second);
        }
        return ptr.objectId;
    }

    /**
     * @brief Navigate a mutable subobject path inside objects_, checking union active members and array bounds.
     * @param lval Target lvalue designator.
     * @param isWrite True for mutating access (updates union active member).
     * @param outPtr Receives pointer to located APValue node.
     * @param outOwnerStruct Receives enclosing struct value when accessing a struct member.
     * @return True when object is alive and path resolves safely.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool resolvePath(
        const ConstEvalLValue& lval,
        bool isWrite,
        APValue*& outPtr,
        APValue** outOwnerStruct = nullptr)
    {
        if (lval.objectId == 0 || lval.objectId >= objects_.size()) {
            return false;
        }
        ConstEvalObject& obj = objects_[lval.objectId];
        if (!obj.isAlive) {
            return false;
        }
        if (isWrite && (obj.isConst || lval.isConstAccess) && !constructingIds_.contains(obj.id)) {
            return false;
        }
        APValue* cur = &obj.value;
        APValue* parentStruct = nullptr;
        for (size_t s = 0; s < lval.path.size(); ++s) {
            const SubobjectStep& step = lval.path[s];
            if (step.kind == SubobjectStepKind::ArrayIndex) {
                if (cur->kind != APValueKind::Array || step.index >= cur->elements.size()) {
                    return false;
                }
                parentStruct = nullptr;
                cur = &cur->elements[step.index];
            } else if (step.kind == SubobjectStepKind::Field) {
                if (cur->kind != APValueKind::Struct) {
                    return false;
                }
                if (cur->isUnion) {
                    if (isWrite && s + 1 == lval.path.size()) {
                        if (cur->activeUnionMember != step.fieldName) {
                            const StructDecl* usd = findStruct(cur->valueType.structName);
                            Type fieldT = Type::fromTypeKind(TypeKind::Int32);
                            if (usd != nullptr) {
                                for (const StructField& f : usd->fields) {
                                    if (f.name == step.fieldName) {
                                        fieldT = f.type;
                                        break;
                                    }
                                }
                            }
                            cur->activeUnionMember = step.fieldName;
                            cur->fields[step.fieldName] = initDefaultValue(fieldT, false);
                        }
                    } else if (cur->activeUnionMember != step.fieldName) {
                        return false;
                    }
                }
                auto fit = cur->fields.find(step.fieldName);
                if (fit == cur->fields.end()) {
                    if (!isWrite) {
                        return false;
                    }
                    cur->fields[step.fieldName] = APValue::makeUninitialized();
                    fit = cur->fields.find(step.fieldName);
                }
                parentStruct = cur;
                cur = &fit->second;
            } else {
                // Base class slice step preserves struct identity.
                continue;
            }
        }
        if (!isWrite && cur->kind == APValueKind::Uninitialized) {
            return false;
        }
        outPtr = cur;
        if (outOwnerStruct != nullptr) {
            *outOwnerStruct = parentStruct;
        }
        return true;
    }

    /**
     * @brief Read an initialized value from a live object subobject path.
     * @param lval Target lvalue designator.
     * @param outValue Receives copied APValue.
     * @return True when target is alive and initialized.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool readLValue(const ConstEvalLValue& lval, APValue& outValue)
    {
        APValue* ptr = nullptr;
        if (!resolvePath(lval, false, ptr)) {
            return false;
        }
        if (ptr->kind == APValueKind::Uninitialized) {
            return false;
        }
        outValue = *ptr;
        return true;
    }

    /**
     * @brief Write an APValue into a live, mutable object subobject path.
     * @param lval Target lvalue designator.
     * @param value New value to store.
     * @return True when object is mutable, alive, and path is valid.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool writeLValue(const ConstEvalLValue& lval, const APValue& value)
    {
        if (value.kind == APValueKind::Uninitialized) {
            return false;
        }
        APValue* ptr = nullptr;
        if (!resolvePath(lval, true, ptr)) {
            return false;
        }
        const Type targetType = ptr->valueType;
        if (ptr->kind != APValueKind::Uninitialized && targetType.base != BaseTypeKind::Void
            && (targetType.isIntegral() || targetType.isFloatingPoint())) {
            APValue conv;
            if (!convertAPValue(value, targetType, conv)) {
                return false;
            }
            *ptr = std::move(conv);
            return true;
        }
        *ptr = value;
        return true;
    }

    /**
     * @brief Evaluate signed or unsigned addition, subtraction, or multiplication with UB trapping.
     * @param op Binary operator (Add, Sub, or Mul).
     * @param lhs Left integer operand.
     * @param rhs Right integer operand.
     * @param resType Promoted result type.
     * @param outValue Receives checked result.
     * @return True when operation has no signed integer overflow.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool checkedIntArith(BinaryOp op, int64_t lhs, int64_t rhs, const Type& resType, APValue& outValue)
    {
        bool isUns = false;
        uint8_t bits = 32;
        integerMetrics(resType, isUns, bits);
        if (bits < 32) {
            bits = 32;
            isUns = false;
        }
        if (isUns) {
            uint64_t ures = 0;
            const uint64_t ul = static_cast<uint64_t>(lhs);
            const uint64_t ur = static_cast<uint64_t>(rhs);
            if (op == BinaryOp::Add) {
                ures = ul + ur;
            } else if (op == BinaryOp::Sub) {
                ures = ul - ur;
            } else {
                ures = ul * ur;
            }
            outValue = APValue::makeInt(static_cast<int64_t>(ures), true, bits, resType);
            return true;
        }
        if (bits == 32) {
            const int64_t l64 = static_cast<int32_t>(lhs);
            const int64_t r64 = static_cast<int32_t>(rhs);
            int64_t wide = 0;
            if (op == BinaryOp::Add) {
                wide = l64 + r64;
            } else if (op == BinaryOp::Sub) {
                wide = l64 - r64;
            } else {
                wide = l64 * r64;
            }
            if (wide < std::numeric_limits<int32_t>::min() || wide > std::numeric_limits<int32_t>::max()) {
                return false;
            }
            outValue = APValue::makeInt(wide, false, 32, resType);
            return true;
        }
        int64_t out64 = 0;
        bool ov = false;
        if (op == BinaryOp::Add) {
            ov = (rhs > 0 && lhs > std::numeric_limits<int64_t>::max() - rhs)
                || (rhs < 0 && lhs < std::numeric_limits<int64_t>::min() - rhs);
            if (!ov) {
                out64 = lhs + rhs;
            }
        } else if (op == BinaryOp::Sub) {
            ov = (rhs < 0 && lhs > std::numeric_limits<int64_t>::max() + rhs)
                || (rhs > 0 && lhs < std::numeric_limits<int64_t>::min() + rhs);
            if (!ov) {
                out64 = lhs - rhs;
            }
        } else {
            if (lhs == 0 || rhs == 0) {
                out64 = 0;
            } else if (lhs > 0) {
                ov = (rhs > 0)
                    ? (lhs > std::numeric_limits<int64_t>::max() / rhs)
                    : (rhs < std::numeric_limits<int64_t>::min() / lhs);
            } else {
                ov = (rhs > 0)
                    ? (lhs < std::numeric_limits<int64_t>::min() / rhs)
                    : (lhs < std::numeric_limits<int64_t>::max() / rhs);
            }
            if (!ov) {
                out64 = lhs * rhs;
            }
        }
        if (ov) {
            return false;
        }
        outValue = APValue::makeInt(out64, false, 64, resType);
        return true;
    }

    /**
     * @brief Convert an APValue to target resolved C++23 type.
     * @param src Source scalar or struct value.
     * @param rawTarget Target C++23 type descriptor.
     * @param out Receives converted APValue.
     * @return True when conversion is valid in constant evaluation.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool convertAPValue(const APValue& src, const Type& rawTarget, APValue& out) const
    {
        const Type target = sema_.resolveType(rawTarget, sema_.activeNamespaces_);
        if (target.base == BaseTypeKind::Void && !target.isPointer()) {
            out = APValue::makeVoid();
            return true;
        }
        if (target.isPointer() || target.base == BaseTypeKind::NullPtr) {
            if (src.kind == APValueKind::Pointer) {
                out = src;
                out.valueType = target;
                return true;
            }
            if (src.kind == APValueKind::Int && src.intVal == 0) {
                out = APValue::makeNullPtr(target);
                return true;
            }
            return false;
        }
        if (target.base == BaseTypeKind::MemberPointer) {
            if (src.kind == APValueKind::MemberPointer) {
                out = src;
                out.valueType = target;
                return true;
            }
            if ((src.kind == APValueKind::Pointer && !src.isFunctionPtr && src.objectId == 0)
                || (src.kind == APValueKind::Int && src.intVal == 0)) {
                out = APValue::makeMemberPointer(target.structName, "", target);
                return true;
            }
            return false;
        }
        if (target.base == BaseTypeKind::Bool) {
            bool b = false;
            if (!src.toBool(b)) {
                return false;
            }
            out = APValue::makeBool(b);
            return true;
        }
        if (target.isFloatingPoint()) {
            const bool isF32 = (target.base == BaseTypeKind::Float32);
            if (src.kind == APValueKind::Float) {
                out = APValue::makeFloat(src.floatVal, isF32, target);
                return true;
            }
            if (src.kind == APValueKind::Int) {
                const double dv = src.isUnsigned ? static_cast<double>(static_cast<uint64_t>(src.intVal))
                                                 : static_cast<double>(src.intVal);
                out = APValue::makeFloat(dv, isF32, target);
                return true;
            }
            return false;
        }
        if (target.isIntegral() || target.base == BaseTypeKind::Enum) {
            bool isUns = false;
            uint8_t bits = 32;
            integerMetrics(target, isUns, bits);
            if (src.kind == APValueKind::Int) {
                out = APValue::makeInt(src.intVal, isUns, bits, target);
                return true;
            }
            if (src.kind == APValueKind::Float) {
                if (!std::isfinite(src.floatVal)) {
                    return false;
                }
                const int64_t iv = isUns ? static_cast<int64_t>(static_cast<uint64_t>(src.floatVal))
                                         : static_cast<int64_t>(src.floatVal);
                out = APValue::makeInt(iv, isUns, bits, target);
                return true;
            }
            return false;
        }
        if (target.base == BaseTypeKind::Struct && src.kind == APValueKind::Struct) {
            out = src;
            return true;
        }
        if (target.base == BaseTypeKind::Auto || target.base == BaseTypeKind::TemplateParam) {
            out = src;
            return true;
        }
        return false;
    }

    /**
     * @brief Validate that a pointer plus signed offset remains within array bounds [0, size].
     * @param basePtr Pointer APValue to adjust.
     * @param delta Element offset delta to add.
     * @param outPtr Receives shifted Pointer APValue.
     * @return True when basePtr points to an array element and result stays within [0, size].
     * @satisfies REQ-CPP23-7.7-01
     */
    bool offsetPointer(const APValue& basePtr, int64_t delta, APValue& outPtr)
    {
        if (basePtr.kind != APValueKind::Pointer || basePtr.isFunctionPtr) {
            return false;
        }
        const uint64_t targetOid = rebindGlobalPointer(basePtr);
        if (targetOid == 0) {
            return delta == 0;
        }
        if (targetOid >= objects_.size() || !objects_[targetOid].isAlive) {
            return false;
        }
        if (basePtr.path.empty() || basePtr.path.back().kind != SubobjectStepKind::ArrayIndex) {
            return false;
        }
        const APValue* container = &objects_[targetOid].value;
        for (size_t i = 0; i + 1 < basePtr.path.size(); ++i) {
            const SubobjectStep& st = basePtr.path[i];
            if (st.kind == SubobjectStepKind::ArrayIndex) {
                if (container->kind != APValueKind::Array || st.index >= container->elements.size()) {
                    return false;
                }
                container = &container->elements[st.index];
            } else if (st.kind == SubobjectStepKind::Field) {
                if (container->kind != APValueKind::Struct) {
                    return false;
                }
                const auto fit = container->fields.find(st.fieldName);
                if (fit == container->fields.end()) {
                    return false;
                }
                container = &fit->second;
            }
        }
        if (container->kind != APValueKind::Array) {
            return false;
        }
        const int64_t curIdx = static_cast<int64_t>(basePtr.path.back().index);
        const int64_t arrSize = static_cast<int64_t>(container->elements.size());
        if ((delta > 0 && curIdx > std::numeric_limits<int64_t>::max() - delta)
            || (delta < 0 && curIdx < std::numeric_limits<int64_t>::min() - delta)) {
            return false;
        }
        const int64_t nextIdx = curIdx + delta;
        // [ISO/IEC 14882:2024 §7.6.6] Pointer arithmetic permits elements 0..N (one-past-the-end).
        if (nextIdx < 0 || nextIdx > arrSize) {
            return false;
        }
        outPtr = basePtr;
        outPtr.objectId = targetOid;
        outPtr.path.back().index = static_cast<uint64_t>(nextIdx);
        return true;
    }

    /**
     * @brief Check if base is an unambiguous public base class of derived.
     * @param derived Most-derived class qualified name.
     * @param base Target base class qualified name.
     * @return True when exactly one base subobject exists and every edge is public.
     * @satisfies REQ-CPP23-7.7-03
     */
    bool isUnambiguousPublicBase(const std::string& derived, const std::string& base) const
    {
        if (derived.empty() || base.empty()) {
            return false;
        }
        if (derived == base) {
            return true;
        }
        // [ISO/IEC 14882:2024 §7.6.1.7] Count inheritance paths while deduplicating virtual bases.
        uint32_t totalPaths = 0;
        bool allPublic = true;
        std::unordered_set<std::string> visitedVirtual;
        auto walk = [&](auto&& self, const std::string& curName, bool pathPublic, uint32_t depth) -> void {
            if (depth > 32u || totalPaths > 1u) {
                return;
            }
            const StructDecl* sd = findStruct(curName);
            if (sd == nullptr) {
                return;
            }
            for (const BaseClassSpec& bs : sd->bases) {
                const bool edgePublic = pathPublic && (bs.access == AccessSpecifier::Public);
                if (bs.isVirtual) {
                    if (!visitedVirtual.insert(bs.baseName).second) {
                        continue;
                    }
                }
                if (bs.baseName == base) {
                    ++totalPaths;
                    if (!edgePublic) {
                        allPublic = false;
                    }
                    continue;
                }
                self(self, bs.baseName, edgePublic, depth + 1u);
            }
        };
        walk(walk, derived, true, 0u);
        return totalPaths == 1u && allPublic;
    }

    /**
     * @brief Evaluate a struct field default member initializer with a value or single-argument constructor.
     * @param f Target struct field descriptor with non-null defaultInit.
     * @param frame Active evaluation frame.
     * @param outVal Receives initialized APValue for f.
     * @return True when default member initialization succeeds.
     * @satisfies REQ-CPP23-7.7-03
     */
    bool evalFieldDefaultInit(const StructField& f, EvalFrame& frame, APValue& outVal)
    {
        if (f.type.isReference || f.type.isRvalueRef) {
            ConstEvalLValue refLV;
            if (!evalLValue(f.defaultInit, frame, refLV)) {
                return false;
            }
            outVal = APValue::makePointer(refLV.objectId, refLV.path, f.type);
            stampGlobalPointer(outVal);
            return true;
        }
        if (const auto* il = dynamic_cast<const InitListExpr*>(f.defaultInit);
            il != nullptr && il->elements.empty()) {
            outVal = initDefaultValue(f.type, true);
            return applyDefaultMemberInits(f.type, outVal, frame);
        }
        if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
            APValue directVal;
            if (evalExpr(f.defaultInit, frame, directVal) && directVal.kind == APValueKind::Struct) {
                outVal = std::move(directVal);
                return true;
            }
            // [ISO/IEC 14882:2024 §11.4] Support copy-initialization of struct NSDMIs via converting constructors.
            if (const auto ovIt = sema_.overloads_.find(f.type.structName + "::__ctor");
                ovIt != sema_.overloads_.end()) {
                for (const Sema::FunctionSignature& sig : ovIt->second) {
                    if (sig.decl == nullptr || sig.decl->isDeleted || sig.decl->params.empty()) {
                        continue;
                    }
                    if (sig.decl->params.size() == 1 || sig.decl->params[1].defaultValue != nullptr) {
                        const uint64_t tmpId = allocateObject(
                            initDefaultValue(f.type, false), f.type, false, false, false, false, frame.depth);
                        ConstEvalLValue tmpLV { tmpId, { }, false };
                        const bool ok = evalCtor(sig.decl, tmpLV, { f.defaultInit }, frame, false);
                        if (ok) {
                            outVal = std::move(objects_[tmpId].value);
                        }
                        objects_[tmpId].isAlive = false;
                        if (ok) {
                            return true;
                        }
                    }
                }
            }
            return false;
        }
        return evalExpr(f.defaultInit, frame, outVal) && convertAPValue(outVal, f.type, outVal);
    }

    /**
     * @brief Evaluate default member initializers for aggregate structs and struct arrays.
     * @param rawTy Declared struct or array type.
     * @param val APValue receiving evaluated default member values.
     * @param frame Active evaluation frame.
     * @param startFieldIdx First field index to apply when earlier fields were explicitly initialized.
     * @param selfLVal Optional receiver object lvalue to bind this during default member evaluation.
     * @return True when default member initialization succeeds.
     * @satisfies REQ-CPP23-7.7-03
     */
    bool applyDefaultMemberInits(
        const Type& rawTy,
        APValue& val,
        EvalFrame& frame,
        size_t startFieldIdx = 0,
        const ConstEvalLValue* selfLVal = nullptr)
    {
        // [ISO/IEC 14882:2024 §9.4.2] Evaluate default member initializers for aggregate structs and struct arrays.
        if (val.kind == APValueKind::Array) {
            const Type elemTy = peelArrayElementType(sema_.resolveType(rawTy, sema_.activeNamespaces_));
            for (APValue& elem : val.elements) {
                if (!applyDefaultMemberInits(elemTy, elem, frame)) {
                    return false;
                }
            }
            return true;
        }
        if (val.kind == APValueKind::Struct) {
            const Type ty = sema_.resolveType(rawTy, sema_.activeNamespaces_);
            const StructDecl* sd = findStruct(ty.structName);
            if (sd == nullptr || sd->isUnion) {
                return true;
            }
            const auto savedThis = frame.thisLVal;
            const std::string savedStruct = frame.currentStructName;
            struct ScopedSelfRestore {
                std::optional<ConstEvalLValue>& tRef;
                std::optional<ConstEvalLValue> savedT;
                std::string& sRef;
                std::string savedS;
                ~ScopedSelfRestore()
                {
                    tRef = savedT;
                    sRef = savedS;
                }
            } selfGuard { frame.thisLVal, savedThis, frame.currentStructName, savedStruct };
            if (selfLVal != nullptr) {
                frame.thisLVal = *selfLVal;
                frame.currentStructName = ty.structName;
            }
            for (size_t fi = startFieldIdx; fi < sd->fields.size(); ++fi) {
                const StructField& f = sd->fields[fi];
                if (f.defaultInit != nullptr) {
                    APValue fv;
                    if (!evalFieldDefaultInit(f, frame, fv)) {
                        return false;
                    }
                    val.fields[f.name] = std::move(fv);
                } else if (f.type.arrayLength > 0
                    || (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference)) {
                    if (auto it = val.fields.find(f.name); it != val.fields.end()) {
                        if (!applyDefaultMemberInits(f.type, it->second, frame)) {
                            return false;
                        }
                    }
                }
            }
            return true;
        }
        return true;
    }

    /**
     * @brief Check if an aggregate or scalar value can initialize a struct using aggregate rules.
     * @param sd Target struct declaration.
     * @param structType Resolved struct type.
     * @param elems Initializer expression list.
     * @param frame Active evaluation frame.
     * @param outStruct Receives initialized Struct APValue.
     * @return True when aggregate initialization succeeds.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool applyAggregateInit(
        const StructDecl* sd,
        const Type& structType,
        const std::vector<Expr*>& elems,
        EvalFrame& frame,
        APValue& outStruct)
    {
        if (sd == nullptr) {
            return false;
        }
        outStruct = initDefaultValue(structType, true);
        if (sd->isUnion) {
            if (sd->fields.empty() && !elems.empty()) {
                return false;
            }
            if (!elems.empty()) {
                APValue fv;
                if (!evalExpr(elems[0], frame, fv) || !convertAPValue(fv, sd->fields[0].type, fv)) {
                    return false;
                }
                outStruct.activeUnionMember = sd->fields[0].name;
                outStruct.fields[sd->fields[0].name] = std::move(fv);
            }
            return true;
        }
        size_t elemIdx = 0;
        size_t fieldIdx = 0;
        for (; fieldIdx < sd->fields.size() && elemIdx < elems.size(); ++fieldIdx) {
            const StructField& field = sd->fields[fieldIdx];
            if (field.type.isArray() && !field.type.isPointer()) {
                APValue arr = initDefaultValue(field.type, true);
                const Type elemT = peelArrayElementType(field.type);
                if (const auto* subIl = dynamic_cast<const InitListExpr*>(elems[elemIdx])) {
                    for (size_t ai = 0; ai < subIl->elements.size() && ai < arr.elements.size(); ++ai) {
                        APValue ev;
                        if (!evalExpr(subIl->elements[ai], frame, ev) || !convertAPValue(ev, elemT, ev)) {
                            return false;
                        }
                        arr.elements[ai] = std::move(ev);
                    }
                    ++elemIdx;
                } else {
                    // [ISO/IEC 14882:2024 §9.4.2/14] Support aggregate brace elision for array subobjects.
                    for (size_t ai = 0; ai < arr.elements.size() && elemIdx < elems.size(); ++ai, ++elemIdx) {
                        APValue ev;
                        if (!evalExpr(elems[elemIdx], frame, ev) || !convertAPValue(ev, elemT, ev)) {
                            return false;
                        }
                        arr.elements[ai] = std::move(ev);
                    }
                }
                outStruct.fields[field.name] = std::move(arr);
                continue;
            }
            APValue fv;
            if (field.type.isReference || field.type.isRvalueRef) {
                ConstEvalLValue lv;
                if (!evalLValue(elems[elemIdx], frame, lv)) {
                    return false;
                }
                fv = APValue::makePointer(lv.objectId, lv.path, field.type);
                stampGlobalPointer(fv);
            } else {
                if (!evalExpr(elems[elemIdx], frame, fv) || !convertAPValue(fv, field.type, fv)) {
                    return false;
                }
            }
            outStruct.fields[field.name] = std::move(fv);
            ++elemIdx;
        }
        if (elemIdx < elems.size()) {
            return false;
        }
        return applyDefaultMemberInits(structType, outStruct, frame, fieldIdx);
    }

    /**
     * @brief Find the final virtual overrider starting from dynamicClass down to declared method base.
     * @param baseMethod Initial static method selected at call site.
     * @param dynamicClass Most-derived dynamic class name.
     * @return Most-derived overrider FunctionDecl pointer, or baseMethod if non-virtual.
     * @satisfies REQ-CPP23-7.7-01
     */
    FunctionDecl* resolveVirtualDispatch(FunctionDecl* baseMethod, const std::string& dynamicClass) const
    {
        if (baseMethod == nullptr || (!baseMethod->isVirtual && !baseMethod->isOverride)) {
            return baseMethod;
        }
        if (dynamicClass.empty() || dynamicClass == baseMethod->ownerStruct) {
            return baseMethod;
        }
        std::vector<const StructDecl*> queue;
        std::unordered_set<const StructDecl*> visited;
        if (const StructDecl* root = findStruct(dynamicClass); root != nullptr) {
            queue.push_back(root);
            visited.insert(root);
        }
        for (size_t qi = 0; qi < queue.size(); ++qi) {
            const StructDecl* cur = queue[qi];
            for (FunctionDecl* m : cur->methods) {
                if (m != nullptr && !m->isConstructor && !m->isDestructor
                    && m->name == baseMethod->name && m->params.size() == baseMethod->params.size()) {
                    bool match = true;
                    for (size_t pi = 0; pi < m->params.size(); ++pi) {
                        if (!(m->params[pi].richType == baseMethod->params[pi].richType)) {
                            match = false;
                            break;
                        }
                    }
                    if (match) {
                        return m;
                    }
                }
            }
            for (const BaseClassSpec& bs : cur->bases) {
                if (const StructDecl* bsd = findStruct(bs.baseName); bsd != nullptr && !visited.contains(bsd)) {
                    visited.insert(bsd);
                    queue.push_back(bsd);
                }
            }
        }
        return baseMethod;
    }

    /**
     * @brief Analyze a constexpr FunctionDecl body before execution.
     * @param fn Candidate function or constructor declaration.
     * @return True when function body analysis is already complete or succeeds on demand.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool ensureAnalyzed(FunctionDecl* fn)
    {
        if (fn == nullptr) {
            return false;
        }
        if (fn->body == nullptr || sema_.analyzedFunctions_.contains(fn) || fn->isDeclarationOnly) {
            return true;
        }
        const auto savedScopes = sema_.scopes_;
        const auto savedLocalConsts = sema_.localConstValues_;
        const auto savedBlockUsings = sema_.blockUsings_;
        const auto savedNamespaces = sema_.activeNamespaces_;
        const std::string savedStruct = sema_.activeStruct_;
        const std::string savedFunc = sema_.activeFunction_;
        FunctionDecl* savedFuncDecl = sema_.activeFuncDecl_;
        const int savedLoopDepth = sema_.loopDepth_;
        const int savedSwitchDepth = sema_.switchDepth_;
        const auto savedLabels = sema_.functionLabels_;
        const bool savedConstEval = sema_.inConstEvalContext_;
        Type* savedDeduced = sema_.activeDeducedReturn_;

        const bool okAnalyze = sema_.analyzeFunction(fn);

        sema_.scopes_ = savedScopes;
        sema_.localConstValues_ = savedLocalConsts;
        sema_.blockUsings_ = savedBlockUsings;
        sema_.activeNamespaces_ = savedNamespaces;
        sema_.activeStruct_ = savedStruct;
        sema_.activeFunction_ = savedFunc;
        sema_.activeFuncDecl_ = savedFuncDecl;
        sema_.loopDepth_ = savedLoopDepth;
        sema_.switchDepth_ = savedSwitchDepth;
        sema_.functionLabels_ = savedLabels;
        sema_.inConstEvalContext_ = savedConstEval;
        sema_.activeDeducedReturn_ = savedDeduced;
        return okAnalyze;
    }

    /**
     * @brief Check if an expression returns an unmaterialized prvalue.
     * @param expr Expression AST node.
     * @return True when expr produces a prvalue object.
     * @satisfies REQ-CPP23-7.7-01
     */
    static bool isPrvalueExpr(const Expr* expr)
    {
        if (expr == nullptr || expr->isLValue || expr->richType.isReference || expr->richType.isRvalueRef) {
            return false;
        }
        if (const auto* b = dynamic_cast<const BinaryExpr*>(expr)) {
            if (b->op == BinaryOp::Assign || b->op >= BinaryOp::CompoundAdd) {
                return false;
            }
            if (b->resolvedDecl != nullptr
                && (b->resolvedDecl->returnRichType.isReference || b->resolvedDecl->returnRichType.isRvalueRef)) {
                return false;
            }
        }
        if (const auto* c = dynamic_cast<const CallExpr*>(expr)) {
            if (c->resolvedDecl != nullptr
                && (c->resolvedDecl->returnRichType.isReference || c->resolvedDecl->returnRichType.isRvalueRef)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Materialize a read-only temporary object for an rvalue struct expression.
     * @param expr Rvalue struct or array expression.
     * @param frame Active evaluation frame owning temporary lifetime.
     * @param outLVal Receives temporary object lvalue.
     * @return True when expression evaluates cleanly.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool materializeTemp(Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal)
    {
        APValue val;
        if (!evalExpr(expr, frame, val)) {
            return false;
        }
        const Type resolvedT = sema_.resolveType(expr->richType, sema_.activeNamespaces_);
        const uint64_t oid = allocateObject(val, resolvedT, false, false, false, false, frame.depth);
        if (!frame.scopeStack.empty()) {
            frame.scopeStack.back().push_back(oid);
        }
        outLVal = ConstEvalLValue { oid, { }, false };
        return true;
    }

    /**
     * @brief Destroy all automatic objects in a lexical scope in reverse declaration order.
     * @param objectIds Ordered object IDs allocated in the closing scope.
     * @param frame Active evaluation frame.
     * @return True if all destructors evaluate cleanly without constant-eval violations.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool destroyScope(const std::vector<uint64_t>& objectIds, EvalFrame& frame)
    {
        for (auto it = objectIds.rbegin(); it != objectIds.rend(); ++it) {
            const uint64_t oid = *it;
            if (oid == 0 || oid >= objects_.size() || !objects_[oid].isAlive) {
                continue;
            }
            if (!destroyObject(oid, frame)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Destroy an alive object recursively (structs and fixed arrays) and mark it dead.
     * @param oid Target object ID.
     * @param frame Active evaluation frame.
     * @return True when destruction succeeds cleanly.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool destroyObject(uint64_t oid, EvalFrame& frame)
    {
        if (oid == 0 || oid >= objects_.size()) {
            return false;
        }
        if (!objects_[oid].isAlive) {
            return true;
        }
        if (objects_[oid].value.kind == APValueKind::Array) {
            const size_t n = objects_[oid].value.elements.size();
            for (size_t i = n; i > 0; --i) {
                ConstEvalLValue elemLV { oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, i - 1, "" } }, false };
                if (!destroySubobject(elemLV, frame)) {
                    return false;
                }
            }
            objects_[oid].isAlive = false;
            return true;
        }
        if (objects_[oid].value.kind == APValueKind::Struct) {
            ConstEvalLValue rootLV { oid, { }, false };
            const bool ok = destroySubobject(rootLV, frame);
            objects_[oid].isAlive = false;
            return ok;
        }
        objects_[oid].isAlive = false;
        return true;
    }

    /**
     * @brief Run destructor for a single subobject path when it holds a Struct with a destructor.
     * @param targetLVal Subobject designator.
     * @param frame Active evaluation frame.
     * @return True if no user non-constexpr destructor fails.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool destroySubobject(const ConstEvalLValue& targetLVal, EvalFrame& frame)
    {
        APValue* subPtr = nullptr;
        if (!resolvePath(targetLVal, false, subPtr)) {
            if (targetLVal.objectId < objects_.size() && objects_[targetLVal.objectId].isAlive) {
                // Allow destroying uninitialized POD or empty union slots cleanly.
                return true;
            }
            return true;
        }
        if (subPtr->kind == APValueKind::Array) {
            const size_t n = subPtr->elements.size();
            for (size_t i = n; i > 0; --i) {
                ConstEvalLValue child = targetLVal;
                child.path.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, i - 1, "" });
                if (!destroySubobject(child, frame)) {
                    return false;
                }
            }
            return true;
        }
        if (subPtr->kind != APValueKind::Struct) {
            return true;
        }
        const StructDecl* sd = findStruct(subPtr->dynamicStructName);
        if (sd == nullptr) {
            sd = findStruct(subPtr->valueType.structName);
        }
        if (sd == nullptr) {
            return true;
        }
        if (sd->destructor != nullptr) {
            FunctionDecl* dtor = sd->destructor;
            if (dtor->isDeleted) {
                return false;
            }
            if (dtor->body != nullptr) {
                if (!dtor->isConstexpr && !dtor->isConsteval) {
                    return false;
                }
                APValue dummyRet;
                if (!evalCall(dtor, &targetLVal, { }, frame, dummyRet, nullptr)) {
                    return false;
                }
            } else if (sd->hasUserDeclaredDtor && !dtor->isDefaulted && !dtor->isConstexpr) {
                return false;
            }
        }
        // Destroy non-union member subobjects in reverse field order.
        if (!sd->isUnion) {
            for (auto fit = sd->fields.rbegin(); fit != sd->fields.rend(); ++fit) {
                ConstEvalLValue fldLV = targetLVal;
                fldLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, fit->name });
                if (!destroySubobject(fldLV, frame)) {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     * @brief Check that all transient constexpr heap allocations were freed and no dangling pointers escape.
     * @param result Final constant expression result.
     * @return True when zero heap leaks and zero non-global pointers exist.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool verifyNoLeaks(const APValue& result) const
    {
        for (size_t i = 1; i < objects_.size(); ++i) {
            if (objects_[i].isHeapAllocated && objects_[i].isAlive) {
                return false;
            }
        }
        return containsOnlyGlobalPointers(result, objects_);
    }

    /**
     * @brief Evaluate an lvalue expression into an object identifier and subobject path.
     * @param expr Expression AST node expected to produce an lvalue.
     * @param frame Active evaluation frame.
     * @param outLVal Receives resolved ConstEvalLValue.
     * @return True when expr addresses a live storage location.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalLValue(Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal)
    {
        if (expr == nullptr || !tick()) {
            return false;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (const auto rit = frame.refBindings.find(ref->name); rit != frame.refBindings.end()) {
                outLVal = rit->second;
                return true;
            }
            if (const auto lit = frame.localObjects.find(ref->name); lit != frame.localObjects.end()) {
                outLVal = ConstEvalLValue { lit->second, { }, false };
                return true;
            }
            if (frame.thisLVal.has_value()) {
                APValue* thisObj = nullptr;
                if (resolvePath(*frame.thisLVal, false, thisObj) && thisObj->kind == APValueKind::Struct
                    && thisObj->fields.contains(ref->name)) {
                    outLVal = *frame.thisLVal;
                    outLVal.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, ref->name });
                    return true;
                }
            }
            for (auto lcit = sema_.localConstValues_.rbegin(); lcit != sema_.localConstValues_.rend(); ++lcit) {
                const auto found = lcit->find(ref->name);
                if (found != lcit->end()) {
                    const uint64_t oid = materializeGlobalValue(
                        "__local_" + std::to_string(lcit - sema_.localConstValues_.rbegin()) + "_" + ref->name,
                        found->second,
                        ref->richType);
                    outLVal = ConstEvalLValue { oid, { }, true };
                    return true;
                }
            }
            if (const auto cit = sema_.constValues_.find(ref->name); cit != sema_.constValues_.end()) {
                if (cit->second.kind == APValueKind::Pointer && !cit->second.isFunctionPtr
                    && (cit->second.valueType.isReference || cit->second.valueType.isRvalueRef)) {
                    const uint64_t targetOid = rebindGlobalPointer(cit->second);
                    if (targetOid != 0) {
                        outLVal = ConstEvalLValue { targetOid, cit->second.path, cit->second.valueType.isPointeeConst };
                        return true;
                    }
                }
                const uint64_t oid = materializeGlobalValue(ref->name, cit->second, ref->richType);
                outLVal = ConstEvalLValue { oid, { }, true };
                return true;
            }
            // [ISO/IEC 14882:2024 §7.7] Allow binding references and taking addresses of static-duration globals.
            if (const auto git = sema_.globals_.find(ref->name); git != sema_.globals_.end()) {
                const uint64_t oid = materializeGlobalValue(ref->name, initDefaultValue(git->second, false), git->second);
                outLVal = ConstEvalLValue { oid, { }, true };
                return true;
            }
            return false;
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            if (!qref->resolvedQualifiedName.empty()) {
                if (const auto cit = sema_.constValues_.find(qref->resolvedQualifiedName);
                    cit != sema_.constValues_.end()) {
                    if (cit->second.kind == APValueKind::Pointer && !cit->second.isFunctionPtr
                        && (cit->second.valueType.isReference || cit->second.valueType.isRvalueRef)) {
                        const uint64_t targetOid = rebindGlobalPointer(cit->second);
                        if (targetOid != 0) {
                            outLVal = ConstEvalLValue { targetOid, cit->second.path, cit->second.valueType.isPointeeConst };
                            return true;
                        }
                    }
                    const uint64_t oid = materializeGlobalValue(qref->resolvedQualifiedName, cit->second, qref->richType);
                    outLVal = ConstEvalLValue { oid, { }, true };
                    return true;
                }
            }
            return false;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            if (un->op == UnaryOp::Deref) {
                APValue ptrVal;
                if (!evalExpr(un->operand, frame, ptrVal)) {
                    return false;
                }
                if (ptrVal.kind != APValueKind::Pointer || ptrVal.isFunctionPtr || ptrVal.objectId == 0) {
                    return false;
                }
                const uint64_t targetOid = rebindGlobalPointer(ptrVal);
                outLVal = ConstEvalLValue { targetOid, ptrVal.path, un->operand->richType.isPointeeConst };
                APValue* dummy = nullptr;
                // [ISO/IEC 14882:2024 §7.7] Permit lvalue formation for uninitialized mutable targets (e.g. *new int = 1).
                return resolvePath(outLVal, false, dummy) || resolvePath(outLVal, true, dummy);
            }
            return false;
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            ConstEvalLValue baseLV;
            if (mem->isArrow) {
                APValue ptrVal;
                if (mem->resolvedDecl != nullptr) {
                    ConstEvalLValue proxyLV;
                    if (!evalLValue(mem->base, frame, proxyLV) && !materializeTemp(mem->base, frame, proxyLV)) {
                        return false;
                    }
                    if (!evalCall(mem->resolvedDecl, &proxyLV, { }, frame, ptrVal, nullptr)) {
                        return false;
                    }
                } else if (!evalExpr(mem->base, frame, ptrVal)) {
                    return false;
                }
                if (ptrVal.kind != APValueKind::Pointer || ptrVal.isFunctionPtr || ptrVal.objectId == 0) {
                    return false;
                }
                const uint64_t targetOid = rebindGlobalPointer(ptrVal);
                baseLV = ConstEvalLValue { targetOid, ptrVal.path, mem->base->richType.isPointeeConst };
            } else {
                if (!evalLValue(mem->base, frame, baseLV) && !materializeTemp(mem->base, frame, baseLV)) {
                    return false;
                }
            }
            std::string fieldLeaf = mem->memberName;
            if (const size_t qSep = fieldLeaf.rfind("::"); qSep != std::string::npos) {
                fieldLeaf = fieldLeaf.substr(qSep + 2);
            }
            baseLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, std::move(fieldLeaf) });
            APValue* fieldVal = nullptr;
            if (resolvePath(baseLV, false, fieldVal) && fieldVal != nullptr
                && fieldVal->kind == APValueKind::Pointer && !fieldVal->isFunctionPtr
                && (fieldVal->valueType.isReference || fieldVal->valueType.isRvalueRef)) {
                const APValue refCopy = *fieldVal;
                const uint64_t targetOid = rebindGlobalPointer(refCopy);
                if (targetOid != 0) {
                    outLVal = ConstEvalLValue { targetOid, refCopy.path, refCopy.valueType.isPointeeConst };
                    return true;
                }
            }
            outLVal = std::move(baseLV);
            return true;
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            if (sub->resolvedDecl != nullptr) {
                ConstEvalLValue thisLV;
                if (!evalLValue(sub->base, frame, thisLV) && !materializeTemp(sub->base, frame, thisLV)) {
                    return false;
                }
                std::vector<Expr*> callArgs = sub->indices.empty() && sub->index != nullptr
                    ? std::vector<Expr*> { sub->index }
                    : sub->indices;
                APValue dummyRet;
                ConstEvalLValue retLV;
                if (!evalCall(sub->resolvedDecl, &thisLV, callArgs, frame, dummyRet, &retLV)) {
                    return false;
                }
                if (retLV.objectId == 0) {
                    return false;
                }
                outLVal = std::move(retLV);
                return true;
            }
            APValue basePtr;
            if (!evalExpr(sub->base, frame, basePtr)) {
                return false;
            }
            Expr* idxExpr = sub->index != nullptr ? sub->index : (!sub->indices.empty() ? sub->indices[0] : nullptr);
            APValue idxVal;
            if (!evalExpr(idxExpr, frame, idxVal) || idxVal.kind != APValueKind::Int) {
                return false;
            }
            APValue elemPtr;
            if (!offsetPointer(basePtr, idxVal.intVal, elemPtr) || elemPtr.objectId == 0) {
                return false;
            }
            ConstEvalLValue cand { elemPtr.objectId, elemPtr.path, basePtr.valueType.isPointeeConst };
            APValue* check = nullptr;
            // Allow taking lvalue to an uninitialized mutable array element (including struct member arrays).
            if (!resolvePath(cand, false, check) && !resolvePath(cand, true, check)) {
                return false;
            }
            outLVal = std::move(cand);
            return true;
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            if (bin->op == BinaryOp::DotStar || bin->op == BinaryOp::ArrowStar) {
                ConstEvalLValue baseLV;
                if (bin->op == BinaryOp::ArrowStar) {
                    APValue ptrVal;
                    if (!evalExpr(bin->lhs, frame, ptrVal) || ptrVal.kind != APValueKind::Pointer || ptrVal.objectId == 0) {
                        return false;
                    }
                    const uint64_t targetOid = rebindGlobalPointer(ptrVal);
                    baseLV = ConstEvalLValue { targetOid, ptrVal.path, bin->lhs->richType.isPointeeConst };
                } else if (!evalLValue(bin->lhs, frame, baseLV) && !materializeTemp(bin->lhs, frame, baseLV)) {
                    return false;
                }
                APValue mpVal;
                if (!evalExpr(bin->rhs, frame, mpVal) || mpVal.kind != APValueKind::MemberPointer
                    || mpVal.memberName.empty()) {
                    return false;
                }
                baseLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, mpVal.memberName });
                outLVal = std::move(baseLV);
                return true;
            }
            if (bin->op == BinaryOp::Assign || bin->op >= BinaryOp::CompoundAdd) {
                APValue val;
                if (!evalExpr(expr, frame, val)) {
                    return false;
                }
                return evalLValue(bin->lhs, frame, outLVal);
            }
        }
        if (auto* call = dynamic_cast<CallExpr*>(expr)) {
            if (call->richType.isReference || call->richType.isRvalueRef) {
                APValue dummyRet;
                ConstEvalLValue retLV;
                if (!evalCallExprNode(call, frame, dummyRet, &retLV) || retLV.objectId == 0) {
                    return false;
                }
                outLVal = std::move(retLV);
                return true;
            }
        }
        if (const auto* ti = dynamic_cast<const TypeidExpr*>(expr)) {
            std::string typeKey;
            if (ti->isType) {
                const Type resolved = sema_.resolveType(ti->queryType, sema_.activeNamespaces_);
                typeKey = canonicalTypeIdKey(resolved);
            } else {
                const Type staticT = sema_.resolveType(ti->queryExpr->richType, sema_.activeNamespaces_);
                typeKey = canonicalTypeIdKey(staticT);
                // [ISO/IEC 14882:2024 §7.6.1.8] Only polymorphic glvalues are evaluated by typeid.
                if (staticT.base == BaseTypeKind::Struct && !staticT.isPointer()) {
                    const StructDecl* sd = findStruct(staticT.structName);
                    if (sd != nullptr && sd->isPolymorphic) {
                        ConstEvalLValue glv;
                        if (evalLValue(ti->queryExpr, frame, glv)) {
                            APValue objV;
                            if (readLValue(glv, objV) && !objV.dynamicStructName.empty()) {
                                Type dynT = staticT;
                                dynT.structName = objV.dynamicStructName;
                                typeKey = canonicalTypeIdKey(dynT);
                            }
                        }
                    }
                }
            }
            Type tiObjT;
            tiObjT.base = BaseTypeKind::Struct;
            tiObjT.structName = "std::type_info";
            const uint64_t oid = materializeGlobalValue(
                "__typeid::" + typeKey,
                APValue::makeStruct("std::type_info", false, tiObjT),
                tiObjT);
            outLVal = ConstEvalLValue { oid, { }, true };
            return true;
        }
        if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(expr)) {
            const Type targetT = sema_.resolveType(dc->targetType, sema_.activeNamespaces_);
            if (targetT.isReference || targetT.isRvalueRef) {
                ConstEvalLValue srcLV;
                if (!evalLValue(dc->expr, frame, srcLV)) {
                    return false;
                }
                APValue srcObj;
                if (!readLValue(srcLV, srcObj)) {
                    return false;
                }
                const std::string& dynName = !srcObj.dynamicStructName.empty()
                    ? srcObj.dynamicStructName
                    : srcObj.valueType.structName;
                const std::string srcStaticName = sema_.resolveType(dc->expr->richType, sema_.activeNamespaces_).structName;
                if (!isUnambiguousPublicBase(dynName, targetT.structName)
                    || (!srcStaticName.empty() && srcStaticName != dynName
                        && !isUnambiguousPublicBase(dynName, srcStaticName))) {
                    return false;
                }
                outLVal = srcLV;
                return true;
            }
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            if (cast->kind == CastKind::Reinterpret) {
                // [ISO/IEC 14882:2024 §7.7/5] reinterpret_cast is not permitted in constant evaluation.
                return false;
            }
            const Type targetT = sema_.resolveType(cast->targetType, sema_.activeNamespaces_);
            if (targetT.isReference || targetT.isRvalueRef) {
                if (!evalLValue(cast->expr, frame, outLVal) && !materializeTemp(cast->expr, frame, outLVal)) {
                    return false;
                }
                if (cast->kind == CastKind::Const) {
                    outLVal.isConstAccess = targetT.isConst;
                } else {
                    outLVal.isConstAccess = outLVal.isConstAccess || targetT.isConst;
                }
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Evaluate an expression AST node into an APValue.
     * @param expr Expression AST node.
     * @param frame Active evaluation frame.
     * @param outValue Receives evaluated APValue.
     * @return True on valid constant expression evaluation.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalExpr(Expr* expr, EvalFrame& frame, APValue& outValue)
    {
        if (expr == nullptr || !tick()) {
            return false;
        }
        if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
            Type ty = il->richType;
            if (ty.base != BaseTypeKind::Bool && !ty.isIntegral()) {
                ty = il->is64Bit ? Type::fromTypeKind(TypeKind::Int64) : Type::fromTypeKind(TypeKind::Int32);
                if (il->isUnsigned) {
                    ty.base = il->is64Bit ? BaseTypeKind::UInt64 : BaseTypeKind::UInt32;
                }
            }
            bool isUns = false;
            uint8_t bits = 32;
            integerMetrics(ty, isUns, bits);
            outValue = APValue::makeInt(il->value, isUns, bits, ty);
            return true;
        }
        if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(expr)) {
            Type ty = fl->richType;
            if (!ty.isFloatingPoint()) {
                ty = Type::fromTypeKind(fl->isFloat32 ? TypeKind::Float32 : TypeKind::Float64);
            }
            outValue = APValue::makeFloat(fl->value, fl->isFloat32, ty);
            return true;
        }
        if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(expr)) {
            outValue = APValue::makeBool(bl->value);
            return true;
        }
        if (dynamic_cast<const NullLiteralExpr*>(expr) != nullptr) {
            Type nt;
            nt.base = BaseTypeKind::NullPtr;
            outValue = APValue::makeNullPtr(nt);
            return true;
        }
        if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(expr)) {
            uint64_t oid = 0;
            if (const auto sit = stringLiteralIds_.find(sl->value); sit != stringLiteralIds_.end()) {
                oid = sit->second;
            } else {
                Type charT;
                charT.base = BaseTypeKind::Int8;
                charT.isConst = true;
                Type arrT = charT;
                arrT.arrayLength = sl->value.size() + 1;
                std::vector<APValue> chars;
                chars.reserve(arrT.arrayLength);
                for (unsigned char ch : sl->value) {
                    chars.push_back(APValue::makeInt(static_cast<int8_t>(ch), false, 8, charT));
                }
                chars.push_back(APValue::makeInt(0, false, 8, charT));
                oid = allocateObject(APValue::makeArray(std::move(chars), arrT), arrT, false, false, true, true, 0);
                stringLiteralIds_[sl->value] = oid;
            }
            Type ptrT;
            ptrT.base = BaseTypeKind::Int8;
            ptrT.pointerDepth = 1;
            ptrT.isPointeeConst = true;
            outValue = APValue::makePointer(oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ptrT);
            return true;
        }
        if (dynamic_cast<const ThisExpr*>(expr) != nullptr) {
            if (!frame.thisLVal.has_value()) {
                return false;
            }
            Type ptrT = expr->richType;
            if (!ptrT.isPointer()) {
                ptrT.base = BaseTypeKind::Struct;
                ptrT.structName = frame.currentStructName;
                ptrT.pointerDepth = 1;
            }
            outValue = APValue::makePointer(frame.thisLVal->objectId, frame.thisLVal->path, ptrT);
            return true;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (const auto rit = frame.refBindings.find(ref->name); rit != frame.refBindings.end()) {
                return readLValue(rit->second, outValue);
            }
            if (const auto lit = frame.localObjects.find(ref->name); lit != frame.localObjects.end()) {
                const uint64_t oid = lit->second;
                if (oid == 0 || oid >= objects_.size() || !objects_[oid].isAlive) {
                    return false;
                }
                if (objects_[oid].value.kind == APValueKind::Array) {
                    Type ptrT = ref->richType;
                    ptrT.arrayLength = 0;
                    ptrT.pointerDepth = 1;
                    outValue = APValue::makePointer(oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ptrT);
                    return true;
                }
                return readLValue(ConstEvalLValue { oid, { }, false }, outValue);
            }
            if (frame.thisLVal.has_value()) {
                APValue* thisObj = nullptr;
                if (resolvePath(*frame.thisLVal, false, thisObj) && thisObj->kind == APValueKind::Struct) {
                    ConstEvalLValue fldLV = *frame.thisLVal;
                    fldLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, ref->name });
                    if (readLValue(fldLV, outValue)) {
                        if (outValue.kind == APValueKind::Array) {
                            Type ptrT = outValue.valueType;
                            ptrT.arrayLength = 0;
                            ptrT.pointerDepth = 1;
                            outValue = APValue::makePointer(
                                fldLV.objectId,
                                [&] {
                                    auto p = fldLV.path;
                                    p.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
                                    return p;
                                }(),
                                ptrT);
                        }
                        return true;
                    }
                }
            }
            for (auto lcit = sema_.localConstValues_.rbegin(); lcit != sema_.localConstValues_.rend(); ++lcit) {
                if (const auto fit = lcit->find(ref->name); fit != lcit->end()) {
                    if (fit->second.kind == APValueKind::Pointer && !fit->second.isFunctionPtr
                        && (fit->second.valueType.isReference || fit->second.valueType.isRvalueRef)) {
                        const uint64_t targetOid = rebindGlobalPointer(fit->second);
                        if (targetOid == 0) {
                            return false;
                        }
                        return readLValue(ConstEvalLValue { targetOid, fit->second.path, fit->second.valueType.isPointeeConst }, outValue);
                    }
                    outValue = fit->second;
                    return outValue.kind != APValueKind::Uninitialized;
                }
            }
            if (const auto cit = sema_.constValues_.find(ref->name); cit != sema_.constValues_.end()) {
                if (cit->second.kind == APValueKind::Pointer && !cit->second.isFunctionPtr
                    && (cit->second.valueType.isReference || cit->second.valueType.isRvalueRef)) {
                    const uint64_t targetOid = rebindGlobalPointer(cit->second);
                    if (targetOid == 0) {
                        return false;
                    }
                    return readLValue(ConstEvalLValue { targetOid, cit->second.path, cit->second.valueType.isPointeeConst }, outValue);
                }
                if (cit->second.kind == APValueKind::Array) {
                    const uint64_t oid = materializeGlobalValue(ref->name, cit->second, ref->richType);
                    Type ptrT = peelArrayElementType(ref->richType);
                    ptrT.pointerDepth = static_cast<uint8_t>(ptrT.pointerDepth + 1u);
                    outValue = APValue::makePointer(oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ptrT);
                    stampGlobalPointer(outValue);
                    return true;
                }
                outValue = cit->second;
                return outValue.kind != APValueKind::Uninitialized;
            }
            int64_t iv = 0;
            if (sema_.lookupConstant(ref->name, iv)) {
                Type ty = ref->richType;
                if (!ty.isIntegral() && ty.base != BaseTypeKind::Bool && ty.base != BaseTypeKind::Enum) {
                    ty = Type::fromTypeKind(TypeKind::Int64);
                }
                bool isUns = false;
                uint8_t bits = 64;
                integerMetrics(ty, isUns, bits);
                outValue = APValue::makeInt(iv, isUns, bits, ty);
                return true;
            }
            if (const auto fit = sema_.functions_.find(ref->name); fit != sema_.functions_.end() && fit->second.decl != nullptr) {
                outValue = APValue::makeFuncPtr(fit->second.decl, ref->richType);
                return true;
            }
            return false;
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            if (qref->resolvedQualifiedName.empty()
                && (!qref->scopeTemplateArgs.empty() || qref->hasTemplateArgs || !qref->templateArgs.empty())) {
                sema_.analyzeExpr(const_cast<QualifiedRefExpr*>(qref));
            }
            if (qref->isConceptId) {
                outValue = APValue::makeBool(qref->conceptValue);
                return true;
            }
            if (!qref->resolvedQualifiedName.empty()) {
                if (const auto cit = sema_.constValues_.find(qref->resolvedQualifiedName);
                    cit != sema_.constValues_.end()) {
                    if (cit->second.kind == APValueKind::Pointer && !cit->second.isFunctionPtr
                        && (cit->second.valueType.isReference || cit->second.valueType.isRvalueRef)) {
                        const uint64_t targetOid = rebindGlobalPointer(cit->second);
                        if (targetOid == 0) {
                            return false;
                        }
                        return readLValue(ConstEvalLValue { targetOid, cit->second.path, cit->second.valueType.isPointeeConst }, outValue);
                    }
                    outValue = cit->second;
                    return true;
                }
                int64_t cval = 0;
                if (sema_.lookupConstant(qref->resolvedQualifiedName, cval)) {
                    Type ty = qref->richType;
                    if (!ty.isIntegral() && ty.base != BaseTypeKind::Bool && ty.base != BaseTypeKind::Enum) {
                        ty = Type::fromTypeKind(TypeKind::Int64);
                    }
                    bool isUns = false;
                    uint8_t bits = 64;
                    integerMetrics(ty, isUns, bits);
                    outValue = APValue::makeInt(cval, isUns, bits, ty);
                    return true;
                }
                if (const auto fit = sema_.functions_.find(qref->resolvedQualifiedName);
                    fit != sema_.functions_.end() && fit->second.decl != nullptr) {
                    outValue = APValue::makeFuncPtr(fit->second.decl, qref->richType);
                    return true;
                }
            }
            std::string full;
            for (size_t i = 0; i < qref->scopes.size(); ++i) {
                if (i > 0) {
                    full.append("::");
                }
                full.append(qref->scopes[i]);
            }
            if (!full.empty()) {
                full.append("::");
            }
            full.append(qref->name);
            if (const auto cit = sema_.constValues_.find(full); cit != sema_.constValues_.end()) {
                outValue = cit->second;
                return true;
            }
            int64_t iv = 0;
            if (sema_.lookupConstant(full, iv)) {
                Type ty = qref->richType;
                if (!ty.isIntegral() && ty.base != BaseTypeKind::Bool && ty.base != BaseTypeKind::Enum) {
                    ty = Type::fromTypeKind(TypeKind::Int64);
                }
                bool isUns = false;
                uint8_t bits = 64;
                integerMetrics(ty, isUns, bits);
                outValue = APValue::makeInt(iv, isUns, bits, ty);
                return true;
            }
            if (const auto fit = sema_.functions_.find(full); fit != sema_.functions_.end() && fit->second.decl != nullptr) {
                outValue = APValue::makeFuncPtr(fit->second.decl, qref->richType);
                return true;
            }
            return false;
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
            uint64_t bytes = 0;
            if (sz->isPackSize || sz->computedSize > 0) {
                bytes = sz->computedSize;
            } else {
                const Type resolved = sz->isType
                    ? sema_.resolveType(sz->queryType, sema_.activeNamespaces_)
                    : sema_.resolveType(sz->queryExpr->richType, sema_.activeNamespaces_);
                bytes = sema_.typeSizeAndAlign(resolved).first;
            }
            Type u64T = Type::fromTypeKind(TypeKind::Int64);
            u64T.base = BaseTypeKind::UInt64;
            outValue = APValue::makeInt(static_cast<int64_t>(bytes), true, 64, u64T);
            return true;
        }
        if (const auto* nx = dynamic_cast<const NoexceptExpr*>(expr)) {
            outValue = APValue::makeBool(nx->evaluatedValue);
            return true;
        }
        if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
            uint64_t alignB = al->computedAlign > 0
                ? al->computedAlign
                : sema_.typeSizeAndAlign(sema_.resolveType(al->queryType, sema_.activeNamespaces_)).second;
            Type u64T = Type::fromTypeKind(TypeKind::Int64);
            u64T.base = BaseTypeKind::UInt64;
            outValue = APValue::makeInt(static_cast<int64_t>(alignB), true, 64, u64T);
            return true;
        }
        if (const auto* tt = dynamic_cast<const TypeTraitExpr*>(expr)) {
            const Type lhs = sema_.resolveType(tt->lhsType, sema_.activeNamespaces_);
            const Type rhs = tt->hasRhsType ? sema_.resolveType(tt->rhsType, sema_.activeNamespaces_) : Type { };
            std::vector<Type> resolvedExtra;
            resolvedExtra.reserve(tt->extraArgs.size());
            for (const Type& extra : tt->extraArgs) {
                resolvedExtra.push_back(sema_.resolveType(extra, sema_.activeNamespaces_));
            }
            const bool val = sema_.evaluateTypeTrait(tt->kind, lhs, rhs, resolvedExtra);
            outValue = APValue::makeBool(val);
            return true;
        }
        if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
            const Type resolved = sema_.resolveType(off->targetType, sema_.activeNamespaces_);
            if (resolved.base != BaseTypeKind::Struct || resolved.isPointer()) {
                return false;
            }
            const StructDecl* curSd = findStruct(resolved.structName);
            if (curSd == nullptr || off->memberPath.empty()) {
                return false;
            }
            uint64_t totalOff = 0;
            for (size_t i = 0; i < off->memberPath.size(); ++i) {
                StructField fld;
                bool ambig = false;
                if (!sema_.resolveFieldLookup(curSd, off->memberPath[i], fld, ambig) || ambig) {
                    return false;
                }
                if (fld.isBitfield && fld.bitOffset != 0) {
                    return false;
                }
                totalOff += fld.offsetBytes;
                if (i + 1 < off->memberPath.size()) {
                    if (fld.type.base != BaseTypeKind::Struct || fld.type.isPointer()) {
                        return false;
                    }
                    curSd = findStruct(fld.type.structName);
                    if (curSd == nullptr) {
                        return false;
                    }
                }
            }
            Type u64T = Type::fromTypeKind(TypeKind::Int64);
            u64T.base = BaseTypeKind::UInt64;
            outValue = APValue::makeInt(static_cast<int64_t>(totalOff), true, 64, u64T);
            return true;
        }
        if (const auto* rq = dynamic_cast<const RequiresExpr*>(expr)) {
            outValue = APValue::makeBool(rq->cachedResult);
            return true;
        }
        if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
            return evalExpr(ad->operand, frame, outValue);
        }
        if (const auto* ti = dynamic_cast<const TypeidExpr*>(expr)) {
            ConstEvalLValue tiLV;
            if (!evalLValue(expr, frame, tiLV)) {
                return false;
            }
            outValue = APValue::makePointer(tiLV.objectId, tiLV.path, ti->richType);
            stampGlobalPointer(outValue);
            return true;
        }
        if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(expr)) {
            const Type targetT = sema_.resolveType(dc->targetType, sema_.activeNamespaces_);
            if (targetT.isReference || targetT.isRvalueRef) {
                ConstEvalLValue resLV;
                return evalLValue(expr, frame, resLV) && readLValue(resLV, outValue);
            }
            APValue srcPtr;
            if (!evalExpr(dc->expr, frame, srcPtr) || srcPtr.kind != APValueKind::Pointer) {
                return false;
            }
            const uint64_t targetOid = rebindGlobalPointer(srcPtr);
            if (targetOid == 0) {
                outValue = APValue::makeNullPtr(targetT);
                return true;
            }
            if (targetOid >= objects_.size() || !objects_[targetOid].isAlive) {
                return false;
            }
            if (targetT.base == BaseTypeKind::Void) {
                outValue = APValue::makePointer(targetOid, srcPtr.path, targetT);
                stampGlobalPointer(outValue);
                return true;
            }
            // [ISO/IEC 14882:2024 §7.6.1.7] Resolve dynamic_cast against the most-derived dynamic object type.
            const std::string& dynName = !objects_[targetOid].value.dynamicStructName.empty()
                ? objects_[targetOid].value.dynamicStructName
                : objects_[targetOid].value.valueType.structName;
            const std::string srcStaticName = sema_.resolveType(dc->expr->richType, sema_.activeNamespaces_).structName;
            if (isUnambiguousPublicBase(dynName, targetT.structName)
                && (srcStaticName.empty() || srcStaticName == dynName
                    || isUnambiguousPublicBase(dynName, srcStaticName))) {
                outValue = APValue::makePointer(targetOid, srcPtr.path, targetT);
                stampGlobalPointer(outValue);
                return true;
            }
            outValue = APValue::makeNullPtr(targetT);
            return true;
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            if (cast->kind == CastKind::Reinterpret) {
                // [ISO/IEC 14882:2024 §7.7/5] reinterpret_cast is not permitted in constant evaluation.
                return false;
            }
            APValue inner;
            if (!evalExpr(cast->expr, frame, inner)) {
                return false;
            }
            Type targetT = sema_.resolveType(cast->targetType, sema_.activeNamespaces_);
            targetT.isReference = false;
            targetT.isRvalueRef = false;
            if (cast->kind == CastKind::BitCast) {
                // [ISO/IEC 14882:2024 §22.15.3] Reinterpret scalar object representation bits.
                uint64_t rawBits = 0;
                if (inner.kind == APValueKind::Float) {
                    if (cast->expr->richType.base == BaseTypeKind::Float32) {
                        const float f = static_cast<float>(inner.floatVal);
                        uint32_t u = 0;
                        std::memcpy(&u, &f, sizeof(u));
                        rawBits = u;
                    } else {
                        const double d = inner.floatVal;
                        std::memcpy(&rawBits, &d, sizeof(rawBits));
                    }
                } else if (inner.kind == APValueKind::Int) {
                    rawBits = static_cast<uint64_t>(inner.intVal);
                } else {
                    return false;
                }
                if (targetT.base == BaseTypeKind::Float32 && !targetT.isPointer()) {
                    const uint32_t u = static_cast<uint32_t>(rawBits);
                    float f = 0.0f;
                    std::memcpy(&f, &u, sizeof(f));
                    outValue = APValue::makeFloat(static_cast<double>(f), true, targetT);
                    return true;
                }
                if (targetT.base == BaseTypeKind::Float64 && !targetT.isPointer()) {
                    double d = 0.0;
                    std::memcpy(&d, &rawBits, sizeof(d));
                    outValue = APValue::makeFloat(d, false, targetT);
                    return true;
                }
                const uint8_t bits = static_cast<uint8_t>(targetT.scalarSizeBytes() * 8u);
                if (targetT.isUnsigned()) {
                    const uint64_t mask = (targetT.scalarSizeBytes() == 4) ? 0xFFFFFFFFULL
                        : (targetT.scalarSizeBytes() == 2)                 ? 0xFFFFULL
                        : (targetT.scalarSizeBytes() == 1)                 ? 0xFFULL
                                                                           : ~0ULL;
                    outValue = APValue::makeInt(static_cast<int64_t>(rawBits & mask), true, bits, targetT);
                    return true;
                }
                if (targetT.isIntegral()) {
                    outValue = APValue::makeInt(static_cast<int64_t>(rawBits), false, bits, targetT);
                    return true;
                }
                return false;
            }
            if (cast->kind == CastKind::Static && targetT.isPointer()
                && inner.kind == APValueKind::Pointer && !inner.isFunctionPtr
                && inner.objectId != 0 && inner.objectId < objects_.size() && inner.path.empty()) {
                ConstEvalObject& heapObj = objects_[inner.objectId];
                if (heapObj.isHeapAllocated && heapObj.isAlive
                    && heapObj.value.kind == APValueKind::Array
                    && heapObj.value.valueType.base == BaseTypeKind::UInt8) {
                    Type elemT = targetT;
                    --elemT.pointerDepth;
                    elemT.isPointeeConst = false;
                    elemT.canonicalType = QualType { };
                    const uint64_t elemSz = sema_.typeSizeAndAlign(elemT).first;
                    if (elemSz > 0 && elemT.base != BaseTypeKind::Void) {
                        const uint64_t count = heapObj.value.elements.size() / elemSz;
                        Type arrT = elemT;
                        arrT.arrayLength = count;
                        heapObj.value = APValue::makeArray(
                            std::vector<APValue>(static_cast<size_t>(count), APValue::makeUninitialized()),
                            arrT);
                        heapObj.declaredType = arrT;
                        outValue = APValue::makePointer(
                            inner.objectId,
                            { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } },
                            targetT);
                        return true;
                    }
                }
            }
            // [ISO/IEC 14882:2024 §7.7/5.14] Conversion from cv void* to another pointer type is disallowed in C++23 constexpr.
            if (cast->kind == CastKind::Static && targetT.isPointer() && targetT.base != BaseTypeKind::Void
                && cast->expr->richType.isPointer() && cast->expr->richType.base == BaseTypeKind::Void
                && inner.kind == APValueKind::Pointer && !inner.isFunctionPtr && inner.objectId != 0) {
                return false;
            }
            return convertAPValue(inner, targetT, outValue);
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            if (un->op == UnaryOp::AddressOf) {
                if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(un->operand)) {
                    if (un->richType.base == BaseTypeKind::MemberPointer) {
                        outValue = APValue::makeMemberPointer(un->richType.structName, qref->name, un->richType);
                        return true;
                    }
                    if (!qref->resolvedQualifiedName.empty()) {
                        if (const auto fit = sema_.functions_.find(qref->resolvedQualifiedName);
                            fit != sema_.functions_.end() && fit->second.decl != nullptr) {
                            outValue = APValue::makeFuncPtr(fit->second.decl, un->richType);
                            return true;
                        }
                    }
                }
                if (const auto* dref = dynamic_cast<const DeclRefExpr*>(un->operand)) {
                    if (const auto fit = sema_.functions_.find(dref->name);
                        fit != sema_.functions_.end() && fit->second.decl != nullptr && !frame.localObjects.contains(dref->name)) {
                        outValue = APValue::makeFuncPtr(fit->second.decl, un->richType);
                        return true;
                    }
                }
                ConstEvalLValue lv;
                if (!evalLValue(un->operand, frame, lv)) {
                    return false;
                }
                outValue = APValue::makePointer(lv.objectId, lv.path, un->richType);
                stampGlobalPointer(outValue);
                return true;
            }
            if (un->op == UnaryOp::Deref) {
                ConstEvalLValue lv;
                return evalLValue(expr, frame, lv) && readLValue(lv, outValue);
            }
            APValue opV;
            if (!evalExpr(un->operand, frame, opV)) {
                return false;
            }
            if (un->op == UnaryOp::LogicalNot) {
                bool b = false;
                if (!opV.toBool(b)) {
                    return false;
                }
                outValue = APValue::makeBool(!b);
                return true;
            }
            if (un->op == UnaryOp::Plus) {
                outValue = opV;
                return opV.kind == APValueKind::Int || opV.kind == APValueKind::Float;
            }
            if (un->op == UnaryOp::Negate) {
                if (opV.kind == APValueKind::Float) {
                    outValue = APValue::makeFloat(-opV.floatVal, opV.isFloat32, opV.valueType);
                    return true;
                }
                if (opV.kind == APValueKind::Int) {
                    return checkedIntArith(BinaryOp::Sub, 0, opV.intVal, un->richType, outValue);
                }
                return false;
            }
            if (un->op == UnaryOp::BitNot && opV.kind == APValueKind::Int) {
                bool isUns = false;
                uint8_t bits = 32;
                integerMetrics(un->richType, isUns, bits);
                const uint8_t resBits = bits < 32 ? static_cast<uint8_t>(32) : bits;
                outValue = APValue::makeInt(~opV.intVal, isUns, resBits, un->richType);
                return true;
            }
            return false;
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            ConstEvalLValue lv;
            if (!evalLValue(inc->operand, frame, lv)) {
                return false;
            }
            APValue curVal;
            if (!readLValue(lv, curVal)) {
                return false;
            }
            APValue nextVal;
            const int64_t step = inc->isIncrement ? 1 : -1;
            if (curVal.kind == APValueKind::Int) {
                if (!checkedIntArith(BinaryOp::Add, curVal.intVal, step, curVal.valueType, nextVal)) {
                    return false;
                }
            } else if (curVal.kind == APValueKind::Float) {
                nextVal = APValue::makeFloat(curVal.floatVal + static_cast<double>(step), curVal.isFloat32, curVal.valueType);
            } else if (curVal.kind == APValueKind::Pointer) {
                if (!offsetPointer(curVal, step, nextVal)) {
                    return false;
                }
            } else {
                return false;
            }
            if (!writeLValue(lv, nextVal)) {
                return false;
            }
            outValue = inc->isPrefix ? nextVal : curVal;
            return true;
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            APValue condVal;
            bool condBool = false;
            if (!evalExpr(tern->condition, frame, condVal) || !condVal.toBool(condBool)) {
                return false;
            }
            return evalExpr(condBool ? tern->thenExpr : tern->elseExpr, frame, outValue);
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            if (mem->hasConstValue) {
                const uint32_t bits = static_cast<uint32_t>(std::max<uint64_t>(8u, mem->richType.scalarSizeBytes() * 8u));
                outValue = APValue::makeInt(mem->constValue, mem->richType.isUnsigned(), bits, mem->richType);
                return true;
            }
            ConstEvalLValue lv;
            if (evalLValue(expr, frame, lv) && readLValue(lv, outValue)) {
                if (outValue.kind == APValueKind::Array) {
                    Type ptrT = outValue.valueType;
                    ptrT.arrayLength = 0;
                    ptrT.pointerDepth = 1;
                    lv.path.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
                    outValue = APValue::makePointer(lv.objectId, lv.path, ptrT);
                }
                return true;
            }
            if (!mem->isArrow) {
                APValue baseV;
                if (evalExpr(mem->base, frame, baseV) && baseV.kind == APValueKind::Struct) {
                    std::string fieldLeaf = mem->memberName;
                    if (const size_t qSep = fieldLeaf.rfind("::"); qSep != std::string::npos) {
                        fieldLeaf = fieldLeaf.substr(qSep + 2);
                    }
                    if (baseV.isUnion && baseV.activeUnionMember != fieldLeaf) {
                        return false;
                    }
                    const auto fit = baseV.fields.find(fieldLeaf);
                    if (fit != baseV.fields.end() && fit->second.kind != APValueKind::Uninitialized) {
                        outValue = fit->second;
                        return true;
                    }
                }
            }
            return false;
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            if (sub->resolvedDecl != nullptr) {
                ConstEvalLValue thisLV;
                if (!evalLValue(sub->base, frame, thisLV) && !materializeTemp(sub->base, frame, thisLV)) {
                    return false;
                }
                std::vector<Expr*> callArgs = sub->indices.empty() && sub->index != nullptr
                    ? std::vector<Expr*> { sub->index }
                    : sub->indices;
                ConstEvalLValue retLV;
                APValue retV;
                if (!evalCall(sub->resolvedDecl, &thisLV, callArgs, frame, retV, &retLV)) {
                    return false;
                }
                if ((sub->resolvedDecl->returnRichType.isReference || sub->resolvedDecl->returnRichType.isRvalueRef)
                    && retLV.objectId != 0) {
                    return readLValue(retLV, outValue);
                }
                outValue = std::move(retV);
                return true;
            }
            ConstEvalLValue lv;
            if (!evalLValue(expr, frame, lv) || !readLValue(lv, outValue)) {
                return false;
            }
            if (outValue.kind == APValueKind::Array) {
                Type ptrT = peelArrayElementType(outValue.valueType);
                ptrT.pointerDepth = static_cast<uint8_t>(ptrT.pointerDepth + 1u);
                auto arrPath = lv.path;
                arrPath.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
                outValue = APValue::makePointer(lv.objectId, std::move(arrPath), ptrT);
                stampGlobalPointer(outValue);
            }
            return true;
        }
        if (const auto* il = dynamic_cast<const InitListExpr*>(expr)) {
            const Type targetT = sema_.resolveType(il->richType, sema_.activeNamespaces_);
            if (targetT.arrayLength > 0) {
                APValue arr = initDefaultValue(targetT, true);
                for (size_t i = 0; i < il->elements.size() && i < arr.elements.size(); ++i) {
                    if (!evalExpr(il->elements[i], frame, arr.elements[i])) {
                        return false;
                    }
                }
                outValue = std::move(arr);
                return true;
            }
            if (targetT.base == BaseTypeKind::Struct) {
                const StructDecl* sd = findStruct(targetT.structName);
                return applyAggregateInit(sd, targetT, il->elements, frame, outValue);
            }
            if (!il->elements.empty()) {
                return evalExpr(il->elements[0], frame, outValue) && convertAPValue(outValue, targetT, outValue);
            }
            outValue = initDefaultValue(targetT, true);
            return true;
        }
        if (const auto* lam = dynamic_cast<const LambdaExpr*>(expr)) {
            const StructDecl* sd = findStruct(lam->synthesizedStructName);
            APValue clos = initDefaultValue(lam->richType, true);
            clos.dynamicStructName = lam->synthesizedStructName;
            if (sd != nullptr) {
                for (size_t i = 0; i < lam->resolvedCaptureNames.size(); ++i) {
                    const std::string& capName = lam->resolvedCaptureNames[i];
                    const bool byRef = (i < lam->resolvedCaptureByRef.size()) && lam->resolvedCaptureByRef[i];
                    if (byRef) {
                        ConstEvalLValue capLV;
                        if (const auto lit = frame.localObjects.find(capName); lit != frame.localObjects.end()) {
                            capLV = ConstEvalLValue { lit->second, { }, false };
                        } else if (const auto rit = frame.refBindings.find(capName); rit != frame.refBindings.end()) {
                            capLV = rit->second;
                        } else {
                            return false;
                        }
                        clos.fields[capName] = APValue::makePointer(capLV.objectId, capLV.path, Type::fromTypeKind(TypeKind::Int64));
                    } else {
                        DeclRefExpr capRef;
                        capRef.name = capName;
                        capRef.richType = lam->richType;
                        APValue capV;
                        if (!evalExpr(&capRef, frame, capV)) {
                            return false;
                        }
                        clos.fields[capName] = std::move(capV);
                    }
                }
            }
            outValue = std::move(clos);
            return true;
        }
        if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
            const Type allocT = sema_.resolveType(ne->allocType, sema_.activeNamespaces_);
            if (ne->placementAddr != nullptr && !ne->isArray) {
                APValue ptrV;
                if (!evalExpr(ne->placementAddr, frame, ptrV) || ptrV.kind != APValueKind::Pointer
                    || ptrV.isFunctionPtr || ptrV.objectId == 0) {
                    return false;
                }
                ConstEvalLValue targetLV { ptrV.objectId, ptrV.path, false };
                if (allocT.base != BaseTypeKind::Struct) {
                    APValue item = initDefaultValue(allocT, !ne->args.empty());
                    if (!ne->args.empty()) {
                        if (!evalExpr(ne->args[0], frame, item) || !convertAPValue(item, allocT, item)) {
                            return false;
                        }
                    }
                    if (!writeLValue(targetLV, item)) {
                        return false;
                    }
                } else {
                    APValue item = initDefaultValue(allocT, false);
                    if (!writeLValue(targetLV, item)) {
                        return false;
                    }
                    if (ne->resolvedCtorDecl != nullptr) {
                        if (!evalCtor(ne->resolvedCtorDecl, targetLV, ne->args, frame, false)) {
                            return false;
                        }
                    } else if (!ne->args.empty()) {
                        APValue aggVal = item;
                        if (!applyAggregateInit(findStruct(allocT.structName), allocT, ne->args, frame, aggVal)
                            || !writeLValue(targetLV, aggVal)) {
                            return false;
                        }
                    } else if (FunctionDecl* defCtor = findDefaultCtor(findStruct(allocT.structName)); defCtor != nullptr) {
                        if (!evalCtor(defCtor, targetLV, { }, frame, false)) {
                            return false;
                        }
                    }
                }
                outValue = APValue::makePointer(ptrV.objectId, ptrV.path, ne->richType);
                return true;
            }
            if (ne->isArray) {
                APValue countV;
                if (!evalExpr(ne->arrayCount, frame, countV) || countV.kind != APValueKind::Int || countV.intVal < 0) {
                    return false;
                }
                const uint64_t count = static_cast<uint64_t>(countV.intVal);
                if (count > 65536ULL) {
                    return false;
                }
                std::vector<Expr*> initExprs;
                if (ne->args.size() == 1u) {
                    if (const auto* il = dynamic_cast<const InitListExpr*>(ne->args[0])) {
                        initExprs = il->elements;
                    } else {
                        initExprs = ne->args;
                    }
                } else {
                    initExprs = ne->args;
                }
                if (initExprs.size() > count) {
                    return false;
                }
                Type arrT = allocT;
                arrT.arrayLength = count;
                std::vector<APValue> elems;
                elems.reserve(count);
                for (uint64_t i = 0; i < count; ++i) {
                    if (i < initExprs.size()) {
                        if (allocT.base != BaseTypeKind::Struct) {
                            APValue item;
                            if (!evalExpr(initExprs[i], frame, item) || !convertAPValue(item, allocT, item)) {
                                return false;
                            }
                            elems.push_back(std::move(item));
                        } else {
                            const StructDecl* allocSd = findStruct(allocT.structName);
                            APValue item = initDefaultValue(allocT, false);
                            const uint64_t tmpOid = allocateObject(item, allocT, false, false, false, false, frame.depth);
                            ConstEvalLValue tmpLV { tmpOid, { }, false };
                            if (const auto* elemIl = dynamic_cast<const InitListExpr*>(initExprs[i])) {
                                if (!applyAggregateInit(allocSd, allocT, elemIl->elements, frame, objects_[tmpOid].value)) {
                                    objects_[tmpOid].isAlive = false;
                                    return false;
                                }
                            } else if (initExprs[i]->richType.base == BaseTypeKind::Struct
                                && !initExprs[i]->richType.isPointer()
                                && initExprs[i]->richType.structName == allocT.structName) {
                                APValue copyV;
                                if (!evalExpr(initExprs[i], frame, copyV)) {
                                    objects_[tmpOid].isAlive = false;
                                    return false;
                                }
                                objects_[tmpOid].value = std::move(copyV);
                            } else {
                                FunctionDecl* elemCtor = nullptr;
                                if (allocSd != nullptr) {
                                    for (FunctionDecl* m : allocSd->methods) {
                                        if (m != nullptr && m->isConstructor && !m->isDeleted && m->params.size() == 1u) {
                                            elemCtor = m;
                                            break;
                                        }
                                    }
                                }
                                if (elemCtor != nullptr) {
                                    if (!evalCtor(elemCtor, tmpLV, { initExprs[i] }, frame, false)) {
                                        objects_[tmpOid].isAlive = false;
                                        return false;
                                    }
                                } else if (!applyAggregateInit(allocSd, allocT, { initExprs[i] }, frame, objects_[tmpOid].value)) {
                                    objects_[tmpOid].isAlive = false;
                                    return false;
                                }
                            }
                            item = std::move(objects_[tmpOid].value);
                            objects_[tmpOid].isAlive = false;
                            elems.push_back(std::move(item));
                        }
                    } else {
                        const bool doZero = ne->hasValueInit || !initExprs.empty();
                        APValue item = initDefaultValue(allocT, doZero);
                        if (allocT.base == BaseTypeKind::Struct) {
                            if (FunctionDecl* defCtor = findDefaultCtor(findStruct(allocT.structName)); defCtor != nullptr) {
                                const uint64_t tmpOid = allocateObject(item, allocT, false, false, false, false, frame.depth);
                                ConstEvalLValue tmpLV { tmpOid, { }, false };
                                if (!evalCtor(defCtor, tmpLV, { }, frame, false)) {
                                    objects_[tmpOid].isAlive = false;
                                    return false;
                                }
                                item = objects_[tmpOid].value;
                                objects_[tmpOid].isAlive = false;
                            }
                        }
                        elems.push_back(std::move(item));
                    }
                }
                const uint64_t heapId = allocateObject(
                    APValue::makeArray(std::move(elems), arrT),
                    arrT,
                    true,
                    true,
                    false,
                    false,
                    frame.depth);
                outValue = APValue::makePointer(heapId, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ne->richType);
                return true;
            }
            APValue item = initDefaultValue(allocT, ne->hasValueInit || !ne->args.empty());
            if (!ne->args.empty() && allocT.base != BaseTypeKind::Struct) {
                if (!evalExpr(ne->args[0], frame, item) || !convertAPValue(item, allocT, item)) {
                    return false;
                }
            }
            const uint64_t heapId = allocateObject(item, allocT, true, false, false, false, frame.depth);
            if (allocT.base == BaseTypeKind::Struct) {
                ConstEvalLValue heapLV { heapId, { }, false };
                if (ne->resolvedCtorDecl != nullptr) {
                    if (!evalCtor(ne->resolvedCtorDecl, heapLV, ne->args, frame, false)) {
                        return false;
                    }
                } else if (!ne->args.empty()) {
                    APValue aggVal = objects_[heapId].value;
                    if (!applyAggregateInit(findStruct(allocT.structName), allocT, ne->args, frame, aggVal)) {
                        return false;
                    }
                    objects_[heapId].value = std::move(aggVal);
                } else if (FunctionDecl* defCtor = findDefaultCtor(findStruct(allocT.structName)); defCtor != nullptr) {
                    if (!evalCtor(defCtor, heapLV, { }, frame, false)) {
                        return false;
                    }
                }
            }
            outValue = APValue::makePointer(heapId, { }, ne->richType);
            return true;
        }
        if (const auto* de = dynamic_cast<const DeleteExpr*>(expr)) {
            APValue ptrV;
            if (!evalExpr(de->operand, frame, ptrV) || ptrV.kind != APValueKind::Pointer || ptrV.isFunctionPtr) {
                return false;
            }
            if (ptrV.objectId == 0) {
                outValue = APValue::makeVoid();
                return true;
            }
            if (ptrV.objectId >= objects_.size()) {
                return false;
            }
            const ConstEvalObject& obj = objects_[ptrV.objectId];
            if (!obj.isHeapAllocated || !obj.isAlive || obj.isArrayAllocation != de->isArray) {
                return false;
            }
            if (de->isArray) {
                if (ptrV.path.size() != 1 || ptrV.path[0].kind != SubobjectStepKind::ArrayIndex
                    || ptrV.path[0].index != 0) {
                    return false;
                }
            } else if (!ptrV.path.empty()) {
                return false;
            }
            if (!destroyObject(ptrV.objectId, frame)) {
                return false;
            }
            outValue = APValue::makeVoid();
            return true;
        }
        if (auto* call = dynamic_cast<CallExpr*>(expr)) {
            ConstEvalLValue dummyLV;
            if (!evalCallExprNode(call, frame, outValue, &dummyLV)) {
                return false;
            }
            if ((call->richType.isReference || call->richType.isRvalueRef) && dummyLV.objectId != 0) {
                return readLValue(dummyLV, outValue);
            }
            return true;
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            return evalBinaryExpr(bin, frame, outValue);
        }
        return false;
    }

    /**
     * @brief Evaluate a binary arithmetic, logical, comparison, or assignment expression.
     * @param bin Binary expression AST node.
     * @param frame Active evaluation frame.
     * @param outValue Receives evaluated APValue result.
     * @return True when operands and operation are valid in constant evaluation.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalBinaryExpr(const BinaryExpr* bin, EvalFrame& frame, APValue& outValue)
    {
        if (bin->resolvedDecl != nullptr) {
            Expr* leftExpr = bin->isRewrittenReversed ? bin->rhs : bin->lhs;
            Expr* rightExpr = bin->isRewrittenReversed ? bin->lhs : bin->rhs;
            ConstEvalLValue retLV;
            if (bin->resolvedDecl->isMemberMethod && !bin->resolvedDecl->isStatic) {
                ConstEvalLValue lhsLV;
                if (!evalLValue(leftExpr, frame, lhsLV) && !materializeTemp(leftExpr, frame, lhsLV)) {
                    return false;
                }
                if (!evalCall(bin->resolvedDecl, &lhsLV, { rightExpr }, frame, outValue, &retLV)) {
                    return false;
                }
            } else {
                if (!evalCall(bin->resolvedDecl, nullptr, { leftExpr, rightExpr }, frame, outValue, &retLV)) {
                    return false;
                }
            }
            if ((bin->resolvedDecl->returnRichType.isReference || bin->resolvedDecl->returnRichType.isRvalueRef)
                && retLV.objectId != 0) {
                if (!readLValue(retLV, outValue)) {
                    return false;
                }
            }
            if (bin->usesSynthesizedCompare) {
                const APValue zeroVal = APValue::makeInt(0, false, 32, Type::fromTypeKind(TypeKind::Int32));
                APValue cmpVal;
                if (!applyBinaryValues(bin->synthesizedCompareOp, outValue, zeroVal, Type::fromTypeKind(TypeKind::Bool), cmpVal)) {
                    return false;
                }
                outValue = std::move(cmpVal);
            }
            if (bin->isRewrittenNegated) {
                bool b = false;
                if (!outValue.toBool(b)) {
                    return false;
                }
                outValue = APValue::makeBool(!b);
            }
            return true;
        }
        if (bin->op == BinaryOp::DotStar || bin->op == BinaryOp::ArrowStar) {
            ConstEvalLValue lv;
            return evalLValue(const_cast<BinaryExpr*>(bin), frame, lv) && readLValue(lv, outValue);
        }
        if (bin->op == BinaryOp::LogicalAnd) {
            APValue lVal;
            bool lb = false;
            if (!evalExpr(bin->lhs, frame, lVal) || !lVal.toBool(lb)) {
                return false;
            }
            if (!lb) {
                outValue = APValue::makeBool(false);
                return true;
            }
            APValue rVal;
            bool rb = false;
            if (!evalExpr(bin->rhs, frame, rVal) || !rVal.toBool(rb)) {
                return false;
            }
            outValue = APValue::makeBool(rb);
            return true;
        }
        if (bin->op == BinaryOp::LogicalOr) {
            APValue lVal;
            bool lb = false;
            if (!evalExpr(bin->lhs, frame, lVal) || !lVal.toBool(lb)) {
                return false;
            }
            if (lb) {
                outValue = APValue::makeBool(true);
                return true;
            }
            APValue rVal;
            bool rb = false;
            if (!evalExpr(bin->rhs, frame, rVal) || !rVal.toBool(rb)) {
                return false;
            }
            outValue = APValue::makeBool(rb);
            return true;
        }
        if (bin->op == BinaryOp::Comma) {
            APValue discard;
            if (!evalExpr(bin->lhs, frame, discard)) {
                return false;
            }
            if (discard.kind == APValueKind::Struct && isPrvalueExpr(bin->lhs)) {
                const uint64_t tmpId = allocateObject(discard, discard.valueType, false, false, false, false, frame.depth);
                if (!destroyObject(tmpId, frame)) {
                    return false;
                }
            }
            return evalExpr(bin->rhs, frame, outValue);
        }
        if (bin->op == BinaryOp::Assign || bin->op >= BinaryOp::CompoundAdd) {
            ConstEvalLValue lhsLV;
            if (!evalLValue(bin->lhs, frame, lhsLV)) {
                return false;
            }
            APValue rVal;
            if (bin->op == BinaryOp::Assign && bin->lhs->richType.isPointer() && bin->rhs->richType.isArray()) {
                // [ISO/IEC 14882:2024 §7.3.3] Array-to-pointer conversion on assignment rhs.
                ConstEvalLValue arrLV;
                if (!evalLValue(bin->rhs, frame, arrLV)) {
                    return false;
                }
                arrLV.path.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
                rVal = APValue::makePointer(arrLV.objectId, arrLV.path, bin->lhs->richType);
            } else if (!evalExpr(bin->rhs, frame, rVal)) {
                return false;
            }
            APValue nextVal;
            if (bin->op == BinaryOp::Assign) {
                nextVal = rVal;
            } else {
                APValue curVal;
                if (!readLValue(lhsLV, curVal)) {
                    return false;
                }
                BinaryOp baseOp = BinaryOp::Add;
                switch (bin->op) {
                case BinaryOp::CompoundAdd:
                    baseOp = BinaryOp::Add;
                    break;
                case BinaryOp::CompoundSub:
                    baseOp = BinaryOp::Sub;
                    break;
                case BinaryOp::CompoundMul:
                    baseOp = BinaryOp::Mul;
                    break;
                case BinaryOp::CompoundDiv:
                    baseOp = BinaryOp::Div;
                    break;
                case BinaryOp::CompoundMod:
                    baseOp = BinaryOp::Mod;
                    break;
                case BinaryOp::CompoundBitAnd:
                    baseOp = BinaryOp::BitAnd;
                    break;
                case BinaryOp::CompoundBitOr:
                    baseOp = BinaryOp::BitOr;
                    break;
                case BinaryOp::CompoundBitXor:
                    baseOp = BinaryOp::BitXor;
                    break;
                case BinaryOp::CompoundShl:
                    baseOp = BinaryOp::Shl;
                    break;
                case BinaryOp::CompoundShr:
                    baseOp = BinaryOp::Shr;
                    break;
                default:
                    return false;
                }
                if (!applyBinaryValues(baseOp, curVal, rVal, curVal.valueType, nextVal)) {
                    return false;
                }
            }
            if (!writeLValue(lhsLV, nextVal)) {
                return false;
            }
            return readLValue(lhsLV, outValue);
        }

        APValue lhs;
        APValue rhs;
        if (!evalExpr(bin->lhs, frame, lhs) || !evalExpr(bin->rhs, frame, rhs)) {
            return false;
        }
        return applyBinaryValues(bin->op, lhs, rhs, bin->richType, outValue);
    }

    /**
     * @brief Apply a non-assignment binary operator on two already evaluated APValues.
     * @param op Binary operator.
     * @param lhs Left operand value.
     * @param rhs Right operand value.
     * @param rawResType Result type from AST or assignment target.
     * @param outValue Receives result APValue.
     * @return True when operand kinds match and no UB occurs.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool applyBinaryValues(BinaryOp op, const APValue& lhs, const APValue& rhs, const Type& rawResType, APValue& outValue)
    {
        const Type resType = sema_.resolveType(rawResType, sema_.activeNamespaces_);

        // Pointer arithmetic and pointer comparisons.
        if (lhs.kind == APValueKind::Pointer || rhs.kind == APValueKind::Pointer) {
            if (op == BinaryOp::Add && lhs.kind == APValueKind::Pointer && rhs.kind == APValueKind::Int) {
                return offsetPointer(lhs, rhs.intVal, outValue);
            }
            if (op == BinaryOp::Add && rhs.kind == APValueKind::Pointer && lhs.kind == APValueKind::Int) {
                return offsetPointer(rhs, lhs.intVal, outValue);
            }
            if (op == BinaryOp::Sub && lhs.kind == APValueKind::Pointer && rhs.kind == APValueKind::Int) {
                if (rhs.intVal == std::numeric_limits<int64_t>::min()) {
                    return false;
                }
                const int64_t negDelta = -rhs.intVal;
                return offsetPointer(lhs, negDelta, outValue);
            }
            if (op == BinaryOp::Sub && lhs.kind == APValueKind::Pointer && rhs.kind == APValueKind::Pointer) {
                if (lhs.isFunctionPtr || rhs.isFunctionPtr) {
                    return false;
                }
                if (lhs.objectId == 0 && rhs.objectId == 0) {
                    outValue = APValue::makeInt(0, false, 64, Type::fromTypeKind(TypeKind::Int64));
                    return true;
                }
                if (lhs.objectId != rhs.objectId || lhs.path.size() != rhs.path.size() || lhs.path.empty()) {
                    return false;
                }
                for (size_t i = 0; i + 1 < lhs.path.size(); ++i) {
                    if (!(lhs.path[i] == rhs.path[i])) {
                        return false;
                    }
                }
                if (lhs.path.back().kind != SubobjectStepKind::ArrayIndex
                    || rhs.path.back().kind != SubobjectStepKind::ArrayIndex) {
                    return false;
                }
                const int64_t diff = static_cast<int64_t>(lhs.path.back().index)
                    - static_cast<int64_t>(rhs.path.back().index);
                outValue = APValue::makeInt(diff, false, 64, Type::fromTypeKind(TypeKind::Int64));
                return true;
            }
            if (op == BinaryOp::Eq || op == BinaryOp::Ne) {
                bool eq = false;
                if (lhs.kind == APValueKind::Pointer && rhs.kind == APValueKind::Pointer) {
                    if (lhs.isFunctionPtr || rhs.isFunctionPtr) {
                        eq = (lhs.fnTarget == rhs.fnTarget);
                    } else if (!lhs.globalObjectName.empty() && lhs.globalObjectName == rhs.globalObjectName) {
                        eq = (lhs.path == rhs.path);
                    } else {
                        const uint64_t lOid = rebindGlobalPointer(lhs);
                        const uint64_t rOid = rebindGlobalPointer(rhs);
                        eq = (lOid == rOid) && (lhs.path == rhs.path);
                    }
                } else if (lhs.kind == APValueKind::Pointer && rhs.kind == APValueKind::Int && rhs.intVal == 0) {
                    eq = (lhs.isFunctionPtr ? lhs.fnTarget == nullptr : lhs.objectId == 0);
                } else if (rhs.kind == APValueKind::Pointer && lhs.kind == APValueKind::Int && lhs.intVal == 0) {
                    eq = (rhs.isFunctionPtr ? rhs.fnTarget == nullptr : rhs.objectId == 0);
                } else {
                    return false;
                }
                outValue = APValue::makeBool(op == BinaryOp::Eq ? eq : !eq);
                return true;
            }
            if (lhs.kind == APValueKind::Pointer && rhs.kind == APValueKind::Pointer
                && !lhs.isFunctionPtr && !rhs.isFunctionPtr && lhs.objectId == rhs.objectId
                && lhs.path.size() == rhs.path.size() && !lhs.path.empty()) {
                for (size_t i = 0; i + 1 < lhs.path.size(); ++i) {
                    if (!(lhs.path[i] == rhs.path[i])) {
                        return false;
                    }
                }
                if (lhs.path.back().kind != SubobjectStepKind::ArrayIndex
                    || rhs.path.back().kind != SubobjectStepKind::ArrayIndex) {
                    return false;
                }
                const uint64_t lIdx = lhs.path.back().index;
                const uint64_t rIdx = rhs.path.back().index;
                switch (op) {
                case BinaryOp::Lt:
                    outValue = APValue::makeBool(lIdx < rIdx);
                    return true;
                case BinaryOp::Le:
                    outValue = APValue::makeBool(lIdx <= rIdx);
                    return true;
                case BinaryOp::Gt:
                    outValue = APValue::makeBool(lIdx > rIdx);
                    return true;
                case BinaryOp::Ge:
                    outValue = APValue::makeBool(lIdx >= rIdx);
                    return true;
                case BinaryOp::Spaceship:
                    outValue = APValue::makeInt(
                        (lIdx < rIdx) ? -1 : ((lIdx > rIdx) ? 1 : 0),
                        false,
                        32,
                        Type::fromTypeKind(TypeKind::Int32));
                    return true;
                default:
                    return false;
                }
            }
            return false;
        }

        // Member pointer comparisons.
        if (lhs.kind == APValueKind::MemberPointer || rhs.kind == APValueKind::MemberPointer) {
            if (op != BinaryOp::Eq && op != BinaryOp::Ne) {
                return false;
            }
            bool eq = false;
            if (lhs.kind == APValueKind::MemberPointer && rhs.kind == APValueKind::MemberPointer) {
                eq = lhs.memberName == rhs.memberName
                    && (lhs.memberName.empty() || lhs.memberOwner == rhs.memberOwner);
            } else if (lhs.kind == APValueKind::MemberPointer
                && ((rhs.kind == APValueKind::Pointer && !rhs.isFunctionPtr && rhs.objectId == 0)
                    || (rhs.kind == APValueKind::Int && rhs.intVal == 0))) {
                eq = lhs.memberName.empty();
            } else if (rhs.kind == APValueKind::MemberPointer
                && ((lhs.kind == APValueKind::Pointer && !lhs.isFunctionPtr && lhs.objectId == 0)
                    || (lhs.kind == APValueKind::Int && lhs.intVal == 0))) {
                eq = rhs.memberName.empty();
            } else {
                return false;
            }
            outValue = APValue::makeBool(op == BinaryOp::Eq ? eq : !eq);
            return true;
        }

        // Floating-point arithmetic and comparisons.
        if (lhs.kind == APValueKind::Float || rhs.kind == APValueKind::Float) {
            auto toDouble = [](const APValue& v, double& outD) -> bool {
                if (v.kind == APValueKind::Float) {
                    outD = v.floatVal;
                    return true;
                }
                if (v.kind == APValueKind::Int) {
                    outD = v.isUnsigned ? static_cast<double>(static_cast<uint64_t>(v.intVal))
                                        : static_cast<double>(v.intVal);
                    return true;
                }
                return false;
            };
            double lf = 0.0;
            double rf = 0.0;
            if (!toDouble(lhs, lf) || !toDouble(rhs, rf)) {
                return false;
            }
            const bool isF32 = (resType.base == BaseTypeKind::Float32)
                || (lhs.isFloat32 && (rhs.kind != APValueKind::Float || rhs.isFloat32));
            const Type floatTy = resType.isFloatingPoint()
                ? resType
                : Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            switch (op) {
            case BinaryOp::Add:
                outValue = APValue::makeFloat(lf + rf, isF32, floatTy);
                return std::isfinite(outValue.floatVal);
            case BinaryOp::Sub:
                outValue = APValue::makeFloat(lf - rf, isF32, floatTy);
                return std::isfinite(outValue.floatVal);
            case BinaryOp::Mul:
                outValue = APValue::makeFloat(lf * rf, isF32, floatTy);
                return std::isfinite(outValue.floatVal);
            case BinaryOp::Div:
                if (rf == 0.0) {
                    return false;
                }
                outValue = APValue::makeFloat(lf / rf, isF32, floatTy);
                return std::isfinite(outValue.floatVal);
            case BinaryOp::Eq:
                outValue = APValue::makeBool(lf == rf);
                return true;
            case BinaryOp::Ne:
                outValue = APValue::makeBool(lf != rf);
                return true;
            case BinaryOp::Lt:
                outValue = APValue::makeBool(lf < rf);
                return true;
            case BinaryOp::Le:
                outValue = APValue::makeBool(lf <= rf);
                return true;
            case BinaryOp::Gt:
                outValue = APValue::makeBool(lf > rf);
                return true;
            case BinaryOp::Ge:
                outValue = APValue::makeBool(lf >= rf);
                return true;
            case BinaryOp::Spaceship:
                outValue = APValue::makeInt((lf < rf) ? -1 : ((lf > rf) ? 1 : 0), false, 32, Type::fromTypeKind(TypeKind::Int32));
                return true;
            default:
                return false;
            }
        }

        if (lhs.kind != APValueKind::Int || rhs.kind != APValueKind::Int) {
            return false;
        }
        const int64_t lv = lhs.intVal;
        const int64_t rv = rhs.intVal;
        const bool isUns = lhs.isUnsigned && rhs.isUnsigned
            ? true
            : (resType.isUnsigned() || (lhs.bitWidth >= 64 && lhs.isUnsigned) || (rhs.bitWidth >= 64 && rhs.isUnsigned));
        const uint8_t opBits = (lhs.bitWidth == 64 || rhs.bitWidth == 64 || resType.scalarSizeBytes() == 8) ? 64 : 32;
        Type opTy = resType;
        if (!opTy.isIntegral() && opTy.base != BaseTypeKind::Enum) {
            opTy.base = (opBits == 64) ? (isUns ? BaseTypeKind::UInt64 : BaseTypeKind::Int64)
                                       : (isUns ? BaseTypeKind::UInt32 : BaseTypeKind::Int32);
        }

        switch (op) {
        case BinaryOp::Add:
        case BinaryOp::Sub:
        case BinaryOp::Mul:
            return checkedIntArith(op, lv, rv, opTy, outValue);
        case BinaryOp::Div:
            if (rv == 0) {
                return false;
            }
            if (isUns) {
                if (opBits == 32) {
                    const uint32_t res = static_cast<uint32_t>(lv) / static_cast<uint32_t>(rv);
                    outValue = APValue::makeInt(static_cast<int64_t>(res), true, 32, opTy);
                } else {
                    const uint64_t res = static_cast<uint64_t>(lv) / static_cast<uint64_t>(rv);
                    outValue = APValue::makeInt(static_cast<int64_t>(res), true, 64, opTy);
                }
                return true;
            }
            if (opBits == 32) {
                const int32_t l32 = static_cast<int32_t>(lv);
                const int32_t r32 = static_cast<int32_t>(rv);
                if (l32 == std::numeric_limits<int32_t>::min() && r32 == -1) {
                    return false;
                }
                outValue = APValue::makeInt(static_cast<int64_t>(l32 / r32), false, 32, opTy);
            } else {
                if (lv == std::numeric_limits<int64_t>::min() && rv == -1) {
                    return false;
                }
                outValue = APValue::makeInt(lv / rv, false, 64, opTy);
            }
            return true;
        case BinaryOp::Mod:
            if (rv == 0) {
                return false;
            }
            if (isUns) {
                if (opBits == 32) {
                    const uint32_t res = static_cast<uint32_t>(lv) % static_cast<uint32_t>(rv);
                    outValue = APValue::makeInt(static_cast<int64_t>(res), true, 32, opTy);
                } else {
                    const uint64_t res = static_cast<uint64_t>(lv) % static_cast<uint64_t>(rv);
                    outValue = APValue::makeInt(static_cast<int64_t>(res), true, 64, opTy);
                }
                return true;
            }
            if (opBits == 32) {
                const int32_t l32 = static_cast<int32_t>(lv);
                const int32_t r32 = static_cast<int32_t>(rv);
                if (l32 == std::numeric_limits<int32_t>::min() && r32 == -1) {
                    return false;
                }
                outValue = APValue::makeInt(static_cast<int64_t>(l32 % r32), false, 32, opTy);
            } else {
                if (lv == std::numeric_limits<int64_t>::min() && rv == -1) {
                    return false;
                }
                outValue = APValue::makeInt(lv % rv, false, 64, opTy);
            }
            return true;
        case BinaryOp::BitAnd:
            outValue = APValue::makeInt(lv & rv, isUns, opBits, opTy);
            return true;
        case BinaryOp::BitOr:
            outValue = APValue::makeInt(lv | rv, isUns, opBits, opTy);
            return true;
        case BinaryOp::BitXor:
            outValue = APValue::makeInt(lv ^ rv, isUns, opBits, opTy);
            return true;
        case BinaryOp::Shl: {
            const uint8_t lBits = (lhs.bitWidth > 32) ? 64 : 32;
            const bool lUns = lhs.isUnsigned;
            if (rv < 0 || rv >= lBits) {
                return false;
            }
            if (lBits == 32) {
                const uint32_t shifted = static_cast<uint32_t>(lv) << static_cast<unsigned>(rv);
                outValue = APValue::makeInt(
                    lUns ? static_cast<int64_t>(shifted) : static_cast<int64_t>(static_cast<int32_t>(shifted)),
                    lUns,
                    32,
                    opTy);
            } else {
                const uint64_t shifted = static_cast<uint64_t>(lv) << static_cast<unsigned>(rv);
                outValue = APValue::makeInt(static_cast<int64_t>(shifted), lUns, 64, opTy);
            }
            return true;
        }
        case BinaryOp::Shr: {
            const uint8_t lBits = (lhs.bitWidth > 32) ? 64 : 32;
            const bool lUns = lhs.isUnsigned;
            if (rv < 0 || rv >= lBits) {
                return false;
            }
            if (lBits == 32) {
                if (lUns) {
                    outValue = APValue::makeInt(static_cast<int64_t>(static_cast<uint32_t>(lv) >> rv), true, 32, opTy);
                } else {
                    outValue = APValue::makeInt(static_cast<int64_t>(static_cast<int32_t>(lv) >> rv), false, 32, opTy);
                }
            } else {
                if (lUns) {
                    outValue = APValue::makeInt(static_cast<int64_t>(static_cast<uint64_t>(lv) >> rv), true, 64, opTy);
                } else {
                    outValue = APValue::makeInt(lv >> rv, false, 64, opTy);
                }
            }
            return true;
        }
        case BinaryOp::Eq:
            outValue = APValue::makeBool(lv == rv);
            return true;
        case BinaryOp::Ne:
            outValue = APValue::makeBool(lv != rv);
            return true;
        case BinaryOp::Lt:
            outValue = APValue::makeBool(isUns ? (static_cast<uint64_t>(lv) < static_cast<uint64_t>(rv)) : (lv < rv));
            return true;
        case BinaryOp::Le:
            outValue = APValue::makeBool(isUns ? (static_cast<uint64_t>(lv) <= static_cast<uint64_t>(rv)) : (lv <= rv));
            return true;
        case BinaryOp::Gt:
            outValue = APValue::makeBool(isUns ? (static_cast<uint64_t>(lv) > static_cast<uint64_t>(rv)) : (lv > rv));
            return true;
        case BinaryOp::Ge:
            outValue = APValue::makeBool(isUns ? (static_cast<uint64_t>(lv) >= static_cast<uint64_t>(rv)) : (lv >= rv));
            return true;
        case BinaryOp::Spaceship:
            if (isUns) {
                const uint64_t ul = static_cast<uint64_t>(lv);
                const uint64_t ur = static_cast<uint64_t>(rv);
                outValue = APValue::makeInt((ul < ur) ? -1 : ((ul > ur) ? 1 : 0), false, 32, Type::fromTypeKind(TypeKind::Int32));
            } else {
                outValue = APValue::makeInt((lv < rv) ? -1 : ((lv > rv) ? 1 : 0), false, 32, Type::fromTypeKind(TypeKind::Int32));
            }
            return true;
        default:
            return false;
        }
    }

    /**
     * @brief Execute a CallExpr node including free functions, methods, ctors, and function pointers.
     * @param call Target CallExpr AST node.
     * @param frame Active caller frame.
     * @param outRet Receives returned value (or pointer if return type is reference).
     * @param outRetLVal Optional pointer receiving returned lvalue target when returning a reference.
     * @return True when call succeeds cleanly.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalCallExprNode(CallExpr* call, EvalFrame& frame, APValue& outRet, ConstEvalLValue* outRetLVal)
    {
        if (call->resolvedCallee == "__builtin_is_constant_evaluated"
            || (call->callee == "__builtin_is_constant_evaluated" && call->args.empty())) {
            outRet = APValue::makeBool(true);
            return true;
        }
        if ((call->resolvedCallee == "__builtin_launder" || call->callee == "__builtin_launder")
            && call->args.size() == 1) {
            return evalExpr(call->args[0], frame, outRet);
        }
        if ((call->resolvedCallee == "__builtin_constant_p" || call->callee == "__builtin_constant_p")
            && call->args.size() == 1) {
            APValue probe;
            const bool isConst = evalExpr(call->args[0], frame, probe);
            outRet = APValue::makeInt(isConst ? 1 : 0, true, 32, call->richType);
            return true;
        }
        if ((call->resolvedCallee == "__builtin_assume" || call->callee == "__builtin_assume")
            && call->args.size() == 1) {
            outRet = APValue { };
            return true;
        }
        if ((call->resolvedCallee == "__builtin_source_location" || call->callee == "__builtin_source_location")
            && call->args.empty()) {
            outRet = APValue::makeNullPtr(call->richType);
            return true;
        }
        if ((call->resolvedCallee == "__builtin_addressof" || call->callee == "__builtin_addressof")
            && call->args.size() == 1) {
            ConstEvalLValue lv;
            if (!evalLValue(call->args[0], frame, lv)) {
                return false;
            }
            outRet = APValue::makePointer(lv.objectId, lv.path, call->richType);
            return true;
        }
        if ((call->resolvedCallee == "__builtin_LINE" || call->resolvedCallee == "__builtin_COLUMN")
            && call->args.empty()) {
            outRet = APValue::makeInt(static_cast<int64_t>(call->builtinIntValue), true, 32, call->richType);
            return true;
        }
        if ((call->resolvedCallee == "__builtin_FILE" || call->resolvedCallee == "__builtin_FUNCTION")
            && call->args.empty()) {
            StringLiteralExpr tmpStr;
            tmpStr.value = call->builtinStringValue;
            tmpStr.richType = call->richType;
            return evalExpr(&tmpStr, frame, outRet);
        }
        if (call->resolvedCallee == "__pseudo_dtor") {
            if (call->calleeExpr != nullptr) {
                if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                    ConstEvalLValue recvLV;
                    bool haveLV = false;
                    if (mem->isArrow) {
                        APValue ptrV;
                        if (evalExpr(mem->base, frame, ptrV) && ptrV.kind == APValueKind::Pointer && ptrV.objectId != 0) {
                            recvLV = ConstEvalLValue { ptrV.objectId, ptrV.path, false };
                            haveLV = true;
                        }
                    } else {
                        haveLV = evalLValue(mem->base, frame, recvLV);
                    }
                    if (haveLV && recvLV.objectId != 0 && !destroySubobject(recvLV, frame)) {
                        return false;
                    }
                }
            }
            outRet = APValue::makeVoid();
            return true;
        }
        if (call->resolvedCallee == "operator new" || call->resolvedCallee == "operator new[]"
            || call->callee == "operator new" || call->callee == "operator new[]") {
            if (call->args.empty()) {
                return false;
            }
            APValue szV;
            if (!evalExpr(call->args[0], frame, szV) || szV.kind != APValueKind::Int || szV.intVal < 0) {
                return false;
            }
            const bool isArr = (call->resolvedCallee == "operator new[]" || call->callee == "operator new[]");
            Type byteT;
            byteT.base = BaseTypeKind::UInt8;
            const uint64_t byteCount = static_cast<uint64_t>(szV.intVal);
            if (byteCount > 65536ULL) {
                return false;
            }
            byteT.arrayLength = byteCount;
            std::vector<APValue> rawBytes(byteCount, APValue::makeUninitialized());
            const uint64_t heapId = allocateObject(
                APValue::makeArray(std::move(rawBytes), byteT),
                byteT,
                true,
                isArr,
                false,
                false,
                frame.depth);
            outRet = APValue::makePointer(heapId, { }, call->richType);
            return true;
        }
        if (call->resolvedCallee == "operator delete" || call->resolvedCallee == "operator delete[]"
            || call->callee == "operator delete" || call->callee == "operator delete[]") {
            if (call->args.empty()) {
                return false;
            }
            APValue ptrV;
            if (!evalExpr(call->args[0], frame, ptrV) || ptrV.kind != APValueKind::Pointer || ptrV.isFunctionPtr) {
                return false;
            }
            if (ptrV.objectId == 0) {
                outRet = APValue::makeVoid();
                return true;
            }
            if (ptrV.objectId >= objects_.size()) {
                return false;
            }
            const ConstEvalObject& obj = objects_[ptrV.objectId];
            if (!obj.isHeapAllocated || !obj.isAlive) {
                return false;
            }
            if (!ptrV.path.empty()
                && !(ptrV.path.size() == 1
                    && ptrV.path[0].kind == SubobjectStepKind::ArrayIndex
                    && ptrV.path[0].index == 0)) {
                return false;
            }
            if (!destroyObject(ptrV.objectId, frame)) {
                return false;
            }
            outRet = APValue::makeVoid();
            return true;
        }
        if (call->calleeExpr != nullptr) {
            if (const auto* bin = dynamic_cast<const BinaryExpr*>(call->calleeExpr);
                bin != nullptr && (bin->op == BinaryOp::DotStar || bin->op == BinaryOp::ArrowStar)) {
                // [ISO/IEC 14882:2024 §7.6.4] Evaluate pointer-to-member-function call with virtual dispatch.
                ConstEvalLValue recvLV;
                if (bin->op == BinaryOp::ArrowStar) {
                    APValue ptrV;
                    if (!evalExpr(bin->lhs, frame, ptrV) || ptrV.kind != APValueKind::Pointer || ptrV.objectId == 0) {
                        return false;
                    }
                    const uint64_t targetOid = rebindGlobalPointer(ptrV);
                    recvLV = ConstEvalLValue { targetOid, ptrV.path, bin->lhs->richType.isPointeeConst };
                } else if (!evalLValue(bin->lhs, frame, recvLV) && !materializeTemp(bin->lhs, frame, recvLV)) {
                    return false;
                }
                APValue mpVal;
                if (!evalExpr(bin->rhs, frame, mpVal)) {
                    return false;
                }
                FunctionDecl* calleeFn = nullptr;
                if (mpVal.kind == APValueKind::Pointer && mpVal.isFunctionPtr && mpVal.fnTarget != nullptr) {
                    calleeFn = mpVal.fnTarget;
                } else if (mpVal.kind == APValueKind::MemberPointer && !mpVal.memberName.empty()) {
                    std::vector<const StructDecl*> queue;
                    std::unordered_set<const StructDecl*> visited;
                    if (const StructDecl* root = findStruct(mpVal.memberOwner); root != nullptr) {
                        queue.push_back(root);
                        visited.insert(root);
                    }
                    for (size_t qi = 0; qi < queue.size() && calleeFn == nullptr; ++qi) {
                        const StructDecl* cur = queue[qi];
                        for (FunctionDecl* m : cur->methods) {
                            if (m == nullptr || m->isConstructor || m->isDestructor || m->name != mpVal.memberName) {
                                continue;
                            }
                            size_t required = 0;
                            for (const ParamDecl& p : m->params) {
                                if (p.defaultValue == nullptr) {
                                    ++required;
                                }
                            }
                            if (call->args.size() >= required && call->args.size() <= m->params.size()) {
                                calleeFn = m;
                                break;
                            }
                        }
                        for (const BaseClassSpec& bs : cur->bases) {
                            if (const StructDecl* bsd = findStruct(bs.baseName); bsd != nullptr && !visited.contains(bsd)) {
                                visited.insert(bsd);
                                queue.push_back(bsd);
                            }
                        }
                    }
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
                return evalCall(calleeFn, &recvLV, call->args, frame, outRet, outRetLVal);
            }
            if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                ConstEvalLValue recvLV;
                if (mem->isArrow) {
                    APValue ptrV;
                    if (!evalExpr(mem->base, frame, ptrV) || ptrV.kind != APValueKind::Pointer || ptrV.objectId == 0) {
                        return false;
                    }
                    const uint64_t targetOid = rebindGlobalPointer(ptrV);
                    recvLV = ConstEvalLValue { targetOid, ptrV.path, mem->base->richType.isPointeeConst };
                } else if (!evalLValue(mem->base, frame, recvLV) && !materializeTemp(mem->base, frame, recvLV)) {
                    return false;
                }
                FunctionDecl* calleeFn = call->resolvedDecl;
                if (calleeFn == nullptr) {
                    const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
                    if (const auto it = sema_.functions_.find(sym); it != sema_.functions_.end()) {
                        calleeFn = it->second.decl;
                    }
                }
                if (calleeFn != nullptr && (calleeFn->isVirtual || calleeFn->isOverride)) {
                    APValue recvObj;
                    if (readLValue(recvLV, recvObj)) {
                        calleeFn = resolveVirtualDispatch(calleeFn, recvObj.dynamicStructName);
                    }
                }
                return evalCall(calleeFn, calleeFn != nullptr && calleeFn->isStatic ? nullptr : &recvLV, call->args, frame, outRet, outRetLVal);
            }
        }

        // Functional or closure call: check resolvedDecl first, then local function pointer.
        if (call->resolvedCallee.starts_with("__ctor_default:")) {
            const std::string sName = call->resolvedCallee.substr(15);
            Type objT = sema_.resolveType(call->richType, sema_.activeNamespaces_);
            if (objT.structName.empty()) {
                objT.base = BaseTypeKind::Struct;
                objT.structName = sName;
            }
            outRet = initDefaultValue(objT, true);
            if (!sName.empty()) {
                outRet.dynamicStructName = sName;
            }
            return applyDefaultMemberInits(objT, outRet, frame);
        }
        if (call->resolvedCallee.starts_with("__ctor_copy:") && call->args.size() == 1) {
            return evalExpr(call->args[0], frame, outRet);
        }
        FunctionDecl* fn = call->resolvedDecl;
        if (fn == nullptr) {
            const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
            if (const auto it = sema_.functions_.find(sym); it != sema_.functions_.end()) {
                fn = it->second.decl;
            }
        }
        if (fn == nullptr && call->calleeExpr != nullptr) {
            APValue calleePtr;
            if (evalExpr(call->calleeExpr, frame, calleePtr)) {
                if (calleePtr.kind == APValueKind::Pointer && calleePtr.isFunctionPtr && calleePtr.fnTarget != nullptr) {
                    fn = calleePtr.fnTarget;
                }
            }
        } else if (fn == nullptr && !call->callee.empty()) {
            APValue localVal;
            DeclRefExpr tmpRef;
            tmpRef.name = call->callee;
            tmpRef.richType = call->richType;
            if (evalExpr(&tmpRef, frame, localVal) && localVal.kind == APValueKind::Pointer
                && localVal.isFunctionPtr && localVal.fnTarget != nullptr) {
                fn = localVal.fnTarget;
            }
        }
        if (fn == nullptr) {
            return false;
        }
        if (fn->isConstructor) {
            const std::string& sName = fn->ownerStruct;
            const Type objT = sema_.resolveType(call->richType, sema_.activeNamespaces_);
            APValue objVal = initDefaultValue(objT, false);
            if (!sName.empty()) {
                objVal.dynamicStructName = sName;
            }
            const uint64_t tmpId = allocateObject(objVal, objT, false, false, false, false, frame.depth);
            ConstEvalLValue tmpLV { tmpId, { }, false };
            if (!evalCtor(fn, tmpLV, call->args, frame, false)) {
                objects_[tmpId].isAlive = false;
                return false;
            }
            outRet = std::move(objects_[tmpId].value);
            // [ISO/IEC 14882:2024 §11.9.3] Record temporary object ID for guaranteed copy elision.
            outRet.objectId = tmpId;
            objects_[tmpId].isAlive = false;
            return true;
        }
        const ConstEvalLValue* thisArg = (fn->isMemberMethod && !fn->isStatic && frame.thisLVal.has_value())
            ? &(*frame.thisLVal)
            : nullptr;
        return evalCall(fn, thisArg, call->args, frame, outRet, outRetLVal);
    }

    /**
     * @brief Execute a constexpr constructor on destination storage.
     * @param ctor Target constructor declaration.
     * @param dstLVal Target object lvalue under construction.
     * @param argExprs Caller argument expressions.
     * @param callerFrame Caller evaluation frame.
     * @param isBaseSubobject True when initializing a base slice inside a derived class.
     * @return True when constructor completes cleanly.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalCtor(
        FunctionDecl* ctor,
        const ConstEvalLValue& dstLVal,
        const std::vector<Expr*>& argExprs,
        EvalFrame& callerFrame,
        bool isBaseSubobject)
    {
        if (ctor == nullptr || callDepth_ >= kMaxCallDepth || !tick()) {
            return false;
        }
        if (!ctor->isConstexpr && !ctor->isConsteval && !ctor->isDefaulted) {
            return false;
        }
        if (ctor->isDeleted) {
            return false;
        }
        if (!ensureAnalyzed(ctor)) {
            return false;
        }
        if (argExprs.size() > ctor->params.size()) {
            return false;
        }

        const StructDecl* sd = findStruct(ctor->ownerStruct);
        if (dstLVal.objectId == 0 || dstLVal.objectId >= objects_.size() || !objects_[dstLVal.objectId].isAlive) {
            return false;
        }
        const bool wasConstructing = !constructingIds_.insert(dstLVal.objectId).second;
        struct ScopedConstructFlag {
            std::unordered_set<uint64_t>& set;
            uint64_t id;
            bool skip;
            ~ScopedConstructFlag()
            {
                if (!skip) {
                    set.erase(id);
                }
            }
        } constructGuard { constructingIds_, dstLVal.objectId, wasConstructing };

        if (!isBaseSubobject && sd != nullptr) {
            APValue* objPtr = nullptr;
            if (resolvePath(dstLVal, true, objPtr) && objPtr->kind == APValueKind::Struct) {
                objPtr->dynamicStructName = sd->qualifiedName;
            }
        }

        // Defaulted constructor with no body copies fields or zero-initializes.
        if (ctor->isDefaulted && ctor->body == nullptr) {
            if (argExprs.size() == 1 && sd != nullptr) {
                APValue rhs;
                if (!evalExpr(argExprs[0], callerFrame, rhs) || rhs.kind != APValueKind::Struct) {
                    return false;
                }
                APValue* dstPtr = nullptr;
                if (!resolvePath(dstLVal, true, dstPtr)) {
                    return false;
                }
                const std::string savedDyn = dstPtr->dynamicStructName;
                dstPtr->fields = rhs.fields;
                dstPtr->activeUnionMember = rhs.activeUnionMember;
                if (!savedDyn.empty()) {
                    dstPtr->dynamicStructName = savedDyn;
                }
                return true;
            }
            if (sd != nullptr) {
                EvalFrame defFrame;
                defFrame.depth = callerFrame.depth + 1;
                defFrame.thisLVal = dstLVal;
                defFrame.currentStructName = sd->qualifiedName;
                defFrame.scopeStack.emplace_back();
                for (const StructField& f : sd->fields) {
                    if (f.defaultInit != nullptr) {
                        APValue fv;
                        if (!evalFieldDefaultInit(f, defFrame, fv)) {
                            return false;
                        }
                        ConstEvalLValue fLV = dstLVal;
                        fLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, f.name });
                        if (!writeLValue(fLV, fv)) {
                            return false;
                        }
                    }
                }
                return destroyScope(defFrame.scopeStack.back(), defFrame);
            }
            return true;
        }

        EvalFrame ctorFrame;
        ctorFrame.depth = callerFrame.depth + 1;
        ctorFrame.thisLVal = dstLVal;
        ctorFrame.currentStructName = ctor->ownerStruct;
        ctorFrame.scopeStack.emplace_back();

        ++callDepth_;
        struct ScopedCallDepth {
            uint32_t& depth;
            ~ScopedCallDepth()
            {
                --depth;
            }
        } depthGuard { callDepth_ };

        for (size_t i = 0; i < ctor->params.size(); ++i) {
            const bool isDefaultArg = (i >= argExprs.size());
            Expr* argExpr = isDefaultArg ? ctor->params[i].defaultValue : argExprs[i];
            if (argExpr == nullptr) {
                return false;
            }
            const auto savedNs = sema_.activeNamespaces_;
            if (isDefaultArg && !ctor->scopeNamespaces.empty()) {
                sema_.activeNamespaces_ = ctor->scopeNamespaces;
            }
            struct RestoreNs {
                std::vector<std::string>& active;
                const std::vector<std::string>& saved;
                ~RestoreNs() { active = saved; }
            } nsGuard { sema_.activeNamespaces_, savedNs };
            if (ctor->params[i].richType.isReference || ctor->params[i].richType.isRvalueRef) {
                ConstEvalLValue argLV;
                if (!evalLValue(argExpr, callerFrame, argLV) && !materializeTemp(argExpr, callerFrame, argLV)) {
                    return false;
                }
                ctorFrame.refBindings[ctor->params[i].name] = argLV;
            } else {
                APValue argVal;
                if (!evalExpr(argExpr, callerFrame, argVal) || !convertAPValue(argVal, ctor->params[i].richType, argVal)) {
                    return false;
                }
                const uint64_t pid = allocateObject(argVal, ctor->params[i].richType, false, false, false, false, ctorFrame.depth);
                ctorFrame.localObjects[ctor->params[i].name] = pid;
                ctorFrame.scopeStack.back().push_back(pid);
            }
        }

        if (ctor->isDelegatingCtor && ctor->delegatingTargetDecl != nullptr) {
            std::vector<Expr*> delegArgs;
            for (const MemberInit& mi : ctor->memberInits) {
                delegArgs = !mi.args.empty() ? mi.args : (mi.value != nullptr ? std::vector<Expr*> { mi.value } : std::vector<Expr*> { });
                break;
            }
            if (!evalCtor(ctor->delegatingTargetDecl, dstLVal, delegArgs, ctorFrame, isBaseSubobject)) {
                return false;
            }
        } else {
            std::unordered_set<std::string> initializedMembers;
            for (const MemberInit& mi : ctor->memberInits) {
                // Check whether memberName names a base class constructor call.
                const StructDecl* baseMatch = nullptr;
                if (sd != nullptr) {
                    for (const BaseClassSpec& bs : sd->bases) {
                        const size_t sep = bs.baseName.rfind("::");
                        const std::string leaf = (sep == std::string::npos) ? bs.baseName : bs.baseName.substr(sep + 2);
                        if (bs.baseName == mi.memberName || leaf == mi.memberName) {
                            baseMatch = findStruct(bs.baseName);
                            break;
                        }
                    }
                }
                if (baseMatch != nullptr) {
                    const auto ovIt = sema_.overloads_.find(baseMatch->qualifiedName + "::__ctor");
                    FunctionDecl* chosenBaseCtor = nullptr;
                    const std::vector<Expr*> baseArgs = !mi.args.empty()
                        ? mi.args
                        : (mi.value != nullptr ? std::vector<Expr*> { mi.value } : std::vector<Expr*> { });
                    if (ovIt != sema_.overloads_.end()) {
                        for (const Sema::FunctionSignature& sig : ovIt->second) {
                            if (sig.decl != nullptr && !sig.decl->isDeleted && sig.decl->params.size() == baseArgs.size()) {
                                chosenBaseCtor = sig.decl;
                                break;
                            }
                        }
                    }
                    if (chosenBaseCtor != nullptr && !evalCtor(chosenBaseCtor, dstLVal, baseArgs, ctorFrame, true)) {
                        return false;
                    }
                    continue;
                }

                initializedMembers.insert(mi.memberName);
                ConstEvalLValue memLV = dstLVal;
                memLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, mi.memberName });

                Type fldType = Type::fromTypeKind(TypeKind::Int32);
                if (sd != nullptr) {
                    for (const StructField& sf : sd->fields) {
                        if (sf.name == mi.memberName) {
                            fldType = sf.type;
                            break;
                        }
                    }
                }
                if ((fldType.isReference || fldType.isRvalueRef) && mi.value != nullptr) {
                    ConstEvalLValue refLV;
                    if (!evalLValue(mi.value, ctorFrame, refLV)) {
                        return false;
                    }
                    APValue ptrV = APValue::makePointer(refLV.objectId, refLV.path, fldType);
                    stampGlobalPointer(ptrV);
                    if (!writeLValue(memLV, ptrV)) {
                        return false;
                    }
                    continue;
                }
                if (fldType.base == BaseTypeKind::Struct && !fldType.isPointer()) {
                    const std::vector<Expr*> memArgs = !mi.args.empty()
                        ? mi.args
                        : (mi.value != nullptr ? std::vector<Expr*> { mi.value } : std::vector<Expr*> { });
                    if (memArgs.size() == 1) {
                        APValue argV;
                        if (evalExpr(memArgs[0], ctorFrame, argV) && argV.kind == APValueKind::Struct) {
                            if (!writeLValue(memLV, argV)) {
                                return false;
                            }
                            continue;
                        }
                    }
                    if (const StructDecl* fsd = findStruct(fldType.structName); fsd != nullptr) {
                        const auto ovIt = sema_.overloads_.find(fsd->qualifiedName + "::__ctor");
                        FunctionDecl* fCtor = nullptr;
                        if (ovIt != sema_.overloads_.end()) {
                            for (const Sema::FunctionSignature& sig : ovIt->second) {
                                if (sig.decl != nullptr && !sig.decl->isDeleted && sig.decl->params.size() == memArgs.size()) {
                                    fCtor = sig.decl;
                                    break;
                                }
                            }
                        }
                        if (fCtor != nullptr) {
                            if (!evalCtor(fCtor, memLV, memArgs, ctorFrame, false)) {
                                return false;
                            }
                            continue;
                        }
                    }
                }
                if (fldType.isArray() && mi.args.empty()) {
                    APValue zeroV = initDefaultValue(fldType, true);
                    if (!writeLValue(memLV, zeroV)) {
                        return false;
                    }
                    continue;
                }
                if (mi.value != nullptr) {
                    APValue val;
                    if (!evalExpr(mi.value, ctorFrame, val) || !writeLValue(memLV, val)) {
                        return false;
                    }
                } else if (!mi.args.empty()) {
                    APValue val;
                    if (!evalExpr(mi.args[0], ctorFrame, val) || !writeLValue(memLV, val)) {
                        return false;
                    }
                } else {
                    APValue zeroV = initDefaultValue(fldType, true);
                    if (!writeLValue(memLV, zeroV)) {
                        return false;
                    }
                }
            }
            if (sd != nullptr) {
                for (size_t fi = sd->ownFieldStartIndex; fi < sd->ownFieldEndIndex && fi < sd->fields.size(); ++fi) {
                    const StructField& f = sd->fields[fi];
                    if (f.defaultInit != nullptr && !initializedMembers.contains(f.name)) {
                        APValue fv;
                        if (!evalFieldDefaultInit(f, ctorFrame, fv)) {
                            return false;
                        }
                        ConstEvalLValue memLV = dstLVal;
                        memLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, f.name });
                        if (!writeLValue(memLV, fv)) {
                            return false;
                        }
                    }
                }
            }
        }

        if (ctor->body != nullptr) {
            APValue dummyRet;
            ConstEvalLValue dummyRetLV;
            FlowState flow = FlowState::Normal;
            if (!evalStmt(ctor->body, ctorFrame, dummyRet, &dummyRetLV, flow, Type::fromTypeKind(TypeKind::Void))) {
                return false;
            }
        }
        return destroyScope(ctorFrame.scopeStack.back(), ctorFrame);
    }

    /**
     * @brief Execute a constexpr or consteval function or method body.
     * @param fn Target FunctionDecl pointer.
     * @param thisLVal Optional receiver object for non-static member calls.
     * @param argExprs Argument expression list.
     * @param callerFrame Active caller frame.
     * @param outRet Receives returned value.
     * @param outRetLVal Optional pointer receiving reference target on reference return.
     * @return True when function returns cleanly inside constant evaluation rules.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalCall(
        FunctionDecl* fn,
        const ConstEvalLValue* thisLVal,
        const std::vector<Expr*>& argExprs,
        EvalFrame& callerFrame,
        APValue& outRet,
        ConstEvalLValue* outRetLVal)
    {
        if (fn == nullptr || callDepth_ >= kMaxCallDepth || !tick()) {
            return false;
        }
        if (fn->isPureVirtual || fn->isDeleted || (!fn->isConstexpr && !fn->isConsteval && !fn->isDefaulted)) {
            return false;
        }
        if (!ensureAnalyzed(fn)) {
            return false;
        }
        if (argExprs.size() > fn->params.size()) {
            return false;
        }

        // Support defaulted copy/move assignment operator= without explicit AST body.
        if (fn->isDefaulted && fn->body == nullptr && fn->name == "operator="
            && thisLVal != nullptr && argExprs.size() == 1) {
            APValue rhs;
            if (!evalExpr(argExprs[0], callerFrame, rhs) || rhs.kind != APValueKind::Struct) {
                return false;
            }
            APValue* dstPtr = nullptr;
            if (!resolvePath(*thisLVal, true, dstPtr)) {
                return false;
            }
            const std::string savedDyn = dstPtr->dynamicStructName;
            dstPtr->fields = rhs.fields;
            dstPtr->activeUnionMember = rhs.activeUnionMember;
            if (!savedDyn.empty()) {
                dstPtr->dynamicStructName = savedDyn;
            }
            if ((fn->returnRichType.isReference || fn->returnRichType.isRvalueRef) && outRetLVal != nullptr) {
                *outRetLVal = *thisLVal;
                outRet = APValue::makePointer(thisLVal->objectId, thisLVal->path, fn->returnRichType);
            } else {
                outRet = APValue::makeVoid();
            }
            return true;
        }

        if (fn->body == nullptr) {
            return false;
        }

        EvalFrame calleeFrame;
        calleeFrame.depth = callerFrame.depth + 1;
        calleeFrame.scopeStack.emplace_back();
        if (thisLVal != nullptr) {
            calleeFrame.thisLVal = *thisLVal;
            calleeFrame.currentStructName = fn->ownerStruct;
        }

        ++callDepth_;
        struct ScopedCallDepth {
            uint32_t& depth;
            ~ScopedCallDepth()
            {
                --depth;
            }
        } depthGuard { callDepth_ };

        for (size_t i = 0; i < fn->params.size(); ++i) {
            Expr* argExpr = (i < argExprs.size()) ? argExprs[i] : fn->params[i].defaultValue;
            if (argExpr == nullptr) {
                return false;
            }
            if (fn->params[i].richType.isReference || fn->params[i].richType.isRvalueRef) {
                ConstEvalLValue argLV;
                if (!evalLValue(argExpr, callerFrame, argLV) && !materializeTemp(argExpr, callerFrame, argLV)) {
                    return false;
                }
                calleeFrame.refBindings[fn->params[i].name] = argLV;
            } else {
                APValue argVal;
                if (!evalExpr(argExpr, callerFrame, argVal) || !convertAPValue(argVal, fn->params[i].richType, argVal)) {
                    return false;
                }
                const uint64_t pid = allocateObject(argVal, fn->params[i].richType, false, false, false, false, calleeFrame.depth);
                calleeFrame.localObjects[fn->params[i].name] = pid;
                calleeFrame.scopeStack.back().push_back(pid);
            }
        }

        const Type retType = sema_.resolveType(fn->returnRichType, fn->scopeNamespaces);
        FlowState flow = FlowState::Normal;
        if (!evalStmt(fn->body, calleeFrame, outRet, outRetLVal, flow, retType)) {
            return false;
        }
        const bool scopeOk = destroyScope(calleeFrame.scopeStack.back(), calleeFrame);
        calleeFrame.scopeStack.pop_back();
        if (!scopeOk) {
            return false;
        }

        if (flow != FlowState::Return) {
            if (retType.base == BaseTypeKind::Void && !retType.isPointer()) {
                outRet = APValue::makeVoid();
                return true;
            }
            return false;
        }
        if (retType.base == BaseTypeKind::Void && !retType.isPointer()) {
            outRet = APValue::makeVoid();
        }
        return true;
    }

    /**
     * @brief Execute a statement node inside a constexpr call frame.
     * @param stmt Target AST statement node.
     * @param frame Active evaluation frame.
     * @param outRet Receives function return value if a return executes.
     * @param outRetLVal Optional pointer receiving reference target on reference return.
     * @param flow Output control flow flag.
     * @param expectedRet Enclosing function return type.
     * @return True when statement execution obeys constant evaluation rules.
     * @satisfies REQ-CPP23-7.7-01
     */
    bool evalStmt(
        const Stmt* stmt,
        EvalFrame& frame,
        APValue& outRet,
        ConstEvalLValue* outRetLVal,
        FlowState& flow,
        const Type& expectedRet)
    {
        if (stmt == nullptr || !tick()) {
            return stmt == nullptr;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            frame.scopeStack.emplace_back();
            size_t idx = 0;
            while (idx < blk->statements.size()) {
                if (!evalStmt(blk->statements[idx], frame, outRet, outRetLVal, flow, expectedRet)) {
                    return false;
                }
                if (flow == FlowState::Goto) {
                    // [ISO/IEC 14882:2024 P2242R3] Resolve goto target labels in the active block.
                    size_t targetIdx = blk->statements.size();
                    for (size_t k = 0; k < blk->statements.size(); ++k) {
                        const Stmt* cur = blk->statements[k];
                        while (const auto* lbl = dynamic_cast<const LabelStmt*>(cur)) {
                            if (lbl->labelName == frame.gotoTarget) {
                                targetIdx = k;
                                break;
                            }
                            cur = lbl->stmt;
                        }
                        if (targetIdx < blk->statements.size()) {
                            break;
                        }
                    }
                    if (targetIdx < blk->statements.size()) {
                        if (!tick()) {
                            return false;
                        }
                        flow = FlowState::Normal;
                        frame.gotoTarget.clear();
                        idx = targetIdx;
                        continue;
                    }
                    const auto scopeIds = std::move(frame.scopeStack.back());
                    frame.scopeStack.pop_back();
                    return destroyScope(scopeIds, frame);
                }
                if (flow != FlowState::Normal) {
                    const auto scopeIds = std::move(frame.scopeStack.back());
                    frame.scopeStack.pop_back();
                    return destroyScope(scopeIds, frame);
                }
                ++idx;
            }
            const auto scopeIds = std::move(frame.scopeStack.back());
            frame.scopeStack.pop_back();
            return destroyScope(scopeIds, frame);
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            if ((vd->isStatic || vd->isThreadLocal) && !vd->isConstexpr) {
                // [ISO/IEC 14882:2024 P2647R1] Non-constexpr static/thread_local variables are invalid in constexpr evaluation.
                return false;
            }
            const Type declT = sema_.resolveType(vd->richType, sema_.activeNamespaces_);
            if (declT.isReference || declT.isRvalueRef) {
                if (vd->initializer == nullptr) {
                    return false;
                }
                ConstEvalLValue refLV;
                if (!evalLValue(vd->initializer, frame, refLV) && !materializeTemp(vd->initializer, frame, refLV)) {
                    return false;
                }
                frame.refBindings[vd->name] = refLV;
                return true;
            }
            if (declT.arrayLength > 0) {
                APValue arr = initDefaultValue(declT, !vd->initValues.empty() || vd->initializer != nullptr);
                for (size_t i = 0; i < vd->initValues.size() && i < arr.elements.size(); ++i) {
                    if (!evalExpr(vd->initValues[i], frame, arr.elements[i])) {
                        return false;
                    }
                }
                if (vd->initializer != nullptr && !evalExpr(vd->initializer, frame, arr)) {
                    return false;
                }
                const uint64_t oid = allocateObject(arr, declT, false, false, vd->isConstexpr || declT.isConst, false, frame.depth);
                frame.localObjects[vd->name] = oid;
                frame.scopeStack.back().push_back(oid);
                return true;
            }
            if (declT.base == BaseTypeKind::Struct && !declT.isPointer()) {
                const StructDecl* sd = findStruct(declT.structName);
                APValue objVal = initDefaultValue(declT, vd->initializer == nullptr && vd->resolvedDecl == nullptr && !vd->initValues.empty());
                const uint64_t oid = allocateObject(objVal, declT, false, false, vd->isConstexpr || declT.isConst, false, frame.depth);
                ConstEvalLValue objLV { oid, { }, false };
                bool initOk = true;
                if (vd->initializer != nullptr) {
                    if (vd->resolvedDecl != nullptr && vd->resolvedDecl->isConstructor) {
                        initOk = evalCtor(vd->resolvedDecl, objLV, { vd->initializer }, frame, false);
                    } else {
                        APValue rhs;
                        initOk = evalExpr(vd->initializer, frame, rhs);
                        if (initOk) {
                            if (rhs.kind == APValueKind::Struct) {
                                const uint64_t srcId = rhs.objectId;
                                objects_[oid].value = std::move(rhs);
                                if (srcId != 0) {
                                    rebindPrvalueSelfPointers(objects_[oid].value, srcId, oid);
                                    objects_[oid].value.objectId = 0;
                                }
                            } else if (vd->resolvedDecl != nullptr) {
                                initOk = evalCtor(vd->resolvedDecl, objLV, { vd->initializer }, frame, false);
                            } else {
                                initOk = false;
                            }
                        }
                    }
                } else if (vd->resolvedDecl != nullptr) {
                    initOk = evalCtor(vd->resolvedDecl, objLV, vd->initValues, frame, false);
                } else if (!vd->initValues.empty()) {
                    APValue initStruct = objects_[oid].value;
                    initOk = applyAggregateInit(sd, declT, vd->initValues, frame, initStruct);
                    if (initOk) {
                        objects_[oid].value = std::move(initStruct);
                    }
                } else {
                    if (FunctionDecl* defCtor = findDefaultCtor(sd); defCtor != nullptr) {
                        initOk = evalCtor(defCtor, objLV, { }, frame, false);
                    } else if (sd != nullptr && (sd->defaultCtorDeleted || sd->hasUserDeclaredCtor)) {
                        initOk = false;
                    } else if (sd != nullptr) {
                        constructingIds_.insert(oid);
                        APValue initStruct = objects_[oid].value;
                        initOk = applyDefaultMemberInits(declT, initStruct, frame, 0, &objLV);
                        if (initOk) {
                            objects_[oid].value = std::move(initStruct);
                        }
                        constructingIds_.erase(oid);
                    }
                }
                if (!initOk) {
                    return false;
                }
                frame.localObjects[vd->name] = oid;
                frame.scopeStack.back().push_back(oid);
                return true;
            }
            APValue initVal = initDefaultValue(declT, false);
            if (vd->initializer != nullptr) {
                if (!evalExpr(vd->initializer, frame, initVal) || !convertAPValue(initVal, declT, initVal)) {
                    return false;
                }
            } else if (!vd->initValues.empty()) {
                if (!evalExpr(vd->initValues[0], frame, initVal) || !convertAPValue(initVal, declT, initVal)) {
                    return false;
                }
            }
            const uint64_t oid = allocateObject(
                std::move(initVal),
                declT,
                false,
                false,
                vd->isConstexpr || declT.isConst,
                false,
                frame.depth);
            frame.localObjects[vd->name] = oid;
            frame.scopeStack.back().push_back(oid);
            return true;
        }
        if (const auto* rs = dynamic_cast<const ReturnStmt*>(stmt)) {
            if (expectedRet.isReference || expectedRet.isRvalueRef) {
                if (rs->value == nullptr) {
                    return false;
                }
                ConstEvalLValue lv;
                if (!evalLValue(rs->value, frame, lv)) {
                    return false;
                }
                if (outRetLVal != nullptr) {
                    *outRetLVal = lv;
                }
                outRet = APValue::makePointer(lv.objectId, lv.path, expectedRet);
                flow = FlowState::Return;
                return true;
            }
            if (rs->value != nullptr) {
                if (!evalExpr(rs->value, frame, outRet) || !convertAPValue(outRet, expectedRet, outRet)) {
                    return false;
                }
            } else {
                outRet = APValue::makeVoid();
            }
            flow = FlowState::Return;
            return true;
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            if (es->expr == nullptr) {
                return true;
            }
            APValue dummy;
            if (!evalExpr(es->expr, frame, dummy)) {
                return false;
            }
            if (dummy.kind == APValueKind::Struct && isPrvalueExpr(es->expr)) {
                const uint64_t tmpId = allocateObject(dummy, dummy.valueType, false, false, false, false, frame.depth);
                return destroyObject(tmpId, frame);
            }
            return true;
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            frame.scopeStack.emplace_back();
            if (ifs->init != nullptr && !evalStmt(ifs->init, frame, outRet, outRetLVal, flow, expectedRet)) {
                const auto ids = std::move(frame.scopeStack.back());
                frame.scopeStack.pop_back();
                destroyScope(ids, frame);
                return false;
            }
            APValue condVal;
            bool condBool = false;
            const bool condOk = evalExpr(ifs->condition, frame, condVal) && condVal.toBool(condBool);
            bool branchOk = condOk;
            if (condOk) {
                if (condBool) {
                    branchOk = evalStmt(ifs->thenBranch, frame, outRet, outRetLVal, flow, expectedRet);
                } else if (ifs->elseBranch != nullptr) {
                    branchOk = evalStmt(ifs->elseBranch, frame, outRet, outRetLVal, flow, expectedRet);
                }
            }
            const auto ids = std::move(frame.scopeStack.back());
            frame.scopeStack.pop_back();
            return destroyScope(ids, frame) && branchOk;
        }
        if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt)) {
            const Stmt* chosen = ic->isNegated ? ic->runtimeBranch : ic->constevalBranch;
            return chosen == nullptr || evalStmt(chosen, frame, outRet, outRetLVal, flow, expectedRet);
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            while (true) {
                if (!tick()) {
                    return false;
                }
                APValue condV;
                bool condB = false;
                if (!evalExpr(ws->condition, frame, condV) || !condV.toBool(condB)) {
                    return false;
                }
                if (!condB) {
                    break;
                }
                if (!evalStmt(ws->body, frame, outRet, outRetLVal, flow, expectedRet)) {
                    return false;
                }
                if (flow == FlowState::Return) {
                    return true;
                }
                if (flow == FlowState::Break) {
                    flow = FlowState::Normal;
                    break;
                }
                flow = FlowState::Normal;
            }
            return true;
        }
        if (const auto* dws = dynamic_cast<const DoWhileStmt*>(stmt)) {
            while (true) {
                if (!tick()) {
                    return false;
                }
                if (!evalStmt(dws->body, frame, outRet, outRetLVal, flow, expectedRet)) {
                    return false;
                }
                if (flow == FlowState::Return) {
                    return true;
                }
                if (flow == FlowState::Break) {
                    flow = FlowState::Normal;
                    break;
                }
                flow = FlowState::Normal;
                APValue condV;
                bool condB = false;
                if (!evalExpr(dws->condition, frame, condV) || !condV.toBool(condB)) {
                    return false;
                }
                if (!condB) {
                    break;
                }
            }
            return true;
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            frame.scopeStack.emplace_back();
            bool ok = true;
            if (fs->init != nullptr) {
                ok = evalStmt(fs->init, frame, outRet, outRetLVal, flow, expectedRet);
            }
            while (ok && flow == FlowState::Normal) {
                if (!tick()) {
                    ok = false;
                    break;
                }
                if (fs->condition != nullptr) {
                    APValue condV;
                    bool condB = false;
                    if (!evalExpr(fs->condition, frame, condV) || !condV.toBool(condB)) {
                        ok = false;
                        break;
                    }
                    if (!condB) {
                        break;
                    }
                }
                if (!evalStmt(fs->body, frame, outRet, outRetLVal, flow, expectedRet)) {
                    ok = false;
                    break;
                }
                if (flow == FlowState::Return) {
                    break;
                }
                if (flow == FlowState::Break) {
                    flow = FlowState::Normal;
                    break;
                }
                flow = FlowState::Normal;
                if (fs->increment != nullptr) {
                    APValue dummy;
                    if (!evalExpr(fs->increment, frame, dummy)) {
                        ok = false;
                        break;
                    }
                }
            }
            const auto ids = std::move(frame.scopeStack.back());
            frame.scopeStack.pop_back();
            return destroyScope(ids, frame) && ok;
        }
        if (const auto* rfs = dynamic_cast<const RangeForStmt*>(stmt)) {
            frame.scopeStack.emplace_back();
            bool ok = true;
            if (rfs->init != nullptr && !evalStmt(rfs->init, frame, outRet, outRetLVal, flow, expectedRet)) {
                ok = false;
            }
            APValue beginPtr;
            APValue endPtr;
            if (ok) {
                ConstEvalLValue rangeLV;
                if (!evalLValue(rfs->rangeExpr, frame, rangeLV) && !materializeTemp(rfs->rangeExpr, frame, rangeLV)) {
                    ok = false;
                } else if (rfs->hasBeginEnd || rfs->hasDataSize) {
                    const std::string& bName = rfs->hasDataSize ? rfs->dataCallee : rfs->beginCallee;
                    const auto bit = sema_.functions_.find(bName);
                    if (bit == sema_.functions_.end() || !evalCall(bit->second.decl, &rangeLV, { }, frame, beginPtr, nullptr)) {
                        ok = false;
                    }
                    if (ok && rfs->hasDataSize) {
                        APValue sizeV;
                        const auto sit = sema_.functions_.find(rfs->sizeCallee);
                        if (sit == sema_.functions_.end() || !evalCall(sit->second.decl, &rangeLV, { }, frame, sizeV, nullptr)
                            || sizeV.kind != APValueKind::Int || !offsetPointer(beginPtr, sizeV.intVal, endPtr)) {
                            ok = false;
                        }
                    } else if (ok) {
                        const auto eit = sema_.functions_.find(rfs->endCallee);
                        if (eit == sema_.functions_.end() || !evalCall(eit->second.decl, &rangeLV, { }, frame, endPtr, nullptr)) {
                            ok = false;
                        }
                    }
                } else {
                    APValue rangeVal;
                    if (!readLValue(rangeLV, rangeVal) || rangeVal.kind != APValueKind::Array) {
                        ok = false;
                    } else {
                        Type ptrT = rfs->elemType;
                        ptrT.pointerDepth = 1;
                        auto bPath = rangeLV.path;
                        bPath.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
                        auto ePath = rangeLV.path;
                        ePath.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, rangeVal.elements.size(), "" });
                        beginPtr = APValue::makePointer(rangeLV.objectId, std::move(bPath), ptrT);
                        endPtr = APValue::makePointer(rangeLV.objectId, std::move(ePath), ptrT);
                    }
                }
            }
            APValue curPtr = beginPtr;
            while (ok && flow == FlowState::Normal) {
                APValue eqV;
                if (!applyBinaryValues(BinaryOp::Ne, curPtr, endPtr, Type::fromTypeKind(TypeKind::Bool), eqV) || eqV.intVal == 0) {
                    break;
                }
                ConstEvalLValue elemLV { curPtr.objectId, curPtr.path, false };
                frame.scopeStack.emplace_back();
                if (rfs->isRef) {
                    frame.refBindings[rfs->varName] = elemLV;
                } else {
                    APValue elemVal;
                    if (!readLValue(elemLV, elemVal)) {
                        ok = false;
                    } else {
                        const uint64_t vid = allocateObject(elemVal, rfs->varType, false, false, false, false, frame.depth);
                        frame.localObjects[rfs->varName] = vid;
                        frame.scopeStack.back().push_back(vid);
                    }
                }
                if (ok && !evalStmt(rfs->body, frame, outRet, outRetLVal, flow, expectedRet)) {
                    ok = false;
                }
                const auto iterIds = std::move(frame.scopeStack.back());
                frame.scopeStack.pop_back();
                if (!destroyScope(iterIds, frame)) {
                    ok = false;
                }
                if (!ok || flow == FlowState::Return) {
                    break;
                }
                if (flow == FlowState::Break) {
                    flow = FlowState::Normal;
                    break;
                }
                flow = FlowState::Normal;
                if (!offsetPointer(curPtr, 1, curPtr)) {
                    ok = false;
                    break;
                }
            }
            const auto ids = std::move(frame.scopeStack.back());
            frame.scopeStack.pop_back();
            return destroyScope(ids, frame) && ok;
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            frame.scopeStack.emplace_back();
            bool ok = true;
            if (sw->init != nullptr && !evalStmt(sw->init, frame, outRet, outRetLVal, flow, expectedRet)) {
                ok = false;
            }
            APValue condV;
            int64_t condInt = 0;
            if (ok && (!evalExpr(sw->condition, frame, condV) || !condV.toInt64(condInt))) {
                ok = false;
            }
            if (ok) {
                size_t matchIdx = sw->cases.size();
                size_t defaultIdx = sw->cases.size();
                for (size_t i = 0; i < sw->cases.size(); ++i) {
                    if (sw->cases[i].isDefault) {
                        defaultIdx = i;
                    } else if (sw->cases[i].evaluatedValue == condInt) {
                        matchIdx = i;
                        break;
                    }
                }
                if (matchIdx == sw->cases.size()) {
                    matchIdx = defaultIdx;
                }
                for (size_t i = matchIdx; i < sw->cases.size() && flow == FlowState::Normal; ++i) {
                    for (const Stmt* cs : sw->cases[i].body) {
                        if (!evalStmt(cs, frame, outRet, outRetLVal, flow, expectedRet)) {
                            ok = false;
                            break;
                        }
                        if (flow != FlowState::Normal) {
                            break;
                        }
                    }
                }
                if (flow == FlowState::Break) {
                    flow = FlowState::Normal;
                }
            }
            const auto ids = std::move(frame.scopeStack.back());
            frame.scopeStack.pop_back();
            return destroyScope(ids, frame) && ok;
        }
        if (const auto* sb = dynamic_cast<const StructuredBindingStmt*>(stmt)) {
            APValue srcV;
            if (!evalExpr(sb->initializer, frame, srcV)) {
                return false;
            }
            if (srcV.kind == APValueKind::Array) {
                for (size_t i = 0; i < sb->names.size() && i < srcV.elements.size(); ++i) {
                    const uint64_t oid = allocateObject(srcV.elements[i], srcV.elements[i].valueType, false, false, false, false, frame.depth);
                    frame.localObjects[sb->names[i]] = oid;
                    frame.scopeStack.back().push_back(oid);
                }
                return true;
            }
            if (srcV.kind == APValueKind::Struct) {
                if (const StructDecl* sd = findStruct(srcV.valueType.structName); sd != nullptr) {
                    for (size_t i = 0; i < sb->names.size() && i < sd->fields.size(); ++i) {
                        const auto fit = srcV.fields.find(sd->fields[i].name);
                        if (fit == srcV.fields.end()) {
                            return false;
                        }
                        const uint64_t oid = allocateObject(fit->second, sd->fields[i].type, false, false, false, false, frame.depth);
                        frame.localObjects[sb->names[i]] = oid;
                        frame.scopeStack.back().push_back(oid);
                    }
                    return true;
                }
            }
            return false;
        }
        if (const auto* gs = dynamic_cast<const GotoStmt*>(stmt)) {
            flow = FlowState::Goto;
            frame.gotoTarget = gs->targetLabel;
            return true;
        }
        if (const auto* lbl = dynamic_cast<const LabelStmt*>(stmt)) {
            // [ISO/IEC 14882:2024 P2242R3] Labels are permitted in constexpr functions; evaluate body statement.
            return evalStmt(lbl->stmt, frame, outRet, outRetLVal, flow, expectedRet);
        }
        if (const auto* sa = dynamic_cast<const StaticAssertDecl*>(stmt)) {
            APValue condV;
            bool b = false;
            return evalExpr(sa->condition, frame, condV) && condV.toBool(b) && b;
        }
        if (const auto* as = dynamic_cast<const AssumeStmt*>(stmt)) {
            APValue condV;
            bool b = false;
            return evalExpr(as->condition, frame, condV) && condV.toBool(b) && b;
        }
        if (dynamic_cast<const UsingDecl*>(stmt) != nullptr) {
            return true;
        }
        if (dynamic_cast<const BreakStmt*>(stmt) != nullptr) {
            flow = FlowState::Break;
            return true;
        }
        if (dynamic_cast<const ContinueStmt*>(stmt) != nullptr) {
            flow = FlowState::Continue;
            return true;
        }
        return false;
    }

    Sema& sema_; ///< Owning semantic analyzer context.
    std::vector<ConstEvalObject> objects_; ///< Allocated object table indexed by non-zero object ID.
    uint64_t steps_ { 0 }; ///< Total interpreter steps consumed during this run.
    uint32_t callDepth_ { 0 }; ///< Current constexpr function/ctor call nesting depth.
    std::unordered_set<uint64_t> constructingIds_; ///< Objects inside active constructor execution.
    std::unordered_map<std::string, uint64_t> globalObjectIds_; ///< Materialized global object cache.
    std::unordered_map<std::string, uint64_t> stringLiteralIds_; ///< Materialized string literal cache.
};

bool Sema::evalConstValue(
    Expr* expr,
    APValue& outValue,
    const std::unordered_map<std::string, int64_t>* env)
{
    ConstEvalVM vm(*this);
    return vm.evalTopLevel(expr, outValue, env);
}

bool Sema::evalConstVarInit(
    const Type& varType,
    Expr* initializer,
    const std::vector<Expr*>& initValues,
    FunctionDecl* ctorDecl,
    APValue& outValue,
    bool zeroInitDefault)
{
    ConstEvalVM vm(*this);
    return vm.evalVarInit(varType, initializer, initValues, ctorDecl, outValue, zeroInitDefault);
}

bool Sema::evalConstExpr(
    Expr* expr,
    int64_t& outValue,
    const std::unordered_map<std::string, int64_t>* env)
{
    APValue val;
    if (!evalConstValue(expr, val, env)) {
        return false;
    }
    return val.toInt64(outValue);
}

} // namespace compiler
