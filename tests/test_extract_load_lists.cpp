/// @file
/// @brief The game's load lists out of an archive (castlemist/extract/load_lists.h): made-up
///        archives, and the real Local.dat when this PC has one.

#include "test_framework.h"

#include "asset_manifest_fixture.h"
#include "castlemist/extract/load_lists.h"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <numeric>

namespace {
namespace fs = std::filesystem;
namespace mk = cm_test_manifest;
using namespace castlemist::extract;
using castlemist::format::ManifestFile;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_load_lists_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) fs::remove(e.path(), ec);
        fs::remove(root, ec);
    }
    fs::path archive(const std::vector<std::pair<uint32_t, mk::Bytes>>& files) const {
        const fs::path p = root / "Local.dat";
        mk::write_archive(p, files);
        return p;
    }
};

const std::vector<ManifestFile> kGlobal = {{1, 1, 100, 0}, {2, 102, 200, 0}};
const std::vector<ManifestFile> kEnglish = {{3, 3, 10, 0}};
const std::vector<ManifestFile> kFrench = {{4, 104, 20, 0}, {5, 5, 30, 0}};

std::vector<std::pair<uint32_t, mk::Bytes>> whole() {
    return {{kLoadListDirectory, mk::directory(9, {{50, 51, 0, 1, "Global"}, {60, 60, 0, 9, "English"}, {70, 70, 0, 9, "French"}, {80, 80, 0, 0x89, "MinimalFrench"}})},
            {51, mk::list(9, kGlobal, {{1, 2}})},
            {60, mk::list(9, kEnglish)},
            {70, mk::list(9, kFrench)},
            {80, mk::list(9, kEnglish)},
            {999, {'n', 'o', 't', ' ', 'r', 'e', 'a', 'd'}}};
}
} // namespace

CM_TEST(load_lists, an_archive_gives_its_groups) {
    const Scratch s;
    const LoadLists l = read_load_lists(s.archive(whole()));
    CHECK(l.status == LoadListsStatus::Ok);
    CHECK_EQ(l.build, 9u);
    CHECK_EQ(l.groups.size(), size_t(4));
    CHECK_EQ(l.file_count, size_t(6));
    CHECK_EQ(l.unread, size_t(0));
    CHECK_EQ(l.groups[0].bytes, uint64_t(300));
    CHECK(l.groups[0].files == kGlobal);
    CHECK_EQ(l.groups[0].streams.size(), size_t(1));
    CHECK(groups_with(l, std::vector<uint32_t>{3}) == (std::vector<size_t>{1, 3}));
    CHECK(groups_with(l, std::vector<uint32_t>{102}) == (std::vector<size_t>{0}));
    CHECK(groups_with(l, std::vector<uint32_t>{2}) == (std::vector<size_t>{0}));   // by its asset id
    CHECK(groups_with(l, std::vector<uint32_t>{0, 77}).empty());
}

CM_TEST(load_lists, one_bad_list_leaves_the_others) {
    const Scratch s;
    auto files = whole();
    files[1].second.resize(files[1].second.size() - 4);          // cut
    files[2].second = mk::list(8, kEnglish);                     // of another build
    files.erase(files.begin() + 3);                              // not there
    const LoadLists l = read_load_lists(s.archive(files));
    CHECK(l.status == LoadListsStatus::Ok);
    CHECK_EQ(l.unread, size_t(3));
    CHECK_FALSE(l.groups[0].ok);
    CHECK(l.groups[3].ok);
}

CM_TEST(load_lists, lists_that_name_each_other_or_the_directory_end) {
    const Scratch s;
    const auto dir = mk::directory(9, {{50, 51, 0, 1, "A"}, {52, 51, 0, 1, "SameList"}, {4101, 4101, 0, 1, "Itself"}});
    const LoadLists l = read_load_lists(s.archive({{kLoadListDirectory, dir}, {51, mk::list(9, kGlobal)}}));
    CHECK(l.status == LoadListsStatus::Ok);
    CHECK_EQ(l.unread, size_t(2));
}

CM_TEST(load_lists, what_is_wrong_is_said) {
    const Scratch s;
    CHECK(read_load_lists({}).status == LoadListsStatus::NotFound);
    CHECK(read_load_lists(s.root / "none.dat").status == LoadListsStatus::NotFound);
    CHECK(read_load_lists(s.root).status == LoadListsStatus::NotFound);   // a folder
    CHECK(read_load_lists(s.archive({{7, {'x'}}})).status == LoadListsStatus::NoDirectory);
    CHECK(read_load_lists(s.archive({{kLoadListDirectory, {'x'}}})).status == LoadListsStatus::NoDirectory);
    auto files = whole();
    files[0].second[20] = 2;
    CHECK(read_load_lists(s.archive(files)).status == LoadListsStatus::Newer);
    files = whole();
    files[0].second.resize(60);
    CHECK(read_load_lists(s.archive(files)).status == LoadListsStatus::Damaged);
    CHECK(read_load_lists(s.archive({whole()[0]})).status == LoadListsStatus::Damaged);   // no list at all

    const fs::path good = s.archive(whole());
    const std::atomic<bool> stop{true};
    CHECK(read_load_lists(good, &stop).status == LoadListsStatus::Stopped);
    // Cut anywhere, as a file the game is still writing.
    std::error_code ec;
    for (auto size = fs::file_size(good); size > 40; size -= std::min<uintmax_t>(size - 40, 97)) {
        fs::resize_file(good, size - 1, ec);
        const LoadListsStatus st = read_load_lists(good).status;
        CHECK(st == LoadListsStatus::NotArchive);
    }
    for (LoadListsStatus st : {LoadListsStatus::NotFound, LoadListsStatus::InUse, LoadListsStatus::NotArchive, LoadListsStatus::NoDirectory,
                               LoadListsStatus::Newer, LoadListsStatus::Damaged})
        CHECK_FALSE(load_lists_message(st).empty());
}

