/** @file shared_storage.cpp
 * @brief Check C++23 [util.smartptr.shared.const] and [util.smartptr.shared.create].
 * @verifies REQ-CPP23-20-01-L05
 * @verifies REQ-CPP23-20-02-L04
 */
#include <cstdint>
#include <memory>

bool reject               = false;
int active                = 0;
int live                  = 0;
unsigned long minimumSize = 0;

void* operator new(unsigned long size)
{
    if (reject) {
        reject = false;
        throw std::bad_alloc {};
    }
    if (size < minimumSize) {
        throw std::bad_alloc {};
    }
    ++active;
    return std::malloc(size);
}
void operator delete(void* ptr) noexcept
{
    --active;
    std::free(ptr);
}

struct Item {
    Item()
    {
        ++live;
    }
    ~Item()
    {
        --live;
    }
};

struct alignas(64) AlignedBuffer {
    long value;
};

struct Buffer {
    long words[24];
};

int main()
{
    Item* raw = new Item;
    reject    = true;
    try {
        std::shared_ptr<Item> owner(raw);
        return 1;
    } catch (const std::bad_alloc&) {
        if (active || live) {
            return 2;
        }
    }
    {
        auto owner = std::make_shared<Item>();
        if (active != 1 || live != 1) {
            return 3;
        }
    }
    minimumSize = sizeof(Buffer);
    try {
        auto large       = std::make_shared<Buffer>();
        large->words[23] = 42;
        if (active != 1 || large->words[23] != 42) {
            return 5;
        }
    } catch (const std::bad_alloc&) {
        return 6;
    }
    minimumSize = 0;
    {
        auto aligned = std::make_shared<AlignedBuffer>();
        if (reinterpret_cast<std::uintptr_t>(aligned.get()) % alignof(AlignedBuffer) != 0) {
            return 7;
        }
    }
    return (active == 0 && live == 0) ? 0 : 4;
}
