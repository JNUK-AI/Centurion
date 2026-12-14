/**
 * @file string.h
 * @brief Annex D C-compatibility forwarding header for cstring.
 */
#pragma once

#include <cstring>

// [ISO/IEC 14882:2024 §D.10] Null-terminated string compatibility header.

#if defined(__clang__) || defined(__GNUC__)
using std::memcmp;
using std::memcpy;
using std::memmove;
using std::memset;
using std::strchr;
using std::strcmp;
using std::strcpy;
using std::strlen;
using std::strncmp;
using std::strncpy;
#else
inline void* memcpy(void* dst, const void* src, std::size_t count) noexcept
{
    return std::memcpy(dst, src, count);
}
inline void* memmove(void* dst, const void* src, std::size_t count) noexcept
{
    return std::memmove(dst, src, count);
}
inline void* memset(void* dst, int ch, std::size_t count) noexcept
{
    return std::memset(dst, ch, count);
}
inline int memcmp(const void* lhs, const void* rhs, std::size_t count) noexcept
{
    return std::memcmp(lhs, rhs, count);
}
inline std::size_t strlen(const char* str) noexcept
{
    return std::strlen(str);
}
inline int strcmp(const char* lhs, const char* rhs) noexcept
{
    return std::strcmp(lhs, rhs);
}
inline int strncmp(const char* lhs, const char* rhs, std::size_t count) noexcept
{
    return std::strncmp(lhs, rhs, count);
}
inline char* strcpy(char* dst, const char* src) noexcept
{
    return std::strcpy(dst, src);
}
inline char* strncpy(char* dst, const char* src, std::size_t count) noexcept
{
    return std::strncpy(dst, src, count);
}
inline const char* strchr(const char* str, int ch) noexcept
{
    return std::strchr(str, ch);
}
inline char* strchr(char* str, int ch) noexcept
{
    return std::strchr(str, ch);
}
#endif
