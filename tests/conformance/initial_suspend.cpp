/**
 * @file initial_suspend.cpp
 * @brief Preserve the promise when initial_suspend returns a memory-class object.
 * @verifies REQ-CPP23-9.5.4-02-L03
 */
#include <coroutine>
struct LargeAwaiter {
    long a;
    long b;
    long c;
    bool await_ready() const noexcept
    {
        return true;
    }
    void await_suspend(std::coroutine_handle<>) const noexcept { }
    void await_resume() const noexcept { }
};
int observed;
struct Task {
    struct promise_type {
        long sentinel;
        promise_type()
            : sentinel(81)
        {
        }
        ~promise_type()
        {
            observed = sentinel;
        }
        Task get_return_object()
        {
            return {};
        }
        LargeAwaiter initial_suspend() noexcept
        {
            return { 1, 2, 3 };
        }
        std::suspend_never final_suspend() noexcept
        {
            return {};
        }
        void return_void()
        {
            observed = sentinel;
        }
        void unhandled_exception() { }
    };
};
Task run()
{
    co_return;
}
int main()
{
    run();
    return observed == 81 ? 0 : 1;
}
