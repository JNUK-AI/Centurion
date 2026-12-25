/**
 * @file ParserInit.cpp
 * @brief C++23 braced initialiser, designated initialiser, cast-probe, and enum constant helpers.
 */
#include "compiler/parse/Parser.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace compiler::parse {

/// @cond INTERNAL
namespace {

/// @cond INTERNAL
enum class EnumEvalPhase {
    Enter,
    ApplyUnary,
    AfterBinLhs,
    ApplyBinary,
    AfterTernCond,
};
/// @endcond

struct EnumEvalFrame {
    EnumEvalPhase phase { EnumEvalPhase::Enter };
    const Expr* expr { nullptr };
};

bool lookupEnumerator(
    const std::string& name, const std::vector<std::pair<std::string, int64_t>>& priorEnumerators, int64_t& outValue)
{
    using RevIter = decltype((priorEnumerators).rbegin());
    for (RevIter it = priorEnumerators.rbegin(); it != priorEnumerators.rend(); ++it) {
        if (it->first == name) {
            outValue = it->second;
            return true;
        }
    }
    return false;
}

bool evalEnumUnary(UnaryOp op, int64_t inner, int64_t& outValue)
{
    switch (op) {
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

bool evalEnumArith(BinaryOp op, int64_t lhs, int64_t rhs, int64_t& outValue)
{
    const bool divOverflow = (rhs == 0) || ((lhs == std::numeric_limits<int64_t>::min()) && (rhs == -1));
    switch (op) {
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
        if (divOverflow) {
            return false;
        }
        outValue = lhs / rhs;
        return true;
    case BinaryOp::Mod:
        if (divOverflow) {
            return false;
        }
        outValue = lhs % rhs;
        return true;
    default:
        return false;
    }
}

bool evalEnumBitwise(BinaryOp op, int64_t lhs, int64_t rhs, int64_t& outValue)
{
    const bool badShift = (rhs < 0) || (rhs >= 64);
    switch (op) {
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
        if (badShift) {
            return false;
        }
        outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) << static_cast<uint64_t>(rhs));
        return true;
    case BinaryOp::Shr:
        if (badShift) {
            return false;
        }
        outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) >> static_cast<uint64_t>(rhs));
        return true;
    default:
        return false;
    }
}

bool evalEnumLogical(BinaryOp op, int64_t lhs, int64_t rhs, int64_t& outValue)
{
    if (op == BinaryOp::LogicalAnd) {
        outValue = ((lhs != 0) && (rhs != 0)) ? 1 : 0;
        return true;
    }
    if (op == BinaryOp::LogicalOr) {
        outValue = ((lhs != 0) || (rhs != 0)) ? 1 : 0;
        return true;
    }
    return false;
}

bool evalEnumOrder(BinaryOp op, int64_t lhs, int64_t rhs, int64_t& outValue)
{
    if (op == BinaryOp::Lt) {
        outValue = (lhs < rhs) ? 1 : 0;
        return true;
    }
    if (op == BinaryOp::Le) {
        outValue = (lhs <= rhs) ? 1 : 0;
        return true;
    }
    if (op == BinaryOp::Gt) {
        outValue = (lhs > rhs) ? 1 : 0;
        return true;
    }
    if (op == BinaryOp::Ge) {
        outValue = (lhs >= rhs) ? 1 : 0;
        return true;
    }
    return evalEnumLogical(op, lhs, rhs, outValue);
}

bool evalEnumCompare(BinaryOp op, int64_t lhs, int64_t rhs, int64_t& outValue)
{
    if (op == BinaryOp::Eq) {
        outValue = (lhs == rhs) ? 1 : 0;
        return true;
    }
    if (op == BinaryOp::Ne) {
        outValue = (lhs != rhs) ? 1 : 0;
        return true;
    }
    return evalEnumOrder(op, lhs, rhs, outValue);
}

bool evalEnumBinary(BinaryOp op, int64_t lhs, int64_t rhs, int64_t& outValue)
{
    return evalEnumArith(op, lhs, rhs, outValue) || evalEnumBitwise(op, lhs, rhs, outValue)
        || evalEnumCompare(op, lhs, rhs, outValue);
}

