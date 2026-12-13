/**
 * @file TestHarness.hpp
 * @brief Minimal C++23 assertion macros for unit and ISO clause tests.
 */
#pragma once

#include <cstdlib>
#include <iostream>

#define COMPILER_EXPECT_TRUE(cond)                                                       \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": expected true: " \
                      << #cond << "\n";                                                  \
            return 1;                                                                    \
        }                                                                                \
    } while (false)

#define COMPILER_EXPECT_FALSE(cond) COMPILER_EXPECT_TRUE(!(cond))

#define COMPILER_EXPECT_EQ(lhs, rhs)                                                       \
    do {                                                                                   \
        auto lval = (lhs);                                                                 \
        auto rval = (rhs);                                                                 \
        if (!(lval == rval)) {                                                             \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": expected equal: "  \
                      << #lhs << " (" << lval << ") == " << #rhs << " (" << rval << ")\n"; \
            return 1;                                                                      \
        }                                                                                  \
    } while (false)
