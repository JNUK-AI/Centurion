/**
 * @file ParserExpr.cpp
 * @brief C++23 expression precedence climbing and top-level expression entry points.
 */
#include "ParserExprInternal.hpp"
#include "ParserInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <type_traits>
#include <utility>

namespace compiler::parse {

using compiler::parse::detail::isBuiltinTypeToken;
using compiler::parse::detail::tokenToAssignOp;

namespace {

struct ParserExprCoreLocalTag { };

bool lookupFoldOpToken(compiler::lex::TokenKind kind, BinaryOp& outOp)
{
    static const std::array<FoldOpEntry, 21> kFoldOps = { {
        FoldOpEntry { .tok = compiler::lex::TokenKind::Plus, .op = BinaryOp::Add },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Minus, .op = BinaryOp::Sub },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Star, .op = BinaryOp::Mul },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Slash, .op = BinaryOp::Div },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Percent, .op = BinaryOp::Mod },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Amp, .op = BinaryOp::BitAnd },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Pipe, .op = BinaryOp::BitOr },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Caret, .op = BinaryOp::BitXor },
        FoldOpEntry { .tok = compiler::lex::TokenKind::ShiftLeft, .op = BinaryOp::Shl },
        FoldOpEntry { .tok = compiler::lex::TokenKind::ShiftRight, .op = BinaryOp::Shr },
        FoldOpEntry { .tok = compiler::lex::TokenKind::EqualEqual, .op = BinaryOp::Eq },
        FoldOpEntry { .tok = compiler::lex::TokenKind::BangEqual, .op = BinaryOp::Ne },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Less, .op = BinaryOp::Lt },
        FoldOpEntry { .tok = compiler::lex::TokenKind::LessEqual, .op = BinaryOp::Le },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Greater, .op = BinaryOp::Gt },
        FoldOpEntry { .tok = compiler::lex::TokenKind::GreaterEqual, .op = BinaryOp::Ge },
        FoldOpEntry { .tok = compiler::lex::TokenKind::AmpAmp, .op = BinaryOp::LogicalAnd },
        FoldOpEntry { .tok = compiler::lex::TokenKind::PipePipe, .op = BinaryOp::LogicalOr },
        FoldOpEntry { .tok = compiler::lex::TokenKind::Comma, .op = BinaryOp::Comma },
        FoldOpEntry { .tok = compiler::lex::TokenKind::DotStar, .op = BinaryOp::DotStar },
        FoldOpEntry { .tok = compiler::lex::TokenKind::ArrowStar, .op = BinaryOp::ArrowStar },
    } };
    for (const FoldOpEntry& entry : kFoldOps) {
        if (entry.tok == kind) {
            outOp = entry.op;
            return true;
        }
    }
    return false;
}

} // namespace

Expr* Parser::parseCommaExpression()
{
    Expr* lhs = parseExpression();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (match(compiler::lex::TokenKind::Comma)) {
        const compiler::diag::SourceLocation loc = tokens_[cursor_ - 1].location;
        Expr* rhs                                = parseExpression();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* comma     = context_.create<BinaryExpr>();
        comma->location = loc;
        comma->op       = BinaryOp::Comma;
        comma->lhs      = lhs;
        comma->rhs      = rhs;
        lhs             = comma;
    }
    return lhs;
}

Expr* Parser::parseExpression()
{
    return parseAssignment();
}

Expr* Parser::parseAssignment()
{
    if (match(compiler::lex::TokenKind::KwCoYield)) {
        const compiler::diag::SourceLocation loc = current().location;
        Expr* val                                = parseAssignment();
        if (val == nullptr) {
            return nullptr;
        }
        auto* cy     = context_.create<CoYieldExpr>();
        cy->location = loc;
        cy->value    = val;
        return cy;
    }

    if (match(compiler::lex::TokenKind::KwThrow)) {
        auto* te     = context_.create<ThrowExpr>();
        te->location = current().location;
        if (check(compiler::lex::TokenKind::Semicolon) || check(compiler::lex::TokenKind::RParen)
            || check(compiler::lex::TokenKind::Colon)) {
            te->isRethrow = true;
        } else {
            te->value = parseAssignment();
            if (te->value == nullptr) {
                return nullptr;
            }
        }
        return te;
    }

    Expr* lhs = parseTernary();
    if (lhs == nullptr) {
        return nullptr;
    }

    BinaryOp assignOp = BinaryOp::Assign;
    if (tokenToAssignOp(current().kind, assignOp) && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::diag::SourceLocation loc = advance().location;
        Expr* rhs                                = parseAssignment();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* assign     = context_.create<BinaryExpr>();
        assign->location = loc;
        assign->op       = assignOp;
        assign->lhs      = lhs;
        assign->rhs      = rhs;
        return assign;
    }
    return lhs;
}

