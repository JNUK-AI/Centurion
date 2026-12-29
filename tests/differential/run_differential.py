#!/usr/bin/env python3
"""Differential oracle test suite comparing ccc against clang++ and g++."""

from __future__ import annotations

import pathlib
import resource
import subprocess
import sys
import tempfile


CASES: list[tuple[str, str]] = [
    ("const_return", "int main() { return 42; }\n"),
    ("precedence_neg", "int main() { return (10 + 5 * 4 - 6) / 3 + (-2); }\n"),
    ("signed_div_mod", "int main() { int a = -29 / 4; int b = 37 % 5; return (a + 20) * 10 + b; }\n"),
    ("bitwise_shifts", "int main() { int x = ((0x35 & 0x0F) | 0x40) ^ 0x12; return ((x << 1) >> 2) + (~(-5)); }\n"),
    ("cmp_logic", "int main() { int a = 7; int b = 9; bool ok = (a < b) == (!(b <= a)); if (ok) { return 19; } return 1; }\n"),
    ("locals_scoping", "int main() { int x = 10; { int x = 25; x = x + 5; } return x + 11; }\n"),
    ("if_else_nested", "int pick(int v) { if (v < 0) { return 1; } else if (v < 10) { return 22; } else { return 33; } }\nint main() { return pick(5) + pick(12); }\n"),
    ("six_arg_sysv", "int sum6(int a, int b, int c, int d, int e, int f) { return a + b*2 + c*3 + d*4 + e*5 + f*6; }\nint main() { return sum6(1, 2, 3, 4, 5, 6); }\n"),
    ("recursion_fact_fib", "int fact(int n) { if (n <= 1) { return 1; } return n * fact(n - 1); }\nint fib(int n) { if (n <= 1) { return n; } return fib(n - 1) + fib(n - 2); }\nint main() { return fact(5) + fib(10); }\n"),
    ("long_64bit", "long mul64(long a, long b) { return (a * b) >> 32; }\nint main() { return mul64(0x20000000, 0x20); }\n"),
    (
        "loops_break_continue",
        "int main() {\n"
        "  int acc = 0;\n"
        "  for (int i = 0; i < 12; ++i) {\n"
        "    if (i == 3 || i == 5) { continue; }\n"
        "    if (i == 9) { break; }\n"
        "    acc = acc + i;\n"
        "  }\n"
        "  int n = 4;\n"
        "  while (n > 0) { acc = acc + n; --n; }\n"
        "  return acc;\n"
        "}\n",
    ),
    (
        "short_circuit_ternary",
        "int bump(int* p) { *p = *p + 50; return 1; }\n"
        "int main() {\n"
        "  int side = 7;\n"
        "  bool a = (false && bump(&side) != 0);\n"
        "  bool b = (true || bump(&side) != 0);\n"
        "  int res = a ? 100 : (b ? side + 11 : 2);\n"
        "  return res;\n"
        "}\n",
    ),
    (
        "pointers_structs_methods",
        "struct Pair {\n"
        "  int x;\n"
        "  int y;\n"
        "  Pair(int a, int b) : x(a), y(b) {}\n"
        "  int weighted() const { return x * 3 + y * 5; }\n"
        "};\n"
        "int main() {\n"
        "  Pair p(4, 9);\n"
        "  int arr[4] = { 2, 5, 8, 11 };\n"
        "  int* ptr = arr;\n"
        "  return p.weighted() + *(ptr + 2) + static_cast<int>(sizeof(Pair));\n"
        "}\n",
    ),
    (
        "unsigned_arith_cmp",
        "int main() {\n"
        "  unsigned int a = 0xFFFFFFFCU;\n"
        "  unsigned int b = 2U;\n"
        "  unsigned int q = a / b;\n"
        "  unsigned int r = a % 7U;\n"
        "  unsigned int s = a >> 28;\n"
        "  bool high = (a > 100U);\n"
        "  unsigned long big = 0x8000000000000004UL;\n"
        "  unsigned long half = big >> 60;\n"
        "  return static_cast<int>((q & 0x0FU) + r + s + (high ? 10U : 0U) + static_cast<unsigned int>(half));\n"
        "}\n",
    ),
    (
        "globals_rodata_data_bss",
        "constexpr unsigned int kSeed = 13U;\n"
        "unsigned int gState = 5U;\n"
        "unsigned long gZeroBuf[3];\n"
        "unsigned char read_tag() {\n"
        "  const char* msg = \"Victorios\";\n"
        "  return static_cast<unsigned char>(msg[2]);\n"
        "}\n"
        "int main() {\n"
        "  gState = gState + kSeed;\n"
        "  gZeroBuf[1] = 21UL;\n"
        "  return static_cast<int>(gState + static_cast<unsigned int>(gZeroBuf[1]) + static_cast<unsigned int>(read_tag()));\n"
        "}\n",
    ),
]

STDLIB_CASES: list[tuple[str, str]] = [
    (
        "stdlib_headers",
        "#include <cstdint>\n"
        "#include <cstddef>\n"
        "#include <type_traits>\n"
        "#include <bit>\n"
        "#include <span>\n"
        "static_assert(sizeof(std::uint64_t) == 8);\n"
        "static_assert(std::is_same_v<std::remove_const_t<const std::uint32_t>, std::uint32_t>);\n"
        "static_assert(std::endian::native == std::endian::little);\n"
        "int main() {\n"
        "  std::uint32_t arr[4] = { 10U, 20U, 30U, 40U };\n"
        "  std::span<std::uint32_t> sp(arr, 4);\n"
        "  std::uint32_t sum = 0U;\n"
        "  for (std::size_t i = 0; i < sp.size(); ++i) { sum += sp[i]; }\n"
        "  int bits = std::popcount(0xB5U) + std::countr_zero(8U);\n"
        "  int p2 = std::has_single_bit(16U) ? static_cast<int>(std::bit_ceil(19U)) : 0;\n"
        "  std::uint32_t rot = std::rotl(0x12345678U, 4) & 0x0FU;\n"
        "  return static_cast<int>(sum) + bits + p2 + static_cast<int>(rot);\n"
        "}\n",
    ),
]

PHASE2_CASES: list[tuple[str, str, list[str], list[str]]] = [
    (
        "concepts_subsumption",
        "#include <concepts>\n"
        "template <std::integral T>\n"
        "int classify(T x) { return 10; }\n"
        "template <std::signed_integral T>\n"
        "int classify(T x) { return 30 + static_cast<int>(x); }\n"
        "template <typename T>\n"
        "requires requires(T a, T b) { a + b; }\n"
        "T add_vals(T a, T b) { return a + b; }\n"
        "int main() {\n"
        "  return classify<int>(5) + classify<unsigned int>(7U) + add_vals<int>(3, 4);\n"
        "}\n",
        ["std"],
        ["std"],
    ),
    (
        "deducing_this",
        "struct Counter {\n"
        "  int val;\n"
        "  Counter(int v) : val(v) {}\n"
        "  int add_and_get(this auto& self, int d) {\n"
        "    self.val = self.val + d;\n"
        "    return self.val;\n"
        "  }\n"
        "};\n"
        "struct DerivedCounter : public Counter {\n"
        "  int extra;\n"
        "  DerivedCounter(int v, int e) : Counter(v), extra(e) {}\n"
        "};\n"
        "int main() {\n"
        "  DerivedCounter dc(12, 9);\n"
        "  return dc.add_and_get(8) + dc.extra;\n"
        "}\n",
        [],
        [],
    ),
    (
        "if_consteval_constexpr",
        "consteval int fib_ce(int n) {\n"
        "  int a = 0;\n"
        "  int b = 1;\n"
        "  for (int i = 0; i < n; ++i) {\n"
        "    int next = a + b;\n"
        "    a = b;\n"
        "    b = next;\n"
        "  }\n"
        "  return a;\n"
        "}\n"
        "constexpr int eval_mode(int x) {\n"
        "  if consteval { return x + fib_ce(7); }\n"
        "  else { return x + 2; }\n"
        "}\n"
        "int main() {\n"
        "  constexpr int compileTime = eval_mode(5);\n"
        "  int rtArg = 9;\n"
        "  int runTime = eval_mode(rtArg);\n"
        "  return compileTime + runTime + fib_ce(6);\n"
        "}\n",
        [],
        [],
    ),
    (
        "virtual_dispatch_override",
        "struct Base {\n"
        "  int x;\n"
        "  Base(int v) : x(v) {}\n"
        "  virtual int eval(int k) const { return x + k; }\n"
        "};\n"
        "struct Derived final : public Base {\n"
        "  int y;\n"
        "  Derived(int a, int b) : Base(a), y(b) {}\n"
        "  int eval(int k) const override { return x * 4 + y + k; }\n"
        "};\n"
        "int call_base(Base* p) { return p->eval(5); }\n"
        "int main() {\n"
        "  Base b(10);\n"
        "  Derived d(3, 7);\n"
        "  return call_base(&b) + call_base(&d);\n"
        "}\n",
        [],
        [],
    ),
    (
        "rtti_dynamic_cast_typeid",
        "#include <typeinfo>\n"
        "struct Shape {\n"
        "  virtual int weight() const { return 1; }\n"
        "};\n"
        "struct Circle : public Shape {\n"
        "  int weight() const override { return 7; }\n"
        "};\n"
        "struct Square : public Shape {\n"
        "  int weight() const override { return 11; }\n"
        "};\n"
        "int check_shape(Shape* s) {\n"
        "  int acc = s->weight();\n"
        "  Circle* c = dynamic_cast<Circle*>(s);\n"
        "  if (c != nullptr) { acc = acc + 10; }\n"
        "  Square* sq = dynamic_cast<Square*>(s);\n"
        "  if (sq != nullptr) { acc = acc + 20; }\n"
        "  if (typeid(*s) == typeid(Circle)) { acc = acc + 3; }\n"
        "  return acc;\n"
        "}\n"
        "int main() {\n"
        "  Circle c;\n"
        "  Square sq;\n"
        "  return check_shape(&c) + check_shape(&sq);\n"
        "}\n",
        ["std"],
        [],
    ),
    (
        "exceptions_try_catch_unwind",
        "int level2(int x) {\n"
        "  if (x < 0) { throw 40; }\n"
        "  return x + 1;\n"
        "}\n"
        "int level1(int x) {\n"
        "  return level2(x) + 100;\n"
        "}\n"
        "int main() {\n"
        "  int res = 0;\n"
        "  try {\n"
        "    res = level1(-3);\n"
        "  } catch (int code) {\n"
        "    res = code + 5;\n"
        "  }\n"
        "  try {\n"
        "    throw 9L;\n"
        "  } catch (...) {\n"
        "    res = res + 12;\n"
        "  }\n"
        "  return res;\n"
        "}\n",
        [],
        [],
    ),
]


