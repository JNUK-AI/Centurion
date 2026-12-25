/**
 * @file test_stage5_metaprog.cpp
 * @brief Phase 5.1b compile-time unit tests for <type_traits>, <concepts>, <compare>, <version>, <stdfloat>.
 * @verifies REQ-CPP23-18-01
 * @verifies REQ-CPP23-21-01
 * @verifies REQ-CPP23-STDLIB-17A
 * @verifies REQ-CPP23-STDLIB-17B
 *
 * Compiled with -nostdinc++ against the sovereign stdlib only, so all checks
 * are static_asserts and no host header can collide with std:: definitions.
 */

#include <compare>
#include <concepts>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <ranges>
#include <stdfloat>
#include <type_traits>
#include <utility>
#include <version>

namespace {

struct Base { };
struct Derived : Base { };
struct Empty { };
struct Functor {
    constexpr int operator()(int x) const
    {
        return 2 * x;
    }
};
struct Less {
    constexpr bool operator()(int a, int b) const
    {
        return a < b;
    }
};
struct EqualTo {
    constexpr bool operator()(int a, int b) const
    {
        return a == b;
    }
};

// --- type_traits ------------------------------------------------------------

static_assert(std::is_integral_v<int>);
static_assert(std::is_integral_v<char8_t>);
static_assert(!std::is_integral_v<float>);
static_assert(std::is_floating_point_v<long double>);
static_assert(std::is_arithmetic_v<long long>);
static_assert(std::is_void_v<const void>);
static_assert(std::is_null_pointer_v<decltype(nullptr)>);
static_assert(std::is_pointer_v<int*>);
static_assert(!std::is_pointer_v<int>);
static_assert(std::is_reference_v<int&>);
static_assert(std::is_lvalue_reference_v<int&>);
static_assert(std::is_rvalue_reference_v<int&&>);
static_assert(std::is_array_v<int[3]>);
static_assert(std::is_bounded_array_v<int[3]>);
static_assert(std::is_unbounded_array_v<int[]>);
static_assert(std::rank_v<int[2][3]> == 2);
static_assert(std::extent_v<int[2][3]> == 2);
static_assert(std::extent_v<int[2][3], 1> == 3);
static_assert(std::is_same_v<std::remove_all_extents_t<int[2][3]>, int>);
static_assert(std::alignment_of_v<double> == alignof(double));
static_assert(std::is_member_pointer_v<int Base::*>);
static_assert(std::is_member_function_pointer_v<int (Base::*)()>);
static_assert(std::is_member_object_pointer_v<int Base::*>);
static_assert(std::is_object_v<int>);
static_assert(std::is_scalar_v<int*>);
static_assert(std::is_fundamental_v<int>);
static_assert(std::is_compound_v<int*>);
static_assert(std::is_signed_v<int>);
static_assert(std::is_unsigned_v<unsigned>);
static_assert(std::is_function_v<int(int)>);
static_assert(!std::is_function_v<int>);
static_assert(std::is_class_v<Base>);
static_assert(std::is_base_of_v<Base, Derived>);
static_assert(std::is_convertible_v<int, double>);
static_assert(!std::is_convertible_v<int*, double>);
static_assert(std::is_constructible_v<int, double>);
static_assert(std::is_copy_constructible_v<int>);
static_assert(std::is_move_assignable_v<int&>);
static_assert(!std::is_assignable_v<int, int>);
static_assert(std::is_destructible_v<int>);
static_assert(std::is_nothrow_destructible_v<int>);
static_assert(std::is_nothrow_constructible_v<int>);
static_assert(std::is_nothrow_convertible_v<int, double>);
static_assert(std::is_trivially_copyable_v<int>);
static_assert(std::is_standard_layout_v<Base>);
static_assert(std::is_empty_v<Empty>);
static_assert(std::has_unique_object_representations_v<int>);
static_assert(std::is_same_v<std::decay_t<int[3]>, int*>);
static_assert(std::is_same_v<std::decay_t<const int&>, int>);
static_assert(std::is_same_v<std::decay_t<int(int)>, int (*)(int)>);
static_assert(std::is_same_v<std::common_type_t<int, double>, double>);
static_assert(std::conjunction_v<std::true_type, std::is_integral<int>>);
static_assert(!std::disjunction_v<std::false_type, std::is_void<int>>);
static_assert(std::negation_v<std::false_type>);
static_assert(std::is_base_of_v<std::false_type, std::is_void<int>>);
static_assert(std::is_invocable_v<Functor, int>);
static_assert(!std::is_invocable_v<void>);
static_assert(std::is_same_v<std::invoke_result_t<Functor, int>, int>);
static_assert(std::is_invocable_r_v<double, Functor, int>);
static_assert(std::is_invocable_r_v<void, Functor, int>);
static_assert(std::is_same_v<std::make_signed_t<unsigned int>, int>);
static_assert(std::is_same_v<std::make_unsigned_t<int>, unsigned int>);
static_assert(std::is_swappable_v<int>);
static_assert(!std::is_swappable_with_v<int, int>);
static_assert(std::is_nothrow_swappable_v<int>);
static_assert(std::is_same_v<std::enable_if_t<true, int>, int>);
static_assert(std::is_same_v<std::conditional_t<true, int, char>, int>);
static_assert(std::is_same_v<std::remove_cvref_t<const int&>, int>);
static_assert(std::is_same_v<std::add_rvalue_reference_t<int&>, int&>);
static_assert(std::is_same_v<std::add_rvalue_reference_t<int>, int&&>);

// --- concepts ----------------------------------------------------------------

static_assert(std::same_as<int, int>);
static_assert(!std::same_as<int, const int>);
static_assert(std::derived_from<Derived, Base>);
static_assert(std::convertible_to<int, double>);
static_assert(std::integral<int>);
static_assert(std::signed_integral<int>);
static_assert(std::unsigned_integral<unsigned>);
static_assert(std::floating_point<float>);
static_assert(std::destructible<int>);
static_assert(std::constructible_from<int, double>);
static_assert(std::default_initializable<int>);
static_assert(std::move_constructible<int>);
static_assert(std::copy_constructible<int>);
static_assert(std::equality_comparable<int>);
static_assert(std::totally_ordered<int>);
static_assert(std::three_way_comparable<int>);
static_assert(std::movable<int>);
static_assert(std::copyable<int>);
static_assert(std::semiregular<int>);
static_assert(std::regular<int>);
static_assert(std::invocable<Functor, int>);
static_assert(std::regular_invocable<Functor, int>);
static_assert(std::predicate<Less, int, int>);
static_assert(std::relation<Less, int, int>);
static_assert(std::equivalence_relation<EqualTo, int>);
static_assert(std::strict_weak_order<Less, int>);
static_assert(std::assignable_from<int&, int>);
static_assert(std::swappable<int>);
static_assert(std::common_with<int, double>);
static_assert(std::boolean_testable<bool>);

// --- compare -------------------------------------------------------------------

using std::partial_ordering;
using std::strong_ordering;
using std::weak_ordering;

static_assert(strong_ordering::less < 0);
static_assert(strong_ordering::equal == 0);
static_assert(partial_ordering::unordered != 0);
static_assert(!(partial_ordering::unordered < 0));

constexpr strong_ordering so  = strong_ordering::less;
constexpr weak_ordering wo    = so; // strong -> weak implicit conversion
constexpr partial_ordering po = wo; // weak -> partial implicit conversion
static_assert(wo == weak_ordering::less);
static_assert(po == partial_ordering::less);
static_assert(std::is_eq(strong_ordering::equal));
static_assert(std::is_lt(strong_ordering::less));
static_assert(std::is_gteq(strong_ordering::equal));
static_assert(std::strong_order(1, 2) == strong_ordering::less);
static_assert(std::strong_order(3, 3) == 0);
static_assert(std::weak_order(1, 1) == weak_ordering::equivalent);
static_assert(std::partial_order(1, 2) == partial_ordering::less);
static_assert(std::is_same_v<std::compare_three_way_result<int, int>, strong_ordering>);
static_assert(std::is_same_v<std::common_comparison_category_t<strong_ordering, weak_ordering>, weak_ordering>);
static_assert(std::is_same_v<std::common_comparison_category_t<weak_ordering, partial_ordering>, partial_ordering>);
static_assert(std::compare_strong_order_fallback(1, 2) == strong_ordering::less);

// --- version -------------------------------------------------------------------

struct PubDerivedAgg : Base {
    int y;
};
static_assert(std::is_aggregate_v<PubDerivedAgg>);
static_assert(std::is_same_v<int, int>);
static_assert(!std::is_same_v<int, long>);
static_assert(std::is_convertible_v<Derived*, Base*>);
static_assert(!std::is_convertible_v<Base*, Derived*>);
static_assert(std::is_constructible_v<Derived>);
static_assert(std::is_assignable_v<int&, int>);
static_assert(!std::is_assignable_v<const int&, int>);
static_assert(std::is_destructible_v<PubDerivedAgg>);

#ifndef __cpp_lib_concepts
#error missing __cpp_lib_concepts
#endif
#if __cpp_lib_concepts < 202002L
#error __cpp_lib_concepts too old
#endif
#if __cpp_lib_three_way_comparison != 201907L
#error __cpp_lib_three_way_comparison wrong value
#endif

// --- Phase 17A/17B stdlib conformance checks ---

static_assert(std::is_same_v<std::integral_constant<int, 7>::type, std::integral_constant<int, 7>>);
#if !defined(__VICTORIOS_KERNEL__)
static_assert(std::integral_constant<int, 7> {}() == 7);
#endif
static_assert(std::is_same_v<std::bool_constant<true>, std::true_type>);
static_assert(std::is_same_v<std::true_type, std::integral_constant<bool, true>>);
static_assert(std::is_same_v<std::false_type, std::integral_constant<bool, false>>);
static_assert(sizeof(std::basic_common_reference<int, int, std::type_identity_t, std::type_identity_t>) >= 1);
#if !defined(__CENTURION__)
static_assert(std::is_same_v<std::common_reference_t<int*&&, int*&>, int* const&>);
#endif
static_assert(std::is_same_v<decltype(std::allocator_arg), const std::allocator_arg_t>);
constexpr bool testExchangeNoexcept()
{
    int x = 0;
    return noexcept(std::exchange(x, 1));
}
static_assert(testExchangeNoexcept());
static_assert(std::divides<> {}(10, 2) == 5);
static_assert(std::size(std::initializer_list<int> { 1, 2 }) == 2);
#if !defined(__GNUC__) || defined(__clang__) || __GNUC__ >= 15
static_assert(std::data(std::initializer_list<int> { 1, 2 }) != nullptr);
#endif
static_assert(std::is_same_v<std::views::all_t<int (&)[3]>, std::ranges::ref_view<int[3]>>);

} // namespace

/**
 * @brief Phase 5.1b entry point: all checks above are compile-time.
 * @return 0 on pass, 1 on runtime data() check failure.
 */
int main()
{
    if (std::data(std::initializer_list<int> { 1, 2 }) == nullptr) {
        return 1;
    }
    return 0;
}
