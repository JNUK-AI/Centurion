/**
 * @file Token.hpp
 * @brief C++23 lexical token types and value representation.
 */
#pragma once

#include "compiler/diag/SourceManager.hpp"

#include <cstdint>
#include <string>

namespace compiler::lex {

/**
 * @brief Character or string literal encoding prefix kind.
 * @satisfies REQ-CPP23-5-01-L01
 * @satisfies REQ-CPP23-5-02-L01
 */
enum class LiteralEncoding {
    Ordinary, ///< Ordinary narrow literal encoding.
    Utf8, ///< UTF-8 u8 literal encoding.
    Utf16, ///< UTF-16 u literal encoding.
    Utf32, ///< UTF-32 U literal encoding.
    Wide ///< Wide L literal encoding.
};

/**
 * @brief Extended C++23 floating-point literal suffix kind.
 * @satisfies REQ-CPP23-5-02-L01
 */
enum class ExtendedFloatSuffix : uint8_t {
    None, ///< Standard float, double, or long double suffix.
    Float16, ///< IEEE binary16 f16 or F16 suffix.
    Float32, ///< IEEE binary32 f32 or F32 suffix.
    Float64, ///< IEEE binary64 f64 or F64 suffix.
    Float128, ///< IEEE binary128 f128 or F128 suffix.
    BFloat16 ///< Brain floating-point bf16 or BF16 suffix.
};

/**
 * @brief Lexical token kinds for the C++23 compiler front-end.
 * @satisfies REQ-CPP23-5-01-L01
 * @satisfies REQ-CPP23-5-02-L01
 */
enum class TokenKind {
    EndOfFile, ///< End of translation unit input.
    Identifier, ///< C++23 identifier.
    IntLiteral, ///< Decimal, hexadecimal, or binary integer literal.
    FloatLiteral, ///< IEEE-754 floating-point literal.
    CharLiteral, ///< Character literal.
    StringLiteral, ///< Quoted string literal.
    KwInt, ///< Keyword int.
    KwLong, ///< Keyword long.
    KwShort, ///< Keyword short.
    KwChar, ///< Keyword char.
    KwSigned, ///< Keyword signed.
    KwUnsigned, ///< Keyword unsigned.
    KwBool, ///< Keyword bool.
    KwFloat, ///< Keyword float.
    KwDouble, ///< Keyword double.
    KwVoid, ///< Keyword void.
    KwReturn, ///< Keyword return.
    KwIf, ///< Keyword if.
    KwElse, ///< Keyword else.
    KwWhile, ///< Keyword while.
    KwFor, ///< Keyword for.
    KwDo, ///< Keyword do.
    KwSwitch, ///< Keyword switch.
    KwCase, ///< Keyword case.
    KwDefault, ///< Keyword default.
    KwGoto, ///< Keyword goto.
    KwBreak, ///< Keyword break.
    KwContinue, ///< Keyword continue.
    KwTrue, ///< Keyword true.
    KwFalse, ///< Keyword false.
    KwNullptr, ///< Keyword nullptr.
    KwExtern, ///< Keyword extern.
    KwStruct, ///< Keyword struct.
    KwClass, ///< Keyword class.
    KwEnum, ///< Keyword enum.
    KwNamespace, ///< Keyword namespace.
    KwUsing, ///< Keyword using.
    KwTypedef, ///< Keyword typedef.
    KwConst, ///< Keyword const.
    KwVolatile, ///< Keyword volatile.
    KwStatic, ///< Keyword static.
    KwInline, ///< Keyword inline.
    KwConstexpr, ///< Keyword constexpr.
    KwStaticAssert, ///< Keyword static_assert.
    KwSizeof, ///< Keyword sizeof.
    KwAlignof, ///< Keyword alignof.
    KwAsm, ///< Keyword asm or __asm__.
    KwTemplate, ///< Keyword template.
    KwTypename, ///< Keyword typename.
    KwConcept, ///< Keyword concept.
    KwRequires, ///< Keyword requires.
    KwConsteval, ///< Keyword consteval.
    KwVirtual, ///< Keyword virtual.
    KwOverride, ///< Context keyword override.
    KwFinal, ///< Context keyword final.
    KwDynamicCast, ///< Keyword dynamic_cast.
    KwTypeid, ///< Keyword typeid.
    KwTry, ///< Keyword try.
    KwCatch, ///< Keyword catch.
    KwThrow, ///< Keyword throw.
    KwNoexcept, ///< Keyword noexcept.
    KwAuto, ///< Keyword auto.
    KwExport, ///< Keyword export.
    KwCoAwait, ///< Keyword co_await.
    KwCoYield, ///< Keyword co_yield.
    KwCoReturn, ///< Keyword co_return.
    KwPublic, ///< Keyword public.
    KwPrivate, ///< Keyword private.
    KwStaticCast, ///< Keyword static_cast.
    KwReinterpretCast, ///< Keyword reinterpret_cast.
    KwConstCast, ///< Keyword const_cast.
    KwThis, ///< Keyword this.
    KwDecltype, ///< Keyword decltype.
    KwNew, ///< Keyword new.
    KwDelete, ///< Keyword delete.
    KwAttribute, ///< GNU __attribute__ extension keyword.
    KwUnion, ///< Keyword union.
    KwProtected, ///< Keyword protected.
    KwFriend, ///< Keyword friend.
    KwMutable, ///< Keyword mutable.
    KwExplicit, ///< Keyword explicit.
    KwConstinit, ///< Keyword constinit.
    KwThreadLocal, ///< Keyword thread_local.
    KwAlignas, ///< Keyword alignas.
    KwChar8, ///< Keyword char8_t.
    KwChar16, ///< Keyword char16_t.
    KwChar32, ///< Keyword char32_t.
    KwWchar, ///< Keyword wchar_t.
    LParen, ///< Left parenthesis '('.
    RParen, ///< Right parenthesis ')'.
    LBrace, ///< Left brace '{'.
    RBrace, ///< Right brace '}'.
    LBracket, ///< Left bracket '['.
    RBracket, ///< Right bracket ']'.
    Comma, ///< Comma ','.
    Semicolon, ///< Semicolon ';'.
    Colon, ///< Colon ':'.
    ColonColon, ///< Scope resolution '::'.
    Dot, ///< Member access '.'.
    DotStar, ///< Pointer-to-member access '.*'.
    Ellipsis, ///< Variadic ellipsis '...'.
    Arrow, ///< Pointer member access '->'.
    ArrowStar, ///< Pointer-to-member arrow access '->*'.
    Question, ///< Ternary operator '?'.
    Plus, ///< Plus '+'.
    Minus, ///< Minus '-'.
    Star, ///< Asterisk '*'.
    Slash, ///< Slash '/'.
    Percent, ///< Percent '%'.
    Amp, ///< Ampersand '&'.
    AmpAmp, ///< Logical AND '&&'.
    Pipe, ///< Vertical bar '|'.
    PipePipe, ///< Logical OR '||'.
    Caret, ///< Caret '^'.
    Tilde, ///< Tilde '~'.
    Bang, ///< Exclamation mark '!'.
    PlusPlus, ///< Increment '++'.
    MinusMinus, ///< Decrement '--'.
    ShiftLeft, ///< Shift left '<<'.
    ShiftRight, ///< Shift right '>>'.
    Equal, ///< Assignment '='.
    PlusEqual, ///< Compound add assignment '+='.
    MinusEqual, ///< Compound subtract assignment '-='.
    StarEqual, ///< Compound multiply assignment '*='.
    SlashEqual, ///< Compound divide assignment '/='.
    PercentEqual, ///< Compound remainder assignment '%='.
    AmpEqual, ///< Compound bitwise AND assignment '&='.
    PipeEqual, ///< Compound bitwise OR assignment '|='.
    CaretEqual, ///< Compound bitwise XOR assignment '^='.
    ShiftLeftEqual, ///< Compound left shift assignment '<<='.
    ShiftRightEqual, ///< Compound right shift assignment '>>='.
    EqualEqual, ///< Equality '=='.
    BangEqual, ///< Inequality '!='.
    Less, ///< Less than '<'.
    LessEqual, ///< Less or equal '<='.
    Greater, ///< Greater than '>'.
    GreaterEqual, ///< Greater or equal '>='.
    Spaceship ///< Three-way comparison '<=>'.
};

/**
 * @brief Single lexical token with source location and literal payload.
 * @satisfies REQ-CPP23-5-01-L01
 * @satisfies REQ-CPP23-5-02-L01
 */
struct Token {
    TokenKind kind { TokenKind::EndOfFile }; ///< Token kind.
    std::string lexeme; ///< Raw or decoded token payload.
    compiler::diag::SourceLocation location; ///< Start location in source file.
    int64_t intValue { 0 }; ///< Parsed integer or character literal value.
    bool isHex { false }; ///< True if literal used 0x or 0b prefix.
    bool isUnsigned { false }; ///< True if integer literal has u/U suffix.
    bool isLong { false }; ///< True if integer literal has l/L suffix.
    bool isLongLong { false }; ///< True if integer literal has ll or LL suffix.
    double floatValue { 0.0 }; ///< Parsed IEEE-754 floating-point literal value.
    bool isFloat32 { false }; ///< True if floating-point literal has f/F suffix.
    LiteralEncoding encoding { LiteralEncoding::Ordinary }; ///< Literal encoding prefix.
    bool isSizeSuffix { false }; ///< True if integer literal has z/Z suffix.
    bool isLongDouble { false }; ///< True if floating-point literal has l/L suffix.
    ExtendedFloatSuffix extendedFloatSuffix { ExtendedFloatSuffix::None }; ///< Optional C++23 extended float suffix.
    std::string udlSuffix; ///< Optional user-defined literal suffix identifier.
};

} // namespace compiler::lex
