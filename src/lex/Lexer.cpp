/**
 * @file Lexer.cpp
 * @brief Translation phases 1-3 line splicing, comment removal, and C++23 tokenization.
 */
#include "compiler/lex/Lexer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string_view>

namespace compiler {

namespace {

    /**
     * @brief Check if an ASCII byte can start a C++23 identifier.
     * @param ch Candidate ASCII byte.
     * @return True for ASCII letters and underscore.
     */
    bool isAsciiIdentStart(char ch)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        return std::isalpha(uch) != 0 || ch == '_';
    }

    /**
     * @brief Check if an ASCII byte can continue a C++23 identifier.
     * @param ch Candidate ASCII byte.
     * @return True for ASCII letters, digits, and underscore.
     */
    bool isAsciiIdentContinue(char ch)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        return std::isalnum(uch) != 0 || ch == '_';
    }

    /**
     * @brief Convert one hexadecimal ASCII digit to its numeric value.
     * @param ch Hexadecimal ASCII byte.
     * @param outVal Numeric value from 0 to 15.
     * @return True when ch is a valid hex digit.
     */
    bool hexDigitValue(char ch, uint32_t& outVal)
    {
        if (ch >= '0' && ch <= '9') {
            outVal = static_cast<uint32_t>(ch - '0');
            return true;
        }
        if (ch >= 'a' && ch <= 'f') {
            outVal = static_cast<uint32_t>(10 + (ch - 'a'));
            return true;
        }
        if (ch >= 'A' && ch <= 'F') {
            outVal = static_cast<uint32_t>(10 + (ch - 'A'));
            return true;
        }
        return false;
    }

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
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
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
            outCp = b0;
            outLen = 1;
            return true;
        }
        if (b0 < 0xC2u || b0 > 0xF4u) {
            return false;
        }
        size_t need = 2;
        uint32_t cp = b0 & 0x1Fu;
        uint32_t minCp = 0x80u;
        if (b0 >= 0xF0u) {
            need = 4;
            cp = b0 & 0x07u;
            minCp = 0x10000u;
        } else if (b0 >= 0xE0u) {
            need = 3;
            cp = b0 & 0x0Fu;
            minCp = 0x800u;
        }
        if (pos + need > buf.size()) {
            return false;
        }
        for (size_t i = 1; i < need; ++i) {
            const unsigned char bx = static_cast<unsigned char>(buf[pos + i]);
            if ((bx & 0xC0u) != 0x80u) {
                return false;
            }
            cp = (cp << 6) | (bx & 0x3Fu);
        }
        if (cp < minCp || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            return false;
        }
        outCp = cp;
        outLen = need;
        return true;
    }

    /**
     * @brief Closed inclusive Unicode codepoint interval [lo, hi].
     */
    struct UnicodeRange {
        uint32_t lo; ///< First codepoint in range.
        uint32_t hi; ///< Last codepoint in range.
    };

    // Unicode 16.0.0 UAX #31 kXidStartRanges non-ASCII ranges (682 entries).
    static constexpr UnicodeRange kXidStartRanges[] = {
        { 0x00AAu, 0x00AAu },
        { 0x00B5u, 0x00B5u },
        { 0x00BAu, 0x00BAu },
        { 0x00C0u, 0x00D6u },
        { 0x00D8u, 0x00F6u },
        { 0x00F8u, 0x02C1u },
        { 0x02C6u, 0x02D1u },
        { 0x02E0u, 0x02E4u },
        { 0x02ECu, 0x02ECu },
        { 0x02EEu, 0x02EEu },
        { 0x0370u, 0x0374u },
        { 0x0376u, 0x0377u },
        { 0x037Bu, 0x037Du },
        { 0x037Fu, 0x037Fu },
        { 0x0386u, 0x0386u },
        { 0x0388u, 0x038Au },
        { 0x038Cu, 0x038Cu },
        { 0x038Eu, 0x03A1u },
        { 0x03A3u, 0x03F5u },
        { 0x03F7u, 0x0481u },
        { 0x048Au, 0x052Fu },
        { 0x0531u, 0x0556u },
        { 0x0559u, 0x0559u },
        { 0x0560u, 0x0588u },
        { 0x05D0u, 0x05EAu },
        { 0x05EFu, 0x05F2u },
        { 0x0620u, 0x064Au },
        { 0x066Eu, 0x066Fu },
        { 0x0671u, 0x06D3u },
        { 0x06D5u, 0x06D5u },
        { 0x06E5u, 0x06E6u },
        { 0x06EEu, 0x06EFu },
        { 0x06FAu, 0x06FCu },
        { 0x06FFu, 0x06FFu },
        { 0x0710u, 0x0710u },
        { 0x0712u, 0x072Fu },
        { 0x074Du, 0x07A5u },
        { 0x07B1u, 0x07B1u },
        { 0x07CAu, 0x07EAu },
        { 0x07F4u, 0x07F5u },
        { 0x07FAu, 0x07FAu },
        { 0x0800u, 0x0815u },
        { 0x081Au, 0x081Au },
        { 0x0824u, 0x0824u },
        { 0x0828u, 0x0828u },
        { 0x0840u, 0x0858u },
        { 0x0860u, 0x086Au },
        { 0x0870u, 0x0887u },
        { 0x0889u, 0x088Eu },
        { 0x08A0u, 0x08C9u },
        { 0x0904u, 0x0939u },
        { 0x093Du, 0x093Du },
        { 0x0950u, 0x0950u },
        { 0x0958u, 0x0961u },
        { 0x0971u, 0x0980u },
        { 0x0985u, 0x098Cu },
        { 0x098Fu, 0x0990u },
        { 0x0993u, 0x09A8u },
        { 0x09AAu, 0x09B0u },
        { 0x09B2u, 0x09B2u },
        { 0x09B6u, 0x09B9u },
        { 0x09BDu, 0x09BDu },
        { 0x09CEu, 0x09CEu },
        { 0x09DCu, 0x09DDu },
        { 0x09DFu, 0x09E1u },
        { 0x09F0u, 0x09F1u },
        { 0x09FCu, 0x09FCu },
        { 0x0A05u, 0x0A0Au },
        { 0x0A0Fu, 0x0A10u },
        { 0x0A13u, 0x0A28u },
        { 0x0A2Au, 0x0A30u },
        { 0x0A32u, 0x0A33u },
        { 0x0A35u, 0x0A36u },
        { 0x0A38u, 0x0A39u },
        { 0x0A59u, 0x0A5Cu },
        { 0x0A5Eu, 0x0A5Eu },
        { 0x0A72u, 0x0A74u },
        { 0x0A85u, 0x0A8Du },
        { 0x0A8Fu, 0x0A91u },
        { 0x0A93u, 0x0AA8u },
        { 0x0AAAu, 0x0AB0u },
        { 0x0AB2u, 0x0AB3u },
        { 0x0AB5u, 0x0AB9u },
        { 0x0ABDu, 0x0ABDu },
        { 0x0AD0u, 0x0AD0u },
        { 0x0AE0u, 0x0AE1u },
        { 0x0AF9u, 0x0AF9u },
        { 0x0B05u, 0x0B0Cu },
        { 0x0B0Fu, 0x0B10u },
        { 0x0B13u, 0x0B28u },
        { 0x0B2Au, 0x0B30u },
        { 0x0B32u, 0x0B33u },
        { 0x0B35u, 0x0B39u },
        { 0x0B3Du, 0x0B3Du },
        { 0x0B5Cu, 0x0B5Du },
        { 0x0B5Fu, 0x0B61u },
        { 0x0B71u, 0x0B71u },
        { 0x0B83u, 0x0B83u },
        { 0x0B85u, 0x0B8Au },
        { 0x0B8Eu, 0x0B90u },
        { 0x0B92u, 0x0B95u },
        { 0x0B99u, 0x0B9Au },
        { 0x0B9Cu, 0x0B9Cu },
        { 0x0B9Eu, 0x0B9Fu },
        { 0x0BA3u, 0x0BA4u },
        { 0x0BA8u, 0x0BAAu },
        { 0x0BAEu, 0x0BB9u },
        { 0x0BD0u, 0x0BD0u },
        { 0x0C05u, 0x0C0Cu },
        { 0x0C0Eu, 0x0C10u },
        { 0x0C12u, 0x0C28u },
        { 0x0C2Au, 0x0C39u },
        { 0x0C3Du, 0x0C3Du },
        { 0x0C58u, 0x0C5Au },
        { 0x0C5Du, 0x0C5Du },
        { 0x0C60u, 0x0C61u },
        { 0x0C80u, 0x0C80u },
        { 0x0C85u, 0x0C8Cu },
        { 0x0C8Eu, 0x0C90u },
        { 0x0C92u, 0x0CA8u },
        { 0x0CAAu, 0x0CB3u },
        { 0x0CB5u, 0x0CB9u },
        { 0x0CBDu, 0x0CBDu },
        { 0x0CDDu, 0x0CDEu },
        { 0x0CE0u, 0x0CE1u },
        { 0x0CF1u, 0x0CF2u },
        { 0x0D04u, 0x0D0Cu },
        { 0x0D0Eu, 0x0D10u },
        { 0x0D12u, 0x0D3Au },
        { 0x0D3Du, 0x0D3Du },
        { 0x0D4Eu, 0x0D4Eu },
        { 0x0D54u, 0x0D56u },
        { 0x0D5Fu, 0x0D61u },
        { 0x0D7Au, 0x0D7Fu },
        { 0x0D85u, 0x0D96u },
        { 0x0D9Au, 0x0DB1u },
        { 0x0DB3u, 0x0DBBu },
        { 0x0DBDu, 0x0DBDu },
        { 0x0DC0u, 0x0DC6u },
        { 0x0E01u, 0x0E30u },
        { 0x0E32u, 0x0E32u },
        { 0x0E40u, 0x0E46u },
        { 0x0E81u, 0x0E82u },
        { 0x0E84u, 0x0E84u },
        { 0x0E86u, 0x0E8Au },
        { 0x0E8Cu, 0x0EA3u },
        { 0x0EA5u, 0x0EA5u },
        { 0x0EA7u, 0x0EB0u },
        { 0x0EB2u, 0x0EB2u },
        { 0x0EBDu, 0x0EBDu },
        { 0x0EC0u, 0x0EC4u },
        { 0x0EC6u, 0x0EC6u },
        { 0x0EDCu, 0x0EDFu },
        { 0x0F00u, 0x0F00u },
        { 0x0F40u, 0x0F47u },
        { 0x0F49u, 0x0F6Cu },
        { 0x0F88u, 0x0F8Cu },
        { 0x1000u, 0x102Au },
        { 0x103Fu, 0x103Fu },
        { 0x1050u, 0x1055u },
        { 0x105Au, 0x105Du },
        { 0x1061u, 0x1061u },
        { 0x1065u, 0x1066u },
        { 0x106Eu, 0x1070u },
        { 0x1075u, 0x1081u },
        { 0x108Eu, 0x108Eu },
        { 0x10A0u, 0x10C5u },
        { 0x10C7u, 0x10C7u },
        { 0x10CDu, 0x10CDu },
        { 0x10D0u, 0x10FAu },
        { 0x10FCu, 0x1248u },
        { 0x124Au, 0x124Du },
        { 0x1250u, 0x1256u },
        { 0x1258u, 0x1258u },
        { 0x125Au, 0x125Du },
        { 0x1260u, 0x1288u },
        { 0x128Au, 0x128Du },
        { 0x1290u, 0x12B0u },
        { 0x12B2u, 0x12B5u },
        { 0x12B8u, 0x12BEu },
        { 0x12C0u, 0x12C0u },
        { 0x12C2u, 0x12C5u },
        { 0x12C8u, 0x12D6u },
        { 0x12D8u, 0x1310u },
        { 0x1312u, 0x1315u },
        { 0x1318u, 0x135Au },
        { 0x1380u, 0x138Fu },
        { 0x13A0u, 0x13F5u },
        { 0x13F8u, 0x13FDu },
        { 0x1401u, 0x166Cu },
        { 0x166Fu, 0x167Fu },
        { 0x1681u, 0x169Au },
        { 0x16A0u, 0x16EAu },
        { 0x16EEu, 0x16F8u },
        { 0x1700u, 0x1711u },
        { 0x171Fu, 0x1731u },
        { 0x1740u, 0x1751u },
        { 0x1760u, 0x176Cu },
        { 0x176Eu, 0x1770u },
        { 0x1780u, 0x17B3u },
        { 0x17D7u, 0x17D7u },
        { 0x17DCu, 0x17DCu },
        { 0x1820u, 0x1878u },
        { 0x1880u, 0x18A8u },
        { 0x18AAu, 0x18AAu },
        { 0x18B0u, 0x18F5u },
        { 0x1900u, 0x191Eu },
        { 0x1950u, 0x196Du },
        { 0x1970u, 0x1974u },
        { 0x1980u, 0x19ABu },
        { 0x19B0u, 0x19C9u },
        { 0x1A00u, 0x1A16u },
        { 0x1A20u, 0x1A54u },
        { 0x1AA7u, 0x1AA7u },
        { 0x1B05u, 0x1B33u },
        { 0x1B45u, 0x1B4Cu },
        { 0x1B83u, 0x1BA0u },
        { 0x1BAEu, 0x1BAFu },
        { 0x1BBAu, 0x1BE5u },
        { 0x1C00u, 0x1C23u },
        { 0x1C4Du, 0x1C4Fu },
        { 0x1C5Au, 0x1C7Du },
        { 0x1C80u, 0x1C8Au },
        { 0x1C90u, 0x1CBAu },
        { 0x1CBDu, 0x1CBFu },
        { 0x1CE9u, 0x1CECu },
        { 0x1CEEu, 0x1CF3u },
        { 0x1CF5u, 0x1CF6u },
        { 0x1CFAu, 0x1CFAu },
        { 0x1D00u, 0x1DBFu },
        { 0x1E00u, 0x1F15u },
        { 0x1F18u, 0x1F1Du },
        { 0x1F20u, 0x1F45u },
        { 0x1F48u, 0x1F4Du },
        { 0x1F50u, 0x1F57u },
        { 0x1F59u, 0x1F59u },
        { 0x1F5Bu, 0x1F5Bu },
        { 0x1F5Du, 0x1F5Du },
        { 0x1F5Fu, 0x1F7Du },
        { 0x1F80u, 0x1FB4u },
        { 0x1FB6u, 0x1FBCu },
        { 0x1FBEu, 0x1FBEu },
        { 0x1FC2u, 0x1FC4u },
        { 0x1FC6u, 0x1FCCu },
        { 0x1FD0u, 0x1FD3u },
        { 0x1FD6u, 0x1FDBu },
        { 0x1FE0u, 0x1FECu },
        { 0x1FF2u, 0x1FF4u },
        { 0x1FF6u, 0x1FFCu },
        { 0x2071u, 0x2071u },
        { 0x207Fu, 0x207Fu },
        { 0x2090u, 0x209Cu },
        { 0x2102u, 0x2102u },
        { 0x2107u, 0x2107u },
        { 0x210Au, 0x2113u },
        { 0x2115u, 0x2115u },
        { 0x2118u, 0x211Du },
        { 0x2124u, 0x2124u },
        { 0x2126u, 0x2126u },
        { 0x2128u, 0x2128u },
        { 0x212Au, 0x2139u },
        { 0x213Cu, 0x213Fu },
        { 0x2145u, 0x2149u },
        { 0x214Eu, 0x214Eu },
        { 0x2160u, 0x2188u },
        { 0x2C00u, 0x2CE4u },
        { 0x2CEBu, 0x2CEEu },
        { 0x2CF2u, 0x2CF3u },
        { 0x2D00u, 0x2D25u },
        { 0x2D27u, 0x2D27u },
        { 0x2D2Du, 0x2D2Du },
        { 0x2D30u, 0x2D67u },
        { 0x2D6Fu, 0x2D6Fu },
        { 0x2D80u, 0x2D96u },
        { 0x2DA0u, 0x2DA6u },
        { 0x2DA8u, 0x2DAEu },
        { 0x2DB0u, 0x2DB6u },
        { 0x2DB8u, 0x2DBEu },
        { 0x2DC0u, 0x2DC6u },
        { 0x2DC8u, 0x2DCEu },
        { 0x2DD0u, 0x2DD6u },
        { 0x2DD8u, 0x2DDEu },
        { 0x3005u, 0x3007u },
        { 0x3021u, 0x3029u },
        { 0x3031u, 0x3035u },
        { 0x3038u, 0x303Cu },
        { 0x3041u, 0x3096u },
        { 0x309Du, 0x309Fu },
        { 0x30A1u, 0x30FAu },
        { 0x30FCu, 0x30FFu },
        { 0x3105u, 0x312Fu },
        { 0x3131u, 0x318Eu },
        { 0x31A0u, 0x31BFu },
        { 0x31F0u, 0x31FFu },
        { 0x3400u, 0x4DBFu },
        { 0x4E00u, 0xA48Cu },
        { 0xA4D0u, 0xA4FDu },
        { 0xA500u, 0xA60Cu },
        { 0xA610u, 0xA61Fu },
        { 0xA62Au, 0xA62Bu },
        { 0xA640u, 0xA66Eu },
        { 0xA67Fu, 0xA69Du },
        { 0xA6A0u, 0xA6EFu },
        { 0xA717u, 0xA71Fu },
        { 0xA722u, 0xA788u },
        { 0xA78Bu, 0xA7CDu },
        { 0xA7D0u, 0xA7D1u },
        { 0xA7D3u, 0xA7D3u },
        { 0xA7D5u, 0xA7DCu },
        { 0xA7F2u, 0xA801u },
        { 0xA803u, 0xA805u },
        { 0xA807u, 0xA80Au },
        { 0xA80Cu, 0xA822u },
        { 0xA840u, 0xA873u },
        { 0xA882u, 0xA8B3u },
        { 0xA8F2u, 0xA8F7u },
        { 0xA8FBu, 0xA8FBu },
        { 0xA8FDu, 0xA8FEu },
        { 0xA90Au, 0xA925u },
        { 0xA930u, 0xA946u },
        { 0xA960u, 0xA97Cu },
        { 0xA984u, 0xA9B2u },
        { 0xA9CFu, 0xA9CFu },
        { 0xA9E0u, 0xA9E4u },
        { 0xA9E6u, 0xA9EFu },
        { 0xA9FAu, 0xA9FEu },
        { 0xAA00u, 0xAA28u },
        { 0xAA40u, 0xAA42u },
        { 0xAA44u, 0xAA4Bu },
        { 0xAA60u, 0xAA76u },
        { 0xAA7Au, 0xAA7Au },
        { 0xAA7Eu, 0xAAAFu },
        { 0xAAB1u, 0xAAB1u },
        { 0xAAB5u, 0xAAB6u },
        { 0xAAB9u, 0xAABDu },
        { 0xAAC0u, 0xAAC0u },
        { 0xAAC2u, 0xAAC2u },
        { 0xAADBu, 0xAADDu },
        { 0xAAE0u, 0xAAEAu },
        { 0xAAF2u, 0xAAF4u },
        { 0xAB01u, 0xAB06u },
        { 0xAB09u, 0xAB0Eu },
        { 0xAB11u, 0xAB16u },
        { 0xAB20u, 0xAB26u },
        { 0xAB28u, 0xAB2Eu },
        { 0xAB30u, 0xAB5Au },
        { 0xAB5Cu, 0xAB69u },
        { 0xAB70u, 0xABE2u },
        { 0xAC00u, 0xD7A3u },
        { 0xD7B0u, 0xD7C6u },
        { 0xD7CBu, 0xD7FBu },
        { 0xF900u, 0xFA6Du },
        { 0xFA70u, 0xFAD9u },
        { 0xFB00u, 0xFB06u },
        { 0xFB13u, 0xFB17u },
        { 0xFB1Du, 0xFB1Du },
        { 0xFB1Fu, 0xFB28u },
        { 0xFB2Au, 0xFB36u },
        { 0xFB38u, 0xFB3Cu },
        { 0xFB3Eu, 0xFB3Eu },
        { 0xFB40u, 0xFB41u },
        { 0xFB43u, 0xFB44u },
        { 0xFB46u, 0xFBB1u },
        { 0xFBD3u, 0xFC5Du },
        { 0xFC64u, 0xFD3Du },
        { 0xFD50u, 0xFD8Fu },
        { 0xFD92u, 0xFDC7u },
        { 0xFDF0u, 0xFDF9u },
        { 0xFE71u, 0xFE71u },
        { 0xFE73u, 0xFE73u },
        { 0xFE77u, 0xFE77u },
        { 0xFE79u, 0xFE79u },
        { 0xFE7Bu, 0xFE7Bu },
        { 0xFE7Du, 0xFE7Du },
        { 0xFE7Fu, 0xFEFCu },
        { 0xFF21u, 0xFF3Au },
        { 0xFF41u, 0xFF5Au },
        { 0xFF66u, 0xFF9Du },
        { 0xFFA0u, 0xFFBEu },
        { 0xFFC2u, 0xFFC7u },
        { 0xFFCAu, 0xFFCFu },
        { 0xFFD2u, 0xFFD7u },
        { 0xFFDAu, 0xFFDCu },
        { 0x10000u, 0x1000Bu },
        { 0x1000Du, 0x10026u },
        { 0x10028u, 0x1003Au },
        { 0x1003Cu, 0x1003Du },
        { 0x1003Fu, 0x1004Du },
        { 0x10050u, 0x1005Du },
        { 0x10080u, 0x100FAu },
        { 0x10140u, 0x10174u },
        { 0x10280u, 0x1029Cu },
        { 0x102A0u, 0x102D0u },
        { 0x10300u, 0x1031Fu },
        { 0x1032Du, 0x1034Au },
        { 0x10350u, 0x10375u },
        { 0x10380u, 0x1039Du },
        { 0x103A0u, 0x103C3u },
        { 0x103C8u, 0x103CFu },
        { 0x103D1u, 0x103D5u },
        { 0x10400u, 0x1049Du },
        { 0x104B0u, 0x104D3u },
        { 0x104D8u, 0x104FBu },
        { 0x10500u, 0x10527u },
        { 0x10530u, 0x10563u },
        { 0x10570u, 0x1057Au },
        { 0x1057Cu, 0x1058Au },
        { 0x1058Cu, 0x10592u },
        { 0x10594u, 0x10595u },
        { 0x10597u, 0x105A1u },
        { 0x105A3u, 0x105B1u },
        { 0x105B3u, 0x105B9u },
        { 0x105BBu, 0x105BCu },
        { 0x105C0u, 0x105F3u },
        { 0x10600u, 0x10736u },
        { 0x10740u, 0x10755u },
        { 0x10760u, 0x10767u },
        { 0x10780u, 0x10785u },
        { 0x10787u, 0x107B0u },
        { 0x107B2u, 0x107BAu },
        { 0x10800u, 0x10805u },
        { 0x10808u, 0x10808u },
        { 0x1080Au, 0x10835u },
        { 0x10837u, 0x10838u },
        { 0x1083Cu, 0x1083Cu },
        { 0x1083Fu, 0x10855u },
        { 0x10860u, 0x10876u },
        { 0x10880u, 0x1089Eu },
        { 0x108E0u, 0x108F2u },
        { 0x108F4u, 0x108F5u },
        { 0x10900u, 0x10915u },
        { 0x10920u, 0x10939u },
        { 0x10980u, 0x109B7u },
        { 0x109BEu, 0x109BFu },
        { 0x10A00u, 0x10A00u },
        { 0x10A10u, 0x10A13u },
        { 0x10A15u, 0x10A17u },
        { 0x10A19u, 0x10A35u },
        { 0x10A60u, 0x10A7Cu },
        { 0x10A80u, 0x10A9Cu },
        { 0x10AC0u, 0x10AC7u },
        { 0x10AC9u, 0x10AE4u },
        { 0x10B00u, 0x10B35u },
        { 0x10B40u, 0x10B55u },
        { 0x10B60u, 0x10B72u },
        { 0x10B80u, 0x10B91u },
        { 0x10C00u, 0x10C48u },
        { 0x10C80u, 0x10CB2u },
        { 0x10CC0u, 0x10CF2u },
        { 0x10D00u, 0x10D23u },
        { 0x10D4Au, 0x10D65u },
        { 0x10D6Fu, 0x10D85u },
        { 0x10E80u, 0x10EA9u },
        { 0x10EB0u, 0x10EB1u },
        { 0x10EC2u, 0x10EC4u },
        { 0x10F00u, 0x10F1Cu },
        { 0x10F27u, 0x10F27u },
        { 0x10F30u, 0x10F45u },
        { 0x10F70u, 0x10F81u },
        { 0x10FB0u, 0x10FC4u },
        { 0x10FE0u, 0x10FF6u },
        { 0x11003u, 0x11037u },
        { 0x11071u, 0x11072u },
        { 0x11075u, 0x11075u },
        { 0x11083u, 0x110AFu },
        { 0x110D0u, 0x110E8u },
        { 0x11103u, 0x11126u },
        { 0x11144u, 0x11144u },
        { 0x11147u, 0x11147u },
        { 0x11150u, 0x11172u },
        { 0x11176u, 0x11176u },
        { 0x11183u, 0x111B2u },
        { 0x111C1u, 0x111C4u },
        { 0x111DAu, 0x111DAu },
        { 0x111DCu, 0x111DCu },
        { 0x11200u, 0x11211u },
        { 0x11213u, 0x1122Bu },
        { 0x1123Fu, 0x11240u },
        { 0x11280u, 0x11286u },
        { 0x11288u, 0x11288u },
        { 0x1128Au, 0x1128Du },
        { 0x1128Fu, 0x1129Du },
        { 0x1129Fu, 0x112A8u },
        { 0x112B0u, 0x112DEu },
        { 0x11305u, 0x1130Cu },
        { 0x1130Fu, 0x11310u },
        { 0x11313u, 0x11328u },
        { 0x1132Au, 0x11330u },
        { 0x11332u, 0x11333u },
        { 0x11335u, 0x11339u },
        { 0x1133Du, 0x1133Du },
        { 0x11350u, 0x11350u },
        { 0x1135Du, 0x11361u },
        { 0x11380u, 0x11389u },
        { 0x1138Bu, 0x1138Bu },
        { 0x1138Eu, 0x1138Eu },
        { 0x11390u, 0x113B5u },
        { 0x113B7u, 0x113B7u },
        { 0x113D1u, 0x113D1u },
        { 0x113D3u, 0x113D3u },
        { 0x11400u, 0x11434u },
        { 0x11447u, 0x1144Au },
        { 0x1145Fu, 0x11461u },
        { 0x11480u, 0x114AFu },
        { 0x114C4u, 0x114C5u },
        { 0x114C7u, 0x114C7u },
        { 0x11580u, 0x115AEu },
        { 0x115D8u, 0x115DBu },
        { 0x11600u, 0x1162Fu },
        { 0x11644u, 0x11644u },
        { 0x11680u, 0x116AAu },
        { 0x116B8u, 0x116B8u },
        { 0x11700u, 0x1171Au },
        { 0x11740u, 0x11746u },
        { 0x11800u, 0x1182Bu },
        { 0x118A0u, 0x118DFu },
        { 0x118FFu, 0x11906u },
        { 0x11909u, 0x11909u },
        { 0x1190Cu, 0x11913u },
        { 0x11915u, 0x11916u },
        { 0x11918u, 0x1192Fu },
        { 0x1193Fu, 0x1193Fu },
        { 0x11941u, 0x11941u },
        { 0x119A0u, 0x119A7u },
        { 0x119AAu, 0x119D0u },
        { 0x119E1u, 0x119E1u },
        { 0x119E3u, 0x119E3u },
        { 0x11A00u, 0x11A00u },
        { 0x11A0Bu, 0x11A32u },
        { 0x11A3Au, 0x11A3Au },
        { 0x11A50u, 0x11A50u },
        { 0x11A5Cu, 0x11A89u },
        { 0x11A9Du, 0x11A9Du },
        { 0x11AB0u, 0x11AF8u },
        { 0x11BC0u, 0x11BE0u },
        { 0x11C00u, 0x11C08u },
        { 0x11C0Au, 0x11C2Eu },
        { 0x11C40u, 0x11C40u },
        { 0x11C72u, 0x11C8Fu },
        { 0x11D00u, 0x11D06u },
        { 0x11D08u, 0x11D09u },
        { 0x11D0Bu, 0x11D30u },
        { 0x11D46u, 0x11D46u },
        { 0x11D60u, 0x11D65u },
        { 0x11D67u, 0x11D68u },
        { 0x11D6Au, 0x11D89u },
        { 0x11D98u, 0x11D98u },
        { 0x11EE0u, 0x11EF2u },
        { 0x11F02u, 0x11F02u },
        { 0x11F04u, 0x11F10u },
        { 0x11F12u, 0x11F33u },
        { 0x11FB0u, 0x11FB0u },
        { 0x12000u, 0x12399u },
        { 0x12400u, 0x1246Eu },
        { 0x12480u, 0x12543u },
        { 0x12F90u, 0x12FF0u },
        { 0x13000u, 0x1342Fu },
        { 0x13441u, 0x13446u },
        { 0x13460u, 0x143FAu },
        { 0x14400u, 0x14646u },
        { 0x16100u, 0x1611Du },
        { 0x16800u, 0x16A38u },
        { 0x16A40u, 0x16A5Eu },
        { 0x16A70u, 0x16ABEu },
        { 0x16AD0u, 0x16AEDu },
        { 0x16B00u, 0x16B2Fu },
        { 0x16B40u, 0x16B43u },
        { 0x16B63u, 0x16B77u },
        { 0x16B7Du, 0x16B8Fu },
        { 0x16D40u, 0x16D6Cu },
        { 0x16E40u, 0x16E7Fu },
        { 0x16F00u, 0x16F4Au },
        { 0x16F50u, 0x16F50u },
        { 0x16F93u, 0x16F9Fu },
        { 0x16FE0u, 0x16FE1u },
        { 0x16FE3u, 0x16FE3u },
        { 0x17000u, 0x187F7u },
        { 0x18800u, 0x18CD5u },
        { 0x18CFFu, 0x18D08u },
        { 0x1AFF0u, 0x1AFF3u },
        { 0x1AFF5u, 0x1AFFBu },
        { 0x1AFFDu, 0x1AFFEu },
        { 0x1B000u, 0x1B122u },
        { 0x1B132u, 0x1B132u },
        { 0x1B150u, 0x1B152u },
        { 0x1B155u, 0x1B155u },
        { 0x1B164u, 0x1B167u },
        { 0x1B170u, 0x1B2FBu },
        { 0x1BC00u, 0x1BC6Au },
        { 0x1BC70u, 0x1BC7Cu },
        { 0x1BC80u, 0x1BC88u },
        { 0x1BC90u, 0x1BC99u },
        { 0x1D400u, 0x1D454u },
        { 0x1D456u, 0x1D49Cu },
        { 0x1D49Eu, 0x1D49Fu },
        { 0x1D4A2u, 0x1D4A2u },
        { 0x1D4A5u, 0x1D4A6u },
        { 0x1D4A9u, 0x1D4ACu },
        { 0x1D4AEu, 0x1D4B9u },
        { 0x1D4BBu, 0x1D4BBu },
        { 0x1D4BDu, 0x1D4C3u },
        { 0x1D4C5u, 0x1D505u },
        { 0x1D507u, 0x1D50Au },
        { 0x1D50Du, 0x1D514u },
        { 0x1D516u, 0x1D51Cu },
        { 0x1D51Eu, 0x1D539u },
        { 0x1D53Bu, 0x1D53Eu },
        { 0x1D540u, 0x1D544u },
        { 0x1D546u, 0x1D546u },
        { 0x1D54Au, 0x1D550u },
        { 0x1D552u, 0x1D6A5u },
        { 0x1D6A8u, 0x1D6C0u },
        { 0x1D6C2u, 0x1D6DAu },
        { 0x1D6DCu, 0x1D6FAu },
        { 0x1D6FCu, 0x1D714u },
        { 0x1D716u, 0x1D734u },
        { 0x1D736u, 0x1D74Eu },
        { 0x1D750u, 0x1D76Eu },
        { 0x1D770u, 0x1D788u },
        { 0x1D78Au, 0x1D7A8u },
        { 0x1D7AAu, 0x1D7C2u },
        { 0x1D7C4u, 0x1D7CBu },
        { 0x1DF00u, 0x1DF1Eu },
        { 0x1DF25u, 0x1DF2Au },
        { 0x1E030u, 0x1E06Du },
        { 0x1E100u, 0x1E12Cu },
        { 0x1E137u, 0x1E13Du },
        { 0x1E14Eu, 0x1E14Eu },
        { 0x1E290u, 0x1E2ADu },
        { 0x1E2C0u, 0x1E2EBu },
        { 0x1E4D0u, 0x1E4EBu },
        { 0x1E5D0u, 0x1E5EDu },
        { 0x1E5F0u, 0x1E5F0u },
        { 0x1E7E0u, 0x1E7E6u },
        { 0x1E7E8u, 0x1E7EBu },
        { 0x1E7EDu, 0x1E7EEu },
        { 0x1E7F0u, 0x1E7FEu },
        { 0x1E800u, 0x1E8C4u },
        { 0x1E900u, 0x1E943u },
        { 0x1E94Bu, 0x1E94Bu },
        { 0x1EE00u, 0x1EE03u },
        { 0x1EE05u, 0x1EE1Fu },
        { 0x1EE21u, 0x1EE22u },
        { 0x1EE24u, 0x1EE24u },
        { 0x1EE27u, 0x1EE27u },
        { 0x1EE29u, 0x1EE32u },
        { 0x1EE34u, 0x1EE37u },
        { 0x1EE39u, 0x1EE39u },
        { 0x1EE3Bu, 0x1EE3Bu },
        { 0x1EE42u, 0x1EE42u },
        { 0x1EE47u, 0x1EE47u },
        { 0x1EE49u, 0x1EE49u },
        { 0x1EE4Bu, 0x1EE4Bu },
        { 0x1EE4Du, 0x1EE4Fu },
        { 0x1EE51u, 0x1EE52u },
        { 0x1EE54u, 0x1EE54u },
        { 0x1EE57u, 0x1EE57u },
        { 0x1EE59u, 0x1EE59u },
        { 0x1EE5Bu, 0x1EE5Bu },
        { 0x1EE5Du, 0x1EE5Du },
        { 0x1EE5Fu, 0x1EE5Fu },
        { 0x1EE61u, 0x1EE62u },
        { 0x1EE64u, 0x1EE64u },
        { 0x1EE67u, 0x1EE6Au },
        { 0x1EE6Cu, 0x1EE72u },
        { 0x1EE74u, 0x1EE77u },
        { 0x1EE79u, 0x1EE7Cu },
        { 0x1EE7Eu, 0x1EE7Eu },
        { 0x1EE80u, 0x1EE89u },
        { 0x1EE8Bu, 0x1EE9Bu },
        { 0x1EEA1u, 0x1EEA3u },
        { 0x1EEA5u, 0x1EEA9u },
        { 0x1EEABu, 0x1EEBBu },
        { 0x20000u, 0x2A6DFu },
        { 0x2A700u, 0x2B739u },
        { 0x2B740u, 0x2B81Du },
        { 0x2B820u, 0x2CEA1u },
        { 0x2CEB0u, 0x2EBE0u },
        { 0x2EBF0u, 0x2EE5Du },
        { 0x2F800u, 0x2FA1Du },
        { 0x30000u, 0x3134Au },
        { 0x31350u, 0x323AFu },
    };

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
        const UnicodeRange* it = std::lower_bound(
            ranges,
            end,
            cp,
            [](const UnicodeRange& r, uint32_t val) { return r.hi < val; });
        return it != end && cp >= it->lo;
    }

    /**
     * @brief Check if a Unicode scalar value satisfies UAX #31 XID_Start (non-ASCII).
     * @param cp Unicode codepoint value.
     * @return True when cp is a valid non-ASCII identifier start character.
     */
    bool isUnicodeXidStart(uint32_t cp)
    {
        // [ISO/IEC 14882:2024 §5.10] P1949R7 UAX #31 XID_Start identifier start.
        if (cp < 0x80u || (cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0x10FFFFu) {
            return false;
        }
        return inUnicodeRanges(cp, kXidStartRanges, sizeof(kXidStartRanges) / sizeof(kXidStartRanges[0]));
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
        if (cp < 0x80u || (cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0x10FFFFu) {
            return false;
        }
        return inUnicodeRanges(
            cp,
            kXidContinueExtraRanges,
            sizeof(kXidContinueExtraRanges) / sizeof(kXidContinueExtraRanges[0]));
    }

    /**
     * @brief Check if a UCN codepoint is valid in C++23 identifiers or literals.
     * @param cp Unicode codepoint value.
     * @param forIdentifier True when validating an identifier UCN.
     * @param isIdentStart True when validating the first character of an identifier.
     * @return True when codepoint satisfies ISO §5.3 and §5.10 rules.
     */
    bool isValidUcnCodepoint(uint32_t cp, bool forIdentifier, bool isIdentStart = false)
    {
        if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            return false;
        }
        if (forIdentifier) {
            return isIdentStart ? isUnicodeXidStart(cp) : isUnicodeXidContinue(cp);
        }
        return true;
    }

    /**
     * @brief Look up a Unicode character codepoint for a C++23 named escape.
     * @param name Character name inside braces.
     * @param outCp Output Unicode scalar value.
     * @return True when the name maps to a known Unicode scalar value.
     */
    bool lookupNamedEscape(std::string_view name, uint32_t& outCp)
    {
        if (name.empty()) {
            return false;
        }
        for (char c : name) {
            const bool valid = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-';
            if (!valid) {
                return false;
            }
        }

        if (name.starts_with("LATIN CAPITAL LETTER ") && name.size() == 22) {
            const char letter = name[21];
            if (letter >= 'A' && letter <= 'Z') {
                outCp = static_cast<uint32_t>(letter);
                return true;
            }
        }
        if (name.starts_with("LATIN SMALL LETTER ") && name.size() == 20) {
            const char letter = name[19];
            if (letter >= 'A' && letter <= 'Z') {
                outCp = static_cast<uint32_t>('a' + (letter - 'A'));
                return true;
            }
        }

        struct NamedEntry {
            std::string_view key;
            uint32_t cp;
        };
        static constexpr NamedEntry kTable[] = {
            { "NULL", 0x0000u },
            { "BELL", 0x0007u },
            { "BACKSPACE", 0x0008u },
            { "CHARACTER TABULATION", 0x0009u },
            { "LINE FEED", 0x000Au },
            { "CARRIAGE RETURN", 0x000Du },
            { "SPACE", 0x0020u },
            { "EXCLAMATION MARK", 0x0021u },
            { "QUOTATION MARK", 0x0022u },
            { "NUMBER SIGN", 0x0023u },
            { "DOLLAR SIGN", 0x0024u },
            { "PERCENT SIGN", 0x0025u },
            { "AMPERSAND", 0x0026u },
            { "APOSTROPHE", 0x0027u },
            { "LEFT PARENTHESIS", 0x0028u },
            { "RIGHT PARENTHESIS", 0x0029u },
            { "ASTERISK", 0x002Au },
            { "PLUS SIGN", 0x002Bu },
            { "COMMA", 0x002Cu },
            { "HYPHEN-MINUS", 0x002Du },
            { "FULL STOP", 0x002Eu },
            { "SOLIDUS", 0x002Fu },
            { "DIGIT ZERO", 0x0030u },
            { "DIGIT ONE", 0x0031u },
            { "DIGIT TWO", 0x0032u },
            { "DIGIT THREE", 0x0033u },
            { "DIGIT FOUR", 0x0034u },
            { "DIGIT FIVE", 0x0035u },
            { "DIGIT SIX", 0x0036u },
            { "DIGIT SEVEN", 0x0037u },
            { "DIGIT EIGHT", 0x0038u },
            { "DIGIT NINE", 0x0039u },
            { "COLON", 0x003Au },
            { "SEMICOLON", 0x003Bu },
            { "LESS-THAN SIGN", 0x003Cu },
            { "EQUALS SIGN", 0x003Du },
            { "GREATER-THAN SIGN", 0x003Eu },
            { "QUESTION MARK", 0x003Fu },
            { "COMMERCIAL AT", 0x0040u },
            { "LEFT SQUARE BRACKET", 0x005Bu },
            { "REVERSE SOLIDUS", 0x005Cu },
            { "RIGHT SQUARE BRACKET", 0x005Du },
            { "CIRCUMFLEX ACCENT", 0x005Eu },
            { "LOW LINE", 0x005Fu },
            { "GRAVE ACCENT", 0x0060u },
            { "LEFT CURLY BRACKET", 0x007Bu },
            { "VERTICAL LINE", 0x007Cu },
            { "RIGHT CURLY BRACKET", 0x007Du },
            { "TILDE", 0x007Eu },
            { "NO-BREAK SPACE", 0x00A0u },
            { "GREEK CAPITAL LETTER OMEGA", 0x03A9u },
            { "GREEK SMALL LETTER ALPHA", 0x03B1u },
            { "GREEK SMALL LETTER BETA", 0x03B2u },
            { "GREEK SMALL LETTER PI", 0x03C0u },
            { "EURO SIGN", 0x20ACu },
            { "SNOWMAN", 0x2603u },
            { "WHITE SMILING FACE", 0x263Au },
            { "CAT FACE", 0x1F431u },
        };
        for (const auto& entry : kTable) {
            if (entry.key == name) {
                outCp = entry.cp;
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Classify a standard C++23 integer literal suffix.
     * @param suf Candidate suffix string.
     * @param outUnsigned Set true for u/U suffix.
     * @param outLong Set true for l/L/z/Z suffix.
     * @param outLongLong Set true for ll or LL suffix.
     * @param outSize Set true for C++23 z/Z suffix.
     * @return True when suf is a standard C++23 integer suffix.
     */
    bool parseBuiltinIntSuffix(std::string_view suf, bool& outUnsigned, bool& outLong, bool& outLongLong, bool& outSize)
    {
        if (suf.empty()) {
            return true;
        }
        struct IntSufSpec {
            std::string_view text;
            bool u;
            bool l;
            bool ll;
            bool z;
        };
        static constexpr IntSufSpec kSpecs[] = {
            { "u", true, false, false, false },
            { "U", true, false, false, false },
            { "l", false, true, false, false },
            { "L", false, true, false, false },
            { "ll", false, true, true, false },
            { "LL", false, true, true, false },
            { "ul", true, true, false, false },
            { "uL", true, true, false, false },
            { "Ul", true, true, false, false },
            { "UL", true, true, false, false },
            { "lu", true, true, false, false },
            { "Lu", true, true, false, false },
            { "lU", true, true, false, false },
            { "LU", true, true, false, false },
            { "ull", true, true, true, false },
            { "uLL", true, true, true, false },
            { "Ull", true, true, true, false },
            { "ULL", true, true, true, false },
            { "llu", true, true, true, false },
            { "llU", true, true, true, false },
            { "LLu", true, true, true, false },
            { "LLU", true, true, true, false },
            { "z", false, true, false, true },
            { "Z", false, true, false, true },
            { "uz", true, true, false, true },
            { "uZ", true, true, false, true },
            { "Uz", true, true, false, true },
            { "UZ", true, true, false, true },
            { "zu", true, true, false, true },
            { "zU", true, true, false, true },
            { "Zu", true, true, false, true },
            { "ZU", true, true, false, true },
        };
        for (const auto& s : kSpecs) {
            if (s.text == suf) {
                outUnsigned = s.u;
                outLong = s.l;
                outLongLong = s.ll;
                outSize = s.z;
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Map an identifier lexeme to a C++23 keyword, alternative token, or Identifier.
     * @param text Scanned identifier text.
     * @return Matching TokenKind.
     */
    TokenKind classifyKeyword(const std::string& text)
    {
        if (text == "int") {
            return TokenKind::KwInt;
        }
        if (text == "long") {
            return TokenKind::KwLong;
        }
        if (text == "short") {
            return TokenKind::KwShort;
        }
        if (text == "char") {
            return TokenKind::KwChar;
        }
        if (text == "signed") {
            return TokenKind::KwSigned;
        }
        if (text == "unsigned") {
            return TokenKind::KwUnsigned;
        }
        if (text == "bool") {
            return TokenKind::KwBool;
        }
        if (text == "float") {
            return TokenKind::KwFloat;
        }
        if (text == "double") {
            return TokenKind::KwDouble;
        }
        if (text == "void") {
            return TokenKind::KwVoid;
        }
        if (text == "return") {
            return TokenKind::KwReturn;
        }
        if (text == "if") {
            return TokenKind::KwIf;
        }
        if (text == "else") {
            return TokenKind::KwElse;
        }
        if (text == "while") {
            return TokenKind::KwWhile;
        }
        if (text == "for") {
            return TokenKind::KwFor;
        }
        if (text == "do") {
            return TokenKind::KwDo;
        }
        if (text == "switch") {
            return TokenKind::KwSwitch;
        }
        if (text == "case") {
            return TokenKind::KwCase;
        }
        if (text == "default") {
            return TokenKind::KwDefault;
        }
        if (text == "goto") {
            return TokenKind::KwGoto;
        }
        if (text == "break") {
            return TokenKind::KwBreak;
        }
        if (text == "continue") {
            return TokenKind::KwContinue;
        }
        if (text == "true") {
            return TokenKind::KwTrue;
        }
        if (text == "false") {
            return TokenKind::KwFalse;
        }
        if (text == "nullptr") {
            return TokenKind::KwNullptr;
        }
        if (text == "extern") {
            return TokenKind::KwExtern;
        }
        if (text == "struct") {
            return TokenKind::KwStruct;
        }
        if (text == "class") {
            return TokenKind::KwClass;
        }
        if (text == "enum") {
            return TokenKind::KwEnum;
        }
        if (text == "namespace") {
            return TokenKind::KwNamespace;
        }
        if (text == "using") {
            return TokenKind::KwUsing;
        }
        if (text == "typedef") {
            return TokenKind::KwTypedef;
        }
        if (text == "const") {
            return TokenKind::KwConst;
        }
        if (text == "volatile") {
            return TokenKind::KwVolatile;
        }
        if (text == "static") {
            return TokenKind::KwStatic;
        }
        if (text == "inline" || text == "__inline" || text == "__inline__") {
            return TokenKind::KwInline;
        }
        if (text == "constexpr") {
            return TokenKind::KwConstexpr;
        }
        if (text == "static_assert") {
            return TokenKind::KwStaticAssert;
        }
        if (text == "sizeof") {
            return TokenKind::KwSizeof;
        }
        if (text == "alignof") {
            return TokenKind::KwAlignof;
        }
        if (text == "asm" || text == "__asm__") {
            return TokenKind::KwAsm;
        }
        if (text == "template") {
            return TokenKind::KwTemplate;
        }
        if (text == "typename") {
            return TokenKind::KwTypename;
        }
        if (text == "concept") {
            return TokenKind::KwConcept;
        }
        if (text == "requires") {
            return TokenKind::KwRequires;
        }
        if (text == "consteval") {
            return TokenKind::KwConsteval;
        }
        if (text == "virtual") {
            return TokenKind::KwVirtual;
        }
        if (text == "override") {
            return TokenKind::KwOverride;
        }
        if (text == "final") {
            return TokenKind::KwFinal;
        }
        if (text == "dynamic_cast") {
            return TokenKind::KwDynamicCast;
        }
        if (text == "typeid") {
            return TokenKind::KwTypeid;
        }
        if (text == "try") {
            return TokenKind::KwTry;
        }
        if (text == "catch") {
            return TokenKind::KwCatch;
        }
        if (text == "throw") {
            return TokenKind::KwThrow;
        }
        if (text == "noexcept") {
            return TokenKind::KwNoexcept;
        }
        if (text == "auto") {
            return TokenKind::KwAuto;
        }
        if (text == "export") {
            return TokenKind::KwExport;
        }
        if (text == "co_await") {
            return TokenKind::KwCoAwait;
        }
        if (text == "co_yield") {
            return TokenKind::KwCoYield;
        }
        if (text == "co_return") {
            return TokenKind::KwCoReturn;
        }
        if (text == "public") {
            return TokenKind::KwPublic;
        }
        if (text == "private") {
            return TokenKind::KwPrivate;
        }
        if (text == "static_cast") {
            return TokenKind::KwStaticCast;
        }
        if (text == "reinterpret_cast") {
            return TokenKind::KwReinterpretCast;
        }
        if (text == "const_cast") {
            return TokenKind::KwConstCast;
        }
        if (text == "this") {
            return TokenKind::KwThis;
        }
        if (text == "decltype") {
            return TokenKind::KwDecltype;
        }
        if (text == "new") {
            return TokenKind::KwNew;
        }
        if (text == "delete") {
            return TokenKind::KwDelete;
        }
        if (text == "__attribute__") {
            return TokenKind::KwAttribute;
        }
        if (text == "union") {
            return TokenKind::KwUnion;
        }
        if (text == "protected") {
            return TokenKind::KwProtected;
        }
        if (text == "friend") {
            return TokenKind::KwFriend;
        }
        if (text == "mutable") {
            return TokenKind::KwMutable;
        }
        if (text == "explicit") {
            return TokenKind::KwExplicit;
        }
        if (text == "constinit" || text == "__constinit") {
            return TokenKind::KwConstinit;
        }
        if (text == "thread_local") {
            return TokenKind::KwThreadLocal;
        }
        if (text == "alignas") {
            return TokenKind::KwAlignas;
        }
        if (text == "char8_t") {
            return TokenKind::KwChar8;
        }
        if (text == "char16_t") {
            return TokenKind::KwChar16;
        }
        if (text == "char32_t") {
            return TokenKind::KwChar32;
        }
        if (text == "wchar_t") {
            return TokenKind::KwWchar;
        }
        // [ISO/IEC 14882:2024 §5.5] Alternative operator tokens.
        if (text == "and") {
            return TokenKind::AmpAmp;
        }
        if (text == "and_eq") {
            return TokenKind::AmpEqual;
        }
        if (text == "bitand") {
            return TokenKind::Amp;
        }
        if (text == "bitor") {
            return TokenKind::Pipe;
        }
        if (text == "compl") {
            return TokenKind::Tilde;
        }
        if (text == "not") {
            return TokenKind::Bang;
        }
        if (text == "not_eq") {
            return TokenKind::BangEqual;
        }
        if (text == "or") {
            return TokenKind::PipePipe;
        }
        if (text == "or_eq") {
            return TokenKind::PipeEqual;
        }
        if (text == "xor") {
            return TokenKind::Caret;
        }
        if (text == "xor_eq") {
            return TokenKind::CaretEqual;
        }
        return TokenKind::Identifier;
    }

    /**
     * @brief Construct a Token with default literal fields.
     * @param kind Token kind.
     * @param lexeme Token text payload.
     * @param loc Source start location.
     * @return Initialized Token value.
     */
    Token makeToken(TokenKind kind, std::string lexeme, const SourceLocation& loc)
    {
        Token tok;
        tok.kind = kind;
        tok.lexeme = std::move(lexeme);
        tok.location = loc;
        return tok;
    }

    /**
     * @brief Check if raw[pos..] begins a C++23 raw string literal prefix.
     * @param raw Raw input buffer.
     * @param pos Candidate start byte index.
     * @param outPrefixLen Output byte length through the opening quote.
     * @return True when a valid raw string prefix starts at pos.
     */
    bool matchRawPrefix(const std::string& raw, size_t pos, size_t& outPrefixLen)
    {
        if (pos > 0 && isAsciiIdentContinue(raw[pos - 1])) {
            return false;
        }
        if (pos + 3 < raw.size() && raw[pos] == 'u' && raw[pos + 1] == '8' && raw[pos + 2] == 'R' && raw[pos + 3] == '"') {
            outPrefixLen = 4;
            return true;
        }
        if (pos + 2 < raw.size() && (raw[pos] == 'u' || raw[pos] == 'U' || raw[pos] == 'L') && raw[pos + 1] == 'R' && raw[pos + 2] == '"') {
            outPrefixLen = 3;
            return true;
        }
        if (pos + 1 < raw.size() && raw[pos] == 'R' && raw[pos + 1] == '"') {
            outPrefixLen = 2;
            return true;
        }
        return false;
    }

} // namespace

Lexer::Lexer(const SourceManager& sourceManager, DiagnosticsEngine& diagnostics, uint32_t fileId)
    : sourceManager_(sourceManager)
    , diagnostics_(diagnostics)
    , fileId_(fileId)
{
    const SourceFile* file = sourceManager_.getFile(fileId_);
    if (file == nullptr) {
        return;
    }
    spliceRawStringAware(file->content);
}

void Lexer::spliceRawStringAware(const std::string& raw)
{
    // [ISO/IEC 14882:2024 §5.2] Phase 1 & 2: normalize CRLF and splice lines outside raw string literals.
    buffer_.reserve(raw.size());
    originalOffsets_.reserve(raw.size());

    auto pushByte = [&](char c, size_t off) {
        buffer_.push_back(c);
        originalOffsets_.push_back(static_cast<uint32_t>(off));
    };

    bool inLineComment = false;
    bool inBlockComment = false;
    bool inStr = false;
    bool inChar = false;

    for (size_t idx = 0; idx < raw.size(); ++idx) {
        const char ch = raw[idx];
        if (ch == '\r' && (idx + 1) < raw.size() && raw[idx + 1] == '\n') {
            continue;
        }

        if (!inLineComment && !inBlockComment && !inStr && !inChar) {
            size_t prefLen = 0;
            if (matchRawPrefix(raw, idx, prefLen)) {
                const size_t delimStart = idx + prefLen;
                size_t delimEnd = delimStart;
                while (delimEnd < raw.size() && raw[delimEnd] != '(' && raw[delimEnd] != ')'
                    && raw[delimEnd] != '\\' && std::isspace(static_cast<unsigned char>(raw[delimEnd])) == 0
                    && (delimEnd - delimStart) <= 16) {
                    ++delimEnd;
                }
                if (delimEnd < raw.size() && raw[delimEnd] == '(') {
                    const std::string_view delim(raw.data() + delimStart, delimEnd - delimStart);
                    for (size_t k = idx; k <= delimEnd; ++k) {
                        if (raw[k] == '\r' && k + 1 < raw.size() && raw[k + 1] == '\n') {
                            continue;
                        }
                        pushByte(raw[k], k);
                    }
                    idx = delimEnd + 1;
                    while (idx < raw.size()) {
                        if (raw[idx] == '\r' && idx + 1 < raw.size() && raw[idx + 1] == '\n') {
                            ++idx;
                            continue;
                        }
                        if (raw[idx] == ')' && idx + 1 + delim.size() < raw.size()
                            && std::string_view(raw.data() + idx + 1, delim.size()) == delim
                            && raw[idx + 1 + delim.size()] == '"') {
                            for (size_t k = 0; k <= delim.size() + 1; ++k) {
                                pushByte(raw[idx + k], idx + k);
                            }
                            idx += delim.size() + 1;
                            break;
                        }
                        pushByte(raw[idx], idx);
                        ++idx;
                    }
                    if (idx >= raw.size()) {
                        break;
                    }
                    continue;
                }
            }
        }

        if (ch == '\\') {
            if ((idx + 1) < raw.size() && raw[idx + 1] == '\n') {
                ++idx;
                continue;
            }
            if ((idx + 2) < raw.size() && raw[idx + 1] == '\r' && raw[idx + 2] == '\n') {
                idx += 2;
                continue;
            }
        }

        if (inLineComment) {
            if (ch == '\n') {
                inLineComment = false;
            }
        } else if (inBlockComment) {
            if (ch == '*' && (idx + 1) < raw.size() && raw[idx + 1] == '/') {
                inBlockComment = false;
            }
        } else if (inStr) {
            if (ch == '\\' && (idx + 1) < raw.size()) {
                pushByte(ch, idx);
                ++idx;
                pushByte(raw[idx], idx);
                continue;
            }
            if (ch == '"') {
                inStr = false;
            }
        } else if (inChar) {
            if (ch == '\\' && (idx + 1) < raw.size()) {
                pushByte(ch, idx);
                ++idx;
                pushByte(raw[idx], idx);
                continue;
            }
            if (ch == '\'') {
                inChar = false;
            }
        } else {
            if (ch == '/' && (idx + 1) < raw.size() && raw[idx + 1] == '/') {
                inLineComment = true;
            } else if (ch == '/' && (idx + 1) < raw.size() && raw[idx + 1] == '*') {
                inBlockComment = true;
            } else if (ch == '"') {
                inStr = true;
            } else if (ch == '\'') {
                inChar = true;
            }
        }

        pushByte(ch, idx);
    }
}

std::vector<Token> Lexer::tokenize()
{
    std::vector<Token> tokens;
    while (true) {
        Token tok = nextToken();
        tokens.push_back(tok);
        if (tok.kind == TokenKind::EndOfFile) {
            break;
        }
    }
    return tokens;
}

Token Lexer::nextToken()
{
    skipWhitespaceAndComments();

    if (cursor_ >= buffer_.size()) {
        return makeToken(TokenKind::EndOfFile, "", locationAt(cursor_));
    }

    const size_t start = cursor_;
    const SourceLocation loc = locationAt(start);

    // [ISO/IEC 14882:2024 §5.13.5] Prefixed raw, UTF-8, UTF-16, UTF-32, and wide literals.
    if (peek() == 'u' && peek(1) == '8') {
        if (peek(2) == 'R' && peek(3) == '"') {
            cursor_ += 4;
            return scanStringOrCharLiteral(start, LiteralEncoding::Utf8, false, true, loc);
        }
        if (peek(2) == '"' || peek(2) == '\'') {
            const bool isChar = (peek(2) == '\'');
            cursor_ += 3;
            return scanStringOrCharLiteral(start, LiteralEncoding::Utf8, isChar, false, loc);
        }
    }
    if (peek() == 'u' || peek() == 'U' || peek() == 'L') {
        const LiteralEncoding enc = (peek() == 'u')
            ? LiteralEncoding::Utf16
            : (peek() == 'U' ? LiteralEncoding::Utf32 : LiteralEncoding::Wide);
        if (peek(1) == 'R' && peek(2) == '"') {
            cursor_ += 3;
            return scanStringOrCharLiteral(start, enc, false, true, loc);
        }
        if (peek(1) == '"' || peek(1) == '\'') {
            const bool isChar = (peek(1) == '\'');
            cursor_ += 2;
            return scanStringOrCharLiteral(start, enc, isChar, false, loc);
        }
    }
    if (peek() == 'R' && peek(1) == '"') {
        cursor_ += 2;
        return scanStringOrCharLiteral(start, LiteralEncoding::Ordinary, false, true, loc);
    }

    // [ISO/IEC 14882:2024 §5.10] ASCII, UTF-8, and UCN identifiers.
    const unsigned char u0 = static_cast<unsigned char>(peek());
    if (isAsciiIdentStart(static_cast<char>(u0))
        || (peek() == '\\' && (peek(1) == 'u' || peek(1) == 'U' || peek(1) == 'N'))
        || u0 >= 0x80u) {
        if (u0 >= 0x80u) {
            uint32_t cp = 0;
            size_t len = 0;
            if (!decodeUtf8At(buffer_, cursor_, cp, len) || !isUnicodeXidStart(cp)) {
                cursor_ += (len > 0) ? len : 1;
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UTF-8 identifier start");
                return nextToken();
            }
        }
        return scanIdentifierOrUcn(start, loc);
    }

    const char ch = advance();

    // [ISO/IEC 14882:2024 §5.13.2, §5.13.4] Integer, octal, hex float, and decimal float literals.
    if (std::isdigit(static_cast<unsigned char>(ch)) != 0
        || (ch == '.' && std::isdigit(static_cast<unsigned char>(peek())) != 0)) {
        return scanNumericLiteral(start, ch, loc);
    }

    // [ISO/IEC 14882:2024 §5.13.3] Ordinary character literal.
    if (ch == '\'') {
        return scanStringOrCharLiteral(start, LiteralEncoding::Ordinary, true, false, loc);
    }

    // [ISO/IEC 14882:2024 §5.13.5] Ordinary string literal.
    if (ch == '"') {
        return scanStringOrCharLiteral(start, LiteralEncoding::Ordinary, false, false, loc);
    }

    switch (ch) {
    case '(':
        return makeToken(TokenKind::LParen, "(", loc);
    case ')':
        return makeToken(TokenKind::RParen, ")", loc);
    case '{':
        return makeToken(TokenKind::LBrace, "{", loc);
    case '}':
        return makeToken(TokenKind::RBrace, "}", loc);
    case '[':
        return makeToken(TokenKind::LBracket, "[", loc);
    case ']':
        return makeToken(TokenKind::RBracket, "]", loc);
    case ',':
        return makeToken(TokenKind::Comma, ",", loc);
    case ';':
        return makeToken(TokenKind::Semicolon, ";", loc);
    case '.':
        // [ISO/IEC 14882:2024 §5.12] Lex three consecutive dots as an ellipsis token.
        if (peek() == '.' && peek(1) == '.') {
            advance();
            advance();
            return makeToken(TokenKind::Ellipsis, "...", loc);
        }
        if (peek() == '*') {
            advance();
            return makeToken(TokenKind::DotStar, ".*", loc);
        }
        return makeToken(TokenKind::Dot, ".", loc);
    case '?':
        return makeToken(TokenKind::Question, "?", loc);
    case ':':
        if (peek() == ':') {
            advance();
            return makeToken(TokenKind::ColonColon, "::", loc);
        }
        if (peek() == '>') {
            advance();
            return makeToken(TokenKind::RBracket, ":>", loc);
        }
        return makeToken(TokenKind::Colon, ":", loc);
    case '+':
        if (peek() == '+') {
            advance();
            return makeToken(TokenKind::PlusPlus, "++", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::PlusEqual, "+=", loc);
        }
        return makeToken(TokenKind::Plus, "+", loc);
    case '-':
        if (peek() == '>') {
            advance();
            if (peek() == '*') {
                advance();
                return makeToken(TokenKind::ArrowStar, "->*", loc);
            }
            return makeToken(TokenKind::Arrow, "->", loc);
        }
        if (peek() == '-') {
            advance();
            return makeToken(TokenKind::MinusMinus, "--", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::MinusEqual, "-=", loc);
        }
        return makeToken(TokenKind::Minus, "-", loc);
    case '*':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::StarEqual, "*=", loc);
        }
        return makeToken(TokenKind::Star, "*", loc);
    case '/':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::SlashEqual, "/=", loc);
        }
        return makeToken(TokenKind::Slash, "/", loc);
    case '%':
        if (peek() == '>') {
            advance();
            return makeToken(TokenKind::RBrace, "%>", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::PercentEqual, "%=", loc);
        }
        return makeToken(TokenKind::Percent, "%", loc);
    case '&':
        if (peek() == '&') {
            advance();
            return makeToken(TokenKind::AmpAmp, "&&", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::AmpEqual, "&=", loc);
        }
        return makeToken(TokenKind::Amp, "&", loc);
    case '|':
        if (peek() == '|') {
            advance();
            return makeToken(TokenKind::PipePipe, "||", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::PipeEqual, "|=", loc);
        }
        return makeToken(TokenKind::Pipe, "|", loc);
    case '^':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::CaretEqual, "^=", loc);
        }
        return makeToken(TokenKind::Caret, "^", loc);
    case '~':
        return makeToken(TokenKind::Tilde, "~", loc);
    case '!':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::BangEqual, "!=", loc);
        }
        return makeToken(TokenKind::Bang, "!", loc);
    case '=':
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::EqualEqual, "==", loc);
        }
        return makeToken(TokenKind::Equal, "=", loc);
    case '<':
        // [ISO/IEC 14882:2024 §5.4] Maximal-munch <:: exception before :: or > tokens.
        if (peek() == ':') {
            const char next1 = peek(1);
            const char next2 = peek(2);
            if (!(next1 == ':' && next2 != ':' && next2 != '>')) {
                advance();
                return makeToken(TokenKind::LBracket, "<:", loc);
            }
            return makeToken(TokenKind::Less, "<", loc);
        }
        if (peek() == '%') {
            advance();
            return makeToken(TokenKind::LBrace, "<%", loc);
        }
        if (peek() == '<') {
            advance();
            if (peek() == '=') {
                advance();
                return makeToken(TokenKind::ShiftLeftEqual, "<<=", loc);
            }
            return makeToken(TokenKind::ShiftLeft, "<<", loc);
        }
        if (peek() == '=') {
            advance();
            if (peek() == '>') {
                advance();
                return makeToken(TokenKind::Spaceship, "<=>", loc);
            }
            return makeToken(TokenKind::LessEqual, "<=", loc);
        }
        return makeToken(TokenKind::Less, "<", loc);
    case '>':
        if (peek() == '>') {
            advance();
            if (peek() == '=') {
                advance();
                return makeToken(TokenKind::ShiftRightEqual, ">>=", loc);
            }
            return makeToken(TokenKind::ShiftRight, ">>", loc);
        }
        if (peek() == '=') {
            advance();
            return makeToken(TokenKind::GreaterEqual, ">=", loc);
        }
        return makeToken(TokenKind::Greater, ">", loc);
    default:
        diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, std::string(1, ch));
        return nextToken();
    }
}

