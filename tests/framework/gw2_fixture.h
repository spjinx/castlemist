/// @file
/// @brief Real-data fixtures for the tests that open a Gw2.dat, keyed by fileId.
///
/// A fileId stays the same across game patches. A baseId (and the MFT row,
/// which is baseId - 1) moves whenever a patch reorders the archive, and once
/// it has moved a test keyed on it silently reads an unrelated entry: the
/// curated `MODL 291821` became a DDS and `MODL 143917` an ASND, and the tests
/// either failed with a confusing `kind` mismatch or skipped as "did not build".
/// So every real-data fixture names a fileId and the type it expects, and
/// fixture_row() resolves it through the dat's own fileId table. When the
/// fileId is missing, or resolves to an entry of another type, the test FAILS
/// with a message that names both, rather than testing the wrong entry.
///
/// A type tag follows `gw2_index.db` (src/db/index_builder.cpp, classify()):
/// a packfile is its container fourcc at byte 8 ("MODL", "ASND", "ABNK",
/// "cntc", "mapc", ...); anything else is its leading magic ("ATEX", "ATEU",
/// "ATEP", "CTEU", "CTEX", "DDS", "strs", "RIFF", "PNG"). Look one up with
/// @code
/// sqlite3 gw2_index.db "select e.type, e.container, e.magic from file_ids f
///                        join entries e using(base_id) where f.file_id = 2163020"
/// @endcode
///
/// Without a dat the callers SKIP before reaching any of this, so a data-free
/// run is unaffected.

#pragma once

#include "test_framework.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace castlemist::test::gw2 {

/// @brief The decompressed bytes of MFT row @p row.
inline std::vector<uint8_t> row_bytes(Gw2Dat& dat, uint32_t row) {
    const MftData& e = dat.mft_data_list[row];
    std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
    return e.compression_flag ? castlemist::cmp::decompress_entry(raw) : raw;
}

/// @brief The type tag of decompressed entry bytes (see the file comment).
inline std::string type_tag(const std::vector<uint8_t>& d) {
    auto fourcc = [&](size_t at) {
        std::string s;
        for (size_t i = at; i < at + 4 && i < d.size(); ++i)
            s.push_back(d[i] >= 32 && d[i] < 127 ? static_cast<char>(d[i]) : '.');
        return s;
    };
    if (d.size() < 4) return "empty";
    if (d[0] == 'P' && d[1] == 'F') return d.size() >= 12 ? fourcc(8) : "packfile";
    if (d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') return "PNG";
    const std::string m = fourcc(0);
    if (m == "DDS ") return "DDS";
    return m;
}

/// @brief Resolve fixture @p file_id to its 0-based MFT row, failing the test
///        (not skipping it) when the fileId is absent or its entry is not a
///        @p want. Use through FIXTURE_ROW so the failure names the caller.
inline uint32_t fixture_row(Gw2Dat& dat, uint32_t file_id, const std::string& want, const char* file, int line) {
    // fileId -> baseId (the function is named for what it returns); row = baseId - 1.
    const uint32_t base = get_by_base_id(dat, file_id);
    if (base == 0 || base > dat.mft_data_list.size())
        fail(file, line,
             "fixture fileId " + std::to_string(file_id) + " (" + want + ") is not in this Gw2.dat (" +
                 std::to_string(dat.mft_data_list.size()) + " MFT rows). FileIds survive patches, so this "
                 "is a fixture problem, not drift: re-check the id against gw2_index.db's file_ids table.");
    const uint32_t row = base - 1;

    // Each fixture is checked once per archive; map packfiles are ~27 MB inflated. A row
    // number means nothing outside its archive, so the cache is keyed by the archive's
    // path and MFT size as well: two archives in one process never share an entry.
    using Key = std::tuple<std::string, size_t, uint32_t>;
    static std::map<Key, std::string> seen;
    const Key key{dat.file_info.file_path, dat.mft_data_list.size(), row};
    auto it = seen.find(key);
    if (it == seen.end()) {
        std::string tag;
        try {
            tag = type_tag(row_bytes(dat, row));
        } catch (const std::exception& e) {
            fail(file, line,
                 "fixture fileId " + std::to_string(file_id) + " (" + want + ", baseId " + std::to_string(base) +
                     ", MFT row " + std::to_string(row) + ") could not be read or decompressed: " + e.what());
        }
        it = seen.emplace(key, std::move(tag)).first;
    }
    if (it->second != want)
        fail(file, line,
             "fixture fileId " + std::to_string(file_id) + " should be a " + want + " but is a " + it->second +
                 " (baseId " + std::to_string(base) + ", MFT row " + std::to_string(row) + ")");
    return row;
}

/// @brief Load the struct template; false when none can be found.
///
/// `castlemist::tpl::auto_load` searches next to the exe and the working
/// directory for `dumps/packfile/gw2_packfile.json`. A git worktree has no
/// dumps/, so `GW2_TEST_TEMPLATE` (docs/testing.md) has to be honoured as
/// well, or every model fails to load there and nowhere else.
inline bool ensure_template() {
    if (gate_data_free()) return false;  // never climb to a dumps/ the data-free gate must not see
    if (castlemist::tpl::get()) return true;
    std::string err;
    if (const char* env = std::getenv("GW2_TEST_TEMPLATE"); env && *env)
        if (castlemist::tpl::load_from_file(env, err)) return true;
    if (castlemist::tpl::auto_load()) return true;
    // Generated output, so it lives under dumps/ -- see tools/structs.
    for (const char* candidate : {
             "../../../dumps/packfile/gw2_packfile.json",
             "dumps/packfile/gw2_packfile.json",
             "../dumps/packfile/gw2_packfile.json",
         }) {
        if (castlemist::tpl::load_from_file(candidate, err)) return true;
    }
    return false;
}

} // namespace castlemist::test::gw2

/// @brief The 0-based MFT row of fixture @p file_id, which must be a @p type (a
///        tag such as "MODL" or "ATEX"); fails the calling test otherwise.
#define FIXTURE_ROW(dat, file_id, type) \
    ::castlemist::test::gw2::fixture_row((dat), (file_id), (type), __FILE__, __LINE__)
