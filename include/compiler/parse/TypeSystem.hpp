/**
 * @file TypeSystem.hpp
 * @brief Arena-interned canonical recursive C++23 type graph and type queries.
 */
#pragma once

#include "compiler/parse/Type.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace compiler::parse {

/**
 * @brief Structural kind of an interned TypeNode inside TypeSystem.
 * @satisfies REQ-CPP23-6.8-01-L05
 */
enum class TypeNodeKind {
    Builtin, ///< Fundamental built-in scalar or void type.
    Pointer, ///< Pointer type T*.
    LValueRef, ///< Lvalue reference type T&.
    RValueRef, ///< Rvalue reference type T&&.
    Array, ///< Fixed or unbounded array type T[N].
    Function, ///< Function signature type R(Args...).
    MemberPointer, ///< Pointer-to-member type M C::*.
    Record, ///< Named class, struct, or union type.
    Enum, ///< Named enumeration type.
    TemplateParam, ///< Uninstantiated template parameter placeholder.
    TemplateSpec, ///< Instantiated or dependent template specialisation.
    Dependent, ///< Dependent qualified member or expression type.
    PackExpansion, ///< Pack expansion pattern type T....
    Auto, ///< Deduced auto or decltype(auto) placeholder.
    Decltype ///< Unevaluated decltype(expr) type node.
};

/**
 * @brief Canonical structural representation of one interned C++23 type node.
 * @satisfies REQ-CPP23-6.8-01-L05
 */
struct TypeNode {
    TypeNodeKind kind { TypeNodeKind::Builtin }; ///< Structural node kind.
    BuiltinTypeKind builtin { BuiltinTypeKind::Int }; ///< Built-in scalar kind for Builtin nodes.
    QualType pointee; ///< Pointee or referenced target type.
    QualType elementType; ///< Array element type for Array nodes.
    uint64_t arrayLength { 0 }; ///< Element count for bounded Array nodes.
    std::string arrayLengthParam; ///< Symbolic non-type length parameter name.
    QualType returnType; ///< Return type for Function nodes.
    std::vector<QualType> paramTypes; ///< Parameter types for Function nodes.
    bool isVariadic { false }; ///< True when Function node accepts variadic arguments.
    bool isNoexcept { false }; ///< True when Function node carries noexcept.
    CVQualifiers methodQuals; ///< Member function trailing cv-qualifiers.
    RefQualifier refQual { RefQualifier::None }; ///< Member function ref-qualifier.
    QualType classType; ///< Owning class type for MemberPointer nodes.
    QualType memberType; ///< Pointed-to member type for MemberPointer nodes.
    std::string name; ///< Qualified type or template parameter name.
    std::vector<QualType> templateArgs; ///< Template argument list for TemplateSpec or Dependent nodes.
    bool hasTemplateArgs { false }; ///< True when explicit template angle brackets appear.
    std::string memberName; ///< Nested member type identifier.
    bool isAutoDecltype { false }; ///< True for decltype(auto) placeholder nodes.
    std::string decltypeExprText; ///< Source text of decltype operand expression.
};

/**
 * @brief Owns and deduplicates canonical recursive TypeNode instances.
 * @satisfies REQ-CPP23-6.8-01-L05
 */
class TypeSystem {
public:
    /**
     * @brief Construct a TypeSystem initialised with the invalid sentinel node at index 0.
     * @satisfies REQ-CPP23-6.8-01-L05
     */
    TypeSystem();

    /**
     * @brief Return a canonical built-in QualType.
     * @param kind Built-in scalar or void kind.
     * @param quals Top-level cv-qualifiers.
     * @return Interned QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L05
     */
    QualType getBuiltin(BuiltinTypeKind kind, CVQualifiers quals = {});

    /**
     * @brief Return a canonical pointer QualType pointing to pointee.
     * @param pointee Target pointee QualType with inner qualifiers.
     * @param quals Top-level pointer cv-qualifiers.
     * @return Interned pointer QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L05
     */
    QualType getPointerTo(QualType pointee, CVQualifiers quals = {});

