/**
 * @file test_stage5_ranges_p1.cpp
 * @brief Sovereign C++23 <ranges> Part 1 tests.
 * @verifies REQ-CPP23-26-01
 */
// Unit test for sovereign C++23 <ranges> Part 1 (Phase 5.2e):
// range access CPOs, range concepts, subrange, C++20 views + adaptor pipeline.
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <array>
#include <cstddef>
#include <ranges>
#include <type_traits>
#include <utility>

// --- range access CPOs ---------------------------------------------------------
static_assert(*std::ranges::cbegin(std::array { 1, 2, 3 }) == 1);
static_assert(*std::ranges::begin(std::array { 1, 2, 3 }) == 1);
constexpr std::array arr3 { 1, 2, 3 };
static_assert(std::ranges::end(arr3) - std::ranges::begin(arr3) == 3);
static_assert(std::ranges::size(std::array { 1, 2, 3 }) == 3);
static_assert(std::ranges::ssize(std::array { 1, 2, 3 }) == 3);
static_assert(!std::ranges::empty(std::array { 1 }));
static_assert(std::ranges::empty(std::array<int, 0> {}));
static_assert(*std::ranges::data(std::array { 7, 8 }) == 7);
static_assert(*std::ranges::cbegin(std::array { 4, 5 }) == 4);
static_assert(*std::ranges::crbegin(std::array { 4, 5 }) == 5);

// --- range concepts --------------------------------------------------------------
static_assert(std::ranges::range<std::array<int, 3>>);
static_assert(std::ranges::sized_range<std::array<int, 3>>);
static_assert(std::ranges::contiguous_range<std::array<int, 3>>);
static_assert(std::ranges::random_access_range<std::array<int, 3>>);
static_assert(std::ranges::bidirectional_range<std::array<int, 3>>);
static_assert(std::ranges::forward_range<std::array<int, 3>>);
static_assert(std::ranges::input_range<std::array<int, 3>>);
static_assert(std::ranges::common_range<std::array<int, 3>>);
static_assert(!std::ranges::range<int>);
static_assert(std::ranges::borrowed_range<std::array<int, 3>&&>);
static_assert(std::ranges::view<std::ranges::subrange<int*>>);
static_assert(std::ranges::viewable_range<std::array<int, 3>&>);
static_assert(std::ranges::viewable_range<std::array<int, 3>&&>);

// --- subrange ----------------------------------------------------------------------
constexpr bool subrange_test()
{
    int a[] = { 1, 2, 3, 4, 5 };
    std::ranges::subrange sr(a + 1, a + 4);
    bool ok  = sr.size() == 3 && sr[0] == 2 && sr.front() == 2 && sr.back() == 4;
    ok       = ok && !sr.empty() && *sr.begin() == 2;
    auto sr2 = sr.next(1);
    ok       = ok && sr2.front() == 3;
    std::ranges::subrange full(a, a + 5);
    ok = ok && full.size() == 5;
    return ok;
}
static_assert(subrange_test());

// --- views::all / ref_view / owning_view -------------------------------------------
constexpr bool all_test()
{
    std::array a { 1, 2, 3 };
    auto v  = std::ranges::views::all(a);
    bool ok = v.size() == 3 && v[1] == 2 && std::ranges::begin(v) == a.begin();
    auto ov = std::ranges::views::all(std::array { 5, 6 });
    ok      = ok && ov[0] == 5 && ov.size() == 2; // owning_view over prvalue
    return ok;
}
static_assert(all_test());

// --- empty_view / single_view / iota_view --------------------------------------------
static_assert(std::ranges::empty_view<int> {}.size() == 0);
static_assert(std::ranges::single_view { 42 }.front() == 42);
constexpr bool iota_test()
{
    std::ranges::iota_view iv { 1, 4 };
    bool ok = *iv.begin() == 1;
    int sum = 0;
    for (auto it = iv.begin(); it != iv.end(); ++it) {
        sum += *it;
    }
    return ok && sum == 6; // 1+2+3, end exclusive
}
static_assert(iota_test());
static_assert(std::ranges::iota_view { 1, 4 }.size() == 3);

