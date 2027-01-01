/// @file
/// @brief The map's lights in WorldView (world_lights.h).

#include "world_lights.h"

#include "castlemist/render/cine_view.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/clip_visibility.h"
#include "world_camera.h"
#include "world_lights_hlsl.h"
#include "world_materials.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;
using world::light_curve;
using world::light_curve_index;

namespace {

constexpr float kPi = 3.14159265f;
// Limits against damaged files. Real maps: at most 2,409 placed lights, reach 10,000.
constexpr size_t kMaxPlaced = 20000, kMaxCarried = 20000;
constexpr float kMaxReach = 50000, kMaxPlace = 1e7f;
constexpr float kFadeScore = 0.4f;   ///< pick_lights: how far above the first light left out one shines in full

bool finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
bool at_a_place(const float v[3]) {
    return finite3(v) && std::fabs(v[0]) < kMaxPlace && std::fabs(v[1]) < kMaxPlace && std::fabs(v[2]) < kMaxPlace;
}

/// The two distances made safe: the end within reach and at least a little past the start. False: it reaches nothing.
bool safe_reach(float& from, float& to) {
    if (!std::isfinite(from) || !std::isfinite(to) || !(to > 0)) return false;
    to = std::min(to, kMaxReach);
    from = std::clamp(from, 0.0f, to);
    return true;
}
float per_reach(const ShownLight& l) {
    const float over = l.farDistance - l.nearDistance;
    return l.spot ? 1.0f / std::max(over, 1e-3f) : over > 0 ? 1.0f / over : 1.0f;
}
/// The shader's uLightCone: the edge of the cone (x, y), 1 / tan of its half angle, 1 for a spot. One with a shadow gets 2
/// and its place in shades() instead of the 1.
void cone_of(const ShownLight& l, float out[4]) {
    out[0] = out[2] = out[3] = 0;
    out[1] = 1;
    if (!l.spot) return;
    const float edge = std::cos(l.outer);
    out[0] = 1.0f / std::max(std::cos(l.inner) - edge, 1e-3f);
    out[1] = -edge * out[0];
    out[2] = 1.0f / light_picture_half(l);
    out[3] = 1;
}
float sat(float x) { return std::clamp(x, 0.0f, 1.0f); }
float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
/// The way from @p p to the light, unit. @return how far it is.
float way_to(const ShownLight& l, const float p[3], float out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = l.pos[k] - p[k];
    const float d = std::max(std::sqrt(dot3(out, out)), 1e-3f);
    for (int k = 0; k < 3; ++k) out[k] /= d;
    return d;
}
/// How much of the light a surface gets: the falloff, the angle and the cone.
float share_at(const ShownLight& l, const float p[3], const float n[3], float way[3]) {
    const float d = way_to(l, p, way);
    float cone[4];
    cone_of(l, cone);
    const float ahead = l.spot ? sat(-dot3(way, l.dir)) : 0.0f;
    return sat((l.farDistance - d) * per_reach(l)) * sat(dot3(way, n)) * sat(ahead * cone[0] + cone[1]);
}
bool make_unit(float v[3]) {
    const float len = std::sqrt(dot3(v, v));
    if (!std::isfinite(len) || !(len > 1e-3f)) return false;
    for (int k = 0; k < 3; ++k) v[k] /= len;
    return true;
}
bool in_view(const ShownLight& l, const float planes[6][4]) {
    for (int k = 0; k < 6; ++k)
        if (planes[k][0] * l.pos[0] + planes[k][1] * l.pos[1] + planes[k][2] * l.pos[2] + planes[k][3] < -l.farDistance) return false;
    return true;
}
/// The game takes a light with this strength or less for off.
bool is_off(const LightState& s) { return std::fabs(s.intensity + 1) < 1e-4f || !(s.farDistance > 0); }

float smooth(float t) { return (3 - 2 * t) * t * t; }
/// The wandering flicker's wave: up and down once per unit, eased.
float wander_wave(float x) {
    x = std::fabs(x);
    return smooth(std::fabs(2 * (x - std::floor(x)) - 1));
}

float wander(const LightCurve& c, float dt, LightFlicker& f) {
    const float spread = std::clamp(c.phase, 1e-4f, 1.0f);
    float step = dt * c.gust;
    if (!(step >= 1e-6f)) return f.value;
    const float low = std::fabs(f.value) + 0.01f;
    step *= (1 - low) * spread + low;
    f.walked += step;
    f.since += step;
    if (f.rate < f.since) {
        f.lastRate = f.rate;
        f.seed = static_cast<uint32_t>(static_cast<uint64_t>(f.seed) * 48271u % 2147483647u);
        if (f.seed == 0) f.seed = 123459876u;
        f.rate = static_cast<float>(static_cast<double>(f.seed) / 2147483647.0) + 0.2f;
        f.since = 0;
    }
    const float t = f.rate > 0 ? smooth(std::clamp(f.since / f.rate, 0.0f, 1.0f)) : 1.0f;
    const float a = wander_wave(f.walked * f.lastRate), b = wander_wave(f.walked * f.rate);
    f.value = a + (b - a) * t;
    return f.value;
}

/// The curve's value now: its shape over the period, small noise, and gusts.
float curve_now(const LightCurve& c, double time, float dt, LightFlicker& f) {
    const float x = c.phase > 0 ? static_cast<float>(std::fmod(time + c.offset, static_cast<double>(c.phase)) / c.phase) : 0.0f;
    const float base = light_curve(light_curve_index(c.curveType), x < 0 ? x + 1 : x);
    const float a = x * kPi;
    const float noise = std::sin(2 * a) * std::cos(a + 0.7f) * c.noise * 0.5f;
    float gust = 0;
    if (c.gust != 0) {
        const float g = f.gust, q = g * 1.357f + 1.8f;
        float r = -((std::sin(q) * std::cos(g) + std::cos(g - 1) * 0.73692f) * 1.357f + std::cos(q) * std::sin(g)) / 6;
        if (r < 0) r *= -0.5f;
        r = std::min(r, 0.01f);
        f.gust = std::fmod(g + dt * c.gustFreq * r, 2000 * kPi);   // 1.357 x 2000 pi is a whole number of turns too
        const float h = f.gust;
        gust = (std::cos(h * 1.357f + 1.8f) * std::cos(h) + std::sin(1 - h) + 3) / 6 * c.gust;
    }
    return base + noise + gust;
}

struct LightsCB {
    LightRays rays;   // eye.w: how many
    float pos[kMaxWorldLights][4], col[kMaxWorldLights][4], dir[kMaxWorldLights][4], cone[kMaxWorldLights][4];
    float shade[4];
};
static_assert(kMaxWorldLights == 90, "the arrays in world_lights_hlsl.h");
static_assert(sizeof(LightsCB) == 64 + 90 * 64 + 16);

/// Adds the lights to the game's light buffer (kLightAccum fills it with the sky and the sun first). The game draws a
/// ball or a cone for each light with the same sum per pixel. Only the spots shine (alpha), as in the game.
constexpr const char* kLightPass = CM_WORLD_LIGHTS_HLSL R"(
cbuffer LightPass : register(b0) { float uNear; float uFar; float uEncode; float uGloss; };
Texture2D tNormal : register(t0);
Texture2D<float> tDepth : register(t1);
float4 VSMain(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 PSMain(float4 sv : SV_Position) : SV_Target {
    int3 at = int3(sv.xy, 0);
    float4 g = tNormal.Load(at);
    float3 n = g.rgb * 2.0 - 1.0;
    if (dot(n, n) < 0.01) discard;   // the sky
    float depth = uNear * uFar / (uFar - tDepth.Load(at) * (uFar - uNear));
    float shine;
    float3 light = lampsAt(lightPlace(float4(sv.xy, 0, depth)), normalize(n), uGloss > 0 ? g.a : -1, shine);
    return float4(light, shine) * uEncode;
}
float4 PSZero(float4 sv : SV_Position) : SV_Target { return 0; }
float4 PSCopy(float4 sv : SV_Position) : SV_Target { return tNormal.Sample(sLightPicture, sv.xy / 256.0); }
)";
static_assert(kLightPictureSide == 256, "PSCopy");

} // namespace

