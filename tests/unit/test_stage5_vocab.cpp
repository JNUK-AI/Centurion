/**
 * @file test_stage5_vocab.cpp
 * @brief Sovereign C++23 vocabulary type header tests.
 * @verifies REQ-CPP23-22-01
 */
// Unit test for sovereign C++23 vocabulary types (Phase 5.3a):
// <optional>, <expected>, <variant>, <any>, <bitset>.
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <any>
#include <bitset>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

// --- optional ----------------------------------------------------------------
static_assert(std::optional<int>().has_value() == false);
static_assert(std::optional<int>(42).value() == 42);
static_assert(*std::optional<int>(7) == 7);
static_assert(std::optional<int>(3).value_or(9) == 3);
static_assert(std::optional<int>().value_or(9) == 9);
static_assert(std::optional<int>(1) == std::optional<int>(1));
static_assert(std::optional<int>(1) != std::optional<int>(2));
static_assert(std::optional<int>() == std::nullopt);
static_assert(std::optional<int>(1) != std::nullopt);
static_assert(std::optional<int>(1) < std::optional<int>(2));
static_assert(std::optional<int>() < std::optional<int>(0));

constexpr std::optional<int> opt_constexpr_test()
{
    std::optional<int> o;
    o                    = 5;
    std::optional<int> p = o;
    p.emplace(6);
    return p;
}
static_assert(opt_constexpr_test().value() == 6);

constexpr int opt_monadic_test()
{
    std::optional<int> o = 2;
    auto a               = o.and_then([](int v) { return std::optional<long>(v * 10L); });
    auto b               = std::optional<int>().or_else([] { return std::optional<int>(7); });
    auto c               = o.transform([](int v) { return v + 1; });
    return static_cast<int>(a.value()) + b.value() + c.value();
}
static_assert(opt_monadic_test() == 20 + 7 + 3);

// --- expected ----------------------------------------------------------------
static_assert(std::expected<int, std::string>(42).value() == 42);
static_assert(std::expected<int, std::string>(std::unexpected<std::string>("err")).has_value() == false);
static_assert(std::expected<int, std::string>(std::unexpected<std::string>("err")).error() == "err");
static_assert(std::expected<void, int>(std::unexpected<int>(9)).error() == 9);
static_assert(std::expected<void, int>().has_value());

constexpr int exp_monadic_test()
{
    std::expected<int, int> ok  = 3;
    std::expected<int, int> err = std::unexpected<int>(4);
    auto a                      = ok.and_then([](int v) { return std::expected<int, int>(v * 2); });
    auto b                      = err.or_else([](int e) { return std::expected<int, int>(e + 1); });
    auto c                      = ok.transform([](int v) { return v * 3; });
    auto d                      = err.transform_error([](int e) { return e * 2; });
    return a.value() + b.value() + c.value() + d.error();
}
static_assert(exp_monadic_test() == 6 + 5 + 9 + 8);
static_assert(std::expected<int, int>(1) == std::expected<int, int>(1));
static_assert(std::expected<int, int>(1) != std::expected<int, int>(2));
static_assert(std::expected<int, int>(std::unexpected<int>(1)) == std::unexpected<int>(1));

// --- variant -----------------------------------------------------------------
static_assert(std::variant<int, std::string>(std::in_place_index<1>, "hi").index() == 1);
static_assert(std::get<1>(std::variant<int, std::string>(std::in_place_index<1>, "hi")) == "hi");
static_assert(std::holds_alternative<int>(std::variant<int, std::string>(42)));
static_assert([] {
    std::variant<int, std::string> v(42);
    return std::get_if<0>(&v) != nullptr;
}());
static_assert(std::variant<int, std::string>(42) == std::variant<int, std::string>(42));
static_assert(std::variant<int, std::string>(42) != std::variant<int, std::string>(43));
static_assert(std::variant_size_v<std::variant<int, double, char>> == 3);
static_assert(std::is_same_v<std::variant_alternative_t<2, std::variant<int, double, char>>, char>);

constexpr int visit_test()
{
    std::variant<int, std::string> v = 5;
    int a                            = std::visit(
        [](auto&& x) -> int {
            if constexpr (std::is_same_v<std::decay_t<decltype(x)>, int>)
                return x;
            else
                return 100;
        },
        v);
    v     = std::string("ignored");
    int b = std::visit(
        [](auto&& x) -> int {
            if constexpr (std::is_same_v<std::decay_t<decltype(x)>, int>)
                return x;
            else
                return 100;
        },
        v);
    std::variant<int, long> w = 3;
    std::variant<int, long> u = 7;
    int c                     = std::visit([](auto x, auto y) { return static_cast<int>(x + y); }, u, w);
    return a + b + c;
}
static_assert(visit_test() == 5 + 100 + 10);

