/**
 * @file float.h
 * @brief Annex D C-compatibility floating-point limits header with downstream libc delegation.
 */
#pragma once

// [ISO/IEC 14882:2024 §D.10] Floating-point characteristics compatibility header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<float.h>)
#include_next <float.h>
#define __CENTURION_USED_NEXT_FLOAT_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_FLOAT_H
#include <cfloat>
#endif
