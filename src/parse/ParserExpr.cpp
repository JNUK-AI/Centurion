/**
 * @file ParserExpr.cpp
 * @brief C++23 expression, operator precedence, fold, lambda, and requires parsing.
 */
#include "ParserInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <algorithm>
#include <limits>

namespace compiler {

using parser_detail::isBuiltinTypeToken;
using parser_detail::tokenToAssignOp;

/**
 * @brief Return true when a literal suffix belongs to the C++23 standard library.
 * @satisfies REQ-CPP23-7-03
 * @param suffix Literal suffix without leading underscore.
 * @return True if the suffix is a reserved standard-library literal suffix.
 */
static bool isStdLiteralSuffix(const std::string& suffix)
{
    return suffix == "s" || suffix == "sv" || suffix == "h" || suffix == "min"
        || suffix == "ms" || suffix == "us" || suffix == "ns" || suffix == "d"
        || suffix == "y" || suffix == "i" || suffix == "if" || suffix == "il";
}

Expr* Parser::parseCommaExpression()
{
    Expr* lhs = parseExpression();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (match(TokenKind::Comma)) {
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        Expr* rhs = parseExpression();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* comma = context_.create<BinaryExpr>();
        comma->location = loc;
        comma->op = BinaryOp::Comma;
        comma->lhs = lhs;
        comma->rhs = rhs;
        lhs = comma;
    }
    return lhs;
}

Expr* Parser::parseExpression()
{
    return parseAssignment();
}

Expr* Parser::parseAssignment()
{
    if (match(TokenKind::KwCoYield)) {
        const SourceLocation loc = current().location;
        Expr* val = parseAssignment();
        if (val == nullptr) {
            return nullptr;
        }
        auto* cy = context_.create<CoYieldExpr>();
        cy->location = loc;
        cy->value = val;
        return cy;
    }

    if (match(TokenKind::KwThrow)) {
        auto* te = context_.create<ThrowExpr>();
        te->location = current().location;
        if (check(TokenKind::Semicolon) || check(TokenKind::RParen) || check(TokenKind::Colon)) {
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
    if (tokenToAssignOp(current().kind, assignOp) && peekToken(1).kind != TokenKind::Ellipsis) {
        const SourceLocation loc = advance().location;
        Expr* rhs = parseAssignment();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* assign = context_.create<BinaryExpr>();
        assign->location = loc;
        assign->op = assignOp;
        assign->lhs = lhs;
        assign->rhs = rhs;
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
    if (match(TokenKind::Question)) {
        const SourceLocation loc = current().location;
        Expr* thenExpr = parseExpression();
        if (thenExpr == nullptr || !expect(TokenKind::Colon, ":")) {
            return nullptr;
        }
        Expr* elseExpr = parseAssignment();
        if (elseExpr == nullptr) {
            return nullptr;
        }
        auto* tern = context_.create<TernaryExpr>();
        tern->location = loc;
        tern->condition = cond;
        tern->thenExpr = thenExpr;
        tern->elseExpr = elseExpr;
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
    while (check(TokenKind::PipePipe) && peekToken(1).kind != TokenKind::Ellipsis) {
        const SourceLocation loc = advance().location;
        Expr* rhs = parseLogicalAnd();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = loc;
        expr->op = BinaryOp::LogicalOr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseLogicalAnd()
{
    Expr* lhs = parseBitOr();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (check(TokenKind::AmpAmp) && peekToken(1).kind != TokenKind::Ellipsis) {
        const SourceLocation loc = advance().location;
        Expr* rhs = parseBitOr();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = loc;
        expr->op = BinaryOp::LogicalAnd;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitOr()
{
    Expr* lhs = parseBitXor();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Pipe) && peekToken(1).kind != TokenKind::Ellipsis) {
        advance();
        Expr* rhs = parseBitXor();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitOr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitXor()
{
    Expr* lhs = parseBitAnd();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Caret) && peekToken(1).kind != TokenKind::Ellipsis) {
        advance();
        Expr* rhs = parseBitAnd();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitXor;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitAnd()
{
    Expr* lhs = parseEquality();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Amp) && peekToken(1).kind != TokenKind::Ellipsis) {
        advance();
        Expr* rhs = parseEquality();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitAnd;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseEquality()
{
    Expr* lhs = parseRelational();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(TokenKind::EqualEqual) || check(TokenKind::BangEqual)) && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseRelational();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::EqualEqual) ? BinaryOp::Eq : BinaryOp::Ne;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseRelational()
{
    Expr* lhs = parseThreeWay();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(TokenKind::Less) || check(TokenKind::LessEqual)
               || (!parsingTemplateArgExpr_ && check(TokenKind::Greater)) || check(TokenKind::GreaterEqual))
        && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseThreeWay();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Less) {
            expr->op = BinaryOp::Lt;
        } else if (opTok.kind == TokenKind::LessEqual) {
            expr->op = BinaryOp::Le;
        } else if (opTok.kind == TokenKind::Greater) {
            expr->op = BinaryOp::Gt;
        } else {
            expr->op = BinaryOp::Ge;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseThreeWay()
{
    Expr* lhs = parseShift();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Spaceship) && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseShift();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = BinaryOp::Spaceship;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseShift()
{
    Expr* lhs = parseAdditive();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(TokenKind::ShiftLeft) || (!parsingTemplateArgExpr_ && check(TokenKind::ShiftRight)))
        && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseAdditive();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::ShiftLeft) ? BinaryOp::Shl : BinaryOp::Shr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseAdditive()
{
    Expr* lhs = parseMultiplicative();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(TokenKind::Plus) || check(TokenKind::Minus)) && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseMultiplicative();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::Plus) ? BinaryOp::Add : BinaryOp::Sub;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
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
    while ((check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::Percent))
        && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parsePmExpr();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Star) {
            expr->op = BinaryOp::Mul;
        } else if (opTok.kind == TokenKind::Slash) {
            expr->op = BinaryOp::Div;
        } else {
            expr->op = BinaryOp::Mod;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parsePmExpr()
{
    Expr* lhs = parseUnary();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(TokenKind::DotStar) || check(TokenKind::ArrowStar))
        && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseUnary();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::DotStar) ? BinaryOp::DotStar : BinaryOp::ArrowStar;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

bool Parser::peekFoldOp(BinaryOp& outOp) const
{
    if (tokenToAssignOp(current().kind, outOp)) {
        return true;
    }
    switch (current().kind) {
    case TokenKind::Plus:
        outOp = BinaryOp::Add;
        return true;
    case TokenKind::Minus:
        outOp = BinaryOp::Sub;
        return true;
    case TokenKind::Star:
        outOp = BinaryOp::Mul;
        return true;
    case TokenKind::Slash:
        outOp = BinaryOp::Div;
        return true;
    case TokenKind::Percent:
        outOp = BinaryOp::Mod;
        return true;
    case TokenKind::Amp:
        outOp = BinaryOp::BitAnd;
        return true;
    case TokenKind::Pipe:
        outOp = BinaryOp::BitOr;
        return true;
    case TokenKind::Caret:
        outOp = BinaryOp::BitXor;
        return true;
    case TokenKind::ShiftLeft:
        outOp = BinaryOp::Shl;
        return true;
    case TokenKind::ShiftRight:
        outOp = BinaryOp::Shr;
        return true;
    case TokenKind::EqualEqual:
        outOp = BinaryOp::Eq;
        return true;
    case TokenKind::BangEqual:
        outOp = BinaryOp::Ne;
        return true;
    case TokenKind::Less:
        outOp = BinaryOp::Lt;
        return true;
    case TokenKind::LessEqual:
        outOp = BinaryOp::Le;
        return true;
    case TokenKind::Greater:
        outOp = BinaryOp::Gt;
        return true;
    case TokenKind::GreaterEqual:
        outOp = BinaryOp::Ge;
        return true;
    case TokenKind::AmpAmp:
        outOp = BinaryOp::LogicalAnd;
        return true;
    case TokenKind::PipePipe:
        outOp = BinaryOp::LogicalOr;
        return true;
    case TokenKind::Comma:
        outOp = BinaryOp::Comma;
        return true;
    case TokenKind::DotStar:
        outOp = BinaryOp::DotStar;
        return true;
    case TokenKind::ArrowStar:
        outOp = BinaryOp::ArrowStar;
        return true;
    default:
        return false;
    }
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
    if (check(TokenKind::Identifier) && (current().lexeme == "__real__" || current().lexeme == "__imag__")) {
        advance();
        return parseUnary();
    }
    if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
        const Token opTok = advance();
        Expr* operand = parseUnary();
        if (operand == nullptr) {
            return nullptr;
        }
        auto* inc = context_.create<IncDecExpr>();
        inc->location = opTok.location;
        inc->isIncrement = (opTok.kind == TokenKind::PlusPlus);
        inc->isPrefix = true;
        inc->operand = operand;
        return inc;
    }

    if (match(TokenKind::KwCoAwait)) {
        const SourceLocation loc = current().location;
        Expr* op = parseUnary();
        if (op == nullptr) {
            return nullptr;
        }
        auto* ca = context_.create<CoAwaitExpr>();
        ca->location = loc;
        ca->operand = op;
        return ca;
    }

    if (match(TokenKind::KwNew)
        || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::KwNew && (advance(), advance(), true))) {
        auto* ne = context_.create<NewExpr>();
        ne->location = current().location;
        if (check(TokenKind::LParen)) {
            const size_t savedPlace = cursor_;
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            advance(); // '('
            Expr* placeExpr = parseExpression();
            bool okExtra = (placeExpr != nullptr);
            while (okExtra && match(TokenKind::Comma)) {
                Expr* extraPlace = parseExpression();
                if (extraPlace == nullptr) {
                    okExtra = false;
                }
            }
            Type candType;
            const bool okPlace = okExtra && match(TokenKind::RParen) && parseType(candType);
            silentProbe_ = oldProbe;
            if (okPlace) {
                ne->placementAddr = placeExpr;
                ne->allocType = std::move(candType);
            } else {
                cursor_ = savedPlace;
                if (!parseType(ne->allocType)) {
                    return nullptr;
                }
            }
        } else if (!parseType(ne->allocType)) {
            return nullptr;
        }
        if (match(TokenKind::LBracket)) {
            ne->isArray = true;
            ne->arrayCount = parseExpression();
            if (ne->arrayCount == nullptr || !expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
            if (match(TokenKind::LParen)) {
                if (!expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
                ne->hasValueInit = true;
            } else if (match(TokenKind::LBrace)) {
                ne->hasValueInit = true;
                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = arg->location;
                        pack->pattern = arg;
                        arg = pack;
                    }
                    ne->args.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (!expect(TokenKind::RBrace, "}")) {
                    return nullptr;
                }
            }
        } else if (match(TokenKind::LParen)) {
            // Leave LParen flow untouched; wrap array canonicalType below.
            if (!check(TokenKind::RParen)) {
                while (true) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = arg->location;
                        pack->pattern = arg;
                        arg = pack;
                    }
                    ne->args.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            } else {
                ne->hasValueInit = true;
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
        } else if (match(TokenKind::LBrace)) {
            // [ISO/IEC 14882:2024 §7.6.2.8] Support scalar and class brace-init in new-expressions.
            ne->hasValueInit = true;
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                Expr* arg = parseExpression();
                if (arg == nullptr) {
                    return nullptr;
                }
                if (match(TokenKind::Ellipsis)) {
                    auto* pack = context_.create<PackExpansionExpr>();
                    pack->location = arg->location;
                    pack->pattern = arg;
                    arg = pack;
                }
                ne->args.push_back(arg);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
        }
        return ne;
    }

    if (match(TokenKind::KwDelete)
        || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::KwDelete && (advance(), advance(), true))) {
        auto* de = context_.create<DeleteExpr>();
        de->location = current().location;
        if (match(TokenKind::LBracket)) {
            if (!expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
            de->isArray = true;
        }
        de->operand = parseUnary();
        if (de->operand == nullptr) {
            return nullptr;
        }
        return de;
    }

    if (check(TokenKind::Plus) || check(TokenKind::Minus) || check(TokenKind::Tilde)
        || check(TokenKind::Bang) || check(TokenKind::Amp) || check(TokenKind::Star)) {
        const Token opTok = advance();
        Expr* operand = parseUnary();
        if (operand == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<UnaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Plus) {
            expr->op = UnaryOp::Plus;
        } else if (opTok.kind == TokenKind::Minus) {
            expr->op = UnaryOp::Negate;
        } else if (opTok.kind == TokenKind::Tilde) {
            expr->op = UnaryOp::BitNot;
        } else if (opTok.kind == TokenKind::Bang) {
            expr->op = UnaryOp::LogicalNot;
        } else if (opTok.kind == TokenKind::Amp) {
            expr->op = UnaryOp::AddressOf;
        } else {
            expr->op = UnaryOp::Deref;
        }
        expr->operand = operand;
        return expr;
    }

    if (match(TokenKind::KwTypeid)) {
        const SourceLocation loc = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* tid = context_.create<TypeidExpr>();
        tid->location = loc;
        const size_t saved = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type queryType;
        if (parseTypeId(queryType) && match(TokenKind::RParen)) {
            silentProbe_ = oldProbe;
            tid->isType = true;
            tid->queryType = queryType;
            return tid;
        }
        silentProbe_ = oldProbe;
        cursor_ = saved;
        tid->isType = false;
        tid->queryExpr = parseCommaExpression();
        if (tid->queryExpr == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return tid;
    }

    if (check(TokenKind::KwRequires)) {
        return parseRequiresExpr();
    }

    if (match(TokenKind::KwSizeof)) {
        const SourceLocation loc = current().location;
        if (match(TokenKind::Ellipsis)) {
            // [ISO/IEC 14882:2024 §7.6.2.5] Parse sizeof...(Pack) pack-size query.
            if (!expect(TokenKind::LParen, "(")) {
                return nullptr;
            }
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "parameter pack name");
                return nullptr;
            }
            const std::string packName = advance().lexeme;
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            auto* sz = context_.create<SizeofExpr>();
            sz->location = loc;
            sz->isType = false;
            sz->isPackSize = true;
            sz->packName = packName;
            return sz;
        }
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* sz = context_.create<SizeofExpr>();
        sz->location = loc;
        const size_t saved = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type queryType;
        if ((isBuiltinTypeToken(current().kind)
                || check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)
                || (check(TokenKind::Identifier)
                    && (isKnownTypeName(current().lexeme)
                        || peekToken(1).kind == TokenKind::ColonColon)))
            && parseTypeId(queryType)) {
            if (check(TokenKind::LBrace)) {
                silentProbe_ = oldProbe;
                // [ISO/IEC 14882:2024 §7.6.2.5/2] Types cannot be defined in sizeof operands.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, loc, "type cannot be defined in sizeof or alignof");
                int depth = 0;
                do {
                    const TokenKind tk = advance().kind;
                    if (tk == TokenKind::LBrace) {
                        ++depth;
                    } else if (tk == TokenKind::RBrace) {
                        --depth;
                    }
                } while (depth > 0 && !check(TokenKind::EndOfFile));
                if (!expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
                sz->isType = true;
                sz->queryType = queryType;
                return sz;
            }
            if (match(TokenKind::RParen)) {
                silentProbe_ = oldProbe;
                sz->isType = true;
                sz->queryType = queryType;
                return sz;
            }
        }
        silentProbe_ = oldProbe;
        cursor_ = saved;
        sz->isType = false;
        sz->queryExpr = parseCommaExpression();
        if (sz->queryExpr == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return sz;
    }

    if (match(TokenKind::KwNoexcept)) {
        // [ISO/IEC 14882:2024 §7.6.2.7] Unevaluated noexcept(expr) unary operator.
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* nx = context_.create<NoexceptExpr>();
        nx->location = loc;
        nx->operand = parseExpression();
        if (nx->operand == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return nx;
    }

    if (match(TokenKind::KwAlignof)) {
        const SourceLocation loc = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* al = context_.create<AlignofExpr>();
        al->location = loc;
        if (!parseTypeId(al->queryType)) {
            return nullptr;
        }
        if (check(TokenKind::LBrace)) {
            // [ISO/IEC 14882:2024 §7.6.2.5/2] Types cannot be defined in alignof operands.
            diagnostics_.emitError(DiagnosticId::TypeMismatch, loc, "type cannot be defined in sizeof or alignof");
            int depth = 0;
            do {
                const TokenKind tk = advance().kind;
                if (tk == TokenKind::LBrace) {
                    ++depth;
                } else if (tk == TokenKind::RBrace) {
                    --depth;
                }
            } while (depth > 0 && !check(TokenKind::EndOfFile));
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return al;
    }

    if (check(TokenKind::Identifier)) {
        const std::string_view tname = current().lexeme;
        TypeTraitKind traitKind = TypeTraitKind::IsTrivial;
        bool isTrait = true;
        bool isBinary = false;
        bool isVariadic = false;
        if (tname == "__is_trivial") {
            traitKind = TypeTraitKind::IsTrivial;
        } else if (tname == "__is_trivially_copyable") {
            traitKind = TypeTraitKind::IsTriviallyCopyable;
        } else if (tname == "__is_pod") {
            traitKind = TypeTraitKind::IsPod;
        } else if (tname == "__is_standard_layout") {
            traitKind = TypeTraitKind::IsStandardLayout;
        } else if (tname == "__is_class") {
            traitKind = TypeTraitKind::IsClass;
        } else if (tname == "__is_union") {
            traitKind = TypeTraitKind::IsUnion;
        } else if (tname == "__is_enum") {
            traitKind = TypeTraitKind::IsEnum;
        } else if (tname == "__is_scoped_enum") {
            traitKind = TypeTraitKind::IsScopedEnum;
        } else if (tname == "__is_empty") {
            traitKind = TypeTraitKind::IsEmpty;
        } else if (tname == "__is_polymorphic") {
            traitKind = TypeTraitKind::IsPolymorphic;
        } else if (tname == "__is_abstract") {
            traitKind = TypeTraitKind::IsAbstract;
        } else if (tname == "__is_final") {
            traitKind = TypeTraitKind::IsFinal;
        } else if (tname == "__is_aggregate") {
            traitKind = TypeTraitKind::IsAggregate;
        } else if (tname == "__has_virtual_destructor") {
            traitKind = TypeTraitKind::HasVirtualDestructor;
        } else if (tname == "__is_base_of") {
            traitKind = TypeTraitKind::IsBaseOf;
            isBinary = true;
        } else if (tname == "__is_trivially_constructible") {
            traitKind = TypeTraitKind::IsTriviallyConstructible;
            isVariadic = true;
        } else if (tname == "__is_trivially_assignable") {
            traitKind = TypeTraitKind::IsTriviallyAssignable;
            isBinary = true;
        } else if (tname == "__is_trivially_destructible") {
            traitKind = TypeTraitKind::IsTriviallyDestructible;
        } else if (tname == "__has_unique_object_representations") {
            traitKind = TypeTraitKind::HasUniqueObjectRepresentations;
        } else if (tname == "__is_layout_compatible") {
            traitKind = TypeTraitKind::IsLayoutCompatible;
            isBinary = true;
        } else if (tname == "__is_pointer_interconvertible_base_of") {
            traitKind = TypeTraitKind::IsPointerInterconvertibleBaseOf;
            isBinary = true;
        } else if (tname == "__builtin_is_implicit_lifetime") {
            traitKind = TypeTraitKind::IsImplicitLifetime;
        } else if (tname == "__reference_constructs_from_temporary") {
            traitKind = TypeTraitKind::ReferenceConstructsFromTemporary;
            isBinary = true;
        } else if (tname == "__reference_converts_from_temporary") {
            traitKind = TypeTraitKind::ReferenceConvertsFromTemporary;
            isBinary = true;
        } else if (tname == "__reference_binds_to_temporary") {
            traitKind = TypeTraitKind::ReferenceBindsToTemporary;
            isBinary = true;
        } else if (tname == "__is_function") {
            traitKind = TypeTraitKind::IsFunction;
        } else if (tname == "__is_same" || tname == "__is_same_as") {
            traitKind = TypeTraitKind::IsSame;
            isBinary = true;
        } else if (tname == "__is_convertible" || tname == "__is_convertible_to") {
            traitKind = TypeTraitKind::IsConvertible;
            isBinary = true;
        } else if (tname == "__is_nothrow_convertible") {
            traitKind = TypeTraitKind::IsNothrowConvertible;
            isBinary = true;
        } else if (tname == "__is_constructible") {
            traitKind = TypeTraitKind::IsConstructible;
            isVariadic = true;
        } else if (tname == "__is_nothrow_constructible") {
            traitKind = TypeTraitKind::IsNothrowConstructible;
            isVariadic = true;
        } else if (tname == "__is_assignable") {
            traitKind = TypeTraitKind::IsAssignable;
            isBinary = true;
        } else if (tname == "__is_nothrow_assignable") {
            traitKind = TypeTraitKind::IsNothrowAssignable;
            isBinary = true;
        } else if (tname == "__is_destructible") {
            traitKind = TypeTraitKind::IsDestructible;
        } else if (tname == "__is_nothrow_destructible") {
            traitKind = TypeTraitKind::IsNothrowDestructible;
        } else {
            isTrait = false;
        }
        if (isTrait) {
            const SourceLocation loc = advance().location;
            if (!expect(TokenKind::LParen, "(")) {
                return nullptr;
            }
            auto* tt = context_.create<TypeTraitExpr>();
            tt->location = loc;
            tt->kind = traitKind;
            tt->hasRhsType = isBinary;
            if (!parseTypeId(tt->lhsType)) {
                return nullptr;
            }
            if (isBinary && (!expect(TokenKind::Comma, ",") || !parseTypeId(tt->rhsType))) {
                return nullptr;
            }
            if (isVariadic) {
                while (match(TokenKind::Comma)) {
                    Type extraArg;
                    if (!parseTypeId(extraArg)) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        extraArg.isPackExpansion = true;
                    }
                    tt->extraArgs.push_back(std::move(extraArg));
                }
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            return tt;
        }
    }

    if (check(TokenKind::Identifier) && current().lexeme == "__builtin_bit_cast") {
        // [ISO/IEC 14882:2024 §22.15.3] Parse __builtin_bit_cast(ToType, fromExpr).
        const SourceLocation loc = advance().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* cast = context_.create<CastExpr>();
        cast->location = loc;
        cast->kind = CastKind::BitCast;
        if (!parseTypeId(cast->targetType) || !expect(TokenKind::Comma, ",")) {
            return nullptr;
        }
        cast->expr = parseExpression();
        if (cast->expr == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return cast;
    }

    if (check(TokenKind::Identifier) && current().lexeme == "__builtin_offsetof") {
        const SourceLocation loc = advance().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* off = context_.create<OffsetofExpr>();
        off->location = loc;
        if (!parseTypeId(off->targetType) || !expect(TokenKind::Comma, ",")) {
            return nullptr;
        }
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "member name");
            return nullptr;
        }
        off->memberPath.push_back(advance().lexeme);
        while (match(TokenKind::Dot)) {
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "member name");
                return nullptr;
            }
            off->memberPath.push_back(advance().lexeme);
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return off;
    }

    if (check(TokenKind::Identifier)
        && (current().lexeme == "__builtin_va_start" || current().lexeme == "__builtin_va_end"
            || current().lexeme == "__builtin_va_copy" || current().lexeme == "__builtin_va_arg")) {
        const SourceLocation loc = advance().location;
        const std::string& bname = tokens_[cursor_ - 1].lexeme;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* va = context_.create<BuiltinVaExpr>();
        va->location = loc;
        if (bname == "__builtin_va_start") {
            va->kind = VaBuiltinKind::Start;
        } else if (bname == "__builtin_va_end") {
            va->kind = VaBuiltinKind::End;
        } else if (bname == "__builtin_va_copy") {
            va->kind = VaBuiltinKind::Copy;
        } else {
            va->kind = VaBuiltinKind::Arg;
        }
        va->listExpr = parseAssignment();
        if (va->listExpr == nullptr) {
            return nullptr;
        }
        if (va->kind == VaBuiltinKind::Start || va->kind == VaBuiltinKind::Copy) {
            if (!expect(TokenKind::Comma, ",")) {
                return nullptr;
            }
            va->secondExpr = parseAssignment();
            if (va->secondExpr == nullptr) {
                return nullptr;
            }
        } else if (va->kind == VaBuiltinKind::Arg) {
            if (!expect(TokenKind::Comma, ",") || !parseTypeId(va->targetType)) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return va;
    }

    // C-style cast (Type)unary_expr when parenthesized content is a type followed by ')'.
    if (check(TokenKind::LParen)) {
        const size_t saved = cursor_;
        advance(); // '('
        const bool maybeType = isBuiltinTypeToken(current().kind)
            || (check(TokenKind::Identifier)
                && (isKnownTypeName(current().lexeme)
                    || peekToken(1).kind == TokenKind::ColonColon));
        if (maybeType) {
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            Type targetType;
            const bool matchedCast = parseTypeId(targetType)
                && match(TokenKind::RParen)
                && canStartUnaryExprAfterCast(current().kind);
            silentProbe_ = oldProbe;
            if (matchedCast) {
                Expr* inner = parseUnary();
                if (inner != nullptr) {
                    auto* castExpr = context_.create<CastExpr>();
                    castExpr->location = tokens_[saved].location;
                    castExpr->kind = CastKind::CStyle;
                    castExpr->targetType = targetType;
                    castExpr->expr = inner;
                    return castExpr;
                }
            }
        }
        cursor_ = saved;
    }

    return parsePostfix();
}

Expr* Parser::parsePostfix()
{
    Expr* expr = parsePrimary();
    if (expr == nullptr) {
        return nullptr;
    }

    const bool canInvokeExpr = dynamic_cast<const IntLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const FloatLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const BoolLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const NullLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const StringLiteralExpr*>(expr) == nullptr;

    while (true) {
        if (canInvokeExpr && match(TokenKind::LParen)) {
            auto* call = context_.create<CallExpr>();
            call->location = expr->location;
            call->calleeExpr = expr;
            if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
                call->callee = ref->name;
            } else if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
                call->callee = qref->name;
                call->templateArgs = qref->templateArgs;
                call->hasTemplateArgs = qref->hasTemplateArgs;
            } else if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
                call->callee = mem->memberName;
            }
            if (!check(TokenKind::RParen)) {
                while (true) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = arg->location;
                        pack->pattern = arg;
                        arg = pack;
                    }
                    call->args.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            expr = call;
            continue;
        }

        if (match(TokenKind::LBracket)) {
            const SourceLocation loc = tokens_[cursor_ - 1].location;
            auto* sub = context_.create<SubscriptExpr>();
            sub->location = loc;
            sub->base = expr;
            if (!check(TokenKind::RBracket)) {
                while (true) {
                    Expr* idx = parseExpression();
                    if (idx == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = idx->location;
                        pack->pattern = idx;
                        idx = pack;
                    }
                    sub->indices.push_back(idx);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
            sub->index = sub->indices.empty() ? nullptr : sub->indices[0];
            expr = sub;
            continue;
        }

        if (check(TokenKind::Dot) || check(TokenKind::Arrow)) {
            const Token opTok = advance();
            auto* mem = context_.create<MemberExpr>();
            mem->location = opTok.location;
            mem->base = expr;
            mem->isArrow = (opTok.kind == TokenKind::Arrow);

            const bool sawDotTemplate = match(TokenKind::KwTemplate);
            if (match(TokenKind::Tilde)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "destructor identifier");
                    return nullptr;
                }
                mem->memberName = "~" + advance().lexeme;
            } else if (check(TokenKind::Identifier) && current().lexeme == "operator") {
                if (!parseOperatorName(mem->memberName)) {
                    return nullptr;
                }
                // [ISO/IEC 14882:2024 §13.3] Parse explicit template arguments on member operator calls.
                if (check(TokenKind::Less)) {
                    const size_t saved = cursor_;
                    const bool savedPendingGreater = pendingRightAngle_;
                    const bool oldProbe = silentProbe_;
                    if (!sawDotTemplate) {
                        silentProbe_ = true;
                    }
                    std::vector<Type> opArgs;
                    bool ok = true;
                    advance(); // '<'
                    if (!matchTemplateGreater()) {
                        while (ok) {
                            Type arg;
                            if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse) || check(TokenKind::IntLiteral)) {
                                const Token tok = advance();
                                arg.base = BaseTypeKind::TemplateParam;
                                arg.structName = (tok.kind == TokenKind::KwTrue)
                                    ? "true"
                                    : (tok.kind == TokenKind::KwFalse ? "false" : std::to_string(tok.intValue));
                            } else if (!parseTypeId(arg)) {
                                ok = false;
                                break;
                            }
                            if (match(TokenKind::Ellipsis)) {
                                arg.isPackExpansion = true;
                            }
                            opArgs.push_back(std::move(arg));
                            if (!match(TokenKind::Comma)) {
                                break;
                            }
                        }
                        if (ok && !matchTemplateGreater()) {
                            ok = false;
                        }
                    }
                    if (!sawDotTemplate) {
                        silentProbe_ = oldProbe;
                        if (!ok || !check(TokenKind::LParen)) {
                            cursor_ = saved;
                            pendingRightAngle_ = savedPendingGreater;
                            ok = false;
                        }
                    } else if (!ok) {
                        reportError(DiagnosticId::ExpectedToken, current().location, ">");
                        return nullptr;
                    }
                    if (ok) {
                        mem->templateArgs = std::move(opArgs);
                        mem->hasTemplateArgs = true;
                    }
                }
            } else if (check(TokenKind::Identifier) || check(TokenKind::ColonColon)) {
                std::vector<std::string> scopes;
                std::vector<std::vector<Type>> scopeArgs;
                std::string mName;
                std::vector<Type> mArgs;
                if (!parseQualifiedName(scopes, scopeArgs, mName, mArgs)) {
                    return nullptr;
                }
                std::string fullMember;
                for (const std::string& sc : scopes) {
                    fullMember.append(sc);
                    fullMember.append("::");
                }
                fullMember.append(mName);
                mem->memberName = std::move(fullMember);
                if (!mArgs.empty()) {
                    mem->templateArgs = std::move(mArgs);
                    mem->hasTemplateArgs = true;
                }
            } else {
                reportError(DiagnosticId::ExpectedToken, current().location, "member name");
                return nullptr;
            }
            expr = mem;
            continue;
        }

        if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
            const Token opTok = advance();
            auto* inc = context_.create<IncDecExpr>();
            inc->location = opTok.location;
            inc->isIncrement = (opTok.kind == TokenKind::PlusPlus);
            inc->isPrefix = false;
            inc->operand = expr;
            expr = inc;
            continue;
        }

