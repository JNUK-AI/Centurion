/**
 * @file Type.hpp
 * @brief Rich C++23 scalar, pointer, reference, array, enum, and struct types.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace compiler {

/**
 * @brief Phase 0 scalar type kind retained for backward compatibility.
 */
enum class TypeKind {
    Void, ///< Void type.
    Bool, ///< Boolean type.
    Int32, ///< Signed 32-bit int type (LP64).
    Int64, ///< Signed 64-bit long type (LP64).
    Float32, ///< IEEE-754 single-precision float type.
    Float64 ///< IEEE-754 double-precision double type.
};

/**
 * @brief Fundamental base type kinds in the freestanding C++23 subset.
 */
enum class BaseTypeKind {
    Void, ///< Void type.
    Bool, ///< Boolean type (1 byte).
    Int8, ///< Signed 8-bit integer (signed char).
    UInt8, ///< Unsigned 8-bit integer (unsigned char).
    Int16, ///< Signed 16-bit integer (short).
    UInt16, ///< Unsigned 16-bit integer (unsigned short).
    Int32, ///< Signed 32-bit integer (int).
    UInt32, ///< Unsigned 32-bit integer (unsigned int).
    Int64, ///< Signed 64-bit integer (long).
    UInt64, ///< Unsigned 64-bit integer (unsigned long).
    Float32, ///< IEEE-754 32-bit float.
    Float64, ///< IEEE-754 64-bit double.
    NullPtr, ///< Null pointer type (std::nullptr_t).
    Struct, ///< Aggregate struct or class type.
    Enum, ///< Enumeration type.
    TemplateParam, ///< Uninstantiated template parameter placeholder.
    Auto ///< Deduced auto placeholder type.
};

/**
 * @brief Complete qualified type descriptor under LP64 rules.
 */
struct Type {
    BaseTypeKind base { BaseTypeKind::Int32 }; ///< Fundamental base type kind.
    uint8_t pointerDepth { 0 }; ///< Indirection depth (0 for value, >=1 for pointer).
    bool isReference { false }; ///< True for reference types T& or T&&.
    bool isRvalueRef { false }; ///< True specifically for rvalue reference T&&.
    bool isConst { false }; ///< Top-level const qualifier.
    bool isVolatile { false }; ///< Top-level volatile qualifier.
    bool isPointeeConst { false }; ///< Pointee const qualifier for pointers/references.
    bool isPointeeVolatile { false }; ///< Pointee volatile qualifier for MMIO pointers.
    std::string structName; ///< Qualified struct, enum, or template parameter name.
    std::string memberTypeName; ///< Optional nested member type alias name.
    std::vector<Type> templateArgs; ///< Template arguments when structName names a template.
    bool hasTemplateArgs { false }; ///< True when explicit template angle brackets appear.
    bool isPackExpansion { false }; ///< True when type pattern expands a parameter pack.
    uint64_t arrayLength { 0 }; ///< Non-zero fixed array element count.
    std::string arrayLengthParam; ///< Optional non-type template parameter name for array length.

    /**
     * @brief Convert a Phase 0 TypeKind into a full Type value.
     * @param kind Phase 0 TypeKind enumerator.
     * @return Equivalent Type descriptor.
     */
    static Type fromTypeKind(TypeKind kind)
    {
        Type t { };
        switch (kind) {
        case TypeKind::Void:
            t.base = BaseTypeKind::Void;
            break;
        case TypeKind::Bool:
            t.base = BaseTypeKind::Bool;
            break;
        case TypeKind::Int32:
            t.base = BaseTypeKind::Int32;
            break;
        case TypeKind::Int64:
            t.base = BaseTypeKind::Int64;
            break;
        case TypeKind::Float32:
            t.base = BaseTypeKind::Float32;
            break;
        case TypeKind::Float64:
            t.base = BaseTypeKind::Float64;
            break;
        }
        return t;
    }

