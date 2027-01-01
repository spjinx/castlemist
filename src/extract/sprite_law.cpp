/// @file
/// @brief The particle materials' own rule for colour and opacity (sprite_law.h).

#include "castlemist/extract/sprite_law.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/dxbc_ir.hpp"
#include "dxbc_run.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace castlemist::extract {
namespace {

namespace dx = castlemist::dxbc;
using Vec4 = std::array<float, 4>;

constexpr int kSceneDepth = 35, kScene = 36;   // the texture roles the engine fills

bool same(float a, float b) { return std::fabs(a - b) <= 0.004f + 0.02f * std::fabs(b); }

/// @p after is @p before (0) or half of it (1), -1: neither.
int halved(float before, float after) {
    if (same(after, before)) return 0;
    return same(after, before * 0.5f) ? 1 : -1;
}

/// What the client sets, for a white light from all sides and no fog.
std::vector<float> constants(const std::vector<GameShaderUniform>& uniforms, const std::vector<GameConstOverride>& own) {
    static const std::map<std::string, Vec4> kValues = {
        {"shRed", {0, 0, 0, 1}}, {"shGreen", {0, 0, 0, 1}}, {"shBlue", {0, 0, 0, 1}}, {"shSun", {0, 0, 1, 0}}, {"shSunData", {0, 0, 1, 0}},
        {"LightBuffer", {0.25f, 1, 1.0f / 128, 128}}, {"fxclr", {1, 1, 1, 1}}, {"fadedif", {1, 1, 1, 1}}, {"Time", {1, 1, 1, 1}},
        {"ScreenDims", {1.0f / 1024, 1.0f / 1024, 1024, 1024}}, {"ModelColor", {1, 1, 1, 1}}};
    size_t floats = 0;
    for (const auto& u : uniforms) if (u.type && u.byteOff >= 0) floats = std::max(floats, size_t(u.byteOff) / 4 + size_t(std::max(u.vec4s, 1)) * 4);
    for (const auto& c : own) if (c.byteOff >= 0) floats = std::max(floats, size_t(c.byteOff) / 4 + 4);
    if (floats > 4096 * 4) return {};
    std::vector<float> cb(floats, 0.0f);
    for (const auto& u : uniforms) {
        if (!u.type || u.byteOff < 0) continue;
        float* at = &cb[size_t(u.byteOff) / 4];
        if (u.name == "World" || u.name == "View" || u.name == "WorldView" || u.name == "ViewProjection" || u.name == "WorldViewProjection")
            for (int i = 0; i < std::min(u.vec4s, 4); ++i) at[i * 5] = 1.0f;
        else if (u.name.rfind("TexTransform", 0) == 0) at[u.name.back() == 'B' ? 1 : 0] = 1.0f;
        else if (const auto it = kValues.find(u.name); it != kValues.end()) std::copy_n(it->second.data(), 4, at);
    }
    for (const auto& c : own) if (c.byteOff >= 0) std::copy_n(c.value, 4, &cb[size_t(c.byteOff) / 4]);
    return cb;
}

const float* value_of(const std::vector<GameShaderUniform>& uniforms, const std::vector<float>& cb, const char* name) {
    for (const auto& u : uniforms)
        if (u.type && u.name == name && u.byteOff >= 0 && size_t(u.byteOff) / 4 + 4 <= cb.size()) return &cb[size_t(u.byteOff) / 4];
    return nullptr;
}

SpriteHints hints_of(const std::vector<GameShaderUniform>& uniforms, const std::vector<float>& cb) {
    const auto value = [&](const char* name) { return value_of(uniforms, cb, name); };
    SpriteHints out;
    for (const char* name : {"step", "stepmin"})
        if (const float* v = value(name)) out.step = v[0];
    if (const float* v = value("uvmvspd"); v && v[0] >= 1 && v[1] >= 1 && v[0] <= 64 && v[1] <= 64)
        out.frames[0] = static_cast<int>(v[0]), out.frames[1] = static_cast<int>(v[1]);
    SpriteColours& p = out.pair;
    const float *low = value("colorl"), *high = value("colorh"), *power = value("colorp");
    if (low && high && power) p.by = SpritePair::ByFade, p.power = power[0], p.edge[0] = low[3], p.edge[1] = high[3];
    else if ((low = value("endcl")) && (high = value("startcl"))) {
        if ((power = value("powclr"))) p.by = SpritePair::ByRed, p.power = power[0];
        else if (const float* edge = value("stepcol")) p.by = SpritePair::ByFade, std::copy_n(edge, 2, p.edge);
    }
    if (p.by != SpritePair::None) std::copy_n(low, 3, p.low), std::copy_n(high, 3, p.high);
    return out;
}

}  // namespace

