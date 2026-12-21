/**
 * @file fenv.h
 * @brief Annex D C-compatibility floating-point environment header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library floating-point environment header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<fenv.h>)
#include_next <fenv.h>
#define __CENTURION_USED_NEXT_FENV_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_FENV_H
typedef unsigned int fexcept_t;
typedef struct {
    unsigned int __control;
    unsigned int __status;
} fenv_t;
#define FE_TONEAREST 0x0000
#define FE_DOWNWARD 0x0400
#define FE_UPWARD 0x0800
#define FE_TOWARDZERO 0x0C00
#define FE_ALL_EXCEPT 0x003F
#endif
