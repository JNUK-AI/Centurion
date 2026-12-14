/**
 * @file test_phase5_stdlib.cpp
 * @brief Phase 5 end-to-end tests verifying all 16 new and upgraded sovereign C++23 stdlib headers.
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Locate the repository stdlib directory relative to this test source.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    const std::filesystem::path thisFile(__FILE__);
    return (thisFile.parent_path().parent_path().parent_path() / "stdlib").string();
}

/**
 * @brief Execute compiled ELF64 bytes in a child process and return exit status.
 * @param elfBytes Compiled static ELF64 binary bytes.
 * @param tag Unique suffix identifying this test binary.
 * @return Child process exit code, or -1 on launch failure.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe = std::filesystem::temp_directory_path()
        / ("posixcc_phase5_stdlib_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int status = ::system(tmpExe.string().c_str());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    if (status != -1 && WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();
    auto compileAndRun = [&](const std::string& src, const std::string& tag, int expectedExit) -> int {
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
        opts.optLevel = compiler::OptLevel::O2;
        opts.includeDirs.push_back(stdlibDir);
        const compiler::CompileResult res = compiler::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, tag), expectedExit);
        return 0;
    };

    // 1. Free-list allocator splitting, coalescing, calloc, and realloc (<cstdlib>, <utility>).
    COMPILER_EXPECT_EQ(compileAndRun(R"cpp(
        #include <cstdlib>
        #include <utility>

        int main() {
            void* a = std::malloc(64UL);
            void* b = std::malloc(64UL);
            void* c = std::malloc(64UL);
            if (a == nullptr || b == nullptr || c == nullptr) {
                return 1;
            }
            int* arr = static_cast<int*>(std::calloc(4UL, sizeof(int)));
            if (arr[0] != 0 || arr[3] != 0) {
                return 2;
            }
            arr[0] = 17;
            arr[1] = 29;
            arr = static_cast<int*>(std::realloc(arr, 128UL));
            if (arr == nullptr || arr[0] != 17 || arr[1] != 29) {
                return 3;
            }
            std::free(b);
            std::free(a);
            void* reused = std::malloc(96UL);
            if (reused == nullptr) {
                return 4;
            }
            int x = 11;
            int prev = std::exchange(x, 33);
            std::free(reused);
            std::free(c);
            std::free(arr);
            return prev + x;
        }
    )cpp",
                           "freelist_exchange",
                           44),
        0);

    // 2. Smart pointers, custom RAII tracking, and allocator (<memory>, <utility>).
    COMPILER_EXPECT_EQ(compileAndRun(R"cpp(
        #include <memory>
        #include <utility>

        int g_dtors = 0;

        struct Item {
            int val;
            int tag;
            Item() : val(1), tag(2) {}
            Item(int v, int t) : val(v), tag(t) {}
            ~Item() { ++g_dtors; }
        };

        int main() {
            {
                auto u1 = std::make_unique<Item>(12, 34);
                if (!u1 || u1->val != 12 || (*u1).tag != 34) {
                    return 1;
                }
                std::unique_ptr<Item> u2 = std::move(u1);
                if (u1 || !u2 || u2->val != 12) {
                    return 2;
                }
                u2.reset(new Item(5, 6));
                if (g_dtors != 1 || u2->val != 5) {
                    return 3;
                }
            }
            if (g_dtors != 2) {
                return 4;
            }

            {
                auto s1 = std::make_shared<Item>(9, 10);
                if (s1.use_count() != 1UL || !s1.unique()) {
                    return 5;
                }
                {
                    std::shared_ptr<Item> s2 = s1;
                    if (s1.use_count() != 2UL || s1.unique() || s2->val != 9) {
                        return 6;
                    }
                }
                if (g_dtors != 2 || s1.use_count() != 1UL) {
                    return 7;
                }
            }
            if (g_dtors != 3) {
                return 8;
            }

            std::allocator<int> alloc;
            int* raw = alloc.allocate(3UL);
            raw[0] = 21;
            int* p = std::addressof(raw[0]);
            int out = *p + g_dtors;
            alloc.deallocate(raw, 3UL);
            return out;
        }
    )cpp",
                           "smart_ptrs",
                           24),
        0);

    // 3. Dynamic containers and string views (<vector>, <string>, <span>, <string_view>).
    COMPILER_EXPECT_EQ(compileAndRun(R"cpp(
        #include <span>
        #include <string>
        #include <string_view>
        #include <utility>
        #include <vector>

        int main() {
            std::vector<int> v;
            v.push_back(4);
            v.push_back(8);
            v.push_back(12);
            v.resize(5UL, 3);
            std::vector<int> vcopy = v;
            std::vector<int> vmoved = std::move(vcopy);
            if (!vcopy.empty() || vmoved.size() != 5UL) {
                return 1;
            }

            std::span<int> sp(vmoved.data(), vmoved.size());
            int span_sum = 0;
            for (int* it = sp.begin(); it != sp.end(); ++it) {
                span_sum += *it;
            }

            std::string s("posix");
            s += "-";
            s += "os";
            std::string sub = s.substr(6UL, 2UL);
            std::string_view sv(s.c_str(), s.size());
            size_t dash_pos = sv.find('-');
            if (sub != "os" || dash_pos != 5UL || s.find('o') != 1UL) {
                return 2;
            }
            return span_sum + static_cast<int>(s.size());
        }
    )cpp",
                           "vector_string_span",
                           38),
        0);

    // 4. Vocabulary sum types std::optional and std::expected (<optional>, <expected>).
    COMPILER_EXPECT_EQ(compileAndRun(R"cpp(
        #include <cstdint>
        #include <expected>
        #include <optional>

        std::optional<int> half_even(int x) {
            if (x % 2 != 0) {
                return std::nullopt;
            }
            return x / 2;
        }

        std::expected<int, uint8_t> divide_ok(int a, int b) {
            if (b == 0) {
                return std::unexpected<uint8_t>(static_cast<uint8_t>(9u));
            }
            return a / b;
        }

        int main() {
            auto o1 = half_even(24);
            auto o2 = half_even(7);
            if (!o1 || *o1 != 12 || o2) {
                return 1;
            }
            auto e1 = divide_ok(45, 5);
            auto e2 = divide_ok(45, 0);
            if (!e1 || *e1 != 9 || e2 || e2.error() != 9u) {
                return 2;
            }
            return *o1 + o2.value_or(3) + *e1 + static_cast<int>(e2.error());
        }
    )cpp",
                           "optional_expected",
                           33),
        0);

    // 5. Algorithms, numeric reductions, and functional wrappers (<algorithm>, <numeric>, <functional>).
    COMPILER_EXPECT_EQ(compileAndRun(R"cpp(
        #include <algorithm>
        #include <functional>
        #include <numeric>

        int main() {
            int arr[6] = { 15, 3, 27, 9, 42, 18 };
            std::sort(arr, arr + 6);
            if (!std::is_sorted(arr, arr + 6) || !std::binary_search(arr, arr + 6, 27)) {
                return 1;
            }
            int* lb = std::lower_bound(arr, arr + 6, 18);
            int* hit = std::find_if(arr, arr + 6, [](int x) { return x > 20; });
            int gt_cnt = static_cast<int>(std::count_if(arr, arr + 6, [](int x) { return x > 20; }));

            int seq[4];
            std::iota(seq, seq + 4, 1);
            int folded = std::accumulate(seq, seq + 4, 0, std::plus<int>());
            int dot = std::inner_product(seq, seq + 4, seq, 0);

            int trans[4];
            std::transform(seq, seq + 4, trans, [](int x) { return x * 2; });
            std::reverse(trans, trans + 4);

            int target = 5;
            auto rw = std::ref(target);
            rw.get() = 10;

            return (*lb == 18 ? 1 : 0)
                + (*hit == 27 ? 1 : 0)
                + gt_cnt
                + folded
                + dot
                + trans[0]
                + std::gcd(36, 24)
                + std::lcm(4, 6)
                + std::midpoint(target, 20);
        }
    )cpp",
                           "algo_num_func",
                           91),
        0);

    // 6. Math, limits, and C byte strings (<cmath>, <limits>, <cstring>).
    COMPILER_EXPECT_EQ(compileAndRun(R"cpp(
        #include <cmath>
        #include <cstring>
        #include <limits>

        int main() {
            char buf[32];
            std::memset(buf, 0, sizeof(buf));
            std::strcpy(buf, "abcdef");
            std::memmove(buf + 2, buf, 4UL);
            if (buf[2] != 'a' || std::strlen(buf) != 6UL) {
                return 1;
            }
            const char* found = std::strchr(buf, 'b');
            if (found == nullptr) {
                return 2;
            }
            int lim = (std::numeric_limits<int>::max() == 2147483647 && std::numeric_limits<double>::is_signed) ? 1 : 0;
            double r = std::sqrt(36.0) + std::cbrt(27.0) + std::hypot(3.0, 4.0);
            double tr = std::floor(2.9) + std::ceil(2.1) + std::round(1.6) + std::pow(2.0, 3.0);
            double trig = std::cos(0.0) + std::exp(0.0) + std::log(1.0);
            int ok = (std::fabs(r - 14.0) < 1e-6 && std::fabs(tr - 15.0) < 1e-6 && std::fabs(trig - 2.0) < 1e-6) ? 10 : 0;
            return lim + ok + static_cast<int>(found - buf);
        }
    )cpp",
                           "cmath_limits_cstring",
                           12),
        0);

    // 7. Foundation headers (<new>, <exception>, <compare>, <iterator>, <cassert>).
    COMPILER_EXPECT_EQ(compileAndRun(R"cpp(
        #include <cassert>
        #include <compare>
        #include <exception>
        #include <iterator>
        #include <new>

        int main() {
            int val = 19;
            int* ptr = std::launder(&val);
            assert(ptr != nullptr && *ptr == 19);

            std::bad_alloc ba;
            std::bad_exception be;
            const std::exception* e1 = &ba;
            const std::exception* e2 = &be;
            assert(e1->what()[0] == 's' && e2->what()[0] == 's');

            std::strong_ordering so = std::strong_ordering::less;
            std::partial_ordering po = std::partial_ordering::unordered;
            assert(so < 0 && po != 0 && po == std::partial_ordering::unordered);

            int arr[4] = { 3, 6, 9, 12 };
            int* it = arr;
            std::advance(it, 2);
            int* nxt = std::next(it);
            int* prv = std::prev(nxt);
            ptrdiff_t dist = std::distance(arr, nxt);
            assert(*prv == 9 && dist == 3L);
            return *prv + static_cast<int>(dist);
        }
    )cpp",
                           "foundation",
                           12),
        0);

    // 8. Negative diagnostics check: unengaged or invalid std::vector index/type mismatch rejected cleanly.
    {
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
        opts.includeDirs.push_back(stdlibDir);
        const std::string badSrc = R"cpp(
            #include <vector>
            int main() {
                std::vector<int> v;
                v.push_back("not_an_int");
                return 0;
            }
        )cpp";
        const compiler::CompileResult res = compiler::CompilerDriver::compileSource(badSrc, opts);
        COMPILER_EXPECT_TRUE(!res.success);
    }

    // 9. Annex D C-compat headers, climits/cfloat/cerrno/initializer_list/stdexcept, and utility additions.
    COMPILER_EXPECT_EQ(
        compileAndRun(R"cpp(
        #include <stdlib.h>
        #include <stddef.h>
        #include <stdint.h>
        #include <string.h>
        #include <math.h>
        #include <stdio.h>
        #include <assert.h>
        #include <limits.h>
        #include <climits>
        #include <cfloat>
        #include <cerrno>
        #include <initializer_list>
        #include <stdexcept>
        #include <type_traits>
        #include <utility>
        #include <version>

        enum class Color : int { Red = 5 };

        int main() {
            static_assert(std::is_same_v<std::add_rvalue_reference_t<int>, int&&>);
            static_assert(std::is_same_v<std::add_rvalue_reference_t<void>, void>);
            static_assert(sizeof(decltype(std::declval<long>())) == 8);
            assert(CHAR_BIT == 8 && INT_MAX == 2147483647);
            assert(FLT_RADIX == 2 && DBL_MANT_DIG == 53);
            errno = EINVAL;
            assert(errno == EINVAL && EINVAL > 0);
            std::initializer_list<int> il;
            assert(il.size() == 0 && il.begin() == il.end());
            std::runtime_error re("err");
            std::out_of_range oor("oob");
            std::logic_error le("log");
            std::invalid_argument ia("inv");
            assert(re.what()[0] == 'e' && oor.what()[0] == 'o');
            assert(le.what()[0] == 'l' && ia.what()[0] == 'i');
            int x = 11;
            const int& cx = std::as_const(x);
            assert(cx == 11);
            std::pair<int, int> p = std::make_pair(11, std::to_underlying(Color::Red));
            int* mem = static_cast<int*>(malloc(sizeof(int)));
            *mem = p.first + p.second;
            int out = *mem;
            free(mem);
            return out;
        }
    )cpp",
            "annex_d_foundation",
            16),
        0);

    return 0;
}
