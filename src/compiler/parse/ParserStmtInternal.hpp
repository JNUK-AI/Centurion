/**
 * @file ParserStmtInternal.hpp
 * @brief Internal shared guards, structs, and helpers for split ParserStmt translation units.
 */
#pragma once

#include "ParserInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace compiler::parse {

/// @cond INTERNAL

struct NestingDepthGuard {
    uint32_t& depth;
    explicit NestingDepthGuard(uint32_t& d)
        : depth(d)
    {
        ++depth;
    }
    NestingDepthGuard(const NestingDepthGuard&)            = delete;
    NestingDepthGuard& operator=(const NestingDepthGuard&) = delete;
    NestingDepthGuard(NestingDepthGuard&&)                 = delete;
    NestingDepthGuard& operator=(NestingDepthGuard&&)      = delete;
    ~NestingDepthGuard()
    {
        --depth;
    }
};

struct KnownTypeScopeGuard {
    std::vector<std::string>& names;
    std::unordered_map<std::string, uint32_t>& counts;
    size_t savedSize;
    KnownTypeScopeGuard(std::vector<std::string>& n, std::unordered_map<std::string, uint32_t>& c, size_t s)
        : names(n)
        , counts(c)
        , savedSize(s)
    {
    }
    KnownTypeScopeGuard(const KnownTypeScopeGuard&)            = delete;
    KnownTypeScopeGuard& operator=(const KnownTypeScopeGuard&) = delete;
    KnownTypeScopeGuard(KnownTypeScopeGuard&&)                 = delete;
    KnownTypeScopeGuard& operator=(KnownTypeScopeGuard&&)      = delete;
    ~KnownTypeScopeGuard()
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

struct VarLeadingSpecs {
    bool isStatic { false };
    bool isConstexpr { false };
    bool isConstinit { false };
    bool isThreadLocal { false };
    bool leadingConst { false };
    bool leadingVolatile { false };
    uint64_t alignAsBytes { 0 };
};

inline bool tokenInArray(compiler::lex::TokenKind kind, const compiler::lex::TokenKind* items, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (items[i] == kind) {
            return true;
        }
    }
    return false;
}

inline bool isAlwaysDeclKeyword(compiler::lex::TokenKind kind)
{
    static const std::array<compiler::lex::TokenKind, 12> kKw = { {
        compiler::lex::TokenKind::KwStatic,
        compiler::lex::TokenKind::KwConstexpr,
        compiler::lex::TokenKind::KwConstinit,
        compiler::lex::TokenKind::KwThreadLocal,
        compiler::lex::TokenKind::KwAlignas,
        compiler::lex::TokenKind::KwConst,
        compiler::lex::TokenKind::KwVolatile,
        compiler::lex::TokenKind::KwStruct,
        compiler::lex::TokenKind::KwClass,
        compiler::lex::TokenKind::KwUnion,
        compiler::lex::TokenKind::KwEnum,
        compiler::lex::TokenKind::KwDecltype,
    } };
    return tokenInArray(kind, kKw.data(), kKw.size());
}

inline bool isPrimitiveDeclKeyword(compiler::lex::TokenKind kind)
{
    static const std::array<compiler::lex::TokenKind, 13> kKw = { {
        compiler::lex::TokenKind::KwInt,
        compiler::lex::TokenKind::KwLong,
        compiler::lex::TokenKind::KwShort,
        compiler::lex::TokenKind::KwChar,
        compiler::lex::TokenKind::KwChar8,
        compiler::lex::TokenKind::KwChar16,
        compiler::lex::TokenKind::KwChar32,
        compiler::lex::TokenKind::KwWchar,
        compiler::lex::TokenKind::KwSigned,
        compiler::lex::TokenKind::KwUnsigned,
        compiler::lex::TokenKind::KwBool,
        compiler::lex::TokenKind::KwFloat,
        compiler::lex::TokenKind::KwDouble,
    } };
    return tokenInArray(kind, kKw.data(), kKw.size());
}

inline bool isLocalTagFollowToken(compiler::lex::TokenKind kind)
{
    static const std::array<compiler::lex::TokenKind, 5> kFollow = { {
        compiler::lex::TokenKind::LBrace,
        compiler::lex::TokenKind::Semicolon,
        compiler::lex::TokenKind::Colon,
        compiler::lex::TokenKind::KwFinal,
        compiler::lex::TokenKind::KwAlignas,
    } };
    return tokenInArray(kind, kFollow.data(), kFollow.size());
}

inline bool isPtrOrRefToken(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::Star) || (kind == compiler::lex::TokenKind::Amp)
        || (kind == compiler::lex::TokenKind::AmpAmp);
}

inline bool isVarStorageSpecAfterCv(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::KwConstinit) || (kind == compiler::lex::TokenKind::KwConstexpr)
        || (kind == compiler::lex::TokenKind::KwStatic) || (kind == compiler::lex::TokenKind::KwThreadLocal);
}

