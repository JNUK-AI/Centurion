// @verifies REQ-CPP23-9.5.4-02-L12
// @verifies REQ-CPP23-9.5.4-02-L07
// ISO/IEC 14882:2024 [dcl.fct.def.coroutine] [expr.await]
// @verifies REQ-CPP23-9.5.4-02-L10
// @verifies REQ-CPP23-9.5.4-02-L11
#include <coroutine>

int observed;
int resumes;
struct Step {
    int value;
    bool await_ready() noexcept
    {
        return false;
    }
    void await_suspend(std::coroutine_handle<>) noexcept { }
    int await_resume() noexcept
    {
        ++resumes;
        return value;
    }
};
struct Toggle {
    bool value;
    bool await_ready() noexcept
    {
        return false;
    }
    void await_suspend(std::coroutine_handle<>) noexcept { }
    bool await_resume() noexcept
    {
        ++resumes;
        value = !value;
        return value;
    }
};
struct Deferred {
    Step operator co_await() noexcept
    {
        return Step { 4 };
    }
};
struct Job {
    struct promise_type {
        Job get_return_object()
        {
            return Job { std::coroutine_handle<promise_type>::from_promise(*this) };
        }
        std::suspend_always initial_suspend() noexcept
        {
            return {};
        }
        std::suspend_always final_suspend() noexcept
        {
            return {};
        }
        void return_void() { }
        void unhandled_exception() { }
    };
    std::coroutine_handle<promise_type> handle;
};
Job sample()
{
    observed = co_await Deferred {};
    if (co_await Step { 0 } && co_await Step { 1 })
        observed = -99;
    Toggle toggle { false };
    do {
        ++observed;
    } while (co_await toggle);
    for (int n = 0; n < co_await Step { 2 }; n += co_await Step { 1 })
        observed += n;
    co_return;
}
int main()
{
    Job job = sample();
    for (int i = 0; i < 10 && !job.handle.done(); ++i)
        job.handle.resume();
    bool ok = job.handle.done() && observed == 7 && resumes == 9;
    job.handle.destroy();
    return ok ? 0 : 1;
}
