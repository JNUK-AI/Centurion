/**
 * @file ConstEval.hpp
 * @brief Object-model value representation for C++23 constexpr and consteval evaluation.
 */
#pragma once

#include "compiler/parse/AST.hpp"
#include "compiler/parse/Type.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace compiler::sema {

/**
 * @brief Discriminator for compile-time object and scalar values.
 * @satisfies REQ-CPP23-7.7-01-L01
 */
enum class APValueKind {
    Uninitialized, ///< Value has not received an initialisation write.
    Void, ///< Empty void result.
    Int, ///< Signed, unsigned, character, enum, or boolean integer value.
    Float, ///< IEEE-754 float or double constant value.
    Pointer, ///< Null, function, or subobject path pointer.
    MemberPointer, ///< Pointer to a class non-static data member.
    Array, ///< Fixed or dynamic array value sequence.
    Struct ///< Struct, class, union, or lambda closure aggregate.
};

/**
 * @brief Subobject projection step kind inside a ConstEval object path.
 * @satisfies REQ-CPP23-7.7-01-L01
 */
enum class SubobjectStepKind {
    ArrayIndex, ///< Indexing into an array element.
    Field, ///< Selecting a non-static member field or union member.
    Base ///< Selecting a base class subobject slice.
};

/**
 * @brief Single step in an object subobject address path.
 * @satisfies REQ-CPP23-7.7-01-L01
 */
struct SubobjectStep {
    SubobjectStepKind kind { SubobjectStepKind::ArrayIndex }; ///< Step projection kind.
    uint64_t index { 0 }; ///< Zero-based element index when kind is ArrayIndex.
    std::string fieldName; ///< Member name when kind is Field or Base.

    /**
     * @brief Compare two subobject steps for path equality.
     * @param other Right-hand subobject step.
     * @return True when both steps select the same subobject.
     * @satisfies REQ-CPP23-7.7-01-L01
     */
    bool operator==(const SubobjectStep& other) const
    {
        return (kind == other.kind) && (index == other.index) && (fieldName == other.fieldName);
    }
};

/**
 * @brief Unified compile-time value representation for the ConstEval VM.
 * @satisfies REQ-CPP23-7.7-01-L01
 */
struct APValue {
    APValueKind kind { APValueKind::Uninitialized }; ///< Active value category.
    int64_t intVal { 0 }; ///< Integer or boolean payload.
    bool isUnsigned { false }; ///< True for unsigned integer values.
    uint8_t bitWidth { 64 }; ///< Storage bit width (1, 8, 16, 32, or 64).
    double floatVal { 0.0 }; ///< IEEE-754 floating-point payload.
    bool isFloat32 { false }; ///< True for single-precision float values.
    uint64_t objectId { 0 }; ///< Target object identifier (zero denotes null).
    std::string globalObjectName; ///< Canonical global key for cross-VM pointer identity.
    std::vector<SubobjectStep> path; ///< Subobject path inside target object.
    bool isFunctionPtr { false }; ///< True when Pointer targets a function.
    compiler::parse::FunctionDecl* fnTarget { nullptr }; ///< Target function when isFunctionPtr is true.
    std::string memberOwner; ///< Owning class name for MemberPointer values.
    std::string memberName; ///< Target member name for MemberPointer (empty for null).
    std::vector<APValue> elements; ///< Array element values.
    std::string dynamicStructName; ///< Most-derived dynamic class name for virtual dispatch.
    bool isUnion { false }; ///< True when Struct value represents a union.
    std::string activeUnionMember; ///< Active union field name for lifetime checks.
#if defined(__ESBMC__)
    std::vector<std::pair<std::string, APValue*>> fields; ///< ESBMC-safe field map placeholder.
#else
    std::unordered_map<std::string, APValue> fields; ///< Struct or union member values.
#endif
    compiler::parse::Type valueType; ///< Resolved C++23 type descriptor for this value.

