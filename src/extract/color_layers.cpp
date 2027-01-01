/// @file
/// @brief find_color_layers: a material's colour layers, fitted to its own pixel shader.

#include "castlemist/extract/color_layers.h"

#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/dxbc_slice.hpp"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>

namespace castlemist::extract {

namespace {

using castlemist::dxbc::NodeKind;

constexpr int kEngineTexture = 33;   // AMAT sampler textureIndex from here on: the engine's own textures

float to_f(uint32_t b) { return std::bit_cast<float>(b); }
uint32_t to_b(float f) { return std::bit_cast<uint32_t>(f); }
float sat(float x) { return x > 0 ? (x < 1 ? x : 1.0f) : 0.0f; }

/// A repeatable number in 0.2 .. 0.8 for a value nothing else sets.
float some_number(uint32_t a, uint32_t b, uint32_t seed) {
    uint32_t h = a * 2654435761u ^ (b + 0x9e3779b9u) * 40503u ^ seed * 69069u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return 0.2f + 0.6f * static_cast<float>(h & 0xffff) / 65535.0f;
}

/// What the shader is given in one run.
struct Inputs {
    std::map<int, std::array<float, 4>> texel;   ///< by material texture index; the others are flat normals
    float normal[3] = {0.3f, -0.2f, -0.6f};      ///< every xyz the vertex shader hands on
    float fall[2] = {-2.0f, -1.0f};              ///< prjfall; so low that every direction counts as up
    float modelColor = 0.5f;
    float light = 0.6f;                          ///< the engine's textures and light values
    std::map<std::string, float> constant;       ///< a material constant (all four numbers); the others are 1
    uint32_t seed = 1;
};

/// The pixel shader as a calculator.
class Runner {
public:
    Runner(const castlemist::model::AmatShader& ps) : prog_(dxbc::decodeBgfx(ps.dxbc.data(), ps.dxbc.size(), &blob_)) {
        if (!prog_.ok || !prog_.complete) return;
        slice_ = std::make_unique<dxbc::Slice>(prog_);
        for (const auto& s : ps.samplers) textureOf_[s.textureSlot] = static_cast<int>(s.textureIndex);
        uint32_t target = 0;
        for (const auto& e : prog_.osgn)
            if (e.semantic == "SV_TARGET" || e.semantic == "SV_Target") { target = e.reg; break; }
        for (int c = 0; c < 3; ++c) {
            const auto it = slice_->outputs.find(target * 4 + static_cast<uint32_t>(c));
            if (it == slice_->outputs.end()) return;
            out_[static_cast<size_t>(c)] = it->second;
        }
        ok_ = true;
        for (int o : out_)
            for (int leaf : slice_->leaves(o)) {
                const dxbc::Node& n = slice_->nodes[static_cast<size_t>(leaf)];
                if (n.kind == NodeKind::Tex) {
                    const int t = texture(n.a);
                    if (t >= 0 && t < kEngineTexture) {
                        reads_.insert({t, static_cast<int>(n.b & 3)});
                        const std::string by = scale_of(n);
                        if (const auto [it, fresh] = scaled_.try_emplace(t, by); !fresh && it->second != by) moved_.insert(t);
                        for (size_t k = 0; by.empty() && k < n.coordCount && k < n.coords.size(); ++k)
                            for (int at : slice_->leaves(n.coords[k])) {
                                const dxbc::Node& x = slice_->nodes[static_cast<size_t>(at)];
                                uint32_t comp = 0;
                                const std::string* name = x.kind == NodeKind::CB ? uniform(x.b, &comp) : nullptr;
                                if (x.kind == NodeKind::Tex || (name && kind(*name) == Kind::Material)) moved_.insert(t);
                            }
                    }
                } else if (n.kind == NodeKind::CB) {
                    uint32_t comp = 0;
                    if (const std::string* name = uniform(n.b, &comp); name && kind(*name) == Kind::Material) constants_.insert(*name);
                }
            }
    }
    bool ok() const { return ok_; }
    /// The material constants that reach the colour (not shine, not the falloff).
    const std::set<std::string>& constants() const { return constants_; }
    /// Textures whose place the shader changes by a constant or by another texture.
    const std::set<int>& moved() const { return moved_; }
    /// The constant (its x) that multiplies @p t's UV, "" = none.
    std::string scaled(int t) const { const auto it = scaled_.find(t); return it == scaled_.end() ? "" : it->second; }
    /// (texture, channel) that reach the colour.
    const std::set<std::pair<int, int>>& reads() const { return reads_; }

