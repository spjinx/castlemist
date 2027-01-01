/// @file
/// @brief fileId/baseId lookups over the sorted MFT lists: correctness and cost.
///
/// Model and texture streaming do thousands of these against ~800k entries, so
/// they must be logarithmic. The tests build the lists by hand (no Gw2.dat).

#include "test_framework.h"

#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

CM_TEST(dat_lookup, file_to_base_hit_and_miss) {
    Gw2Dat d;
    d.mft_file_id_data_list = {{10, 3}, {20, 5}, {20, 6}, {30, 7}};
    CHECK(get_by_base_id(d, 20) == 5u); // first equal entry, as the linear scan returned
    CHECK(get_by_base_id(d, 10) == 3u);
    CHECK(get_by_base_id(d, 30) == 7u);
    CHECK(get_by_base_id(d, 25) == 0u);
    CHECK(get_by_base_id(d, 5) == 0u);
    CHECK(get_by_base_id(d, 31) == 0u);
}

CM_TEST(dat_lookup, base_to_files_sorted) {
    Gw2Dat d;
    d.mft_base_id_data_list = {MftBaseIdData{{9, 4}, 3}, MftBaseIdData{{1}, 5}};
    CHECK((get_by_file_id(d, 3) == std::vector<uint32_t>{4, 9}));
    CHECK((get_by_file_id(d, 5) == std::vector<uint32_t>{1}));
    CHECK(get_by_file_id(d, 4).empty());
}

CM_TEST(dat_lookup, a_file_id_list_holds_any_number_of_ids) {
    std::vector<uint32_t> want;
    FileIdList list;
    CHECK(list.empty());
    for (uint32_t id = 1; id <= 70; ++id) {
        want.push_back(id * 1000003u);
        list.push_back(id * 1000003u);
        CHECK_EQ(list.size(), want.size());
        CHECK(std::equal(list.begin(), list.end(), want.begin(), want.end()));
        CHECK_EQ(list.front(), want.front());
        CHECK_EQ(list.back(), want.back());
        CHECK_EQ(list[want.size() / 2], want[want.size() / 2]);
        FileIdList copy = list;
        FileIdList moved = std::move(copy);
        CHECK(copy.empty());
        copy = moved;               // over an empty one, then over itself, then a short one over a long one
        copy = *&copy;
        CHECK(static_cast<std::vector<uint32_t>>(copy) == want);
        moved = FileIdList{7, 8, 9};
        moved = FileIdList{5};
        CHECK_EQ(moved.size(), size_t{1});
        CHECK_EQ(moved[0], 5u);
        CHECK(static_cast<std::vector<uint32_t>>(copy) == want);
    }
    CHECK(static_cast<std::vector<uint32_t>>(FileIdList(want.begin(), want.end())) == want);
}

CM_TEST(dat_lookup, lookups_are_logarithmic) {
    constexpr uint32_t kN = 800000;
    Gw2Dat d;
    d.mft_file_id_data_list.reserve(kN);
    d.mft_base_id_data_list.reserve(kN);
    for (uint32_t k = 0; k < kN; ++k) {
        d.mft_file_id_data_list.push_back(MftFileIdData{2 * k + 1, k + 1});
        d.mft_base_id_data_list.push_back(MftBaseIdData{{2 * k + 1}, k + 1});
    }
    constexpr uint32_t kLookups = 20000;
    bool all_correct = true;
    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t i = 0; i < kLookups; ++i) {
        const uint32_t k = static_cast<uint32_t>((uint64_t(i) * (kN - 1)) / (kLookups - 1));
        if (get_by_base_id(d, 2 * k + 1) != k + 1) all_correct = false;
        if (get_by_base_id(d, 2 * k + 2) != 0) all_correct = false; // even ids are absent
        const auto files = get_by_file_id(d, k + 1);
        if (files.size() != 1 || files[0] != 2 * k + 1) all_correct = false;
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count();
    CHECK(all_correct);
    CHECK(ms < 200);
}

// Contract K2 step 1 (T02-F02, T07-F10, T08-F10): baseId is 1-based, MFT row
// = baseId - 1, 0 is never an id. Three rows hold baseIds 1, 2 and 3.
namespace {
Gw2Dat three_rows() {
    Gw2Dat d;
    d.mft_data_list.resize(3);
    // fileId -> baseId, sorted by fileId as load_dat_file leaves it. fileId 0
    // is a table slot that must never resolve; baseId 4 has no row.
    d.mft_file_id_data_list = {{0, 2}, {100, 3}, {300, 1}, {400, 4}};
    return d;
}
} // namespace