float sprite_fade(SpriteFade how, const float t[4], const float v[4], float from) {
    const auto smooth = [](float x) {
        x = x > 0 ? std::min(x, 1.0f) : 0.0f;   // also what is no number
        return x * x * (3.0f - 2.0f * x);
    };
    const auto left = [&](float of) { return smooth((of + v[3] - 1.0f) * from / std::max(1.0f - from, 1e-4f)); };
    const auto light = [&] { return left(0.3f * t[0] + 0.59f * t[1] + 0.11f * t[2]); };
    switch (how) {
    case SpriteFade::Alpha: return left(t[3]);
    case SpriteFade::Light: return light();
    case SpriteFade::Picture: return light() + (left(t[3]) - light()) * t[3];
    case SpriteFade::Between: return smooth((t[3] - v[1]) / (v[2] - v[1])) * v[3];
    case SpriteFade::BetweenFaded: return smooth((t[3] * v[3] - v[1]) / (v[2] - v[1]));
    case SpriteFade::Even: break;
    }
    return v[3];
}

std::array<float, 4> SpriteLaw::apply(const float t[4], const float v[4]) const {
    const float left = sprite_fade(fade, t, v, from);
    const float by = gain * (colour_picture ? t[3] : 1) * (colour_fade ? left : 1) * (colour_red ? v[0] : 1) * (weak_colour ? weak : 1);
    float run = std::pow(std::max(pair.by == SpritePair::ByRed ? v[0] : pair.by == SpritePair::ByAlpha ? v[3] : left, 0.0f), pair.power);
    if (pair.by == SpritePair::ByFade) {
        run = (run - pair.edge[0]) / (pair.edge[1] - pair.edge[0]);
        run = run > 0 ? std::min(run, 1.0f) : 0.0f;
        run = run * run * (3.0f - 2.0f * run);
    }
    if (mask >= 0) run = t[mask];
    std::array<float, 4> out{};
    for (size_t k = 0; k < 3; ++k)
        out[k] = (mask >= 0 ? 1 : t[k]) * (pair.by != SpritePair::None ? pair.low[k] + (pair.high[k] - pair.low[k]) * run : tint ? v[k] : 1) * by;
    out[3] = solid * (solid_picture ? t[3] : 1) * (solid_fade ? left : 1) * (solid_red ? v[0] : 1) * (weak_solid ? weak : 1);
    return out;
}

std::array<float, 4> SpriteLaw::frame(const float uv[4], float red) const {
    const int cols = frames[0], all = frames[0] * frames[1];
    if (all <= 1) return {uv[0], uv[1], uv[2], uv[3]};
    const int at = static_cast<int>(std::clamp(red, 0.0f, 0.999f) * static_cast<float>(all));
    const float x = static_cast<float>(at % cols), y = static_cast<float>(at / cols), w = static_cast<float>(cols), h = static_cast<float>(frames[1]);
    return {(x + uv[0]) / w, (y + uv[1]) / h, (x + uv[2]) / w, (y + uv[3]) / h};
}

namespace {

/// What the shader writes for some pairs of a picture and a particle's colour.
struct Tries {
    struct One {
        Vec4 t, v, out;
    };
    std::vector<One> all;

