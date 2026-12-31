/**
 * @file list_emplace.cpp
 * @brief Check insertion and iterator stability under ISO/IEC 14882:2024 [list.modifiers].
 * @verifies REQ-CPP23-24-02-L07
 */
#include <list>

int main()
{
    std::list<int> values;
    auto last  = values.emplace(values.end(), 7);
    auto first = values.emplace(last, 3);
    if (values.size() != 2 || first != values.begin() || *first != 3 || *last != 7) {
        return 1;
    }
    return ++first == last ? 0 : 2;
}