inline bool isRangeForStorageToken(const compiler::lex::Token& tok)
{
    return (tok.kind == compiler::lex::TokenKind::KwExtern) || (tok.kind == compiler::lex::TokenKind::KwStatic)
        || (tok.kind == compiler::lex::TokenKind::KwThreadLocal)
        || ((tok.kind == compiler::lex::TokenKind::Identifier) && (tok.lexeme == "register"));
}

inline size_t scanBalancedParensEnd(const std::vector<compiler::lex::Token>& tokens, size_t start)
{
    int depth   = 0;
    size_t scan = start;
    while (scan < tokens.size()) {
        if (tokens[scan].kind == compiler::lex::TokenKind::LParen) {
            ++depth;
        } else if (tokens[scan].kind == compiler::lex::TokenKind::RParen) {
            --depth;
            if (depth == 0) {
                return scan + 1u;
            }
        } else {
            // Non-parenthesis token inside balanced scan.
        }
        ++scan;
    }
    return scan;
}

inline bool isDeclFollowAfterBalancedParens(const std::vector<compiler::lex::Token>& tokens, size_t start)
{
    const size_t scan = scanBalancedParensEnd(tokens, start);
    if (scan >= tokens.size()) {
        return false;
    }
    const compiler::lex::TokenKind k = tokens[scan].kind;
    return (k == compiler::lex::TokenKind::LBracket) || (k == compiler::lex::TokenKind::LParen)
        || (k == compiler::lex::TokenKind::Equal);
}

inline bool isVarSpecLoopStart(const compiler::lex::Token& cur, const compiler::lex::Token& next1)
{
    if ((cur.kind == compiler::lex::TokenKind::KwStatic) || (cur.kind == compiler::lex::TokenKind::KwConstexpr)
        || (cur.kind == compiler::lex::TokenKind::KwConstinit) || (cur.kind == compiler::lex::TokenKind::KwThreadLocal)
        || (cur.kind == compiler::lex::TokenKind::KwAlignas)) {
        return true;
    }
    if ((cur.kind == compiler::lex::TokenKind::Identifier) && (cur.lexeme == "register")) {
        return true;
    }
    if ((cur.kind == compiler::lex::TokenKind::KwConst) || (cur.kind == compiler::lex::TokenKind::KwVolatile)) {
        return isVarStorageSpecAfterCv(next1.kind);
    }
    return false;
}

inline void applyLeadingCvQuals(Type& ty, const VarLeadingSpecs& specs)
{
    if (specs.leadingConst) {
        if (ty.isPointer() || ty.isReference) {
            ty.isPointeeConst = true;
        } else {
            ty.isConst = true;
        }
    }
    if (specs.leadingVolatile) {
        ty.isVolatile = true;
    }
}

template <typename Tag> struct ParserAccess;

namespace detail {

/// @brief Forwarded internal parser helper makeEmptyCompound.
CompoundStmt* makeEmptyCompound(Parser& p, const compiler::diag::SourceLocation& loc);

/// @brief Forwarded internal parser helper parseDoWhileStmt.
Stmt* parseDoWhileStmt(Parser& p);
/// @brief Forwarded internal parser helper parseForStmt.
Stmt* parseForStmt(Parser& p);
/// @brief Forwarded internal parser helper parseIfStmt.
Stmt* parseIfStmt(Parser& p);
/// @brief Forwarded internal parser helper parseSwitchStmt.
Stmt* parseSwitchStmt(Parser& p);
/// @brief Forwarded internal parser helper parseTryStmt.
Stmt* parseTryStmt(Parser& p);
/// @brief Forwarded internal parser helper parseWhileStmt.
Stmt* parseWhileStmt(Parser& p);

/// @brief Forwarded internal parser helper finishVarDecl.
Stmt* finishVarDecl(Parser& p, const compiler::diag::SourceLocation& startLoc, VarDeclStmt* decl,
    const VarLeadingSpecs& specs, const Type& baseVarType);
/// @brief Forwarded internal parser helper isStructuredBindingStart.
bool isStructuredBindingStart(Parser& p);
/// @brief Forwarded internal parser helper parseAsmOperandsSection.
bool parseAsmOperandsSection(Parser& p, AsmStmt* stmt, std::vector<std::pair<std::string, size_t>>& namedOperands);
/// @brief Forwarded internal parser helper parseBindingInit.
bool parseBindingInit(Parser& p, StructuredBindingStmt* sb);
/// @brief Forwarded internal parser helper parseSimpleBraceInitValues.
bool parseSimpleBraceInitValues(Parser& p, VarDeclStmt* decl, bool allowPack);
/// @brief Forwarded internal parser helper stepVarLeadingSpec.
bool stepVarLeadingSpec(Parser& p, VarLeadingSpecs& specs);

} // namespace detail

/// @endcond

} // namespace compiler::parse