// ---- the maths ---------------------------------------------------------------

LightState mix_light(const LightState& byDay, const LightState& night, float day) {
    const float t = 1 - sat(day);
    if (t <= 0) return byDay;
    if (t >= 1) return night;
    const auto mix = [t](float a, float b) { return a + (b - a) * t; };
    LightState o = byDay;
    for (int k = 0; k < 3; ++k) {
        o.pos[k] = mix(byDay.pos[k], night.pos[k]);
        o.color[k] = mix(byDay.color[k], night.color[k]);
        o.dir[k] = mix(byDay.dir[k], night.dir[k]);
    }
    if (!make_unit(o.dir)) std::copy_n(byDay.dir, 3, o.dir);
    o.intensity = mix(byDay.intensity, night.intensity);
    o.nearDistance = mix(byDay.nearDistance, night.nearDistance);
    o.farDistance = mix(byDay.farDistance, night.farDistance);
    o.inner = mix(byDay.inner, night.inner);
    o.outer = mix(byDay.outer, night.outer);
    o.picture = day >= 0.5f ? byDay.picture : night.picture;
    return o;
}

float light_strength(const LightState& s, const LightCurve* c, double time, float dt, LightFlicker& f) {
    float v = s.intensity + 1;
    if (c && !s.steady)
        v = (c->curveType & 0x40000u) ? wander(*c, dt, f) * c->amplitude + s.intensity
                                      : (curve_now(*c, time, dt, f) + s.intensity) * c->amplitude;
    return std::isfinite(v) ? std::clamp(v, -world::kMaxLightStrength, world::kMaxLightStrength) : 0.0f;
}

void light_at(const ShownLight& l, const float p[3], const float n[3], float rgb[3]) {
    float way[3];
    const float s = share_at(l, p, n, way);
    for (int k = 0; k < 3; ++k) rgb[k] = l.color[k] * s;
}

void light_picture_axes(const ShownLight& l, Vec3& right, Vec3& up) {
    const Vec3 way{l.dir[0], l.dir[1], l.dir[2]};
    right = norm(cross(std::fabs(way.y) < 0.95f ? Vec3{0, 1, 0} : Vec3{0, 0, -1}, way));
    up = cross(way, right);
}

float light_picture_half(const ShownLight& l) { return std::tan(std::min(l.outer, 1.55f)); }

