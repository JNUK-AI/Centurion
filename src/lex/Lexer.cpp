/**
 * @file Lexer.cpp
 * @brief Translation phases 1-3 line splicing, comment removal, and C++23 tokenization.
 */
#include "compiler/lex/Lexer.hpp"

#include <cctype>
#include <cstdlib>
#include <string_view>

namespace compiler {

namespace {

    /**
     * @brief Check if an ASCII byte can start a C++23 identifier.
     * @param ch Candidate ASCII byte.
     * @return True for ASCII letters and underscore.
     */
    bool isAsciiIdentStart(char ch)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        return std::isalpha(uch) != 0 || ch == '_';
    }

    /**
     * @brief Check if an ASCII byte can continue a C++23 identifier.
     * @param ch Candidate ASCII byte.
     * @return True for ASCII letters, digits, and underscore.
     */
    bool isAsciiIdentContinue(char ch)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        return std::isalnum(uch) != 0 || ch == '_';
    }

    /**
     * @brief Convert one hexadecimal ASCII digit to its numeric value.
     * @param ch Hexadecimal ASCII byte.
     * @param outVal Numeric value from 0 to 15.
     * @return True when ch is a valid hex digit.
     */
    bool hexDigitValue(char ch, uint32_t& outVal)
    {
        if (ch >= '0' && ch <= '9') {
            outVal = static_cast<uint32_t>(ch - '0');
            return true;
        }
        if (ch >= 'a' && ch <= 'f') {
            outVal = static_cast<uint32_t>(10 + (ch - 'a'));
            return true;
        }
        if (ch >= 'A' && ch <= 'F') {
            outVal = static_cast<uint32_t>(10 + (ch - 'A'));
            return true;
        }
        return false;
    }

    /**
     * @brief Encode one Unicode scalar value as UTF-8 bytes.
     * @param out Destination string buffer.
     * @param cp Unicode codepoint value.
     */
    void appendUtf8(std::string& out, uint32_t cp)
    {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    /**
     * @brief Decode one UTF-8 character starting at byte position pos.
     * @param buf Source UTF-8 byte buffer.
     * @param pos Start byte index in buf.
     * @param outCp Decoded Unicode scalar value.
     * @param outLen Consumed UTF-8 byte length.
     * @return True when bytes form valid non-surrogate UTF-8.
     */
    bool decodeUtf8At(const std::string& buf, size_t pos, uint32_t& outCp, size_t& outLen)
    {
        if (pos >= buf.size()) {
            return false;
        }
        const unsigned char b0 = static_cast<unsigned char>(buf[pos]);
        if (b0 < 0x80u) {
            outCp = b0;
            outLen = 1;
            return true;
        }
        if (b0 < 0xC2u || b0 > 0xF4u) {
            return false;
        }
        size_t need = 2;
        uint32_t cp = b0 & 0x1Fu;
        uint32_t minCp = 0x80u;
        if (b0 >= 0xF0u) {
            need = 4;
            cp = b0 & 0x07u;
            minCp = 0x10000u;
        } else if (b0 >= 0xE0u) {
            need = 3;
            cp = b0 & 0x0Fu;
            minCp = 0x800u;
        }
        if (pos + need > buf.size()) {
            return false;
        }
        for (size_t i = 1; i < need; ++i) {
            const unsigned char bx = static_cast<unsigned char>(buf[pos + i]);
            if ((bx & 0xC0u) != 0x80u) {
                return false;
            }
            cp = (cp << 6) | (bx & 0x3Fu);
        }
        if (cp < minCp || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            return false;
        }
        outCp = cp;
        outLen = need;
        return true;
    }

    /**
     * @brief Check if a non-ASCII Unicode scalar value is allowed in a C++23 identifier.
     * @param cp Unicode codepoint value.
     * @return True when codepoint is valid outside control and whitespace ranges.
     */
    bool isValidNonAsciiIdent(uint32_t cp)
    {
        if (cp < 0xA0u || (cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0x10FFFFu) {
            return false;
        }
        if (cp == 0x00A0u || cp == 0x1680u || (cp >= 0x2000u && cp <= 0x200Au) || cp == 0x2028u
            || cp == 0x2029u || cp == 0x202Fu || cp == 0x205Fu || cp == 0x3000u || cp == 0xFEFFu) {
            return false;
        }
        return true;
    }

    /**
     * @brief Check if a UCN codepoint is valid in C++23 identifiers or literals.
     * @param cp Unicode codepoint value.
     * @param forIdentifier True when validating an identifier UCN.
     * @return True when codepoint satisfies ISO §5.3 rules.
     */
    bool isValidUcnCodepoint(uint32_t cp, bool forIdentifier)
    {
        if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            return false;
        }
        if (forIdentifier) {
            return isValidNonAsciiIdent(cp);
        }
        return true;
    }

    /**
     * @brief Look up a Unicode character codepoint for a C++23 named escape.
     * @param name Character name inside braces.
     * @param outCp Output Unicode scalar value.
     * @return True when the name maps to a known Unicode scalar value.
     */
    bool lookupNamedEscape(std::string_view name, uint32_t& outCp)
    {
        if (name.empty()) {
            return false;
        }
        for (char c : name) {
            const bool valid = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-';
            if (!valid) {
                return false;
            }
        }

        if (name.starts_with("LATIN CAPITAL LETTER ") && name.size() == 22) {
            const char letter = name[21];
            if (letter >= 'A' && letter <= 'Z') {
                outCp = static_cast<uint32_t>(letter);
                return true;
            }
        }
        if (name.starts_with("LATIN SMALL LETTER ") && name.size() == 20) {
            const char letter = name[19];
            if (letter >= 'A' && letter <= 'Z') {
                outCp = static_cast<uint32_t>('a' + (letter - 'A'));
                return true;
            }
        }

        struct NamedEntry {
            std::string_view key;
            uint32_t cp;
        };
        static constexpr NamedEntry kTable[] = {
            { "NULL", 0x0000u },
            { "BELL", 0x0007u },
            { "BACKSPACE", 0x0008u },
            { "CHARACTER TABULATION", 0x0009u },
            { "LINE FEED", 0x000Au },
            { "CARRIAGE RETURN", 0x000Du },
            { "SPACE", 0x0020u },
            { "EXCLAMATION MARK", 0x0021u },
            { "QUOTATION MARK", 0x0022u },
            { "NUMBER SIGN", 0x0023u },
            { "DOLLAR SIGN", 0x0024u },
            { "PERCENT SIGN", 0x0025u },
            { "AMPERSAND", 0x0026u },
            { "APOSTROPHE", 0x0027u },
            { "LEFT PARENTHESIS", 0x0028u },
            { "RIGHT PARENTHESIS", 0x0029u },
            { "ASTERISK", 0x002Au },
            { "PLUS SIGN", 0x002Bu },
            { "COMMA", 0x002Cu },
            { "HYPHEN-MINUS", 0x002Du },
            { "FULL STOP", 0x002Eu },
            { "SOLIDUS", 0x002Fu },
            { "DIGIT ZERO", 0x0030u },
            { "DIGIT ONE", 0x0031u },
            { "DIGIT TWO", 0x0032u },
            { "DIGIT THREE", 0x0033u },
            { "DIGIT FOUR", 0x0034u },
            { "DIGIT FIVE", 0x0035u },
            { "DIGIT SIX", 0x0036u },
            { "DIGIT SEVEN", 0x0037u },
            { "DIGIT EIGHT", 0x0038u },
            { "DIGIT NINE", 0x0039u },
            { "COLON", 0x003Au },
            { "SEMICOLON", 0x003Bu },
            { "LESS-THAN SIGN", 0x003Cu },
            { "EQUALS SIGN", 0x003Du },
            { "GREATER-THAN SIGN", 0x003Eu },
            { "QUESTION MARK", 0x003Fu },
            { "COMMERCIAL AT", 0x0040u },
            { "LEFT SQUARE BRACKET", 0x005Bu },
            { "REVERSE SOLIDUS", 0x005Cu },
            { "RIGHT SQUARE BRACKET", 0x005Du },
            { "CIRCUMFLEX ACCENT", 0x005Eu },
            { "LOW LINE", 0x005Fu },
            { "GRAVE ACCENT", 0x0060u },
            { "LEFT CURLY BRACKET", 0x007Bu },
            { "VERTICAL LINE", 0x007Cu },
            { "RIGHT CURLY BRACKET", 0x007Du },
            { "TILDE", 0x007Eu },
            { "NO-BREAK SPACE", 0x00A0u },
            { "GREEK CAPITAL LETTER OMEGA", 0x03A9u },
            { "GREEK SMALL LETTER ALPHA", 0x03B1u },
            { "GREEK SMALL LETTER BETA", 0x03B2u },
            { "GREEK SMALL LETTER PI", 0x03C0u },
            { "EURO SIGN", 0x20ACu },
            { "SNOWMAN", 0x2603u },
            { "WHITE SMILING FACE", 0x263Au },
            { "CAT FACE", 0x1F431u },
        };
        for (const auto& entry : kTable) {
            if (entry.key == name) {
                outCp = entry.cp;
                return true;
            }
        }
        return false;
    }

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
        struct IntSufSpec {
            std::string_view text;
            bool u;
            bool l;
            bool ll;
            bool z;
        };
        static constexpr IntSufSpec kSpecs[] = {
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
        };
        for (const auto& s : kSpecs) {
            if (s.text == suf) {
                outUnsigned = s.u;
                outLong = s.l;
                outLongLong = s.ll;
                outSize = s.z;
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
        if (text == "union") {
            return TokenKind::KwUnion;
        }
        if (text == "protected") {
            return TokenKind::KwProtected;
        }
        if (text == "friend") {
            return TokenKind::KwFriend;
        }
        if (text == "mutable") {
            return TokenKind::KwMutable;
        }
        if (text == "explicit") {
            return TokenKind::KwExplicit;
        }
        if (text == "constinit") {
            return TokenKind::KwConstinit;
        }
        if (text == "thread_local") {
            return TokenKind::KwThreadLocal;
        }
        if (text == "alignas") {
            return TokenKind::KwAlignas;
        }
        if (text == "char8_t") {
            return TokenKind::KwChar8;
        }
        if (text == "char16_t") {
            return TokenKind::KwChar16;
        }
        if (text == "char32_t") {
            return TokenKind::KwChar32;
        }
        if (text == "wchar_t") {
            return TokenKind::KwWchar;
        }
        // [ISO/IEC 14882:2024 §5.5] Alternative operator tokens.
        if (text == "and") {
            return TokenKind::AmpAmp;
        }
        if (text == "and_eq") {
            return TokenKind::AmpEqual;
        }
        if (text == "bitand") {
            return TokenKind::Amp;
        }
        if (text == "bitor") {
            return TokenKind::Pipe;
        }
        if (text == "compl") {
            return TokenKind::Tilde;
        }
        if (text == "not") {
            return TokenKind::Bang;
        }
        if (text == "not_eq") {
            return TokenKind::BangEqual;
        }
        if (text == "or") {
            return TokenKind::PipePipe;
        }
        if (text == "or_eq") {
            return TokenKind::PipeEqual;
        }
        if (text == "xor") {
            return TokenKind::Caret;
        }
        if (text == "xor_eq") {
            return TokenKind::CaretEqual;
        }
        return TokenKind::Identifier;
    }

    /**
     * @brief Construct a Token with default literal fields.
     * @param kind Token kind.
     * @param lexeme Token text payload.
     * @param loc Source start location.
     * @return Initialized Token value.
     */
    Token makeToken(TokenKind kind, std::string lexeme, const SourceLocation& loc)
    {
        Token tok;
        tok.kind = kind;
        tok.lexeme = std::move(lexeme);
        tok.location = loc;
        return tok;
    }

    /**
     * @brief Check if raw[pos..] begins a C++23 raw string literal prefix.
     * @param raw Raw input buffer.
     * @param pos Candidate start byte index.
     * @param outPrefixLen Output byte length through the opening quote.
     * @return True when a valid raw string prefix starts at pos.
     */
    bool matchRawPrefix(const std::string& raw, size_t pos, size_t& outPrefixLen)
    {
        if (pos > 0 && isAsciiIdentContinue(raw[pos - 1])) {
            return false;
        }
        if (pos + 3 < raw.size() && raw[pos] == 'u' && raw[pos + 1] == '8' && raw[pos + 2] == 'R' && raw[pos + 3] == '"') {
            outPrefixLen = 4;
            return true;
        }
        if (pos + 2 < raw.size() && (raw[pos] == 'u' || raw[pos] == 'U' || raw[pos] == 'L') && raw[pos + 1] == 'R' && raw[pos + 2] == '"') {
            outPrefixLen = 3;
            return true;
        }
        if (pos + 1 < raw.size() && raw[pos] == 'R' && raw[pos + 1] == '"') {
            outPrefixLen = 2;
            return true;
        }
        return false;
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
    spliceRawStringAware(file->content);
}

void Lexer::spliceRawStringAware(const std::string& raw)
{
    // [ISO/IEC 14882:2024 §5.2] Phase 1 & 2: normalize CRLF and splice lines outside raw string literals.
    buffer_.reserve(raw.size());
    originalOffsets_.reserve(raw.size());

    auto pushByte = [&](char c, size_t off) {
        buffer_.push_back(c);
        originalOffsets_.push_back(static_cast<uint32_t>(off));
    };

    bool inLineComment = false;
    bool inBlockComment = false;
    bool inStr = false;
    bool inChar = false;

    for (size_t idx = 0; idx < raw.size(); ++idx) {
        const char ch = raw[idx];
        if (ch == '\r' && (idx + 1) < raw.size() && raw[idx + 1] == '\n') {
            continue;
        }

        if (!inLineComment && !inBlockComment && !inStr && !inChar) {
            size_t prefLen = 0;
            if (matchRawPrefix(raw, idx, prefLen)) {
                const size_t delimStart = idx + prefLen;
                size_t delimEnd = delimStart;
                while (delimEnd < raw.size() && raw[delimEnd] != '(' && raw[delimEnd] != ')'
                    && raw[delimEnd] != '\\' && std::isspace(static_cast<unsigned char>(raw[delimEnd])) == 0
                    && (delimEnd - delimStart) <= 16) {
                    ++delimEnd;
                }
                if (delimEnd < raw.size() && raw[delimEnd] == '(') {
                    const std::string_view delim(raw.data() + delimStart, delimEnd - delimStart);
                    for (size_t k = idx; k <= delimEnd; ++k) {
                        if (raw[k] == '\r' && k + 1 < raw.size() && raw[k + 1] == '\n') {
                            continue;
                        }
                        pushByte(raw[k], k);
                    }
                    idx = delimEnd + 1;
                    while (idx < raw.size()) {
                        if (raw[idx] == '\r' && idx + 1 < raw.size() && raw[idx + 1] == '\n') {
                            ++idx;
                            continue;
                        }
                        if (raw[idx] == ')' && idx + 1 + delim.size() < raw.size()
                            && std::string_view(raw.data() + idx + 1, delim.size()) == delim
                            && raw[idx + 1 + delim.size()] == '"') {
                            for (size_t k = 0; k <= delim.size() + 1; ++k) {
                                pushByte(raw[idx + k], idx + k);
                            }
                            idx += delim.size() + 1;
                            break;
                        }
                        pushByte(raw[idx], idx);
                        ++idx;
                    }
                    if (idx >= raw.size()) {
                        break;
                    }
                    continue;
                }
            }
        }

        if (ch == '\\') {
            if ((idx + 1) < raw.size() && raw[idx + 1] == '\n') {
                ++idx;
                continue;
            }
            if ((idx + 2) < raw.size() && raw[idx + 1] == '\r' && raw[idx + 2] == '\n') {
                idx += 2;
                continue;
            }
        }

        if (inLineComment) {
            if (ch == '\n') {
                inLineComment = false;
            }
        } else if (inBlockComment) {
            if (ch == '*' && (idx + 1) < raw.size() && raw[idx + 1] == '/') {
                inBlockComment = false;
            }
        } else if (inStr) {
            if (ch == '\\' && (idx + 1) < raw.size()) {
                pushByte(ch, idx);
                ++idx;
                pushByte(raw[idx], idx);
                continue;
            }
            if (ch == '"') {
                inStr = false;
            }
        } else if (inChar) {
            if (ch == '\\' && (idx + 1) < raw.size()) {
                pushByte(ch, idx);
                ++idx;
                pushByte(raw[idx], idx);
                continue;
            }
            if (ch == '\'') {
                inChar = false;
            }
        } else {
            if (ch == '/' && (idx + 1) < raw.size() && raw[idx + 1] == '/') {
                inLineComment = true;
            } else if (ch == '/' && (idx + 1) < raw.size() && raw[idx + 1] == '*') {
                inBlockComment = true;
            } else if (ch == '"') {
                inStr = true;
            } else if (ch == '\'') {
                inChar = true;
            }
        }

        pushByte(ch, idx);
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
        return makeToken(TokenKind::EndOfFile, "", locationAt(cursor_));
    }

    const size_t start = cursor_;
    const SourceLocation loc = locationAt(start);

    // [ISO/IEC 14882:2024 §5.13.5] Prefixed raw, UTF-8, UTF-16, UTF-32, and wide literals.
    if (peek() == 'u' && peek(1) == '8') {
        if (peek(2) == 'R' && peek(3) == '"') {
            cursor_ += 4;
            return scanStringOrCharLiteral(start, LiteralEncoding::Utf8, false, true, loc);
        }
        if (peek(2) == '"' || peek(2) == '\'') {
            const bool isChar = (peek(2) == '\'');
            cursor_ += 3;
            return scanStringOrCharLiteral(start, LiteralEncoding::Utf8, isChar, false, loc);
        }
    }
    if (peek() == 'u' || peek() == 'U' || peek() == 'L') {
        const LiteralEncoding enc = (peek() == 'u')
            ? LiteralEncoding::Utf16
            : (peek() == 'U' ? LiteralEncoding::Utf32 : LiteralEncoding::Wide);
        if (peek(1) == 'R' && peek(2) == '"') {
            cursor_ += 3;
            return scanStringOrCharLiteral(start, enc, false, true, loc);
        }
        if (peek(1) == '"' || peek(1) == '\'') {
            const bool isChar = (peek(1) == '\'');
            cursor_ += 2;
            return scanStringOrCharLiteral(start, enc, isChar, false, loc);
        }
    }
    if (peek() == 'R' && peek(1) == '"') {
        cursor_ += 2;
        return scanStringOrCharLiteral(start, LiteralEncoding::Ordinary, false, true, loc);
    }

    // [ISO/IEC 14882:2024 §5.10] ASCII, UTF-8, and UCN identifiers.
    const unsigned char u0 = static_cast<unsigned char>(peek());
    if (isAsciiIdentStart(static_cast<char>(u0))
        || (peek() == '\\' && (peek(1) == 'u' || peek(1) == 'U'))
        || u0 >= 0x80u) {
        if (u0 >= 0x80u) {
            uint32_t cp = 0;
            size_t len = 0;
            if (!decodeUtf8At(buffer_, cursor_, cp, len) || !isValidNonAsciiIdent(cp)) {
                advance();
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UTF-8 byte");
                return nextToken();
            }
        }
        return scanIdentifierOrUcn(start, loc);
    }

    const char ch = advance();

    // [ISO/IEC 14882:2024 §5.13.2, §5.13.4] Integer, octal, hex float, and decimal float literals.
    if (std::isdigit(static_cast<unsigned char>(ch)) != 0
        || (ch == '.' && std::isdigit(static_cast<unsigned char>(peek())) != 0)) {
        return scanNumericLiteral(start, ch, loc);
    }

    // [ISO/IEC 14882:2024 §5.13.3] Ordinary character literal.
    if (ch == '\'') {
        return scanStringOrCharLiteral(start, LiteralEncoding::Ordinary, true, false, loc);
    }

    // [ISO/IEC 14882:2024 §5.13.5] Ordinary string literal.
    if (ch == '"') {
        return scanStringOrCharLiteral(start, LiteralEncoding::Ordinary, false, false, loc);
    }

    switch (ch) {
    case '(':
        return makeToken(TokenKind::LParen, "(", loc);
    case ')':
        return makeToken(TokenKind::RParen, ")", loc);
    case '{':
        return makeToken(TokenKind::LBrace, "{", loc);
    case '}':
        return makeToken(TokenKind::RBrace, "}", loc);
    case '[':
        return makeToken(TokenKind::LBracket, "[", loc);
    case ']':
        return makeToken(TokenKind::RBracket, "]", loc);
    case ',':
        return makeToken(TokenKind::Comma, ",", loc);
    case ';':
        return makeToken(TokenKind::Semicolon, ";", loc);
    case '.':
        // [ISO/IEC 14882:2024 §5.12] Lex three consecutive dots as an ellipsis token.
        if (peek() == '.' && peek(1) == '.') {
            advance();
            advance();
            return makeToken(TokenKind::Ellipsis, "...", loc);
        }
        if (peek() == '*') {
            advance();
            return makeToken(TokenKind::DotStar, ".*", loc);
        }
        return makeToken(TokenKind::Dot, ".", loc);
    case '?':
        return makeToken(TokenKind::Question, "?", loc);
    case ':':
        if (peek() == ':') {
            advance();
            return makeToken(TokenKind::ColonColon, "::", loc);
        }
        if (peek() == '>') {
            advance();
            return makeToken(TokenKind::RBracket, ":>", loc);
        }
        return makeToken(TokenKind::Colon, ":", loc);
    case '+':
        if (peek() == '+') {
            advance();
            return makeToken(TokenKind::PlusPlus, "++", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::PlusEqual, "+=", loc);
        }
        return makeToken(TokenKind::Plus, "+", loc);
    case '-':
        if (peek() == '>') {
            advance();
            if (peek() == '*') {
                advance();
                return makeToken(TokenKind::ArrowStar, "->*", loc);
            }
            return makeToken(TokenKind::Arrow, "->", loc);
        }
        if (peek() == '-') {
            advance();
            return makeToken(TokenKind::MinusMinus, "--", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::MinusEqual, "-=", loc);
        }
        return makeToken(TokenKind::Minus, "-", loc);
    case '*':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::StarEqual, "*=", loc);
        }
        return makeToken(TokenKind::Star, "*", loc);
    case '/':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::SlashEqual, "/=", loc);
        }
        return makeToken(TokenKind::Slash, "/", loc);
    case '%':
        if (peek() == '>') {
            advance();
            return makeToken(TokenKind::RBrace, "%>", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::PercentEqual, "%=", loc);
        }
        return makeToken(TokenKind::Percent, "%", loc);
    case '&':
        if (peek() == '&') {
            advance();
            return makeToken(TokenKind::AmpAmp, "&&", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::AmpEqual, "&=", loc);
        }
        return makeToken(TokenKind::Amp, "&", loc);
    case '|':
        if (peek() == '|') {
            advance();
            return makeToken(TokenKind::PipePipe, "||", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::PipeEqual, "|=", loc);
        }
        return makeToken(TokenKind::Pipe, "|", loc);
    case '^':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::CaretEqual, "^=", loc);
        }
        return makeToken(TokenKind::Caret, "^", loc);
    case '~':
        return makeToken(TokenKind::Tilde, "~", loc);
    case '!':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::BangEqual, "!=", loc);
        }
        return makeToken(TokenKind::Bang, "!", loc);
    case '=':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::EqualEqual, "==", loc);
        }
        return makeToken(TokenKind::Equal, "=", loc);
    case '<':
        // [ISO/IEC 14882:2024 §5.4] Maximal-munch <:: exception before :: or > tokens.
        if (peek() == ':') {
            const char next1 = peek(1);
            const char next2 = peek(2);
            if (!(next1 == ':' && next2 != ':' && next2 != '>')) {
                advance();
                return makeToken(TokenKind::LBracket, "<:", loc);
            }
            return makeToken(TokenKind::Less, "<", loc);
        }
        if (peek() == '%') {
            advance();
            return makeToken(TokenKind::LBrace, "<%", loc);
        }
        if (peek() == '<') {
            advance();
            if (peek() == '=') {
                advance();
                return makeToken(TokenKind::ShiftLeftEqual, "<<=", loc);
            }
            return makeToken(TokenKind::ShiftLeft, "<<", loc);
        }
        if (peek() == '=') {
            advance();
            if (peek() == '>') {
                advance();
                return makeToken(TokenKind::Spaceship, "<=>", loc);
            }
            return makeToken(TokenKind::LessEqual, "<=", loc);
        }
        return makeToken(TokenKind::Less, "<", loc);
    case '>':
        if (peek() == '>') {
            advance();
            if (peek() == '=') {
                advance();
                return makeToken(TokenKind::ShiftRightEqual, ">>=", loc);
            }
            return makeToken(TokenKind::ShiftRight, ">>", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::GreaterEqual, ">=", loc);
        }
        return makeToken(TokenKind::Greater, ">", loc);
    default:
        diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, std::string(1, ch));
        return nextToken();
    }
}