    /**
     * @brief Return an lvalue reference QualType using ISO reference collapsing.
     * @param target Referenced target QualType.
     * @return Collapsed lvalue reference QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L05
     */
    QualType getLValueRefTo(QualType target);

    /**
     * @brief Return an rvalue reference QualType using ISO reference collapsing.
     * @param target Referenced target QualType.
     * @return Collapsed lvalue or rvalue reference QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L06
     */
    QualType getRValueRefTo(QualType target);

    /**
     * @brief Return a canonical array QualType.
     * @param elem Array element QualType.
     * @param length Fixed array element count, or 0 for unbounded.
     * @param lengthParam Optional symbolic length parameter name.
     * @return Interned array QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L06
     */
    QualType getArrayOf(QualType elem, uint64_t length, std::string lengthParam = "");

    /**
     * @brief Return a canonical function QualType.
     * @param returnType Function return QualType.
     * @param paramTypes Ordered parameter QualType list.
     * @param isVariadic True for variadic C-style ellipsis parameters.
     * @param isNoexcept True when noexcept specifier applies.
     * @param methodQuals Trailing member function cv-qualifiers.
     * @param refQual Trailing member function ref-qualifier.
     * @return Interned function QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L06
     */
    QualType getFunctionType(QualType returnType, std::vector<QualType> paramTypes, bool isVariadic = false,
        bool isNoexcept = false, CVQualifiers methodQuals = {}, RefQualifier refQual = RefQualifier::None);

    /**
     * @brief Return a canonical pointer-to-member QualType.
     * @param classType Owning class QualType.
     * @param memberType Pointed-to data or function member QualType.
     * @param quals Top-level pointer-to-member cv-qualifiers.
     * @return Interned MemberPointer QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L06
     */
    QualType getMemberPointerTo(QualType classType, QualType memberType, CVQualifiers quals = {});

    /**
     * @brief Return a canonical named record QualType.
     * @param qualifiedName Qualified struct, class, or union name.
     * @param quals Top-level cv-qualifiers.
     * @return Interned Record QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L06
     */
    QualType getRecordType(std::string qualifiedName, CVQualifiers quals = {});

    /**
     * @brief Return a canonical named enumeration QualType.
     * @param qualifiedName Qualified enum name.
     * @param quals Top-level cv-qualifiers.
     * @return Interned Enum QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L06
     */
    QualType getEnumType(std::string qualifiedName, CVQualifiers quals = {});

    /**
     * @brief Return a canonical template parameter placeholder QualType.
     * @param name Template parameter identifier.
     * @param quals Top-level cv-qualifiers.
     * @return Interned TemplateParam QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L06
     */
    QualType getTemplateParamType(std::string name, CVQualifiers quals = {});

    /**
     * @brief Return a canonical template specialisation QualType.
     * @param name Template identifier name.
     * @param args Template argument QualType vector.
     * @param memberName Optional nested member type name.
     * @param hasTemplateArgs True when explicit template angle brackets appear.
     * @param quals Top-level cv-qualifiers.
     * @return Interned TemplateSpec QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L07
     */
    QualType getTemplateSpecType(std::string name, std::vector<QualType> args, std::string memberName = "",
        bool hasTemplateArgs = true, CVQualifiers quals = {});

    /**
     * @brief Return a canonical dependent type QualType.
     * @param qualifiedName Qualified dependent base name.
     * @param args Optional template argument QualType vector.
     * @param memberName Optional nested dependent member name.
     * @param quals Top-level cv-qualifiers.
     * @return Interned Dependent QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L07
     */
    QualType getDependentType(std::string qualifiedName, std::vector<QualType> args = {}, std::string memberName = "",
        CVQualifiers quals = {});

    /**
     * @brief Return a canonical pack expansion QualType wrapping pattern.
     * @param pattern Expanded pattern QualType.
     * @return Interned PackExpansion QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L07
     */
    QualType getPackExpansionType(QualType pattern);

