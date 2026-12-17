/**
 * @file __char_traits.hpp
 * @brief Sovereign std::char_traits shared by <string> and <string_view>.
 * @note This header is internal to the sovereign stdlib. It depends on no other
 *       stdlib header, so both <string> and <string_view> may include it without
 *       forming a cycle.
 */
#pragma once
#define __SOVEREIGN_DETAIL_CHAR_TRAITS_HPP

#include "__config.hpp"

#include <cstddef>
#include <cstdint>

// [ISO/IEC 14882:2024 §22.2.1] char_traits character traits requirements.

namespace std {

/**
 * @brief Character traits primary template.
 * @tparam CharT Character type.
 */
template <typename CharT>
struct char_traits {
    /// Character type.
    using char_type = CharT;
    /// Integer type representing a character.
    using int_type = unsigned long;
    /// Position type in a stream.
    using pos_type = unsigned long;
    /// Offset type in a stream.
    using off_type = long;
    /// Multistate type for encodings.
    using state_type = unsigned long;

    /**
     * @brief Assign one character to another.
     * @param c Destination character reference.
     * @param ch Source character.
     */
    static constexpr void assign(CharT& c, const CharT& ch) noexcept { c = ch; }

    /**
     * @brief Test character equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq(const CharT& a, const CharT& b) noexcept { return a == b; }

    /**
     * @brief Test character ordering.
     * @param a First character.
     * @param b Second character.
     * @return True when a sorts before b.
     */
    static constexpr bool lt(const CharT& a, const CharT& b) noexcept { return a < b; }

    /**
     * @brief Compare character sequences.
     * @param a First sequence.
     * @param b Second sequence.
     * @param n Character count.
     * @return Negative/zero/positive ordering result.
     */
    static constexpr int compare(const CharT* a, const CharT* b, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (char_traits::lt(a[i], b[i])) {
                return -1;
            }
            if (char_traits::lt(b[i], a[i])) {
                return 1;
            }
        }
        return 0;
    }

    /**
     * @brief Length of a null-terminated character sequence.
     * @param s Null-terminated sequence.
     * @return Character count excluding the terminator.
     */
    static constexpr size_t length(const CharT* s) noexcept
    {
        size_t len = 0UL;
        while (!char_traits::eq(s[len], static_cast<CharT>(0))) {
            ++len;
        }
        return len;
    }

    /**
     * @brief Find first occurrence of a character in a sequence.
     * @param s Sequence to scan.
     * @param n Character count.
     * @param ch Character to find.
     * @return Pointer to the match, or nullptr.
     */
    static constexpr const CharT* find(const CharT* s, size_t n, const CharT& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (char_traits::eq(s[i], ch)) {
                return s + i;
            }
        }
        return nullptr;
    }

    /**
     * @brief Convert character to char_type.
     * @param ch Source character.
     * @return Converted character.
     */
    static constexpr CharT to_char_type(const int_type& ch) noexcept { return static_cast<CharT>(ch); }

    /**
     * @brief Convert character to int_type.
     * @param c Source character.
     * @return Converted integer.
     */
    static constexpr int_type to_int_type(const CharT& c) noexcept { return static_cast<int_type>(c); }

    /**
     * @brief Compare characters for equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq_int_type(const int_type& a, const int_type& b) noexcept { return a == b; }

    /**
     * @brief End-of-file marker.
     * @return EOF integer value.
     */
    static constexpr int_type eof() noexcept { return static_cast<int_type>(-1); }

    /**
     * @brief Not-EOF marker.
     * @param ch Integer to test.
     * @return ch when not EOF.
     */
    static constexpr int_type not_eof(const int_type& ch) noexcept
    {
        if (char_traits::eq_int_type(ch, char_traits::eof())) {
            return static_cast<int_type>(0);
        }
        return ch;
    }

    /**
     * @brief Move characters to possibly overlapping destination (memmove semantics).
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void move(CharT* dst, const CharT* src, size_t n) noexcept
    {
        unsigned long dvp = reinterpret_cast<unsigned long>(dst);
        unsigned long svp = reinterpret_cast<unsigned long>(src);
        if (dvp == svp || n == 0UL) {
            return;
        }
        if (dvp < svp) {
            for (size_t i = 0UL; i < n; ++i) {
                char_traits::assign(dst[i], src[i]);
            }
        } else {
            for (size_t i = n; i > 0UL; --i) {
                char_traits::assign(dst[i - 1UL], src[i - 1UL]);
            }
        }
    }

    /**
     * @brief Copy characters (memcpy semantics).
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void copy(CharT* dst, const CharT* src, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            char_traits::assign(dst[i], src[i]);
        }
    }

    /**
     * @brief Assign a run of characters to a fill value.
     * @param s Destination.
     * @param n Character count.
     * @param ch Fill character.
     * @return Assigned pointer.
     */
    static constexpr CharT* assign(CharT* s, size_t n, const CharT& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            char_traits::assign(s[i], ch);
        }
        return s;
    }
};

