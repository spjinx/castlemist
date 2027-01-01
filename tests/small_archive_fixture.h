/// @file
/// @brief A small Gw2.dat made by the tests: real tables, a few files, no game needed.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/native/gw2dat.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace small_archive {

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kFirstBase = 4;   ///< of the files; the header, the id table and the file table come first

/// An archive that holds @p files, every second one packed. File i has base id kFirstBase + i and
/// file id @p first_id + i.
inline Bytes archive(const std::vector<Bytes>& files, uint32_t first_id) {
    Bytes out(sizeof(DatHeader));
    const auto put = [&out](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    struct Row {
        uint64_t offset;
        uint32_t size;
        uint16_t packed;
    };
    std::vector<Row> rows(3);
    for (size_t i = 0; i < files.size(); ++i) {
        const bool pack = i % 2 != 0;
        const Bytes stored = pack ? castlemist::cmp::compress_entry(files[i]) : castlemist::cmp::add_crc32_framing(files[i]);
        rows.push_back({out.size(), static_cast<uint32_t>(stored.size()), static_cast<uint16_t>(pack ? 8 : 0)});
        put(stored.data(), stored.size());
    }
    rows[1] = {out.size(), static_cast<uint32_t>(8 * files.size()), 0};
    for (uint32_t i = 0; i < files.size(); ++i) {
        const uint32_t pair[2] = {first_id + i, kFirstBase + i};
        put(pair, sizeof pair);
    }
    const uint64_t mft = out.size();
    rows[2] = {mft, static_cast<uint32_t>(24 * (rows.size() + 1)), 0};
    const uint32_t head[5] = {0, 0, static_cast<uint32_t>(rows.size() + 1), 0, 0};
    put("Mft\x1a", 4);
    put(head, sizeof head);
    for (const Row& r : rows) {
        const uint32_t none[2] = {};
        const uint16_t flag = 0;
        put(&r.offset, 8), put(&r.size, 4), put(&r.packed, 2), put(&flag, 2), put(none, 8);
    }
    DatHeader h{};
    h.version = 0x97;
    std::memcpy(h.identifier, "AN\x1a", 3);
    h.header_size = sizeof h;
    h.chunk_size = 512;
    h.mft_offset = mft;
    h.mft_size = rows[2].size;
    std::memcpy(out.data(), &h, sizeof h);
    return out;
}

/// A file that goes with the test.
struct File {
    std::filesystem::path path;
    explicit File(const char* name)
        : path(std::filesystem::temp_directory_path() / (std::string("cm_") + name + "_" + std::to_string(GetCurrentProcessId()) + ".dat")) {}
    ~File() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    std::string name() const { return path.string(); }
    /// Writes it whole, dated @p minutes ago: a file written this second is not shared yet.
    void write(const Bytes& bytes, int minutes) const {
        std::ofstream(path, std::ios::binary | std::ios::trunc)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        date(minutes);
    }
    void date(int minutes) const {
        std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() - std::chrono::minutes(minutes));
    }
};

} // namespace small_archive