Token Lexer::scanIdentifierOrUcn(size_t start, const SourceLocation& loc)
{
    (void)start;
    std::string text;
    while (cursor_ < buffer_.size()) {
        const char ch = peek();
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (isAsciiIdentContinue(ch)) {
            text.push_back(advance());
            continue;
        }
        if (ch == '\\' && (peek(1) == 'u' || peek(1) == 'U')) {
            const bool isWideUcn = (peek(1) == 'U');
            advance();
            advance();
            uint32_t cp = 0;
            bool ok = true;
            if (!isWideUcn && peek() == '{') {
                advance();
                size_t digits = 0;
                while (cursor_ < buffer_.size() && peek() != '}') {
                    uint32_t dv = 0;
                    if (!hexDigitValue(advance(), dv)) {
                        ok = false;
                        break;
                    }
                    cp = (cp << 4) | dv;
                    ++digits;
                    if (cp > 0x10FFFFu) {
                        ok = false;
                    }
                }
                if (peek() == '}') {
                    advance();
                } else {
                    ok = false;
                }
                if (digits == 0) {
                    ok = false;
                }
            } else {
                const size_t need = isWideUcn ? 8u : 4u;
                for (size_t i = 0; i < need; ++i) {
                    uint32_t dv = 0;
                    if (cursor_ >= buffer_.size() || !hexDigitValue(advance(), dv)) {
                        ok = false;
                        break;
                    }
                    cp = (cp << 4) | dv;
                }
            }
            if (!ok || !isValidUcnCodepoint(cp, true)) {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UCN in identifier");
            } else {
                appendUtf8(text, cp);
            }
            continue;
        }
        if (uch >= 0x80u) {
            uint32_t cp = 0;
            size_t len = 0;
            if (!decodeUtf8At(buffer_, cursor_, cp, len) || !isValidNonAsciiIdent(cp)) {
                advance();
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UTF-8 identifier byte");
                continue;
            }
            text.append(buffer_, cursor_, len);
            cursor_ += len;
            continue;
        }
        break;
    }

    const TokenKind kind = classifyKeyword(text);
    return makeToken(kind, std::move(text), loc);
}

