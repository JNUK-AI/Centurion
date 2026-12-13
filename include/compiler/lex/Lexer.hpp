/**
 * @file Lexer.hpp
 * @brief Translation phases 1-3 preprocessor normalization and C++23 lexer.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/lex/Token.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace compiler {

/**
 * @brief Converts a C++23 source buffer into a token stream.
 */
class Lexer {
public:
    /**
     * @brief Construct a lexer over one registered source file.
     * @param sourceManager Source buffer registry.
     * @param diagnostics Diagnostic output engine.
     * @param fileId One-based identifier of the input file.
     */
    Lexer(const SourceManager& sourceManager, DiagnosticsEngine& diagnostics, uint32_t fileId);

    /**
     * @brief Tokenize the full source file up to EndOfFile.
     * @return Ordered vector of tokens ending with EndOfFile.
     */
    std::vector<Token> tokenize();

    /**
     * @brief Read and return the next token from the normalized buffer.
     * @return Next lexical token.
     */
    Token nextToken();

private:
    /**
     * @brief Advance past whitespace and line/block comments.
     */
    void skipWhitespaceAndComments();

    /**
     * @brief Return a character at lookahead offset without advancing.
     * @param lookahead Zero-based offset from current cursor.
     * @return Byte at offset or null character at end.
     */
    char peek(size_t lookahead = 0) const;

    /**
     * @brief Consume and return the current character.
     * @return Consumed character.
     */
    char advance();

    /**
     * @brief Map current offset to a SourceLocation.
     * @param normalizedOffset Offset inside the spliced buffer.
     * @return SourceLocation in the original source file.
     */
    SourceLocation locationAt(size_t normalizedOffset) const;

    const SourceManager& sourceManager_; ///< Source file registry.
    DiagnosticsEngine& diagnostics_; ///< Diagnostic sink.
    uint32_t fileId_; ///< Target source file id.
    std::string buffer_; ///< Phase 2 line-spliced text buffer.
    std::vector<uint32_t> originalOffsets_; ///< Original file offsets per buffer byte.
    size_t cursor_ { 0 }; ///< Current scan position in buffer_.
};

} // namespace compiler
