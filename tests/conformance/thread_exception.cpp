/**
 * @file thread_exception.cpp
 * @brief Preserve the promise across the catch in make_exception_ptr under [except.handle].
 * @verifies REQ-CPP23-14-02-L06
 */
#include <future>
void fail(std::promise<int> p)
{
    p.set_exception(std::make_exception_ptr(3));
}
int main()
{
    std::promise<int> p;
    auto f = p.get_future();
    fail(std::move(p));
    try {
        f.get();
    } catch (int i) {
        return i == 3 ? 0 : 2;
    }
    return 1;
}
