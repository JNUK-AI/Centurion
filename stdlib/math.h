/**
 * @file math.h
 * @brief Annex D C-compatibility math header with downstream libc delegation.
 */
#pragma once

// [ISO/IEC 14882:2024 §28.7] C mathematical functions header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<math.h>)
#include_next <math.h>
#define __CENTURION_USED_NEXT_MATH_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_MATH_H

#define HUGE_VAL (1.0 / 0.0)
#define HUGE_VALF (1.0F / 0.0F)
#define INFINITY (1.0F / 0.0F)
#define NAN (0.0F / 0.0F)

#ifdef __cplusplus
extern "C" {
#endif

double atan(double x);
double atan2(double y, double x);
float atan2f(float y, float x);
float atanf(float x);
double ceil(double x);
float ceilf(float x);
double copysign(double x, double y);
float copysignf(float x, float y);
double cos(double x);
float cosf(float x);
double exp(double x);
float expf(float x);
double fabs(double x);
float fabsf(float x);
double floor(double x);
float floorf(float x);
double fmod(double x, double y);
float fmodf(float x, float y);
double frexp(double x, int* exp);
float frexpf(float x, int* exp);
double ldexp(double x, int exp);
float ldexpf(float x, int exp);
/** @brief Return the gamma function [c.math]. @satisfies REQ-CPP23-D-02-L09 */
double tgamma(double x);
/** @brief Return the logarithm of the absolute gamma function [c.math]. @satisfies REQ-CPP23-D-02-L09 */
double lgamma(double x);
/** @brief Preserve small increments in the logarithm [c.math]. @satisfies REQ-CPP23-D-02-L09 */
double log1p(double x);
double log(double x);
double log10(double x);
float log10f(float x);
double log2(double x);
float log2f(float x);
float logf(float x);
double pow(double x, double y);
float powf(float x, float y);
double round(double x);
float roundf(float x);
double sin(double x);
float sinf(float x);
double sqrt(double x);
float sqrtf(float x);
double tan(double x);
float tanf(float x);
double trunc(double x);
float truncf(float x);

#ifdef __cplusplus
}
#endif

#endif
