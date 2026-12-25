/**
 * @file test_phase9_iostreams_print_annex_d.cpp
 * @brief Phase 9 tests for Clause 31 (<iosfwd>, <ios>, <streambuf>, <istream>, <ostream>, <iostream>, <iomanip>,
 * <sstream>, <fstream>, <spanstream>, <syncstream>, <print>, <cstdio>, <cinttypes>) and Annex D C headers.
 * @verifies REQ-CPP23-31-01
 * @verifies REQ-CPP23-D-02
 * @verifies REQ-CPP23-STDLIB-17C
 */

#include <assert.h>
#include <cinttypes>
#include <cstdio>
#include <ctype.h>
#include <errno.h>
#include <fenv.h>
#include <float.h>
#include <fstream>
#include <inttypes.h>
#include <iomanip>
#include <ios>
#include <iosfwd>
#include <iostream>
#include <istream>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <ostream>
#include <print>
#include <setjmp.h>
#include <signal.h>
#include <spanstream>
#include <sstream>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <streambuf>
#include <string.h>
#include <strstream>
#include <syncstream>
#include <tgmath.h>
#include <time.h>
#include <uchar.h>
#include <unistd.h>
#include <version>
#include <wchar.h>
#include <wctype.h>

int main()
{
    // 1. ostringstream / istringstream / manipulators.
    std::ostringstream oss;
    oss << "val=" << std::hex << std::showbase << 42 << std::dec << " " << std::setw(4) << std::setfill('0') << 7;
    if (oss.str() != "val=0x2a 0007") {
        return 1;
    }

    std::istringstream iss("123 4.5 hello world");
    int iv    = 0;
    double dv = 0.0;
    std::string w1;
    std::string rest;
    iss >> iv >> dv >> w1;
    std::getline(iss >> std::ws, rest);
    if (iv != 123 || dv != 4.5 || w1 != "hello" || rest != "world") {
        return 2;
    }

    // 2. Quoted manipulator.
    std::ostringstream qoss;
    qoss << std::quoted("a\"b");
    if (qoss.str() != "\"a\\\"b\"") {
        return 3;
    }

    // 3. C++23 std::print / std::println to ostream.
    std::ostringstream poss;
    std::print(poss, "hi {}!", "ccc");
    std::println(poss, " {}", 23);
    if (poss.str() != "hi ccc! 23\n") {
        return 4;
    }

    // 4. C++23 <spanstream>.
    char sbuf[32] {};
    std::span<char> sp(sbuf, sizeof(sbuf));
    std::ospanstream osp(sp);
    osp << "span=" << 99;
    const std::string_view sv(osp.span().data(), osp.span().size());
    if (sv != "span=99") {
        return 5;
    }
    std::ispanstream isp(osp.span());
    std::string tok;
    isp >> tok;
    if (tok != "span=99") {
        return 6;
    }

    // 5. C++23 <syncstream>.
    std::ostringstream syncTarget;
    {
        std::osyncstream syncStream(syncTarget);
        syncStream << "atomic-";
        syncStream << "chunk";
        if (!syncTarget.str().empty()) {
            return 7;
        }
        syncStream.emit();
    }
    if (syncTarget.str() != "atomic-chunk") {
        return 8;
    }

    // 6. <fstream> write and read back.
    const std::string path = "/tmp/ccc_p9_fstream_" + std::to_string(static_cast<long>(getpid())) + ".txt";
    {
        std::ofstream ofs(path);
        if (!ofs.is_open()) {
            return 9;
        }
        ofs << "line1\nline2\n";
        ofs.close();
    }
    {
        std::ifstream ifs(path);
        if (!ifs.is_open()) {
            return 10;
        }
        std::string l1;
        std::string l2;
        std::getline(ifs, l1);
        std::getline(ifs, l2);
        ifs.close();
        if (l1 != "line1" || l2 != "line2") {
            return 11;
        }
    }
    std::remove(path.c_str());

    // 7. Annex D <strstream> and <cinttypes>.
    char legacyBuf[32] {};
    std::ostrstream legacyOut(legacyBuf, static_cast<int>(sizeof(legacyBuf)));
    legacyOut << "ok" << 123 << std::ends;
    if (std::string_view(legacyOut.str()) != "ok123") {
        return 12;
    }
    const std::imaxdiv_t d = std::imaxdiv(17, 5);
    if (d.quot != 3 || d.rem != 2) {
        return 13;
    }

    // 8. Wave 17B <iomanip> quoted manipulator.
    std::ostringstream qss;
    qss << std::quoted("a\"b");
    if (qss.str() != "\"a\\\"b\"") {
        return 14;
    }
    return 0;
}
