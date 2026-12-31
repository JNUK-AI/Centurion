/**
 * @file test_stage5_algorithms.cpp
 * @brief Sovereign C++23 <algorithm> and <numeric> tests.
 * @verifies REQ-CPP23-27-01
 */
// Unit test for sovereign C++23 <algorithm> + <numeric> (Phase 5.2d):
// classic constexpr algorithms and ranges::* constrained overloads.
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <algorithm>
#include <array>
#include <cstddef>
#include <numeric>
#include <type_traits>
#include <utility>

// --- min/max/clamp/minmax ----------------------------------------------------
static_assert(std::min(3, 7) == 3);
static_assert(std::max(3, 7) == 7);
static_assert(std::clamp(9, 0, 5) == 5);
static_assert(std::clamp(-2, 0, 5) == 0);
static_assert(std::clamp(3, 0, 5) == 3);
static_assert(std::min({ 1, 5, 3 }) == 1);
static_assert(std::max({ 1, 5, 3 }) == 5);
static_assert(std::minmax(4, 2).min == 2 && std::minmax(4, 2).max == 4);
static_assert(std::minmax({ 3, 1, 2 }).min == 1 && std::minmax({ 3, 1, 2 }).max == 3);

// --- non-modifying sequence operations ---------------------------------------
constexpr int a[] = { 1, 2, 3, 4, 2, 6 };
static_assert(std::all_of(a, a + 6, [](int x) { return x > 0; }));
static_assert(!std::all_of(a, a + 6, [](int x) { return x > 2; }));
static_assert(std::any_of(a, a + 6, [](int x) { return x == 6; }));
static_assert(std::none_of(a, a + 6, [](int x) { return x < 0; }));
static_assert(std::find(a, a + 6, 4) == a + 3);
static_assert(std::find(a, a + 6, 99) == a + 6);
static_assert(std::find_if(a, a + 6, [](int x) { return x % 2 == 0; }) == a + 1);
static_assert(std::find_if_not(a, a + 6, [](int x) { return x % 2 == 1; }) == a + 1);
static_assert(std::count(a, a + 6, 2) == 2);
static_assert(std::count_if(a, a + 6, [](int x) { return x % 2 == 0; }) == 4);
static_assert(std::adjacent_find(a, a + 6) == a + 6);
constexpr int dup[] = { 1, 2, 2, 3 };
static_assert(std::adjacent_find(dup, dup + 4) == dup + 1);
static_assert(std::equal(a, a + 6, a));
constexpr int b[] = { 1, 2, 3 };
static_assert(!std::equal(a, a + 6, b, b + 3));
// [alg.equal] The predicate compares corresponding elements in two bounded ranges.
constexpr auto follows = [](int x, int y) { return x == y + 1; };
static_assert(std::equal(a + 1, a + 4, b, b + 3, follows));
static_assert(!std::equal(a, a + 3, b, b + 3, follows));
static_assert(!std::equal(a + 1, a + 3, b, b + 3, follows));
static_assert(std::mismatch(a, a + 6, b, b + 3).first == a + 3);
static_assert(std::search(a, a + 6, b, b + 2) == a); // subsequence at start
constexpr int pat[] = { 3, 4 };
static_assert(std::search(a, a + 6, pat, pat + 2) == a + 2);
static_assert(std::starts_with(a, a + 6, b, b + 3));
static_assert(!std::starts_with(a, a + 6, pat, pat + 2));
constexpr int tail[] = { 2, 6 };
static_assert(std::ends_with(a, a + 6, tail, tail + 2));
static_assert(std::contains(a, a + 6, 6));
static_assert(!std::contains(a, a + 6, 99));

// --- for_each -----------------------------------------------------------------
constexpr int for_each_sum()
{
    int arr[] = { 1, 2, 3, 4 };
    int sum   = 0;
    std::for_each(arr, arr + 4, [&sum](int x) { sum += x; });
    return sum;
}
static_assert(for_each_sum() == 10);

