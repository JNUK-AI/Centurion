/**
 * @file cxxabi_runtime.cpp
 * @brief Sovereign C++23 ABI runtime hooks delegating allocation and abort to libc.a.
 */

extern "C" {
void* malloc(unsigned long size);
void free(void* ptr);
void abort(void);
int strcmp(const char* a, const char* b);
void* memcpy(void* dst, const void* src, unsigned long n);
void* memset(void* dst, int c, unsigned long n);
int __cxa_thread_atexit_impl(void (*dtor)(void*), void* obj, void* dso) __attribute__((weak));
int __cxa_atexit(void (*dtor)(void*), void* obj, void* dso) __attribute__((weak));
}

/**
 * @brief Register a thread-local destructor for reverse-order thread exit cleanup.
 * @param dtor Destructor function pointer.
 * @param obj Object instance pointer passed to @p dtor.
 * @param dso Shared object handle or null.
 * @return Zero on success, or non-zero on registration failure.
 * @satisfies REQ-ITAN-3.1-01
 * @satisfies REQ-CPP23-6.6-01
 */
extern "C" int __cxa_thread_atexit(void (*dtor)(void*), void* obj, void* dso)
{
    if (dtor == nullptr) {
        return 0;
    }
    if (reinterpret_cast<unsigned long>(&__cxa_thread_atexit_impl) != 0UL) {
        return __cxa_thread_atexit_impl(dtor, obj, dso);
    }
    if (reinterpret_cast<unsigned long>(&__cxa_atexit) != 0UL) {
        return __cxa_atexit(dtor, obj, dso);
    }
    return 0;
}

/**
 * @brief Allocate dynamic storage for scalar new expressions.
 * @param size Requested allocation size in bytes.
 * @return Non-null pointer to allocated storage.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void* operator new(unsigned long size)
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
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void* operator new[](unsigned long size)
{
    return ::operator new(size);
}

/**
 * @brief Release dynamic storage allocated by scalar operator new.
 * @param ptr Pointer returned by operator new, or nullptr.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete(void* ptr) noexcept
{
    if (ptr != nullptr) {
        ::free(ptr);
    }
}

/**
 * @brief Release dynamic storage allocated by array operator new[].
 * @param ptr Pointer returned by operator new[], or nullptr.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete[](void* ptr) noexcept
{
    ::operator delete(ptr);
}

/**
 * @brief Sized scalar deallocation hook that selects the unsized replacement.
 * @param ptr Pointer returned by operator new, or nullptr.
 * @param size Original allocation size (unused).
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete(void* ptr, unsigned long size) noexcept
{
    (void)size;
    ::operator delete(ptr);
}

/**
 * @brief Sized array deallocation hook that selects the unsized replacement.
 * @param ptr Pointer returned by operator new[], or nullptr.
 * @param size Original allocation size (unused).
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete[](void* ptr, unsigned long size) noexcept
{
    (void)size;
    ::operator delete[](ptr);
}

namespace std {

/**
 * @brief Strongly-typed alignment value tag for over-aligned allocation hooks.
 * @satisfies REQ-ITAN-3.1-01
 * @satisfies REQ-CPP23-7.2-01
 */
enum class align_val_t : unsigned long { };

} // namespace std

/**
 * @brief Allocate dynamic storage with alignment greater than 16 bytes.
 * @param size Requested allocation size in bytes.
 * @param al Requested power-of-two byte alignment.
 * @return Non-null aligned pointer to allocated storage.
 */
static void* allocateAligned(unsigned long size, std::align_val_t al)
{
    unsigned long align = static_cast<unsigned long>(al);
    if (align < 16UL) {
        align = 16UL;
    }
    const unsigned long req = size == 0UL ? 1UL : size;
    const unsigned long total = req + align + sizeof(void*);
    void* raw = ::malloc(total);
    if (raw == nullptr) {
        ::abort();
    }
    const unsigned long baseAddr = reinterpret_cast<unsigned long>(raw) + sizeof(void*);
    const unsigned long mask = align - 1UL;
    const unsigned long alignedAddr = (baseAddr + mask) & ~mask;
    void** slot = reinterpret_cast<void**>(alignedAddr - sizeof(void*));
    *slot = raw;
    return reinterpret_cast<void*>(alignedAddr);
}

/**
 * @brief Release dynamic storage returned by allocateAligned.
 * @param ptr Aligned pointer returned by allocateAligned, or nullptr.
 */
static void freeAligned(void* ptr) noexcept
{
    if (ptr == nullptr) {
        return;
    }
    void** slot = reinterpret_cast<void**>(reinterpret_cast<unsigned long>(ptr) - sizeof(void*));
    ::free(*slot);
}