void light_picture_at(const ShownLight& l, const float p[3], float uv[2]) {
    Vec3 right, up;
    float way[3];
    light_picture_axes(l, right, up);
    way_to(l, p, way);
    const Vec3 to{way[0], way[1], way[2]};
    const float k = 1.0f / (light_picture_half(l) * std::max(-dot3(way, l.dir), 1e-4f));
    uv[0] = 0.5f - 0.5f * dot(to, right) * k;
    uv[1] = 0.5f + 0.5f * dot(to, up) * k;
}

bool spot_in_view(const ShownLight& l, const float planes[6][4]) {
    Vec3 right, up;
    light_picture_axes(l, right, up);
    const float wide = light_picture_half(l) * l.farDistance;
    Vec3 at[5] = {{l.pos[0], l.pos[1], l.pos[2]}};
    for (int i = 0; i < 4; ++i) {   // the corners of its picture, where the light ends
        const float r = i & 1 ? wide : -wide, u = i & 2 ? wide : -wide;
        at[i + 1] = {at[0].x + l.dir[0] * l.farDistance + right.x * r + up.x * u, at[0].y + l.dir[1] * l.farDistance + right.y * r + up.y * u,
                     at[0].z + l.dir[2] * l.farDistance + right.z * r + up.z * u};
    }
    for (int k = 0; k < 6; ++k)
        if (std::all_of(std::begin(at), std::end(at), [&](const Vec3& p) { return planes[k][0] * p.x + planes[k][1] * p.y + planes[k][2] * p.z + planes[k][3] < 0; }))
            return false;
    return true;
}

float light_shine_at(const ShownLight& l, const float p[3], const float n[3], const float eye[3], float gloss) {
    if (!l.spot) return 0;
    float way[3], half[3] = {eye[0] - p[0], eye[1] - p[1], eye[2] - p[2]};
    const float s = share_at(l, p, n, way);
    make_unit(half);
    for (int k = 0; k < 3; ++k) half[k] += way[k];
    if (!make_unit(half)) return 0;
    return s * 0.5f * std::pow(std::max(dot3(n, half), 1e-4f), gloss * 128);
}

float light_score(const ShownLight& l, const float eye[3]) {
    const float half = 0.5f * (l.farDistance - l.nearDistance);
    const float d = std::hypot(l.pos[0] - eye[0], l.pos[1] - eye[1], l.pos[2] - eye[2]);
    return 3 * (std::min(1.0f, (l.color[0] + l.color[1] + l.color[2]) / 3) + std::min(1.0f, half * 0.000125f)) +
           8 * (1 - std::clamp((d - half) / 12000, 0.0f, 1.0f));
}

std::vector<LightPick> pick_lights(const std::vector<ShownLight>& lights, const float eye[3], const float planes[6][4], size_t most) {
    std::vector<LightPick> out;
    for (size_t i = 0; i < lights.size(); ++i) {
        const ShownLight& l = lights[i];
        if (!(l.color[0] + l.color[1] + l.color[2] > 0.002f)) continue;
        if (in_view(l, planes)) out.push_back({static_cast<uint32_t>(i), light_score(l, eye), 1});
    }
    const auto better = [](const LightPick& a, const LightPick& b) { return a.score != b.score ? a.score > b.score : a.light < b.light; };
    if (out.size() > most) {
        std::partial_sort(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(most) + 1, out.end(), better);
        const float cut = out[most].score;
        out.resize(most);
        for (LightPick& p : out) p.fade = std::clamp((p.score - cut) / kFadeScore, 0.0f, 1.0f);
    } else {
        std::sort(out.begin(), out.end(), better);
    }
    return out;
}

float light_rank(const ShownLight& l, const float eye[3]) {
    const float half = l.spot ? 0.5f * l.farDistance : 0.0f, reach = std::max(l.spot ? half : l.farDistance, 1e-3f);
    float d2 = 0;
    for (int k = 0; k < 3; ++k) {
        const float v = l.pos[k] + l.dir[k] * half - eye[k];
        d2 += v * v;
    }
    return d2 / (reach * reach);
}

void LightList::clear() {
    on_.clear();
    wanted_.clear();
    known_.clear();
    moving_ = false;
}