    /// @p needed false: one the shader throws away is left out.
    bool add(const std::function<bool(const float*, const float*, float*)>& run, const Vec4& t, const Vec4& v, bool needed = true) {
        Vec4 out{};
        if (!run(t.data(), v.data(), out.data())) return !needed;
        all.push_back({t, v, out});
        return true;
    }
    bool fit(const SpriteLaw& l) const {
        for (const One& o : all) {
            const Vec4 want = l.apply(o.t.data(), o.v.data());
            for (size_t k = 0; k < 4; ++k) if (!same(o.out[k], want[k])) return false;
        }
        return true;
    }
    /// Whether there is anything to see in one of them.
    bool show() const {
        return std::any_of(all.begin(), all.end(), [](const One& o) { return *std::max_element(o.out.begin(), o.out.end()) > 1e-3f; }) &&
               std::all_of(all.begin(), all.end(), [](const One& o) { return std::isfinite(o.out[3]); });
    }
    /// Sets the two factors of @p l, each from where it shows most.
    void scale(SpriteLaw& l) const {
        l.gain = l.solid = 1;
        float most = 1e-5f, solid = 1e-5f, gain = 1, by = 1;
        for (const One& o : all) {
            const Vec4 plain = l.apply(o.t.data(), o.v.data());
            for (size_t k = 0; k < 3; ++k) if (plain[k] > most) most = plain[k], gain = o.out[k] / plain[k];
            if (plain[3] > solid) solid = plain[3], by = o.out[3] / plain[3];
        }
        l.gain = gain, l.solid = by;
    }
    /// Which of colour and opacity take the picture's alpha and the fade, the rest of @p l as it is.
    bool find(SpriteLaw& l) const {
        for (int k = 0; k < 16; ++k) {
            l.colour_picture = k & 1, l.solid_picture = k & 2, l.colour_fade = k & 4, l.solid_fade = k & 8;
            scale(l);
            if (fit(l)) return l.known = true;
        }
        return false;
    }
};

/// One whose colour runs between two of the material's.
SpriteLaw fit_pair(const std::function<bool(const float*, const float*, float*)>& run, const SpriteColours& pair) {
    Tries tries;   // the first with some of everything; one the wrong way round, one below, one above
    for (const auto& [t, v] : {std::pair<Vec4, Vec4>{{0.62f, 0.47f, 0.35f, 0.55f}, {0.5f, 0.1f, 0.9f, 0.8f}}, {{0.4f, 0.66f, 0.5f, 0.7f}, {0.3f, 0.2f, 0.95f, 0.6f}},
                               {{0.5f, 0.3f, 0.7f, 0.4f}, {0.8f, 0.05f, 0.6f, 0.9f}}, {{0.6f, 0.4f, 0.3f, 0.5f}, {0.6f, 0.9f, 0.1f, 0.7f}},
                               {{0.45f, 0.6f, 0.5f, 0.8f}, {0.7f, 0.1f, 0.6f, 0.95f}}})
        if (!tries.add(run, t, v)) return {};
    tries.add(run, {0.6f, 0.5f, 0.4f, 0.2f}, {0.5f, 0.3f, 0.8f, 0.9f}, false);
    if (!tries.show()) return {};
    for (const SpriteFade fade : {SpriteFade::Between, SpriteFade::BetweenFaded})
        for (const bool turned : {false, true}) {
            SpriteLaw l;
            l.tint = false, l.fade = fade, l.pair = pair;
            if (turned) std::swap(l.pair.low, l.pair.high);
            if (tries.find(l)) return l;
            if (l.pair.by == SpritePair::ByRed && (l.pair.by = SpritePair::ByAlpha, tries.find(l))) return l;
        }
    return {};
}

/// One that tints or not, by @p t and @p v and more like them. @p step 0: whose alphas count alike.
SpriteLaw fit_plain(const std::function<bool(const float*, const float*, float*)>& run, const Vec4& t, const Vec4& v, float step) {
    Tries tries;
    if (!tries.add(run, t, v)) return {};
    const Vec4 base = tries.all.front().out;
    if (!(base[0] > 1e-3f && base[1] > 1e-3f && base[2] > 1e-3f) || !std::isfinite(base[3])) return {};
    const auto with = [&](bool picture, size_t at, Vec4& out) {
        Vec4 a = t, b = v;
        (picture ? a : b)[at] *= 0.5f;
        return run(a.data(), b.data(), out.data());
    };
    /// By how the colour (all of it but channel @p but) and the opacity follow one input.
    const auto follows = [&](const Vec4& o, bool& colour, bool& solid) {
        const int c = halved(base[1], o[1]), s = halved(base[3], o[3]);
        colour = c == 1, solid = s == 1;
        return c >= 0 && s >= 0 && halved(base[2], o[2]) == c;
    };

    SpriteLaw law;
    Vec4 o{};
    bool c = false, s = false;
    if (!with(false, 1, o)) return {};   // green tints or does nothing; red may be how solid it is
    const int green = halved(base[1], o[1]);
    if (green < 0 || !same(o[0], base[0]) || !same(o[3], base[3])) return {};
    law.tint = green == 1;
    if (!with(false, 0, o) || !follows(o, c, s) || (law.tint && c)) return {};
    law.colour_red = c, law.solid_red = s;
    if (!tries.add(run, {0.31f, 0.66f, 0.2f, 0.72f}, {0.4f, 0.7f, 0.3f, 0.5f}) || !tries.add(run, {0.5f, 0.24f, 0.7f, 0.4f}, {0.33f, 0.2f, 0.62f, 0.68f}) ||
        !tries.add(run, {0.3f, 0.3f, 0.4f, 0.35f}, {0.7f, 0.3f, 0.45f, 0.76f}))
        return {};
    if (step > 0) {   // a light picture of little alpha, a dark one of much, and one that all of them leave
        tries.add(run, {0.62f, 0.7f, 0.5f, 0.2f}, {0.6f, 0.5f, 0.4f, 0.6f}, false);
        tries.add(run, {0.2f, 0.15f, 0.25f, 0.9f}, {0.7f, 0.6f, 0.65f, 0.6f}, false);
        tries.add(run, {0.4f, 0.3f, 0.35f, 0.95f}, {0.5f, 0.4f, 0.45f, 0.92f}, false);
        for (const SpriteFade fade : {SpriteFade::Alpha, SpriteFade::Picture, SpriteFade::Light}) {
            SpriteLaw l = law;
            l.fade = fade, l.from = step;
            if (tries.find(l)) return l;
        }
        return {};
    }
    if (!with(true, 3, o) || !follows(o, law.colour_picture, law.solid_picture)) return {};
    if (!with(false, 3, o) || !follows(o, law.colour_fade, law.solid_fade)) return {};
    tries.scale(law);
    law.known = tries.fit(law);
    return law.known ? law : SpriteLaw{};
}

}  // namespace

