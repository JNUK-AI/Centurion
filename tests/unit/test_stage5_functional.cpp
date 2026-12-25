// Unit test for sovereign C++23 <functional> (Phase 5.2b):
// invoke/invoke_r, reference_wrapper, mem_fn, bind family, function,
// functors (arithmetic/comparison/logical/bitwise + void specs),
// ranges comparison CPOs, hash, searchers.
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <cstddef>
#include <exception>
#include <functional>
#include <tuple>
#include <type_traits>
#include <utility>

// --- invoke -----------------------------------------------------------------
struct Counter {
    int value = 7;
    constexpr int add(int x) const
    {
        return value + x;
    }
    constexpr int twice()
    {
        return value * 2;
    }
};

constexpr int free_add(int a, int b)
{
    return a + b;
}

static_assert(std::invoke(&Counter::value, Counter {}) == 7);
static_assert(std::invoke(&Counter::add, Counter {}, 5) == 12);
static_assert(std::invoke(free_add, 2, 3) == 5);
static_assert(std::invoke([](int x) { return x * 3; }, 4) == 12);
static_assert(std::invoke_r<long>(free_add, 2, 3) == 5L);

// --- reference_wrapper ------------------------------------------------------
static_assert(std::is_same_v<std::unwrap_reference_t<std::reference_wrapper<int>>, int&>);
static_assert(std::is_same_v<std::unwrap_ref_decay_t<std::reference_wrapper<int>&>, int&>);
static_assert(std::is_same_v<std::unwrap_ref_decay_t<int&&>, int>);

// --- placeholders / traits ----------------------------------------------------
static_assert(std::is_placeholder_v<decltype(std::placeholders::_1)> == 1);
static_assert(std::is_placeholder_v<decltype(std::placeholders::_3)> == 3);
static_assert(std::is_placeholder_v<int> == 0);

// --- functors -----------------------------------------------------------------
static_assert(std::plus<int> {}(4, 5) == 9);
static_assert(std::minus<int> {}(4, 5) == -1);
static_assert(std::multiplies<int> {}(4, 5) == 20);
static_assert(std::divides<int> {}(9, 2) == 4);
static_assert(std::modulus<int> {}(9, 2) == 1);
static_assert(std::negate<int> {}(5) == -5);
static_assert(std::equal_to<int> {}(5, 5));
static_assert(std::not_equal_to<int> {}(5, 6));
static_assert(std::less<int> {}(5, 6));
static_assert(std::less_equal<int> {}(5, 5));
static_assert(std::greater<int> {}(6, 5));
static_assert(std::greater_equal<int> {}(5, 5));
static_assert(std::logical_and<bool> {}(true, true));
static_assert(!std::logical_or<bool> {}(false, false));
static_assert(std::logical_not<bool> {}(false));
static_assert((std::bit_and<int> {}(6, 3)) == 2);
static_assert((std::bit_or<int> {}(6, 3)) == 7);
static_assert((std::bit_xor<int> {}(6, 3)) == 5);
static_assert((~std::bit_not<int> {}(0)) == 0);

// void (transparent) specializations
static_assert(std::plus<void> {}(4, 5) == 9);
static_assert(std::less<void> {}(4, 5));
static_assert(std::less<void> {}(5, 4) == false);
static_assert(std::equal_to<void> {}(5, 5));
static_assert(std::logical_and<void> {}(true, 1));
static_assert((std::bit_and<void> {}(6, 3)) == 2);
static_assert(std::is_same_v<std::plus<void>::is_transparent, void>);

// --- ranges comparison CPOs ----------------------------------------------------
static_assert(std::ranges::less(4, 5));
static_assert(std::ranges::equal_to(5, 5));
static_assert(std::ranges::greater_equal(5, 5));
static_assert(!std::ranges::not_equal_to(5, 5));

// --- mem_fn -------------------------------------------------------------------
static_assert(std::mem_fn(&Counter::value)(Counter {}) == 7);
static_assert(std::mem_fn(&Counter::add)(Counter {}, 5) == 12);

// --- bind ---------------------------------------------------------------------
constexpr auto bound_add = std::bind(free_add, std::placeholders::_1, 10);
static_assert(bound_add(5) == 15);
static_assert(std::is_bind_expression_v<std::remove_cv_t<decltype(bound_add)>>);
static_assert(!std::is_bind_expression_v<int>);