void LightList::step(std::vector<LightWish> in, float dt, bool fresh) {
    std::sort(in.begin(), in.end(), [](const LightWish& a, const LightWish& b) { return a.rank != b.rank ? a.rank < b.rank : a.light < b.light; });
    uint32_t most = 0;
    for (const LightWish& w : in) most = std::max(most, w.light);
    std::vector<int> place(in.empty() ? 0 : most + 1u, -1);   // by light: its place in the ranking
    for (size_t i = 0; i < in.size(); ++i) place[in[i].light] = static_cast<int>(i);
    const auto gone = [&](uint32_t light) { return light >= place.size() || place[light] < 0; };
    if (fresh) {
        on_.clear();
        wanted_.clear();
        known_.clear();
    }
    std::erase_if(wanted_, gone);
    std::erase_if(on_, [&](const LightPick& p) { return gone(p.light); });

    std::vector<uint8_t> is(in.size(), 0);   // by place: it is wanted
    for (const uint32_t light : wanted_) is[static_cast<size_t>(place[light])] = 1;
    size_t next = 0;
    const auto best_outside = [&] {
        while (next < in.size() && is[next]) ++next;
        return next < in.size();
    };
    while (wanted_.size() < places_ && best_outside()) {
        is[next] = 1;
        wanted_.push_back(in[next].light);
    }
    std::sort(wanted_.begin(), wanted_.end(), [&](uint32_t a, uint32_t b) { return place[a] < place[b]; });
    for (size_t worst = wanted_.size(); worst-- > 0 && best_outside();) {
        const size_t at = static_cast<size_t>(place[wanted_[worst]]);
        if (!(in[at].rank > in[next].rank * 1.1f)) break;
        is[at] = 0;
        is[next] = 1;
        wanted_[worst] = in[next].light;
    }

    moving_ = false;
    const float step = dt / seconds_;
    std::vector<uint8_t> here(in.size(), 0);
    for (LightPick& p : on_) {
        const size_t at = static_cast<size_t>(place[p.light]);
        here[at] = 1;
        p.score = in[at].rank;
        p.fade = sat(p.fade + (is[at] ? step : -step));
        moving_ |= p.fade != (is[at] ? 1.0f : 0.0f);
    }
    std::erase_if(on_, [&](const LightPick& p) { return p.fade <= 0 && !is[static_cast<size_t>(place[p.light])]; });
    for (size_t i = 0; i < in.size(); ++i) {
        if (!is[i] || here[i]) continue;
        if (on_.size() >= places_) { moving_ = true; break; }   // its place is not free yet
        const uint32_t light = in[i].light;
        const bool new_here = light >= known_.size() || !known_[light];
        on_.push_back({light, in[i].rank, new_here ? 1.0f : 0.0f});
        moving_ |= !new_here;
    }
    known_.assign(place.size(), 0);
    for (const LightWish& w : in) known_[w.light] = 1;
}

// ---- the lights --------------------------------------------------------------

void WorldLights::reset() {
    placed_.clear();
    curves_.clear();
    carried_.clear();
    carriedBy_.clear();
    passing_.clear();
    pictures_.clear();
    drawn_.clear();
    list_.clear();
    shadowed_.clear();
    for (LampShade& s : shades_) s = {};
    shown_ = 0;
    flickers_ = fading_ = negative_ = started_ = false;
    clock_ = -1;
    hour_ = -1;
    made_ = nullptr;   // the next device may have the same address
    array_.Reset();
    arraySrv_.Reset();
}

void WorldLights::set_placed(const castlemist::model::Extractor::MapLights& in) {
    placed_.clear();
    pictures_.clear();
    drawn_.clear();
    array_.Reset();
    arraySrv_.Reset();
    started_ = false;
    hour_ = -1;
    curves_ = in.curves;
    for (size_t i = 0; i < in.lights.size() && placed_.size() < kMaxPlaced;) {
        const auto& first = in.lights[i];
        size_t n = 1;   // a group's records: one light's two states
        while (i + n < in.lights.size() && first.groupIndex >= 0 && in.lights[i + n].groupIndex == first.groupIndex) ++n;
        const auto* const recs = &in.lights[i];
        i += n;
        Placed p;
        p.spot = first.spot;
        p.baked = (first.flags & 2) != 0;
        p.casts = first.spot && (first.flags & 0x60) != 0;
        // The game shows the picture the map file has for the two lamps of all maps with 0x40 and one: drawn live here.
        p.throws = p.casts && ((first.flags & 0x20) || first.shadowFile);
        bool sound = true;
        for (size_t s = 0; s < 2; ++s) {
            const auto& r = recs[std::min(s, n - 1)];
            LightState& o = p.state[s];
            castlemist::model::lightColorFromStored(r.color, o.color);
            o.nearDistance = r.nearDistance;
            o.farDistance = r.farDistance;
            o.steady = p.baked;
            o.intensity = r.intensity;
            if (!std::isfinite(r.intensity) || !safe_reach(o.nearDistance, o.farDistance)) {
                o.intensity = -1;
                o.nearDistance = o.farDistance = 0;
            }
            sound &= at_a_place(r.position);
            std::copy_n(r.position, 3, o.pos);
            if (!p.spot) continue;
            std::copy_n(r.direction, 3, o.dir);
            sound &= make_unit(o.dir) && std::isfinite(r.innerAngle) && std::isfinite(r.outerAngle);
            o.outer = std::clamp(r.outerAngle, 0.01f, kPi);
            o.inner = std::clamp(r.innerAngle, 0.0f, o.outer);
            o.picture = r.textureFile;
        }
        if (!sound || (is_off(p.state[0]) && is_off(p.state[1]))) continue;
        for (const LightState& s : p.state)
            if (s.picture && pictures_.size() < kMaxLightPictures && std::find(pictures_.begin(), pictures_.end(), s.picture) == pictures_.end())
                pictures_.push_back(s.picture);
        if (first.curve >= 0 && static_cast<size_t>(first.curve) < curves_.size()) {
            const LightCurve& c = curves_[static_cast<size_t>(first.curve)];
            const float all[] = {c.gust, c.gustFreq, c.noise, c.phase, c.offset, c.amplitude};
            if (std::all_of(std::begin(all), std::end(all), [](float v) { return std::isfinite(v); })) p.curve = first.curve;
        }
        p.flicker.seed = static_cast<uint32_t>(placed_.size() * 7919 + 1);
        p.group = first.groupIndex;
        placed_.push_back(p);
    }
    drawn_.assign(pictures_.size(), 0);
}

void WorldLights::set_lit(const std::vector<uint8_t>& lit, bool fade) {
    for (Placed& p : placed_) {
        const bool was = p.lit;
        p.lit = p.group < 0 || static_cast<size_t>(p.group) >= lit.size() || lit[static_cast<size_t>(p.group)];
        fading_ |= fade && p.lit != was;
    }
    if (!fade) started_ = false;
    now_ = -1;   // the fade begins with the next frame
}

