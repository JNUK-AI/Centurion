/**
 * @file ParserDeclAttr.cpp
 * @brief C++23 parameters, attributes, alignas, decltype, and built-in/named type specifiers.
 */
#include "ParserDeclInternal.hpp"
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

struct ParserDeclAttrLocalTag { };

void applyLeadingDeclSpecFlag(DeclSpecFlags& flags, compiler::lex::TokenKind kind)
{
    if (kind == compiler::lex::TokenKind::KwSigned) {
        flags.sawSigned = true;
    } else if (kind == compiler::lex::TokenKind::KwUnsigned) {
        flags.sawUnsigned = true;
    } else if (kind == compiler::lex::TokenKind::KwShort) {
        flags.sawShort = true;
    } else if (kind == compiler::lex::TokenKind::KwLong) {
        ++flags.longCount;
    } else if (kind == compiler::lex::TokenKind::KwInt) {
        flags.sawInt = true;
    } else if (kind == compiler::lex::TokenKind::KwChar) {
        flags.sawChar = true;
    } else if (kind == compiler::lex::TokenKind::KwChar8) {
        flags.sawChar8 = true;
    } else if (kind == compiler::lex::TokenKind::KwChar16) {
        flags.sawChar16 = true;
    } else if (kind == compiler::lex::TokenKind::KwChar32) {
        flags.sawChar32 = true;
    } else {
        // Handled by applyExtendedBuiltinFlag.
    }
}

void applyExtendedBuiltinFlag(DeclSpecFlags& flags, const compiler::lex::Token& tok)
{
    if (tok.kind == compiler::lex::TokenKind::KwWchar) {
        flags.sawWchar = true;
        return;
    }
    if (tok.kind == compiler::lex::TokenKind::KwBool) {
        flags.sawBool = true;
        return;
    }
    if (tok.kind == compiler::lex::TokenKind::KwFloat) {
        flags.sawFloat = true;
        return;
    }
    if (tok.kind == compiler::lex::TokenKind::KwDouble) {
        flags.sawDouble = true;
        return;
    }
    if (tok.kind == compiler::lex::TokenKind::KwVoid) {
        flags.sawVoid = true;
        return;
    }
    const bool isI128 = (tok.kind == compiler::lex::TokenKind::Identifier)
        && ((tok.lexeme == "__int128") || (tok.lexeme == "__int128_t") || (tok.lexeme == "__uint128_t"));
    if (isI128) {
        flags.sawInt128 = true;
        if (tok.lexeme == "__uint128_t") {
            flags.sawUnsigned = true;
        }
    }
}

bool resolveBuiltinScalarType(ASTContext& ctx, const DeclSpecFlags& f, Type& outType, QualType& outQt)
{
    if (f.sawVoid) {
        outType.base = BaseTypeKind::Void;
        outQt        = ctx.types().getBuiltin(BuiltinTypeKind::Void);
        return true;
    }
    if (f.sawBool) {
        outType.base = BaseTypeKind::Bool;
        outQt        = ctx.types().getBuiltin(BuiltinTypeKind::Bool);
        return true;
    }
    if (f.sawFloat) {
        outType.base = BaseTypeKind::Float32;
        outQt        = ctx.types().getBuiltin(BuiltinTypeKind::Float32);
        return true;
    }
    if (f.sawDouble) {
        const bool isLd = f.longCount > 0;
        outType.base    = isLd ? BaseTypeKind::LongDouble : BaseTypeKind::Float64;
        outQt           = ctx.types().getBuiltin(isLd ? BuiltinTypeKind::LongDouble : BuiltinTypeKind::Float64);
        return true;
    }
    return false;
}