// --- modifying: copy/move/transform/replace/fill ------------------------------
constexpr bool copy_test()
{
    int src[]   = { 1, 2, 3 };
    int dst[3]  = { 0, 0, 0 };
    int* e      = std::copy(src, src + 3, dst);
    int dst2[3] = { 0, 0, 0 };
    std::copy_n(src, 3, dst2);
    int dst3[3] = { 0, 0, 0 };
    std::copy_if(src, src + 3, dst3, [](int x) { return x > 1; });
    bool ok     = e == dst + 3 && dst[0] == 1 && dst[2] == 3 && dst2[2] == 3;
    ok          = ok && dst3[0] == 2 && dst3[1] == 3;
    int back[3] = { 0, 0, 0 };
    std::copy_backward(src, src + 3, back + 3);
    ok        = ok && back[0] == 1 && back[2] == 3;
    int mv[3] = { 0, 0, 0 };
    std::move(src, src + 3, mv);
    ok         = ok && mv[1] == 2;
    int out[3] = { 0, 0, 0 };
    std::transform(src, src + 3, out, [](int x) { return x * 10; });
    ok          = ok && out[2] == 30;
    int src2[]  = { 1, 1, 1 };
    int out2[3] = { 0, 0, 0 };
    std::transform(src, src + 3, src2, out2, [](int x, int y) { return x + y; });
    ok         = ok && out2[0] == 2;
    int rep[3] = { 1, 2, 1 };
    std::replace(rep, rep + 3, 1, 9);
    ok          = ok && rep[0] == 9 && rep[2] == 9;
    int repc[3] = { 0, 0, 0 };
    std::replace_copy(rep, rep + 3, repc, 9, 7);
    ok        = ok && repc[0] == 7 && repc[1] == 2;
    int fl[3] = { 0, 0, 0 };
    std::fill(fl, fl + 3, 5);
    std::fill_n(fl, 2, 8);
    ok         = ok && fl[0] == 8 && fl[2] == 5;
    int gen[3] = { 0, 0, 0 };
    int n      = 0;
    std::generate(gen, gen + 3, [&n]() { return ++n; });
    ok = ok && gen[0] == 1 && gen[2] == 3;
    return ok;
}
static_assert(copy_test());

// --- remove/unique/reverse/rotate/shift ----------------------------------------
constexpr bool mut_test()
{
    int r1[]  = { 1, 2, 1, 3, 1 };
    auto e    = std::remove(r1, r1 + 5, 1);
    bool ok   = e == r1 + 2 && r1[0] == 2 && r1[1] == 3;
    int r2[]  = { 1, 2, 1, 3 };
    int o2[4] = { 0, 0, 0, 0 };
    std::remove_copy(r2, r2 + 4, o2, 1);
    ok        = ok && o2[0] == 2 && o2[1] == 3;
    int u[]   = { 1, 1, 2, 2, 3, 1 };
    auto ue   = std::unique(u, u + 6);
    ok        = ok && ue == u + 4 && u[0] == 1 && u[1] == 2 && u[2] == 3 && u[3] == 1;
    int uc[6] = { 0, 0, 0, 0, 0, 0 };
    std::unique_copy(u, u + 6, uc);
    ok       = ok && uc[3] == 1;
    int rv[] = { 1, 2, 3, 4 };
    std::reverse(rv, rv + 4);
    ok         = ok && rv[0] == 4 && rv[3] == 1;
    int rvc[4] = { 0, 0, 0, 0 };
    std::reverse_copy(rv, rv + 4, rvc);
    ok        = ok && rvc[0] == 1 && rvc[3] == 4;
    int ro[]  = { 1, 2, 3, 4, 5 };
    auto mid  = std::rotate(ro, ro + 2, ro + 5);
    ok        = ok && mid == ro + 3 && ro[0] == 3 && ro[2] == 5 && ro[4] == 2;
    int sh[]  = { 1, 2, 3, 4, 5 };
    auto se   = std::shift_left(sh, sh + 5, 2);
    ok        = ok && se == sh + 3 && sh[0] == 3 && sh[2] == 5;
    int shr[] = { 1, 2, 3, 4, 5 };
    auto sre  = std::shift_right(shr, shr + 5, 2);
    ok        = ok && sre == shr + 2 && shr[2] == 1 && shr[4] == 3;
    return ok;
}
static_assert(mut_test());

// --- partition / sort / heap ---------------------------------------------------
constexpr bool sort_test()
{
    int s[] = { 5, 3, 1, 4, 2 };
    std::sort(s, s + 5);
    bool ok = s[0] == 1 && s[4] == 5;
    std::sort(s, s + 5, [](int x, int y) { return x > y; });
    ok       = ok && s[0] == 5 && s[4] == 1;
    int st[] = { 5, 3, 1, 4, 2 };
    std::stable_sort(st, st + 5);
    ok       = ok && st[0] == 1 && st[4] == 5;
    ok       = ok && std::is_sorted(s, s + 5, [](int x, int y) { return x > y; });
    int ne[] = { 9, 7, 5, 3, 1, 8 };
    std::nth_element(ne, ne + 2, ne + 6);
    ok       = ok && ne[2] == 5;
    int ps[] = { 9, 7, 5, 3, 1, 8 };
    std::partial_sort(ps, ps + 3, ps + 6);
    ok      = ok && ps[0] == 1 && ps[1] == 3 && ps[2] == 5;
    int h[] = { 3, 1, 4, 1, 5, 9, 2, 6 };
    std::make_heap(h, h + 8);
    ok = ok && std::is_heap(h, h + 8) && h[0] == 9;
    std::push_heap(h, h + 8); // no-op on heap
    ok = ok && std::is_heap(h, h + 8);
    std::pop_heap(h, h + 8);
    ok = ok && h[7] == 9 && std::is_heap(h, h + 7);
    std::sort_heap(h, h + 7);
    ok = ok && std::is_sorted(h, h + 7);
    return ok;
}
static_assert(sort_test());