/**
 * @brief char_traits specialization for char.
 */
#if !defined(__POSIXCC__)
// [gap G5-044] posixcc mis-resolves a full specialization with members as a template argument.
template <>
struct char_traits<char> {
    /// Character type.
    using char_type = char;
    /// Integer type representing a character.
    using int_type = unsigned int;
    /// Position type in a stream.
    using pos_type = unsigned long;
    /// Offset type in a stream.
    using off_type = long;
    /// Multistate type for encodings.
    using state_type = unsigned long;

    /**
     * @brief Assign one character to another.
     * @param c Destination character reference.
     * @param ch Source character.
     */
    static constexpr void assign(char_type& c, const char_type& ch) noexcept { c = ch; }
    /**
     * @brief Test character equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq(const char_type& a, const char_type& b) noexcept { return a == b; }
    /**
     * @brief Test character ordering.
     * @param a First character.
     * @param b Second character.
     * @return True when a sorts before b.
     */
    static constexpr bool lt(const char_type& a, const char_type& b) noexcept { return a < b; }
    /**
     * @brief Compare character sequences.
     * @param a First sequence.
     * @param b Second sequence.
     * @param n Character count.
     * @return Negative/zero/positive ordering result.
     */
    static constexpr int compare(const char_type* a, const char_type* b, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            unsigned char ua = static_cast<unsigned char>(a[i]);
            unsigned char ub = static_cast<unsigned char>(b[i]);
            if (ua < ub) {
                return -1;
            }
            if (ub < ua) {
                return 1;
            }
        }
        return 0;
    }
    /**
     * @brief Length of a null-terminated character sequence.
     * @param s Null-terminated sequence.
     * @return Character count excluding the terminator.
     */
    static constexpr size_t length(const char_type* s) noexcept
    {
        size_t len = 0UL;
        while (s[len] != '\0') {
            ++len;
        }
        return len;
    }
    /**
     * @brief Find first occurrence of a character in a sequence.
     * @param s Sequence to scan.
     * @param n Character count.
     * @param ch Character to find.
     * @return Pointer to the match, or nullptr.
     */
    static constexpr const char_type* find(const char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (s[i] == ch) {
                return s + i;
            }
        }
        return nullptr;
    }
    /**
     * @brief Convert character to char_type.
     * @param ch Source character.
     * @return Converted character.
     */
    static constexpr char_type to_char_type(const int_type& ch) noexcept { return static_cast<char_type>(ch); }
    /**
     * @brief Convert character to int_type.
     * @param c Source character.
     * @return Converted integer.
     */
    static constexpr int_type to_int_type(const char_type& c) noexcept { return static_cast<unsigned char>(c); }
    /**
     * @brief Compare characters for equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq_int_type(const int_type& a, const int_type& b) noexcept { return a == b; }
    /**
     * @brief End-of-file marker.
     * @return EOF integer value.
     */
    static constexpr int_type eof() noexcept { return static_cast<int_type>(-1); }
    /**
     * @brief Not-EOF marker.
     * @param ch Integer to test.
     * @return ch when not EOF.
     */
    static constexpr int_type not_eof(const int_type& ch) noexcept { return eq_int_type(ch, eof()) ? int_type(0) : ch; }
    /**
     * @brief Move characters to possibly overlapping destination.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void move(char_type* dst, const char_type* src, size_t n) noexcept
    {
        if (dst == src || n == 0UL) {
            return;
        }
        if (dst < src) {
            for (size_t i = 0UL; i < n; ++i) {
                dst[i] = src[i];
            }
        } else {
            for (size_t i = n; i > 0UL; --i) {
                dst[i - 1UL] = src[i - 1UL];
            }
        }
    }
    /**
     * @brief Copy characters.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void copy(char_type* dst, const char_type* src, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            dst[i] = src[i];
        }
    }
    /**
     * @brief Assign a run of characters to a fill value.
     * @param s Destination.
     * @param n Character count.
     * @param ch Fill character.
     * @return Assigned pointer.
     */
    static constexpr char_type* assign(char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            s[i] = ch;
        }
        return s;
    }
};
#endif

