/**
 * @file test_phase17_stdlib_conformance.cpp
 * @brief Phase 17 ASan and UBSan conformance tests for sovereign C++23 stdlib headers.
 * @verifies REQ-CPP23-STDLIB-17A
 * @verifies REQ-CPP23-STDLIB-17B
 * @verifies REQ-CPP23-STDLIB-17C
 */

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <iomanip>
#include <iterator>
#include <memory>
#include <random>
#include <ranges>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <valarray>
#include <vector>
#include <version>

namespace {

/**
 * @brief Move-only error payload used to test std::bad_expected_access.
 */
struct MoveOnlyError {
    int code = 0; ///< Stored error code.

    /**
     * @brief Construct an error payload from an integer code.
     * @param c Numeric error code.
     */
    explicit MoveOnlyError(int c)
        : code(c)
    {
    }
    MoveOnlyError(const MoveOnlyError&)            = delete;
    MoveOnlyError& operator=(const MoveOnlyError&) = delete;

    /**
     * @brief Move-construct an error payload.
     * @param other Source payload.
     */
    MoveOnlyError(MoveOnlyError&& other) noexcept
        : code(other.code)
    {
        other.code = -1;
    }

    /**
     * @brief Move-assign an error payload.
     * @param other Source payload.
     * @return Reference to this payload.
     */
    MoveOnlyError& operator=(MoveOnlyError&& other) noexcept
    {
        code       = other.code;
        other.code = -1;
        return *this;
    }
};

static_assert(std::is_same_v<std::integral_constant<int, 7>::type, std::integral_constant<int, 7>>);
static_assert(std::integral_constant<int, 7> {}() == 7);
static_assert(std::is_same_v<std::bool_constant<true>, std::true_type>);
static_assert(std::is_same_v<std::true_type, std::integral_constant<bool, true>>);
static_assert(std::is_same_v<std::false_type, std::integral_constant<bool, false>>);
static_assert(sizeof(std::basic_common_reference<int, int, std::type_identity_t, std::type_identity_t>) >= 1);
static_assert(std::is_same_v<std::common_reference_t<int*&&, int*&>, int* const&>);
static_assert(std::is_same_v<decltype(std::allocator_arg), const std::allocator_arg_t>);
static_assert(std::divides<> {}(10, 2) == 5);
static_assert(std::is_same_v<std::views::all_t<int (&)[3]>, std::ranges::ref_view<int[3]>>);
static_assert(std::ranges::enable_borrowed_range<std::ranges::empty_view<int>>);

/**
 * @brief Verify conditional noexcept on std::exchange.
 * @return True when std::exchange is noexcept for int.
 */
constexpr bool checkExchangeNoexcept()
{
    int value = 0;
    return noexcept(std::exchange(value, 1));
}
static_assert(checkExchangeNoexcept());

} // namespace

/**
 * @brief Execute Phase 17 stdlib conformance checks under ASan and UBSan.
 * @return Zero on success, or a non-zero check index on failure.
 */
