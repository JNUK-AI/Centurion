/**
 * @file stdarg.h
 * @brief Freestanding compiler-builtin variadic argument list definitions.
 */
#pragma once

// [ISO/IEC 14882:2024 §17.13] Variable argument list compiler builtins.

#if defined(__clang__) || defined(__GNUC__)

typedef __builtin_va_list va_list;
#define va_start(ap, param) __builtin_va_start(ap, param)
#define va_end(ap) __builtin_va_end(ap)
#define va_arg(ap, type) __builtin_va_arg(ap, type)
#define va_copy(dest, src) __builtin_va_copy(dest, src)

#else

// [SysV AMD64 ABI §3.5.7] Compiler register-save-area va_list descriptor.
struct __posixcc_va_list_tag {
    unsigned int gp_offset;
    unsigned int fp_offset;
    void* overflow_arg_area;
    void* reg_save_area;
};

typedef struct __posixcc_va_list_tag* va_list;

#define va_start(ap, param) ((void)(ap), (void)(param))
#define va_end(ap) ((void)(ap))
#define va_copy(dest, src) ((dest) = (src))

#endif
