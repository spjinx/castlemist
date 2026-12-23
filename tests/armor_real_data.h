#pragma once
/// @file
/// @brief The one fixture every real-data armor test starts with: the Gw2.dat from GW2_TEST_DAT,
///        the index from GW2_TEST_INDEX_DB (left open: the ripper finds the Composite through it),
///        the struct template, the content map built from the dat's content packs, and the armor
///        set catalogue. Game names are read from a content_names.tsv beside the index when there
///        is one; without it the sets are grouped by internal name only. Built once per process.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/armor/sets.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace castlemist::test_armor {

struct RealData {
    std::string dat_path;
    armor::Catalogue catalogue;
    bool names = false;        ///< a content_names.tsv was found
    double content_map_s = 0;  ///< building the content map from the dat
    double grouping_ms = 0;    ///< armor::inputs_from_content_map + armor::group
};

inline RealData& real_data() {
    static RealData* ready = nullptr;
    if (ready) return *ready;
    if (::castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat and an index of it");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");
    if (!::castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");

    using clock = std::chrono::steady_clock;
    static Gw2Dat dat;
    load_dat_file(dat, dat_path);
    std::string error;
    if (!db::open(std::filesystem::path(index_path).wstring(), error)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + error);
    db::bind_archive(db::archive_identity_of(dat).to_string());
    std::string why;
    if (!db::usable_for_archive(&why)) SKIP_NO_DATA("GW2_TEST_INDEX_DB is not for this Gw2.dat: " + why);

    static RealData rd;
    rd.dat_path = dat_path;
    auto t = clock::now();
    std::vector<MftData> entries;
    std::vector<uint32_t> file_ids;
    for (uint32_t b : db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b > dat.mft_data_list.size()) continue;
        entries.push_back(dat.mft_data_list[b - 1]);
        const std::vector<uint32_t> f = get_by_file_id(dat, b);
        file_ids.push_back(f.empty() ? 0 : *std::min_element(f.begin(), f.end()));
    }
    cmap::clear();
    cmap::build(dat.file_info.file_path, entries, file_ids, nullptr);
    rd.content_map_s = std::chrono::duration<double>(clock::now() - t).count();

    const std::filesystem::path names = std::filesystem::path(index_path).parent_path() / "content_names.tsv";
    rd.names = std::filesystem::exists(names);
    t = clock::now();
    rd.catalogue = armor::group(armor::inputs_from_content_map(armor::read_skin_names(names)));
    rd.grouping_ms = std::chrono::duration<double, std::milli>(clock::now() - t).count();
    ready = &rd;
    return rd;
}

}  // namespace castlemist::test_armor