bool pushEnumExpr(const Expr* expr, const std::vector<std::pair<std::string, int64_t>>& priorEnumerators,
    std::vector<EnumEvalFrame>& stack, std::vector<int64_t>& values)
{
    if (expr == nullptr) {
        return false;
    }
    const auto* intLit = dynamic_cast<const IntLiteralExpr*>(expr);
    if (intLit != nullptr) {
        values.push_back(intLit->value);
        return true;
    }
    const auto* boolLit = dynamic_cast<const BoolLiteralExpr*>(expr);
    if (boolLit != nullptr) {
        values.push_back(boolLit->value ? 1 : 0);
        return true;
    }
    const auto* ref = dynamic_cast<const DeclRefExpr*>(expr);
    if (ref != nullptr) {
        int64_t found = 0;
        if (!lookupEnumerator(ref->name, priorEnumerators, found)) {
            return false;
        }
        values.push_back(found);
        return true;
    }
    const auto* cast = dynamic_cast<const CastExpr*>(expr);
    if (cast != nullptr) {
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::Enter, .expr = cast->expr });
        return true;
    }
    const auto* unary = dynamic_cast<const UnaryExpr*>(expr);
    if (unary != nullptr) {
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::ApplyUnary, .expr = unary });
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::Enter, .expr = unary->operand });
        return true;
    }
    const auto* bin = dynamic_cast<const BinaryExpr*>(expr);
    if (bin != nullptr) {
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::AfterBinLhs, .expr = bin });
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::Enter, .expr = bin->lhs });
        return true;
    }
    const auto* tern = dynamic_cast<const TernaryExpr*>(expr);
    if (tern != nullptr) {
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::AfterTernCond, .expr = tern });
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::Enter, .expr = tern->condition });
        return true;
    }
    return false;
}

bool stepEnumEvalFrame(const EnumEvalFrame& frame, std::vector<EnumEvalFrame>& stack, std::vector<int64_t>& values)
{
    if (frame.phase == EnumEvalPhase::ApplyUnary) {
        const auto* unary   = static_cast<const UnaryExpr*>(frame.expr);
        const int64_t inner = values.back();
        values.pop_back();
        int64_t res = 0;
        if (!evalEnumUnary(unary->op, inner, res)) {
            return false;
        }
        values.push_back(res);
        return true;
    }
    if (frame.phase == EnumEvalPhase::AfterBinLhs) {
        const auto* bin = static_cast<const BinaryExpr*>(frame.expr);
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::ApplyBinary, .expr = bin });
        stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::Enter, .expr = bin->rhs });
        return true;
    }
    if (frame.phase == EnumEvalPhase::ApplyBinary) {
        const auto* bin   = static_cast<const BinaryExpr*>(frame.expr);
        const int64_t rhs = values.back();
        values.pop_back();
        const int64_t lhs = values.back();
        values.pop_back();
        int64_t res = 0;
        if (!evalEnumBinary(bin->op, lhs, rhs, res)) {
            return false;
        }
        values.push_back(res);
        return true;
    }
    const auto* tern   = static_cast<const TernaryExpr*>(frame.expr);
    const int64_t cond = values.back();
    values.pop_back();
    stack.push_back(
        EnumEvalFrame { .phase = EnumEvalPhase::Enter, .expr = (cond != 0) ? tern->thenExpr : tern->elseExpr });
    return true;
}

/**
 * @brief Iteratively evaluate a constant integer expression inside an enum definition.
 * @param expr Parsed initialiser expression node.
 * @param priorEnumerators Previously declared enumerators in the same enum.
 * @param outValue Evaluated 64-bit signed integer result.
 * @return True when expr evaluates cleanly to a constant integer.
 */
bool evalEnumConst(
    const Expr* expr, const std::vector<std::pair<std::string, int64_t>>& priorEnumerators, int64_t& outValue)
{
    std::vector<EnumEvalFrame> stack;
    std::vector<int64_t> values;
    stack.push_back(EnumEvalFrame { .phase = EnumEvalPhase::Enter, .expr = expr });
    while (!stack.empty()) {
        const EnumEvalFrame frame = stack.back();
        stack.pop_back();
        const bool ok = (frame.phase == EnumEvalPhase::Enter)
            ? pushEnumExpr(frame.expr, priorEnumerators, stack, values)
            : stepEnumEvalFrame(frame, stack, values);
        if (!ok) {
            return false;
        }
    }
    if (values.size() != 1u) {
        return false;
    }
    outValue = values.back();
    return true;
}