SpriteLaw fit_sprite_law(const std::function<bool(const float*, const float*, float*)>& run, const SpriteHints& hints) {
    // Below 1 all of them: a shader that clamps must not clamp here. With a step the alphas are high: near it little shows.
    const Vec4 t{0.62f, 0.47f, 0.35f, 0.55f}, v{0.52f, 0.44f, 0.36f, 0.6f};
    SpriteLaw law;
    if (hints.pair.by != SpritePair::None) law = fit_pair(run, hints.pair);
    if (!law.known && hints.step > 0 && hints.step <= 1) law = fit_plain(run, {t[0], t[1], t[2], 0.9f}, {v[0], v[1], v[2], 0.85f}, hints.step);
    return law.known ? law : fit_plain(run, t, v, 0);
}

PictureMean picture_mean(const std::vector<uint8_t>& rgba) {
    PictureMean out;
    const size_t n = rgba.size() / 4;
    if (!n) return out;
    for (size_t k = 0; k < 4; ++k) {
        double sum = 0, squares = 0;
        for (size_t i = 0; i < n; ++i) {
            const double x = rgba[i * 4 + k] / 255.0;
            sum += x, squares += x * x;
        }
        out.colour[k] = float(sum / double(n));
        out.stray[k] = float(std::sqrt(std::max(squares / double(n) - (sum / double(n)) * (sum / double(n)), 0.0)));
    }
    return out;
}

