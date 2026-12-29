/// @file
/// @brief The world layer's one dat read (castlemist/world/dat_read.h).

#include "test_framework.h"

#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/world/dat_read.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>

CM_TEST(world_dat_read, a_stored_file_comes_without_its_checksums) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("cm_world_read_" + std::to_string(GetCurrentProcessId()) + ".bin");
    struct Gone {
        const std::filesystem::path& p;
        ~Gone() { std::error_code ec; std::filesystem::remove(p, ec); }
    } gone{path};
    // Over 64 KB, as some stored textures are: a checksum used to stay in the middle.
    std::vector<uint8_t> file(70000);
    for (size_t i = 0; i < file.size(); ++i) file[i] = static_cast<uint8_t>(i * 31);
    std::vector<uint8_t> raw = castlemist::cmp::add_crc32_framing(file);
    const auto write = [&] {
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    };
    write();
    Gw2Dat dat;
    dat.file_info.file_path = path.string();
    MftData e;
    e.size = static_cast<uint32_t>(raw.size());
    dat.mft_data_list = {e};
    dat.mft_file_id_data_list = {{77, 1}};
    const auto got = castlemist::world::read_file_bytes(dat, 77);
    CHECK(got.has_value());
    CHECK(*got == file);
    CHECK_FALSE(castlemist::world::read_file_bytes(dat, 78).has_value());

    // Damaged bytes are bad data; an archive that ends early is a read error.
    const auto kind = [&] {
        try {
            castlemist::world::read_file_bytes(dat, 77);
        } catch (const castlemist::world::DatIoError&) {
            return 'r';
        } catch (const std::runtime_error&) {
            return 'd';
        }
        return '-';
    };
    raw[9] ^= 1;
    write();
    CHECK_EQ(kind(), 'd');
    raw.resize(5000);
    write();
    CHECK_EQ(kind(), 'r');
}
