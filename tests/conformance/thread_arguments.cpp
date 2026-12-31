/**
 * @file thread_arguments.cpp
 * @brief Check move-only thread invocation under [thread.thread.constr].
 * @verifies REQ-CPP23-33-01-L12
 * @verifies REQ-CPP23-7-02-L21
 */
#include <chrono>
#include <compare>
#include <functional>
#include <limits>
#include <thread>

struct Task {
    int* result;
    explicit Task(int* p)
        : result(p)
    {
    }
    Task(Task&&)      = default;
    Task(const Task&) = delete;
    void operator()(int value) &&
    {
        *result = value;
    }
};

int main()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    if ((nan <=> 0.0) != std::partial_ordering::unordered) {
        return 6;
    }
    using Delay         = std::chrono::duration<double, std::milli>;
    const double before = 1.0;
    const double after  = 2.0;
    if (!((before <=> after) < 0) || !((after <=> before) > 0) || (before <=> before) != 0) {
        return 4;
    }
    if (!(std::chrono::nanoseconds(10) < Delay(2)) || std::chrono::seconds(1) < Delay(2)) {
        return 5;
    }
    int answer = 0;
    std::thread worker(Task(&answer), 42);
    worker.join();
    if (answer != 42) {
        return 2;
    }
    std::thread refWorker([](int& x) { x = 17; }, std::ref(answer));
    refWorker.join();
    if (answer != 17) {
        return 3;
    }
    std::thread pairWorker([&](int a, int b) { answer = a * 10 + b; }, 4, 2);
    pairWorker.join();
    return answer == 42 ? 0 : 1;
}
