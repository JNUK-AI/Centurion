/**
 * @file X64Encoder.cpp
 * @brief Native x86-64 machine encoder emitting REX, ModR/M, SIB, and relocations.
 */
#include "compiler/x64/X64Encoder.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace compiler {

namespace {

    /**
     * @brief Append an integer value in little-endian byte order.
     * @tparam T Unsigned or signed fixed-width integer type.
     * @param out Destination byte buffer.
     * @param val Value to serialize.
     */
    template <typename T>
    void appendLE(std::vector<uint8_t>& out, T val)
    {
        for (size_t idx = 0; idx < sizeof(T); ++idx) {
            out.push_back(static_cast<uint8_t>((static_cast<uint64_t>(val) >> (idx * 8)) & 0xFFu));
        }
    }

    /**
     * @brief Patch a signed 32-bit little-endian displacement at offset.
     * @param out Target byte buffer.
     * @param offset Byte index in out.
     * @param value Signed 32-bit value to write.
     */
    void patchLE32(std::vector<uint8_t>& out, size_t offset, int32_t value)
    {
        const uint32_t bits = static_cast<uint32_t>(value);
        out[offset + 0] = static_cast<uint8_t>(bits & 0xFFu);
        out[offset + 1] = static_cast<uint8_t>((bits >> 8) & 0xFFu);
        out[offset + 2] = static_cast<uint8_t>((bits >> 16) & 0xFFu);
        out[offset + 3] = static_cast<uint8_t>((bits >> 24) & 0xFFu);
    }

    /**
     * @brief Return the low 3-bit hardware register code.
     * @param reg Target X64Register.
     * @return Value in 0..7.
     */
    uint8_t regCode(X64Register reg)
    {
        return static_cast<uint8_t>(reg) & 0x07u;
    }

    /**
     * @brief Check if a register requires REX extension bit (R8..R15).
     * @param reg Target X64Register.
     * @return True for R8 through R15.
     */
    bool isExt(X64Register reg)
    {
        return static_cast<uint8_t>(reg) >= 8u;
    }

    /**
     * @brief Return the low 3-bit hardware XMM register code.
     * @param reg Target X64XmmReg.
     * @return Value in 0..7.
     */
    uint8_t xmmCode(X64XmmReg reg)
    {
        return static_cast<uint8_t>(reg) & 0x07u;
    }

    /**
     * @brief Check if an XMM register requires REX extension bit (XMM8..XMM15).
     * @param reg Target X64XmmReg.
     * @return True for XMM8 through XMM15.
     */
    bool isXmmExt(X64XmmReg reg)
    {
        return static_cast<uint8_t>(reg) >= 8u;
    }

    /**
     * @brief Check if an 8-bit register operand needs a REX byte to select SPL/BPL/SIL/DIL.
     * @param reg Target X64Register.
     * @return True for RSP, RBP, RSI, and RDI.
     */
    bool needsByteRex(X64Register reg)
    {
        const uint8_t code = static_cast<uint8_t>(reg);
        return code >= 4u && code <= 7u;
    }

    /**
     * @brief Emit an x86-64 REX prefix byte when any flag bit is active or forced.
     * @param out Destination byte buffer.
     * @param w 64-bit operand size flag.
     * @param r Extension of ModR/M reg field.
     * @param x Extension of SIB index field.
     * @param b Extension of ModR/M r/m or opcode reg field.
     * @param forceEmit Emit REX 0x40 even when all flags are zero.
     */
    void emitRex(std::vector<uint8_t>& out, bool w, bool r, bool x, bool b, bool forceEmit = false)
    {
        // [Intel SDM Vol. 2A §2.2.1] REX prefix encoding: 0100 W R X B.
        if (!w && !r && !x && !b && !forceEmit) {
            return;
        }
        uint8_t byte = 0x40u;
        if (w) {
            byte |= 0x08u;
        }
        if (r) {
            byte |= 0x04u;
        }
        if (x) {
            byte |= 0x02u;
        }
        if (b) {
            byte |= 0x01u;
        }
        out.push_back(byte);
    }

    /**
     * @brief Construct an x86-64 ModR/M byte.
     * @param mod Addressing mode bits (0..3).
     * @param reg Register or opcode extension bits (0..7).
     * @param rm Register/memory operand bits (0..7).
     * @return Encoded ModR/M byte.
     */
    uint8_t makeModRM(uint8_t mod, uint8_t reg, uint8_t rm)
    {
        return static_cast<uint8_t>(((mod & 3u) << 6) | ((reg & 7u) << 3) | (rm & 7u));
    }

    /**
     * @brief Emit ModR/M, optional SIB, and displacement for a [base + disp] operand.
     * @param out Destination byte buffer.
     * @param regField 3-bit reg or opcode extension field.
     * @param base Base register.
     * @param disp Signed displacement in bytes.
     */
    void emitMemModRM(std::vector<uint8_t>& out, uint8_t regField, X64Register base, int64_t disp)
    {
        // [Intel SDM Vol. 2A §2.1.5] RBP/R13 require disp8/disp32; RSP/R12 require SIB 0x24.
        const uint8_t base3 = regCode(base);
        uint8_t mod = 0;
        if (disp == 0 && base3 != 5u) {
            mod = 0;
        } else if (disp >= -128 && disp <= 127) {
            mod = 1;
        } else {
            mod = 2;
        }

        out.push_back(makeModRM(mod, regField, base3));
        if (base3 == 4u) {
            out.push_back(0x24u);
        }
        if (mod == 1) {
            out.push_back(static_cast<uint8_t>(static_cast<int8_t>(disp)));
        } else if (mod == 2) {
            appendLE<int32_t>(out, static_cast<int32_t>(disp));
        }
    }

    /**
     * @brief Return the 4-bit condition nibble for Jcc (0x80+cc) and Setcc (0x90+cc).
     * @param cond Condition code.
     * @return x86-64 condition code nibble.
     */
    uint8_t condCode(X64Condition cond)
    {
        switch (cond) {
        case X64Condition::Equal:
            return 0x04u;
        case X64Condition::NotEqual:
            return 0x05u;
        case X64Condition::Less:
            return 0x0Cu;
        case X64Condition::LessEqual:
            return 0x0Eu;
        case X64Condition::Greater:
            return 0x0Fu;
        case X64Condition::GreaterEqual:
            return 0x0Du;
        case X64Condition::Below:
            return 0x02u;
        case X64Condition::BelowEqual:
            return 0x06u;
        case X64Condition::Above:
            return 0x07u;
        case X64Condition::AboveEqual:
            return 0x03u;
        case X64Condition::Parity:
            return 0x0Au;
        case X64Condition::NotParity:
            return 0x0Bu;
        }
        return 0x04u;
    }