CM_TEST(dat_lookup, base_id_to_row_is_minus_one) {
    const Gw2Dat d = three_rows();
    uint32_t row = 77;
    CHECK_FALSE(mft_row_of_base_id(d, 0, row));   // 0 is not a baseId
    CHECK(row == 77u);                            // untouched on failure
    CHECK(mft_row_of_base_id(d, 1, row));
    CHECK(row == 0u);   // first row
    CHECK(mft_row_of_base_id(d, 2, row));
    CHECK(row == 1u);
    CHECK(mft_row_of_base_id(d, 3, row));
    CHECK(row == 2u);   // last valid baseId reaches the last row
    CHECK_FALSE(mft_row_of_base_id(d, 4, row));
    CHECK_FALSE(mft_row_of_base_id(d, (uint64_t(1) << 32) + 1, row));   // never truncated to 1
    CHECK_FALSE(mft_row_of_base_id(Gw2Dat{}, 1, row));                   // no rows at all
}

CM_TEST(dat_lookup, file_id_to_row_goes_through_base_id) {
    Gw2Dat d = three_rows();
    uint32_t base = 99, row = 99;
    CHECK(mft_row_of_file_id(d, 100, base, row));
    CHECK(base == 3u);
    CHECK(row == 2u);   // the row baseId 3 names, not row 3
    CHECK(mft_row_of_file_id(d, 300, base, row));
    CHECK(base == 1u);
    CHECK(row == 0u);
    CHECK_FALSE(mft_row_of_file_id(d, 400, base, row));   // in the table, but its baseId has no row
    CHECK(base == 4u);
    CHECK_FALSE(mft_row_of_file_id(d, 0, base, row));   // the null fileId, even though the table has a 0 slot
    CHECK(base == 0u);
    CHECK_FALSE(mft_row_of_file_id(d, 200, base, row));   // not in the table
    CHECK(base == 0u);
    CHECK_FALSE(mft_row_of_file_id(d, (uint64_t(1) << 32) + 100, base, row));   // never truncated to 100
    CHECK(base == 0u);
}

// load_dat_file says what is wrong with a file that is not a whole Gw2.dat. It used to answer
// "std::bad_alloc" for a wrong entry count, and "Failed to read binary data from file." for the rest.
namespace {
std::string small_dat(uint32_t entry_count, uint32_t id_table_size) {
    std::string s;
    const auto put = [&s](auto v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); };
    s += "\x97" "AN\x1a";
    for (uint32_t v : {40u, 0u, 512u, 0u, 0u}) put(v);
    put(uint64_t{40});
    put(uint32_t{24 + 2 * 24});
    put(uint32_t{0});
    s += "Mft\x1a";
    put(uint64_t{0});
    for (uint32_t v : {entry_count, 0u, 0u}) put(v);
    for (uint32_t size : {0u, id_table_size}) {
        put(uint64_t{40 + 24 + 2 * 24});
        put(size);
        put(uint32_t{0}); put(uint32_t{0}); put(uint32_t{0});
    }
    put(uint32_t{7001}); put(uint32_t{1});   // the file id table: one pair
    return s;
}

std::string load_error(const std::string& bytes, Gw2Dat* out = nullptr) {
    const auto path = std::filesystem::temp_directory_path() / "cm_dat_lookup_bad.dat";
    { std::ofstream(path, std::ios::binary) << bytes; }
    std::string error;
    Gw2Dat d;
    try { load_dat_file(d, path.string()); } catch (const std::exception& e) { error = e.what(); }
    std::filesystem::remove(path);
    if (out) *out = std::move(d);
    return error;
}
} // namespace

