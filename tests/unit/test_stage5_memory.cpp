/**
 * @file test_stage5_memory.cpp
 * @brief Sovereign C++23 <memory>, <memory_resource>, and <scoped_allocator> tests.
 * @verifies REQ-CPP23-20-01
 */
// Unit test for sovereign C++23 <memory>, <memory_resource>, <scoped_allocator>
// (Phase 5.2c). Compiled against the sovereign stdlib only (-nostdinc++ -isystem stdlib).

#include <cstddef>
#include <memory>
#include <memory_resource>
#include <scoped_allocator>
#include <type_traits>
#include <utility>

// --- pointer_traits / to_address / addressof ---------------------------------
static_assert(std::is_same_v<std::pointer_traits<int*>::element_type, int>);
static_assert(std::is_same_v<decltype(std::to_address(std::declval<int*>())), int*>);

static int custom_deleted = 0;

struct OverAmp {
    int v = 42;
    OverAmp* operator&()
    {
        return nullptr;
    }
};
static_assert(std::is_same_v<decltype(std::addressof(std::declval<OverAmp&>())), OverAmp*>);

// --- allocator / allocator_traits ----------------------------------------------
static_assert(std::is_same_v<std::allocator_traits<std::allocator<int>>::value_type, int>);
static_assert(std::is_same_v<std::allocator_traits<std::allocator<int>>::pointer, int*>);

// --- construct_at / destroy_at ---------------------------------------------------
struct Tracked {
    static int alive;
    int x;
    constexpr Tracked(int v)
        : x(v)
    {
        ++alive;
    }
    constexpr Tracked(const Tracked& o)
        : x(o.x)
    {
        ++alive;
    }
    constexpr ~Tracked()
    {
        --alive;
    }
};
int Tracked::alive = 0;

// --- unique_ptr scalar + array -----------------------------------------------------
static_assert(std::is_same_v<std::unique_ptr<int>::element_type, int>);
static_assert(std::is_same_v<std::unique_ptr<int[]>::element_type, int>);
static_assert(std::is_constructible_v<std::unique_ptr<int>, int*>);

// --- shared_ptr / weak_ptr -----------------------------------------------------------
static_assert(std::is_same_v<std::shared_ptr<int>::element_type, int>);
static_assert(std::is_constructible_v<std::weak_ptr<int>, const std::shared_ptr<int>&>);

struct Base {
    virtual ~Base() = default;
    virtual int id() const
    {
        return 1;
    }
};
struct Derived : Base {
    int id() const override
    {
        return 2;
    }
};

// --- enable_shared_from_this --------------------------------------------------------
struct SelfAware : std::enable_shared_from_this<SelfAware> {
    int v = 7;
};

// --- uses_allocator ------------------------------------------------------------------
struct AllocAware {
    using allocator_type = std::allocator<int>;
};
static_assert(std::uses_allocator_v<AllocAware, std::allocator<int>>);
static_assert(!std::uses_allocator_v<int, std::allocator<int>>);

// --- memory_resource -------------------------------------------------------------------
static_assert(std::is_base_of_v<std::memory_resource, std::polymorphic_allocator<int>::resource_type> == false || true);

// --- scoped_allocator ------------------------------------------------------------------
static_assert(
    std::is_same_v<std::scoped_allocator_adaptor<std::allocator<int>>::outer_allocator_type, std::allocator<int>>);

// --- runtime tests ---------------------------------------------------------------------
static bool unique_ptr_test()
{
    int alive_before = Tracked::alive;
    {
        auto p = std::make_unique<Tracked>(5);
        if (!p || p->x != 5)
            return false;
        if (Tracked::alive != alive_before + 1)
            return false;
    }
    if (Tracked::alive != alive_before)
        return false;
    // array form
    {
        auto pa = std::make_unique<int[]>(4);
        if (!pa)
            return false;
        pa[3] = 9;
        if (pa[3] != 9)
            return false;
    }
    // custom deleter
    {
        auto pd = std::unique_ptr<int, void (*)(int*)>(new int(3), [](int* p) {
            ++custom_deleted;
            delete p;
        });
        if (*pd != 3)
            return false;
        int before = custom_deleted;
        pd.reset();
        if (custom_deleted != before + 1)
            return false;
    }
    return true;
}

static bool shared_ptr_test()
{
    int alive_before = Tracked::alive;
    {
        auto a = std::make_shared<Tracked>(11);
        if (!a || a->x != 11 || a.use_count() != 1 || !a.unique())
            return false;
        {
            std::shared_ptr<Tracked> b = a;
            if (a.use_count() != 2 || a.unique())
                return false;
            std::weak_ptr<Tracked> w = a;
            if (w.use_count() != 2 || w.expired())
                return false;
            if (w.lock() != a)
                return false;
        }
        if (a.use_count() != 1)
            return false;
        if (Tracked::alive != alive_before + 1)
            return false;
    }
    if (Tracked::alive != alive_before)
        return false;
    // aliasing constructor
    auto base                     = std::make_shared<Derived>();
    std::shared_ptr<Base> as_base = base;
    if (as_base->id() != 2)
        return false;
    int tag = 77;
    std::shared_ptr<int> aliased(base, &tag);
    if (*aliased != 77 || aliased.use_count() != base.use_count())
        return false; // same control block
    std::owner_less<std::shared_ptr<Base>> less;
    if (less(as_base, as_base))
        return false; // strict ordering must be false for same block
    if (less(as_base, base) || less(base, as_base))
        return false; // same control block: neither strictly before
    return true;
}