bool resolveBuiltinCharType(ASTContext& ctx, const DeclSpecFlags& f, Type& outType, QualType& outQt)
{
    if (f.sawChar8) {
        outType.base = BaseTypeKind::Char8;
        outQt        = ctx.types().getBuiltin(BuiltinTypeKind::Char8);
        return true;
    }
    if (f.sawChar16) {
        outType.base = BaseTypeKind::Char16;
        outQt        = ctx.types().getBuiltin(BuiltinTypeKind::Char16);
        return true;
    }
    if (f.sawChar32) {
        outType.base = BaseTypeKind::Char32;
        outQt        = ctx.types().getBuiltin(BuiltinTypeKind::Char32);
        return true;
    }
    if (f.sawWchar) {
        outType.base = BaseTypeKind::Wchar;
        outQt        = ctx.types().getBuiltin(BuiltinTypeKind::Wchar);
        return true;
    }
    if (f.sawChar) {
        outType.base       = f.sawUnsigned ? BaseTypeKind::UInt8 : BaseTypeKind::Int8;
        BuiltinTypeKind bk = BuiltinTypeKind::Char;
        if (f.sawUnsigned) {
            bk = BuiltinTypeKind::UnsignedChar;
        } else if (f.sawSigned) {
            bk = BuiltinTypeKind::SignedChar;
        } else {
            // Plain char keeps BuiltinTypeKind::Char.
        }
        outQt = ctx.types().getBuiltin(bk);
        return true;
    }
    return false;
}

bool resolveBuiltinLongType(ASTContext& ctx, const DeclSpecFlags& f, Type& outType, QualType& outQt)
{
    outType.base       = f.sawUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
    outType.isLongLong = (f.longCount >= 2);
    BuiltinTypeKind bk = BuiltinTypeKind::Long;
    if (outType.isLongLong) {
        bk = f.sawUnsigned ? BuiltinTypeKind::ULongLong : BuiltinTypeKind::LongLong;
    } else if (f.sawUnsigned) {
        bk = BuiltinTypeKind::ULong;
    } else {
        // Signed single long keeps BuiltinTypeKind::Long.
    }
    outQt = ctx.types().getBuiltin(bk);
    return true;
}

bool resolveBuiltinShortOrInt128(ASTContext& ctx, const DeclSpecFlags& f, Type& outType, QualType& outQt)
{
    if (f.sawShort) {
        outType.base = f.sawUnsigned ? BaseTypeKind::UInt16 : BaseTypeKind::Int16;
        outQt        = ctx.types().getBuiltin(f.sawUnsigned ? BuiltinTypeKind::UShort : BuiltinTypeKind::Short);
        return true;
    }
    if (f.sawInt128) {
        outType.base             = f.sawUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
        outType.isLongLong       = true;
        const BuiltinTypeKind bk = f.sawUnsigned ? BuiltinTypeKind::ULongLong : BuiltinTypeKind::LongLong;
        outQt                    = ctx.types().getBuiltin(bk);
        return true;
    }
    return false;
}

bool resolveBuiltinIntType(ASTContext& ctx, const DeclSpecFlags& f, Type& outType, QualType& outQt)
{
    if (resolveBuiltinShortOrInt128(ctx, f, outType, outQt)) {
        return true;
    }
    if (f.longCount > 0) {
        return resolveBuiltinLongType(ctx, f, outType, outQt);
    }
    if (f.sawSigned || f.sawUnsigned || f.sawInt) {
        outType.base = f.sawUnsigned ? BaseTypeKind::UInt32 : BaseTypeKind::Int32;
        outQt        = ctx.types().getBuiltin(f.sawUnsigned ? BuiltinTypeKind::UInt : BuiltinTypeKind::Int);
        return true;
    }
    return false;
}

/**
 * @brief Return true when lexeme names GNU or standard no_stack_protector attribute.
 * @param lexeme Attribute identifier lexeme.
 * @return True for no_stack_protector or __no_stack_protector__.
 * @satisfies REQ-CPP23-9.12-01-L03
 */
bool isNoStackProtectorAttr(const std::string& lexeme)
{
    return (lexeme == "no_stack_protector") || (lexeme == "__no_stack_protector__");
}

/**
 * @brief Return true when lexeme names GNU visibility attribute.
 * @param lexeme Attribute identifier lexeme.
 * @return True for visibility or __visibility__.
 * @satisfies REQ-ARCH-VIS-01-L04
 */
bool isVisibilityAttrName(const std::string& lexeme)
{
    return (lexeme == "visibility") || (lexeme == "__visibility__");
}

/**
 * @brief Decode a visibility attribute string literal into pendingVisibility_ state.
 * @param raw Quoted or unquoted string literal lexeme.
 * @return 2 for hidden, 1 for default, or -1 for unsupported values.
 * @satisfies REQ-ARCH-VIS-01-L04
 */
