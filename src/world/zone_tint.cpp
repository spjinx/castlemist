/// @file
/// @brief The colour of each plant of a map's zones (zone_tint.h).

#include "castlemist/world/zone_tint.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <exception>
#include <map>
#include <mutex>

namespace castlemist::world {

std::array<uint8_t, 3> zone_model_color(float hue, float saturation, float value) {
    const auto byte = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    const uint8_t v = byte(value);
    if (!(saturation >= 1e-6f)) return {v, v, v};
    float h = hue * 6.0f;
    if (!(h < 6.0f)) h = 0;
    const int sector = static_cast<int>(h);
    const float f = h - static_cast<float>(sector);
    const uint8_t p = byte((1 - saturation) * value), q = byte((1 - f * saturation) * value),
                  t = byte((1 - (1 - f) * saturation) * value);
    switch (sector) {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
    }
}

uint32_t zone_instance_tint(const ZoneScatter& z, const ZoneInstance& i) {
    if (i.layer >= z.layers.size()) return 0;
    const ZoneLayer& l = z.layers[i.layer];
    if (!(l.layerFlags & kZoneLayerTinted)) return 0;
    const uint8_t flag = i.placement < z.placements.size() ? z.placements[i.placement].flag : 0;
    const size_t slot = (flag >> 1) & 7;
    const ZoneLayerModel* own = slot < l.models.size() ? &l.models[slot] : nullptr;
    if (l.hasSubModel && l.subModel.model == i.model && !(own && own->model == i.model)) {
        if (l.layerFlags & kZoneLayerSubPlain) return 0;
        own = &l.subModel;
    }
    if (own && (own->flags & kZoneModelPlain)) return 0;
    // The layer's material replaces the model's on the ground cover only (flag bit 0; 0x140cc71c0).
    const bool replaced = (flag & 1) && l.materialTakesColor >= 0;
    if (replaced && l.materialTakesColor == 0) return 0;

    uint64_t seed = (uint64_t(i.placement) << 32) ^ i.layer;
    const uint64_t cell = splitmix64_next(seed);
    seed = cell ^ ((uint64_t(std::bit_cast<uint32_t>(i.world[12])) << 32) | std::bit_cast<uint32_t>(i.world[13]));
    const auto draw = [&](const float range[2]) {
        const float a = std::isfinite(range[0]) ? std::clamp(range[0], 0.0f, 1.0f) : 0.0f;
        const float b = std::isfinite(range[1]) ? std::clamp(range[1], 0.0f, 1.0f) : a;
        return a + (b - a) * (static_cast<float>(splitmix64_next(seed) >> 40) / 16777216.0f);
    };
    // A hue range may run past 1, over the red (0.9..1.4); the client turns a hue above 1 back by 1 (0x140cc5432).
    const float h0 = std::isfinite(l.hslRanges[0][0]) ? l.hslRanges[0][0] : 0.0f;
    const float h1 = std::isfinite(l.hslRanges[0][1]) ? l.hslRanges[0][1] : h0;
    float h = h0 + (h1 - h0) * (static_cast<float>(splitmix64_next(seed) >> 40) / 16777216.0f);
    if (h > 1.0f) h -= 1.0f;
    h = std::clamp(h, 0.0f, 1.0f);
    const float s = draw(l.hslRanges[1]), v = draw(l.hslRanges[2]);
    const std::array<uint8_t, 3> c = zone_model_color(h, s, v);
    const uint32_t rgb = c[0] | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16;
    if (rgb == 0x808080) return 0;   // the neutral 0.5: most layers that are not coloured
    return rgb | kZoneTintSet | (replaced ? kZoneTintAll : 0);
}

std::array<float, 3> zone_tint_linear(uint32_t tint) {
    static const std::array<float, 256> kLut = [] {
        std::array<float, 256> t{};
        for (int k = 0; k < 256; ++k) t[static_cast<size_t>(k)] = std::pow(static_cast<float>(k) / 255.0f * 2.0f, 2.2f);
        return t;
    }();
    if (!(tint & kZoneTintSet)) return {1, 1, 1};
    return {kLut[tint & 255], kLut[(tint >> 8) & 255], kLut[(tint >> 16) & 255]};
}

bool amat_takes_color(Gw2Dat& dat, const nlohmann::json& tpl, uint32_t amatFile) {
    static std::mutex mutex;
    static std::map<uint32_t, bool> known;
    if (!amatFile || amatFile == 57320) return false;   // 57320: the colour is on the edge glow
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (const auto it = known.find(amatFile); it != known.end()) return it->second;
    }
    bool takes = false;
    try {
        if (const auto bytes = read_file_bytes(dat, amatFile)) {
            const auto set = castlemist::model::Extractor(*bytes, tpl).extractAmat(0);
            takes = extract::placement_colours_all(set, set.vsIndex, set.psIndex);
        }
    } catch (const DatIoError&) {
        throw;
    } catch (const std::exception&) {
        takes = false;
    }
    std::lock_guard<std::mutex> lock(mutex);
    return known.emplace(amatFile, takes).first->second;
}

void read_zone_layer_materials(Gw2Dat& dat, const nlohmann::json& tpl, ZoneScatter& z) {
    for (ZoneLayer& l : z.layers)
        if (l.materialFileId && (l.layerFlags & kZoneLayerTinted))
            l.materialTakesColor = amat_takes_color(dat, tpl, l.materialFileId) ? 1 : 0;
}

std::vector<uint8_t> zone_model_materials(const WorldScene& s, uint32_t model, const ModelPreview& preview) {
    const bool used = std::any_of(s.zones.layers.begin(), s.zones.layers.end(), [&](const ZoneLayer& l) {
        return (l.layerFlags & kZoneLayerTinted) &&
               ((l.hasSubModel && l.subModel.model == model) ||
                std::any_of(l.models.begin(), l.models.end(), [&](const ZoneLayerModel& m) { return m.model == model; }));
    });
    std::vector<uint8_t> out;
    if (!used) return out;
    for (const ModelMaterialCPU& m : preview.materials) out.push_back(m.placement_tints() ? 1 : 0);
    return out;
}

} // namespace castlemist::world
