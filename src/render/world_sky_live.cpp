/// @file
/// @brief What the Map window's moving sky shows at a moment (world_sky_live.h).
///        Rules read in the client (docs/research/gw2-sky-motion.md); addresses
///        are those of the 2026-12-20 client.

#include "castlemist/render/world_sky_live.h"

#include "castlemist/render/world_sky.h"
#include "detail/math.h"
#include "world_night.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace castlemist::render {

namespace sky = castlemist::exportgltf::sky;
using Extractor = castlemist::model::Extractor;
using Card = Extractor::MapSkyCard;
using Attr = Extractor::MapSkyCardAttr;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr double kTurn = 6.283185307179586;

// Card flags.
constexpr uint32_t kFlagRays = 0x2, kFlagAim = 0x8, kFlagAimSize = 0x10, kFlagAnimated = 0x20, kFlagFlipbook = 0x40, kFlagUnderWater = 0x80;

/// A material constant's name as the file stores it (gw2-uniform-hash.md): base 23, first letter lowest.
constexpr uint32_t token(const char* name) {
    constexpr const char* kAlphabet = "abcdefghiklmnopvrstuwxy";
    uint32_t v = 0, unit = 1;
    for (; *name; ++name, unit *= 23) {
        uint32_t i = 0;
        while (kAlphabet[i] != *name) ++i;
        v += i * unit;
    }
    return v + 0x30000000u;
}

// SkyLayerValues::material by place, per material.
constexpr uint32_t kFlowNames[] = {token("colorl"),  token("colorh"),  token("fireduv"), token("flowspd"), token("flowuv"),
                                   token("flowbuv"), token("firedfl"), token("ramprmp"), token("firesfl"), token("opacity")};
constexpr uint32_t kRippleNames[] = {token("norpan"),  token("norscaa"), token("norapow"), token("norscab"), token("norbpow"),
                                     token("alphaov"), token("difclbd"), token("difclad"), token("difcolb"), token("difcola")};

struct Material {
    SkyLayerKind kind;
    const uint32_t* names;
    size_t count;
    size_t textures;
    uint32_t uvSets;   ///< bit j: the shader reads UV set j
};
const Material* material_of(uint32_t file) {
    static const Material kFlow{SkyLayerKind::Flow, kFlowNames, std::size(kFlowNames), 5, 3},
        kFlowCells{SkyLayerKind::FlowCells, kFlowNames, std::size(kFlowNames), 5, 3},
        kRipple{SkyLayerKind::Ripple, kRippleNames, std::size(kRippleNames), 3, 7},
        kCells{SkyLayerKind::Cells, nullptr, 0, 1, 1};
    switch (file) {
    case kSkyFlowMaterial: return &kFlow;
    case kSkyFlowCellsMaterial: return &kFlowCells;
    case kSkyRippleMaterial: return &kRipple;
    case kSkyCellsMaterial: return &kCells;
    default: return nullptr;
    }
}

/// 0, 1, 2 for a sky mode the live sky knows, else -1.
int slot_of(int mode) { return mode == kWorldSkyDusk ? 2 : mode == 0 || mode == 1 ? mode : -1; }
constexpr float kDayWeight[3] = {1, 0, 0.5f};

float mix(float day, float night, float t) { return night + (day - night) * t; }

bool finite(const Attr& a) {
    return std::isfinite(a.azimuth + a.latitude + a.density + a.hazeDensity + a.minHaze + a.lightIntensity + a.brightness +
                         a.speed + a.scale[0] + a.scale[1] + a.textureUV[0] + a.textureUV[1] + a.textureUV[2] + a.textureUV[3]);
}

/// The card between its day and its night half (0x140cb5af0); the textures and their UVs are not mixed here.
Attr mix(const Attr& d, const Attr& n, float t) {
    Attr a;
    a.azimuth = mix(d.azimuth, n.azimuth, t);
    a.latitude = mix(d.latitude, n.latitude, t);
    a.density = mix(d.density, n.density, t);
    a.hazeDensity = mix(d.hazeDensity, n.hazeDensity, t);
    a.minHaze = mix(d.minHaze, n.minHaze, t);
    a.lightIntensity = mix(d.lightIntensity, n.lightIntensity, t);
    a.brightness = mix(d.brightness, n.brightness, t);
    a.speed = mix(d.speed, n.speed, t);
    for (int k = 0; k < 2; ++k) a.scale[k] = mix(d.scale[k], n.scale[k], t);
    return a;
}

/// A card that aims at a place it does not have: older env chunks store no location, and their flags are not set
/// up (they hold leftovers), so nothing says where it belongs.
bool aims_nowhere(const Card& c) {
    return (c.flags & kFlagAim) && c.location[0] == 0 && c.location[1] == 0 && c.location[2] == 0;
}