int8_t decodeVisibilityLiteral(std::string_view raw)
{
    if ((raw.size() >= 2u) && (raw.front() == '"') && (raw.back() == '"')) {
        raw = raw.substr(1u, raw.size() - 2u);
    }
    if (raw == "hidden") {
        return static_cast<int8_t>(2);
    }
    if (raw == "default") {
        return static_cast<int8_t>(1);
    }
    return static_cast<int8_t>(-1);
}

void applyGnuAttrToken(const std::string& lexeme, bool& outPacked, bool* outWeak, bool* outNoReturn)
{
    if (lexeme == "packed") {
        outPacked = true;
    } else if (((lexeme == "weak") || (lexeme == "__weak__")) && (outWeak != nullptr)) {
        *outWeak = true;
    } else if (((lexeme == "noreturn") || (lexeme == "__noreturn__")) && (outNoReturn != nullptr)) {
        *outNoReturn = true;
    } else {
        // Unhandled GNU attribute identifier is ignored.
    }
}

void applyOptionalStdAttrFlag(bool* flag)
{
    if (flag != nullptr) {
        *flag = true;
    }
}

void applyStdAttrIdentifier(const std::string& lexeme, bool& sawAssume, const StdAttrTargets& targets)
{
    if (lexeme == "assume") {
        sawAssume = true;
    } else if (lexeme == "packed") {
        applyOptionalStdAttrFlag(targets.outPacked);
    } else if (lexeme == "no_unique_address") {
        applyOptionalStdAttrFlag(targets.outNoUniqueAddress);
    } else if ((lexeme == "noreturn") || (lexeme == "_Noreturn")) {
        applyOptionalStdAttrFlag(targets.outNoReturn);
    } else if (lexeme == "nodiscard") {
        applyOptionalStdAttrFlag(targets.outNoDiscard);
    } else if (lexeme == "deprecated") {
        applyOptionalStdAttrFlag(targets.outDeprecated);
    } else {
        // Unhandled standard attribute identifier is ignored.
    }
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclAttrLocalTag> {

    /**
     * @brief Parse visibility("hidden"|"default") argument and update pendingVisibility_.
     * @param p Active parser state positioned right after the visibility identifier.
     * @param parenDepth Active GNU attribute parenthesis depth, or nullptr for standard attributes.
     * @satisfies REQ-ARCH-VIS-01-L04
     */
    static void parseVisibilityAttrArg(Parser& p, int* parenDepth)
    {
        if (p.peekToken(1).kind != compiler::lex::TokenKind::LParen) {
            return;
        }
        p.advance();
        p.advance();
        if (parenDepth != nullptr) {
            ++(*parenDepth);
        }
        if (p.check(compiler::lex::TokenKind::StringLiteral)) {
            const int8_t vis = decodeVisibilityLiteral(p.current().lexeme);
            if (vis > 0) {
                p.pendingVisibility_ = vis;
            } else {
                p.reportError(
                    compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "hidden or default visibility");
            }
        } else {
            p.reportError(
                compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "visibility string literal");
        }
    }

    static void consumeGnuAttributes(Parser& p, bool& outPacked, bool* outWeak, bool* outNoReturn)
    {
        if (!p.match(compiler::lex::TokenKind::LParen) || !p.match(compiler::lex::TokenKind::LParen)) {
            return;
        }
        int parenDepth = 2;
        while ((parenDepth > 0) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            if (p.check(compiler::lex::TokenKind::LParen)) {
                ++parenDepth;
            } else if (p.check(compiler::lex::TokenKind::RParen)) {
                --parenDepth;
            } else if (p.check(compiler::lex::TokenKind::Identifier)) {
                if (isNoStackProtectorAttr(p.current().lexeme)) {
                    p.pendingNoStackProtector_ = true;
                } else if (isVisibilityAttrName(p.current().lexeme)) {
                    parseVisibilityAttrArg(p, &parenDepth);
                } else {
                    // Handled below by applyGnuAttrToken.
                }
                applyGnuAttrToken(p.current().lexeme, outPacked, outWeak, outNoReturn);
            } else {
                // Non-identifier token inside GNU attribute list.
            }
            p.advance();
        }
    }

    static void consumeStdAttributes(Parser& p, const StdAttrTargets& targets)
    {
        p.advance();
        p.advance();
        int parenDepth   = 0;
        int bracketDepth = 0;
        bool sawAssume   = false;
        while (!p.check(compiler::lex::TokenKind::EndOfFile)) {
            if (p.check(compiler::lex::TokenKind::LParen)) {
                ++parenDepth;
            } else if (p.check(compiler::lex::TokenKind::RParen)) {
                parenDepth -= (parenDepth > 0) ? 1 : 0;
            } else if (p.check(compiler::lex::TokenKind::LBracket)) {
                ++bracketDepth;
            } else if (p.check(compiler::lex::TokenKind::RBracket)) {
                if (bracketDepth > 0) {
                    --bracketDepth;
                } else if ((parenDepth == 0) && (p.peekToken(1).kind == compiler::lex::TokenKind::RBracket)) {
                    break;
                } else {
                    // Single closing bracket inside attribute argument.
                }
            } else if ((parenDepth == 0) && (bracketDepth == 0)) {
                handleTopLevelStdAttrToken(p, sawAssume, targets);
            } else if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "packed")) {
                applyOptionalStdAttrFlag(targets.outPacked);
            } else {
                // Non-top-level attribute token ignored.
            }
            p.advance();
        }
        p.match(compiler::lex::TokenKind::RBracket);
        p.match(compiler::lex::TokenKind::RBracket);
    }

    static void handleTopLevelStdAttrToken(Parser& p, bool& sawAssume, const StdAttrTargets& targets)
    {
        if (p.check(compiler::lex::TokenKind::Identifier)) {
            if (isNoStackProtectorAttr(p.current().lexeme)) {
                p.pendingNoStackProtector_ = true;
            } else if (isVisibilityAttrName(p.current().lexeme)) {
                parseVisibilityAttrArg(p, nullptr);
            } else {
                // Handled below by applyStdAttrIdentifier.
            }
            applyStdAttrIdentifier(p.current().lexeme, sawAssume, targets);
        } else if (p.check(compiler::lex::TokenKind::Comma)) {
            sawAssume = false;
        } else if (sawAssume && p.check(compiler::lex::TokenKind::Ellipsis)) {
            // [ISO/IEC 14882:2024 §9.12.3] Reject pack expansion on [[assume(...)]] attributes.
            p.reportError(
                compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "non-pack assume attribute");
        } else {
            // Non-identifier attribute delimiter token.
        }
    }

    static bool isDecltypeOrTypeofStart(const Parser& p)
    {
        return p.check(compiler::lex::TokenKind::KwDecltype)
            || (p.check(compiler::lex::TokenKind::Identifier)
                && ((p.current().lexeme == "__typeof") || (p.current().lexeme == "__typeof__")
                    || (p.current().lexeme == "typeof")));
    }

    static bool parseDecltypeSpecifier(Parser& p, Type& outType, QualType& qt)
    {
        if (!p.match(compiler::lex::TokenKind::KwDecltype) && !p.check(compiler::lex::TokenKind::LParen)) {
            p.advance();
        }
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::KwAuto)) {
            if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
                return false;
            }
            outType.base = BaseTypeKind::Auto;
            qt           = p.context_.types().getAutoType(true);
            return true;
        }
        const bool startsWithParen = p.check(compiler::lex::TokenKind::LParen);
        Expr* expr                 = p.parseCommaExpression();
        const bool endsWithParen
            = (p.cursor_ > 0u) && (p.tokens_[p.cursor_ - 1u].kind == compiler::lex::TokenKind::RParen);
        if ((expr == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return false;
        }
        if (dynamic_cast<NullLiteralExpr*>(expr) != nullptr) {
            outType.base = BaseTypeKind::NullPtr;
            qt           = p.context_.types().getBuiltin(BuiltinTypeKind::NullPtr);
            return true;
        }
        outType.base                    = BaseTypeKind::Int64;
        outType.decltypeExpr            = expr;
        outType.isDecltypeParenthesized = startsWithParen && endsWithParen
            && ((dynamic_cast<const DeclRefExpr*>(expr) != nullptr)
                || (dynamic_cast<const QualifiedRefExpr*>(expr) != nullptr)
                || (dynamic_cast<const MemberExpr*>(expr) != nullptr));
        qt = p.context_.types().getDecltypeType("expr", p.context_.types().getBuiltin(BuiltinTypeKind::Long));
        const bool hasMemberType = p.check(compiler::lex::TokenKind::ColonColon)
            && ((p.cursor_ + 1u) < p.tokens_.size())
            && (((p.tokens_[p.cursor_ + 1u].kind == compiler::lex::TokenKind::Identifier)
                    && (p.tokens_[p.cursor_ + 1u].lexeme != "operator"))
                || (p.tokens_[p.cursor_ + 1u].kind == compiler::lex::TokenKind::KwTemplate));
        if (hasMemberType) {
            p.advance();
            p.match(compiler::lex::TokenKind::KwTemplate);
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "member type name");
                return false;
            }
            outType.memberTypeName = p.advance().lexeme;
        }
        return true;
    }

    static void assignQualifiedRecordType(Parser& p, Type& outType, const std::vector<std::string>& scopes,
        std::vector<std::vector<Type>>& scopeArgs, const std::vector<bool>& scopeHasArgs, const std::string& name,
        std::vector<Type>& tArgs, bool hasArgs)
    {
        std::string full = joinScopes(scopes, "");
        if (!hasArgs && tArgs.empty() && !scopeArgs.empty()
            && (!scopeArgs.back().empty() || (!scopeHasArgs.empty() && static_cast<bool>(scopeHasArgs.back())))) {
            outType.structName      = full;
            outType.templateArgs    = std::move(scopeArgs.back());
            outType.hasTemplateArgs = true;
            outType.memberTypeName  = name;
            return;
        }
        full = joinScopes(scopes, name);
        if (scopes.empty()) {
            using RevIter = decltype((p.localTypeScopes_).rbegin());
            for (RevIter it = p.localTypeScopes_.rbegin(); it != p.localTypeScopes_.rend(); ++it) {
                const decltype((*it).end()) lit = it->find(name);
                if (lit != it->end()) {
                    full = lit->second;
                    break;
                }
            }
        }
        outType.structName      = full;
        outType.templateArgs    = std::move(tArgs);
        outType.hasTemplateArgs = hasArgs;
    }

    static QualType internQualifiedRecordType(Parser& p, const Type& outType, bool isEnum)
    {
        if (isEnum) {
            return p.context_.types().getEnumType(outType.structName);
        }
        if (outType.hasTemplateArgs || !outType.templateArgs.empty() || !outType.memberTypeName.empty()) {
            std::vector<QualType> qArgs;
            qArgs.reserve(outType.templateArgs.size());
            for (const Type& arg : outType.templateArgs) {
                qArgs.push_back(p.context_.types().internLegacyType(arg));
            }
            return p.context_.types().getTemplateSpecType(
                outType.structName, std::move(qArgs), outType.memberTypeName, outType.hasTemplateArgs);
        }
        return p.context_.types().getRecordType(outType.structName);
    }

    static bool parseElaboratedTagType(Parser& p, compiler::lex::TokenKind tagKind, Type& outType, QualType& qt)
    {
        // [ISO/IEC 14882:2024 §6.5.5 / §9.2.9.4] Qualified and template elaborated type specifiers.
        if (!p.check(compiler::lex::TokenKind::Identifier) && !p.check(compiler::lex::TokenKind::ColonColon)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedType, p.current().location, p.current().lexeme);
            return false;
        }
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::vector<bool> scopeHasArgs;
        std::string name;
        std::vector<Type> tArgs;
        bool hasArgs = false;
        if (!p.parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
            return false;
        }
        const bool isEnum = (tagKind == compiler::lex::TokenKind::KwEnum);
        outType.base      = isEnum ? BaseTypeKind::Enum : BaseTypeKind::Struct;
        outType.elaboratedTag
            = static_cast<uint8_t>(isEnum ? 3u : ((tagKind == compiler::lex::TokenKind::KwUnion) ? 2u : 1u));
        assignQualifiedRecordType(p, outType, scopes, scopeArgs, scopeHasArgs, name, tArgs, hasArgs);
        qt = internQualifiedRecordType(p, outType, isEnum);
        return true;
    }

    static bool tryParseConceptAutoType(
        Parser& p, Type& outType, QualType& qt, Expr** outPlaceholderConstraint, bool& matched)
    {
        const bool startsId = p.check(compiler::lex::TokenKind::Identifier)
            || (p.check(compiler::lex::TokenKind::ColonColon)
                && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier));
        if (!startsId) {
            return true;
        }
        const size_t saved             = p.cursor_;
        const bool savedPendingGreater = p.pendingRightAngle_;
        const bool oldProbe            = p.silentProbe_;
        p.silentProbe_                 = true;
        std::vector<std::string> cScopes;
        std::vector<std::vector<Type>> cScopeArgs;
        std::string cName;
        std::vector<Type> cArgs;
        const compiler::diag::SourceLocation cLoc = p.current().location;
        if (p.parseQualifiedName(cScopes, cScopeArgs, cName, cArgs) && p.check(compiler::lex::TokenKind::KwAuto)) {
            const std::string cFull = joinScopes(cScopes, cName);
            if (p.isKnownConceptName(cName) || p.isKnownConceptName(cFull)) {
                p.advance();
                matched      = true;
                outType.base = BaseTypeKind::Auto;
                qt           = p.context_.types().getAutoType(false);
                if (outPlaceholderConstraint != nullptr) {
                    auto* qref                = p.context_.create<QualifiedRefExpr>();
                    qref->location            = cLoc;
                    qref->scopes              = std::move(cScopes);
                    qref->scopeTemplateArgs   = std::move(cScopeArgs);
                    qref->name                = std::move(cName);
                    qref->templateArgs        = std::move(cArgs);
                    *outPlaceholderConstraint = qref;
                }
            }
        }
        p.silentProbe_ = oldProbe;
        if (!matched) {
            p.cursor_            = saved;
            p.pendingRightAngle_ = savedPendingGreater;
        }
        return true;
    }

    static bool parseBuiltinOrNamedType(
        Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt, Expr** outPlaceholderConstraint)
    {
        // [basic.lookup] Prefer declared integer aliases to fallback extension spellings.
        // @satisfies REQ-CPP23-7-01-L29
        while (isBuiltinSpecStart(p.current()) && !p.isKnownTypeName(p.current().lexeme)) {
            applyLeadingDeclSpecFlag(flags, p.current().kind);
            applyExtendedBuiltinFlag(flags, p.current());
            p.advance();
        }
        if (resolveBuiltinScalarType(p.context_, flags, outType, qt)
            || resolveBuiltinCharType(p.context_, flags, outType, qt)
            || resolveBuiltinIntType(p.context_, flags, outType, qt)) {
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwAuto)) {
            outType.base = BaseTypeKind::Auto;
            qt           = p.context_.types().getAutoType(false);
            return true;
        }
        bool matchedConcept = false;
        tryParseConceptAutoType(p, outType, qt, outPlaceholderConstraint, matchedConcept);
        if (matchedConcept) {
            return true;
        }
        return parseNamedBaseType(p, flags, outType, qt);
    }

    static bool parseNamedBaseType(Parser& p, const DeclSpecFlags& flags, Type& outType, QualType& qt)
    {
        const bool isNamedStart = (p.check(compiler::lex::TokenKind::Identifier)
                                      && (flags.sawTypename || p.insideTemplateHeader_
                                          || (p.peekToken(1).kind == compiler::lex::TokenKind::ColonColon)
                                          || p.isKnownTypeName(p.current().lexeme)))
            || (p.check(compiler::lex::TokenKind::ColonColon)
                && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier));
        if (!isNamedStart) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedType, p.current().location, p.current().lexeme);
            return false;
        }
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::vector<bool> scopeHasArgs;
        std::string name;
        std::vector<Type> tArgs;
        bool hasArgs = false;
        if (!p.parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
            return false;
        }
        outType.base = BaseTypeKind::Struct;
        assignQualifiedRecordType(p, outType, scopes, scopeArgs, scopeHasArgs, name, tArgs, hasArgs);
        qt = internQualifiedRecordType(p, outType, false);
        return true;
    }

    static void parseTrailingTypePtrsAndRefs(Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt)
    {
        while (p.check(compiler::lex::TokenKind::KwConst) || p.check(compiler::lex::TokenKind::KwVolatile)) {
            if (p.match(compiler::lex::TokenKind::KwConst)) {
                flags.sawConst = true;
            } else if (p.match(compiler::lex::TokenKind::KwVolatile)) {
                flags.sawVolatile = true;
            } else {
                // No action required.
            }
        }
        qt.quals = CVQualifiers { flags.sawConst, flags.sawVolatile };
        while (p.match(compiler::lex::TokenKind::Star)) {
            consumePointerLayer(p, flags, outType, qt);
        }
        const bool sawRvalueRef = p.match(compiler::lex::TokenKind::AmpAmp);
        if (sawRvalueRef || p.match(compiler::lex::TokenKind::Amp)) {
            if (outType.pointerDepth == 0) {
                outType.isPointeeConst    = flags.sawConst;
                outType.isPointeeVolatile = flags.sawVolatile;
                flags.sawConst            = false;
                flags.sawVolatile         = false;
            }
            outType.isReference = true;
            outType.isRvalueRef = sawRvalueRef;

            qt = sawRvalueRef ? p.context_.types().getRValueRefTo(qt) : p.context_.types().getLValueRefTo(qt);
        }
        outType.isConst       = flags.sawConst;
        outType.isVolatile    = flags.sawVolatile;
        outType.canonicalType = qt;
    }

    static void consumePointerLayer(Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt)
    {
        if (outType.pointerDepth == 0) {
            outType.isPointeeConst    = flags.sawConst;
            outType.isPointeeVolatile = flags.sawVolatile;
            flags.sawConst            = false;
            flags.sawVolatile         = false;
        }
        qt = p.context_.types().getPointerTo(qt);
        ++outType.pointerDepth;
        bool ptrConst    = false;
        bool ptrVolatile = false;
        while (p.check(compiler::lex::TokenKind::KwConst) || p.check(compiler::lex::TokenKind::KwVolatile)
            || (p.check(compiler::lex::TokenKind::Identifier)
                && ((p.current().lexeme == "__restrict") || (p.current().lexeme == "__restrict__")
                    || (p.current().lexeme == "restrict")))) {
            if (p.match(compiler::lex::TokenKind::KwConst)) {
                flags.sawConst = true;
                ptrConst       = true;
            } else if (p.match(compiler::lex::TokenKind::KwVolatile)) {
                flags.sawVolatile = true;
                ptrVolatile       = true;
            } else {
                p.advance();
            }
        }
        qt.quals = CVQualifiers { ptrConst, ptrVolatile };
    }
};

