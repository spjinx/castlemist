/// @file
/// @brief An `mpsd` map shadow's preview: its tiles as one picture for the image
///        viewer (format/map_shadow.h, docs/research/gw2-map-shadows.md).

#include "internal.h"

#include <cstdio>
#include <exception>

#include "castlemist/core/text.h"
#include "castlemist/format/map_shadow.h"

namespace castlemist::extract {

namespace {

namespace fmt = castlemist::format;

/// The preview keeps at most this many pixels (4096 x 4096): a larger shadow is
/// shown at 1/2 size or less. The largest retail picture is 8192 x 5760.
constexpr size_t kMaxPreviewPixels = size_t{4096} * 4096;

/// The map whose `shex` chunk names this entry, or 0. An entry has several
/// fileIds; the list knows the one the map uses. @p file_ids are the entry's own
/// when the caller knows them. Only without them is the archive opened to look
/// them up, which reads its whole file table (1.4 s in a debug build).
uint32_t owner_of(const std::string& dat_path, uint32_t base_id, const std::vector<uint32_t>* file_ids) {
    if (file_ids != nullptr) {
        for (uint32_t file_id : *file_ids)
            if (const uint32_t map = fmt::map_shadow_owner(file_id)) return map;
        return 0;
    }
    if (dat_path.empty() || base_id == 0) return 0;
    try {
        Gw2Dat dat;
        load_dat_file(dat, dat_path);
        for (uint32_t file_id : get_by_file_id(dat, base_id))
            if (const uint32_t map = fmt::map_shadow_owner(file_id)) return map;
    } catch (const std::exception&) {
    }
    return 0;
}

void show_text(ExtractedEntry& result, const std::string& text) {
    result.kind = PreviewKind::Text;
    result.is_image = false;
    result.text_preview = castlemist::core::from_ascii(text);
}

} // namespace

void build_map_shadow_preview(ExtractedEntry& result, const std::string& dat_path, uint32_t base_id,
                              const std::vector<uint32_t>* file_ids) {
    const std::vector<uint8_t>& d = result.decompressed;
    const fmt::MapShadow shadow = fmt::read_map_shadow(d.data(), d.size());
    if (!shadow.ok()) {
        show_text(result, "This shadow file cannot be shown: " + shadow.error + ".");
        return;
    }
    const std::string size_text = std::to_string(shadow.width) + " x " + std::to_string(shadow.height);
    if (shadow.empty()) {
        show_text(result, "This shadow file is empty: it has no picture in it.");
        return;
    }
    const int step = fmt::map_shadow_step(shadow, kMaxPreviewPixels);
    const fmt::MapShadowImage image = fmt::decode_map_shadow(d.data(), d.size(), shadow, step);
    if (!image.ok()) {
        show_text(result, "This shadow file cannot be shown: " + image.error + ".");
        return;
    }
    if (image.counts[fmt::kShadowDepth] == 0) {
        show_text(result, "This shadow file has no shadows in it (" + size_text + " pixels, all clear).");
        return;
    }
    std::vector<uint8_t> rgba = fmt::map_shadow_rgba(image);
    if (rgba.empty()) {
        show_text(result, "This shadow file cannot be shown: the picture could not be made.");
        return;
    }

    const uint32_t map = owner_of(dat_path, base_id, file_ids);
    result.kind = PreviewKind::Image;
    result.is_image = true;
    result.preview_dxgi_format = 28;  // DXGI_FORMAT_R8G8B8A8_UNORM
    result.preview_width = static_cast<uint32_t>(image.width);
    result.preview_height = static_cast<uint32_t>(image.height);
    result.preview_pitch = result.preview_width * 4;
    result.preview_pixels = std::move(rgba);

    // The label is what the viewer's corner and the header show beside the size.
    // Short, so a narrow window has room for it: the note below says the rest.
    std::string label = "Map shadow";
    if (map) label += ", map file " + std::to_string(map);
    if (step > 1) label += ", 1/" + std::to_string(step) + " size";
    result.preview_format_label = std::move(label);

    const size_t total = static_cast<size_t>(image.width) * image.height;
    char buf[768];
    std::snprintf(buf, sizeof buf,
                  "Map shadow: the map seen from the sun. Black is nearest the sun, white is farthest.\r\n"
                  "Clear parts cast no shadow, are outside the map, or have no data.\r\n"
                  "Square blocks are stored that way in the file.\r\n"
                  "%s"
                  "Full size: %s pixels%s\r\n"
                  "Tiles: %zu of %u x %u (%zu packed, %zu flat)\r\n"
                  "Shadow depth on %.1f%% of the picture, clear %.1f%%, outside the map %.1f%%, no data %.1f%%\r\n",
                  map ? ("Belongs to map file " + std::to_string(map) + ".\r\n").c_str() : "Map: not known.\r\n",
                  size_text.c_str(), step > 1 ? (" (shown at 1/" + std::to_string(step) + " size)").c_str() : "",
                  shadow.tiles.size(), shadow.tile_width, shadow.tile_height, shadow.packed_tiles, shadow.flat_tiles,
                  100.0 * image.counts[fmt::kShadowDepth] / total, 100.0 * image.counts[fmt::kShadowOpen] / total,
                  100.0 * image.counts[fmt::kShadowOutside] / total, 100.0 * image.counts[fmt::kShadowNoData] / total);
    std::string note = buf;
    if (shadow.has_light) {
        std::snprintf(buf, sizeof buf, "Sun direction: %.3f, %.3f, %.3f (map space, +z is down)\r\n", shadow.dir[0],
                      shadow.dir[1], shadow.dir[2]);
        note += buf;
    }
    if (!note.empty() && note.size() >= 2) note.resize(note.size() - 2);  // the panel adds the last line break
    result.preview_note = castlemist::core::from_ascii(note);
}

} // namespace castlemist::extract
