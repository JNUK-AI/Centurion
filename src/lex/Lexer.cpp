/**
 * @file Lexer.cpp
 * @brief Translation phases 1-3 line splicing, comment removal, and C++23 tokenization.
 */
#include "compiler/lex/Lexer.hpp"

#include <cctype>
#include <cstdlib>

namespace compiler {

namespace {

    /**
     * @brief Check if a byte can start a C++23 identifier.
     * @param ch Candidate ASCII byte.
     * @return True for letters and underscore.
     */
    bool isIdentStart(char ch)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        return std::isalpha(uch) != 0 || ch == '_';
    }

    /**
     * @brief Check if a byte can continue a C++23 identifier.
     * @param ch Candidate ASCII byte.
     * @return True for letters, digits, and underscore.
     */
    bool isIdentContinue(char ch)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        return std::isalnum(uch) != 0 || ch == '_';
    }

    /**
     * @brief Decode one escape character following a backslash.
     * @param ch Escaped character code.
     * @return Decoded ASCII character.
     */
    char decodeEscape(char ch)
    {
        switch (ch) {
        case 'n':
            return '\n';
        case 'r':
            return '\r';
        case 't':
            return '\t';
        case '0':
            return '\0';
        case '\\':
            return '\\';
        case '"':
            return '"';
        case '\'':
            return '\'';
        default:
            return ch;
        }
    }

    /**
     * @brief Map an identifier lexeme to a C++23 keyword or Identifier.
     * @param text Scanned identifier text.
     * @return Matching TokenKind.
     */
    TokenKind classifyKeyword(const std::string& text)
    {
        if (text == "int") {
            return TokenKind::KwInt;
        }
        if (text == "long") {
            return TokenKind::KwLong;
        }
        if (text == "short") {
            return TokenKind::KwShort;
        }
        if (text == "char") {
            return TokenKind::KwChar;
        }
        if (text == "signed") {
            return TokenKind::KwSigned;
        }
        if (text == "unsigned") {
            return TokenKind::KwUnsigned;
        }
        if (text == "bool") {
            return TokenKind::KwBool;
        }
        if (text == "float") {
            return TokenKind::KwFloat;
        }
        if (text == "double") {
            return TokenKind::KwDouble;
        }
        if (text == "void") {
            return TokenKind::KwVoid;
        }
        if (text == "return") {
            return TokenKind::KwReturn;
        }
        if (text == "if") {
            return TokenKind::KwIf;
        }
        if (text == "else") {
            return TokenKind::KwElse;
        }
        if (text == "while") {
            return TokenKind::KwWhile;
        }
        if (text == "for") {
            return TokenKind::KwFor;
        }
        if (text == "do") {
            return TokenKind::KwDo;
        }
        if (text == "switch") {
            return TokenKind::KwSwitch;
        }
        if (text == "case") {
            return TokenKind::KwCase;
        }
        if (text == "default") {
            return TokenKind::KwDefault;
        }
        if (text == "goto") {
            return TokenKind::KwGoto;
        }
        if (text == "break") {
            return TokenKind::KwBreak;
        }
        if (text == "continue") {
            return TokenKind::KwContinue;
        }
        if (text == "true") {
            return TokenKind::KwTrue;
        }
        if (text == "false") {
            return TokenKind::KwFalse;
        }
        if (text == "nullptr") {
            return TokenKind::KwNullptr;
        }
        if (text == "extern") {
            return TokenKind::KwExtern;
        }
        if (text == "struct") {
            return TokenKind::KwStruct;
        }
        if (text == "class") {
            return TokenKind::KwClass;
        }
        if (text == "enum") {
            return TokenKind::KwEnum;
        }
        if (text == "namespace") {
            return TokenKind::KwNamespace;
        }
        if (text == "using") {
            return TokenKind::KwUsing;
        }
        if (text == "typedef") {
            return TokenKind::KwTypedef;
        }
        if (text == "const") {
            return TokenKind::KwConst;
        }
        if (text == "volatile") {
            return TokenKind::KwVolatile;
        }
        if (text == "static") {
            return TokenKind::KwStatic;
        }
        if (text == "inline") {
            return TokenKind::KwInline;
        }
        if (text == "constexpr") {
            return TokenKind::KwConstexpr;
        }
        if (text == "static_assert") {
            return TokenKind::KwStaticAssert;
        }
        if (text == "sizeof") {
            return TokenKind::KwSizeof;
        }
        if (text == "alignof") {
            return TokenKind::KwAlignof;
        }
        if (text == "asm" || text == "__asm__") {
            return TokenKind::KwAsm;
        }
        if (text == "template") {
            return TokenKind::KwTemplate;
        }
        if (text == "typename") {
            return TokenKind::KwTypename;
        }
        if (text == "concept") {
            return TokenKind::KwConcept;
        }
        if (text == "requires") {
            return TokenKind::KwRequires;
        }
        if (text == "consteval") {
            return TokenKind::KwConsteval;
        }
        if (text == "virtual") {
            return TokenKind::KwVirtual;
        }
        if (text == "override") {
            return TokenKind::KwOverride;
        }
        if (text == "final") {
            return TokenKind::KwFinal;
        }
        if (text == "dynamic_cast") {
            return TokenKind::KwDynamicCast;
        }
        if (text == "typeid") {
            return TokenKind::KwTypeid;
        }
        if (text == "try") {
            return TokenKind::KwTry;
        }
        if (text == "catch") {
            return TokenKind::KwCatch;
        }
        if (text == "throw") {
            return TokenKind::KwThrow;
        }
        if (text == "noexcept") {
            return TokenKind::KwNoexcept;
        }
        if (text == "auto") {
            return TokenKind::KwAuto;
        }
        if (text == "export") {
            return TokenKind::KwExport;
        }
        if (text == "co_await") {
            return TokenKind::KwCoAwait;
        }
        if (text == "co_yield") {
            return TokenKind::KwCoYield;
        }
        if (text == "co_return") {
            return TokenKind::KwCoReturn;
        }
        if (text == "public") {
            return TokenKind::KwPublic;
        }
        if (text == "private") {
            return TokenKind::KwPrivate;
        }
        if (text == "static_cast") {
            return TokenKind::KwStaticCast;
        }
        if (text == "reinterpret_cast") {
            return TokenKind::KwReinterpretCast;
        }
        if (text == "const_cast") {
            return TokenKind::KwConstCast;
        }
        if (text == "this") {
            return TokenKind::KwThis;
        }
        if (text == "decltype") {
            return TokenKind::KwDecltype;
        }
        if (text == "new") {
            return TokenKind::KwNew;
        }
        if (text == "delete") {
            return TokenKind::KwDelete;
        }
        if (text == "__attribute__") {
            return TokenKind::KwAttribute;
        }
        return TokenKind::Identifier;
    }

} // namespace

