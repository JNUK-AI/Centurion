/**
 * @file cxxabi_runtime.cpp
 * @brief Sovereign C++23 ABI runtime hooks delegating allocation and abort to libc.a.
 */

extern "C" {
void* malloc(unsigned long size);
void free(void* ptr);
void abort(void);
int strcmp(const char* a, const char* b);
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
 * @brief Atomically compare and swap a 64-bit integer using x86-64 lock cmpxchg.
 * @param ptr Target memory address.
 * @param expected Expected current value.
 * @param desired Replacement value when matched.
 * @return Previous value stored at @p ptr.
 */
static long atomicCompareExchange64(long* ptr, long expected, long desired)
{
    long prev = 0L;
    asm volatile("lock cmpxchg %3, (%2)"
        : "=a"(prev)
        : "a"(expected), "d"(ptr), "c"(desired)
        : "memory");
    return prev;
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
    // [Itanium C++ ABI §3.3.2] Fast-path check with full fence before reading state.
    if ((*guard & 0xFFL) != 0L) {
        asm volatile("mfence" : : : "memory");
        return 0;
    }
    for (;;) {
        long cur = *guard;
        if ((cur & 0xFFL) != 0L) {
            asm volatile("mfence" : : : "memory");
            return 0;
        }
        if (cur == 0L) {
            if (atomicCompareExchange64(guard, 0L, 0x0100L) == 0L) {
                return 1;
            }
        }
        asm volatile("pause" : : : "memory");
    }
    return 0;
}

/**
 * @brief Mark static local initialization guard as completed per Itanium C++ ABI §3.3.2.
 * @param guard Pointer to 64-bit guard variable.
 */
extern "C" void __cxa_guard_release(long* guard)
{
    if (guard != nullptr) {
        // [Itanium C++ ABI §3.3.2] Publish initialized state before releasing guard.
        asm volatile("mfence" : : : "memory");
        *guard = 1L;
    }
}

/**
 * @brief Reset static local initialization guard on exception abort per Itanium C++ ABI §3.3.2.
 * @param guard Pointer to 64-bit guard variable.
 */
extern "C" void __cxa_guard_abort(long* guard)
{
    if (guard != nullptr) {
        asm volatile("mfence" : : : "memory");
        *guard = 0L;
    }
}

namespace __cxxabiv1 {

/**
 * @brief Base RTTI descriptor for classes without bases per Itanium C++ ABI §2.9.5.
 */
class __class_type_info {
public:
    const char* __type_name;

    /**
     * @brief Destroy the class type info descriptor.
     */
    virtual ~__class_type_info() { }
};

/**
 * @brief RTTI descriptor for single public non-virtual inheritance per Itanium C++ ABI §2.9.5.
 */
class __si_class_type_info : public __class_type_info {
public:
    const __class_type_info* __base_type;

    /**
     * @brief Destroy the single-inheritance type info descriptor.
     */
    ~__si_class_type_info() override { }
};

/**
 * @brief Base subobject descriptor inside VMI type info per Itanium C++ ABI §2.9.5.
 */
struct __base_class_type_info {
    const __class_type_info* __base_type;
    long __offset_flags;

    static constexpr long __virtual_mask = 0x1L;
    static constexpr long __public_mask = 0x2L;
    static constexpr int __offset_shift = 8;
};

/**
 * @brief RTTI descriptor for virtual or multiple inheritance per Itanium C++ ABI §2.9.5.
 */
class __vmi_class_type_info : public __class_type_info {
public:
    unsigned int __flags;
    unsigned int __base_count;
    __base_class_type_info __base_info[1];

    /**
     * @brief Destroy the VMI type info descriptor.
     */
    ~__vmi_class_type_info() override { }
};

} // namespace __cxxabiv1

/**
 * @brief Compare two RTTI descriptors by pointer identity or mangled type name.
 * @param a First type info pointer.
 * @param b Second type info pointer.
 * @return True if both pointers represent the same dynamic type.
 */
static bool sameTypeInfo(const __cxxabiv1::__class_type_info* a,
    const __cxxabiv1::__class_type_info* b)
{
    if (a == b) {
        return true;
    }
    if (a == nullptr || b == nullptr) {
        return false;
    }
    return strcmp(a->__type_name, b->__type_name) == 0;
}

/**
 * @brief Search public base subobjects recursively for a target RTTI type.
 * @param curObj Current subobject address.
 * @param curType RTTI descriptor for @p curObj.
 * @param targetType Target RTTI descriptor to locate.
 * @param targetAddr Optional exact subobject address to match, or nullptr.
 * @param foundObj Output unique matched subobject address.
 * @param ambiguous Output flag set when two distinct subobjects match.
 */
static void findPublicSubobject(const char* curObj,
    const __cxxabiv1::__class_type_info* curType,
    const __cxxabiv1::__class_type_info* targetType,
    const char* targetAddr,
    const char*& foundObj,
    bool& ambiguous)
{
    if (curObj == nullptr || curType == nullptr || ambiguous) {
        return;
    }
    if (sameTypeInfo(curType, targetType)) {
        if (targetAddr == nullptr || curObj == targetAddr) {
            if (foundObj == nullptr) {
                foundObj = curObj;
            } else if (foundObj != curObj) {
                ambiguous = true;
            }
        }
        return;
    }
    const long* tiVptr = *reinterpret_cast<const long* const*>(curType);
    const auto* tiMeta = reinterpret_cast<const __cxxabiv1::__class_type_info*>(tiVptr[-1]);
    if (tiMeta == nullptr || tiMeta->__type_name == nullptr) {
        return;
    }
    if (strcmp(tiMeta->__type_name, "N10__cxxabiv120__si_class_type_infoE") == 0) {
        const auto* si = static_cast<const __cxxabiv1::__si_class_type_info*>(curType);
        findPublicSubobject(curObj, si->__base_type, targetType, targetAddr, foundObj, ambiguous);
        return;
    }
    if (strcmp(tiMeta->__type_name, "N10__cxxabiv121__vmi_class_type_infoE") == 0) {
        const auto* vmi = static_cast<const __cxxabiv1::__vmi_class_type_info*>(curType);
        for (unsigned int i = 0U; i < vmi->__base_count; ++i) {
            const auto& base = vmi->__base_info[i];
            if ((base.__offset_flags & __cxxabiv1::__base_class_type_info::__public_mask) == 0L) {
                continue;
            }
            long offset = base.__offset_flags >> __cxxabiv1::__base_class_type_info::__offset_shift;
            const char* nextObj = curObj;
            if ((base.__offset_flags & __cxxabiv1::__base_class_type_info::__virtual_mask) != 0L) {
                const char* objVptr = *reinterpret_cast<const char* const*>(curObj);
                long vbaseOffset = *reinterpret_cast<const long*>(objVptr + offset);
                nextObj = curObj + vbaseOffset;
            } else {
                nextObj = curObj + offset;
            }
            findPublicSubobject(nextObj, base.__base_type, targetType, targetAddr, foundObj, ambiguous);
            if (ambiguous) {
                return;
            }
        }
    }
}

/**
 * @brief Perform runtime dynamic_cast per Itanium C++ ABI §2.9.7.
 * @param sub Non-null pointer to source subobject.
 * @param srcType RTTI descriptor for static source type.
 * @param dstType RTTI descriptor for target type.
 * @param src2dstOffset Static offset hint from @p dstType to @p srcType, or negative.
 * @return Adjusted pointer to target subobject, or nullptr when cast fails.
 */
extern "C" void* __dynamic_cast(const void* sub,
    const void* srcType,
    const void* dstType,
    long src2dstOffset)
{
    (void)src2dstOffset;
    if (sub == nullptr || srcType == nullptr || dstType == nullptr) {
        return nullptr;
    }
    const auto* src = static_cast<const __cxxabiv1::__class_type_info*>(srcType);
    const auto* dst = static_cast<const __cxxabiv1::__class_type_info*>(dstType);
    const long* vptr = *reinterpret_cast<const long* const*>(sub);
    // [Itanium C++ ABI §2.5.2] vptr[-2] holds offset-to-top and vptr[-1] holds complete RTTI.
    long offsetToTop = vptr[-2];
    const auto* completeType = reinterpret_cast<const __cxxabiv1::__class_type_info*>(vptr[-1]);
    const char* subAddr = static_cast<const char*>(sub);
    const char* completeObj = subAddr + offsetToTop;

    const char* dstObj = nullptr;
    bool dstAmbiguous = false;
    findPublicSubobject(completeObj, completeType, dst, nullptr, dstObj, dstAmbiguous);
    if (dstObj == nullptr || dstAmbiguous) {
        return nullptr;
    }

    const char* srcInDst = nullptr;
    bool srcInDstAmbiguous = false;
    findPublicSubobject(dstObj, dst, src, subAddr, srcInDst, srcInDstAmbiguous);
    if (srcInDst != nullptr && !srcInDstAmbiguous) {
        return const_cast<char*>(dstObj);
    }

    const char* srcInComplete = nullptr;
    bool srcInCompleteAmbiguous = false;
    findPublicSubobject(completeObj, completeType, src, subAddr, srcInComplete, srcInCompleteAmbiguous);
    if (srcInComplete != nullptr && !srcInCompleteAmbiguous) {
        return const_cast<char*>(dstObj);
    }
    return nullptr;
}
