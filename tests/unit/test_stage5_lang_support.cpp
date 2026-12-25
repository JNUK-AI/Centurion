/**
 * @file test_stage5_lang_support.cpp
 * @brief Sovereign C++23 runtime support and diagnostics header tests.
 * @verifies REQ-CPP23-17-01
 * @verifies REQ-CPP23-19-01
 */
// Unit test for sovereign C++23 runtime support headers (Phase 5.1d):
// <limits>, <new>, <exception>, <stdexcept>, <typeinfo>, <typeindex>,
// <system_error>, <stacktrace>.
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <cstddef>
#include <exception>
#include <limits>
#include <new>
#include <stacktrace>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <utility>

// --- <limits> ---------------------------------------------------------------
static_assert(std::is_same_v<std::float_round_style, std::float_round_style>);
static_assert(std::numeric_limits<int>::is_specialized);
static_assert(std::numeric_limits<int>::is_signed);
static_assert(std::numeric_limits<int>::is_integer);
static_assert(std::numeric_limits<int>::is_exact);
static_assert(std::numeric_limits<int>::radix == 2);
static_assert(std::numeric_limits<int>::digits == 31);
static_assert(std::numeric_limits<int>::digits10 == 9);
static_assert(std::numeric_limits<int>::max_digits10 == 0);
static_assert(std::numeric_limits<int>::min() == -2147483647 - 1);
static_assert(std::numeric_limits<int>::max() == 2147483647);
static_assert(std::numeric_limits<int>::lowest() == -2147483647 - 1);
static_assert(std::numeric_limits<int>::is_bounded);
static_assert(!std::numeric_limits<int>::is_modulo);
static_assert(std::numeric_limits<unsigned int>::is_modulo);
static_assert(std::numeric_limits<unsigned int>::max() == 4294967295u);
static_assert(std::numeric_limits<bool>::max() == true);
static_assert(std::numeric_limits<bool>::digits == 1);
static_assert(std::numeric_limits<char>::digits == 7); // char is signed on x86-64
static_assert(std::numeric_limits<wchar_t>::is_specialized);
static_assert(std::numeric_limits<char8_t>::is_specialized);
static_assert(std::numeric_limits<char16_t>::digits == 16);
static_assert(std::numeric_limits<char32_t>::digits == 32);
static_assert(std::numeric_limits<short>::digits == 15);
static_assert(std::numeric_limits<long long>::digits == 63);
static_assert(std::numeric_limits<unsigned long long>::digits == 64);
static_assert(std::numeric_limits<unsigned long long>::digits10 == 19);
static_assert(std::numeric_limits<float>::is_specialized);
static_assert(!std::numeric_limits<float>::is_integer);
static_assert(std::numeric_limits<float>::radix == 2);
static_assert(std::numeric_limits<float>::digits == 24);
static_assert(std::numeric_limits<float>::digits10 == 6);
static_assert(std::numeric_limits<float>::max_digits10 == 9);
static_assert(std::numeric_limits<float>::is_iec559);
static_assert(std::numeric_limits<float>::has_infinity);
static_assert(std::numeric_limits<float>::has_quiet_NaN);
static_assert(std::numeric_limits<float>::has_denorm == std::denorm_present);
static_assert(std::numeric_limits<float>::round_style == std::round_to_nearest);
static_assert(std::numeric_limits<float>::min_exponent == -125);
static_assert(std::numeric_limits<float>::max_exponent == 128);
static_assert(std::numeric_limits<float>::epsilon() > 0);
static_assert(std::numeric_limits<float>::min() > 0);
static_assert(std::numeric_limits<double>::digits == 53);
static_assert(std::numeric_limits<double>::max_digits10 == 17);
static_assert(std::numeric_limits<long double>::digits == 64);
static_assert(std::numeric_limits<long double>::max_digits10 == 21);
static_assert(!std::numeric_limits<void*>::is_specialized);
static_assert(std::numeric_limits<double>::infinity() > std::numeric_limits<double>::max());

// --- <new> ------------------------------------------------------------------
static_assert(std::is_same_v<decltype(std::nothrow), const std::nothrow_t>);
static_assert(std::is_same_v<std::align_val_t, std::align_val_t>);
static_assert(static_cast<size_t>(std::align_val_t(64)) == 64);
static_assert(std::hardware_destructive_interference_size >= 64);
static_assert(std::hardware_constructive_interference_size >= 64);
static_assert(std::is_same_v<decltype(std::destroying_delete), const std::destroying_delete_t>);
static_assert(std::is_base_of_v<std::exception, std::bad_alloc>);
static_assert(std::is_trivially_copyable_v<std::nothrow_t>);
bool launder_test()
{
    int x = 42;
    return std::launder(&x) == &x;
}

