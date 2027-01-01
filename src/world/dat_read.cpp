/// @file
/// @brief read_file_bytes: the world layer's one dat read (see dat_read.h).

#include "castlemist/world/dat_read.h"

#include "castlemist/native/cmp_decompress_method0.hpp"

#include <exception>
#include <string>

namespace castlemist::world {

std::optional<std::vector<uint8_t>> read_file_bytes(Gw2Dat& dat, uint32_t fileId, size_t maxBytes) {
    const uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base > dat.mft_data_list.size()) return std::nullopt;
    const MftData& e = dat.mft_data_list[base - 1];
    try {
        return read_entry(dat.file_info.file_path, e, maxBytes);
    } catch (const castlemist::cmp::decode_error&) {
        throw;   // bad data, not I/O
    } catch (const std::exception& what) {
        throw DatIoError("file " + std::to_string(fileId) + ": cannot read: " + what.what());
    }
}

} // namespace castlemist::world