    /**
     * @brief Align a byte buffer size up to a power-of-two boundary with zero bytes.
     * @param buf Byte vector to pad.
     * @param align Alignment requirement in bytes.
     */
    void padBufferTo(std::vector<uint8_t>& buf, uint64_t align)
    {
        const uint64_t a = align == 0 ? 1u : align;
        while ((buf.size() % a) != 0) {
            buf.push_back(0u);
        }
    }

    /**
     * @brief Recorded branch or call patch awaiting offset resolution.
     */
    struct PendingFixup {
        size_t rel32Offset; ///< Byte offset of the 4-byte displacement inside textBytes.
        std::string target; ///< Local label or ELF symbol name.
        bool isLocalLabel; ///< True for local Jmp/Jcc labels, false for Call symbols.
        RelocationKind relocKind; ///< Relocation kind if target remains external.
    };

} // namespace

EncodedModule X64Encoder::encode(const X64Module& mir, DiagnosticsEngine& diag)
{
    EncodedModule encoded;
    encoded.weakUndefSymbols = mir.weakUndefSymbols;
    std::unordered_map<std::string, uint64_t> labelOffsets;
    std::vector<PendingFixup> fixups;

    // Pack globals into .rodata, .data, .bss, .init_array, and COMDAT sections.
    for (const X64Global& g : mir.globals) {
        const uint64_t align = g.alignBytes == 0 ? 1u : g.alignBytes;
        const uint64_t size = g.sizeBytes > g.bytes.size() ? g.sizeBytes : g.bytes.size();
        if (!g.comdatGroup.empty() && g.section == X64Section::Rodata) {
            EncodedComdatSection cs;
            cs.groupSymbol = g.symbolName;
            cs.sectionName = ".rodata." + g.symbolName;
            cs.section = X64Section::Rodata;
            cs.isWeak = g.isWeak;
            cs.byteSize = size;
            cs.alignBytes = align;
            cs.bytes = g.bytes;
            while (cs.bytes.size() < size) {
                cs.bytes.push_back(0u);
            }
            for (const X64DataReloc& dr : g.relocations) {
                cs.dataRelocations.push_back(X64DataRelocEntry { dr.offset, dr.symbolName, dr.addend });
            }
            encoded.comdatSections.push_back(std::move(cs));
            continue;
        }
        if (g.section == X64Section::InitArray) {
            padBufferTo(encoded.initArrayBytes, 8u);
            const uint64_t off = encoded.initArrayBytes.size();
            encoded.initArrayBytes.insert(encoded.initArrayBytes.end(), g.bytes.begin(), g.bytes.end());
            while (encoded.initArrayBytes.size() < off + size) {
                encoded.initArrayBytes.push_back(0u);
            }
            for (const X64DataReloc& dr : g.relocations) {
                encoded.initArrayRelocations.push_back(X64DataRelocEntry { off + dr.offset, dr.symbolName, dr.addend });
            }
            continue;
        }
        EncodedGlobal meta;
        meta.symbolName = g.symbolName;
        meta.section = g.section;
        meta.byteSize = size;
        meta.alignBytes = align;
        meta.isWeak = g.isWeak;
        meta.isLocal = g.isLocal;

        if (g.section == X64Section::Rodata) {
            padBufferTo(encoded.rodataBytes, align);
            meta.sectionOffset = encoded.rodataBytes.size();
            encoded.rodataBytes.insert(encoded.rodataBytes.end(), g.bytes.begin(), g.bytes.end());
            while (encoded.rodataBytes.size() < meta.sectionOffset + size) {
                encoded.rodataBytes.push_back(0u);
            }
            for (const X64DataReloc& dr : g.relocations) {
                encoded.rodataRelocations.push_back(X64DataRelocEntry {
                    meta.sectionOffset + dr.offset,
                    dr.symbolName,
                    dr.addend });
            }
        } else if (g.section == X64Section::Data) {
            padBufferTo(encoded.dataBytes, align);
            meta.sectionOffset = encoded.dataBytes.size();
            encoded.dataBytes.insert(encoded.dataBytes.end(), g.bytes.begin(), g.bytes.end());
            while (encoded.dataBytes.size() < meta.sectionOffset + size) {
                encoded.dataBytes.push_back(0u);
            }
            for (const X64DataReloc& dr : g.relocations) {
                encoded.dataRelocations.push_back(X64DataRelocEntry {
                    meta.sectionOffset + dr.offset,
                    dr.symbolName,
                    dr.addend });
            }
        } else if (g.section == X64Section::Bss) {
            encoded.bssSizeBytes = (encoded.bssSizeBytes + align - 1u) & ~(align - 1u);
            meta.sectionOffset = encoded.bssSizeBytes;
            encoded.bssSizeBytes += size;
        } else if (g.section == X64Section::TData) {
            padBufferTo(encoded.tdataBytes, align);
            meta.sectionOffset = encoded.tdataBytes.size();
            encoded.tdataBytes.insert(encoded.tdataBytes.end(), g.bytes.begin(), g.bytes.end());
            while (encoded.tdataBytes.size() < meta.sectionOffset + size) {
                encoded.tdataBytes.push_back(0u);
            }
        } else if (g.section == X64Section::TBss) {
            encoded.tbssSizeBytes = (encoded.tbssSizeBytes + align - 1u) & ~(align - 1u);
            meta.sectionOffset = encoded.tbssSizeBytes;
            encoded.tbssSizeBytes += size;
        }
        encoded.globals.push_back(std::move(meta));
    }

    auto encodeInstList = [&](
                              const std::vector<X64Instruction>& insts,
                              std::vector<uint8_t>& out,
                              std::unordered_map<std::string, uint64_t>& lblMap,
                              std::vector<PendingFixup>& fixupList) {
        for (const X64Instruction& inst : insts) {
            const bool is64 = (inst.width == X64Width::Bits64);
            const bool is16 = (inst.width == X64Width::Bits16);
            const bool is8 = (inst.width == X64Width::Bits8);

            switch (inst.mnemonic) {
            case X64Mnemonic::Label:
                lblMap[inst.dst.symbol] = out.size();
                break;
            case X64Mnemonic::Push:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(static_cast<uint8_t>(0x50u + regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Pop:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(static_cast<uint8_t>(0x58u + regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Ret:
                out.push_back(0xC3u);
                break;
            case X64Mnemonic::Cdq:
                out.push_back(0x99u);
                break;
            case X64Mnemonic::Cqo:
                out.push_back(0x48u);
                out.push_back(0x99u);
                break;
            case X64Mnemonic::Mov:
                if (inst.dst.kind == X64OperandKind::Register && inst.src.kind == X64OperandKind::Register) {
                    emitRex(out, is64, isExt(inst.src.reg), false, isExt(inst.dst.reg));
                    out.push_back(0x89u);
                    out.push_back(makeModRM(3, regCode(inst.src.reg), regCode(inst.dst.reg)));
                } else if (inst.dst.kind == X64OperandKind::Register && inst.src.kind == X64OperandKind::Immediate) {
                    const int64_t imm = inst.src.imm;
                    const bool fits32 = imm >= std::numeric_limits<int32_t>::min() && imm <= std::numeric_limits<int32_t>::max();
                    if (is64 && fits32) {
                        emitRex(out, true, false, false, isExt(inst.dst.reg));
                        out.push_back(0xC7u);
                        out.push_back(makeModRM(3, 0, regCode(inst.dst.reg)));
                        appendLE<int32_t>(out, static_cast<int32_t>(imm));
                    } else if (is64) {
                        emitRex(out, true, false, false, isExt(inst.dst.reg));
                        out.push_back(static_cast<uint8_t>(0xB8u + regCode(inst.dst.reg)));
                        appendLE<int64_t>(out, imm);
                    } else {
                        emitRex(out, false, false, false, isExt(inst.dst.reg));
                        out.push_back(static_cast<uint8_t>(0xB8u + regCode(inst.dst.reg)));
                        appendLE<int32_t>(out, static_cast<int32_t>(imm));
                    }
                } else if (inst.dst.kind == X64OperandKind::Register && inst.src.kind == X64OperandKind::Memory) {
                    if (is8) {
                        emitRex(out, false, isExt(inst.dst.reg), false, isExt(inst.src.reg), needsByteRex(inst.dst.reg));
                        out.push_back(0x8Au);
                    } else {
                        if (is16) {
                            out.push_back(0x66u);
                        }
                        emitRex(out, is64, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                        out.push_back(0x8Bu);
                    }
                    emitMemModRM(out, regCode(inst.dst.reg), inst.src.reg, inst.src.imm);
                } else if (inst.dst.kind == X64OperandKind::Memory && inst.src.kind == X64OperandKind::Register) {
                    if (is8) {
                        emitRex(out, false, isExt(inst.src.reg), false, isExt(inst.dst.reg), needsByteRex(inst.src.reg));
                        out.push_back(0x88u);
                    } else {
                        if (is16) {
                            out.push_back(0x66u);
                        }
                        emitRex(out, is64, isExt(inst.src.reg), false, isExt(inst.dst.reg));
                        out.push_back(0x89u);
                    }
                    emitMemModRM(out, regCode(inst.src.reg), inst.dst.reg, inst.dst.imm);
                } else {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Unsupported Mov operand form");
                }
                break;
            case X64Mnemonic::Lea:
                emitRex(out, true, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                out.push_back(0x8Du);
                emitMemModRM(out, regCode(inst.dst.reg), inst.src.reg, inst.src.imm);
                break;
            case X64Mnemonic::LeaRip:
                // [Intel SDM Vol. 2A §2.1.5] RIP-relative disp32 encoding: Mod=00, R/M=101 (0x8B for GOTPCREL).
                emitRex(out, true, isExt(inst.dst.reg), false, false);
                out.push_back(inst.relocKind == RelocationKind::GotPcRel ? 0x8Bu : 0x8Du);
                out.push_back(makeModRM(0, regCode(inst.dst.reg), 5u));
                fixupList.push_back(PendingFixup { out.size(), inst.src.symbol, false, inst.relocKind });
                appendLE<int32_t>(out, 0);
                break;
            case X64Mnemonic::LeaLabelRip:
                emitRex(out, true, isExt(inst.dst.reg), false, false);
                out.push_back(0x8Du);
                out.push_back(makeModRM(0, regCode(inst.dst.reg), 5u));
                fixupList.push_back(PendingFixup { out.size(), inst.src.symbol, true, RelocationKind::None });
                appendLE<int32_t>(out, 0);
                break;
            case X64Mnemonic::Movsxd:
                emitRex(out, true, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                out.push_back(0x63u);
                out.push_back(makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Movzx8To64:
                emitRex(out, true, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(0xB6u);
                out.push_back(makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Movzx16To64:
                emitRex(out, true, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(0xB7u);
                out.push_back(makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Movsx8To64:
                emitRex(out, true, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(0xBEu);
                out.push_back(makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Movsx16To64:
                emitRex(out, true, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(0xBFu);
                out.push_back(makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Add:
            case X64Mnemonic::Sub:
            case X64Mnemonic::And:
            case X64Mnemonic::Or:
            case X64Mnemonic::Xor:
            case X64Mnemonic::Cmp: {
                uint8_t regOpcode = 0x01u;
                uint8_t immSlash = 0;
                if (inst.mnemonic == X64Mnemonic::Sub) {
                    regOpcode = 0x29u;
                    immSlash = 5;
                } else if (inst.mnemonic == X64Mnemonic::And) {
                    regOpcode = 0x21u;
                    immSlash = 4;
                } else if (inst.mnemonic == X64Mnemonic::Or) {
                    regOpcode = 0x09u;
                    immSlash = 1;
                } else if (inst.mnemonic == X64Mnemonic::Xor) {
                    regOpcode = 0x31u;
                    immSlash = 6;
                } else if (inst.mnemonic == X64Mnemonic::Cmp) {
                    regOpcode = 0x39u;
                    immSlash = 7;
                }

                if (inst.src.kind == X64OperandKind::Register) {
                    emitRex(out, is64, isExt(inst.src.reg), false, isExt(inst.dst.reg));
                    out.push_back(regOpcode);
                    out.push_back(makeModRM(3, regCode(inst.src.reg), regCode(inst.dst.reg)));
                } else {
                    emitRex(out, is64, false, false, isExt(inst.dst.reg));
                    if (inst.src.imm >= -128 && inst.src.imm <= 127) {
                        out.push_back(0x83u);
                        out.push_back(makeModRM(3, immSlash, regCode(inst.dst.reg)));
                        out.push_back(static_cast<uint8_t>(static_cast<int8_t>(inst.src.imm)));
                    } else {
                        out.push_back(0x81u);
                        out.push_back(makeModRM(3, immSlash, regCode(inst.dst.reg)));
                        appendLE<int32_t>(out, static_cast<int32_t>(inst.src.imm));
                    }
                }
                break;
            }
            case X64Mnemonic::Imul:
                emitRex(out, is64, isExt(inst.dst.reg), false, isExt(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(0xAFu);
                out.push_back(makeModRM(3, regCode(inst.dst.reg), regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Idiv:
                emitRex(out, is64, false, false, isExt(inst.dst.reg));
                out.push_back(0xF7u);
                out.push_back(makeModRM(3, 7, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Div:
                emitRex(out, is64, false, false, isExt(inst.dst.reg));
                out.push_back(0xF7u);
                out.push_back(makeModRM(3, 6, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Not:
                emitRex(out, is64, false, false, isExt(inst.dst.reg));
                out.push_back(0xF7u);
                out.push_back(makeModRM(3, 2, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Neg:
                emitRex(out, is64, false, false, isExt(inst.dst.reg));
                out.push_back(0xF7u);
                out.push_back(makeModRM(3, 3, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::ShlCl:
                emitRex(out, is64, false, false, isExt(inst.dst.reg));
                out.push_back(0xD3u);
                out.push_back(makeModRM(3, 4, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::SarCl:
                emitRex(out, is64, false, false, isExt(inst.dst.reg));
                out.push_back(0xD3u);
                out.push_back(makeModRM(3, 7, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::ShrCl:
                emitRex(out, is64, false, false, isExt(inst.dst.reg));
                out.push_back(0xD3u);
                out.push_back(makeModRM(3, 5, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Test:
                emitRex(out, is64, isExt(inst.src.reg), false, isExt(inst.dst.reg));
                out.push_back(0x85u);
                out.push_back(makeModRM(3, regCode(inst.src.reg), regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Setcc:
                emitRex(out, false, false, false, isExt(inst.dst.reg), needsByteRex(inst.dst.reg));
                out.push_back(0x0Fu);
                out.push_back(static_cast<uint8_t>(0x90u + condCode(inst.condition)));
                out.push_back(makeModRM(3, 0, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::Jmp:
                out.push_back(0xE9u);
                fixupList.push_back(PendingFixup { out.size(), inst.dst.symbol, true, RelocationKind::None });
                appendLE<int32_t>(out, 0);
                break;
            case X64Mnemonic::Jcc:
                out.push_back(0x0Fu);
                out.push_back(static_cast<uint8_t>(0x80u + condCode(inst.condition)));
                fixupList.push_back(PendingFixup { out.size(), inst.dst.symbol, true, RelocationKind::None });
                appendLE<int32_t>(out, 0);
                break;
            case X64Mnemonic::Call:
                out.push_back(0xE8u);
                fixupList.push_back(PendingFixup { out.size(), inst.dst.symbol, false, inst.relocKind });
                appendLE<int32_t>(out, 0);
                break;
            case X64Mnemonic::CallReg:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0xFFu);
                out.push_back(makeModRM(3, 2, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::JmpReg:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0xFFu);
                out.push_back(makeModRM(3, 4, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::OutDxAl:
                out.push_back(0xEEu);
                break;
            case X64Mnemonic::OutDxAx:
                out.push_back(0x66u);
                out.push_back(0xEFu);
                break;
            case X64Mnemonic::OutDxEax:
                out.push_back(0xEFu);
                break;
            case X64Mnemonic::InAlDx:
                out.push_back(0xECu);
                break;
            case X64Mnemonic::InAxDx:
                out.push_back(0x66u);
                out.push_back(0xEDu);
                break;
            case X64Mnemonic::InEaxDx:
                out.push_back(0xEDu);
                break;
            case X64Mnemonic::MovFromCr:
                emitRex(out, false, inst.crIndex >= 8u, false, isExt(inst.dst.reg));
                out.push_back(0x0Fu);
                out.push_back(0x20u);
                out.push_back(makeModRM(3, inst.crIndex & 7u, regCode(inst.dst.reg)));
                break;
            case X64Mnemonic::MovToCr:
                emitRex(out, false, inst.crIndex >= 8u, false, isExt(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(0x22u);
                out.push_back(makeModRM(3, inst.crIndex & 7u, regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Rdmsr:
                out.push_back(0x0Fu);
                out.push_back(0x32u);
                break;
            case X64Mnemonic::Wrmsr:
                out.push_back(0x0Fu);
                out.push_back(0x30u);
                break;
            case X64Mnemonic::Lgdt:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0x0Fu);
                out.push_back(0x01u);
                emitMemModRM(out, 2u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Lidt:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0x0Fu);
                out.push_back(0x01u);
                emitMemModRM(out, 3u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Sgdt:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0x0Fu);
                out.push_back(0x01u);
                emitMemModRM(out, 0u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Sidt:
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0x0Fu);
                out.push_back(0x01u);
                emitMemModRM(out, 1u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Cli:
                out.push_back(0xFAu);
                break;
            case X64Mnemonic::Sti:
                out.push_back(0xFBu);
                break;
            case X64Mnemonic::Hlt:
                out.push_back(0xF4u);
                break;
            case X64Mnemonic::Nop:
                out.push_back(0x90u);
                break;
            case X64Mnemonic::Pause:
                out.push_back(0xF3u);
                out.push_back(0x90u);
                break;
            case X64Mnemonic::Mfence:
                out.push_back(0x0Fu);
                out.push_back(0xAEu);
                out.push_back(0xF0u);
                break;
            case X64Mnemonic::Lfence:
                out.push_back(0x0Fu);
                out.push_back(0xAEu);
                out.push_back(0xE8u);
                break;
            case X64Mnemonic::Sfence:
                out.push_back(0x0Fu);
                out.push_back(0xAEu);
                out.push_back(0xF8u);
                break;
            case X64Mnemonic::LockCmpxchg:
                // [Intel SDM Vol. 2A] LOCK CMPXCHG [mem], reg: F0 [REX] 0F B0/B1 ModR/M.
                out.push_back(0xF0u);
                if (is16) {
                    out.push_back(0x66u);
                }
                emitRex(out, is64, isExt(inst.src.reg), false, isExt(inst.dst.reg), is8 && needsByteRex(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(is8 ? 0xB0u : 0xB1u);
                emitMemModRM(out, regCode(inst.src.reg), inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::LockCmpxchg16b:
                // [Intel SDM Vol. 2A] LOCK CMPXCHG16B m128: F0 REX.W 0F C7 /1.
                out.push_back(0xF0u);
                emitRex(out, true, false, false, isExt(inst.dst.reg));
                out.push_back(0x0Fu);
                out.push_back(0xC7u);
                emitMemModRM(out, 1u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::LockXadd:
                // [Intel SDM Vol. 2A] LOCK XADD [mem], reg: F0 [REX] 0F C0/C1 ModR/M.
                out.push_back(0xF0u);
                if (is16) {
                    out.push_back(0x66u);
                }
                emitRex(out, is64, isExt(inst.src.reg), false, isExt(inst.dst.reg), is8 && needsByteRex(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(is8 ? 0xC0u : 0xC1u);
                emitMemModRM(out, regCode(inst.src.reg), inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Xchg:
                // [Intel SDM Vol. 2B] XCHG [mem], reg: [REX] 86/87 ModR/M.
                if (is16) {
                    out.push_back(0x66u);
                }
                emitRex(out, is64, isExt(inst.src.reg), false, isExt(inst.dst.reg), is8 && needsByteRex(inst.src.reg));
                out.push_back(is8 ? 0x86u : 0x87u);
                emitMemModRM(out, regCode(inst.src.reg), inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::MovFsBase:
                // [SysV AMD64 TLS] Load FS:0 thread pointer: 64 REX.W 8B ModRM(00, dst, 100) SIB(0x25) disp32(0).
                out.push_back(0x64u);
                emitRex(out, true, isExt(inst.dst.reg), false, false);
                out.push_back(0x8Bu);
                out.push_back(makeModRM(0u, regCode(inst.dst.reg), 4u));
                out.push_back(0x25u);
                appendLE<int32_t>(out, 0);
                break;
            case X64Mnemonic::AddTpoff32:
                // [SysV AMD64 TLS] Local-exec TPOFF32: REX.W 8D ModRM(10, dst, dst) [disp32].
                emitRex(out, true, isExt(inst.dst.reg), false, isExt(inst.dst.reg));
                out.push_back(0x8Du);
                out.push_back(makeModRM(2u, regCode(inst.dst.reg), regCode(inst.dst.reg)));
                if (regCode(inst.dst.reg) == 4u) {
                    out.push_back(0x24u);
                }
                fixupList.push_back(PendingFixup { out.size(), inst.src.symbol, false, RelocationKind::Tpoff32 });
                appendLE<int32_t>(out, 0);
                break;
            case X64Mnemonic::Fld80:
                // [Intel SDM Vol. 2A] FLD m80fp: DB /5.
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0xDBu);
                emitMemModRM(out, 5u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Fstp80:
                // [Intel SDM Vol. 2A] FSTP m80fp: DB /7.
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0xDBu);
                emitMemModRM(out, 7u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Fild64:
                // [Intel SDM Vol. 2A] FILD m64int: DF /5.
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0xDFu);
                emitMemModRM(out, 5u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Fistp64:
                // [Intel SDM Vol. 2A] FISTP m64int: DF /7.
                emitRex(out, false, false, false, isExt(inst.dst.reg));
                out.push_back(0xDFu);
                emitMemModRM(out, 7u, inst.dst.reg, inst.dst.imm);
                break;
            case X64Mnemonic::Faddp:
                out.push_back(0xDEu);
                out.push_back(0xC1u);
                break;
            case X64Mnemonic::Fsubp:
                out.push_back(0xDEu);
                out.push_back(0xE9u);
                break;
            case X64Mnemonic::Fmulp:
                out.push_back(0xDEu);
                out.push_back(0xC9u);
                break;
            case X64Mnemonic::Fdivp:
                out.push_back(0xDEu);
                out.push_back(0xF9u);
                break;
            case X64Mnemonic::Fchs:
                out.push_back(0xD9u);
                out.push_back(0xE0u);
                break;
            case X64Mnemonic::Fucomip:
                out.push_back(0xDFu);
                out.push_back(0xE9u);
                break;
            case X64Mnemonic::Cpuid:
                out.push_back(0x0Fu);
                out.push_back(0xA2u);
                break;
            case X64Mnemonic::Rdtsc:
                out.push_back(0x0Fu);
                out.push_back(0x31u);
                break;
            case X64Mnemonic::Syscall:
                out.push_back(0x0Fu);
                out.push_back(0x05u);
                break;
            case X64Mnemonic::Movss:
            case X64Mnemonic::Movsd: {
                // [Intel SDM Vol. 2B] Scalar SSE2 moves: F3/F2 [REX] 0F 10 (load/reg) or 11 (store).
                out.push_back(inst.mnemonic == X64Mnemonic::Movss ? 0xF3u : 0xF2u);
                if (inst.dst.kind == X64OperandKind::XmmRegister && inst.src.kind == X64OperandKind::XmmRegister) {
                    emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                    out.push_back(0x0Fu);
                    out.push_back(0x10u);
                    out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                } else if (inst.dst.kind == X64OperandKind::XmmRegister && inst.src.kind == X64OperandKind::Memory) {
                    emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isExt(inst.src.reg));
                    out.push_back(0x0Fu);
                    out.push_back(0x10u);
                    emitMemModRM(out, xmmCode(inst.dst.xmmReg), inst.src.reg, inst.src.imm);
                } else if (inst.dst.kind == X64OperandKind::Memory && inst.src.kind == X64OperandKind::XmmRegister) {
                    emitRex(out, false, isXmmExt(inst.src.xmmReg), false, isExt(inst.dst.reg));
                    out.push_back(0x0Fu);
                    out.push_back(0x11u);
                    emitMemModRM(out, xmmCode(inst.src.xmmReg), inst.dst.reg, inst.dst.imm);
                } else {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Unsupported scalar SSE move operand form");
                }
                break;
            }
            case X64Mnemonic::MovqXmmGpr:
            case X64Mnemonic::MovdXmmGpr: {
                const bool w64 = (inst.mnemonic == X64Mnemonic::MovqXmmGpr);
                out.push_back(0x66u);
                if (inst.dst.kind == X64OperandKind::XmmRegister && inst.src.kind == X64OperandKind::Register) {
                    emitRex(out, w64, isXmmExt(inst.dst.xmmReg), false, isExt(inst.src.reg));
                    out.push_back(0x0Fu);
                    out.push_back(0x6Eu);
                    out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), regCode(inst.src.reg)));
                } else if (inst.dst.kind == X64OperandKind::Register && inst.src.kind == X64OperandKind::XmmRegister) {
                    emitRex(out, w64, isXmmExt(inst.src.xmmReg), false, isExt(inst.dst.reg));
                    out.push_back(0x0Fu);
                    out.push_back(0x7Eu);
                    out.push_back(makeModRM(3, xmmCode(inst.src.xmmReg), regCode(inst.dst.reg)));
                }
                break;
            }
            case X64Mnemonic::Addss:
            case X64Mnemonic::Subss:
            case X64Mnemonic::Mulss:
            case X64Mnemonic::Divss:
            case X64Mnemonic::Addsd:
            case X64Mnemonic::Subsd:
            case X64Mnemonic::Mulsd:
            case X64Mnemonic::Divsd: {
                const bool isSingle = (inst.mnemonic == X64Mnemonic::Addss || inst.mnemonic == X64Mnemonic::Subss
                    || inst.mnemonic == X64Mnemonic::Mulss || inst.mnemonic == X64Mnemonic::Divss);
                uint8_t op = 0x58u;
                if (inst.mnemonic == X64Mnemonic::Subss || inst.mnemonic == X64Mnemonic::Subsd) {
                    op = 0x5Cu;
                } else if (inst.mnemonic == X64Mnemonic::Mulss || inst.mnemonic == X64Mnemonic::Mulsd) {
                    op = 0x59u;
                } else if (inst.mnemonic == X64Mnemonic::Divss || inst.mnemonic == X64Mnemonic::Divsd) {
                    op = 0x5Eu;
                }
                out.push_back(isSingle ? 0xF3u : 0xF2u);
                emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(op);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                break;
            }
            case X64Mnemonic::Xorps:
                emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(0x57u);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                break;
            case X64Mnemonic::Xorpd:
                out.push_back(0x66u);
                emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(0x57u);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                break;
            case X64Mnemonic::Ucomiss:
                emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(0x2Eu);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                break;
            case X64Mnemonic::Ucomisd:
                out.push_back(0x66u);
                emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(0x2Eu);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                break;
            case X64Mnemonic::Cvtsi2ss:
            case X64Mnemonic::Cvtsi2sd:
                out.push_back(inst.mnemonic == X64Mnemonic::Cvtsi2ss ? 0xF3u : 0xF2u);
                emitRex(out, is64, isXmmExt(inst.dst.xmmReg), false, isExt(inst.src.reg));
                out.push_back(0x0Fu);
                out.push_back(0x2Au);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), regCode(inst.src.reg)));
                break;
            case X64Mnemonic::Cvttss2si:
            case X64Mnemonic::Cvttsd2si:
                out.push_back(inst.mnemonic == X64Mnemonic::Cvttss2si ? 0xF3u : 0xF2u);
                emitRex(out, is64, isExt(inst.dst.reg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(0x2Cu);
                out.push_back(makeModRM(3, regCode(inst.dst.reg), xmmCode(inst.src.xmmReg)));
                break;
            case X64Mnemonic::Cvtss2sd:
                out.push_back(0xF3u);
                emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(0x5Au);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                break;
            case X64Mnemonic::Cvtsd2ss:
                out.push_back(0xF2u);
                emitRex(out, false, isXmmExt(inst.dst.xmmReg), false, isXmmExt(inst.src.xmmReg));
                out.push_back(0x0Fu);
                out.push_back(0x5Au);
                out.push_back(makeModRM(3, xmmCode(inst.dst.xmmReg), xmmCode(inst.src.xmmReg)));
                break;
            case X64Mnemonic::Pushfq:
                // [Intel SDM Vol. 2] PUSHFQ: 9C.
                out.push_back(0x9Cu);
                break;
            case X64Mnemonic::Int3:
                // [Intel SDM Vol. 2] INT3: CC.
                out.push_back(0xCCu);
                break;
            case X64Mnemonic::Cld:
                // [Intel SDM Vol. 2] CLD: FC.
                out.push_back(0xFCu);
                break;
            case X64Mnemonic::RepMovsq:
                // [Intel SDM Vol. 2] REP MOVSQ: F3 48 A5.
                out.push_back(0xF3u);
                out.push_back(0x48u);
                out.push_back(0xA5u);
                break;
            case X64Mnemonic::RepMovsb:
                // [Intel SDM Vol. 2] REP MOVSB: F3 A4.
                out.push_back(0xF3u);
                out.push_back(0xA4u);
                break;
            case X64Mnemonic::RepStosq:
                // [Intel SDM Vol. 2] REP STOSQ: F3 48 AB.
                out.push_back(0xF3u);
                out.push_back(0x48u);
                out.push_back(0xABu);
                break;
            case X64Mnemonic::RepStosb:
                // [Intel SDM Vol. 2] REP STOSB: F3 AA.
                out.push_back(0xF3u);
                out.push_back(0xAAu);
                break;
            case X64Mnemonic::Xgetbv:
                // [Intel SDM Vol. 2] XGETBV: 0F 01 D0.
                out.push_back(0x0Fu);
                out.push_back(0x01u);
                out.push_back(0xD0u);
                break;
            case X64Mnemonic::Xsetbv:
                // [Intel SDM Vol. 2] XSETBV: 0F 01 D1.
                out.push_back(0x0Fu);
                out.push_back(0x01u);
                out.push_back(0xD1u);
                break;
            case X64Mnemonic::MovFromFs0:
                // [SysV AMD64 ABI] mov rax, fs:0 -> 64 48 8B 04 25 00 00 00 00.
                out.push_back(0x64u);
                out.push_back(0x48u);
                out.push_back(0x8Bu);
                out.push_back(0x04u);
                out.push_back(0x25u);
                out.push_back(0x00u);
                out.push_back(0x00u);
                out.push_back(0x00u);
                out.push_back(0x00u);
                break;
            case X64Mnemonic::Fninit:
                // [Intel SDM Vol. 2] FNINIT: DB E3.
                out.push_back(0xDBu);
                out.push_back(0xE3u);
                break;
            case X64Mnemonic::Fnclex:
                // [Intel SDM Vol. 2] FNCLEX: DB E2.
                out.push_back(0xDBu);
                out.push_back(0xE2u);
                break;
            case X64Mnemonic::Invlpg:
                // [Intel SDM Vol. 2] INVLPG [rax]: 0F 01 38.
                out.push_back(0x0Fu);
                out.push_back(0x01u);
                out.push_back(0x38u);
                break;
            case X64Mnemonic::Fxsave:
                // [Intel SDM Vol. 2] FXSAVE [rax]: 0F AE 00.
                out.push_back(0x0Fu);
                out.push_back(0xAEu);
                out.push_back(0x00u);
                break;
            case X64Mnemonic::Fxrstor:
                // [Intel SDM Vol. 2] FXRSTOR [rax]: 0F AE 08.
                out.push_back(0x0Fu);
                out.push_back(0xAEu);
                out.push_back(0x08u);
                break;
            case X64Mnemonic::Ldmxcsr:
                // [Intel SDM Vol. 2] LDMXCSR [rax]: 0F AE 10.
                out.push_back(0x0Fu);
                out.push_back(0xAEu);
                out.push_back(0x10u);
                break;
            case X64Mnemonic::Stmxcsr:
                // [Intel SDM Vol. 2] STMXCSR [rax]: 0F AE 18.
                out.push_back(0x0Fu);
                out.push_back(0xAEu);
                out.push_back(0x18u);
                break;
            case X64Mnemonic::Fldenv:
                // [Intel SDM Vol. 2] FLDENV [rax]: D9 20.
                out.push_back(0xD9u);
                out.push_back(0x20u);
                break;
            case X64Mnemonic::Fldcw:
                // [Intel SDM Vol. 2] FLDCW [rax]: D9 28.
                out.push_back(0xD9u);
                out.push_back(0x28u);
                break;
            case X64Mnemonic::Fnstenv:
                // [Intel SDM Vol. 2] FNSTENV [rax]: D9 30.
                out.push_back(0xD9u);
                out.push_back(0x30u);
                break;
            case X64Mnemonic::Fnstcw:
                // [Intel SDM Vol. 2] FNSTCW [rax]: D9 38.
                out.push_back(0xD9u);
                out.push_back(0x38u);
                break;
            case X64Mnemonic::FnstswMem:
                // [Intel SDM Vol. 2] FNSTSW [rax]: DD 38.
                out.push_back(0xDDu);
                out.push_back(0x38u);
                break;
            case X64Mnemonic::Fld64:
                // [Intel SDM Vol. 2] FLD m64fp: DD /0 ([rax]=00, [rcx]=01).
                out.push_back(0xDDu);
                out.push_back(inst.dst.reg == X64Register::RCX ? 0x01u : 0x00u);
                break;
            case X64Mnemonic::Fstp64:
                // [Intel SDM Vol. 2] FSTP m64fp [rax]: DD 18.
                out.push_back(0xDDu);
                out.push_back(0x18u);
                break;
            case X64Mnemonic::Fistpll:
                // [Intel SDM Vol. 2] FISTP m64int [rax]: DF 38.
                out.push_back(0xDFu);
                out.push_back(0x38u);
                break;
            case X64Mnemonic::Sqrtsd:
                // [Intel SDM Vol. 2] SQRTSD xmm0, xmm0: F2 0F 51 C0.
                out.push_back(0xF2u);
                out.push_back(0x0Fu);
                out.push_back(0x51u);
                out.push_back(0xC0u);
                break;
            case X64Mnemonic::Sqrtss:
                // [Intel SDM Vol. 2] SQRTSS xmm0, xmm0: F3 0F 51 C0.
                out.push_back(0xF3u);
                out.push_back(0x0Fu);
                out.push_back(0x51u);
                out.push_back(0xC0u);
                break;
            case X64Mnemonic::Fsqrt:
                out.push_back(0xD9u);
                out.push_back(0xFAu);
                break;
            case X64Mnemonic::Fpatan:
                out.push_back(0xD9u);
                out.push_back(0xF3u);
                break;
            case X64Mnemonic::F2xm1:
                out.push_back(0xD9u);
                out.push_back(0xF0u);
                break;
            case X64Mnemonic::Fyl2x:
                out.push_back(0xD9u);
                out.push_back(0xF1u);
                break;
            case X64Mnemonic::Fyl2xp1:
                out.push_back(0xD9u);
                out.push_back(0xF9u);
                break;
            case X64Mnemonic::Frndint:
                out.push_back(0xD9u);
                out.push_back(0xFCu);
                break;
            case X64Mnemonic::FpremLoop:
                // [Intel SDM Vol. 2] 1: fprem; fnstsw ax; test ah, 4; jnz 1b.
                out.insert(out.end(), { 0xD9u, 0xF8u, 0xDFu, 0xE0u, 0xF6u, 0xC4u, 0x04u, 0x75u, 0xF7u });
                break;
            case X64Mnemonic::Fprem1Loop:
                // [Intel SDM Vol. 2] 1: fprem1; fnstsw ax; test ah, 4; jnz 1b.
                out.insert(out.end(), { 0xD9u, 0xF5u, 0xDFu, 0xE0u, 0xF6u, 0xC4u, 0x04u, 0x75u, 0xF7u });
                break;
            case X64Mnemonic::FstpSt1:
                // [Intel SDM Vol. 2] FSTP ST(1): DD D9.
                out.push_back(0xDDu);
                out.push_back(0xD9u);
                break;
            }
        }
    };

    for (const X64Function& fn : mir.functions) {
        if (!fn.hasBody) {
            EncodedFunction fnMeta;
            fnMeta.symbolName = fn.symbolName;
            fnMeta.hasBody = false;
            fnMeta.isWeak = fn.isWeak;
            encoded.functions.push_back(std::move(fnMeta));
            continue;
        }
        if (!fn.comdatGroup.empty() || (mir.functionSections && fn.symbolName != "__centurion_global_init")) {
            EncodedComdatSection cs;
            cs.groupSymbol = fn.symbolName;
            cs.sectionName = ".text." + fn.symbolName;
            cs.section = X64Section::Text;
            cs.isWeak = fn.isWeak;
            cs.isComdat = !fn.comdatGroup.empty();
            cs.isLocal = fn.isLocal;
            cs.alignBytes = 16u;
            std::unordered_map<std::string, uint64_t> localLbls;
            std::vector<PendingFixup> localFixups;
            encodeInstList(fn.instructions, cs.bytes, localLbls, localFixups);
            cs.byteSize = cs.bytes.size();
            for (const X64CallSite& xcs : fn.callSites) {
                const auto sbIt = localLbls.find(xcs.startLabel);
                const auto seIt = localLbls.find(xcs.endLabel);
                if (sbIt == localLbls.end() || seIt == localLbls.end()) {
                    continue;
                }
                uint64_t lpad = 0u;
                if (!xcs.landingPadLabel.empty()) {
                    const auto lpIt = localLbls.find(xcs.landingPadLabel);
                    if (lpIt == localLbls.end()) {
                        continue;
                    }
                    lpad = lpIt->second;
                }
                EncodedCallSite ecs;
                ecs.csStart = sbIt->second;
                ecs.csLength = seIt->second - sbIt->second;
                ecs.csLandingPad = lpad;
                ecs.actions = xcs.actions;
                for (const X64CatchAction& act : xcs.actions) {
                    if (!act.isCleanup && act.ttypeIndex > 0u) {
                        if (cs.lsda.typeTable.size() < act.ttypeIndex) {
                            cs.lsda.typeTable.resize(act.ttypeIndex);
                        }
                        cs.lsda.typeTable[act.ttypeIndex - 1u] = act.rttiSym;
                    }
                }
                cs.lsda.callSites.push_back(std::move(ecs));
            }
            std::sort(cs.lsda.callSites.begin(), cs.lsda.callSites.end(), [](const EncodedCallSite& a, const EncodedCallSite& b) {
                return a.csStart < b.csStart;
            });
            for (const PendingFixup& fixup : localFixups) {
                if (fixup.isLocalLabel) {
                    const auto it = localLbls.find(fixup.target);
                    if (it == localLbls.end()) {
                        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Undefined MIR branch label");
                        continue;
                    }
                    const int64_t rel = static_cast<int64_t>(it->second) - static_cast<int64_t>(fixup.rel32Offset + 4);
                    patchLE32(cs.bytes, fixup.rel32Offset, static_cast<int32_t>(rel));
                } else {
                    const int64_t relAddend = (fixup.relocKind == RelocationKind::Tpoff32) ? 0 : -4;
                    cs.textRelocations.push_back(X64Relocation {
                        fixup.rel32Offset,
                        fixup.target,
                        fixup.relocKind,
                        relAddend });
                }
            }
            encoded.comdatSections.push_back(std::move(cs));
            continue;
        }

        EncodedFunction fnMeta;
        fnMeta.symbolName = fn.symbolName;
        fnMeta.hasBody = true;
        fnMeta.isLocal = fn.isLocal;
        while ((encoded.textBytes.size() % 16u) != 0) {
            encoded.textBytes.push_back(0x90u);
        }
        const uint64_t fnStart = encoded.textBytes.size();
        fnMeta.textOffset = fnStart;
        encoded.symbolOffsets[fn.symbolName] = fnStart;
        encodeInstList(fn.instructions, encoded.textBytes, labelOffsets, fixups);
        fnMeta.byteSize = encoded.textBytes.size() - fnStart;
        for (const X64CallSite& xcs : fn.callSites) {
            const auto sbIt = labelOffsets.find(xcs.startLabel);
            const auto seIt = labelOffsets.find(xcs.endLabel);
            if (sbIt == labelOffsets.end() || seIt == labelOffsets.end()) {
                continue;
            }
            uint64_t lpad = 0u;
            if (!xcs.landingPadLabel.empty()) {
                const auto lpIt = labelOffsets.find(xcs.landingPadLabel);
                if (lpIt == labelOffsets.end()) {
                    continue;
                }
                lpad = lpIt->second - fnStart;
            }
            EncodedCallSite ecs;
            ecs.csStart = sbIt->second - fnStart;
            ecs.csLength = seIt->second - sbIt->second;
            ecs.csLandingPad = lpad;
            ecs.actions = xcs.actions;
            for (const X64CatchAction& act : xcs.actions) {
                if (!act.isCleanup && act.ttypeIndex > 0u) {
                    if (fnMeta.lsda.typeTable.size() < act.ttypeIndex) {
                        fnMeta.lsda.typeTable.resize(act.ttypeIndex);
                    }
                    fnMeta.lsda.typeTable[act.ttypeIndex - 1u] = act.rttiSym;
                }
            }
            fnMeta.lsda.callSites.push_back(std::move(ecs));
        }
        std::sort(fnMeta.lsda.callSites.begin(), fnMeta.lsda.callSites.end(), [](const EncodedCallSite& a, const EncodedCallSite& b) {
            return a.csStart < b.csStart;
        });
        encoded.functions.push_back(std::move(fnMeta));
    }

    // Resolve internal branches and intra-module calls; record external relocations.
    for (const PendingFixup& fixup : fixups) {
        if (fixup.isLocalLabel) {
            const auto it = labelOffsets.find(fixup.target);
            if (it == labelOffsets.end()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Undefined MIR branch label");
                continue;
            }
            const int64_t rel = static_cast<int64_t>(it->second) - static_cast<int64_t>(fixup.rel32Offset + 4);
            patchLE32(encoded.textBytes, fixup.rel32Offset, static_cast<int32_t>(rel));
        } else {
            const auto symIt = encoded.symbolOffsets.find(fixup.target);
            if (symIt != encoded.symbolOffsets.end()
                && fixup.relocKind != RelocationKind::GotPcRel
                && fixup.relocKind != RelocationKind::Tpoff32) {
                const int64_t rel = static_cast<int64_t>(symIt->second) - static_cast<int64_t>(fixup.rel32Offset + 4);
                patchLE32(encoded.textBytes, fixup.rel32Offset, static_cast<int32_t>(rel));
            } else {
                const int64_t relAddend = (fixup.relocKind == RelocationKind::Tpoff32) ? 0 : -4;
                encoded.relocations.push_back(X64Relocation {
                    fixup.rel32Offset,
                    fixup.target,
                    fixup.relocKind,
                    relAddend });
            }
        }
    }

    return encoded;
}

} // namespace compiler
