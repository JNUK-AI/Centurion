/**
 * @file test_stage5_contiguous.cpp
 * @brief Sovereign C++23 contiguous container and view tests.
 * @verifies REQ-CPP23-24-01
 */
// Unit test for sovereign C++23 contiguous containers & views (Phase 5.3b):
// <array> completion, <vector> (+ vector<bool>), <span>, <mdspan>.
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <array>
#include <cstddef>
#include <cstdint>
#include <mdspan>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

// --- array ---------------------------------------------------------------------
static_assert(std::tuple_size_v<std::array<int, 3>> == 3);
static_assert(std::is_same_v<std::tuple_element_t<1, std::array<int, 3>>, int>);
static_assert(std::get<2>(std::array { 1, 2, 3 }) == 3);
constexpr bool array_test()
{
    std::array a { 1, 2, 3 };
    a.fill(7);
    bool ok = a[0] == 7 && a[2] == 7;
    std::array b { 1, 2, 3 };
    a.swap(b);
    ok     = ok && a[0] == 1 && b[0] == 7;
    auto t = std::to_array({ 4, 5, 6 });
    ok     = ok && std::tuple_size_v<decltype(t)> == 3 && std::get<1>(t) == 5;
    std::array c { 1, 2, 3 };
    ok = ok && (c <=> b) < 0 && (b <=> c) > 0 && (b <=> b) == 0;
    std::array<int, 0> z {};
    ok = ok && z.empty() && z.size() == 0;
    return ok;
}
static_assert(array_test());

// --- vector ----------------------------------------------------------------------
constexpr bool vector_test()
{
    std::vector<int> v;
    bool ok = v.empty() && v.size() == 0;
    v.push_back(1);
    v.push_back(2);
    v.push_back(3);
    ok = ok && v.size() == 3 && v[1] == 2 && v.front() == 1 && v.back() == 3;
    v.insert(v.begin() + 1, 9);
    ok = ok && v.size() == 4 && v[1] == 9 && v[2] == 2;
    v.erase(v.begin());
    ok = ok && v.size() == 3 && v[0] == 9;
    v.emplace_back(7);
    ok = ok && v.back() == 7;
    v.pop_back();
    ok = ok && v.size() == 3;
    std::vector<int> w { 9, 2, 3 };
    ok = ok && v == w;
    std::vector<int> u { 1, 2 };
    ok = ok && u < v;
    v.resize(5, 8);
    ok = ok && v.size() == 5 && v[4] == 8;
    v.resize(2);
    ok = ok && v.size() == 2 && v[1] == 2;
    std::vector<int> cp(v);
    ok = ok && cp == v;
    std::vector<int> mv(std::move(cp));
    ok = ok && mv == v && cp.empty();
    std::vector<int> il { 5, 6, 7 };
    ok        = ok && il.size() == 3 && il[0] == 5;
    int raw[] = { 10, 20, 30 };
    std::vector<int> rg(raw, raw + 3);
    ok = ok && rg.size() == 3 && rg[2] == 30;
    v.assign(2, 4);
    ok = ok && v.size() == 2 && v[0] == 4;
    v.clear();
    ok = ok && v.empty();
    v.reserve(100);
    ok = ok && v.capacity() >= 100;
    v.shrink_to_fit();
    ok = ok && v.capacity() == v.size();
    return ok;
}
static_assert(vector_test());

// --- vector<bool> -------------------------------------------------------------------
constexpr bool vbool_test()
{
    std::vector<bool> vb(4, true);
    bool ok = vb.size() == 4 && vb[0] && vb[3];
    vb[1]   = false;
    ok      = ok && !vb[1];
    vb.flip();
    ok = ok && vb[0] == false && vb[1] == true;
    std::vector<bool> other { true, false };
    vb.swap(other);
    ok = ok && vb.size() == 2 && vb[0] && other.size() == 4;
    // [vector.bool] Remove the final bit in a word and overwrite it on reuse.
    vb.pop_back();
    ok = ok && vb.size() == 1 && vb.back();
    vb.pop_back();
    ok = ok && vb.empty();
    vb.resize(65, true);
    vb.pop_back();
    ok = ok && vb.size() == 64 && vb.back();
    vb.push_back(false);
    return ok && vb.size() == 65 && !vb.back() && vb[63];
}
static_assert(vbool_test());

// --- span ----------------------------------------------------------------------------
static_assert(std::ranges::borrowed_range<std::span<int>>);
static_assert(std::ranges::view<std::span<int>>);
static_assert(std::ranges::contiguous_range<std::span<int>>);
constexpr bool span_test()
{
    int a[] = { 1, 2, 3, 4, 5 };
    std::span<int> s(a);
    bool ok  = s.size() == 5 && s[2] == 3 && s.front() == 1 && s.back() == 5;
    auto f   = s.first(2);
    ok       = ok && f.size() == 2 && f[1] == 2;
    auto l   = s.last(2);
    ok       = ok && l[0] == 4;
    auto sub = s.subspan(1, 3);
    ok       = ok && sub.size() == 3 && sub[0] == 2;
    std::span<int, 3> st(a, 3);
    ok                      = ok && st.size() == 3 && st.extent == 3;
    std::span<const int> cs = s;
    ok                      = ok && cs[0] == 1;
    std::array arr { 9, 8, 7 };
    std::span<int> from_arr(arr);
    ok = ok && from_arr.size() == 3 && from_arr[0] == 9;
    return ok;
}
static_assert(span_test());

int span_bytes_runtime()
{
    int a[] = { 1, 2, 3, 4, 5 };
    std::span<int> s(a);
    return std::as_bytes(s).size() == 5 * sizeof(int) && std::as_writable_bytes(s).size() == 5 * sizeof(int);
}

// --- mdspan ---------------------------------------------------------------------------
constexpr bool mdspan_test()
{
    // 2x3 row-major matrix
    int m[6] = { 1, 2, 3, 4, 5, 6 };
    std::extents<size_t, 2, 3> ext;
    std::mdspan<int, std::extents<size_t, 2, 3>, std::layout_left> view(m, ext);
    bool ok = view.extents() == ext && view(0, 0) == 1 && view(1, 2) == 6 && view(0, 2) == 3;
    std::mdspan<int, std::extents<size_t, 2, 3>, std::layout_right> vr(m, ext);
    ok = ok && vr(1, 0) == 2; // column-major: offset = i + j*extent(0)
    std::extents<size_t, 2, 3> e2;
    std::layout_stride::mapping<std::extents<size_t, 2, 3>> sm(e2, std::array<size_t, 2> { 3, 1 });
    ok = ok && sm(1, 2) == 5; // strides {3,1}: offset = 1*3 + 2*1 = 5
    std::dextents<size_t, 2> de(2, 3);
    ok = ok && de.rank() == 2 && de.extent(0) == 2 && de.extent(1) == 3 && de.size() == 6;
    return ok;
}
static_assert(mdspan_test());

int main()
{
    return span_bytes_runtime() ? 0 : 1;
}
