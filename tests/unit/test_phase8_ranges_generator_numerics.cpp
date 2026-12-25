/**
 * @file test_phase8_ranges_generator_numerics.cpp
 * @brief Phase 8 tests for Clauses 25-28 (<generator>, <ranges>, <execution>, <numbers>, <cfenv>, <complex>, <random>,
 * <valarray>, <algorithm>, <numeric>, <cmath>).
 * @verifies REQ-CPP23-26-02
 * @verifies REQ-CPP23-27-02
 */

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <complex>
#include <execution>
#include <generator>
#include <numbers>
#include <numeric>
#include <random>
#include <ranges>
#include <string>
#include <valarray>
#include <vector>
#include <version>

static_assert(std::is_execution_policy_v<std::execution::sequenced_policy>);
static_assert(std::is_execution_policy_v<std::execution::parallel_policy>);
static_assert(std::is_execution_policy_v<std::execution::parallel_unsequenced_policy>);
static_assert(std::is_execution_policy_v<std::execution::unsequenced_policy>);
static_assert(!std::is_execution_policy_v<int>);

static_assert(std::numbers::pi > 3.14 && std::numbers::pi < 3.15);
static_assert(std::numbers::e > 2.71 && std::numbers::e < 2.72);
static_assert(std::lerp(10.0, 20.0, 0.5) == 15.0);

static std::generator<int> countUp(int n)
{
    for (int i = 1; i <= n; ++i) {
        co_yield i;
    }
}

int main()
{
    int sum = 0;
    for (int x : countUp(5)) {
        sum += x;
    }
    if (sum != 15) {
        return 1;
    }

    auto rep = std::ranges::views::repeat(7, 4);
    auto vec = std::ranges::to<std::vector<int>>(rep);
    if (vec.size() != 4 || vec[0] != 7 || vec[3] != 7) {
        return 2;
    }

    auto vec2 = rep | std::ranges::to<std::vector<int>>();
    if (vec2.size() != 4 || vec2[2] != 7) {
        return 3;
    }

    std::vector<int> vals = { 1, 2, 3, 4 };
    const int fr          = std::ranges::fold_right(vals, 0, [](int a, int b) { return a + b; });
    if (fr != 10) {
        return 4;
    }

    const int roundMode = std::fegetround();
    if (std::fesetround(roundMode) != 0) {
        return 5;
    }

    std::complex<double> z1(3.0, 4.0);
    if (std::norm(z1) != 25.0 || std::abs(z1) != 5.0) {
        return 6;
    }
    using std::complex_literals::operator""i;
    std::complex<double> z2 = 1.0 + 2.0i;
    if (z2.real() != 1.0 || z2.imag() != 2.0) {
        return 7;
    }

    std::mt19937 rng(42u);
    std::uniform_int_distribution<int> dist(10, 20);
    for (int i = 0; i < 32; ++i) {
        const int r = dist(rng);
        if (r < 10 || r > 20) {
            return 8;
        }
    }

    std::valarray<int> va = { 1, 2, 3, 4 };
    std::valarray<int> vb = { 10, 20, 30, 40 };
    std::valarray<int> vc = va + vb;
    if (vc.sum() != 110 || vc.min() != 11 || vc.max() != 44) {
        return 9;
    }
    std::valarray<int> sl = vc[std::slice(1, 2, 2)];
    if (sl.size() != 2 || sl[0] != 22 || sl[1] != 44) {
        return 10;
    }

    // Wave 17B: <random>, <valarray>, <ranges>, <algorithm>, <iterator>, <string>.
    std::seed_seq sq { 1u, 2u, 3u };
    if (sq.size() != 3) {
        return 11;
    }
    std::ranlux24 rl24(7u);
    if (rl24() > std::ranlux24::max()) {
        return 12;
    }
    std::mt19937_64 rng64(99u);
    std::lognormal_distribution<double> lnd(0.0, 1.0);
    (void)lnd(rng64);

    std::valarray<size_t> gl = { 2, 2 };
    std::valarray<size_t> gs = { 2, 1 };
    std::gslice gsl(0, gl, gs);
    std::valarray<int> gv = vc[gsl];
    if (gv.size() != 4 || gv[0] != 11 || gv[3] != 44) {
        return 13;
    }
    std::slice_array<int> sa = vc[std::slice(0, 2, 1)];
    sa                       = 5;
    if (vc[0] != 5 || vc[1] != 5) {
        return 14;
    }

    static_assert(std::ranges::enable_borrowed_range<std::ranges::empty_view<int>>);
    std::ranges::in_fun_result<int*, int> ifr { nullptr, 42 };
    if (ifr.fun != 42) {
        return 15;
    }
    std::vector<int> iv = { 1, 2, 3 };
    if (*std::cbegin(iv) != 1 || *std::rbegin(iv) != 3) {
        return 16;
    }
    std::string s1 = "abcdef";
    std::string s2 = "xxcdyy";
    if (s1.compare(2, 2, s2, 2, 2) != 0) {
        return 17;
    }

    return 0;
}
