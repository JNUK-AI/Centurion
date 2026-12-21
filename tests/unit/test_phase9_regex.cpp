/**
 * @file test_phase9_regex.cpp
 * @brief Phase 9 tests for Clause 32 (<regex>).
 * @verifies REQ-CPP23-32-01
 */

#include <regex>
#include <string>
#include <vector>

int main()
{
    // 1. regex_match with captures and backreferences.
    const std::regex reDate("([0-9]{4})-([0-9]{2})-([0-9]{2})");
    const std::string dateStr = "2026-12-21";
    std::smatch m;
    if (!std::regex_match(dateStr, m, reDate)) {
        return 1;
    }
    if (m.size() != 4 || m[1].str() != "2026" || m[2].str() != "12" || m[3].str() != "21") {
        return 2;
    }

    // 2. regex_match negative case.
    if (std::regex_match("2026-12-21x", reDate)) {
        return 3;
    }

    // 3. Backreference match.
    const std::regex reDup("(\\w+)\\s+\\1");
    if (!std::regex_search("the the quick", reDup)) {
        return 4;
    }
    if (std::regex_search("the quick brown", reDup)) {
        return 5;
    }

    // 4. Case-insensitive matching and alternation.
    const std::regex reIcase("(foo|bar)+", std::regex::icase);
    if (!std::regex_match("FoObAr", reIcase)) {
        return 6;
    }

    // 5. regex_replace with capture references.
    const std::string replaced = std::regex_replace(dateStr, reDate, "$3/$2/$1");
    if (replaced != "21/12/2026") {
        return 7;
    }

    // 6. regex_iterator.
    const std::regex reNum("\\d+");
    const std::string nums = "a10 b200 c3";
    std::vector<std::string> found;
    for (std::sregex_iterator it(nums.cbegin(), nums.cend(), reNum), end; it != end; ++it) {
        found.push_back((*it).str());
    }
    if (found.size() != 3 || found[0] != "10" || found[1] != "200" || found[2] != "3") {
        return 8;
    }

    // 7. regex_token_iterator splitting.
    const std::regex reComma(",");
    const std::string csv = "one,two,three";
    std::vector<std::string> parts;
    for (std::sregex_token_iterator it(csv.cbegin(), csv.cend(), reComma, -1), end; it != end; ++it) {
        parts.push_back((*it).str());
    }
    if (parts.size() != 3 || parts[0] != "one" || parts[1] != "two" || parts[2] != "three") {
        return 9;
    }

    // 8. Invalid pattern throws regex_error.
    bool threw = false;
    try {
        const std::regex bad("[unclosed");
        (void)bad;
    } catch (const std::regex_error&) {
        threw = true;
    }
    if (!threw) {
        return 10;
    }
    return 0;
}
