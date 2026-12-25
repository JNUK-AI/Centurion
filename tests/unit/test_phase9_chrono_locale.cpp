/**
 * @file test_phase9_chrono_locale.cpp
 * @brief Phase 9 tests for Clauses 29-30 (<ctime>, <chrono>, <clocale>, <locale>).
 * @verifies REQ-CPP23-29-01
 * @verifies REQ-CPP23-30-01
 */

#include <chrono>
#include <clocale>
#include <ctime>
#include <locale>
#include <string>
#include <version>

static_assert(std::chrono::is_clock_v<std::chrono::system_clock>);
static_assert(std::chrono::is_clock_v<std::chrono::steady_clock>);
static_assert(std::chrono::is_clock_v<std::chrono::utc_clock>);
static_assert(std::chrono::is_clock_v<std::chrono::tai_clock>);
static_assert(std::chrono::is_clock_v<std::chrono::gps_clock>);
static_assert(std::chrono::is_clock_v<std::chrono::file_clock>);

static_assert(
    std::chrono::duration_cast<std::chrono::seconds>(std::chrono::minutes(2) + std::chrono::seconds(5)).count() == 125);
static_assert(std::chrono::year(2024).is_leap());
static_assert(!std::chrono::year(2023).is_leap());
static_assert(std::chrono::year(2000).is_leap());
static_assert(!std::chrono::year(1900).is_leap());

static_assert((std::chrono::year(2024) / std::chrono::February / 29).ok());
static_assert(!(std::chrono::year(2023) / std::chrono::February / 29).ok());

int main()
{
    using std::literals::chrono_literals::operator""h;
    using std::literals::chrono_literals::operator""min;
    using std::literals::chrono_literals::operator""s;
    using std::literals::chrono_literals::operator""ms;
    using std::literals::chrono_literals::operator""d;
    using std::literals::chrono_literals::operator""y;

    const auto d = 1h + 30min + 15s + 500ms;
    if (std::chrono::duration_cast<std::chrono::milliseconds>(d).count() != 5415500) {
        return 1;
    }

    const std::chrono::hh_mm_ss<std::chrono::milliseconds> hms(d);
    if (hms.hours().count() != 1 || hms.minutes().count() != 30 || hms.seconds().count() != 15
        || hms.subseconds().count() != 500) {
        return 2;
    }

    const std::chrono::year_month_day ymd = 2026y / std::chrono::December / 21d;
    const std::chrono::sys_days sd(ymd);
    const std::chrono::year_month_day back(sd);
    if (back != ymd || !ymd.ok()) {
        return 3;
    }

    const std::chrono::weekday wd(sd);
    if (wd != std::chrono::Monday) {
        return 4;
    }

    const auto sysNow    = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(sysNow);
    if (tt <= 0) {
        return 5;
    }
    const auto utcNow = std::chrono::utc_clock::from_sys(sysNow);
    const auto taiNow = std::chrono::tai_clock::from_utc(utcNow);
    if (std::chrono::tai_clock::to_utc(taiNow) != utcNow) {
        return 6;
    }
    const auto gpsNow = std::chrono::gps_clock::from_utc(utcNow);
    if (std::chrono::gps_clock::to_utc(gpsNow) != utcNow) {
        return 7;
    }

    const std::chrono::time_zone* tz = std::chrono::locate_zone("UTC");
    const std::chrono::zoned_time<std::chrono::seconds> zt(tz, std::chrono::floor<std::chrono::seconds>(sysNow));
    if (zt.get_time_zone()->name() != "UTC") {
        return 8;
    }

    const std::chrono::year_month_day_last lastFeb24 = 2024y / std::chrono::February / std::chrono::last;
    if (static_cast<unsigned>(lastFeb24.day()) != 29u) {
        return 9;
    }

    // Clause 30: <clocale> and <locale>.
    const std::locale c = std::locale::classic();
    if (c.name() != "C") {
        return 10;
    }
    const auto& ct = std::use_facet<std::ctype<char>>(c);
    if (!ct.is(std::ctype_base::digit, '7') || ct.toupper('a') != 'A' || ct.tolower('Z') != 'z') {
        return 11;
    }
    const auto& np = std::use_facet<std::numpunct<char>>(c);
    if (np.decimal_point() != '.' || np.truename() != "true" || np.falsename() != "false") {
        return 12;
    }
    const auto& col      = std::use_facet<std::collate<char>>(c);
    const std::string sa = "alpha";
    const std::string sb = "beta";
    if (col.compare(sa.data(), sa.data() + sa.size(), sb.data(), sb.data() + sb.size()) >= 0) {
        return 13;
    }
    if (!std::isdigit('5', c) || !std::isalpha('Q', c)) {
        return 14;
    }
    const std::lconv* lc = std::localeconv();
    if (lc == nullptr) {
        return 15;
    }
    return 0;
}
