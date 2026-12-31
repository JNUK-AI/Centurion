/** @file __wide_integer.hpp
 * @brief Two-word integer operations for extended library types.
 */
#pragma once
namespace std {
/** @brief Store the low and high words in little-endian order [cstdint.syn].
 * @satisfies REQ-CPP23-17-01-L17
 */
template <bool Signed> struct __wide_integer {
    unsigned long low; ///< Least significant word. @satisfies REQ-CPP23-17-01-L17
    unsigned long high; ///< Most significant word. @satisfies REQ-CPP23-17-01-L17
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer()
        : low(0)
        , high(0)
    {
    }
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer(unsigned long lo, unsigned long hi)
        : low(lo)
        , high(hi)
    {
    }
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer(int x)
        : low(x)
        , high(x < 0 ? ~0UL : 0UL)
    {
    }
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer(unsigned x)
        : low(x)
        , high(0)
    {
    }
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer(long x)
        : low(x)
        , high(x < 0 ? ~0UL : 0UL)
    {
    }
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer(unsigned long x)
        : low(x)
        , high(0)
    {
    }
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer(long long x)
        : low(x)
        , high(x < 0 ? ~0UL : 0UL)
    {
    }
    /** @brief Initialise the two words. @satisfies REQ-CPP23-17-01-L17 */
    constexpr __wide_integer(unsigned long long x)
        : low(x)
        , high(0)
    {
    }
    /** @brief Compare two extended integers. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr bool operator==(const __wide_integer& a, const __wide_integer& b)
    {
        return a.low == b.low && a.high == b.high;
    }
    /** @brief Compare two extended integers. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr bool operator!=(const __wide_integer& a, const __wide_integer& b)
    {
        return !(a == b);
    }
    /** @brief Compare two extended integers. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr bool operator<(const __wide_integer& a, const __wide_integer& b)
    {
        if (a.high == b.high)
            return a.low < b.low;
        if constexpr (Signed)
            return static_cast<long>(a.high) < static_cast<long>(b.high);
        return a.high < b.high;
    }
    /** @brief Compare two extended integers. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr bool operator<=(const __wide_integer& a, const __wide_integer& b)
    {
        return !(b < a);
    }
    /** @brief Compare two extended integers. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr bool operator>(const __wide_integer& a, const __wide_integer& b)
    {
        return b < a;
    }
    /** @brief Compare two extended integers. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr bool operator>=(const __wide_integer& a, const __wide_integer& b)
    {
        return !(a < b);
    }
    /** @brief Propagate the carry from the low word. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr __wide_integer operator+(const __wide_integer& a, const __wide_integer& b)
    {
        const unsigned long lo = a.low + b.low;
        return __wide_integer(lo, a.high + b.high + (lo < a.low));
    }
    /** @brief Subtract the borrow from the high word. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr __wide_integer operator-(const __wide_integer& a, const __wide_integer& b)
    {
        return __wide_integer(a.low - b.low, a.high - b.high - (a.low < b.low));
    }
    /** @brief Combine the four half-word products and the high cross terms. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr __wide_integer operator*(const __wide_integer& a, const __wide_integer& b)
    {
        const unsigned long a0     = a.low & 0xffffffffUL;
        const unsigned long a1     = a.low >> 32;
        const unsigned long b0     = b.low & 0xffffffffUL;
        const unsigned long b1     = b.low >> 32;
        const unsigned long middle = a1 * b0 + ((a0 * b0) >> 32);
        const unsigned long carry  = ((middle & 0xffffffffUL) + a0 * b1) >> 32;
        const unsigned long upper  = a1 * b1 + (middle >> 32) + carry;
        return __wide_integer(a.low * b.low, upper + a.low * b.high + a.high * b.low);
    }
    /** @brief Mask both words. @satisfies REQ-CPP23-17-01-L17 */
    friend constexpr __wide_integer operator&(const __wide_integer& a, const __wide_integer& b)
    {
        return __wide_integer(a.low & b.low, a.high & b.high);
    }
};
}
/// Signed two-word library integer. @satisfies REQ-CPP23-17-01-L17
using __int128_t = std::__wide_integer<true>;
/// Unsigned two-word library integer. @satisfies REQ-CPP23-17-01-L17
using __uint128_t = std::__wide_integer<false>;