/**
 * @brief char_traits specialization for wchar_t.
 */
#if !defined(__POSIXCC__)
// [gap G5-044] posixcc mis-resolves a full specialization with members as a template argument.
template <>
struct char_traits<wchar_t> {
    /// Character type.
    using char_type = wchar_t;
    /// Integer type representing a character.
    using int_type = unsigned int;
    /// Position type in a stream.
    using pos_type = unsigned long;
    /// Offset type in a stream.
    using off_type = long;
    /// Multistate type for encodings.
    using state_type = unsigned long;

    /**
     * @brief Assign one character to another.
     * @param c Destination character reference.
     * @param ch Source character.
     */
    static constexpr void assign(char_type& c, const char_type& ch) noexcept { c = ch; }
    /**
     * @brief Test character equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq(const char_type& a, const char_type& b) noexcept { return a == b; }
    /**
     * @brief Test character ordering.
     * @param a First character.
     * @param b Second character.
     * @return True when a sorts before b.
     */
    static constexpr bool lt(const char_type& a, const char_type& b) noexcept { return a < b; }
    /**
     * @brief Compare character sequences.
     * @param a First sequence.
     * @param b Second sequence.
     * @param n Character count.
     * @return Negative/zero/positive ordering result.
     */
    static constexpr int compare(const char_type* a, const char_type* b, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (lt(a[i], b[i])) {
                return -1;
            }
            if (lt(b[i], a[i])) {
                return 1;
            }
        }
        return 0;
    }
    /**
     * @brief Length of a null-terminated character sequence.
     * @param s Null-terminated sequence.
     * @return Character count excluding the terminator.
     */
    static constexpr size_t length(const char_type* s) noexcept
    {
        size_t len = 0UL;
        while (!eq(s[len], char_type())) {
            ++len;
        }
        return len;
    }
    /**
     * @brief Find first occurrence of a character in a sequence.
     * @param s Sequence to scan.
     * @param n Character count.
     * @param ch Character to find.
     * @return Pointer to the match, or nullptr.
     */
    static constexpr const char_type* find(const char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (eq(s[i], ch)) {
                return s + i;
            }
        }
        return nullptr;
    }
    /**
     * @brief Convert character to char_type.
     * @param ch Source character.
     * @return Converted character.
     */
    static constexpr char_type to_char_type(const int_type& ch) noexcept { return static_cast<char_type>(ch); }
    /**
     * @brief Convert character to int_type.
     * @param c Source character.
     * @return Converted integer.
     */
    static constexpr int_type to_int_type(const char_type& c) noexcept { return static_cast<int_type>(c); }
    /**
     * @brief Compare characters for equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq_int_type(const int_type& a, const int_type& b) noexcept { return a == b; }
    /**
     * @brief End-of-file marker.
     * @return EOF integer value.
     */
    static constexpr int_type eof() noexcept { return static_cast<int_type>(-1); }
    /**
     * @brief Not-EOF marker.
     * @param ch Integer to test.
     * @return ch when not EOF.
     */
    static constexpr int_type not_eof(const int_type& ch) noexcept { return eq_int_type(ch, eof()) ? int_type(0) : ch; }
    /**
     * @brief Move characters to possibly overlapping destination.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void move(char_type* dst, const char_type* src, size_t n) noexcept
    {
        if (dst == src || n == 0UL) {
            return;
        }
        if (dst < src) {
            for (size_t i = 0UL; i < n; ++i) {
                dst[i] = src[i];
            }
        } else {
            for (size_t i = n; i > 0UL; --i) {
                dst[i - 1UL] = src[i - 1UL];
            }
        }
    }
    /**
     * @brief Copy characters.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void copy(char_type* dst, const char_type* src, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            dst[i] = src[i];
        }
    }
    /**
     * @brief Assign a run of characters to a fill value.
     * @param s Destination.
     * @param n Character count.
     * @param ch Fill character.
     * @return Assigned pointer.
     */
    static constexpr char_type* assign(char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            s[i] = ch;
        }
        return s;
    }
};
#endif

