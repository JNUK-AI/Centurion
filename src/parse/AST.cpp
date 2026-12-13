/**
 * @file AST.cpp
 * @brief ASTContext node arena implementation.
 */
#include "compiler/parse/AST.hpp"

namespace compiler {

size_t ASTContext::nodeCount() const
{
    return nodes_.size();
}

} // namespace compiler