SpriteLaw fit_own_colour(const std::function<bool(const float*, const float*, float*)>& run, float step) {
    Tries tries;   // green and blue so that a trail shows, the alphas so that there is something left behind a step
    for (const auto& [t, v] : {std::pair<Vec4, Vec4>{{0.62f, 0.27f, 0.35f, 0.85f}, {0.52f, 0.1f, 0.95f, 0.9f}}, {{0.31f, 0.66f, 0.2f, 0.72f}, {0.9f, 0.2f, 0.9f, 0.8f}},
                               {{0.5f, 0.44f, 0.7f, 0.6f}, {0.13f, 0.05f, 0.8f, 0.75f}}, {{0.8f, 0.3f, 0.4f, 0.95f}, {0.7f, 0.15f, 0.98f, 0.95f}},
                               {{0.25f, 0.5f, 0.55f, 0.8f}, {0.35f, 0.3f, 0.85f, 0.85f}}})
        if (!tries.add(run, t, v)) return {};
    if (!tries.show()) return {};
    for (const SpriteFade fade : {SpriteFade::Even, SpriteFade::Between, SpriteFade::BetweenFaded, SpriteFade::Alpha, SpriteFade::Picture, SpriteFade::Light}) {
        const bool by_step = fade == SpriteFade::Alpha || fade == SpriteFade::Picture || fade == SpriteFade::Light;
        if (by_step && !(step > 0 && step <= 1)) continue;
        for (int k = 0; k < 32; ++k) {
            SpriteLaw l;
            l.tint = false, l.fade = fade, l.from = by_step ? step : 0;
            l.solid_picture = k & 1, l.solid_fade = k & 2, l.solid_red = k & 4, l.colour_picture = k & 8, l.colour_fade = k & 16;
            // The opacity first: most have none that fits.
            float most = 1e-5f, by = 1;
            for (const Tries::One& o : tries.all)
                if (const float plain = l.apply(o.t.data(), o.v.data())[3]; plain > most) most = plain, by = o.out[3] / plain;
            l.solid = by;
            if (!std::ranges::all_of(tries.all, [&](const Tries::One& o) { return same(o.out[3], l.apply(o.t.data(), o.v.data())[3]); })) continue;
            // What it is without the picture and the fade, and where that lies: by the picture's own colour, or by one channel.
            std::vector<Vec4> bare;
            for (const Tries::One& o : tries.all) {
                const float part = (l.colour_picture ? o.t[3] : 1) * (l.colour_fade ? sprite_fade(fade, o.t.data(), o.v.data(), l.from) : 1);
                if (!(part > 0.02f)) break;
                bare.push_back({o.out[0] / part, o.out[1] / part, o.out[2] / part, 1});
            }
            if (bare.size() != tries.all.size()) continue;
            l.pair.by = SpritePair::ByAlpha;
            for (size_t c = 0; c < 3; ++c) l.pair.low[c] = l.pair.high[c] = bare[0][c] / tries.all[0].t[c];
            if (tries.fit(l)) return l.known = true, l;
            for (l.mask = 0; l.mask < 3; ++l.mask) {
                const size_t m = static_cast<size_t>(l.mask);
                const auto [lo, hi] = std::ranges::minmax_element(tries.all, {}, [&](const Tries::One& o) { return o.t[m]; });
                const Vec4 &a = bare[size_t(lo - tries.all.begin())], &b = bare[size_t(hi - tries.all.begin())];
                for (size_t c = 0; c < 3; ++c) {
                    const float slope = (b[c] - a[c]) / (hi->t[m] - lo->t[m]);
                    l.pair.low[c] = std::max(a[c] - slope * lo->t[m], 0.0f);
                    l.pair.high[c] = std::max(a[c] + slope * (1 - lo->t[m]), 0.0f);
                }
                if (tries.fit(l)) return l.known = true, l;
            }
        }
    }
    return {};
}

bool picks_frames(const int frames[2], const std::function<std::vector<float>(float)>& reads) {
    const int all = frames[0] * frames[1];
    if (all <= 1) return false;
    SpriteLaw law;
    law.frames[0] = frames[0], law.frames[1] = frames[1];
    const float middle[4] = {0.5f, 0.5f, 0.5f, 0.5f};
    for (const float of : {0.0f, 0.31f, 0.55f, 0.94f}) {
        const float red = (std::floor(of * float(all)) + 0.4f) / float(all);
        const std::array<float, 4> want = law.frame(middle, red);
        const std::vector<float> at = reads(red);
        bool there = false;
        for (size_t i = 0; i + 1 < at.size(); i += 2)
            there = there || (std::fabs(at[i] - std::floor(at[i]) - want[0]) < 0.4f / float(frames[0]) &&   // the picture repeats
                              std::fabs(at[i + 1] - std::floor(at[i + 1]) - want[1]) < 0.4f / float(frames[1]));
        if (!there) return false;
    }
    return true;
}

