/** @file random_parameters.cpp
 * @brief Check C++23 [rand.dist] parameters, normalisation and bounds.
 * @verifies REQ-CPP23-STDLIB-17C-L02
 * @verifies REQ-CPP23-9-01-L14
 * @verifies REQ-CPP23-7.7-01-L11
 * @verifies REQ-CPP23-9-01-L15
 * @verifies REQ-CPP23-7-02-L12
 */
#include <random>

/** @brief Check temporary conversion [dcl.init.ref].
 * @param value Converted value.
 * @return The bound value.
 * @satisfies REQ-CPP23-7-02-L12
 */
static double readValue(const double& value)
{
    return value;
}

namespace records {
/** @brief Keep the record distinct from a scoped enumerator [basic.lookup].
 * @satisfies REQ-CPP23-9-01-L15
 */
struct Item {
    std::vector<Item> nodes; ///< Nested records.
    /** @brief Compare child nodes. @satisfies REQ-CPP23-9-01-L15 */
    bool operator==(const Item& other) const
    {
        return nodes == other.nodes;
    }
};
/// A scoped name cannot hide the record. @satisfies REQ-CPP23-9-01-L15
enum class Kind {
    Item, ///< Record category.
};
}

int main()
{
    records::Item root;
    if (!(root == root)) {
        return 9;
    }
    typedef unsigned short Word;
    static_assert(Word(0u - 1u) == 65535u);
    const unsigned modulus(17u);
    std::linear_congruential_engine<unsigned, 2, modulus - 2, modulus> local;
    if (local() != 0) {
        return 8;
    }
    int input = 17;
    if (readValue(17) != 17.0 || readValue(input) != 17.0) {
        return 7;
    }
    double unit             = 1.0;
    const double& reference = unit;
    if (reference != 1 || 1 != reference) {
        return 6;
    }
    using Params = std::binomial_distribution<>::param_type;
    Params fallback;
    Params partial(6);
    Params full(8, 0.25);
    if (fallback.t() != 1 || fallback.p() != 0.5 || partial.t() != 6 || partial.p() != 0.5) {
        return 1;
    }
    if (full.t() != 8 || full.p() != 0.25) {
        return 2;
    }
    std::discrete_distribution<int> weighted { 1.0, 3.0 };
    auto probabilities = weighted.probabilities();
    if (probabilities.size() != 2 || probabilities[0] != 0.25 || probabilities[1] != 0.75) {
        return 3;
    }
    std::piecewise_constant_distribution<double> constant;
    std::piecewise_linear_distribution<double> linear;
    if (constant.min() != 0.0 || constant.max() != 1.0 || linear.min() != 0.0 || linear.max() != 1.0) {
        return 4;
    }
    std::mt19937 generator;
    std::bernoulli_distribution no(0.0);
    std::bernoulli_distribution yes(1.0);
    return no(generator) || !yes(generator) ? 5 : 0;
}
