/** @file random_extended.cpp
 * @brief Check extension arithmetic and [rand.dist.uni.int] across the 64-bit boundary.
 * @verifies REQ-CPP23-7-01-L29
 * @verifies REQ-CPP23-17-01-L17
 * @verifies REQ-CPP23-17-01-L18
 * @verifies REQ-CPP23-STDLIB-17C-L31
 * @verifies REQ-CPP23-STDLIB-17A-L11
 * @verifies REQ-CPP23-STDLIB-17C-L32
 */
#include <random>
int main()
{
    static_assert(sizeof(__int128_t) == 16);
    static_assert(sizeof(__uint128_t) == 16);
    static_assert(std::is_signed_v<__int128_t>);
    static_assert(std::is_unsigned_v<__uint128_t>);
    static_assert(!std::is_class_v<const __uint128_t>);
    static_assert(std::uniform_random_bit_generator<std::subtract_with_carry_engine<__uint128_t, 3, 2, 5>>);
    std::subtract_with_carry_engine<__uint128_t, 99, 2, 5> wide;
    const __uint128_t radix     = static_cast<__uint128_t>(UINT64_MAX) + 1;
    const __uint128_t reference = radix * 3953697881UL + 14760493623119325066UL;
    if (wide() != reference) {
        return 4;
    }
    __int128_t high = static_cast<__int128_t>(INT64_MAX) * 4;
    __int128_t low  = static_cast<__int128_t>(INT64_MIN) * 4;
    if (high <= UINT64_MAX || INT64_MIN <= low || high + low != -4) {
        return 1;
    }
    std::minstd_rand engine;
    std::uniform_int_distribution<__int128_t> sample(low, high);
    bool outside = false;
    for (int i = 0; i < 64; ++i) {
        __int128_t n = sample(engine);
        if (!(low <= n && n <= high)) {
            return 2;
        }
        outside = outside || !(INT64_MIN <= n && n <= INT64_MAX);
    }
    return outside ? 0 : 3;
}
