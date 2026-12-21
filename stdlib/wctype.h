/**
 * @file wctype.h
 * @brief Annex D C-compatibility wide character classification header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library wide character classification header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<wctype.h>)
#include_next <wctype.h>
#define __CENTURION_USED_NEXT_WCTYPE_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_WCTYPE_H
typedef unsigned int wint_t;
typedef unsigned long wctype_t;
typedef const int* wctrans_t;
#endif
