/**
 * @file TestHarness.hpp
 * @brief Minimal C++23 assertion macros for unit and ISO clause tests.
 */
#pragma once

#include <cstdlib>
#include <iostream>

#if defined(__linux__)
#include <sys/resource.h>

namespace centurion_test {

/**
 * @brief Process-lifetime guard that disables core dump generation for test binaries.
 * @note Prevents systemd-coredump and desktop crash handlers from intercepting intentional abort tests.
 */
struct CoreDumpSuppressor {
    /**
     * @brief Use the Linux one-byte limit to suppress both files and piped core handlers.
     */
    CoreDumpSuppressor() noexcept
    {
        const struct rlimit limit { 1, 1 };
        if (::setrlimit(RLIMIT_CORE, &limit) != 0) {
            std::cerr << "Cannot suppress test core dumps.\n";
            std::exit(EXIT_FAILURE);
        }
    }
};

/** @brief Static guard instance executed before main() in every test binary that includes this header. */
inline const CoreDumpSuppressor kCoreDumpSuppressor {};

} // namespace centurion_test
#endif

#define COMPILER_EXPECT_TRUE(cond)                                                                                     \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": expected true: " << #cond << "\n";             \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (false)

#define COMPILER_EXPECT_FALSE(cond) COMPILER_EXPECT_TRUE(!(cond))

#define COMPILER_EXPECT_EQ(lhs, rhs)                                                                                   \
    do {                                                                                                               \
        auto lval = (lhs);                                                                                             \
        auto rval = (rhs);                                                                                             \
        if (!(lval == rval)) {                                                                                         \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": expected equal: " << #lhs << " (" << lval      \
                      << ") == " << #rhs << " (" << rval << ")\n";                                                     \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (false)
