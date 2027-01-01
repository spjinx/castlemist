/// @file
/// @brief The game's own Gw2.dat opened by many at once: one copy of its tables, the right bytes.

#include "castlemist/native/gw2dat.h"
#include "test_framework.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <latch>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

} // namespace

CM_TEST(dat_shared_tables, eight_threads_read_what_one_reads) {
    const char* const given = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !given || !*given) SKIP_NO_DATA("set GW2_TEST_DAT to a Gw2.dat");
    const std::string path = given;
    Gw2Dat alone;
    auto t = Clock::now();
    load_dat_file_anew(alone, path);
    const double anew = ms_since(t);

    constexpr size_t kThreads = 8;
    std::vector<Gw2Dat> dats(kThreads);
    {
        std::latch start(kThreads);
        std::vector<std::jthread> threads;
        for (Gw2Dat& d : dats)
            threads.emplace_back([&] {
                start.arrive_and_wait();
                load_dat_file(d, path);
            });
    }
    t = Clock::now();
    Gw2Dat again;
    load_dat_file(again, path);
    std::printf("  read anew %.1f ms, given again %.3f ms\n", anew, ms_since(t));
    for (const Gw2Dat& d : dats) CHECK(d.mft_data_list.shares_with(again.mft_data_list));

    // The same tables as from a reading of one's own.
    CHECK_EQ(again.mft_data_list.size(), alone.mft_data_list.size());
    size_t other = 0;
    for (size_t i = 0; i < alone.mft_data_list.size(); ++i) {
        const MftData &a = alone.mft_data_list[i], &b = again.mft_data_list[i];
        other += a.offset != b.offset || a.size != b.size || a.compression_flag != b.compression_flag || a.crc != b.crc || a.framed != b.framed;
    }
    CHECK_EQ(other, size_t{0});
    CHECK_EQ(again.mft_file_id_data_list.size(), alone.mft_file_id_data_list.size());
    CHECK(!std::memcmp(again.mft_file_id_data_list.data(), alone.mft_file_id_data_list.data(),
                       alone.mft_file_id_data_list.size() * sizeof(MftFileIdData)));
    CHECK_EQ(again.mft_base_id_data_list.size(), alone.mft_base_id_data_list.size());

    // 320 files from all over the archive, read by one thread first.
    std::vector<uint32_t> rows;
    for (size_t i = 0; rows.size() < 320 && i < alone.mft_data_list.size(); ++i) {
        const size_t row = (i * 7919 + 100) % alone.mft_data_list.size();
        if (row > 16 && alone.mft_data_list[row].size && alone.mft_data_list[row].size < 400000) rows.push_back(static_cast<uint32_t>(row));
    }
    const auto read = [&](const Gw2Dat& d, size_t i) {
        try {
            return read_entry(d.file_info.file_path, d.mft_data_list[rows[i]]);
        } catch (const std::exception&) {
            return std::vector<uint8_t>{1, 2, 3};   // damaged for one, damaged for all
        }
    };
    std::vector<std::vector<uint8_t>> want;
    for (size_t i = 0; i < rows.size(); ++i) want.push_back(read(alone, i));
    std::atomic<int> wrong{0};
    {
        std::vector<std::jthread> threads;
        for (size_t t = 0; t < kThreads; ++t)
            threads.emplace_back([&, t] {
                for (size_t i = 0; i < 40; ++i) wrong += read(dats[t], i) != want[i];                              // the same ones
                for (size_t i = 40 + t; i < rows.size(); i += kThreads) wrong += read(dats[t], i) != want[i];   // each its own
            });
    }
    CHECK_EQ(wrong.load(), 0);
}