    /// The red of the colour alone.
    float red(const Inputs& in) {
        in_ = &in;
        memo_.assign(slice_->nodes.size(), std::nullopt);
        return to_f(value(out_[0]));
    }
    std::array<float, 3> run(const Inputs& in) {
        in_ = &in;
        memo_.assign(slice_->nodes.size(), std::nullopt);
        std::array<float, 3> r{};
        for (size_t c = 0; c < 3; ++c) r[c] = to_f(value(out_[c]));
        return r;
    }

private:
    int texture(uint32_t slot) const {
        const auto it = textureOf_.find(slot);
        return it == textureOf_.end() ? -1 : it->second;
    }
    const std::string* uniform(uint32_t byteOff, uint32_t* comp) const {
        for (const auto& u : blob_.uniforms)
            if (u.type != 0 && static_cast<int>(byteOff) >= u.reg && static_cast<int>(byteOff) < u.reg + u.count * 16) {
                *comp = (byteOff - static_cast<uint32_t>(u.reg)) / 4;
                return &u.name;
            }
        return nullptr;
    }
    /// The constant a texture read multiplies its UV by: both coordinates input x (its x).
    std::string scale_of(const dxbc::Node& tex) const {
        std::string by;
        if (tex.coordCount != 2 || tex.coords.size() < 2) return by;
        for (size_t k = 0; k < 2; ++k) {
            const dxbc::Node& m = slice_->nodes[static_cast<size_t>(tex.coords[k])];
            if (m.kind != NodeKind::Op || m.op != dxbc::kMul || m.sat || m.kids.size() != 2) return {};
            const dxbc::Node *a = &slice_->nodes[static_cast<size_t>(m.kids[0])], *b = &slice_->nodes[static_cast<size_t>(m.kids[1])];
            if (a->kind == NodeKind::CB) std::swap(a, b);
            uint32_t comp = 0;
            const std::string* name = a->kind == NodeKind::In && b->kind == NodeKind::CB ? uniform(b->b, &comp) : nullptr;
            if (!name || comp != 0 || kind(*name) != Kind::Material || (k && by != *name)) return {};
            by = *name;
        }
        return by;
    }
    enum class Kind { Light, Shine, Material, Engine };
    static Kind kind(const std::string& n) {
        static const std::set<std::string> kEngine = {
            "CameraPosition", "ViewProjection", "World", "WorldView", "WorldViewProjection", "StencilId", "ScreenDims", "TexelOffset",
            "Time", "View", "DepthPeelPush", "SubmodelId", "ModelColor", "prjfall", "AlphaRef", "StippleDensity", "TimeOfDay"};
        if (castlemist::model::isShLightingUniform(n) || n == "LightBuffer" || n == "shSunColor" || n == "SunColor" || n == "AmbientColor") return Kind::Light;
        if (n.rfind("spec", 0) == 0 || n.rfind("env", 0) == 0 || n.rfind("rim", 0) == 0) return Kind::Shine;
        if (kEngine.count(n) || n.rfind("Fog", 0) == 0 || n.rfind("WorldTo", 0) == 0 || n.rfind("Light", 0) == 0 || n.rfind("Backlight", 0) == 0) return Kind::Engine;
        return Kind::Material;
    }
    uint32_t leaf(const dxbc::Node& n) const {
        switch (n.kind) {
        case NodeKind::Lit: return n.a;
        case NodeKind::Tex: {
            const int t = texture(n.a);
            // Reflections and the light buffer's shine are left out: they are not paint.
            if (t == 33 || (t == 34 && n.b == 3) || (t < 0 && n.a == 13)) return to_b(n.b == 3 && t != 34 ? 1.0f : 0.0f);
            if (t < 0 || t >= kEngineTexture) return to_b(in_->light);
            const auto it = in_->texel.find(t);
            if (it != in_->texel.end()) return to_b(it->second[n.b & 3]);
            static constexpr float kFlat[4] = {0.5f, 0.5f, 1.0f, 0.5f};
            return to_b(kFlat[n.b & 3]);
        }
        case NodeKind::CB: {
            uint32_t comp = 0;
            const std::string* name = uniform(n.b, &comp);
            if (!name) return to_b(some_number(n.a, n.b, in_->seed));
            if (*name == "ModelColor") return to_b(in_->modelColor);
            if (*name == "prjfall" && comp < 2) return to_b(in_->fall[comp]);
            switch (kind(*name)) {
            case Kind::Light: return to_b(in_->light);
            case Kind::Shine: return to_b(0.0f);
            case Kind::Material: {
                const auto it = in_->constant.find(*name);
                return to_b(it == in_->constant.end() ? 1.0f : it->second);
            }
            case Kind::Engine: break;
            }
            return to_b(some_number(n.a, n.b, in_->seed));
        }
        case NodeKind::In: {
            const dxbc::SigElement* e = prog_.inputSig(n.a, static_cast<int>(n.b));
            if (e && e->semantic.rfind("SV_", 0) == 0) return to_b(0.5f);
            return to_b(n.b < 3 ? in_->normal[n.b] : 0.25f);
        }
        default: return to_b(some_number(n.a, n.b, in_->seed + 7));
        }
    }
    uint32_t value(int id) {
        if (id < 0) return 0;
        auto& m = memo_[static_cast<size_t>(id)];
        if (m) return *m;
        m = 0;   // a loop back to itself reads 0
        const dxbc::Node& n = slice_->nodes[static_cast<size_t>(id)];
        uint32_t v = 0;
        if (n.kind == NodeKind::Phi) v = n.kids.size() == 3 ? value(value(n.kids[0]) != 0 ? n.kids[1] : n.kids[2]) : 0;
        else if (n.kind == NodeKind::Op) v = op(n);
        else v = leaf(n);
        memo_[static_cast<size_t>(id)] = v;
        return v;
    }
    uint32_t op(const dxbc::Node& n) {
        auto u = [&](size_t k) { return k < n.kids.size() ? value(n.kids[k]) : 0u; };
        auto f = [&](size_t k) { return to_f(u(k)); };
        auto i = [&](size_t k) { return static_cast<int32_t>(u(k)); };
        auto dot = [&](size_t c) { float s = 0; for (size_t k = 0; k < c; ++k) s += f(k) * f(k + c); return s; };
        auto flag = [](bool b) { return b ? 0xffffffffu : 0u; };
        float r = 0;
        switch (n.op) {
        case dxbc::kPseudoNeg: return u(0) ^ 0x80000000u;   // floats; the integer case below
        case dxbc::kPseudoAbs: return u(0) & 0x7fffffffu;
        case dxbc::kMov: r = f(0); if (!n.sat) return u(0); break;
        case dxbc::kMovc: if (!n.sat) return u(0) ? u(1) : u(2); r = u(0) ? f(1) : f(2); break;
        case dxbc::kAdd: r = f(0) + f(1); break;
        case dxbc::kMul: r = f(0) * f(1); break;
        case dxbc::kDiv: r = f(0) / f(1); break;
        case dxbc::kMad: r = f(0) * f(1) + f(2); break;
        case dxbc::kMin: r = std::fmin(f(0), f(1)); break;
        case dxbc::kMax: r = std::fmax(f(0), f(1)); break;
        case dxbc::kDp2: r = dot(2); break;
        case dxbc::kDp3: r = dot(3); break;
        case dxbc::kDp4: r = dot(4); break;
        case dxbc::kSqrt: r = std::sqrt(f(0)); break;
        case dxbc::kRsq: r = 1.0f / std::sqrt(f(0)); break;
        case dxbc::kRcp: r = 1.0f / f(0); break;
        case dxbc::kExp: r = std::exp2(f(0)); break;
        case dxbc::kLog: r = std::log2(f(0)); break;
        case dxbc::kFrc: r = f(0) - std::floor(f(0)); break;
        case dxbc::kRoundNe: r = std::nearbyint(f(0)); break;
        case dxbc::kRoundNi: r = std::floor(f(0)); break;
        case dxbc::kRoundPi: r = std::ceil(f(0)); break;
        case dxbc::kRoundZ: r = std::trunc(f(0)); break;
        case dxbc::kLt: return flag(f(0) < f(1));
        case dxbc::kGe: return flag(f(0) >= f(1));
        case dxbc::kEq: return flag(f(0) == f(1));
        case dxbc::kNe: return flag(f(0) != f(1));
        case dxbc::kAnd: return u(0) & u(1);
        case dxbc::kOr: return u(0) | u(1);
        case dxbc::kXor: return u(0) ^ u(1);
        case dxbc::kNot: return ~u(0);
        case dxbc::kIadd: return u(0) + u(1);
        case dxbc::kIne: return flag(u(0) != u(1));
        case dxbc::kIeq: return flag(u(0) == u(1));
        case dxbc::kIge: return flag(i(0) >= i(1));
        case dxbc::kIlt: return flag(i(0) < i(1));
        case dxbc::kImax: return static_cast<uint32_t>(std::max(i(0), i(1)));
        case dxbc::kImin: return static_cast<uint32_t>(std::min(i(0), i(1)));
        case dxbc::kIshl: return u(0) << (u(1) & 31);
        case dxbc::kItof: {
            // "itof -mask" (the sign function): the negation is an integer's
            if (!n.kids.empty()) {
                const dxbc::Node& k = slice_->nodes[static_cast<size_t>(n.kids[0])];
                if (k.kind == NodeKind::Op && k.op == dxbc::kPseudoNeg && !k.kids.empty())
                    return to_b(static_cast<float>(-static_cast<int32_t>(value(k.kids[0]))));
            }
            r = static_cast<float>(i(0));
            break;
        }
        case dxbc::kUtof: r = static_cast<float>(u(0)); break;
        case dxbc::kFtoi: return static_cast<uint32_t>(static_cast<int32_t>(std::clamp(f(0), -1e6f, 1e6f)));
        case dxbc::kFtou: return static_cast<uint32_t>(std::clamp(f(0), 0.0f, 1e6f));
        case dxbc::kSincos: r = std::sin(f(0)); break;
        case dxbc::kSincos | (1u << 16): r = std::cos(f(0)); break;
        default: return to_b(0.0f);   // derivatives and what no colour depends on
        }
        return to_b(n.sat ? sat(r) : r);
    }