// --- binary search / minmax elements -------------------------------------------
constexpr bool bs_test()
{
    int s[] = { 1, 2, 3, 4, 5, 6 };
    bool ok = std::binary_search(s, s + 6, 4);
    ok      = ok && !std::binary_search(s, s + 6, 7);
    ok      = ok && std::lower_bound(s, s + 6, 3) == s + 2;
    ok      = ok && std::upper_bound(s, s + 6, 3) == s + 3;
    auto er = std::equal_range(s, s + 6, 3);
    ok      = ok && er.first == s + 2 && er.second == s + 3;
    ok      = ok && *std::min_element(s, s + 6) == 1;
    ok      = ok && *std::max_element(s, s + 6) == 6;
    auto mm = std::minmax_element(s, s + 6);
    ok      = ok && *mm.first == 1 && *mm.second == 6;
    return ok;
}
static_assert(bs_test());

// --- merge / set ops ------------------------------------------------------------
constexpr bool set_test()
{
    int x[]  = { 1, 3, 5 };
    int y[]  = { 2, 3, 4 };
    int m[6] = { 0, 0, 0, 0, 0, 0 };
    auto me  = std::merge(x, x + 3, y, y + 3, m);
    bool ok  = me == m + 6 && m[0] == 1 && m[1] == 2 && m[5] == 5;
    int u[6] = { 0, 0, 0, 0, 0, 0 };
    auto ue  = std::set_union(x, x + 3, y, y + 3, u);
    ok       = ok && ue == u + 5 && u[0] == 1 && u[4] == 5;
    int i[3] = { 0, 0, 0 };
    auto ie  = std::set_intersection(x, x + 3, y, y + 3, i);
    ok       = ok && ie == i + 1 && i[0] == 3;
    int d[3] = { 0, 0, 0 };
    auto de  = std::set_difference(x, x + 3, y, y + 3, d);
    ok       = ok && de == d + 2 && d[0] == 1 && d[1] == 5;
    ok       = ok && std::includes(x, x + 3, y + 1, y + 2); // 3 in x
    return ok;
}
static_assert(set_test());

// --- permutations / lexicographical ---------------------------------------------
constexpr bool perm_test()
{
    int p[]   = { 1, 2, 3 };
    bool ok   = std::next_permutation(p, p + 3);
    ok        = ok && p[0] == 1 && p[1] == 3 && p[2] == 2;
    ok        = ok && std::prev_permutation(p, p + 3);
    ok        = ok && p[0] == 1 && p[1] == 2 && p[2] == 3;
    ok        = ok && std::next_permutation(p, p + 3); // 1,2,3 -> 1,3,2
    ok        = ok && p[1] == 3;
    int r[]   = { 1, 2, 3 };
    int s[]   = { 1, 3, 2 };
    ok        = ok && std::is_permutation(r, r + 3, s);
    ok        = ok && std::lexicographical_compare(r, r + 3, s, s + 3);
    int big[] = { 2, 0, 0 };
    ok        = ok && !std::lexicographical_compare(big, big + 3, r, r + 3);
    return ok;
}
static_assert(perm_test());

// --- swap_ranges / sample / shuffle ----------------------------------------------
constexpr bool swap_test()
{
    int x[] = { 1, 2, 3 };
    int y[] = { 7, 8, 9 };
    auto e  = std::swap_ranges(x, x + 3, y);
    return e == y + 3 && x[0] == 7 && y[2] == 3;
}
static_assert(swap_test());

