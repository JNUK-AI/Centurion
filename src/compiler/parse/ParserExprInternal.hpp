/**
 * @file ParserExprInternal.hpp
 * @brief Internal shared guards, tables, and helpers for split ParserExpr translation units.
 */
#pragma once

#include "ParserInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace compiler::parse {

/// @cond INTERNAL

struct ScopedBoolFlag {
    bool& flag;
    bool saved;
    explicit ScopedBoolFlag(bool& f, bool value)
        : flag(f)
        , saved(f)
    {
        flag = value;
    }
    ScopedBoolFlag(const ScopedBoolFlag&)            = delete;
    ScopedBoolFlag& operator=(const ScopedBoolFlag&) = delete;
    ScopedBoolFlag(ScopedBoolFlag&&)                 = delete;
    ScopedBoolFlag& operator=(ScopedBoolFlag&&)      = delete;
    ~ScopedBoolFlag()
    {
        flag = saved;
    }
};

struct ExprDepthGuard {
    uint32_t& depth;
    explicit ExprDepthGuard(uint32_t& d)
        : depth(d)
    {
        ++depth;
    }
    ExprDepthGuard(const ExprDepthGuard&)            = delete;
    ExprDepthGuard& operator=(const ExprDepthGuard&) = delete;
    ExprDepthGuard(ExprDepthGuard&&)                 = delete;
    ExprDepthGuard& operator=(ExprDepthGuard&&)      = delete;
    ~ExprDepthGuard()
    {
        --depth;
    }
};

struct LambdaTypeScopeGuard {
    std::vector<std::string>& names;
    std::unordered_map<std::string, uint32_t>& counts;
    size_t savedSize;
    LambdaTypeScopeGuard(std::vector<std::string>& n, std::unordered_map<std::string, uint32_t>& c, size_t s)
        : names(n)
        , counts(c)
        , savedSize(s)
    {
    }
    LambdaTypeScopeGuard(const LambdaTypeScopeGuard&)            = delete;
    LambdaTypeScopeGuard& operator=(const LambdaTypeScopeGuard&) = delete;
    LambdaTypeScopeGuard(LambdaTypeScopeGuard&&)                 = delete;
    LambdaTypeScopeGuard& operator=(LambdaTypeScopeGuard&&)      = delete;
    ~LambdaTypeScopeGuard()
    {
        while (names.size() > savedSize) {
            const std::string back = std::move(names.back());
            names.pop_back();
            const decltype((counts).end()) it = counts.find(back);
            if (it == counts.end()) {
                continue;
            }
            if (it->second <= 1u) {
                counts.erase(it);
            } else {
                --it->second;
            }
        }
    }
};

struct FoldOpEntry {
    compiler::lex::TokenKind tok;
    BinaryOp op;
};

struct TypeTraitEntry {
    std::string_view name;
    TypeTraitKind kind;
    bool isBinary;
    bool isVariadic;
};

inline bool isUnaryOpToken(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::Plus) || (kind == compiler::lex::TokenKind::Minus)
        || (kind == compiler::lex::TokenKind::Tilde) || (kind == compiler::lex::TokenKind::Bang)
        || (kind == compiler::lex::TokenKind::Amp) || (kind == compiler::lex::TokenKind::Star);
}

inline UnaryOp tokenToUnaryOp(compiler::lex::TokenKind kind)
{
    switch (kind) {
    case compiler::lex::TokenKind::Plus:
        return UnaryOp::Plus;
    case compiler::lex::TokenKind::Minus:
        return UnaryOp::Negate;
    case compiler::lex::TokenKind::Tilde:
        return UnaryOp::BitNot;
    case compiler::lex::TokenKind::Bang:
        return UnaryOp::LogicalNot;
    case compiler::lex::TokenKind::Amp:
        return UnaryOp::AddressOf;
    default:
        return UnaryOp::Deref;
    }
}

inline bool isNamedCastToken(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::KwStaticCast) || (kind == compiler::lex::TokenKind::KwReinterpretCast)
        || (kind == compiler::lex::TokenKind::KwConstCast) || (kind == compiler::lex::TokenKind::KwDynamicCast);
}