CM_TEST(load_lists, a_file_the_game_holds_is_said_to_be_in_use) {
    const Scratch s;
    const fs::path p = s.archive(whole());
    const HANDLE h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    const LoadListsStatus held = read_load_lists(p).status;
    CloseHandle(h);
    CHECK(held == LoadListsStatus::InUse);
    CHECK(read_load_lists(p).status == LoadListsStatus::Ok);
    // One that lets others read it (the game's own way, when it runs) is no trouble.
    const HANDLE shared = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    const LoadListsStatus open = read_load_lists(p).status;
    CloseHandle(shared);
    CHECK(open == LoadListsStatus::Ok);
}

CM_TEST(load_lists, a_language_without_files_is_not_installed) {
    const Scratch s;
    const LoadLists l = read_load_lists(s.archive(whole()));
    const auto told = [&](std::vector<MftFileIdData> ids, size_t rows = 100) {
        const auto c = load_list_coverage(l, FileTable(ids, rows));
        std::vector<size_t> out;
        for (size_t i = 0; i < l.groups.size(); ++i)
            if (language_not_installed(l, c, i)) out.push_back(i);
        return out;
    };
    CHECK(told({{1, 1}, {3, 3}}) == (std::vector<size_t>{2}));          // French has nothing, English is whole
    CHECK(told({{1, 1}}).empty());                                      // no language is whole: nothing is proven
    CHECK(told({{3, 3}, {5, 5}}).empty());                              // a part of French is there
    CHECK(told({{3, 3}, {4, 4}}).empty());                              // another version of a French file is
    CHECK(told({{3, 300}}).empty());                                    // an id without an entry is no file
    const FileTable high(std::vector<MftFileIdData>{{0, 1}, {5, 2}, {0xfffffff0u, 3}}, 10);
    CHECK_EQ(high.base(0xfffffff0u), 3u);
    CHECK_EQ(high.base(0xfffffff1u), 0u);
    CHECK_EQ(high.base(5), 2u);
    CHECK_EQ(high.base(0), 0u);
    CHECK_EQ(FileTable().base(1), 0u);
}

// The player's own file: only counts and group names are printed, nothing else of it.
CM_TEST(load_lists_dat, the_real_lists_agree_with_the_archive) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Local.dat and Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    std::error_code ec;
    const fs::path local = default_local_dat();
    if (!dat_path || !fs::exists(dat_path, ec)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (local.empty() || !fs::exists(local, ec)) SKIP_NO_DATA("no Local.dat on this PC");
    const auto t0 = std::chrono::steady_clock::now();
    const LoadLists l = read_load_lists(local);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    if (l.status == LoadListsStatus::InUse) SKIP_NO_DATA("Local.dat is in use");
    CHECK(l.status == LoadListsStatus::Ok);
    CHECK_EQ(l.unread, size_t(0));
    CHECK(l.groups.size() > 200);
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    const FileTable table(dat.mft_file_id_data_list, dat.mft_data_list.size());
    const auto cover = load_list_coverage(l, table);
    size_t found = 0, absent = 0, links = 0, open_links = 0, sizes = 0, wrong_sizes = 0;
    bool global = false, map = false;
    for (size_t i = 0; i < l.groups.size(); ++i) {
        const LoadGroup& g = l.groups[i];
        global |= g.head.name == "Global";
        map |= g.head.name.rfind("Map", 0) == 0;
        found += cover[i].found;
        absent += language_not_installed(l, cover, i);
        std::vector<uint32_t> assets;
        for (const ManifestFile& f : g.files) {
            assets.push_back(f.asset_id);
            // The size a list gives is the unpacked size; an entry stored unpacked says its own.
            if (const uint32_t base = table.base(f.file_id))
                if (const MftData& e = dat.mft_data_list[base - 1]; e.compression_flag == 0) {
                    ++sizes;
                    wrong_sizes += e.uncompressed_size != f.size;
                }
        }
        std::sort(assets.begin(), assets.end());
        CHECK(std::adjacent_find(assets.begin(), assets.end()) == assets.end());   // an asset once a list
        for (const auto& s : g.streams) {
            ++links;
            open_links += !std::binary_search(assets.begin(), assets.end(), s.parent) || !std::binary_search(assets.begin(), assets.end(), s.stream);
        }
    }
    std::printf("    build %u: %zu groups, %zu files (%zu in the archive), %zu links, %zu languages not installed, read in %lld ms\n", l.build,
                l.groups.size(), l.file_count, found, links, absent, static_cast<long long>(ms));
    CHECK(global);
    CHECK(map);
    CHECK_EQ(open_links, size_t(0));
    CHECK(sizes > 1000);
    CHECK_EQ(wrong_sizes, size_t(0));
    CHECK(found > l.file_count / 2);
}
