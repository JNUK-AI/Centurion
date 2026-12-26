/**
 * @file TargetInfo.cpp
 * @brief Target ABI, code model, and LP64 layout implementation for x86_64-unknown-victorios.
 */
#include "compiler/target/TargetInfo.hpp"

namespace compiler::target {

DataLayout DataLayout::lp64(bool disableRedZone)
{
    // [SysV AMD64 ABI §3.1.2] LP64 fundamental type sizes and alignments.
    // [SysV AMD64 ABI §3.2.2] Stack alignment is 16 bytes; red zone is 128 bytes unless disabled.
    DataLayout layout {};
    layout.pointerSizeBytes  = 8;
    layout.pointerAlignBytes = 8;
    layout.intSizeBytes      = 4;
    layout.intAlignBytes     = 4;
    layout.longSizeBytes     = 8;
    layout.longAlignBytes    = 8;
    layout.boolSizeBytes     = 1;
    layout.boolAlignBytes    = 1;
    layout.stackAlignBytes   = 16;
    layout.redZoneBytes      = static_cast<uint8_t>(disableRedZone ? 0 : 128);
    return layout;
}

TargetInfo TargetInfo::forVictoriosKernel()
{
    // [SysV AMD64 ABI §3.2.2] Disable 128-byte red zone for kernel interrupt safety.
    // [SysV AMD64 ABI §3.5.1] Kernel code model places symbols in the upper 2 GB range.
    // @satisfies REQ-SYSV-3.5.1-02-L02
    // @satisfies REQ-SYSV-3.5.1-03-L02
    TargetInfo info {};
    info.triple                    = "x86_64-unknown-victorios";
    info.mode                      = TargetMode::FreestandingKernel;
    info.codeModel                 = CodeModel::Kernel;
    info.isFreestanding            = true;
    info.disableRedZone            = true;
    info.noExceptions              = true;
    info.noRtti                    = true;
    info.isPic                     = false;
    info.disableSse                = false;
    info.noThreadsafeStatics       = false;
    info.noBuiltin                 = false;
    info.stackProtectorStrong      = false;
    info.stackProtectorGlobalGuard = false;
    info.stackProtectorTlsGuard    = false;
    info.layout                    = DataLayout::lp64(true);
    return info;
}

TargetInfo TargetInfo::forVictoriosUserspace()
{
    // [SysV AMD64 ABI §3.5.1] Small code model places userspace symbols in the lower 2 GB range.
    // @satisfies REQ-SYSV-3.5.1-02-L02
    // @satisfies REQ-SYSV-3.5.1-03-L02
    TargetInfo info {};
    info.triple                    = "x86_64-unknown-victorios";
    info.mode                      = TargetMode::HostedUserspace;
    info.codeModel                 = CodeModel::Small;
    info.isFreestanding            = false;
    info.disableRedZone            = true;
    info.noExceptions              = false;
    info.noRtti                    = false;
    info.isPic                     = false;
    info.disableSse                = false;
    info.noThreadsafeStatics       = false;
    info.noBuiltin                 = false;
    info.stackProtectorStrong      = false;
    info.stackProtectorGlobalGuard = false;
    info.stackProtectorTlsGuard    = false;
    info.layout                    = DataLayout::lp64(true);
    return info;
}

TargetInfo TargetInfo::forLinuxHost()
{
    // @satisfies REQ-SYSV-3.5.1-02-L02
    // @satisfies REQ-SYSV-3.5.1-03-L02
    TargetInfo info {};
    info.triple                    = "x86_64-unknown-linux-gnu";
    info.mode                      = TargetMode::HostedUserspace;
    info.codeModel                 = CodeModel::Small;
    info.isFreestanding            = false;
    info.disableRedZone            = false;
    info.noExceptions              = false;
    info.noRtti                    = false;
    info.isPic                     = false;
    info.disableSse                = false;
    info.noThreadsafeStatics       = false;
    info.noBuiltin                 = false;
    info.stackProtectorStrong      = false;
    info.stackProtectorGlobalGuard = false;
    info.stackProtectorTlsGuard    = false;
    info.layout                    = DataLayout::lp64(false);
    return info;
}

bool TargetInfo::isKernelMode() const
{
    return mode == TargetMode::FreestandingKernel;
}

} // namespace compiler::target
