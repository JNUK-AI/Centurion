/**
 * @file test_phase8_memory_traits_ratio.cpp
 * @brief Phase 8 tests for Clauses 20-21 (<memory>, <type_traits>, <ratio>).
 * @verifies REQ-CPP23-20-02
 * @verifies REQ-CPP23-21-02
 */

#include <memory>
#include <ratio>
#include <type_traits>
#include <version>

static_assert(std::ratio<2, 4>::num == 1 && std::ratio<2, 4>::den == 2);
static_assert(std::ratio<1, -3>::num == -1 && std::ratio<1, -3>::den == 3);
static_assert(std::ratio_equal_v<std::ratio_add<std::ratio<1, 3>, std::ratio<1, 6>>, std::ratio<1, 2>>);
static_assert(std::ratio_equal_v<std::ratio_subtract<std::ratio<3, 4>, std::ratio<1, 4>>, std::ratio<1, 2>>);
static_assert(std::ratio_equal_v<std::ratio_multiply<std::ratio<2, 3>, std::ratio<3, 5>>, std::ratio<2, 5>>);
static_assert(std::ratio_equal_v<std::ratio_divide<std::ratio<2, 3>, std::ratio<4, 5>>, std::ratio<5, 6>>);
static_assert(std::ratio_less_v<std::ratio<1, 3>, std::ratio<1, 2>>);
static_assert(std::ratio_less_equal_v<std::ratio<1, 2>, std::ratio<1, 2>>);
static_assert(std::ratio_greater_v<std::kilo, std::hecto>);
static_assert(std::ratio_greater_equal_v<std::mega, std::mega>);
static_assert(std::ratio_not_equal_v<std::milli, std::micro>);

struct Foo {
    int a;
    double b;
};

struct Bar {
    int x;
    double y;
};

static_assert(std::is_standard_layout_v<Foo>);
static_assert(std::is_standard_layout_v<Bar>);

static constexpr bool checkConstEval()
{
    return std::is_constant_evaluated();
}
static_assert(checkConstEval());

static void writeOutPtr(int** pp)
{
    static int val = 99;
    *pp            = &val;
}

int main()
{
    std::allocator<int> alloc;
    std::allocation_result<int*, size_t> ar = alloc.allocate_at_least(8);
    if (ar.ptr == nullptr || ar.count < 8) {
        return 1;
    }
    ar.ptr[0] = 7;
    ar.ptr[7] = 13;
    alloc.deallocate(ar.ptr, ar.count);

    int* raw = nullptr;
    {
        auto op = std::out_ptr<int>(raw);
        writeOutPtr(static_cast<int**>(op));
    }
    if (raw == nullptr || *raw != 99) {
        return 2;
    }

    int buf[4]   = { 1, 2, 3, 4 };
    int* started = std::start_lifetime_as_array<int>(buf, 4);
    if (started[3] != 4) {
        return 3;
    }

    std::shared_ptr<int> sp = std::make_shared<int>(42);
    std::atomic<std::shared_ptr<int>> asp(sp);
    std::shared_ptr<int> loaded = asp.load();
    if (!loaded || *loaded != 42) {
        return 4;
    }
    std::shared_ptr<int> expected = sp;
    std::shared_ptr<int> next     = std::make_shared<int>(77);
    if (!asp.compare_exchange_strong(expected, next)) {
        return 5;
    }
    if (*asp.load() != 77) {
        return 6;
    }

    auto longSp = std::reinterpret_pointer_cast<unsigned long>(next);
    if (static_cast<void*>(longSp.get()) != static_cast<void*>(next.get())) {
        return 7;
    }

    return 0;
}