/**
 * @brief char_traits specialization for char8_t.
 */
#if !defined(__POSIXCC__)
// [gap G5-044] posixcc mis-resolves a full specialization with members as a template argument.
template <>
struct char_traits<char8_t> {
    /// Character type.
    using char_type = char8_t;
    /// Integer type representing a character.
    using int_type = unsigned int;
    /// Position type in a stream.
    using pos_type = unsigned long;
    /// Offset type in a stream.
    using off_type = long;
    /// Multistate type for encodings.
    using state_type = unsigned long;

    /**
     * @brief Assign one character to another.
     * @param c Destination character reference.
     * @param ch Source character.
     */
    static constexpr void assign(char_type& c, const char_type& ch) noexcept { c = ch; }
    /**
     * @brief Test character equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq(const char_type& a, const char_type& b) noexcept { return a == b; }
    /**
     * @brief Test character ordering.
     * @param a First character.
     * @param b Second character.
     * @return True when a sorts before b.
     */
    static constexpr bool lt(const char_type& a, const char_type& b) noexcept { return a < b; }
    /**
     * @brief Compare character sequences.
     * @param a First sequence.
     * @param b Second sequence.
     * @param n Character count.
     * @return Negative/zero/positive ordering result.
     */
    static constexpr int compare(const char_type* a, const char_type* b, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (lt(a[i], b[i])) {
                return -1;
            }
            if (lt(b[i], a[i])) {
                return 1;
            }
        }
        return 0;
    }
    /**
     * @brief Length of a null-terminated character sequence.
     * @param s Null-terminated sequence.
     * @return Character count excluding the terminator.
     */
    static constexpr size_t length(const char_type* s) noexcept
    {
        size_t len = 0UL;
        while (!eq(s[len], char_type())) {
            ++len;
        }
        return len;
    }
    /**
     * @brief Find first occurrence of a character in a sequence.
     * @param s Sequence to scan.
     * @param n Character count.
     * @param ch Character to find.
     * @return Pointer to the match, or nullptr.
     */
    static constexpr const char_type* find(const char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (eq(s[i], ch)) {
                return s + i;
            }
        }
        return nullptr;
    }
    /**
     * @brief Convert character to char_type.
     * @param ch Source character.
     * @return Converted character.
     */
    static constexpr char_type to_char_type(const int_type& ch) noexcept { return static_cast<char_type>(ch); }
    /**
     * @brief Convert character to int_type.
     * @param c Source character.
     * @return Converted integer.
     */
    static constexpr int_type to_int_type(const char_type& c) noexcept { return static_cast<int_type>(c); }
    /**
     * @brief Compare characters for equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq_int_type(const int_type& a, const int_type& b) noexcept { return a == b; }
    /**
     * @brief End-of-file marker.
     * @return EOF integer value.
     */
    static constexpr int_type eof() noexcept { return static_cast<int_type>(-1); }
    /**
     * @brief Not-EOF marker.
     * @param ch Integer to test.
     * @return ch when not EOF.
     */
    static constexpr int_type not_eof(const int_type& ch) noexcept { return eq_int_type(ch, eof()) ? int_type(0) : ch; }
    /**
     * @brief Move characters to possibly overlapping destination.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void move(char_type* dst, const char_type* src, size_t n) noexcept
    {
        if (dst == src || n == 0UL) {
            return;
        }
        if (dst < src) {
            for (size_t i = 0UL; i < n; ++i) {
                dst[i] = src[i];
            }
        } else {
            for (size_t i = n; i > 0UL; --i) {
                dst[i - 1UL] = src[i - 1UL];
            }
        }
    }
    /**
     * @brief Copy characters.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void copy(char_type* dst, const char_type* src, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            dst[i] = src[i];
        }
    }
    /**
     * @brief Assign a run of characters to a fill value.
     * @param s Destination.
     * @param n Character count.
     * @param ch Fill character.
     * @return Assigned pointer.
     */
    static constexpr char_type* assign(char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            s[i] = ch;
        }
        return s;
    }
};
#endif