Lexer::Lexer(const SourceManager& sourceManager, DiagnosticsEngine& diagnostics, uint32_t fileId)
    : sourceManager_(sourceManager)
    , diagnostics_(diagnostics)
    , fileId_(fileId)
{
    const SourceFile* file = sourceManager_.getFile(fileId_);
    if (file == nullptr) {
        return;
    }

    // [ISO/IEC 14882:2024 §5.2] Phase 1 & 2: normalize CRLF and splice backslash-newline sequences.
    const std::string& raw = file->content;
    buffer_.reserve(raw.size());
    originalOffsets_.reserve(raw.size());

    for (size_t idx = 0; idx < raw.size(); ++idx) {
        if (raw[idx] == '\r' && (idx + 1) < raw.size() && raw[idx + 1] == '\n') {
            continue;
        }
        if (raw[idx] == '\\') {
            if ((idx + 1) < raw.size() && raw[idx + 1] == '\n') {
                ++idx;
                continue;
            }
            if ((idx + 2) < raw.size() && raw[idx + 1] == '\r' && raw[idx + 2] == '\n') {
                idx += 2;
                continue;
            }
        }
        buffer_.push_back(raw[idx]);
        originalOffsets_.push_back(static_cast<uint32_t>(idx));
    }
}

std::vector<Token> Lexer::tokenize()
{
    std::vector<Token> tokens;
    while (true) {
        Token tok = nextToken();
        tokens.push_back(tok);
        if (tok.kind == TokenKind::EndOfFile) {
            break;
        }
    }
    return tokens;
}

