#include "castlemist/format/map_metadata.h"

#include "castlemist/core/packfile.h"

namespace castlemist::format {
namespace {

using core::Bytes;

MapMetadata failed(std::string why) {
    MapMetadata m;
    m.error = std::move(why);
    return m;
}

const char kCutOff[] = "The file is cut off or damaged: its map list runs past the end of the file.";

} // namespace

MapMetadata read_map_metadata(const std::vector<uint8_t>& bytes) {
    if (!core::is_packfile(bytes, "mMet")) return failed("This is not a map metadata file (mMet).");
    core::PackfileHeader header;
    core::read_header(bytes, header);
    const Bytes file(bytes);
    if (header.header_size < 12 || !file.has(header.header_size, 16))
        return failed("The file is cut off: it ends before its first chunk.");

    constexpr size_t kMaxChunks = 64;
    const core::PackfileChunk* main = nullptr;
    const auto chunks = core::chunks(bytes, kMaxChunks);
    for (const auto& chunk : chunks) {
        if (chunk.size < 8 || !file.has(chunk.offset + 8, chunk.size))
            return failed("The file is cut off or damaged: a chunk runs past the end of the file.");
        if (!main && file.match(chunk.offset, "Main", 4)) main = &chunk;
    }
    if (!main) return failed("The file has no map list (no Main chunk).");
    if (main->version != 0)
        return failed("This map list is a newer kind (version " + std::to_string(main->version) +
                      ") that Castlemist can't read yet.");

    // The chunk's own bytes: nothing outside them is read.
    const size_t header_size = file.u16(main->offset + 10);
    const size_t chunk_size = 8ull + main->size;
    if (header_size < 16 || header_size > chunk_size) return failed(kCutOff);
    const Bytes data(file.data() + main->offset + header_size, chunk_size - header_size);
    const size_t ptr = header.pointer_size == 8 ? 8 : 4;
    if (!data.has(0, 4 + ptr)) return failed(kCutOff);

    MapMetadata m;
    const size_t count = data.u32(0);
    if (count == 0) {
        m.ok = true;
        return m;
    }
    if (count > kMaxMapMetadataEntries)
        return failed("The file is damaged: it says it lists " + std::to_string(count) + " maps.");
    // The pointer is relative to its own field, at offset 4.
    const int64_t delta = ptr == 8 ? data.i64(4) : data.i32(4);
    const int64_t size = static_cast<int64_t>(data.size());
    if (delta == 0 || delta < -4 || delta >= size - 4) return failed(kCutOff);
    const size_t first = static_cast<size_t>(4 + delta);
    constexpr size_t kRecord = 3;
    if (count > (data.size() - first) / kRecord) return failed(kCutOff);

    m.maps.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const size_t at = first + i * kRecord;
        m.maps.push_back({data.u16(at), data.u8(at + 2)});
    }
    m.ok = true;
    return m;
}

// The names are the type words of the game's public web API (/v2/maps), checked map by
// map against this file on 2026-12-21 (docs/research/gw2-map-metadata.md). Types 0, 1 and
// 18 have no word there, so they have no name here. Type 16 is "Public" there too.
const char* map_type_name(uint8_t type) {
    switch (type) {
    case 2: return "PvP";
    case 4: return "Instance";
    case 5: return "Public";
    case 7: return "Tutorial";
    case 9: return "Center";
    case 10: return "Blue home";
    case 11: return "Green home";
    case 12: return "Red home";
    case 14: return "Jump puzzle";
    case 15: return "Edge of the Mists";
    case 16: return "Public";
    default: return "";
    }
}

} // namespace castlemist::format
