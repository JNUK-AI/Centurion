/**
 * @file test_stage5_iterator.cpp
 * @brief Sovereign C++23 <iterator> tests.
 * @verifies REQ-CPP23-25-01
 */
// Unit test for sovereign C++23 <iterator> (Phase 5.2a).
// Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <concepts>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

// --- Tags and hierarchy ---------------------------------------------------
static_assert(std::is_base_of_v<std::input_iterator_tag, std::forward_iterator_tag>);
static_assert(std::is_base_of_v<std::forward_iterator_tag, std::bidirectional_iterator_tag>);
static_assert(std::is_base_of_v<std::bidirectional_iterator_tag, std::random_access_iterator_tag>);
static_assert(std::is_base_of_v<std::random_access_iterator_tag, std::contiguous_iterator_tag>);

// --- iterator_traits ------------------------------------------------------
static_assert(std::is_same_v<std::iterator_traits<int*>::value_type, int>);
static_assert(std::is_same_v<std::iterator_traits<int*>::difference_type, std::ptrdiff_t>);
static_assert(std::is_same_v<std::iterator_traits<int*>::iterator_category, std::contiguous_iterator_tag>);
static_assert(std::is_same_v<std::iterator_traits<const int*>::reference, const int&>);
static_assert(std::is_same_v<std::iterator_traits<const int*>::value_type, int>);

namespace {
struct LegacyIt {
    using iterator_category = std::forward_iterator_tag;
    using value_type        = double;
    using difference_type   = long;
    using pointer           = double*;
    using reference         = double&;
};
struct ConceptOnlyIt {
    using iterator_concept = std::random_access_iterator_tag;
    using value_type       = char;
    using difference_type  = int;
};
} // namespace

static_assert(std::is_same_v<std::iterator_traits<LegacyIt>::value_type, double>);
static_assert(std::is_same_v<std::iterator_traits<LegacyIt>::iterator_category, std::forward_iterator_tag>);
static_assert(std::is_same_v<std::iterator_traits<ConceptOnlyIt>::iterator_concept, std::random_access_iterator_tag>);
static_assert(std::is_same_v<std::iterator_traits<ConceptOnlyIt>::difference_type, int>);

// --- iter_* aliases -------------------------------------------------------
static_assert(std::is_same_v<std::iter_value_t<int*>, int>);
static_assert(std::is_same_v<std::iter_reference_t<int*>, int&>);
static_assert(std::is_same_v<std::iter_const_reference_t<int*>, const int&>);
static_assert(std::is_same_v<std::iter_rvalue_reference_t<int*>, int&&>);
static_assert(std::is_same_v<std::iter_difference_t<int*>, std::ptrdiff_t>);
static_assert(std::is_same_v<std::iter_difference_t<unsigned int>, std::ptrdiff_t> == false);
static_assert(std::is_same_v<std::iter_difference_t<unsigned int>, int>); // make_signed_t<unsigned int>

// --- core concepts --------------------------------------------------------
static_assert(std::input_or_output_iterator<int*>);
static_assert(std::weakly_incrementable<int>);
static_assert(std::incrementable<int>);
static_assert(std::input_iterator<int*>);
static_assert(std::forward_iterator<int*>);
static_assert(std::bidirectional_iterator<int*>);
static_assert(std::random_access_iterator<int*>);
static_assert(std::contiguous_iterator<int*>);
static_assert(std::sentinel_for<int*, int*>);
static_assert(std::sized_sentinel_for<int*, int*>);
static_assert(std::output_iterator<int*, int>);
static_assert(!std::input_iterator<void*>);
static_assert(std::indirectly_readable<int*>);
static_assert(std::readable<int*>);
static_assert(std::writable<int*, int>);

namespace {
struct InputOnly {
    using iterator_category = std::input_iterator_tag;
    using value_type        = int;
    using difference_type   = std::ptrdiff_t;
    mutable int storage     = 0;
    int& operator*() const
    {
        return storage;
    }
    InputOnly& operator++()
    {
        return *this;
    }
    InputOnly operator++(int)
    {
        return *this;
    }
    bool operator==(const InputOnly&) const = default;
};
} // namespace
static_assert(std::input_iterator<InputOnly>);
static_assert(!std::forward_iterator<InputOnly>);
static_assert(std::sentinel_for<InputOnly, InputOnly>);
static_assert(!std::sized_sentinel_for<InputOnly, InputOnly>);

// --- std::ranges::iter_move / iter_swap -----------------------------------------
static_assert(std::is_same_v<decltype(std::ranges::iter_move(std::declval<int*>())), int&&>);

// --- advance / distance / next / prev --------------------------------------
constexpr int arr[] = { 10, 20, 30, 40, 50 };
static_assert(std::distance(arr, arr + 5) == 5);
static_assert(*std::next(arr, 2) == 30);
static_assert(*std::prev(arr + 4, 2) == 30);
static_assert(std::distance(std::next(arr), std::prev(arr + 5)) == 3);