Token Lexer::scanIdentifierOrUcn(size_t start, const SourceLocation& loc)
{
    (void)start;
    std::string text;
    while (cursor_ < buffer_.size()) {
        const bool isStart = text.empty();
        const char ch = peek();
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (isStart ? isAsciiIdentStart(ch) : isAsciiIdentContinue(ch)) {
            text.push_back(advance());
            continue;
        }
        if (ch == '\\' && peek(1) == 'N') {
            advance();
            advance();
            if (peek() != '{') {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "expected '{' after \\N");
                continue;
            }
            advance();
            std::string name;
            while (cursor_ < buffer_.size() && peek() != '}') {
                name.push_back(advance());
            }
            const bool closed = (peek() == '}');
            if (closed) {
                advance();
            }
            uint32_t cp = 0;
            if (!closed || !lookupNamedEscape(name, cp) || !isValidUcnCodepoint(cp, true, isStart)) {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid named UCN in identifier");
            } else {
                appendUtf8(text, cp);
            }
            continue;
        }
        if (ch == '\\' && (peek(1) == 'u' || peek(1) == 'U')) {
            const bool isWideUcn = (peek(1) == 'U');
            advance();
            advance();
            uint32_t cp = 0;
            bool ok = true;
            if (!isWideUcn && peek() == '{') {
                advance();
                size_t digits = 0;
                while (cursor_ < buffer_.size() && peek() != '}') {
                    uint32_t dv = 0;
                    if (!hexDigitValue(advance(), dv)) {
                        ok = false;
                        break;
                    }
                    if (ok) {
                        cp = (cp << 4) | dv;
                        if (cp > 0x10FFFFu) {
                            ok = false;
                        }
                    }
                    ++digits;
                }
                if (peek() == '}') {
                    advance();
                } else {
                    ok = false;
                }
                if (digits == 0) {
                    ok = false;
                }
            } else {
                const size_t need = isWideUcn ? 8u : 4u;
                for (size_t i = 0; i < need; ++i) {
                    uint32_t dv = 0;
                    if (cursor_ >= buffer_.size() || !hexDigitValue(advance(), dv)) {
                        ok = false;
                        break;
                    }
                    cp = (cp << 4) | dv;
                }
            }
            if (!ok || !isValidUcnCodepoint(cp, true, isStart)) {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UCN in identifier");
            } else {
                appendUtf8(text, cp);
            }
            continue;
        }
        if (uch >= 0x80u) {
            uint32_t cp = 0;
            size_t len = 0;
            if (!decodeUtf8At(buffer_, cursor_, cp, len)) {
                advance();
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UTF-8 identifier byte");
                continue;
            }
            if (!(isStart ? isUnicodeXidStart(cp) : isUnicodeXidContinue(cp))) {
                break;
            }
            text.append(buffer_, cursor_, len);
            cursor_ += len;
            continue;
        }
        break;
    }

    const TokenKind kind = classifyKeyword(text);
    return makeToken(kind, std::move(text), loc);
}