inline bool isFunctionalCastTypeToken(compiler::lex::TokenKind kind)
{
    static constexpr std::array<compiler::lex::TokenKind, 14> kTokens = {
        compiler::lex::TokenKind::KwVoid,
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
    };
    for (const compiler::lex::TokenKind tk : kTokens) {
        if (tk == kind) {
            return true;
        }
    }
    return false;
}

inline bool isVaBuiltinName(const std::string& name, VaBuiltinKind& outKind)
{
    if (name == "__builtin_va_start") {
        outKind = VaBuiltinKind::Start;
        return true;
    }
    if (name == "__builtin_va_end") {
        outKind = VaBuiltinKind::End;
        return true;
    }
    if (name == "__builtin_va_copy") {
        outKind = VaBuiltinKind::Copy;
        return true;
    }
    if (name == "__builtin_va_arg") {
        outKind = VaBuiltinKind::Arg;
        return true;
    }
    return false;
}

inline bool isLambdaSpecToken(compiler::lex::TokenKind kind, compiler::lex::TokenKind next1)
{
    return (kind == compiler::lex::TokenKind::KwMutable) || (kind == compiler::lex::TokenKind::KwStatic)
        || (kind == compiler::lex::TokenKind::KwConstexpr) || (kind == compiler::lex::TokenKind::KwConsteval)
        || (kind == compiler::lex::TokenKind::KwNoexcept)
        || ((kind == compiler::lex::TokenKind::LBracket) && (next1 == compiler::lex::TokenKind::LBracket));
}

inline bool canInvokePostfixExpr(const Expr* expr)
{
    return (dynamic_cast<const IntLiteralExpr*>(expr) == nullptr)
        && (dynamic_cast<const FloatLiteralExpr*>(expr) == nullptr)
        && (dynamic_cast<const BoolLiteralExpr*>(expr) == nullptr)
        && (dynamic_cast<const NullLiteralExpr*>(expr) == nullptr)
        && (dynamic_cast<const StringLiteralExpr*>(expr) == nullptr);
}

inline void populateCallCalleeInfo(CallExpr* call, const Expr* expr)
{
    const auto* ref = dynamic_cast<const DeclRefExpr*>(expr);
    if (ref != nullptr) {
        call->callee = ref->name;
        return;
    }
    const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr);
    if (qref != nullptr) {
        call->callee          = qref->name;
        call->templateArgs    = qref->templateArgs;
        call->hasTemplateArgs = qref->hasTemplateArgs;
        return;
    }
    const auto* mem = dynamic_cast<const MemberExpr*>(expr);
    if (mem != nullptr) {
        call->callee = mem->memberName;
    }
}

inline void applyCharLiteralEncoding(const compiler::lex::Token& tok, IntLiteralExpr* lit)
{
    // [ISO/IEC 14882:2024 §5.13.3] Map literal encoding prefix to its C++23 character type.
    switch (tok.encoding) {
    case compiler::lex::LiteralEncoding::Utf8:
        lit->isUnsigned    = true;
        lit->richType.base = BaseTypeKind::Char8;
        break;
    case compiler::lex::LiteralEncoding::Utf16:
        lit->isUnsigned    = true;
        lit->richType.base = BaseTypeKind::Char16;
        break;
    case compiler::lex::LiteralEncoding::Utf32:
        lit->isUnsigned    = true;
        lit->richType.base = BaseTypeKind::Char32;
        break;
    case compiler::lex::LiteralEncoding::Wide:
        lit->isUnsigned    = false;
        lit->richType.base = BaseTypeKind::Wchar;
        break;
    case compiler::lex::LiteralEncoding::Ordinary:
        lit->isUnsigned    = false;
        lit->richType.base = BaseTypeKind::Int8;
        break;
    default:
        break;
    }
}

inline std::string joinScopeList(const std::vector<std::string>& scopes, const std::string& tail)
{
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
    fullName.append(tail);
    return fullName;
}

