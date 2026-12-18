/// @file
/// @brief The string-key tables (castlemist/format/strs_keys.h) under a reload.
///
/// Review R46 M6: a bank or text preview resolves lines on a worker thread while the
/// user may reload the keys on the UI thread. The tables are published as immutable
/// snapshots, so lookups that run during a reload see the old tables or the new ones,
/// never a map being rehashed. Before that change these readers iterated and probed the
/// very maps the loader was inserting into; the reader below walks the textbase (as
/// fileid_for_textid does) while every load grows both maps.

#include "test_framework.h"

#include "castlemist/format/strs_keys.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace sk = castlemist::skeys;

namespace {

fs::path write_csv(const char* name, uint32_t from, uint32_t count, bool keys) {
    const fs::path p = fs::temp_directory_path() / name;
    std::ofstream o(p, std::ios::binary);
    o << (keys ? "textId,key\n" : "fileId,baseTextId\n");
    for (uint32_t i = 0; i < count; ++i) {
        if (keys) o << (from + i) << "," << std::hex << (0x1122334455667700ull + i) << std::dec << "\n";
        else o << (from + i) << "," << (uint64_t(from + i) * 1024) << "\n";
    }
    return p;
}

/// @brief A strs blob of one packed record (baseChar 0x40, 5 range bits).
std::vector<uint8_t> packed_strs() {
    std::vector<uint8_t> f = {'s', 't', 'r', 's'};
    const uint8_t rec[12] = {12, 0, 0x40, 0, 5, 0, 1, 2, 3, 4, 5, 6};
    f.insert(f.end(), rec, rec + 12);
    return f;
}

} // namespace

CM_TEST(strs_keys, lookups_during_a_reload_read_a_whole_snapshot) {
    constexpr uint32_t kLoads = 40, kRows = 1500;
    std::vector<fs::path> keyFiles, baseFiles;
    for (uint32_t i = 0; i < kLoads; ++i) {
        const std::string k = "cm_strs_keys_" + std::to_string(i) + ".csv";
        const std::string b = "cm_strs_base_" + std::to_string(i) + ".csv";
        keyFiles.push_back(write_csv(k.c_str(), 1000000 + i * kRows, kRows, true));
        baseFiles.push_back(write_csv(b.c_str(), 500000 + i * kRows, kRows, false));
    }
    struct Cleanup {
        std::vector<fs::path>* a; std::vector<fs::path>* b;
        ~Cleanup() {
            std::error_code ec;
            for (const auto& p : *a) fs::remove(p, ec);
            for (const auto& p : *b) fs::remove(p, ec);
        }
    } cleanup{&keyFiles, &baseFiles};

    const size_t keysBefore = sk::key_count();
    std::atomic<bool> done{false};
    std::atomic<uint64_t> lookups{0};
    const std::vector<uint8_t> blob = packed_strs();
    std::thread reader([&] {
        uint64_t n = 0;
        while (!done.load()) {
            (void)sk::fileid_for_textid(512000000LL + static_cast<long long>(n % 1000) * 1024);
            (void)sk::base_for_fileids({uint32_t(500000 + n % 60000)});
            (void)sk::decode_record_text(blob.data(), blob.size(), 1000000LL + static_cast<long long>(n % 60000), 0);
            (void)sk::textbase_ready();
            (void)sk::key_count();
            ++n;
        }
        lookups = n;
    });
    long last = 0;
    for (uint32_t i = 0; i < kLoads; ++i) {
        last = sk::load_keys(keyFiles[i].wstring());
        CHECK(sk::load_textbase(baseFiles[i].wstring()) == long(kRows));
    }
    done = true;
    reader.join();
    CHECK(lookups.load() > 0);
    CHECK_EQ(size_t(last), keysBefore + size_t(kLoads) * kRows);    // every load's rows kept
    CHECK_EQ(sk::key_count(), size_t(last));
    CHECK(sk::textbase_ready());
    CHECK_EQ(sk::base_for_fileids({500000 + 3 * kRows}), (long long)(500000 + 3 * kRows) * 1024);
    // A missing file changes nothing.
    CHECK_EQ(sk::load_keys((fs::temp_directory_path() / "cm_strs_keys_missing.csv").wstring()), -1L);
    CHECK_EQ(sk::key_count(), size_t(last));
}
