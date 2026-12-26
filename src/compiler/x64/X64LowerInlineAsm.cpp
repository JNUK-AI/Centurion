/**
 * @file X64LowerInlineAsm.cpp
 * @brief x86-64 lowering for inline assembly templates and operand constraints.
 */
#include "X64MachineInternal.hpp"

#include <array>
#include <cctype>
#include <sstream>
#include <string>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Normalise an inline assembly template string to lowercase with collapsed spaces.
 * @param raw Raw inline assembly template string.
 * @return Lowercase trimmed template string.
 */
std::string normalizeAsmText(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    bool prevSpace = true;
    for (char c : raw) {
        if ((c == '\t') || (c == ' ') || (c == '\r')) {
            if (!prevSpace) {
                out.push_back(' ');
                prevSpace = true;
            }
        } else {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            prevSpace = ((c == '\n') || (c == ';'));
        }
    }
    while (!out.empty() && (out.back() == ' ')) {
        out.pop_back();
    }
    return out;
}

/**
 * @brief Parse a control register number from a normalised inline assembly snippet.
 * @param text Lowercase assembly snippet.
 * @return Control register index (0, 2, 3, 4, or 8).
 */
uint8_t parseCrIndex(const std::string& text)
{
    const size_t pos = text.find("cr");
    if ((pos != std::string::npos) && (pos + 2u < text.size())) {
        const char digit = text[pos + 2u];
        if ((digit >= '0') && (digit <= '8')) {
            return static_cast<uint8_t>(digit - '0');
        }
    }
    return 0u;
}

/**
 * @brief Map a GCC inline-asm register constraint string to an X64Register.
 * @param c Constraint string.
 * @return Selected X64Register.
 */
X64Register asmConstraintReg(const std::string& c)
{
    struct Entry {
        const char* pat;
        X64Register reg;
    };
    static const std::array<Entry, 9> kMap = { {
        { "r10", X64Register::R10 },
        { "r8", X64Register::R8 },
        { "r9", X64Register::R9 },
        { "D", X64Register::RDI },
        { "S", X64Register::RSI },
        { "a", X64Register::RAX },
        { "d", X64Register::RDX },
        { "c", X64Register::RCX },
        { "b", X64Register::R8 },
    } };
    for (const Entry& e : kMap) {
        if (c.find(e.pat) != std::string::npos) {
            return e.reg;
        }
    }
    return X64Register::RAX;
}

/**
 * @brief Mutable inline-asm lowering state across statements.
 */
struct AsmEmitState {
    LowerCtx& ctx;
    const compiler::ssa::SSAInstruction& inst;
    size_t outCount { 0 };
    uint64_t outStoreWidth { 8 };
    uint32_t directOutputMask { 0u };
    bool outWrittenDirectly { false };
    bool stopTemplate { false };

    AsmEmitState(LowerCtx& lowerCtx, const compiler::ssa::SSAInstruction& ssaInst, size_t count)
        : ctx(lowerCtx)
        , inst(ssaInst)
        , outCount(count)
    {
    }
};

/**
 * @brief Load a memory operand address into scratch and execute FLD64.
 * @param st Inline-asm emission state.
 * @param operandId SSA operand ID.
 * @param scratch Scratch GPR holding pointer.
 */
void loadMemInputToX87(AsmEmitState& st, uint32_t operandId, X64Register scratch)
{
    emitInst(st.ctx,
        X64Instruction { X64Mnemonic::Lea, X64Width::Bits64, {}, X64Operand::makeReg(scratch),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[operandId]), RelocationKind::None });
    emitInst(st.ctx,
        X64Instruction {
            X64Mnemonic::Fld64, X64Width::Bits64, {}, X64Operand::makeReg(scratch), {}, RelocationKind::None });
}

