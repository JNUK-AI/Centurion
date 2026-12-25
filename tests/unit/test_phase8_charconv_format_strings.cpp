/**
 * @file test_phase8_charconv_format_strings.cpp
 * @brief Phase 8 tests for Clauses 22-23 (<charconv>, <format>, <cctype>, <cwctype>, <cwchar>, <cuchar>, <string>,
 * <string_view>).
 * @verifies REQ-CPP23-22-02
 * @verifies REQ-CPP23-23-02
 */

#include <cctype>
#include <charconv>
#include <cuchar>
#include <cwchar>
#include <cwctype>
#include <format>
#include <string>
#include <string_view>
#include <version>

static constexpr bool checkIntCharconv()
{
    char buf[32]                  = {};
    const std::to_chars_result tr = std::to_chars(buf, buf + sizeof(buf), -12345);
    if (!tr) {
        return false;
    }
    int parsed                      = 0;
    const std::from_chars_result fr = std::from_chars(buf, tr.ptr, parsed);
    return static_cast<bool>(fr) && parsed == -12345;
}

static_assert(checkIntCharconv());

int main()
{
    char buf[64]                      = {};
    const std::to_chars_result hexOut = std::to_chars(buf, buf + sizeof(buf), 255u, 16);
    if (!hexOut || std::string_view(buf, static_cast<size_t>(hexOut.ptr - buf)) != "ff") {
        return 1;
    }

    unsigned int hexVal                = 0;
    const std::from_chars_result hexIn = std::from_chars(buf, hexOut.ptr, hexVal, 16);
    if (!hexIn || hexVal != 255u) {
        return 2;
    }

    const std::to_chars_result fpOut = std::to_chars(buf, buf + sizeof(buf), 3.125, std::chars_format::fixed, 3);
    if (!fpOut || std::string_view(buf, static_cast<size_t>(fpOut.ptr - buf)) != "3.125") {
        return 3;
    }
    double fpVal                      = 0.0;
    const std::from_chars_result fpIn = std::from_chars(buf, fpOut.ptr, fpVal, std::chars_format::fixed);
    if (!fpIn || fpVal != 3.125) {
        return 4;
    }

    const std::string f1 = std::format("hello {} = {:#x} ({:04d})", "world", 26, 7);
    if (f1 != "hello world = 0x1a (0007)") {
        return 5;
    }
    const std::string f2 = std::format("{1} before {0}", "second", "first");
    if (f2 != "first before second") {
        return 6;
    }
    const std::string f3 = std::format("{}", true);
    if (f3 != "true") {
        return 7;
    }

    char outBuf[16] = {};
    const auto fn   = std::format_to_n(outBuf, 5, "abcdefg");
    if (fn.size != 7 || std::string_view(outBuf, 5) != "abcde") {
        return 8;
    }
    if (std::formatted_size("val={}", 123) != 7) {
        return 9;
    }

    if (!std::isdigit('7') || !std::isalpha('Z') || std::tolower('A') != 'a') {
        return 10;
    }
    if (!std::iswdigit(L'9') || std::towupper(L'k') != L'K') {
        return 11;
    }
    if (std::wcslen(L"centurion") != 9) {
        return 12;
    }

    std::mbstate_t st {};
    char16_t c16 = 0;
    if (std::mbrtoc16(&c16, "A", 1, &st) != 1 || c16 != u'A') {
        return 13;
    }

    using std::string_literals::operator""s;
    using std::string_view_literals::operator""sv;
    const std::string s       = "abc"s;
    const std::string_view sv = "abc"sv;
    if (s != sv || !sv.contains('b')) {
        return 14;
    }

    return 0;
}