LightRun light_run(const ModelPreview& model, const EffectLightCPU& l, castlemist::world::PropPlay play) {
    constexpr uint8_t kStrength = 4;
    LightRun run;
    run.play = std::move(play);
    for (const auto& c : model.animClips) run.durations.push_back(c.duration);
    const uint64_t bone = l.boneJoint >= 0 && static_cast<size_t>(l.boneJoint) < model.joints.size()
                              ? castlemist::model::tokenizeBoneName(model.joints[static_cast<size_t>(l.boneJoint)].name) : 0;
    for (const int clip : run.play.clips) {
        const auto c = static_cast<size_t>(clip);
        LightRun::In in{.clip = clip, .stored = l.intensity};
        if (c < model.animClipVis.size() && bone)
            for (const auto& [token, keys] : model.animClipVis[c])
                if (token == bone) { in.hides = keys; break; }
        if (c < model.animClipEffectTracks.size())
            for (const EffectTrackCPU& t : model.animClipEffectTracks[c]) {
                if (t.target != EffectTrackTarget::Light || t.type != kStrength || t.boneJoint != l.boneJoint) continue;
                in.told = true;
                in.hasTrack = t.hasTrack;
                in.curve = t.curve;
                std::copy_n(t.initial, 4, in.initial);
            }
        run.in.push_back(std::move(in));
    }
    return run;
}

bool light_changes(const LightRun& run) {
    return std::any_of(run.in.begin(), run.in.end(), [](const LightRun::In& i) {
        return i.told ? i.hasTrack || i.initial[0] != i.stored || !i.hides.empty() : i.stored > 0 && !i.hides.empty();
    });
}
bool light_moves(const LightRun& run) {
    return std::any_of(run.in.begin(), run.in.end(), [](const LightRun::In& i) {
        return i.hasTrack || std::any_of(i.hides.begin(), i.hides.end(), [](float k) { return k > castlemist::extract::kVisKeyEps; });
    });
}

float LightRun::strength(double clock) const {
    const castlemist::world::PropClipAt at = castlemist::world::prop_play_at(play, durations, clock);
    const auto c = std::find_if(in.begin(), in.end(), [&](const In& i) { return i.clip == at.clip; });
    if (c == in.end()) return 0;
    const auto t = static_cast<float>(clip_time(at.seconds, durations[static_cast<size_t>(at.clip)]));
    if (!castlemist::extract::visible_at(c->hides, t)) return 0;
    float v[4] = {c->stored};
    if (c->told) castlemist::extract::sample_clip_track(c->hasTrack, c->curve, c->initial, t, v);
    return std::isfinite(v[0]) ? std::clamp(v[0], 0.0f, world::kMaxLightStrength) : 0.0f;
}

float LightRun::mean() const {
    if (in.empty()) return 0;
    LightRun last = *this;   // the clip that goes round, alone
    last.play = {{play.clips.back()}, false};
    const float length = durations[static_cast<size_t>(play.clips.back())];
    constexpr int kLooks = 32;
    float sum = 0;
    for (int i = 0; i < kLooks; ++i) sum += last.strength(std::isfinite(length) ? length * (static_cast<float>(i) + 0.5f) / kLooks : 0);
    return sum / kLooks;
}

void WorldLights::add(uint32_t m, const std::vector<PropLight>& lights, const std::vector<Mat4>& placements, bool more) {
    if (!more) {
        size_t kept = 0;
        for (size_t i = 0; i < carried_.size(); ++i) {
            if (carriedBy_[i].model == m) continue;
            carried_[kept] = carried_[i];
            carriedBy_[kept++] = carriedBy_[i];
        }
        carried_.resize(kept);
        carriedBy_.resize(kept);
    }
    for (const PropLight& in : lights) {
        ShownLight l;
        l.nearDistance = in.nearDistance;
        l.farDistance = in.farDistance;
        const float strength = in.run ? in.run->mean() : in.intensity;
        if (!(strength > 0) || !finite3(in.color) || !finite3(in.pos) || !safe_reach(l.nearDistance, l.farDistance)) continue;
        for (int k = 0; k < 3; ++k) l.color[k] = in.color[k] * std::min(strength, world::kMaxLightStrength);
        for (const Mat4& w : placements) {
            if (carried_.size() >= kMaxCarried) return;
            const Vec3 p = transformPoint({in.pos[0], in.pos[1], in.pos[2]}, w);
            l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;   // the reach does not grow with the prop
            if (!at_a_place(l.pos)) continue;
            carried_.push_back(l);
            carriedBy_.push_back({m, {in.color[0], in.color[1], in.color[2]}, in.run});
        }
    }
}

void WorldLights::set_passing(const std::vector<CineLamp>& lamps) {
    passing_.clear();
    for (const CineLamp& in : lamps) {
        ShownLight l;
        std::copy_n(in.pos.data(), 3, l.pos);
        std::copy_n(in.color.data(), 3, l.color);
        l.nearDistance = in.full;
        l.farDistance = in.reach;
        if (finite3(l.color) && at_a_place(l.pos) && safe_reach(l.nearDistance, l.farDistance)) passing_.push_back(l);
    }
}

void WorldLights::restart() {
    started_ = fading_ = false;
    now_ = clock_ = -1;
    for (Placed& p : placed_) p.flicker = {};
}