/// Where a card stands and how large it is, as directions from the camera.
struct Place {
    float c[3], left[3], down[3];   ///< its middle, its left and its lower side
    float half[2];                  ///< half its size over its distance
};
Place place_of(const Card& card, const Attr& a, double clock, const float eye[3], float distance) {
    float az = a.azimuth, lat = a.latitude * kPi / 2;
    float scale[2] = {a.scale[0], a.scale[1]};
    if (card.flags & kFlagAim) {   // 0x140cb2a00
        const float d[3] = {card.location[0] - eye[0], card.location[1] - eye[1], card.location[2] - eye[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float flat = std::hypot(d[0], d[1]);
        lat = len > 1e-6f ? std::asin(std::clamp(-d[2] / len, -1.0f, 1.0f)) : 0.0f;
        az = flat > 1e-6f ? std::atan2(d[1], d[0]) : 0.0f;
        if (card.flags & kFlagAimSize)
            for (float& s : scale) s *= 25000.0f / std::max(len, 1e-6f);
    } else {
        az = static_cast<float>(std::remainder(az + static_cast<double>(a.speed) * clock, kTurn));
    }
    const float ca = std::cos(az), sa = std::sin(az), cl = std::cos(lat), sl = std::sin(lat);
    Place p{{cl * ca, cl * sa, -sl}, {-sa, ca, 0}, {sl * ca, sl * sa, cl}, {0, 0}};
    for (int k = 0; k < 2; ++k) p.half[k] = 1000 * std::max(scale[k], 1e-6f) / distance;
    return p;
}

void put_uv(SkyLayerValues& v, int set, const float uv[4]) {   // {left, right, 1 - top, 1 - bottom}
    const float u[4] = {uv[0], uv[0], uv[1], uv[1]}, w[4] = {1 - uv[2], 1 - uv[3], 1 - uv[2], 1 - uv[3]};
    for (int i = 0; i < 4; ++i) {
        float* at = set == 2 ? v.uv2[i] : v.uv01[i] + 2 * set;
        at[0] = u[i];
        at[1] = w[i];
    }
}

double wrap(double x) { return x - std::floor(x); }

/// A value that starts at 1, runs by @p speed and turns round at the ends of @p range.
float to_and_fro(const float range[2], float speed, double clock) {
    const double lo = range[0], hi = range[1];
    const double from = std::max(std::min(1.0, hi), lo);
    if (!(hi > lo) || speed == 0) return static_cast<float>(from);
    const double span = hi - lo, x = from - lo + speed * clock;
    const double at = x - 2 * span * std::floor(x / (2 * span));
    return static_cast<float>(lo + (at <= span ? at : 2 * span - at));
}

bool turns_round(const float range[2], float speed) { return speed != 0 && range[1] > range[0]; }

bool animated(const Card& c, uint32_t uvSets) {
    const auto& a = c.textureAnimation;
    return (c.flags & kFlagAnimated) && (a.texCoords & uvSets) &&
           (a.translation[0] != 0 || a.translation[1] != 0 || a.rotation != 0 || turns_round(a.scaleRangeX, a.scaleSpeed[0]) ||
            turns_round(a.scaleRangeY, a.scaleSpeed[1]));
}

const float* constant(const Card& c, uint32_t name) {
    static const float kNone[4] = {};
    for (const auto& k : c.materialConstants)
        if (k.token == name) return k.value;
    return kNone;
}

bool shader_runs(const Card& c, SkyLayerKind kind) {   // the parts that read the shaders' Time
    if (kind == SkyLayerKind::Flow || kind == SkyLayerKind::FlowCells) {
        for (int i : {2, 4, 5}) {   // fireduv, flowuv, flowbuv
            const float* v = constant(c, kFlowNames[i]);
            if (v[0] != 0 || (v[1] != 0 && v[2] != v[3])) return true;
        }
        return constant(c, kFlowNames[3])[0] != 0;
    }
    if (kind != SkyLayerKind::Ripple) return false;
    const float *pan = constant(c, kRippleNames[0]), *a = constant(c, kRippleNames[2]), *b = constant(c, kRippleNames[4]);
    return (a[0] != 0 && (pan[0] != 0 || pan[1] != 0)) || (b[0] != 0 && (pan[2] != 0 || pan[3] != 0));
}

bool flips(const Card& c, SkyLayerKind kind) {
    const auto& f = c.flipbook;
    return (kind == SkyLayerKind::Cells || kind == SkyLayerKind::FlowCells) && (c.flags & kFlagFlipbook) && f.fps != 0 &&
           f.count > 1 && std::max(f.rows, 1u) * std::max(f.columns, 1u) > 1;
}

/// The card lists of every block that can show; the map's own first.
std::vector<const std::vector<Card>*> card_lists(const Extractor::MapSky& s) {
    std::vector<const std::vector<Card>*> out{&s.cards};
    for (const auto* z : s.shownZones())
        if (!z->cards.empty()) out.push_back(&z->cards);
    return out;
}
using Textures = decltype(WorldSkyLive::textures);
/// Whether @p c shows in sky mode slot @p s.
bool shows(const Card& c, size_t s, const Textures& have) {
    if ((c.day.density == 0 && c.night.density == 0) || (c.flags & kFlagUnderWater) || aims_nowhere(c)) return false;
    const Material* m = c.materialFile ? material_of(c.materialFile) : nullptr;
    if (c.materialFile && !m) return false;
    const auto half = [&](const Attr& a) { return a.density != 0 && (m || (a.texture && have.count(a.texture))); };
    return s == 0 ? half(c.day) : s == 1 ? half(c.night) : half(c.day) || half(c.night);
}
/// Whether it changes with the clock there.
bool runs(const Card& c, size_t s, const Textures& have) {
    if (!shows(c, s, have)) return false;
    const Material* m = c.materialFile ? material_of(c.materialFile) : nullptr;
    return (m && (shader_runs(c, m->kind) || animated(c, m->uvSets) || flips(c, m->kind))) ||
           (!(c.flags & kFlagAim) && mix(c.day, c.night, kDayWeight[s]).speed != 0);
}
bool runs(const Extractor::MapSkyCloudLayer& l, size_t s, const Textures& have) {
    if (l.attributes.size() < 2 || !have.count(l.texture)) return false;
    const float t = kDayWeight[s];
    const auto &a = l.attributes[0], &b = l.attributes[1];
    return mix(a.density, b.density, t) != 0 &&
           (mix(a.velocity[0], b.velocity[0], t) != 0 || mix(a.velocity[1], b.velocity[1], t) != 0);
}
std::vector<const std::vector<Extractor::MapSkyCloudLayer>*> cloud_lists(const Extractor::MapSky& s) {
    std::vector<const std::vector<Extractor::MapSkyCloudLayer>*> out{&s.clouds};
    for (const auto* z : s.shownZones())
        if (!z->clouds.empty()) out.push_back(&z->clouds);
    return out;
}

} // namespace

void sky_card_transform(const Card::TextureAnimation& a, double clock, float rowA[4], float rowB[4]) {
    const float sx = to_and_fro(a.scaleRangeX, a.scaleSpeed[0], clock), sy = to_and_fro(a.scaleRangeY, a.scaleSpeed[1], clock);
    const double angle = std::remainder(a.rotation * clock, kTurn);
    const float c = static_cast<float>(std::cos(angle)), s = static_cast<float>(std::sin(angle));
    const float ox = static_cast<float>(std::fmod(a.translation[0] * clock, 1.0)),
                oy = static_cast<float>(std::fmod(a.translation[1] * clock, 1.0));
    const float A[4] = {sx * c, -sy * s, ox - 0.5f * (sx * c - sy * s), 0}, B[4] = {sx * s, sy * c, oy - 0.5f * (sy * c + sx * s), 0};
    std::copy_n(A, 4, rowA);
    std::copy_n(B, 4, rowB);
}

void sky_card_flipbook(const Card::Flipbook& f, double clock, float cell[4], float next[4], float& blend) {
    const int64_t rows = std::clamp(f.rows, 1u, 4096u), columns = std::clamp(f.columns, 1u, 4096u), count = std::max(f.count, 1u);
    const double at = clock * f.fps;
    const int64_t frame = static_cast<int64_t>(at);
    const auto put = [&](int64_t i, float out[4]) {
        const int64_t index = (f.start + std::abs(i) % count) % (rows * columns);
        const float w = 1.0f / static_cast<float>(columns), h = 1.0f / static_cast<float>(rows);
        out[0] = static_cast<float>(index % columns) * w;
        out[1] = out[0] + w;
        out[2] = static_cast<float>(index / columns) * h;
        out[3] = out[2] + h;
    };
    put(frame, cell);
    put(frame + 1, next);
    blend = static_cast<float>(at - static_cast<double>(frame));
}

std::vector<SkyLayer> WorldSkyLive::layers(int mode, double clock, const float eye[3], float ground,
                                           const SkyPlace* here) const {
    std::vector<SkyLayer> out;
    const int slot = slot_of(mode);
    if (slot < 0) return out;
    const float t = kDayWeight[slot];
    const sky::ApproxInputs& in = here ? here->in : inputs[static_cast<size_t>(slot)];
    const Extractor::MapSkyParams& p = here ? here->params : sky.params;
    const float distance = std::max(sky.skyDistance, 1.0f);
    const float light = mix(p.dayLightIntensity, p.nightLightIntensity, t);

    SkyLayerValues base;
    for (int k = 0; k < 3; ++k) {
        base.fog[k] = in.fogFar[k];
        base.sunDir[k] = in.sunDir[k];
        base.sunColor[k] = in.sunColor[k];
        std::copy_n(in.sh[k], 4, base.sh[k]);
        base.transform[2 * k][0] = base.transform[2 * k + 1][1] = 1;
    }
    base.time[0] = static_cast<float>(clock);
    base.time[1] = t;
    base.time[2] = base.time[3] = 1;

    const auto has = [&](uint32_t id) { return id && textures.count(id) > 0; };
    const std::vector<SkyPlace::Block> own{{nullptr, 1}};
    for (const SkyPlace::Block& b : here ? here->cards : own)
    for (const Card& card : b.zone ? b.zone->cards : sky.cards) {
        if (card.flags & kFlagUnderWater || aims_nowhere(card) || !finite(card.day) || !finite(card.night)) continue;
        const Attr a = mix(card.day, card.night, t);
        if (a.density == 0) continue;
        SkyLayer l;
        l.v = base;
        if (card.materialFile) {
            const Material* m = material_of(card.materialFile);
            if (!m || card.materialTextures.size() < m->textures) continue;
            l.kind = m->kind;
            bool all = true;
            for (size_t k = 0; k < m->textures; ++k) all = has(l.textures[k] = card.materialTextures[k].fileId) && all;
            if (!all) continue;
            const float unused[4] = {0, 1, 1, 0};
            for (size_t k = 0; k < 3; ++k)
                put_uv(l.v, static_cast<int>(k), k < card.materialTextures.size() ? card.materialTextures[k].textureUV : unused);
            for (size_t k = 0; k < m->count; ++k) std::copy_n(constant(card, m->names[k]), 4, l.v.material[k]);
            if ((card.flags & kFlagAnimated) && card.textureAnimation.texCoords)
                for (int k = 0; k < 3; ++k)
                    if (card.textureAnimation.texCoords >> k & 1u)
                        sky_card_transform(card.textureAnimation, clock, l.v.transform[2 * k], l.v.transform[2 * k + 1]);
            if (card.flags & kFlagFlipbook) sky_card_flipbook(card.flipbook, clock, l.v.cell, l.v.nextCell, l.v.flip[0]);
        } else {
            const bool night = has(card.night.texture), day = has(card.day.texture);
            if (!(night && t < 1) && !(day && t > 0)) continue;
            // A side without a texture is clear: the other's picture at that side's share.
            l.textures[0] = night ? card.night.texture : card.day.texture;
            l.textures[1] = day ? card.day.texture : card.night.texture;
            put_uv(l.v, 0, night ? card.night.textureUV : card.day.textureUV);
            put_uv(l.v, 1, day ? card.day.textureUV : card.night.textureUV);
            l.v.time[2] = night ? 1.0f : 0.0f;
            l.v.time[3] = day ? 1.0f : 0.0f;
        }
        const Place at = place_of(card, a, clock, eye, distance);
        for (int i = 0; i < 4; ++i) {
            const float x = i < 2 ? at.half[0] : -at.half[0], y = i % 2 ? at.half[1] : -at.half[1];
            for (int k = 0; k < 3; ++k) l.v.corner[i][k] = distance * (at.c[k] + x * at.left[k] + y * at.down[k]);
        }
        l.v.skypara[0] = mix(p.dayHazeBottom, p.nightHazeBottom, t);
        l.v.skypara[1] = p.nightHazeFalloff + (1 - std::sqrt(1 - t)) * (p.dayHazeFalloff - p.nightHazeFalloff);
        l.v.skypara[2] = in.haveFog ? a.hazeDensity * mix(p.dayHazeDensity, p.nightHazeDensity, t) : 0.0f;
        l.v.skypara[3] = in.haveFog ? a.minHaze : 0.0f;
        l.v.skyparb[0] = a.density * in.cardFade * b.w;
        l.v.skyparb[1] = a.brightness;
        l.v.sunColor[3] = in.haveSun ? a.lightIntensity * light : 0.0f;
        l.marked = (card.flags & kFlagRays) && card.flags <= 0xFF && l.v.skyparb[0] > 0;   // an old chunk's flags are leftovers
        out.push_back(l);
    }

    // The clouds (gw2-sky.md §10): a flat square over the camera, its texture held to the map.
    const size_t cards = out.size();
    std::vector<std::pair<float, SkyLayer>> clouds;
    for (const SkyPlace::Block& b : here ? here->clouds : own)
    for (const Extractor::MapSkyCloudLayer& L : b.zone ? b.zone->clouds : sky.clouds) {
        if (L.attributes.size() < 2 || !has(L.texture)) continue;
        const Extractor::MapSkyCloudAttr &d = L.attributes[0], &n = L.attributes[1];
        const float density = mix(d.density, n.density, t);
        const float m = 0.5925f + 0.4075f * L.extent, side = 2 * distance * m, tiles = m * L.scale;
        if (density == 0 || !(side > 0) || !std::isfinite(density + side + tiles + L.altitude)) continue;
        SkyLayer l;
        l.kind = SkyLayerKind::Cloud;
        l.textures[0] = L.texture;
        l.v = base;
        const float height = L.altitude > 0 && L.altitude > ground ? std::min(-eye[2], 0.75f * L.altitude) : -eye[2];
        const float down = height - L.altitude;
        for (int i = 0; i < 4; ++i) {
            const float x = i < 2 ? -0.5f : 0.5f, y = i % 2 ? 0.5f : -0.5f;
            l.v.corner[i][0] = x * side;
            l.v.corner[i][1] = y * side;
            l.v.corner[i][2] = down;
            l.v.uv01[i][0] = x;
            l.v.uv01[i][1] = y;
        }
        const Extractor::MapSkyCloudAttr& last = L.attributes.back();
        float drift[2];
        for (int k = 0; k < 2; ++k) {
            const double moved = (eye[k] + static_cast<double>(mix(d.velocity[k], n.velocity[k], t)) * clock) / side;
            drift[k] = static_cast<float>(wrap((moved + 0.5) * tiles));
        }
        const float fade = std::clamp((std::fabs(down) - last.fadeEnd) / (last.fadeEnd + last.fadeWidth), 0.0f, 1.0f);
        const float numbers[4][4] = {
            {tiles, drift[0], drift[1], L.depth},
            {density * in.cloudFade * b.w * (fade > 0 ? fade * fade : 0.0f), mix(d.brightness, n.brightness, t),
             in.haveFog ? mix(d.haze, n.haze, t) : 0.0f, in.haveFogDist && in.fogDist[1] > in.fogDist[0] ? 1.0f : 0.0f},
            {in.fogDist[0], in.fogDist[1], in.fogNearW, in.fogFar[3]}, {0, 0, 0, 0}};
        for (int k = 0; k < 4; ++k) std::copy_n(numbers[k], 4, l.v.material[k]);
        l.v.sunColor[3] = in.haveSun ? mix(d.lightIntensity, n.lightIntensity, t) * light : 0.0f;
        clouds.emplace_back(std::fabs(down), l);
    }
    std::stable_sort(clouds.begin(), clouds.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    out.reserve(cards + clouds.size());
    for (auto& c : clouds) out.push_back(std::move(c.second));
    return out;
}

bool WorldSkyLive::has_flares(int mode) const {
    if (mode != 0 && mode != 1) return false;
    for (const auto* cards : card_lists(sky))
        for (const Card& c : *cards) {
            const auto& f = (mode ? c.night : c.day).flare;
            if (f.present && !f.atoms.empty() && !f.textures.empty() && textures.count(f.textures[0]) && !aims_nowhere(c)) return true;
        }
    return false;
}

bool WorldSkyLive::has_rays(int mode) const {
    const int slot = slot_of(mode);
    if (slot < 0) return false;
    for (const auto* cards : card_lists(sky))
        for (const Card& c : *cards)
            if ((c.flags & kFlagRays) && c.flags <= 0xFF && shows(c, static_cast<size_t>(slot), textures)) return true;
    return false;
}

bool WorldSkyLive::flares_run(int mode, const SkyPlace* here) const {
    if (!has_flares(mode)) return false;
    const std::vector<SkyPlace::Block> own{{nullptr, 1}};
    for (const SkyPlace::Block& block : here ? here->cards : own)
        for (const Card& c : block.zone ? block.zone->cards : sky.cards) {
            const auto& f = (mode ? c.night : c.day).flare;
            if (!f.present || f.atoms.empty()) continue;
            if (!(c.flags & kFlagAim) && (mode ? c.night : c.day).speed != 0) return true;
            for (const auto& a : f.atoms)
                if (a.fps != 0 && std::max(a.rows, 1u) * std::max(a.columns, 1u) > 1) return true;
        }
    return false;
}

bool WorldSkyLive::runs_at(int mode, const SkyPlace& here) const {
    const int slot = slot_of(mode);
    if (slot < 0) return false;
    const auto any = [&](const auto& list) {
        return std::any_of(list.begin(), list.end(), [&](const auto& l) { return castlemist::render::runs(l, static_cast<size_t>(slot), textures); });
    };
    return std::any_of(here.cards.begin(), here.cards.end(), [&](const auto& b) { return any(b.zone ? b.zone->cards : sky.cards); }) ||
           std::any_of(here.clouds.begin(), here.clouds.end(), [&](const auto& b) { return any(b.zone ? b.zone->clouds : sky.clouds); });
}

std::vector<SkyFlareDraw> WorldSkyLive::flares(int mode, double clock, const float eye[3], const float fwd[3],
                                               const float right[3], const float up[3], const SkyPlace* here) const {
    std::vector<SkyFlareDraw> out;
    if (!has_flares(mode)) return out;
    constexpr float kAhead = 40, kFar = 25000;   // the flare lies on a plane this far ahead; its light this far away
    const Vec3 F{fwd[0], fwd[1], fwd[2]};
    const Vec3 A = norm(cross(F, std::fabs(F.z) < 0.99f ? Vec3{0, 0, -1} : Vec3{0, 1, 0})), B = cross(F, A);
    const std::vector<SkyPlace::Block> own{{nullptr, 1}};
    for (const SkyPlace::Block& block : here ? here->cards : own)
    for (const Card& card : block.zone ? block.zone->cards : sky.cards) {
        const Attr& half = mode ? card.night : card.day;
        const Extractor::MapLensFlare& f = half.flare;
        if (!f.present || f.atoms.empty() || f.textures.empty() || !textures.count(f.textures[0]) || aims_nowhere(card) || !finite(half))
            continue;
        const Place at = place_of(card, half, clock, eye, std::max(sky.skyDistance, 1.0f));
        const Vec3 D{at.c[0], at.c[1], at.c[2]};
        const float d = dot(F, D);
        if (d < 1e-6f) continue;
        SkyFlareDraw o;
        o.texture = f.textures[0];
        for (int k = 0; k < 3; ++k) {
            o.at[k] = kFar * at.c[k];
            o.disc[0][k] = kFar * 0.5f * at.half[0] * at.left[k];   // half the card's own size (0x140cb4790)
            o.disc[1][k] = kFar * 0.5f * at.half[1] * at.down[k];
        }
        std::copy_n(f.fadeBand, 2, o.fadeBand);
        const Vec3 light{D.x * kAhead / d, D.y * kAhead / d, D.z * kAhead / d}, middle{F.x * kAhead, F.y * kAhead, F.z * kAhead};
        const Vec3 along = norm(sub(middle, light)), aside = cross(along, F);
        const float size = f.flags & 1 ? (1 - d * d) * 3 + d * d : 1.0f;
        for (const auto& a : f.atoms) {
            const float hx = size * (a.scale[0] != 0 ? a.scale[0] : 1), hy = size * (a.scale[1] != 0 ? a.scale[1] : 1);
            const float angle = a.baseRotation * 2 * kPi + a.cameraRotation * right[0] * up[0];
            if (!std::isfinite(hx + hy + angle + a.offset[0] + a.offset[1] + a.fps)) continue;
            const float c = std::cos(angle), s = std::sin(angle);
            // About F, which A and B are square to: v cos + (F x v) sin.
            const Vec3 a1{A.x * c + B.x * s, A.y * c + B.y * s, A.z * c + B.z * s}, b1{B.x * c - A.x * s, B.y * c - A.y * s, B.z * c - A.z * s};
            const float x = a.offset[0], y = a.offset[1];
            const Vec3 at0{middle.x * x + light.x * (1 - x) + aside.x * y, middle.y * x + light.y * (1 - x) + aside.y * y,
                           middle.z * x + light.z * (1 - x) + aside.z * y};
            SkyFlareQuad q;
            for (int i = 0; i < 4; ++i) {
                const float u = i < 2 ? -hx : hx, w = i % 2 ? hy : -hy;
                q.corner[i][0] = at0.x + a1.x * u + b1.x * w;
                q.corner[i][1] = at0.y + a1.y * u + b1.y * w;
                q.corner[i][2] = at0.z + a1.z * u + b1.z * w;
            }
            const uint64_t rows = std::clamp(a.rows, 1u, 4096u), columns = std::clamp(a.columns, 1u, 4096u);
            const double frame = std::floor(std::max(clock * a.fps, 0.0));
            const uint64_t index = (static_cast<uint64_t>(frame) + a.start) % (rows * columns), after = (index + 1) % (rows * columns);
            const float w = 1.0f / static_cast<float>(columns), h = 1.0f / static_cast<float>(rows);
            const float cell[4] = {static_cast<float>(index % columns) * w, static_cast<float>(index / rows) * h,
                                   static_cast<float>(after % columns) * w, static_cast<float>(after / rows) * h};
            for (int i = 0; i < 4; ++i) {
                const float du = i < 2 ? 0 : w, dv = i % 2 ? h : 0;
                const float uv[4] = {cell[0] + du, cell[1] + dv, cell[2] + du, cell[3] + dv};
                std::copy_n(uv, 4, q.uv[i]);
            }
            q.blend = f.materialFile == kFlareStillMaterial ? 0.0f : static_cast<float>(std::max(clock * a.fps, 0.0) - frame);
            q.color[0] = static_cast<float>(a.color[2]) / 255;
            q.color[1] = static_cast<float>(a.color[1]) / 255;
            q.color[2] = static_cast<float>(a.color[0]) / 255;
            q.color[3] = static_cast<float>(a.color[3]) / 255 * f.opacityCoeff * block.w;
            o.quads.push_back(q);
        }
        out.push_back(std::move(o));
    }
    return out;
}

std::shared_ptr<const WorldSkyLive> make_world_sky_live(const sky::SkyInputs& in, std::vector<std::string>& warnings) {
    if (!in.sky.present) return nullptr;
    auto out = std::make_shared<WorldSkyLive>();
    out->sky = in.sky;
    for (size_t m = 0; m < 2; ++m) out->inputs[m] = sky::approx_inputs(in, m);

    // Dusk: the inputs half-way, the sun where the client turns it to (mix_env_light).
    const sky::ApproxInputs &d = out->inputs[0], &n = out->inputs[1];
    sky::ApproxInputs& k = out->inputs[2] = d;
    k.haveFog = d.haveFog && n.haveFog;
    k.haveFogDist = d.haveFogDist && n.haveFogDist;
    k.haveSun = d.haveSun && n.haveSun;
    for (int i = 0; i < 4; ++i) k.fogFar[i] = mix(d.fogFar[i], n.fogFar[i], 0.5f);
    for (int i = 0; i < 2; ++i) k.fogDist[i] = mix(d.fogDist[i], n.fogDist[i], 0.5f);
    k.fogNearW = mix(d.fogNearW, n.fogNearW, 0.5f);
    for (int i = 0; i < 3; ++i) {
        k.sunColor[i] = mix(d.sunColor[i], n.sunColor[i], 0.5f);
        for (int j = 0; j < 4; ++j) k.sh[i][j] = mix(d.sh[i][j], n.sh[i][j], 0.5f);
    }
    if (k.haveSun) {
        const auto light = mix_env_light(in.sky.lighting[0], in.sky.lighting[1], 0.5f);
        const float len = std::hypot(light.sunDir[0], light.sunDir[1], light.sunDir[2]);
        if (len > 1e-6f)
            for (int i = 0; i < 3; ++i) k.sunDir[i] = light.sunDir[i] / len;
    }

    const auto take = [&](uint32_t id) {
        const auto it = id ? in.textures.find(id) : in.textures.end();
        if (it == in.textures.end() || out->textures.count(id)) return;
        const sky::Image& img = it->second;
        if (img.width > 0 && img.height > 0 && img.rgba.size() >= static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4)
            out->textures.emplace(id, std::make_shared<const sky::Image>(img));
    };
    const auto cardLists = card_lists(in.sky);
    const auto cloudLists = cloud_lists(in.sky);
    for (const auto* list : cloudLists)
        for (const auto& c : *list) take(c.texture);
    for (const auto* list : cardLists)
        for (const Card& c : *list) {
            for (const Attr* a : {&c.day, &c.night}) {
                if (!c.materialFile) take(a->texture);
                if (!a->flare.textures.empty()) take(a->flare.textures[0]);
            }
            for (const auto& t : c.materialTextures) take(t.fileId);
        }

    int cards = 0, clouds = 0, aimed = 0, unknown = 0;
    for (const auto* list : cardLists)
    for (const Card& c : *list) {
        if ((c.day.density == 0 && c.night.density == 0) || (c.flags & kFlagUnderWater) || aims_nowhere(c)) continue;
        if (c.materialFile && !material_of(c.materialFile)) {
            ++unknown;
            continue;
        }
        bool any = false;
        for (size_t s = 0; s < 3; ++s) {
            if (!shows(c, s, out->textures)) continue;
            const bool moves = runs(c, s, out->textures);
            if (list == &in.sky.cards) out->runs[s] = out->runs[s] || moves;
            out->live[s] = out->live[s] || moves || (c.flags & kFlagAim);
            any = any || moves;
        }
        cards += any;
        aimed += (c.flags & kFlagAim) != 0;
    }
    for (const auto* list : cloudLists)
    for (const auto& l : *list) {
        bool any = false;
        for (size_t s = 0; s < 3; ++s) {
            if (!runs(l, s, out->textures)) continue;
            if (list == &in.sky.clouds) out->runs[s] = true;
            out->live[s] = any = true;
        }
        clouds += any;
    }
    out->live[2] = out->live[2] || out->live[0] || out->live[1];   // dusk's picture is made of both halves
    if (in.sky.hasPlaces()) {
        out->live = {true, true, true};
        warnings.push_back("approximate sky: its picture, haze, light, cards and clouds are those of the zones at the camera "
                           "(docs/research/gw2-sky.md)");
    }
    if (cards || clouds || aimed)
        warnings.push_back("moving sky: " + std::to_string(cards) + " sky card(s) and " + std::to_string(clouds) +
                           " cloud layer(s) move while Motion is on; " + std::to_string(aimed) +
                           " card(s) stand over a place on the map (docs/research/gw2-sky-motion.md). The clouds are drawn "
                           "behind the land, without the game's soft edge against it");
    if (unknown)
        warnings.push_back("moving sky: " + std::to_string(unknown) + " card(s) have a material this version has no shader for; left out");
    return out;
}

namespace {

/// The map's pictures a place can show, each once, and its stars: the texture's colour alone (sky_bake.cpp's base layer
/// at brightness 1, without glow, haze, cards and clouds) and the stars, stored as the root of half their light so that
/// faint ones keep their steps at a high density. The view does the rest.
std::vector<WorldSkyImage> bake_sky_pictures(const sky::SkyInputs& in, int width, std::vector<std::string>& warnings) {
    bool second = in.sky.params.flags & 1, stars = in.sky.params.dayStarDensity != 0 || in.sky.params.nightStarDensity != 0;
    for (const auto* z : in.sky.shownZones()) {
        if (!z->hasSky) continue;
        second = second || (z->params.flags & 1);
        stars = stars || z->params.dayStarDensity != 0 || z->params.nightStarDensity != 0;
    }
    Extractor::MapSky plain = in.sky;
    plain.zones.clear();
    plain.cards.clear();
    plain.clouds.clear();
    plain.params = {};
    plain.params.dayBrightness = plain.params.nightBrightness = 1;
    plain.starFile = 0;
    width = std::max(16, width & ~1);
    std::vector<WorldSkyImage> out;
    const auto bake = [&](size_t set, uint8_t sets) {
        const sky::BakeResult b = sky::make_sky_sampler(plain, set, in.textures, in.stars.present ? &in.stars : nullptr);
        const std::string tag = "sky " + (sets & kWorldSkyStars ? std::string("stars") : sky::mode_name(in.sky, set)) + " (approx): ";
        for (const std::string& w : b.warnings) warnings.push_back(tag + w);
        if (!b.ok) return false;
        const auto root = [&](const float d[3]) {
            const sky::Rgb c = b.radiance(d);
            return sky::Rgb{std::sqrt(c.r), std::sqrt(c.g), std::sqrt(c.b)};
        };
        sky::Image img = sky::render_equirect(sets & kWorldSkyStars ? sky::Radiance(root) : b.radiance, width, width / 2);
        WorldSkyImage w;
        w.mode = static_cast<int>(set);
        w.sets = sets;
        w.bare = true;
        w.width = img.width;
        w.height = img.height;
        w.rgba = std::move(img.rgba);
        out.push_back(std::move(w));
        return true;
    };
    std::vector<std::pair<size_t, size_t>> made;   // a set and its place in `out`
    for (size_t set = 0; set < (second ? 4u : 2u); ++set) {
        if (set >= in.sky.modes.size() || (set > 1 && !in.sky.modes[set].hasPanorama() && !in.sky.modes[set].hasCube())) continue;
        const auto same = std::find_if(made.begin(), made.end(), [&](const auto& m) {
            const auto &a = in.sky.modes[m.first], &b = in.sky.modes[set];
            return a.ne == b.ne && a.sw == b.sw && a.top == b.top && std::equal(a.cube, a.cube + 6, b.cube);
        });
        if (same != made.end()) out[same->second].sets |= static_cast<uint8_t>(1u << set);
        else if (bake(set, static_cast<uint8_t>(1u << set))) made.emplace_back(set, out.size() - 1);
    }
    if (stars && in.sky.starFile && !made.empty()) {
        plain.starFile = in.sky.starFile;
        plain.params.dayBrightness = plain.params.nightBrightness = 0;
        plain.params.dayStarDensity = plain.params.nightStarDensity = 0.5f;
        if (in.stars.present && in.textures.count(in.stars.atlas)) bake(made.front().first, kWorldSkyStars);
    }
    return out;
}

} // namespace

std::vector<WorldSkyImage> bake_world_sky_live(const sky::SkyInputs& in, int width, std::vector<std::string>& warnings,
                                               const WorldSkyLive* live) {
    if (live && in.sky.hasPlaces()) return bake_sky_pictures(in, width, warnings);
    const std::array<bool, 3> on = live ? live->live : std::array<bool, 3>{};
    std::vector<WorldSkyImage> out = bake_world_sky(in, width, warnings, true, {on[0], on[1]});
    if (!on[2]) {   // nothing of dusk moves, so neither do its halves
        add_dusk_sky(out);
        return out;
    }
    std::vector<WorldSkyImage> halves;
    if (on[0] && on[1]) {
        halves = out;
    } else {
        std::vector<std::string> again;
        halves = bake_world_sky(in, width, again, true, {true, true});
    }
    if (halves.size() != 2 || halves[0].rgba.size() != halves[1].rgba.size()) return out;
    // Unlike add_dusk_sky also when both halves are alike: the cards over them are not.
    WorldSkyImage& a = halves[0];
    const WorldSkyImage& b = halves[1];
    a.mode = kWorldSkyDusk;
    for (size_t i = 0; i < a.rgba.size(); ++i) a.rgba[i] = static_cast<uint8_t>((a.rgba[i] + b.rgba[i] + 1) / 2);
    a.hasHorizon = a.hasHorizon && b.hasHorizon;
    for (int k = 0; k < 3; ++k) a.horizon[k] = a.hasHorizon ? 0.5f * (a.horizon[k] + b.horizon[k]) : 0.0f;
    out.push_back(std::move(a));
    return out;
}

} // namespace castlemist::render
