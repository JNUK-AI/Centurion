/**
 * @file assert.h
 * @brief Annex D C-compatibility assertion header with downstream libc delegation.
 */

// [ISO/IEC 14882:2024 §19.3.2] No include guard: assert.h may be re-included with changing NDEBUG.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<assert.h>)
#include_next <assert.h>
#define __CENTURION_USED_NEXT_ASSERT_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_ASSERT_H
#undef assert

#ifdef NDEBUG
#define assert(expr) ((void)0)
#else
#ifdef __cplusplus
extern "C" {
void abort();
}
#define assert(expr) ((expr) ? ((void)0) : ::abort())
#else
void abort();
#define assert(expr) ((expr) ? ((void)0) : abort())
#endif
#endif
#endif
#undef __CENTURION_USED_NEXT_ASSERT_H
