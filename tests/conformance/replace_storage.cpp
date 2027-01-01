/** @file replace_storage.cpp
 * @brief Check C++23 [new.delete.array] and [new.delete.single] with scalar replacements.
 * @verifies REQ-CPP23-7.2-01-L15
 * @verifies REQ-CPP23-7.2-01-L14
 */
#include <new>

extern "C" void* malloc(unsigned long);
extern "C" void free(void*);

unsigned long requested = 0;
int releases            = 0;

void* operator new(unsigned long size)
{
    requested = size;
    return malloc(size);
}

void operator delete(void* ptr) noexcept
{
    ++releases;
    free(ptr);
}

int main()
{
    int* values = new int[3];
    if (requested != 3 * sizeof(int)) {
        return 1;
    }
    delete[] values;
    if (releases != 1) {
        return 2;
    }
    void* block = ::operator new(17UL);
    ::operator delete(block, 17UL);
    return releases == 2 ? 0 : 3;
}