// --- any ---------------------------------------------------------------------

// --- bitset ------------------------------------------------------------------
static_assert(std::bitset<8>("10100010").to_ulong() == 0x45);
static_assert(std::bitset<8>(0xFF).count() == 8);
static_assert(std::bitset<8>(0x0F).all() == false);
static_assert(std::bitset<8>(0xFF).all());
static_assert(std::bitset<8>(0xFF).any());
static_assert(!std::bitset<8>().any());
static_assert(!std::bitset<8>(0x80).none());
static_assert(std::bitset<8>().none());
static_assert((std::bitset<8>(0xF0) & std::bitset<8>(0x3C)).to_ulong() == 0x30);
static_assert((std::bitset<8>(0xF0) | std::bitset<8>(0x0F)).to_ulong() == 0xFF);
static_assert((std::bitset<8>(0xF0) ^ std::bitset<8>(0xFF)).to_ulong() == 0x0F);
static_assert((std::bitset<8>(1) << 3).to_ulong() == 8);
static_assert((std::bitset<8>(8) >> 3).to_ulong() == 1);
static_assert(std::bitset<8>(0x81).test(0) && std::bitset<8>(0x81).test(7) && !std::bitset<8>(0x81).test(1));
static_assert(std::bitset<8>(0x81).set(1).to_ulong() == 0x83);
static_assert(std::bitset<8>(0x83).reset(1).to_ulong() == 0x81);
static_assert(std::bitset<8>(0x00).flip().to_ulong() == 0xFF);
static_assert(std::bitset<8>(0xFF) == std::bitset<8>("11111111"));
static_assert(std::bitset<8>(0xFF) != std::bitset<8>(0xFE));
static_assert(std::bitset<8>(0xA2).to_string() == "10100010");
static_assert(std::bitset<4>(3).to_string() == "0011");

int main()
{
    // any is not constexpr (heap allocation); check at runtime.
    if (std::any().has_value()) {
        return 10;
    }
    if (!std::any(42).has_value()) {
        return 11;
    }
    if (std::any_cast<int>(std::any(42)) != 42) {
        return 12;
    }
    {
        std::any tmp(42);
        if (std::any_cast<int>(&tmp) == nullptr) {
            return 13;
        }
    }
    if (std::any(std::string("abc")).type() != typeid(std::string)) {
        return 14;
    }

    // Runtime checks (exceptions cannot be constexpr-evaluated).
    bool threw = false;
    try {
        (void)std::optional<int>().value();
    } catch (const std::bad_optional_access&) {
        threw = true;
    }
    if (!threw) {
        return 1;
    }

    threw = false;
    try {
        (void)std::expected<int, int>(std::unexpected<int>(1)).value();
    } catch (const std::bad_expected_access<int>&) {
        threw = true;
    }
    if (!threw) {
        return 2;
    }

    threw = false;
    try {
        (void)std::get<1>(std::variant<int, std::string>(42));
    } catch (const std::bad_variant_access&) {
        threw = true;
    }
    if (!threw) {
        return 3;
    }

    threw = false;
    try {
        (void)std::any_cast<double>(std::any(42));
    } catch (const std::bad_any_cast&) {
        threw = true;
    }
    if (!threw) {
        return 4;
    }

    // Runtime mutation paths.
    std::optional<std::string> os;
    os.emplace(3, 'x');
    if (os.value() != "xxx") {
        return 5;
    }
    std::variant<int, std::string> v;
    v.emplace<1>("abc");
    if (std::get<std::string>(v) != "abc") {
        return 6;
    }
    std::any a = std::string("hello");
    a.emplace<std::string>(2, 'z');
    if (std::any_cast<std::string>(a) != "zz") {
        return 7;
    }
    std::bitset<16> bs;
    bs.set(3).set(9);
    if (bs.to_ulong() != ((1UL << 3) | (1UL << 9))) {
        return 8;
    }
    std::expected<int, std::string> e = std::unexpected<std::string>("boom");
    e                                 = 11;
    if (!e.has_value() || e.value() != 11) {
        return 9;
    }
    return 0;
}
