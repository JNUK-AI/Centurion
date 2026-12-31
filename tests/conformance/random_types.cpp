/** @file random_types.cpp
 * @brief Check C++23 [rand.eng.mers] and [rand.predef].
 * @verifies REQ-CPP23-STDLIB-17C-L15
 * @verifies REQ-CPP23-STDLIB-17C-L16
 * @verifies REQ-CPP23-17-01-L03
 */
#include <random>
#include <type_traits>

static_assert(std::is_same_v<std::mt19937::result_type, std::uint_fast32_t>);
static_assert(std::is_same_v<std::ranlux48_base::result_type, std::uint_fast64_t>);
static_assert(std::is_same_v<std::seed_seq::result_type, std::uint_least32_t>);
static_assert(std::mt19937::word_size == 32);
static_assert(std::mt19937_64::state_size == 312);
static_assert(std::mt19937::tempering_u == 11);
static_assert(std::mt19937::xor_mask == 0x9908b0dfU);

int main()
{
    return std::mt19937::initialization_multiplier == 1812433253U ? 0 : 1;
}
