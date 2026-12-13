/**
 * @file test_iso_clauses.cpp
 * @brief Clause-by-clause ISO/IEC 14882:2024 compliance tests for Phase 0.
 */

#include "../unit/TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"

int main()
{
    auto compile = [](const char* src, compiler::ELFOutputKind kind = compiler::ELFOutputKind::StaticExecutable) {
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = kind;
        opts.inputPath = "clause.cpp";
        return compiler::CompilerDriver::compileSource(src, opts);
    };

    // [ISO/IEC 14882:2024 §5.2] Phases 2-3: line splicing and comments.
    {
        auto res = compile(
            "int main() { // line comment\n"
            "  /* multi\nline */ return 1\\\n2;\n"
            "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // [ISO/IEC 14882:2024 §5.10, §5.13.2] Identifiers and integer literals (dec + hex).
    {
        auto res = compile("int main() { int _val_1 = 0x1A; return _val_1 + 4; }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // [ISO/IEC 14882:2024 §6.9.3.1] Global main linkage and non-mangled entry point.
    {
        auto res = compile("int main() { return 0; }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // [ISO/IEC 14882:2024 §7.6] Multiplicative, additive, shift, relational, equality, bitwise.
    {
        auto res = compile(
            "int main() {\n"
            "  int a = (10 + 2 * 3) << 1;\n"
            "  int b = (a >> 2) ^ 0x0F;\n"
            "  bool c = (b >= 3) != false;\n"
            "  if (c) { return b & 7; }\n"
            "  return 0;\n"
            "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // [ISO/IEC 14882:2024 §8.5.2] Selection statement (if / else).
    {
        auto res = compile(
            "int main() {\n"
            "  int x = 5;\n"
            "  if (x < 3) { return 1; } else { return 2; }\n"
            "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // [ISO/IEC 14882:2024 §9.11] Linkage specification extern "C".
    {
        auto res = compile(
            "extern \"C\" int kmain(long magic) { if (magic == 0x2BADB002) { return 0; } return 1; }\n",
            compiler::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(res.success);
    }

    return 0;
}
