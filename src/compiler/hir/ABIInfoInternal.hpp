/**
 * @file ABIInfoInternal.hpp
 * @brief Internal shared declarations for split ABIInfo.cpp translation units.
 */
#pragma once
/// @cond INTERNAL

#include "compiler/hir/ABIInfo.hpp"
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace compiler::hir {
namespace detail {

std::string encodeItaniumQualifiedName(std::string_view qualifiedName);

} // namespace detail
} // namespace compiler::hir

/// @endcond
