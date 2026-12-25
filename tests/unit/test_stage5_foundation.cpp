/**
 * @file test_stage5_foundation.cpp
 * @brief Phase 5.0 unit tests for the sovereign stdlib internal foundation (stdlib/__detail/).
 * @verifies REQ-CPP23-D-01
 */

#include "TestHarness.hpp"

#include <type_traits>

// [Stage 5.0] Include the internal foundation by relative path so the host
// <cstdlib> and friends keep resolving to the host C++ library.
#include "../../stdlib/__detail/__addressof.hpp"
#include "../../stdlib/__detail/__compressed_pair.hpp"
#include "../../stdlib/__detail/__config.hpp"
#include "../../stdlib/__detail/__type_traits_core.hpp"

namespace {

/**
 * @brief Empty helper type used to prove empty-base optimization.
 */
struct Empty { };

/**
 * @brief Type that deletes operator& to prove addressof bypasses it.
 */
struct NoAddress {
    /**
     * @brief Deleted address-of operator.
     */
    NoAddress* operator&() = delete;
};

/**
 * @brief Exercise integral_constant, bool_constant, and the true/false aliases.
 * @return 0 on success, 1 on failure.
 */
int testIntegralConstant()
{
    static_assert(__detail::integral_constant<int, 42>::value == 42);
    static_assert(__detail::bool_constant<true>::value);
    static_assert(__detail::true_type::value);
    static_assert(!__detail::false_type::value);
    static_assert(std::is_same_v<__detail::true_type::value_type, bool>);
    return 0;
}

/**
 * @brief Exercise is_same and the remove/add reference and cv transforms.
 * @return 0 on success, 1 on failure.
 */
int testTypeTransforms()
{
    static_assert(__detail::is_same<int, int>::value);
    static_assert(!__detail::is_same<int, const int>::value);
    static_assert(std::is_same_v<__detail::remove_reference_t<int&>, int>);
    static_assert(std::is_same_v<__detail::remove_reference_t<int&&>, int>);
    static_assert(std::is_same_v<__detail::remove_reference_t<int>, int>);
    static_assert(std::is_same_v<__detail::remove_cv_t<const volatile int>, int>);
    static_assert(std::is_same_v<__detail::remove_cvref_t<const int&>, int>);
    static_assert(std::is_same_v<__detail::add_rvalue_reference_t<int>, int&&>);
    static_assert(std::is_same_v<__detail::add_rvalue_reference_t<int&>, int&>);
    static_assert(std::is_same_v<__detail::add_rvalue_reference_t<void>, void>);
    static_assert(std::is_same_v<__detail::type_identity_t<char>, char>);
    return 0;
}

/**
 * @brief Exercise conditional, enable_if, void_t, and declval.
 * @return 0 on success, 1 on failure.
 */
int testSelectionHelpers()
{
    static_assert(std::is_same_v<__detail::conditional_t<true, int, char>, int>);
    static_assert(std::is_same_v<__detail::conditional_t<false, int, char>, char>);
    static_assert(std::is_same_v<__detail::enable_if_t<true, int>, int>);
    static_assert(std::is_same_v<__detail::void_t<int, char, double>, void>);
    static_assert(std::is_same_v<decltype(__detail::declval<int>()), int&&>);
    return 0;
}

/**
 * @brief Exercise compressed_pair storage, accessors, and empty-member compression.
 * @return 0 on success, 1 on failure.
 */
int testCompressedPair()
{
    // [ISO/IEC 14882:2024 §17.6.3.3] An empty member must not add bytes.
    static_assert(sizeof(__detail::compressed_pair<Empty, int>) == sizeof(int));
    static_assert(sizeof(__detail::compressed_pair<int, Empty>) == sizeof(int));

    __detail::compressed_pair<int, double> pair(7, 2.5);
    COMPILER_EXPECT_EQ(pair.first(), 7);
    COMPILER_EXPECT_TRUE(pair.second() == 2.5);
    const auto& constPair = pair;
    COMPILER_EXPECT_EQ(constPair.first(), 7);
    COMPILER_EXPECT_TRUE(constPair.second() == 2.5);
    return 0;
}

/**
 * @brief Exercise addressof on a type with a deleted operator&.
 * @return 0 on success, 1 on failure.
 */
int testAddressOf()
{
    NoAddress obj;
    NoAddress* ptr = __detail::addressof(obj);
    COMPILER_EXPECT_TRUE(ptr != nullptr);
    COMPILER_EXPECT_EQ(__detail::addressof(obj), ptr);
    int value = 5;
    COMPILER_EXPECT_EQ(*__detail::addressof(value), 5);
    return 0;
}

} // namespace

/**
 * @brief Run every Phase 5.0 foundation test group.
 * @return 0 when all groups pass, 1 otherwise.
 */
int main()
{
    int rc = 0;
    rc |= testIntegralConstant();
    rc |= testTypeTransforms();
    rc |= testSelectionHelpers();
    rc |= testCompressedPair();
    rc |= testAddressOf();
    if (rc == 0) {
        std::cout << "[PASS] unit.stage5_foundation\n";
    }
    return rc;
}
