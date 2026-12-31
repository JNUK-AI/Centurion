/** @file random_stream.cpp
 * @brief Check C++23 [rand.req.dist] stream round trips.
 * @verifies REQ-CPP23-STDLIB-17C-L14
 */
#include <random>
#include <sstream>

int main()
{
    std::normal_distribution<double> source(1.25, 3.5);
    std::ostringstream output;
    output << source;
    std::istringstream input(output.str());
    std::normal_distribution<double> target;
    input >> target;
    return source == target ? 0 : 1;
}