Token Lexer::nextToken()
{
    skipWhitespaceAndComments();

    if (cursor_ >= buffer_.size()) {
        return Token { TokenKind::EndOfFile, "", locationAt(cursor_), 0, false, false, false };
    }

    const size_t start = cursor_;
    const SourceLocation loc = locationAt(start);
    const char ch = advance();

    // [ISO/IEC 14882:2024 §5.10] Identifiers and keywords.
    if (isIdentStart(ch)) {
        while (isIdentContinue(peek())) {
            advance();
        }
        std::string text = buffer_.substr(start, cursor_ - start);
        return Token { classifyKeyword(text), text, loc, 0, false, false, false };
    }

    // [ISO/IEC 14882:2024 §5.13.2, §5.13.4] Integer and decimal floating-point literals.
    if (std::isdigit(static_cast<unsigned char>(ch)) != 0
        || (ch == '.' && std::isdigit(static_cast<unsigned char>(peek())) != 0)) {
        bool isHex = false;
        uint64_t value = 0;
        if (ch == '0' && (peek() == 'x' || peek() == 'X')) {
            isHex = true;
            advance();
            while (std::isxdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                const char digit = advance();
                if (digit == '\'') {
                    continue;
                }
                uint64_t dval = 0;
                if (digit >= '0' && digit <= '9') {
                    dval = static_cast<uint64_t>(digit - '0');
                } else if (digit >= 'a' && digit <= 'f') {
                    dval = static_cast<uint64_t>(10 + (digit - 'a'));
                } else {
                    dval = static_cast<uint64_t>(10 + (digit - 'A'));
                }
                value = (value * 16ULL) + dval;
            }
        } else if (ch == '0' && (peek() == 'b' || peek() == 'B')) {
            isHex = true;
            advance();
            while (peek() == '0' || peek() == '1' || peek() == '\'') {
                const char digit = advance();
                if (digit == '\'') {
                    continue;
                }
                value = (value * 2ULL) + static_cast<uint64_t>(digit - '0');
            }
        } else {
            std::string numClean;
            bool isFloatLit = (ch == '.');
            numClean.push_back(ch);
            if (ch != '.') {
                value = static_cast<uint64_t>(ch - '0');
                while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                    const char digit = advance();
                    if (digit == '\'') {
                        continue;
                    }
                    numClean.push_back(digit);
                    value = (value * 10ULL) + static_cast<uint64_t>(digit - '0');
                }
                if (peek() == '.') {
                    isFloatLit = true;
                    numClean.push_back(advance());
                }
            }
            if (isFloatLit) {
                while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                    const char digit = advance();
                    if (digit != '\'') {
                        numClean.push_back(digit);
                    }
                }
            }
            if (peek() == 'e' || peek() == 'E') {
                const char next1 = peek(1);
                const char next2 = peek(2);
                const bool hasExpDigits = (std::isdigit(static_cast<unsigned char>(next1)) != 0)
                    || ((next1 == '+' || next1 == '-') && std::isdigit(static_cast<unsigned char>(next2)) != 0);
                if (hasExpDigits) {
                    isFloatLit = true;
                    numClean.push_back(advance());
                    if (peek() == '+' || peek() == '-') {
                        numClean.push_back(advance());
                    }
                    while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                        const char digit = advance();
                        if (digit != '\'') {
                            numClean.push_back(digit);
                        }
                    }
                }
            }
            if (isFloatLit) {
                bool isFloat32 = false;
                if (peek() == 'f' || peek() == 'F') {
                    isFloat32 = true;
                    advance();
                } else if (peek() == 'l' || peek() == 'L') {
                    advance();
                }
                const double parsedVal = isFloat32
                    ? static_cast<double>(std::strtof(numClean.c_str(), nullptr))
                    : std::strtod(numClean.c_str(), nullptr);
                Token tok { TokenKind::FloatLiteral, buffer_.substr(start, cursor_ - start), loc, 0, false, false, false };
                tok.floatValue = parsedVal;
                tok.isFloat32 = isFloat32;
                return tok;
            }
        }

        bool isUnsigned = false;
        bool isLong = false;
        while (peek() == 'u' || peek() == 'U' || peek() == 'l' || peek() == 'L') {
            const char suf = advance();
            if (suf == 'u' || suf == 'U') {
                isUnsigned = true;
            } else {
                isLong = true;
            }
        }
        return Token {
            TokenKind::IntLiteral,
            buffer_.substr(start, cursor_ - start),
            loc,
            static_cast<int64_t>(value),
            isHex,
            isUnsigned,
            isLong
        };
    }

    // [ISO/IEC 14882:2024 §5.13.3] Character literals.
    if (ch == '\'') {
        char val = '\0';
        if (cursor_ < buffer_.size() && peek() != '\'') {
            const char c = advance();
            if (c == '\\' && cursor_ < buffer_.size()) {
                val = decodeEscape(advance());
            } else {
                val = c;
            }
        }
        if (peek() == '\'') {
            advance();
        }
        return Token {
            TokenKind::CharLiteral,
            buffer_.substr(start, cursor_ - start),
            loc,
            static_cast<int64_t>(static_cast<unsigned char>(val)),
            false,
            false,
            false
        };
    }

    // [ISO/IEC 14882:2024 §5.13.5] String literals with escape sequences.
    if (ch == '"') {
        std::string text;
        while (cursor_ < buffer_.size() && peek() != '"') {
            const char c = advance();
            if (c == '\\' && cursor_ < buffer_.size()) {
                text.push_back(decodeEscape(advance()));
            } else {
                text.push_back(c);
            }
        }
        if (peek() == '"') {
            advance();
        }
        return Token { TokenKind::StringLiteral, text, loc, 0, false, false, false };
    }

    switch (ch) {
    case '(':
        return Token { TokenKind::LParen, "(", loc, 0, false, false, false };
    case ')':
        return Token { TokenKind::RParen, ")", loc, 0, false, false, false };
    case '{':
        return Token { TokenKind::LBrace, "{", loc, 0, false, false, false };
    case '}':
        return Token { TokenKind::RBrace, "}", loc, 0, false, false, false };
    case '[':
        return Token { TokenKind::LBracket, "[", loc, 0, false, false, false };
    case ']':
        return Token { TokenKind::RBracket, "]", loc, 0, false, false, false };
    case ',':
        return Token { TokenKind::Comma, ",", loc, 0, false, false, false };
    case ';':
        return Token { TokenKind::Semicolon, ";", loc, 0, false, false, false };
    case '.':
        // [ISO/IEC 14882:2024 §5.12] Lex three consecutive dots as an ellipsis token.
        if (peek() == '.' && peek(1) == '.') {
            advance();
            advance();
            return Token { TokenKind::Ellipsis, "...", loc, 0, false, false, false };
        }
        return Token { TokenKind::Dot, ".", loc, 0, false, false, false };
    case '?':
        return Token { TokenKind::Question, "?", loc, 0, false, false, false };
    case ':':
        if (peek() == ':') {
            advance();
            return Token { TokenKind::ColonColon, "::", loc, 0, false, false, false };
        }
        return Token { TokenKind::Colon, ":", loc, 0, false, false, false };
    case '+':
        if (peek() == '+') {
            advance();
            return Token { TokenKind::PlusPlus, "++", loc, 0, false, false, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::PlusEqual, "+=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Plus, "+", loc, 0, false, false, false };
    case '-':
        if (peek() == '>') {
            advance();
            return Token { TokenKind::Arrow, "->", loc, 0, false, false, false };
        }
        if (peek() == '-') {
            advance();
            return Token { TokenKind::MinusMinus, "--", loc, 0, false, false, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::MinusEqual, "-=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Minus, "-", loc, 0, false, false, false };
    case '*':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::StarEqual, "*=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Star, "*", loc, 0, false, false, false };
    case '/':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::SlashEqual, "/=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Slash, "/", loc, 0, false, false, false };
    case '%':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::PercentEqual, "%=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Percent, "%", loc, 0, false, false, false };
    case '&':
        if (peek() == '&') {
            advance();
            return Token { TokenKind::AmpAmp, "&&", loc, 0, false, false, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::AmpEqual, "&=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Amp, "&", loc, 0, false, false, false };
    case '|':
        if (peek() == '|') {
            advance();
            return Token { TokenKind::PipePipe, "||", loc, 0, false, false, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::PipeEqual, "|=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Pipe, "|", loc, 0, false, false, false };
    case '^':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::CaretEqual, "^=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Caret, "^", loc, 0, false, false, false };
    case '~':
        return Token { TokenKind::Tilde, "~", loc, 0, false, false, false };
    case '!':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::BangEqual, "!=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Bang, "!", loc, 0, false, false, false };
    case '=':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::EqualEqual, "==", loc, 0, false, false, false };
        }
        return Token { TokenKind::Equal, "=", loc, 0, false, false, false };
    case '<':
        if (peek() == '<') {
            advance();
            if (peek() == '=') {
                advance();
                return Token { TokenKind::ShiftLeftEqual, "<<=", loc, 0, false, false, false };
            }
            return Token { TokenKind::ShiftLeft, "<<", loc, 0, false, false, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::LessEqual, "<=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Less, "<", loc, 0, false, false, false };
    case '>':
        if (peek() == '>') {
            advance();
            if (peek() == '=') {
                advance();
                return Token { TokenKind::ShiftRightEqual, ">>=", loc, 0, false, false, false };
            }
            return Token { TokenKind::ShiftRight, ">>", loc, 0, false, false, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::GreaterEqual, ">=", loc, 0, false, false, false };
        }
        return Token { TokenKind::Greater, ">", loc, 0, false, false, false };
    default:
        diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, std::string(1, ch));
        return nextToken();
    }
}

void Lexer::skipWhitespaceAndComments()
{
    while (cursor_ < buffer_.size()) {
        const char ch = peek();
        if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            advance();
            continue;
        }
        // [ISO/IEC 14882:2024 §5.2] Phase 3: replace single-line comments.
        if (ch == '/' && peek(1) == '/') {
            advance();
            advance();
            while (cursor_ < buffer_.size() && peek() != '\n') {
                advance();
            }
            continue;
        }
        // [ISO/IEC 14882:2024 §5.2] Phase 3: replace block comments.
        if (ch == '/' && peek(1) == '*') {
            const SourceLocation startLoc = locationAt(cursor_);
            advance();
            advance();
            bool closed = false;
            while (cursor_ < buffer_.size()) {
                if (peek() == '*' && peek(1) == '/') {
                    advance();
                    advance();
                    closed = true;
                    break;
                }
                advance();
            }
            if (!closed) {
                diagnostics_.emitError(DiagnosticId::UnterminatedBlockComment, startLoc);
            }
            continue;
        }
        break;
    }
}

char Lexer::peek(size_t lookahead) const
{
    if ((cursor_ + lookahead) >= buffer_.size()) {
        return '\0';
    }
    return buffer_[cursor_ + lookahead];
}

char Lexer::advance()
{
    if (cursor_ >= buffer_.size()) {
        return '\0';
    }
    return buffer_[cursor_++];
}

SourceLocation Lexer::locationAt(size_t normalizedOffset) const
{
    if (originalOffsets_.empty()) {
        return sourceManager_.resolveLocation(fileId_, 0);
    }
    const size_t idx = normalizedOffset < originalOffsets_.size() ? normalizedOffset : (originalOffsets_.size() - 1);
    return sourceManager_.resolveLocation(fileId_, originalOffsets_[idx]);
}

} // namespace compiler
