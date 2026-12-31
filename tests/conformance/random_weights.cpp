/** @file random_weights.cpp
 * @brief Check C++23 [rand.dist.samp] for unequal intervals and weights.
 * @verifies REQ-CPP23-STDLIB-17C-L18
 * @verifies REQ-CPP23-STDLIB-17C-L19
 * @verifies REQ-CPP23-STDLIB-17C-L20
 * @verifies REQ-CPP23-STDLIB-17C-L21
 * @verifies REQ-CPP23-STDLIB-17C-L28
 * @verifies REQ-CPP23-12-01-L11
 */
#include <random>

/** @brief Return the sample position [rand.dist.samp]. @satisfies REQ-CPP23-STDLIB-17C-L28 */
double position(double x)
{
    return x;
}

int main()
{
    std::piecewise_constant_distribution<double> unit({}, position);
    if (unit.max() != 1.0) {
        return 4;
    }
    std::discrete_distribution<int> weighted(2, 0.0, 4.0, position);
    if (weighted.probabilities()[1] != 0.75) {
        return 3;
    }
    double edges[]   = { 0.0, 1.0, 3.0 };
    double weights[] = { 0.0, 2.0, 1.0 };
    std::piecewise_constant_distribution<double> flat(edges, edges + 3, weights);
    std::piecewise_linear_distribution<double> ramp(edges, edges + 3, weights);
    std::discrete_distribution<int> indices { 0.0, 1.0 };
    auto densities = flat.densities();
    auto heights   = ramp.densities();
    if (densities.size() != 2 || densities[1] != 0.5 || heights.size() != 3 || heights[1] != 0.5) {
        return 1;
    }
    std::minstd_rand engine;
    for (int i = 0; i < 64; ++i) {
        const double x = flat(engine);
        const double y = ramp(engine);
        if (x < 1.0 || x >= 3.0 || y < 0.0 || y >= 3.0 || indices(engine) != 1) {
            return 2;
        }
    }
    return 0;
}