/**
 * @brief Emit exact-match operandless inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitSimpleExactAsm(AsmEmitState& st, const std::string& stmt)
{
    struct ExactEntry {
        const char* text;
        X64Mnemonic mnem;
        uint64_t storeWidth;
    };
    static const std::array<ExactEntry, 19> kTable = { {
        { "cli", X64Mnemonic::Cli, 0u },
        { "sti", X64Mnemonic::Sti, 0u },
        { "hlt", X64Mnemonic::Hlt, 0u },
        { "nop", X64Mnemonic::Nop, 0u },
        { "pause", X64Mnemonic::Pause, 0u },
        { "mfence", X64Mnemonic::Mfence, 0u },
        { "int3", X64Mnemonic::Int3, 0u },
        { "pushfq", X64Mnemonic::Pushfq, 0u },
        { "cld", X64Mnemonic::Cld, 0u },
        { "clts", X64Mnemonic::Clts, 0u },
        { "rep movsq", X64Mnemonic::RepMovsq, 0u },
        { "rep movsb", X64Mnemonic::RepMovsb, 0u },
        { "rep stosq", X64Mnemonic::RepStosq, 0u },
        { "rep stosb", X64Mnemonic::RepStosb, 0u },
        { "xgetbv", X64Mnemonic::Xgetbv, 4u },
        { "xsetbv", X64Mnemonic::Xsetbv, 0u },
        { "fninit", X64Mnemonic::Fninit, 0u },
        { "fnclex", X64Mnemonic::Fnclex, 0u },
        { "syscall", X64Mnemonic::Syscall, 0u },
    } };
    for (const ExactEntry& e : kTable) {
        if (stmt == e.text) {
            emitInst(st.ctx, X64Instruction { e.mnem, X64Width::Bits64, {}, {}, {}, RelocationKind::None });
            if (e.storeWidth != 0u) {
                st.outStoreWidth = e.storeWidth;
            }
            return true;
        }
    }
    return false;
}

/**
 * @brief Emit single-register-operand prefix-matched inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitPrefixUnaryAsm(AsmEmitState& st, const std::string& stmt)
{
    if ((stmt.rfind("popq", 0) == 0u) || (stmt.rfind("pop ", 0) == 0u)) {
        emitInst(st.ctx,
            X64Instruction { X64Mnemonic::Pop, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX), {},
                RelocationKind::None });
        st.outStoreWidth = 8u;
        return true;
    }
    struct UnaryEntry {
        const char* prefix;
        X64Mnemonic mnem;
        X64Width width;
    };
    static const std::array<UnaryEntry, 6> kTable = { {
        { "invlpg", X64Mnemonic::Invlpg, X64Width::Bits64 },
        { "ldmxcsr", X64Mnemonic::Ldmxcsr, X64Width::Bits32 },
        { "fxrstor64", X64Mnemonic::Fxrstor64, X64Width::Bits64 },
        { "fxrstor", X64Mnemonic::Fxrstor, X64Width::Bits64 },
        { "fldcw", X64Mnemonic::Fldcw, X64Width::Bits16 },
        { "fldenv", X64Mnemonic::Fldenv, X64Width::Bits64 },
    } };
    for (const UnaryEntry& e : kTable) {
        if (stmt.rfind(e.prefix, 0) == 0u) {
            emitInst(st.ctx,
                X64Instruction {
                    e.mnem, e.width, {}, X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
            return true;
        }
    }
    return false;
}

/**
 * @brief Emit memory-output FPU/MXCSR save inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitAsmFpuSave(AsmEmitState& st, const std::string& stmt)
{
    if (st.outCount == 0u) {
        return false;
    }
    struct SaveEntry {
        const char* prefix;
        X64Mnemonic mnem;
    };
    static const std::array<SaveEntry, 6> kTable = { {
        { "stmxcsr", X64Mnemonic::Stmxcsr },
        { "fxsave64", X64Mnemonic::Fxsave64 },
        { "fxsave", X64Mnemonic::Fxsave },
        { "fnstsw", X64Mnemonic::FnstswMem },
        { "fnstcw", X64Mnemonic::Fnstcw },
        { "fnstenv", X64Mnemonic::Fnstenv },
    } };
    for (const SaveEntry& e : kTable) {
        if (stmt.rfind(e.prefix, 0) == 0u) {
            emitInst(st.ctx,
                X64Instruction { X64Mnemonic::Mov, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                    X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[0]]),
                    RelocationKind::None });
            emitInst(st.ctx,
                X64Instruction {
                    e.mnem, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX), {}, RelocationKind::None });
            st.outWrittenDirectly = true;
            return true;
        }
    }
    return false;
}

/**
 * @brief Look up a unary x87 inline-asm mnemonic (fsqrt, f2xm1, frndint).
 * @param stmt Normalised statement text.
 * @param outMnem Receives matched mnemonic.
 * @return True if matched.
 */
