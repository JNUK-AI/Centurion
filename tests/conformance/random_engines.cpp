/** @file random_engines.cpp
 * @brief Check C++23 [rand.predef] default seeds and the 10 000th value.
 * @verifies REQ-CPP23-27-02-L08
 */
#include <random>

int main()
{
    std::minstd_rand first;
    std::minstd_rand0 second;
    std::mt19937 word;
    std::mt19937_64 wide;
    std::ranlux24_base carry;
    if (word.max() != 0xffffffffu || wide.max() != 0xffffffffffffffffULL) {
        return 6;
    }
    if (first() != 48271u || second() != 16807u) {
        return 1;
    }
    if (word() != 3499211612u || wide() != 14514284786278117030ULL) {
        return 2;
    }
    first.discard(9998);
    second.discard(9998);
    word.discard(9998);
    wide.discard(9998);
    carry.discard(9999);
    if (first() != 399268537u || second() != 1043618065u) {
        return 3;
    }
    if (word() != 4123659995u || wide() != 9981545732273789042ULL) {
        return 4;
    }
    return carry() == 7937952u ? 0 : 5;
}
