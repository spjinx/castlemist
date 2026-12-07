/// @file
/// @brief Sandbox for filesystem tests: each test works in a fresh folder
///        under the build tree (CM_TEST_SCRATCH_DIR), with a sentinel file at
///        every level above and beside its folder and in the current working
///        directory, which the test checks at its end with intact().
#pragma once

#include "long_path.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace castlemist::test {

class FsSandbox {
public:
    std::filesystem::path root, dir, cwd;

    /// Makes <scratch>/<group>/<test>/{dir, cwd/cwd_child} afresh and moves
    /// the process's working directory to cwd until destruction.
    /// @p dir_sentinel also puts a sentinel in dir, for tests that never list it.
    FsSandbox(const char* group, const std::string& test, bool dir_sentinel = false) {
        namespace fs = std::filesystem;
        namespace eg = castlemist::exportgltf;
        const fs::path scratch(CM_TEST_SCRATCH_DIR);
        root = scratch / group / test;
        dir = root / "dir";
        cwd = root / "cwd";
        std::error_code ec;
        eg::remove_tree(root, ec);   // remove_all fails past MAX_PATH (long_path.h)
        fs::create_directories(dir);
        fs::create_directories(cwd / "cwd_child");
        levels_ = {scratch, scratch / group, root, cwd, cwd / "cwd_child"};
        if (dir_sentinel) levels_.push_back(dir);
        for (const fs::path& d : levels_)
            std::ofstream(eg::long_path(d / "sentinel.txt"), std::ios::binary) << "keep";
        was_ = fs::current_path();
        fs::current_path(cwd);
    }
    FsSandbox(const FsSandbox&) = delete;
    FsSandbox& operator=(const FsSandbox&) = delete;
    ~FsSandbox() {
        std::error_code ec;
        std::filesystem::current_path(was_, ec);
    }

    /// Every sentinel is still a file holding what was written.
    bool intact() const { return broken().empty(); }

    /// The first sentinel that is gone or changed ("" when none), printed so a
    /// failing test names it.
    std::string broken() const {
        namespace eg = castlemist::exportgltf;
        std::error_code ec;
        for (const std::filesystem::path& d : levels_) {
            const std::filesystem::path s = d / "sentinel.txt";
            std::ifstream f(eg::long_path(s), std::ios::binary);
            if (eg::entry_kind(s, ec) != eg::EntryKind::File ||
                std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()) != "keep") {
                std::printf("    sentinel broken: %s\n", s.string().c_str());
                return s.string();
            }
        }
        return {};
    }

private:
    std::filesystem::path was_;
    std::vector<std::filesystem::path> levels_;
};

} // namespace castlemist::test
