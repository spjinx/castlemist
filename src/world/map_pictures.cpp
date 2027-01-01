/// @file
/// @brief The game's paged pictures of an open archive (castlemist/world/map_pictures.h).

#include "castlemist/world/map_pictures.h"

#include "castlemist/extract/pimg_paged.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "content_packs.h"

#include <cstring>
#include <optional>
#include <set>

namespace castlemist::world {

namespace fmt = castlemist::format;

namespace {

/// A map file up to the end of its trn chunk: the rest, often far more, is not unpacked.
std::vector<uint8_t> up_to_terrain(Gw2Dat& dat, uint32_t file) {
    for (size_t want = size_t{1} << 16;;) {
        std::optional<std::vector<uint8_t>> bytes = read_file_bytes(dat, file, want);
        if (!bytes || bytes->size() < 16) return {};
        const auto u32 = [&](size_t p) {
            uint32_t v = 0;
            std::memcpy(&v, bytes->data() + p, 4);
            return v;
        };
        size_t pos = (*bytes)[6] | (*bytes)[7] << 8;
        while (pos + 16 <= bytes->size()) {
            const uint64_t end = uint64_t{pos} + 8 + u32(pos + 4);
            if (std::memcmp(bytes->data() + pos, "trn", 4) == 0) {
                if (end <= bytes->size() || bytes->size() < want) return std::move(*bytes);
                pos = static_cast<size_t>(end);
                break;
            }
            pos = static_cast<size_t>(end);
        }
        if (bytes->size() < want || pos + 16 <= want) return {};   // no such chunk
        want = pos + 16;
    }
}

} // namespace

fmt::MapPictures read_map_pictures(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop, const std::vector<uint32_t>& map_files) {
    auto packs = read_packs(dat, threads, stop, [](castlemist::cntc::Pack&& p, const std::vector<uint8_t>&, size_t) { return fmt::map_picture_part(std::move(p)); });
    if (!packs) return {};
    fmt::MapPictureLinks links = fmt::link_map_pictures(std::move(*packs));
    if (links.uses.empty()) {
        fmt::MapPictures none;
        none.error = links.error;
        return none;
    }

    // The terrain's pictures: each map file names its own.
    std::set<uint32_t> files(map_files.begin(), map_files.end());
    for (const auto& m : links.maps)
        if (m.file) files.insert(m.file);
    const std::vector<uint32_t> maps(files.begin(), files.end());
    std::vector<uint32_t> painted(maps.size());
    if (const auto tpl = castlemist::tpl::get_or_auto_load()) {
        if (!side_by_side(maps.size(), threads, stop, [&](size_t i) {
                try {
                    const std::vector<uint8_t> bytes = up_to_terrain(dat, maps[i]);
                    if (!bytes.empty()) painted[i] = castlemist::model::Extractor(bytes, *tpl).parseTerrainMaterials().pimgFileId;
                } catch (const std::exception&) {}   // its picture stays unnamed
            }))
            return {};
    } else {
        links.error = "the terrain's pictures need the struct file (gw2_packfile.json)";
    }
    std::vector<std::pair<uint32_t, uint32_t>> terrain;
    for (size_t i = 0; i < maps.size(); ++i)
        if (painted[i]) terrain.emplace_back(maps[i], painted[i]);

    // The pages.
    std::set<uint32_t> named;
    for (const auto& u : links.uses) named.insert(u.file);
    for (const auto& t : terrain) named.insert(t.second);
    const std::vector<uint32_t> pictures(named.begin(), named.end());
    std::vector<std::vector<uint32_t>> textures(pictures.size());
    if (!side_by_side(pictures.size(), threads, stop, [&](size_t i) {
            try {
                castlemist::extract::PagedImage grid;
                const std::optional<std::vector<uint8_t>> bytes = read_file_bytes(dat, pictures[i]);
                if (!bytes || !castlemist::extract::parse_paged_image(*bytes, true, grid)) return;
                for (const auto& page : grid.pages)
                    if (page.file_id) textures[i].push_back(page.file_id);
            } catch (const std::exception&) {}   // its pages stay unnamed
        }))
        return {};
    std::vector<std::pair<uint32_t, uint32_t>> pages;
    for (size_t i = 0; i < pictures.size(); ++i)
        for (const uint32_t t : textures[i]) pages.emplace_back(t, pictures[i]);
    return fmt::name_map_pictures(links, terrain, {}, std::move(pages), castlemist::cmap::text_source_of(dat), stop);
}

} // namespace castlemist::world