    /**
     * @brief Create an uninitialized value sentinel.
     * @return Uninitialized APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L01
     */
    static APValue makeUninitialized()
    {
        APValue v;
        v.valueType.base = compiler::parse::BaseTypeKind::Void;
        return v;
    }

    /**
     * @brief Create a void result value.
     * @return Void APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L01
     */
    static APValue makeVoid()
    {
        APValue v;
        v.kind      = APValueKind::Void;
        v.valueType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        return v;
    }

    /**
     * @brief Create an integer constant value with width masking.
     * @param val Signed or bit-pattern value.
     * @param isUns True for unsigned arithmetic semantics.
     * @param bits Storage bit width.
     * @param ty Resolved integer type.
     * @return Integer APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L02
     */
    static APValue makeInt(int64_t val, bool isUns, uint8_t bits, const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind       = APValueKind::Int;
        v.isUnsigned = isUns;
        v.bitWidth   = bits;
        if (bits == 1) {
            v.intVal = (val != 0) ? 1 : 0;
        } else if (bits == 8) {
            v.intVal = isUns ? static_cast<int64_t>(static_cast<uint8_t>(val))
                             : static_cast<int64_t>(static_cast<int8_t>(val));
        } else if (bits == 16) {
            v.intVal = isUns ? static_cast<int64_t>(static_cast<uint16_t>(val))
                             : static_cast<int64_t>(static_cast<int16_t>(val));
        } else if (bits == 32) {
            v.intVal = isUns ? static_cast<int64_t>(static_cast<uint32_t>(val))
                             : static_cast<int64_t>(static_cast<int32_t>(val));
        } else {
            v.intVal = val;
        }
        v.valueType = ty;
        return v;
    }

