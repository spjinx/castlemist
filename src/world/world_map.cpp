/// @file
/// @brief The game's world map of an open archive (castlemist/world/world_map.h).

#include "castlemist/world/world_map.h"

#include "castlemist/format/content_text_names.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "content_packs.h"

#include <algorithm>
#include <optional>

namespace castlemist::world {

namespace fmt = castlemist::format;

fmt::WorldMap read_world_map(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop) {
    auto packs = read_packs(dat, threads, stop, [](castlemist::cntc::Pack&& p, const std::vector<uint8_t>&, size_t) { return fmt::world_map_part(std::move(p)); });
    if (!packs) return {};
    fmt::WorldMap out = fmt::link_world_map(std::move(*packs));
    if (!out.floors.empty()) fmt::name_world_map(out, castlemist::cmap::text_source_of(dat), stop);
    return out;
}

std::vector<MapAreaShape> read_map_areas(Gw2Dat& dat, uint32_t map_file) {
    std::vector<MapAreaShape> out;
    const auto tpl = castlemist::tpl::get_or_auto_load();
    const std::optional<std::vector<uint8_t>> bytes = tpl ? read_file_bytes(dat, map_file) : std::nullopt;
    if (!bytes) return out;
    for (const auto& a : castlemist::model::Extractor(*bytes, *tpl).parseMapAreas().areas) {
        MapAreaShape s;
        s.token = a.token;
        s.floor = static_cast<int8_t>(a.floor);
        s.flags = a.flags;
        float ground = 0;
        for (size_t i = 0; i + 2 < a.points.size(); i += 3) {
            s.outline.push_back({a.points[i], a.points[i + 1]});
            ground = i ? std::max(ground, a.points[i + 2]) : a.points[i + 2];   // up = -Z: the lowest corner
        }
        if (s.outline.size() < 3) continue;
        s.low = -ground;
        s.high = s.low + a.height;
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace castlemist::world
