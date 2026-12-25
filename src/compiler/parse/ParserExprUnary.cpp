/**
 * @file ParserExprUnary.cpp
 * @brief C++23 unary, cast, new/delete, typeid, sizeof, type trait, and builtin expressions.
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

struct ParserExprUnaryLocalTag { };

static const std::array<TypeTraitEntry, 37> kTraits = { {
    TypeTraitEntry { .name = "__is_trivial", .kind = TypeTraitKind::IsTrivial, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_trivially_copyable",
        .kind              = TypeTraitKind::IsTriviallyCopyable,
        .isBinary          = false,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__is_pod", .kind = TypeTraitKind::IsPod, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_standard_layout",
        .kind              = TypeTraitKind::IsStandardLayout,
        .isBinary          = false,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__is_class", .kind = TypeTraitKind::IsClass, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_union", .kind = TypeTraitKind::IsUnion, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_enum", .kind = TypeTraitKind::IsEnum, .isBinary = false, .isVariadic = false },
    TypeTraitEntry {
        .name = "__is_scoped_enum", .kind = TypeTraitKind::IsScopedEnum, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_empty", .kind = TypeTraitKind::IsEmpty, .isBinary = false, .isVariadic = false },
    TypeTraitEntry {
        .name = "__is_polymorphic", .kind = TypeTraitKind::IsPolymorphic, .isBinary = false, .isVariadic = false },
    TypeTraitEntry {
        .name = "__is_abstract", .kind = TypeTraitKind::IsAbstract, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_final", .kind = TypeTraitKind::IsFinal, .isBinary = false, .isVariadic = false },
    TypeTraitEntry {
        .name = "__is_aggregate", .kind = TypeTraitKind::IsAggregate, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__has_virtual_destructor",
        .kind              = TypeTraitKind::HasVirtualDestructor,
        .isBinary          = false,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__is_base_of", .kind = TypeTraitKind::IsBaseOf, .isBinary = true, .isVariadic = false },
    TypeTraitEntry { .name = "__is_trivially_constructible",
        .kind              = TypeTraitKind::IsTriviallyConstructible,
        .isBinary          = false,
        .isVariadic        = true },
    TypeTraitEntry { .name = "__is_trivially_assignable",
        .kind              = TypeTraitKind::IsTriviallyAssignable,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__is_trivially_destructible",
        .kind              = TypeTraitKind::IsTriviallyDestructible,
        .isBinary          = false,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__has_unique_object_representations",
        .kind              = TypeTraitKind::HasUniqueObjectRepresentations,
        .isBinary          = false,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__is_layout_compatible",
        .kind              = TypeTraitKind::IsLayoutCompatible,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__is_pointer_interconvertible_base_of",
        .kind              = TypeTraitKind::IsPointerInterconvertibleBaseOf,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__builtin_is_implicit_lifetime",
        .kind              = TypeTraitKind::IsImplicitLifetime,
        .isBinary          = false,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__reference_constructs_from_temporary",
        .kind              = TypeTraitKind::ReferenceConstructsFromTemporary,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__reference_converts_from_temporary",
        .kind              = TypeTraitKind::ReferenceConvertsFromTemporary,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry { .name = "__reference_binds_to_temporary",
        .kind              = TypeTraitKind::ReferenceBindsToTemporary,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry {
        .name = "__is_function", .kind = TypeTraitKind::IsFunction, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_same", .kind = TypeTraitKind::IsSame, .isBinary = true, .isVariadic = false },
    TypeTraitEntry { .name = "__is_same_as", .kind = TypeTraitKind::IsSame, .isBinary = true, .isVariadic = false },
    TypeTraitEntry {
        .name = "__is_convertible", .kind = TypeTraitKind::IsConvertible, .isBinary = true, .isVariadic = false },
    TypeTraitEntry {
        .name = "__is_convertible_to", .kind = TypeTraitKind::IsConvertible, .isBinary = true, .isVariadic = false },
    TypeTraitEntry { .name = "__is_nothrow_convertible",
        .kind              = TypeTraitKind::IsNothrowConvertible,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry {
        .name = "__is_constructible", .kind = TypeTraitKind::IsConstructible, .isBinary = false, .isVariadic = true },
    TypeTraitEntry { .name = "__is_nothrow_constructible",
        .kind              = TypeTraitKind::IsNothrowConstructible,
        .isBinary          = false,
        .isVariadic        = true },
    TypeTraitEntry {
        .name = "__is_assignable", .kind = TypeTraitKind::IsAssignable, .isBinary = true, .isVariadic = false },
    TypeTraitEntry { .name = "__is_nothrow_assignable",
        .kind              = TypeTraitKind::IsNothrowAssignable,
        .isBinary          = true,
        .isVariadic        = false },
    TypeTraitEntry {
        .name = "__is_destructible", .kind = TypeTraitKind::IsDestructible, .isBinary = false, .isVariadic = false },
    TypeTraitEntry { .name = "__is_nothrow_destructible",
        .kind              = TypeTraitKind::IsNothrowDestructible,
        .isBinary          = false,
        .isVariadic        = false },
} };

bool lookupTypeTrait(std::string_view name, TypeTraitEntry& outEntry)
{
    for (const TypeTraitEntry& entry : kTraits) {
        if (entry.name == name) {
            outEntry = entry;
            return true;
        }
    }
    return false;
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserExprUnaryLocalTag> {
    static Expr* wrapIfPack(Parser& p, Expr* expr)
    {
        if (!p.match(compiler::lex::TokenKind::Ellipsis)) {
            return expr;
        }
        auto* pack     = p.context_.create<PackExpansionExpr>();
        pack->location = expr->location;
        pack->pattern  = expr;
        return pack;
    }

    static bool parseBraceExprList(Parser& p, std::vector<Expr*>& outArgs)
    {
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            Expr* arg = p.parseExpression();
            if (arg == nullptr) {
                return false;
            }
            outArgs.push_back(wrapIfPack(p, arg));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expect(compiler::lex::TokenKind::RBrace, "}");
    }

    static bool parseParenExprList(Parser& p, std::vector<Expr*>& outArgs)
    {
        if (!p.check(compiler::lex::TokenKind::RParen)) {
            while (true) {
                Expr* arg = p.parseExpression();
                if (arg == nullptr) {
                    return false;
                }
                outArgs.push_back(wrapIfPack(p, arg));
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
        }
        return p.expect(compiler::lex::TokenKind::RParen, ")");
    }

    static bool parseNewPlacementOrType(Parser& p, NewExpr* ne)
    {
        if (!p.check(compiler::lex::TokenKind::LParen)) {
            return p.parseType(ne->allocType);
        }
        const size_t savedPlace = p.cursor_;
        const bool oldProbe     = p.silentProbe_;
        p.silentProbe_          = true;
        p.advance();
        Expr* placeExpr = p.parseExpression();
        bool okExtra    = (placeExpr != nullptr);
        while (okExtra && p.match(compiler::lex::TokenKind::Comma)) {
            if (p.parseExpression() == nullptr) {
                okExtra = false;
            }
        }
        Type candType;
        const bool okPlace = okExtra && p.match(compiler::lex::TokenKind::RParen) && p.parseType(candType);
        p.silentProbe_     = oldProbe;
        if (okPlace) {
            ne->placementAddr = placeExpr;
            ne->allocType     = std::move(candType);
            return true;
        }
        p.cursor_ = savedPlace;
        return p.parseType(ne->allocType);
    }

    static bool parseNewInitializer(Parser& p, NewExpr* ne)
    {
        if (p.match(compiler::lex::TokenKind::LBracket)) {
            ne->isArray    = true;
            ne->arrayCount = p.parseExpression();
            if ((ne->arrayCount == nullptr) || !p.expect(compiler::lex::TokenKind::RBracket, "]")) {
                return false;
            }
            if (p.match(compiler::lex::TokenKind::LParen)) {
                ne->hasValueInit = true;
                return p.expect(compiler::lex::TokenKind::RParen, ")");
            }
            if (p.match(compiler::lex::TokenKind::LBrace)) {
                ne->hasValueInit = true;
                return parseBraceExprList(p, ne->args);
            }
            return true;
        }
        if (p.match(compiler::lex::TokenKind::LParen)) {
            ne->hasValueInit = p.check(compiler::lex::TokenKind::RParen);
            return parseParenExprList(p, ne->args);
        }
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            // [ISO/IEC 14882:2024 §7.6.2.8] Support scalar and class brace-init in new-expressions.
            ne->hasValueInit = true;
            return parseBraceExprList(p, ne->args);
        }
        return true;
    }

    static Expr* parseNewExpr(Parser& p)
    {
        auto* ne     = p.context_.create<NewExpr>();
        ne->location = p.current().location;
        if (!parseNewPlacementOrType(p, ne) || !parseNewInitializer(p, ne)) {
            return nullptr;
        }
        return ne;
    }

    static Expr* parseDeleteExpr(Parser& p)
    {
        auto* de     = p.context_.create<DeleteExpr>();
        de->location = p.current().location;
        if (p.match(compiler::lex::TokenKind::LBracket)) {
            if (!p.expect(compiler::lex::TokenKind::RBracket, "]")) {
                return nullptr;
            }
            de->isArray = true;
        }
        de->operand = p.parseUnary();
        return (de->operand != nullptr) ? de : nullptr;
    }

    static Expr* parseTypeidExpr(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* tid           = p.context_.create<TypeidExpr>();
        tid->location       = loc;
        const size_t saved  = p.cursor_;
        const bool oldProbe = p.silentProbe_;
        p.silentProbe_      = true;
        Type queryType;
        if (p.parseTypeId(queryType) && p.match(compiler::lex::TokenKind::RParen)) {
            p.silentProbe_ = oldProbe;
            tid->isType    = true;
            tid->queryType = queryType;
            return tid;
        }
        p.silentProbe_ = oldProbe;
        p.cursor_      = saved;
        tid->isType    = false;
        tid->queryExpr = p.parseCommaExpression();
        if ((tid->queryExpr == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        return tid;
    }

    static void skipIllegalTypeDefBraces(Parser& p, const compiler::diag::SourceLocation& loc)
    {
        // [ISO/IEC 14882:2024 §7.6.2.5/2] Types cannot be defined in sizeof/alignof operands.
        p.diagnostics_.emitError(
            compiler::diag::DiagnosticId::TypeMismatch, loc, "type cannot be defined in sizeof or alignof");
        int depth = 0;
        do {
            const compiler::lex::TokenKind tk = p.advance().kind;
            if (tk == compiler::lex::TokenKind::LBrace) {
                ++depth;
            } else if (tk == compiler::lex::TokenKind::RBrace) {
                --depth;
            } else {
                // Non-brace token inside skipped type body.
            }
        } while ((depth > 0) && !p.check(compiler::lex::TokenKind::EndOfFile));
    }

    static bool startsSizeofOrCastType(const Parser& p)
    {
        return isBuiltinTypeToken(p.current().kind) || p.check(compiler::lex::TokenKind::KwStruct)
            || p.check(compiler::lex::TokenKind::KwClass) || p.check(compiler::lex::TokenKind::KwUnion)
            || (p.check(compiler::lex::TokenKind::Identifier)
                && (p.isKnownTypeName(p.current().lexeme)
                    || (p.peekToken(1).kind == compiler::lex::TokenKind::ColonColon)));
    }

    static Expr* parseSizeofPack(Parser& p, const compiler::diag::SourceLocation& loc)
    {
        // [ISO/IEC 14882:2024 §7.6.2.5] Parse sizeof...(Pack) pack-size query.
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "parameter pack name");
            return nullptr;
        }
        const std::string packName = p.advance().lexeme;
        if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        auto* sz       = p.context_.create<SizeofExpr>();
        sz->location   = loc;
        sz->isType     = false;
        sz->isPackSize = true;
        sz->packName   = packName;
        return sz;
    }

    static Expr* parseSizeofExpr(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            return parseSizeofPack(p, loc);
        }
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* sz            = p.context_.create<SizeofExpr>();
        sz->location        = loc;
        const size_t saved  = p.cursor_;
        const bool oldProbe = p.silentProbe_;
        p.silentProbe_      = true;
        Type queryType;
        if (startsSizeofOrCastType(p) && p.parseTypeId(queryType)) {
            if (p.check(compiler::lex::TokenKind::LBrace)) {
                p.silentProbe_ = oldProbe;
                skipIllegalTypeDefBraces(p, loc);
                if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
                    return nullptr;
                }
                sz->isType    = true;
                sz->queryType = queryType;
                return sz;
            }
            if (p.match(compiler::lex::TokenKind::RParen)) {
                p.silentProbe_ = oldProbe;
                sz->isType     = true;
                sz->queryType  = queryType;
                return sz;
            }
        }
        p.silentProbe_ = oldProbe;
        p.cursor_      = saved;
        sz->isType     = false;
        sz->queryExpr  = p.parseCommaExpression();
        if ((sz->queryExpr == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        return sz;
    }

    static Expr* parseAlignofExpr(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* al     = p.context_.create<AlignofExpr>();
        al->location = loc;
        if (!p.parseTypeId(al->queryType)) {
            return nullptr;
        }
        if (p.check(compiler::lex::TokenKind::LBrace)) {
            skipIllegalTypeDefBraces(p, loc);
        }
        return p.expect(compiler::lex::TokenKind::RParen, ")") ? al : nullptr;
    }

    static Expr* parseTypeTraitExpr(Parser& p, const TypeTraitEntry& entry)
    {
        const compiler::diag::SourceLocation loc = p.advance().location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* tt       = p.context_.create<TypeTraitExpr>();
        tt->location   = loc;
        tt->kind       = entry.kind;
        tt->hasRhsType = entry.isBinary;
        if (!p.parseTypeId(tt->lhsType)) {
            return nullptr;
        }
        if (entry.isBinary && (!p.expect(compiler::lex::TokenKind::Comma, ",") || !p.parseTypeId(tt->rhsType))) {
            return nullptr;
        }
        if (entry.isVariadic) {
            while (p.match(compiler::lex::TokenKind::Comma)) {
                Type extraArg;
                if (!p.parseTypeId(extraArg)) {
                    return nullptr;
                }
                if (p.match(compiler::lex::TokenKind::Ellipsis)) {
                    extraArg.isPackExpansion = true;
                }
                tt->extraArgs.push_back(std::move(extraArg));
            }
        }
        return p.expect(compiler::lex::TokenKind::RParen, ")") ? tt : nullptr;
    }

    static Expr* parseBitCastExpr(Parser& p)
    {
        // [ISO/IEC 14882:2024 §22.15.3] Parse __builtin_bit_cast(ToType, fromExpr).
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

    static Expr* parseOffsetofExpr(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.advance().location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* off     = p.context_.create<OffsetofExpr>();
        off->location = loc;
        if (!p.parseTypeId(off->targetType) || !p.expect(compiler::lex::TokenKind::Comma, ",")) {
            return nullptr;
        }
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "member name");
            return nullptr;
        }
        off->memberPath.push_back(p.advance().lexeme);
        while (p.match(compiler::lex::TokenKind::Dot)) {
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "member name");
                return nullptr;
            }
            off->memberPath.push_back(p.advance().lexeme);
        }
        return p.expect(compiler::lex::TokenKind::RParen, ")") ? off : nullptr;
    }

    static Expr* parseVaBuiltinExpr(Parser& p, VaBuiltinKind kind)
    {
        const compiler::diag::SourceLocation loc = p.advance().location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* va     = p.context_.create<BuiltinVaExpr>();
        va->location = loc;
        va->kind     = kind;
        va->listExpr = p.parseAssignment();
        if (va->listExpr == nullptr) {
            return nullptr;
        }
        if ((kind == VaBuiltinKind::Start) || (kind == VaBuiltinKind::Copy)) {
            if (!p.expect(compiler::lex::TokenKind::Comma, ",")) {
                return nullptr;
            }
            va->secondExpr = p.parseAssignment();
            if (va->secondExpr == nullptr) {
                return nullptr;
            }
        } else if (kind == VaBuiltinKind::Arg) {
            if (!p.expect(compiler::lex::TokenKind::Comma, ",") || !p.parseTypeId(va->targetType)) {
                return nullptr;
            }
        } else {
            // End builtin accepts a single argument expression.
        }
        return p.expect(compiler::lex::TokenKind::RParen, ")") ? va : nullptr;
    }

    static Expr* tryParseBuiltinUnary(Parser& p, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            return nullptr;
        }
        const std::string& lex = p.current().lexeme;
        TypeTraitEntry trait {};
        if (lookupTypeTrait(lex, trait)) {
            handled = true;
            return parseTypeTraitExpr(p, trait);
        }
        if (lex == "__builtin_bit_cast") {
            handled = true;
            return parseBitCastExpr(p);
        }
        if (lex == "__builtin_offsetof") {
            handled = true;
            return parseOffsetofExpr(p);
        }
        VaBuiltinKind vaKind = VaBuiltinKind::Start;
        if (isVaBuiltinName(lex, vaKind)) {
            handled = true;
            return parseVaBuiltinExpr(p, vaKind);
        }
        return nullptr;
    }

    static Expr* tryParseCStyleCast(Parser& p, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::LParen)) {
            return nullptr;
        }
        const size_t saved = p.cursor_;
        p.advance();
        const bool maybeType = isBuiltinTypeToken(p.current().kind)
            || (p.check(compiler::lex::TokenKind::Identifier)
                && (p.isKnownTypeName(p.current().lexeme)
                    || (p.peekToken(1).kind == compiler::lex::TokenKind::ColonColon)));
        if (maybeType) {
            const bool oldProbe = p.silentProbe_;
            p.silentProbe_      = true;
            Type targetType;
            const bool matchedCast = p.parseTypeId(targetType) && p.match(compiler::lex::TokenKind::RParen)
                && Parser::canStartUnaryExprAfterCast(p.current().kind);
            p.silentProbe_ = oldProbe;
            if (matchedCast) {
                Expr* inner = p.parseUnary();
                if (inner != nullptr) {
                    handled              = true;
                    auto* castExpr       = p.context_.create<CastExpr>();
                    castExpr->location   = p.tokens_[saved].location;
                    castExpr->kind       = CastKind::CStyle;
                    castExpr->targetType = targetType;
                    castExpr->expr       = inner;
                    return castExpr;
                }
            }
        }
        p.cursor_ = saved;
        return nullptr;
    }

    static bool matchGlobalKeyword(Parser& p, compiler::lex::TokenKind kw)
    {
        if (p.match(kw)) {
            return true;
        }
        if (p.check(compiler::lex::TokenKind::ColonColon) && (p.peekToken(1).kind == kw)) {
            p.advance();
            p.advance();
            return true;
        }
        return false;
    }

    static Expr* tryParseUnaryPrefix(Parser& p, bool& handled)
    {
        if (p.check(compiler::lex::TokenKind::Identifier)
            && ((p.current().lexeme == "__real__") || (p.current().lexeme == "__imag__"))) {
            handled = true;
            p.advance();
            return p.parseUnary();
        }
        if (p.check(compiler::lex::TokenKind::PlusPlus) || p.check(compiler::lex::TokenKind::MinusMinus)) {
            handled                          = true;
            const compiler::lex::Token opTok = p.advance();
            Expr* operand                    = p.parseUnary();
            if (operand == nullptr) {
                return nullptr;
            }
            auto* inc        = p.context_.create<IncDecExpr>();
            inc->location    = opTok.location;
            inc->isIncrement = (opTok.kind == compiler::lex::TokenKind::PlusPlus);
            inc->isPrefix    = true;
            inc->operand     = operand;
            return inc;
        }
        if (p.match(compiler::lex::TokenKind::KwCoAwait)) {
            handled                                  = true;
            const compiler::diag::SourceLocation loc = p.current().location;
            Expr* op                                 = p.parseUnary();
            if (op == nullptr) {
                return nullptr;
            }
            auto* ca     = p.context_.create<CoAwaitExpr>();
            ca->location = loc;
            ca->operand  = op;
            return ca;
        }
        return nullptr;
    }

    static Expr* tryParseUnaryKeywordExpr(Parser& p, bool& handled)
    {
        if (matchGlobalKeyword(p, compiler::lex::TokenKind::KwNew)) {
            handled = true;
            return parseNewExpr(p);
        }
        if (matchGlobalKeyword(p, compiler::lex::TokenKind::KwDelete)) {
            handled = true;
            return parseDeleteExpr(p);
        }
        if (isUnaryOpToken(p.current().kind)) {
            handled                          = true;
            const compiler::lex::Token opTok = p.advance();
            Expr* operand                    = p.parseUnary();
            if (operand == nullptr) {
                return nullptr;
            }
            auto* expr     = p.context_.create<UnaryExpr>();
            expr->location = opTok.location;
            expr->op       = tokenToUnaryOp(opTok.kind);
            expr->operand  = operand;
            return expr;
        }
        if (p.match(compiler::lex::TokenKind::KwTypeid)) {
            handled = true;
            return parseTypeidExpr(p);
        }
        return nullptr;
    }

    static Expr* tryParseUnaryQueryExpr(Parser& p, bool& handled)
    {
        if (p.check(compiler::lex::TokenKind::KwRequires)) {
            handled = true;
            return p.parseRequiresExpr();
        }
        if (p.match(compiler::lex::TokenKind::KwSizeof)) {
            handled = true;
            return parseSizeofExpr(p);
        }
        if (p.match(compiler::lex::TokenKind::KwNoexcept)) {
            // [ISO/IEC 14882:2024 §7.6.2.7] Unevaluated noexcept(expr) unary operator.
            handled                                  = true;
            const compiler::diag::SourceLocation loc = p.tokens_[p.cursor_ - 1u].location;
            if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
                return nullptr;
            }
            auto* nx     = p.context_.create<NoexceptExpr>();
            nx->location = loc;
            nx->operand  = p.parseExpression();
            if ((nx->operand == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
                return nullptr;
            }
            return nx;
        }
        if (p.match(compiler::lex::TokenKind::KwAlignof)) {
            handled = true;
            return parseAlignofExpr(p);
        }
        return nullptr;
    }
};

namespace detail {

Expr* tryParseBuiltinUnary(Parser& p, bool& handled)
{
    return ParserAccess<ParserExprUnaryLocalTag>::tryParseBuiltinUnary(p, handled);
}

Expr* tryParseCStyleCast(Parser& p, bool& handled)
{
    return ParserAccess<ParserExprUnaryLocalTag>::tryParseCStyleCast(p, handled);
}

Expr* tryParseUnaryKeywordExpr(Parser& p, bool& handled)
{
    return ParserAccess<ParserExprUnaryLocalTag>::tryParseUnaryKeywordExpr(p, handled);
}

Expr* tryParseUnaryPrefix(Parser& p, bool& handled)
{
    return ParserAccess<ParserExprUnaryLocalTag>::tryParseUnaryPrefix(p, handled);
}

Expr* tryParseUnaryQueryExpr(Parser& p, bool& handled)
{
    return ParserAccess<ParserExprUnaryLocalTag>::tryParseUnaryQueryExpr(p, handled);
}

bool parseParenExprList(Parser& p, std::vector<Expr*>& outArgs)
{
    return ParserAccess<ParserExprUnaryLocalTag>::parseParenExprList(p, outArgs);
}

Expr* wrapIfPack(Parser& p, Expr* expr)
{
    return ParserAccess<ParserExprUnaryLocalTag>::wrapIfPack(p, expr);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