    /**
     * @brief Create a boolean APValue.
     * @param flag Boolean value.
     * @return Boolean Int APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L02
     */
    static APValue makeBool(bool flag)
    {
        return makeInt(flag ? 1 : 0, true, 1, compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool));
    }

    /**
     * @brief Create an IEEE-754 floating-point APValue.
     * @param val Numeric value.
     * @param single True for 32-bit float precision.
     * @param ty Resolved floating-point type.
     * @return Float APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L02
     */
    static APValue makeFloat(double val, bool single, const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind      = APValueKind::Float;
        v.isFloat32 = single;
        v.floatVal  = single ? static_cast<double>(static_cast<float>(val)) : val;
        v.valueType = ty;
        return v;
    }

    /**
     * @brief Create a null pointer APValue.
     * @param ty Pointer or nullptr_t type.
     * @return Null Pointer APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L02
     */
    static APValue makeNullPtr(const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind      = APValueKind::Pointer;
        v.objectId  = 0;
        v.valueType = ty;
        return v;
    }

    /**
     * @brief Create a subobject pointer APValue.
     * @param objId Target object identifier.
     * @param subPath Subobject path steps inside target object.
     * @param ty Pointer type.
     * @return Pointer APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L02
     */
    static APValue makePointer(uint64_t objId, std::vector<SubobjectStep> subPath, const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind      = APValueKind::Pointer;
        v.objectId  = objId;
        v.path      = std::move(subPath);
        v.valueType = ty;
        return v;
    }

    /**
     * @brief Create a function pointer APValue.
     * @param fn Target FunctionDecl pointer, or nullptr for null function pointer.
     * @param ty Function pointer type.
     * @return Function Pointer APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L02
     */
    static APValue makeFuncPtr(compiler::parse::FunctionDecl* fn, const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind          = APValueKind::Pointer;
        v.isFunctionPtr = true;
#if defined(__ESBMC__)
        v.fnTarget = fn;
#else
        v.fnTarget = std::exchange(fn, nullptr);
#endif
        v.valueType = ty;
        return v;
    }

    /**
     * @brief Create a pointer-to-member APValue.
     * @param owner Owning class qualified name.
     * @param member Field name, or empty for null member pointer.
     * @param ty MemberPointer type.
     * @return MemberPointer APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L02
     */
    static APValue makeMemberPointer(std::string owner, std::string member, const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind        = APValueKind::MemberPointer;
        v.memberOwner = std::move(owner);
        v.memberName  = std::move(member);
        v.valueType   = ty;
        return v;
    }

    /**
     * @brief Create an array APValue from element values.
     * @param elems Ordered array element values.
     * @param ty Array type.
     * @return Array APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L03
     */
    static APValue makeArray(std::vector<APValue> elems, const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind      = APValueKind::Array;
        v.elements  = std::move(elems);
        v.valueType = ty;
        return v;
    }

    /**
     * @brief Create an empty struct or union APValue.
     * @param dynStruct Dynamic class qualified name.
     * @param unionFlag True for union aggregates.
     * @param ty Struct or union type.
     * @return Struct APValue instance.
     * @satisfies REQ-CPP23-7.7-01-L03
     */
    static APValue makeStruct(std::string dynStruct, bool unionFlag, const compiler::parse::Type& ty)
    {
        APValue v;
        v.kind              = APValueKind::Struct;
        v.dynamicStructName = std::move(dynStruct);
        v.isUnion           = unionFlag;
        v.valueType         = ty;
        return v;
    }

    /**
     * @brief Convert an integer value into a signed 64-bit integer.
     * @param out Receives signed 64-bit value when kind is Int.
     * @return True when kind is Int.
     * @satisfies REQ-CPP23-7.7-01-L03
     */
    bool toInt64(int64_t& out) const
    {
        if (kind != APValueKind::Int) {
            return false;
        }
        out = intVal;
        return true;
    }

    /**
     * @brief Convert scalar, float, pointer, or member-pointer values to bool.
     * @param out Receives boolean truth value.
     * @return True when conversion succeeds.
     * @satisfies REQ-CPP23-7.7-01-L03
     */
    bool toBool(bool& out) const
    {
        if (kind == APValueKind::Int) {
            out = (intVal != 0);
            return true;
        }
        if (kind == APValueKind::Float) {
            out = std::isnan(floatVal) || (floatVal < 0.0) || (floatVal > 0.0);
            return true;
        }
        if (kind == APValueKind::Pointer) {
            out = isFunctionPtr ? (fnTarget != nullptr) : (objectId != 0);
            return true;
        }
        if (kind == APValueKind::MemberPointer) {
            out = !memberName.empty();
            return true;
        }
        return false;
    }
};

/**
 * @brief Storage slot representing one automatic, static, or heap object during constant evaluation.
 * @satisfies REQ-CPP23-7.7-01-L03
 */
struct ConstEvalObject {
    uint64_t id { 0 }; ///< Unique non-zero object identifier.
    APValue value; ///< Stored value tree for this object.
    compiler::parse::Type declaredType; ///< Declared object or array type.
    bool isHeapAllocated { false }; ///< True when allocated by constexpr new or new[].
    bool isArrayAllocation { false }; ///< True when allocated by array new[].
    bool isAlive { true }; ///< False once scope exits or delete frees the object.
    bool isConst { false }; ///< True for top-level const or constexpr objects after construction.
    bool isGlobal { false }; ///< True for globals and string literals that can outlive calls.
    std::string globalName; ///< Canonical global key for cross-VM pointer identity.
    uint32_t frameDepth { 0 }; ///< Owning call frame depth for automatic variables.
};

/**
 * @brief Mutable designator addressing an object or subobject inside ConstEvalVM.
 * @satisfies REQ-CPP23-7.7-01-L03
 */
struct ConstEvalLValue {
    uint64_t objectId { 0 }; ///< Target object identifier (zero denotes null).
    std::vector<SubobjectStep> path; ///< Path from object root to addressed subobject.
    bool isConstAccess { false }; ///< True when accessed through a const path.
};

} // namespace compiler::sema
