/**
 * @file fuzz_preprocessor.cpp
 * @brief Bounded libFuzzer smoke harness for Preprocessor directives and macro expansion.
 */

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/lex/Preprocessor.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>

/**
 * @brief Execute preprocessor on arbitrary fuzz input bytes with no include search paths.
 * @param data Pointer to fuzz input buffer.
 * @param size Length of fuzz input buffer in bytes.
 * @return Zero on completion.
 */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size == 0U) {
        return 0;
    }
    const bool isFreestanding = (data[0] & 1U) != 0U;
    size_t bodyLen            = size - 1U;
    if (bodyLen > 512U) {
        bodyLen = 512U;
    }
    const std::string input(reinterpret_cast<const char*>(data + 1U), bodyLen);
    compiler::diag::DiagnosticsEngine diag;
    compiler::lex::Preprocessor pp(diag, isFreestanding);
    const std::string output = pp.preprocess("<fuzz>", input);
    assert(output.size() <= (16U * 1024U * 1024U));
    if (input.empty() && !diag.hasErrors()) {
        assert(output.empty());
    }
    return 0;
}