CM_TEST(dat_lookup, a_file_that_is_not_a_whole_dat_is_named) {
    const auto says = [](const std::string& error, const char* words) { return error.find(words) != std::string::npos; };
    const std::string good = small_dat(3, 8);
    Gw2Dat d;
    CHECK_EQ(load_error(good, &d), std::string());
    CHECK_EQ(d.mft_data_list.size(), size_t{2});
    CHECK_EQ(get_by_base_id(d, 7001), 1u);

    const char* const not_dat = "not a Guild Wars 2 data file";
    CHECK(says(load_error(""), not_dat));
    CHECK(says(load_error(std::string(4096, '\0')), not_dat));
    CHECK(says(load_error(good.substr(0, 39)), not_dat));

    const char* const damaged = "damaged or cut short";
    CHECK(says(load_error(good.substr(0, 60)), damaged));                    // ends inside the table's header
    CHECK(says(load_error(good.substr(0, 40 + 24 + 30)), damaged));          // ends inside the rows
    CHECK(says(load_error(small_dat(0xFFFFFFF0u, 8)), damaged));             // more rows than the file has bytes
    CHECK(says(load_error(small_dat(3, 0xFFFFFFF0u)), damaged));             // an id table past the end
    std::string no_mft = good;
    no_mft[40] = 'X';
    CHECK(says(load_error(no_mft), damaged));
}

CM_TEST(dat_lookup, searching_a_ten_digit_id) {
    Gw2Dat d;
    d.mft_file_id_data_list = {{1410065408u, 1}, {4294967295u, 2}};   // 10^10 cut to 32 bits is 1410065408
    CHECK((search_by_file_id(d, 4294967295u) == std::vector<uint32_t>{4294967295u}));
    CHECK((search_by_file_id(d, 1410065408u) == std::vector<uint32_t>{1410065408u}));
}

// load_dat_file's two tables from a small archive. The file-id table is not in order, one baseId
// has several fileIds, 0 is no baseId, and some baseIds are past the last MFT row.
CM_TEST(dat_lookup, load_builds_both_tables) {
    std::string out;
    auto put = [&](uint64_t v, int size) {
        for (int i = 0; i < size; ++i) out.push_back(static_cast<char>(v >> (8 * i)));
    };
    const std::vector<std::pair<uint32_t, uint32_t>> table = {
        {500, 2}, {30, 9}, {10, 3}, {40, 0}, {20, 3}, {5, 3}, {70, 4000000000u}, {60, 9}, {80, 5}};
    constexpr uint32_t kRows = 5, kHeader = 40, kMft = 24 + 24 * kRows;
    put(151, 1); out += "AN\x1a"; put(kHeader, 4); put(0, 4); put(0x10000, 4); put(0, 4); put(0, 4);
    put(kHeader, 8); put(kMft, 4); put(0, 4);
    out += "Mft\x1a"; put(0, 8); put(kRows + 1, 4); put(0, 4); put(0, 4);
    for (uint32_t r = 0; r < kRows; ++r) {   // row 1 is the file-id table
        put(r == 1 ? kHeader + kMft : 1000 + r, 8);
        put(r == 1 ? table.size() * 8 : 100 + r, 4);
        put(r == 3 ? 8 : 0, 2);
        put(r + 20, 2);
        put(r + 30, 4);
        put(0xC0000000u + r, 4);
    }
    for (const auto& [file, base] : table) { put(file, 4); put(base, 4); }
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_load_builds_both_tables.dat";
    std::ofstream(path, std::ios::binary) << out;
    Gw2Dat d;
    load_dat_file(d, path.string());
    std::filesystem::remove(path);

    CHECK_EQ(d.mft_data_list.size(), size_t{kRows});
    if (d.mft_data_list.size() != kRows) return;
    const MftData& row = d.mft_data_list[3];
    CHECK_EQ(row.original_index, uint64_t{3});
    CHECK_EQ(row.offset, uint64_t{1003});
    CHECK_EQ(row.size, 103u);
    CHECK_EQ(row.compression_flag, uint16_t{8});
    CHECK_EQ(row.entry_flag, uint16_t{23});
    CHECK_EQ(row.counter, 33u);
    CHECK_EQ(row.crc, 0xC0000003u);

    std::vector<std::pair<uint32_t, uint32_t>> byFile;
    for (const MftFileIdData& e : d.mft_file_id_data_list) byFile.emplace_back(e.file_id, e.base_id);
    std::vector<std::pair<uint32_t, uint32_t>> sorted = table;
    std::erase(sorted, std::pair<uint32_t, uint32_t>{40, 0});   // names no entry
    std::sort(sorted.begin(), sorted.end());
    CHECK(byFile == sorted);

    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> byBase;
    for (const MftBaseIdData& e : d.mft_base_id_data_list) byBase.emplace_back(e.base_id, e.file_id);
    const std::vector<std::pair<uint32_t, std::vector<uint32_t>>> want = {
        {2, {500}}, {3, {5, 10, 20}}, {5, {80}}, {9, {30, 60}}, {4000000000u, {70}}};
    CHECK(byBase == want);
}
