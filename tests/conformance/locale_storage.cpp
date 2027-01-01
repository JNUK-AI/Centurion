/** @file locale_storage.cpp
 * @brief Check C++23 [locale.cons] and [locale.members].
 * @verifies REQ-CPP23-30-01-L05
 * @verifies REQ-CPP23-STDLIB-17C-L33
 */
#include <locale>
#include <stdexcept>

int instances = 0;

struct Token : std::locale::facet {
    static std::locale::id id;
    Token()
    {
        ++instances;
    }
    ~Token()
    {
        --instances;
    }
};
std::locale::id Token::id;

int main()
{
    std::locale base;
    {
        Token* value = new Token();
        std::locale owner(base, value);
        std::locale second = base.combine<Token>(owner);
        if (second.name() != "*" || &std::use_facet<Token>(second) != value || instances != 1) {
            return 1;
        }
    }
    if (instances != 0) {
        return 2;
    }
    try {
        std::locale ignored(static_cast<const char*>(nullptr));
        return 3;
    } catch (const std::runtime_error&) {
        return 0;
    }
}