ShownLight WorldLights::lamp(uint32_t i) const {
    ShownLight l;
    if (i >= placed_.size()) return l;
    const Placed& p = placed_[i];
    std::copy_n(p.at.pos, 3, l.pos);
    for (int k = 0; k < 3; ++k) l.color[k] = p.at.color[k] * p.mean;
    l.nearDistance = p.at.nearDistance;
    l.farDistance = p.at.farDistance;
    l.spot = p.spot;
    if (!p.spot) return l;
    std::copy_n(p.at.dir, 3, l.dir);
    l.inner = p.at.inner;
    l.outer = p.at.outer;
    if (p.picture >= 0 && drawn_[static_cast<size_t>(p.picture)]) l.picture = p.picture;
    return l;
}

void WorldLights::set_hour(float day) {
    if (day == hour_) return;
    hour_ = day;
    for (Placed& p : placed_) {
        p.at = mix_light(p.state[0], p.state[1], day);
        p.mean = is_off(p.at) ? 0.0f : world::light_mean_signed(p.at.intensity, p.at.steady, p.curve >= 0 ? &curves_[static_cast<size_t>(p.curve)] : nullptr);
        const auto it = p.at.picture ? std::find(pictures_.begin(), pictures_.end(), p.at.picture) : pictures_.end();
        p.picture = it == pictures_.end() ? -1 : static_cast<int>(it - pictures_.begin());
    }
}

bool WorldLights::near_enough(const Placed& p, const float at[2]) const {
    return std::fabs(p.at.pos[0] - at[0]) <= kLightsAround && std::fabs(p.at.pos[1] - at[1]) <= kLightsAround;
}

// ---- drawing -----------------------------------------------------------------

LightRays light_rays(const WorldCamera& cam, int w, int h) {
    Vec3 fwd, right, up;
    world_camera_basis(cam, fwd, right, up);
    const float ty = std::tan(0.5f * cam.fovY), tx = ty * static_cast<float>(w) / static_cast<float>(std::max(1, h));
    const float r[3] = {right.x, right.y, right.z}, u[3] = {up.x, up.y, up.z}, d[3] = {fwd.x, fwd.y, fwd.z};
    LightRays o{};
    for (int k = 0; k < 3; ++k) {
        o.eye[k] = cam.pos[k];
        o.first[k] = d[k] - r[k] * tx + u[k] * ty;
        o.right[k] = r[k] * 2 * tx / static_cast<float>(std::max(1, w));
        o.down[k] = -u[k] * 2 * ty / static_cast<float>(std::max(1, h));
    }
    return o;
}

bool WorldLights::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    const auto compile = [](const char* entry, const char* model) {
        ComPtr<ID3DBlob> code, err;
        D3DCompile(kLightPass, std::strlen(kLightPass), "world_lights", nullptr, nullptr, entry, model, 0, 0, &code, &err);
        return code;
    };
    const auto pixel = [&](const char* entry, ComPtr<ID3D11PixelShader>& to) {
        const ComPtr<ID3DBlob> code = compile(entry, "ps_5_0");
        return code && SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, to.ReleaseAndGetAddressOf()));
    };
    const ComPtr<ID3DBlob> vs = compile("VSMain", "vs_5_0");
    if (!vs || FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, vs_.ReleaseAndGetAddressOf())) ||
        !pixel("PSMain", ps_) || !pixel("PSZero", psZero_) || !pixel("PSCopy", psCopy_))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(LightsCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, cb_.ReleaseAndGetAddressOf()))) return false;
    bd.ByteWidth = 16;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, passCb_.ReleaseAndGetAddressOf()))) return false;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = t.DestBlend = t.SrcBlendAlpha = t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, add_.ReleaseAndGetAddressOf()))) return false;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_MAX;
    if (FAILED(dev->CreateBlendState(&bl, most_.ReleaseAndGetAddressOf()))) return false;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&sd, clamp_.ReleaseAndGetAddressOf()))) return false;
    failed_ = false;
    return true;
}

