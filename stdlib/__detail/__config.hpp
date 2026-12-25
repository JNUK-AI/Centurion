/**
 * @file __config.hpp
 * @brief Compiler capability probes and internal configuration macros.
 * @note This header is internal to the sovereign stdlib. It depends on no other
 *       stdlib header, so every layer may include it without forming a cycle.
 */
#pragma once

// [ISO/IEC 14882:2024 §15.8] Compilation environment and implementation limits.

/// Packed version of the sovereign stdlib release. Format: MMYYRR.
#define CENTURION_STDLIB_VERSION 202403L

/// Non-zero when the translation unit is compiled by the Centurion compiler.
/// The driver defines __CENTURION__ for every Centurion compile [src/compiler/driver/CompilerDriver.cpp].
#if defined(__CENTURION__)
#define CENTURION_STDLIB_IS_CENTURION 1
#else
#define CENTURION_STDLIB_IS_CENTURION 0
#endif

/// Non-zero when the compiler provides the __builtin_addressof intrinsic.
#if defined(__has_builtin)
#if __has_builtin(__builtin_addressof)
#define CENTURION_STDLIB_HAS_BUILTIN_ADDRESSOF 1
#endif
#endif
#ifndef CENTURION_STDLIB_HAS_BUILTIN_ADDRESSOF
#define CENTURION_STDLIB_HAS_BUILTIN_ADDRESSOF 0
#endif

/// Non-zero when the compiler provides core __is_* type-trait intrinsics
/// supported by Centurion, Clang, and GCC.
#if defined(__has_builtin)
#if __has_builtin(__is_trivial) && __has_builtin(__is_standard_layout) && __has_builtin(__is_class) && __has_builtin(__is_union) && __has_builtin(__is_enum)
#define CENTURION_STDLIB_HAS_CORE_TYPE_BUILTINS 1
#endif
#endif
#ifndef CENTURION_STDLIB_HAS_CORE_TYPE_BUILTINS
#define CENTURION_STDLIB_HAS_CORE_TYPE_BUILTINS 0
#endif

/// Non-zero when the compiler provides the full __is_* type-trait builtin family
/// plus __underlying_type and __builtin_is_constant_evaluated.
/// __is_convertible_to, __is_constructible, __builtin_is_implicit_lifetime, and
/// __builtin_is_within_lifetime are probed separately because older Clang and GCC
/// versions may lack individual builtins while providing everything else.
#if defined(__has_builtin)
#if __has_builtin(__is_class) && __has_builtin(__is_enum) && __has_builtin(__underlying_type) && __has_builtin(__builtin_is_constant_evaluated)
#define CENTURION_STDLIB_HAS_TYPE_BUILTINS 1
#endif
#if __has_builtin(__is_convertible_to)
#define CENTURION_STDLIB_HAS_IS_CONVERTIBLE_TO 1
#endif
#if __has_builtin(__is_constructible)
#define CENTURION_STDLIB_HAS_IS_CONSTRUCTIBLE 1
#endif
#if __has_builtin(__is_trivially_destructible)
#define CENTURION_STDLIB_HAS_IS_TRIVIALLY_DESTRUCTIBLE 1
#endif
#if __has_builtin(__builtin_is_implicit_lifetime)
#define CENTURION_STDLIB_HAS_IS_IMPLICIT_LIFETIME 1
#endif
#if __has_builtin(__builtin_is_within_lifetime)
#define CENTURION_STDLIB_HAS_IS_WITHIN_LIFETIME 1
#endif
#endif
#ifndef CENTURION_STDLIB_HAS_TYPE_BUILTINS
#define CENTURION_STDLIB_HAS_TYPE_BUILTINS 0
#endif
#ifndef CENTURION_STDLIB_HAS_IS_CONVERTIBLE_TO
#define CENTURION_STDLIB_HAS_IS_CONVERTIBLE_TO 0
#endif
#ifndef CENTURION_STDLIB_HAS_IS_CONSTRUCTIBLE
#define CENTURION_STDLIB_HAS_IS_CONSTRUCTIBLE 0
#endif
#ifndef CENTURION_STDLIB_HAS_IS_TRIVIALLY_DESTRUCTIBLE
#define CENTURION_STDLIB_HAS_IS_TRIVIALLY_DESTRUCTIBLE 0
#endif
#ifndef CENTURION_STDLIB_HAS_IS_IMPLICIT_LIFETIME
#define CENTURION_STDLIB_HAS_IS_IMPLICIT_LIFETIME 0
#endif
#ifndef CENTURION_STDLIB_HAS_IS_WITHIN_LIFETIME
#define CENTURION_STDLIB_HAS_IS_WITHIN_LIFETIME 0
#endif

/// Empty-argument attribute macro used by empty-base and empty-member optimization.
#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(no_unique_address)
#define CENTURION_STDLIB_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif
#endif
#ifndef CENTURION_STDLIB_NO_UNIQUE_ADDRESS
#define CENTURION_STDLIB_NO_UNIQUE_ADDRESS
#endif

/// Attribute macro that marks a return value as required.
#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(nodiscard)
#define CENTURION_STDLIB_NODISCARD [[nodiscard]]
#endif
#endif
#ifndef CENTURION_STDLIB_NODISCARD
#define CENTURION_STDLIB_NODISCARD
#endif

/// Attribute macro that marks an entity as allowed to stay unused.
#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(maybe_unused)
#define CENTURION_STDLIB_MAYBE_UNUSED [[maybe_unused]]
#endif
#endif
#ifndef CENTURION_STDLIB_MAYBE_UNUSED
#define CENTURION_STDLIB_MAYBE_UNUSED
#endif
