// ISO/IEC 14882:2024 [dcl.fct.def.coroutine]
// @verifies REQ-CPP23-9.5.4-02-L09
#include <coroutine>
#include <new>
int allocation;
int release;
int created;
int parameter;
int destroyed;
int value;
struct Start {
    long first;
    long second;
    long third;
    bool await_ready() noexcept
    {
        return first != 21;
    }
    void await_suspend(std::coroutine_handle<>) noexcept { }
    void await_resume() noexcept { }
};
struct Result {
    struct promise_type {
        promise_type()
        {
            ++created;
        }
        promise_type(int x)
        {
            ++created;
            parameter = x;
        }
        ~promise_type()
        {
            ++destroyed;
        }
        void* operator new(std::size_t size)
        {
            return ::operator new(size);
        }
        void* operator new(std::size_t size, int key)
        {
            allocation = key;
            return ::operator new(size);
        }
        void operator delete(void* addr)
        {
            ::operator delete(addr);
        }
        void operator delete(void* addr, std::size_t)
        {
            ++release;
            ::operator delete(addr);
        }
        Result get_return_object()
        {
            return Result { std::coroutine_handle<promise_type>::from_promise(*this) };
        }
        Start initial_suspend() noexcept
        {
            return Start { 21, 7, 0 };
        }
        std::suspend_always final_suspend() noexcept
        {
            return {};
        }
        void return_value(int number)
        {
            value = number;
        }
        void unhandled_exception() { }
    };
    std::coroutine_handle<promise_type> handle;
};
Result compute(int key)
{
    co_return key;
}
struct Worker {
    int offset;
    Result compute(int key)
    {
        co_return key + offset;
    }
};
int main()
{
    Result plain = compute(37);
    if (plain.handle.done())
        return 5;
    plain.handle.resume();
    plain.handle.destroy();
    if (parameter != 37 || value != 37 || allocation != 37 || release != 1)
        return 1;
    Worker worker { 12 };
    Result member = worker.compute(2);
    member.handle.resume();
    member.handle.destroy();
    if (value != 14 || allocation != 37 || release != 2 || created != 2 || destroyed != 2)
        return 2;
    Result pending = compute(15);
    if (created != 3 || destroyed != 2)
        return 3;
    pending.handle.destroy();
    return release == 3 && destroyed == 3 ? 0 : 4;
}
