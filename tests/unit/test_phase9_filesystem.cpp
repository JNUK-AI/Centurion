/**
 * @file test_phase9_filesystem.cpp
 * @brief Phase 9 tests for Clause 31.12 (<filesystem>).
 * @verifies REQ-CPP23-31.12-01
 */

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#include <version>

namespace fs = std::filesystem;

int main()
{
    const fs::path p("/tmp/foo/../bar/./baz.tar.gz");
    if (p.filename() != fs::path("baz.tar.gz")) {
        return 1;
    }
    if (p.extension() != fs::path(".gz")) {
        return 2;
    }
    if (p.stem() != fs::path("baz.tar")) {
        return 3;
    }
    if (p.lexically_normal() != fs::path("/tmp/bar/baz.tar.gz")) {
        return 4;
    }

    const fs::path root = fs::temp_directory_path() / ("cc23_p9_fs_" + std::to_string(static_cast<long>(getpid())));
    std::error_code ec;
    fs::remove_all(root, ec);

    const fs::path sub = root / "a" / "b";
    if (!fs::create_directories(sub, ec) || ec) {
        return 5;
    }
    if (!fs::exists(sub) || !fs::is_directory(sub)) {
        return 6;
    }

    const fs::path f1 = sub / "hello.txt";
    {
        std::ofstream ofs(f1.string());
        ofs << "hello filesystem";
    }
    if (!fs::is_regular_file(f1) || fs::file_size(f1) != 16u) {
        return 7;
    }

    const fs::path f2 = root / "copy.txt";
    if (!fs::copy_file(f1, f2, fs::copy_options::overwrite_existing, ec) || ec) {
        return 8;
    }
    if (fs::file_size(f2) != 16u) {
        return 9;
    }

    const fs::path f3 = root / "renamed.txt";
    fs::rename(f2, f3, ec);
    if (ec || fs::exists(f2) || !fs::exists(f3)) {
        return 10;
    }

    const fs::path link = root / "link.txt";
    fs::create_symlink(f3, link, ec);
    if (ec || !fs::is_symlink(link) || fs::read_symlink(link) != f3) {
        return 11;
    }

    size_t directCount = 0;
    for (const fs::directory_entry& e : fs::directory_iterator(root)) {
        (void)e;
        ++directCount;
    }
    if (directCount != 3u) {
        return 12;
    }

    size_t recCount = 0;
    for (const fs::directory_entry& e : fs::recursive_directory_iterator(root)) {
        (void)e;
        ++recCount;
    }
    if (recCount != 5u) {
        return 13;
    }

    const fs::space_info sp = fs::space(root, ec);
    if (ec || sp.capacity == 0) {
        return 14;
    }

    const uintmax_t removed = fs::remove_all(root, ec);
    if (ec || removed < 5u || fs::exists(root)) {
        return 15;
    }
    return 0;
}
