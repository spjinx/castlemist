/// @file
/// @brief Everybody who opens a Gw2.dat has the same tables in memory (load_dat_file), also while
///        many threads read and while the file changes.

#include "small_archive_fixture.h"
#include "test_framework.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <latch>
#include <random>
#include <thread>

namespace {

using small_archive::Bytes;
using small_archive::File;
constexpr size_t kThreads = 8;

std::vector<Bytes> files(size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<Bytes> out(n);
    for (Bytes& f : out) {
        f.resize(1 + rng() % 150000);   // up to three blocks
        for (size_t i = 0; i < f.size(); ++i) f[i] = static_cast<uint8_t>(i % 7 ? i / 100 : rng());
    }
    return out;
}

bool one_copy(const Gw2Dat& a, const Gw2Dat& b) {
    return a.mft_data_list.shares_with(b.mft_data_list) && a.mft_file_id_data_list.shares_with(b.mft_file_id_data_list) &&
           a.mft_base_id_data_list.shares_with(b.mft_base_id_data_list);
}

Gw2Dat opened(const File& f) {
    Gw2Dat d;
    load_dat_file(d, f.name());
    return d;
}

/// Runs @p work(i) on eight threads that start together.
template <typename Work>
void together(Work work) {
    std::latch start(kThreads);
    std::vector<std::jthread> threads;
    for (size_t i = 0; i < kThreads; ++i)
        threads.emplace_back([&, i] {
            start.arrive_and_wait();
            work(i);
        });
}

} // namespace

CM_TEST(shared_tables, all_who_have_a_file_open_have_the_same_copy) {
    const File file("one_copy");
    file.write(small_archive::archive(files(5, 1), 1000), 60);
    const size_t before = open_dat_tables();
    {
        const Gw2Dat a = opened(file);
        CHECK_EQ(a.mft_data_list.size(), size_t{8});
        {
            Gw2Dat b = opened(file);
            CHECK(one_copy(a, b));
            CHECK_EQ(b.file_info.file_path, file.name());
            CHECK_EQ(b.file_info.file_size, a.file_info.file_size);
            CHECK_EQ(b.dat_header.mft_offset, a.dat_header.mft_offset);
            CHECK_EQ(b.mft_header.mft_entry_size, a.mft_header.mft_entry_size);
            CHECK_EQ(get_by_base_id(b, 1002), 6u);
            CHECK(get_by_file_id(b, 6) == std::vector<uint32_t>{1002});
        }
        CHECK_EQ(open_dat_tables(), before + 1);   // one of them left, the other still has them
        Gw2Dat anew;
        load_dat_file_anew(anew, file.name());
        CHECK_FALSE(one_copy(a, anew));
        CHECK_EQ(anew.mft_data_list.size(), a.mft_data_list.size());
    }
    CHECK_EQ(open_dat_tables(), before);   // the last one took them along
}

CM_TEST(shared_tables, a_changed_row_is_seen_by_nobody_else) {
    const File file("own_row");
    file.write(small_archive::archive(files(5, 2), 1000), 60);
    const Gw2Dat a = opened(file);
    Gw2Dat b = opened(file);
    const uint64_t was = a.mft_data_list[4].offset;
    b.mft_data_list.edit()[4].offset = 12345;
    CHECK_EQ(a.mft_data_list[4].offset, was);
    CHECK_EQ(opened(file).mft_data_list[4].offset, was);
    CHECK_EQ(b.mft_data_list[4].offset, uint64_t{12345});
    CHECK(a.mft_file_id_data_list.shares_with(b.mft_file_id_data_list));   // only the rows are b's own

    // A copy of an own list, changed, leaves the first alone too.
    SharedList<MftData> c = b.mft_data_list;
    CHECK(c.shares_with(b.mft_data_list));
    c.edit()[4].offset = 1;
    CHECK_EQ(b.mft_data_list[4].offset, uint64_t{12345});
    const MftData* const at = c.data();
    c.edit()[4].offset = 2;
    CHECK(c.data() == at);   // its own already: no second copy
}