Token Lexer::scanNumericLiteral(size_t start, char firstChar, const SourceLocation& loc)
{
    bool isHex = false;
    bool isFloatLit = false;
    uint64_t value = 0;
    std::string numClean;

    if (firstChar == '0' && (peek() == 'x' || peek() == 'X')) {
        isHex = true;
        advance();
        numClean = "0x";
        while (std::isxdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
            const char digit = advance();
            if (digit == '\'') {
                continue;
            }
            numClean.push_back(digit);
            uint32_t dv = 0;
            hexDigitValue(digit, dv);
            value = (value * 16ULL) + dv;
        }
        if (peek() == '.') {
            isFloatLit = true;
            numClean.push_back(advance());
            while (std::isxdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                const char digit = advance();
                if (digit != '\'') {
                    numClean.push_back(digit);
                }
            }
        }
        if (peek() == 'p' || peek() == 'P') {
            isFloatLit = true;
            numClean.push_back(advance());
            if (peek() == '+' || peek() == '-') {
                numClean.push_back(advance());
            }
            while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                const char digit = advance();
                if (digit != '\'') {
                    numClean.push_back(digit);
                }
            }
        }
    } else if (firstChar == '0' && (peek() == 'b' || peek() == 'B')) {
        isHex = true;
        advance();
        while (peek() == '0' || peek() == '1' || peek() == '\'') {
            const char digit = advance();
            if (digit == '\'') {
                continue;
            }
            value = (value * 2ULL) + static_cast<uint64_t>(digit - '0');
        }
    } else {
        isFloatLit = (firstChar == '.');
        numClean.push_back(firstChar);
        if (firstChar != '.') {
            while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                const char digit = advance();
                if (digit != '\'') {
                    numClean.push_back(digit);
                }
            }
            if (peek() == '.' && peek(1) != '.') {
                isFloatLit = true;
                numClean.push_back(advance());
            }
        }
        if (isFloatLit) {
            while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                const char digit = advance();
                if (digit != '\'') {
                    numClean.push_back(digit);
                }
            }
        }
        if (peek() == 'e' || peek() == 'E') {
            const char next1 = peek(1);
            const char next2 = peek(2);
            const bool hasExpDigits = (std::isdigit(static_cast<unsigned char>(next1)) != 0)
                || ((next1 == '+' || next1 == '-') && std::isdigit(static_cast<unsigned char>(next2)) != 0);
            if (hasExpDigits) {
                isFloatLit = true;
                numClean.push_back(advance());
                if (peek() == '+' || peek() == '-') {
                    numClean.push_back(advance());
                }
                while (std::isdigit(static_cast<unsigned char>(peek())) != 0 || peek() == '\'') {
                    const char digit = advance();
                    if (digit != '\'') {
                        numClean.push_back(digit);
                    }
                }
            }
        }
        if (!isFloatLit) {
            if (numClean.size() > 1 && numClean[0] == '0') {
                // [ISO/IEC 14882:2024 §5.13.2] Octal integer literal.
                for (char digit : numClean) {
                    if (digit < '0' || digit > '7') {
                        diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid octal digit");
                        break;
                    }
                    value = (value * 8ULL) + static_cast<uint64_t>(digit - '0');
                }
            } else {
                for (char digit : numClean) {
                    value = (value * 10ULL) + static_cast<uint64_t>(digit - '0');
                }
            }
        }
    }

    std::string suffix;
    if (isAsciiIdentStart(peek())) {
        while (isAsciiIdentContinue(peek())) {
            suffix.push_back(advance());
        }
    }

    if (isFloatLit) {
        bool isFloat32 = false;
        bool isLongDouble = false;
        ExtendedFloatSuffix extFloatSuffix = ExtendedFloatSuffix::None;
        std::string udlSuffix;
        if (suffix == "f" || suffix == "F") {
            isFloat32 = true;
        } else if (suffix == "l" || suffix == "L") {
            isLongDouble = true;
        } else if (suffix == "f16" || suffix == "F16") {
            // [ISO/IEC 14882:2024 §5.13.4] Extended floating-point literal suffix.
            extFloatSuffix = ExtendedFloatSuffix::Float16;
            isFloat32 = true;
        } else if (suffix == "f32" || suffix == "F32") {
            extFloatSuffix = ExtendedFloatSuffix::Float32;
            isFloat32 = true;
        } else if (suffix == "f64" || suffix == "F64") {
            extFloatSuffix = ExtendedFloatSuffix::Float64;
        } else if (suffix == "f128" || suffix == "F128") {
            extFloatSuffix = ExtendedFloatSuffix::Float128;
            isLongDouble = true;
        } else if (suffix == "bf16" || suffix == "BF16") {
            extFloatSuffix = ExtendedFloatSuffix::BFloat16;
            isFloat32 = true;
        } else if (!suffix.empty()) {
            udlSuffix = suffix;
        }

        const double parsedVal = isFloat32
            ? static_cast<double>(std::strtof(numClean.c_str(), nullptr))
            : std::strtod(numClean.c_str(), nullptr);
        Token tok = makeToken(TokenKind::FloatLiteral, buffer_.substr(start, cursor_ - start), loc);
        tok.floatValue = parsedVal;
        tok.isFloat32 = isFloat32;
        tok.isLongDouble = isLongDouble;
        tok.extendedFloatSuffix = extFloatSuffix;
        tok.udlSuffix = std::move(udlSuffix);
        return tok;
    }

    bool isUnsigned = false;
    bool isLong = false;
    bool isLongLong = false;
    bool isSizeSuffix = false;
    std::string udlSuffix;
    if (!parseBuiltinIntSuffix(suffix, isUnsigned, isLong, isLongLong, isSizeSuffix)) {
        udlSuffix = suffix;
    }

    Token tok = makeToken(TokenKind::IntLiteral, buffer_.substr(start, cursor_ - start), loc);
    tok.intValue = static_cast<int64_t>(value);
    tok.isHex = isHex;
    tok.isUnsigned = isUnsigned;
    tok.isLong = isLong;
    tok.isLongLong = isLongLong;
    tok.isSizeSuffix = isSizeSuffix;
    tok.udlSuffix = std::move(udlSuffix);
    return tok;
}

