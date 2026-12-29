/** @file reference_promise.cpp
 * @brief Check ISO C++23 [futures.promise] and [futures.unique.future].
 * @verifies REQ-CPP23-33-01-L06
 */
#include <future>

int main()
{
    int target = 19;
    std::promise<int&> producer;
    auto result = producer.get_future();
    producer.set_value(target);
    int& alias = result.get();
    if (&alias != &target || result.valid()) {
        return 1;
    }
    alias = 37;
    if (target != 37) {
        return 2;
    }
    try {
        producer.set_value(target);
        return 3;
    } catch (const std::future_error& e) {
        if (e.code() != std::make_error_code(std::future_errc::promise_already_satisfied)) {
            return 4;
        }
    }
    std::promise<int&> second;
    auto shared = second.get_future().share();
    second.set_value(target);
    shared.get() = 41;
    if (&shared.get() != &target || target != 41) {
        return 7;
    }
    std::promise<const int&> readOnly;
    auto view = readOnly.get_future();
    readOnly.set_value(target);
    if (&view.get() != &target) {
        return 8;
    }
    std::future<int&> orphan;
    {
        std::promise<int&> temporary;
        orphan = temporary.get_future();
    }
    try {
        orphan.get();
        return 5;
    } catch (const std::future_error& e) {
        return e.code() == std::make_error_code(std::future_errc::broken_promise) ? 0 : 6;
    }
}
