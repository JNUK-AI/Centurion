/**
 * @file stdio.h
 * @brief Annex D C-compatibility forwarding header for cstdio.
 */
#pragma once

#include <cstdio>

// [ISO/IEC 14882:2024 §D.10] Standard input/output compatibility header.

#if defined(__clang__) || defined(__GNUC__)
using std::putchar;
using std::puts;
#else
inline int putchar(int ch)
{
    return std::putchar(ch);
}
inline int puts(const char* str)
{
    return std::puts(str);
}
#endif