int main()
{
    // Clauses 16-22: expected, tuple PR27375, exchange, initializer_list helpers.
    std::bad_expected_access<MoveOnlyError> bea(MoveOnlyError { 9 });
    if (bea.error().code != 9) {
        return 1;
    }
    int answer = 42;
    std::tuple<int&&> rvalTuple(std::move(answer));
    std::tuple<int&> refTuple(rvalTuple);
    if (std::get<0>(refTuple) != 42) {
        return 2;
    }
    int slot = 3;
    if (std::exchange(slot, 8) != 3 || slot != 8) {
        return 3;
    }
    std::initializer_list<int> il = { 4, 5, 6 };
    if (std::empty(il) || std::data(il)[1] != 5) {
        return 4;
    }

    // Clauses 23-26: iterator helpers, ranges result types, lazy_split_view, string compare.
    std::vector<int> nums = { 10, 20, 30 };
    if (*std::cbegin(nums) != 10 || *std::rbegin(nums) != 30) {
        return 5;
    }
    std::ranges::in_fun_result<int*, int> ifr { nums.data(), 7 };
    if (ifr.fun != 7) {
        return 6;
    }
    std::ranges::lazy_split_view<std::ranges::ref_view<std::vector<int>>, std::ranges::single_view<int>> lsv(
        std::ranges::views::all(nums), std::ranges::single_view<int>(20));
    if (lsv.base().size() != 3) {
        return 7;
    }
    std::string left  = "abcdef";
    std::string right = "xxcdyy";
    if (left.compare(2, 2, right, 2, 2) != 0) {
        return 8;
    }

    // Clause 28: <random> engines and distributions.
    std::seed_seq seq { 1u, 2u, 3u };
    if (seq.size() != 3) {
        return 9;
    }
    std::ranlux24 rl24(11u);
    std::ranlux48 rl48(13u);
    std::knuth_b kb(17u);
    std::mt19937_64 mt64(19u);
    if (rl24() > std::ranlux24::max() || rl48() > std::ranlux48::max() || kb() > std::knuth_b::max()) {
        return 10;
    }
    std::binomial_distribution<int> bd(4, 0.5);
    std::normal_distribution<double> nd(0.0, 1.0);
    std::lognormal_distribution<double> lnd(0.0, 1.0);
    std::discrete_distribution<int> dd { 0.2, 0.8 };
    std::piecewise_constant_distribution<double> pcd;
    std::piecewise_linear_distribution<double> pld;
    (void)bd(mt64);
    (void)nd(mt64);
    (void)lnd(mt64);
    (void)dd(mt64);
    (void)pcd(mt64);
    (void)pld(mt64);

    // Clause 28: <valarray> slice proxies, shifts, and math functions.
    std::valarray<int> va    = { 1, 2, 3, 4 };
    std::valarray<size_t> gl = { 2, 2 };
    std::valarray<size_t> gs = { 2, 1 };
    std::gslice gsl(0, gl, gs);
    std::valarray<int> gval = va[gsl];
    if (gval.size() != 4 || gval[0] != 1 || gval[3] != 4) {
        return 11;
    }
    std::slice_array<int> sa  = va[std::slice(0, 2, 1)];
    sa                        = 5;
    std::gslice_array<int> ga = va[gsl];
    ga += std::valarray<int>(1, 4);
    std::valarray<bool> mask    = { true, false, true, false };
    std::mask_array<int> ma     = va[mask];
    ma                          = 9;
    std::valarray<size_t> ind   = { 1, 3 };
    std::indirect_array<int> ia = va[ind];
    ia                          = 7;
    std::valarray<int> shifted  = va.shift(1);
    std::valarray<int> cshifted = va.cshift(1);
    if (shifted[3] != 0 || cshifted[0] != 7) {
        return 12;
    }
    std::valarray<double> dv = { 4.0, 9.0 };
    std::valarray<double> rv = std::sqrt(dv);
    std::valarray<double> av = std::abs(std::valarray<double> { -2.0, 3.0 });
    (void)std::sin(dv);
    (void)std::cos(dv);
    if (rv[0] != 2.0 || av[0] != 2.0) {
        return 13;
    }

    // Clauses 31 & 33: <atomic>, <filesystem>, and <iomanip>.
    std::atomic_flag flag;
    std::atomic_flag_clear(&flag);
    if (std::atomic_flag_test_and_set(&flag) || !std::atomic_flag_test(&flag)) {
        return 14;
    }
    std::atomic<int> atomVal(0b1101);
    if (std::atomic_fetch_and(&atomVal, 0b0111) != 0b1101 || std::atomic_load(&atomVal) != 0b0101) {
        return 15;
    }
    std::filesystem::path p("/tmp/demo/file.txt");
    size_t parts = 0;
    for (std::filesystem::path::iterator it = p.begin(); it != p.end(); ++it) {
        ++parts;
    }
    if (parts != 4) {
        return 16;
    }
    std::ostringstream oss;
    oss << std::quoted("a\"b");
    if (oss.str() != "\"a\\\"b\"") {
        return 17;
    }
    long double money = 0.0;
    std::istringstream miss("");
    miss >> std::get_money(money);
    oss << std::put_money(money);
    std::tm tmb {};
    miss >> std::get_time(&tmb, "%Y");
    oss << std::put_time(&tmb, "%Y");
    return 0;
}
