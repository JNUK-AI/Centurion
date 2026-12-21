/**
 * @file ctype.h
 * @brief Annex D C-compatibility ctype header with downstream libc delegation.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library character classification header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<ctype.h>)
#include_next <ctype.h>
#define __CENTURION_USED_NEXT_CTYPE_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_CTYPE_H
#ifdef __cplusplus
extern "C" {
#endif
int isalnum(int ch);
int isalpha(int ch);
int isblank(int ch);
int iscntrl(int ch);
int isdigit(int ch);
int isgraph(int ch);
int islower(int ch);
int isprint(int ch);
int ispunct(int ch);
int isspace(int ch);
int isupper(int ch);
int isxdigit(int ch);
int tolower(int ch);
int toupper(int ch);
#ifdef __cplusplus
}
#endif
#endif
