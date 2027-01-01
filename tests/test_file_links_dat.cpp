/// @file
/// @brief Links between files (castlemist/extract/file_links.h) on real files of the archive,
///        by file id: a map to its models, a model to its shader and pictures, a shared picture.
///
/// Skips without a Gw2.dat (GW2_TEST_DAT). The game's program is read when it stands beside it.

#include "test_framework.h"

#include "castlemist/extract/file_links.h"
#include "castlemist/extract/load_lists.h"
#include "castlemist/extract/unused_files.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace ex = castlemist::extract;

constexpr const char* kDefaultDat = R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

Gw2Dat& links_dat() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        if (!::castlemist::test::gate_data_free()) {
            const char* env = std::getenv("GW2_TEST_DAT");
            const std::string path = (env && *env) ? env : kDefaultDat;
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                load_dat_file(dat, path);
                ok = !dat.mft_data_list.empty();
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

ex::FileLinks links_of(Gw2Dat& dat, const ex::FileTable& table, uint32_t file) {
    const uint32_t base = table.base(file);
    if (!base) return {};
    return ex::read_file_links(read_entry(dat.file_info.file_path, dat.mft_data_list[base - 1]));
}

} // namespace

CM_TEST(file_links_dat, known_files_use_what_they_should) {
    Gw2Dat& dat = links_dat();
    const ex::FileTable table(dat.mft_file_id_data_list, dat.mft_data_list.size());
    // File ids: a patch moves base ids, not these.
    struct Known {
        uint32_t file;
        std::vector<uint32_t> uses;
    };
    const Known known[] = {
        {3560860, {3132822, 3132454, 3132765}},      // a map: its models
        {3132822, {35415, 3123887, 3123889}},        // one of them: its pictures
        {1473061, {544094, 544095}},
        {544094, {225293, 225295, 225297}},
    };
    for (const Known& k : known) {
        const ex::FileLinks l = links_of(dat, table, k.file);
        CHECK(l.status == ex::LinkRead::Read);
        for (uint32_t file : k.uses) CHECK(std::ranges::binary_search(l.files, file));
    }
}

CM_TEST(file_links_dat, no_sampled_file_is_damaged) {
    Gw2Dat& dat = links_dat();
    size_t packs = 0, with_links = 0;
    for (size_t row = 0; row < dat.mft_data_list.size(); row += 97) {
        const MftData& e = dat.mft_data_list[row];
        if (!e.size || e.size > (4u << 20)) continue;
        const std::vector<uint8_t> head = read_entry(dat.file_info.file_path, e, 12);
        if (head.size() < 12 || head[0] != 'P' || head[1] != 'F') continue;
        const ex::FileLinks l = ex::read_file_links(read_entry(dat.file_info.file_path, e));
        CHECK(l.status == ex::LinkRead::Read);
        ++packs;
        with_links += !l.files.empty();
    }
    CHECK(packs > 2000);
    CHECK(with_links > 1000);
}

CM_TEST(file_links_dat, the_program_asks_for_the_content_packs) {
    Gw2Dat& dat = links_dat();
    const std::filesystem::path exe = std::filesystem::path(dat.file_info.file_path).parent_path() / "Gw2-64.exe";
    std::error_code ec;
    if (!std::filesystem::exists(exe, ec)) SKIP_NO_DATA("no Gw2-64.exe beside Gw2.dat");
    const ex::FileTable table(dat.mft_file_id_data_list, dat.mft_data_list.size());
    const ex::ProgramFiles p = ex::read_program_files(exe, table);
    CHECK(p.read);
    CHECK(p.by_reference > 2000);
    CHECK(p.by_path > 2000);
    size_t content = 0;
    for (uint32_t file : p.files) {
        const std::vector<uint8_t> head = read_entry(dat.file_info.file_path, dat.mft_data_list[table.base(file) - 1], 12);
        content += head.size() >= 12 && std::string(head.begin() + 8, head.end()) == "cntc";
    }
    CHECK(content >= 1);
}
