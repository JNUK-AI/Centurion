/**
 * @file TargetInfo.hpp
 * @brief Target ABI, code model, and LP64 layout definitions for x86_64-unknown-victorios.
 */
#pragma once

#include <cstdint>
#include <string>

namespace compiler::target {

/**
 * @brief Compilation mode for freestanding kernel or hosted userspace builds.
 * @satisfies REQ-SYSV-3.5.1-01-L01
 */
enum class TargetMode {
    FreestandingKernel, ///< Freestanding kernel build for victorios.
    HostedUserspace ///< Hosted userspace build for victorios.
};

/**
 * @brief x86-64 code model for symbol and relocation addressing.
 * @satisfies REQ-SYSV-3.5.1-01-L01
 */
enum class CodeModel {
    Small, ///< Small code model for lower 2 GB virtual addresses.
    Kernel ///< Kernel code model for upper 2 GB virtual addresses.
};

/**
 * @brief Optimisation pipeline level for SSA and x86-64 MIR passes.
 * @satisfies REQ-SYSV-3.5.1-01-L01
 */
enum class OptLevel : uint8_t {
    O0, ///< No optimisation passes enabled.
    O1, ///< Local Mem2Reg, constant folding, CSE, DCE, CFG cleanup, and peephole.
    O2 ///< Full optimisation including leaf function inlining.
};

/**
 * @brief LP64 primitive type sizes, alignments, and stack constraints.
 * @satisfies REQ-SYSV-3.1.2-01-L01
 * @satisfies REQ-SYSV-3.2.2-01-L01
 */
struct DataLayout {
    uint8_t pointerSizeBytes; ///< Size of a pointer in bytes.
    uint8_t pointerAlignBytes; ///< Alignment of a pointer in bytes.
    uint8_t intSizeBytes; ///< Size of 32-bit signed int in bytes.
    uint8_t intAlignBytes; ///< Alignment of 32-bit signed int in bytes.
    uint8_t longSizeBytes; ///< Size of 64-bit signed long in bytes.
    uint8_t longAlignBytes; ///< Alignment of 64-bit signed long in bytes.
    uint8_t boolSizeBytes; ///< Size of bool in bytes.
    uint8_t boolAlignBytes; ///< Alignment of bool in bytes.
    uint8_t stackAlignBytes; ///< Required stack alignment before call instructions.
    uint8_t redZoneBytes; ///< Stack red-zone size below RSP in bytes.

    /**
     * @brief Return the SysV AMD64 LP64 data layout.
     * @param disableRedZone True to disable the 128-byte stack red zone.
     * @return Populated DataLayout instance.
     * @satisfies REQ-SYSV-3.1.2-01-L01
     * @satisfies REQ-SYSV-3.2.2-01-L01
     */
    static DataLayout lp64(bool disableRedZone);
};

/**
 * @brief Target machine, ABI, and runtime configuration for compilation.
 * @satisfies REQ-SYSV-3.5.1-01-L01
 */
struct TargetInfo {
    std::string triple; ///< Target triple string.
    TargetMode mode; ///< Selected target mode.
    CodeModel codeModel; ///< Selected x86-64 code model.
    bool isFreestanding; ///< True when freestanding mode is active.
    bool disableRedZone; ///< True when -mno-red-zone is active.
    bool noExceptions; ///< True when C++ exceptions are disabled.
    bool noRtti; ///< True when RTTI generation is disabled.
    bool isPic { false }; ///< True when position-independent code generation is active.
    bool functionSections { false }; ///< True when -ffunction-sections emits per-function .text sections.
    /**
     * @brief True when -mno-sse, -mno-sse2, or -mno-mmx forbids XMM and SSE code generation.
     * @satisfies REQ-SYSV-3.5.1-02-L01
     */
    bool disableSse { false };
    /**
     * @brief True when -fno-threadsafe-statics suppresses __cxa_guard static-local synchronisation.
     * @satisfies REQ-SYSV-3.5.1-02-L01
     */
    bool noThreadsafeStatics { false };
    /**
     * @brief True when -fno-builtin suppresses implicit standard C library call synthesis.
     * @satisfies REQ-SYSV-3.5.1-02-L01
     */
    bool noBuiltin { false };
    /**
     * @brief True when -fstack-protector-strong enables stack-buffer canary checks.
     * @satisfies REQ-SYSV-3.5.1-02-L01
     */
    bool stackProtectorStrong { false };
    /**
     * @brief True when -mstack-protector-guard=global selects global __stack_chk_guard storage.
     * @satisfies REQ-SYSV-3.5.1-02-L01
     */
    bool stackProtectorGlobalGuard { false };
    /**
     * @brief True when -mstack-protector-guard=tls selects thread-local %fs:0x28 canary storage.
     * @satisfies REQ-SYSV-3.5.1-03-L01
     */
    bool stackProtectorTlsGuard { false };
    DataLayout layout; ///< LP64 type and stack layout constraints.

    /**
     * @brief Create TargetInfo for freestanding victorios kernel compilation.
     * @return Kernel-mode TargetInfo for x86_64-unknown-victorios.
     * @satisfies REQ-SYSV-3.5.1-01-L01
     * @satisfies REQ-SYSV-3.2.2-01-L01
     */
    static TargetInfo forVictoriosKernel();

    /**
     * @brief Create TargetInfo for hosted victorios userspace compilation.
     * @return Userspace-mode TargetInfo for x86_64-unknown-victorios.
     * @satisfies REQ-SYSV-3.5.1-01-L01
     * @satisfies REQ-SYSV-3.2.2-01-L01
     */
    static TargetInfo forVictoriosUserspace();

    /**
     * @brief Create TargetInfo for hosted Linux userspace compilation.
     * @return Userspace-mode TargetInfo for x86_64-unknown-linux-gnu.
     * @satisfies REQ-SYSV-3.5.1-01-L01
     * @satisfies REQ-SYSV-3.2.2-01-L01
     */
    static TargetInfo forLinuxHost();

    /**
     * @brief Check if this target configures freestanding kernel mode.
     * @return True in freestanding kernel mode.
     * @satisfies REQ-SYSV-3.5.1-01-L02
     */
    bool isKernelMode() const;
};

} // namespace compiler::target