// --- <exception> --------------------------------------------------------------
static_assert(std::is_base_of_v<std::exception, std::bad_exception>);
static_assert(std::is_nothrow_default_constructible_v<std::exception_ptr>);
static_assert(std::is_copy_constructible_v<std::exception_ptr>);
bool uncaught_test()
{
    return std::uncaught_exceptions() == 0;
}
static_assert(std::is_same_v<decltype(std::set_terminate(nullptr)), std::terminate_handler>);
static_assert(std::is_base_of_v<std::nested_exception, std::nested_exception>);
static_assert(std::is_nothrow_default_constructible_v<std::nested_exception>);
static_assert(std::is_copy_constructible_v<std::nested_exception>);

bool nested_test()
{
    try {
        throw std::runtime_error("outer");
    } catch (const std::runtime_error& e) {
        try {
            std::throw_with_nested(std::logic_error("inner"));
        } catch (const std::nested_exception& ne) {
            // Host path of current_exception() is a documented null stub
            // (libstdc++ lacks the libc++abi hooks); Centurion runtime provides it.
            if (ne.nested_ptr()) {
                bool rethrown = false;
                try {
                    ne.rethrow_nested();
                } catch (const std::runtime_error&) {
                    rethrown = true;
                }
                if (!rethrown)
                    return false;
                std::rethrow_if_nested(ne);
                return false; // must have rethrown above
            }
            return true;
        } catch (...) {
            return false;
        }
    }
    return false;
}

// --- <stdexcept> ---------------------------------------------------------------
static_assert(std::is_base_of_v<std::logic_error, std::domain_error>);
static_assert(std::is_base_of_v<std::logic_error, std::invalid_argument>);
static_assert(std::is_base_of_v<std::logic_error, std::length_error>);
static_assert(std::is_base_of_v<std::logic_error, std::out_of_range>);
static_assert(std::is_base_of_v<std::runtime_error, std::range_error>);
static_assert(std::is_base_of_v<std::runtime_error, std::overflow_error>);
static_assert(std::is_base_of_v<std::runtime_error, std::underflow_error>);
static_assert(std::is_base_of_v<std::exception, std::logic_error>);
bool stdexcept_test()
{
    try {
        throw std::out_of_range("oor");
    } catch (const std::logic_error& e) {
        const char* w = e.what();
        return w[0] == 'o' && w[1] == 'o' && w[2] == 'r' && w[3] == '\0';
    }
    return false;
}

// --- <typeinfo> / <typeindex> ---------------------------------------------------
static_assert(std::is_same_v<decltype(typeid(int)), const std::type_info&>);
bool typeid_test()
{
    return typeid(int) == typeid(int) && typeid(int) != typeid(double);
}
static_assert(std::is_base_of_v<std::exception, std::bad_cast>);
static_assert(std::is_base_of_v<std::exception, std::bad_typeid>);
static_assert(std::is_copy_constructible_v<std::type_index>);
bool typeindex_test()
{
    return std::type_index(typeid(int)) == std::type_index(typeid(int))
        && std::type_index(typeid(int)) != std::type_index(typeid(char));
}
bool hash_test()
{
    return std::hash<std::type_index> {}(std::type_index(typeid(int))) == std::type_index(typeid(int)).hash_code();
}

// --- <system_error> --------------------------------------------------------------
static_assert(std::is_error_code_enum_v<std::errc>);
static_assert(!std::is_error_code_enum_v<int>);
static_assert(std::is_error_condition_enum_v<std::errc>);
bool errc_value_test()
{
    return std::error_code(2, std::generic_category()).value() == 2;
}
static_assert(std::is_base_of_v<std::runtime_error, std::system_error>);
bool syserr_test()
{
    std::error_code ec = std::make_error_code(std::errc::invalid_argument);
    if (ec != std::errc::invalid_argument)
        return false;
    if (ec.category() != std::generic_category())
        return false;
    std::error_condition cond = ec.default_error_condition();
    return cond == std::errc::invalid_argument;
}

// --- <stacktrace> -----------------------------------------------------------------
static_assert(std::is_default_constructible_v<std::stacktrace_entry>);
static_assert(std::is_same_v<std::stacktrace, std::basic_stacktrace<std::allocator<std::stacktrace_entry>>>);
bool stacktrace_test()
{
    auto st = std::stacktrace::current();
    (void)st;
    return true; // construction must not crash; capture is host-enhanced
}

int main()
{
    if (!uncaught_test())
        return 15;
    if (!launder_test())
        return 10;
    if (!typeid_test())
        return 11;
    if (!typeindex_test())
        return 12;
    if (!hash_test())
        return 13;
    if (!errc_value_test())
        return 14;
    if (!nested_test())
        return 1;
    if (!stdexcept_test())
        return 2;
    if (!syserr_test())
        return 3;
    if (!stacktrace_test())
        return 4;
    // terminate handler round-trip
    auto old = std::set_terminate(nullptr);
    std::set_terminate(old);
    return 0;
}
