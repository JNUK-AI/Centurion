/** @file array_size.cpp
 * @brief Check C++23 [range.prim.size] and [range.sized] after substitution.
 * @verifies REQ-CPP23-STDLIB-17B-L07
 */
#include <ranges>

static_assert(std::ranges::sized_range<int[5]>);

int main()
{
    int values[5] {};
    return std::size(values) == 5 && std::ranges::size(values) == 5 ? 0 : 1;
}