    dxbc::BgfxBlob blob_;
    dxbc::Program prog_;
    std::unique_ptr<dxbc::Slice> slice_;
    std::map<uint32_t, int> textureOf_;
    std::array<int, 3> out_{-1, -1, -1};
    std::set<std::pair<int, int>> reads_;
    std::set<std::string> constants_;
    std::set<int> moved_;
    std::map<int, std::string> scaled_;
    std::vector<std::optional<uint32_t>> memo_;
    const Inputs* in_ = nullptr;
    bool ok_ = false;
};

constexpr LayerCurve kCurves[] = {LayerCurve::Twice, LayerCurve::Plain, LayerCurve::Inverse, LayerCurve::UpperHalf, LayerCurve::TwiceInverse};

float facing_weight(const Inputs& in) {
    const float len = std::sqrt(in.normal[0] * in.normal[0] + in.normal[1] * in.normal[1] + in.normal[2] * in.normal[2]);
    const float f = 0.5f - 0.5f * in.normal[2] / len;
    const float t = sat((f * f - in.fall[0]) / (in.fall[1] - in.fall[0]));
    return t * t * (3 - 2 * t);
}

float constant_of(const Inputs& in, const std::string& name) {
    if (name.empty()) return 1.0f;
    const auto it = in.constant.find(name);
    return it == in.constant.end() ? 1.0f : it->second;
}
float product(const LayerProduct& m, const Inputs& in) {
    return 1 + constant_of(in, m.fade) * (2 * in.texel.at(m.texture)[0] - 1);
}

struct Fit {
    Runner& ps;
    std::vector<int> textures;       ///< the material textures given made-up texels
    std::vector<int> colours;        ///< those laid over each other
    std::map<int, std::vector<LayerProduct>> times;
    std::map<int, std::vector<std::string>> tints;   ///< constants whose colour multiplies one
    float gain = 1;                  ///< what comes with a tint: the game's 2 x tint, or 1
    float total = 0;                 ///< shares(): the sum, 1 when the light is only the light buffer and nothing is left over
    bool lit = false;                ///< compare what the light adds, not the whole (a layer that also glows)

