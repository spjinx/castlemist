#include "castlemist/character/guild_emblem.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

namespace castlemist::character {

namespace {

// Every skin whose model has the slot "emblemtex" and shows some of it: all 14,279 of the archive were searched
// (2026-12-30). The plain cape 11027 has the slot too, but all of its UVs are in one corner of the picture.
constexpr uint32_t kSkins[] = {
    794,   795,   1484,  2342,  2343,  2344,  2373,  2744, 2774, 3243, 4542, 4543, 4544, 4545, 4546, 4547, 4548, 4553, 4812,
    5354,  5355,  5356,  5358,  5359,  5360,  5361,  5364, 5365, 5654, 5701, 6163, 6179, 6218, 6288, 6343, 6748, 6750, 6754,
    6755,  6761,  6762,  6763,  6766,  6769,  6770,  6771, 6773, 6775, 6776, 6778, 6781, 6782, 6854, 9051, 11025, 13233};

} // namespace

bool takes_guild_emblem(uint32_t skin_id) { return std::binary_search(std::begin(kSkins), std::end(kSkins), skin_id); }

bool shows_guild_emblem(const CharacterManifest& m) {
    return std::any_of(m.pieces.begin(), m.pieces.end(), [](const ManifestPiece& p) { return takes_guild_emblem(p.skin_id); });
}

bool is_guild_id(std::string_view id) {
    return id.size() == 36 && id.find_first_not_of("0123456789abcdefABCDEF-") == std::string_view::npos;
}

std::optional<GuildEmblem> emblem_from_guild(std::string_view json) {
    const nlohmann::json j = nlohmann::json::parse(json, nullptr, false);
    if (!j.is_object() || !j.contains("emblem") || !j["emblem"].is_object()) return std::nullopt;
    const nlohmann::json& e = j["emblem"];
    const auto number = [](const nlohmann::json& v) { return v.is_number_unsigned() ? v.get<uint32_t>() : 0u; };
    GuildEmblem out;
    const auto part = [&](const char* name, uint32_t& id, size_t first, size_t count) {
        if (!e.contains(name) || !e[name].is_object()) return;
        const nlohmann::json& p = e[name];
        if (p.contains("id")) id = number(p["id"]);
        if (!p.contains("colors") || !p["colors"].is_array()) return;
        for (size_t i = 0; i < std::min(count, p["colors"].size()); ++i) out.colors[first + i] = number(p["colors"][i]);
    };
    part("background", out.background, 0, 1);
    part("foreground", out.foreground, 1, 2);
    if (!out.foreground) return std::nullopt;
    if (e.contains("flags") && e["flags"].is_array())
        for (const nlohmann::json& f : e["flags"]) {
            constexpr std::pair<std::string_view, uint8_t> kNames[] = {{"FlipBackgroundHorizontal", uint8_t{1}},
                                                                       {"FlipBackgroundVertical", uint8_t{2}},
                                                                       {"FlipForegroundHorizontal", uint8_t{4}},
                                                                       {"FlipForegroundVertical", uint8_t{8}}};
            for (const auto& [name, bit] : kNames)
                if (f.is_string() && f.get_ref<const std::string&>() == name) out.flips |= bit;
        }
    return out;
}

} // namespace castlemist::character
