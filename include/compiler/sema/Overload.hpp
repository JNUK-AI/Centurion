/**
 * @file Overload.hpp
 * @brief Implicit conversion sequences and ISO §12.2.4 overload candidate ranking structures.
 */
#pragma once

#include "compiler/parse/AST.hpp"

#include <cstddef>
#include <vector>

namespace compiler::sema {

/**
 * @brief Implicit conversion rank ordered from best to invalid (ISO §12.2.4.2).
 * @satisfies REQ-CPP23-12.2-01-L01
 */
enum class ConversionRank {
    ExactMatch         = 0, ///< Identity, lvalue-to-rvalue, array/function decay, or cv-qualification.
    Promotion          = 1, ///< Integral or floating promotion.
    StandardConversion = 2, ///< Standard integral, floating, pointer, or derived-to-base conversion.
    UserDefined        = 3, ///< Non-explicit converting constructor or conversion function.
    Ellipsis           = 4, ///< Matches C variadic ellipsis parameter.
    Invalid            = 5 ///< Parameter cannot bind to the argument.
};

/**
 * @brief Detailed conversion step kind within an ImplicitConversionSequence.
 * @satisfies REQ-CPP23-12.2-01-L01
 */
enum class ConversionKind {
    Identity, ///< No transformation required.
    LValueToRValue, ///< Lvalue read into value parameter.
    ArrayToPointer, ///< Array decays to element pointer.
    FunctionToPointer, ///< Function decays to function pointer.
    Qualification, ///< Multi-level cv-qualification addition.
    IntegralPromotion, ///< Small integer or bool promoted to int or int32.
    FloatingPromotion, ///< 32-bit float promoted to 64-bit double.
    IntegralConversion, ///< Width or signedness change across integer types.
    FloatingConversion, ///< Floating precision conversion.
    FloatIntConversion, ///< Conversion between integer and floating types.
    PointerConversion, ///< Nullptr or pointer to void pointer conversion.
    PointerToMemberConversion, ///< Base member pointer to derived member pointer conversion.
    BooleanConversion, ///< Scalar or pointer to bool conversion.
    DerivedToBase, ///< Derived class or pointer conversion to accessible base.
    UserDefinedCtor, ///< Non-explicit single-argument constructor conversion.
    UserDefinedConvOp, ///< Non-explicit member conversion operator.
    InitializerList, ///< Braced init list binding std::initializer_list.
    EllipsisConv, ///< Matches variadic ellipsis.
    None ///< No conversion possible.
};

/**
 * @brief Complete conversion sequence from an argument expression to a target parameter type.
 * @satisfies REQ-CPP23-12.2-01-L01
 */
struct ImplicitConversionSequence {
    ConversionRank rank { ConversionRank::Invalid }; ///< Overall ISO rank category.
    ConversionKind primaryKind { ConversionKind::None }; ///< Primary conversion step kind.
    ConversionKind secondKind { ConversionKind::Identity }; ///< Second standard conversion step after UDC.
    bool addsConst { false }; ///< True when binding or pointer conversion adds top-level target const.
    bool addsVolatile { false }; ///< True when binding or pointer conversion adds volatile.
    bool bindsLvalueToLvalueRef { false }; ///< True when binding an lvalue to T&.
    bool bindsRvalueToRvalueRef { false }; ///< True when binding an rvalue to T&&.
    bool isReferenceBinding { false }; ///< True when parameter type is a reference.
    bool isDerivedToBase { false }; ///< True when converting Derived to Base.
    int inheritanceDepth { 0 }; ///< Inheritance hop distance for derived-to-base tie breaking.
    bool isListInit { false }; ///< True when argument is an InitListExpr.
    bool isInitListParam { false }; ///< True when parameter is std::initializer_list<E>.
    size_t initListSize { 0 }; ///< Element count when matching InitListExpr.
    compiler::parse::FunctionDecl* userConvDecl { nullptr }; ///< Matched converting constructor or conversion operator.
    bool isUserConvCtor { false }; ///< True if userConvDecl is a constructor.
    bool isExplicitConv { false }; ///< True if userConvDecl is explicit in copy-init context.
    bool isNullPtrConv { false }; ///< True when converting nullptr_t to pointer or member pointer.
    bool isPointerToBool { false }; ///< True when pointer or member pointer converts to bool.

    /**
     * @brief Check if this conversion sequence is viable.
     * @return True when rank is not Invalid.
     * @satisfies REQ-CPP23-12.2-01-L01
     */
    bool isValid() const
    {
        return rank != ConversionRank::Invalid;
    }
};

/**
 * @brief Candidate function or operator considered during ISO §12.2 overload resolution.
 * @satisfies REQ-CPP23-12.2-01-L01
 */
struct OverloadCandidate {
    /// Candidate declaration pointer, or nullptr for built-in/default ctor.
    compiler::parse::FunctionDecl* decl { nullptr };
    std::vector<ImplicitConversionSequence> icsList; ///< Argument conversion sequences in parameter order.
    bool viable { true }; ///< False when argument count, const-qual, or any ICS fails.
    bool isMemberMethod { false }; ///< True when candidate is a non-static member method.
    bool isConstMethod { false }; ///< True when candidate method is const-qualified.
    bool isTemplateInstantiation { false }; ///< True when candidate came from function template deduction.
    bool isRewritten { false }; ///< True when C++20/23 rewritten comparison candidate.
    bool isReversed { false }; ///< True when C++20/23 candidate swaps operands.
    /// Comparison against zero for operator<=> synthesis.
    compiler::parse::BinaryOp synthesizedCompareOp { compiler::parse::BinaryOp::Eq };
    std::string resolvedKey; ///< Canonical key or symbol string for diagnostics and resolution.
};

/**
 * @brief Compare two viable ImplicitConversionSequence objects per ISO §12.2.4.3.
 * @param a First conversion sequence.
 * @param b Second conversion sequence.
 * @return Negative if a is better than b, positive if b is better than a, zero if indistinguishable.
 */
int compareICS(const ImplicitConversionSequence& a, const ImplicitConversionSequence& b);

} // namespace compiler::sema
