/**
 * @file time.h
 * @brief Annex D C-compatibility time header with downstream libc delegation.
 */
#pragma once

// [ISO/IEC 14882:2024 §29.13] C library date and time header.
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<time.h>)
#include_next <time.h>
#define __CENTURION_USED_NEXT_TIME_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_TIME_H

#include <stddef.h>

#define CLOCKS_PER_SEC 1000000L
#define TIME_UTC 1

#ifndef __clock_t_defined
#define __clock_t_defined 1
typedef long clock_t;
#endif
#ifndef __time_t_defined
#define __time_t_defined 1
typedef long time_t;
#endif

#ifndef _STRUCT_TIMESPEC
#define _STRUCT_TIMESPEC 1
struct timespec {
    time_t tv_sec;
    long tv_nsec;
};
#endif

#ifndef __struct_tm_defined
#define __struct_tm_defined 1
struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};
#endif

#ifdef __cplusplus
extern "C" {
#endif

clock_t clock(void);
double difftime(time_t time1, time_t time0);
time_t mktime(struct tm* timeptr);
time_t time(time_t* timer);
char* asctime(const struct tm* timeptr);
char* ctime(const time_t* timer);
struct tm* gmtime(const time_t* timer);
struct tm* localtime(const time_t* timer);
size_t strftime(char* s, size_t maxsize, const char* format, const struct tm* timeptr);
int timespec_get(struct timespec* ts, int base);
int nanosleep(const struct timespec* req, struct timespec* rem);

#ifdef __cplusplus
}
#endif

#endif
