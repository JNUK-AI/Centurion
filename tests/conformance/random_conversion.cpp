/** @file random_conversion.cpp
 * @brief Check C++23 [temp.deduct] with copy-list initialisation.
 * @verifies REQ-CPP23-13.7.7.3-01-L07
 */
#include <random>
#include <utility>

/** @brief Accept an implicit conversion. @satisfies REQ-CPP23-13.7.7.3-01-L07 */
template <class T> void consume(T);

/** @brief Select a valid conversion. @satisfies REQ-CPP23-13.7.7.3-01-L07 */
template <class T, class... Inputs>
constexpr auto converts(int) -> decltype(consume<T>({ std::declval<Inputs>()... }), true)
{
    return true;
}

/** @brief Reject an invalid conversion. @satisfies REQ-CPP23-13.7.7.3-01-L07 */
template <class T, class... Inputs> constexpr bool converts(long)
{
    return false;
}

int main()
{
    static_assert(converts<std::normal_distribution<double>>(0));
    static_assert(!converts<std::normal_distribution<double>, double>(0));
    return 0;
}