bool lookupX87UnaryAsm(const std::string& stmt, X64Mnemonic& outMnem)
{
    if (stmt == "fsqrt") {
        outMnem = X64Mnemonic::Fsqrt;
        return true;
    }
    if (stmt == "f2xm1") {
        outMnem = X64Mnemonic::F2xm1;
        return true;
    }
    if (stmt == "frndint") {
        outMnem = X64Mnemonic::Frndint;
        return true;
    }
    return false;
}

/**
 * @brief Look up a binary x87 inline-asm mnemonic (fpatan, fyl2x, fyl2xp1).
 * @param stmt Normalised statement text.
 * @param outMnem Receives matched mnemonic.
 * @return True if matched.
 */
bool lookupX87BinaryAsm(const std::string& stmt, X64Mnemonic& outMnem)
{
    if (stmt == "fpatan") {
        outMnem = X64Mnemonic::Fpatan;
        return true;
    }
    if (stmt == "fyl2x") {
        outMnem = X64Mnemonic::Fyl2x;
        return true;
    }
    if (stmt == "fyl2xp1") {
        outMnem = X64Mnemonic::Fyl2xp1;
        return true;
    }
    return false;
}

/**
 * @brief Emit SSE sqrt and unary x87 inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitAsmMath(AsmEmitState& st, const std::string& stmt)
{
    if ((st.outCount == 0u) || (st.inst.operands.size() <= st.outCount)) {
        return false;
    }
    const bool isSqrtD = (stmt.rfind("sqrtsd", 0) == 0u);
    const bool isSqrtS = (stmt.rfind("sqrtss", 0) == 0u);
    if (isSqrtD || isSqrtS) {
        const X64Mnemonic movFp = isSqrtD ? X64Mnemonic::Movsd : X64Mnemonic::Movss;
        const X64Width w        = isSqrtD ? X64Width::Bits64 : X64Width::Bits32;
        emitOp(st.ctx, movFp, w, X64Operand::makeXmm(X64XmmReg::XMM0),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[st.outCount]]));
        emitOp(st.ctx, isSqrtD ? X64Mnemonic::Sqrtsd : X64Mnemonic::Sqrtss, w, X64Operand::makeXmm(X64XmmReg::XMM0),
            X64Operand::makeXmm(X64XmmReg::XMM0));
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[0]]));
        emitOp(st.ctx, movFp, w, X64Operand::makeMem(X64Register::R11, 0), X64Operand::makeXmm(X64XmmReg::XMM0));
        st.outWrittenDirectly = true;
        return true;
    }
    X64Mnemonic x87Mn = X64Mnemonic::Fsqrt;
    if (!lookupX87UnaryAsm(stmt, x87Mn)) {
        return false;
    }
    loadMemInputToX87(st, st.inst.operands[st.outCount], X64Register::RAX);
    emitOp(st.ctx, x87Mn, X64Width::Bits64, {}, {});
    emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
        X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[0]]));
    emitOp(st.ctx, X64Mnemonic::Fstp64, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), {});
    st.outWrittenDirectly = true;
    return true;
}

/**
 * @brief Emit two-operand x87, FPREM, and FISTPLL inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitAsmX87Binary(AsmEmitState& st, const std::string& stmt)
{
    if ((st.outCount == 0u) || (st.inst.operands.size() <= st.outCount)) {
        return false;
    }
    X64Mnemonic binMn = X64Mnemonic::Fpatan;
    if ((st.inst.operands.size() > st.outCount + 1u) && lookupX87BinaryAsm(stmt, binMn)) {
        loadMemInputToX87(st, st.inst.operands[st.outCount + 1u], X64Register::RCX);
        loadMemInputToX87(st, st.inst.operands[st.outCount], X64Register::RAX);
        emitOp(st.ctx, binMn, X64Width::Bits64, {}, {});
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[0]]));
        emitOp(st.ctx, X64Mnemonic::Fstp64, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), {});
        st.outWrittenDirectly = true;
        return true;
    }
    if ((stmt.find("fprem1") != std::string::npos) || (stmt.find("fprem") != std::string::npos)) {
        loadMemInputToX87(st, st.inst.operands[st.outCount], X64Register::RCX);
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[0]]));
        emitOp(st.ctx, X64Mnemonic::Fld64, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), {});
        const X64Mnemonic fpremMn
            = (stmt.find("fprem1") != std::string::npos) ? X64Mnemonic::Fprem1Loop : X64Mnemonic::FpremLoop;
        emitOp(st.ctx, fpremMn, X64Width::Bits64, {}, {});
        emitOp(st.ctx, X64Mnemonic::Fstp64, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), {});
        emitOp(st.ctx, X64Mnemonic::FstpSt1, X64Width::Bits64, {}, {});
        st.outWrittenDirectly = true;
        st.stopTemplate       = true;
        return true;
    }
    if (stmt.rfind("fistpll", 0) == 0u) {
        loadMemInputToX87(st, st.inst.operands[st.outCount], X64Register::RCX);
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[0]]));
        emitOp(st.ctx, X64Mnemonic::Fistpll, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX), {});
        st.outWrittenDirectly = true;
        return true;
    }
    return false;
}

/**
 * @brief Emit port I/O (in/out) inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitAsmPortIo(AsmEmitState& st, const std::string& stmt)
{
    if (stmt.rfind("outb", 0) == 0u) {
        emitInst(st.ctx, X64Instruction { X64Mnemonic::OutDxAl, X64Width::Bits8, {}, {}, {}, RelocationKind::None });
    } else if (stmt.rfind("outw", 0) == 0u) {
        emitInst(st.ctx, X64Instruction { X64Mnemonic::OutDxAx, X64Width::Bits16, {}, {}, {}, RelocationKind::None });
    } else if (stmt.rfind("outl", 0) == 0u) {
        emitInst(st.ctx, X64Instruction { X64Mnemonic::OutDxEax, X64Width::Bits32, {}, {}, {}, RelocationKind::None });
    } else if (stmt.rfind("inb", 0) == 0u) {
        emitInst(st.ctx, X64Instruction { X64Mnemonic::InAlDx, X64Width::Bits8, {}, {}, {}, RelocationKind::None });
        emitInst(st.ctx,
            X64Instruction { X64Mnemonic::Movzx8To64, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
        st.outStoreWidth = 1u;
    } else if (stmt.rfind("inw", 0) == 0u) {
        emitInst(st.ctx, X64Instruction { X64Mnemonic::InAxDx, X64Width::Bits16, {}, {}, {}, RelocationKind::None });
        emitInst(st.ctx,
            X64Instruction { X64Mnemonic::Movzx16To64, X64Width::Bits64, {}, X64Operand::makeReg(X64Register::RAX),
                X64Operand::makeReg(X64Register::RAX), RelocationKind::None });
        st.outStoreWidth = 2u;
    } else if (stmt.rfind("inl", 0) == 0u) {
        emitInst(st.ctx, X64Instruction { X64Mnemonic::InEaxDx, X64Width::Bits32, {}, {}, {}, RelocationKind::None });
        st.outStoreWidth = 4u;
    } else {
        return false;
    }
    return true;
}

/**
 * @brief Emit mov-to/from-CR inline-asm instructions.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 */
