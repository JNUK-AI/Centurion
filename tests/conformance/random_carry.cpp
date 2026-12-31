/** @file random_carry.cpp
 * @brief Check C++23 [rand.eng.sub] word assembly and [rand.predef] sequences.
 * @verifies REQ-CPP23-27-02-L08
 */
#include <random>

int main()
{
    std::ranlux48_base wide;
    std::ranlux48 blocks;
    if (wide() != 23459059301164ULL || blocks() != 23459059301164ULL) {
        return 1;
    }
    wide.discard(9998);
    blocks.discard(9998);
    if (wide() != 61839128582725ULL || blocks() != 249142670248501ULL) {
        return 2;
    }
    wide.seed(0);
    if (wide() != 23459059301164ULL) {
        return 3;
    }
    wide.seed(4294967297ULL);
    std::ranlux48_base reduced(171);
    return wide() == reduced() ? 0 : 4;
}
