/**
 * @file __type_traits_core.hpp
 * @brief Core metaprogramming primitives shared by every stdlib layer.
 * @note This header is internal to the sovereign stdlib. It depends on no other
 *       stdlib header, so every layer may include it without forming a cycle.
 */
#pragma once

// [ISO/IEC 14882:2024 §21.3] Compile-time type traits and transformations.

// [gap G5-018] Centurion cannot resolve qualified names through using-declarations
// (std::is_same<...>::value fails to look up), so on Centurion the core primitives
// are defined directly in namespace std instead of std::__detail.
#if defined(__CENTURION__)
namespace std {
#else
namespace __detail {
#endif

/**
 * @brief Wraps a static constant integral or boolean value of type T.
 * @tparam T Constant value type.
 * @tparam v Constant value.
 */
template <typename T, T v>
struct integral_constant {
    static constexpr T value = v; ///< Stored compile-time constant value.
    using value_type = T; ///< Type of the stored constant.
#if !defined(__CENTURION__)
    // [gap G5-019] Centurion emits this conversion operator with an exception
    // landing pad in freestanding mode, breaking kernel links; omit it there.
    /// Read the stored constant value.
    constexpr operator T() const noexcept
    {
        return value;
    }
#endif
};

/**
 * @brief Trait wrapper around a compile-time boolean constant B.
 * @tparam B Compile-time boolean value.
 * @note value is redeclared directly (not only inherited) because Centurion
 *       cannot read static members inherited from a base [gap G5-007].
 */
template <bool B>
struct bool_constant : integral_constant<bool, B> {
    static constexpr bool value = B; ///< Stored boolean constant value.
};

/// Trait type whose value is true.
struct true_type : bool_constant<true> {
    static constexpr bool value = true; ///< True constant.
};

/// Trait type whose value is false.
struct false_type : bool_constant<false> {
    static constexpr bool value = false; ///< False constant.
};

/**
 * @brief Check whether two types T and U are identical.
 * @tparam T First candidate type.
 * @tparam U Second candidate type.
 */
template <typename T, typename U>
struct is_same : false_type {
    static constexpr bool value = false; ///< False for differing types (Centurion cannot read inherited statics, gap G5-007).
};

/**
 * @brief Specialization that reports identical types.
 * @tparam T Identical type.
 */
template <typename T>
struct is_same<T, T> : true_type {
    static constexpr bool value = true; ///< True for identical types (Centurion cannot read inherited statics, gap G5-007).
};

/**
 * @brief Remove top-level lvalue or rvalue reference from T.
 * @tparam T Source type.
 */
template <typename T>
struct remove_reference {
    using type = T; ///< Unmodified type.
};

/**
 * @brief Remove an lvalue reference from T.
 * @tparam T Referenced type.
 */
template <typename T>
struct remove_reference<T&> {
    using type = T; ///< Non-reference type.
};

/**
 * @brief Remove an rvalue reference from T.
 * @tparam T Referenced type.
 */
template <typename T>
struct remove_reference<T&&> {
    using type = T; ///< Non-reference type.
};

/**
 * @brief Remove top-level const and volatile qualifiers from T.
 * @tparam T Source type.
 */
template <typename T>
struct remove_cv {
    using type = T; ///< Unmodified type.
};

/**
 * @brief Remove const and volatile qualifiers from T.
 * @tparam T Qualified type.
 */
template <typename T>
struct remove_cv<const T> {
    using type = T; ///< Type without const.
};

/**
 * @brief Remove const and volatile qualifiers from T.
 * @tparam T Qualified type.
 */
template <typename T>
struct remove_cv<volatile T> {
    using type = T; ///< Type without volatile.
};

/**
 * @brief Remove const and volatile qualifiers from T.
 * @tparam T Qualified type.
 */
template <typename T>
struct remove_cv<const volatile T> {
    using type = T; ///< Type without const and volatile.
};

/**
 * @brief Remove top-level const, volatile, and reference qualifiers from T.
 * @tparam T Source type.
 */
template <typename T>
struct remove_cvref {
    using type = typename remove_cv<typename remove_reference<T>::type>::type; ///< Bare type.
};

/**
 * @brief Add an rvalue reference to T.
 * @tparam T Source type.
 */
template <typename T>
struct add_rvalue_reference {
    using type = T&&; ///< Rvalue reference type.
};

/**
 * @brief Add an rvalue reference to an lvalue reference T.
 * @tparam T Referenced type.
 */
template <typename T>
struct add_rvalue_reference<T&> {
    using type = T&; ///< Reference collapsing keeps the lvalue reference.
};

/**
 * @brief Add an rvalue reference to an rvalue reference T.
 * @tparam T Referenced type.
 */
template <typename T>
struct add_rvalue_reference<T&&> {
    using type = T&&; ///< Unchanged rvalue reference type.
};

/**
 * @brief Keep void unchanged when adding an rvalue reference.
 */
template <>
struct add_rvalue_reference<void> {
    using type = void; ///< void stays void [ISO/IEC 14882:2024 §21.3.7.6].
};

/**
 * @brief Keep const void unchanged when adding an rvalue reference.
 */
template <>
struct add_rvalue_reference<const void> {
    using type = const void; ///< const void stays const void.
};

/**
 * @brief Keep volatile void unchanged when adding an rvalue reference.
 */
template <>
struct add_rvalue_reference<volatile void> {
    using type = volatile void; ///< volatile void stays volatile void.
};

/**
 * @brief Keep const volatile void unchanged when adding an rvalue reference.
 */
template <>
struct add_rvalue_reference<const volatile void> {
    using type = const volatile void; ///< const volatile void stays unchanged.
};

/**
 * @brief Report the type T without changing it.
 * @tparam T Source type.
 */
template <typename T>
struct type_identity {
    using type = T; ///< Unchanged type.
};

/**
 * @brief Select T when B is true, otherwise U.
 * @tparam B Compile-time condition.
 * @tparam T Type selected when B is true.
 * @tparam U Type selected when B is false.
 */
template <bool B, typename T, typename U>
struct conditional {
    using type = T; ///< Selected type.
};

/**
 * @brief Select U when B is false.
 * @tparam T Type used when B is true.
 * @tparam U Type used when B is false.
 */
template <typename T, typename U>
struct conditional<false, T, U> {
    using type = U; ///< Selected type.
};

/**
 * @brief Remove a type from the function parameter list when B is true.
 * @tparam B Compile-time condition.
 * @tparam T Type kept when B is true.
 */
template <bool B, typename T = void>
struct enable_if {
};

/**
 * @brief Keep the type T when B is true.
 * @tparam T Type kept when B is true.
 */
template <typename T>
struct enable_if<true, T> {
    using type = T; ///< Kept type.
};

/**
 * @brief Produce void for any list of well-formed types.
 * @tparam Ts List of types.
 */
template <typename... Ts>
using void_t = void;

/**
 * @brief Name an rvalue reference type without evaluating an expression.
 * @tparam T Type of the named value.
 * @return Rvalue reference to T. The expression is never evaluated.
 */
template <typename T>
constexpr typename add_rvalue_reference<T>::type declval() noexcept;

template <typename T>
using remove_reference_t = typename remove_reference<T>::type;

template <typename T>
using remove_cv_t = typename remove_cv<T>::type;

template <typename T>
using remove_cvref_t = typename remove_cvref<T>::type;

template <typename T>
using add_rvalue_reference_t = typename add_rvalue_reference<T>::type;

template <typename T>
using type_identity_t = typename type_identity<T>::type;

template <bool B, typename T = void>
using enable_if_t = typename enable_if<B, T>::type;

template <bool B, typename T, typename U>
using conditional_t = typename conditional<B, T, U>::type;

#if defined(__CENTURION__)
} // namespace std
#else
} // namespace __detail
#endif
