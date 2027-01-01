// ISO/IEC 14882:2024 [expr.await]
// @verifies REQ-CPP23-9.5.4-02-L08
#include <coroutine>
int output;
struct Token {
    int number;
    bool await_ready() noexcept
    {
        return false;
    }
    void await_suspend(std::coroutine_handle<>) noexcept { }
    int await_resume() noexcept
    {
        return number;
    }
};
struct Task {
    struct promise_type {
        Task get_return_object()
        {
            return Task { std::coroutine_handle<promise_type>::from_promise(*this) };
        }
        std::suspend_always initial_suspend() noexcept
        {
            return {};
        }
        std::suspend_always final_suspend() noexcept
        {
            return {};
        }
        auto await_transform(int amount)
        {
            return Token { amount + 2 };
        }
        auto await_transform(long amount)
        {
            return Token { static_cast<int>(amount) + 4 };
        }
        void return_void() noexcept { }
        void unhandled_exception() noexcept { }
    };
    std::coroutine_handle<promise_type> handle;
};
Task run()
{
    output = co_await 5;
    output += co_await 6L;
    co_return;
}
int main()
{
    Task task = run();
    for (int i = 0; i < 3 && !task.handle.done(); ++i)
        task.handle.resume();
    bool good = task.handle.done() && output == 17;
    task.handle.destroy();
    return good ? 0 : 1;
}