PHASE3_CASES = [
    (
        "ssa_optimizer_loops_inlining",
        "int mix_pair(int a, int b) {\n"
        "  int t = a * 3 + b * 2;\n"
        "  return t - 1;\n"
        "}\n"
        "int main() {\n"
        "  int sum = 0;\n"
        "  for (int i = 1; i <= 5; ++i) {\n"
        "    int dup1 = mix_pair(i, 2);\n"
        "    int dup2 = mix_pair(i, 2);\n"
        "    if (0) { return 99; }\n"
        "    sum = sum + (dup1 + dup2) / 2;\n"
        "  }\n"
        "  return sum;\n"
        "}\n",
        [],
        [],
    ),
    (
        "hosted_array_string_view_utility",
        "#include <array>\n"
        "#include <string_view>\n"
        "#include <utility>\n"
        "int main() {\n"
        "  std::array<int, 3> a;\n"
        "  a[0] = 4;\n"
        "  a[1] = 11;\n"
        "  a[2] = 19;\n"
        "  std::swap(a[0], a[2]);\n"
        "  std::pair<int, int> p(a[0], a[1]);\n"
        "  std::string_view sv(\"victorios\");\n"
        "  int bonus = sv.starts_with(\"posix\") ? 7 : 0;\n"
        "  return p.first + p.second + a[2] + bonus;\n"
        "}\n",
        ["std"],
        ["std"],
    ),
    (
        "coroutine_generator_loop",
        "#include <coroutine>\n"
        "struct Gen {\n"
        "  struct promise_type {\n"
        "    int val;\n"
        "    Gen get_return_object() {\n"
        "      return Gen { std::coroutine_handle<promise_type>::from_promise(*this) };\n"
        "    }\n"
        "    std::suspend_always initial_suspend() { return {}; }\n"
        "    std::suspend_always final_suspend() noexcept { return {}; }\n"
        "    std::suspend_always yield_value(int v) {\n"
        "      val = v;\n"
        "      return {};\n"
        "    }\n"
        "    void return_void() {}\n"
        "    void unhandled_exception() {}\n"
        "  };\n"
        "  std::coroutine_handle<promise_type> h;\n"
        "  bool next() {\n"
        "    if (!h.done()) { h.resume(); }\n"
        "    return !h.done();\n"
        "  }\n"
        "  int value() const { return h.promise().val; }\n"
        "};\n"
        "Gen gen_vals(int n) {\n"
        "  for (int i = 1; i <= n; ++i) {\n"
        "    co_yield i * 3;\n"
        "  }\n"
        "  co_return;\n"
        "}\n"
        "int main() {\n"
        "  Gen g = gen_vals(5);\n"
        "  int acc = 0;\n"
        "  while (g.next()) { acc = acc + g.value(); }\n"
        "  g.h.destroy();\n"
        "  return acc;\n"
        "}\n",
        ["std"],
        [],
    ),
]