void emitAsmCrMove(AsmEmitState& st, const std::string& stmt)
{
    const bool isRead = (st.outCount > 0u);
    X64Instruction crInst { isRead ? X64Mnemonic::MovFromCr : X64Mnemonic::MovToCr, X64Width::Bits64, {},
        isRead ? X64Operand::makeReg(X64Register::RAX) : X64Operand {},
        isRead ? X64Operand {} : X64Operand::makeReg(X64Register::RAX), RelocationKind::None };
    crInst.crIndex = parseCrIndex(stmt);
    emitInst(st.ctx, std::move(crInst));
    if (isRead) {
        st.outStoreWidth = 8u;
    }
}

/**
 * @brief Emit descriptor table, CPUID, and control-register inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitAsmSystem(AsmEmitState& st, const std::string& stmt)
{
    if ((stmt.rfind("lgdt", 0) == 0u) || (stmt.rfind("lidt", 0) == 0u)) {
        const X64Mnemonic mn = (stmt.rfind("lgdt", 0) == 0u) ? X64Mnemonic::Lgdt : X64Mnemonic::Lidt;
        emitOp(st.ctx, mn, X64Width::Bits64, X64Operand::makeMem(X64Register::RAX, 0), {});
        return true;
    }
    if (((stmt.rfind("sgdt", 0) == 0u) || (stmt.rfind("sidt", 0) == 0u)) && (st.outCount > 0u)) {
        const X64Mnemonic mn = (stmt.rfind("sgdt", 0) == 0u) ? X64Mnemonic::Sgdt : X64Mnemonic::Sidt;
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RSI),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[0]]));
        emitOp(st.ctx, mn, X64Width::Bits64, X64Operand::makeMem(X64Register::RSI, 0), {});
        st.outWrittenDirectly = true;
        return true;
    }
    if (stmt == "cpuid") {
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
            X64Operand::makeReg(X64Register::RBX));
        emitOp(st.ctx, X64Mnemonic::Cpuid, X64Width::Bits64, {}, {});
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R8),
            X64Operand::makeReg(X64Register::RBX));
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RBX),
            X64Operand::makeReg(X64Register::R11));
        st.outStoreWidth = 4u;
        return true;
    }
    if (stmt.find("cr") != std::string::npos) {
        emitAsmCrMove(st, stmt);
        return true;
    }
    return false;
}

/**
 * @brief Parse a decimal byte displacement following "gs:" in an inline-asm statement.
 * @param stmt Normalised statement text.
 * @param gsPos Index of "gs:" within stmt.
 * @return Parsed signed displacement.
 */
