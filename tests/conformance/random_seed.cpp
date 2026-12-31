/** @file random_seed.cpp
 * @brief Check C++23 [rand.util.seedseq] with coincident and distinct output positions.
 * @verifies REQ-CPP23-STDLIB-17C-L22
 */
#include <random>

int main()
{
    unsigned input[] = { 1u, 2u, 3u };
    std::seed_seq sequence(input, input + 3);
    unsigned words[8] {};
    sequence.generate(words, words);
    if (words[0] != 0) {
        return 1;
    }
    sequence.generate(words, words + 1);
    if (words[0] != 4199328558u) {
        return 2;
    }
    sequence.generate(words, words + 2);
    if (words[0] != 2039731893u || words[1] != 260350100u) {
        return 3;
    }
    sequence.generate(words, words + 8);
    return words[0] == 3275708407u && words[7] == 3486643711u ? 0 : 4;
}