PHASE4_CASES = [
    (
        "p4_float_double_sse2",
        "int main() {\n"
        "  float a = 3.5f;\n"
        "  double b = 4.25;\n"
        "  double c = static_cast<double>(a) * b;\n"
        "  int r = static_cast<int>(c * 2.0);\n"
        "  double neg = -1.5;\n"
        "  if (neg < 0.0 && c > 10.0) { return r + 5; }\n"
        "  return r;\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_nan_unordered",
        "int main() {\n"
        "  double z = 0.0;\n"
        "  double nan = z / z;\n"
        "  int bits = 0;\n"
        "  if (nan == nan) bits += 1;\n"
        "  if (nan != nan) bits += 2;\n"
        "  if (nan < 1.0) bits += 4;\n"
        "  if (nan > -1.0) bits += 8;\n"
        "  return bits;\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_sysv_fp_int_stack_abi",
        "double mix10fp(double a0, double a1, double a2, double a3, double a4,\n"
        "               double a5, double a6, double a7, double s8, double s9) {\n"
        "  return a0 + a1 * 2.0 + a2 + a3 + a4 + a5 + a6 + a7 + s8 * 3.0 + s9;\n"
        "}\n"
        "long sum8int(long a0, long a1, long a2, long a3, long a4, long a5, long s6, long s7) {\n"
        "  return a0 + a1 + a2 + a3 + a4 + a5 + s6 * 2 + s7 * 3;\n"
        "}\n"
        "int main() {\n"
        "  double d = mix10fp(1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0);\n"
        "  long s = sum8int(1, 2, 3, 4, 5, 6, 7, 8);\n"
        "  return (static_cast<int>(d) + static_cast<int>(s)) & 0xFF;\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_switch_dowhile_goto",
        "int step(int k) {\n"
        "  int out = 0;\n"
        "  switch (k) {\n"
        "  case 1: out += 5;\n"
        "  case 2: out += 10; break;\n"
        "  case 3: out += 40; break;\n"
        "  default: out += 7; break;\n"
        "  }\n"
        "  return out;\n"
        "}\n"
        "int main() {\n"
        "  int acc = step(1) + step(2) + step(9);\n"
        "  int d = 0;\n"
        "  do { ++d; } while (d < 4);\n"
        "  goto finish;\n"
        "  acc += 99;\n"
        "finish:\n"
        "  return acc + d;\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_range_for_array",
        "#include <array>\n"
        "int main() {\n"
        "  int raw[4] = { 3, 5, 7, 9 };\n"
        "  int s = 0;\n"
        "  for (int v : raw) { s += v; }\n"
        "  std::array<int, 3> a;\n"
        "  a[0] = 2; a[1] = 4; a[2] = 6;\n"
        "  for (auto& e : a) { e *= 2; }\n"
        "  for (auto e : a) { s += e; }\n"
        "  return s;\n"
        "}\n",
        True,
        True,
    ),
    (
        "p4_raii_destructors",
        "int trace = 0;\n"
        "struct Item {\n"
        "  int id;\n"
        "  Item(int x) : id(x) {}\n"
        "  ~Item() { trace = trace * 10 + id; }\n"
        "};\n"
        "int scoped() {\n"
        "  Item a(1);\n"
        "  { Item b(2); }\n"
        "  Item c(3);\n"
        "  return 5;\n"
        "}\n"
        "int main() {\n"
        "  int r = scoped();\n"
        "  return (trace == 231) ? (r + 17) : 1;\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_new_delete_dynamic",
        "int hits = 0;\n"
        "struct Box {\n"
        "  int v;\n"
        "  Box(int x) : v(x) {}\n"
        "  ~Box() { hits += v; }\n"
        "};\n"
        "int main() {\n"
        "  Box* p = new Box(19);\n"
        "  int val = p->v;\n"
        "  delete p;\n"
        "  int* arr = new int[3];\n"
        "  arr[0] = 4; arr[1] = 5; arr[2] = 6;\n"
        "  int s = arr[0] + arr[1] + arr[2];\n"
        "  delete[] arr;\n"
        "  return val + hits + s;\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_overload_resolution",
        "int ov(int x) { return x + 1; }\n"
        "int ov(double x) { return static_cast<int>(x) + 20; }\n"
        "struct Pair {\n"
        "  int k;\n"
        "  Pair(int x) : k(x) {}\n"
        "  int get() { return k + 2; }\n"
        "  int get() const { return k + 50; }\n"
        "};\n"
        "int main() {\n"
        "  Pair a(3);\n"
        "  const Pair b(4);\n"
        "  return ov('A') + ov(2.5f) + a.get() + b.get();\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_operator_overloading",
        "struct Pt {\n"
        "  int x;\n"
        "  int y;\n"
        "  Pt(int a, int b) : x(a), y(b) {}\n"
        "  Pt operator+(const Pt& r) const { return Pt(x + r.x, y + r.y); }\n"
        "  Pt& operator+=(const Pt& r) { x += r.x; y += r.y; return *this; }\n"
        "  Pt operator++(int) { Pt t(x, y); ++x; ++y; return t; }\n"
        "  int operator()(int s) const { return (x + y) * s; }\n"
        "};\n"
        "Pt operator*(const Pt& p, int k) { return Pt(p.x * k, p.y * k); }\n"
        "int main() {\n"
        "  Pt a(1, 2); Pt b(3, 4);\n"
        "  Pt c = (a + b) * 2;\n"
        "  c += Pt(1, 1);\n"
        "  Pt prev = c++;\n"
        "  return prev(1) + c(2);\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_lambdas_captures",
        "template <typename F>\n"
        "int run_fn(F f, int a) { return f(a); }\n"
        "int main() {\n"
        "  int x = 10;\n"
        "  int y = 20;\n"
        "  auto add_xy = [=](int k) { return x + y + k; };\n"
        "  auto mut_y = [&](int k) { y += k; return y; };\n"
        "  int r1 = run_fn([x](int a) { return x * a; }, 3);\n"
        "  int r2 = add_xy(5);\n"
        "  int r3 = mut_y(7);\n"
        "  return r1 + r2 + r3;\n"
        "}\n",
        False,
        False,
    ),
    (
        "p4_preprocessor_macros_if",
        "#define MUL(a, b) ((a) * (b))\n"
        "#define JOIN(x, y) x##y\n"
        "#define S(x) #x\n"
        "#define LVL 5\n"
        "#if defined(LVL) && ((LVL * 3 - 1) == 14) && !(1 & 2)\n"
        "int branch_val = 9;\n"
        "#else\n"
        "int branch_val = 1;\n"
        "#endif\n"
        "int main() {\n"
        "  int JOIN(v_, 1) = MUL(2 + 1, 4);\n"
        "  const char* msg = S(ok);\n"
        "  return branch_val + v_1 + (msg[0] == 'o' ? 3 : 0);\n"
        "}\n",
        False,
        False,
    ),
    (
        "p5_memory_smart_ptrs",
        "#include <memory>\n"
        "#include <utility>\n"
        "int g_dtors = 0;\n"
        "struct Item {\n"
        "  int v;\n"
        "  Item(int x) : v(x) {}\n"
        "  ~Item() { ++g_dtors; }\n"
        "};\n"
        "int main() {\n"
        "  int out = 0;\n"
        "  {\n"
        "    auto u1 = std::make_unique<Item>(14);\n"
        "    std::unique_ptr<Item> u2 = std::move(u1);\n"
        "    out += (u1 ? 100 : u2->v);\n"
        "    u2.reset(new Item(5));\n"
        "    out += u2->v;\n"
        "  }\n"
        "  {\n"
        "    auto s1 = std::make_shared<Item>(7);\n"
        "    std::shared_ptr<Item> s2 = s1;\n"
        "    out += static_cast<int>(s1.use_count()) + s2->v;\n"
        "  }\n"
        "  return out + g_dtors;\n"
        "}\n",
        True,
        True,
    ),
    (
        "p5_vector_string_raii",
        "#include <cstdlib>\n"
        "#include <string>\n"
        "#include <vector>\n"
        "int main() {\n"
        "  std::vector<int> v;\n"
        "  v.push_back(3);\n"
        "  v.push_back(7);\n"
        "  v.push_back(11);\n"
        "  std::vector<int> copy = v;\n"
        "  std::string s(\"posix\");\n"
        "  s += \"cc\";\n"
        "  std::string sub = s.substr(5UL, 2UL);\n"
        "  void* m = std::malloc(32UL);\n"
        "  m = std::realloc(m, 64UL);\n"
        "  std::free(m);\n"
        "  return copy[0] + copy[2] + static_cast<int>(s.size()) + (sub == \"cc\" ? 4 : 0);\n"
        "}\n",
        True,
        True,
    ),
    (
        "p5_optional_expected",
        "#include <cstdint>\n"
        "#include <expected>\n"
        "#include <optional>\n"
        "std::optional<int> pick_even(int x) {\n"
        "  if (x % 2 != 0) { return std::nullopt; }\n"
        "  return x / 2;\n"
        "}\n"
        "std::expected<int, uint8_t> checked_div(int a, int b) {\n"
        "  if (b == 0) { return std::unexpected<uint8_t>(static_cast<uint8_t>(5u)); }\n"
        "  return a / b;\n"
        "}\n"
        "int main() {\n"
        "  auto o1 = pick_even(18);\n"
        "  auto o2 = pick_even(9);\n"
        "  auto e1 = checked_div(30, 5);\n"
        "  auto e2 = checked_div(30, 0);\n"
        "  return *o1 + o2.value_or(4) + *e1 + static_cast<int>(e2.error());\n"
        "}\n",
        True,
        True,
    ),
    (
        "p5_algorithm_numeric_functional",
        "#include <algorithm>\n"
        "#include <functional>\n"
        "#include <numeric>\n"
        "int main() {\n"
        "  int a[5] = { 9, 2, 7, 1, 5 };\n"
        "  std::sort(a, a + 5);\n"
        "  bool bs = std::binary_search(a, a + 5, 7);\n"
        "  int s = std::accumulate(a, a + 5, 0, std::plus<int>());\n"
        "  int g = std::gcd(24, 18);\n"
        "  int l = std::lcm(6, 4);\n"
        "  return s + (bs ? 3 : 0) + g + l + a[0] + a[4];\n"
        "}\n",
        True,
        True,
    ),
    (
        "p5_cmath_limits_cstring",
        "#include <cmath>\n"
        "#include <cstdint>\n"
        "#include <cstring>\n"
        "#include <limits>\n"
        "int main() {\n"
        "  char buf[16];\n"
        "  std::strcpy(buf, \"kernel\");\n"
        "  int len = static_cast<int>(std::strlen(buf));\n"
        "  int d = static_cast<int>(std::round(std::hypot(3.0, 4.0) + std::sqrt(16.0) + std::floor(2.7)));\n"
        "  int lim = std::numeric_limits<uint8_t>::max();\n"
        "  return len + d + (lim == 255 ? 10 : 0);\n"
        "}\n",
        True,
        True,
    ),
    (
        "p5_compare_iterator_new_exc",
        "#include <cassert>\n"
        "#include <compare>\n"
        "#include <exception>\n"
        "#include <iterator>\n"
        "#include <new>\n"
        "int main() {\n"
        "  int x = 11;\n"
        "  int* p = std::launder(&x);\n"
        "  assert(p != nullptr && *p == 11);\n"
        "  std::bad_alloc ba;\n"
        "  const std::exception* ex = &ba;\n"
        "  std::strong_ordering ord = std::strong_ordering::greater;\n"
        "  int arr[4] = { 2, 4, 6, 8 };\n"
        "  int* it = arr;\n"
        "  std::advance(it, 2);\n"
        "  int d = static_cast<int>(std::distance(arr, arr + 4));\n"
        "  return *p + *it + d + (ord > 0 ? 5 : 0) + (ex->what()[0] == 's' ? 3 : 0);\n"
        "}\n",
        True,
        True,
    ),
    (
        "m31_scope_adl_inline_using",
        "namespace Lib {\n"
        "inline namespace V1 {\n"
        "enum class Color : int { Red = 2, Green = 5 };\n"
        "struct Tag {\n"
        "  int v;\n"
        "  friend int secret(const Tag& t) { return t.v * 3; }\n"
        "  friend int operator+(const Tag& a, const Tag& b) { return a.v + b.v; }\n"
        "};\n"
        "int bump(int x) { return x + 4; }\n"
        "}\n"
        "int probe(const Tag& t) { return t.v + 7; }\n"
        "}\n"
        "namespace L = Lib::V1;\n"
        "namespace M = L;\n"
        "int main() {\n"
        "  using M::bump;\n"
        "  using enum M::Color;\n"
        "  L::Tag a { 3 };\n"
        "  L::Tag b { static_cast<int>(Green) };\n"
        "  return secret(a) + probe(b) + (a + b) + bump(static_cast<int>(Red));\n"
        "}\n",
        False,
        False,
    ),
    (
        "m31_overload_defaults_udc",
        "struct Base { int a; };\n"
        "struct Mid : Base { int b; };\n"
        "struct Leaf : Mid { int c; };\n"
        "int pickDepth(Mid*) { return 1; }\n"
        "int pickDepth(Base*) { return 2; }\n"
        "int pickDepth(void*) { return 3; }\n"
        "struct Meter {\n"
        "  int v;\n"
        "  operator int() const { return v + 6; }\n"
        "};\n"
        "struct Box {\n"
        "  int v;\n"
        "  explicit(false) Box(int x) : v(x * 2) {}\n"
        "};\n"
        "int useBox(Box b, int bonus = 5) { return b.v + bonus; }\n"
        "int rankPromo(int) { return 10; }\n"
        "int rankPromo(double) { return 20; }\n"
        "int bindRef(Leaf&) { return 1; }\n"
        "int bindRef(const Leaf&) { return 2; }\n"
        "int bindRef(Leaf&&) { return 4; }\n"
        "int main() {\n"
        "  Leaf d; d.a = 1; d.b = 2; d.c = 3;\n"
        "  const Leaf& cd = d;\n"
        "  short s = 4;\n"
        "  Meter m { 3 };\n"
        "  return pickDepth(&d) + rankPromo(s) + useBox(4) + m + bindRef(d) + bindRef(cd) + bindRef(Leaf());\n"
        "}\n",
        False,
        False,
    ),
    (
        "m31_rewritten_spaceship_cmp",
        "struct Key {\n"
        "  int k;\n"
        "  bool operator==(int rhs) const { return k == rhs; }\n"
        "};\n"
        "struct Ord {\n"
        "  int v;\n"
        "  int operator<=>(int rhs) const { return v - rhs; }\n"
        "};\n"
        "struct Pair {\n"
        "  int x;\n"
        "  int y;\n"
        "  bool operator==(const Pair&) const = default;\n"
        "};\n"
        "int main() {\n"
        "  Key k { 10 };\n"
        "  Ord o { 20 };\n"
        "  Pair p1 { 3, 4 };\n"
        "  Pair p2 { 3, 4 };\n"
        "  Pair p3 { 3, 9 };\n"
        "  int score = 0;\n"
        "  if (k != 5) score += 1;\n"
        "  if (10 == k) score += 2;\n"
        "  if (o > 10) score += 4;\n"
        "  if (15 < o) score += 8;\n"
        "  if (p1 == p2 && p1 != p3) score += 16;\n"
        "  return score;\n"
        "}\n",
        False,
        False,
    ),
    (
        "m32_layout_ebo_bitfield_union",
        "#include <cstddef>\n"
        "struct Empty1 {};\n"
        "struct Empty2 {};\n"
        "struct EboPair : Empty1, Empty2 { int x; };\n"
        "struct SameEmptyHolder {\n"
        "  [[no_unique_address]] Empty1 a;\n"
        "  [[no_unique_address]] Empty1 b;\n"
        "};\n"
        "union Packet { int i; unsigned char bytes[4]; };\n"
        "struct Bits {\n"
        "  unsigned int low : 3;\n"
        "  int mid : 5;\n"
        "  unsigned int : 0;\n"
        "  unsigned int high : 4;\n"
        "  int tail;\n"
        "};\n"
        "int main() {\n"
        "  EboPair ep;\n"
        "  ep.x = 7;\n"
        "  SameEmptyHolder sh;\n"
        "  Packet pk;\n"
        "  pk.i = 0x12345678;\n"
        "  Bits bf { 5, -3, 9, 11 };\n"
        "  return static_cast<int>(sizeof(ep) + sizeof(sh) + sizeof(bf) + offsetof(Bits, tail)\n"
        "      + pk.bytes[0] + bf.low + bf.mid + bf.high + bf.tail + ep.x);\n"
        "}\n",
        True,
        True,
    ),
    (
        "m32_multi_virtual_diamond",
        "struct A {\n"
        "  long a;\n"
        "  A(long v) : a(v) {}\n"
        "  virtual long getA() const { return a; }\n"
        "};\n"
        "struct B {\n"
        "  long b;\n"
        "  B(long v) : b(v) {}\n"
        "  virtual long getB() const { return b; }\n"
        "};\n"
        "struct C : A, B {\n"
        "  long c;\n"
        "  C(long va, long vb, long vc) : A(va), B(vb), c(vc) {}\n"
        "  long getA() const override { return a + c; }\n"
        "  long getB() const override { return b + c; }\n"
        "};\n"
        "struct VBase {\n"
        "  long vx;\n"
        "  VBase(long v) : vx(v) {}\n"
        "};\n"
        "struct VLeft : virtual VBase {\n"
        "  long lx;\n"
        "  VLeft(long v, long l) : VBase(v), lx(l) {}\n"
        "};\n"
        "struct VRight : virtual VBase {\n"
        "  long rx;\n"
        "  VRight(long v, long r) : VBase(v), rx(r) {}\n"
        "};\n"
        "struct Diamond : VLeft, VRight {\n"
        "  Diamond(long v, long l, long r) : VBase(v), VLeft(0, l), VRight(0, r) {}\n"
        "};\n"
        "int main() {\n"
        "  C obj(10, 20, 5);\n"
        "  A* pa = &obj;\n"
        "  B* pb = &obj;\n"
        "  Diamond d(7, 11, 13);\n"
        "  VBase* p1 = static_cast<VLeft*>(&d);\n"
        "  VBase* p2 = static_cast<VRight*>(&d);\n"
        "  int sameVb = (p1 == p2 && static_cast<C*>(pb) == &obj) ? 1 : 0;\n"
        "  return static_cast<int>(pa->getA() + pb->getB() + d.vx + d.lx + d.rx + sameVb);\n"
        "}\n",
        False,
        False,
    ),
    (
        "m32_delegating_inheriting_friends",
        "class Vault {\n"
        "private:\n"
        "  int secret;\n"
        "  friend int readVault(const Vault& v);\n"
        "  friend class Inspector;\n"
        "public:\n"
        "  class Key {\n"
        "  public:\n"
        "    int peek(const Vault& v) const { return v.secret + 1; }\n"
        "  };\n"
        "  Vault(int s) : secret(s) {}\n"
        "};\n"
        "class Inspector {\n"
        "public:\n"
        "  int read(const Vault& v) const { return v.secret; }\n"
        "};\n"
        "int readVault(const Vault& v) { return v.secret; }\n"
        "struct Base {\n"
        "  int x;\n"
        "  int y;\n"
        "  Base(int a, int b) : x(a), y(b) {}\n"
        "};\n"
        "struct Derived : Base { using Base::Base; };\n"
        "struct Deleg {\n"
        "  int a;\n"
        "  int b;\n"
        "  Deleg(int x) : Deleg(x, 12) {}\n"
        "  Deleg(int x, int y) : a(x), b(y) {}\n"
        "};\n"
        "int fA() { struct Local { int v() const { return 3; } }; Local l; return l.v(); }\n"
        "int fB() { struct Local { int v() const { return 4; } }; Local l; return l.v(); }\n"
        "int main() {\n"
        "  Vault v(10);\n"
        "  Inspector ins;\n"
        "  Vault::Key k;\n"
        "  Derived drv(5, 6);\n"
        "  Deleg dlg(8);\n"
        "  return readVault(v) + ins.read(v) + k.peek(v) + drv.x + drv.y + dlg.a + dlg.b + fA() + fB();\n"
        "}\n",
        False,
        False,
    ),
    (
        "m33_sfinae_partial_order",
        "template <bool B, typename T = void> struct enable_if {};\n"
        "template <typename T> struct enable_if<true, T> { using type = T; };\n"
        "template <bool B, typename T = void> using enable_if_t = typename enable_if<B, T>::type;\n"
        "template <typename T> struct Box { T v; };\n"
        "struct Item { using value_type = int; value_type v; };\n"
        "template <typename T> typename T::value_type pick(T x) { return x.v; }\n"
        "int pick(...) { return 9; }\n"
        "template <typename T> int rank(T) { return 1; }\n"
        "template <typename T> int rank(T*) { return 10; }\n"
        "template <typename T> int rank(Box<T>) { return 20; }\n"
        "template <typename T> enable_if_t<sizeof(T) == 4, int> tag(T x) { return static_cast<int>(x) + 2; }\n"
        "template <typename T> enable_if_t<sizeof(T) != 4, int> tag(T) { return 5; }\n"
        "int main() {\n"
        "  Item it { 11 };\n"
        "  int n = 4;\n"
        "  double d = 1.0;\n"
        "  Box<int> b { 3 };\n"
        "  return pick(it) + pick(42) + rank(n) + rank(&n) + rank(b) + tag(n) + tag(d);\n"
        "}\n",
        False,
        False,
    ),
    (
        "m33_folds_packs_ctad",
        "template <typename... Args> int fl(Args... a) { return (... - a); }\n"
        "template <typename... Args> int fr(Args... a) { return (a - ...); }\n"
        "template <typename... Args> int bl(Args... a) { return (50 - ... - a); }\n"
        "template <typename... Args> int br(Args... a) { return (a - ... - 1); }\n"
        "template <typename T> struct Holder { T v; Holder(T x) : v(x) {} };\n"
        "template <typename T> struct Guide { T v; Guide(T x) : v(x) {} };\n"
        "Guide(double) -> Guide<int>;\n"
        "template <int N = 4, auto K = 3> struct Scaled { static constexpr int val = N * K; };\n"
        "int main() {\n"
        "  Holder h(7);\n"
        "  Guide g(6.25);\n"
        "  return fl(10, 3, 2) + fr(10, 3, 2) + bl(5, 10) + br(10, 3) + h.v + g.v + Scaled<>::val;\n"
        "}\n",
        False,
        False,
    ),
    (
        "m33_concepts_subsumption_abbrev",
        "template <typename A, typename B> struct is_same_trait { static constexpr bool value = false; };\n"
        "template <typename T> struct is_same_trait<T, T> { static constexpr bool value = true; };\n"
        "template <typename T, typename U> concept Same = is_same_trait<T, U>::value;\n"
        "template <typename T> concept Base = Same<T, int> || Same<T, long>;\n"
        "template <typename T> concept Refined = Base<T> && requires(T x) {\n"
        "  { x + 1 } noexcept -> Same<int>;\n"
        "};\n"
        "template <Base T> int pickC(T) { return 3; }\n"
        "template <Refined T> int pickC(T) { return 19; }\n"
        "int addAbbrev(auto a, Refined auto b) { return static_cast<int>(a) + b; }\n"
        "int main() {\n"
        "  bool ok = requires(int v) { { v + 2 } noexcept -> Same<int>; };\n"
        "  bool st = Refined<int>;\n"
        "  return pickC(5) + addAbbrev(4, 6) + (ok ? 7 : 0) + (st ? 8 : 0);\n"
        "}\n",
        False,
        False,
    ),
    (
        "m42_exceptions_unwind_raii",
        "#include <exception>\n"
        "int gUnwindOrder = 0;\n"
        "struct Guard {\n"
        "  int id;\n"
        "  Guard(int i) : id(i) {}\n"
        "  ~Guard() { gUnwindOrder = gUnwindOrder * 10 + id; }\n"
        "};\n"
        "struct Base {\n"
        "  int v;\n"
        "  Base(int x) : v(x) {}\n"
        "  virtual ~Base() {}\n"
        "  virtual int val() const { return v; }\n"
        "};\n"
        "struct Derived : Base {\n"
        "  int w;\n"
        "  Derived(int a, int b) : Base(a), w(b) {}\n"
        "  int val() const override { return v + w; }\n"
        "};\n"
        "void throw_deep() {\n"
        "  Guard g3(3);\n"
        "  Guard g4(4);\n"
        "  throw Derived(10, 5);\n"
        "}\n"
        "void mid_frame() {\n"
        "  Guard g1(1);\n"
        "  Guard g2(2);\n"
        "  throw_deep();\n"
        "}\n"
        "int ftb_fn(int x) try {\n"
        "  if (x < 0) { throw 7; }\n"
        "  return x;\n"
        "} catch (int e) {\n"
        "  return e + 2;\n"
        "}\n"
        "int main() {\n"
        "  int res = 0;\n"
        "  try {\n"
        "    try {\n"
        "      mid_frame();\n"
        "    } catch (const Base&) {\n"
        "      throw;\n"
        "    }\n"
        "  } catch (const Derived& d) {\n"
        "    res += d.val();\n"
        "  } catch (...) {\n"
        "    res += 100;\n"
        "  }\n"
        "  std::exception_ptr ep = std::make_exception_ptr(11);\n"
        "  try {\n"
        "    std::rethrow_exception(ep);\n"
        "  } catch (int v) {\n"
        "    res += v;\n"
        "  }\n"
        "  res += ftb_fn(-1);\n"
        "  return (gUnwindOrder == 4321) ? res : 1;\n"
        "}\n",
        True,
        False,
    ),
    (
        "m34_consteval_structs_unions_virt",
        "constinit int gInit = 14;\n"
        "struct Base {\n"
        "  int bias;\n"
        "  constexpr Base(int b) : bias(b) {}\n"
        "  constexpr virtual ~Base() = default;\n"
        "  constexpr virtual int calc(int v) const { return bias + v; }\n"
        "};\n"
        "struct Derived : Base {\n"
        "  double scale;\n"
        "  constexpr Derived(int b, double s) : Base(b), scale(s) {}\n"
        "  constexpr int calc(int v) const override { return bias + static_cast<int>(v * scale); }\n"
        "};\n"
        "union PairU { int i; double d; };\n"
        "consteval int evalAll() {\n"
        "  Derived d(4, 2.5);\n"
        "  Base* bp = &d;\n"
        "  int v1 = bp->calc(6);\n"
        "  PairU u { 5 };\n"
        "  int u1 = u.i;\n"
        "  u.d = 4.5;\n"
        "  int u2 = static_cast<int>(u.d * 2.0);\n"
        "  double Derived::* ms = &Derived::scale;\n"
        "  int v2 = static_cast<int>((d.*ms) * 4.0);\n"
        "  return v1 + u1 + u2 + v2;\n"
        "}\n"
        "static_assert(evalAll() == 43);\n"
        "int main() {\n"
        "  return evalAll() + gInit;\n"
        "}\n",
        False,
        False,
    ),
    (
        "m34_consteval_new_delete_vec_str",
        "#include <string>\n"
        "#include <vector>\n"
        "consteval int computeContainers() {\n"
        "  int* p = new int(9);\n"
        "  int pv = *p;\n"
        "  delete p;\n"
        "  std::vector<int> vec;\n"
        "  vec.push_back(3);\n"
        "  vec.push_back(7);\n"
        "  vec.push_back(11);\n"
        "  vec[0] = 5;\n"
        "  int vs = 0;\n"
        "  for (int x : vec) { vs += x; }\n"
        "  std::string s(\"posix\");\n"
        "  s += \"23\";\n"
        "  int sl = static_cast<int>(s.size());\n"
        "  return pv + vs + sl;\n"
        "}\n"
        "static_assert(computeContainers() == 39);\n"
        "int main() {\n"
        "  return computeContainers();\n"
        "}\n",
        True,
        True,
    ),
    (
        "m34_consteval_p2564_p2242",
        "consteval int bump(int x) { return x + 12; }\n"
        "template <typename T> constexpr int escal(T x) { return bump(x); }\n"
        "constexpr int modeSel(int x) {\n"
        "  if consteval { return bump(x); } else { return x + 3; }\n"
        "}\n"
        "constexpr int negSel(int x) {\n"
        "  if !consteval { return x + 4; } else { return bump(x); }\n"
        "}\n"
        "constexpr int okP2242(int x) {\n"
        "  if (!x) return 8;\n"
        "  static int s = 1;\n"
        "  return s;\n"
        "}\n"
        "static_assert(modeSel(5) == 17);\n"
        "static_assert(negSel(5) == 17);\n"
        "static_assert(okP2242(0) == 8);\n"
        "static_assert(escal(6) == 18);\n"
        "int main() {\n"
        "  int rt = 5;\n"
        "  return modeSel(rt) + negSel(rt) + escal(6) + okP2242(0);\n"
        "}\n",
        False,
        False,
    ),
    (
        "m43_coro_value_await_bool",
        "#include <coroutine>\n"
        "struct ValAwaiter {\n"
        "  int v;\n"
        "  bool susp;\n"
        "  bool await_ready() const noexcept { return false; }\n"
        "  bool await_suspend(std::coroutine_handle<void>) const noexcept { return susp; }\n"
        "  int await_resume() const noexcept { return v; }\n"
        "};\n"
        "struct EagerTask {\n"
        "  struct promise_type {\n"
        "    int res = 0;\n"
        "    EagerTask get_return_object() {\n"
        "      return EagerTask { std::coroutine_handle<promise_type>::from_promise(*this) };\n"
        "    }\n"
        "    std::suspend_never initial_suspend() { return {}; }\n"
        "    std::suspend_always final_suspend() noexcept { return {}; }\n"
        "    void return_value(int x) { res = x; }\n"
        "    void unhandled_exception() {}\n"
        "  };\n"
        "  std::coroutine_handle<promise_type> h;\n"
        "};\n"
        "EagerTask run_coro() {\n"
        "  int a = co_await ValAwaiter { 14, false };\n"
        "  int b = co_await ValAwaiter { 28, true };\n"
        "  co_return a + b;\n"
        "}\n"
        "int main() {\n"
        "  EagerTask t = run_coro();\n"
        "  t.h.resume();\n"
        "  int out = t.h.promise().res;\n"
        "  t.h.destroy();\n"
        "  return out;\n"
        "}\n",
        True,
        False,
    ),
    (
        "m43_coro_sym_transfer",
        "#include <coroutine>\n"
        "struct ChainTask {\n"
        "  struct promise_type {\n"
        "    int value = 0;\n"
        "    std::coroutine_handle<void> cont = nullptr;\n"
        "    ChainTask get_return_object() {\n"
        "      return ChainTask { std::coroutine_handle<promise_type>::from_promise(*this) };\n"
        "    }\n"
        "    std::suspend_always initial_suspend() { return {}; }\n"
        "    struct Final {\n"
        "      bool await_ready() noexcept { return false; }\n"
        "      std::coroutine_handle<void> await_suspend(std::coroutine_handle<promise_type> h) noexcept {\n"
        "        if (h.promise().cont) { return h.promise().cont; }\n"
        "        return std::noop_coroutine();\n"
        "      }\n"
        "      void await_resume() noexcept {}\n"
        "    };\n"
        "    Final final_suspend() noexcept { return {}; }\n"
        "    void return_value(int v) { value = v; }\n"
        "    void unhandled_exception() {}\n"
        "  };\n"
        "  std::coroutine_handle<promise_type> h;\n"
        "};\n"
        "ChainTask leaf(int v) { co_return v; }\n"
        "int main() {\n"
        "  ChainTask a = leaf(19);\n"
        "  ChainTask b = leaf(23);\n"
        "  a.h.promise().cont = b.h;\n"
        "  a.h.resume();\n"
        "  int s = a.h.promise().value + b.h.promise().value;\n"
        "  a.h.destroy();\n"
        "  b.h.destroy();\n"
        "  return s;\n"
        "}\n",
        True,
        False,
    ),
    (
        "m44_atomics_ops",
        "int main() {\n"
        "  long long v = 10;\n"
        "  __atomic_store_n(&v, 20, __ATOMIC_RELEASE);\n"
        "  long long p = __atomic_exchange_n(&v, 25, __ATOMIC_ACQ_REL);\n"
        "  long long a = __atomic_fetch_add(&v, 17, __ATOMIC_SEQ_CST);\n"
        "  long long exp = 42;\n"
        "  bool ok = __atomic_compare_exchange_n(&v, &exp, 42, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED);\n"
        "  __atomic_thread_fence(__ATOMIC_SEQ_CST);\n"
        "  if (p != 20 || a != 25 || !ok) return 1;\n"
        "  return static_cast<int>(__atomic_load_n(&v, __ATOMIC_ACQUIRE));\n"
        "}\n",
        False,
        False,
    ),
    (
        "m44_tls_thread_local",
        "thread_local int g_tls_init = 17;\n"
        "thread_local int g_tls_bss = 0;\n"
        "int main() {\n"
        "  g_tls_bss = 25;\n"
        "  return g_tls_init + g_tls_bss;\n"
        "}\n",
        False,
        False,
    ),
]

