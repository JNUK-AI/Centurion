/**
 * @file AST.cpp
 * @brief ASTContext node arena implementation.
 */
#include "compiler/parse/AST.hpp"

namespace compiler::parse {

size_t ASTContext::nodeCount() const
{
    return nodes_.size();
}

TypeSystem& ASTContext::types()
{
    return types_;
}

const TypeSystem& ASTContext::types() const
{
    return types_;
}

} // namespace compiler::parse
