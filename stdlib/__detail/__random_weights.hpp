/** @file __random_weights.hpp
 * @brief Weighted distributions for C++23 [rand.dist.samp].
 */
#pragma once

#include "__random.hpp"
#include <iosfwd>
#include <vector>

namespace std {
/** @brief Carry a function pointer through generic weight evaluation [rand.dist.samp].
 * @satisfies REQ-CPP23-STDLIB-17C-L28
 */
struct __weight_function {
    double (*function)(double); ///< Evaluate a position. @satisfies REQ-CPP23-STDLIB-17C-L28
    /** @brief Return the weight. @satisfies REQ-CPP23-STDLIB-17C-L28 */
    double operator()(double point) const
    {
        return function(point);
    }
};

/** @brief Select an index from normalised weights [rand.dist.samp.discrete].
 * @satisfies REQ-CPP23-STDLIB-17C-L18
 */
template <typename IntType = int> class discrete_distribution {
public:
    using result_type = IntType;
    /** @brief Store normalised probabilities.
     * @satisfies REQ-CPP23-STDLIB-17C-L18
     */
    struct param_type {
        using distribution_type = discrete_distribution;
        vector<double> __probs {};
        param_type()
        {
            __probs.push_back(1.0);
        }
        param_type(initializer_list<double> weights)
            : __probs(weights)
        {
            __normalize();
        }
        template <typename Input> param_type(Input first, Input last)
        {
            __assign(first, last);
        }
        template <typename Input> void __assign(Input first, Input last)
        {
            __probs.clear();
            for (; first != last; ++first) {
                __probs.push_back(static_cast<double>(*first));
            }
            __normalize();
        }
        /** @brief Evaluate function weights [rand.dist.samp]. @satisfies REQ-CPP23-STDLIB-17C-L28 */
        param_type(size_t count, double low, double high, double (*fn)(double))
        {
            __weight_function weight { fn };
            __assign(count, low, high, weight);
        }
        template <typename Function> param_type(size_t count, double low, double high, Function weight)
        {
            __assign(count, low, high, weight);
        }
        template <typename Function> void __assign(size_t count, double low, double high, Function weight)
        {
            __probs.clear();
            for (size_t i = 0; i < count; ++i) {
                const double sample = weight(low + (i + 0.5) * (high - low) / count);
                __probs.push_back(sample);
            }
            __normalize();
        }
        void __normalize()
        {
            double sum = 0.0;
            for (size_t i = 0; i < __probs.size(); ++i) {
                sum += __probs[i];
            }
            if (sum <= 0.0) {
                __probs.clear();
                __probs.push_back(1.0);
                return;
            }
            for (size_t i = 0; i < __probs.size(); ++i) {
                __probs[i] /= sum;
            }
        }
        vector<double> probabilities() const
        {
            return __probs;
        }
        friend bool operator==(const param_type& a, const param_type& b)
        {
            return a.__probs == b.__probs;
        }
        friend bool operator!=(const param_type& a, const param_type& b)
        {
            return !(a == b);
        }
    };

    discrete_distribution()
        : __parameters()
    {
    }
    discrete_distribution(initializer_list<double> weights)
        : __parameters(weights)
    {
    }
    template <typename Input>
    discrete_distribution(Input first, Input last)
        : __parameters()
    {
        __parameters.__assign(first, last);
    }
    /** @brief Evaluate function weights [rand.dist.samp]. @satisfies REQ-CPP23-STDLIB-17C-L28 */
    discrete_distribution(size_t count, double low, double high, double (*fn)(double))
        : __parameters()
    {
        __weight_function weight { fn };
        __parameters.__assign(count, low, high, weight);
    }
    template <typename Function>
    discrete_distribution(size_t count, double low, double high, Function weight)
        : __parameters()
    {
        __parameters.__assign(count, low, high, weight);
    }
    explicit discrete_distribution(const param_type& p)
        : __parameters(p)
    {
    }
    param_type param() const
    {
        return __parameters;
    }
    void param(const param_type& p)
    {
        __parameters = p;
    }
    vector<double> probabilities() const
    {
        return __parameters.probabilities();
    }
    result_type min() const noexcept
    {
        return 0;
    }
    result_type max() const noexcept
    {
        return static_cast<result_type>(__parameters.__probs.size() - 1);
    }
    void reset() noexcept { }
    template <typename Generator> result_type operator()(Generator& engine) const
    {
        return (*this)(engine, __parameters);
    }
    template <typename Generator> result_type operator()(Generator& engine, const param_type& p) const
    {
        double target = __random_unit(engine);
        for (size_t i = 0; i + 1 < p.__probs.size(); ++i) {
            if (target < p.__probs[i]) {
                return static_cast<result_type>(i);
            }
            target -= p.__probs[i];
        }
        return static_cast<result_type>(p.__probs.size() - 1);
    }
    friend bool operator==(const discrete_distribution& a, const discrete_distribution& b)
    {
        return a.__parameters == b.__parameters;
    }
    friend bool operator!=(const discrete_distribution& a, const discrete_distribution& b)
    {
        return !(a == b);
    }

private:
    param_type __parameters;
};

/** @brief Store the boundaries and densities of consecutive intervals [rand.dist.samp].
 * @satisfies REQ-CPP23-STDLIB-17C-L21
 */
template <typename Real, bool Linear> class __piecewise_distribution {
public:
    using result_type = Real;
    /** @brief Normalise weights by the integral over the support.
     * @satisfies REQ-CPP23-STDLIB-17C-L21
     */
    struct param_type {
        using distribution_type = __piecewise_distribution;
        vector<Real> __edges {};
        vector<Real> __heights {};
        param_type()
        {
            __unit();
        }

        void __unit()
        {
            __edges.clear();
            __heights.clear();
            __edges.push_back(Real(0));
            __edges.push_back(Real(1));
            __heights.push_back(Real(1));
            if (Linear) {
                __heights.push_back(Real(1));
            }
        }
        template <typename Input, typename Weights> param_type(Input first, Input last, Weights weights)
        {
            __assign(first, last, weights);
        }
        template <typename Input, typename Weights> void __assign(Input first, Input last, Weights weights)
        {
            __edges.clear();
            __heights.clear();
            for (; first != last; ++first) {
                __edges.push_back(static_cast<Real>(*first));
            }
            if (__edges.size() < 2) {
                __unit();
                return;
            }
            const size_t count = Linear ? __edges.size() : __edges.size() - 1;
            for (size_t i = 0; i < count; ++i) {
                __heights.push_back(static_cast<Real>(*weights));
                ++weights;
            }
            __normalize();
        }
        /** @brief Evaluate function weights [rand.dist.samp]. @satisfies REQ-CPP23-STDLIB-17C-L28 */
        param_type(initializer_list<Real> edges, double (*fn)(double))
            : __edges(edges)
        {
            __weight_function weight { fn };
            __evaluate(weight);
        }
        template <typename Function>
        param_type(initializer_list<Real> edges, Function weight)
            : __edges(edges)
        {
            __evaluate(weight);
        }
        /** @brief Evaluate function weights [rand.dist.samp]. @satisfies REQ-CPP23-STDLIB-17C-L28 */
        param_type(size_t count, Real low, Real high, double (*fn)(double))
        {
            __weight_function weight { fn };
            __assign(count, low, high, weight);
        }
        template <typename Function> param_type(size_t count, Real low, Real high, Function weight)
        {
            __assign(count, low, high, weight);
        }
        template <typename Function> void __assign(size_t count, Real low, Real high, Function weight)
        {
            __edges.clear();
            __heights.clear();
            if (count == 0) {
                count = 1;
            }
            for (size_t i = 0; i < count; ++i) {
                __edges.push_back(low + i * (high - low) / count);
            }
            __edges.push_back(high);
            __evaluate(weight);
        }
        template <typename Function> void __evaluate(Function weight)
        {
            if (__edges.size() < 2) {
                __unit();
                return;
            }
            const size_t count = Linear ? __edges.size() : __edges.size() - 1;
            for (size_t i = 0; i < count; ++i) {
                const Real point    = Linear ? __edges[i] : (__edges[i] + __edges[i + 1]) / 2;
                const double sample = weight(point);
                __heights.push_back(sample);
            }
            __normalize();
        }

        /** @brief Integrate one linear segment or rectangle.
         * @satisfies REQ-CPP23-STDLIB-17C-L20
         */
        Real __mass(size_t i) const
        {
            const Real width = __edges[i + 1] - __edges[i];
            return Linear ? width * (__heights[i] + __heights[i + 1]) / 2 : width * __heights[i];
        }
        /** @brief Convert interval probabilities to densities [rand.dist.samp.pconst].
         * @satisfies REQ-CPP23-STDLIB-17C-L19
         */
        void __normalize()
        {
            Real total = 0;
            for (size_t i = 0; i + 1 < __edges.size(); ++i) {
                total += Linear ? __mass(i) : __heights[i];
            }
            for (size_t i = 0; i < __heights.size(); ++i) {
                __heights[i] /= total;
                if (!Linear) {
                    __heights[i] /= __edges[i + 1] - __edges[i];
                }
            }
        }
        vector<Real> intervals() const
        {
            return __edges;
        }
        vector<Real> densities() const
        {
            return __heights;
        }
        friend bool operator==(const param_type& a, const param_type& b)
        {
            return a.__edges == b.__edges && a.__heights == b.__heights;
        }
        friend bool operator!=(const param_type& a, const param_type& b)
        {
            return !(a == b);
        }
    };
    __piecewise_distribution()
        : __parameters()
    {
    }
    template <typename Input, typename Weights>
    __piecewise_distribution(Input first, Input last, Weights weights)
        : __parameters()
    {
        __parameters.__assign(first, last, weights);
    }
    /** @brief Evaluate function weights [rand.dist.samp]. @satisfies REQ-CPP23-STDLIB-17C-L28 */
    __piecewise_distribution(initializer_list<Real> edges, double (*fn)(double))
        : __parameters()
    {
        __weight_function weight { fn };
        __parameters.__edges.clear();
        __parameters.__heights.clear();
        for (Real edge : edges) {
            __parameters.__edges.push_back(edge);
        }
        __parameters.__evaluate(weight);
    }
    template <typename Function>
    __piecewise_distribution(initializer_list<Real> edges, Function weight)
        : __parameters()
    {
        __parameters.__edges.clear();
        __parameters.__heights.clear();
        for (Real edge : edges) {
            __parameters.__edges.push_back(edge);
        }
        __parameters.__evaluate(weight);
    }
    /** @brief Evaluate function weights [rand.dist.samp]. @satisfies REQ-CPP23-STDLIB-17C-L28 */
    __piecewise_distribution(size_t count, Real low, Real high, double (*fn)(double))
        : __parameters()
    {
        __weight_function weight { fn };
        __parameters.__assign(count, low, high, weight);
    }
    template <typename Function>
    __piecewise_distribution(size_t count, Real low, Real high, Function weight)
        : __parameters()
    {
        __parameters.__assign(count, low, high, weight);
    }
    explicit __piecewise_distribution(const param_type& p)
        : __parameters(p)
    {
    }
    param_type param() const
    {
        return __parameters;
    }
    void param(const param_type& p)
    {
        __parameters = p;
    }
    vector<Real> intervals() const
    {
        return __parameters.intervals();
    }
    vector<Real> densities() const
    {
        return __parameters.densities();
    }
    Real min() const noexcept
    {
        return __parameters.__edges.front();
    }
    Real max() const noexcept
    {
        return __parameters.__edges.back();
    }
    void reset() noexcept { }
    template <typename Generator> Real operator()(Generator& engine) const
    {
        return (*this)(engine, __parameters);
    }
    /** @brief Invert the integral within the selected interval [rand.dist.samp.plinear].
     * @satisfies REQ-CPP23-STDLIB-17C-L20
     */
    template <typename Generator> Real operator()(Generator& engine, const param_type& p) const
    {
        double target = __random_unit(engine);
        for (size_t i = 0; i + 1 < p.__edges.size(); ++i) {
            const double mass = p.__mass(i);
            if (target < mass) {
                const double left   = p.__edges[i];
                const double height = p.__heights[i];
                if (!Linear || target == 0.0) {
                    return target == 0.0 ? left : left + target / height;
                }
                const double slope = (p.__heights[i + 1] - height) / (p.__edges[i + 1] - left);
                return left + 2.0 * target / (height + ::sqrt(height * height + 2.0 * slope * target));
            }
            target -= mass;
        }
        return p.__edges.back();
    }
    friend bool operator==(const __piecewise_distribution& a, const __piecewise_distribution& b)
    {
        return a.__parameters == b.__parameters;
    }
    friend bool operator!=(const __piecewise_distribution& a, const __piecewise_distribution& b)
    {
        return !(a == b);
    }

private:
    param_type __parameters;
};

/** @brief Transfer normalised parameters [rand.req.dist]. @satisfies REQ-CPP23-STDLIB-17C-L30 */
template <typename C, typename Traits, typename T>
basic_ostream<C, Traits>& operator<<(basic_ostream<C, Traits>& out, const discrete_distribution<T>& value)
{
    const auto old   = out.precision(21);
    const auto state = value.param();
    out << state.__probs.size();
    for (size_t i = 0; i < state.__probs.size(); ++i) {
        out << C(' ') << state.__probs[i];
    }
    out.precision(old);
    return out;
}

/** @brief Transfer normalised parameters [rand.req.dist]. @satisfies REQ-CPP23-STDLIB-17C-L30 */
template <typename C, typename Traits, typename T>
basic_istream<C, Traits>& operator>>(basic_istream<C, Traits>& in, discrete_distribution<T>& value)
{
    size_t count = 0;
    in >> count;
    if (count < 1) {
        return in;
    }
    auto state = value.param();
    state.__probs.clear();
    for (size_t i = 0; i < count; ++i) {
        double item = 0;
        if (!(in >> item)) {
            return in;
        }
        state.__probs.push_back(item);
    }
    value.param(state);
    return in;
}

/** @brief Transfer normalised parameters [rand.req.dist]. @satisfies REQ-CPP23-STDLIB-17C-L30 */
template <typename C, typename Traits, typename T, bool Linear>
basic_ostream<C, Traits>& operator<<(basic_ostream<C, Traits>& out, const __piecewise_distribution<T, Linear>& value)
{
    const auto old   = out.precision(21);
    const auto state = value.param();
    out << state.__edges.size();
    for (size_t i = 0; i < state.__edges.size(); ++i) {
        out << C(' ') << state.__edges[i];
    }
    for (size_t i = 0; i < state.__heights.size(); ++i) {
        out << C(' ') << state.__heights[i];
    }
    out.precision(old);
    return out;
}

/** @brief Transfer normalised parameters [rand.req.dist]. @satisfies REQ-CPP23-STDLIB-17C-L30 */
template <typename C, typename Traits, typename T, bool Linear>
basic_istream<C, Traits>& operator>>(basic_istream<C, Traits>& in, __piecewise_distribution<T, Linear>& value)
{
    size_t count = 0;
    in >> count;
    if (count < 2) {
        return in;
    }
    auto state = value.param();
    state.__edges.clear();
    for (size_t i = 0; i < count; ++i) {
        T item = 0;
        if (!(in >> item)) {
            return in;
        }
        state.__edges.push_back(item);
    }
    state.__heights.clear();
    for (size_t i = 0; i < (Linear ? count : count - 1); ++i) {
        T item = 0;
        if (!(in >> item)) {
            return in;
        }
        state.__heights.push_back(item);
    }
    value.param(state);
    return in;
}

/// Constant density on each interval. @satisfies REQ-CPP23-STDLIB-17C-L19
template <typename RealType = double> using piecewise_constant_distribution = __piecewise_distribution<RealType, false>;

/// Linear density on each interval. @satisfies REQ-CPP23-STDLIB-17C-L20
template <typename RealType = double> using piecewise_linear_distribution = __piecewise_distribution<RealType, true>;

} // namespace std
