/**
 * @file LexerTables.cpp
 * @brief Integer suffix table, C++23 keyword table, and punctuator scanning helpers.
 */
#include "LexerInternal.hpp"

#include <array>

/// @cond INTERNAL
namespace compiler::lex {

namespace {

/**
 * @brief Specification entry for a standard C++23 integer literal suffix.
 */
struct IntSufSpec {
    std::string_view text; ///< Exact suffix spelling.
    bool u; ///< True when unsigned.
    bool l; ///< True when long or size suffix.
    bool ll; ///< True when long long.
    bool z; ///< True when C++23 size suffix.
};

static constexpr std::array<IntSufSpec, 32> kIntSuffixTable = { {
    { "u", true, false, false, false },
    { "U", true, false, false, false },
    { "l", false, true, false, false },
    { "L", false, true, false, false },
    { "ll", false, true, true, false },
    { "LL", false, true, true, false },
    { "ul", true, true, false, false },
    { "uL", true, true, false, false },
    { "Ul", true, true, false, false },
    { "UL", true, true, false, false },
    { "lu", true, true, false, false },
    { "Lu", true, true, false, false },
    { "lU", true, true, false, false },
    { "LU", true, true, false, false },
    { "ull", true, true, true, false },
    { "uLL", true, true, true, false },
    { "Ull", true, true, true, false },
    { "ULL", true, true, true, false },
    { "llu", true, true, true, false },
    { "llU", true, true, true, false },
    { "LLu", true, true, true, false },
    { "LLU", true, true, true, false },
    { "z", false, true, false, true },
    { "Z", false, true, false, true },
    { "uz", true, true, false, true },
    { "uZ", true, true, false, true },
    { "Uz", true, true, false, true },
    { "UZ", true, true, false, true },
    { "zu", true, true, false, true },
    { "zU", true, true, false, true },
    { "Zu", true, true, false, true },
    { "ZU", true, true, false, true },
} };

/**
 * @brief Mapping entry from a keyword or alternative token spelling to TokenKind.
 */
struct KeywordEntry {
    std::string_view text; ///< Exact identifier spelling.
    TokenKind kind; ///< Mapped token kind.
};

static constexpr std::array<KeywordEntry, 97> kKeywordTable = { {
    { "int", TokenKind::KwInt },
    { "long", TokenKind::KwLong },
    { "short", TokenKind::KwShort },
    { "char", TokenKind::KwChar },
    { "signed", TokenKind::KwSigned },
    { "unsigned", TokenKind::KwUnsigned },
    { "bool", TokenKind::KwBool },
    { "float", TokenKind::KwFloat },
    { "double", TokenKind::KwDouble },
    { "void", TokenKind::KwVoid },
    { "return", TokenKind::KwReturn },
    { "if", TokenKind::KwIf },
    { "else", TokenKind::KwElse },
    { "while", TokenKind::KwWhile },
    { "for", TokenKind::KwFor },
    { "do", TokenKind::KwDo },
    { "switch", TokenKind::KwSwitch },
    { "case", TokenKind::KwCase },
    { "default", TokenKind::KwDefault },
    { "goto", TokenKind::KwGoto },
    { "break", TokenKind::KwBreak },
    { "continue", TokenKind::KwContinue },
    { "true", TokenKind::KwTrue },
    { "false", TokenKind::KwFalse },
    { "nullptr", TokenKind::KwNullptr },
    { "extern", TokenKind::KwExtern },
    { "struct", TokenKind::KwStruct },
    { "class", TokenKind::KwClass },
    { "enum", TokenKind::KwEnum },
    { "namespace", TokenKind::KwNamespace },
    { "using", TokenKind::KwUsing },
    { "typedef", TokenKind::KwTypedef },
    { "const", TokenKind::KwConst },
    { "volatile", TokenKind::KwVolatile },
    { "static", TokenKind::KwStatic },
    { "inline", TokenKind::KwInline },
    { "__inline", TokenKind::KwInline },
    { "__inline__", TokenKind::KwInline },
    { "constexpr", TokenKind::KwConstexpr },
    { "static_assert", TokenKind::KwStaticAssert },
    { "sizeof", TokenKind::KwSizeof },
    { "alignof", TokenKind::KwAlignof },
    { "asm", TokenKind::KwAsm },
    { "__asm__", TokenKind::KwAsm },
    { "template", TokenKind::KwTemplate },
    { "typename", TokenKind::KwTypename },
    { "concept", TokenKind::KwConcept },
    { "requires", TokenKind::KwRequires },
    { "consteval", TokenKind::KwConsteval },
    { "virtual", TokenKind::KwVirtual },
    { "override", TokenKind::KwOverride },
    { "final", TokenKind::KwFinal },
    { "dynamic_cast", TokenKind::KwDynamicCast },
    { "typeid", TokenKind::KwTypeid },
    { "try", TokenKind::KwTry },
    { "catch", TokenKind::KwCatch },
    { "throw", TokenKind::KwThrow },
    { "noexcept", TokenKind::KwNoexcept },
    { "auto", TokenKind::KwAuto },
    { "export", TokenKind::KwExport },
    { "co_await", TokenKind::KwCoAwait },
    { "co_yield", TokenKind::KwCoYield },
    { "co_return", TokenKind::KwCoReturn },
    { "public", TokenKind::KwPublic },
    { "private", TokenKind::KwPrivate },
    { "static_cast", TokenKind::KwStaticCast },
    { "reinterpret_cast", TokenKind::KwReinterpretCast },
    { "const_cast", TokenKind::KwConstCast },
    { "this", TokenKind::KwThis },
    { "decltype", TokenKind::KwDecltype },
    { "new", TokenKind::KwNew },
    { "delete", TokenKind::KwDelete },
    { "__attribute__", TokenKind::KwAttribute },
    { "union", TokenKind::KwUnion },
    { "protected", TokenKind::KwProtected },
    { "friend", TokenKind::KwFriend },
    { "mutable", TokenKind::KwMutable },
    { "explicit", TokenKind::KwExplicit },
    { "constinit", TokenKind::KwConstinit },
    { "__constinit", TokenKind::KwConstinit },
    { "thread_local", TokenKind::KwThreadLocal },
    { "alignas", TokenKind::KwAlignas },
    { "char8_t", TokenKind::KwChar8 },
    { "char16_t", TokenKind::KwChar16 },
    { "char32_t", TokenKind::KwChar32 },
    { "wchar_t", TokenKind::KwWchar },
    // [ISO/IEC 14882:2024 §5.5] Alternative operator tokens.
    { "and", TokenKind::AmpAmp },
    { "and_eq", TokenKind::AmpEqual },
    { "bitand", TokenKind::Amp },
    { "bitor", TokenKind::Pipe },
    { "compl", TokenKind::Tilde },
    { "not", TokenKind::Bang },
    { "not_eq", TokenKind::BangEqual },
    { "or", TokenKind::PipePipe },
    { "or_eq", TokenKind::PipeEqual },
    { "xor", TokenKind::Caret },
    { "xor_eq", TokenKind::CaretEqual },
} };

/**
 * @brief Match single-character punctuation tokens.
 * @param ch Consumed character.
 * @param loc Start source location.
 * @param outTok Populated token when matched.
 * @return True when ch is a standalone punctuator.
 */
bool matchSimplePunct(char ch, const compiler::diag::SourceLocation& loc, Token& outTok)
{
    struct SimplePunct {
        char ch;
        TokenKind kind;
        std::string_view text;
    };
    static constexpr std::array<SimplePunct, 10> kSimple = { {
        { '(', TokenKind::LParen, "(" },
        { ')', TokenKind::RParen, ")" },
        { '{', TokenKind::LBrace, "{" },
        { '}', TokenKind::RBrace, "}" },
        { '[', TokenKind::LBracket, "[" },
        { ']', TokenKind::RBracket, "]" },
        { ',', TokenKind::Comma, "," },
        { ';', TokenKind::Semicolon, ";" },
        { '?', TokenKind::Question, "?" },
        { '~', TokenKind::Tilde, "~" },
    } };
    for (const SimplePunct& entry : kSimple) {
        if (entry.ch == ch) {
            outTok = makeToken(entry.kind, std::string(entry.text), loc);
            return true;
        }
    }
    return false;
}

/**
 * @brief Scan a dot or colon operator starting with ch.
 * @param s Active lex stream.
 * @param ch First consumed byte.
 * @param outTok Populated token when matched.
 * @return True when ch was handled.
 */
bool scanDotOrColonOp(LexStream& s, char ch, Token& outTok)
{
    if (ch == '.') {
        // [ISO/IEC 14882:2024 §5.12] Lex three consecutive dots as an ellipsis token.
        if ((s.peek() == '.') && (s.peek(1) == '.')) {
            s.advance();
            s.advance();
            outTok = makeToken(TokenKind::Ellipsis, "...", s.loc);
        } else if (s.peek() == '*') {
            s.advance();
            outTok = makeToken(TokenKind::DotStar, ".*", s.loc);
        } else {
            outTok = makeToken(TokenKind::Dot, ".", s.loc);
        }
        return true;
    }
    if (ch == ':') {
        if (s.peek() == ':') {
            s.advance();
            outTok = makeToken(TokenKind::ColonColon, "::", s.loc);
        } else if (s.peek() == '>') {
            s.advance();
            outTok = makeToken(TokenKind::RBracket, ":>", s.loc);
        } else {
            outTok = makeToken(TokenKind::Colon, ":", s.loc);
        }
        return true;
    }
    return false;
}

/**
 * @brief Scan a plus or minus operator starting with ch.
 * @param s Active lex stream.
 * @param ch First consumed byte.
 * @param outTok Populated token when matched.
 * @return True when ch was handled.
 */
bool scanPlusOrMinusOp(LexStream& s, char ch, Token& outTok)
{
    if (ch == '+') {
        if (s.peek() == '+') {
            s.advance();
            outTok = makeToken(TokenKind::PlusPlus, "++", s.loc);
        } else if (s.peek() == '=') {
            s.advance();
            outTok = makeToken(TokenKind::PlusEqual, "+=", s.loc);
        } else {
            outTok = makeToken(TokenKind::Plus, "+", s.loc);
        }
        return true;
    }
    if (ch == '-') {
        if (s.peek() == '>') {
            s.advance();
            if (s.peek() == '*') {
                s.advance();
                outTok = makeToken(TokenKind::ArrowStar, "->*", s.loc);
            } else {
                outTok = makeToken(TokenKind::Arrow, "->", s.loc);
            }
        } else if (s.peek() == '-') {
            s.advance();
            outTok = makeToken(TokenKind::MinusMinus, "--", s.loc);
        } else if (s.peek() == '=') {
            s.advance();
            outTok = makeToken(TokenKind::MinusEqual, "-=", s.loc);
        } else {
            outTok = makeToken(TokenKind::Minus, "-", s.loc);
        }
        return true;
    }
    return false;
}

/**
 * @brief Scan a binary arithmetic, bitwise, or equality operator starting with ch.
 * @param s Active lex stream.
 * @param ch First consumed byte.
 * @param outTok Populated token when matched.
 * @return True when ch was handled.
 */
bool scanArithBitEqOp(LexStream& s, char ch, Token& outTok)
{
    struct OpSpec {
        char ch;
        TokenKind singleKind;
        TokenKind eqKind;
        TokenKind dblKind;
        bool hasDbl;
    };
    static constexpr std::array<OpSpec, 8> kOps = { {
        { '*', TokenKind::Star, TokenKind::StarEqual, TokenKind::Star, false },
        { '/', TokenKind::Slash, TokenKind::SlashEqual, TokenKind::Slash, false },
        { '%', TokenKind::Percent, TokenKind::PercentEqual, TokenKind::Percent, false },
        { '&', TokenKind::Amp, TokenKind::AmpEqual, TokenKind::AmpAmp, true },
        { '|', TokenKind::Pipe, TokenKind::PipeEqual, TokenKind::PipePipe, true },
        { '^', TokenKind::Caret, TokenKind::CaretEqual, TokenKind::Caret, false },
        { '!', TokenKind::Bang, TokenKind::BangEqual, TokenKind::Bang, false },
        { '=', TokenKind::Equal, TokenKind::EqualEqual, TokenKind::Equal, false },
    } };
    if ((ch == '%') && (s.peek() == '>')) {
        s.advance();
        outTok = makeToken(TokenKind::RBrace, "%>", s.loc);
        return true;
    }
    for (const OpSpec& op : kOps) {
        if (op.ch != ch) {
            continue;
        }
        if (op.hasDbl && (s.peek() == ch)) {
            s.advance();
            outTok = makeToken(op.dblKind, std::string(2, ch), s.loc);
        } else if (s.peek() == '=') {
            s.advance();
            std::string lex(1, ch);
            lex.push_back('=');
            outTok = makeToken(op.eqKind, std::move(lex), s.loc);
        } else {
            outTok = makeToken(op.singleKind, std::string(1, ch), s.loc);
        }
        return true;
    }
    return false;
}

/**
 * @brief Scan a less-than family operator token.
 * @param s Active lex stream.
 * @param outTok Populated token.
 */
void scanLessOp(LexStream& s, Token& outTok)
{
    // [ISO/IEC 14882:2024 §5.4] Maximal-munch <:: exception before :: or > tokens.
    if (s.peek() == ':') {
        const char next1 = s.peek(1);
        const char next2 = s.peek(2);
        if (!((next1 == ':') && (next2 != ':') && (next2 != '>'))) {
            s.advance();
            outTok = makeToken(TokenKind::LBracket, "<:", s.loc);
        } else {
            outTok = makeToken(TokenKind::Less, "<", s.loc);
        }
        return;
    }
    if (s.peek() == '%') {
        s.advance();
        outTok = makeToken(TokenKind::LBrace, "<%", s.loc);
        return;
    }
    if (s.peek() == '<') {
        s.advance();
        if (s.peek() == '=') {
            s.advance();
            outTok = makeToken(TokenKind::ShiftLeftEqual, "<<=", s.loc);
        } else {
            outTok = makeToken(TokenKind::ShiftLeft, "<<", s.loc);
        }
        return;
    }
    if (s.peek() == '=') {
        s.advance();
        if (s.peek() == '>') {
            s.advance();
            outTok = makeToken(TokenKind::Spaceship, "<=>", s.loc);
        } else {
            outTok = makeToken(TokenKind::LessEqual, "<=", s.loc);
        }
        return;
    }
    outTok = makeToken(TokenKind::Less, "<", s.loc);
}

/**
 * @brief Scan a greater-than family operator token.
 * @param s Active lex stream.
 * @param outTok Populated token.
 */
void scanGreaterOp(LexStream& s, Token& outTok)
{
    if (s.peek() == '>') {
        s.advance();
        if (s.peek() == '=') {
            s.advance();
            outTok = makeToken(TokenKind::ShiftRightEqual, ">>=", s.loc);
        } else {
            outTok = makeToken(TokenKind::ShiftRight, ">>", s.loc);
        }
        return;
    }
    if (s.peek() == '=') {
        s.advance();
        outTok = makeToken(TokenKind::GreaterEqual, ">=", s.loc);
        return;
    }
    outTok = makeToken(TokenKind::Greater, ">", s.loc);
}

/**
 * @brief Scan a less-than or greater-than operator starting with ch.
 * @param s Active lex stream.
 * @param ch First consumed byte.
 * @param outTok Populated token when matched.
 * @return True when ch was handled.
 */
bool scanAngleOp(LexStream& s, char ch, Token& outTok)
{
    if (ch == '<') {
        scanLessOp(s, outTok);
        return true;
    }
    if (ch == '>') {
        scanGreaterOp(s, outTok);
        return true;
    }
    return false;
}

} // namespace

/**
 * @brief Classify a standard C++23 integer literal suffix.
 * @param suf Candidate suffix string.
 * @param outUnsigned Set true for u/U suffix.
 * @param outLong Set true for l/L/z/Z suffix.
 * @param outLongLong Set true for ll or LL suffix.
 * @param outSize Set true for C++23 z/Z suffix.
 * @return True when suf is a standard C++23 integer suffix.
 */
bool parseBuiltinIntSuffix(std::string_view suf, bool& outUnsigned, bool& outLong, bool& outLongLong, bool& outSize)
{
    if (suf.empty()) {
        return true;
    }
    for (const IntSufSpec& s : kIntSuffixTable) {
        if (s.text == suf) {
            outUnsigned = s.u;
            outLong     = s.l;
            outLongLong = s.ll;
            outSize     = s.z;
            return true;
        }
    }
    return false;
}

/**
 * @brief Map an identifier lexeme to a C++23 keyword, alternative token, or Identifier.
 * @param text Scanned identifier text.
 * @return Matching TokenKind.
 */
TokenKind classifyKeyword(std::string_view text)
{
    for (const KeywordEntry& entry : kKeywordTable) {
        if (entry.text == text) {
            return entry.kind;
        }
    }
    return TokenKind::Identifier;
}

/**
 * @brief Match any single- or multi-character punctuator token.
 * @param s Active lex stream.
 * @param ch First consumed byte.
 * @param outTok Populated token when matched.
 * @return True when ch matched a known punctuator.
 */
bool tryLexPunctuator(LexStream& s, char ch, Token& outTok)
{
    if (matchSimplePunct(ch, s.loc, outTok)) {
        return true;
    }
    if (scanDotOrColonOp(s, ch, outTok) || scanPlusOrMinusOp(s, ch, outTok)) {
        return true;
    }
    return scanArithBitEqOp(s, ch, outTok) || scanAngleOp(s, ch, outTok);
}

} // namespace compiler::lex
/// @endcond