static const std::array<compiler::lex::TokenKind, 41> kNonUnaryAfterCast = { {
    compiler::lex::TokenKind::KwConstexpr,
    compiler::lex::TokenKind::KwConsteval,
    compiler::lex::TokenKind::KwConstinit,
    compiler::lex::TokenKind::KwInline,
    compiler::lex::TokenKind::KwStatic,
    compiler::lex::TokenKind::KwVirtual,
    compiler::lex::TokenKind::KwExplicit,
    compiler::lex::TokenKind::KwFriend,
    compiler::lex::TokenKind::KwExtern,
    compiler::lex::TokenKind::KwTemplate,
    compiler::lex::TokenKind::KwStruct,
    compiler::lex::TokenKind::KwClass,
    compiler::lex::TokenKind::KwUnion,
    compiler::lex::TokenKind::KwEnum,
    compiler::lex::TokenKind::KwVoid,
    compiler::lex::TokenKind::KwAuto,
    compiler::lex::TokenKind::KwBool,
    compiler::lex::TokenKind::KwChar,
    compiler::lex::TokenKind::KwChar8,
    compiler::lex::TokenKind::KwChar16,
    compiler::lex::TokenKind::KwChar32,
    compiler::lex::TokenKind::KwWchar,
    compiler::lex::TokenKind::KwShort,
    compiler::lex::TokenKind::KwInt,
    compiler::lex::TokenKind::KwLong,
    compiler::lex::TokenKind::KwSigned,
    compiler::lex::TokenKind::KwUnsigned,
    compiler::lex::TokenKind::KwFloat,
    compiler::lex::TokenKind::KwDouble,
    compiler::lex::TokenKind::KwConst,
    compiler::lex::TokenKind::KwVolatile,
    compiler::lex::TokenKind::KwNoexcept,
    compiler::lex::TokenKind::KwRequires,
    compiler::lex::TokenKind::KwTypename,
    compiler::lex::TokenKind::KwDecltype,
    compiler::lex::TokenKind::Semicolon,
    compiler::lex::TokenKind::LBrace,
    compiler::lex::TokenKind::RBrace,
    compiler::lex::TokenKind::Comma,
    compiler::lex::TokenKind::RParen,
    compiler::lex::TokenKind::EndOfFile,
} };

bool isNonUnaryAfterCastToken(compiler::lex::TokenKind kind)
{
    for (const compiler::lex::TokenKind rejected : kNonUnaryAfterCast) {
        if (kind == rejected) {
            return true;
        }
    }
    return false;
}

struct ParserInitTag { };

} // namespace
/// @endcond

/// @cond INTERNAL
template <typename Tag> struct ParserAccess;

template <> struct ParserAccess<ParserInitTag> {
    static bool isDesignatedInit(const Parser& p)
    {
        return p.check(compiler::lex::TokenKind::Dot) && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier)
            && ((p.peekToken(2).kind == compiler::lex::TokenKind::Equal)
                || (p.peekToken(2).kind == compiler::lex::TokenKind::LBrace));
    }

    static bool parseDesignatedElement(Parser& p, InitListExpr* init)
    {
        p.advance();
        std::string fieldName = p.advance().lexeme;
        Expr* val             = nullptr;
        if (p.match(compiler::lex::TokenKind::Equal)) {
            val = p.parseAssignment();
        } else {
            const compiler::diag::SourceLocation innerLoc = p.advance().location;
            val                                           = p.parseBracedInitList(innerLoc);
        }
        if (val == nullptr) {
            return false;
        }
        init->designators.push_back(std::move(fieldName));
        init->elements.push_back(val);
        return true;
    }

    static bool parseInitElement(Parser& p, InitListExpr* init)
    {
        // [ISO/IEC 14882:2024 §9.4.2] Parse C++20/23 designated initializers (.field = val or .field { val }).
        if (isDesignatedInit(p)) {
            return parseDesignatedElement(p, init);
        }
        Expr* elem = nullptr;
        if (p.check(compiler::lex::TokenKind::LBrace)) {
            const compiler::diag::SourceLocation innerLoc = p.advance().location;
            elem                                          = p.parseBracedInitList(innerLoc);
        } else {
            elem = p.parseAssignment();
        }
        if (elem == nullptr) {
            return false;
        }
        init->elements.push_back(elem);
        return true;
    }

    static void maybeWrapPackExpansion(Parser& p, InitListExpr* init)
    {
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            auto* pe              = p.context_.create<PackExpansionExpr>();
            pe->location          = init->elements.back()->location;
            pe->pattern           = init->elements.back();
            init->elements.back() = pe;
        }
    }
};
/// @endcond

InitListExpr* Parser::parseBracedInitList(const compiler::diag::SourceLocation& startLoc)
{
    auto* init     = context_.create<InitListExpr>();
    init->location = startLoc;
    while (!check(compiler::lex::TokenKind::RBrace) && !check(compiler::lex::TokenKind::EndOfFile)) {
        if (!ParserAccess<ParserInitTag>::parseInitElement(*this, init)) {
            return nullptr;
        }
        ParserAccess<ParserInitTag>::maybeWrapPackExpansion(*this, init);
        if (!match(compiler::lex::TokenKind::Comma)) {
            break;
        }
    }
    if (!expect(compiler::lex::TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return init;
}

bool Parser::evaluateEnumInitExpr(
    const Expr* expr, const std::vector<std::pair<std::string, int64_t>>& priorEnumerators, int64_t& outValue) const
{
    return evalEnumConst(expr, priorEnumerators, outValue);
}

bool Parser::canStartUnaryExprAfterCast(compiler::lex::TokenKind kind)
{
    return !isNonUnaryAfterCastToken(kind);
}

} // namespace compiler::parse