Token Lexer::scanStringOrCharLiteral(
    size_t start,
    LiteralEncoding enc,
    bool isChar,
    bool isRaw,
    const SourceLocation& loc)
{
    std::string decoded;
    uint32_t firstCp = 0;
    bool hasFirstCp = false;

    if (isRaw) {
        std::string delim;
        while (cursor_ < buffer_.size() && peek() != '(') {
            delim.push_back(advance());
        }
        if (peek() == '(') {
            advance();
        }
        while (cursor_ < buffer_.size()) {
            if (peek() == ')') {
                bool match = true;
                for (size_t i = 0; i < delim.size(); ++i) {
                    if (peek(1 + i) != delim[i]) {
                        match = false;
                        break;
                    }
                }
                if (match && peek(1 + delim.size()) == '"') {
                    cursor_ += 2 + delim.size();
                    break;
                }
            }
            decoded.push_back(advance());
        }
    } else {
        const char quote = isChar ? '\'' : '"';
        size_t charCount = 0;
        while (cursor_ < buffer_.size() && peek() != quote) {
            const char c = advance();
            if (c == '\\' && cursor_ < buffer_.size()) {
                uint32_t cp = 0;
                const std::string esc = decodeEscapeSequence(loc, cp);
                if (!hasFirstCp) {
                    firstCp = cp;
                    hasFirstCp = true;
                }
                ++charCount;
                decoded.append(esc);
            } else if (isChar && static_cast<unsigned char>(c) >= 0x80u) {
                uint32_t cp = static_cast<unsigned char>(c);
                size_t len = 1;
                if (decodeUtf8At(buffer_, cursor_ - 1, cp, len) && len > 1) {
                    decoded.append(buffer_, cursor_ - 1, len);
                    cursor_ += len - 1;
                } else {
                    decoded.push_back(c);
                }
                if (!hasFirstCp) {
                    firstCp = cp;
                    hasFirstCp = true;
                }
                ++charCount;
            } else {
                if (!hasFirstCp) {
                    firstCp = static_cast<unsigned char>(c);
                    hasFirstCp = true;
                }
                ++charCount;
                decoded.push_back(c);
            }
        }
        if (peek() == quote) {
            advance();
        }
        if (isChar) {
            // [ISO/IEC 14882:2024 §5.13.3] P2362R3: prefixed character literals require one code unit.
            if (enc != LiteralEncoding::Ordinary && charCount > 1) {
                diagnostics_.emitError(
                    DiagnosticId::UnexpectedCharacter, loc, "multi-character literal cannot have an encoding prefix");
            } else if (enc == LiteralEncoding::Utf8 && firstCp > 0x7Fu) {
                diagnostics_.emitError(
                    DiagnosticId::UnexpectedCharacter, loc, "character not encodable in one UTF-8 code unit");
            } else if (enc == LiteralEncoding::Utf16 && firstCp > 0xFFFFu) {
                diagnostics_.emitError(
                    DiagnosticId::UnexpectedCharacter, loc, "character not encodable in one UTF-16 code unit");
            }
        }
    }

    bool hasValidIdentStart = isAsciiIdentStart(peek())
        || (peek() == '\\' && (peek(1) == 'u' || peek(1) == 'U' || peek(1) == 'N'));
    if (!hasValidIdentStart && static_cast<unsigned char>(peek()) >= 0x80u) {
        uint32_t cp = 0;
        size_t len = 0;
        hasValidIdentStart = decodeUtf8At(buffer_, cursor_, cp, len) && isUnicodeXidStart(cp);
    }
    std::string udlSuffix;
    if (hasValidIdentStart) {
        Token sufTok = scanIdentifierOrUcn(cursor_, loc);
        udlSuffix = std::move(sufTok.lexeme);
    }

    if (isChar) {
        Token tok = makeToken(TokenKind::CharLiteral, buffer_.substr(start, cursor_ - start), loc);
        tok.intValue = static_cast<int64_t>(firstCp);
        tok.encoding = enc;
        tok.udlSuffix = std::move(udlSuffix);
        return tok;
    }

    Token tok = makeToken(TokenKind::StringLiteral, std::move(decoded), loc);
    tok.encoding = enc;
    tok.udlSuffix = std::move(udlSuffix);
    return tok;
}

