/**
 * @file ParserInternal.hpp
 * @brief Internal shared helper declarations for split Parser translation units.
 */
#pragma once

#include "compiler/lex/Token.hpp"
#include "compiler/parse/AST.hpp"
#include "compiler/parse/Parser.hpp"

#include <array>
#include <cstdint>

namespace compiler::parse {

/// @cond INTERNAL

/**
 * @brief Parsed attribute flags attached to a top-level declaration.
 */
struct TopLevelAttrs {
    bool isWeak { false }; ///< Weak symbol linkage attribute.
    bool isNoReturn { false }; ///< Noreturn function attribute.
    bool isNoDiscard { false }; ///< Nodiscard function attribute.
    bool isDeprecated { false }; ///< Deprecated entity attribute.
};

/**
 * @brief Leading declaration specifiers collected before a top-level entity.
 */
struct LeadingDeclSpecs {
    LinkageKind linkage { LinkageKind::CPlusPlus }; ///< Active language linkage.
    bool isStatic { false }; ///< Static storage duration flag.
    bool isInline { false }; ///< Inline specifier flag.
    bool isExtern { false }; ///< Extern storage duration flag.
    bool isConstexpr { false }; ///< Constexpr specifier flag.
    bool isConsteval { false }; ///< Consteval specifier flag.
    bool isConstinit { false }; ///< Constinit specifier flag.
    bool isThreadLocal { false }; ///< Thread-local storage flag.
    bool leadingConst { false }; ///< Leading const qualifier flag.
    bool leadingVolatile { false }; ///< Leading volatile qualifier flag.
    uint64_t leadingAlign { 0 }; ///< Leading alignas byte count.
    Expr* leadingAlignExpr { nullptr }; ///< Unevaluated alignas expression operand.
};

template <typename Tag> struct ParserAccess;

/// @endcond

namespace detail {

/// @cond INTERNAL

/**
 * @brief Attempt to parse module, import, export, namespace, template, using, typedef, or static_assert headers.
 * @param p Active parser instance.
 * @param tu Output translation unit.
 * @param defaultLinkage Enclosing linkage specification.
 * @param handled Set to true when a leading header was consumed.
 * @return True on success or when not matched.
 */
bool tryParseLeadingHeader(Parser& p, TranslationUnit* tu, LinkageKind defaultLinkage, bool& handled);

/**
 * @brief Attempt to parse extern linkage, enum, tag definition, or leading specifier loops.
 * @param p Active parser instance.
 * @param tu Output translation unit.
 * @param specs Accumulated leading declaration specifiers.
 * @param attrs Accumulated top-level attribute flags.
 * @param handled Set to true when a top-level body form was consumed.
 * @return True on success or when not matched.
 */
bool tryParseTopLevelBody(Parser& p, TranslationUnit* tu, LeadingDeclSpecs& specs, TopLevelAttrs& attrs, bool& handled);

/**
 * @brief Attempt to parse a static anonymous union or out-of-line constructor/destructor.
 * @param p Active parser instance.
 * @param tu Output translation unit.
 * @param specs Accumulated leading declaration specifiers.
 * @param handled Set to true when handled.
 * @return True on success or when not matched.
 */
bool tryParseStaticAnonUnionOrCtor(Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, bool& handled);

/**
 * @brief Parse a top-level function or global variable using collected specifiers and attributes.
 * @param p Active parser instance.
 * @param tu Output translation unit.
 * @param specs Accumulated leading declaration specifiers.
 * @param attrs Accumulated top-level attribute flags.
 * @return True on success.
 */
bool parseDeclWithSpecs(Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, const TopLevelAttrs& attrs);

/// @endcond

/**
 * @brief Check if a token kind starts a built-in C++ type specifier or cv-qualifier.
 * @param kind TokenKind to inspect.
 * @return True if token can begin a type specifier.
 * @satisfies REQ-CPP23-7-01-L28
 */
inline bool isBuiltinTypeToken(compiler::lex::TokenKind kind)
{
    static constexpr std::array<compiler::lex::TokenKind, 22> kBuiltinTypeTokens = { {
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
        compiler::lex::TokenKind::KwVoid,
        compiler::lex::TokenKind::KwConst,
        compiler::lex::TokenKind::KwVolatile,
        compiler::lex::TokenKind::KwStruct,
        compiler::lex::TokenKind::KwClass,
        compiler::lex::TokenKind::KwUnion,
        compiler::lex::TokenKind::KwEnum,
        compiler::lex::TokenKind::KwTypename,
        compiler::lex::TokenKind::KwDecltype,
    } };
    for (const compiler::lex::TokenKind entry : kBuiltinTypeTokens) {
        if (entry == kind) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check if a token is a compound assignment operator.
 * @param kind TokenKind to inspect.
 * @param outOp Matching BinaryOp when true.
 * @return True for '=' and compound assignment tokens.
 * @satisfies REQ-CPP23-7-01-L28
 */
inline bool tokenToAssignOp(compiler::lex::TokenKind kind, BinaryOp& outOp)
{
    switch (kind) {
    case compiler::lex::TokenKind::Equal:
        outOp = BinaryOp::Assign;
        return true;
    case compiler::lex::TokenKind::PlusEqual:
        outOp = BinaryOp::CompoundAdd;
        return true;
    case compiler::lex::TokenKind::MinusEqual:
        outOp = BinaryOp::CompoundSub;
        return true;
    case compiler::lex::TokenKind::StarEqual:
        outOp = BinaryOp::CompoundMul;
        return true;
    case compiler::lex::TokenKind::SlashEqual:
        outOp = BinaryOp::CompoundDiv;
        return true;
    case compiler::lex::TokenKind::PercentEqual:
        outOp = BinaryOp::CompoundMod;
        return true;
    case compiler::lex::TokenKind::AmpEqual:
        outOp = BinaryOp::CompoundBitAnd;
        return true;
    case compiler::lex::TokenKind::PipeEqual:
        outOp = BinaryOp::CompoundBitOr;
        return true;
    case compiler::lex::TokenKind::CaretEqual:
        outOp = BinaryOp::CompoundBitXor;
        return true;
    case compiler::lex::TokenKind::ShiftLeftEqual:
        outOp = BinaryOp::CompoundShl;
        return true;
    case compiler::lex::TokenKind::ShiftRightEqual:
        outOp = BinaryOp::CompoundShr;
        return true;
    default:
        return false;
    }
}

} // namespace detail
} // namespace compiler::parse