CM_TEST(shared_tables, an_empty_list_reads_like_an_empty_vector) {
    const SharedList<MftFileIdData> none;
    CHECK(none.empty());
    CHECK(none.begin() == none.end());
    const std::vector<MftFileIdData>& as_vector = none;
    CHECK(as_vector.empty());
    bool threw = false;
    try {
        none.at(0);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
    SharedList<MftFileIdData> some;
    some.push_back({7, 1});
    some = {{8, 2}, {9, 3}};
    CHECK_EQ(some.back().file_id, 9u);
}

// The game wrote the file: who has it open keeps what it has, who opens it now gets the new state.
CM_TEST(shared_tables, a_changed_file_is_another_copy) {
    const File file("changed");
    const Bytes old_bytes = small_archive::archive(files(5, 3), 1000);
    file.write(old_bytes, 60);
    const size_t before = open_dat_tables();
    Gw2Dat old_user = opened(file);
    const uint64_t old_offset = old_user.mft_data_list[5].offset;
    file.write(small_archive::archive(files(6, 4), 2000), 30);
    Gw2Dat new_user = opened(file);
    CHECK_FALSE(one_copy(old_user, new_user));
    CHECK_EQ(get_by_base_id(old_user, 1001), 5u);
    CHECK_EQ(get_by_base_id(old_user, 2001), 0u);
    CHECK_EQ(old_user.mft_data_list.size(), size_t{8});
    CHECK_EQ(old_user.mft_data_list[5].offset, old_offset);
    CHECK_EQ(get_by_base_id(new_user, 2001), 5u);
    CHECK_EQ(get_by_base_id(new_user, 1001), 0u);
    CHECK_EQ(new_user.mft_data_list.size(), size_t{9});
    CHECK_EQ(open_dat_tables(), before + 2);
    CHECK(one_copy(new_user, opened(file)));
    old_user = {};
    CHECK_EQ(open_dat_tables(), before + 1);

    // The header alone tells it too: Windows may date the game's writes late.
    Bytes bytes = small_archive::archive(files(6, 4), 2000);
    file.write(bytes, 30);
    const auto dated = std::filesystem::last_write_time(file.path);
    const Gw2Dat first = opened(file);
    bytes[20] ^= 1;   // in the header's checksum
    std::ofstream(file.path, std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::filesystem::last_write_time(file.path, dated);
    CHECK_FALSE(one_copy(first, opened(file)));
}

CM_TEST(shared_tables, another_file_is_another_copy) {
    const File one("first"), two("second");
    const Bytes bytes = small_archive::archive(files(5, 5), 1000);
    one.write(bytes, 60);
    two.write(bytes, 60);
    const Gw2Dat a = opened(one), b = opened(two);
    CHECK_FALSE(one_copy(a, b));
    CHECK_EQ(b.file_info.file_path, two.name());
    CHECK(one_copy(a, opened(one)));
}

// A second write within the clock's step would leave the same time behind.
CM_TEST(shared_tables, a_file_written_just_now_is_read_each_time) {
    const File file("just_now");
    file.write(small_archive::archive(files(5, 6), 1000), 0);
    const Gw2Dat a = opened(file);
    CHECK_FALSE(one_copy(a, opened(file)));
    file.date(1);
    const Gw2Dat b = opened(file);
    CHECK(one_copy(b, opened(file)));
}

CM_TEST(shared_tables, a_damaged_file_fails_for_everybody_and_leaves_nothing) {
    const File file("damaged");
    Bytes bytes = small_archive::archive(files(5, 7), 1000);
    bytes.resize(bytes.size() - 30);
    file.write(bytes, 60);
    const size_t before = open_dat_tables();
    std::atomic<int> failed{0};
    together([&](size_t) {
        Gw2Dat d;
        try {
            load_dat_file(d, file.name());
        } catch (const std::runtime_error&) {
            ++failed;
        }
    });
    CHECK_EQ(failed.load(), static_cast<int>(kThreads));
    CHECK_EQ(open_dat_tables(), before);
    file.write(small_archive::archive(files(5, 7), 1000), 50);
    Gw2Dat whole = opened(file);
    CHECK_EQ(get_by_base_id(whole, 1000), 4u);
}

// Eight threads open one archive at the same moment and read the same files and different ones.
CM_TEST(shared_tables, eight_threads_read_the_right_bytes) {
    const File file("threads");
    const std::vector<Bytes> want = files(48, 8);
    file.write(small_archive::archive(want, 1000), 60);
    std::vector<Gw2Dat> dats(kThreads);
    std::atomic<int> wrong{0}, read{0};
    together([&](size_t t) {
        Gw2Dat& d = dats[t];
        load_dat_file(d, file.name());
        const auto check = [&](size_t i) {
            uint32_t base = 0, row = 0;
            if (!mft_row_of_file_id(d, 1000 + i, base, row)) return void(++wrong);
            if (read_entry(d.file_info.file_path, d.mft_data_list[row]) != want[i]) ++wrong;
            ++read;
        };
        for (size_t i = 0; i < want.size(); ++i) check(i);                      // all of them the same
        for (size_t i = t; i < want.size(); i += kThreads) check(i), check(i);   // each its own
        for (size_t i = 0; i < want.size(); ++i) check((i * 7 + t * 5) % want.size());   // and mixed
    });
    CHECK_EQ(wrong.load(), 0);
    CHECK_EQ(read.load(), static_cast<int>(kThreads * (48 + 12 + 48)));
    for (const Gw2Dat& d : dats) CHECK(one_copy(d, dats[0]));   // read once, though all came at once
}

// The game puts new tables beside the old ones, then changes the header, and later writes over the
// old ones. The file on the disk is whole at every moment, but a slow reader can start in one state
// and end in another. It must get one whole state or an error.
CM_TEST(shared_tables, nobody_gets_half_of_two_states) {
    constexpr uint32_t kFiles = 40000;
    constexpr uint64_t kRoom = 1'400'000;   // for the tables of one state; the file has two such places
    const auto files_in = [](uint32_t state) { return kFiles + state % 5; };
    // Every entry's offset says which state it is of, and so do the file ids.
    const auto tables = [&](uint32_t state, uint64_t at, DatHeader& h) {
        const uint32_t n = files_in(state);
        Bytes out;
        const auto put = [&out](auto v) { out.insert(out.end(), reinterpret_cast<const uint8_t*>(&v), reinterpret_cast<const uint8_t*>(&v + 1)); };
        const auto row = [&](uint64_t offset, uint32_t size) { put(offset), put(size), put(0u), put(0u), put(0u); };
        for (uint32_t i = 0; i < n; ++i) put(state * 100000 + i), put(i + 4);
        h = {};
        std::memcpy(h.identifier, "AN\x1a", 3);
        h.mft_offset = at + out.size();
        out.insert(out.end(), {'M', 'f', 't', 0x1a});
        put(uint64_t{0}), put(n + 4), put(0u), put(0u);
        row(0, 0), row(at, 8 * n), row(h.mft_offset, 24 * (n + 4));
        for (uint32_t i = 0; i < n; ++i) row(state, 0);
        return out;
    };
    const File file("mix");
    file.write(Bytes(sizeof(DatHeader) + 2 * kRoom), 60);
    struct State {
        DatHeader header;
        Bytes tables;
    };
    std::vector<State> states(10);
    for (uint32_t n = 0; n < states.size(); ++n) states[n].tables = tables(n + 1, sizeof(DatHeader) + n % 2 * kRoom, states[n].header);
    std::fstream f(file.path, std::ios::binary | std::ios::in | std::ios::out);
    const auto write = [&](uint32_t i) {
        auto& [header, t] = states[i % states.size()];
        // The game's file table has its own checksum in its third row, so no state comes back as it was.
        std::memcpy(t.data() + (header.mft_offset - (sizeof header + i % 2 * kRoom)) + 24 * 3 + 20, &i, sizeof i);
        f.seekp(static_cast<std::streamoff>(sizeof header + i % 2 * kRoom));
        f.write(reinterpret_cast<const char*>(t.data()), static_cast<std::streamsize>(t.size())).flush();
        f.seekp(0).write(reinterpret_cast<const char*>(&header), sizeof header).flush();
    };
    for (const State& s : states) CHECK(s.tables.size() <= kRoom);
    write(0);
    std::atomic<bool> stop{false};
    std::atomic<int> mixed{0}, good{0}, refused{0};
    uint32_t written = 1;
    std::jthread writer([&] {
        using Clock = std::chrono::steady_clock;
        for (int round = 0; round < 6; ++round) {
            for (const auto until = Clock::now() + std::chrono::milliseconds(500); Clock::now() < until;) write(written++);
            Sleep(200);   // the readers get some rest
        }
        stop = true;
    });
    together([&](size_t) {
        while (!stop) {
            Gw2Dat d;
            try {
                load_dat_file(d, file.name());
            } catch (const std::runtime_error&) {
                ++refused;
                continue;
            }
            const uint32_t state = static_cast<uint32_t>(d.mft_data_list.back().offset), n = files_in(state);
            bool whole = d.mft_data_list.size() == n + 3 && d.mft_file_id_data_list.size() == n && d.mft_base_id_data_list.size() == n &&
                         d.dat_header.mft_offset == d.mft_data_list[2].offset;
            for (uint32_t k = 0; whole && k < n; ++k)
                whole = d.mft_data_list[k + 3].offset == state && d.mft_file_id_data_list[k].file_id == state * 100000 + k &&
                        d.mft_base_id_data_list[k].file_id.front() == state * 100000 + k;
            ++(whole ? good : mixed);
        }
    });
    writer.join();
    std::printf("  %u writes, %d whole, %d refused, %d mixed\n", written, good.load(), refused.load(), mixed.load());
    CHECK_EQ(mixed.load(), 0);
    CHECK(good.load() > 0);
}