std::string Lexer::decodeEscapeSequence(const SourceLocation& loc, uint32_t& outCodepoint)
{
    const char esc = advance();
    switch (esc) {
    case 'a':
        outCodepoint = '\a';
        return std::string(1, '\a');
    case 'b':
        outCodepoint = '\b';
        return std::string(1, '\b');
    case 'f':
        outCodepoint = '\f';
        return std::string(1, '\f');
    case 'n':
        outCodepoint = '\n';
        return std::string(1, '\n');
    case 'r':
        outCodepoint = '\r';
        return std::string(1, '\r');
    case 't':
        outCodepoint = '\t';
        return std::string(1, '\t');
    case 'v':
        outCodepoint = '\v';
        return std::string(1, '\v');
    case '?':
        outCodepoint = '?';
        return "?";
    case '\\':
        outCodepoint = '\\';
        return "\\";
    case '"':
        outCodepoint = '"';
        return "\"";
    case '\'':
        outCodepoint = '\'';
        return "'";
    case 'o': {
        // [ISO/IEC 14882:2024 §5.13.3] P2290R3 delimited octal escape sequence \o{...}.
        if (peek() != '{') {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "expected '{' after \\o");
            outCodepoint = 'o';
            return "o";
        }
        advance();
        uint32_t cp = 0;
        size_t digits = 0;
        bool ok = true;
        while (cursor_ < buffer_.size() && peek() != '}') {
            const char d = advance();
            if (d < '0' || d > '7') {
                ok = false;
                continue;
            }
            if (ok) {
                cp = (cp << 3) | static_cast<uint32_t>(d - '0');
                if (cp > 0x10FFFFu) {
                    ok = false;
                }
            }
            ++digits;
        }
        if (peek() == '}') {
            advance();
        } else {
            ok = false;
        }
        if (!ok || digits == 0) {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid octal escape");
            outCodepoint = 0;
            return "";
        }
        outCodepoint = cp;
        if (cp <= 0xFFu) {
            return std::string(1, static_cast<char>(cp));
        }
        std::string utf8;
        appendUtf8(utf8, cp);
        return utf8;
    }
    case 'x': {
        uint32_t cp = 0;
        if (peek() == '{') {
            advance();
            size_t digits = 0;
            bool ok = true;
            while (cursor_ < buffer_.size() && peek() != '}') {
                uint32_t dv = 0;
                if (!hexDigitValue(advance(), dv)) {
                    ok = false;
                    continue;
                }
                if (ok) {
                    cp = (cp << 4) | dv;
                    if (cp > 0x10FFFFu) {
                        ok = false;
                    }
                }
                ++digits;
            }
            if (peek() == '}') {
                advance();
            } else {
                ok = false;
            }
            if (!ok || digits == 0) {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid hex escape");
                outCodepoint = 0;
                return "";
            }
        } else {
            size_t digits = 0;
            while (cursor_ < buffer_.size() && digits < 2) {
                uint32_t dv = 0;
                if (!hexDigitValue(peek(), dv)) {
                    break;
                }
                advance();
                cp = (cp << 4) | dv;
                ++digits;
            }
            if (digits == 0) {
                diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "empty hex escape");
            }
        }
        outCodepoint = cp;
        if (cp <= 0xFFu) {
            return std::string(1, static_cast<char>(cp));
        }
        std::string utf8;
        appendUtf8(utf8, cp);
        return utf8;
    }
    case 'u':
    case 'U': {
        const bool isWide = (esc == 'U');
        uint32_t cp = 0;
        bool ok = true;
        if (!isWide && peek() == '{') {
            advance();
            size_t digits = 0;
            while (cursor_ < buffer_.size() && peek() != '}') {
                uint32_t dv = 0;
                if (!hexDigitValue(advance(), dv)) {
                    ok = false;
                    break;
                }
                cp = (cp << 4) | dv;
                ++digits;
                if (cp > 0x10FFFFu) {
                    ok = false;
                }
            }
            if (peek() == '}') {
                advance();
            } else {
                ok = false;
            }
            if (digits == 0) {
                ok = false;
            }
        } else {
            const size_t need = isWide ? 8u : 4u;
            for (size_t i = 0; i < need; ++i) {
                uint32_t dv = 0;
                if (cursor_ >= buffer_.size() || !hexDigitValue(advance(), dv)) {
                    ok = false;
                    break;
                }
                cp = (cp << 4) | dv;
            }
        }
        if (!ok || !isValidUcnCodepoint(cp, false)) {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid UCN escape");
            outCodepoint = 0;
            return "";
        }
        outCodepoint = cp;
        std::string utf8;
        appendUtf8(utf8, cp);
        return utf8;
    }
    case 'N': {
        if (peek() != '{') {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "expected '{' after \\N");
            outCodepoint = 'N';
            return "N";
        }
        advance();
        std::string name;
        while (cursor_ < buffer_.size() && peek() != '}') {
            name.push_back(advance());
        }
        const bool closed = (peek() == '}');
        if (closed) {
            advance();
        }
        uint32_t cp = 0;
        if (!closed || !lookupNamedEscape(name, cp)) {
            diagnostics_.emitError(DiagnosticId::UnexpectedCharacter, loc, "invalid named escape");
            outCodepoint = 0;
            return "";
        }
        outCodepoint = cp;
        std::string utf8;
        appendUtf8(utf8, cp);
        return utf8;
    }
    default:
        if (esc >= '0' && esc <= '7') {
            uint32_t val = static_cast<uint32_t>(esc - '0');
            for (int i = 0; i < 2; ++i) {
                const char next = peek();
                if (next >= '0' && next <= '7') {
                    advance();
                    val = (val * 8u) + static_cast<uint32_t>(next - '0');
                } else {
                    break;
                }
            }
            outCodepoint = val;
            return std::string(1, static_cast<char>(val));
        }
        outCodepoint = static_cast<unsigned char>(esc);
        return std::string(1, esc);
    }
}

