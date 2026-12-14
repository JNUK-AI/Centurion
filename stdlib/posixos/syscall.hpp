/**
 * @file syscall.hpp
 * @brief Sovereign x86-64 System V / posixOS userspace syscall wrappers.
 */
#pragma once

#include <cstdint>

namespace posixos {

/// Linux/posixOS x86-64 sys_write syscall number.
inline constexpr long SYS_WRITE = 1L;
/// Linux/posixOS x86-64 sys_brk syscall number.
inline constexpr long SYS_BRK = 12L;
/// Linux/posixOS x86-64 sys_exit syscall number.
inline constexpr long SYS_EXIT = 60L;

/**
 * @brief Invoke a 1-argument x86-64 syscall instruction.
 * @param number Syscall index passed in RAX.
 * @param arg1 First syscall operand passed in RDI.
 * @return Signed kernel return value from RAX.
 */
inline long syscall1(long number, long arg1)
{
    long ret = 0L;
    asm volatile("syscall"
        : "=a"(ret)
        : "a"(number), "D"(arg1)
        : "rcx", "r11", "memory");
    return ret;
}

/**
 * @brief Invoke a 3-argument x86-64 syscall instruction.
 * @param number Syscall index passed in RAX.
 * @param arg1 First syscall operand passed in RDI.
 * @param arg2 Second syscall operand passed in RSI.
 * @param arg3 Third syscall operand passed in RDX.
 * @return Signed kernel return value from RAX.
 */
inline long syscall3(long number, long arg1, long arg2, long arg3)
{
    long ret = 0L;
    asm volatile("syscall"
        : "=a"(ret)
        : "a"(number), "D"(arg1), "S"(arg2), "d"(arg3)
        : "rcx", "r11", "memory");
    return ret;
}

/**
 * @brief Write raw bytes to a file descriptor.
 * @param fd Target file descriptor (1 = stdout, 2 = stderr).
 * @param buf Source byte buffer pointer.
 * @param count Byte count to write.
 * @return Number of bytes written, or negative errno.
 */
inline long sys_write(int fd, const void* buf, uint64_t count)
{
    return syscall3(SYS_WRITE, static_cast<long>(fd), reinterpret_cast<long>(buf), static_cast<long>(count));
}

/**
 * @brief Adjust program break address or query current break when addr is 0.
 * @param addr Requested break address.
 * @return New break address on success.
 */
inline long sys_brk(uint64_t addr)
{
    return syscall1(SYS_BRK, static_cast<long>(addr));
}

/**
 * @brief Terminate the calling hosted process immediately with exit code status.
 * @param status Process exit code.
 */
inline void sys_exit(int status)
{
    syscall1(SYS_EXIT, static_cast<long>(status));
}

} // namespace posixos
