/**
 * @file __compressed_pair.hpp
 * @brief Empty-base-optimized pair that stores two values in one object.
 * @note This header is internal to the sovereign stdlib. It depends on no other
 *       stdlib header except __config.hpp, so no include cycle can form.
 */
#pragma once

#include "__config.hpp"

// [ISO/IEC 14882:2024 §17.6.3.3] Compressed pair storage for allocator support.

namespace __detail {

/**
 * @brief Store a value pair and compress empty members into zero bytes.
 * @tparam First Type of the first stored value.
 * @tparam Second Type of the second stored value.
 */
template <typename First, typename Second>
struct compressed_pair {
    CENTURION_STDLIB_NO_UNIQUE_ADDRESS First first_; ///< First stored value.
    CENTURION_STDLIB_NO_UNIQUE_ADDRESS Second second_; ///< Second stored value.

    /**
     * @brief Default construct both stored values.
     * @note The exception specification is computed implicitly. An explicit
     *       nested noexcept-specifier is rejected by the Centurion parser [gap G5-003].
     */
    constexpr compressed_pair() = default;

    /**
     * @brief Construct both stored values from the given arguments.
     * @param first Initial value of the first member.
     * @param second Initial value of the second member.
     * @note The exception specification is computed implicitly.
     */
    constexpr compressed_pair(First first, Second second)
        : first_(first)
        , second_(second)
    {
    }

    /**
     * @brief Read the first stored value.
     * @return Reference to the first stored value.
     */
    constexpr First& first() noexcept
    {
        return first_;
    }

    /**
     * @brief Read the first stored value as a constant reference.
     * @return Constant reference to the first stored value.
     */
    constexpr const First& first() const noexcept
    {
        return first_;
    }

    /**
     * @brief Read the second stored value.
     * @return Reference to the second stored value.
     */
    constexpr Second& second() noexcept
    {
        return second_;
    }

    /**
     * @brief Read the second stored value as a constant reference.
     * @return Constant reference to the second stored value.
     */
    constexpr const Second& second() const noexcept
    {
        return second_;
    }
};

} // namespace __detail