/**
 * @brief char_traits specialization for char16_t.
 */
#if !defined(__POSIXCC__)
// [gap G5-044] posixcc mis-resolves a full specialization with members as a template argument.
template <>
struct char_traits<char16_t> {
    /// Character type.
    using char_type = char16_t;
    /// Integer type representing a character.
    using int_type = unsigned short;
    /// Position type in a stream.
    using pos_type = unsigned long;
    /// Offset type in a stream.
    using off_type = long;
    /// Multistate type for encodings.
    using state_type = unsigned long;

    /**
     * @brief Assign one character to another.
     * @param c Destination character reference.
     * @param ch Source character.
     */
    static constexpr void assign(char_type& c, const char_type& ch) noexcept { c = ch; }
    /**
     * @brief Test character equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq(const char_type& a, const char_type& b) noexcept { return a == b; }
    /**
     * @brief Test character ordering.
     * @param a First character.
     * @param b Second character.
     * @return True when a sorts before b.
     */
    static constexpr bool lt(const char_type& a, const char_type& b) noexcept { return a < b; }
    /**
     * @brief Compare character sequences.
     * @param a First sequence.
     * @param b Second sequence.
     * @param n Character count.
     * @return Negative/zero/positive ordering result.
     */
    static constexpr int compare(const char_type* a, const char_type* b, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (lt(a[i], b[i])) {
                return -1;
            }
            if (lt(b[i], a[i])) {
                return 1;
            }
        }
        return 0;
    }
    /**
     * @brief Length of a null-terminated character sequence.
     * @param s Null-terminated sequence.
     * @return Character count excluding the terminator.
     */
    static constexpr size_t length(const char_type* s) noexcept
    {
        size_t len = 0UL;
        while (!eq(s[len], char_type())) {
            ++len;
        }
        return len;
    }
    /**
     * @brief Find first occurrence of a character in a sequence.
     * @param s Sequence to scan.
     * @param n Character count.
     * @param ch Character to find.
     * @return Pointer to the match, or nullptr.
     */
    static constexpr const char_type* find(const char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (eq(s[i], ch)) {
                return s + i;
            }
        }
        return nullptr;
    }
    /**
     * @brief Convert character to char_type.
     * @param ch Source character.
     * @return Converted character.
     */
    static constexpr char_type to_char_type(const int_type& ch) noexcept { return static_cast<char_type>(ch); }
    /**
     * @brief Convert character to int_type.
     * @param c Source character.
     * @return Converted integer.
     */
    static constexpr int_type to_int_type(const char_type& c) noexcept { return static_cast<int_type>(c); }
    /**
     * @brief Compare characters for equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq_int_type(const int_type& a, const int_type& b) noexcept { return a == b; }
    /**
     * @brief End-of-file marker.
     * @return EOF integer value.
     */
    static constexpr int_type eof() noexcept { return static_cast<int_type>(-1); }
    /**
     * @brief Not-EOF marker.
     * @param ch Integer to test.
     * @return ch when not EOF.
     */
    static constexpr int_type not_eof(const int_type& ch) noexcept { return eq_int_type(ch, eof()) ? int_type(0) : ch; }
    /**
     * @brief Move characters to possibly overlapping destination.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void move(char_type* dst, const char_type* src, size_t n) noexcept
    {
        if (dst == src || n == 0UL) {
            return;
        }
        if (dst < src) {
            for (size_t i = 0UL; i < n; ++i) {
                dst[i] = src[i];
            }
        } else {
            for (size_t i = n; i > 0UL; --i) {
                dst[i - 1UL] = src[i - 1UL];
            }
        }
    }
    /**
     * @brief Copy characters.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void copy(char_type* dst, const char_type* src, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            dst[i] = src[i];
        }
    }
    /**
     * @brief Assign a run of characters to a fill value.
     * @param s Destination.
     * @param n Character count.
     * @param ch Fill character.
     * @return Assigned pointer.
     */
    static constexpr char_type* assign(char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            s[i] = ch;
        }
        return s;
    }
};
#endif

/**
 * @brief char_traits specialization for char32_t.
 */