/// Brings the light pictures that are decoded by now into the array the shaders read.
void WorldLights::draw_pictures(const Frame& f) {
    if (pictures_.empty() || !f.textures) return;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11DepthStencilView> depth;
    D3D11_VIEWPORT was[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    UINT views = 0;
    for (size_t i = 0; i < pictures_.size(); ++i) {
        if (drawn_[i]) continue;
        ID3D11ShaderResourceView* from = f.textures->srv(pictures_[i], false);
        if (!from) continue;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = kLightPictureSide;
        td.MipLevels = 1;
        td.ArraySize = static_cast<UINT>(pictures_.size());
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        D3D11_SHADER_RESOURCE_VIEW_DESC all{};
        all.Format = td.Format;
        all.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        all.Texture2DArray.MipLevels = 1;
        all.Texture2DArray.ArraySize = td.ArraySize;
        if (!array_ && (FAILED(f.dev->CreateTexture2D(&td, nullptr, &array_)) || FAILED(f.dev->CreateShaderResourceView(array_.Get(), &all, &arraySrv_)))) {
            array_.Reset();
            return;
        }
        D3D11_RENDER_TARGET_VIEW_DESC one{};
        one.Format = td.Format;
        one.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        one.Texture2DArray.FirstArraySlice = static_cast<UINT>(i);
        one.Texture2DArray.ArraySize = 1;
        ComPtr<ID3D11RenderTargetView> slice;
        if (FAILED(f.dev->CreateRenderTargetView(array_.Get(), &one, &slice))) return;
        if (views == 0) {
            views = static_cast<UINT>(std::size(was));
            f.ctx->OMGetRenderTargets(1, &target, &depth);
            f.ctx->RSGetViewports(&views, was);
            views = std::max(views, 1u);
        }
        ID3D11ShaderResourceView* none = nullptr;
        f.ctx->PSSetShaderResources(kLightPictureSlot, 1, &none);
        f.ctx->OMSetRenderTargets(1, slice.GetAddressOf(), nullptr);
        const D3D11_VIEWPORT vp{0, 0, kLightPictureSide, kLightPictureSide, 0, 1};
        f.ctx->RSSetViewports(1, &vp);
        f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        f.ctx->IASetInputLayout(nullptr);
        f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
        f.ctx->PSSetShader(psCopy_.Get(), nullptr, 0);
        f.ctx->PSSetSamplers(kLightSamplerSlot, 1, clamp_.GetAddressOf());
        f.ctx->PSSetShaderResources(0, 1, &from);
        f.ctx->Draw(3, 0);
        f.ctx->PSSetShaderResources(0, 1, &none);
        drawn_[i] = 1;
    }
    if (views == 0) return;
    f.ctx->OMSetRenderTargets(1, target.GetAddressOf(), depth.Get());
    f.ctx->RSSetViewports(views, was);
}

/// Which placed lamps are near the place looked at, how much of each is on, and which get a place.
void WorldLights::step_places(const Frame& f, float dt, bool fresh) {
    std::vector<LightWish> wishes, casting;
    for (size_t i = 0; i < placed_.size(); ++i) {
        Placed& p = placed_[i];
        const float to = p.lit && near_enough(p, around_) ? 1.0f : 0.0f, step = dt / static_cast<float>(kLampFade);
        p.weight = fresh ? to : p.weight < to ? std::min(to, p.weight + step) : std::max(to, p.weight - step);
        fading_ |= p.weight != to;
        // A spot that takes light away does nothing in the game.
        if (!(p.weight > 0) || is_off(p.at) || (p.baked && !f.baked) || (p.spot && p.mean <= 0)) continue;
        const ShownLight l = lamp(static_cast<uint32_t>(i));
        wishes.push_back({static_cast<uint32_t>(i), light_rank(l, f.cam->pos)});
        if (p.casts && spot_in_view(l, f.planes)) casting.push_back(wishes.back());
    }
    list_.step(std::move(wishes), dt, fresh);
    shadowed_.step(std::move(casting), dt, fresh);
    fading_ |= list_.moving() || (f.shades && shadowed_.moving());
    place_shades(f.shades);
}

/// Gives the lamps that have a shadow now a place each, or their old one.
void WorldLights::place_shades(bool on) {
    std::vector<LightPick> has;
    if (on)
        for (const LightPick& p : shadowed_.on())
            if (placed_[p.light].throws) has.push_back(p);
    for (LampShade& s : shades_) {
        s.shines = false;
        const auto it = std::find_if(has.begin(), has.end(), [&](const LightPick& p) { return static_cast<int>(p.light) == s.lamp; });
        if (it == has.end()) {
            s.lamp = -1;
            continue;
        }
        s.strength = it->fade;
        has.erase(it);
    }
    for (LampShade& s : shades_) {
        if (s.lamp >= 0 || has.empty()) continue;
        s.lamp = static_cast<int>(has.front().light);
        s.strength = has.front().fade;
        has.erase(has.begin());
    }
}

void WorldLights::begin(const Frame& f) {
    shown_ = 0;
    flickers_ = negative_ = false;
    if (!f.on || (placed_.empty() && carried_.empty() && passing_.empty())) {
        fading_ = started_ = false;
        place_shades(false);
        return;
    }
    if (!create(f.dev)) {
        place_shades(false);
        return;
    }
    draw_pictures(f);
    set_hour(f.day);
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    const float at[2] = {f.cam->pos[0] + fwd.x * f.ahead, f.cam->pos[1] + fwd.y * f.ahead};

    // A picture that is kept is chosen on its own, and leaves what is on the screen as it is.
    struct Kept { LightList list, shadowed; std::vector<float> weights; float around[2]; bool fading; };
    std::vector<Kept> kept;
    if (f.still) {
        kept.push_back({list_, shadowed_, {}, {around_[0], around_[1]}, fading_});
        for (const Placed& p : placed_) kept[0].weights.push_back(p.weight);
    }
    const float off = std::max(std::fabs(at[0] - around_[0]), std::fabs(at[1] - around_[1]));
    const bool fresh = f.still || !started_ || off > kLightsAround;
    if (fresh || off > 88) std::copy_n(at, 2, around_);   // the game's step
    float passed = now_ < 0 || f.still ? 0.0f : static_cast<float>(std::clamp(f.now - now_, 0.0, 10.0));
    if (!fading_) passed = std::min(passed, 0.1f);        // nobody drew while nothing moved
    fading_ = false;
    step_places(f, passed, fresh);

    const float dt = clock_ < 0 ? 0.0f : static_cast<float>(std::clamp(f.clock - clock_, 0.0, 0.1));
    LightsCB c{};
    const auto show = [&](const ShownLight& l, float fade) {
        const size_t n = static_cast<size_t>(shown_++);
        for (int k = 0; k < 3; ++k) {
            c.pos[n][k] = l.pos[k];
            c.col[n][k] = l.color[k] * fade;
            c.dir[n][k] = l.spot ? l.dir[k] : 0;
            negative_ |= c.col[n][k] < 0;
        }
        c.pos[n][3] = l.farDistance;
        c.col[n][3] = per_reach(l);
        c.dir[n][3] = static_cast<float>(l.picture);
        cone_of(l, c.cone[n]);
    };
    for (const LightPick& pick : list_.on()) {
        ShownLight l = lamp(pick.light);
        if (!in_view(l, f.planes)) continue;
        Placed& p = placed_[pick.light];
        const LightCurve* curve = p.curve >= 0 ? &curves_[static_cast<size_t>(p.curve)] : nullptr;
        const float now = f.still ? p.mean : light_strength(p.at, curve, f.clock, dt, p.flicker);
        if (p.spot && now <= 0) continue;
        for (int k = 0; k < 3; ++k) l.color[k] = p.at.color[k] * now;
        flickers_ |= curve && !p.at.steady && (light_curve_index(curve->curveType) > 0 || (curve->curveType & 0x40000u) || curve->gust != 0 || curve->noise != 0);
        show(l, pick.fade * p.weight);
        for (int k = 0; k < kShadowLamps; ++k) {
            LampShade& s = shades_[k];
            if (s.lamp != static_cast<int>(pick.light)) continue;
            s.light = l;
            s.shines = true;
            c.shade[k] = s.strength;
            c.cone[shown_ - 1][3] = static_cast<float>(2 + k);
        }
    }
    if (f.props || !passing_.empty()) {
        std::vector<ShownLight> with;   // the moving ones behind the props'
        const size_t fixed = f.props ? carried_.size() : 0;
        if (!passing_.empty()) {
            if (f.props) with = carried_;
            with.insert(with.end(), passing_.begin(), passing_.end());
        }
        const std::vector<ShownLight>& all = passing_.empty() ? carried_ : with;
        for (const LightPick& pick : pick_lights(all, f.cam->pos, f.planes, kCarriedLights)) {
            ShownLight l = all[pick.light];
            if (pick.light < fixed && carriedBy_[pick.light].run) {   // its prop's clip makes it flicker
                const Carried& by = carriedBy_[pick.light];
                const float now = by.run->strength(f.clock);
                for (int k = 0; k < 3; ++k) l.color[k] = by.color[k] * now;
                flickers_ = true;
            }
            show(l, pick.fade);
        }
    }
    if (f.still) {
        list_ = std::move(kept[0].list);
        shadowed_ = std::move(kept[0].shadowed);
        std::copy_n(kept[0].around, 2, around_);
        fading_ = kept[0].fading;
        for (size_t i = 0; i < placed_.size(); ++i) placed_[i].weight = kept[0].weights[i];
    } else {
        started_ = true;
        now_ = f.now;
        clock_ = f.clock;
    }

    c.rays = light_rays(*f.cam, f.w, f.h);
    c.rays.eye[3] = static_cast<float>(shown_);
    far_ = std::max(f.cam->farDist, 1.0f);
    near_ = world_camera_near(f.cam->farDist);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) { shown_ = 0; return; }
    std::memcpy(ms.pData, &c, sizeof c);
    f.ctx->Unmap(cb_.Get(), 0);
}

