/** @file random_engine_stream.cpp
 * @brief Check C++23 [rand.req.eng] after a partial cycle.
 * @verifies REQ-CPP23-STDLIB-17C-L25
 * @verifies REQ-CPP23-STDLIB-17C-L26
 * @verifies REQ-CPP23-STDLIB-17C-L27
 */
#include <random>
#include <sstream>

int main()
{
    std::seed_seq words;
    std::ranlux24 engine(words);
    engine.discard(21);
    std::ostringstream output;
    output << engine;
    std::istringstream input(output.str());
    std::ranlux24 restored;
    input >> restored;
    for (int i = 0; i < 30; ++i) {
        if (restored() != engine()) {
            return 1;
        }
    }
    return 0;
}