namespace detail {

void consumeGnuAttributes(Parser& p, bool& outPacked, bool* outWeak, bool* outNoReturn)
{
    ParserAccess<ParserDeclAttrLocalTag>::consumeGnuAttributes(p, outPacked, outWeak, outNoReturn);
}

void consumeStdAttributes(Parser& p, const StdAttrTargets& targets)
{
    ParserAccess<ParserDeclAttrLocalTag>::consumeStdAttributes(p, targets);
}

bool isDecltypeOrTypeofStart(const Parser& p)
{
    return ParserAccess<ParserDeclAttrLocalTag>::isDecltypeOrTypeofStart(p);
}

bool parseBuiltinOrNamedType(
    Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt, Expr** outPlaceholderConstraint)
{
    return ParserAccess<ParserDeclAttrLocalTag>::parseBuiltinOrNamedType(
        p, flags, outType, qt, outPlaceholderConstraint);
}

bool parseDecltypeSpecifier(Parser& p, Type& outType, QualType& qt)
{
    return ParserAccess<ParserDeclAttrLocalTag>::parseDecltypeSpecifier(p, outType, qt);
}

bool parseElaboratedTagType(Parser& p, compiler::lex::TokenKind tagKind, Type& outType, QualType& qt)
{
    return ParserAccess<ParserDeclAttrLocalTag>::parseElaboratedTagType(p, tagKind, outType, qt);
}

void parseTrailingTypePtrsAndRefs(Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt)
{
    ParserAccess<ParserDeclAttrLocalTag>::parseTrailingTypePtrsAndRefs(p, flags, outType, qt);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
