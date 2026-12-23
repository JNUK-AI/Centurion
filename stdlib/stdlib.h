/**
 * @file stdlib.h
 * @brief Annex D C-compatibility stdlib header with downstream libc delegation.
 */
#pragma once

// [ISO/IEC 14882:2024 §21.5] C library general utilities header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<stdlib.h>)
#include_next <stdlib.h>
#define __CENTURION_USED_NEXT_STDLIB_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_STDLIB_H

#include <stddef.h>

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 2147483647

typedef struct {
    int quot;
    int rem;
} div_t;

typedef struct {
    long quot;
    long rem;
} ldiv_t;

typedef struct {
    long long quot;
    long long rem;
} lldiv_t;

typedef void (*__centurion_atexit_fn)();
typedef int (*__centurion_cmp_fn)(const void*, const void*);

#ifdef __cplusplus
extern "C" {
#endif

void _Exit(int status);
void abort();
int abs(int n);
void* aligned_alloc(size_t alignment, size_t size);
int atexit(__centurion_atexit_fn func);
double atof(const char* s);
int atoi(const char* s);
long atol(const char* s);
long long atoll(const char* s);
void* bsearch(const void* key, const void* base, size_t nmemb, size_t size, __centurion_cmp_fn cmp);
void* calloc(size_t nmemb, size_t size);
div_t div(int numer, int denom);
void exit(int status);
void free(void* ptr);
char* getenv(const char* name);
long labs(long n);
ldiv_t ldiv(long numer, long denom);
long long llabs(long long n);
lldiv_t lldiv(long long numer, long long denom);
void* malloc(size_t size);
int mkstemp(char* tmpl);
void qsort(void* base, size_t nmemb, size_t size, __centurion_cmp_fn cmp);
int rand();
void* realloc(void* ptr, size_t size);
void srand(unsigned int seed);
int system(const char* command);
double strtod(const char* s, char** endptr);
float strtof(const char* s, char** endptr);
long strtol(const char* s, char** endptr, int base);
long long strtoll(const char* s, char** endptr, int base);
unsigned long strtoul(const char* s, char** endptr, int base);
unsigned long long strtoull(const char* s, char** endptr, int base);

#ifdef __cplusplus
}
#endif

#endif
