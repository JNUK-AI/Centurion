/**
 * @file ParserInit.cpp
 * @brief C++23 braced initializer, designated initializer, cast-probe, and enum constant helpers.
 */
#include "compiler/parse/Parser.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace compiler {

namespace {

    /**
     * @brief Recursively evaluate a constant integer expression inside an enum definition.
     * @param expr Parsed initializer expression node.
     * @param priorEnumerators Previously declared enumerators in the same enum.
     * @param outValue Evaluated 64-bit signed integer result.
     * @return True when expr evaluates cleanly to a constant integer.
     */
    bool evalEnumConst(
        const Expr* expr,
        const std::vector<std::pair<std::string, int64_t>>& priorEnumerators,
        int64_t& outValue)
    {
        if (expr == nullptr) {
            return false;
        }
        if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
            outValue = il->value;
            return true;
        }
        if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(expr)) {
            outValue = bl->value ? 1 : 0;
            return true;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            for (auto it = priorEnumerators.rbegin(); it != priorEnumerators.rend(); ++it) {
                if (it->first == ref->name) {
                    outValue = it->second;
                    return true;
                }
            }
            return false;
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            return evalEnumConst(cast->expr, priorEnumerators, outValue);
        }
        if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
            int64_t inner = 0;
            if (!evalEnumConst(unary->operand, priorEnumerators, inner)) {
                return false;
            }
            switch (unary->op) {
            case UnaryOp::Plus:
                outValue = inner;
                return true;
            case UnaryOp::Negate:
                outValue = static_cast<int64_t>(0ULL - static_cast<uint64_t>(inner));
                return true;
            case UnaryOp::BitNot:
                outValue = static_cast<int64_t>(~static_cast<uint64_t>(inner));
                return true;
            case UnaryOp::LogicalNot:
                outValue = (inner == 0) ? 1 : 0;
                return true;
            default:
                return false;
            }
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            int64_t lhs = 0;
            int64_t rhs = 0;
            if (!evalEnumConst(bin->lhs, priorEnumerators, lhs)
                || !evalEnumConst(bin->rhs, priorEnumerators, rhs)) {
                return false;
            }
            switch (bin->op) {
            case BinaryOp::Add:
                outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) + static_cast<uint64_t>(rhs));
                return true;
            case BinaryOp::Sub:
                outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) - static_cast<uint64_t>(rhs));
                return true;
            case BinaryOp::Mul:
                outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) * static_cast<uint64_t>(rhs));
                return true;
            case BinaryOp::Div:
                if (rhs == 0 || (lhs == std::numeric_limits<int64_t>::min() && rhs == -1)) {
                    return false;
                }
                outValue = lhs / rhs;
                return true;
            case BinaryOp::Mod:
                if (rhs == 0 || (lhs == std::numeric_limits<int64_t>::min() && rhs == -1)) {
                    return false;
                }
                outValue = lhs % rhs;
                return true;
            case BinaryOp::BitAnd:
                outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) & static_cast<uint64_t>(rhs));
                return true;
            case BinaryOp::BitOr:
                outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) | static_cast<uint64_t>(rhs));
                return true;
            case BinaryOp::BitXor:
                outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) ^ static_cast<uint64_t>(rhs));
                return true;
            case BinaryOp::Shl:
                if (rhs < 0 || rhs >= 64) {
                    return false;
                }
                outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) << static_cast<uint64_t>(rhs));
                return true;
            case BinaryOp::Shr:
                if (rhs < 0 || rhs >= 64) {
                    return false;
                }
                outValue = lhs >> rhs;
                return true;
            case BinaryOp::Eq:
                outValue = (lhs == rhs) ? 1 : 0;
                return true;
            case BinaryOp::Ne:
                outValue = (lhs != rhs) ? 1 : 0;
                return true;
            case BinaryOp::Lt:
                outValue = (lhs < rhs) ? 1 : 0;
                return true;
            case BinaryOp::Le:
                outValue = (lhs <= rhs) ? 1 : 0;
                return true;
            case BinaryOp::Gt:
                outValue = (lhs > rhs) ? 1 : 0;
                return true;
            case BinaryOp::Ge:
                outValue = (lhs >= rhs) ? 1 : 0;
                return true;
            case BinaryOp::LogicalAnd:
                outValue = (lhs != 0 && rhs != 0) ? 1 : 0;
                return true;
            case BinaryOp::LogicalOr:
                outValue = (lhs != 0 || rhs != 0) ? 1 : 0;
                return true;
            default:
                return false;
            }
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            int64_t cond = 0;
            if (!evalEnumConst(tern->condition, priorEnumerators, cond)) {
                return false;
            }
            return evalEnumConst(cond != 0 ? tern->thenExpr : tern->elseExpr, priorEnumerators, outValue);
        }
        return false;
    }

} // namespace

