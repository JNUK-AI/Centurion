/**
 * @file test_elf64_wx_mutant.cpp
 * @brief Standalone W^X and file-bounds check for ELF64Writer mutation testing.
 */
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdint>
#include <vector>

namespace {

uint32_t readU32(const std::vector<uint8_t>& buf, size_t off)
{
    return static_cast<uint32_t>(buf[off]) | (static_cast<uint32_t>(buf[off + 1u]) << 8u)
        | (static_cast<uint32_t>(buf[off + 2u]) << 16u) | (static_cast<uint32_t>(buf[off + 3u]) << 24u);
}

uint64_t readU64(const std::vector<uint8_t>& buf, size_t off)
{
    uint64_t out = 0u;
    for (size_t i = 0u; i < 8u; ++i) {
        out |= static_cast<uint64_t>(buf[off + i]) << (i * 8u);
    }
    return out;
}

} // namespace

/**
 * @brief Verify emitted static executables preserve strict W^X and file bounds.
 * @return Zero when all invariants hold.
 */
int main()
{
    compiler::x64::EncodedModule mod;
    mod.textBytes             = { 0xB8u, 0x2Au, 0x00u, 0x00u, 0x00u, 0xC3u };
    mod.symbolOffsets["main"] = 0u;
    mod.dataBytes             = { 1u, 0u, 0u, 0u };
    mod.bssSizeBytes          = 4u;

    const std::vector<uint8_t> elf = compiler::x64::ELF64Writer::writeExecutable(mod, "main", true);
    if (elf.size() < 64u) {
        return 1;
    }
    const uint64_t phoff = readU64(elf, 32u);
    const uint16_t phent = static_cast<uint16_t>(readU32(elf, 54u) & 0xFFFFu);
    const uint16_t phnum = static_cast<uint16_t>(readU32(elf, 56u) & 0xFFFFu);
    if (phnum != 2u) {
        return 2;
    }
    for (uint16_t i = 0u; i < phnum; ++i) {
        const size_t base    = static_cast<size_t>(phoff) + static_cast<size_t>(i) * phent;
        const uint32_t flags = readU32(elf, base + 4u);
        const uint64_t off   = readU64(elf, base + 8u);
        const uint64_t fsz   = readU64(elf, base + 32u);
        if (((flags & 3u) == 3u) || (off > elf.size()) || (fsz > (elf.size() - off))) {
            return 3;
        }
    }
    return 0;
}
