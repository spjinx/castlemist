/// @file
/// @brief The old bytes of a changed file (castlemist/extract/old_file.h) in a made-up archive.

#include "test_framework.h"

#include "castlemist/extract/old_file.h"
#include "castlemist/native/cmp_compress_method0.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

CM_TEST(old_file, found_only_while_its_place_is_free_and_its_bytes_are_whole) {
    const std::filesystem::path path = std::filesystem::current_path() / ("cm_old_file_" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    struct Gone {
        const std::filesystem::path& p;
        ~Gone() { std::error_code ec; std::filesystem::remove(p, ec); }
    } gone{path};
    std::vector<uint8_t> bytes(400);
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>(i * 7);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), 400);
    const uint32_t crc = castlemist::cmp::crc32c(bytes.data() + 100, 200);

    Gw2Dat dat;
    dat.file_info.file_path = path.string();
    MftData live;
    live.offset = 300;
    live.size = 100;
    dat.mft_data_list.push_back(live);

    using castlemist::extract::find_old_file;
    const auto old = find_old_file(dat, 100, 200, crc, 0);
    CHECK(old.has_value());
    CHECK_EQ(old->offset, uint64_t(100));
    CHECK_EQ(uint32_t(old->size), uint32_t(200));
    CHECK_FALSE(find_old_file(dat, 100, 200, crc + 1, 0).has_value());   // other bytes by now
    CHECK_FALSE(find_old_file(dat, 0, 0, 0, 0).has_value());             // nothing known
    CHECK_FALSE(find_old_file(dat, 350, 200, crc, 0).has_value());       // past the end, and in use
    dat.mft_data_list.edit()[0].offset = 299;                                   // a new file took its last byte
    CHECK_FALSE(find_old_file(dat, 100, 200, crc, 0).has_value());
}
