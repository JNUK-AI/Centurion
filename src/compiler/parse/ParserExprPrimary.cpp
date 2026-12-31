/**
 * @file ParserExprPrimary.cpp
 * @brief C++23 fold expressions, lambdas, literal/type-or-ref dispatch, and requires expressions.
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

struct ParserExprPrimaryLocalTag { };

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserExprPrimaryLocalTag> {
    static Expr* parseLeftUnaryFold(Parser& p, const compiler::diag::SourceLocation& parenLoc)
    {
        BinaryOp foldOp = BinaryOp::Add;
        if (!p.consumeFoldOp(foldOp)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "fold operator");
            return nullptr;
        }
        Expr* pat = p.parseExpression();
        if ((pat == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        auto* fe       = p.context_.create<FoldExpr>();
        fe->location   = parenLoc;
        fe->op         = foldOp;
        fe->isLeftFold = true;
        fe->pattern    = pat;
        return fe;
    }

    static Expr* parseRightOrBinaryFold(
        Parser& p, const compiler::diag::SourceLocation& parenLoc, Expr* inner, BinaryOp foldOp)
    {
        p.consumeFoldOp(foldOp);
        p.advance();
        if (p.match(compiler::lex::TokenKind::RParen)) {
            auto* fe       = p.context_.create<FoldExpr>();
            fe->location   = parenLoc;
            fe->op         = foldOp;
            fe->isLeftFold = false;
            fe->pattern    = std::exchange(inner, nullptr);
            return fe;
        }
        BinaryOp rhsOp = BinaryOp::Add;
        if (!p.consumeFoldOp(rhsOp) || (rhsOp != foldOp)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "matching fold operator");
            return nullptr;
        }
        Expr* second = p.parseExpression();
        if ((second == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        auto* fe       = p.context_.create<FoldExpr>();
        fe->location   = parenLoc;
        fe->op         = foldOp;
        fe->isLeftFold = true;
        fe->init       = inner;
        fe->pattern    = second;
        return fe;
    }

    static Expr* parseParenOrFoldPrimary(Parser& p)
    {
        const compiler::diag::SourceLocation parenLoc = p.tokens_[p.cursor_ - 1u].location;
        if (p.nestingDepth_ >= compiler::diag::TranslationLimits::kMaxParserNestingDepth) {
            // [ISO/IEC 14882:2024 Annex B] Enforce maximum nested parenthesized expression depth.
            p.reportError(
                compiler::diag::DiagnosticId::VerifierFailure, parenLoc, "translation limit exceeded: nesting depth");
            return nullptr;
        }
        ExprDepthGuard parenDepthGuard(p.nestingDepth_);
        ScopedBoolFlag parenTmplGuard(p.parsingTemplateArgExpr_, false);
        ScopedBoolFlag parenReqGuard(p.inRequiresClause_, false);
        // [ISO/IEC 14882:2024 §7.5.6] Unary left fold: (... op cast-expression).
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            return parseLeftUnaryFold(p, parenLoc);
        }
        Expr* inner = p.parseExpression();
        if (inner == nullptr) {
            return nullptr;
        }
        BinaryOp foldOp = BinaryOp::Add;
        if (p.peekFoldOp(foldOp) && (p.peekToken(1).kind == compiler::lex::TokenKind::Ellipsis)) {
            return parseRightOrBinaryFold(p, parenLoc, inner, foldOp);
        }
        while (p.match(compiler::lex::TokenKind::Comma)) {
            const compiler::diag::SourceLocation commaLoc = p.tokens_[p.cursor_ - 1u].location;
            Expr* rhs                                     = p.parseExpression();
            if (rhs == nullptr) {
                return nullptr;
            }
            auto* commaExpr     = p.context_.create<BinaryExpr>();
            commaExpr->location = commaLoc;
            commaExpr->op       = BinaryOp::Comma;
            commaExpr->lhs      = inner;
            commaExpr->rhs      = rhs;
            inner               = commaExpr;
        }
        return p.expect(compiler::lex::TokenKind::RParen, ")") ? inner : nullptr;
    }

    static bool parseOneLambdaCapture(Parser& p, LambdaCapture& cap)
    {
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            cap.isPackExpansion = true;
        }
        if (p.match(compiler::lex::TokenKind::Star)) {
            if (!p.expect(compiler::lex::TokenKind::KwThis, "this")) {
                return false;
            }
            cap.isCopyThis = true;
            cap.name       = "*this";
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwThis)) {
            cap.isThis = true;
            cap.name   = "this";
            return true;
        }
        cap.byRef = p.match(compiler::lex::TokenKind::Amp);
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            cap.isPackExpansion = true;
        }
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "capture identifier");
            return false;
        }
        cap.name = p.advance().lexeme;
        if (p.match(compiler::lex::TokenKind::Equal)) {
            cap.initExpr = p.parseExpression();
            return cap.initExpr != nullptr;
        }
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            cap.isPackExpansion = true;
        }
        return true;
    }

    static bool parseLambdaCaptures(Parser& p, LambdaExpr* lam)
    {
        bool parsedDefault = false;
        if (p.match(compiler::lex::TokenKind::Equal)) {
            lam->captureDefault = CaptureDefault::ByValue;
            parsedDefault       = true;
        }
        if (!parsedDefault && p.check(compiler::lex::TokenKind::Amp)
            && ((p.peekToken(1).kind == compiler::lex::TokenKind::RBracket)
                || (p.peekToken(1).kind == compiler::lex::TokenKind::Comma))) {
            (void)p.advance();
            lam->captureDefault = CaptureDefault::ByRef;
            parsedDefault       = true;
        }
        if (parsedDefault && !p.match(compiler::lex::TokenKind::Comma)) {
            return p.expect(compiler::lex::TokenKind::RBracket, "]");
        }
        while (!p.check(compiler::lex::TokenKind::RBracket) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            LambdaCapture cap;
            if (!parseOneLambdaCapture(p, cap)) {
                return false;
            }
            lam->captures.push_back(std::move(cap));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expect(compiler::lex::TokenKind::RBracket, "]");
    }

    static bool parseLambdaSpecs(Parser& p, LambdaExpr* lam, bool& dummyPacked)
    {
        while (isLambdaSpecToken(p.current().kind, p.peekToken(1).kind)) {
            if (p.match(compiler::lex::TokenKind::KwMutable)) {
                lam->isMutable = true;
            } else if (p.match(compiler::lex::TokenKind::KwStatic)) {
                lam->isStatic = true;
            } else if (p.match(compiler::lex::TokenKind::KwConstexpr)) {
                lam->isConstexpr = true;
            } else if (p.match(compiler::lex::TokenKind::KwConsteval)) {
                lam->isConsteval = true;
            } else if (p.check(compiler::lex::TokenKind::KwNoexcept)) {
                if (!p.parseNoexceptSpecifier(lam->isNoexcept)) {
                    return false;
                }
            } else {
                p.parseAttributes(dummyPacked);
            }
        }
        return true;
    }

    static Expr* parseLambdaPrimary(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.tokens_[p.cursor_ - 1u].location;
        auto* lam                                = p.context_.create<LambdaExpr>();
        lam->location                            = loc;
        if (!parseLambdaCaptures(p, lam)) {
            return nullptr;
        }
        LambdaTypeScopeGuard typeGuard { p.knownTypeNames_, p.knownTypeNameCounts_, p.knownTypeNames_.size() };
        std::vector<std::string> localLambdaTypes;
        if (p.check(compiler::lex::TokenKind::Less)) {
            if (!p.parseTemplateParamList(lam->templateParams, localLambdaTypes)) {
                return nullptr;
            }
            if (p.match(compiler::lex::TokenKind::KwRequires)) {
                lam->templateRequiresClause = p.parseLogicalOr();
                if (lam->templateRequiresClause == nullptr) {
                    return nullptr;
                }
            }
        }
        bool dummyPacked = false;
        p.parseAttributes(dummyPacked);
        if (p.match(compiler::lex::TokenKind::LParen)) {
            lam->hasExplicitParams = true;
            if (!p.parseParamList(lam->params, true, true)) {
                return nullptr;
            }
        }
        if (!parseLambdaSpecs(p, lam, dummyPacked)) {
            return nullptr;
        }
        // [expr.prim.lambda] An explicit object lambda cannot use static or mutable.
        if (!lam->params.empty() && lam->params.front().isExplicitObject && (lam->isMutable || lam->isStatic)) {
            p.reportError(compiler::diag::DiagnosticId::TypeMismatch, loc, "explicit object lambda");
            return nullptr;
        }
        if (p.match(compiler::lex::TokenKind::Arrow)) {
            lam->hasExplicitReturnType = true;
            if (!p.parseTypeId(lam->returnType)) {
                return nullptr;
            }
        }
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            ScopedBoolFlag reqGuard(p.inRequiresClause_, true);
            lam->trailingRequiresClause = p.parseLogicalOr();
            if (lam->trailingRequiresClause == nullptr) {
                return nullptr;
            }
        }
        lam->body = p.parseCompoundStmt();
        return (lam->body != nullptr) ? lam : nullptr;
    }

    static Expr* tryParseLiteralPrimary(Parser& p, bool& handled)
    {
        if (p.check(compiler::lex::TokenKind::IntLiteral)) {
            handled = true;
            return detail::parseIntLiteralPrimary(p);
        }
        if (p.check(compiler::lex::TokenKind::FloatLiteral)) {
            handled = true;
            return detail::parseFloatLiteralPrimary(p);
        }
        if (p.check(compiler::lex::TokenKind::CharLiteral)) {
            handled = true;
            return detail::parseCharLiteralPrimary(p);
        }
        if (p.check(compiler::lex::TokenKind::KwTrue) || p.check(compiler::lex::TokenKind::KwFalse)) {
            handled                        = true;
            const compiler::lex::Token tok = p.advance();
            auto* lit                      = p.context_.create<BoolLiteralExpr>();
            lit->location                  = tok.location;
            lit->value                     = (tok.kind == compiler::lex::TokenKind::KwTrue);
            return lit;
        }
        if (p.check(compiler::lex::TokenKind::KwNullptr)) {
            handled                        = true;
            const compiler::lex::Token tok = p.advance();
            auto* lit                      = p.context_.create<NullLiteralExpr>();
            lit->location                  = tok.location;
            lit->richType.base             = BaseTypeKind::NullPtr;
            return lit;
        }
        if (p.check(compiler::lex::TokenKind::StringLiteral)) {
            handled = true;
            return detail::parseStringLiteralPrimary(p);
        }
        return nullptr;
    }

    static Expr* tryParseTypeOrRefPrimary(Parser& p, bool& handled)
    {
        if (p.check(compiler::lex::TokenKind::KwThis)) {
            handled                        = true;
            const compiler::lex::Token tok = p.advance();
            auto* t                        = p.context_.create<ThisExpr>();
            t->location                    = tok.location;
            return t;
        }
        if (p.match(compiler::lex::TokenKind::KwAuto)) {
            handled = true;
            return detail::parseAutoDecayPrimary(p);
        }
        if (p.check(compiler::lex::TokenKind::KwDecltype)) {
            handled = true;
            return detail::parseDecltypePrimary(p);
        }
        if (isFunctionalCastTypeToken(p.current().kind)) {
            handled = true;
            return detail::parseFunctionalCastPrimary(p);
        }
        const bool isOp = (p.check(compiler::lex::TokenKind::ColonColon)
                              && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier)
                              && (p.peekToken(1).lexeme == "operator"))
            || (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "operator"));
        if (isOp) {
            handled = true;
            return detail::parseOperatorRefPrimary(p);
        }
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "__builtin_bit_cast")) {
            handled = true;
            return parseBuiltinBitCast(p);
        }
        const bool isId = p.check(compiler::lex::TokenKind::Identifier)
            || (p.check(compiler::lex::TokenKind::ColonColon)
                && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier));
        if (isId) {
            handled = true;
            return detail::parseIdentifierPrimary(p);
        }
        return nullptr;
    }

    /**
     * @brief Parse __builtin_bit_cast(T, expr) as a primary expression for direct postfix binding.
     * @param p Active parser state.
     * @return Parsed CastExpr with CastKind::BitCast, or nullptr on syntax error.
     * @satisfies REQ-CPP23-7.5-01-L01
     */
    static Expr* parseBuiltinBitCast(Parser& p)
    {
        // [ISO/IEC 14882:2024 §7.5 / §22.15.3] Parse __builtin_bit_cast(ToType, fromExpr) as primary.
        const compiler::diag::SourceLocation loc = p.advance().location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* cast     = p.context_.create<CastExpr>();
        cast->location = loc;
        cast->kind     = CastKind::BitCast;
        if (!p.parseTypeId(cast->targetType) || !p.expect(compiler::lex::TokenKind::Comma, ",")) {
            return nullptr;
        }
        cast->expr = p.parseExpression();
        if ((cast->expr == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        return cast;
    }

    static bool parseCompoundRequirement(Parser& p, RequiresRequirement& item)
    {
        item.kind = RequiresRequirementKind::Compound;
        item.expr = p.parseExpression();
        if ((item.expr == nullptr) || !p.expect(compiler::lex::TokenKind::RBrace, "}")) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::KwNoexcept)) {
            item.isNoexcept = true;
        }
        if (p.match(compiler::lex::TokenKind::Arrow)) {
            item.hasReturnConstraint = true;
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> sArgs;
            std::string cname;
            std::vector<Type> cArgs;
            if (!p.parseQualifiedName(scopes, sArgs, cname, cArgs)) {
                return false;
            }
            item.returnConceptName = joinScopeList(scopes, cname);
            item.returnConceptArgs = std::move(cArgs);
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }

    static bool parseTypeRequirement(Parser& p, RequiresRequirement& item)
    {
        item.kind = RequiresRequirementKind::Type;
        if (!p.parseTypeId(item.typeReq)) {
            return false;
        }
        while (p.match(compiler::lex::TokenKind::ColonColon)) {
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "identifier");
                return false;
            }
            const std::string tail = p.advance().lexeme;
            if ((item.typeReq.base != BaseTypeKind::Struct) && (item.typeReq.base != BaseTypeKind::TemplateParam)) {
                item.typeReq.base       = BaseTypeKind::Struct;
                item.typeReq.structName = "__dependent_failure::" + tail;
            }
            item.typeReq.memberTypeName = tail;
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }

    static bool parseRequiresItem(Parser& p, RequiresRequirement& item)
    {
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            return parseCompoundRequirement(p, item);
        }
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            item.kind = RequiresRequirementKind::Nested;
            item.expr = p.parseExpression();
            return (item.expr != nullptr) && p.expect(compiler::lex::TokenKind::Semicolon, ";");
        }
        if (p.check(compiler::lex::TokenKind::KwTypename)) {
            return parseTypeRequirement(p, item);
        }
        item.kind = RequiresRequirementKind::Simple;
        item.expr = p.parseExpression();
        return (item.expr != nullptr) && p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }
};

namespace detail {

Expr* parseLambdaPrimary(Parser& p)
{
    return ParserAccess<ParserExprPrimaryLocalTag>::parseLambdaPrimary(p);
}

Expr* parseParenOrFoldPrimary(Parser& p)
{
    return ParserAccess<ParserExprPrimaryLocalTag>::parseParenOrFoldPrimary(p);
}

bool parseRequiresItem(Parser& p, RequiresRequirement& item)
{
    return ParserAccess<ParserExprPrimaryLocalTag>::parseRequiresItem(p, item);
}

Expr* tryParseLiteralPrimary(Parser& p, bool& handled)
{
    return ParserAccess<ParserExprPrimaryLocalTag>::tryParseLiteralPrimary(p, handled);
}

Expr* tryParseTypeOrRefPrimary(Parser& p, bool& handled)
{
    return ParserAccess<ParserExprPrimaryLocalTag>::tryParseTypeOrRefPrimary(p, handled);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
