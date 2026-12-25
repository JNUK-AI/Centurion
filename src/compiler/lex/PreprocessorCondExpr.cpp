/**
 * @file PreprocessorCondExpr.cpp
 * @brief Recursive-descent evaluator for expanded C++23 preprocessor conditional expressions.
 */
#include "PreprocessorInternal.hpp"

#include <cctype>

/// @cond INTERNAL
namespace compiler::lex {

namespace {

/**
 * @brief Recursive-descent evaluator for expanded C++23 preprocessor conditional expressions.
 */
class CondExprParser {
public:
    /**
     * @brief Construct a parser over an expanded preprocessor expression string.
     * @param src Expanded constant expression text.
     */
    explicit CondExprParser(std::string_view src)
        : src_(src)
    {
    }

    /**
     * @brief Parse and evaluate a full constant expression.
     * @return Evaluated signed 64-bit integer result.
     */
    int64_t eval()
    {
        return parseTernary();
    }

private:
    /**
     * @brief Advance cursor past ASCII whitespace.
     */
    void skipWs()
    {
        while ((pos_ < src_.size()) && ((src_[pos_] == ' ') || (src_[pos_] == '\t') || (src_[pos_] == '\r'))) {
            ++pos_;
        }
    }

    /**
     * @brief Match a two-character operator at the current cursor position.
     * @param op Exact two-character string.
     * @return True when matched and consumed.
     */
    bool match2(const char* op)
    {
        skipWs();
        if ((pos_ + 1 < src_.size()) && (src_[pos_] == op[0]) && (src_[pos_ + 1] == op[1])) {
            pos_ += 2;
            return true;
        }
        return false;
    }

    /**
     * @brief Match a single-character operator without matching a doubled follow-up.
     * @param ch Target operator character.
     * @param disallowSecond Optional second character that invalidates this match.
     * @return True when matched and consumed.
     */
    bool match1(char ch, char disallowSecond = '\0')
    {
        skipWs();
        if ((pos_ < src_.size()) && (src_[pos_] == ch)) {
            if ((disallowSecond != '\0') && (pos_ + 1 < src_.size()) && (src_[pos_ + 1] == disallowSecond)) {
                return false;
            }
            ++pos_;
            return true;
        }
        return false;
    }

