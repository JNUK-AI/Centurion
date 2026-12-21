/**
 * @file inttypes.h
 * @brief Annex D C-compatibility fixed-width integer format header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library format conversion of integer types.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<inttypes.h>)
#include_next <inttypes.h>
#define __CENTURION_USED_NEXT_INTTYPES_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_INTTYPES_H
#include <stdint.h>
typedef struct {
    intmax_t quot;
    intmax_t rem;
} imaxdiv_t;
#ifdef __cplusplus
extern "C" {
#endif
intmax_t imaxabs(intmax_t j);
imaxdiv_t imaxdiv(intmax_t numer, intmax_t denom);
intmax_t strtoimax(const char* nptr, char** endptr, int base);
uintmax_t strtoumax(const char* nptr, char** endptr, int base);
#ifdef __cplusplus
}
#endif
#endif
