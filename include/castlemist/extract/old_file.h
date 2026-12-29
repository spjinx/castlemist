/// @file
/// @brief A file as it was before a game update, when its bytes are still in the archive.
///
/// The game writes a changed file to a free place in Gw2.dat and marks the old place free. The
/// old bytes stay until something else is written there.
#pragma once

#include <cstdint>
#include <optional>

#include "castlemist/native/gw2dat.h"

namespace castlemist::extract {

/// The old entry at @p offset, as its MFT row was (castlemist/db/whats_new.h's NewsEntry::old_*),
/// when no entry of @p dat uses that place now and the bytes there still have its checksum.
/// Reads the whole entry. The result can go to extract_entry(file_path, entry).
std::optional<MftData> find_old_file(const Gw2Dat& dat, uint64_t offset, uint32_t stored, uint32_t crc, uint16_t flag);

} // namespace castlemist::extract
