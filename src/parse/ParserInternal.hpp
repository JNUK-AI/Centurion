/**
 * @file ParserInternal.hpp
 * @brief Internal shared helper declarations for split Parser translation units.
 */
#pragma once

#include "compiler/lex/Token.hpp"
#include "compiler/parse/AST.hpp"

namespace compiler::parser_detail {

/**
 * @brief Check if a token kind starts a built-in C++ type specifier or cv-qualifier.
 * @param kind TokenKind to inspect.
 * @return True if token can begin a type specifier.
 * @satisfies REQ-CPP23-7-01
 */
inline bool isBuiltinTypeToken(TokenKind kind)
{
    switch (kind) {
    case TokenKind::KwInt:
    case TokenKind::KwLong:
    case TokenKind::KwShort:
    case TokenKind::KwChar:
    case TokenKind::KwChar8:
    case TokenKind::KwChar16:
    case TokenKind::KwChar32:
    case TokenKind::KwWchar:
    case TokenKind::KwSigned:
    case TokenKind::KwUnsigned:
    case TokenKind::KwBool:
    case TokenKind::KwFloat:
    case TokenKind::KwDouble:
    case TokenKind::KwVoid:
    case TokenKind::KwConst:
    case TokenKind::KwVolatile:
    case TokenKind::KwStruct:
    case TokenKind::KwClass:
    case TokenKind::KwUnion:
    case TokenKind::KwEnum:
    case TokenKind::KwTypename:
    case TokenKind::KwDecltype:
        return true;
    default:
        return false;
    }
}

/**
 * @brief Check if a token is a compound assignment operator.
 * @param kind TokenKind to inspect.
 * @param outOp Matching BinaryOp when true.
 * @return True for '=' and compound assignment tokens.
 * @satisfies REQ-CPP23-7-01
 */
inline bool tokenToAssignOp(TokenKind kind, BinaryOp& outOp)
{
    switch (kind) {
    case TokenKind::Equal:
        outOp = BinaryOp::Assign;
        return true;
    case TokenKind::PlusEqual:
        outOp = BinaryOp::CompoundAdd;
        return true;
    case TokenKind::MinusEqual:
        outOp = BinaryOp::CompoundSub;
        return true;
    case TokenKind::StarEqual:
        outOp = BinaryOp::CompoundMul;
        return true;
    case TokenKind::SlashEqual:
        outOp = BinaryOp::CompoundDiv;
        return true;
    case TokenKind::PercentEqual:
        outOp = BinaryOp::CompoundMod;
        return true;
    case TokenKind::AmpEqual:
        outOp = BinaryOp::CompoundBitAnd;
        return true;
    case TokenKind::PipeEqual:
        outOp = BinaryOp::CompoundBitOr;
        return true;
    case TokenKind::CaretEqual:
        outOp = BinaryOp::CompoundBitXor;
        return true;
    case TokenKind::ShiftLeftEqual:
        outOp = BinaryOp::CompoundShl;
        return true;
    case TokenKind::ShiftRightEqual:
        outOp = BinaryOp::CompoundShr;
        return true;
    default:
        return false;
    }
}

} // namespace compiler::parser_detail