        break;
    }
    return expr;
}

Expr* Parser::parsePrimary()
{
    while (check(TokenKind::Identifier) && current().lexeme == "__extension__") {
        advance();
    }
    // [ISO/IEC 14882:2024 §7.6.1.1] Named casts are postfix-expressions supporting trailing [i], ., ->, ().
    if (check(TokenKind::KwStaticCast) || check(TokenKind::KwReinterpretCast)
        || check(TokenKind::KwConstCast) || check(TokenKind::KwDynamicCast)) {
        const Token castTok = advance();
        if (!expect(TokenKind::Less, "<")) {
            return nullptr;
        }
        Type targetType;
        if (!parseTypeId(targetType)) {
            return nullptr;
        }
        if (!expect(TokenKind::Greater, ">") || !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        Expr* inner = parseCommaExpression();
        if (inner == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (castTok.kind == TokenKind::KwDynamicCast) {
            auto* dcast = context_.create<DynamicCastExpr>();
            dcast->location = castTok.location;
            dcast->targetType = targetType;
            dcast->expr = inner;
            return dcast;
        }
        auto* castExpr = context_.create<CastExpr>();
        castExpr->location = castTok.location;
        castExpr->kind = (castTok.kind == TokenKind::KwStaticCast)
            ? CastKind::Static
            : (castTok.kind == TokenKind::KwReinterpretCast ? CastKind::Reinterpret : CastKind::Const);
        castExpr->targetType = targetType;
        castExpr->expr = inner;
        return castExpr;
    }
    if (check(TokenKind::IntLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<IntLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.intValue;
        lit->isUnsigned = tok.isUnsigned;
        lit->isLongLong = tok.isLongLong;
        const uint64_t uval = static_cast<uint64_t>(tok.intValue);
        lit->is64Bit = tok.isLong || (!tok.isUnsigned && (tok.intValue > std::numeric_limits<int32_t>::max() || tok.intValue < std::numeric_limits<int32_t>::min()))
            || (tok.isUnsigned && uval > std::numeric_limits<uint32_t>::max());
        if (!tok.udlSuffix.empty()) {
            // [ISO/IEC 14882:2024 §5.13.8] Rewrite integer user-defined literal to operator""suffix call.
            if (tok.udlSuffix.front() != '_' && !isStdLiteralSuffix(tok.udlSuffix)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, tok.location, "reserved literal suffix " + tok.udlSuffix);
            }
            lit->isUnsigned = true;
            lit->isLongLong = true;
            lit->is64Bit = true;
            auto* call = context_.create<CallExpr>();
            call->location = tok.location;
            call->callee = "operator\"\"" + tok.udlSuffix;
            call->args.push_back(lit);
            return call;
        }
        return lit;
    }

    if (check(TokenKind::FloatLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<FloatLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.floatValue;
        lit->isFloat32 = tok.isFloat32;
        if (!tok.udlSuffix.empty()) {
            // [ISO/IEC 14882:2024 §5.13.8] Rewrite floating-point UDL to operator""suffix call.
            if (tok.udlSuffix.front() != '_' && !isStdLiteralSuffix(tok.udlSuffix)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, tok.location, "reserved literal suffix " + tok.udlSuffix);
            }
            lit->isFloat32 = false;
            lit->richType.base = BaseTypeKind::LongDouble;
            auto* call = context_.create<CallExpr>();
            call->location = tok.location;
            call->callee = "operator\"\"" + tok.udlSuffix;
            call->args.push_back(lit);
            return call;
        }
        return lit;
    }

    if (check(TokenKind::CharLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<IntLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.intValue;
        lit->is64Bit = false;
        // [ISO/IEC 14882:2024 §5.13.3] Map literal encoding prefix to its C++23 character type.
        switch (tok.encoding) {
        case LiteralEncoding::Utf8:
            lit->isUnsigned = true;
            lit->richType.base = BaseTypeKind::Char8;
            break;
        case LiteralEncoding::Utf16:
            lit->isUnsigned = true;
            lit->richType.base = BaseTypeKind::Char16;
            break;
        case LiteralEncoding::Utf32:
            lit->isUnsigned = true;
            lit->richType.base = BaseTypeKind::Char32;
            break;
        case LiteralEncoding::Wide:
            lit->isUnsigned = false;
            lit->richType.base = BaseTypeKind::Wchar;
            break;
        case LiteralEncoding::Ordinary:
            lit->isUnsigned = false;
            lit->richType.base = BaseTypeKind::Int8;
            break;
        }
        if (!tok.udlSuffix.empty()) {
            auto* call = context_.create<CallExpr>();
            call->location = tok.location;
            call->callee = "operator\"\"" + tok.udlSuffix;
            call->args.push_back(lit);
            return call;
        }
        return lit;
    }

    if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse)) {
        const Token tok = advance();
        auto* lit = context_.create<BoolLiteralExpr>();
        lit->location = tok.location;
        lit->value = (tok.kind == TokenKind::KwTrue);
        return lit;
    }

    if (check(TokenKind::KwNullptr)) {
        const Token tok = advance();
        auto* lit = context_.create<NullLiteralExpr>();
        lit->location = tok.location;
        lit->richType.base = BaseTypeKind::NullPtr;
        return lit;
    }

    if (check(TokenKind::StringLiteral)) {
        const Token first = advance();
        std::string udlSuffix = first.udlSuffix;
        std::string combined = first.lexeme;
        LiteralEncoding litEnc = first.encoding;
        while (check(TokenKind::StringLiteral)) {
            const Token nextStr = advance();
            if (!nextStr.udlSuffix.empty()) {
                if (udlSuffix.empty()) {
                    udlSuffix = nextStr.udlSuffix;
                } else if (udlSuffix != nextStr.udlSuffix) {
                    reportError(DiagnosticId::ExpectedToken, nextStr.location, "matching UDL suffix");
                    return nullptr;
                }
            }
            if (litEnc == LiteralEncoding::Ordinary && nextStr.encoding != LiteralEncoding::Ordinary) {
                litEnc = nextStr.encoding;
            }
            combined.append(nextStr.lexeme);
        }
        auto* lit = context_.create<StringLiteralExpr>();
        lit->location = first.location;
        lit->value = std::move(combined);
        lit->encodingKind = static_cast<uint8_t>(litEnc);
        if (!udlSuffix.empty()) {
            // [ISO/IEC 14882:2024 §5.13.8] Rewrite string UDL to operator""suffix(ptr, len) call.
            auto* lenLit = context_.create<IntLiteralExpr>();
            lenLit->location = first.location;
            lenLit->value = static_cast<int64_t>(lit->value.size());
            lenLit->isUnsigned = true;
            lenLit->is64Bit = true;
            auto* call = context_.create<CallExpr>();
            call->location = first.location;
            call->callee = "operator\"\"" + udlSuffix;
            call->args.push_back(lit);
            call->args.push_back(lenLit);
            return call;
        }
        return lit;
    }

    if (check(TokenKind::KwThis)) {
        const Token tok = advance();
        auto* t = context_.create<ThisExpr>();
        t->location = tok.location;
        return t;
    }

    if (match(TokenKind::KwAuto)) {
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        const bool isBraced = match(TokenKind::LBrace);
        if (!isBraced && !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        if (check(closeKind)) {
            reportError(DiagnosticId::ExpectedExpression, current().location, "auto decay-copy operand");
            return nullptr;
        }
        Expr* operand = parseExpression();
        if (operand == nullptr || !expect(closeKind, closeDetail)) {
            return nullptr;
        }
        auto* ad = context_.create<AutoDecayExpr>();
        ad->location = loc;
        ad->operand = operand;
        ad->isBraced = isBraced;
        return ad;
    }

    if (check(TokenKind::KwDecltype)) {
        // [ISO/IEC 14882:2024 §9.2.9.5] Support decltype(expr)::member and decltype(expr)(...) in expressions.
        const SourceLocation loc = current().location;
        Type dt;
        if (!parseType(dt)) {
            return nullptr;
        }
        if (match(TokenKind::ColonColon)) {
            auto* qref = context_.create<QualifiedRefExpr>();
            qref->location = loc;
            qref->scopeDecltypeExpr = dt.decltypeExpr;
            if (check(TokenKind::Identifier) && current().lexeme == "operator") {
                if (!parseOperatorName(qref->name)) {
                    return nullptr;
                }
            } else if (check(TokenKind::Identifier)) {
                qref->name = advance().lexeme;
            } else {
                reportError(DiagnosticId::ExpectedToken, current().location, "qualified identifier");
                return nullptr;
            }
            if (check(TokenKind::Less)) {
                const size_t savedArgs = cursor_;
                const bool oldProbe = silentProbe_;
                silentProbe_ = true;
                advance();
                std::vector<Type> parsedArgs;
                bool okArgs = true;
                while (!check(TokenKind::Greater) && !check(TokenKind::EndOfFile)) {
                    Type argT;
                    if (!parseTypeId(argT)) {
                        okArgs = false;
                        break;
                    }
                    parsedArgs.push_back(std::move(argT));
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (okArgs && expectTemplateGreater()) {
                    qref->hasTemplateArgs = true;
                    qref->templateArgs = std::move(parsedArgs);
                } else {
                    cursor_ = savedArgs;
                }
                silentProbe_ = oldProbe;
            }
            return qref;
        }
        const bool isBraced = match(TokenKind::LBrace);
        if (!isBraced && !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        std::vector<Expr*> args;
        if (!check(closeKind)) {
            while (true) {
                Expr* arg = parseAssignment();
                if (arg == nullptr) {
                    return nullptr;
                }
                args.push_back(arg);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(closeKind, closeDetail)) {
            return nullptr;
        }
        if (!isBraced && args.size() == 1u) {
            auto* castExpr = context_.create<CastExpr>();
            castExpr->location = loc;
            castExpr->kind = CastKind::Static;
            castExpr->targetType = dt;
            castExpr->expr = args[0];
            return castExpr;
        }
        auto* il = context_.create<InitListExpr>();
        il->location = loc;
        il->richType = dt;
        il->elements = std::move(args);
        return il;
    }

    if (check(TokenKind::KwVoid) || check(TokenKind::KwBool) || check(TokenKind::KwChar) || check(TokenKind::KwChar8)
        || check(TokenKind::KwChar16) || check(TokenKind::KwChar32) || check(TokenKind::KwWchar)
        || check(TokenKind::KwShort) || check(TokenKind::KwInt) || check(TokenKind::KwLong)
        || check(TokenKind::KwSigned) || check(TokenKind::KwUnsigned) || check(TokenKind::KwFloat)
        || check(TokenKind::KwDouble)) {
        const SourceLocation loc = current().location;
        Type castType;
        if (!parseType(castType)) {
            return nullptr;
        }
        const bool isBraced = match(TokenKind::LBrace);
        if (!isBraced && !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        if (match(closeKind)) {
            if (castType.base == BaseTypeKind::Void && !castType.isPointer()) {
                // [ISO/IEC 14882:2024 §7.6.1.4] Functional-style cast to cv-void discards operand.
                auto* dummy = context_.create<IntLiteralExpr>();
                dummy->location = loc;
                dummy->value = 0;
                auto* castExpr = context_.create<CastExpr>();
                castExpr->location = loc;
                castExpr->kind = CastKind::Static;
                castExpr->targetType = castType;
                castExpr->expr = dummy;
                return castExpr;
            }
            if (castType.isFloatingPoint()) {
                auto* fl = context_.create<FloatLiteralExpr>();
                fl->location = loc;
                fl->value = 0.0;
                fl->isFloat32 = (castType.base == BaseTypeKind::Float32);
                fl->richType = castType;
                return fl;
            }
            if (castType.base == BaseTypeKind::Bool) {
                auto* bl = context_.create<BoolLiteralExpr>();
                bl->location = loc;
                bl->value = false;
                return bl;
            }
            auto* il = context_.create<IntLiteralExpr>();
            il->location = loc;
            il->value = 0;
            il->is64Bit = (castType.base == BaseTypeKind::Int64 || castType.base == BaseTypeKind::UInt64);
            il->isUnsigned = castType.isUnsigned();
            il->richType = castType;
            return il;
        }
        Expr* inner = parseExpression();
        if (inner == nullptr || !expect(closeKind, closeDetail)) {
            return nullptr;
        }
        auto* castExpr = context_.create<CastExpr>();
        castExpr->location = loc;
        castExpr->kind = CastKind::Static;
        castExpr->targetType = castType;
        castExpr->expr = inner;
        return castExpr;
    }

    if ((check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier
            && peekToken(1).lexeme == "operator")
        || (check(TokenKind::Identifier) && current().lexeme == "operator")) {
        const SourceLocation loc = current().location;
        const bool isGlobalQualified = match(TokenKind::ColonColon);
        std::string opName;
        if (!parseOperatorName(opName)) {
            return nullptr;
        }
        if (isGlobalQualified) {
            auto* qref = context_.create<QualifiedRefExpr>();
            qref->location = loc;
            qref->name = std::move(opName);
            qref->isGlobalQualified = true;
            return qref;
        }
        auto* ref = context_.create<DeclRefExpr>();
        ref->location = loc;
        ref->name = std::move(opName);
        return ref;
    }

    if (check(TokenKind::Identifier) || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier)) {
        const SourceLocation loc = current().location;
        const bool isGlobalQualified = check(TokenKind::ColonColon);
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::vector<bool> scopeHasArgs;
        std::string name;
        std::vector<Type> tArgs;
        bool hasArgs = false;
        if (!parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
            return nullptr;
        }

        std::string fullName;
        for (size_t i = 0; i < scopes.size(); ++i) {
            if (i > 0) {
                fullName.append("::");
            }
            fullName.append(scopes[i]);
        }
        if (!fullName.empty()) {
            fullName.append("::");
        }
        fullName.append(name);
        if (scopes.empty()) {
            for (auto it = localTypeScopes_.rbegin(); it != localTypeScopes_.rend(); ++it) {
                if (const auto lit = it->find(name); lit != it->end()) {
                    fullName = lit->second;
                    break;
                }
            }
        }

        const bool isTypeInit = isKnownTypeName(name) || isKnownTypeName(fullName);
        // [ISO/IEC 14882:2024 §13.5.3] Do not consume a function body '{' as a braced functional cast inside a requires-clause.
        if (check(TokenKind::LBrace) && isTypeInit && !inRequiresClause_) {
            advance();
            auto* init = context_.create<InitListExpr>();
            init->location = loc;
            init->typeName = fullName;
            init->templateArgs = std::move(tArgs);
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                std::string desig;
                if (match(TokenKind::Dot)) {
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                        return nullptr;
                    }
                    desig = advance().lexeme;
                    if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "=");
                        return nullptr;
                    }
                }
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return nullptr;
                }
                if (match(TokenKind::Ellipsis)) {
                    auto* pack = context_.create<PackExpansionExpr>();
                    pack->location = elem->location;
                    pack->pattern = elem;
                    elem = pack;
                }
                init->elements.push_back(elem);
                init->designators.push_back(std::move(desig));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            return init;
        }

        if (!isGlobalQualified && scopes.empty() && tArgs.empty() && !hasArgs) {
            auto* ref = context_.create<DeclRefExpr>();
            ref->location = loc;
            ref->name = (fullName != name) ? std::move(fullName) : std::move(name);
            return ref;
        }

        auto* qref = context_.create<QualifiedRefExpr>();
        qref->location = loc;
        qref->scopes = std::move(scopes);
        qref->scopeTemplateArgs = std::move(scopeArgs);
        qref->scopeHasTemplateArgs = std::move(scopeHasArgs);
        qref->name = std::move(name);
        qref->templateArgs = std::move(tArgs);
        qref->hasTemplateArgs = hasArgs;
        qref->isGlobalQualified = isGlobalQualified;
        return qref;
    }

    if (match(TokenKind::LParen)) {
        const SourceLocation parenLoc = tokens_[cursor_ - 1].location;
        if (nestingDepth_ >= TranslationLimits::kMaxParserNestingDepth) {
            // [ISO/IEC 14882:2024 Annex B] Enforce maximum nested parenthesized expression depth.
            reportError(DiagnosticId::VerifierFailure, parenLoc, "translation limit exceeded: nesting depth");
            return nullptr;
        }
        struct ParenDepthGuard {
            uint32_t& depth;
            explicit ParenDepthGuard(uint32_t& d)
                : depth(d)
            {
                ++depth;
            }
            ~ParenDepthGuard()
            {
                --depth;
            }
        } parenDepthGuard(nestingDepth_);
        struct ScopedParenTmplReset {
            bool& flag;
            bool saved;
            explicit ScopedParenTmplReset(bool& f)
                : flag(f)
                , saved(f)
            {
                flag = false;
            }
            ~ScopedParenTmplReset()
            {
                flag = saved;
            }
        } parenTmplGuard(parsingTemplateArgExpr_);
        ScopedParenTmplReset parenReqGuard(inRequiresClause_);
        // [ISO/IEC 14882:2024 §7.5.6] Unary left fold: (... op cast-expression).
        if (match(TokenKind::Ellipsis)) {
            BinaryOp foldOp = BinaryOp::Add;
            if (!consumeFoldOp(foldOp)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "fold operator");
                return nullptr;
            }
            Expr* pat = parseExpression();
            if (pat == nullptr || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            auto* fe = context_.create<FoldExpr>();
            fe->location = parenLoc;
            fe->op = foldOp;
            fe->isLeftFold = true;
            fe->pattern = pat;
            return fe;
        }

        Expr* inner = parseExpression();
        if (inner == nullptr) {
            return nullptr;
        }

        BinaryOp foldOp = BinaryOp::Add;
        if (peekFoldOp(foldOp) && peekToken(1).kind == TokenKind::Ellipsis) {
            consumeFoldOp(foldOp);
            advance(); // '...'
            if (match(TokenKind::RParen)) {
                auto* fe = context_.create<FoldExpr>();
                fe->location = parenLoc;
                fe->op = foldOp;
                fe->isLeftFold = false;
                fe->pattern = inner;
                return fe;
            }
            BinaryOp rhsOp = BinaryOp::Add;
            if (!consumeFoldOp(rhsOp) || rhsOp != foldOp) {
                reportError(DiagnosticId::ExpectedToken, current().location, "matching fold operator");
                return nullptr;
            }
            Expr* second = parseExpression();
            if (second == nullptr || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            auto* fe = context_.create<FoldExpr>();
            fe->location = parenLoc;
            fe->op = foldOp;
            fe->isLeftFold = true;
            fe->init = inner;
            fe->pattern = second;
            return fe;
        }

        while (match(TokenKind::Comma)) {
            const SourceLocation commaLoc = tokens_[cursor_ - 1].location;
            Expr* rhs = parseExpression();
            if (rhs == nullptr) {
                return nullptr;
            }
            auto* commaExpr = context_.create<BinaryExpr>();
            commaExpr->location = commaLoc;
            commaExpr->op = BinaryOp::Comma;
            commaExpr->lhs = inner;
            commaExpr->rhs = rhs;
            inner = commaExpr;
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return inner;
    }

    if (match(TokenKind::LBracket)) {
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        auto* lam = context_.create<LambdaExpr>();
        lam->location = loc;
        bool parsedDefault = false;
        if (match(TokenKind::Equal)) {
            lam->captureDefault = CaptureDefault::ByValue;
            parsedDefault = true;
        } else if (match(TokenKind::Amp) && (check(TokenKind::RBracket) || check(TokenKind::Comma))) {
            lam->captureDefault = CaptureDefault::ByRef;
            parsedDefault = true;
        }
        if (!parsedDefault || match(TokenKind::Comma)) {
            while (!check(TokenKind::RBracket) && !check(TokenKind::EndOfFile)) {
                LambdaCapture cap;
                if (match(TokenKind::Ellipsis)) {
                    cap.isPackExpansion = true;
                }
                if (match(TokenKind::Star)) {
                    if (!expect(TokenKind::KwThis, "this")) {
                        return nullptr;
                    }
                    cap.isCopyThis = true;
                    cap.name = "*this";
                } else if (match(TokenKind::KwThis)) {
                    cap.isThis = true;
                    cap.name = "this";
                } else {
                    cap.byRef = match(TokenKind::Amp);
                    if (match(TokenKind::Ellipsis)) {
                        cap.isPackExpansion = true;
                    }
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "capture identifier");
                        return nullptr;
                    }
                    cap.name = advance().lexeme;
                    if (match(TokenKind::Equal)) {
                        cap.initExpr = parseExpression();
                        if (cap.initExpr == nullptr) {
                            return nullptr;
                        }
                    } else if (match(TokenKind::Ellipsis)) {
                        cap.isPackExpansion = true;
                    }
                }
                lam->captures.push_back(std::move(cap));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(TokenKind::RBracket, "]")) {
            return nullptr;
        }

        std::vector<std::string> localLambdaTypes;
        if (check(TokenKind::Less)) {
            if (!parseTemplateParamList(lam->templateParams, localLambdaTypes)) {
                return nullptr;
            }
            if (match(TokenKind::KwRequires)) {
                lam->templateRequiresClause = parseLogicalOr();
                if (lam->templateRequiresClause == nullptr) {
                    for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                        popKnownTypeName();
                    }
                    return nullptr;
                }
            }
        }

        bool dummyPacked = false;
        parseAttributes(dummyPacked);

        if (match(TokenKind::LParen)) {
            lam->hasExplicitParams = true;
            if (!parseParamList(lam->params, true, true)) {
                for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                    popKnownTypeName();
                }
                return nullptr;
            }
        }

        while (check(TokenKind::KwMutable) || check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr)
            || check(TokenKind::KwConsteval) || check(TokenKind::KwNoexcept)
            || (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket)) {
            if (match(TokenKind::KwMutable)) {
                lam->isMutable = true;
            } else if (match(TokenKind::KwStatic)) {
                lam->isStatic = true;
            } else if (match(TokenKind::KwConstexpr)) {
                lam->isConstexpr = true;
            } else if (match(TokenKind::KwConsteval)) {
                lam->isConsteval = true;
            } else if (check(TokenKind::KwNoexcept)) {
                if (!parseNoexceptSpecifier(lam->isNoexcept)) {
                    for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                        popKnownTypeName();
                    }
                    return nullptr;
                }
            } else {
                parseAttributes(dummyPacked);
            }
        }

        if (match(TokenKind::Arrow)) {
            lam->hasExplicitReturnType = true;
            if (!parseTypeId(lam->returnType)) {
                for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                    popKnownTypeName();
                }
                return nullptr;
            }
        }
        if (match(TokenKind::KwRequires)) {
            const bool savedReq = inRequiresClause_;
            inRequiresClause_ = true;
            lam->trailingRequiresClause = parseLogicalOr();
            inRequiresClause_ = savedReq;
            if (lam->trailingRequiresClause == nullptr) {
                for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                    popKnownTypeName();
                }
                return nullptr;
            }
        }
        lam->body = parseCompoundStmt();
        for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
            popKnownTypeName();
        }
        if (lam->body == nullptr) {
            return nullptr;
        }
        return lam;
    }

    if (match(TokenKind::LBrace)) {
        auto* init = context_.create<InitListExpr>();
        init->location = current().location;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            std::string desig;
            if (match(TokenKind::Dot)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                    return nullptr;
                }
                desig = advance().lexeme;
                if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "=");
                    return nullptr;
                }
            }
            Expr* elem = parseExpression();
            if (elem == nullptr) {
                return nullptr;
            }
            if (match(TokenKind::Ellipsis)) {
                auto* pack = context_.create<PackExpansionExpr>();
                pack->location = elem->location;
                pack->pattern = elem;
                elem = pack;
            }
            init->elements.push_back(elem);
            init->designators.push_back(std::move(desig));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
        return init;
    }

    reportError(DiagnosticId::ExpectedExpression, current().location, current().lexeme);
    return nullptr;
}

