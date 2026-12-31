/**
 * @file allocator_raw.cpp
 * @brief Test allocation without default construction [allocator.members].
 * @verifies REQ-CPP23-20-01-L04
 */
#include <memory>

struct Token {
    Token() = delete;
    explicit Token(int number)
        : value(number)
    {
    }
    int value;
};

int main()
{
    std::allocator<Token> tokens;
    Token* storage = tokens.allocate(2);
    std::construct_at(storage, 83);
    const int value = storage->value;
    std::destroy_at(storage);
    tokens.deallocate(storage, 2);
    return value == 83 ? 0 : 1;
}
