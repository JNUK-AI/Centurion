/** @file random_scalar.cpp
 * @brief Check C++23 [rand.dist.uni], [rand.dist.bern] and [rand.dist.norm].
 * @verifies REQ-CPP23-STDLIB-17C-L11
 * @verifies REQ-CPP23-STDLIB-17C-L12
 * @verifies REQ-CPP23-STDLIB-17C-L13
 */
#include <random>

int main()
{
    std::minstd_rand engine;
    std::uniform_int_distribution<int> integers(-7, 13);
    std::uniform_int_distribution<int>::param_type fixed(4, 4);
    if (integers(engine, fixed) != 4 || integers.min() != -7 || integers.max() != 13) {
        return 1;
    }
    std::uniform_real_distribution<double> real(-1.0, 0.0);
    std::bernoulli_distribution coin;
    std::bernoulli_distribution::param_type certain(1.0);
    if (!coin(engine, certain) || coin.p() != 0.5) {
        return 2;
    }
    std::normal_distribution<double> normal(5.0, 2.0);
    if (normal.max() != std::numeric_limits<double>::infinity() || normal.min() != -normal.max()) {
        return 3;
    }
    std::binomial_distribution<int> trials(7, 1.0);
    double sum = 0.0;
    for (int i = 0; i < 4096; ++i) {
        const double sample = real(engine);
        if (sample < -1.0 || sample >= 0.0 || trials(engine) != 7) {
            return 4;
        }
        sum += normal(engine);
    }
    return sum > 4.8 * 4096 && sum < 5.2 * 4096 ? 0 : 5;
}
