/** @file reference_storage.cpp
 * @brief Check C++23 [basic.start.dynamic] and [dcl.init.ref] before allocation.
 * @verifies REQ-CPP23-6.9.3.2-01-L09
 */
struct Meter {
    unsigned long count;
    unsigned long reserved;
};

Meter* meter()
{
    static Meter value {};
    return &value;
}

Meter& counter = *meter();

int main()
{
    if (&counter != meter()) {
        return 1;
    }
    ++counter.count;
    return meter()->count == 1UL ? 0 : 2;
}