namespace {
struct CountingIt {
    using iterator_category = std::forward_iterator_tag;
    using value_type        = int;
    using difference_type   = std::ptrdiff_t;
    using pointer           = const int*;
    using reference         = int;
    int v                   = 0;
    constexpr reference operator*() const
    {
        return v;
    }
    constexpr CountingIt& operator++()
    {
        ++v;
        return *this;
    }
    constexpr CountingIt operator++(int)
    {
        auto c = *this;
        ++v;
        return c;
    }
    bool operator==(const CountingIt&) const = default;
};
} // namespace
constexpr bool advance_test()
{
    CountingIt it;
    std::advance(it, 3);
    if (it.v != 3)
        return false;
    if (std::distance(CountingIt {}, it) != 3)
        return false;
    return true;
}
static_assert(advance_test());

// --- std::ranges::advance / std::ranges::distance -----------------------------------
static_assert(std::ranges::distance(arr, arr + 5) == 5);
constexpr bool ranges_advance_test()
{
    auto it = arr;
    std::ranges::advance(it, 2);
    return *it == 30;
}
static_assert(ranges_advance_test());

// --- reverse_iterator -------------------------------------------------------
constexpr bool reverse_test()
{
    std::reverse_iterator<const int*> rit(arr + 5);
    if (*rit != 50)
        return false;
    if (rit[2] != 30)
        return false;
    ++rit;
    if (*rit != 40)
        return false;
    std::reverse_iterator<const int*> r2 = rit + 2;
    if (*r2 != 20)
        return false;
    if (r2 - rit != 2)
        return false;
    return true;
}
static_assert(reverse_test());
static_assert(std::random_access_iterator<std::reverse_iterator<const int*>>);
static_assert(std::is_same_v<std::iter_value_t<std::reverse_iterator<const int*>>, int>);

// --- move_iterator ----------------------------------------------------------
constexpr bool move_it_test()
{
    std::move_iterator<const int*> mit(arr + 1);
    if (*mit != 20)
        return false;
    static_assert(std::is_same_v<decltype(*mit), const int&&>);
    return true;
}
static_assert(move_it_test());

// --- counted_iterator -------------------------------------------------------
constexpr bool counted_test()
{
    std::counted_iterator cit(arr, 3);
    if (*cit != 10)
        return false;
    if (cit.count() != 3)
        return false;
    ++cit;
    if (cit.count() != 2)
        return false;
    return true;
}
static_assert(counted_test());
static_assert(std::random_access_iterator<std::counted_iterator<const int*>>);
static_assert(std::sized_sentinel_for<std::default_sentinel_t, std::counted_iterator<const int*>>);

// --- common_iterator --------------------------------------------------------
constexpr bool common_it_test()
{
    std::common_iterator<const int*, std::default_sentinel_t> ci(arr);
    if (*ci != 10)
        return false;
    return true;
}
static_assert(common_it_test());

// --- insert iterators ---------------------------------------------------------
struct SimpleVec {
    using value_type = int;
    using iterator   = int*;
    int data[8]      = {};
    int n            = 0;
    void push_back(int x)
    {
        data[n++] = x;
    }
    int* insert(int* pos, int x)
    {
        for (int* p = data + n; p > pos; --p)
            *p = *(p - 1);
        *pos = x;
        ++n;
        return pos;
    }
    int* begin()
    {
        return data;
    }
    int* end()
    {
        return data + n;
    }
};
bool insert_test()
{
    SimpleVec v;
    v.push_back(1);
    v.push_back(3);
    *std::inserter(v, v.begin() + 1) = 2;
    *std::back_inserter(v)           = 4;
    return v.n == 4 && v.data[0] == 1 && v.data[1] == 2 && v.data[2] == 3 && v.data[3] == 4;
}

// --- size / ssize / empty / data --------------------------------------------
static_assert(std::size(arr) == 5);
static_assert(std::ssize(arr) == 5);
static_assert(!std::empty(arr));
static_assert(std::data(arr) == arr);
static_assert(std::ranges::size(arr) == 5);
static_assert(std::is_same_v<decltype(std::ssize(arr)), std::ptrdiff_t>);

struct NonContiguousRange {
    int* begin()
    {
        return nullptr;
    }
    int* end()
    {
        return nullptr;
    }
};

struct ContiguousRange {
    int buf[4] = {};
    int* data()
    {
        return buf;
    }
};

template <typename R, typename = void> struct HasRangesData : std::false_type { };
template <typename R>
struct HasRangesData<R, std::void_t<decltype(std::ranges::data(std::declval<R&>()))>> : std::true_type { };
static_assert(!HasRangesData<NonContiguousRange>::value);
static_assert(HasRangesData<ContiguousRange>::value);
static_assert(std::is_same_v<std::ostream_iterator<int>::iterator_category, std::output_iterator_tag>);

// --- const_iterator adaptor ---------------------------------------------------
static_assert(std::contiguous_iterator<std::const_iterator<int*>>);
static_assert(std::is_same_v<std::iter_const_reference_t<std::const_iterator<int*>>, const int&>);

int main()
{
    if (!insert_test())
        return 1;
    // unreachable_sentinel / default_sentinel sanity
    if (!(std::default_sentinel == std::default_sentinel))
        return 2;
    return 0;
}
