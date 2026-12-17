/**
 * @file __config.hpp
 * @brief Compiler capability probes and internal configuration macros.
 * @note This header is internal to the sovereign stdlib. It depends on no other
 *       stdlib header, so every layer may include it without forming a cycle.
 */
#pragma once

// [ISO/IEC 14882:2024 §15.8] Compilation environment and implementation limits.

/// Packed version of the sovereign stdlib release. Format: MMYYRR.
#define POSIXCC_STDLIB_VERSION 202403L

/// Non-zero when the translation unit is compiled by the posixcc compiler.
/// The driver defines __POSIXCC__ for every posixcc compile [src/driver/CompilerDriver.cpp].
#if defined(__POSIXCC__)
#define POSIXCC_STDLIB_IS_POSIXCC 1
#else
#define POSIXCC_STDLIB_IS_POSIXCC 0
#endif

/// Non-zero when the compiler provides the __builtin_addressof intrinsic.
/// posixcc does not implement __has_builtin [gap G5-001], so probe builtins only
/// on compilers that implement the operator.
#if !defined(__POSIXCC__) && defined(__has_builtin)
#if __has_builtin(__builtin_addressof)
#define POSIXCC_STDLIB_HAS_BUILTIN_ADDRESSOF 1
#endif
#endif
#ifndef POSIXCC_STDLIB_HAS_BUILTIN_ADDRESSOF
#define POSIXCC_STDLIB_HAS_BUILTIN_ADDRESSOF 0
#endif

/// Non-zero when the compiler provides the core __is_* type-trait builtin family
/// plus __underlying_type, __builtin_is_constant_evaluated, and
/// __builtin_is_implicit_lifetime. posixcc implements none of these yet
/// [gap G5-004], so <type_traits> falls back to pure C++23 definitions there.
/// __is_convertible_to and __builtin_is_within_lifetime are probed separately
/// because GCC 16 lacks them while providing everything else.
#if !defined(__POSIXCC__) && defined(__has_builtin)
#if __has_builtin(__is_class) && __has_builtin(__is_enum) && __has_builtin(__underlying_type) && __has_builtin(__builtin_is_constant_evaluated) && __has_builtin(__builtin_is_implicit_lifetime)
#define POSIXCC_STDLIB_HAS_TYPE_BUILTINS 1
#endif
#if __has_builtin(__is_convertible_to)
#define POSIXCC_STDLIB_HAS_IS_CONVERTIBLE_TO 1
#endif
#if __has_builtin(__is_constructible)
#define POSIXCC_STDLIB_HAS_IS_CONSTRUCTIBLE 1
#endif
#if __has_builtin(__builtin_is_within_lifetime)
#define POSIXCC_STDLIB_HAS_IS_WITHIN_LIFETIME 1
#endif
#endif
#ifndef POSIXCC_STDLIB_HAS_TYPE_BUILTINS
#define POSIXCC_STDLIB_HAS_TYPE_BUILTINS 0
#endif
#ifndef POSIXCC_STDLIB_HAS_IS_CONVERTIBLE_TO
#define POSIXCC_STDLIB_HAS_IS_CONVERTIBLE_TO 0
#endif
#ifndef POSIXCC_STDLIB_HAS_IS_CONSTRUCTIBLE
#define POSIXCC_STDLIB_HAS_IS_CONSTRUCTIBLE 0
#endif
#ifndef POSIXCC_STDLIB_HAS_IS_CONSTRUCTIBLE
#define POSIXCC_STDLIB_HAS_IS_CONSTRUCTIBLE 0
#endif
#ifndef POSIXCC_STDLIB_HAS_IS_WITHIN_LIFETIME
#define POSIXCC_STDLIB_HAS_IS_WITHIN_LIFETIME 0
#endif

/// Empty-argument attribute macro used by empty-base and empty-member optimization.
#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(no_unique_address)
#define POSIXCC_STDLIB_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif
#endif
#ifndef POSIXCC_STDLIB_NO_UNIQUE_ADDRESS
#define POSIXCC_STDLIB_NO_UNIQUE_ADDRESS
#endif

/// Attribute macro that marks a return value as required.
#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(nodiscard)
#define POSIXCC_STDLIB_NODISCARD [[nodiscard]]
#endif
#endif
#ifndef POSIXCC_STDLIB_NODISCARD
#define POSIXCC_STDLIB_NODISCARD
#endif

/// Attribute macro that marks an entity as allowed to stay unused.
#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(maybe_unused)
#define POSIXCC_STDLIB_MAYBE_UNUSED [[maybe_unused]]
#endif
#endif
#ifndef POSIXCC_STDLIB_MAYBE_UNUSED
#define POSIXCC_STDLIB_MAYBE_UNUSED
#endif
