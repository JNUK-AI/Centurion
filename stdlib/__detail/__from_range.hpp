/**
 * @file __from_range.hpp
 * @brief Shared C++23 std::from_range_t tag type for container and ranges headers.
 */
#pragma once

// [ISO/IEC 14882:2024 §26.5] Range construction tag.

namespace std {

/**
 * @brief Tag type selecting range-based container construction.
 */
struct from_range_t {
    explicit from_range_t() = default;
};

/// Tag instance selecting range-based container construction.
inline constexpr from_range_t from_range {};

} // namespace std
