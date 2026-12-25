/**
 * @file test_iso_clauses.cpp
 * @brief Clause-by-clause ISO/IEC 14882:2024 compliance verification tests.
 * @verifies REQ-ARCH-SEMA-01
 */

#include "../unit/TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"

#include <filesystem>
#include <string>

namespace {

/**
 * @brief Locate the repository stdlib directory relative to this source file.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    const std::filesystem::path thisFile(__FILE__);
    return (thisFile.parent_path().parent_path().parent_path() / "stdlib").string();
}

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();
    auto compile
        = [&](const char* src, compiler::x64::ELFOutputKind kind = compiler::x64::ELFOutputKind::StaticExecutable) {
              compiler::driver::CompileOptions opts;
              opts.mode         = compiler::target::TargetMode::HostedUserspace;
              opts.targetTriple = "x86_64-unknown-linux-gnu";
              opts.outputKind   = kind;
              opts.inputPath    = "clause.cpp";
              opts.includeDirs.push_back(stdlibDir);
              return compiler::driver::CompilerDriver::compileSource(src, opts);
          };

    // 1. [ISO/IEC 14882:2024 §5.2] Phases 2-3: line splicing and comments.
    {
        auto res = compile("int main() { // line comment\n"
                           "  /* multi\nline */ return 1\\\n2;\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 2. [ISO/IEC 14882:2024 §5.10, §5.13.2] Identifiers and integer literals (dec + hex).
    {
        auto res = compile("int main() { int _val_1 = 0x1A; return _val_1 + 4; }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 3. [ISO/IEC 14882:2024 §5.13.4] IEEE-754 floating-point literals (float and double).
    {
        auto res = compile("int main() { float f = 1.5f; double d = 2.25; return static_cast<int>(f + d); }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 4. [ISO/IEC 14882:2024 §6.9.3.1] Global main linkage and non-mangled entry point.
    {
        auto res = compile("int main() { return 0; }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 5. [ISO/IEC 14882:2024 §7.5.5] Lambda expressions and closure captures.
    {
        auto res = compile("int main() {\n"
                           "  int k = 4;\n"
                           "  auto fn = [k](int x) { return x + k; };\n"
                           "  return fn(5);\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 6. [ISO/IEC 14882:2024 §7.6] Multiplicative, additive, shift, relational, equality, bitwise.
    {
        auto res = compile("int main() {\n"
                           "  int a = (10 + 2 * 3) << 1;\n"
                           "  int b = (a >> 2) ^ 0x0F;\n"
                           "  bool c = (b >= 3) != false;\n"
                           "  if (c) { return b & 7; }\n"
                           "  return 0;\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 7. [ISO/IEC 14882:2024 §7.6.2.8] Dynamic storage duration new / delete / new[] / delete[].
    {
        auto res = compile("int main() {\n"
                           "  int* p = new int(10);\n"
                           "  int* a = new int[4];\n"
                           "  a[0] = *p;\n"
                           "  delete[] a;\n"
                           "  delete p;\n"
                           "  return 0;\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 8. [ISO/IEC 14882:2024 §7.6.10] Floating-point relational ordering.
    {
        auto res = compile("int main() {\n"
                           "  double z = 0.0;\n"
                           "  double nan = z / z;\n"
                           "  if (nan == nan || nan < 1.0) { return 1; }\n"
                           "  return 0;\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 9. [ISO/IEC 14882:2024 §8.5.2] Selection statements (if / else and switch / case / default).
    {
        auto res = compile("int main() {\n"
                           "  int x = 2;\n"
                           "  switch (x) {\n"
                           "  case 1:\n"
                           "  case 2: return 10;\n"
                           "  default: return 0;\n"
                           "  }\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 10. [ISO/IEC 14882:2024 §8.6.2] Iteration statements (do-while).
    {
        auto res = compile("int main() {\n"
                           "  int i = 0;\n"
                           "  do { ++i; } while (i < 3);\n"
                           "  return i;\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 11. [ISO/IEC 14882:2024 §8.6.5] Range-based for statement over C array and container.
    {
        auto res = compile("#include <array>\n"
                           "int main() {\n"
                           "  std::array<int, 2> a;\n"
                           "  a[0] = 3; a[1] = 4;\n"
                           "  int s = 0;\n"
                           "  for (auto x : a) { s += x; }\n"
                           "  return s;\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 12. [ISO/IEC 14882:2024 §8.8.4] Jump statements (goto and labeled statement).
    {
        auto res = compile("int main() {\n"
                           "  goto done;\n"
                           "  return 1;\n"
                           "done:\n"
                           "  return 0;\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 13. [ISO/IEC 14882:2024 §9.11] Linkage specification extern "C".
    {
        auto res = compile("extern \"C\" int kmain(long magic) { if (magic == 0x2BADB002) { return 0; } return 1; }\n",
            compiler::x64::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 14. [ISO/IEC 14882:2024 §11.4.7] Destructors and reverse-order automatic cleanup.
    {
        auto res = compile("int seq = 0;\n"
                           "struct S { int id; S(int i) : id(i) {} ~S() { seq = seq * 10 + id; } };\n"
                           "int main() { S a(1); S b(2); return 0; }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 15. [ISO/IEC 14882:2024 §11.7] Derived-to-base layout and destructor chaining.
    {
        auto res = compile("struct Base { ~Base() {} };\n"
                           "struct Derived : Base { ~Derived() {} };\n"
                           "int main() { Derived d; return 0; }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 16. [ISO/IEC 14882:2024 §12.2] Overload resolution and promotion vs conversion ranking.
    {
        auto res = compile("int f(int x) { return x; }\n"
                           "int f(double x) { return static_cast<int>(x) + 1; }\n"
                           "int main() { return f('a') + f(1.5f); }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 17. [ISO/IEC 14882:2024 §12.2.4] Ambiguous overload diagnostic enforcement.
    {
        auto res = compile("int g(long a) { return static_cast<int>(a); }\n"
                           "int g(double a) { return static_cast<int>(a); }\n"
                           "int main() { return g(5); }\n");
        COMPILER_EXPECT_FALSE(res.success);
    }

    // 18. [ISO/IEC 14882:2024 §12.4] Overloaded member and non-member operators.
    {
        auto res = compile("struct Num {\n"
                           "  int v;\n"
                           "  Num(int x) : v(x) {}\n"
                           "  Num operator+(const Num& r) const { return Num(v + r.v); }\n"
                           "  int operator()(int k) const { return v * k; }\n"
                           "};\n"
                           "int main() { Num a(3); Num b(4); return (a + b)(2); }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 19. [ISO/IEC 14882:2024 §13.7] Function and class template instantiation with lambda closure.
    {
        auto res = compile("template <typename F>\n"
                           "int call_with(F f, int v) { return f(v); }\n"
                           "int main() {\n"
                           "  int s = 3;\n"
                           "  return call_with([s](int x) { return x + s; }, 9);\n"
                           "}\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 20. [ISO/IEC 14882:2024 §15.1] Preprocessor constant expression evaluation (#if / defined).
    {
        auto res = compile("#define FLAG 4\n"
                           "#if defined(FLAG) && (FLAG << 1) == 8\n"
                           "int main() { return 0; }\n"
                           "#else\n"
                           "#error invalid_pp_branch\n"
                           "#endif\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 21. [ISO/IEC 14882:2024 §15.6] Function-like macros with stringification and token pasting.
    {
        auto res = compile(
            "#define STR(x) #x\n"
            "#define CAT(a, b) a##b\n"
            "int main() { int CAT(my_, val) = 7; const char* p = STR(abc); return my_val + (p[0] == 'a'); }\n");
        COMPILER_EXPECT_TRUE(res.success);
    }

    return 0;
}