Expr* Parser::parseTernary()
{
    Expr* cond = parseLogicalOr();
    if (cond == nullptr) {
        return nullptr;
    }
    if (match(compiler::lex::TokenKind::Question)) {
        const compiler::diag::SourceLocation loc = current().location;
        Expr* thenExpr                           = parseExpression();
        if ((thenExpr == nullptr) || !expect(compiler::lex::TokenKind::Colon, ":")) {
            return nullptr;
        }
        Expr* elseExpr = parseAssignment();
        if (elseExpr == nullptr) {
            return nullptr;
        }
        auto* tern      = context_.create<TernaryExpr>();
        tern->location  = loc;
        tern->condition = cond;
        tern->thenExpr  = thenExpr;
        tern->elseExpr  = elseExpr;
        return tern;
    }
    return cond;
}

Expr* Parser::parseLogicalOr()
{
    Expr* lhs = parseLogicalAnd();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (check(compiler::lex::TokenKind::PipePipe) && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::diag::SourceLocation loc = advance().location;
        Expr* rhs                                = parseLogicalAnd();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = loc;
        expr->op       = BinaryOp::LogicalOr;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseLogicalAnd()
{
    Expr* lhs = parseBitOr();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (check(compiler::lex::TokenKind::AmpAmp) && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::diag::SourceLocation loc = advance().location;
        Expr* rhs                                = parseBitOr();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = loc;
        expr->op       = BinaryOp::LogicalAnd;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseBitOr()
{
    Expr* lhs = parseBitXor();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(compiler::lex::TokenKind::Pipe) && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        advance();
        Expr* rhs = parseBitXor();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op       = BinaryOp::BitOr;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseBitXor()
{
    Expr* lhs = parseBitAnd();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(compiler::lex::TokenKind::Caret) && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        advance();
        Expr* rhs = parseBitAnd();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op       = BinaryOp::BitXor;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseBitAnd()
{
    Expr* lhs = parseEquality();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(compiler::lex::TokenKind::Amp) && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        advance();
        Expr* rhs = parseEquality();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op       = BinaryOp::BitAnd;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseEquality()
{
    Expr* lhs = parseRelational();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(compiler::lex::TokenKind::EqualEqual) || check(compiler::lex::TokenKind::BangEqual))
        && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::lex::Token opTok = advance();
        Expr* rhs                        = parseRelational();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op       = (opTok.kind == compiler::lex::TokenKind::EqualEqual) ? BinaryOp::Eq : BinaryOp::Ne;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseRelational()
{
    Expr* lhs = parseThreeWay();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(compiler::lex::TokenKind::Less) || check(compiler::lex::TokenKind::LessEqual)
               || (!parsingTemplateArgExpr_ && check(compiler::lex::TokenKind::Greater))
               || check(compiler::lex::TokenKind::GreaterEqual))
        && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::lex::Token opTok = advance();
        Expr* rhs                        = parseThreeWay();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == compiler::lex::TokenKind::Less) {
            expr->op = BinaryOp::Lt;
        } else if (opTok.kind == compiler::lex::TokenKind::LessEqual) {
            expr->op = BinaryOp::Le;
        } else if (opTok.kind == compiler::lex::TokenKind::Greater) {
            expr->op = BinaryOp::Gt;
        } else {
            expr->op = BinaryOp::Ge;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs       = expr;
    }
    return lhs;
}

Expr* Parser::parseThreeWay()
{
    Expr* lhs = parseShift();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(compiler::lex::TokenKind::Spaceship) && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::lex::Token opTok = advance();
        Expr* rhs                        = parseShift();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op       = BinaryOp::Spaceship;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseShift()
{
    Expr* lhs = parseAdditive();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(compiler::lex::TokenKind::ShiftLeft)
               || (!parsingTemplateArgExpr_ && check(compiler::lex::TokenKind::ShiftRight)))
        && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::lex::Token opTok = advance();
        Expr* rhs                        = parseAdditive();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op       = (opTok.kind == compiler::lex::TokenKind::ShiftLeft) ? BinaryOp::Shl : BinaryOp::Shr;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseAdditive()
{
    Expr* lhs = parseMultiplicative();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(compiler::lex::TokenKind::Plus) || check(compiler::lex::TokenKind::Minus))
        && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::lex::Token opTok = advance();
        Expr* rhs                        = parseMultiplicative();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op       = (opTok.kind == compiler::lex::TokenKind::Plus) ? BinaryOp::Add : BinaryOp::Sub;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

Expr* Parser::parseMultiplicative()
{
    Expr* lhs = parsePmExpr();
    if (lhs == nullptr) {
        return nullptr;
    }

    // [ISO/IEC 14882:2024 §7.6.5] Multiplicative operators bind tighter than additive operators.
    while ((check(compiler::lex::TokenKind::Star) || check(compiler::lex::TokenKind::Slash)
               || check(compiler::lex::TokenKind::Percent))
        && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::lex::Token opTok = advance();
        Expr* rhs                        = parsePmExpr();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == compiler::lex::TokenKind::Star) {
            expr->op = BinaryOp::Mul;
        } else if (opTok.kind == compiler::lex::TokenKind::Slash) {
            expr->op = BinaryOp::Div;
        } else {
            expr->op = BinaryOp::Mod;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs       = expr;
    }
    return lhs;
}

Expr* Parser::parsePmExpr()
{
    Expr* lhs = parseUnary();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(compiler::lex::TokenKind::DotStar) || check(compiler::lex::TokenKind::ArrowStar))
        && (peekToken(1).kind != compiler::lex::TokenKind::Ellipsis)) {
        const compiler::lex::Token opTok = advance();
        Expr* rhs                        = parseUnary();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr     = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op       = (opTok.kind == compiler::lex::TokenKind::DotStar) ? BinaryOp::DotStar : BinaryOp::ArrowStar;
        expr->lhs      = lhs;
        expr->rhs      = rhs;
        lhs            = expr;
    }
    return lhs;
}

bool Parser::peekFoldOp(BinaryOp& outOp) const
{
    return tokenToAssignOp(current().kind, outOp) || lookupFoldOpToken(current().kind, outOp);
}

bool Parser::consumeFoldOp(BinaryOp& outOp)
{
    if (!peekFoldOp(outOp)) {
        return false;
    }
    advance();
    return true;
}

Expr* Parser::parseUnary()
{
    bool handled = false;
    Expr* res    = detail::tryParseUnaryPrefix(*this, handled);
    if (handled) {
        return res;
    }
    res = detail::tryParseUnaryKeywordExpr(*this, handled);
    if (handled) {
        return res;
    }
    res = detail::tryParseUnaryQueryExpr(*this, handled);
    if (handled) {
        return res;
    }
    res = detail::tryParseBuiltinUnary(*this, handled);
    if (handled) {
        return res;
    }
    res = detail::tryParseCStyleCast(*this, handled);
    if (handled) {
        return res;
    }
    return parsePostfix();
}

Expr* Parser::parsePostfix()
{
    Expr* expr = parsePrimary();
    if (expr == nullptr) {
        return nullptr;
    }
    const bool canInvokeExpr = canInvokePostfixExpr(expr);
    while (expr != nullptr) {
        if (canInvokeExpr && match(compiler::lex::TokenKind::LParen)) {
            expr = detail::parseCallPostfix(*this, expr);
        } else if (match(compiler::lex::TokenKind::LBracket)) {
            expr = detail::parseSubscriptPostfix(*this, expr);
        } else if (check(compiler::lex::TokenKind::Dot) || check(compiler::lex::TokenKind::Arrow)) {
            expr = detail::parseMemberPostfix(*this, expr);
        } else if (check(compiler::lex::TokenKind::PlusPlus) || check(compiler::lex::TokenKind::MinusMinus)) {
            const compiler::lex::Token opTok = advance();
            auto* inc                        = context_.create<IncDecExpr>();
            inc->location                    = opTok.location;
            inc->isIncrement                 = (opTok.kind == compiler::lex::TokenKind::PlusPlus);
            inc->isPrefix                    = false;
            inc->operand                     = expr;
            expr                             = inc;
        } else {
            break;
        }
    }
    return expr;
}

Expr* Parser::parsePrimary()
{
    while (check(compiler::lex::TokenKind::Identifier) && (current().lexeme == "__extension__")) {
        advance();
    }
    if (isNamedCastToken(current().kind)) {
        return detail::parseNamedCastPrimary(*this);
    }
    bool handled = false;
    Expr* res    = detail::tryParseLiteralPrimary(*this, handled);
    if (handled) {
        return res;
    }
    res = detail::tryParseTypeOrRefPrimary(*this, handled);
    if (handled) {
        return res;
    }
    if (match(compiler::lex::TokenKind::LParen)) {
        return detail::parseParenOrFoldPrimary(*this);
    }
    if (match(compiler::lex::TokenKind::LBracket)) {
        return detail::parseLambdaPrimary(*this);
    }
    if (match(compiler::lex::TokenKind::LBrace)) {
        auto* init     = context_.create<InitListExpr>();
        init->location = current().location;
        return detail::parseDesignatedInitListBody(*this, init) ? init : nullptr;
    }
    reportError(compiler::diag::DiagnosticId::ExpectedExpression, current().location, current().lexeme);
    return nullptr;
}

Expr* Parser::parseRequiresExpr()
{
    ScopedBoolFlag reqGuard(inRequiresClause_, false);
    const compiler::diag::SourceLocation loc = current().location;
    if (!expect(compiler::lex::TokenKind::KwRequires, "requires")) {
        return nullptr;
    }
    auto* req     = context_.create<RequiresExpr>();
    req->location = loc;
    if (match(compiler::lex::TokenKind::LParen) && !parseParamList(req->params, false)) {
        return nullptr;
    }
    if (!expect(compiler::lex::TokenKind::LBrace, "{")) {
        return nullptr;
    }
    while (!check(compiler::lex::TokenKind::RBrace) && !check(compiler::lex::TokenKind::EndOfFile)) {
        RequiresRequirement item;
        if (!detail::parseRequiresItem(*this, item)) {
            return nullptr;
        }
        req->requirements.push_back(std::move(item));
    }
    return expect(compiler::lex::TokenKind::RBrace, "}") ? req : nullptr;
}

} // namespace compiler::parse