int64_t parseGsDisp(const std::string& stmt, size_t gsPos)
{
    size_t idx   = gsPos + 3u;
    int64_t sign = 1;
    if ((idx < stmt.size()) && (stmt[idx] == '-')) {
        sign = -1;
        ++idx;
    }
    int64_t val = 0;
    while ((idx < stmt.size()) && (stmt[idx] >= '0') && (stmt[idx] <= '9')) {
        val = (val * 10) + static_cast<int64_t>(stmt[idx] - '0');
        ++idx;
    }
    return sign * val;
}

/**
 * @brief Emit setc/setb byte output for an operand index in an inline-asm statement.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text starting with "setc " or "setb ".
 */
void emitAsmSetCarryOut(AsmEmitState& st, const std::string& stmt)
{
    size_t outIdx    = 0u;
    const size_t pct = stmt.find('%');
    if ((pct != std::string::npos) && (pct + 1u < stmt.size()) && (stmt[pct + 1u] >= '0') && (stmt[pct + 1u] <= '9')) {
        outIdx = static_cast<size_t>(stmt[pct + 1u] - '0');
    }
    emitInst(st.ctx,
        X64Instruction { X64Mnemonic::Setcc, X64Width::Bits8, X64Condition::Below,
            X64Operand::makeReg(X64Register::RCX), {}, RelocationKind::None });
    if ((outIdx >= st.outCount) || (outIdx >= st.inst.operands.size())) {
        return;
    }
    emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
        X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[outIdx]]));
    emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits8, X64Operand::makeMem(X64Register::R11, 0),
        X64Operand::makeReg(X64Register::RCX));
    if (outIdx < 32u) {
        st.directOutputMask |= (1u << static_cast<uint32_t>(outIdx));
    }
}

/**
 * @brief Emit GS-segment loads, RDRAND/RDSEED, and SETC carry-flag inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitAsmGsAndRng(AsmEmitState& st, const std::string& stmt)
{
    const size_t gsPos = stmt.find("gs:");
    if (gsPos != std::string::npos) {
        emitOp(st.ctx, X64Mnemonic::MovFromGsDisp, X64Width::Bits64, X64Operand::makeReg(X64Register::RAX),
            X64Operand::makeImm(parseGsDisp(stmt, gsPos)));
        st.outStoreWidth = 8u;
        return true;
    }
    if ((stmt.rfind("rdrand", 0) == 0u) || (stmt.rfind("rdseed", 0) == 0u)) {
        const X64Mnemonic mn = (stmt.rfind("rdseed", 0) == 0u) ? X64Mnemonic::Rdseed : X64Mnemonic::Rdrand;
        emitOp(st.ctx, mn, X64Width::Bits64, {}, {});
        st.outStoreWidth = 8u;
        return true;
    }
    if ((stmt.rfind("setc ", 0) == 0u) || (stmt.rfind("setb ", 0) == 0u)) {
        emitAsmSetCarryOut(st, stmt);
        return true;
    }
    return false;
}

/**
 * @brief Emit port I/O, system/CR, GS-segment, or hardware-RNG inline-asm statements.
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 * @return True if matched.
 */
