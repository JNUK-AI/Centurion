/**
 * @file wchar.h
 * @brief Annex D C-compatibility wide character header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library wide character utilities header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<wchar.h>)
#include_next <wchar.h>
#define __CENTURION_USED_NEXT_WCHAR_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_WCHAR_H
#include <stddef.h>
typedef unsigned int wint_t;
typedef struct {
    int __count;
} mbstate_t;
#endif
