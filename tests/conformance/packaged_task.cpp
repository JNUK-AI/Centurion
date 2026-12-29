/** @file packaged_task.cpp
 * @brief Check ISO C++23 [futures.task] callable and state ownership.
 * @verifies REQ-CPP23-33-01-L06
 */
#include <future>

/** @brief Hold the offset for a mixed argument call. */
struct Offset {
    long offset; ///< Value to add.
    /** @brief Add both arguments to the offset. */
    long operator()(long x, long y) const
    {
        return offset + x + y;
    }
};

/** @brief Return the successor for a free function task. */
int successor(int n)
{
    return n + 1;
}

/** @brief Require a move when the task takes ownership. */
struct Token {
    int id; ///< Captured value.
    /** @brief Store the initial value. */
    explicit Token(int value)
        : id(value)
    {
    }
    /** @brief Transfer the value and mark the source. */
    Token(Token&& other) noexcept
        : id(other.id)
    {
        other.id = 0;
    }
    Token(const Token&) = delete;
    /** @brief Combine an argument with the stored value. */
    int operator()(int value)
    {
        return id + value;
    }
};

int main()
{
    std::packaged_task<double(int, char)> source(Offset { 9 });
    auto result = source.get_future();
    std::packaged_task<double(int, char)> task(std::move(source));
    if (source.valid() || !task.valid()) {
        return 1;
    }
    task(12, 7);
    if (result.get() != 28.0) {
        return 2;
    }
    try {
        task.get_future();
        return 3;
    } catch (const std::future_error& e) {
        if (e.code() != std::make_error_code(std::future_errc::future_already_retrieved)) {
            return 4;
        }
    }
    std::packaged_task<int(int)> byName(successor);
    std::packaged_task<int(int)> byPointer(&successor);
    auto first  = byName.get_future();
    auto second = byPointer.get_future();
    byName(10);
    byPointer(22);
    if (first.get() != 11 || second.get() != 23) {
        return 7;
    }
    Token token(15);
    std::packaged_task<int(int)> owned(std::move(token));
    auto third = owned.get_future();
    owned(16);
    if (token.id != 0 || third.get() != 31) {
        return 8;
    }
    std::packaged_task<int()> empty;
    try {
        empty.get_future();
        return 5;
    } catch (const std::future_error& e) {
        return e.code() == std::make_error_code(std::future_errc::no_state) ? 0 : 6;
    }
}
