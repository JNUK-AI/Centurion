/**
 * @file Type.hpp
 * @brief Rich C++23 scalar, pointer, reference, array, enum, and struct types.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace compiler {

struct Expr;

/**
 * @brief Compact index identifying an interned node in TypeSystem.
 */
using TypeId = uint32_t;

/**
 * @brief Sentinel value denoting an uninitialized or invalid TypeId.
 */
inline constexpr TypeId kInvalidTypeId = 0;

/**
 * @brief Orthogonal cv-qualifiers applied to a QualType.
 */
struct CVQualifiers {
    bool isConst { false }; ///< Const qualification flag.
    bool isVolatile { false }; ///< Volatile qualification flag.

    /**
     * @brief Check if neither const nor volatile is set.
     * @return True when both qualifier flags are false.
     */
    bool empty() const
    {
        return !isConst && !isVolatile;
    }

    /**
     * @brief Combine this qualifier set with another qualifier set.
     * @param other Qualifiers to merge.
     * @return Union of both qualifier sets.
     */
    CVQualifiers merge(const CVQualifiers& other) const
    {
        return CVQualifiers { isConst || other.isConst, isVolatile || other.isVolatile };
    }

    /**
     * @brief Compare two CVQualifiers values for equality.
     * @param other Right-hand qualifier set.
     * @return True when both flags match.
     */
    bool operator==(const CVQualifiers& other) const = default;
};

/**
 * @brief Compact descriptor pairing a canonical TypeId with cv-qualifiers.
 */
struct QualType {
    TypeId id { kInvalidTypeId }; ///< Interned TypeSystem node index.
    CVQualifiers quals; ///< Top-level const and volatile qualifiers.

    /**
     * @brief Check if this descriptor references a valid TypeSystem node.
     * @return True when id is not kInvalidTypeId.
     */
    bool isValid() const
    {
        return id != kInvalidTypeId;
    }

    /**
     * @brief Return a copy with const qualification enabled.
     * @return Qualified QualType descriptor.
     */
    QualType withConst() const
    {
        QualType copy = *this;
        copy.quals.isConst = true;
        return copy;
    }

    /**
     * @brief Return a copy with volatile qualification enabled.
     * @return Qualified QualType descriptor.
     */
    QualType withVolatile() const
    {
        QualType copy = *this;
        copy.quals.isVolatile = true;
        return copy;
    }

    /**
     * @brief Return a copy with top-level cv-qualifiers cleared.
     * @return Unqualified QualType descriptor.
     */
    QualType unqualified() const
    {
        return QualType { id, CVQualifiers { } };
    }

    /**
     * @brief Compare two QualType descriptors for canonical equality.
     * @param other Right-hand QualType.
     * @return True when both id and qualifiers match.
     */
    bool operator==(const QualType& other) const = default;
};

/**
 * @brief Fundamental built-in C++23 scalar and void types.
 */
enum class BuiltinTypeKind {
    Void, ///< Void type.
    Bool, ///< Boolean type.
    Char, ///< Plain char type.
    SignedChar, ///< Explicit signed char type.
    UnsignedChar, ///< Explicit unsigned char type.
    Char8, ///< UTF-8 character type char8_t.
    Char16, ///< UTF-16 character type char16_t.
    Char32, ///< UTF-32 character type char32_t.
    Wchar, ///< Wide character type wchar_t.
    Short, ///< Signed short integer.
    UShort, ///< Unsigned short integer.
    Int, ///< Signed 32-bit int.
    UInt, ///< Unsigned 32-bit int.
    Long, ///< Signed 64-bit long (LP64).
    ULong, ///< Unsigned 64-bit long (LP64).
    LongLong, ///< Signed 64-bit long long.
    ULongLong, ///< Unsigned 64-bit long long.
    Float32, ///< IEEE-754 single-precision float.
    Float64, ///< IEEE-754 double-precision double.
    LongDouble, ///< Extended-precision long double (16 bytes on SysV AMD64).
    NullPtr ///< Null pointer literal type std::nullptr_t.
};

/**
 * @brief Member function ref-qualifier kind.
 */
