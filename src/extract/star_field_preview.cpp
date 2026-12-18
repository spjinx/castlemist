/// @file
/// @brief A STAR packfile's preview: its stars and its atlas (docs/research/gw2-sky.md §8.2).

#include "internal.h"

#include <exception>

#include "castlemist/format/dds.h"

namespace castlemist::extract {

namespace {

/// The atlas @p file_id decoded into @p sf, or why not in its atlas_status.
/// §8.2: the atlas is a plain DDS (187543: 256 x 256 A8R8G8B8), which the ATEX
/// decoder does not read; the texture decoder is the fallback for anything else.
void load_atlas(StarFieldPreview& sf, uint32_t file_id, const std::string& dat_path) {
    if (dat_path.empty()) {
        sf.atlas_status = "no archive to read it from; stars drawn as dots";
        return;
    }
    try {
        Gw2Dat dat;
        load_dat_file(dat, dat_path);
        const uint32_t base = get_by_base_id(dat, file_id);
        if (base == 0 || base - 1 >= dat.mft_data_list.size()) {
            sf.atlas_status = "not in this archive; stars drawn as dots";
            return;
        }
        const std::vector<uint8_t> bytes = decompress_by_index(dat, base - 1);
        uint32_t w = 0, h = 0;
        std::vector<uint8_t> rgba;
        if (castlemist::dds::decode_rgba8(bytes.data(), bytes.size(), w, h, rgba) && w && h &&
            rgba.size() == static_cast<size_t>(w) * h * 4) {
            sf.atlas_width = static_cast<int>(w);
            sf.atlas_height = static_cast<int>(h);
            sf.atlas_rgba = std::move(rgba);
            sf.atlas_status = std::to_string(w) + " x " + std::to_string(h) + " DDS";
            return;
        }
        ModelTextureCPU t;
        if (decode_texture_rgba(dat, file_id, t) && t.width > 0 && t.height > 0 &&
            t.rgba.size() == static_cast<size_t>(t.width) * t.height * 4) {
            sf.atlas_width = t.width;
            sf.atlas_height = t.height;
            sf.atlas_rgba = std::move(t.rgba);
            sf.atlas_status = std::to_string(t.width) + " x " + std::to_string(t.height) + " " + t.fmt;
            return;
        }
        sf.atlas_status = "not a decodable texture; stars drawn as dots";
    } catch (const std::exception& e) {
        sf.atlas_status = std::string("could not be read (") + e.what() + "); stars drawn as dots";
    }
}

} // namespace

void build_star_field_preview(ExtractedEntry& result, const std::string& dat_path) {
    result.kind = PreviewKind::StarField;
    StarFieldPreview& sf = result.star_field;
    sf = StarFieldPreview{};
    sf.field = castlemist::format::read_star_field(result.decompressed.data(), result.decompressed.size());
    if (!sf.field.ok()) {
        // Shown on the text surface instead of the star map.
        const std::string& e = sf.field.error;
        result.text_preview = L"This is a sky's star field (STAR packfile), but it could not be read:\r\n\r\n" +
                              std::wstring(e.begin(), e.end());   // ASCII
        return;
    }
    if (!sf.field.atlas)
        sf.atlas_status = "none named; stars drawn as dots";
    else
        load_atlas(sf, sf.field.atlas, dat_path);
    result.text_preview = L"Star field (STAR): " + std::to_wstring(sf.field.stars.size()) + L" stars, atlas fileId " +
                          std::to_wstring(sf.field.atlas) + L".\r\nThe star map is in the Preview tab.";
}

} // namespace castlemist::extract