bool tryEmitAsmPrivileged(AsmEmitState& st, const std::string& stmt)
{
    return tryEmitAsmPortIo(st, stmt) || tryEmitAsmSystem(st, stmt) || tryEmitAsmGsAndRng(st, stmt);
}

/**
 * @brief Emit remaining misc inline-asm forms (mov %rcx, fs:0, lock cmpxchg, unwind_jump, call_r10, rdtsc/msr).
 * @param st Inline-asm emission state.
 * @param stmt Normalised statement text.
 */
void emitAsmMisc(AsmEmitState& st, const std::string& stmt)
{
    const X64Operand rax = X64Operand::makeReg(X64Register::RAX);
    if ((stmt.rfind("mov ", 0) == 0u) && (stmt.find("%rcx") != std::string::npos)) {
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RCX),
            X64Operand::makeReg(X64Register::R8));
    } else if (stmt.find("%fs:0") != std::string::npos) {
        emitOp(st.ctx, X64Mnemonic::MovFromFs0, X64Width::Bits64, rax, {});
        st.outStoreWidth = 8u;
    } else if (stmt.rfind("lock cmpxchg16b", 0) == 0u) {
        emitOp(st.ctx, X64Mnemonic::LockCmpxchg16b, X64Width::Bits64, X64Operand::makeMem(X64Register::RDX, 0), {});
        st.outStoreWidth = 8u;
    } else if (stmt.rfind("lock cmpxchg", 0) == 0u) {
        emitOp(st.ctx, X64Mnemonic::LockCmpxchg, X64Width::Bits64, X64Operand::makeMem(X64Register::RDX, 0),
            X64Operand::makeReg(X64Register::RCX));
        st.outStoreWidth = 8u;
    } else if (stmt.rfind("mov %rbp", 0) == 0u) {
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, rax, X64Operand::makeReg(X64Register::RBP));
        st.outStoreWidth = 8u;
    } else if (stmt == "unwind_jump") {
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RBP),
            X64Operand::makeReg(X64Register::RDI));
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::RSP),
            X64Operand::makeReg(X64Register::RSI));
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, rax, X64Operand::makeReg(X64Register::RCX));
        emitOp(st.ctx, X64Mnemonic::JmpReg, X64Width::Bits64, X64Operand::makeReg(X64Register::R8), {});
    } else if (stmt == "call_r10") {
        emitOp(st.ctx, X64Mnemonic::CallReg, X64Width::Bits64, X64Operand::makeReg(X64Register::R10), {});
        st.outStoreWidth = 8u;
    } else if (stmt == "rdtsc") {
        emitOp(st.ctx, X64Mnemonic::Rdtsc, X64Width::Bits64, {}, {});
        st.outStoreWidth = 4u;
    } else if (stmt == "rdmsr") {
        emitOp(st.ctx, X64Mnemonic::Rdmsr, X64Width::Bits64, {}, {});
        st.outStoreWidth = 4u;
    } else if (stmt == "wrmsr") {
        emitOp(st.ctx, X64Mnemonic::Wrmsr, X64Width::Bits64, {}, {});
    }
    // No action required for remaining cases.
}

/**
 * @brief Load read-write '+' output operands before inline-asm emission.
 * @param st Inline-asm emission state.
 */
void loadAsmRwOutputs(AsmEmitState& st)
{
    for (size_t i = 0u; i < st.outCount; ++i) {
        const std::string& c
            = i < st.inst.asmData.outputConstraints.size() ? st.inst.asmData.outputConstraints[i] : std::string("=a");
        if (c.empty() || (c[0] != '+') || (c.find('t') != std::string::npos) || (c.find('m') != std::string::npos)) {
            continue;
        }
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[i]]));
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(asmConstraintReg(c)),
            X64Operand::makeMem(X64Register::R11, 0));
    }
}

/**
 * @brief Return true when an inline-asm input constraint should be skipped from GPR loading.
 * @param c Input constraint string.
 * @return True for x87/SSE/tied constraints.
 */
