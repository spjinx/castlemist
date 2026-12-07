#pragma once
/// @file
/// @brief Where the shader fixtures live: tests/data/amat/<AMAT>/ (vs_N / ps_N / prepass_N
///        .bgfxsh and .binds, info.txt), the colour, vertex and prepass shaders of real AMATs.
///
/// They are extracted from Gw2.dat, so a checkout may not have them: the public repository
/// leaves tests/data/amat out. Lookup order:
///   1. tests/data/amat in the source tree, when it is there. These are files in the tree
///      and no test opens Gw2.dat, so the data-free gate uses them too.
///   2. GW2_TEST_AMAT_DIR, a folder laid out the same way (a copy of tests/data/amat, or
///      `gw2dat_cli amat <id> --out-dir` output arranged per AMAT). Never in the data-free gate.
/// Without either, the test skips as missing data (SKIP_NO_DATA). A file missing from a
/// folder that is there fails: a half-copied fixture set is an error, not an absence.

#include "test_framework.h"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace castlemist::test_amat {

/// The fixture folder, ending in '/', or "" when there is none.
inline const std::string& amat_dir() {
    static const std::string dir = [] {
        namespace fs = std::filesystem;
        std::error_code ec;
        const std::string tree = std::string(CM_TEST_DATA_DIR) + "/amat/";
        if (fs::is_directory(tree, ec)) return tree;
        if (::castlemist::test::gate_data_free()) return std::string();
        const char* env = std::getenv("GW2_TEST_AMAT_DIR");
        if (!env || !*env) return std::string();
        std::string d = env;
        if (d.back() != '/' && d.back() != '\\') d += '/';
        return d;
    }();
    return dir;
}

/// The fixture folder, ending in '/'. Skips when there is none; fails when
/// GW2_TEST_AMAT_DIR names a folder that does not exist.
inline std::string require_amat_dir() {
    const std::string& d = amat_dir();
    if (d.empty())
        SKIP_NO_DATA("no shader fixtures: tests/data/amat is not in this tree (they are extracted "
                     "from Gw2.dat); set GW2_TEST_AMAT_DIR to a copy");
    std::error_code ec;
    if (!std::filesystem::is_directory(d, ec))
        ::castlemist::test::fail(__FILE__, __LINE__, "GW2_TEST_AMAT_DIR=" + d + " is not a folder");
    return d;
}

/// The path of one fixture file (`<AMAT>/<name>`). Skips without fixtures; fails when the
/// folder is there but the file is not.
inline std::string amat_file(const std::string& rel) {
    const std::string p = require_amat_dir() + rel;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec))
        ::castlemist::test::fail(__FILE__, __LINE__, "shader fixture missing: " + p);
    return p;
}

} // namespace castlemist::test_amat