PHASE10_CASES = [
    (
        "phase10_deducing_this",
        "struct Counter {\n"
        "  int v;\n"
        "  template <typename Self>\n"
        "  int add(this Self& self, int d) { self.v += d; return self.v; }\n"
        "};\n"
        "int main() {\n"
        "  Counter c{10};\n"
        "  return c.add(7) + c.add(5);\n"
        "}\n",
        False,
        False,
    ),
    (
        "phase10_defaulted_spaceship",
        "#include <compare>\n"
        "struct Pt {\n"
        "  int x;\n"
        "  int y;\n"
        "  auto operator<=>(const Pt&) const = default;\n"
        "};\n"
        "int main() {\n"
        "  Pt a{1, 2};\n"
        "  Pt b{1, 5};\n"
        "  Pt c{1, 2};\n"
        "  int out = 0;\n"
        "  if (a < b) { out += 1; }\n"
        "  if (b > a) { out += 2; }\n"
        "  if (a == c) { out += 4; }\n"
        "  if (a != b) { out += 8; }\n"
        "  if (a <= c) { out += 16; }\n"
        "  if (b >= a) { out += 32; }\n"
        "  return out;\n"
        "}\n",
        True,
        True,
    ),
    (
        "phase10_if_consteval",
        "constexpr int pick(int x) {\n"
        "  if consteval {\n"
        "    return x + 100;\n"
        "  } else {\n"
        "    return x + 23;\n"
        "  }\n"
        "}\n"
        "int main() {\n"
        "  constexpr int ct = pick(1);\n"
        "  int rt = pick(2);\n"
        "  return (ct - 100) * 10 + rt;\n"
        "}\n",
        False,
        False,
    ),
    (
        "phase10_structured_bindings",
        "struct Pair2 { int first; int second; };\n"
        "Pair2 make_pair2(int a, int b) { return Pair2{a, b}; }\n"
        "int main() {\n"
        "  auto [x, y] = make_pair2(19, 23);\n"
        "  return x + y;\n"
        "}\n",
        False,
        False,
    ),
    (
        "phase10_ctad_noexcept",
        "template <typename T> struct Wrap { T v; Wrap(T x) : v(x) {} };\n"
        "int maybe_throw() { return 1; }\n"
        "int no_throw() noexcept { return 2; }\n"
        "int main() {\n"
        "  Wrap w(40);\n"
        "  int bonus = (noexcept(no_throw()) && !noexcept(maybe_throw())) ? 2 : 0;\n"
        "  return w.v + bonus;\n"
        "}\n",
        False,
        False,
    ),
    (
        "phase10_expected_optional_span",
        "#include <expected>\n"
        "#include <optional>\n"
        "#include <span>\n"
        "std::expected<int, int> parse_pos(int x) {\n"
        "  if (x < 0) { return std::unexpected(-1); }\n"
        "  return x * 2;\n"
        "}\n"
        "int main() {\n"
        "  auto ok = parse_pos(10);\n"
        "  auto err = parse_pos(-3);\n"
        "  std::optional<int> opt = 7;\n"
        "  int arr[3] = {1, 2, 3};\n"
        "  std::span<int> sp(arr, 3);\n"
        "  int sum = sp[0] + sp[1] + sp[2];\n"
        "  return (ok.has_value() ? ok.value() : 0) + (err.has_value() ? 0 : 1) + opt.value() + sum;\n"
        "}\n",
        True,
        True,
    ),
    (
        "phase10_atomic_ops",
        "int main() {\n"
        "  int a = 10;\n"
        "  __atomic_store_n(&a, 15, __ATOMIC_RELEASE);\n"
        "  int v = __atomic_load_n(&a, __ATOMIC_ACQUIRE);\n"
        "  int prev = __atomic_fetch_add(&a, 7, __ATOMIC_ACQ_REL);\n"
        "  return v + prev + __atomic_load_n(&a, __ATOMIC_SEQ_CST);\n"
        "}\n",
        False,
        False,
    ),
]