void Lexer::skipWhitespaceAndComments()
{
    while (cursor_ < buffer_.size()) {
        const char ch = peek();
        if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            advance();
            continue;
        }
        // [ISO/IEC 14882:2024 §5.2] Phase 3: replace single-line comments.
        if (ch == '/' && peek(1) == '/') {
            advance();
            advance();
            while (cursor_ < buffer_.size() && peek() != '\n') {
                advance();
            }
            continue;
        }
        // [ISO/IEC 14882:2024 §5.2] Phase 3: replace block comments.
        if (ch == '/' && peek(1) == '*') {
            const SourceLocation startLoc = locationAt(cursor_);
            advance();
            advance();
            bool closed = false;
            while (cursor_ < buffer_.size()) {
                if (peek() == '*' && peek(1) == '/') {
                    advance();
                    advance();
                    closed = true;
                    break;
                }
                advance();
            }
            if (!closed) {
                diagnostics_.emitError(DiagnosticId::UnterminatedBlockComment, startLoc);
            }
            continue;
        }
        break;
    }
}

char Lexer::peek(size_t lookahead) const
{
    if ((cursor_ + lookahead) >= buffer_.size()) {
        return '\0';
    }
    return buffer_[cursor_ + lookahead];
}

char Lexer::advance()
{
    if (cursor_ >= buffer_.size()) {
        return '\0';
    }
    return buffer_[cursor_++];
}

SourceLocation Lexer::locationAt(size_t normalizedOffset) const
{
    if (originalOffsets_.empty()) {
        return sourceManager_.resolveLocation(fileId_, 0);
    }
    const size_t idx = normalizedOffset < originalOffsets_.size() ? normalizedOffset : (originalOffsets_.size() - 1);
    return sourceManager_.resolveLocation(fileId_, originalOffsets_[idx]);
}

} // namespace compiler