    Inputs base(uint32_t seed) const {
        Inputs in;
        in.seed = seed;
        return in;
    }
    /// How much the red of the result follows the red of @p t.
    float slope1(Inputs in, int t) {
        auto& x = in.texel[t];
        const float was = x[0];
        x[0] = 0.75f;
        const float hi = ps.red(in);
        x[0] = 0.25f;
        const float lo = ps.red(in);
        x[0] = was;
        return (hi - lo) * 2.0f;
    }
    float slope(const Inputs& in, int t) {
        if (!lit) return slope1(in, t);
        Inputs a = in, b = in;
        a.light = 0.8f;
        b.light = 0.3f;
        return slope1(a, t) - slope1(b, t);
    }
    /// The share of each colour texture in the result, without the times-2 textures.
    std::vector<float> shares(const Inputs& in) {
        std::vector<float> s;
        float sum = 0;
        for (int t : colours) {
            float d = slope(in, t);
            if (const auto it = times.find(t); it != times.end())
                for (const LayerProduct& m : it->second) d /= product(m, in);
            if (const auto it = tints.find(t); it != tints.end())
                for (const std::string& c : it->second) d /= gain * constant_of(in, c);
            s.push_back(d);
            sum += d;
        }
        total = sum / (lit ? 0.8f * 0.8f - 0.3f * 0.3f : in.light * in.light);
        for (float& x : s) x = std::fabs(sum) > 1e-7f ? x / sum : std::nanf("");
        return s;
    }
    Inputs texels(uint32_t seed) const {
        Inputs in = base(seed);
        for (int t : textures) {
            std::array<float, 4> v{};
            for (uint32_t c = 0; c < 4; ++c) v[c] = some_number(static_cast<uint32_t>(t) * 4 + c, 99, seed);
            in.texel[t] = v;
        }
        return in;
    }
};

float weight_of(const ColorLayerRule& r, const Inputs& in) {
    float w = r.facing ? facing_weight(in) : 1.0f;
    for (const LayerFactor& f : r.weight) w *= layer_curve(f.curve, in.texel.at(f.texture)[static_cast<size_t>(f.channel)]);
    for (const std::string& c : r.scale) w *= constant_of(in, c);
    return w;
}

bool same(float a, float b) { return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) < 2e-3f; }

}  // namespace

float layer_curve(LayerCurve c, float x) {
    switch (c) {
    case LayerCurve::Twice: return sat(2 * x);
    case LayerCurve::Plain: return x;
    case LayerCurve::Inverse: return 1 - x;
    case LayerCurve::UpperHalf: return sat(2 * x - 1);
    case LayerCurve::TwiceInverse: return sat(2 * (1 - x));
    }
    return 0;
}