enum class RefQualifier {
    None, ///< No ref-qualifier present.
    LValue, ///< Lvalue ref-qualifier '&'.
    RValue ///< Rvalue ref-qualifier '&&'.
};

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
 * @brief Fundamental base type kinds in the C++23 type system.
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
    Auto, ///< Deduced auto placeholder type.
    Char8, ///< UTF-8 character type char8_t (1 byte unsigned).
    Char16, ///< UTF-16 character type char16_t (2 bytes unsigned).
    Char32, ///< UTF-32 character type char32_t (4 bytes unsigned).
    Wchar, ///< Wide character type wchar_t (4 bytes signed on LP64).
    LongDouble, ///< Extended floating-point long double (16 bytes on SysV AMD64).
    Function, ///< Function type stored in canonical TypeSystem.
    MemberPointer ///< Pointer-to-member type stored in canonical TypeSystem.
};

/**
 * @brief Complete qualified type descriptor under LP64 rules.
 */
struct Type {
    BaseTypeKind base { BaseTypeKind::Int32 }; ///< Fundamental base type kind.
    bool isLongLong { false }; ///< True specifically for long long and unsigned long long.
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
    Expr* arrayLengthExpr { nullptr }; ///< Optional unevaluated constant-expression array bound.
    Expr* nonTypeExpr { nullptr }; ///< Optional non-type template argument expression AST node.
    bool hasConstVal { false }; ///< True when carrying a constant integer non-type template argument.
    int64_t constVal { 0 }; ///< Constant integer value for non-type template arguments.
    QualType canonicalType; ///< Canonical recursive TypeSystem descriptor when interned.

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
        if (pointerDepth > 0 || isReference || base == BaseTypeKind::NullPtr
            || base == BaseTypeKind::Function || base == BaseTypeKind::MemberPointer) {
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
        case BaseTypeKind::LongDouble:
            return TypeKind::Float64;
        default:
            return TypeKind::Int32;
        }
    }

    /**
     * @brief Return scalar or pointer storage size in bytes under LP64.
     * @return Byte size (1, 2, 4, 8, or 16; 0 for Void).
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
        case BaseTypeKind::Char8:
            return 1;
        case BaseTypeKind::Int16:
        case BaseTypeKind::UInt16:
        case BaseTypeKind::Char16:
            return 2;
        case BaseTypeKind::Int32:
        case BaseTypeKind::UInt32:
        case BaseTypeKind::Float32:
        case BaseTypeKind::Enum:
        case BaseTypeKind::Char32:
        case BaseTypeKind::Wchar:
            return 4;
        case BaseTypeKind::Int64:
        case BaseTypeKind::UInt64:
        case BaseTypeKind::Float64:
        case BaseTypeKind::Function:
        case BaseTypeKind::MemberPointer:
            return 8;
        case BaseTypeKind::LongDouble:
            return 16;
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
     * @return True for signed integer and wide character values.
     */
    bool isSigned() const
    {
        if (pointerDepth > 0 || isReference || arrayLength > 0) {
            return false;
        }
        return base == BaseTypeKind::Int8 || base == BaseTypeKind::Int16 || base == BaseTypeKind::Int32
            || base == BaseTypeKind::Int64 || base == BaseTypeKind::Wchar;
    }

    /**
     * @brief Check if this type is an unsigned scalar integer.
     * @return True for unsigned integer and UTF character values.
     */
    bool isUnsigned() const
    {
        if (pointerDepth > 0 || isReference || arrayLength > 0) {
            return false;
        }
        return base == BaseTypeKind::UInt8 || base == BaseTypeKind::UInt16 || base == BaseTypeKind::UInt32
            || base == BaseTypeKind::UInt64 || base == BaseTypeKind::Char8
            || base == BaseTypeKind::Char16 || base == BaseTypeKind::Char32;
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
     * @return True for float, double, and long double types.
     */
    bool isFloatingPoint() const
    {
        return pointerDepth == 0 && !isReference && arrayLength == 0
            && (base == BaseTypeKind::Float32 || base == BaseTypeKind::Float64 || base == BaseTypeKind::LongDouble);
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
     * @return True when all structural fields match.
     */
    bool operator==(const Type& other) const
    {
        return base == other.base && isLongLong == other.isLongLong && pointerDepth == other.pointerDepth && isReference == other.isReference
            && isRvalueRef == other.isRvalueRef && isConst == other.isConst && isVolatile == other.isVolatile
            && isPointeeConst == other.isPointeeConst && isPointeeVolatile == other.isPointeeVolatile
            && structName == other.structName && memberTypeName == other.memberTypeName
            && templateArgs == other.templateArgs && hasTemplateArgs == other.hasTemplateArgs
            && isPackExpansion == other.isPackExpansion && arrayLength == other.arrayLength
            && arrayLengthParam == other.arrayLengthParam;
    }
};

} // namespace compiler
