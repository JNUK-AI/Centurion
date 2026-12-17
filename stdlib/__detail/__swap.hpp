/**
 * @file __swap.hpp
 * @brief Minimal std::swap shared by <type_traits> and <utility>.
 * @note This header is internal to the sovereign stdlib. It depends on no other
 *       stdlib header, so both <type_traits> and <utility> may include it without
 *       forming a cycle.
 */
#pragma once

#include "__config.hpp"

#include <cstddef>

// [ISO/IEC 14882:2024 §21.5.3.2] swap: exchange two values.

namespace std {

/**
 * @brief Exchange the stored values of two variables.
 * @tparam T Value type supporting move construction and move assignment.
 * @param a First variable reference.
 * @param b Second variable reference.
 */
template <typename T>
constexpr void swap(T& a, T& b) noexcept
{
    T tmp = static_cast<T&&>(a);
    a = static_cast<T&&>(b);
    b = static_cast<T&&>(tmp);
}

/**
 * @brief Exchange the elements of two equally-sized arrays.
 * @tparam T Element type.
 * @tparam N Element count.
 * @param a First array.
 * @param b Second array.
 */
template <typename T, size_t N>
constexpr void swap(T (&a)[N], T (&b)[N]) noexcept
{
    for (size_t i = 0; i < N; ++i) {
        swap(a[i], b[i]);
    }
}

} // namespace std
