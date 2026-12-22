/**
 * @file __allocator_arg.hpp
 * @brief Shared std::allocator_arg_t tag type and std::allocator_arg constant.
 * @note This header is internal to the sovereign stdlib. It prevents include
 *       cycles between <utility> and <memory>.
 */
#pragma once

// [ISO/IEC 14882:2024 §20.2.7] Allocator argument tag.

namespace std {

/**
 * @brief Empty tag type selecting allocator-extended constructors.
 */
struct allocator_arg_t {
    /**
     * @brief Explicitly default-construct the allocator argument tag.
     */
    explicit allocator_arg_t() = default;
};

/// Global tag instance for allocator-extended construction.
inline constexpr allocator_arg_t allocator_arg { };

} // namespace std
