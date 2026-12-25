/**
 * @file TypeSystemInternal.hpp
 * @brief Internal shared helpers for split TypeSystem translation units.
 */
#pragma once

#include "compiler/parse/TypeSystem.hpp"

#include <string>

namespace compiler::parse {

/// @cond INTERNAL

namespace detail {

/**
 * @brief Encode a QualType as a deterministic key token for structural interning.
 * @param qt Input QualType descriptor.
 * @return Encoded key string containing TypeId and cv flags.
 */
inline std::string qualKey(QualType qt)
{
    std::string s = std::to_string(qt.id);
    if (qt.quals.isConst) {
        s.push_back('c');
    }
    if (qt.quals.isVolatile) {
        s.push_back('v');
    }
    return s;
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
