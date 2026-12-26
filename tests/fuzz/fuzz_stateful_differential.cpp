/**
 * @file fuzz_stateful_differential.cpp
 * @brief Stateful differential libFuzzer target checking shadow invariants across diag, source, type, and PP APIs.
 */

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/lex/Preprocessor.hpp"
#include "compiler/parse/TypeSystem.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

/**
 * @brief Compute expected line and column by direct byte scan over a shadow buffer.
 * @param content Shadow source file text.
 * @param offset Requested byte offset (clamped to content.size()).
 * @return Pair of one-based line and column numbers.
 */
std::pair<uint32_t, uint32_t> shadowResolveLineCol(const std::string& content, uint32_t offset)
{
    const size_t clamped = (offset > content.size()) ? content.size() : static_cast<size_t>(offset);
    uint32_t line        = 1U;
    uint32_t col         = 1U;
    for (size_t idx = 0U; idx < clamped; ++idx) {
        if (content[idx] == '\n') {
            ++line;
            col = 1U;
        } else {
            ++col;
        }
    }
    return { line, col };
}

/**
 * @brief Verify shadow Preprocessor macro definitions and undefs against expanded output.
 * @param shadowMacros Map from macro slot index (0..3) to active numeric value.
 */
void verifyShadowPreprocessor(const std::unordered_map<uint8_t, uint8_t>& shadowMacros)
{
    if (shadowMacros.empty()) {
        return;
    }
    std::string ppSrc;
    for (uint8_t slot = 0U; slot < 4U; ++slot) {
        const std::string macroName = "M" + std::to_string(slot);
        const auto it               = shadowMacros.find(slot);
        if (it != shadowMacros.end()) {
            ppSrc += "#define " + macroName + " " + std::to_string(static_cast<uint32_t>(it->second) + 10U) + "\n";
        } else {
            ppSrc += "#undef " + macroName + "\n";
        }
    }
    for (uint8_t slot = 0U; slot < 4U; ++slot) {
        if (shadowMacros.contains(slot)) {
            ppSrc += "M" + std::to_string(slot) + " ";
        }
    }
    compiler::diag::DiagnosticsEngine ppDiag;
    compiler::lex::Preprocessor pp(ppDiag, true);
    const std::string output = pp.preprocess("<fuzz>", ppSrc);
    assert(!ppDiag.hasErrors());
    assert(output.size() <= (16U * 1024U * 1024U));
    for (const auto& [slot, val] : shadowMacros) {
        const std::string expected = std::to_string(static_cast<uint32_t>(val) + 10U);
        assert(output.find(expected) != std::string::npos);
    }
}

/**
 * @brief Verify byte-for-byte readback of a stored source buffer against the shadow copy.
 * @param sm SourceManager under test.
 * @param fid File identifier returned by addFile.
 * @param expected Shadow copy of the stored file content.
 */
void verifyReadback(const compiler::diag::SourceManager& sm, uint32_t fid, const std::string& expected)
{
    const compiler::diag::SourceFile* file = sm.getFile(fid);
    assert(file != nullptr);
    assert(file->content.size() == expected.size());
    for (size_t idx = 0U; idx < expected.size(); ++idx) {
        assert(file->content[idx] == expected[idx]);
    }
}

/**
 * @brief Verify canonical interning and ISO C++23 reference collapsing for a builtin type.
 * @param ts TypeSystem under test.
 * @param arg Fuzz byte selecting the built-in scalar kind.
 */
void verifyTypeSystemRefCollapse(compiler::parse::TypeSystem& ts, uint8_t arg)
{
    constexpr std::array<compiler::parse::BuiltinTypeKind, 6> kKinds = {
        compiler::parse::BuiltinTypeKind::Bool,
        compiler::parse::BuiltinTypeKind::Char,
        compiler::parse::BuiltinTypeKind::Int,
        compiler::parse::BuiltinTypeKind::UInt,
        compiler::parse::BuiltinTypeKind::Long,
        compiler::parse::BuiltinTypeKind::Float64,
    };
    const compiler::parse::QualType base = ts.getBuiltin(kKinds[arg % kKinds.size()]);
    assert(base.isValid());
    assert(ts.getPointerTo(base) == ts.getPointerTo(base));
    const compiler::parse::QualType lref = ts.getLValueRefTo(base);
    const compiler::parse::QualType rref = ts.getRValueRefTo(base);
    assert(ts.getLValueRefTo(rref) == lref);
    assert(ts.getRValueRefTo(lref) == lref);
}

/**
 * @brief Count error entries recorded inside a shadow severity vector.
 * @param severities Shadow diagnostic effective severities.
 * @return Number of DiagnosticSeverity::Error entries.
 */
uint32_t countShadowErrors(const std::vector<compiler::diag::DiagnosticSeverity>& severities)
{
    uint32_t count = 0U;
    for (compiler::diag::DiagnosticSeverity sev : severities) {
        if (sev == compiler::diag::DiagnosticSeverity::Error) {
            ++count;
        }
    }
    return count;
}

} // namespace