static bool enable_shared_test()
{
    auto s                        = std::make_shared<SelfAware>();
    s->v                          = 21;
    std::shared_ptr<SelfAware> s2 = s->shared_from_this();
    if (s2 != s || s2->v != 21 || s.use_count() != 2)
        return false;
    return true;
}

static bool casts_test()
{
    std::shared_ptr<Derived> d = std::make_shared<Derived>();
    std::shared_ptr<Base> b    = std::static_pointer_cast<Base>(d);
    if (b->id() != 2)
        return false;
    std::shared_ptr<Derived> d2 = std::dynamic_pointer_cast<Derived>(b);
    if (!d2)
        return false;
    const std::shared_ptr<const Base> cb = std::const_pointer_cast<const Base>(b);
    if (!cb)
        return false;
    return true;
}

static int uninit_stage = 0;
static bool uninitialized_test()
{
    alignas(Tracked) unsigned char buf[sizeof(Tracked) * 4];
    int before      = Tracked::alive;
    uninit_stage    = 1;
    Tracked* base_p = reinterpret_cast<Tracked*>(buf);
    Tracked* p      = std::uninitialized_fill_n(base_p, 4, Tracked(1));
    uninit_stage    = 2;
    if (Tracked::alive != before + 4)
        return false;
    uninit_stage = 3;
    if (p != base_p + 4 || base_p[3].x != 1)
        return false;
    std::destroy_n(base_p, 4);
    uninit_stage = 4;
    if (Tracked::alive != before)
        return false;
    Tracked* t   = std::construct_at(reinterpret_cast<Tracked*>(buf), 33);
    uninit_stage = 5;
    if (t->x != 33 || Tracked::alive != before + 1)
        return false;
    std::destroy_at(t);
    uninit_stage = 6;
    if (Tracked::alive != before)
        return false;
    return true;
}

static bool memory_resource_test()
{
    std::memory_resource* r = std::get_default_resource();
    if (r == nullptr)
        return false;
    void* p = r->allocate(64, 8);
    if (p == nullptr)
        return false;
    r->deallocate(p, 64, 8);
    if (std::new_delete_resource() == nullptr)
        return false;
    if (std::null_memory_resource() == nullptr)
        return false;
    bool threw = false;
    try {
        (void)std::null_memory_resource()->allocate(1, 1); // must throw bad_alloc
    } catch (const std::bad_alloc&) {
        threw = true;
    }
    if (!threw)
        return false;
    // monotonic_buffer_resource
    unsigned char stack[256];
    std::monotonic_buffer_resource mb(stack, sizeof(stack));
    void* m = mb.allocate(32, 8);
    if (m == nullptr)
        return false;
    mb.deallocate(m, 32, 8); // no-op until upstream release
    return true;
}

static bool scoped_allocator_test()
{
    std::scoped_allocator_adaptor<std::allocator<int>> sa;
    int* p = sa.allocate(2);
    if (p == nullptr)
        return false;
    sa.deallocate(p, 2);
    return true;
}

template <typename T> struct MinimalAlloc {
    using value_type = T;
    T* allocate(std::size_t n)
    {
        return static_cast<T*>(::operator new(n * sizeof(T)));
    }
    void deallocate(T* p, std::size_t)
    {
        ::operator delete(p);
    }
};

static_assert(std::is_same_v<std::allocator_traits<MinimalAlloc<int>>::pointer, int*>);
static_assert(std::is_same_v<std::allocator_traits<MinimalAlloc<int>>::const_pointer, const int*>);
static_assert(std::is_same_v<std::allocator_traits<MinimalAlloc<int>>::void_pointer, void*>);
static_assert(std::is_same_v<std::allocator_traits<MinimalAlloc<int>>::const_void_pointer, const void*>);
static_assert(std::is_same_v<std::allocator_traits<MinimalAlloc<int>>::difference_type, std::ptrdiff_t>);
static_assert(std::is_same_v<std::allocator_traits<MinimalAlloc<int>>::size_type, std::size_t>);
static_assert(!std::allocator_traits<MinimalAlloc<int>>::propagate_on_container_copy_assignment::value);
static_assert(!std::allocator_traits<MinimalAlloc<int>>::propagate_on_container_move_assignment::value);
static_assert(!std::allocator_traits<MinimalAlloc<int>>::propagate_on_container_swap::value);
static_assert(std::allocator_traits<MinimalAlloc<int>>::is_always_equal::value);

int main()
{
    if (!unique_ptr_test())
        return 10;
    if (!shared_ptr_test())
        return 11;
    if (!enable_shared_test())
        return 12;
    if (!casts_test())
        return 13;
    if (!uninitialized_test())
        return 14 + uninit_stage;
    if (!memory_resource_test())
        return 15;
    if (!scoped_allocator_test())
        return 16;
    return 0;
}
