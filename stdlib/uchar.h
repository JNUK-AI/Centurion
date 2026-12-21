/**
 * @file uchar.h
 * @brief Annex D C-compatibility Unicode character header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library Unicode utilities header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<uchar.h>)
#include_next <uchar.h>
#define __CENTURION_USED_NEXT_UCHAR_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_UCHAR_H
#include <stddef.h>
typedef unsigned short char16_t;
typedef unsigned int char32_t;
#endif