const char* layer_curve_name(LayerCurve c) {
    switch (c) {
    case LayerCurve::Twice: return "2a";
    case LayerCurve::Plain: return "a";
    case LayerCurve::Inverse: return "1-a";
    case LayerCurve::UpperHalf: return "2a-1";
    case LayerCurve::TwiceInverse: return "2(1-a)";
    }
    return "?";
}

namespace {

ColorLayerRules fit_layers(const castlemist::model::AmatShader& shader) {
    ColorLayerRules out;
    try {
        Runner ps(shader);
        if (!ps.ok()) { out.why = "shader not decoded"; return out; }
        Fit fit{ps, {}, {}, {}};
        const auto moved = [](Inputs in, std::initializer_list<float> fall) { std::copy(fall.begin(), fall.end(), in.fall); return in; };
        for (const auto& [t, c] : ps.reads())
            if (fit.textures.empty() || fit.textures.back() != t) fit.textures.push_back(t);
        // A colour texture: its red moves the red of the result and not the green, in a straight line.
        std::vector<int> cand;
        const Inputs probes[] = {fit.texels(11), fit.texels(12), fit.texels(13), fit.texels(14)};
        for (int t : fit.textures) {
            bool moves = false, colour = true;
            for (const Inputs& p : probes) {
                std::array<float, 3> r[3];
                for (int k = 0; k < 3; ++k) {
                    Inputs in = p;
                    in.texel[t][0] = 0.2f + 0.3f * static_cast<float>(k);
                    r[k] = ps.run(in);
                }
                const float d = r[2][0] - r[0][0];
                if (std::fabs(d) > 1e-5f) moves = true;
                const float scale = std::max(std::fabs(d), 1e-4f);
                if (std::fabs(r[2][1] - r[0][1]) > 0.02f * scale || std::fabs(r[2][0] - 2 * r[1][0] + r[0][0]) > 0.02f * scale) colour = false;
            }
            if (moves && colour) cand.push_back(t);
        }
        if (cand.empty()) { out.why = "no colour texture"; return out; }
        // What the light does not change is a glow, not paint: left out when the rest is lit.
        for (int t : cand)
            for (const Inputs& p : probes) {
                fit.lit = true;
                if (std::fabs(fit.slope(p, t)) > 1e-5f) goto isLit;
            }
        fit.lit = false;
    isLit:
        if (fit.lit)
            std::erase_if(cand, [&](int t) {
                return std::none_of(std::begin(probes), std::end(probes), [&](const Inputs& p) { return std::fabs(fit.slope(p, t)) > 1e-5f; });
            });
        // Which of them multiply others: the pull of i grows with the red of j. (A product pulls the
        // other way round too: a dirt map's own pull follows every colour under it, but only in part
        // when there are two.)
        enum class Pull { None, All, Part };
        std::map<std::pair<int, int>, Pull> pull;   // (j, i)
        for (int j : cand)
            for (int i : cand) {
                if (i == j) continue;
                int all = 0, none = 0, seen = 0;
                for (const Inputs& p : probes) {
                    Inputs a = p, b = p;
                    a.texel[j][0] = 0.6f;
                    b.texel[j][0] = 0.3f;
                    const float x = fit.slope(a, i), y = fit.slope(b, i);
                    if (std::fabs(x) < 1e-5f && std::fabs(y) < 1e-5f) continue;
                    ++seen;
                    all += std::fabs(x - 2 * y) < 0.02f * std::fabs(x);
                    none += std::fabs(x - y) < 0.02f * std::fabs(x);
                }
                pull[{j, i}] = none == seen ? Pull::None : all == seen ? Pull::All : Pull::Part;
            }
        std::set<int> mods;
        for (int j : cand)
            for (int i : cand)
                // Both ways alike (one colour, one dirt map): the later texture is the dirt.
                if (i != j && pull[{j, i}] == Pull::All && (pull[{i, j}] == Pull::Part || (pull[{i, j}] == Pull::All && j > i))) mods.insert(j);
        for (int t : cand)
            if (!mods.count(t)) fit.colours.push_back(t);
        for (int i : fit.colours)
            for (int j : cand) {
                if (i == j || pull[{j, i}] == Pull::None) continue;
                if (pull[{j, i}] == Pull::Part || !mods.count(j)) { out.why = "a texture changes another in part"; return out; }
                fit.times[i].push_back({j, ""});
            }
        if (fit.colours.empty()) { out.why = "only products"; return out; }
        if (fit.colours.size() > 4) { out.why = "more than four layers"; return out; }

        // A product some constant can turn off: base x (1 + fade x (2 mod - 1)).
        for (auto& [i, list] : fit.times)
            for (LayerProduct& m : list) {
                auto depends = [&](const std::string& c, float at) {   // slope of i at a dark over a light texel of m
                    for (const Inputs& p : probes) {
                        Inputs a = p, b = p;
                        a.constant[c] = b.constant[c] = at;
                        a.texel[m.texture][0] = 0.8f;
                        b.texel[m.texture][0] = 0.2f;
                        const float x = fit.slope(a, i), y = fit.slope(b, i);
                        if (std::fabs(x) > 1e-4f && std::fabs(y) > 1e-4f) return x / y;   // else a layer hides it here
                    }
                    return -1.0f;
                };
                for (const std::string& c : ps.constants()) {
                    if (std::fabs(depends(c, 1.0f) - 4) > 0.05f || std::fabs(depends(c, 0.0f) - 1) > 0.02f) continue;
                    if (std::fabs(depends(c, 0.5f) - 1.3f / 0.7f) < 0.02f) m.fade = c;
                }
            }

        // A constant that is the colour of one of them: its pull halves with it, in every probe,
        // and no other colour gains by it (one that did would have the layer's weight in it).
        for (const std::string& c : ps.constants()) {
            std::vector<int> halves;
            bool other = false;
            for (int i : fit.colours) {
                int half = 0, same = 0, seen = 0;
                for (const Inputs& p : probes) {
                    Inputs b = p;
                    b.constant[c] = 0.5f;
                    const float x = fit.slope(p, i), y = fit.slope(b, i);
                    if (std::fabs(x) < 1e-5f && std::fabs(y) < 1e-5f) continue;
                    ++seen;
                    half += std::fabs(y - 0.5f * x) < 0.01f * std::fabs(x);
                    same += std::fabs(y - x) < 0.01f * std::fabs(x);
                }
                if (seen && half == seen) halves.push_back(i);
                else if (same != seen) other = true;
            }
            if (!other)
                for (int i : halves) fit.tints[i].push_back(c);
        }

        // Every value a weight can depend on.
        std::vector<std::pair<int, int>> leaves;
        for (const auto& [t, c] : ps.reads())
            if (!(c < 3 && (mods.count(t) || std::find(fit.colours.begin(), fit.colours.end(), t) != fit.colours.end()))) leaves.push_back({t, c});

        auto solve = [&]() -> bool {
            out.layers.clear();
            std::vector<size_t> left(fit.colours.size());
            for (size_t k = 0; k < left.size(); ++k) left[k] = k;
            std::vector<ColorLayerRule> top;   // from the top down
            while (left.size() > 1) {
                std::optional<ColorLayerRule> found;
                size_t which = 0;
                for (size_t li = left.size(); li-- > 0 && !found;) {   // the later texture first: it is usually on top
                    const size_t k = left[li];
                    // Normal maps flat: only what a weight is known to read keeps its made-up texels.
                    auto plain = [&](Inputs in, const ColorLayerRule& now) {
                        for (const auto& [t, c] : leaves) {
                            bool keep = std::any_of(now.weight.begin(), now.weight.end(), [&](const LayerFactor& f) { return f.texture == t && f.channel == c; });
                            for (const ColorLayerRule& r : top)
                                keep = keep || std::any_of(r.weight.begin(), r.weight.end(), [&](const LayerFactor& f) { return f.texture == t && f.channel == c; });
                            if (!keep) in.texel[t][static_cast<size_t>(c)] = c == 2 ? 1.0f : 0.5f;
                        }
                        return in;
                    };
                    // The layers already found on top are thinned out, or they would hide this one.
                    auto thin = [&](Inputs in, std::pair<int, int> not_this) {
                        for (const ColorLayerRule& r : top)
                            for (const LayerFactor& f : r.weight) {
                                if (std::pair{f.texture, f.channel} == not_this) continue;
                                const bool low = f.curve == LayerCurve::Twice || f.curve == LayerCurve::Plain;
                                in.texel[f.texture][static_cast<size_t>(f.channel)] = low ? 0.2f : f.curve == LayerCurve::UpperHalf ? 0.7f : 0.8f;
                            }
                        return in;
                    };
                    auto w = [&](const Inputs& in) {
                        float s = fit.shares(in)[k];
                        for (const ColorLayerRule& r : top) {
                            const float free = 1 - weight_of(r, in);
                            s = free > 0.02f ? s / free : std::nanf("");
                        }
                        return s;
                    };
                    ColorLayerRule rule;
                    rule.texture = fit.colours[k];
                    bool good = true;
                    for (const auto& [t, c] : leaves) {
                        bool follows = false;
                        std::set<LayerCurve> fits(std::begin(kCurves), std::end(kCurves));
                        for (uint32_t seed : {31u, 32u, 33u, 34u}) {
                            float v[5];
                            static constexpr float kAt[5] = {0.1f, 0.3f, 0.45f, 0.7f, 0.9f};
                            for (int q : {0, 4, 1, 2, 3}) {
                                // The ends alike: most values are no part of this weight.
                                if (q == 1 && std::isfinite(v[0]) && std::isfinite(v[4]) && std::fabs(v[0] - v[4]) < 1e-3f) { v[1] = v[2] = v[3] = v[0]; break; }
                                Inputs in = thin(fit.texels(seed), {t, c});
                                in.texel[t][static_cast<size_t>(c)] = kAt[q];
                                v[q] = w(in);
                            }
                            float top5 = -1e9f, low5 = 1e9f;   // no number where the layers above hide this one
                            for (float x : v)
                                if (std::isfinite(x)) { top5 = std::max(top5, x); low5 = std::min(low5, x); }
                            if (top5 - low5 < 3e-3f) continue;
                            follows = true;
                            for (auto it = fits.begin(); it != fits.end();) {
                                float cmax = 0;
                                for (int q = 0; q < 5; ++q)
                                    if (std::isfinite(v[q])) cmax = std::max(cmax, layer_curve(*it, kAt[q]));
                                bool okc = cmax > 0;
                                for (int q = 0; q < 5; ++q) okc = okc && (!std::isfinite(v[q]) || std::fabs(v[q] / top5 - layer_curve(*it, kAt[q]) / cmax) < 6e-3f);
                                it = okc ? std::next(it) : fits.erase(it);
                            }
                        }
                        if (!follows) continue;
                        if (fits.empty()) { good = false; break; }
                        rule.weight.push_back({t, c, *fits.begin()});
                    }
                    if (!good) continue;
                    // Facing: the weight changes with the normal alone.
                    for (uint32_t seed : {21u, 22u}) {
                        Inputs a = moved(thin(plain(fit.texels(seed), rule), {-1, -1}), {0.2f, 0.7f}), b = a;
                        a.normal[2] = -0.9f;
                        b.normal[2] = 0.1f;
                        const float x = w(a), y = w(b);
                        if (std::isfinite(x) && std::isfinite(y) && std::fabs(x - y) > 5e-3f) rule.facing = true;
                    }
                    // Constants: 1 so far. One that scales the weight is part of the rule.
                    for (const std::string& c : ps.constants()) {
                        Inputs a = thin(plain(fit.texels(23), rule), {-1, -1}), b = a;
                        b.constant[c] = 0.5f;
                        const float x = w(a), y = w(b);
                        if (!std::isfinite(x) || !std::isfinite(y) || std::fabs(x - y) < 2e-3f) continue;
                        if (std::fabs(y - 0.5f * x) < 2e-3f) rule.scale.push_back(c);
                        else good = false;
                    }
                    if (!good || (rule.weight.empty() && !rule.facing) || rule.weight.size() > 3) continue;
                    // Values it was not fitted on.
                    int checked = 0;
                    for (uint32_t seed = 101; seed < 125 && good; ++seed) {
                        Inputs in = moved(plain(fit.texels(seed), rule), {0.1f, 0.8f});
                        in.normal[0] = some_number(1, 2, seed) - 0.5f;
                        in.normal[1] = some_number(3, 4, seed) - 0.5f;
                        in.normal[2] = 1.5f * (0.4f - some_number(5, 6, seed));
                        if (seed % 3 == 0)
                            for (const LayerFactor& f : rule.weight) {
                                float& x = in.texel[f.texture][static_cast<size_t>(f.channel)];
                                x = std::min(1.0f, x * 1.25f);
                            }
                        if (seed % 2) in = thin(in, {-1, -1});
                        for (const std::string& c : rule.scale) in.constant[c] = some_number(7, 8, seed);
                        const float x = w(in);
                        if (!std::isfinite(x)) continue;
                        good = same(x, weight_of(rule, in));
                        ++checked;
                    }
                    if (!good || checked < 8) continue;
                    found = std::move(rule);
                    which = li;
                }
                if (!found) return false;
                top.push_back(std::move(*found));
                left.erase(left.begin() + static_cast<std::ptrdiff_t>(which));
            }
            ColorLayerRule bottom;
            bottom.texture = fit.colours[left[0]];
            out.layers.push_back(std::move(bottom));
            for (size_t k = top.size(); k-- > 0;) out.layers.push_back(std::move(top[k]));
            return true;
        };
        bool solved = false;
        for (float gain : {2.0f, 1.0f}) {
            fit.gain = gain;
            for (int k = 0; k < 2 && !solved; ++k) {
                solved = solve();
                if (!solved) fit.lit = !fit.lit;
            }
            if (solved || fit.tints.empty()) break;
        }
        if (!solved) { out.layers.clear(); out.why = "the weight fits no known form"; return out; }
        // The whole, with other constants: every colour's pull must stay what the layers say.
        for (uint32_t seed = 201; seed < 207; ++seed) {
            Inputs a = fit.texels(seed), b = a;
            for (const std::string& c : ps.constants()) b.constant[c] = 0.3f + 0.6f * some_number(static_cast<uint32_t>(c.size()), static_cast<uint32_t>(c[0] * 31 + c.back()), seed);
            const std::vector<float> x = fit.shares(a), y = fit.shares(b);
            float over = 1, ratio = 0;
            for (size_t n = out.layers.size(); n-- > 0;) {   // from the top: what shows of each
                const ColorLayerRule& r = out.layers[n];
                const size_t k = static_cast<size_t>(std::find(fit.colours.begin(), fit.colours.end(), r.texture) - fit.colours.begin());
                const float was = fit.slope(a, r.texture), now = fit.slope(b, r.texture);
                if (std::fabs(was) < 1e-4f || std::fabs(now) < 1e-4f || !(x[k] > 0.02f) || !(y[k] > 0.02f)) continue;
                float expect = y[k] / x[k];
                if (const auto it = fit.times.find(r.texture); it != fit.times.end())
                    for (const LayerProduct& m : it->second) expect *= product(m, b) / product(m, a);
                if (const auto it = fit.tints.find(r.texture); it != fit.tints.end())
                    for (const std::string& c : it->second) expect *= constant_of(b, c);
                const float light = now / was / expect;   // the same for every colour, and 1
                if (ratio == 0) ratio = light;
                if (std::fabs(light - ratio) > 0.02f * ratio || std::fabs(light - 1) > 0.02f) over = 0;
            }
            if (over == 0) { out.layers.clear(); out.why = "a constant changes the colours another way"; return out; }
        }
        for (const ColorLayerRule& r : out.layers) {
            bool moved = ps.moved().count(r.texture) > 0;
            for (const LayerFactor& f : r.weight) moved = moved || ps.moved().count(f.texture);
            if (const auto it = fit.times.find(r.texture); it != fit.times.end())
                for (const LayerProduct& m : it->second) moved = moved || ps.moved().count(m.texture);
            if (moved) { out.layers.clear(); out.why = "a texture is moved"; return out; }
        }
        // The 2 of a tint is read off beside a colour without one, or off the whole sum.
        if (fit.tints.size() == fit.colours.size()) {
            bool read = false;
            for (float gain : {2.0f, 1.0f}) {
                if (read) break;
                fit.gain = gain;
                read = true;
                for (uint32_t seed = 301; seed < 304; ++seed) {
                    fit.shares(fit.texels(seed));
                    read = read && std::fabs(fit.total - 1) < 0.01f;
                }
            }
            if (!read) { out.layers.clear(); out.why = "how strong the tint is cannot be read"; return out; }
        }
        for (int t : fit.textures)
            if (const std::string by = ps.scaled(t); !by.empty()) out.uvScale[t] = by;
        for (ColorLayerRule& r : out.layers) {
            if (const auto it = fit.times.find(r.texture); it != fit.times.end()) r.times = it->second;
            if (const auto it = fit.tints.find(r.texture); it != fit.tints.end()) { r.tints = it->second; r.gain = std::pow(fit.gain, static_cast<float>(r.tints.size())); }
            for (uint32_t seed : {41u, 42u, 43u}) {
                Inputs a = fit.texels(seed), b = a;
                a.modelColor = 0.8f;
                b.modelColor = 0.4f;
                const float x = fit.slope1(a, r.texture), y = fit.slope1(b, r.texture);
                if (std::fabs(x) > 1e-5f && std::fabs(x - y) > 0.3f * std::fabs(x)) r.modelColor = true;
            }
        }
        // The 2 of the products: at 0.5 they must leave the sum as a layer without them has it.
        for (const ColorLayerRule& r : out.layers)
            if (r.times.empty() != out.layers.front().times.empty()) out.factorTwo = true;
    } catch (...) {
        out.layers.clear();
        out.why = "failed";
    }
    return out;
}

}  // namespace

ColorLayerRules find_color_layers(const castlemist::model::AmatSet& set, int psIdx) {
    if (psIdx < 0 || static_cast<size_t>(psIdx) >= set.shaders.size()) {
        ColorLayerRules none;
        none.why = "no colour shader";
        return none;
    }
    // Many material files hold the very same shader: each is worked out once.
    const castlemist::model::AmatShader& shader = set.shaders[static_cast<size_t>(psIdx)];
    uint64_t key = dxbc::fnv1a64(shader.dxbc);
    for (const auto& b : shader.samplers) key = (key ^ (b.textureSlot * 64u + b.textureIndex + 1)) * 1099511628211ull;
    static std::mutex mutex;
    static std::map<uint64_t, std::shared_ptr<const ColorLayerRules>> known;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (const auto it = known.find(key); it != known.end()) return *it->second;
    }
    auto made = std::make_shared<const ColorLayerRules>(fit_layers(shader));
    const std::lock_guard<std::mutex> lock(mutex);
    return *known.emplace(key, std::move(made)).first->second;
}

}  // namespace castlemist::extract
