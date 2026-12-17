/**
 * @file __string_fwd.hpp
 * @brief Forward declarations of std::basic_string so <stdexcept> need not include <string>.
 * @note This header is internal to the sovereign stdlib. It breaks the
 *       <string> <-> <stdexcept> include cycle: <stdexcept> only needs the
 *       declarations here; the inline helper __string_c_str is defined in <string>.
 */
#pragma once

#include "__config.hpp"

namespace std {

// [gap G5-047] posixcc rejects a template re-declaration after its definition; skip when already included.
#if !defined(__SOVEREIGN_DETAIL_CHAR_TRAITS_HPP)
template <typename CharT>
struct char_traits;
#endif

#if !defined(__SOVEREIGN_MEMORY_HPP)
template <typename T>
struct allocator;
#endif

template <typename CharT, typename Traits, typename Alloc>
class basic_string;

// [gap G5-044] posixcc mis-instantiates `char_traits<char>` used as a template argument; alias host-only.
#if !defined(__POSIXCC__)
/// Narrow dynamic string type.
using string = basic_string<char, char_traits<char>, allocator<char>>;
#endif

/**
 * @brief Return the null-terminated character data of a string (defined in <string>).
 * @tparam CharT Character type.
 * @tparam Traits Character traits.
 * @tparam Alloc Allocator type.
 * @param s String reference.
 * @return Pointer to null-terminated character data.
 */
template <typename CharT, typename Traits, typename Alloc>
inline const CharT* __string_c_str(const basic_string<CharT, Traits, Alloc>& s);

} // namespace std