    bool matchKeywordOp(std::string_view kw)
    {
        skipWs();
        if (src_.substr(pos_).starts_with(kw)) {
            const size_t end = pos_ + kw.size();
            if ((end >= src_.size()) || !isIdentChar(src_[end])) {
                pos_ = end;
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Parse ternary conditional expression (a ? b : c).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseTernary()
    {
        const int64_t cond = parseLogicalOr();
        if (match1('?')) {
            const int64_t thenVal = parseTernary();
            match1(':');
            const int64_t elseVal = parseTernary();
            return cond != 0 ? thenVal : elseVal;
        }
        return cond;
    }

    /**
     * @brief Parse logical OR expression (a || b).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseLogicalOr()
    {
        int64_t v = parseLogicalAnd();
        while (match2("||") || matchKeywordOp("or")) {
            const int64_t rhs = parseLogicalAnd();
            v                 = ((v != 0) || (rhs != 0)) ? 1 : 0;
        }
        return v;
    }

    /**
     * @brief Parse logical AND expression (a && b).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseLogicalAnd()
    {
        int64_t v = parseBitOr();
        while (match2("&&") || matchKeywordOp("and")) {
            const int64_t rhs = parseBitOr();
            v                 = ((v != 0) && (rhs != 0)) ? 1 : 0;
        }
        return v;
    }

    /**
     * @brief Parse bitwise OR expression (a | b).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseBitOr()
    {
        int64_t v = parseBitXor();
        while (match1('|', '|') || matchKeywordOp("bitor")) {
            v = static_cast<int64_t>(static_cast<uint64_t>(v) | static_cast<uint64_t>(parseBitXor()));
        }
        return v;
    }

    /**
     * @brief Parse bitwise XOR expression (a ^ b).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseBitXor()
    {
        int64_t v = parseBitAnd();
        while (match1('^') || matchKeywordOp("xor")) {
            v = static_cast<int64_t>(static_cast<uint64_t>(v) ^ static_cast<uint64_t>(parseBitAnd()));
        }
        return v;
    }

    /**
     * @brief Parse bitwise AND expression (a & b).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseBitAnd()
    {
        int64_t v = parseEquality();
        while (match1('&', '&') || matchKeywordOp("bitand")) {
            v = static_cast<int64_t>(static_cast<uint64_t>(v) & static_cast<uint64_t>(parseEquality()));
        }
        return v;
    }

    /**
     * @brief Parse equality expressions (== and !=).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseEquality()
    {
        int64_t v = parseRelational();
        while (true) {
            if (match2("==")) {
                v = (v == parseRelational()) ? 1 : 0;
            } else if (match2("!=") || matchKeywordOp("not_eq")) {
                v = (v != parseRelational()) ? 1 : 0;
            } else {
                break;
            }
        }
        return v;
    }

    /**
     * @brief Parse relational expressions (<, <=, >, >=).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseRelational()
    {
        int64_t v = parseShift();
        while (true) {
            if (match2("<=")) {
                v = (v <= parseShift()) ? 1 : 0;
            } else if (match2(">=")) {
                v = (v >= parseShift()) ? 1 : 0;
            } else if (match1('<', '<')) {
                v = (v < parseShift()) ? 1 : 0;
            } else if (match1('>', '>')) {
                v = (v > parseShift()) ? 1 : 0;
            } else {
                break;
            }
        }
        return v;
    }

    /**
     * @brief Parse bitwise shift expressions (<< and >>).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseShift()
    {
        int64_t v = parseAdd();
        while (true) {
            if (match2("<<")) {
                const int64_t rhs = parseAdd();
                v                 = ((rhs >= 0) && (rhs < 64))
                                    ? static_cast<int64_t>(static_cast<uint64_t>(v) << static_cast<uint64_t>(rhs))
                                    : 0;
            } else if (match2(">>")) {
                const int64_t rhs = parseAdd();
                v                 = static_cast<int64_t>(
                    ((rhs >= 0) && (rhs < 64)) ? (static_cast<uint64_t>(v) >> static_cast<uint64_t>(rhs)) : 0);
            } else {
                break;
            }
        }
        return v;
    }

    /**
     * @brief Parse additive expressions (+ and -).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseAdd()
    {
        int64_t v = parseMul();
        while (true) {
            if (match1('+')) {
                v += parseMul();
            } else if (match1('-')) {
                v -= parseMul();
            } else {
                break;
            }
        }
        return v;
    }

    /**
     * @brief Parse multiplicative expressions (*, /, and %).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseMul()
    {
        int64_t v = parseUnary();
        while (true) {
            if (match1('*')) {
                v *= parseUnary();
            } else if (match1('/')) {
                const int64_t rhs = parseUnary();
                v                 = (rhs != 0) ? (v / rhs) : 0;
            } else if (match1('%')) {
                const int64_t rhs = parseUnary();
                v                 = (rhs != 0) ? (v % rhs) : 0;
            } else {
                break;
            }
        }
        return v;
    }

    /**
     * @brief Decode one hex or decimal digit byte into its numeric value.
     * @param c Digit character.
     * @param outVal Numeric value on success.
     * @return True when c is an ASCII hexadecimal digit.
     */
    static bool hexOrDecDigit(char c, int& outVal)
    {
        if ((c >= '0') && (c <= '9')) {
            outVal = c - '0';
            return true;
        }
        if ((c >= 'a') && (c <= 'f')) {
            outVal = 10 + (c - 'a');
            return true;
        }
        if ((c >= 'A') && (c <= 'F')) {
            outVal = 10 + (c - 'A');
            return true;
        }
        return false;
    }

    /**
     * @brief Determine numeric base and digit start offset for an integer literal token.
     * @param numTok Cleaned integer literal without digit separators or suffixes.
     * @param outBase Detected radix (2, 8, 10, or 16).
     * @return Start byte index of the first digit.
     */
    static size_t detectIntBase(std::string_view numTok, int& outBase)
    {
        outBase = 10;
        if ((numTok.size() > 2) && (numTok[0] == '0') && ((numTok[1] == 'x') || (numTok[1] == 'X'))) {
            outBase = 16;
            return 2;
        }
        if ((numTok.size() > 2) && (numTok[0] == '0') && ((numTok[1] == 'b') || (numTok[1] == 'B'))) {
            outBase = 2;
            return 2;
        }
        if ((numTok.size() > 1) && (numTok[0] == '0')) {
            outBase = 8;
            return 1;
        }
        return 0;
    }

    /**
     * @brief Return true when current position holds a standalone '!' operator.
     * @return True for '!' not followed by '='.
     */
    bool isLogicalNotOp() const
    {
        if (src_[pos_] != '!') {
            return false;
        }
        return !matchesPair(src_, pos_, '!', '=');
    }

    /**
     * @brief Parse a single-quoted character literal inside a preprocessor expression.
     * @return Character value as signed 64-bit integer.
     */
    int64_t parseCharLiteral()
    {
        ++pos_;
        int64_t val = 0;
        if (pos_ < src_.size()) {
            if ((src_[pos_] == '\\') && ((pos_ + 1) < src_.size())) {
                ++pos_;
                switch (src_[pos_]) {
                case 'n':
                    val = '\n';
                    break;
                case 't':
                    val = '\t';
                    break;
                case 'r':
                    val = '\r';
                    break;
                case '0':
                    val = '\0';
                    break;
                default:
                    val = static_cast<unsigned char>(src_[pos_]);
                    break;
                }
            } else {
                val = static_cast<unsigned char>(src_[pos_]);
            }
            ++pos_;
        }
        if ((pos_ < src_.size()) && (src_[pos_] == '\'')) {
            ++pos_;
        }
        return val;
    }

    /**
     * @brief Strip integer literal suffix bytes from the tail of numTok.
     * @param numTok Cleaned numeric token modified in place.
     */
    static void stripIntLiteralSuffix(std::string& numTok)
    {
        while (!numTok.empty()) {
            const char back = numTok.back();
            const bool isSuf
                = (back == 'u') || (back == 'U') || (back == 'l') || (back == 'L') || (back == 'z') || (back == 'Z');
            if (!isSuf) {
                break;
            }
            numTok.pop_back();
        }
    }

    /**
     * @brief Parse a decimal, octal, binary, or hexadecimal integer literal.
     * @return Parsed signed 64-bit integer value.
     */
    int64_t parseNumberLiteral()
    {
        size_t end = pos_;
        while ((end < src_.size())
            && ((std::isalnum(static_cast<unsigned char>(src_[end])) != 0) || (src_[end] == '\''))) {
            ++end;
        }
        std::string numTok;
        for (size_t i = pos_; i < end; ++i) {
            if (src_[i] != '\'') {
                numTok.push_back(src_[i]);
            }
        }
        pos_ = end;
        stripIntLiteralSuffix(numTok);
        if (numTok.empty()) {
            return 0;
        }
        int base              = 10;
        const size_t numStart = detectIntBase(numTok, base);
        uint64_t val          = 0;
        for (size_t i = numStart; i < numTok.size(); ++i) {
            int digit = 0;
            if (!hexOrDecDigit(numTok[i], digit) || (digit >= base)) {
                break;
            }
            val = (val * static_cast<uint64_t>(base)) + static_cast<uint64_t>(digit);
        }
        return static_cast<int64_t>(val);
    }

    /**
     * @brief Parse unary expressions (!, ~, +, and -).
     * @return Evaluated 64-bit integer value.
     */
    int64_t parseUnary()
    {
        skipWs();
        if (pos_ >= src_.size()) {
            return parsePrimary();
        }
        if (isLogicalNotOp()) {
            ++pos_;
            return parseUnary() == 0 ? 1 : 0;
        }
        if (matchKeywordOp("not")) {
            return parseUnary() == 0 ? 1 : 0;
        }
        if ((src_[pos_] == '~') || matchKeywordOp("compl")) {
            if (src_[pos_] == '~') {
                ++pos_;
            }
            return static_cast<int64_t>(~static_cast<uint64_t>(parseUnary()));
        }
        if (src_[pos_] == '+') {
            ++pos_;
            return parseUnary();
        }
        if (src_[pos_] == '-') {
            ++pos_;
            return -parseUnary();
        }
        return parsePrimary();
    }

    /**
     * @brief Parse parenthesized expression, integer literal, char literal, or identifier.
     * @return Evaluated 64-bit integer value.
     */
    int64_t parsePrimary()
    {
        skipWs();
        if (pos_ >= src_.size()) {
            return 0;
        }
        if (src_[pos_] == '(') {
            ++pos_;
            const int64_t inner = parseTernary();
            match1(')');
            return inner;
        }
        if (src_[pos_] == '\'') {
            return parseCharLiteral();
        }
        if (std::isdigit(static_cast<unsigned char>(src_[pos_])) != 0) {
            return parseNumberLiteral();
        }
        if (isIdentStart(src_[pos_])) {
            size_t end = pos_ + 1;
            while ((end < src_.size()) && isIdentChar(src_[end])) {
                ++end;
            }
            const std::string_view ident = src_.substr(pos_, end - pos_);
            pos_                         = end;
            return (ident == "true") ? 1 : 0;
        }
        ++pos_;
        return 0;
    }

    std::string_view src_; ///< Constant expression text view.
    size_t pos_ { 0 }; ///< Active byte cursor.
};

} // namespace

int64_t evalCondExpr(std::string_view expr)
{
    CondExprParser parser(expr);
    return parser.eval();
}

} // namespace compiler::lex
/// @endcond