/**
 * @brief Run a stateful sequence of operations against compiler subsystems and verify shadow invariants.
 * @param data Pointer to fuzz input buffer.
 * @param size Length of fuzz input buffer in bytes.
 * @return Zero on completion.
 */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const size_t len = (size > 512U) ? 512U : size;
    compiler::diag::SourceManager sm;
    compiler::diag::DiagnosticsEngine diag;
    compiler::parse::TypeSystem ts;

    std::vector<std::string> shadowFiles;
    std::vector<compiler::diag::DiagnosticSeverity> shadowDiags;
    std::vector<size_t> shadowSnapshots;
    std::unordered_map<uint8_t, uint8_t> shadowMacros;
    uint32_t shadowErrors = 0U;
    bool shadowWerr       = false;

    for (size_t pos = 0U; (pos + 2U) <= len; pos += 2U) {
        const uint8_t op  = data[pos];
        const uint8_t arg = data[pos + 1U];
        switch (op % 8U) {
        case 0U: {
            if (shadowFiles.size() < 16U) {
                std::string content;
                const size_t lines = static_cast<size_t>(arg % 5U) + 1U;
                for (size_t li = 0U; li < lines; ++li) {
                    content += "x=" + std::to_string((arg + li) % 10U) + ";\n";
                }
                const uint32_t fid = sm.addFile("f" + std::to_string(shadowFiles.size()) + ".cpp", content);
                shadowFiles.push_back(std::move(content));
                assert(fid == static_cast<uint32_t>(shadowFiles.size()));
                assert(sm.fileCount() == shadowFiles.size());
                verifyReadback(sm, fid, shadowFiles.back());
            }
            break;
        }
        case 1U: {
            if (!shadowFiles.empty()) {
                const size_t fIdx   = static_cast<size_t>(arg % shadowFiles.size());
                const uint32_t fid  = static_cast<uint32_t>(fIdx + 1U);
                const uint32_t off  = static_cast<uint32_t>((arg * 3U) % (shadowFiles[fIdx].size() + 3U));
                const auto loc      = sm.resolveLocation(fid, off);
                const auto expected = shadowResolveLineCol(shadowFiles[fIdx], off);
                assert(loc.isValid());
                assert(loc.fileId == fid);
                assert(loc.line == expected.first);
                assert(loc.column == expected.second);
                verifyReadback(sm, fid, shadowFiles[fIdx]);
            }
            break;
        }
        case 2U: {
            const uint8_t kind = arg % 3U;
            const auto rawSev  = (kind == 0U) ? compiler::diag::DiagnosticSeverity::Note
                 : (kind == 1U)               ? compiler::diag::DiagnosticSeverity::Warning
                                              : compiler::diag::DiagnosticSeverity::Error;
            diag.emit(compiler::diag::DiagnosticId::TypeMismatch, rawSev, compiler::diag::SourceLocation {});
            const auto effSev = ((rawSev == compiler::diag::DiagnosticSeverity::Warning) && shadowWerr)
                ? compiler::diag::DiagnosticSeverity::Error
                : rawSev;
            shadowDiags.push_back(effSev);
            if (effSev == compiler::diag::DiagnosticSeverity::Error) {
                ++shadowErrors;
            }
            assert(diag.diagnostics().size() == shadowDiags.size());
            assert(diag.errorCount() == shadowErrors);
            assert(diag.hasErrors() == (shadowErrors > 0U));
            break;
        }
        case 3U: {
            shadowWerr = (arg & 1U) != 0U;
            diag.setWarningsAsErrors(shadowWerr);
            assert(diag.warningsAsErrors() == shadowWerr);
            break;
        }
        case 4U: {
            const size_t snap = diag.snapshot();
            assert(snap == shadowDiags.size());
            shadowSnapshots.push_back(snap);
            break;
        }
        case 5U: {
            if (!shadowSnapshots.empty()) {
                const size_t saved = shadowSnapshots.back();
                shadowSnapshots.pop_back();
                diag.restore(saved);
                shadowDiags.resize(saved);
                shadowErrors = countShadowErrors(shadowDiags);
                assert(diag.diagnostics().size() == shadowDiags.size());
                assert(diag.errorCount() == shadowErrors);
                assert(diag.hasErrors() == (shadowErrors > 0U));
            }
            break;
        }
        case 6U: {
            verifyTypeSystemRefCollapse(ts, arg);
            break;
        }
        case 7U: {
            const uint8_t slot = arg & 3U;
            if ((arg & 4U) != 0U) {
                shadowMacros[slot] = static_cast<uint8_t>(arg >> 3U);
            } else {
                shadowMacros.erase(slot);
            }
            break;
        }
        default:
            break;
        }
    }
    verifyShadowPreprocessor(shadowMacros);
    return 0;
}
