/**
 * @file victorios_kernel.cpp
 * @brief Live higher-half freestanding C++23 kernel image booted under QEMU x86-64.
 */

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace victorios {

/**
 * @brief Packed x86-64 GDTR memory operand format (2-byte limit + 8-byte base).
 */
struct [[gnu::packed]] Gdtr {
    std::uint16_t limit; ///< Table byte limit minus one.
    std::uint64_t base; ///< Linear base address of descriptor table.
};

static_assert(sizeof(Gdtr) == 10);
static_assert(std::is_same_v<std::remove_const_t<const std::uint64_t>, std::uint64_t>);
static_assert(std::endian::native == std::endian::little);

constexpr std::uint16_t kCom1Base         = 0x3F8U; ///< COM1 serial I/O base port.
constexpr std::uint16_t kIsaDebugExitPort = 0xF4U; ///< QEMU isa-debug-exit I/O port.
constexpr std::uint32_t kExpectedCheckSum = 0x5AU; ///< Expected freestanding self-test accumulator.

/**
 * @brief Write one 8-bit byte to an x86 I/O port.
 * @param port 16-bit I/O port address.
 * @param value Byte payload to transmit.
 */
void outb(std::uint16_t port, std::uint8_t value)
{
    asm volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

/**
 * @brief Read one 8-bit byte from an x86 I/O port.
 * @param port 16-bit I/O port address.
 * @return Byte read from I/O port.
 */
std::uint8_t inb(std::uint16_t port)
{
    std::uint8_t value = 0U;
    asm volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

/**
 * @brief Read the 64-bit CR0 control register.
 * @return Current CR0 value.
 */
std::uint64_t read_cr0()
{
    std::uint64_t value = 0UL;
    asm volatile("mov %%cr0, %0" : "=r"(value));
    return value;
}

/**
 * @brief Read the 64-bit CR3 page-directory base register.
 * @return Current physical PML4 base address in CR3.
 */
std::uint64_t read_cr3()
{
    std::uint64_t value = 0UL;
    asm volatile("mov %%cr3, %0" : "=r"(value));
    return value;
}

/**
 * @brief Read the active Global Descriptor Table Register via SGDT.
 * @param out Descriptor structure receiving limit and base.
 */
void read_gdtr(Gdtr* out)
{
    asm volatile("sgdt %0" : "=m"(*out));
}

/**
 * @brief Initialize 16550 COM1 UART at 38400 baud 8N1.
 */
void serial_init()
{
    outb(static_cast<std::uint16_t>(kCom1Base + 1U), 0x00U);
    outb(static_cast<std::uint16_t>(kCom1Base + 3U), 0x80U);
    outb(static_cast<std::uint16_t>(kCom1Base + 0U), 0x03U);
    outb(static_cast<std::uint16_t>(kCom1Base + 1U), 0x00U);
    outb(static_cast<std::uint16_t>(kCom1Base + 3U), 0x03U);
    outb(static_cast<std::uint16_t>(kCom1Base + 2U), 0xC7U);
}

/**
 * @brief Transmit a null-terminated ASCII string over COM1 serial port.
 * @param text Null-terminated string in .rodata.
 */
void serial_write(const char* text)
{
    std::size_t idx = 0UL;
    while (text[idx] != 0) {
        while ((inb(static_cast<std::uint16_t>(kCom1Base + 5U)) & 0x20U) == 0U) {
            asm volatile("pause");
        }
        outb(kCom1Base, static_cast<std::uint8_t>(text[idx]));
        ++idx;
    }
}

} // namespace victorios

/// Initialized global counter verifying .data section placement.
std::uint32_t gBootStage = 0x10U;

/// Zero-initialized buffer verifying .bss section zeroing.
std::uint32_t gPageTags[4];

/**
 * @brief Freestanding higher-half C++23 kernel entry point called by boot.S.
 */
extern "C" void kernel_main()
{
    victorios::serial_init();

    // Verify paging and protected mode bits in CR0 and non-zero CR3.
    const std::uint64_t cr0 = victorios::read_cr0();
    const std::uint64_t cr3 = victorios::read_cr3();
    victorios::Gdtr gdtr;
    victorios::read_gdtr(&gdtr);

    // Exercise .data, .bss, std::span, std::popcount, and std::has_single_bit.
    gPageTags[0] = gBootStage;
    gPageTags[1] = static_cast<std::uint32_t>(std::popcount(0xB5U));
    gPageTags[2] = std::has_single_bit(64U) ? 0x20U : 0U;
    gPageTags[3] = 0x25U;

    std::span<std::uint32_t> tags(gPageTags, 4UL);
    std::uint32_t acc = 0U;
    for (std::size_t i = 0UL; i < tags.size(); ++i) {
        acc = acc + tags[i];
    }

    const bool pagingOk = (cr0 & 0x80000001UL) == 0x80000001UL;
    const bool cr3Ok    = cr3 != 0UL;
    const bool gdtOk    = gdtr.limit >= 23U;
    const bool bssOk    = (acc == victorios::kExpectedCheckSum);

    if (pagingOk && cr3Ok && gdtOk && bssOk) {
        victorios::serial_write("VICTORIOS PHASE1 KERNEL BOOT OK\n");
        victorios::outb(victorios::kIsaDebugExitPort, 0x10U);
    } else {
        victorios::serial_write("VICTORIOS PHASE1 KERNEL BOOT FAIL\n");
        victorios::outb(victorios::kIsaDebugExitPort, 0x01U);
    }

    while (true) {
        asm volatile("cli");
        asm volatile("hlt");
    }
}
