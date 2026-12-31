/** @file __random.hpp
 * @brief Sampling algorithms for C++23 [rand.dist].
 */
#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

namespace std {

/** @brief Form the balanced groups from [rand.adapt.ibits].
 * @satisfies REQ-CPP23-STDLIB-17C-L23
 */
template <typename Generator> uint64_t __random_bits(Generator& engine, unsigned count)
{
    if (count == 0) {
        return 0;
    }
    const uint64_t low   = Generator::min();
    const uint64_t range = static_cast<uint64_t>(Generator::max()) - low;
    if (range == ~0ULL) {
        return (static_cast<uint64_t>(engine()) - low) & (~0ULL >> (64 - count));
    }
    const uint64_t radix = range + 1;
    unsigned width       = 63;
    while ((radix >> width) == 0) {
        --width;
    }
    unsigned groups        = 1 + (count - 1) / width;
    const unsigned initial = count / groups;
    const uint64_t usable  = (radix >> initial) << initial;
    if (radix - usable > usable / groups) {
        ++groups;
    }
    const unsigned small = groups - count % groups;
    uint64_t value       = 0;
    for (unsigned i = 0; i < groups; ++i) {
        const unsigned take  = count / groups + (i < small ? 0 : 1);
        const uint64_t limit = (radix >> take) << take;
        uint64_t part        = 0;
        do {
            part = static_cast<uint64_t>(engine()) - low;
        } while (part >= limit);
        value = (value << take) | (part & (~0ULL >> (64 - take)));
    }
    return value;
}

/** @brief Count the random bits for an inclusive upper bound [rand.dist.uni.int].
 * @satisfies REQ-CPP23-STDLIB-17C-L31
 */
inline unsigned __random_width(uint64_t bound)
{
    unsigned width = 0;
    for (; bound != 0; bound >>= 1) {
        ++width;
    }
    return width;
}

/** @brief Reject draws outside the requested closed interval [rand.dist.uni.int].
 * @satisfies REQ-CPP23-STDLIB-17C-L13
 * @satisfies REQ-CPP23-STDLIB-17C-L31
 */
template <typename Generator, typename Integer> Integer __random_integer(Generator& engine, Integer low, Integer high)
{
#if defined(__CENTURION__) || defined(__SIZEOF_INT128__)
    if constexpr (sizeof(Integer) > sizeof(uint64_t)) {
#if defined(__CENTURION__)
        const Integer distance = high - low;
        const uint64_t top     = distance.high;
        const uint64_t bottom  = distance.low;
#else
        using Wide            = unsigned __int128;
        const Wide distance   = static_cast<Wide>(high) - static_cast<Wide>(low);
        const uint64_t top    = static_cast<uint64_t>(distance >> 64);
        const uint64_t bottom = static_cast<uint64_t>(distance);
#endif
        const unsigned bits = __random_width(top == 0 ? bottom : top);
        uint64_t lo         = 0;
        uint64_t hi         = 0;
        do {
            lo = __random_bits(engine, top == 0 ? bits : 64);
            if (top != 0) {
                hi = __random_bits(engine, bits);
            }
        } while (hi > top || (hi == top && lo > bottom));
#if defined(__CENTURION__)
        const Integer offset(lo, hi);
        return low + offset;
#else
        const Wide offset = (static_cast<Wide>(hi) << 64) | lo;
        return static_cast<Integer>(static_cast<Wide>(low) + offset);
#endif
    } else
#endif
    {
        const uint64_t span  = static_cast<uint64_t>(high) - static_cast<uint64_t>(low);
        const unsigned width = __random_width(span);
        uint64_t value       = 0;
        do {
            value = __random_bits(engine, width);
        } while (value > span);
        return static_cast<Integer>(static_cast<uint64_t>(low) + value);
    }
}

/** @brief Combine base-R digits in ascending order [rand.util.canonical].
 * @satisfies REQ-CPP23-STDLIB-17C-L17
 */
template <typename Real, size_t Bits, typename Generator> Real generate_canonical(Generator& engine)
{
    const size_t precision = numeric_limits<Real>::digits;
    const size_t bits      = Bits < precision ? Bits : precision;
    const Real radix       = static_cast<Real>(Generator::max() - Generator::min()) + Real(1);
    const Real target      = static_cast<Real>(::ldexp(1.0, static_cast<int>(bits)));
    Real sum               = 0;
    Real weight            = 1;
    do {
        sum += static_cast<Real>(engine() - Generator::min()) * weight;
        weight *= radix;
    } while (weight < target);
    const Real result = sum / weight;
    return result < Real(1) ? result : Real(1) - numeric_limits<Real>::epsilon() / Real(2);
}

/** @brief Resolve a Bernoulli trial one radix digit at a time [rand.dist.bern.bernoulli].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> bool __random_trial(Generator& engine, double probability)
{
    const double radix = static_cast<double>(Generator::max() - Generator::min()) + 1.0;
    while (probability > 0.0 && probability < 1.0) {
        probability = probability * radix - static_cast<double>(engine() - Generator::min());
    }
    return probability >= 1.0;
}

/** @brief Draw a binary fraction below one [rand.dist.uni.real].
 * @satisfies REQ-CPP23-STDLIB-17C-L13
 */
template <typename Generator> double __random_unit(Generator& engine)
{
    return generate_canonical<double, 53>(engine);
}

/** @brief Repeat the draw if rounding reaches the upper bound [rand.dist.uni.real].
 * @satisfies REQ-CPP23-STDLIB-17C-L13
 */
template <typename Generator, typename Real> Real __random_real(Generator& engine, Real low, Real high)
{
    Real value = low;
    do {
        value = static_cast<Real>(low + (high - low) * __random_unit(engine));
    } while (value >= high && low < high);
    return value;
}

/** @brief Draw a positive unit fraction for logarithms [rand.dist].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> double __random_open(Generator& engine)
{
    double value = 0.0;
    do {
        value = __random_unit(engine);
    } while (value == 0.0);
    return value;
}

/** @brief Apply the polar method to two independent draws [rand.dist.norm.normal].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> double __random_normal(Generator& engine)
{
    for (;;) {
        const double x      = 2.0 * __random_unit(engine) - 1.0;
        const double y      = 2.0 * __random_unit(engine) - 1.0;
        const double radius = x * x + y * y;
        if (radius > 0.0 && radius < 1.0) {
            return x * ::sqrt(-2.0 * ::log(radius) / radius);
        }
    }
}

/** @brief Use gamma rejection sampling with a shape adjustment below one [rand.dist.pois.gamma].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> double __random_gamma(Generator& engine, double shape)
{
    const double factor = shape < 1.0 ? ::pow(__random_open(engine), 1.0 / shape) : 1.0;
    const double d      = (shape < 1.0 ? shape + 1.0 : shape) - 1.0 / 3.0;
    const double scale  = 1.0 / ::sqrt(9.0 * d);
    for (;;) {
        const double x    = __random_normal(engine);
        const double root = 1.0 + scale * x;
        if (root > 0.0) {
            const double v = root * root * root;
            if (::log(__random_open(engine)) < 0.5 * x * x + d * (1.0 - v + ::log(v))) {
                return factor * d * v;
            }
        }
    }
}

/** @brief Use transformed rejection for large means [rand.dist.pois.poisson].
 * @details Use Hoermann's PTRS proposal with a logarithmic acceptance test.
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> uint64_t __random_poisson(Generator& engine, double mean)
{
    if (mean < 10.0) {
        const double limit = ::exp(-mean);
        uint64_t count     = 0;
        double product     = __random_open(engine);
        while (product > limit) {
            ++count;
            product *= __random_open(engine);
        }
        return count;
    }
    const double b       = 0.931 + 2.53 * ::sqrt(mean);
    const double a       = -0.059 + 0.02483 * b;
    const double scale   = 1.1239 + 1.1328 / (b - 3.4);
    const double squeeze = 0.9277 - 3.6224 / (b - 2.0);
    for (;;) {
        const double u   = __random_open(engine) - 0.5;
        const double v   = __random_open(engine);
        const double gap = 0.5 - ::fabs(u);
        if (gap == 0.0) {
            continue;
        }
        const double k = ::floor((2.0 * a / gap + b) * u + mean + 0.43);
        if (gap >= 0.07 && v <= squeeze) {
            return static_cast<uint64_t>(k);
        }
        if (k >= 0.0 && ::log(v * scale / (a / (gap * gap) + b)) <= k * ::log(mean) - mean - ::lgamma(k + 1.0)) {
            return static_cast<uint64_t>(k);
        }
    }
}

/** @brief Skip runs of failures with geometric waiting times [rand.dist.bern.bin].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> uint64_t __random_binomial(Generator& engine, uint64_t trials, double probability)
{
    if (probability == 1.0 || probability == 0.0) {
        return probability == 1.0 ? trials : 0;
    }
    const bool complement = probability > 0.5;
    const double p        = complement ? 1.0 - probability : probability;
    const double scale    = ::log1p(-p);
    if (trials * p < 32.0) {
        double mass    = ::exp(trials * scale);
        double target  = __random_unit(engine);
        uint64_t index = 0;
        while (target > mass && index < trials && mass > 0.0) {
            target -= mass;
            mass *= (trials - index) * p / ((index + 1) * (1.0 - p));
            ++index;
        }
        return complement ? trials - index : index;
    }
    uint64_t successes = 0;
    uint64_t remaining = trials;
    while (remaining > 0) {
        const double gap = ::log(__random_open(engine)) / scale;
        if (gap >= static_cast<double>(remaining)) {
            break;
        }
        remaining -= static_cast<uint64_t>(gap) + 1;
        ++successes;
    }
    return complement ? trials - successes : successes;
}

/** @brief Sum geometric runs for small counts [rand.dist.bern.negbin].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> uint64_t __random_negative(Generator& engine, uint64_t count, double p)
{
    if (p == 1.0) {
        return 0;
    }
    if (count > 8) {
        return __random_poisson(engine, __random_gamma(engine, count) * ((1.0 - p) / p));
    }
    const double scale = ::log1p(-p);
    uint64_t sum       = 0;
    for (uint64_t i = 0; i < count; ++i) {
        sum += static_cast<uint64_t>(::log(__random_open(engine)) / scale);
    }
    return sum;
}

/** @brief Divide two independent scaled chi-squared draws [rand.dist.norm.f].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> double __random_fisher(Generator& engine, double m, double n)
{
    const double numerator = __random_gamma(engine, m * 0.5) / m;
    return numerator * n / __random_gamma(engine, n * 0.5);
}

/** @brief Scale a normal draw by an independent chi-squared draw [rand.dist.norm.t].
 * @satisfies REQ-CPP23-STDLIB-17C-L12
 */
template <typename Generator> double __random_student(Generator& engine, double n)
{
    const double normal = __random_normal(engine);
    return normal * ::sqrt(n / (2.0 * __random_gamma(engine, n * 0.5)));
}
} // namespace std
