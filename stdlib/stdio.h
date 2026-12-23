/**
 * @file stdio.h
 * @brief Annex D C-compatibility stdio header with downstream libc delegation.
 */
#pragma once

// [ISO/IEC 14882:2024 §31.13] C library file and I/O header.
#if !defined(__GNUC_VA_LIST) && !defined(__DEFINED_va_list)
typedef __builtin_va_list __gnuc_va_list;
#define __GNUC_VA_LIST
#endif
#if !defined(__CENTURION_LINUX_HOST__) && defined(__has_include_next)
#if __has_include_next(<stdio.h>)
#include_next <stdio.h>
#define __CENTURION_USED_NEXT_STDIO_H 1
#endif
#endif

#ifndef __CENTURION_USED_NEXT_STDIO_H

#include <stdarg.h>
#include <stddef.h>

#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

struct _IO_FILE;
typedef struct _IO_FILE FILE;

#ifdef __cplusplus
extern "C" {
#endif

extern FILE* stdin;
extern FILE* stdout;
extern FILE* stderr;

void clearerr(FILE* stream);
int fclose(FILE* stream);
int feof(FILE* stream);
int ferror(FILE* stream);
int fflush(FILE* stream);
int fgetc(FILE* stream);
char* fgets(char* buf, int size, FILE* stream);
FILE* fopen(const char* path, const char* mode);
int fprintf(FILE* stream, const char* format, ...);
int fputc(int ch, FILE* stream);
int fputs(const char* str, FILE* stream);
size_t fread(void* ptr, size_t size, size_t nmemb, FILE* stream);
FILE* freopen(const char* path, const char* mode, FILE* stream);
int fscanf(FILE* stream, const char* format, ...);
int fseek(FILE* stream, long offset, int whence);
long ftell(FILE* stream);
size_t fwrite(const void* ptr, size_t size, size_t nmemb, FILE* stream);
int getc(FILE* stream);
int getchar();
void perror(const char* s);
int printf(const char* format, ...);
int putc(int ch, FILE* stream);
int putchar(int ch);
int puts(const char* s);
int remove(const char* path);
int rename(const char* oldpath, const char* newpath);
void rewind(FILE* stream);
int scanf(const char* format, ...);
void setbuf(FILE* stream, char* buf);
int setvbuf(FILE* stream, char* buf, int mode, size_t size);
int snprintf(char* buf, size_t size, const char* format, ...);
int sprintf(char* buf, const char* format, ...);
int sscanf(const char* str, const char* format, ...);
FILE* tmpfile(void);
char* tmpnam(char* s);
int ungetc(int ch, FILE* stream);
int vfprintf(FILE* stream, const char* format, va_list ap);
int vprintf(const char* format, va_list ap);
int vsnprintf(char* buf, size_t size, const char* format, va_list ap);
int vsprintf(char* buf, const char* format, va_list ap);

#ifdef __cplusplus
}
#endif

#endif
