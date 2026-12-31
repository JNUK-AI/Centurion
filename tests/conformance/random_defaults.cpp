/** @file random_defaults.cpp
 * @brief Check C++23 [class.default.ctor] and [dcl.fct.default].
 * @verifies REQ-CPP23-11-03-L02
 */
template <typename T> struct Batch {
    static constexpr unsigned int start = 17;
    unsigned int count;
    T ratio;
    explicit Batch(unsigned int n = start, T value = T(0.25))
        : count(n)
        , ratio(value)
    {
    }
};

int main()
{
    Batch<double> defaults;
    Batch<double> brace {};
    Batch<double> partial(6);
    Batch<double> supplied(8, 0.5);
    if (defaults.count != 17 || defaults.ratio != 0.25 || brace.count != 17 || brace.ratio != 0.25) {
        return 1;
    }
    if (partial.count != 6 || partial.ratio != 0.25) {
        return 2;
    }
    return supplied.count == 8 && supplied.ratio == 0.5 ? 0 : 3;
}
