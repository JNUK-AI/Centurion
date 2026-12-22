/**
 * @file stdarg.h
 * @brief Freestanding compiler-builtin variadic argument list definitions.
 */
#pragma once

// [ISO/IEC 14882:2024 §17.13] Variable argument list compiler builtins.

#if (defined(__clang__) || defined(__GNUC__)) && !defined(__CENTURION__)

typedef __builtin_va_list va_list;
#define va_start(ap, param) __builtin_va_start(ap, param)
#define va_end(ap) __builtin_va_end(ap)
#define va_arg(ap, type) __builtin_va_arg(ap, type)
#define va_copy(dest, src) __builtin_va_copy(dest, src)

#else

// [SysV AMD64 ABI §3.5.7] 24-byte register-save-area va_list descriptor.
struct __va_list_tag {
    unsigned int gp_offset;
    unsigned int fp_offset;
    void* overflow_arg_area;
    void* reg_save_area;
};

typedef struct __va_list_tag __builtin_va_list[1];
typedef __builtin_va_list va_list;

#define va_start(ap, param) __builtin_va_start(ap, param)
#define va_end(ap) __builtin_va_end(ap)
#define va_arg(ap, type) __builtin_va_arg(ap, type)
#define va_copy(dest, src) __builtin_va_copy(dest, src)

#endif
