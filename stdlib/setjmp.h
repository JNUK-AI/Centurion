/**
 * @file setjmp.h
 * @brief Annex D C-compatibility non-local jump header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library non-local jumps header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<setjmp.h>)
#include_next <setjmp.h>
#define __CENTURION_USED_NEXT_SETJMP_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_SETJMP_H
typedef long jmp_buf[32];
#ifdef __cplusplus
extern "C" {
#endif
int setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val);
#ifdef __cplusplus
}
#endif
#endif
