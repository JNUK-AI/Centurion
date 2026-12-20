/**
 * @file __addressof.hpp
 * @brief Address-of helper that also works when operator& is deleted.
 * @note This header is internal to the sovereign stdlib. It depends on no other
 *       stdlib header except __config.hpp, so no include cycle can form.
 */
#pragma once

#include "__config.hpp"

// [ISO/IEC 14882:2024 §21.6.4] Address-of support for types with a deleted operator&.

namespace __detail {

#if CENTURION_STDLIB_HAS_BUILTIN_ADDRESSOF

/**
 * @brief Return the address of an object through the compiler intrinsic.
 * @tparam T Type of the referenced object.
 * @param value Object to locate.
 * @return Pointer to the object storage.
 */
template <typename T>
constexpr T* addressof(T& value) noexcept
{
    return __builtin_addressof(value);
}

#else

/**
 * @brief Return the address of an object through a character reference cast.
 * @tparam T Type of the referenced object.
 * @param value Object to locate.
 * @return Pointer to the object storage.
 * @note The cast chain removes const without calling operator&.
 */
template <typename T>
constexpr T* addressof(T& value) noexcept
{
    return reinterpret_cast<T*>(const_cast<char&>(reinterpret_cast<const volatile char&>(value)));
}

#endif

} // namespace __detail