Token Lexer::scanNumericLiteral(size_t start, char firstChar, const SourceLocation& loc)
{
    bool isHex = false;
    bool isFloatLit = false;
    uint64_t value = 0;
    std::string numClean;

    if (firstChar == '0' && (peek() == 'x' || peek() == 'X')) {
        isHex = true;
        advance();
        numClean = "0x";
        while (std::isxdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
            const char digit = advance();
            if (digit == '\'') {
                continue;
            }
            numClean.push_back(digit);
            uint32_t dv = 0;
            hexDigitValue(digit, dv);
            value = (value * 16ULL) + dv;
        }
        if (peek() == '.') {
            isFloatLit = true;
            numClean.push_back(advance());
            while (std::isxdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                const char digit = advance();
                if (digit != '\'') {
                    numClean.push_back(digit);
                }
            }
        }
        if (peek() == 'p' || peek() == 'P') {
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
    } else if (firstChar == '0' && (peek() == 'b' || peek() == 'B')) {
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
        isFloatLit = (firstChar == '.');
        numClean.push_back(firstChar);
        if (firstChar != '.') {
            while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                const char digit = advance();
                if (digit != '\'') {
                    numClean.push_back(digit);
                }
            }
            if (peek() == '.' && peek(1) != '.') {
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
        if (!isFloatLit) {
            if (numClean.size() > 1 && numClean[0] == '0') {
                // [ISO/IEC 14882:2024 §5.13.2] Octal integer literal.
                for (char digit : numClean) {
                    if (digit < '0' || digit > '7') {
                        diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid octal digit");
                        break;
                    }
                    value = (value * 8ULL) + static_cast<uint64_t>(digit - '0');
                }
            } else {
                for (char digit : numClean) {
                    value = (value * 10ULL) + static_cast<uint64_t>(digit - '0');
                }
            }
        }
    }

    std::string suffix;
    if (isAsciiIdentStart(peek())) {
        while (isAsciiIdentContinue(peek())) {
            suffix.push_back(advance());
        }
    }

    if (isFloatLit) {
        bool isFloat32 = false;
        bool isLongDouble = false;
        std::string udlSuffix;
        if (suffix == "f" || suffix == "F") {
            isFloat32 = true;
        } else if (suffix == "l" || suffix == "L") {
            isLongDouble = true;
        } else if (!suffix.empty()) {
            udlSuffix = suffix;
        }

        const double parsedVal = isFloat32
            ? static_cast<double>(std::strtof(numClean.c_str(), nullptr))
            : std::strtod(numClean.c_str(), nullptr);
        Token tok = makeToken(TokenKind::FloatLiteral, buffer_.substr(start, cursor_ - start), loc);
        tok.floatValue = parsedVal;
        tok.isFloat32 = isFloat32;
        tok.isLongDouble = isLongDouble;
        tok.udlSuffix = std::move(udlSuffix);
        return tok;
    }

    bool isUnsigned = false;
    bool isLong = false;
    bool isLongLong = false;
    bool isSizeSuffix = false;
    std::string udlSuffix;
    if (!parseBuiltinIntSuffix(suffix, isUnsigned, isLong, isLongLong, isSizeSuffix)) {
        udlSuffix = suffix;
    }

    Token tok = makeToken(TokenKind::IntLiteral, buffer_.substr(start, cursor_ - start), loc);
    tok.intValue = static_cast<int64_t>(value);
    tok.isHex = isHex;
    tok.isUnsigned = isUnsigned;
    tok.isLong = isLong;
    tok.isLongLong = isLongLong;
    tok.isSizeSuffix = isSizeSuffix;
    tok.udlSuffix = std::move(udlSuffix);
    return tok;
}

Token Lexer::scanStringOrCharLiteral(
    size_t start,
    LiteralEncoding enc,
    bool isChar,
    bool isRaw,
    const SourceLocation& loc)
{
    std::string decoded;
    uint32_t firstCp = 0;
    bool hasFirstCp = false;

    if (isRaw) {
        std::string delim;
        while (cursor_ < buffer_.size() && peek() != '(') {
            delim.push_back(advance());
        }
        if (peek() == '(') {
            advance();
        }
        while (cursor_ < buffer_.size()) {
            if (peek() == ')') {
                bool match = true;
                for (size_t i = 0; i < delim.size(); ++i) {
                    if (peek(1 + i) != delim[i]) {
                        match = false;
                        break;
                    }
                }
                if (match && peek(1 + delim.size()) == '"') {
                    cursor_ += 2 + delim.size();
                    break;
                }
            }
            decoded.push_back(advance());
        }
    } else {
        const char quote = isChar ? '\'' : '"';
        size_t charCount = 0;
        while (cursor_ < buffer_.size() && peek() != quote) {
            const char c = advance();
            if (c == '\\' && cursor_ < buffer_.size()) {
                uint32_t cp = 0;
                const std::string esc = decodeEscapeSequence(loc, cp);
                if (!hasFirstCp) {
                    firstCp = cp;
                    hasFirstCp = true;
                }
                ++charCount;
                decoded.append(esc);
            } else if (isChar && static_cast<unsigned char>(c) >= 0x80u) {
                uint32_t cp = static_cast<unsigned char>(c);
                size_t len = 1;
                if (decodeUtf8At(buffer_, cursor_ - 1, cp, len) && len > 1) {
                    decoded.append(buffer_, cursor_ - 1, len);
                    cursor_ += len - 1;
                } else {
                    decoded.push_back(c);
                }
                if (!hasFirstCp) {
                    firstCp = cp;
                    hasFirstCp = true;
                }
                ++charCount;
            } else {
                if (!hasFirstCp) {
                    firstCp = static_cast<unsigned char>(c);
                    hasFirstCp = true;
                }
                ++charCount;
                decoded.push_back(c);
            }
        }
        if (peek() == quote) {
            advance();
        }
        if (isChar) {
            // [ISO/IEC 14882:2024 §5.13.3] P2362R3: prefixed character literals require one code unit.
            if (enc != LiteralEncoding::Ordinary && charCount > 1) {
                diagnostics_.emitError(
                    DiagnosticId::UnexpectedCharacter, loc, "multi-character literal cannot have an encoding prefix");
            } else if (enc == LiteralEncoding::Utf8 && firstCp > 0x7Fu) {
                diagnostics_.emitError(
                    DiagnosticId::UnexpectedCharacter, loc, "character not encodable in one UTF-8 code unit");
            } else if (enc == LiteralEncoding::Utf16 && firstCp > 0xFFFFu) {
                diagnostics_.emitError(
                    DiagnosticId::UnexpectedCharacter, loc, "character not encodable in one UTF-16 code unit");
            }
        }
    }

    bool hasValidIdentStart = isAsciiIdentStart(peek())
        || (peek() == '\\' && (peek(1) == 'u' || peek(1) == 'U'));
    if (!hasValidIdentStart && static_cast<unsigned char>(peek()) >= 0x80u) {
        uint32_t cp = 0;
        size_t len = 0;
        hasValidIdentStart = decodeUtf8At(buffer_, cursor_, cp, len) && isValidNonAsciiIdent(cp);
    }
    std::string udlSuffix;
    if (hasValidIdentStart) {
        Token sufTok = scanIdentifierOrUcn(cursor_, loc);
        udlSuffix = std::move(sufTok.lexeme);
    }

    if (isChar) {
        Token tok = makeToken(TokenKind::CharLiteral, buffer_.substr(start, cursor_ - start), loc);
        tok.intValue = static_cast<int64_t>(firstCp);
        tok.encoding = enc;
        tok.udlSuffix = std::move(udlSuffix);
        return tok;
    }

    Token tok = makeToken(TokenKind::StringLiteral, std::move(decoded), loc);
    tok.encoding = enc;
    tok.udlSuffix = std::move(udlSuffix);
    return tok;
}

std::string Lexer::decodeEscapeSequence(const SourceLocation& loc, uint32_t& outCodepoint)
{
    const char esc = advance();
    switch (esc) {
    case 'a':
        outCodepoint = '\a';
        return std::string(1, '\a');
    case 'b':
        outCodepoint = '\b';
        return std::string(1, '\b');
    case 'f':
        outCodepoint = '\f';
        return std::string(1, '\f');
    case 'n':
        outCodepoint = '\n';
        return std::string(1, '\n');
    case 'r':
        outCodepoint = '\r';
        return std::string(1, '\r');
    case 't':
        outCodepoint = '\t';
        return std::string(1, '\t');
    case 'v':
        outCodepoint = '\v';
        return std::string(1, '\v');
    case '?':
        outCodepoint = '?';
        return "?";
    case '\\':
        outCodepoint = '\\';
        return "\\";
    case '"':
        outCodepoint = '"';
        return "\"";
    case '\'':
        outCodepoint = '\'';
        return "'";
    case 'x': {
        uint32_t cp = 0;
        if (peek() == '{') {
            advance();
            size_t digits = 0;
            bool ok = true;
            while (cursor_ < buffer_.size() && peek() != '}') {
                uint32_t dv = 0;
                if (!hexDigitValue(advance(), dv)) {
                    ok = false;
                    break;
                }
                cp = (cp << 4) | dv;
                ++digits;
            }
            if (peek() == '}') {
                advance();
            } else {
                ok = false;
            }
            if (!ok || digits == 0) {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid hex escape");
            }
        } else {
            size_t digits = 0;
            while (cursor_ < buffer_.size() && digits < 2) {
                uint32_t dv = 0;
                if (!hexDigitValue(peek(), dv)) {
                    break;
                }
                advance();
                cp = (cp << 4) | dv;
                ++digits;
            }
            if (digits == 0) {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "empty hex escape");
            }
        }
        outCodepoint = cp;
        if (cp <= 0xFFu) {
            return std::string(1, static_cast<char>(cp));
        }
        std::string utf8;
        appendUtf8(utf8, cp);
        return utf8;
    }
    case 'u':
    case 'U': {
        const bool isWide = (esc == 'U');
        uint32_t cp = 0;
        bool ok = true;
        if (!isWide && peek() == '{') {
            advance();
            size_t digits = 0;
            while (cursor_ < buffer_.size() && peek() != '}') {
                uint32_t dv = 0;
                if (!hexDigitValue(advance(), dv)) {
                    ok = false;
                    break;
                }
                cp = (cp << 4) | dv;
                ++digits;
                if (cp > 0x10FFFFu) {
                    ok = false;
                }
            }
            if (peek() == '}') {
                advance();
            } else {
                ok = false;
            }
            if (digits == 0) {
                ok = false;
            }
        } else {
            const size_t need = isWide ? 8u : 4u;
            for (size_t i = 0; i < need; ++i) {
                uint32_t dv = 0;
                if (cursor_ >= buffer_.size() || !hexDigitValue(advance(), dv)) {
                    ok = false;
                    break;
                }
                cp = (cp << 4) | dv;
            }
        }
        if (!ok || !isValidUcnCodepoint(cp, false)) {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UCN escape");
            outCodepoint = 0;
            return "";
        }
        outCodepoint = cp;
        std::string utf8;
        appendUtf8(utf8, cp);
        return utf8;
    }
    case 'N': {
        if (peek() != '{') {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "expected '{' after \\N");
            outCodepoint = 'N';
            return "N";
        }
        advance();
        std::string name;
        while (cursor_ < buffer_.size() && peek() != '}') {
            name.push_back(advance());
        }
        if (peek() == '}') {
            advance();
        }
        uint32_t cp = 0;
        if (!lookupNamedEscape(name, cp)) {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid named escape");
            outCodepoint = 0;
            return "";
        }
        outCodepoint = cp;
        std::string utf8;
        appendUtf8(utf8, cp);
        return utf8;
    }
    default:
        if (esc >= '0' && esc <= '7') {
            uint32_t val = static_cast<uint32_t>(esc - '0');
            for (int i = 0; i < 2; ++i) {
                const char next = peek();
                if (next >= '0' && next <= '7') {
                    advance();
                    val = (val * 8u) + static_cast<uint32_t>(next - '0');
                } else {
                    break;
                }
            }
            outCodepoint = val;
            return std::string(1, static_cast<char>(val));
        }
        outCodepoint = static_cast<unsigned char>(esc);
        return std::string(1, esc);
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
