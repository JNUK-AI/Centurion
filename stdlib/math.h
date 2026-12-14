/**
 * @file math.h
 * @brief Annex D C-compatibility forwarding header for cmath.
 */
#pragma once

#include <cmath>

// [ISO/IEC 14882:2024 §D.10] Mathematical functions compatibility header.

#if defined(__clang__) || defined(__GNUC__)
using std::atan;
using std::atan2;
using std::cbrt;
using std::ceil;
using std::cos;
using std::exp;
using std::fabs;
using std::floor;
using std::fmax;
using std::fmin;
using std::fmod;
using std::hypot;
using std::isfinite;
using std::isinf;
using std::isnan;
using std::log;
using std::log10;
using std::log2;
using std::pow;
using std::round;
using std::sin;
using std::sqrt;
using std::tan;
using std::trunc;
#else
constexpr double fabs(double x) noexcept { return std::fabs(x); }
inline double floor(double x) noexcept { return std::floor(x); }
inline double ceil(double x) noexcept { return std::ceil(x); }
inline double trunc(double x) noexcept { return std::trunc(x); }
inline double round(double x) noexcept { return std::round(x); }
inline double fmod(double x, double y) noexcept { return std::fmod(x, y); }
inline double fmin(double x, double y) noexcept { return std::fmin(x, y); }
inline double fmax(double x, double y) noexcept { return std::fmax(x, y); }
inline double sqrt(double x) noexcept { return std::sqrt(x); }
inline double cbrt(double x) noexcept { return std::cbrt(x); }
inline double exp(double x) noexcept { return std::exp(x); }
inline double log(double x) noexcept { return std::log(x); }
inline double log2(double x) noexcept { return std::log2(x); }
inline double log10(double x) noexcept { return std::log10(x); }
inline double pow(double b, double e) noexcept { return std::pow(b, e); }
inline double sin(double x) noexcept { return std::sin(x); }
inline double cos(double x) noexcept { return std::cos(x); }
inline double tan(double x) noexcept { return std::tan(x); }
inline double atan(double x) noexcept { return std::atan(x); }
inline double atan2(double y, double x) noexcept { return std::atan2(y, x); }
inline double hypot(double x, double y) noexcept { return std::hypot(x, y); }
inline bool isnan(double x) noexcept { return std::isnan(x); }
inline bool isinf(double x) noexcept { return std::isinf(x); }
inline bool isfinite(double x) noexcept { return std::isfinite(x); }
#endif
