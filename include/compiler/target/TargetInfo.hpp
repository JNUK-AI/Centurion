/**
 * @file TargetInfo.hpp
 * @brief Target ABI, code model, and LP64 layout definitions for x86_64-unknown-victorios.
 */
#pragma once

#include <cstdint>
#include <string>

namespace compiler {

/**
 * @brief Compilation mode for freestanding kernel or hosted userspace builds.
 */
enum class TargetMode {
    FreestandingKernel, ///< Freestanding kernel build for victorios.
    HostedUserspace ///< Hosted userspace build for victorios.
};

/**
 * @brief x86-64 code model for symbol and relocation addressing.
 */
enum class CodeModel {
    Small, ///< Small code model for lower 2 GiB virtual addresses.
    Kernel ///< Kernel code model for upper 2 GiB virtual addresses.
};

/**
 * @brief Optimization pipeline level for SSA and x86-64 MIR passes.
 */
enum class OptLevel : uint8_t {
    O0, ///< No optimization passes enabled.
    O1, ///< Local Mem2Reg, constant folding, CSE, DCE, CFG cleanup, and peephole.
    O2 ///< Full optimization including leaf function inlining.
};

/**
 * @brief LP64 primitive type sizes, alignments, and stack constraints.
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
     */
    static DataLayout lp64(bool disableRedZone);
};

/**
 * @brief Target machine, ABI, and runtime configuration for compilation.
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
    DataLayout layout; ///< LP64 type and stack layout constraints.

    /**
     * @brief Create TargetInfo for freestanding victorios kernel compilation.
     * @return Kernel-mode TargetInfo for x86_64-unknown-victorios.
     */
    static TargetInfo forVictoriosKernel();

    /**
     * @brief Create TargetInfo for hosted victorios userspace compilation.
     * @return Userspace-mode TargetInfo for x86_64-unknown-victorios.
     */
    static TargetInfo forVictoriosUserspace();

    /**
     * @brief Create TargetInfo for hosted Linux userspace compilation.
     * @return Userspace-mode TargetInfo for x86_64-unknown-linux-gnu.
     */
    static TargetInfo forLinuxHost();

    /**
     * @brief Check if this target configures freestanding kernel mode.
     * @return True in freestanding kernel mode.
     */
    bool isKernelMode() const;
};

} // namespace compiler