#if !defined(__POSIXCC__)
// [gap G5-044] posixcc mis-resolves a full specialization with members as a template argument.
template <>
struct char_traits<char32_t> {
    /// Character type.
    using char_type = char32_t;
    /// Integer type representing a character.
    using int_type = unsigned int;
    /// Position type in a stream.
    using pos_type = unsigned long;
    /// Offset type in a stream.
    using off_type = long;
    /// Multistate type for encodings.
    using state_type = unsigned long;

    /**
     * @brief Assign one character to another.
     * @param c Destination character reference.
     * @param ch Source character.
     */
    static constexpr void assign(char_type& c, const char_type& ch) noexcept { c = ch; }
    /**
     * @brief Test character equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq(const char_type& a, const char_type& b) noexcept { return a == b; }
    /**
     * @brief Test character ordering.
     * @param a First character.
     * @param b Second character.
     * @return True when a sorts before b.
     */
    static constexpr bool lt(const char_type& a, const char_type& b) noexcept { return a < b; }
    /**
     * @brief Compare character sequences.
     * @param a First sequence.
     * @param b Second sequence.
     * @param n Character count.
     * @return Negative/zero/positive ordering result.
     */
    static constexpr int compare(const char_type* a, const char_type* b, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (lt(a[i], b[i])) {
                return -1;
            }
            if (lt(b[i], a[i])) {
                return 1;
            }
        }
        return 0;
    }
    /**
     * @brief Length of a null-terminated character sequence.
     * @param s Null-terminated sequence.
     * @return Character count excluding the terminator.
     */
    static constexpr size_t length(const char_type* s) noexcept
    {
        size_t len = 0UL;
        while (!eq(s[len], char_type())) {
            ++len;
        }
        return len;
    }
    /**
     * @brief Find first occurrence of a character in a sequence.
     * @param s Sequence to scan.
     * @param n Character count.
     * @param ch Character to find.
     * @return Pointer to the match, or nullptr.
     */
    static constexpr const char_type* find(const char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            if (eq(s[i], ch)) {
                return s + i;
            }
        }
        return nullptr;
    }
    /**
     * @brief Convert character to char_type.
     * @param ch Source character.
     * @return Converted character.
     */
    static constexpr char_type to_char_type(const int_type& ch) noexcept { return static_cast<char_type>(ch); }
    /**
     * @brief Convert character to int_type.
     * @param c Source character.
     * @return Converted integer.
     */
    static constexpr int_type to_int_type(const char_type& c) noexcept { return static_cast<int_type>(c); }
    /**
     * @brief Compare characters for equality.
     * @param a First character.
     * @param b Second character.
     * @return True when equal.
     */
    static constexpr bool eq_int_type(const int_type& a, const int_type& b) noexcept { return a == b; }
    /**
     * @brief End-of-file marker.
     * @return EOF integer value.
     */
    static constexpr int_type eof() noexcept { return static_cast<int_type>(-1); }
    /**
     * @brief Not-EOF marker.
     * @param ch Integer to test.
     * @return ch when not EOF.
     */
    static constexpr int_type not_eof(const int_type& ch) noexcept { return eq_int_type(ch, eof()) ? int_type(0) : ch; }
    /**
     * @brief Move characters to possibly overlapping destination.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void move(char_type* dst, const char_type* src, size_t n) noexcept
    {
        if (dst == src || n == 0UL) {
            return;
        }
        if (dst < src) {
            for (size_t i = 0UL; i < n; ++i) {
                dst[i] = src[i];
            }
        } else {
            for (size_t i = n; i > 0UL; --i) {
                dst[i - 1UL] = src[i - 1UL];
            }
        }
    }
    /**
     * @brief Copy characters.
     * @param dst Destination.
     * @param src Source.
     * @param n Character count.
     */
    static constexpr void copy(char_type* dst, const char_type* src, size_t n) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            dst[i] = src[i];
        }
    }
    /**
     * @brief Assign a run of characters to a fill value.
     * @param s Destination.
     * @param n Character count.
     * @param ch Fill character.
     * @return Assigned pointer.
     */
    static constexpr char_type* assign(char_type* s, size_t n, const char_type& ch) noexcept
    {
        for (size_t i = 0UL; i < n; ++i) {
            s[i] = ch;
        }
        return s;
    }
};
#endif

} // namespace std
