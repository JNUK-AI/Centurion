/** @file random_generator.cpp
 * @brief Check the C++23 [rand.req.urng] generator constraints.
 * @verifies REQ-CPP23-STDLIB-17C-L24
 */
#include <random>

static_assert(std::uniform_random_bit_generator<std::minstd_rand>);
static_assert(!std::uniform_random_bit_generator<int>);

int main()
{
    return 0;
}