inline bool isIntLiteral64Bit(const compiler::lex::Token& tok)
{
    const uint64_t uval = static_cast<uint64_t>(tok.intValue);
    return tok.isLong
        || (!tok.isUnsigned
            && ((tok.intValue > std::numeric_limits<int32_t>::max())
                || (tok.intValue < std::numeric_limits<int32_t>::min())))
        || (tok.isUnsigned && (uval > std::numeric_limits<uint32_t>::max()));
}

inline bool isStdLiteralSuffix(const std::string& suffix)
{
    return (suffix == "s") || (suffix == "sv") || (suffix == "h") || (suffix == "min") || (suffix == "ms")
        || (suffix == "us") || (suffix == "ns") || (suffix == "d") || (suffix == "y") || (suffix == "i")
        || (suffix == "if") || (suffix == "il");
}

template <typename Tag> struct ParserAccess;

namespace detail {

/// @brief Forwarded internal parser helper tryParseBuiltinUnary.
Expr* tryParseBuiltinUnary(Parser& p, bool& handled);
/// @brief Forwarded internal parser helper tryParseCStyleCast.
Expr* tryParseCStyleCast(Parser& p, bool& handled);
/// @brief Forwarded internal parser helper tryParseUnaryKeywordExpr.
Expr* tryParseUnaryKeywordExpr(Parser& p, bool& handled);
/// @brief Forwarded internal parser helper tryParseUnaryPrefix.
Expr* tryParseUnaryPrefix(Parser& p, bool& handled);
/// @brief Forwarded internal parser helper tryParseUnaryQueryExpr.
Expr* tryParseUnaryQueryExpr(Parser& p, bool& handled);
/// @brief Forwarded internal parser helper parseParenExprList.
bool parseParenExprList(Parser& p, std::vector<Expr*>& outArgs);
/// @brief Forwarded internal parser helper wrapIfPack.
Expr* wrapIfPack(Parser& p, Expr* expr);

/// @brief Forwarded internal parser helper parseCallPostfix.
Expr* parseCallPostfix(Parser& p, Expr* expr);
/// @brief Forwarded internal parser helper parseDesignatedInitListBody.
bool parseDesignatedInitListBody(Parser& p, InitListExpr* init);
/// @brief Forwarded internal parser helper parseMemberPostfix.
Expr* parseMemberPostfix(Parser& p, Expr* expr);
/// @brief Forwarded internal parser helper parseNamedCastPrimary.
Expr* parseNamedCastPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseSubscriptPostfix.
Expr* parseSubscriptPostfix(Parser& p, Expr* expr);
/// @brief Forwarded internal parser helper parseAutoDecayPrimary.
Expr* parseAutoDecayPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseCharLiteralPrimary.
Expr* parseCharLiteralPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseDecltypePrimary.
Expr* parseDecltypePrimary(Parser& p);
/// @brief Forwarded internal parser helper parseFloatLiteralPrimary.
Expr* parseFloatLiteralPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseFunctionalCastPrimary.
Expr* parseFunctionalCastPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseIdentifierPrimary.
Expr* parseIdentifierPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseIntLiteralPrimary.
Expr* parseIntLiteralPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseOperatorRefPrimary.
Expr* parseOperatorRefPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseStringLiteralPrimary.
Expr* parseStringLiteralPrimary(Parser& p);

/// @brief Forwarded internal parser helper parseLambdaPrimary.
Expr* parseLambdaPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseParenOrFoldPrimary.
Expr* parseParenOrFoldPrimary(Parser& p);
/// @brief Forwarded internal parser helper parseRequiresItem.
bool parseRequiresItem(Parser& p, RequiresRequirement& item);
/// @brief Forwarded internal parser helper tryParseLiteralPrimary.
Expr* tryParseLiteralPrimary(Parser& p, bool& handled);
/// @brief Forwarded internal parser helper tryParseTypeOrRefPrimary.
Expr* tryParseTypeOrRefPrimary(Parser& p, bool& handled);

} // namespace detail

/// @endcond

} // namespace compiler::parse