    /**
     * @brief Map this Type back to the closest Phase 0 TypeKind.
     * @return Closest TypeKind enumerator.
     */
    TypeKind toTypeKind() const
    {
        if (pointerDepth > 0 || isReference || base == BaseTypeKind::NullPtr) {
            return TypeKind::Int64;
        }
        switch (base) {
        case BaseTypeKind::Void:
            return TypeKind::Void;
        case BaseTypeKind::Bool:
            return TypeKind::Bool;
        case BaseTypeKind::Int64:
        case BaseTypeKind::UInt64:
            return TypeKind::Int64;
        case BaseTypeKind::Float32:
            return TypeKind::Float32;
        case BaseTypeKind::Float64:
            return TypeKind::Float64;
        default:
            return TypeKind::Int32;
        }
    }

    /**
     * @brief Return scalar or pointer storage size in bytes under LP64.
     * @return Byte size (1, 2, 4, or 8; 0 for Void).
     */
    uint64_t scalarSizeBytes() const
    {
        if (pointerDepth > 0 || isReference || base == BaseTypeKind::NullPtr) {
            return 8;
        }
        switch (base) {
        case BaseTypeKind::Void:
            return 0;
        case BaseTypeKind::Bool:
        case BaseTypeKind::Int8:
        case BaseTypeKind::UInt8:
            return 1;
        case BaseTypeKind::Int16:
        case BaseTypeKind::UInt16:
            return 2;
        case BaseTypeKind::Int32:
        case BaseTypeKind::UInt32:
        case BaseTypeKind::Float32:
        case BaseTypeKind::Enum:
            return 4;
        case BaseTypeKind::Int64:
        case BaseTypeKind::UInt64:
        case BaseTypeKind::Float64:
            return 8;
        default:
            return 8;
        }
    }

    /**
     * @brief Return scalar or pointer alignment in bytes under LP64.
     * @return Alignment in bytes.
     */
    uint64_t scalarAlignBytes() const
    {
        const uint64_t sz = scalarSizeBytes();
        return sz == 0 ? 1 : sz;
    }

    /**
     * @brief Check if this type is a signed scalar integer.
     * @return True for signed 8/16/32/64-bit integer values.
     */
    bool isSigned() const
    {
        if (pointerDepth > 0 || isReference || arrayLength > 0) {
            return false;
        }
        return base == BaseTypeKind::Int8 || base == BaseTypeKind::Int16 || base == BaseTypeKind::Int32
            || base == BaseTypeKind::Int64;
    }

    /**
     * @brief Check if this type is an unsigned scalar integer or pointer.
     * @return True for unsigned 8/16/32/64-bit integer values.
     */
    bool isUnsigned() const
    {
        if (pointerDepth > 0 || isReference || arrayLength > 0) {
            return false;
        }
        return base == BaseTypeKind::UInt8 || base == BaseTypeKind::UInt16 || base == BaseTypeKind::UInt32
            || base == BaseTypeKind::UInt64;
    }

    /**
     * @brief Check if this type is any integral or boolean scalar.
     * @return True for bool and signed/unsigned integer types.
     */
    bool isIntegral() const
    {
        return pointerDepth == 0 && !isReference && arrayLength == 0
            && (base == BaseTypeKind::Bool || isSigned() || isUnsigned());
    }

    /**
     * @brief Check if this type is a floating-point scalar.
     * @return True for float and double types.
     */
    bool isFloatingPoint() const
    {
        return pointerDepth == 0 && !isReference && arrayLength == 0
            && (base == BaseTypeKind::Float32 || base == BaseTypeKind::Float64);
    }

    /**
     * @brief Check if this type is an integral or floating-point arithmetic type.
     * @return True for integral and floating-point scalar types.
     */
    bool isArithmetic() const
    {
        return isIntegral() || isFloatingPoint();
    }

    /**
     * @brief Check if this type is a pointer.
     * @return True when pointerDepth > 0.
     */
    bool isPointer() const
    {
        return pointerDepth > 0;
    }

    /**
     * @brief Check if this type is a fixed-length array.
     * @return True when arrayLength > 0.
     */
    bool isArray() const
    {
        return arrayLength > 0;
    }

    /**
     * @brief Compare two types for structural equality.
     * @param other Right-hand type.
     * @return True when all fields match.
     */
    bool operator==(const Type& other) const = default;
};

} // namespace compiler
