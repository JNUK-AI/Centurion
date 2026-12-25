/**
 * @file Type.hpp
 * @brief Rich C++23 scalar, pointer, reference, array, enum, and struct types.
 */
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace compiler::parse {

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
 * @satisfies REQ-CPP23-6.8-01-L01
 */
struct CVQualifiers {
    bool isConst { false }; ///< Const qualification flag.
    bool isVolatile { false }; ///< Volatile qualification flag.

    /**
     * @brief Check if neither const nor volatile is set.
     * @return True when both qualifier flags are false.
     * @satisfies REQ-CPP23-6.8-01-L01
     */
    bool empty() const
    {
        return !isConst && !isVolatile;
    }

    /**
     * @brief Combine this qualifier set with another qualifier set.
     * @param other Qualifiers to merge.
     * @return Union of both qualifier sets.
     * @satisfies REQ-CPP23-6.8-01-L01
     */
    CVQualifiers merge(const CVQualifiers& other) const
    {
        return CVQualifiers { isConst || other.isConst, isVolatile || other.isVolatile };
    }

    /**
     * @brief Compare two CVQualifiers values for equality.
     * @param other Right-hand qualifier set.
     * @return True when both flags match.
     * @satisfies REQ-CPP23-6.8-01-L01
     */
    bool operator==(const CVQualifiers& other) const
    {
        return (isConst == other.isConst) && (isVolatile == other.isVolatile);
    }
};

/**
 * @brief Compact descriptor pairing a canonical TypeId with cv-qualifiers.
 * @satisfies REQ-CPP23-6.8-01-L01
 */
struct QualType {
    TypeId id { kInvalidTypeId }; ///< Interned TypeSystem node index.
    CVQualifiers quals; ///< Top-level const and volatile qualifiers.

    /**
     * @brief Check if this descriptor references a valid TypeSystem node.
     * @return True when id is not kInvalidTypeId.
     * @satisfies REQ-CPP23-6.8-01-L01
     */
    bool isValid() const
    {
        return id != kInvalidTypeId;
    }

    /**
     * @brief Return a copy with const qualification enabled.
     * @return Qualified QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L01
     */
    QualType withConst() const
    {
        QualType copy      = *this;
        copy.quals.isConst = true;
        return copy;
    }

    /**
     * @brief Return a copy with volatile qualification enabled.
     * @return Qualified QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L02
     */
    QualType withVolatile() const
    {
        QualType copy         = *this;
        copy.quals.isVolatile = true;
        return copy;
    }

    /**
     * @brief Return a copy with top-level cv-qualifiers cleared.
     * @return Unqualified QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L02
     */
    QualType unqualified() const
    {
        return QualType { id, CVQualifiers {} };
    }

    /**
     * @brief Compare two QualType descriptors for canonical equality.
     * @param other Right-hand QualType.
     * @return True when both id and qualifiers match.
     * @satisfies REQ-CPP23-6.8-01-L02
     */
    bool operator==(const QualType& other) const
    {
        return (id == other.id) && (quals == other.quals);
    }
};

/**
 * @brief Fundamental built-in C++23 scalar and void types.
 * @satisfies REQ-CPP23-6.8-01-L02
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
 * @satisfies REQ-CPP23-6.8-01-L02
 */
enum class RefQualifier {
    None, ///< No ref-qualifier present.
    LValue, ///< Lvalue ref-qualifier '&'.
    RValue ///< Rvalue ref-qualifier '&&'.
};

/**
 * @brief Phase 0 scalar type kind retained for backward compatibility.
 * @satisfies REQ-CPP23-6.8-01-L02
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
 * @satisfies REQ-CPP23-6.8-01-L02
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
 * @satisfies REQ-CPP23-6.8-01-L03
 * @satisfies REQ-CPP23-6.5-02-L01
 */
struct Type {
    BaseTypeKind base { BaseTypeKind::Int32 }; ///< Fundamental base type kind.
    BaseTypeKind enumUnderlyingBase { BaseTypeKind::Int32 }; ///< Underlying scalar base type for BaseTypeKind::Enum.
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
    bool isUnboundedArray { false }; ///< True for unbounded array type T[].
    std::string arrayLengthParam; ///< Optional non-type template parameter name for array length.
    Expr* arrayLengthExpr { nullptr }; ///< Optional unevaluated constant-expression array bound.
    Expr* nonTypeExpr { nullptr }; ///< Optional non-type template argument expression AST node.
    Expr* decltypeExpr { nullptr }; ///< Unevaluated operand expression for decltype(expr).
    bool isDecltypeParenthesized { false }; ///< True when decltype operand was wrapped in extra parentheses.
    bool hasConstVal { false }; ///< True when carrying a constant integer non-type template argument.
    int64_t constVal { 0 }; ///< Constant integer value for non-type template arguments.
    bool isUnderlyingType { false }; ///< True when representing __underlying_type(T) before enum resolution.
    uint8_t elaboratedTag { 0 }; ///< Elaborated tag kind: 0=none, 1=struct/class, 2=union, 3=enum.
    QualType canonicalType; ///< Canonical recursive TypeSystem descriptor when interned.

    /**
     * @brief Convert a Phase 0 TypeKind into a full Type value.
     * @param kind Phase 0 TypeKind enumerator.
     * @return Equivalent Type descriptor.
     * @satisfies REQ-CPP23-6.8-01-L03
     */
    static Type fromTypeKind(TypeKind kind)
    {
        Type t {};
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
        default:
            break;
        }
        return t;
    }

    /**
     * @brief Map this Type back to the closest Phase 0 TypeKind.
     * @return Closest TypeKind enumerator.
     * @satisfies REQ-CPP23-6.8-01-L03
     */
    TypeKind toTypeKind() const
    {
        if ((pointerDepth > 0) || isReference) {
            return TypeKind::Int64;
        }
        if (base == BaseTypeKind::Enum) {
            return ((enumUnderlyingBase == BaseTypeKind::Int64) || (enumUnderlyingBase == BaseTypeKind::UInt64))
                ? TypeKind::Int64
                : TypeKind::Int32;
        }
        static constexpr std::array<TypeKind, 24> kKindMap = {
            TypeKind::Void, // Void
            TypeKind::Bool, // Bool
            TypeKind::Int32, // Int8
            TypeKind::Int32, // UInt8
            TypeKind::Int32, // Int16
            TypeKind::Int32, // UInt16
            TypeKind::Int32, // Int32
            TypeKind::Int32, // UInt32
            TypeKind::Int64, // Int64
            TypeKind::Int64, // UInt64
            TypeKind::Float32, // Float32
            TypeKind::Float64, // Float64
            TypeKind::Int64, // NullPtr
            TypeKind::Int32, // Struct
            TypeKind::Int32, // Enum
            TypeKind::Int32, // TemplateParam
            TypeKind::Int32, // Auto
            TypeKind::Int32, // Char8
            TypeKind::Int32, // Char16
            TypeKind::Int32, // Char32
            TypeKind::Int32, // Wchar
            TypeKind::Float64, // LongDouble
            TypeKind::Int64, // Function
            TypeKind::Int64, // MemberPointer
        };
        const size_t idx = static_cast<size_t>(base);
        return (idx < kKindMap.size()) ? kKindMap[idx] : TypeKind::Int32;
    }

    /**
     * @brief Return scalar or pointer storage size in bytes under LP64.
     * @return Byte size (1, 2, 4, 8, or 16; 0 for Void).
     * @satisfies REQ-CPP23-6.8-01-L03
     */
    uint64_t scalarSizeBytes() const
    {
        if ((pointerDepth > 0) || isReference) {
            return 8;
        }
        static constexpr std::array<uint64_t, 24> kSizeMap = {
            0, // Void
            1, // Bool
            1, // Int8
            1, // UInt8
            2, // Int16
            2, // UInt16
            4, // Int32
            4, // UInt32
            8, // Int64
            8, // UInt64
            4, // Float32
            8, // Float64
            8, // NullPtr
            8, // Struct
            8, // Enum
            8, // TemplateParam
            8, // Auto
            1, // Char8
            2, // Char16
            4, // Char32
            4, // Wchar
            16, // LongDouble
            8, // Function
            8, // MemberPointer
        };
        // [ISO/IEC 14882:2024 §9.7.1] Enumeration storage size matches its underlying integer type.
        const BaseTypeKind effective = (base == BaseTypeKind::Enum) ? enumUnderlyingBase : base;
        const size_t idx             = static_cast<size_t>(effective);
        return (idx < kSizeMap.size()) ? kSizeMap[idx] : 8;
    }

    /**
     * @brief Return scalar or pointer alignment in bytes under LP64.
     * @return Alignment in bytes.
     * @satisfies REQ-CPP23-6.8-01-L03
     */
    uint64_t scalarAlignBytes() const
    {
        const uint64_t sz = scalarSizeBytes();
        return sz == 0 ? 1 : sz;
    }

    /**
     * @brief Check if this type is a signed scalar integer.
     * @return True for signed integer and wide character values.
     * @satisfies REQ-CPP23-6.8-01-L03
     */
    bool isSigned() const
    {
        if ((pointerDepth > 0) || isReference || (arrayLength > 0)) {
            return false;
        }
        const BaseTypeKind eff = (base == BaseTypeKind::Enum) ? enumUnderlyingBase : base;
        return (eff == BaseTypeKind::Int8) || (eff == BaseTypeKind::Int16) || (eff == BaseTypeKind::Int32)
            || (eff == BaseTypeKind::Int64) || (eff == BaseTypeKind::Wchar);
    }

    /**
     * @brief Check if this type is an unsigned scalar integer.
     * @return True for unsigned integer and UTF character values.
     * @satisfies REQ-CPP23-6.8-01-L03
     */
    bool isUnsigned() const
    {
        if ((pointerDepth > 0) || isReference || (arrayLength > 0)) {
            return false;
        }
        const BaseTypeKind eff = (base == BaseTypeKind::Enum) ? enumUnderlyingBase : base;
        return (eff == BaseTypeKind::UInt8) || (eff == BaseTypeKind::UInt16) || (eff == BaseTypeKind::UInt32)
            || (eff == BaseTypeKind::UInt64) || (eff == BaseTypeKind::Char8) || (eff == BaseTypeKind::Char16)
            || (eff == BaseTypeKind::Char32);
    }

    /**
     * @brief Check if this type is any integral or boolean scalar.
     * @return True for bool and signed/unsigned integer types.
     * @satisfies REQ-CPP23-6.8-01-L04
     */
    bool isIntegral() const
    {
        return (pointerDepth == 0) && !isReference && (arrayLength == 0) && (base != BaseTypeKind::Enum)
            && ((base == BaseTypeKind::Bool) || isSigned() || isUnsigned());
    }

    /**
     * @brief Check if this type is a floating-point scalar.
     * @return True for float, double, and long double types.
     * @satisfies REQ-CPP23-6.8-01-L04
     */
    bool isFloatingPoint() const
    {
        return (pointerDepth == 0) && !isReference && (arrayLength == 0)
            && ((base == BaseTypeKind::Float32) || (base == BaseTypeKind::Float64)
                || (base == BaseTypeKind::LongDouble));
    }

    /**
     * @brief Check if this type is an integral or floating-point arithmetic type.
     * @return True for integral and floating-point scalar types.
     * @satisfies REQ-CPP23-6.8-01-L04
     */
    bool isArithmetic() const
    {
        return isIntegral() || isFloatingPoint();
    }

    /**
     * @brief Check if this type is a pointer.
     * @return True when pointerDepth > 0.
     * @satisfies REQ-CPP23-6.8-01-L04
     */
    bool isPointer() const
    {
        return pointerDepth > 0;
    }

    /**
     * @brief Check if this type is a fixed-length array.
     * @return True when arrayLength > 0.
     * @satisfies REQ-CPP23-6.8-01-L04
     */
    bool isArray() const
    {
        return arrayLength > 0;
    }

    /**
     * @brief Compare two types for structural equality.
     * @param other Right-hand type.
     * @return True when all structural fields match.
     * @satisfies REQ-CPP23-6.8-01-L04
     */
    bool operator==(const Type& other) const
    {
        const std::array<uint64_t, 14> lhsScalars = {
            static_cast<uint64_t>(base),
            static_cast<uint64_t>(isLongLong),
            static_cast<uint64_t>(pointerDepth),
            static_cast<uint64_t>(isReference),
            static_cast<uint64_t>(isRvalueRef),
            static_cast<uint64_t>(isConst),
            static_cast<uint64_t>(isVolatile),
            static_cast<uint64_t>(isPointeeConst),
            static_cast<uint64_t>(isPointeeVolatile),
            static_cast<uint64_t>(hasTemplateArgs),
            static_cast<uint64_t>(isPackExpansion),
            arrayLength,
            static_cast<uint64_t>(isUnboundedArray),
            static_cast<uint64_t>(isUnderlyingType),
        };
        const std::array<uint64_t, 14> rhsScalars = {
            static_cast<uint64_t>(other.base),
            static_cast<uint64_t>(other.isLongLong),
            static_cast<uint64_t>(other.pointerDepth),
            static_cast<uint64_t>(other.isReference),
            static_cast<uint64_t>(other.isRvalueRef),
            static_cast<uint64_t>(other.isConst),
            static_cast<uint64_t>(other.isVolatile),
            static_cast<uint64_t>(other.isPointeeConst),
            static_cast<uint64_t>(other.isPointeeVolatile),
            static_cast<uint64_t>(other.hasTemplateArgs),
            static_cast<uint64_t>(other.isPackExpansion),
            other.arrayLength,
            static_cast<uint64_t>(other.isUnboundedArray),
            static_cast<uint64_t>(other.isUnderlyingType),
        };
        for (size_t i = 0u; i < lhsScalars.size(); ++i) {
            if (lhsScalars[i] != rhsScalars[i]) {
                return false;
            }
        }
        return (structName == other.structName) && (memberTypeName == other.memberTypeName)
            && (arrayLengthParam == other.arrayLengthParam) && (templateArgs == other.templateArgs);
    }
};

} // namespace compiler::parse