/**
 * @brief Allocate over-aligned dynamic storage for scalar new expressions.
 * @param size Requested allocation size in bytes.
 * @param al Requested byte alignment.
 * @return Non-null aligned pointer.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void* operator new(unsigned long size, std::align_val_t al)
{
    return allocateAligned(size, al);
}

/**
 * @brief Allocate over-aligned dynamic storage for array new[] expressions.
 * @param size Requested allocation size in bytes.
 * @param al Requested byte alignment.
 * @return Non-null aligned pointer.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void* operator new[](unsigned long size, std::align_val_t al)
{
    return ::operator new(size, al);
}

/**
 * @brief Release over-aligned dynamic storage for scalar delete expressions.
 * @param ptr Aligned pointer, or nullptr.
 * @param al Original byte alignment (unused).
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete(void* ptr, std::align_val_t al) noexcept
{
    (void)al;
    freeAligned(ptr);
}

/**
 * @brief Release over-aligned dynamic storage for array delete[] expressions.
 * @param ptr Aligned pointer, or nullptr.
 * @param al Original byte alignment.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete[](void* ptr, std::align_val_t al) noexcept
{
    ::operator delete(ptr, al);
}

/**
 * @brief Sized release hook for over-aligned scalar delete expressions.
 * @param ptr Aligned pointer, or nullptr.
 * @param size Original allocation size (unused).
 * @param al Original byte alignment.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete(void* ptr, unsigned long size, std::align_val_t al) noexcept
{
    (void)size;
    ::operator delete(ptr, al);
}

/**
 * @brief Sized release hook for over-aligned array delete[] expressions.
 * @param ptr Aligned pointer, or nullptr.
 * @param size Original allocation size (unused).
 * @param al Original byte alignment.
 * @satisfies REQ-CPP23-7.2-01-L10
 */
