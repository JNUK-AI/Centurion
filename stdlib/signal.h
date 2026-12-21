/**
 * @file signal.h
 * @brief Annex D C-compatibility signal handling header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library signal handling header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<signal.h>)
#include_next <signal.h>
#define __CENTURION_USED_NEXT_SIGNAL_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_SIGNAL_H
typedef int sig_atomic_t;
#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)
#define SIG_ERR ((void (*)(int)) - 1)
#define SIGABRT 6
#define SIGINT 2
#define SIGTERM 15
#ifdef __cplusplus
extern "C" {
#endif
void (*signal(int sig, void (*func)(int)))(int);
int raise(int sig);
#ifdef __cplusplus
}
#endif
#endif