InitListExpr* Parser::parseBracedInitList(const SourceLocation& startLoc)
{
    auto* init = context_.create<InitListExpr>();
    init->location = startLoc;
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        // [ISO/IEC 14882:2024 §9.4.2] Parse C++20/23 designated initializers (.field = val or .field { val }).
        if (check(TokenKind::Dot) && peekToken(1).kind == TokenKind::Identifier
            && (peekToken(2).kind == TokenKind::Equal || peekToken(2).kind == TokenKind::LBrace)) {
            advance();
            std::string fieldName = advance().lexeme;
            Expr* val = nullptr;
            if (match(TokenKind::Equal)) {
                val = parseAssignment();
            } else {
                const SourceLocation innerLoc = advance().location;
                val = parseBracedInitList(innerLoc);
            }
            if (val == nullptr) {
                return nullptr;
            }
            init->designators.push_back(std::move(fieldName));
            init->elements.push_back(val);
        } else if (check(TokenKind::LBrace)) {
            const SourceLocation innerLoc = advance().location;
            Expr* inner = parseBracedInitList(innerLoc);
            if (inner == nullptr) {
                return nullptr;
            }
            init->elements.push_back(inner);
        } else {
            Expr* elem = parseAssignment();
            if (elem == nullptr) {
                return nullptr;
            }
            init->elements.push_back(elem);
        }
        if (match(TokenKind::Ellipsis)) {
            auto* pe = context_.create<PackExpansionExpr>();
            pe->location = init->elements.back()->location;
            pe->pattern = init->elements.back();
            init->elements.back() = pe;
        }
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return init;
}

bool Parser::evaluateEnumInitExpr(
    const Expr* expr,
    const std::vector<std::pair<std::string, int64_t>>& priorEnumerators,
    int64_t& outValue) const
{
    return evalEnumConst(expr, priorEnumerators, outValue);
}

bool Parser::canStartUnaryExprAfterCast(TokenKind kind)
{
    switch (kind) {
    // Reject declaration specifiers and non-expression delimiters after ')'.
    case TokenKind::KwConstexpr:
    case TokenKind::KwConsteval:
    case TokenKind::KwConstinit:
    case TokenKind::KwInline:
    case TokenKind::KwStatic:
    case TokenKind::KwVirtual:
    case TokenKind::KwExplicit:
    case TokenKind::KwFriend:
    case TokenKind::KwExtern:
    case TokenKind::KwTemplate:
    case TokenKind::KwStruct:
    case TokenKind::KwClass:
    case TokenKind::KwUnion:
    case TokenKind::KwEnum:
    case TokenKind::KwVoid:
    case TokenKind::KwAuto:
    case TokenKind::KwBool:
    case TokenKind::KwChar:
    case TokenKind::KwChar8:
    case TokenKind::KwChar16:
    case TokenKind::KwChar32:
    case TokenKind::KwWchar:
    case TokenKind::KwShort:
    case TokenKind::KwInt:
    case TokenKind::KwLong:
    case TokenKind::KwSigned:
    case TokenKind::KwUnsigned:
    case TokenKind::KwFloat:
    case TokenKind::KwDouble:
    case TokenKind::KwConst:
    case TokenKind::KwVolatile:
    case TokenKind::KwNoexcept:
    case TokenKind::KwRequires:
    case TokenKind::KwTypename:
    case TokenKind::KwDecltype:
    case TokenKind::Semicolon:
    case TokenKind::LBrace:
    case TokenKind::RBrace:
    case TokenKind::Comma:
    case TokenKind::RParen:
    case TokenKind::EndOfFile:
        return false;
    default:
        return true;
    }
}

} // namespace compiler
