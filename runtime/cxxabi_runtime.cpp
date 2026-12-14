/**
 * @file cxxabi_runtime.cpp
 * @brief Sovereign C++23 ABI runtime hooks delegating allocation and abort to libc.a.
 */

extern "C" {
void* malloc(unsigned long size);
void free(void* ptr);
void abort(void);
}

/**
 * @brief Allocate dynamic storage for scalar new expressions.
 * @param size Requested allocation size in bytes.
 * @return Non-null pointer to allocated storage.
 */
void* operator new(unsigned long size)
{
    void* ptr = ::malloc(size == 0UL ? 1UL : size);
    if (ptr == nullptr) {
        ::abort();
    }
    return ptr;
}

/**
 * @brief Allocate dynamic storage for array new[] expressions.
 * @param size Requested allocation size in bytes.
 * @return Non-null pointer to allocated storage.
 */
void* operator new[](unsigned long size)
{
    void* ptr = ::malloc(size == 0UL ? 1UL : size);
    if (ptr == nullptr) {
        ::abort();
    }
    return ptr;
}

/**
 * @brief Release dynamic storage allocated by scalar operator new.
 * @param ptr Pointer returned by operator new, or nullptr.
 */
void operator delete(void* ptr) noexcept
{
    if (ptr != nullptr) {
        ::free(ptr);
    }
}

/**
 * @brief Release dynamic storage allocated by array operator new[].
 * @param ptr Pointer returned by operator new[], or nullptr.
 */
void operator delete[](void* ptr) noexcept
{
    if (ptr != nullptr) {
        ::free(ptr);
    }
}

/**
 * @brief Sized scalar deallocation hook delegating to libc free.
 * @param ptr Pointer returned by operator new, or nullptr.
 * @param size Original allocation size (unused).
 */
void operator delete(void* ptr, unsigned long size) noexcept
{
    (void)size;
    if (ptr != nullptr) {
        ::free(ptr);
    }
}

/**
 * @brief Sized array deallocation hook delegating to libc free.
 * @param ptr Pointer returned by operator new[], or nullptr.
 * @param size Original allocation size (unused).
 */
void operator delete[](void* ptr, unsigned long size) noexcept
{
    (void)size;
    if (ptr != nullptr) {
        ::free(ptr);
    }
}

/**
 * @brief Trap calls to pure virtual functions per Itanium C++ ABI.
 */
extern "C" void __cxa_pure_virtual()
{
    ::abort();
}

/**
 * @brief Acquire one-time static local initialization guard per Itanium C++ ABI §3.3.2.
 * @param guard Pointer to 64-bit guard variable.
 * @return Non-zero when caller must run initialization, zero if already initialized.
 */
extern "C" int __cxa_guard_acquire(long* guard)
{
    if (guard == nullptr) {
        return 0;
    }
    char* flag = reinterpret_cast<char*>(guard);
    if (*flag != 0) {
        return 0;
    }
    return 1;
}

/**
 * @brief Mark static local initialization guard as completed per Itanium C++ ABI §3.3.2.
 * @param guard Pointer to 64-bit guard variable.
 */
extern "C" void __cxa_guard_release(long* guard)
{
    if (guard != nullptr) {
        char* flag = reinterpret_cast<char*>(guard);
        *flag = 1;
    }
}

/**
 * @brief Reset static local initialization guard on exception abort per Itanium C++ ABI §3.3.2.
 * @param guard Pointer to 64-bit guard variable.
 */
extern "C" void __cxa_guard_abort(long* guard)
{
    if (guard != nullptr) {
        *guard = 0L;
    }
}
