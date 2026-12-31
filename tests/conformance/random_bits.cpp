/** @file random_bits.cpp
 * @brief Check C++23 [rand.adapt.ibits] with multiple base draws.
 * @verifies REQ-CPP23-STDLIB-17C-L23
 */
#include <random>

int main()
{
    std::independent_bits_engine<std::ranlux24, 32, unsigned> word;
    std::independent_bits_engine<std::ranlux48, 64, unsigned long long> wide;
    if (word() != 2066486613U) {
        return 1;
    }
    return wide() == 18223106896348967647ULL ? 0 : 2;
}
