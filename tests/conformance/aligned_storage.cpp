/** @file aligned_storage.cpp
 * @brief Check Itanium ABI 2.7 and ISO C++23 [expr.new] and [expr.delete].
 * @verifies REQ-CPP23-7.2-01-L14
 * @verifies REQ-CPP23-7.2-01-L13
 * @verifies REQ-CPP23-7.2-01-L15
 */
#include <new>

int remaining = 3;

constexpr auto entryAlignment = __STDCPP_DEFAULT_NEW_ALIGNMENT__ * 4;

struct alignas(entryAlignment) Entry {
    ~Entry()
    {
        --remaining;
    }
};

static_assert(alignof(Entry) == 64UL);

int main()
{
    Entry* array = new Entry[3];
    if (reinterpret_cast<unsigned long>(array) % 64UL != 0UL) {
        return 1;
    }
    delete[] array;
    return remaining == 0 ? 0 : 2;
}
