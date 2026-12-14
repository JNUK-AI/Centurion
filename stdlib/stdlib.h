/**
 * @file stdlib.h
 * @brief Annex D C-compatibility forwarding header for cstdlib.
 */
#pragma once

#include <cstdlib>

// [ISO/IEC 14882:2024 §D.10] C standard library compatibility header.

#if defined(__clang__) || defined(__GNUC__)
using std::abort;
using std::abs;
using std::calloc;
using std::exit;
using std::free;
using std::labs;
using std::llabs;
using std::malloc;
using std::realloc;
#else
inline void abort()
{
    std::abort();
}
inline void exit(int status)
{
    std::exit(status);
}
constexpr int abs(int value) noexcept
{
    return std::abs(value);
}
constexpr long labs(long value) noexcept
{
    return std::labs(value);
}
constexpr long long llabs(long long value) noexcept
{
    return std::llabs(value);
}
inline void* malloc(std::size_t bytes)
{
    return std::malloc(bytes);
}
inline void* calloc(std::size_t count, std::size_t elem_size)
{
    return std::calloc(count, elem_size);
}
inline void* realloc(void* ptr, std::size_t new_bytes)
{
    return std::realloc(ptr, new_bytes);
}
inline void free(void* ptr)
{
    std::free(ptr);
}
#endif