static_assert(std::bind_front(free_add, 10)(5) == 15);
static_assert(std::bind_back(free_add, 10)(5) == 15);

constexpr auto bound_sub
    = std::bind([](int a, int b, int c) { return a - b - c; }, std::placeholders::_2, std::placeholders::_1, 1);
static_assert(bound_sub(5, 9) == 3); // 9 - 5 - 1

static_assert(std::not_fn([](int x) { return x > 0; })(5) == false);
static_assert(std::not_fn([](int x) { return x > 0; })(-5) == true);

// --- function -----------------------------------------------------------------
using IntFn = std::function<int(int)>;
static_assert(std::is_invocable_v<IntFn, int>);

// --- searchers ----------------------------------------------------------------
using It = const char*;

// --- runtime tests ------------------------------------------------------------
static bool reference_wrapper_test()
{
    int x  = 3;
    auto r = std::ref(x);
    static_assert(std::is_same_v<decltype(r), std::reference_wrapper<int>>);
    r.get() = 8;
    if (x != 8)
        return false;
    int& xr = r; // conversion operator
    if (&xr != &x)
        return false;
    auto cr = std::cref(x);
    static_assert(std::is_same_v<decltype(cr), std::reference_wrapper<const int>>);
    if (cr.get() != 8)
        return false;
    // call through wrapper holding a callable
    auto lam = [](int v) { return v + 1; };
    auto rl  = std::ref(lam);
    if (rl(5) != 6)
        return false;
    // member access through wrapper
    Counter c { 4 };
    auto rc = std::ref(c);
    if (rc.get().add(1) != 5)
        return false;
    // equality
    if (!(std::ref(x) == std::ref(x)))
        return false;
    // hash of reference_wrapper
    std::hash<std::reference_wrapper<int>> h;
    if (h(std::ref(x)) != h(std::ref(x)))
        return false;
    return true;
}

static bool invoke_member_test()
{
    Counter c { 10 };
    Counter* pc = &c;
    if (std::invoke(&Counter::twice, c) != 20)
        return false;
    if (std::invoke(&Counter::twice, pc) != 20)
        return false;
    if (std::invoke(&Counter::twice, std::ref(c)) != 20)
        return false;
    if (std::invoke(&Counter::value, pc) != 10)
        return false;
    return true;
}

static bool function_test()
{
    IntFn f;
    if (f)
        return false;
    bool threw = false;
    try {
        (void)f(1);
    } catch (const std::bad_function_call&) {
        threw = true;
    }
    if (!threw)
        return false;
    f = [](int x) { return x + 1; };
    if (!f || f(4) != 5)
        return false;
    IntFn g = f; // copy
    if (g(4) != 5)
        return false;
    f = nullptr;
    if (f)
        return false;
    return true;
}

static bool move_only_function_test()
{
    std::move_only_function<int(int)> f = [](int x) { return x * 2; };
    if (f(21) != 42)
        return false;
    return true;
}

static bool searcher_test()
{
    const char text[] = "abracadabra";
    const char pat[]  = "cad";
    It begin          = text;
    It end            = text + 11;
    It pbegin         = pat;
    It pend           = pat + 3;
    auto r1           = std::default_searcher<It, It>(pbegin, pend)(begin, end);
    if (r1.first != text + 4 || r1.second != text + 7)
        return false;
    auto r2 = std::boyer_moore_horspool_searcher<It, It>(pbegin, pend)(begin, end);
    if (r2.first != text + 4 || r2.second != text + 7)
        return false;
    auto r3 = std::boyer_moore_searcher<It, It>(pbegin, pend)(begin, end);
    if (r3.first != text + 4 || r3.second != text + 7)
        return false;
    // not found
    const char np[] = "xyz";
    auto r4         = std::default_searcher<It, It>(np, np + 3)(begin, end);
    if (r4.first != end || r4.second != end)
        return false;
    return true;
}

int main()
{
    if (!reference_wrapper_test())
        return 10;
    if (!invoke_member_test())
        return 11;
    if (!function_test())
        return 12;
    if (!move_only_function_test())
        return 13;
    if (!searcher_test())
        return 14;
    return 0;
}
