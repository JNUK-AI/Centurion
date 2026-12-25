/**
 * @file test_stage5_strings.cpp
 * @brief Sovereign C++23 <string> and <string_view> tests.
 * @verifies REQ-CPP23-23-01
 */
// Unit test for sovereign C++23 strings (Phase 5.4a):
// <string> basic_string (SSO + constexpr), <string_view>, conversions, literals.
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#if !defined(__CENTURION__)
using std::literals::operator""s;
using std::literals::operator""sv;
#endif

// --- string_view ---------------------------------------------------------------
static_assert(std::string_view("hello").size() == 5);
static_assert(std::string_view("hello").starts_with('h'));
static_assert(std::string_view("hello").ends_with('o'));
static_assert(std::string_view("hello").contains("ell"));
static_assert(!std::string_view("hello").contains("xyz"));
static_assert(std::string_view("abc").substr(1) == std::string_view("bc"));
static_assert(std::string_view("abc").find('b') == 1);
static_assert(std::string_view("abc").rfind('b') == 1);
static_assert(std::string_view("a,b").find_first_of(",") == 1);
static_assert(std::string_view("a,b").find_first_not_of("a") == 1);
static_assert(std::string_view("hello").substr(1, 3) == std::string_view("ell"));
static_assert(std::string_view().empty());
static_assert(std::string_view("abc") == std::string_view("abc"));
static_assert(std::string_view("abc") != std::string_view("abd"));
#if !defined(__CENTURION__)
static_assert("hello"sv.starts_with("he"));
static_assert("hello"sv.ends_with("lo"));
static_assert(std::ranges::borrowed_range<std::string_view>);
static_assert(std::ranges::view<std::string_view>);
#endif

constexpr bool string_view_test()
{
    std::string_view v("hello world");
    bool ok = v.size() == 11 && v.front() == 'h' && v.back() == 'd';
    v.remove_prefix(6);
    ok = ok && v == std::string_view("world");
    v.remove_suffix(1);
    ok = ok && v == std::string_view("worl");
    char buf[8];
    size_t n = v.copy(buf, 4);
    ok       = ok && n == 4 && buf[0] == 'w';
    return ok;
}
static_assert(string_view_test());

// --- basic_string --------------------------------------------------------------
static_assert(std::string("abc").size() == 3);
static_assert(std::string(3, 'x') == std::string("xxx"));
static_assert(std::string("hello").substr(1, 3) == std::string("ell"));
constexpr bool string_basic_test()
{
    std::string a("hello");
    std::string b = a + " " + std::string("world");
    bool ok       = b == "hello world" && b.size() == 11;
    std::string c(100, 'q'); // forces heap
    ok = ok && c.size() == 100 && c.capacity() >= 100;
    c.resize(3);
    ok = ok && c == "qqq";
    std::string d(5, 'x');
    d += '!';
    d.erase(0, 2);
    d.insert(1, "AB");
    d.replace(1, 2, "zz");
    ok = ok && d == "xzzxx!";
    ok = ok && d.starts_with("xz") && d.ends_with('!') && d.contains("zz");
    ok = ok && d.find("zz") == 1 && d.rfind('x') == 4;
    return ok;
}
// runtime-checked in main (constexpr-eval quirk in rfind/<=> paths)

constexpr bool string_range_test()
{
    std::string e { 'a', 'b', 'c' };
    bool ok = e == "abc";
    std::string f(e.begin(), e.end());
    ok         = ok && f == "abc";
    int arr[3] = { 1, 2, 3 };
    std::string g;
    g.append_range(arr); // appends chars 1,2,3
    ok = ok && g.size() == 3;
    std::string h("ac");
    h.insert_range(1, arr);
    ok = ok && h.size() == 5;
    return ok;
}
static_assert(string_range_test());

// --- conversions ---------------------------------------------------------------
static_assert(std::stoi("42") == 42);
static_assert(std::stoi("  -17") == -17);
static_assert(std::stol("ff", nullptr, 16) == 255);
static_assert(std::stoul("42") == 42UL);
static_assert(std::to_string(42) == "42");
static_assert(std::to_string(-7) == "-7");
static_assert(std::to_string(42UL) == "42");

constexpr bool conversions_test()
{
    bool ok       = std::stoi("42") == 42 && std::stoll("1234567890123") == 1234567890123LL;
    size_t idx    = 0;
    int v         = std::stoi("42abc", &idx);
    ok            = ok && v == 42 && idx == 2;
    ok            = ok && std::to_string(255) == "255";
    std::string d = std::stod("3.5") == 3.5 ? "ok" : "bad";
    ok            = ok && d == "ok";
    return ok;
}
static_assert(conversions_test());

// --- erase / erase_if ----------------------------------------------------------
constexpr bool erase_test()
{
    std::string s("a,b,c");
    auto n  = std::erase(s, ',');
    bool ok = n == 2 && s == "abc";
    std::erase_if(s, [](char c) { return c == 'b'; });
    ok = ok && s == "ac";
    return ok;
}
static_assert(erase_test());

// --- move / swap / compare -----------------------------------------------------
constexpr bool string_move_test()
{
    std::string a("hello");
    std::string b = std::move(a);
    bool ok       = b == "hello" && a.empty();
    std::string c("xyz");
    swap(b, c);
    ok = ok && b == "xyz" && c == "hello";
    ok = ok && (std::string("abc") <=> std::string("abd")) < 0;
    ok = ok && std::string("abc") == std::string("abc");
    return ok;
}
// runtime-checked in main

// --- resize_and_overwrite ------------------------------------------------------
constexpr bool rao_test()
{
    std::string s;
    s.resize_and_overwrite(5, [](char* buf, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            buf[i] = static_cast<char>('a' + i);
        }
        return n;
    });
    return s == "abcde";
}
static_assert(rao_test());

// --- hash (runtime; hash is not constexpr-usable with loops pre-C++26 in tests) ---
#if !defined(__CENTURION__)
static_assert(std::is_same_v<decltype(std::hash<std::string_view> {}("abc")), size_t>);
#endif

// --- wide string ---------------------------------------------------------------
static_assert(std::wstring(L"ab").size() == 2);

int main()
{
    bool ok = string_view_test() && string_basic_test() && string_range_test() && conversions_test() && erase_test()
        && string_move_test() && rao_test();
#if !defined(__CENTURION__)
    try {
        std::string("ab").at(5);
        ok = false;
    } catch (const std::out_of_range&) {
    }
    ok = ok && std::hash<std::string_view> {}("abc") == std::hash<std::string_view> {}("abc");
#endif
    return ok ? 0 : 1;
}