__attribute__((weak)) void operator delete[](void* ptr, unsigned long size, std::align_val_t al) noexcept
{
    (void)size;
    ::operator delete[](ptr, al);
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

/**
 * @brief RTTI descriptor for pointer types per Itanium C++ ABI §2.9.5.
 */
class __pointer_type_info : public __class_type_info {
public:
    unsigned int __flags;
    const __class_type_info* __pointee;

    /**
     * @brief Destroy the pointer type info descriptor.
     */
    ~__pointer_type_info() override { }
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

// ============================================================================
// Sovereign Itanium Level I & Level II Exception Unwinding Runtime
// ============================================================================

namespace {

constexpr int kUrcNoReason = 0;
constexpr int kUrcFatalPhase2Error = 2;
constexpr int kUrcFatalPhase1Error = 3;
constexpr int kUrcEndOfStack = 5;
constexpr int kUrcHandlerFound = 6;
constexpr int kUrcInstallContext = 7;
constexpr int kUrcContinueUnwind = 8;

constexpr int kUaSearchPhase = 1;
constexpr int kUaCleanupPhase = 2;
constexpr int kUaHandlerFrame = 4;

constexpr unsigned long kCxxExceptionClass = 0x474E5543432B2B00UL; // "GNUCC++\0"

} // namespace

struct _Unwind_Exception {
    unsigned long exception_class;
    void* exception_cleanup;
    unsigned long private_1;
    unsigned long private_2;
};

struct _Unwind_Context {
    unsigned long rbp;
    unsigned long rsp;
    unsigned long rip;
    unsigned long pcBegin;
    unsigned long lsda;
    unsigned long gr[2];
    unsigned long targetLandingPad;
    int hasInstall;
};

struct __cxa_exception {
    const void* exceptionType;
    void* exceptionDestructor;
    void* unexpectedHandler;
    void* terminateHandler;
    __cxa_exception* nextException;
    int handlerCount;
    int handlerSwitchValue;
    const unsigned char* actionRecord;
    const unsigned char* languageSpecificData;
    void* catchTemp;
    void* adjustedPtr;
    unsigned long referenceCount;
    unsigned long _pad;
    _Unwind_Exception unwindHeader;
};

struct __cxa_eh_globals {
    __cxa_exception* caughtExceptions;
    unsigned int uncaughtExceptions;
};

static const unsigned char* gEhFrames[256];
static unsigned int gEhFrameCount = 0U;
static __cxa_eh_globals gEhGlobals;
static void* gTerminateHandler = nullptr;

/**
 * @brief Register a compiled translation unit's .eh_frame section.
 * @param ehFrame Base address of the .eh_frame section.
 */
extern "C" void __centurion_register_eh_frame(const void* ehFrame)
{
    if (ehFrame != nullptr && gEhFrameCount < 256U) {
        for (unsigned int i = 0U; i < gEhFrameCount; ++i) {
            if (gEhFrames[i] == static_cast<const unsigned char*>(ehFrame)) {
                return;
            }
        }
        unsigned int idx = gEhFrameCount;
        gEhFrames[idx] = static_cast<const unsigned char*>(ehFrame);
        gEhFrameCount = idx + 1U;
    }
}

/**
 * @brief Decode an unsigned LEB128 integer and advance @p p.
 * @param p Cursor into DWARF byte stream.
 * @return Decoded unsigned value.
 */
static unsigned long readUleb128(const unsigned char** pp)
{
    const unsigned char* p = *pp;
    unsigned long result = 0UL;
    unsigned int shift = 0U;
    for (;;) {
        unsigned char byte = *p;
        p += 1;
        result |= static_cast<unsigned long>(byte & 0x7FU) << shift;
        if ((byte & 0x80U) == 0U) {
            break;
        }
        shift += 7U;
    }
    *pp = p;
    return result;
}

/**
 * @brief Decode a signed LEB128 integer and advance @p p.
 * @param pp Pointer to cursor into DWARF byte stream.
 * @return Decoded signed value.
 */
static long readSleb128(const unsigned char** pp)
{
    const unsigned char* p = *pp;
    unsigned long result = 0UL;
    unsigned int shift = 0U;
    unsigned char byte = 0U;
    for (;;) {
        byte = *p;
        p += 1;
        result |= static_cast<unsigned long>(byte & 0x7FU) << shift;
        shift += 7U;
        if ((byte & 0x80U) == 0U) {
            break;
        }
    }
    if ((shift < 64U) && ((byte & 0x40U) != 0U)) {
        result |= (~0UL) << shift;
    }
    *pp = p;
    return static_cast<long>(result);
}

/**
 * @brief Read an unaligned 32-bit unsigned integer.
 * @param p Source address.
 * @return Decoded 32-bit value.
 */
static unsigned int readU32(const unsigned char* p)
{
    unsigned int val = 0U;
    ::memcpy(&val, p, 4UL);
    return val;
}

/**
 * @brief Read an unaligned 32-bit signed integer.
 * @param p Source address.
 * @return Decoded signed 32-bit value.
 */
static long readS32(const unsigned char* p)
{
    unsigned int u = readU32(p);
    if ((u & 0x80000000U) != 0U) {
        return static_cast<long>(static_cast<unsigned long>(u) | 0xFFFFFFFF00000000UL);
    }
    return static_cast<long>(u);
}

/**
 * @brief Decode a DWARF encoded pointer and advance @p p.
 * @param p Cursor into DWARF/LSDA byte stream.
 * @param enc DWARF pointer encoding byte.
 * @return Decoded address or offset, or 0 when omitted/null.
 */
static unsigned long readEncodedPtr(const unsigned char** pp, unsigned char enc)
{
    if (enc == 0xFFU) {
        return 0UL;
    }
    const unsigned char* p = *pp;
    const unsigned char* fieldAddr = p;
    unsigned long val = 0UL;
    bool isNull = false;

    const unsigned char fmt = static_cast<unsigned char>(enc & 0x0FU);
    if (fmt == 0x00U || fmt == 0x04U || fmt == 0x0CU) {
        ::memcpy(&val, p, 8UL);
        p += 8;
        isNull = (val == 0UL);
    } else if (fmt == 0x01U) {
        val = readUleb128(&p);
        isNull = (val == 0UL);
    } else if (fmt == 0x09U) {
        long sv = readSleb128(&p);
        val = static_cast<unsigned long>(sv);
        isNull = (sv == 0L);
    } else if (fmt == 0x02U) {
        unsigned short v = 0U;
        ::memcpy(&v, p, 2UL);
        p += 2;
        val = v;
        isNull = (v == 0U);
    } else if (fmt == 0x0AU) {
        short v = 0;
        ::memcpy(&v, p, 2UL);
        p += 2;
        val = static_cast<unsigned long>(static_cast<long>(v));
        isNull = (v == 0);
    } else if (fmt == 0x03U) {
        unsigned int v = readU32(p);
        p += 4;
        val = v;
        isNull = (v == 0U);
    } else if (fmt == 0x0BU) {
        long v = readS32(p);
        p += 4;
        val = static_cast<unsigned long>(v);
        isNull = (v == 0L);
    }

    *pp = p;
    if (isNull) {
        return 0UL;
    }

    const unsigned char app = static_cast<unsigned char>(enc & 0x70U);
    if (app == 0x10U) {
        val += reinterpret_cast<unsigned long>(fieldAddr);
    }
    if ((enc & 0x80U) != 0U) {
        if (val == 0UL) {
            return 0UL;
        }
        val = *reinterpret_cast<const unsigned long*>(val);
    }
    return val;
}

struct EhFdeInfo {
    unsigned long pcBegin;
    unsigned long pcRange;
    unsigned long personality;
    unsigned long lsda;
};

/**
 * @brief Locate the DWARF .eh_frame FDE covering instruction address @p ip.
 * @param ip Instruction address inside the target frame.
 * @param out Output FDE descriptor.
 * @return True if a matching FDE was found.
 */
static bool findFdeForIp(unsigned long ip, EhFdeInfo& out)
{
    for (unsigned int fi = 0U; fi < gEhFrameCount; ++fi) {
        const unsigned char* cur = gEhFrames[fi];
        for (unsigned int iter = 0U; iter < 16384U && cur != nullptr; ++iter) {
            unsigned int len = readU32(cur);
            if (len == 0U || len == 0xFFFFFFFFU) {
                break;
            }
            const unsigned char* nextEntry = cur + 4UL + static_cast<unsigned long>(len);
            unsigned int cieId = readU32(cur + 4);
            if (cieId != 0U) {
                unsigned long curAddr = reinterpret_cast<unsigned long>(cur);
                unsigned long cieAddr = curAddr + 4UL - static_cast<unsigned long>(cieId);
                const unsigned char* cie = reinterpret_cast<const unsigned char*>(cieAddr);
                const unsigned char* cp = cie + 8;
                unsigned char version = *cp;
                cp += 1;
                const char* aug = reinterpret_cast<const char*>(cp);
                while (*cp != 0U) {
                    ++cp;
                }
                ++cp;
                (void)readUleb128(&cp); // codeAlign
                (void)readSleb128(&cp); // dataAlign
                if (version >= 3U) {
                    (void)readUleb128(&cp);
                } else {
                    ++cp;
                }

                unsigned long personality = 0UL;
                unsigned char lEnc = 0xFFU;
                unsigned char rEnc = 0x00U;
                bool hasZ = false;
                if (aug[0] == 'z') {
                    hasZ = true;
                    unsigned long augLen = readUleb128(&cp);
                    const unsigned char* ap = cp;
                    const unsigned char* apEnd = cp + augLen;
                    for (unsigned int ai = 1U; aug[ai] != '\0' && ap < apEnd; ++ai) {
                        if (aug[ai] == 'P') {
                            unsigned char pEnc = *ap;
                            ap += 1;
                            personality = readEncodedPtr(&ap, pEnc);
                        } else if (aug[ai] == 'L') {
                            lEnc = *ap;
                            ap += 1;
                        } else if (aug[ai] == 'R') {
                            rEnc = *ap;
                            ap += 1;
                        }
                    }
                }

                const unsigned char* fp = cur + 8;
                unsigned long pcBegin = readEncodedPtr(&fp, rEnc);
                unsigned long pcRange = readEncodedPtr(&fp, static_cast<unsigned char>(rEnc & 0x0FU));
                if (ip >= pcBegin && ip < pcBegin + pcRange) {
                    unsigned long lsda = 0UL;
                    if (hasZ) {
                        unsigned long fdeAugLen = readUleb128(&fp);
                        if (lEnc != 0xFFU && fdeAugLen > 0UL) {
                            lsda = readEncodedPtr(&fp, lEnc);
                        }
                    }
                    out.pcBegin = pcBegin;
                    out.pcRange = pcRange;
                    out.personality = personality;
                    out.lsda = lsda;
                    return true;
                }
            }
            cur = nextEntry;
        }
    }
    return false;
}

extern "C" unsigned long _Unwind_GetIP(_Unwind_Context* ctx)
{
    return ctx != nullptr ? ctx->rip : 0UL;
}

extern "C" void _Unwind_SetIP(_Unwind_Context* ctx, unsigned long newIp)
{
    if (ctx != nullptr) {
        ctx->targetLandingPad = newIp;
        ctx->hasInstall = 1;
    }
}

extern "C" unsigned long _Unwind_GetGR(_Unwind_Context* ctx, int index)
{
    if (ctx != nullptr && index >= 0 && index < 2) {
        return ctx->gr[index];
    }
    return 0UL;
}

extern "C" void _Unwind_SetGR(_Unwind_Context* ctx, int index, unsigned long val)
{
    if (ctx != nullptr && index >= 0 && index < 2) {
        ctx->gr[index] = val;
    }
}

extern "C" unsigned long _Unwind_GetLanguageSpecificData(_Unwind_Context* ctx)
{
    return ctx != nullptr ? ctx->lsda : 0UL;
}

extern "C" unsigned long _Unwind_GetRegionStart(_Unwind_Context* ctx)
{
    return ctx != nullptr ? ctx->pcBegin : 0UL;
}

static void callTerminate(void* fn)
{
    asm volatile("call_r10" : : "r10"(fn) : "memory");
}

static void callDestructor(void* fn, void* obj)
{
    asm volatile("call_r10" : : "r10"(fn), "D"(obj) : "memory");
}

static void callUnwindCleanup(void* fn, int reason, _Unwind_Exception* ex)
{
    asm volatile("call_r10" : : "r10"(fn), "D"(reason), "S"(ex) : "memory");
}

static int callPersonality(
    unsigned long fn,
    int ver,
    int actions,
    unsigned long exClass,
    _Unwind_Exception* ex,
    _Unwind_Context* ctx)
{
    long res = 0L;
    asm volatile("call_r10"
        : "=a"(res)
        : "r10"(fn), "D"(ver), "S"(actions), "d"(exClass), "c"(ex), "r8"(ctx)
        : "memory");
    return static_cast<int>(res);
}

extern "C" void __cxa_free_exception(void* thrownObj)
{
    if (thrownObj != nullptr) {
        __cxa_exception* header = static_cast<__cxa_exception*>(thrownObj) - 1;
        ::free(header);
    }
}

static void cxxExceptionCleanup(int reason, _Unwind_Exception* unwindEx)
{
    (void)reason;
    if (unwindEx != nullptr) {
        __cxa_exception* header = reinterpret_cast<__cxa_exception*>(unwindEx + 1) - 1;
        void* thrownObj = static_cast<void*>(header + 1);
        if (header->exceptionDestructor != nullptr) {
            callDestructor(header->exceptionDestructor, thrownObj);
        }
        __cxa_free_exception(thrownObj);
    }
}

extern "C" void _Unwind_DeleteException(_Unwind_Exception* ex)
{
    if (ex != nullptr) {
        if (ex->exception_cleanup != nullptr) {
            callUnwindCleanup(ex->exception_cleanup, kUrcNoReason, ex);
        } else if (ex->exception_class == kCxxExceptionClass) {
            cxxExceptionCleanup(kUrcNoReason, ex);
        }
    }
}

/**
 * @brief Run Phase 2 cleanup/handler walk from @p startRbp and jump to landing pad.
 * @param ex Unwind exception header.
 * @param startRbp Frame pointer of the unwind entry frame.
 * @param handlerRbp Recorded handler frame pointer from Phase 1.
 * @return Fatal phase-2 error code if no landing pad installs context.
 */
static int unwindPhase2(_Unwind_Exception* ex, unsigned long startRbp, unsigned long handlerRbp)
{
    unsigned long prevRbp = startRbp;
    unsigned long curRbp = *reinterpret_cast<const unsigned long*>(startRbp);
    unsigned long curRip = *reinterpret_cast<const unsigned long*>(startRbp + 8UL);

    for (unsigned int frameIdx = 0U; frameIdx < 1024U && curRbp != 0UL && curRip != 0UL; ++frameIdx) {
        EhFdeInfo fde { 0UL, 0UL, 0UL, 0UL };
        if (findFdeForIp(curRip - 1UL, fde) && fde.personality != 0UL) {
            _Unwind_Context ctx;
            ctx.rbp = curRbp;
            ctx.rsp = prevRbp;
            ctx.rip = curRip;
            ctx.pcBegin = fde.pcBegin;
            ctx.lsda = fde.lsda;
            ctx.gr[0] = 0UL;
            ctx.gr[1] = 0UL;
            ctx.targetLandingPad = 0UL;
            ctx.hasInstall = 0;

            int actions = kUaCleanupPhase;
            if (curRbp == handlerRbp) {
                actions |= kUaHandlerFrame;
            }
            int urc = callPersonality(fde.personality, 1, actions, ex->exception_class, ex, &ctx);
            if (urc == kUrcInstallContext && ctx.hasInstall != 0) {
                asm volatile("unwind_jump"
                    :
                    : "D"(ctx.rbp), "S"(ctx.rsp), "d"(ctx.gr[1]), "c"(ctx.gr[0]), "r8"(ctx.targetLandingPad)
                    : "memory");
                return kUrcFatalPhase2Error;
            }
            if (urc != kUrcContinueUnwind) {
                return kUrcFatalPhase2Error;
            }
        }
        prevRbp = curRbp;
        curRip = *reinterpret_cast<const unsigned long*>(curRbp + 8UL);
        unsigned long nextRbp = *reinterpret_cast<const unsigned long*>(curRbp);
        if (nextRbp <= curRbp) {
            break;
        }
        curRbp = nextRbp;
    }
    return kUrcFatalPhase2Error;
}

/**
 * @brief Raise an exception through two-phase DWARF stack unwinding per Itanium ABI.
 * @param ex Unwind exception header.
 * @return End-of-stack or fatal error code when no handler is found.
 */
extern "C" int _Unwind_RaiseException(_Unwind_Exception* ex)
{
    if (ex == nullptr) {
        return kUrcFatalPhase1Error;
    }
    unsigned long startRbp = 0UL;
    asm volatile("mov %rbp, %0" : "=a"(startRbp) : :);

    // Phase 1: Search stack frames for a matching catch handler.
    unsigned long handlerRbp = 0UL;
    unsigned long curRbp = *reinterpret_cast<const unsigned long*>(startRbp);
    unsigned long curRip = *reinterpret_cast<const unsigned long*>(startRbp + 8UL);

    for (unsigned int frameIdx = 0U; frameIdx < 1024U && curRbp != 0UL && curRip != 0UL; ++frameIdx) {
        EhFdeInfo fde { 0UL, 0UL, 0UL, 0UL };
        if (findFdeForIp(curRip - 1UL, fde) && fde.personality != 0UL) {
            _Unwind_Context ctx;
            ctx.rbp = curRbp;
            ctx.rsp = 0UL;
            ctx.rip = curRip;
            ctx.pcBegin = fde.pcBegin;
            ctx.lsda = fde.lsda;
            ctx.gr[0] = 0UL;
            ctx.gr[1] = 0UL;
            ctx.targetLandingPad = 0UL;
            ctx.hasInstall = 0;

            int urc = callPersonality(fde.personality, 1, kUaSearchPhase, ex->exception_class, ex, &ctx);
            if (urc == kUrcHandlerFound) {
                handlerRbp = curRbp;
                break;
            }
            if (urc != kUrcContinueUnwind) {
                return kUrcFatalPhase1Error;
            }
        }
        curRip = *reinterpret_cast<const unsigned long*>(curRbp + 8UL);
        unsigned long nextRbp = *reinterpret_cast<const unsigned long*>(curRbp);
        if (nextRbp <= curRbp) {
            break;
        }
        curRbp = nextRbp;
    }

    if (handlerRbp == 0UL) {
        return kUrcEndOfStack;
    }

    ex->private_1 = handlerRbp;
    return unwindPhase2(ex, startRbp, handlerRbp);
}

/**
 * @brief Resume Phase 2 unwinding after a cleanup landing pad finishes.
 * @param ex Unwind exception header.
 */
extern "C" void _Unwind_Resume(_Unwind_Exception* ex)
{
    if (ex == nullptr) {
        ::abort();
    }
    unsigned long startRbp = 0UL;
    asm volatile("mov %rbp, %0" : "=a"(startRbp) : :);
    (void)unwindPhase2(ex, startRbp, ex->private_1);
    ::abort();
}

extern "C" __cxa_eh_globals* __cxa_get_globals()
{
    return &gEhGlobals;
}

extern "C" void __centurion_set_terminate(void* handler)
{
    gTerminateHandler = handler;
}

extern "C" void* __centurion_get_terminate()
{
    return gTerminateHandler;
}

extern "C" void __centurion_terminate()
{
    if (gTerminateHandler != nullptr) {
        void* fn = gTerminateHandler;
        gTerminateHandler = nullptr;
        callTerminate(fn);
    }
    ::abort();
}

extern "C" void* __cxa_allocate_exception(unsigned long thrownSize)
{
    unsigned long total = sizeof(__cxa_exception) + thrownSize;
    void* raw = ::malloc(total);
    if (raw == nullptr) {
        ::abort();
    }
    ::memset(raw, 0, total);
    __cxa_exception* header = static_cast<__cxa_exception*>(raw);
    return static_cast<void*>(header + 1);
}

extern "C" void __cxa_throw(void* thrownObj, const void* tinfo, void* dest)
{
    __cxa_exception* header = static_cast<__cxa_exception*>(thrownObj) - 1;
    header->exceptionType = tinfo;
    header->exceptionDestructor = dest;
    header->terminateHandler = gTerminateHandler;
    header->referenceCount = 1UL;
    header->unwindHeader.exception_class = kCxxExceptionClass;
    header->unwindHeader.exception_cleanup = nullptr;
    gEhGlobals.uncaughtExceptions += 1U;
    (void)_Unwind_RaiseException(&header->unwindHeader);
    __centurion_terminate();
}

extern "C" void __cxa_rethrow()
{
    __cxa_exception* header = gEhGlobals.caughtExceptions;
    if (header == nullptr) {
        __centurion_terminate();
    }
    header->handlerCount = -header->handlerCount;
    gEhGlobals.uncaughtExceptions += 1U;
    (void)_Unwind_RaiseException(&header->unwindHeader);
    __centurion_terminate();
}

extern "C" void* __cxa_get_exception_ptr(void* excPtr)
{
    _Unwind_Exception* unwindEx = static_cast<_Unwind_Exception*>(excPtr);
    __cxa_exception* header = reinterpret_cast<__cxa_exception*>(unwindEx + 1) - 1;
    return header->adjustedPtr != nullptr ? header->adjustedPtr : static_cast<void*>(header + 1);
}

extern "C" void* __cxa_begin_catch(void* excPtr)
{
    _Unwind_Exception* unwindEx = static_cast<_Unwind_Exception*>(excPtr);
    __cxa_exception* header = reinterpret_cast<__cxa_exception*>(unwindEx + 1) - 1;
    if (gEhGlobals.uncaughtExceptions > 0U) {
        gEhGlobals.uncaughtExceptions -= 1U;
    }
    if (header->handlerCount < 0) {
        header->handlerCount = (-header->handlerCount) + 1;
    } else {
        header->handlerCount += 1;
    }
    if (gEhGlobals.caughtExceptions != header) {
        header->nextException = gEhGlobals.caughtExceptions;
        gEhGlobals.caughtExceptions = header;
    }
    return header->adjustedPtr != nullptr ? header->adjustedPtr : static_cast<void*>(header + 1);
}

extern "C" void __cxa_increment_exception_refcount(void* thrownObj)
{
    if (thrownObj != nullptr) {
        __cxa_exception* header = static_cast<__cxa_exception*>(thrownObj) - 1;
        header->referenceCount += 1UL;
    }
}

extern "C" void __cxa_decrement_exception_refcount(void* thrownObj)
{
    if (thrownObj != nullptr) {
        __cxa_exception* header = static_cast<__cxa_exception*>(thrownObj) - 1;
        if (header->referenceCount > 0UL) {
            header->referenceCount -= 1UL;
        }
        if (header->referenceCount == 0UL) {
            if (header->exceptionDestructor != nullptr) {
                callDestructor(header->exceptionDestructor, thrownObj);
            }
            __cxa_free_exception(thrownObj);
        }
    }
}

extern "C" void __cxa_end_catch()
{
    __cxa_exception* header = gEhGlobals.caughtExceptions;
    if (header == nullptr) {
        return;
    }
    if (header->handlerCount < 0) {
        header->handlerCount += 1;
        if (header->handlerCount == 0) {
            gEhGlobals.caughtExceptions = header->nextException;
            header->nextException = nullptr;
        }
        return;
    }
    header->handlerCount -= 1;
    if (header->handlerCount == 0) {
        gEhGlobals.caughtExceptions = header->nextException;
        header->nextException = nullptr;
        __cxa_decrement_exception_refcount(static_cast<void*>(header + 1));
    }
}

extern "C" int __cxa_uncaught_exceptions()
{
    return static_cast<int>(gEhGlobals.uncaughtExceptions);
}

extern "C" const void* __cxa_current_exception_type()
{
    __cxa_exception* header = gEhGlobals.caughtExceptions;
    return header != nullptr ? header->exceptionType : nullptr;
}

extern "C" void* __centurion_current_exception_object()
{
    __cxa_exception* header = gEhGlobals.caughtExceptions;
    return header != nullptr ? static_cast<void*>(header + 1) : nullptr;
}

extern "C" void __centurion_rethrow_exception(void* thrownObj)
{
    if (thrownObj == nullptr) {
        __centurion_terminate();
    }
    __cxa_exception* header = static_cast<__cxa_exception*>(thrownObj) - 1;
    header->referenceCount += 1UL;
    gEhGlobals.uncaughtExceptions += 1U;
    (void)_Unwind_RaiseException(&header->unwindHeader);
    __centurion_terminate();
}

/**
 * @brief Match a thrown exception object against a catch clause's RTTI descriptor.
 * @param thrownType RTTI descriptor of the thrown object.
 * @param catchType RTTI descriptor of the catch clause.
 * @param thrownObj Address of the thrown object.
 * @param adjustedPtr Output adjusted object or pointer value for the catch block.
 * @return True if the catch clause matches @p thrownType.
 */
static bool matchExceptionType(
    const __cxxabiv1::__class_type_info* thrownType,
    const __cxxabiv1::__class_type_info* catchType,
    void* thrownObj,
    void** adjustedPtr)
{
    if (catchType == nullptr) {
        *adjustedPtr = thrownObj;
        return true;
    }
    if (thrownType == nullptr) {
        return false;
    }
    const long* thrownVptr = *reinterpret_cast<const long* const*>(thrownType);
    const auto* thrownMeta = reinterpret_cast<const __cxxabiv1::__class_type_info*>(thrownVptr[-1]);
    const long* catchVptr = *reinterpret_cast<const long* const*>(catchType);
    const auto* catchMeta = reinterpret_cast<const __cxxabiv1::__class_type_info*>(catchVptr[-1]);

    if (thrownMeta != nullptr && thrownMeta->__type_name != nullptr
        && catchMeta != nullptr && catchMeta->__type_name != nullptr
        && strcmp(thrownMeta->__type_name, "N10__cxxabiv119__pointer_type_infoE") == 0
        && strcmp(catchMeta->__type_name, "N10__cxxabiv119__pointer_type_infoE") == 0) {
        const auto* tp = static_cast<const __cxxabiv1::__pointer_type_info*>(thrownType);
        const auto* cp = static_cast<const __cxxabiv1::__pointer_type_info*>(catchType);
        void* ptrVal = *static_cast<void**>(thrownObj);
        if (cp->__pointee != nullptr && strcmp(cp->__pointee->__type_name, "v") == 0) {
            *adjustedPtr = ptrVal;
            return true;
        }
        if (sameTypeInfo(tp->__pointee, cp->__pointee)) {
            *adjustedPtr = ptrVal;
            return true;
        }
        if (ptrVal != nullptr) {
            const char* baseObj = nullptr;
            bool ambiguous = false;
            findPublicSubobject(static_cast<const char*>(ptrVal), tp->__pointee, cp->__pointee, nullptr, baseObj, ambiguous);
            if (baseObj != nullptr && !ambiguous) {
                *adjustedPtr = const_cast<char*>(baseObj);
                return true;
            }
        }
        return false;
    }

    if (sameTypeInfo(thrownType, catchType)) {
        *adjustedPtr = thrownObj;
        return true;
    }

    const char* foundBase = nullptr;
    bool ambiguous = false;
    findPublicSubobject(static_cast<const char*>(thrownObj), thrownType, catchType, nullptr, foundBase, ambiguous);
    if (foundBase != nullptr && !ambiguous) {
        *adjustedPtr = const_cast<char*>(foundBase);
        return true;
    }
    return false;
}

/**
 * @brief Itanium C++ ABI personality routine parsing .gcc_except_table LSDA.
 * @param version ABI version (must be 1).
 * @param actions Unwind action bitmask.
 * @param exceptionClass Exception class identifier.
 * @param unwindEx Unwind exception header.
 * @param ctx Unwind frame context.
 * @return Unwind reason code.
 */
extern "C" int __gxx_personality_v0(
    int version,
    int actions,
    unsigned long exceptionClass,
    _Unwind_Exception* unwindEx,
    _Unwind_Context* ctx)
{
    if (version != 1 || unwindEx == nullptr || ctx == nullptr) {
        return kUrcFatalPhase1Error;
    }
    const unsigned char* lsda = reinterpret_cast<const unsigned char*>(_Unwind_GetLanguageSpecificData(ctx));
    if (lsda == nullptr) {
        return kUrcContinueUnwind;
    }

    const unsigned char* p = lsda;
    unsigned char lpStartEnc = *p;
    p += 1;
    unsigned long lpStart = _Unwind_GetRegionStart(ctx);
    if (lpStartEnc != 0xFFU) {
        lpStart = readEncodedPtr(&p, lpStartEnc);
    }

    unsigned char tTypeEnc = *p;
    p += 1;
    const unsigned char* typeTableEnd = nullptr;
    if (tTypeEnc != 0xFFU) {
        unsigned long tTypeOff = readUleb128(&p);
        typeTableEnd = p + tTypeOff;
    }

    unsigned char csEnc = *p;
    p += 1;
    unsigned long csLen = readUleb128(&p);
    const unsigned char* csTable = p;
    const unsigned char* csEnd = p + csLen;
    const unsigned char* actionTable = csEnd;

    unsigned long ipOff = _Unwind_GetIP(ctx) - 1UL - _Unwind_GetRegionStart(ctx);
    unsigned long matchedLandingPad = 0UL;
    unsigned long matchedAction = 0UL;
    bool foundCallSite = false;

    const unsigned char* cp = csTable;
    while (cp < csEnd) {
        unsigned long csStart = readEncodedPtr(&cp, csEnc);
        unsigned long csLength = readEncodedPtr(&cp, csEnc);
        unsigned long csLandingPad = readEncodedPtr(&cp, csEnc);
        unsigned long csAction = readUleb128(&cp);
        if (ipOff >= csStart && ipOff < csStart + csLength) {
            matchedLandingPad = csLandingPad;
            matchedAction = csAction;
            foundCallSite = true;
            break;
        }
    }

    if (!foundCallSite || matchedLandingPad == 0UL) {
        return kUrcContinueUnwind;
    }

    const unsigned long landingPadAddr = lpStart + matchedLandingPad;

    if (matchedAction == 0UL) {
        if ((actions & kUaSearchPhase) != 0) {
            return kUrcContinueUnwind;
        }
        _Unwind_SetGR(ctx, 0, reinterpret_cast<unsigned long>(unwindEx));
        _Unwind_SetGR(ctx, 1, 0UL);
        _Unwind_SetIP(ctx, landingPadAddr);
        return kUrcInstallContext;
    }

    const bool isNative = (exceptionClass == kCxxExceptionClass);
    __cxa_exception* header = isNative ? (reinterpret_cast<__cxa_exception*>(unwindEx + 1) - 1) : nullptr;
    bool sawCleanup = false;
    long matchedSwitch = 0L;
    void* matchedAdjusted = nullptr;
    bool sawHandler = false;

    const unsigned char* ap = actionTable + (matchedAction - 1UL);
    for (;;) {
        long typeFilter = readSleb128(&ap);
        const unsigned char* dispPtr = ap;
        long nextDisp = readSleb128(&ap);
        if (typeFilter == 0L) {
            sawCleanup = true;
        } else if (typeFilter > 0L && isNative && typeTableEnd != nullptr) {
            unsigned int entrySize = ((tTypeEnc & 0x0FU) == 0x00U || (tTypeEnc & 0x0FU) == 0x04U || (tTypeEnc & 0x0FU) == 0x0CU) ? 8U : 4U;
            const unsigned char* tEntry = typeTableEnd - static_cast<unsigned long>(typeFilter) * static_cast<unsigned long>(entrySize);
            unsigned long catchAddr = readEncodedPtr(&tEntry, tTypeEnc);
            const auto* catchType = reinterpret_cast<const __cxxabiv1::__class_type_info*>(catchAddr);
            const auto* thrownType = static_cast<const __cxxabiv1::__class_type_info*>(header->exceptionType);
            void* adj = nullptr;
            if (matchExceptionType(thrownType, catchType, static_cast<void*>(header + 1), &adj)) {
                sawHandler = true;
                matchedSwitch = typeFilter;
                matchedAdjusted = adj;
                break;
            }
        }
        if (nextDisp == 0L) {
            break;
        }
        ap = dispPtr + nextDisp;
    }

    if ((actions & kUaSearchPhase) != 0) {
        if (sawHandler) {
            header->handlerSwitchValue = static_cast<int>(matchedSwitch);
            header->adjustedPtr = matchedAdjusted;
            return kUrcHandlerFound;
        }
        return kUrcContinueUnwind;
    }

    if (sawHandler && ((actions & kUaHandlerFrame) != 0)) {
        header->handlerSwitchValue = static_cast<int>(matchedSwitch);
        header->adjustedPtr = matchedAdjusted;
        _Unwind_SetGR(ctx, 0, reinterpret_cast<unsigned long>(unwindEx));
        _Unwind_SetGR(ctx, 1, static_cast<unsigned long>(matchedSwitch));
        _Unwind_SetIP(ctx, landingPadAddr);
        return kUrcInstallContext;
    }

    if (sawCleanup) {
        _Unwind_SetGR(ctx, 0, reinterpret_cast<unsigned long>(unwindEx));
        _Unwind_SetGR(ctx, 1, 0UL);
        _Unwind_SetIP(ctx, landingPadAddr);
        return kUrcInstallContext;
    }

    return kUrcContinueUnwind;
}
