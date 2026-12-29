#include "castlemist/extract/old_file.h"

#include "castlemist/native/cmp_compress_method0.hpp"

#include <algorithm>
#include <exception>
#include <vector>

namespace castlemist::extract {

std::optional<MftData> find_old_file(const Gw2Dat& dat, uint64_t offset, uint32_t stored, uint32_t crc, uint16_t flag) {
    if (offset == 0 || stored == 0) return std::nullopt;
    if (std::ranges::any_of(dat.mft_data_list, [&](const MftData& e) {
            return e.size != 0 && e.offset < offset + stored && offset < e.offset + e.size;
        }))
        return std::nullopt;
    MftData old;
    old.offset = offset;
    old.size = stored;
    old.crc = crc;
    old.compression_flag = flag;
    try {
        const std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, old);
        // The MFT's crc is the CRC-32C of the stored bytes. For a file of one block that only
        // says a whole file of this size lies here (db::kOneBlockCrc), at the place it had.
        if (raw.size() != stored || cmp::crc32c(raw.data(), raw.size()) != crc) return std::nullopt;
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return old;
}

} // namespace castlemist::extract