bool skipAsmInputConstraint(const std::string& c)
{
    return (c.find('t') != std::string::npos) || (c.find('u') != std::string::npos)
        || (c.find('x') != std::string::npos) || (c == "0");
}

/**
 * @brief Load input operands into their constraint registers before inline-asm emission.
 * @param st Inline-asm emission state.
 * @param isRepStringAsm True for rep movs/stos templates.
 */
void loadAsmInputs(AsmEmitState& st, bool isRepStringAsm)
{
    for (size_t i = 0u; i + st.outCount < st.inst.operands.size(); ++i) {
        const std::string& c
            = i < st.inst.asmData.inputConstraints.size() ? st.inst.asmData.inputConstraints[i] : std::string("r");
        if (skipAsmInputConstraint(c)) {
            continue;
        }
        X64Register targetReg = asmConstraintReg(c);
        const bool isGpReg    = (c.find('r') != std::string::npos);
        if (c.find('m') != std::string::npos) {
            targetReg = X64Register::RAX;
        } else if (isRepStringAsm && (targetReg == X64Register::RAX) && isGpReg) {
            targetReg = X64Register::R8;
        } else if ((targetReg == X64Register::RAX) && isGpReg) {
            targetReg = (i == 0u) ? X64Register::RAX : X64Register::RCX;
        }
        // No action required for remaining cases.
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(targetReg),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[st.outCount + i]]));
    }
}

/**
 * @brief Store non-memory inline-asm output registers back to their destination slots.
 * @param st Inline-asm emission state.
 */
void storeAsmOutputs(AsmEmitState& st)
{
    if (st.outWrittenDirectly) {
        return;
    }
    for (size_t i = 0u; i < st.outCount; ++i) {
        const std::string& c
            = i < st.inst.asmData.outputConstraints.size() ? st.inst.asmData.outputConstraints[i] : std::string("=a");
        if ((c.find('m') != std::string::npos) || ((st.directOutputMask & (1u << static_cast<uint32_t>(i))) != 0u)) {
            continue;
        }
        emitOp(st.ctx, X64Mnemonic::Mov, X64Width::Bits64, X64Operand::makeReg(X64Register::R11),
            X64Operand::makeMem(X64Register::RBP, st.ctx.valueOffsets[st.inst.operands[i]]));
        emitOp(st.ctx, X64Mnemonic::Mov, widthFromBytes(st.outStoreWidth), X64Operand::makeMem(X64Register::R11, 0),
            X64Operand::makeReg(asmConstraintReg(c)));
    }
}

/**
 * @brief Emit one semicolon-delimited inline-asm statement.
 * @param st Inline-asm emission state.
 * @param stmt Raw statement slice to trim and emit.
 */
void emitOneAsmStmt(AsmEmitState& st, std::string& stmt)
{
    while (!stmt.empty() && (stmt.front() == ' ')) {
        stmt.erase(stmt.begin());
    }
    if (stmt.empty() || tryEmitSimpleExactAsm(st, stmt) || tryEmitPrefixUnaryAsm(st, stmt)
        || tryEmitAsmFpuSave(st, stmt) || tryEmitAsmMath(st, stmt) || tryEmitAsmX87Binary(st, stmt)
        || tryEmitAsmPrivileged(st, stmt)) {
        return;
    }
    emitAsmMisc(st, stmt);
}

} // namespace

void lowerInlineAsm(LowerCtx& ctx, const compiler::ssa::SSAInstruction& inst)
{
    AsmEmitState st(ctx, inst, static_cast<size_t>(inst.immValue));
    const std::string norm = normalizeAsmText(inst.asmData.asmTemplate);
    const bool isRepStringAsm
        = (norm.find("rep movs") != std::string::npos) || (norm.find("rep stos") != std::string::npos);
    loadAsmRwOutputs(st);
    loadAsmInputs(st, isRepStringAsm);

    std::istringstream parts(norm);
    std::string line;
    while (std::getline(parts, line, '\n')) {
        std::istringstream semis(line);
        std::string stmt;
        while ((!st.stopTemplate) && static_cast<bool>(std::getline(semis, stmt, ';'))) {
            emitOneAsmStmt(st, stmt);
        }
        st.stopTemplate = false;
    }
    storeAsmOutputs(st);
}

} // namespace compiler::x64
/// @endcond
