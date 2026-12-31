/**
 * @file calendar_traits.cpp
 * @brief Check [class.prop] and [meta.unary.prop] for calendar values.
 * @verifies REQ-CPP23-21.3-01-L11
 * @verifies REQ-CPP23-7-02-L20
 * @verifies REQ-CPP23-7.7-02-L02
 */
#include <chrono>
#include <type_traits>

struct Token {
    Token(const Token&) { }
};
struct Packet {
    Token token;
};
struct Clock {
    virtual ~Clock() = default;
};

static_assert(std::is_trivially_copyable_v<std::chrono::day>);
static_assert(std::is_trivially_copyable_v<std::chrono::year_month_day>);
static_assert(!__is_trivially_copyable(Packet));
static_assert(!__is_trivially_copyable(Clock));
static_assert(!__is_trivially_copyable(int&));

struct Index {
    int value;
    constexpr explicit operator unsigned() const
    {
        return value + 2;
    }
};
constexpr Index position { 4 };
static_assert(static_cast<unsigned>(position) == 6);

int main()
{
    constexpr std::chrono::milliseconds ms(1);
    constexpr std::chrono::microseconds us = ms;
    static_assert(us.count() == 1000);
    return static_cast<unsigned>(position) == 6 ? 0 : 1;
}