// --- filter / transform / take / take_while / drop / drop_while ---------------------
constexpr bool filter_t()
{
    std::array a { 1, 2, 3, 4, 5, 6 };
    auto evens = a | std::ranges::views::filter([](int x) { return x % 2 == 0; });
    int cnt    = 0;
    int first  = 0;
    for (int x : evens) {
        if (cnt == 0) {
            first = x;
        }
        ++cnt;
    }
    return cnt == 3 && first == 2;
}
static_assert(filter_t());

constexpr bool transform_t()
{
    std::array a { 1, 2, 3, 4, 5, 6 };
    auto dbl = a | std::ranges::views::transform([](int x) { return x * 2; });
    auto b   = std::ranges::begin(dbl);
    return *b == 2 && *(b + 2) == 6;
}
static_assert(transform_t());

constexpr bool take_t()
{
    std::array a { 1, 2, 3, 4, 5, 6 };
    auto t3 = a | std::ranges::views::take(3);
    return t3.size() == 3 && t3[2] == 3;
}
static_assert(take_t());

constexpr bool take_while_t()
{
    std::array a { 1, 2, 3, 4, 5, 6 };
    auto tw = a | std::ranges::views::take_while([](int x) { return x < 4; });
    return std::ranges::distance(tw.begin(), tw.end()) == 3;
}
static_assert(take_while_t());

constexpr bool drop_t()
{
    std::array a { 1, 2, 3, 4, 5, 6 };
    auto dr  = a | std::ranges::views::drop(4);
    auto drb = std::ranges::begin(dr);
    return *drb == 5 && *(drb + 1) == 6;
}
static_assert(drop_t());

constexpr bool drop_while_t()
{
    std::array a { 1, 2, 3, 4, 5, 6 };
    auto dw = a | std::ranges::views::drop_while([](int x) { return x < 5; });
    return *std::ranges::begin(dw) == 5;
}
static_assert(drop_while_t());

// --- reverse / common / counted -------------------------------------------------------
constexpr bool rev_test()
{
    std::array a { 1, 2, 3 };
    auto r      = a | std::ranges::views::reverse;
    bool ok     = *std::ranges::begin(r) == 3 && r.front() == 3 && r.back() == 1;
    int c[]     = { 9, 8 };
    auto cv     = std::ranges::views::counted(c, 2);
    ok          = ok && cv.size() == 2 && cv[0] == 9;
    auto common = a | std::ranges::views::common;
    ok          = ok && std::ranges::begin(common) == std::ranges::end(common) - 3;
    return ok;
}
static_assert(rev_test());

// --- join / elements / keys / values ---------------------------------------------------
constexpr bool join_test()
{
    std::array<std::array<int, 2>, 2> nested { std::array<int, 2> { 1, 2 }, std::array<int, 2> { 3, 4 } };
    auto j  = nested | std::ranges::views::join;
    int sum = 0;
    int n   = 0;
    for (int x : j) {
        sum += x;
        ++n;
    }
    bool ok = n == 4 && sum == 10;
    std::array<std::pair<int, int>, 2> ps { std::pair<int, int> { 1, 10 }, std::pair<int, int> { 2, 20 } };
    auto ks = ps | std::ranges::views::keys;
    ok      = ok && *std::ranges::begin(ks) == 1;
    auto vs = ps | std::ranges::views::values;
    ok      = ok && *std::ranges::begin(vs) == 10;
    auto el = ps | std::ranges::views::elements<1>;
    ok      = ok && *std::ranges::begin(el) == 10;
    return ok;
}
static_assert(join_test());

// --- chained pipeline -------------------------------------------------------------------
constexpr bool pipe_test()
{
    std::array a { 1, 2, 3, 4, 5, 6, 7, 8 };
    auto v = a | std::ranges::views::filter([](int x) { return x % 2 == 1; })
        | std::ranges::views::transform([](int x) { return x * x; }) | std::ranges::views::take(2);
    int vals[2] = { 0, 0 };
    int n       = 0;
    for (int x : v) {
        vals[n++] = x;
    }
    return n == 2 && vals[0] == 1 && vals[1] == 9;
}
static_assert(pipe_test());

// --- dangling / borrowed traits -----------------------------------------------------------
static_assert(std::is_same_v<std::ranges::borrowed_iterator_t<std::array<int, 2>&>, int*>);
static_assert(std::is_same_v<std::ranges::borrowed_subrange_t<std::array<int, 2>&>, std::ranges::subrange<int*>>);

int main()
{
    return 0;
}