void WorldLights::bind(ID3D11DeviceContext* ctx, bool lit) {
    // A slot without a buffer reads as zeros: no lights.
    const bool on = shown_ > 0 && lit;
    ID3D11Buffer* b = on ? cb_.Get() : nullptr;
    ctx->PSSetConstantBuffers(kWorldLightsSlot, 1, &b);
    ID3D11ShaderResourceView* pictures = on ? arraySrv_.Get() : nullptr;
    ctx->PSSetShaderResources(kLightPictureSlot, 1, &pictures);
    if (on) bind_sampler(ctx);
}

void WorldLights::bind_sampler(ID3D11DeviceContext* ctx) {
    if (clamp_) ctx->PSSetSamplers(kLightSamplerSlot, 1, clamp_.GetAddressOf());
}

void WorldLights::add_to_light_buffer(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* normals,
                                      ID3D11ShaderResourceView* depth, float encode, bool gloss) {
    if (shown_ == 0 || !target || !normals || !depth) return;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(passCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    const float pass[4] = {near_, far_, encode, gloss ? 1.0f : 0.0f};
    std::memcpy(ms.pData, pass, sizeof pass);
    ctx->Unmap(passCb_.Get(), 0);
    ctx->OMSetRenderTargets(1, &target, nullptr);   // the depth is read now
    ctx->OMSetBlendState(add_.Get(), nullptr, 0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, passCb_.GetAddressOf());
    bind(ctx, true);
    ID3D11ShaderResourceView* in[2] = {normals, depth};
    ctx->PSSetShaderResources(0, 2, in);
    ctx->Draw(3, 0);
    if (negative_) {   // the game's buffer holds nothing below 0
        ctx->OMSetBlendState(most_.Get(), nullptr, 0xffffffff);
        ctx->PSSetShader(psZero_.Get(), nullptr, 0);
        ctx->Draw(3, 0);
    }
    in[0] = in[1] = nullptr;
    ctx->PSSetShaderResources(0, 2, in);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

} // namespace castlemist::render
