/** @file __random_engines.hpp
 * @brief Implement C++23 [rand.eng] and [rand.adapt].
 */
#pragma once
#include "__random.hpp"
#include <initializer_list>
#include <iosfwd>
#include <iterator>
#include <vector>
namespace std {
template <typename UIntType, UIntType a, UIntType c, UIntType m> class linear_congruential_engine {
    static_assert(m == 0u
            || (static_cast<UIntType>(a) < static_cast<UIntType>(m)
                && static_cast<UIntType>(c) < static_cast<UIntType>(m)),
        "linear_congruential_engine requires a < m and c < m when m != 0");
    UIntType __state;

public:
    using result_type                         = UIntType;
    static constexpr result_type multiplier   = a;
    static constexpr result_type increment    = c;
    static constexpr result_type modulus      = m;
    static constexpr result_type default_seed = 1u;

    static constexpr result_type min() noexcept
    {
        return c == 0u ? 1u : 0u;
    }
    static constexpr result_type max() noexcept
    {
        // [rand.eng.lcong] Unsigned subtraction wraps for a full-width modulus.
        return static_cast<result_type>(static_cast<result_type>(m) - 1u);
    }

    linear_congruential_engine() noexcept
    {
        seed(default_seed);
    }
    explicit linear_congruential_engine(result_type s) noexcept
        : __state(0u)
    {
        seed(s);
    }
    void seed(result_type s = default_seed) noexcept
    {
        if constexpr (m == 0u) {
            __state = (s == 0u && c == 0u) ? result_type(1u) : s;
        } else {
            const result_type mod = s % static_cast<UIntType>(m);
            __state               = (mod == 0u && c == 0u) ? result_type(1u) : mod;
        }
    }

private:
    /** @brief Add two residues without overflow [rand.eng.lcong].
     * @satisfies REQ-CPP23-STDLIB-17C-L29
     */
    static result_type __add(result_type x, result_type y) noexcept
    {
        const result_type gap = static_cast<result_type>(m) - y;
        return x >= gap ? x - gap : x + y;
    }

public:
    /** @brief Reduce wide products by successive doubling [rand.eng.lcong].
     * @satisfies REQ-CPP23-STDLIB-17C-L29
     */
    result_type operator()() noexcept
    {
        const result_type factor = static_cast<result_type>(a);
        const result_type offset = static_cast<result_type>(c);
        if constexpr (m == 0u) {
            __state = static_cast<result_type>(static_cast<uint64_t>(factor) * __state + offset);
        } else if constexpr (sizeof(UIntType) <= 4) {
            __state = static_cast<result_type>(
                (static_cast<uint64_t>(factor) * __state + offset) % static_cast<UIntType>(m));
        } else {
            result_type sum = offset;
            for (result_type bits = factor; bits != 0; bits >>= 1) {
                if ((bits & 1u) != 0) {
                    sum = __add(sum, __state);
                }
                __state = __add(__state, __state);
            }
            __state = sum;
        }
        return __state;
    }
    void discard(unsigned long long z) noexcept
    {
        for (unsigned long long i = 0; i < z; ++i) {
            (void)(*this)();
        }
    }
    friend bool operator==(const linear_congruential_engine& lhs, const linear_congruential_engine& rhs) noexcept
    {
        return lhs.__state == rhs.__state;
    }
    friend bool operator!=(const linear_congruential_engine& lhs, const linear_congruential_engine& rhs) noexcept
    {
        return !(lhs == rhs);
    }
    /** @brief Construct from sequence words [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L26 */
    template <typename Seq>
        requires requires(Seq& source, uint32_t* ptr) { source.generate(ptr, ptr); }
    explicit linear_congruential_engine(Seq& seq)
    {
        seed(seq);
    }
    /** @brief Replace all state from the sequence [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L26 */
    template <typename Seq>
        requires requires(Seq& source, uint32_t* ptr) { source.generate(ptr, ptr); }
    void seed(Seq& seq)
    {
        constexpr size_t count = max() > 0xffffffffULL ? 2 : 1;
        vector<uint32_t> words(count + 3);
        uint32_t* first = words.data();
        seq.generate(first, first + count + 3);
        uint64_t value = words[3];
        if constexpr (count == 2) {
            value |= static_cast<uint64_t>(words[4]) << 32;
        }
        seed(static_cast<result_type>(value));
    }
    /** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
    template <typename C, typename Traits> void __write(basic_ostream<C, Traits>& out) const
    {
        out << __state;
    }
    /** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
    template <typename C, typename Traits> void __read(basic_istream<C, Traits>& in)
    {
        in >> __state;
    }
};

/** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
template <typename C, typename Traits, typename UIntType, UIntType a, UIntType c, UIntType m>
basic_ostream<C, Traits>& operator<<(
    basic_ostream<C, Traits>& stream, const linear_congruential_engine<UIntType, a, c, m>& engine)
{
    engine.__write(stream);
    return stream;
}

/** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
template <typename C, typename Traits, typename UIntType, UIntType a, UIntType c, UIntType m>
basic_istream<C, Traits>& operator>>(
    basic_istream<C, Traits>& stream, linear_congruential_engine<UIntType, a, c, m>& engine)
{
    linear_congruential_engine<UIntType, a, c, m> next;
    next.__read(stream);
    if (stream) {
        engine = next;
    }
    return stream;
}

using minstd_rand0 = linear_congruential_engine<uint32_t, 16807, 0, 2147483647>;
using minstd_rand  = linear_congruential_engine<uint32_t, 48271, 0, 2147483647>;

template <typename UIntType, size_t w, size_t n, size_t m, size_t r, UIntType a, size_t u, UIntType d, size_t s,
    UIntType b, size_t t, UIntType c, size_t l, UIntType f>
class mersenne_twister_engine {
    UIntType __mt[n] {};
    size_t __idx = 0;

    void __twist() noexcept
    {
        constexpr UIntType lower_mask = (UIntType(1) << r) - 1;
        constexpr UIntType upper_mask = ~lower_mask;
        const size_t i                = __idx;
        const UIntType x              = (__mt[i] & upper_mask) | (__mt[(i + 1) % n] & lower_mask);
        __mt[i]                       = __mt[(i + m) % n] ^ (x >> 1) ^ ((x & 1u) ? a : 0u);
    }

public:
    using result_type                  = UIntType;
    static constexpr size_t word_size  = w; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr size_t state_size = n; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr size_t shift_size = m; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr size_t mask_bits  = r; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr UIntType xor_mask
        = static_cast<UIntType>(a); ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L16
    static constexpr size_t tempering_u = u; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr UIntType tempering_d
        = static_cast<UIntType>(d); ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L16
    static constexpr size_t tempering_s = s; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr UIntType tempering_b
        = static_cast<UIntType>(b); ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L16
    static constexpr size_t tempering_t = t; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr UIntType tempering_c
        = static_cast<UIntType>(c); ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L16
    static constexpr size_t tempering_l = l; ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L15
    static constexpr UIntType initialization_multiplier
        = static_cast<UIntType>(f); ///< Engine parameter [rand.eng.mers]. @satisfies REQ-CPP23-STDLIB-17C-L16
    static constexpr result_type default_seed = 5489u;

    static constexpr result_type min() noexcept
    {
        return 0;
    }
    /** @brief Return the largest engine word without shifting by the word width.
     * @satisfies REQ-CPP23-27-02-L08
     */
    static constexpr result_type max() noexcept
    {
        return static_cast<result_type>(~0ULL >> (64u - w));
    }

    mersenne_twister_engine() noexcept
    {
        seed(default_seed);
    }
    explicit mersenne_twister_engine(result_type sd) noexcept
    {
        seed(sd);
    }
    void seed(result_type sd = default_seed) noexcept
    {
        __mt[0] = sd & max();
        for (size_t i = 1; i < n; ++i) {
            __mt[i] = static_cast<UIntType>(f * (__mt[i - 1] ^ (__mt[i - 1] >> (w - 2))) + i) & max();
        }
        __idx = 0;
    }
    void discard(unsigned long long z) noexcept
    {
        for (unsigned long long i = 0; i < z; ++i) {
            (void)(*this)();
        }
    }
    result_type operator()() noexcept
    {
        __twist();
        UIntType y = __mt[__idx];
        __idx      = (__idx + 1) % n;
        y ^= ((y >> u) & d);
        y ^= ((y << s) & b);
        y ^= ((y << t) & c);
        y ^= (y >> l);
        return y;
    }
    friend bool operator==(const mersenne_twister_engine& lhs, const mersenne_twister_engine& rhs) noexcept
    {
        for (size_t i = 0; i < n; ++i) {
            if (lhs.__mt[(lhs.__idx + i) % n] != rhs.__mt[(rhs.__idx + i) % n]) {
                return false;
            }
        }
        return true;
    }
    friend bool operator!=(const mersenne_twister_engine& lhs, const mersenne_twister_engine& rhs) noexcept
    {
        return !(lhs == rhs);
    }
    /** @brief Construct from sequence words [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L26 */
    template <typename Seq>
        requires requires(Seq& source, uint32_t* ptr) { source.generate(ptr, ptr); }
    explicit mersenne_twister_engine(Seq& seq)
    {
        seed(seq);
    }
    /** @brief Replace all state from the sequence [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L26 */
    template <typename Seq>
        requires requires(Seq& source, uint32_t* ptr) { source.generate(ptr, ptr); }
    void seed(Seq& seq)
    {
        constexpr size_t count = (w + 31) / 32;
        vector<uint32_t> words(count * n);
        uint32_t* first = words.data();
        seq.generate(first, first + count * n);
        for (size_t i = 0; i < n; ++i) {
            uint64_t value = words[i * count];
            if constexpr (count == 2) {
                value |= static_cast<uint64_t>(words[i * count + 1]) << 32;
            }
            __mt[i] = static_cast<result_type>(value) & max();
        }
        __idx              = 0;
        result_type active = __mt[0] >> r;
        for (size_t i = 1; i < n; ++i) {
            active |= __mt[i];
        }
        if (active == 0) {
            __mt[0] = static_cast<UIntType>(1) << (w - 1);
        }
    }
    /** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
    template <typename C, typename Traits> void __write(basic_ostream<C, Traits>& out) const
    {
        out << __mt[__idx];
        for (size_t i = 1; i < n; ++i) {
            out << C(' ') << __mt[(__idx + i) % n];
        }
    }
    /** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
    template <typename C, typename Traits> void __read(basic_istream<C, Traits>& in)
    {
        __idx = 0;
        for (size_t i = 0; i < n; ++i) {
            in >> __mt[i];
        }
    }
};

/** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
template <typename C, typename Traits, typename UIntType, size_t w, size_t n, size_t m, size_t r, UIntType a, size_t u,
    UIntType d, size_t s, UIntType b, size_t t, UIntType c, size_t l, UIntType f>
basic_ostream<C, Traits>& operator<<(basic_ostream<C, Traits>& stream,
    const mersenne_twister_engine<UIntType, w, n, m, r, a, u, d, s, b, t, c, l, f>& engine)
{
    engine.__write(stream);
    return stream;
}

/** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
template <typename C, typename Traits, typename UIntType, size_t w, size_t n, size_t m, size_t r, UIntType a, size_t u,
    UIntType d, size_t s, UIntType b, size_t t, UIntType c, size_t l, UIntType f>
basic_istream<C, Traits>& operator>>(
    basic_istream<C, Traits>& stream, mersenne_twister_engine<UIntType, w, n, m, r, a, u, d, s, b, t, c, l, f>& engine)
{
    mersenne_twister_engine<UIntType, w, n, m, r, a, u, d, s, b, t, c, l, f> next;
    next.__read(stream);
    if (stream) {
        engine = next;
    }
    return stream;
}

using mt19937 = mersenne_twister_engine<uint32_t, 32, 624, 397, 31, 0x9908b0dfUL, 11, 0xffffffffUL, 7, 0x9d2c5680UL, 15,
    0xefc60000UL, 18, 1812433253UL>;
using mt19937_64 = mersenne_twister_engine<uint64_t, 64, 312, 156, 31, 0xb5026f5aa96619e9ULL, 29, 0x5555555555555555ULL,
    17, 0x71d67fffeda60000ULL, 37, 0xfff7eee000000000ULL, 43, 6364136223846793005ULL>;

/**
 * @brief Sequence generator producing deterministic 32-bit seed words [ISO/IEC 14882:2024 §28.5.7.1].
 */
class seed_seq {
    vector<uint32_t> __v {};

public:
    using result_type                    = uint32_t;
    seed_seq() noexcept                  = default;
    seed_seq(const seed_seq&)            = delete;
    seed_seq& operator=(const seed_seq&) = delete;
    seed_seq(initializer_list<uint32_t> il)
        : __v(il)
    {
    }
    template <typename T>
        requires is_integral_v<T>
    seed_seq(initializer_list<T> il)
    {
        for (const T& x : il) {
            __v.push_back(static_cast<uint32_t>(x) & 0xffffffffu);
        }
    }
    template <typename InputIt> seed_seq(InputIt first, InputIt last)
    {
        static_assert(is_integral_v<typename iterator_traits<InputIt>::value_type>);
        for (; first != last; ++first) {
            __v.push_back(static_cast<uint32_t>(*first) & 0xffffffffu);
        }
    }
    size_t size() const noexcept
    {
        return __v.size();
    }
    template <typename OutputIt> void param(OutputIt dest) const
    {
        for (uint32_t w : __v) {
            *dest++ = w;
        }
    }

private:
    /** @brief Select the mixing distance for the output length [rand.util.seedseq].
     * @satisfies REQ-CPP23-STDLIB-17C-L22
     */
    static size_t __distance(size_t n)
    {
        if (n >= 623) {
            return 11;
        }
        if (n >= 68) {
            return 7;
        }
        if (n >= 39) {
            return 5;
        }
        return n >= 7 ? 3 : (n - 1) / 2;
    }

public:
    /** @brief Mix seed words with the two passes in [rand.util.seedseq].
     * @satisfies REQ-CPP23-STDLIB-17C-L22
     */
    template <typename RandomAccessIt> void generate(RandomAccessIt first, RandomAccessIt last) const
    {
        if (first == last) {
            return;
        }
        const size_t n = static_cast<size_t>(last - first);
        const size_t t = __distance(n);
        const size_t p = (n - t) / 2;
        const size_t q = p + t;
        const size_t m = n > __v.size() ? n : __v.size() + 1;
        for (size_t i = 0; i < n; ++i) {
            first[i] = 0x8b8b8b8bu;
        }
        for (size_t k = 0; k < m; ++k) {
            const size_t i     = k % n;
            const size_t j     = (i + p) % n;
            const size_t l     = (i + q) % n;
            const uint32_t x   = first[i] ^ first[j] ^ first[(i + n - 1) % n];
            const uint32_t a   = static_cast<uint32_t>(1664525ULL * (x ^ (x >> 27)));
            const size_t extra = k == 0 ? __v.size() : (k <= __v.size() ? __v[k - 1] : 0);
            const uint32_t b   = static_cast<uint32_t>(a + i + extra);
            first[j]           = static_cast<uint32_t>(static_cast<uint64_t>(first[j]) + a);
            first[l]           = static_cast<uint32_t>(static_cast<uint64_t>(first[l]) + b);
            first[i]           = b;
        }
        for (size_t k = m; k < m + n; ++k) {
            const size_t i = k % n;
            const size_t j = (i + p) % n;
            const size_t l = (i + q) % n;
            const uint32_t x
                = static_cast<uint32_t>(static_cast<uint64_t>(first[i]) + first[j] + first[(i + n - 1) % n]);
            const uint32_t a = static_cast<uint32_t>(1566083941ULL * (x ^ (x >> 27)));
            const uint32_t b = static_cast<uint32_t>(0x100000000ULL + a - static_cast<uint32_t>(i));
            first[j] ^= a;
            first[l] ^= b;
            first[i] = b;
        }
    }
};

template <typename UIntType, size_t w, size_t s, size_t r> class subtract_with_carry_engine {
    UIntType __x[r] {};
    UIntType __carry {};
    size_t __idx = 0;

    /** @brief Combine consecutive words [rand.eng.sub]. @satisfies REQ-CPP23-STDLIB-17C-L32 */
    static constexpr UIntType __combine(uint64_t lo, uint64_t hi) noexcept
    {
#if defined(__CENTURION__)
        if constexpr (sizeof(UIntType) > 8) {
            const UIntType word(lo, hi);
            return word;
        }
#else
        if constexpr (sizeof(UIntType) > 8) {
            return (static_cast<UIntType>(hi) << 64) | lo;
        }
#endif
        return UIntType(lo);
    }
    /** @brief Reduce the seed before narrowing [rand.eng.sub]. @satisfies REQ-CPP23-STDLIB-17C-L32 */
    static uint32_t __initial(UIntType sd) noexcept
    {
        if (sd == 0) {
            return 19780503u;
        }
        constexpr uint64_t modulus = 2147483563ULL;
#if defined(__CENTURION__)
        if constexpr (sizeof(UIntType) > 8) {
            constexpr uint64_t half = (1ULL << 32) % modulus;
            const uint64_t upper    = ((sd.high % modulus) * half % modulus) * half;
            return static_cast<uint32_t>((upper + sd.low % modulus) % modulus);
        } else
#endif
        {
            return static_cast<uint32_t>(sd % modulus);
        }
    }

public:
    using result_type                         = UIntType;
    static constexpr size_t word_size         = w;
    static constexpr size_t short_lag         = s;
    static constexpr size_t long_lag          = r;
    static constexpr result_type default_seed = 19780503u;

    static constexpr result_type min() noexcept
    {
        return UIntType(0UL);
    }
    static constexpr result_type max() noexcept
    {
        if constexpr (w > 64) {
            return __combine(~0ULL, ~0ULL >> (128u - w));
        } else {
            return UIntType(~0ULL >> (64u - w));
        }
    }

    subtract_with_carry_engine() noexcept
    {
        seed(default_seed);
    }
    explicit subtract_with_carry_engine(result_type sd) noexcept
    {
        seed(sd);
    }
    /** @brief Assemble each state word from successive 32-bit positions [rand.eng.sub].
     * @param sd Use the default seed for zero.
     * @satisfies REQ-CPP23-27-02-L08
     */
    void seed(result_type sd = default_seed) noexcept
    {
        linear_congruential_engine<uint32_t, 40014u, 0u, 2147483563u> lcg(__initial(sd));
        for (size_t i = 0; i < r; ++i) {
            uint64_t word = lcg();
            if constexpr (w > 32) {
                word |= static_cast<uint64_t>(lcg()) << 32;
            }
            uint64_t upper = 0;
            if constexpr (w > 64) {
                upper = lcg();
            }
            if constexpr (w > 96) {
                upper |= static_cast<uint64_t>(lcg()) << 32;
            }
            __x[i] = __combine(word, upper) & max();
        }
        __carry = (__x[r - 1] == 0) ? 1 : 0;
        __idx   = 0;
    }
    result_type operator()() noexcept
    {
        const size_t i_s   = (__idx + r - s) % r;
        const size_t i_r   = __idx;
        const UIntType xs  = __x[i_s];
        const UIntType xr  = __x[i_r];
        const UIntType out = (xs - xr - __carry) & max();
        __carry            = xs < xr || (xs == xr && __carry != 0) ? 1 : 0;
        __x[__idx]         = out;
        __idx              = (__idx + 1) % r;
        return out;
    }
    void discard(unsigned long long z) noexcept
    {
        for (unsigned long long i = 0; i < z; ++i) {
            (void)(*this)();
        }
    }
    friend bool operator==(const subtract_with_carry_engine& a, const subtract_with_carry_engine& b) noexcept
    {
        if (a.__carry != b.__carry) {
            return false;
        }
        for (size_t i = 0; i < r; ++i) {
            if (a.__x[(a.__idx + i) % r] != b.__x[(b.__idx + i) % r]) {
                return false;
            }
        }
        return true;
    }
    friend bool operator!=(const subtract_with_carry_engine& a, const subtract_with_carry_engine& b) noexcept
    {
        return !(a == b);
    }
    /** @brief Construct from sequence words [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L26 */
    template <typename Seq>
        requires requires(Seq& source, uint32_t* ptr) { source.generate(ptr, ptr); }
    explicit subtract_with_carry_engine(Seq& seq)
    {
        seed(seq);
    }
    /** @brief Replace all state from the sequence [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L26 */
    template <typename Seq>
        requires requires(Seq& source, uint32_t* ptr) { source.generate(ptr, ptr); }
    void seed(Seq& seq)
    {
        constexpr size_t count = (w + 31) / 32;
        vector<uint32_t> words(count * r);
        uint32_t* first = words.data();
        seq.generate(first, first + count * r);
        for (size_t i = 0; i < r; ++i) {
            uint64_t value = words[i * count];
            if constexpr (count >= 2) {
                value |= static_cast<uint64_t>(words[i * count + 1]) << 32;
            }
            uint64_t upper = 0;
            if constexpr (count >= 3) {
                upper = words[i * count + 2];
            }
            if constexpr (count == 4) {
                upper |= static_cast<uint64_t>(words[i * count + 3]) << 32;
            }
            __x[i] = __combine(value, upper) & max();
        }
        __idx   = 0;
        __carry = __x[r - 1] == 0 ? 1 : 0;
    }
    /** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
    template <typename C, typename Traits> void __write(basic_ostream<C, Traits>& out) const
    {
        out << __x[__idx];
        for (size_t i = 1; i < r; ++i) {
            out << C(' ') << __x[(__idx + i) % r];
        }
        out << C(' ') << __carry;
    }
    /** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
    template <typename C, typename Traits> void __read(basic_istream<C, Traits>& in)
    {
        __idx = 0;
        for (size_t i = 0; i < r; ++i) {
            in >> __x[i];
        }
        in >> __carry;
    }
};

/** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
template <typename C, typename Traits, typename UIntType, size_t w, size_t s, size_t r>
basic_ostream<C, Traits>& operator<<(
    basic_ostream<C, Traits>& stream, const subtract_with_carry_engine<UIntType, w, s, r>& engine)
{
    engine.__write(stream);
    return stream;
}

/** @brief Transfer engine state [rand.req.eng]. @satisfies REQ-CPP23-STDLIB-17C-L25 */
template <typename C, typename Traits, typename UIntType, size_t w, size_t s, size_t r>
basic_istream<C, Traits>& operator>>(
    basic_istream<C, Traits>& stream, subtract_with_carry_engine<UIntType, w, s, r>& engine)
{
    subtract_with_carry_engine<UIntType, w, s, r> next;
    next.__read(stream);
    if (stream) {
        engine = next;
    }
    return stream;
}

} // namespace std