Expr* Parser::parseRequiresExpr()
{
    struct ScopedReqReset {
        bool& flag;
        bool saved;
        explicit ScopedReqReset(bool& f)
            : flag(f)
            , saved(f)
        {
            flag = false;
        }
        ~ScopedReqReset()
        {
            flag = saved;
        }
    } reqGuard(inRequiresClause_);
    const SourceLocation loc = current().location;
    if (!expect(TokenKind::KwRequires, "requires")) {
        return nullptr;
    }
    auto* req = context_.create<RequiresExpr>();
    req->location = loc;

    if (match(TokenKind::LParen)) {
        if (!parseParamList(req->params, false)) {
            return nullptr;
        }
    }
    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        RequiresRequirement item;
        if (match(TokenKind::LBrace)) {
            item.kind = RequiresRequirementKind::Compound;
            item.expr = parseExpression();
            if (item.expr == nullptr || !expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            if (match(TokenKind::KwNoexcept)) {
                item.isNoexcept = true;
            }
            if (match(TokenKind::Arrow)) {
                item.hasReturnConstraint = true;
                std::vector<std::string> scopes;
                std::vector<std::vector<Type>> sArgs;
                std::string cname;
                std::vector<Type> cArgs;
                if (!parseQualifiedName(scopes, sArgs, cname, cArgs)) {
                    return nullptr;
                }
                std::string full;
                for (const std::string& s : scopes) {
                    full.append(s);
                    full.append("::");
                }
                full.append(cname);
                item.returnConceptName = full;
                item.returnConceptArgs = std::move(cArgs);
            }
            if (!expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        } else if (match(TokenKind::KwRequires)) {
            item.kind = RequiresRequirementKind::Nested;
            item.expr = parseExpression();
            if (item.expr == nullptr || !expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        } else if (check(TokenKind::KwTypename)) {
            item.kind = RequiresRequirementKind::Type;
            if (!parseTypeId(item.typeReq)) {
                return nullptr;
            }
            while (match(TokenKind::ColonColon)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "identifier");
                    return nullptr;
                }
                const std::string tail = advance().lexeme;
                if (item.typeReq.base != BaseTypeKind::Struct && item.typeReq.base != BaseTypeKind::TemplateParam) {
                    item.typeReq.base = BaseTypeKind::Struct;
                    item.typeReq.structName = "__dependent_failure::" + tail;
                }
                item.typeReq.memberTypeName = tail;
            }
            if (!expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        } else {
            item.kind = RequiresRequirementKind::Simple;
            item.expr = parseExpression();
            if (item.expr == nullptr || !expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        }
        req->requirements.push_back(std::move(item));
    }
    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return req;
}

} // namespace compiler
