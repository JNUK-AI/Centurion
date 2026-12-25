/**
 * @file test_phase8_support_concepts_diag.cpp
 * @brief Phase 8 tests for Clauses 16-19 (<csetjmp>, <csignal>, <limits>, <source_location>, <typeinfo>, <concepts>,
 * <stacktrace>, <system_error>).
 * @verifies REQ-CPP23-16-01
 * @verifies REQ-CPP23-17-02
 * @verifies REQ-CPP23-18-02
 * @verifies REQ-CPP23-19-02
 */

#include <compare>
#include <concepts>
#include <csetjmp>
#include <csignal>
#include <limits>
#include <source_location>
#include <stacktrace>
#include <stdexcept>
#include <system_error>
#include <typeinfo>
#include <version>

static_assert(std::numeric_limits<double>::has_infinity);
static_assert(std::numeric_limits<double>::has_quiet_NaN);
static_assert(std::numeric_limits<double>::infinity() > std::numeric_limits<double>::max());
static_assert(std::numeric_limits<double>::quiet_NaN() != std::numeric_limits<double>::quiet_NaN());

static_assert(std::source_location().line() == 0);
static_assert(std::source_location().column() == 0);

static_assert(std::same_as<int, int>);
static_assert(std::common_with<int, double>);
static_assert(std::common_reference_with<int&, const int&>);
static_assert(std::assignable_from<int&, int>);
static_assert(std::swappable<int>);
static_assert(std::swappable_with<int&, int&>);
static_assert(std::default_initializable<int>);
static_assert(std::equality_comparable_with<int, long>);
static_assert(std::totally_ordered_with<int, double>);
static_assert(std::three_way_comparable<int, std::strong_ordering>);
static_assert(std::three_way_comparable<double, std::partial_ordering>);
static_assert(std::three_way_comparable_with<int, long, std::strong_ordering>);

static int testSetjmp()
{
    std::jmp_buf env;
    if (setjmp(env) == 0) {
        std::longjmp(env, 42);
    }
    return 42;
}

static volatile std::sig_atomic_t gSignalHit = 0;

static void handleSig(int)
{
    gSignalHit = 1;
}

static int testSignal()
{
    std::signal(SIGUSR1, handleSig);
    std::raise(SIGUSR1);
    return gSignalHit == 1 ? 0 : 1;
}

int main()
{
    if (testSetjmp() != 42) {
        return 1;
    }
    if (testSignal() != 0) {
        return 2;
    }

    const std::source_location loc = std::source_location::current();
    if (loc.line() == 0 || loc.file_name() == nullptr) {
        return 3;
    }

    const std::type_info& tiInt    = typeid(int);
    const std::type_info& tiDouble = typeid(double);
    if (tiInt == tiDouble) {
        return 4;
    }
    const std::strong_ordering tiOrd = tiInt <=> tiDouble;
    if ((tiOrd < 0) != tiInt.before(tiDouble)) {
        return 5;
    }

    const std::stacktrace st = std::stacktrace::current();
    if (st.empty()) {
        return 6;
    }
    const std::stacktrace copy(st);
    if (!(copy == st) || copy.size() != st.size()) {
        return 7;
    }
    std::stacktrace moved(static_cast<std::stacktrace&&>(const_cast<std::stacktrace&>(copy)));
    if (moved.size() != st.size() || !copy.empty()) {
        return 8;
    }
    const std::string rendered = std::to_string(st);
    if (rendered.empty()) {
        return 9;
    }
    if (!static_cast<bool>(st.at(0))) {
        return 10;
    }

    const std::error_code ec = std::make_error_code(std::errc::invalid_argument);
    if (ec != std::errc::invalid_argument || ec.message().empty()) {
        return 11;
    }

    return 0;
}
