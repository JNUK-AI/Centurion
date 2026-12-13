/**
 * @file Lexer.cpp
 * @brief Translation phases 1-3 line splicing, comment removal, and C++23 tokenization.
 */
#include "compiler/lex/Lexer.hpp"

#include <cctype>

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
     * @brief Map an identifier lexeme to a Phase 0 keyword or Identifier.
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
        if (text == "bool") {
            return TokenKind::KwBool;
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
        if (text == "true") {
            return TokenKind::KwTrue;
        }
        if (text == "false") {
            return TokenKind::KwFalse;
        }
        if (text == "extern") {
            return TokenKind::KwExtern;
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
        return Token { TokenKind::EndOfFile, "", locationAt(cursor_), 0, false };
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
        return Token { classifyKeyword(text), text, loc, 0, false };
    }

    // [ISO/IEC 14882:2024 §5.13.2] Decimal and hexadecimal integer literals.
    if (std::isdigit(static_cast<unsigned char>(ch)) != 0) {
        bool isHex = false;
        int64_t value = 0;
        if (ch == '0' && (peek() == 'x' || peek() == 'X')) {
            isHex = true;
            advance();
            while (std::isxdigit(static_cast<unsigned char>(peek())) != 0) {
                const char digit = advance();
                int dval = 0;
                if (digit >= '0' && digit <= '9') {
                    dval = digit - '0';
                } else if (digit >= 'a' && digit <= 'f') {
                    dval = 10 + (digit - 'a');
                } else {
                    dval = 10 + (digit - 'A');
                }
                value = (value * 16) + dval;
            }
        } else {
            value = ch - '0';
            while (std::isdigit(static_cast<unsigned char>(peek())) != 0) {
                const char digit = advance();
                value = (value * 10) + (digit - '0');
            }
        }
        return Token { TokenKind::IntLiteral, buffer_.substr(start, cursor_ - start), loc, value, isHex };
    }

    if (ch == '"') {
        std::string text;
        while (cursor_ < buffer_.size() && peek() != '"') {
            text.push_back(advance());
        }
        if (peek() == '"') {
            advance();
        }
        return Token { TokenKind::StringLiteral, text, loc, 0, false };
    }

    switch (ch) {
    case '(':
        return Token { TokenKind::LParen, "(", loc, 0, false };
    case ')':
        return Token { TokenKind::RParen, ")", loc, 0, false };
    case '{':
        return Token { TokenKind::LBrace, "{", loc, 0, false };
    case '}':
        return Token { TokenKind::RBrace, "}", loc, 0, false };
    case ',':
        return Token { TokenKind::Comma, ",", loc, 0, false };
    case ';':
        return Token { TokenKind::Semicolon, ";", loc, 0, false };
    case '+':
        return Token { TokenKind::Plus, "+", loc, 0, false };
    case '-':
        return Token { TokenKind::Minus, "-", loc, 0, false };
    case '*':
        return Token { TokenKind::Star, "*", loc, 0, false };
    case '/':
        return Token { TokenKind::Slash, "/", loc, 0, false };
    case '%':
        return Token { TokenKind::Percent, "%", loc, 0, false };
    case '&':
        return Token { TokenKind::Amp, "&", loc, 0, false };
    case '|':
        return Token { TokenKind::Pipe, "|", loc, 0, false };
    case '^':
        return Token { TokenKind::Caret, "^", loc, 0, false };
    case '~':
        return Token { TokenKind::Tilde, "~", loc, 0, false };
    case '!':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::BangEqual, "!=", loc, 0, false };
        }
        return Token { TokenKind::Bang, "!", loc, 0, false };
    case '=':
        if (peek() == '=') {
            advance();
            return Token { TokenKind::EqualEqual, "==", loc, 0, false };
        }
        return Token { TokenKind::Equal, "=", loc, 0, false };
    case '<':
        if (peek() == '<') {
            advance();
            return Token { TokenKind::ShiftLeft, "<<", loc, 0, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::LessEqual, "<=", loc, 0, false };
        }
        return Token { TokenKind::Less, "<", loc, 0, false };
    case '>':
        if (peek() == '>') {
            advance();
            return Token { TokenKind::ShiftRight, ">>", loc, 0, false };
        }
        if (peek() == '=') {
            advance();
            return Token { TokenKind::GreaterEqual, ">=", loc, 0, false };
        }
        return Token { TokenKind::Greater, ">", loc, 0, false };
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