SpriteLaw read_sprite_law(const GameMaterial& g, int picture, const std::function<PictureMean(int)>& mean) {
    if (!g.ok || g.vsDXBC.empty() || g.psDXBC.empty()) return {};
    try {
        const ShaderRun vs(dx::decode(g.vsDXBC)), ps(dx::decode(g.psDXBC));
        if (!vs.ok() || !ps.ok()) return {};
        const std::vector<float> vcb = constants(g.vsUniforms, g.vsConsts);
        std::vector<float> pcb = constants(g.psUniforms, g.psConsts);
        const SpriteHints hints = hints_of(g.psUniforms, pcb);
        std::vector<std::pair<uint32_t, uint32_t>> links;
        std::set<uint32_t> linked;
        for (const dx::SigElement& in : ps.program().isgn)
            for (const dx::SigElement& out : vs.program().osgn)
                if (out.semantic == in.semantic && out.semanticIndex == in.semanticIndex && in.reg < 32 && out.reg < 32 &&
                    in.semantic.rfind("SV_", 0) != 0 && linked.insert(in.reg).second)
                    links.push_back({out.reg, in.reg});
        uint32_t target = 0;
        for (const dx::SigElement& e : ps.program().osgn)
            if ((e.semantic == "SV_TARGET" || e.semantic == "SV_Target") && e.semanticIndex == 0) target = e.reg;
        if (target >= 32) return {};
        ShaderRun::State a = vs.make_state(), b = ps.make_state();
        bool alone = false;   // the other pictures are white, or ...
        bool real = false;    // ... of their mean colour
        bool flat = false;    // the picture has its mean colour too: only its alpha is asked for
        bool bright = false;  // the others as they are in their brighter places, and what is not known is not black
        std::map<int, PictureMean> means;
        std::vector<float> places;   // where the picture was read
        const auto run = [&](const float* t, const float* v, float* out) {
            for (const dx::SigElement& e : vs.program().isgn) {
                if (e.reg >= a.in.size()) continue;
                Reg4 r{};
                r.f[3] = 1.0f;
                if (e.semantic == "POSITION") r.f[2] = 500.0f;   // some fade out near the camera
                else if (e.semantic == "NORMAL") r.f[2] = 1.0f;
                else if (e.semantic == "TANGENT") r.f[0] = 1.0f;
                else if (e.semantic == "BINORMAL" || e.semantic == "BITANGENT") r.f[1] = 1.0f;
                else if (e.semantic == "TEXCOORD") r.f[0] = r.f[1] = 0.5f;
                else if (e.semantic == "COLOR") std::copy_n(v, 4, r.f);
                for (int k = 0, from = 0; k < 4; ++k)
                    if ((e.mask >> k) & 1) a.in[e.reg].u[k] = r.u[from++];
            }
            if (!vs.run(a, vcb, [](uint32_t, const float*, float* o) { std::fill_n(o, 4, 0.0f); })) return false;
            for (const auto& [from, to] : links) b.in[to] = a.out[from];
            for (const dx::SigElement& e : ps.program().isgn)
                if (e.semantic.rfind("SV_", 0) == 0 && e.reg < b.in.size())
                    for (int k = 0; k < 4; ++k)
                        if ((e.mask >> k) & 1) b.in[e.reg].f[k] = k < 2 ? 512.0f : 1.0f;
            places.clear();
            const bool whole = ps.run(b, pcb, [&](uint32_t slot, const float* at, float* o) {
                for (const GameSamplerCPU& smp : g.samplers) {
                    if (smp.slot != static_cast<int>(slot)) continue;
                    if (smp.engineRole == kSceneDepth) std::fill_n(o, 4, 1.0e6f);   // nothing near behind it
                    else if (smp.engineRole == kScene) std::fill_n(o, 4, bright ? 0.6f : 0.0f);
                    else if (smp.engineRole || smp.global) o[0] = o[1] = o[2] = bright ? 0.6f : 0.0f, o[3] = 1.0f;
                    else if (alone && !real && smp.gameTex != picture) std::fill_n(o, 4, 1.0f);
                    else {
                        const bool shown = smp.gameTex == picture;
                        if (shown) places.insert(places.end(), at, at + 2);
                        std::copy_n(t, 4, o);
                        if (!real || (shown && !flat)) return;
                        auto it = means.find(smp.gameTex);
                        if (it == means.end()) it = means.emplace(smp.gameTex, mean(smp.gameTex)).first;
                        for (int k = 0; k < (shown ? 3 : 4); ++k)
                            o[k] = it->second.colour[size_t(k)] + (bright ? it->second.stray[size_t(k)] : 0.0f);
                    }
                    return;
                }
                std::fill_n(o, 4, 1.0f);
            });
            std::copy_n(b.out[target].f, 4, out);
            return whole && !b.discarded;
        };
        const auto drawn = [&](const SpriteLaw& law) {   // an opacity of 0 it only has here
            const bool times_solid = ((g.renderState >> 12) & 0xf) == 5;
            return !times_solid || law.solid > 0.01f ? law : SpriteLaw{};
        };
        // The smoke of Harbinger Shroud has its shape in the alpha of a normal map. What counts as its picture is opaque.
        // A shader that takes its colour from the game's dye table, or multiplies pictures of a few bright spots, has no such
        // rule: with a table of black or a mean near black it only looks as if it had.
        const auto holds = [&](const SpriteLaw& law) {
            bright = true;
            bool same_there = true;
            for (const float x : {0.35f, 0.7f}) {
                const float t[4] = {x, x, x, 0.8f}, v[4] = {0.5f, 0.1f, 0.95f, 0.9f};
                const std::array<float, 4> want = law.apply(t, v);
                float out[4];
                same_there = same_there && run(t, v, out);
                for (size_t k = 0; k < 4 && same_there; ++k) same_there = std::fabs(out[k] - want[k]) <= 0.002f + 0.35f * std::max(out[k], want[k]);
            }
            bright = false;
            return same_there;
        };
        const auto most = [](const SpriteLaw& l) { return l.gain * std::max(*std::max_element(l.pair.low, l.pair.low + 3), *std::max_element(l.pair.high, l.pair.high + 3)); };
        const bool covers = ((g.renderState >> 16) & 0xf) == 6;   // black smoke. A black light is one a clip may raise
        const auto fit_own = [&] {
            const SpriteLaw law = fit_own_colour(run, hints.step);
            return law.known && holds(law) && (covers || most(law) > 0.001f) ? law : SpriteLaw{};
        };
        const auto own_colour = [&, asked = picture] {
            real = true;
            const SpriteLaw first = fit_own();
            if (first.known && first.solid_picture) return first;
            flat = true;
            std::set<int> tried{asked};
            for (const GameSamplerCPU& smp : g.samplers) {
                if (smp.engineRole || smp.global || smp.gameTex < 0 || !tried.insert(smp.gameTex).second) continue;
                picture = smp.gameTex;
                if (SpriteLaw law = fit_own(); law.known && law.solid_picture) return law.picture = picture, law;
            }
            picture = asked, flat = false;
            return first;
        };
        const auto read = [&, asked = picture] {
            alone = real = flat = false, picture = asked;
            SpriteLaw law = fit_sprite_law(run, hints);
            if (!law.known && picture >= 0) alone = true, law = fit_sprite_law(run, hints);
            if (!law.known && picture >= 0 && mean) law = own_colour();
            if (law.known && picture >= 0 && !law.tint && !law.colour_red && !law.solid_red && law.pair.by != SpritePair::ByRed && law.fade != SpriteFade::Between && law.fade != SpriteFade::BetweenFaded &&
                picks_frames(hints.frames, [&](float red) {
                    const float t[4] = {0.5f, 0.5f, 0.5f, 0.8f}, v[4] = {red, 0.5f, 0.5f, 0.9f};
                    float out[4];
                    return run(t, v, out) ? places : std::vector<float>{};
                }))
                std::copy_n(hints.frames, 2, law.frames);
            return drawn(law);
        };
        // `diffade` only makes it weaker. Many have it at 0, for a clip to raise: the rule is read at 1.
        if (float* weak = const_cast<float*>(value_of(g.psUniforms, pcb, "diffade"))) {
            const float own = weak[0];
            weak[0] = 1;
            const SpriteLaw full = read();
            weak[0] = 0.5f;
            const SpriteLaw half = full.known ? read() : full;
            weak[0] = own;
            const int colour = halved(most(full), most(half)), solid = halved(full.solid, half.solid);
            if (half.known && half.fade == full.fade && colour >= 0 && solid >= 0) {
                SpriteLaw law = full;
                law.weak_colour = colour == 1, law.weak_solid = solid == 1, law.weak = own;
                return law;
            }
        }
        return read();
    } catch (...) {}
    return {};
}

}  // namespace castlemist::extract