    /**
     * @brief Return a canonical auto or decltype(auto) placeholder QualType.
     * @param isDecltypeAuto True for decltype(auto).
     * @param quals Top-level cv-qualifiers.
     * @return Interned Auto QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L07
     */
    QualType getAutoType(bool isDecltypeAuto = false, CVQualifiers quals = {});

    /**
     * @brief Return a canonical decltype(expr) QualType.
     * @param exprText Source text of operand expression.
     * @param resolved Optional resolved target QualType.
     * @param quals Top-level cv-qualifiers.
     * @return Interned Decltype QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L07
     */
    QualType getDecltypeType(std::string exprText, QualType resolved = {}, CVQualifiers quals = {});

    /**
     * @brief Return the total count of interned nodes including index 0.
     * @return Number of nodes stored in TypeSystem.
     * @satisfies REQ-CPP23-6.8-01-L07
     */
    size_t typeCount() const;

    /**
     * @brief Access the TypeNode descriptor for a given TypeId.
     * @param id Interned TypeId index.
     * @return Constant reference to the stored TypeNode.
     * @satisfies REQ-CPP23-6.8-01-L07
     */
    const TypeNode& nodeOf(TypeId id) const;

    /**
     * @brief Return the TypeNodeKind of a QualType.
     * @param qt Target QualType descriptor.
     * @return Node kind of qt.
     * @satisfies REQ-CPP23-6.8-01-L08
     */
    TypeNodeKind kindOf(QualType qt) const;

    /**
     * @brief Check if qt denotes a pointer type.
     * @param qt Target QualType descriptor.
     * @return True for Pointer nodes.
     * @satisfies REQ-CPP23-6.8-01-L08
     */
    bool isPointer(QualType qt) const;

    /**
     * @brief Check if qt denotes an lvalue or rvalue reference type.
     * @param qt Target QualType descriptor.
     * @return True for LValueRef or RValueRef nodes.
     * @satisfies REQ-CPP23-6.8-01-L08
     */
    bool isReference(QualType qt) const;

    /**
     * @brief Check if qt denotes an lvalue reference type.
     * @param qt Target QualType descriptor.
     * @return True for LValueRef nodes.
     * @satisfies REQ-CPP23-6.8-01-L08
     */
    bool isLValueRef(QualType qt) const;

    /**
     * @brief Check if qt denotes an rvalue reference type.
     * @param qt Target QualType descriptor.
     * @return True for RValueRef nodes.
     * @satisfies REQ-CPP23-6.8-01-L08
     */
    bool isRValueRef(QualType qt) const;

    /**
     * @brief Check if qt denotes an array type.
     * @param qt Target QualType descriptor.
     * @return True for Array nodes.
     * @satisfies REQ-CPP23-6.8-01-L08
     */
    bool isArray(QualType qt) const;

    /**
     * @brief Check if qt denotes a function type.
     * @param qt Target QualType descriptor.
     * @return True for Function nodes.
     * @satisfies REQ-CPP23-6.8-01-L08
     */
    bool isFunction(QualType qt) const;

    /**
     * @brief Check if qt denotes a pointer to a function type.
     * @param qt Target QualType descriptor.
     * @return True for Pointer nodes whose pointee is Function.
     * @satisfies REQ-CPP23-6.8-01-L09
     */
    bool isFunctionPointer(QualType qt) const;

    /**
     * @brief Check if qt denotes a pointer-to-member type.
     * @param qt Target QualType descriptor.
     * @return True for MemberPointer nodes.
     * @satisfies REQ-CPP23-6.8-01-L09
     */
    bool isMemberPointer(QualType qt) const;

    /**
     * @brief Check if qt denotes an integral or boolean type.
     * @param qt Target QualType descriptor.
     * @return True for Builtin integral types.
     * @satisfies REQ-CPP23-6.8-01-L09
     */
    bool isIntegral(QualType qt) const;

