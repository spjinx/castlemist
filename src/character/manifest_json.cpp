#include "castlemist/character/manifest_json.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace castlemist::character {
using nlohmann::json;

namespace {

std::string to_hex(const std::array<uint8_t, 3>& rgb) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", rgb[0], rgb[1], rgb[2]);
    return buf;
}

std::string to_hex64(uint64_t v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%016llX", static_cast<unsigned long long>(v));
    return buf;
}

uint64_t from_hex64(const std::string& s) {
    return s.size() > 2 ? std::strtoull(s.c_str() + 2, nullptr, 16) : 0;
}

std::array<uint8_t, 3> from_hex(const std::string& s) {
    std::array<uint8_t, 3> rgb{};
    unsigned r = 0, g = 0, b = 0;
    if (s.size() == 7 && s[0] == '#' && std::sscanf(s.c_str() + 1, "%2x%2x%2x", &r, &g, &b) == 3)
        rgb = {static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b)};
    return rgb;
}

} // namespace

json manifest_to_json(const CharacterManifest& m) {
    json pieces = json::array();
    for (const ManifestPiece& p : m.pieces) {
        json dyes = json::array();
        for (const ManifestDye& d : p.dyes) {
            json dj = {{"slot", d.slot},
                            {"color_id", d.color_id},
                            {"color_name", d.color_name},
                            {"material", d.material},
                            {"rgb", to_hex(d.rgb)},
                            {"known", d.known}};
            if (d.shift)
                dj["shift"] = {{"brightness", d.shift->brightness}, {"contrast", d.shift->contrast},
                               {"hue", d.shift->hue}, {"saturation", d.shift->saturation},
                               {"lightness", d.shift->lightness}};
            dyes.push_back(std::move(dj));
        }
        pieces.push_back({{"slot", p.slot},
                          {"item_id", p.item_id},
                          {"item_name", p.item_name},
                          {"skin_id", p.skin_id},
                          {"skin_name", p.skin_name},
                          {"weight_class", p.weight_class},
                          {"skin_type", p.skin_type},
                          {"skin_token", to_hex64(p.skin_token)},
                          {"file_ids", p.file_ids},
                          {"status", to_string(p.status)},
                          {"dyes", dyes}});
        if (p.version) pieces.back()["weapon_version"] = std::string(1, p.version);
    }
    json out = {{"version", 1},
            {"name", m.name},
            {"race", m.race},
            {"gender", m.gender},
            {"profession", m.profession},
            {"level", m.level},
            {"tab", {{"id", m.tab_id}, {"name", m.tab_name}}},
            {"pieces", pieces}};
    if (!m.look_slots.empty()) out["dress_up"] = {{"look", m.look}, {"changed", m.look_slots}};
    if (m.infusion) out["infusion"] = {{"item_id", m.infusion}, {"name", m.infusion_name}};
    if (m.emblem.any()) out["guild_emblem"] = emblem_to_json(m.emblem);
    return out;
}

json emblem_to_json(const GuildEmblem& e) {
    return {{"background", e.background}, {"foreground", e.foreground}, {"colors", e.colors}, {"flips", e.flips}};
}

GuildEmblem emblem_from_json(const json& j) {
    const auto number = [](const json& v, uint64_t most) {
        if (!v.is_number_unsigned() || v.get<uint64_t>() > most) throw std::runtime_error("a guild emblem has a number that is none");
        return static_cast<uint32_t>(v.get<uint64_t>());
    };
    if (!j.is_object() || !j.contains("background") || !j.contains("foreground") || !j.contains("colors") || !j["colors"].is_array() ||
        j["colors"].size() != 3)
        throw std::runtime_error("a guild emblem is not whole");
    GuildEmblem e;
    e.background = number(j["background"], UINT32_MAX);
    e.foreground = number(j["foreground"], UINT32_MAX);
    for (size_t i = 0; i < 3; ++i) e.colors[i] = number(j["colors"][i], UINT32_MAX);
    if (j.contains("flips")) e.flips = static_cast<uint8_t>(number(j["flips"], 15));
    return e;
}

CharacterManifest manifest_from_json(const json& j) {
    if (!j.is_object() || j.value("version", 0) != 1) throw std::runtime_error("unsupported manifest version");
    try {
        CharacterManifest m;
        m.name = j.at("name").get<std::string>();
        m.race = j.at("race").get<std::string>();
        m.gender = j.at("gender").get<std::string>();
        m.profession = j.at("profession").get<std::string>();
        m.level = j.at("level").get<int>();
        m.tab_id = j.at("tab").at("id").get<int>();
        m.tab_name = j.at("tab").at("name").get<std::string>();
        for (const json& pj : j.at("pieces")) {
            ManifestPiece p;
            p.slot = pj.at("slot").get<std::string>();
            p.item_id = pj.at("item_id").get<uint32_t>();
            p.item_name = pj.at("item_name").get<std::string>();
            p.skin_id = pj.at("skin_id").get<uint32_t>();
            p.skin_name = pj.at("skin_name").get<std::string>();
            p.weight_class = pj.at("weight_class").get<std::string>();
            p.skin_type = pj.value("skin_type", std::string());
            p.skin_token = from_hex64(pj.value("skin_token", std::string()));
            p.file_ids = pj.at("file_ids").get<std::vector<uint32_t>>();
            auto st = piece_status_from_string(pj.at("status").get<std::string>());
            if (!st) throw std::runtime_error("unknown piece status");
            p.status = *st;
            if (const std::string v = pj.value("weapon_version", std::string()); v.size() == 1 && v[0] >= 'a' && v[0] <= 'z') p.version = v[0];
            for (const json& dj : pj.at("dyes")) {
                ManifestDye d;
                d.slot = dj.at("slot").get<int>();
                d.color_id = dj.at("color_id").get<uint32_t>();
                d.color_name = dj.at("color_name").get<std::string>();
                d.material = dj.at("material").get<std::string>();
                d.rgb = from_hex(dj.at("rgb").get<std::string>());
                d.known = dj.at("known").get<bool>();
                if (dj.contains("shift")) {
                    const json& sj = dj["shift"];
                    d.shift = DyeShift{sj.at("brightness").get<float>(), sj.at("contrast").get<float>(),
                                       sj.at("hue").get<float>(), sj.at("saturation").get<float>(),
                                       sj.at("lightness").get<float>()};
                }
                p.dyes.push_back(std::move(d));
            }
            m.pieces.push_back(std::move(p));
        }
        if (j.contains("dress_up")) {
            m.look = j["dress_up"].value("look", std::string());
            m.look_slots = j["dress_up"].at("changed").get<std::vector<std::string>>();
        }
        if (j.contains("infusion")) {
            m.infusion = j["infusion"].at("item_id").get<uint32_t>();
            m.infusion_name = j["infusion"].value("name", std::string());
        }
        if (j.contains("guild_emblem")) m.emblem = emblem_from_json(j["guild_emblem"]);
        return m;
    } catch (const json::exception& e) {
        throw std::runtime_error(std::string("malformed manifest: ") + e.what());
    }
}

} // namespace castlemist::character
