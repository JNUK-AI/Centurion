/**
 * @file test_stage5_utility_tuple.cpp
 * @brief TDD unit tests for Phase 5.1c: <utility>, <tuple>, <initializer_list>, <source_location>.
 *
 * Pure static_asserts so the test compiles against the sovereign stdlib only
 * (-nostdinc++ -isystem stdlib) without colliding with the host C++ library.
 */

#include <initializer_list>
#include <source_location>
#include <tuple>
#include <type_traits>
#include <utility>
#include <version>

namespace {

// --- <utility>: move / forward / move_if_noexcept / forward_like --------------------
static_assert(std::is_same_v<decltype(std::move(std::declval<int&>())), int&&>);
static_assert(std::is_same_v<decltype(std::forward<int>(std::declval<int&>())), int&&>);
static_assert(std::is_same_v<decltype(std::forward<int&>(std::declval<int&>())), int&>);

struct MoveCounter {
    int moves               = 0;
    constexpr MoveCounter() = default;
    constexpr MoveCounter(const MoveCounter& o)
        : moves(o.moves)
    {
    }
    constexpr MoveCounter(MoveCounter&& o) noexcept
        : moves(o.moves + 1)
    {
    }
};

constexpr bool move_if_noexcept_moves_when_noexcept()
{
    MoveCounter c;
    MoveCounter d = std::move_if_noexcept(c);
    return d.moves == 1;
}
static_assert(move_if_noexcept_moves_when_noexcept());

struct ThrowingMove {
    ThrowingMove()                    = default;
    ThrowingMove(const ThrowingMove&) = default;
    ThrowingMove(ThrowingMove&&) noexcept(false) { }
};
constexpr bool move_if_noexcept_copies_when_throwing()
{
    ThrowingMove t;
    ThrowingMove u = std::move_if_noexcept(t);
    (void)u;
    return true; // copies instead of moving; must compile
}
static_assert(move_if_noexcept_copies_when_throwing());

// forward_like: C++23 — value category and cv come from T, not the argument
static_assert(std::is_same_v<decltype(std::forward_like<int>(std::declval<const int&>())), int&&>);
static_assert(std::is_same_v<decltype(std::forward_like<int&>(std::declval<int&>())), int&>);
static_assert(std::is_same_v<decltype(std::forward_like<const int>(std::declval<int&>())), const int&&>);

// --- <utility>: swap / exchange / as_const ------------------------------------------
constexpr bool swap_test()
{
    int a = 1;
    int b = 2;
    std::swap(a, b);
    int arr1[2] = { 3, 4 };
    int arr2[2] = { 5, 6 };
    std::swap(arr1, arr2);
    return a == 2 && b == 1 && arr1[0] == 5 && arr2[0] == 3;
}
static_assert(swap_test());

constexpr bool exchange_test()
{
    int x   = 10;
    int old = std::exchange(x, 42);
    return old == 10 && x == 42;
}
static_assert(exchange_test());

static_assert(std::is_same_v<decltype(std::as_const(std::declval<int&>())), const int&>);

enum class Scoped : unsigned short { A = 7 };
static_assert(std::to_underlying(Scoped::A) == 7);
static_assert(std::is_same_v<decltype(std::to_underlying(Scoped::A)), unsigned short>);

// --- <utility>: cmp_* CPOs and in_range ---------------------------------------------
static_assert(std::cmp_equal(1, 1u));
static_assert(!std::cmp_not_equal(1, 1u));
static_assert(std::cmp_less(-1, 1u));
static_assert(std::cmp_greater_equal(2, 2u));
static_assert(std::cmp_less_equal(3, 3u));
static_assert(!std::cmp_greater(0, 1u));
static_assert(std::in_range<unsigned>(5u, 0u, 10u));
static_assert(!std::in_range<unsigned>(15u, 0u, 10u));
static_assert(std::in_range(5, 0, 10));

// --- <utility>: integer_sequence family ----------------------------------------------
static_assert(std::is_same_v<std::make_index_sequence<3>, std::index_sequence<0, 1, 2>>);
static_assert(std::is_same_v<std::make_integer_sequence<int, 3>, std::integer_sequence<int, 0, 1, 2>>);
static_assert(std::index_sequence<>::size() == 0);
static_assert(std::make_index_sequence<4>::size() == 4);

template <typename T, T... I> constexpr T sum_seq(std::integer_sequence<T, I...>)
{
    return (I + ... + T(0));
}
static_assert(sum_seq(std::make_integer_sequence<int, 5> {}) == 10);

// --- <utility>: pair -------------------------------------------------------------------
static_assert(std::is_same_v<decltype(std::declval<std::pair<int, double>>().first), int>);
constexpr bool pair_default_test()
{
    std::pair<int, double> p;
    return p.first == 0 && p.second == 0.0;
}
static_assert(pair_default_test());

constexpr bool pair_cmp_test()
{
    std::pair<int, int> a { 1, 2 };
    std::pair<int, int> b { 1, 3 };
    std::pair<int, int> c { 1, 2 };
    return a == c && a != b && a < b;
}
static_assert(pair_cmp_test());

constexpr bool pair_piecewise_test()
{
    std::pair<int, int> p(std::piecewise_construct, std::make_tuple(1), std::make_tuple(2));
    return p.first == 1 && p.second == 2;
}
static_assert(pair_piecewise_test());

constexpr bool pair_make_test()
{
    auto p = std::make_pair(1, 2.5);
    static_assert(std::is_same_v<decltype(p), std::pair<int, double>>);
    return p.first == 1 && p.second == 2.5;
}
static_assert(pair_make_test());

static_assert(std::tuple_size_v<std::pair<int, double>> == 2);
static_assert(std::is_same_v<std::tuple_element_t<0, std::pair<int, double>>, int>);
static_assert(std::is_same_v<std::tuple_element_t<1, std::pair<int, double>>, double>);
static_assert(std::get<0>(std::pair<int, double> { 4, 5.0 }) == 4);
static_assert(std::get<1>(std::pair<int, double> { 4, 5.0 }) == 5.0);

// --- <initializer_list> ------------------------------------------------------------------
constexpr bool ilist_test()
{
    std::initializer_list<int> il = { 1, 2, 3 };
    int sum                       = 0;
    for (int v : il) {
        sum += v;
    }
    return il.size() == 3 && sum == 6 && *il.begin() == 1 && *(il.end() - 1) == 3;
}
static_assert(ilist_test());

// --- <tuple> ------------------------------------------------------------------------------
static_assert(std::tuple_size_v<std::tuple<int, double, char>> == 3);
static_assert(std::is_same_v<std::tuple_element_t<1, std::tuple<int, double, char>>, double>);

constexpr bool tuple_get_test()
{
    std::tuple<int, double> t { 7, 2.5 };
    return std::get<0>(t) == 7 && std::get<1>(t) == 2.5;
}
static_assert(tuple_get_test());

constexpr bool tuple_tie_test()
{
    int a    = 0;
    double b = 0.0;
    auto t   = std::tie(a, b);
    t        = std::make_tuple(3, 1.5);
    return a == 3 && b == 1.5;
}
static_assert(tuple_tie_test());

constexpr bool tuple_cat_test()
{
    auto t = std::tuple_cat(std::make_tuple(1), std::make_tuple(2.0, 'c'));
    static_assert(std::tuple_size_v<decltype(t)> == 3);
    return std::get<0>(t) == 1 && std::get<1>(t) == 2.0 && std::get<2>(t) == 'c';
}
static_assert(tuple_cat_test());

constexpr int apply_sum(int a, int b)
{
    return a + b;
}
constexpr bool tuple_apply_test()
{
    return std::apply(apply_sum, std::make_tuple(2, 3)) == 5;
}
static_assert(tuple_apply_test());

constexpr bool make_from_tuple_test()
{
    auto p = std::make_from_tuple<std::pair<int, int>>(std::make_tuple(8, 9));
    return p.first == 8 && p.second == 9;
}
static_assert(make_from_tuple_test());

constexpr bool tuple_cmp_test()
{
    std::tuple<int, int> a { 1, 2 };
    std::tuple<int, int> b { 1, 3 };
    return a < b && a != b && !(a == b);
}
static_assert(tuple_cmp_test());

constexpr bool tuple_forward_as_test()
{
    int a    = 1;
    double b = 2.0;
    auto t   = std::forward_as_tuple(a, b);
    static_assert(std::is_same_v<decltype(t), std::tuple<int&, double&>>);
    return std::get<0>(t) == 1 && std::get<1>(t) == 2.0;
}
static_assert(tuple_forward_as_test());

// --- <source_location> ---------------------------------------------------------------------
constexpr bool srcloc_test()
{
    auto loc = std::source_location::current();
#if defined(__clang__)
    return loc.line() > 0 && loc.column() > 0 && loc.file_name()[0] != '\0';
#else
    // GCC lacks __builtin_COLUMN/__builtin_FUNCTION; line and file still work.
    return loc.line() > 0 && loc.file_name()[0] != '\0';
#endif
}
static_assert(srcloc_test());

} // namespace

int main()
{
    return 0;
}