    /**
     * @brief Check if qt denotes a floating-point type.
     * @param qt Target QualType descriptor.
     * @return True for Float32, Float64, and LongDouble nodes.
     * @satisfies REQ-CPP23-6.8-01-L09
     */
    bool isFloatingPoint(QualType qt) const;

    /**
     * @brief Check if qt denotes an integral or floating-point arithmetic type.
     * @param qt Target QualType descriptor.
     * @return True for integral and floating-point types.
     * @satisfies REQ-CPP23-6.8-01-L09
     */
    bool isArithmetic(QualType qt) const;

    /**
     * @brief Check if qt denotes a C++23 scalar type.
     * @param qt Target QualType descriptor.
     * @return True for arithmetic, enum, pointer, member pointer, and nullptr_t types.
     * @satisfies REQ-CPP23-6.8-01-L09
     */
    bool isScalar(QualType qt) const;

    /**
     * @brief Return the immediate pointee or element type of a pointer, reference, or array.
     * @param qt Compound QualType descriptor.
     * @return Underlying QualType, or invalid QualType for non-compound types.
     * @satisfies REQ-CPP23-6.8-01-L09
     */
    QualType pointeeOf(QualType qt) const;

    /**
     * @brief Strip an outer reference layer from qt.
     * @param qt Target QualType descriptor.
     * @return Referenced QualType or qt unchanged.
     * @satisfies REQ-CPP23-6.8-01-L10
     */
    QualType nonReferenceType(QualType qt) const;

    /**
     * @brief Apply ISO array-to-pointer, function-to-pointer, and lvalue-to-rvalue decay.
     * @param qt Source QualType descriptor.
     * @return Decayed QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L10
     */
    QualType decay(QualType qt);

    /**
     * @brief Test ISO multi-level qualification convertibility from src to dst.
     * @param src Source pointer or array QualType.
     * @param dst Destination pointer or array QualType.
     * @return True when src converts to dst under ISO §7.3.6 rules.
     * @satisfies REQ-CPP23-6.8-01-L10
     */
    bool multiLevelQualificationConvertible(QualType src, QualType dst) const;

    /**
     * @brief Compute storage size and alignment in bytes under LP64 rules.
     * @param qt Target QualType descriptor.
     * @return Pair of byte size and alignment.
     * @satisfies REQ-CPP23-6.8-01-L10
     */
    std::pair<uint64_t, uint64_t> scalarSizeAndAlign(QualType qt) const;

    /**
     * @brief Format a QualType as a human-readable C++23 type string.
     * @param qt Target QualType descriptor.
     * @return Formatted C++ type string.
     * @satisfies REQ-CPP23-6.8-01-L10
     */
    std::string formatType(QualType qt) const;

    /**
     * @brief Intern a legacy Type descriptor into this TypeSystem.
     * @param legacy Legacy Type descriptor.
     * @return Equivalent canonical QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L10
     */
    QualType internLegacyType(const Type& legacy);

    /**
     * @brief Convert a canonical QualType back into a legacy Type descriptor.
     * @param qt Canonical QualType descriptor.
     * @return Closest legacy Type descriptor.
     * @satisfies REQ-CPP23-6.8-01-L10
     */
    Type toLegacyType(QualType qt) const;

private:
    /**
     * @brief Intern a constructed TypeNode using its canonical structural key.
     * @param node Constructed TypeNode payload.
     * @param key Deterministic structural lookup key.
     * @param quals Top-level qualifiers attached to the returned QualType.
     * @return Canonical QualType descriptor.
     * @satisfies REQ-CPP23-6.8-01-L11
     */
    QualType internNode(TypeNode node, const std::string& key, CVQualifiers quals);

    std::vector<TypeNode> nodes_; ///< Arena storage of unique TypeNode entries.
    std::unordered_map<std::string, TypeId> internTable_; ///< Structural key to TypeId map.
};

} // namespace compiler::parse