def _disable_core_dumps() -> None:
    """Disable core dump generation so crashing differential children do not trigger crash handlers."""
    # Linux ignores zero for piped core handlers. One byte prevents handler dispatch.
    resource.setrlimit(resource.RLIMIT_CORE, (1, 1))


def run_cmd(cmd: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, capture_output=True, text=True, check=False, preexec_fn=_disable_core_dumps)


def main() -> int:
    _disable_core_dumps()
    if len(sys.argv) < 2:
        print("Usage: run_differential.py <ccc_path>", file=sys.stderr)
        return 2

    ccc = pathlib.Path(sys.argv[1])
    if not ccc.exists():
        print(f"ccc binary not found: {ccc}", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = pathlib.Path(tmp)

        stdlib_dir = pathlib.Path(__file__).resolve().parents[2] / "stdlib"

        # 1. Compare executable outputs across ccc, clang++, and g++.
        all_cases: list[tuple[str, str, list[str], list[str]]] = [
            (name, src, [], []) for name, src in CASES
        ] + [
            (
                name,
                src,
                ["-I", str(stdlib_dir)],
                ["-nostdinc++", "-I", str(stdlib_dir)],
            )
            for name, src in STDLIB_CASES
        ] + [
            (
                name,
                src,
                ["-I", str(stdlib_dir)] if posix_std else [],
                ["-nostdinc++", "-I", str(stdlib_dir)] if host_std else [],
            )
            for name, src, posix_std, host_std in PHASE2_CASES
        ] + [
            (
                name,
                src,
                ["-I", str(stdlib_dir)] if posix_std else [],
                ["-nostdinc++", "-I", str(stdlib_dir)] if host_std else [],
            )
            for name, src, posix_std, host_std in PHASE3_CASES
        ] + [
            (
                name,
                src,
                ["-I", str(stdlib_dir)] if posix_std else [],
                ["-nostdinc++", "-I", str(stdlib_dir)] if host_std else [],
            )
            for name, src, posix_std, host_std in PHASE4_CASES
        ] + [
            (
                name,
                src,
                ["-I", str(stdlib_dir)] if posix_std else [],
                ["-nostdinc++", "-I", str(stdlib_dir)] if host_std else [],
            )
            for name, src, posix_std, host_std in PHASE10_CASES
        ]

        for name, src, posix_flags, host_flags in all_cases:
            src_path = tmp_dir / f"{name}.cpp"
            src_path.write_text(src, encoding="utf-8")

            for opt_flag in ("-O0", "-O2"):
                p_exe = tmp_dir / f"{name}.{opt_flag}.posix"
                c_exe = tmp_dir / f"{name}.{opt_flag}.clang"
                g_exe = tmp_dir / f"{name}.{opt_flag}.gcc"

                for tool_cmd in (
                    [str(ccc), "--mode=hosted", "--target=x86_64-unknown-linux-gnu", "--emit-exe", opt_flag, *posix_flags, str(src_path), "-o", str(p_exe)],
                    ["/usr/bin/clang++", "-std=c++23", opt_flag, *host_flags, str(src_path), "-o", str(c_exe)],
                    ["/usr/bin/g++", "-std=c++23", opt_flag, *host_flags, str(src_path), "-o", str(g_exe)],
                ):
                    res = run_cmd(tool_cmd)
                    if res.returncode != 0:
                        print(f"[{name} {opt_flag}] compile failed ({tool_cmd[0]}): {res.stderr}", file=sys.stderr)
                        return 1

                p_rc = run_cmd([str(p_exe)]).returncode
                c_rc = run_cmd([str(c_exe)]).returncode
                g_rc = run_cmd([str(g_exe)]).returncode

                if not (p_rc == c_rc == g_rc):
                    print(
                        f"[{name} {opt_flag}] differential mismatch: ccc={p_rc}, clang++={c_rc}, g++={g_rc}",
                        file=sys.stderr,
                    )
                    return 1
                print(f"[ORACLE PASS] {name} ({opt_flag}): exit={p_rc} (ccc == clang++ == g++)")

        # 2. Audit ET_REL object, Itanium mangling, objdump disassembly, and cross-linking.
        lib_src = tmp_dir / "abi_lib.cpp"
        lib_src.write_text(
            "int add(int a, int b) { return a + b; }\n"
            "long sum6(long a, long b, long c, long d, long e, long f) {\n"
            "  return a + b + c + d + e + f;\n"
            "}\n",
            encoding="utf-8",
        )
        lib_obj = tmp_dir / "abi_lib.o"
        comp = run_cmd([str(ccc), "--mode=hosted", "--emit-obj", str(lib_src), "-o", str(lib_obj)])
        if comp.returncode != 0:
            print(f"ET_REL compile failed: {comp.stderr}", file=sys.stderr)
            return 1

        readelf_res = run_cmd(["readelf", "-h", "-s", str(lib_obj)])
        if readelf_res.returncode != 0:
            print(f"readelf failed: {readelf_res.stderr}", file=sys.stderr)
            return 1
        for expected in ("ELF64", "REL (Relocatable file)", "Advanced Micro Devices X86-64", "_Z3addii", "_Z4sum6llllll"):
            if expected not in readelf_res.stdout:
                print(f"readelf missing '{expected}' in {lib_obj}", file=sys.stderr)
                return 1

        objdump_res = run_cmd(["objdump", "-d", "-M", "intel", str(lib_obj)])
        if objdump_res.returncode != 0 or "(bad)" in objdump_res.stdout:
            print(f"objdump disassembly check failed:\n{objdump_res.stdout}", file=sys.stderr)
            return 1

        harness_src = tmp_dir / "abi_harness.cpp"
        harness_src.write_text(
            "int add(int a, int b);\n"
            "long sum6(long a, long b, long c, long d, long e, long f);\n"
            "int main() {\n"
            "  return (add(17, 25) == 42 && sum6(1, 2, 3, 4, 5, 6) == 21) ? 0 : 1;\n"
            "}\n",
            encoding="utf-8",
        )
        linked_exe = tmp_dir / "abi_linked"
        link_res = run_cmd(["/usr/bin/clang++", "-std=c++23", str(harness_src), str(lib_obj), "-o", str(linked_exe)])
        if link_res.returncode != 0:
            print(f"Cross-link with clang++ failed: {link_res.stderr}", file=sys.stderr)
            return 1
        exec_res = run_cmd([str(linked_exe)])
        if exec_res.returncode != 0:
            print(f"Cross-linked ABI binary returned {exec_res.returncode}", file=sys.stderr)
            return 1
        print("[ORACLE PASS] ET_REL readelf + objdump + clang++ SysV/Itanium cross-link")

        # 2b. Audit ET_REL double 8-arg SysV AMD64 ABI cross-link & SSE2 disassembly.
        fp_src = tmp_dir / "abi_fp_lib.cpp"
        fp_src.write_text(
            "extern \"C\" double sum8_fp(double a0, double a1, double a2, double a3,\n"
            "                          double a4, double a5, double a6, double a7) {\n"
            "  return a0 + a1 + a2 + a3 + a4 + a5 + a6 + a7;\n"
            "}\n",
            encoding="utf-8",
        )
        fp_obj = tmp_dir / "abi_fp_lib.o"
        fp_comp = run_cmd([str(ccc), "--mode=hosted", "--emit-obj", str(fp_src), "-o", str(fp_obj)])
        if fp_comp.returncode != 0:
            print(f"FP ET_REL compile failed: {fp_comp.stderr}", file=sys.stderr)
            return 1
        fp_objdump = run_cmd(["objdump", "-d", "-M", "intel", str(fp_obj)])
        if fp_objdump.returncode != 0 or "(bad)" in fp_objdump.stdout or "xmm" not in fp_objdump.stdout:
            print(f"FP objdump SSE2 audit failed:\n{fp_objdump.stdout}", file=sys.stderr)
            return 1
        fp_harness = tmp_dir / "abi_fp_harness.cpp"
        fp_harness.write_text(
            "extern \"C\" double sum8_fp(double, double, double, double, double, double, double, double);\n"
            "int main() {\n"
            "  double s = sum8_fp(1.25, 2.25, 3.5, 4.0, 5.0, 6.0, 7.0, 8.0);\n"
            "  return static_cast<int>(s);\n"
            "}\n",
            encoding="utf-8",
        )
        fp_linked = tmp_dir / "abi_fp_linked"
        fp_link = run_cmd(["/usr/bin/clang++", "-std=c++23", str(fp_harness), str(fp_obj), "-o", str(fp_linked)])
        if fp_link.returncode != 0:
            print(f"FP Cross-link with clang++ failed: {fp_link.stderr}", file=sys.stderr)
            return 1
        fp_rc = run_cmd([str(fp_linked)]).returncode
        if fp_rc != 37:
            print(f"FP Cross-linked ABI binary returned {fp_rc}, expected 37", file=sys.stderr)
            return 1
        print("[ORACLE PASS] ET_REL double 8-arg SSE2 objdump + clang++ SysV ABI cross-link (exit=37)")

        # 2c. Stage 4.1 cross-linking oracle: 1-64 byte SysV structs, variadics, COMDAT, and diamond dynamic_cast.
        abi41_lib = tmp_dir / "abi41_lib.cpp"
        abi41_lib.write_text(
            "#include <cstdarg>\n"
            "struct S1 { unsigned char a; };\n"
            "struct S8 { int a; int b; };\n"
            "struct S12 { int a; int b; int c; };\n"
            "struct S16IS { long a; double b; };\n"
            "struct S16FF { float a; float b; float c; float d; };\n"
            "struct S24 { long a; long b; long c; };\n"
            "struct S32 { long a; long b; long c; long d; };\n"
            "struct S64 { long v[8]; };\n"
            "S1 bounce1(S1 s) { return { static_cast<unsigned char>(s.a + 1) }; }\n"
            "S8 bounce8(S8 s) { return { s.a + 1, s.b + 2 }; }\n"
            "S12 bounce12(S12 s) { return { s.a + 1, s.b + 2, s.c + 3 }; }\n"
            "S16IS bounce16is(S16IS s) { return { s.a + 2, s.b + 3.0 }; }\n"
            "S16FF bounce16ff(S16FF s) { return { s.a + 1.0f, s.b + 1.0f, s.c + 1.0f, s.d + 1.0f }; }\n"
            "S24 bounce24(S24 s) { return { s.a + 1, s.b + 2, s.c + 3 }; }\n"
            "S32 bounce32(S32 s) { return { s.a + 1, s.b + 2, s.c + 3, s.d + 4 }; }\n"
            "S64 bounce64(S64 s) { S64 r = s; r.v[7] += 5; return r; }\n"
            "int sum_variadic(int n, ...) {\n"
            "  va_list ap;\n"
            "  va_start(ap, n);\n"
            "  int acc = 0;\n"
            "  for (int i = 0; i < n; ++i) { acc += va_arg(ap, int); }\n"
            "  acc += static_cast<int>(va_arg(ap, double));\n"
            "  va_end(ap);\n"
            "  return acc;\n"
            "}\n"
            "inline int shared_comdat(int x) { return x + 7; }\n"
            "int use_comdat(int x) { return shared_comdat(x); }\n",
            encoding="utf-8",
        )
        abi41_obj = tmp_dir / "abi41_lib.o"
        comp41 = run_cmd([str(ccc), "--mode=hosted", "--emit-obj", "-I", str(stdlib_dir), str(abi41_lib), "-o", str(abi41_obj)])
        if comp41.returncode != 0:
            print(f"Stage 4.1 ET_REL compile failed: {comp41.stderr}", file=sys.stderr)
            return 1

        abi41_harness = tmp_dir / "abi41_harness.cpp"
        abi41_harness.write_text(
            "struct S1 { unsigned char a; };\n"
            "struct S8 { int a; int b; };\n"
            "struct S12 { int a; int b; int c; };\n"
            "struct S16IS { long a; double b; };\n"
            "struct S16FF { float a; float b; float c; float d; };\n"
            "struct S24 { long a; long b; long c; };\n"
            "struct S32 { long a; long b; long c; long d; };\n"
            "struct S64 { long v[8]; };\n"
            "S1 bounce1(S1);\n"
            "S8 bounce8(S8);\n"
            "S12 bounce12(S12);\n"
            "S16IS bounce16is(S16IS);\n"
            "S16FF bounce16ff(S16FF);\n"
            "S24 bounce24(S24);\n"
            "S32 bounce32(S32);\n"
            "S64 bounce64(S64);\n"
            "int sum_variadic(int n, ...);\n"
            "inline int shared_comdat(int x) { return x + 7; }\n"
            "int use_comdat(int x);\n"
            "int main() {\n"
            "  auto r1 = bounce1({3});\n"
            "  auto r8 = bounce8({1, 2});\n"
            "  auto r12 = bounce12({1, 2, 3});\n"
            "  auto r16is = bounce16is({5, 6.0});\n"
            "  auto r16ff = bounce16ff({1.0f, 2.0f, 3.0f, 4.0f});\n"
            "  auto r24 = bounce24({1, 2, 3});\n"
            "  auto r32 = bounce32({1, 2, 3, 4});\n"
            "  S64 s64{{1, 2, 3, 4, 5, 6, 7, 8}};\n"
            "  auto r64 = bounce64(s64);\n"
            "  int va = sum_variadic(7, 1, 2, 3, 4, 5, 6, 7, 9.0);\n"
            "  int cd = shared_comdat(2) + use_comdat(3);\n"
            "  return static_cast<int>(r1.a) + r8.a + r8.b + r12.a + r12.b + r12.c\n"
            "    + static_cast<int>(r16is.a + r16is.b)\n"
            "    + static_cast<int>(r16ff.a + r16ff.b + r16ff.c + r16ff.d)\n"
            "    + static_cast<int>(r24.a + r24.b + r24.c)\n"
            "    + static_cast<int>(r32.a + r32.b + r32.c + r32.d)\n"
            "    + static_cast<int>(r64.v[0] + r64.v[7]) + va + cd;\n"
            "}\n",
            encoding="utf-8",
        )
        abi41_exe = tmp_dir / "abi41_linked"
        link41 = run_cmd(["/usr/bin/clang++", "-std=c++23", str(abi41_harness), str(abi41_obj), "-o", str(abi41_exe)])
        if link41.returncode != 0:
            print(f"Stage 4.1 Cross-link with clang++ failed: {link41.stderr}", file=sys.stderr)
            return 1
        rc41 = run_cmd([str(abi41_exe)]).returncode
        if rc41 != 154:
            print(f"Stage 4.1 Cross-linked ABI binary returned {rc41}, expected 154", file=sys.stderr)
            return 1
        print("[ORACLE PASS] Stage 4.1 SysV 1-64B structs + variadics + COMDAT cross-link (exit=154)")

        # 2d. Stage 4.2 Exception Unwinding Cross-Link (ccc throwing/catching .o + clang++ host).
        eh42_lib = tmp_dir / "eh42_lib.cpp"
        eh42_lib.write_text(
            "struct BaseErr { int x; BaseErr(int v) : x(v) {} virtual ~BaseErr() {} };\n"
            "struct SubErr : BaseErr { int y; SubErr(int a, int b) : BaseErr(a), y(b) {} };\n"
            "int gCleanup = 0;\n"
            "struct Scoped { int k; Scoped(int v) : k(v) {} ~Scoped() { gCleanup = gCleanup * 10 + k; } };\n"
            "void host_throw();\n"
            "void posix_throw(int a, int b) { Scoped s1(1); Scoped s2(2); throw SubErr(a, b); }\n"
            "int posix_catch_from_host() {\n"
            "  try { host_throw(); return 0; } catch (const BaseErr& e) { return e.x + 10; }\n"
            "}\n",
            encoding="utf-8",
        )
        eh42_obj = tmp_dir / "eh42_lib.o"
        comp42 = run_cmd([str(ccc), "--mode=hosted", "--emit-obj", "-I", str(stdlib_dir), str(eh42_lib), "-o", str(eh42_obj)])
        if comp42.returncode != 0:
            print(f"Stage 4.2 ET_REL compile failed: {comp42.stderr}", file=sys.stderr)
            return 1

        eh42_harness = tmp_dir / "eh42_harness.cpp"
        eh42_harness.write_text(
            "struct BaseErr { int x; BaseErr(int v) : x(v) {} virtual ~BaseErr() {} };\n"
            "struct SubErr : BaseErr { int y; SubErr(int a, int b) : BaseErr(a), y(b) {} };\n"
            "extern int gCleanup;\n"
            "void posix_throw(int a, int b);\n"
            "int posix_catch_from_host();\n"
            "void host_throw() { throw BaseErr(30); }\n"
            "int main() {\n"
            "  int out = 0;\n"
            "  try { posix_throw(12, 8); } catch (const SubErr& s) { out += s.x + s.y; }\n"
            "  out += posix_catch_from_host();\n"
            "  return (gCleanup == 21) ? out : 1;\n"
            "}\n",
            encoding="utf-8",
        )
        eh42_exe = tmp_dir / "eh42_linked"
        link42 = run_cmd(["/usr/bin/clang++", "-std=c++23", str(eh42_harness), str(eh42_obj), "-o", str(eh42_exe)])
        if link42.returncode != 0:
            print(f"Stage 4.2 Cross-link with clang++ failed: {link42.stderr}", file=sys.stderr)
            return 1
        rc42 = run_cmd([str(eh42_exe)]).returncode
        if rc42 != 60:
            print(f"Stage 4.2 Cross-linked EH binary returned {rc42}, expected 60", file=sys.stderr)
            return 1
        print("[ORACLE PASS] Stage 4.2 Zero-Cost DWARF EH cross-link with clang++ (exit=60)")

        # 3. Verify ccc CLI negative argument & diagnostic paths.
        if run_cmd([str(ccc)]).returncode != 2:
            print("Expected exit code 2 for missing input argument", file=sys.stderr)
            return 1
        if run_cmd([str(ccc), "--bad-flag"]).returncode != 2:
            print("Expected exit code 2 for unknown CLI option", file=sys.stderr)
            return 1
        bad_src = tmp_dir / "bad_diag.cpp"
        bad_src.write_text("int main() { return nope; }\n", encoding="utf-8")
        if run_cmd([str(ccc), str(bad_src), "-o", str(tmp_dir / "bad.out")]).returncode != 1:
            print("Expected exit code 1 for semantic diagnostic failure", file=sys.stderr)
            return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
