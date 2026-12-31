/** @file random_canonical.cpp
 * @brief Check C++23 [rand.util.canonical] draw counts and radix order.
 * @verifies REQ-CPP23-STDLIB-17C-L17
 */
#include <random>

int main()
{
    std::minstd_rand0 first;
    std::minstd_rand0 second;
    const double radix = 2147483646.0;
    const double one   = std::generate_canonical<double, 0>(first);
    const double two   = std::generate_canonical<double, 53>(second);
    if (one != 16806.0 / radix || first() != 282475249U) {
        return 1;
    }
    return two == (16806.0 + 282475248.0 * radix) / (radix * radix) ? 0 : 2;
}
