/// @file
/// @brief Where a model stands on a map (prop_places.h).

#include "castlemist/world/prop_places.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace castlemist::world {
namespace {

std::string number(float v) {
    char b[32];
    const auto r = std::to_chars(b, b + sizeof b, v == 0 ? 0.0f : v);   // no "-0"
    return {b, r.ptr};
}

double degrees(float radians) { return static_cast<double>(radians) * 180.0 / std::numbers::pi; }

/// Two places after the point, "0" to "359.99".
std::string degrees_text(float radians) {
    if (!std::isfinite(radians)) return {};
    long long n = std::llround(degrees(radians) * 100) % 36000;
    if (n < 0) n += 36000;
    std::string out = std::to_string(n / 100);
    if (n % 100) {
        std::string part = std::to_string(100 + n % 100).substr(1);
        if (part.back() == '0') part.pop_back();
        out += "." + part;
    }
    return out;
}

std::string quoted(const std::string& s) {
    if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
    std::string out = "\"";
    for (char ch : s) out += ch == '"' ? std::string("\"\"") : std::string(1, ch);
    return out + "\"";
}

} // namespace

std::optional<PropPlaces> read_prop_places(Gw2Dat& dat, const nlohmann::json& struct_template, uint32_t map,
                                           std::span<const uint32_t> files, const PropStateWords& words,
                                           const std::atomic<bool>* stop) {
    const auto over = [&] { return stop && stop->load(); };
    if (over()) return std::nullopt;
    const auto bytes = read_file_bytes(dat, map);
    if (!bytes) throw std::runtime_error("The archive has no file " + std::to_string(map) + ".");
    if (over()) return std::nullopt;
    castlemist::model::Extractor ex(*bytes, struct_template);
    const auto props = ex.parseMapProps();
    if (over()) return std::nullopt;

    PropPlaces out;
    out.props = props.size();
    for (size_t i = 0; i < props.size(); ++i) {
        const auto& p = props[i];
        if (!p.fileId || std::ranges::find(files, p.fileId) == files.end()) continue;
        PropPlace& to = out.places.emplace_back();
        to.prop = static_cast<uint32_t>(i);
        to.file_id = p.fileId;
        std::copy_n(p.pos, 3, to.pos.begin());
        std::copy_n(p.rot, 3, to.turn.begin());
        to.size = p.scale;
        to.clip = castlemist::model::labelName64(p.animSequence);
    }
    if (!words || out.places.empty()) return out;

    WorldScene scene;
    scene.props.resize(props.size());
    for (size_t i = 0; i < props.size(); ++i) {
        scene.props[i].guid = props[i].guid;
        scene.props[i].own = props[i].own;   // the layers name it by this
        scene.props[i].group = props[i].group;
    }
    scene.environment.layers = ex.parseMapLayers();
    scene.environment.lights = ex.parseMapLights();
    const std::vector<std::string> when = words(dat, scene);
    if (over()) return std::nullopt;
    for (PropPlace& p : out.places)
        if (p.prop < when.size()) p.state = when[p.prop];
    return out;
}

std::string turn_text(const std::array<float, 3>& turn) {
    if (!std::ranges::all_of(turn, [](float v) { return std::isfinite(v); })) return {};
    long long n = std::llround(degrees(turn[2])) % 360;
    if (n < 0) n += 360;
    // Half a degree off upright shows nowhere.
    const auto level = [](float v) { return std::fabs(std::remainder(degrees(v), 360.0)) < 0.5; };
    return std::to_string(n) + "\xC2\xB0" + (level(turn[0]) && level(turn[1]) ? "" : ", tilted");
}

std::string prop_places_csv(std::span<const PropPlaceRow> rows) {
    std::string out = "\xEF\xBB\xBF"
                      "Map number,Map,Map file,Model file,X,Y,Z,Turn X,Turn Y,Turn Z,Size,When,Clip\r\n";
    for (const PropPlaceRow& r : rows) {
        out += quoted(r.map_ids) + "," + quoted(r.map_name) + "," + std::to_string(r.map_file) + "," + std::to_string(r.place.file_id);
        for (float v : r.place.pos) out += "," + number(v);
        for (float v : r.place.turn) out += "," + degrees_text(v);
        out += "," + number(r.place.size) + "," + quoted(r.place.state) + "," + quoted(r.place.clip) + "\r\n";
    }
    return out;
}

} // namespace castlemist::world
