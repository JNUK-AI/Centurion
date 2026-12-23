/**
 * @file string.h
 * @brief Annex D C-compatibility string header with downstream libc delegation.
 */
#pragma once

// [ISO/IEC 14882:2024 §23.5] C library null-terminated byte string header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<string.h>)
#include_next <string.h>
#define __CENTURION_USED_NEXT_STRING_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_STRING_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void* memchr(const void* s, int c, size_t n);
int memcmp(const void* s1, const void* s2, size_t n);
void* memcpy(void* dest, const void* src, size_t n);
void* memmove(void* dest, const void* src, size_t n);
void* memset(void* s, int c, size_t n);
char* strcat(char* dest, const char* src);
char* strchr(const char* s, int c);
int strcmp(const char* s1, const char* s2);
char* strcpy(char* dest, const char* src);
size_t strcspn(const char* s, const char* reject);
char* strerror(int errnum);
size_t strlen(const char* s);
char* strncat(char* dest, const char* src, size_t n);
int strncmp(const char* s1, const char* s2, size_t n);
char* strncpy(char* dest, const char* src, size_t n);
char* strpbrk(const char* s, const char* accept);
char* strrchr(const char* s, int c);
size_t strspn(const char* s, const char* accept);
char* strstr(const char* haystack, const char* needle);
char* strtok(char* str, const char* delim);
int strverscmp(const char* s1, const char* s2);

#ifdef __cplusplus
}
#endif

#endif