// --- numeric: iota/accumulate/reduce/inner_product/partial_sum/adjacent_diff ---
constexpr bool num_test()
{
    int v[5] = { 0, 0, 0, 0, 0 };
    std::iota(v, v + 5, 1);
    bool ok   = v[0] == 1 && v[4] == 5;
    ok        = ok && std::accumulate(v, v + 5, 0) == 15;
    ok        = ok && std::accumulate(v, v + 5, 1, [](int a, int b) { return a * b; }) == 120;
    ok        = ok && std::reduce(v, v + 5, 0) == 15;
    int w[]   = { 1, 2, 3 };
    ok        = ok && std::inner_product(v, v + 3, w, 0) == 14; // 1*1+2*2+3*3
    ok        = ok && std::transform_reduce(v, v + 3, w, 0) == 14;
    int ps[5] = { 0, 0, 0, 0, 0 };
    std::partial_sum(v, v + 5, ps);
    ok        = ok && ps[0] == 1 && ps[4] == 15;
    int ad[5] = { 0, 0, 0, 0, 0 };
    std::adjacent_difference(v, v + 5, ad);
    ok        = ok && ad[0] == 1 && ad[1] == 1 && ad[4] == 1;
    int sc[5] = { 0, 0, 0, 0, 0 };
    std::inclusive_scan(v, v + 5, sc);
    ok        = ok && sc[4] == 15;
    int es[5] = { 0, 0, 0, 0, 0 };
    std::exclusive_scan(v, v + 5, es, 0);
    ok        = ok && es[0] == 0 && es[4] == 10;
    int ts[5] = { 0, 0, 0, 0, 0 };
    std::transform_inclusive_scan(v, v + 5, ts, [](int a, int b) { return a + b; }, [](int x) { return x * 2; });
    ok        = ok && ts[0] == 2 && ts[4] == 30;
    int te[5] = { 0, 0, 0, 0, 0 };
    std::transform_exclusive_scan(v, v + 5, te, 0, [](int a, int b) { return a + b; }, [](int x) { return x * 2; });
    ok = ok && te[0] == 0 && te[4] == 20;
    ok = ok && std::gcd(12, 18) == 6;
    ok = ok && std::lcm(4, 6) == 12;
    ok = ok && std::midpoint(1, 3) == 2;
    ok = ok && std::midpoint(0, 5) == 2; // rounds toward first arg on tie
    return ok;
}
static_assert(num_test());

// --- ranges::* overloads (host path) ---------------------------------------------
#if !defined(__CENTURION__)
static_assert(std::ranges::is_sorted(std::array { 1, 2, 3 }));
static_assert(*std::ranges::find(std::array { 1, 2, 3 }, 2) == 2);
static_assert(std::ranges::count(std::array { 1, 2, 2 }, 2) == 2);
static_assert(std::ranges::all_of(std::array { 1, 2, 3 }, [](int x) { return x > 0; }));
static_assert(std::ranges::equal(std::array { 1, 2 }, std::array { 1, 2 }));
static_assert(std::ranges::min(std::array { 3, 1, 2 }) == 1);
static_assert(std::ranges::max(std::array { 3, 1, 2 }) == 3);
static_assert(std::ranges::clamp(9, 0, 5) == 5);
static_assert(std::ranges::binary_search(std::array { 1, 2, 3 }, 2));
static_assert(std::ranges::contains(std::array { 1, 2, 3 }, 3));
static_assert(std::ranges::starts_with(std::array { 1, 2, 3 }, std::array { 1, 2 }));
static_assert(std::ranges::ends_with(std::array { 1, 2, 3 }, std::array { 2, 3 }));
static_assert(std::ranges::fold_left(std::array { 1, 2, 3, 4 }, 0, [](int a, int b) { return a + b; }) == 10);
static_assert(std::ranges::fold_left_first(std::array { 1, 2, 3 }, [](int a, int b) { return a + b; }).value() == 6);

constexpr bool ranges_mut()
{
    std::array in { 5, 3, 1, 4, 2 };
    std::ranges::sort(in);
    std::array out { 0, 0, 0, 0, 0 };
    std::ranges::copy(in, out.begin());
    std::array rev { 0, 0, 0, 0, 0 };
    std::ranges::reverse_copy(in, rev.begin());
    std::ranges::fill(out, 7);
    std::ranges::transform(in, out.begin(), [](int x) { return x + 1; });
    std::ranges::for_each(in, [](int&) { });
    auto mm = std::ranges::minmax(in);
    bool ok = in[0] == 1 && rev[0] == 5 && out[0] == 2 && mm.min == 1 && mm.max == 5;
    std::ranges::replace(out, 2, 9);
    ok = ok && out[0] == 9;
    std::ranges::reverse(in);
    ok = ok && in[0] == 5;
    return ok;
}
static_assert(ranges_mut());

constexpr bool ranges_numeric()
{
    std::array v { 1, 2, 3, 4 };
    std::array out { 0, 0, 0, 0 };
    std::ranges::inclusive_scan(v, out.begin());
    std::array out2 { 0, 0, 0, 0 };
    std::ranges::partial_sum(v, out2.begin());
    std::ranges::iota(v, 10);
    return out[3] == 10 && out2[3] == 10 && v[0] == 10;
}
static_assert(ranges_numeric());
#endif

int main()
{
    return 0;
}
