/**
 * @file Lexer.hpp
 * @brief Translation phases 1-3 preprocessor normalisation and C++23 lexer.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/lex/Token.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace compiler::lex {

/**
 * @brief Converts a C++23 source buffer into a token stream.
 * @satisfies REQ-CPP23-5-01-L02
 * @satisfies REQ-CPP23-5-02-L02
 */
class Lexer {
public:
    /**
     * @brief Construct a lexer over one registered source file.
     * @param sourceManager Source buffer registry.
     * @param diagnostics Diagnostic output engine.
     * @param fileId One-based identifier of the input file.
     * @satisfies REQ-CPP23-5-01-L02
     */
    Lexer(const compiler::diag::SourceManager& sourceManager, compiler::diag::DiagnosticsEngine& diagnostics,
        uint32_t fileId);

    /**
     * @brief Tokenise the full source file up to EndOfFile.
     * @return Ordered vector of tokens ending with EndOfFile.
     * @satisfies REQ-CPP23-5-01-L02
     */
    std::vector<Token> tokenize();

    /**
     * @brief Read and return the next token from the normalised buffer.
     * @return Next lexical token.
     * @satisfies REQ-CPP23-5-01-L02
     */
    Token nextToken();

private:
    /**
     * @brief Normalise line endings and splice lines outside raw string literals.
     * @param raw Raw source file contents.
     * @satisfies REQ-CPP23-5-01-L02
     */
    void spliceRawStringAware(const std::string& raw);

    /**
     * @brief Scan an identifier, keyword, alternative token, or UCN identifier.
     * @param start Start byte offset in buffer_.
     * @param loc Start source location.
     * @return Scanned identifier or keyword token.
     * @satisfies REQ-CPP23-5-01-L02
     * @satisfies REQ-CPP23-5-02-L02
     */
    Token scanIdentifierOrUcn(size_t start, const compiler::diag::SourceLocation& loc);

    /**
     * @brief Scan an integer, floating-point, or user-defined numeric literal.
     * @param start Start byte offset in buffer_.
     * @param firstChar First consumed byte of the literal.
     * @param loc Start source location.
     * @return Scanned numeric literal token.
     * @satisfies REQ-CPP23-5-01-L02
     * @satisfies REQ-CPP23-5-02-L02
     */
    Token scanNumericLiteral(size_t start, char firstChar, const compiler::diag::SourceLocation& loc);

    /**
     * @brief Scan a character or string literal with optional encoding and raw mode.
     * @param start Start byte offset in buffer_.
     * @param enc Character or string literal encoding prefix.
     * @param isChar True for character literal, false for string literal.
     * @param isRaw True for raw string literal.
     * @param loc Start source location.
     * @return Scanned character or string literal token.
     * @satisfies REQ-CPP23-5-01-L03
     * @satisfies REQ-CPP23-5-02-L02
     */
    Token scanStringOrCharLiteral(
        size_t start, LiteralEncoding enc, bool isChar, bool isRaw, const compiler::diag::SourceLocation& loc);

    /**
     * @brief Decode a backslash escape sequence into UTF-8 bytes.
     * @param loc Source location for invalid escape diagnostics.
     * @param outCodepoint Decoded Unicode scalar value when available.
     * @return Decoded UTF-8 byte sequence.
     * @satisfies REQ-CPP23-5-01-L03
     * @satisfies REQ-CPP23-5-02-L02
     */
    std::string decodeEscapeSequence(const compiler::diag::SourceLocation& loc, uint32_t& outCodepoint);

    /**
     * @brief Advance past whitespace and line/block comments.
     * @satisfies REQ-CPP23-5-01-L03
     */
    void skipWhitespaceAndComments();

    /**
     * @brief Return a character at lookahead offset without advancing.
     * @param lookahead Zero-based offset from current cursor.
     * @return Byte at offset or null character at end.
     * @satisfies REQ-CPP23-5-01-L03
     */
    char peek(size_t lookahead = 0) const;

    /**
     * @brief Consume and return the current character.
     * @return Consumed character.
     * @satisfies REQ-CPP23-5-01-L03
     */
    char advance();

    /**
     * @brief Map current offset to a SourceLocation.
     * @param normalisedOffset Offset inside the spliced buffer.
     * @return SourceLocation in the original source file.
     * @satisfies REQ-CPP23-5-01-L03
     */
    compiler::diag::SourceLocation locationAt(size_t normalisedOffset) const;

    const compiler::diag::SourceManager& sourceManager_; ///< Source file registry.
    compiler::diag::DiagnosticsEngine& diagnostics_; ///< Diagnostic sink.
    uint32_t fileId_; ///< Target source file id.
    std::string buffer_; ///< Phase 2 line-spliced text buffer.
    std::vector<uint32_t> originalOffsets_; ///< Original file offsets per buffer byte.
    size_t cursor_ { 0 }; ///< Current scan position in buffer_.
};

} // namespace compiler::lex
