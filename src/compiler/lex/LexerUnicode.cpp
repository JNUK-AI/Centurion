/**
 * @file LexerUnicode.cpp
 * @brief UTF-8 codecs, UAX #31 XID_Continue range table, and identifier validators.
 */
#include "LexerInternal.hpp"

#include <algorithm>

/// @cond INTERNAL
namespace compiler::lex {

namespace {

/**
 * @brief Classify a UTF-8 leading byte into sequence length and minimum codepoint.
 * @param b0 First byte of the UTF-8 sequence.
 * @param need Expected total byte length.
 * @param cp Initial codepoint payload bits from b0.
 * @param minCp Minimum valid scalar value for this length.
 */
void classifyUtf8Lead(unsigned char b0, size_t& need, uint32_t& cp, uint32_t& minCp)
{
    need  = 2;
    cp    = b0 & 0x1Fu;
    minCp = 0x80u;
    if (b0 >= 0xF0u) {
        need  = 4;
        cp    = b0 & 0x07u;
        minCp = 0x10000u;
    } else if (b0 >= 0xE0u) {
        need  = 3;
        cp    = b0 & 0x0Fu;
        minCp = 0x800u;
    } else {
        // Two-byte sequence defaults already applied.
    }
}

/**
 * @brief Check whether a Unicode codepoint is a valid non-surrogate UTF-8 scalar.
 * @param cp Decoded Unicode scalar value.
 * @param minCp Minimum non-overlong scalar value for the byte length.
 * @return True when cp is valid.
 */
bool isValidDecodedUtf8(uint32_t cp, uint32_t minCp)
{
    const bool inRange     = (cp >= minCp) && (cp <= 0x10FFFFu);
    const bool isSurrogate = (cp >= 0xD800u) && (cp <= 0xDFFFu);
    return inRange && !isSurrogate;
}

// Unicode 16.0.0 UAX #31 kXidContinueExtraRanges non-ASCII ranges (392 entries).
static constexpr UnicodeRange kXidContinueExtraRanges[] = {
    { 0x00B7u, 0x00B7u },
    { 0x0300u, 0x036Fu },
    { 0x0387u, 0x0387u },
    { 0x0483u, 0x0487u },
    { 0x0591u, 0x05BDu },
    { 0x05BFu, 0x05BFu },
    { 0x05C1u, 0x05C2u },
    { 0x05C4u, 0x05C5u },
    { 0x05C7u, 0x05C7u },
    { 0x0610u, 0x061Au },
    { 0x064Bu, 0x0669u },
    { 0x0670u, 0x0670u },
    { 0x06D6u, 0x06DCu },
    { 0x06DFu, 0x06E4u },
    { 0x06E7u, 0x06E8u },
    { 0x06EAu, 0x06EDu },
    { 0x06F0u, 0x06F9u },
    { 0x0711u, 0x0711u },
    { 0x0730u, 0x074Au },
    { 0x07A6u, 0x07B0u },
    { 0x07C0u, 0x07C9u },
    { 0x07EBu, 0x07F3u },
    { 0x07FDu, 0x07FDu },
    { 0x0816u, 0x0819u },
    { 0x081Bu, 0x0823u },
    { 0x0825u, 0x0827u },
    { 0x0829u, 0x082Du },
    { 0x0859u, 0x085Bu },
    { 0x0897u, 0x089Fu },
    { 0x08CAu, 0x08E1u },
    { 0x08E3u, 0x0903u },
    { 0x093Au, 0x093Cu },
    { 0x093Eu, 0x094Fu },
    { 0x0951u, 0x0957u },
    { 0x0962u, 0x0963u },
    { 0x0966u, 0x096Fu },
    { 0x0981u, 0x0983u },
    { 0x09BCu, 0x09BCu },
    { 0x09BEu, 0x09C4u },
    { 0x09C7u, 0x09C8u },
    { 0x09CBu, 0x09CDu },
    { 0x09D7u, 0x09D7u },
    { 0x09E2u, 0x09E3u },
    { 0x09E6u, 0x09EFu },
    { 0x09FEu, 0x09FEu },
    { 0x0A01u, 0x0A03u },
    { 0x0A3Cu, 0x0A3Cu },
    { 0x0A3Eu, 0x0A42u },
    { 0x0A47u, 0x0A48u },
    { 0x0A4Bu, 0x0A4Du },
    { 0x0A51u, 0x0A51u },
    { 0x0A66u, 0x0A71u },
    { 0x0A75u, 0x0A75u },
    { 0x0A81u, 0x0A83u },
    { 0x0ABCu, 0x0ABCu },
    { 0x0ABEu, 0x0AC5u },
    { 0x0AC7u, 0x0AC9u },
    { 0x0ACBu, 0x0ACDu },
    { 0x0AE2u, 0x0AE3u },
    { 0x0AE6u, 0x0AEFu },
    { 0x0AFAu, 0x0AFFu },
    { 0x0B01u, 0x0B03u },
    { 0x0B3Cu, 0x0B3Cu },
    { 0x0B3Eu, 0x0B44u },
    { 0x0B47u, 0x0B48u },
    { 0x0B4Bu, 0x0B4Du },
    { 0x0B55u, 0x0B57u },
    { 0x0B62u, 0x0B63u },
    { 0x0B66u, 0x0B6Fu },
    { 0x0B82u, 0x0B82u },
    { 0x0BBEu, 0x0BC2u },
    { 0x0BC6u, 0x0BC8u },
    { 0x0BCAu, 0x0BCDu },
    { 0x0BD7u, 0x0BD7u },
    { 0x0BE6u, 0x0BEFu },
    { 0x0C00u, 0x0C04u },
    { 0x0C3Cu, 0x0C3Cu },
    { 0x0C3Eu, 0x0C44u },
    { 0x0C46u, 0x0C48u },
    { 0x0C4Au, 0x0C4Du },
    { 0x0C55u, 0x0C56u },
    { 0x0C62u, 0x0C63u },
    { 0x0C66u, 0x0C6Fu },
    { 0x0C81u, 0x0C83u },
    { 0x0CBCu, 0x0CBCu },
    { 0x0CBEu, 0x0CC4u },
    { 0x0CC6u, 0x0CC8u },
    { 0x0CCAu, 0x0CCDu },
    { 0x0CD5u, 0x0CD6u },
    { 0x0CE2u, 0x0CE3u },
    { 0x0CE6u, 0x0CEFu },
    { 0x0CF3u, 0x0CF3u },
    { 0x0D00u, 0x0D03u },
    { 0x0D3Bu, 0x0D3Cu },
    { 0x0D3Eu, 0x0D44u },
    { 0x0D46u, 0x0D48u },
    { 0x0D4Au, 0x0D4Du },
    { 0x0D57u, 0x0D57u },
    { 0x0D62u, 0x0D63u },
    { 0x0D66u, 0x0D6Fu },
    { 0x0D81u, 0x0D83u },
    { 0x0DCAu, 0x0DCAu },
    { 0x0DCFu, 0x0DD4u },
    { 0x0DD6u, 0x0DD6u },
    { 0x0DD8u, 0x0DDFu },
    { 0x0DE6u, 0x0DEFu },
    { 0x0DF2u, 0x0DF3u },
    { 0x0E31u, 0x0E31u },
    { 0x0E33u, 0x0E3Au },
    { 0x0E47u, 0x0E4Eu },
    { 0x0E50u, 0x0E59u },
    { 0x0EB1u, 0x0EB1u },
    { 0x0EB3u, 0x0EBCu },
    { 0x0EC8u, 0x0ECEu },
    { 0x0ED0u, 0x0ED9u },
    { 0x0F18u, 0x0F19u },
    { 0x0F20u, 0x0F29u },
    { 0x0F35u, 0x0F35u },
    { 0x0F37u, 0x0F37u },
    { 0x0F39u, 0x0F39u },
    { 0x0F3Eu, 0x0F3Fu },
    { 0x0F71u, 0x0F84u },
    { 0x0F86u, 0x0F87u },
    { 0x0F8Du, 0x0F97u },
    { 0x0F99u, 0x0FBCu },
    { 0x0FC6u, 0x0FC6u },
    { 0x102Bu, 0x103Eu },
    { 0x1040u, 0x1049u },
    { 0x1056u, 0x1059u },
    { 0x105Eu, 0x1060u },
    { 0x1062u, 0x1064u },
    { 0x1067u, 0x106Du },
    { 0x1071u, 0x1074u },
    { 0x1082u, 0x108Du },
    { 0x108Fu, 0x109Du },
    { 0x135Du, 0x135Fu },
    { 0x1369u, 0x1371u },
    { 0x1712u, 0x1715u },
    { 0x1732u, 0x1734u },
    { 0x1752u, 0x1753u },
    { 0x1772u, 0x1773u },
    { 0x17B4u, 0x17D3u },
    { 0x17DDu, 0x17DDu },
    { 0x17E0u, 0x17E9u },
    { 0x180Bu, 0x180Du },
    { 0x180Fu, 0x1819u },
    { 0x18A9u, 0x18A9u },
    { 0x1920u, 0x192Bu },
    { 0x1930u, 0x193Bu },
    { 0x1946u, 0x194Fu },
    { 0x19D0u, 0x19DAu },
    { 0x1A17u, 0x1A1Bu },
    { 0x1A55u, 0x1A5Eu },
    { 0x1A60u, 0x1A7Cu },
    { 0x1A7Fu, 0x1A89u },
    { 0x1A90u, 0x1A99u },
    { 0x1AB0u, 0x1ABDu },
    { 0x1ABFu, 0x1ACEu },
    { 0x1B00u, 0x1B04u },
    { 0x1B34u, 0x1B44u },
    { 0x1B50u, 0x1B59u },
    { 0x1B6Bu, 0x1B73u },
    { 0x1B80u, 0x1B82u },
    { 0x1BA1u, 0x1BADu },
    { 0x1BB0u, 0x1BB9u },
    { 0x1BE6u, 0x1BF3u },
    { 0x1C24u, 0x1C37u },
    { 0x1C40u, 0x1C49u },
    { 0x1C50u, 0x1C59u },
    { 0x1CD0u, 0x1CD2u },
    { 0x1CD4u, 0x1CE8u },
    { 0x1CEDu, 0x1CEDu },
    { 0x1CF4u, 0x1CF4u },
    { 0x1CF7u, 0x1CF9u },
    { 0x1DC0u, 0x1DFFu },
    { 0x200Cu, 0x200Du },
    { 0x203Fu, 0x2040u },
    { 0x2054u, 0x2054u },
    { 0x20D0u, 0x20DCu },
    { 0x20E1u, 0x20E1u },
    { 0x20E5u, 0x20F0u },
    { 0x2CEFu, 0x2CF1u },
    { 0x2D7Fu, 0x2D7Fu },
    { 0x2DE0u, 0x2DFFu },
    { 0x302Au, 0x302Fu },
    { 0x3099u, 0x309Au },
    { 0x30FBu, 0x30FBu },
    { 0xA620u, 0xA629u },
    { 0xA66Fu, 0xA66Fu },
    { 0xA674u, 0xA67Du },
    { 0xA69Eu, 0xA69Fu },
    { 0xA6F0u, 0xA6F1u },
    { 0xA802u, 0xA802u },
    { 0xA806u, 0xA806u },
    { 0xA80Bu, 0xA80Bu },
    { 0xA823u, 0xA827u },
    { 0xA82Cu, 0xA82Cu },
    { 0xA880u, 0xA881u },
    { 0xA8B4u, 0xA8C5u },
    { 0xA8D0u, 0xA8D9u },
    { 0xA8E0u, 0xA8F1u },
    { 0xA8FFu, 0xA909u },
    { 0xA926u, 0xA92Du },
    { 0xA947u, 0xA953u },
    { 0xA980u, 0xA983u },
    { 0xA9B3u, 0xA9C0u },
    { 0xA9D0u, 0xA9D9u },
    { 0xA9E5u, 0xA9E5u },
    { 0xA9F0u, 0xA9F9u },
    { 0xAA29u, 0xAA36u },
    { 0xAA43u, 0xAA43u },
    { 0xAA4Cu, 0xAA4Du },
    { 0xAA50u, 0xAA59u },
    { 0xAA7Bu, 0xAA7Du },
    { 0xAAB0u, 0xAAB0u },
    { 0xAAB2u, 0xAAB4u },
    { 0xAAB7u, 0xAAB8u },
    { 0xAABEu, 0xAABFu },
    { 0xAAC1u, 0xAAC1u },
    { 0xAAEBu, 0xAAEFu },
    { 0xAAF5u, 0xAAF6u },
    { 0xABE3u, 0xABEAu },
    { 0xABECu, 0xABEDu },
    { 0xABF0u, 0xABF9u },
    { 0xFB1Eu, 0xFB1Eu },
    { 0xFE00u, 0xFE0Fu },
    { 0xFE20u, 0xFE2Fu },
    { 0xFE33u, 0xFE34u },
    { 0xFE4Du, 0xFE4Fu },
    { 0xFF10u, 0xFF19u },
    { 0xFF3Fu, 0xFF3Fu },
    { 0xFF65u, 0xFF65u },
    { 0xFF9Eu, 0xFF9Fu },
    { 0x101FDu, 0x101FDu },
    { 0x102E0u, 0x102E0u },
    { 0x10376u, 0x1037Au },
    { 0x104A0u, 0x104A9u },
    { 0x10A01u, 0x10A03u },
    { 0x10A05u, 0x10A06u },
    { 0x10A0Cu, 0x10A0Fu },
    { 0x10A38u, 0x10A3Au },
    { 0x10A3Fu, 0x10A3Fu },
    { 0x10AE5u, 0x10AE6u },
    { 0x10D24u, 0x10D27u },
    { 0x10D30u, 0x10D39u },
    { 0x10D40u, 0x10D49u },
    { 0x10D69u, 0x10D6Du },
    { 0x10EABu, 0x10EACu },
    { 0x10EFCu, 0x10EFFu },
    { 0x10F46u, 0x10F50u },
    { 0x10F82u, 0x10F85u },
    { 0x11000u, 0x11002u },
    { 0x11038u, 0x11046u },
    { 0x11066u, 0x11070u },
    { 0x11073u, 0x11074u },
    { 0x1107Fu, 0x11082u },
    { 0x110B0u, 0x110BAu },
    { 0x110C2u, 0x110C2u },
    { 0x110F0u, 0x110F9u },
    { 0x11100u, 0x11102u },
    { 0x11127u, 0x11134u },
    { 0x11136u, 0x1113Fu },
    { 0x11145u, 0x11146u },
    { 0x11173u, 0x11173u },
    { 0x11180u, 0x11182u },
    { 0x111B3u, 0x111C0u },
    { 0x111C9u, 0x111CCu },
    { 0x111CEu, 0x111D9u },
    { 0x1122Cu, 0x11237u },
    { 0x1123Eu, 0x1123Eu },
    { 0x11241u, 0x11241u },
    { 0x112DFu, 0x112EAu },
    { 0x112F0u, 0x112F9u },
    { 0x11300u, 0x11303u },
    { 0x1133Bu, 0x1133Cu },
    { 0x1133Eu, 0x11344u },
    { 0x11347u, 0x11348u },
    { 0x1134Bu, 0x1134Du },
    { 0x11357u, 0x11357u },
    { 0x11362u, 0x11363u },
    { 0x11366u, 0x1136Cu },
    { 0x11370u, 0x11374u },
    { 0x113B8u, 0x113C0u },
    { 0x113C2u, 0x113C2u },
    { 0x113C5u, 0x113C5u },
    { 0x113C7u, 0x113CAu },
    { 0x113CCu, 0x113D0u },
    { 0x113D2u, 0x113D2u },
    { 0x113E1u, 0x113E2u },
    { 0x11435u, 0x11446u },
    { 0x11450u, 0x11459u },
    { 0x1145Eu, 0x1145Eu },
    { 0x114B0u, 0x114C3u },
    { 0x114D0u, 0x114D9u },
    { 0x115AFu, 0x115B5u },
    { 0x115B8u, 0x115C0u },
    { 0x115DCu, 0x115DDu },
    { 0x11630u, 0x11640u },
    { 0x11650u, 0x11659u },
    { 0x116ABu, 0x116B7u },
    { 0x116C0u, 0x116C9u },
    { 0x116D0u, 0x116E3u },
    { 0x1171Du, 0x1172Bu },
    { 0x11730u, 0x11739u },
    { 0x1182Cu, 0x1183Au },
    { 0x118E0u, 0x118E9u },
    { 0x11930u, 0x11935u },
    { 0x11937u, 0x11938u },
    { 0x1193Bu, 0x1193Eu },
    { 0x11940u, 0x11940u },
    { 0x11942u, 0x11943u },
    { 0x11950u, 0x11959u },
    { 0x119D1u, 0x119D7u },
    { 0x119DAu, 0x119E0u },
    { 0x119E4u, 0x119E4u },
    { 0x11A01u, 0x11A0Au },
    { 0x11A33u, 0x11A39u },
    { 0x11A3Bu, 0x11A3Eu },
    { 0x11A47u, 0x11A47u },
    { 0x11A51u, 0x11A5Bu },
    { 0x11A8Au, 0x11A99u },
    { 0x11BF0u, 0x11BF9u },
    { 0x11C2Fu, 0x11C36u },
    { 0x11C38u, 0x11C3Fu },
    { 0x11C50u, 0x11C59u },
    { 0x11C92u, 0x11CA7u },
    { 0x11CA9u, 0x11CB6u },
    { 0x11D31u, 0x11D36u },
    { 0x11D3Au, 0x11D3Au },
    { 0x11D3Cu, 0x11D3Du },
    { 0x11D3Fu, 0x11D45u },
    { 0x11D47u, 0x11D47u },
    { 0x11D50u, 0x11D59u },
    { 0x11D8Au, 0x11D8Eu },
    { 0x11D90u, 0x11D91u },
    { 0x11D93u, 0x11D97u },
    { 0x11DA0u, 0x11DA9u },
    { 0x11EF3u, 0x11EF6u },
    { 0x11F00u, 0x11F01u },
    { 0x11F03u, 0x11F03u },
    { 0x11F34u, 0x11F3Au },
    { 0x11F3Eu, 0x11F42u },
    { 0x11F50u, 0x11F5Au },
    { 0x13440u, 0x13440u },
    { 0x13447u, 0x13455u },
    { 0x1611Eu, 0x16139u },
    { 0x16A60u, 0x16A69u },
    { 0x16AC0u, 0x16AC9u },
    { 0x16AF0u, 0x16AF4u },
    { 0x16B30u, 0x16B36u },
    { 0x16B50u, 0x16B59u },
    { 0x16D70u, 0x16D79u },
    { 0x16F4Fu, 0x16F4Fu },
    { 0x16F51u, 0x16F87u },
    { 0x16F8Fu, 0x16F92u },
    { 0x16FE4u, 0x16FE4u },
    { 0x16FF0u, 0x16FF1u },
    { 0x1BC9Du, 0x1BC9Eu },
    { 0x1CCF0u, 0x1CCF9u },
    { 0x1CF00u, 0x1CF2Du },
    { 0x1CF30u, 0x1CF46u },
    { 0x1D165u, 0x1D169u },
    { 0x1D16Du, 0x1D172u },
    { 0x1D17Bu, 0x1D182u },
    { 0x1D185u, 0x1D18Bu },
    { 0x1D1AAu, 0x1D1ADu },
    { 0x1D242u, 0x1D244u },
    { 0x1D7CEu, 0x1D7FFu },
    { 0x1DA00u, 0x1DA36u },
    { 0x1DA3Bu, 0x1DA6Cu },
    { 0x1DA75u, 0x1DA75u },
    { 0x1DA84u, 0x1DA84u },
    { 0x1DA9Bu, 0x1DA9Fu },
    { 0x1DAA1u, 0x1DAAFu },
    { 0x1E000u, 0x1E006u },
    { 0x1E008u, 0x1E018u },
    { 0x1E01Bu, 0x1E021u },
    { 0x1E023u, 0x1E024u },
    { 0x1E026u, 0x1E02Au },
    { 0x1E08Fu, 0x1E08Fu },
    { 0x1E130u, 0x1E136u },
    { 0x1E140u, 0x1E149u },
    { 0x1E2AEu, 0x1E2AEu },
    { 0x1E2ECu, 0x1E2F9u },
    { 0x1E4ECu, 0x1E4F9u },
    { 0x1E5EEu, 0x1E5EFu },
    { 0x1E5F1u, 0x1E5FAu },
    { 0x1E8D0u, 0x1E8D6u },
    { 0x1E944u, 0x1E94Au },
    { 0x1E950u, 0x1E959u },
    { 0x1FBF0u, 0x1FBF9u },
    { 0xE0100u, 0xE01EFu },
};

/**
 * @brief Binary search a sorted non-overlapping UnicodeRange table for cp.
 * @param cp Unicode scalar value.
 * @param ranges Sorted range array pointer.
 * @param count Number of elements in ranges.
 * @return True when cp lies inside an interval.
 */
bool inUnicodeRanges(uint32_t cp, const UnicodeRange* ranges, size_t count)
{
    const UnicodeRange* end = ranges + count;
    const UnicodeRange* it
        = std::lower_bound(ranges, end, cp, [](const UnicodeRange& r, uint32_t val) { return r.hi < val; });
    return (it != end) && (cp >= it->lo);
}

} // namespace

/**
 * @brief Encode one Unicode scalar value as UTF-8 bytes.
 * @param out Destination string buffer.
 * @param cp Unicode codepoint value.
 */
void appendUtf8(std::string& out, uint32_t cp)
{
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

/**
 * @brief Decode one UTF-8 character starting at byte position pos.
 * @param buf Source UTF-8 byte buffer.
 * @param pos Start byte index in buf.
 * @param outCp Decoded Unicode scalar value.
 * @param outLen Consumed UTF-8 byte length.
 * @return True when bytes form valid non-surrogate UTF-8.
 */
bool decodeUtf8At(const std::string& buf, size_t pos, uint32_t& outCp, size_t& outLen)
{
    if (pos >= buf.size()) {
        return false;
    }
    const unsigned char b0 = static_cast<unsigned char>(buf[pos]);
    if (b0 < 0x80u) {
        outCp  = b0;
        outLen = 1;
        return true;
    }
    if ((b0 < 0xC2u) || (b0 > 0xF4u)) {
        return false;
    }
    size_t need    = 0;
    uint32_t cp    = 0;
    uint32_t minCp = 0;
    classifyUtf8Lead(b0, need, cp, minCp);
    if ((pos + need) > buf.size()) {
        return false;
    }
    for (size_t i = 1; i < need; ++i) {
        const unsigned char bx = static_cast<unsigned char>(buf[pos + i]);
        if ((bx & 0xC0u) != 0x80u) {
            return false;
        }
        cp = (cp << 6u) | (bx & 0x3Fu);
    }
    if (!isValidDecodedUtf8(cp, minCp)) {
        return false;
    }
    outCp  = cp;
    outLen = need;
    return true;
}

/**
 * @brief Check if a Unicode scalar value satisfies UAX #31 XID_Start (non-ASCII).
 * @param cp Unicode codepoint value.
 * @return True when cp is a valid non-ASCII identifier start character.
 */
bool isUnicodeXidStart(uint32_t cp)
{
    // [ISO/IEC 14882:2024 §5.10] P1949R7 UAX #31 XID_Start identifier start.
    if ((cp < 0x80u) || ((cp >= 0xD800u) && (cp <= 0xDFFFu)) || (cp > 0x10FFFFu)) {
        return false;
    }
    size_t count               = 0;
    const UnicodeRange* ranges = getXidStartRanges(count);
    return inUnicodeRanges(cp, ranges, count);
}

/**
 * @brief Check if a Unicode scalar value satisfies UAX #31 XID_Continue (non-ASCII).
 * @param cp Unicode codepoint value.
 * @return True when cp is a valid non-ASCII identifier continuation character.
 */
bool isUnicodeXidContinue(uint32_t cp)
{
    // [ISO/IEC 14882:2024 §5.10] P1949R7 UAX #31 XID_Continue identifier continuation.
    if (isUnicodeXidStart(cp)) {
        return true;
    }
    if ((cp < 0x80u) || ((cp >= 0xD800u) && (cp <= 0xDFFFu)) || (cp > 0x10FFFFu)) {
        return false;
    }
    return inUnicodeRanges(
        cp, kXidContinueExtraRanges, sizeof(kXidContinueExtraRanges) / sizeof(kXidContinueExtraRanges[0]));
}

/**
 * @brief Check if a UCN codepoint is valid in C++23 identifiers or literals.
 * @param cp Unicode codepoint value.
 * @param forIdentifier True when validating an identifier UCN.
 * @param isIdentStart True when validating the first character of an identifier.
 * @return True when codepoint satisfies ISO §5.3 and §5.10 rules.
 */
bool isValidUcnCodepoint(uint32_t cp, bool forIdentifier, bool isIdentStart)
{
    if ((cp > 0x10FFFFu) || ((cp >= 0xD800u) && (cp <= 0xDFFFu))) {
        return false;
    }
    if (forIdentifier) {
        return isIdentStart ? isUnicodeXidStart(cp) : isUnicodeXidContinue(cp);
    }
    return true;
}

} // namespace compiler::lex
/// @endcond
