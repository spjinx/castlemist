/// @file
/// @brief See-through surfaces baked with the game's own shaders (see_through.h).

#include "castlemist/extract/see_through.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/native/gw2model_types.hpp"
#include "dxbc_run_wide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace castlemist::extract {
namespace {

namespace dx = castlemist::dxbc;
using Vec4 = std::array<float, 4>;

constexpr int kMaxSide = 2048, kMinSide = 64;   // the atlas is 2048
constexpr float kEyeDistance = 60.0f, kFarEyeDistance = 10000.0f;
constexpr float kFarDepth = 1.0e6f;   // nothing behind the model, as the Shader look has it
/// Where the Shader look and Game 1:1 stand a model, as the game stands its own preview: this far up
/// (z points down). At 0 is the sea, and AMAT 543769's holograms fade out within 24 units of it.
constexpr float kAboveSea = -10000.0f, kAlsoAboveSea = -7321.0f;
/// The angle a surface is seen from, and how much it counts: a rim that only shows from the side
/// is neither lost nor drawn as if it always showed. A preview choice, not the game's.
struct View { float tilt, turn, weight; };
constexpr View kViews[] = {{0.35f, 0.6f, 0.3f}, {0.85f, 2.4f, 0.4f}, {1.15f, 4.6f, 0.3f}};
constexpr View kOneView[] = {{0.35f, 0.6f, 1.0f}};
/// bake_lit(): the light a character stands in in Game 1:1 (kEngineUniforms there), without its
/// colours. In that light the skin's own shader shows its texture as it is, so a pattern comes out as
/// bright beside it as there. The sun and the back light stand as they do on average over the body,
/// and turn with the views, so the bumps do not show them from one side.
constexpr float kFromAllSides = 0.66f, kSun = 1.0f, kBackLight = 1.5f;
constexpr float kSunTilt = 0.95f, kBackTilt = 1.318f;   // the cosines: 0.58 and 0.25

/// How bake() draws. The defaults: a see-through surface.
struct How {
    bool solid = false;   ///< bake_lit(): whatever comes out is the answer, on UV set `uv`, `side` texels wide
    bool dark = false;    ///< with no light at all
    uint32_t uv = 0;
    int side = 0;
    float eye = kEyeDistance;   ///< how far off it is seen from
    bool sunny = false;         ///< in the light of bake_lit()
    std::vector<uint8_t>* covered = nullptr;
    bool* turns = nullptr;   ///< the views do not show the same colours
};

/// The colour factors of a bgfx state word.
struct Blend { int src = 0, dst = 0, equation = 0; };
Blend blend_of(uint64_t state) { return {int((state >> 12) & 0xf), int((state >> 16) & 0xf), int((state >> 28) & 7)}; }

enum class Mix { None, Alpha, Premultiplied, Screen, Add, AddAlpha };
/// How the blend mixes the shader's colour c and alpha a with what is behind it.
Mix mix_of(const Blend& b) {
    if (b.equation) return Mix::None;
    if (b.src == 5 && b.dst == 6) return Mix::Alpha;           // c a + (1 - a) behind
    if (b.src == 2 && b.dst == 6) return Mix::Premultiplied;   // c + (1 - a) behind
    if (b.src == 2 && b.dst == 4) return Mix::Screen;          // c + (1 - c) behind
    if (b.src == 2 && b.dst == 2) return Mix::Add;
    if (b.src == 5 && b.dst == 2) return Mix::AddAlpha;
    return Mix::None;
}

/// One stage ready to run: its constant buffer, and where each named input and output is.
struct Stage {
    ShaderRun run;
    std::vector<float> cb;
    int eye = -1;   ///< float index of CameraPosition
    std::vector<int> suns, backs;   ///< and of the directions to the sun and the back light, where they are
    std::vector<int> up, down;      ///< and of the heights the matrices move the model to, and back from
    bool ok() const { return run.ok() && fits; }

    /// Stands the model at height @p z. What the shaders see of it from the camera stays as it is.
    void stand(float z) {
        for (int i : up) cb[size_t(i)] = z;
        for (int i : down) cb[size_t(i)] = -z;
    }

    Stage(const std::vector<uint8_t>& code, const std::vector<GameShaderUniform>& uniforms, const std::vector<GameConstOverride>& own,
          bool dark = false, bool sunny = false)
        : run(dx::decode(code)) {
        size_t floats = 0;
        for (const auto& u : uniforms) if (u.type && u.byteOff >= 0) floats = std::max(floats, size_t(u.byteOff) / 4 + size_t(std::max(u.vec4s, 1)) * 4);
        for (const auto& c : own) floats = std::max(floats, size_t(std::max(c.byteOff, 0)) / 4 + 4);
        fits = floats <= 4096 * 4;   // Direct3D's largest constant buffer
        if (!fits) return;
        cb.assign(floats, 0.0f);
        for (const auto& u : uniforms) if (u.type && u.byteOff >= 0 && !(dark && u.name.rfind("sh", 0) == 0)) fill(u, sunny && !dark);
        for (const auto& c : own) if (c.byteOff >= 0) std::copy_n(c.value, 4, &cb[size_t(c.byteOff) / 4]);
    }

private:
    bool fits = true;

    /// What the client sets, for a white light from all sides, no sun, no fog and no shadow: the
    /// colour that comes out is the surface's own. The rest is as game_base_uniforms (render) has it.
    /// @p sunny: the light of bake_lit(), for shaders that make more of a sun than of an even light.
    void fill(const GameShaderUniform& u, bool sunny) {
        static const std::map<std::string, Vec4> kValues = {
            {"shRed", {0, 0, 0, 1}}, {"shGreen", {0, 0, 0, 1}}, {"shBlue", {0, 0, 0, 1}},
            {"shSun", {0, 0, 1, 0}}, {"shSunData", {0, 0, 1, 0}}, {"BacklightDirection", {0, 0, 1, 0}},
            {"LightBuffer", {0.25f, 1, 1.0f / 128, 128}}, {"CharLightCurve", {0, 0.5f, 1, 0}},
            {"fxclr", {1, 1, 1, 1}}, {"fadedif", {1, 1, 1, 1}}, {"AlphaRef", {0.25f, 0.25f, 0.25f, 0.25f}},
            {"ScreenDims", {1.0f / 1024, 1.0f / 1024, 1024, 1024}}, {"Time", {1, 1, 1, 1}}, {"ModelColor", {1, 1, 1, 1}}};
        float* at = &cb[size_t(u.byteOff) / 4];
        if (u.name == "World" || u.name == "View" || u.name == "WorldView" || u.name == "ViewProjection" || u.name == "WorldViewProjection") {
            for (int i = 0; i < std::min(u.vec4s, 4); ++i) at[i * 5] = 1.0f;
            if (u.vec4s >= 3 && u.name == "World") up.push_back(u.byteOff / 4 + 11);
            if (u.vec4s >= 3 && (u.name == "View" || u.name == "ViewProjection")) down.push_back(u.byteOff / 4 + 11);
        } else if (u.name.rfind("TexTransform", 0) == 0 && !u.name.empty()) {
            at[u.name.back() == 'B' ? 1 : 0] = 1.0f;
        } else if (const auto it = kValues.find(u.name); it != kValues.end()) {
            std::copy_n(it->second.data(), 4, at);
        }
        if (u.name == "CameraPosition") {
            eye = u.byteOff / 4;
            at[3] = 1.0f;
        }
        if (!sunny) return;
        if (u.name == "shRed" || u.name == "shGreen" || u.name == "shBlue") at[3] = kFromAllSides;
        else if (u.name == "shSunColor") std::fill_n(at, 3, kSun);
        else if (u.name == "BacklightColor") std::fill_n(at, 3, kBackLight);
        else if (u.name == "BacklightDirection") backs.push_back(u.byteOff / 4);
        else if (u.name == "shSun" || u.name == "shSunData") suns.push_back(u.byteOff / 4);
    }
};

/// Which parts of an atlas picture were read: 64 x 64 blocks. Written by all the threads.
struct Blocks {
    static constexpr int kSide = 64;
    std::vector<std::atomic<uint8_t>> on = std::vector<std::atomic<uint8_t>>(size_t(kSide) * kSide);
};

/// The texture behind one register of the pixel shader.
struct Slot {
    const ModelTextureCPU* tex = nullptr;
    Vec4 flat{0, 0, 0, 0};
    bool scene = false;
    bool swatch = false;   ///< one point of the atlas: grey where nothing is painted there, not black
    bool ramp = false;   ///< read by an angle, not a UV: its two ends do not run into each other
    Blocks* read = nullptr;   ///< notes what is read of it
    std::vector<uint8_t> column, line;   ///< the block of each texel, with `read`
};

/// std::floor of a number between -1e6 and 1e6 (and not a call).
inline float floor_of(float x) {
    const float t = float(int(x));
    return t > x ? t - 1.0f : t;
}

void read_texture(const Slot& s, const float* at, float* out, float scene) {
    if (s.scene) {   // alpha 0: the client keeps a stencil id there, and 0 is none
        out[0] = out[1] = out[2] = scene;
        out[3] = 0.0f;
        return;
    }
    if (!s.tex) {
        std::copy_n(s.flat.data(), 4, out);
        return;
    }
    const int w = s.tex->width, h = s.tex->height;
    const auto place = [&](float t, int n, int& lo, int& hi, float& f) {
        if (!(std::fabs(t) < 1.0e6f)) t = 0.0f;
        const bool inside = s.ramp && t >= 0.0f && t <= 1.0f;
        const float x = (inside ? t : t - floor_of(t)) * float(n) - 0.5f, fl = floor_of(x);
        f = x - fl;
        lo = int(fl);   // -1 to n - 1
        hi = lo + 1;
        if (lo < 0) lo = inside ? 0 : n - 1;
        if (hi >= n) hi = inside ? n - 1 : 0;
    };
    int x0, x1, y0, y1;
    float fx, fy;
    place(at[0], w, x0, x1, fx);
    place(at[1], h, y0, y1, fy);
    const uint8_t* px = s.tex->rgba.data();
    if (s.read)
        for (int y : {y0, y1})
            for (int x : {x0, x1})
                if (auto& b = s.read->on[size_t(s.line[size_t(y)]) * Blocks::kSide + s.column[size_t(x)]]; !b.load(std::memory_order_relaxed))
                    b.store(1, std::memory_order_relaxed);
    const auto texel = [&](int x, int y) { return px + (size_t(y) * size_t(w) + size_t(x)) * 4; };
    const uint8_t *a = texel(x0, y0), *b = texel(x1, y0), *c = texel(x0, y1), *d = texel(x1, y1);
    const auto load = [](const uint8_t* p) {
        int32_t v;
        std::memcpy(&v, p, 4);
        const __m128i zero = _mm_setzero_si128();
        return _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(v), zero), zero));
    };
    const auto mix = [](__m128 p, __m128 q, float f) { return _mm_add_ps(_mm_mul_ps(p, _mm_set1_ps(1 - f)), _mm_mul_ps(q, _mm_set1_ps(f))); };
    _mm_storeu_ps(out, _mm_div_ps(mix(mix(load(a), load(b), fx), mix(load(c), load(d), fx), fy), _mm_set1_ps(255.0f)));
    if (s.swatch && out[0] + out[1] + out[2] + out[3] <= 0.0f) out[0] = out[1] = out[2] = 0.5f, out[3] = 1.0f;
}

bool has_pixels(const ModelTextureCPU& t) {
    return t.width > 0 && t.height > 0 && t.rgba.size() >= size_t(t.width) * size_t(t.height) * 4;
}

/// A register of the pixel shader and the vertex shader output that feeds it.
struct Link { uint32_t from = 0, to = 0; };

const float* uv_of(const GVertex& v, uint32_t set) { return set == 0 ? &v.u : v.uv1[std::min(set, 7u) - 1]; }

void vertex_inputs(const dx::Program& vs, const GVertex& v, std::vector<Reg4>& in) {
    for (const dx::SigElement& e : vs.isgn) {
        if (e.reg >= in.size()) continue;
        Reg4 r{};
        r.f[3] = 1.0f;
        if (e.semantic == "POSITION") std::copy_n(&v.px, 3, r.f);
        else if (e.semantic == "NORMAL") std::copy_n(&v.nx, 3, r.f);
        else if (e.semantic == "TANGENT") std::copy_n(&v.tx, 3, r.f);
        else if (e.semantic == "BINORMAL" || e.semantic == "BITANGENT") std::copy_n(&v.bx, 3, r.f);
        else if (e.semantic == "TEXCOORD") std::copy_n(uv_of(v, e.semanticIndex), 2, r.f);
        else if (e.semantic == "BLENDINDICES") r = Reg4{};
        else if (e.semantic == "BLENDWEIGHT") r.f[0] = 1.0f, r.f[3] = 0.0f;
        else if (e.semantic == "COLOR") for (int k = 0; k < 4; ++k) r.f[k] = float(v.col[k]) / 255.0f;
        // Two elements can share a register, each with its own components.
        for (int k = 0, from = 0; k < 4; ++k)
            if ((e.mask >> k) & 1) in[e.reg].u[k] = r.u[from++];
    }
}

/// A texel's place on the model: up to two triangles that show it.
struct Hit { uint32_t tri = UINT32_MAX; float b = 0, c = 0; };

struct Tri { std::array<uint32_t, 3> v; };

/// Runs @p f(texel x, texel y, b, c) for every texel centre of a @p w x @p h picture that UV set
/// @p set of the triangle covers, wrapped into the picture. Only the rows from @p top to before @p end.
template <class F>
void each_texel(const std::vector<GVertex>& vs, const Tri& t, uint32_t set, int w, int h, int top, int end, const F& f) {
    float x[3], y[3];
    for (size_t k = 0; k < 3; ++k) {
        const float* uv = uv_of(vs[t.v[k]], set);
        x[k] = uv[0] * float(w);
        y[k] = uv[1] * float(h);
        if (!(std::fabs(x[k]) < 1.0e6f && std::fabs(y[k]) < 1.0e6f)) return;
    }
    const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (std::fabs(area) < 1e-8f) return;
    const auto [lx, hx] = std::minmax({x[0], x[1], x[2]});
    const auto [ly, hy] = std::minmax({y[0], y[1], y[2]});
    // A triangle that repeats the picture many times shows the same texels again.
    const int x0 = int(std::floor(lx)), y0 = int(std::floor(ly));
    const int x1 = std::min(int(std::ceil(hx)), x0 + 2 * w), y1 = std::min(int(std::ceil(hy)), y0 + 2 * h);
    // How b and c, and 1 - b - c, change along a row. The test below decides: a row only starts and ends
    // near where they pass 0, by more texels than rounding can be off.
    const double across[3] = {(double(y[2]) - y[0]) / area, (double(y[0]) - y[1]) / area, (double(y[1]) - y[2]) / area};
    const double size = double(x1 - x0) * double(y1 - y0) * 1e-6 / std::fabs(double(area));
    for (int py = y0; py < y1; ++py) {
        const int line = ((py % h) + h) % h;
        if (line < top || line >= end) continue;
        const float cy = float(py) + 0.5f - y[0];
        const double b0 = -double(cy) * (double(x[2]) - x[0]) / area, c0 = double(cy) * (double(x[1]) - x[0]) / area;
        const double start[3] = {b0, c0, 1.0 - b0 - c0};
        double from = x0, to = x1;
        for (int k = 0; k < 3; ++k) {
            if (across[k] == 0.0) continue;
            const double at = (-2e-4 - start[k]) / across[k] + x[0], spare = 2.0 + size / std::fabs(across[k]);
            if (across[k] > 0) from = std::max(from, at - spare);
            else to = std::min(to, at + spare);
        }
        if (!(from < to)) continue;
        for (int px = int(from), last = int(std::ceil(to)); px < last; ++px) {
            const float cx = float(px) + 0.5f - x[0];
            const float b = (cx * (y[2] - y[0]) - cy * (x[2] - x[0])) / area, c = (cy * (x[1] - x[0]) - cx * (y[1] - y[0])) / area;
            if (b < -1e-4f || c < -1e-4f || b + c > 1.0001f) continue;
            f(((px % w) + w) % w, line, b, c);
        }
    }
}

/// How much of the picture two or more triangles share, of what they cover: 0 is a clean layout.
float overlap(const std::vector<GVertex>& vs, const std::vector<Tri>& tris, uint32_t set) {
    constexpr int n = 128;
    std::vector<uint8_t> hits(size_t(n) * n, 0);
    size_t all = 0, shared = 0;
    for (const Tri& t : tris)
        each_texel(vs, t, set, n, n, 0, n, [&](int x, int y, float b, float c) {
            // Edges belong to both neighbours: only the inside counts.
            if (b < 0.02f || c < 0.02f || b + c > 0.98f) return;
            uint8_t& h = hits[size_t(y) * n + size_t(x)];
            if (h == 0) ++all;
            else if (h == 1) ++shared;
            if (h < 2) ++h;
        });
    return all ? float(shared) / float(all) : 1.0f;
}

/// Why the threads end early: one found the shader bad, or nobody wants the result any more.
struct Halt {
    const StopFn& stop;
    std::atomic<bool> bad{false};
    bool now() const { return bad.load(std::memory_order_relaxed) || (stop && stop()); }
};

/// Runs @p f for 0 to @p n - 1 on several threads, until @p halt. One that throws (no memory) is bad.
template <class F>
void in_parallel(int n, Halt& halt, const F& f) {
    const int threads = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16);
    std::atomic<int> next{0};
    const auto work = [&] {
        try {
            for (int i; !halt.now() && (i = next.fetch_add(1)) < n;) f(i);
        } catch (...) {
            halt.bad = true;
        }
    };
    std::vector<std::thread> pool;
    try {
        for (int i = 1; i < threads && i < n; ++i) pool.emplace_back(work);
    } catch (...) {}   // with the threads there are
    work();
    for (std::thread& t : pool) t.join();
}

/// Texels no triangle covers take the mean of their covered neighbours, @p times texels out:
/// filtering at the edge of an island reads the surface, not nothing.
void grow(std::vector<float>& px, std::vector<uint8_t>& on, int w, int h, int times, Halt& halt) {
    for (int step = 0; step < times; ++step) {
        const std::vector<uint8_t> was = on;   // only texels it has are read, only others written
        in_parallel(h, halt, [&](int y) {
            const uint8_t* rows[3];
            for (int dy = 0; dy < 3; ++dy) rows[dy] = &was[size_t((y + dy - 1 + h) % h) * size_t(w)];
            if (std::memchr(rows[1], 0, size_t(w)) == nullptr) return;
            for (int x = 0; x < w; ++x) {
                if (rows[1][x]) continue;
                const int cols[3] = {x ? x - 1 : w - 1, x, x + 1 < w ? x + 1 : 0};
                float sum[4] = {};
                int n = 0;
                for (const uint8_t* row : rows)
                    for (int cx : cols) {
                        if (!row[cx]) continue;
                        const size_t j = size_t(row - was.data()) + size_t(cx);
                        for (size_t k = 0; k < 4; ++k) sum[k] += px[j * 4 + k];
                        ++n;
                    }
                if (!n) continue;
                const size_t i = size_t(y) * size_t(w) + size_t(x);
                for (size_t k = 0; k < 4; ++k) px[i * 4 + k] = sum[k] / float(n);
                on[i] = 1;
            }
        });
    }
}

/// What a surface puts on the screen: its light, and how much of what is behind it stays.
struct Seen { float add[3] = {0, 0, 0}, through[3] = {0, 0, 0}; };

Seen mixed(Mix mix, bool blended, const float* dark, const float* bright, bool discarded) {
    Seen s;
    if (discarded) {
        std::fill_n(s.through, 3, 1.0f);
        return s;
    }
    const auto fin = [](float v) { return v == v ? std::clamp(v, 0.0f, 4.0f) : 0.0f; };
    const float a = blended ? std::min(fin(dark[3]), 1.0f) : 1.0f;
    for (int k = 0; k < 3; ++k) {
        // The scene behind it that the shader itself draws, read with a black scene and a white one.
        const float c = std::min(fin(dark[k]), 1.0f), scene = std::clamp(fin(bright[k]) - fin(dark[k]), 0.0f, 1.0f);
        switch (blended ? mix : Mix::None) {
        case Mix::Alpha: s.add[k] = c * a; s.through[k] = 1 - a + a * scene; break;
        case Mix::Premultiplied: s.add[k] = c; s.through[k] = std::min(1 - a + scene, 1.0f); break;
        case Mix::Screen: s.add[k] = c; s.through[k] = 1 - c; break;
        case Mix::Add: s.add[k] = c; s.through[k] = 1; break;
        case Mix::AddAlpha: s.add[k] = c * a; s.through[k] = 1; break;
        case Mix::None: s.add[k] = c; s.through[k] = scene; break;
        }
    }
    return s;
}

/// @p s as one colour and one opacity, (colour x a) + (1 - a) x behind. Light a surface adds
/// without covering anything (a glow) covers as much as it is bright.
void to_alpha(Mix mix, bool blended, const Seen& s, float* rgba) {
    const float light = std::max({s.add[0], s.add[1], s.add[2]});
    const bool adds = blended && (mix == Mix::Screen || mix == Mix::Add || mix == Mix::AddAlpha);
    const float clear = adds ? 1.0f : std::min({s.through[0], s.through[1], s.through[2]});
    const float a = std::clamp(std::max(1.0f - clear, light), 0.0f, 1.0f);
    rgba[3] = a;
    // Coloured glass lets some colours through more than others. One opacity can not say that: the
    // least of the three is the opacity, and the rest is added as over a dark grey.
    for (int k = 0; k < 3; ++k) {
        const float tint = adds ? 0.0f : 0.06f * (s.through[k] - clear);
        rgba[k] = a > 1.0f / 512 ? std::clamp((s.add[k] + tint) / a, 0.0f, 1.0f) : 0.0f;
    }
}

/// The runtime atlas a sampler reads: 1 its colours, 2 its normals, 0 a file or an engine texture. `dyedot` names no
/// file: it is the atlas, read at the point its constant gives.
int atlas_page(const GameSamplerCPU& s) { return s.atlas ? s.atlas : !s.engineRole && !s.fileId && s.role == "dyedot" ? 1 : 0; }

/// @p read: notes what is read of the atlas's two pictures, or null.
bool bake(const ModelPreview& model, size_t at, const ModelMaterialCPU& mat, const ModelTextureCPU* atlasDiffuse,
          const ModelTextureCPU* atlasNormal, const StopFn& stop, Blocks* read, Surface& out, const How& how = {}) {
    const GameMaterial& g = *mat.seeThrough;
    const Blend blend = blend_of(g.renderState);
    const bool blended = blend.src || blend.dst;
    const Mix mix = mix_of(blend);
    Stage vs(g.vsDXBC, g.vsUniforms, g.vsConsts, how.dark, how.solid || how.sunny), ps(g.psDXBC, g.psUniforms, g.psConsts, how.dark, how.solid || how.sunny);
    if (!vs.ok() || !ps.ok()) return false;

    // The textures. Only a shader that reads by angle or place needs the model under it.
    std::vector<Slot> slots(32);
    std::set<uint32_t> sets;
    bool by_place = false, scene = false, atlas = false;
    int side = kMinSide;
    for (const RecipeSampler& r : g.recipe->samplers) {
        if (r.slot < 0 || size_t(r.slot) >= slots.size()) continue;
        Slot& s = slots[size_t(r.slot)];
        const GameSamplerCPU* bound = nullptr;
        for (const GameSamplerCPU& c : g.samplers) if (c.slot == r.slot) bound = &c;
        if (!bound) return false;
        if (bound->engineRole || (bound->global && !bound->fileId && !atlas_page(*bound))) {
            s.scene = r.global == "global36" || bound->engineRole == 36;
            scene |= s.scene;
            if (r.global == "sceneDepth") s.flat = {kFarDepth, kFarDepth, kFarDepth, kFarDepth};
            else if (r.global == "shadow") s.flat = {1, 1, 1, 1};
            else if (r.global == "lightBuffer") s.flat = how.dark ? Vec4{0, 0, 0, 0} : Vec4{1, 1, 1, 0};
            else if (!s.scene) s.flat = {0, 0, 0, 1};   // some divide by a reflection's alpha
            continue;   // no reflection: the environment cube is black
        }
        const int page = atlas_page(*bound);
        const auto is_file = [&](int i) { return i >= 0 && size_t(i) < model.textures.size() && model.textures[size_t(i)].fileId == bound->fileId; };
        if (page) {
            s.tex = page == 1 ? atlasDiffuse : atlasNormal;
            if (!s.tex && page == 1) return false;
            if (!s.tex) s.flat = {0.5f, 0.5f, 1, 0.5f};
            s.swatch = page == 1 && bound->role == "dyedot";
            if (read && s.tex) {
                s.read = read + (page == 1 ? 0 : 1);
                for (int i = 0; i < s.tex->width; ++i) s.column.push_back(uint8_t(int64_t(i) * Blocks::kSide / s.tex->width));
                for (int i = 0; i < s.tex->height; ++i) s.line.push_back(uint8_t(int64_t(i) * Blocks::kSide / s.tex->height));
            }
            atlas = true;
        } else {
            int t = bound->gameTex;
            for (size_t i = 0; i < model.textures.size() && !is_file(t); ++i) t = int(i);   // merged into another model: by its file
            if (!is_file(t)) return false;
            s.tex = &model.textures[size_t(t)];
        }
        if (s.tex && !has_pixels(*s.tex)) return false;
        s.ramp = r.coordFromPosition && r.uvSets.empty();
        by_place |= r.coordFromPosition || r.coordUnknown;
        if (!s.tex) continue;
        for (int u : r.uvSets) sets.insert(uint32_t(std::clamp(u, 0, 7)));
        if (!s.ramp) side = std::max({side, s.tex->width, s.tex->height});
    }
    side = std::min(how.solid ? how.side : side, kMaxSide);

    // The model's triangles, or a square that is the whole picture where one UV set is all it takes.
    std::vector<GVertex> verts;
    std::vector<Tri> tris;
    uint32_t set = mat.diffuseTex >= 0 ? mat.diffuseUv : 0;
    // A piece covers a small part of the atlas: only that is worked out.
    if (sets.size() == 1 && !by_place && !atlas && !g.recipe->inputs.vertexColor && !how.solid) {
        set = *sets.begin();
        for (int k = 0; k < 4; ++k) {
            GVertex v{};
            v.nz = v.tx = v.by = 1.0f;
            const float u = float(k & 1), w = float(k >> 1);
            v.u = u, v.v = w;
            for (auto& o : v.uv1) o[0] = u, o[1] = w;
            verts.push_back(v);
        }
        tris = {{{0, 1, 2}}, {{1, 3, 2}}};
    } else {
        for (const ModelMeshCPU& m : model.meshes) {
            if (m.materialIndex != at) continue;
            const uint32_t base = uint32_t(verts.size());
            verts.insert(verts.end(), m.vertices.begin(), m.vertices.end());
            for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
                if (std::max({m.indices[i], m.indices[i + 1], m.indices[i + 2]}) < m.vertices.size())
                    tris.push_back({{base + m.indices[i], base + m.indices[i + 1], base + m.indices[i + 2]}});
        }
        if (tris.empty()) return false;
        if (how.solid) {
            set = how.uv;
            sets.clear();
        }
        sets.insert(set);
        float best = overlap(verts, tris, set);
        for (uint32_t s : sets) {
            const float o = s == set ? best : overlap(verts, tris, s);
            if (o + 0.1f < best) best = o, set = s;
        }
    }

    // The vertex shader once per vertex and view.
    bool turned = by_place || how.solid || how.sunny;
    const View* views = turned ? kViews : kOneView;
    size_t nviews = turned ? std::size(kViews) : 1;
    // The lights over a point with this normal, tangent and bitangent, to both sides of the eye of view w.
    struct Angle {
        float c, s, across, along;
        Angle(float tilt, float turn) : c(std::cos(tilt)), s(std::sin(tilt)), across(std::cos(turn)), along(std::sin(turn)) {}
    };
    std::vector<std::array<Angle, 3>> angles;   // by view: the eye, the sun, the back light
    const auto set_angles = [&] {
        angles.clear();
        for (size_t w = 0; w < nviews; ++w)
            angles.push_back({Angle(views[w].tilt, views[w].turn), Angle(kSunTilt, views[w].turn + 1.57f), Angle(kBackTilt, views[w].turn - 1.57f)});
    };
    set_angles();
    // @p put(at, v): float @p at of the constant buffer.
    const auto shine = [&](const Stage& stage, const auto& put, size_t w, const float* n, const float* t, const float* b) {
        const auto aim = [&](const std::vector<int>& to, const Angle& a) {
            for (int at_ : to)
                for (size_t k = 0; k < 3; ++k) put(size_t(at_) + k, a.c * n[k] + a.s * a.across * t[k] + a.s * a.along * b[k]);
        };
        aim(stage.suns, angles[w][1]);
        aim(stage.backs, angles[w][2]);
    };
    std::vector<Link> links;
    for (const dx::SigElement& in : ps.run.program().isgn)
        for (const dx::SigElement& o : vs.run.program().osgn)
            if (o.semantic == in.semantic && o.semanticIndex == in.semanticIndex && in.reg < 32 && o.reg < 32 && in.semantic.rfind("SV_", 0) != 0) {
                const bool have = std::any_of(links.begin(), links.end(), [&](const Link& l) { return l.to == in.reg; });
                if (!have) links.push_back({o.reg, in.reg});
            }
    const size_t row = links.size();
    // The vertex shader's answer for vertex v from view w, for the pixel shader, with the model at height z.
    const auto shade = [&](ShaderRun::State& st, std::vector<float>& cb, const GVertex& v, size_t w, float z, Reg4* to) {
        if (vs.eye >= 0) {
            const float s = std::sin(views[w].tilt), c = std::cos(views[w].tilt);
            const float t = s * std::cos(views[w].turn), b = s * std::sin(views[w].turn);
            cb[size_t(vs.eye)] = v.px + how.eye * (c * v.nx + t * v.tx + b * v.bx);
            cb[size_t(vs.eye) + 1] = v.py + how.eye * (c * v.ny + t * v.ty + b * v.by);
            cb[size_t(vs.eye) + 2] = v.pz + how.eye * (c * v.nz + t * v.tz + b * v.bz) + z;
        }
        vertex_inputs(vs.run.program(), v, st.in);
        shine(vs, [&](size_t at_, float f) { cb[at_] = f; }, w, &v.nx, &v.tx, &v.bx);
        if (!vs.run.run(st, cb, [](uint32_t, const float*, float* o) { std::fill_n(o, 4, 0.0f); })) return false;
        for (size_t l = 0; l < row; ++l) to[l] = st.out[links[l].from];
        return true;
    };
    uint32_t target = 0;
    for (const dx::SigElement& e : ps.run.program().osgn)
        if ((e.semantic == "SV_TARGET" || e.semantic == "SV_Target") && e.semanticIndex == 0) target = e.reg;
    if (target >= 32) return false;
    const bool placed = ps.eye >= 0 || !ps.suns.empty() || !ps.backs.empty();
    // What the pixel shader reads at a point of triangle t, from view w, with the model at height z:
    // @p in(register, component, value), @p put(at, value) as shine() has it. @p corner: shade() of the three.
    const auto set_up = [&](const Tri& t, float b, float c, size_t w, float z, const Reg4* const* corner, const auto& in, const auto& put) {
        const float bary[3] = {1 - b - c, b, c};
        for (size_t i = 0; i < row; ++i)
            for (int k = 0; k < 4; ++k) in(links[i].to, k, bary[0] * corner[0][i].f[k] + bary[1] * corner[1][i].f[k] + bary[2] * corner[2][i].f[k]);
        if (!placed) return;
        // The same eye for the pixel: over the point's own place.
        float p[3] = {}, n[3] = {}, ta[3] = {}, bi[3] = {};
        for (size_t v = 0; v < 3; ++v) {
            const GVertex& gv = verts[t.v[v]];
            for (size_t k = 0; k < 3; ++k) {
                p[k] += bary[v] * (&gv.px)[k]; n[k] += bary[v] * (&gv.nx)[k];
                ta[k] += bary[v] * (&gv.tx)[k]; bi[k] += bary[v] * (&gv.bx)[k];
            }
        }
        shine(ps, put, w, n, ta, bi);
        const Angle& a = angles[w][0];
        for (size_t k = 0; ps.eye >= 0 && k < 3; ++k)
            put(size_t(ps.eye) + k, p[k] + how.eye * (a.c * n[k] + a.s * a.across * ta[k] + a.s * a.along * bi[k]) + (k == 2 ? z : 0.0f));
    };
    // The inputs that are the same for every pixel.
    const auto system_inputs = [&](const auto& in) {
        for (const dx::SigElement& e : ps.run.program().isgn) {
            if (e.reg >= 32 || e.semantic.rfind("SV_", 0) != 0) continue;
            Reg4 v{{512.5f, 512.5f, 0.5f, 1.0f}};
            if (e.semantic == "SV_IsFrontFace") v = Reg4{}, v.u[0] = UINT32_MAX;
            for (int k = 0; k < 4; ++k) in(e.reg, k, v.f[k]);
        }
    };

    // Whether the surface fades at the sea: at height 0 it does not look as it does high above it, where the
    // height is all the same. Asked at a few points. One that only takes a pattern from its place is not that.
    const auto fades_at_sea = [&] {
        if (how.solid || (vs.up.empty() && ps.up.empty())) return false;
        constexpr size_t kAsked = 128;
        std::vector<Seen> seen[3];
        const float heights[3] = {0.0f, kAboveSea, kAlsoAboveSea};
        for (size_t h = 0; h < 3; ++h) {
            vs.stand(heights[h]);
            ps.stand(heights[h]);
            ShaderRun::State vst = vs.run.make_state(), pst = ps.run.make_state();
            std::vector<float> vcb = vs.cb, pcb = ps.cb;
            std::vector<Reg4> made(3 * row);
            const Reg4* const corner[3] = {made.data(), made.data() + row, made.data() + 2 * row};
            const auto in = [&](uint32_t reg, int k, float v) { pst.in[reg].f[k] = v; };
            for (size_t i = 0; i < kAsked; ++i) {
                const Tri& t = tris[i * tris.size() / kAsked];
                float b = std::fmod(0.5f + 0.7549f * float(i), 1.0f), c = std::fmod(0.5f + 0.5698f * float(i), 1.0f);
                if (b + c > 1) b = 1 - b, c = 1 - c;
                for (size_t k = 0; k < 3; ++k)
                    if (!shade(vst, vcb, verts[t.v[k]], i % nviews, heights[h], made.data() + k * row)) return false;
                system_inputs(in);
                set_up(t, b, c, i % nviews, heights[h], corner, in, [&](size_t at_, float v) { pcb[at_] = v; });
                if (!ps.run.run(pst, pcb, [&](uint32_t slot, const float* uv, float* o) {
                        if (slot < slots.size()) read_texture(slots[slot], uv, o, 0.0f);
                    }))
                    return false;
                seen[h].push_back(mixed(mix, blended, pst.out[target].f, pst.out[target].f, pst.discarded));
            }
        }
        const auto apart = [](const Seen& a, const Seen& b) {
            float d = 0;
            for (size_t k = 0; k < 3; ++k) d = std::max({d, std::fabs(a.add[k] - b.add[k]), std::fabs(a.through[k] - b.through[k])});
            return d > 0.02f;
        };
        bool fades = false;
        for (size_t i = 0; i < kAsked; ++i) {
            if (apart(seen[1][i], seen[2][i])) return false;
            fades |= apart(seen[0][i], seen[1][i]);
        }
        return fades;
    };
    const float height = fades_at_sea() ? kAboveSea : 0.0f;
    if (height != 0.0f && !turned) {   // the holograms have a rim too, which only shows from the side
        turned = true;
        views = kViews;
        nviews = std::size(kViews);
        set_angles();
    }
    vs.stand(height);
    ps.stand(height);

    std::vector<Reg4> shaded(verts.size() * nviews * row);
    Halt halt{stop};
    constexpr int kChunk = 512;
    in_parallel(int((verts.size() + kChunk - 1) / kChunk), halt, [&](int chunk) {
        ShaderRun::State st = vs.run.make_state();
        std::vector<float> cb = vs.cb;
        for (size_t i = size_t(chunk) * kChunk; i < std::min(verts.size(), size_t(chunk + 1) * kChunk); ++i)
            for (size_t w = 0; w < nviews; ++w) {
                if (!shade(st, cb, verts[i], w, height, &shaded[(i * nviews + w) * row])) halt.bad = true;
                if (halt.bad.load(std::memory_order_relaxed)) return;
            }
    });
    if (halt.now()) return false;

    int w = side, h = side;
    std::vector<std::array<Hit, 2>> hits(size_t(w) * size_t(h));
    constexpr int kBand = 32;   // rows: every thread goes through the triangles in the same order
    in_parallel((h + kBand - 1) / kBand, halt, [&](int band) {
        for (size_t t = 0; t < tris.size() && !(t % 256 == 0 && halt.now()); ++t)
            each_texel(verts, tris[t], set, w, h, band * kBand, (band + 1) * kBand, [&](int x, int y, float b, float c) {
                auto& at_ = hits[size_t(y) * size_t(w) + size_t(x)];
                if (at_[0].tri == UINT32_MAX) at_[0] = {uint32_t(t), b, c};
                else if (at_[1].tri == UINT32_MAX && at_[0].tri != t) at_[1] = {uint32_t(t), b, c};
            });
    });
    if (halt.now()) return false;
    // A mesh whose UVs are one point (glass that reads no picture at all): one colour, the mean over
    // its triangles.
    const bool one_colour = std::all_of(hits.begin(), hits.end(), [](const auto& t) { return t[0].tri == UINT32_MAX; });
    if (one_colour && how.solid) return false;
    if (one_colour) {
        w = h = 32;
        hits.assign(size_t(w) * size_t(h), {});
        for (size_t i = 0; i < hits.size(); ++i) hits[i][0] = {uint32_t(i * tris.size() / hits.size()), 1.0f / 3, 1.0f / 3};
    }

    std::vector<float> px(hits.size() * 4, 0.0f);
    std::vector<uint8_t> on(hits.size(), 0);
    std::atomic<size_t> turning{0}, shown{0};
    const WideRun wide(ps.run, ps.cb.size());
    constexpr int kLanes = WideRun::kLanes;
    /// One look at a texel: which triangle, where on it, from which view.
    struct Look { int x; const Hit* hit; size_t view; Seen seen; };
    const auto look_at = [&](const Look& l, const auto& in, const auto& put) {
        const Tri& t = tris[l.hit->tri];
        const Reg4* corner[3];
        for (size_t c = 0; c < 3; ++c) corner[c] = shaded.data() + (size_t(t.v[c]) * nviews + l.view) * row;
        set_up(t, l.hit->b, l.hit->c, l.view, height, corner, in, put);
    };
    const int passes = scene ? 2 : 1;   // with a black scene behind it, and a white one
    in_parallel(h, halt, [&](int y) {
        std::vector<Look> looks;
        for (int x = 0; x < w; ++x)
            for (const Hit& hit : hits[size_t(y) * size_t(w) + size_t(x)]) {
                // From many sides one of the triangles says enough, at half the work.
                if (hit.tri == UINT32_MAX || (nviews > 1 && !looks.empty() && looks.back().x == x)) continue;
                for (size_t v = 0; v < nviews; ++v) looks.push_back({x, &hit, v, {}});
            }
        if (looks.empty()) return;
        if (wide.ok()) {
            WideRun::State st = wide.make_state(ps.cb);
            system_inputs([&](uint32_t reg, int k, float v) { std::fill_n(st.in(reg).c[k].f, kLanes, v); });
            for (size_t from = 0; from < looks.size(); from += kLanes) {
                if (halt.now()) return;
                const int n = int(std::min(looks.size() - from, size_t(kLanes)));
                for (int i = 0; i < kLanes; ++i)   // the lanes left over do the first one's work again
                    look_at(looks[from + size_t(i < n ? i : 0)], [&](uint32_t reg, int k, float v) { st.in(reg).c[k].f[i] = v; },
                           [&](size_t at_, float v) { wide.set_constant(st, at_, i, v); });
                float drawn[2][kLanes][4];
                for (int behind = 0; behind < passes; ++behind) {
                    wide.run(st, [&](uint32_t slot, const float* u, const float* v, const uint32_t* lanes, WideRun::Row& o) {
                        const Slot none;
                        const Slot& s = slot < slots.size() ? slots[slot] : none;
                        const int every = s.scene || !s.tex ? 1 : kLanes;   // one answer for all
                        for (int i = 0; i < every; ++i) {
                            if (every > 1 && lanes && !lanes[i]) continue;
                            const float place[2] = {u[i], v[i]};
                            float c[4];
                            read_texture(s, place, c, float(behind));
                            for (int k = 0; k < 4; ++k) std::fill_n(o.c[k].f + i, every > 1 ? 1 : kLanes, c[k]);
                        }
                    });
                    for (int i = 0; i < n; ++i)
                        for (int k = 0; k < 4; ++k) drawn[behind][i][k] = st.out(target).c[k].f[i];
                }
                for (int i = 0; i < n; ++i)
                    looks[from + size_t(i)].seen = mixed(mix, blended, drawn[0][i], drawn[passes - 1][i], st.discarded.u[i] != 0);
            }
        } else {
            ShaderRun::State st = ps.run.make_state();
            std::vector<float> cb = ps.cb;
            system_inputs([&](uint32_t reg, int k, float v) { st.in[reg].f[k] = v; });
            for (size_t j = 0; j < looks.size(); ++j) {
                if (halt.bad.load(std::memory_order_relaxed) || (j % 64 == 0 && halt.now())) return;
                Look& l = looks[j];
                look_at(l, [&](uint32_t reg, int k, float v) { st.in[reg].f[k] = v; }, [&](size_t at_, float v) { cb[at_] = v; });
                float drawn[2][4] = {};
                for (int behind = 0; behind < passes; ++behind) {
                    if (!ps.run.run(st, cb, [&](uint32_t slot, const float* c, float* o) {
                            if (slot < slots.size()) read_texture(slots[slot], c, o, float(behind));
                        }))
                        halt.bad = true;
                    std::copy_n(st.out[target].f, 4, drawn[behind]);
                }
                l.seen = mixed(mix, blended, drawn[0], drawn[passes - 1], st.discarded);
            }
        }
        size_t turned = 0, all = 0;
        for (size_t j = 0; j < looks.size();) {
            const int x = looks[j].x;
            Seen sum;
            float total = 0, least[3] = {9, 9, 9}, most[3] = {0, 0, 0};
            for (; j < looks.size() && looks[j].x == x; ++j) {
                const Seen& seen = looks[j].seen;
                const float weight = views[looks[j].view].weight;
                for (int k = 0; k < 3; ++k) {
                    sum.add[k] += weight * seen.add[k];
                    sum.through[k] += weight * seen.through[k];
                    least[k] = std::min(least[k], seen.add[k]);
                    most[k] = std::max(most[k], seen.add[k]);
                }
                total += weight;
            }
            for (int k = 0; k < 3; ++k) sum.add[k] /= total, sum.through[k] /= total;
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            to_alpha(mix, blended, sum, &px[i * 4]);
            on[i] = 1;
            ++all;
            turned += most[0] - least[0] > 0.1f || most[1] - least[1] > 0.1f || most[2] - least[2] > 0.1f;
        }
        shown.fetch_add(all, std::memory_order_relaxed);
        turning.fetch_add(turned, std::memory_order_relaxed);
    });
    if (halt.now()) return false;
    if (one_colour) {
        float sum[4] = {};
        for (size_t i = 0; i < on.size(); ++i)
            for (size_t k = 0; k < 4; ++k) sum[k] += px[i * 4 + k] * (k < 3 ? px[i * 4 + 3] : 1.0f);
        for (size_t i = 0; i < on.size(); ++i)
            for (size_t k = 0; k < 4; ++k) px[i * 4 + k] = k == 3 ? sum[3] / float(on.size()) : sum[3] > 0 ? sum[k] / sum[3] : 0.0f;
    }

    // Lit, solid with holes, and nothing in between: a cut-out (hair, foliage), which stays one. So
    // does a surface that is solid all over. One without light (an energy, a flame) is no hair, and
    // its texture is not its colour.
    size_t covered = 0, solid = 0, between = 0;
    for (size_t i = 0; i < on.size(); ++i) {
        if (!on[i]) continue;
        ++covered;
        const float a = px[i * 4 + 3];
        solid += a >= 0.85f;
        between += a > 0.1f && a < 0.85f;
    }
    if (!covered) return false;
    const bool adds = blended && (mix == Mix::Screen || mix == Mix::Add || mix == Mix::AddAlpha);
    const bool lit = !mat.recipe || mat.recipe->lighting.lit;
    if (!adds && lit && solid && between * 50 < covered && !how.solid) return false;
    if (how.covered) *how.covered = on;
    if (how.turns) *how.turns = turning * 20 > shown;

    grow(px, on, w, h, 4, halt);
    if (halt.now()) return false;
    out.uv = uint8_t(set);
    out.tex.width = w;
    out.tex.height = h;
    out.tex.fmt = "baked see-through";
    out.tex.channels = "RGBA";
    out.tex.rgba.resize(px.size());
    for (size_t i = 0; i < px.size(); ++i) {   // to the nearest, a half up
        const float v = std::clamp(px[i], 0.0f, 1.0f) * 255.0f;
        const int n = int(v);
        out.tex.rgba[i] = uint8_t(n + (v - float(n) >= 0.5f));
    }
    return true;
}

/// Nothing of it can be made out.
bool is_empty(const ModelTextureCPU& t) {
    for (size_t i = 3; i < t.rgba.size(); i += 4) if (t.rgba[i] >= 8) return false;
    return true;
}

/// bake() of a see-through surface. One that is empty in an even light from near by is looked at from far off, and
/// then in the sun as well: far rocks and haze show only from there (AMAT 189639, 288244), and the light that plays
/// on a sea bed (87345) is the sun's colour and nothing else.
bool bake_shown(const ModelPreview& model, size_t at, const ModelMaterialCPU& mat, const ModelTextureCPU* atlasDiffuse,
                const ModelTextureCPU* atlasNormal, const StopFn& stop, Blocks* read, Surface& out) {
    if (!bake(model, at, mat, atlasDiffuse, atlasNormal, stop, read, out)) return false;
    const auto asks = [&](const char* name) {
        const auto is = [&](const GameShaderUniform& u) { return u.type && u.name == name; };
        return std::ranges::any_of(mat.seeThrough->vsUniforms, is) || std::ranges::any_of(mat.seeThrough->psUniforms, is);
    };
    How how;
    how.eye = kFarEyeDistance;
    for (bool sunny : {false, true}) {
        if (!is_empty(out.tex)) break;
        if (sunny ? !asks("shSunColor") && !asks("BacklightColor") : !asks("CameraPosition")) continue;   // the same again
        how.sunny = sunny;
        Surface again;
        if (!bake(model, at, mat, atlasDiffuse, atlasNormal, stop, read, again, how) || is_empty(again.tex)) continue;
        out.uv = again.uv;
        out.tex = std::move(again.tex);
    }
    return true;
}

/// 64 bits that tell two runs of bytes apart.
void mix_in(uint64_t& h, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (; n; ) {
        uint64_t v = 0;
        const size_t k = std::min<size_t>(n, 8);
        std::memcpy(&v, p, k);
        h = (h ^ v ^ n) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 32;
        p += k, n -= k;
    }
}

/// All a bake takes from the meshes and the material's own fields. Not the bones: another skeleton moves those.
uint64_t shape_of(const ModelPreview& model, size_t at, const ModelMaterialCPU& mat) {
    uint64_t h = mat.diffuseTex >= 0 ? 1 + uint64_t(mat.diffuseUv) : 0;
    for (const ModelMeshCPU& m : model.meshes) {
        if (m.materialIndex != at) continue;
        for (const GVertex& v : m.vertices) {
            mix_in(h, &v, offsetof(GVertex, bidx));
            mix_in(h, v.col, sizeof v.col);
        }
        mix_in(h, m.indices.data(), m.indices.size() * sizeof m.indices[0]);
    }
    return h;
}

/// The blocks @p on of a picture.
uint64_t picture_of(const ModelTextureCPU* t, const std::vector<uint8_t>& on) {
    if (!t) return 0;
    uint64_t h = uint64_t(t->width) << 32 | uint32_t(t->height);
    if (!has_pixels(*t)) return h;
    const auto edge = [](int i, int n) { return size_t((int64_t(i) * n + Blocks::kSide - 1) / Blocks::kSide); };
    for (size_t b = 0; b < on.size(); ++b) {
        if (!on[b]) continue;
        const int bx = int(b % Blocks::kSide), by = int(b / Blocks::kSide);
        const size_t x0 = edge(bx, t->width), x1 = edge(bx + 1, t->width);
        for (size_t y = edge(by, t->height); y < edge(by + 1, t->height); ++y)
            mix_in(h, &t->rgba[(y * size_t(t->width) + x0) * 4], (x1 - x0) * 4);
    }
    return h;
}

}  // namespace

struct SurfaceCache::Impl {
    struct Entry {
        std::shared_ptr<const GameMaterial> shaders;   // held, so that its address is no other's
        uint64_t shape = 0;
        std::vector<uint8_t> read[2];
        uint64_t picture[2] = {};
        Surface made;
        unsigned used = 0;
    };
    std::vector<Entry> entries;
    unsigned build = 0;
    size_t hits = 0;
};
SurfaceCache::SurfaceCache() : impl_(std::make_unique<Impl>()) {}
SurfaceCache::~SurfaceCache() = default;
size_t SurfaceCache::hits() const { return impl_->hits; }
void SurfaceCache::next_build() { ++impl_->build; }
void SurfaceCache::drop_unused() {
    std::erase_if(impl_->entries, [now = impl_->build](const Impl::Entry& e) { return e.used + 2 <= now; });
}

namespace {

Surface make_surface(const ModelPreview& model, size_t at, const ModelMaterialCPU& mat, const ModelTextureCPU* atlasDiffuse,
                     const ModelTextureCPU* atlasNormal, const StopFn& stop, SurfaceCache* cache) {
    Surface out;
    out.material = uint32_t(at);
    if (!mat.seeThrough) return out;
    // A constant or a transform a clip moves has no one value to bake.
    for (const auto& clip : model.animClipConsts)
        for (const auto& c : clip)
            if (c.materialId == mat.materialId) return out;
    try {
        if (!cache) {
            out.ok = bake_shown(model, at, mat, atlasDiffuse, atlasNormal, stop, nullptr, out);
            return out;
        }
        SurfaceCache::Impl& c = cache->impl();
        SurfaceCache::Impl::Entry e;
        e.shaders = mat.seeThrough;
        e.shape = shape_of(model, at, mat);
        for (auto& old : c.entries) {
            if (old.shaders != e.shaders || old.shape != e.shape || old.picture[0] != picture_of(atlasDiffuse, old.read[0]) ||
                old.picture[1] != picture_of(atlasNormal, old.read[1]))
                continue;
            old.used = c.build;
            ++c.hits;
            out = old.made;
            out.material = uint32_t(at);
            return out;
        }
        Blocks read[2];
        out.ok = bake_shown(model, at, mat, atlasDiffuse, atlasNormal, stop, read, out);
        if (stop && stop()) return out;   // given up, maybe: not its answer
        for (int k = 0; k < 2; ++k) {
            e.read[k].assign(read[k].on.begin(), read[k].on.end());
            e.picture[k] = picture_of(k ? atlasNormal : atlasDiffuse, e.read[k]);
        }
        e.made = out;
        e.used = c.build;
        c.entries.push_back(std::move(e));
    } catch (const std::exception&) {
        out.ok = false;   // no memory: as a material that has none
    }
    return out;
}

}  // namespace

bool is_see_through(const GameMaterial& g) {
    if (!g.ok && g.psDXBC.empty()) return false;
    if (!g.recipe || !g.recipe->decoded) return false;
    const Blend b = blend_of(g.renderState);
    if (b.src || b.dst) return mix_of(b) != Mix::None;
    return samples_scene(*g.recipe);
}

void put_surface(ModelPreview& model, Surface&& s) {
    if (s.material >= model.materials.size()) return;
    ModelMaterialCPU& mat = model.materials[s.material];
    if (!s.ok) {
        mat.surfaceTex = -1;
        return;
    }
    if (mat.surfaceTex >= 0 && size_t(mat.surfaceTex) < model.textures.size()) {
        model.textures[size_t(mat.surfaceTex)] = std::move(s.tex);
    } else {
        mat.surfaceTex = int(model.textures.size());
        model.textures.push_back(std::move(s.tex));
    }
    mat.surfaceUv = s.uv;
}

bool bake_surface(ModelPreview& model, size_t at, const ModelTextureCPU* atlasDiffuse, const ModelTextureCPU* atlasNormal,
                  const StopFn& stop, SurfaceCache* cache) {
    if (at >= model.materials.size()) return false;
    put_surface(model, make_surface(model, at, model.materials[at], atlasDiffuse, atlasNormal, stop, cache));
    return model.materials[at].surfaceTex >= 0;
}

bool surface_moves(const ModelPreview& model, const ModelMaterialCPU& mat) {
    if (!mat.seeThrough) return false;
    if (material_has_clip_anims(model.animClipUvs, model.animClipConsts, mat.materialId, mat.uvAnimBindings)) return true;
    for (const ModelTexTransformCPU& t : mat.texTransforms) if (t.scroll[0] != 0 || t.scroll[1] != 0) return true;
    for (const auto* list : {&mat.seeThrough->vsUniforms, &mat.seeThrough->psUniforms})
        for (const GameShaderUniform& u : *list) if (u.type && u.name == "Time") return true;
    return false;
}

Surface surface_at(const ModelPreview& model, size_t at, int clip, float seconds, const StopFn& stop) {
    Surface out;
    out.material = uint32_t(at);
    if (at >= model.materials.size() || !model.materials[at].seeThrough) return out;
    ModelMaterialCPU mat = model.materials[at];
    GameMaterial g = *mat.seeThrough;
    ClipMaterialFrame frame;
    eval_clip_material(model.animClipUvs, model.animClipConsts, rest_clip_index(model.animClips), clip, seconds, mat.materialId, mat.uvAnimBindings, frame);

    float moved[kClipUvSets][2] = {};
    uint32_t scrolled = 0;   // the first entry of a UV set counts, as in the views
    for (const ModelTexTransformCPU& t : mat.texTransforms) {
        if (t.uvIndex >= kClipUvSets || (scrolled >> t.uvIndex & 1u) || (t.scroll[0] == 0 && t.scroll[1] == 0)) continue;
        scrolled |= 1u << t.uvIndex;
        for (int k = 0; k < 2; ++k) moved[t.uvIndex][k] = t.scroll[k] * seconds - std::floor(t.scroll[k] * seconds);
    }
    for (int n = 0; n < kClipUvSets; ++n)
        for (int k = 0; k < 2; ++k) moved[n][k] += frame.uvOffset[n][k];

    const auto set = [&](const std::vector<GameShaderUniform>& uniforms, std::vector<GameConstOverride>& consts) {
        for (const GameShaderUniform& u : uniforms) {
            if (u.type == 0 || u.byteOff < 0) continue;
            if (u.name == "Time") consts.push_back({u.byteOff, {1 + seconds, 1 + seconds, 1 + seconds, 1 + seconds}});   // 1: as without a moment
            if (u.name.size() == 14 && u.name.rfind("TexTransform", 0) == 0 && u.name[12] >= '0' && u.name[12] < '0' + kClipUvSets) {
                const float* m = moved[u.name[12] - '0'];
                if (u.name[13] == 'A') consts.push_back({u.byteOff, {1, 0, m[0], 0}});
                if (u.name[13] == 'B') consts.push_back({u.byteOff, {0, 1, m[1], 0}});
            }
        }
        for (const ClipMaterialFrame::Const& c : frame.consts) {
            const std::string name = castlemist::model::decodeToken23(c.token);
            for (const GameShaderUniform& u : uniforms) {
                if (name.empty() || u.type == 0 || u.byteOff < 0 || is_engine_uniform(u.name) || castlemist::model::canonicalTokenName23(u.name) != name) continue;
                consts.push_back({u.byteOff, {c.value[0], c.value[1], c.value[2], c.value[3]}});
                break;   // the first of that name, as in the views
            }
        }
    };
    set(g.vsUniforms, g.vsConsts);
    set(g.psUniforms, g.psConsts);
    mat.seeThrough = std::make_shared<const GameMaterial>(std::move(g));
    try {
        out.ok = bake_shown(model, at, mat, nullptr, nullptr, stop, nullptr, out);
    } catch (const std::exception&) {
        out.ok = false;   // no memory: as a material that has none
    }
    return out;
}

std::vector<uint32_t> surfaces_to_bake(const ModelPreview& model) {
    std::set<uint32_t> drawn;
    for (const ModelMeshCPU& m : model.meshes) drawn.insert(m.materialIndex);
    for (const auto& c : model.clouds) drawn.erase(c.materialIndex);   // its sprites read the texture itself
    std::vector<uint32_t> which;
    for (uint32_t i : drawn) {
        if (i >= model.materials.size() || !model.materials[i].seeThrough) continue;
        const auto& reads = model.materials[i].seeThrough->samplers;
        if (model.materials[i].surfaceTex >= 0 && std::none_of(reads.begin(), reads.end(), atlas_page)) continue;   // the same again
        which.push_back(i);
    }
    return which;
}

bool bake_lit(const ModelPreview& model, const GameMaterial& g, uint8_t uv, int side, const ModelTextureCPU* atlasDiffuse,
              const ModelTextureCPU* atlasNormal, const StopFn& stop, LitSurface& out, bool with_dark) {
    if (!g.ok || !g.recipe || side <= 0) return false;
    ModelMaterialCPU mat;
    mat.seeThrough = std::make_shared<const GameMaterial>(g);
    How how;
    how.solid = true;
    how.uv = uv;
    how.side = side;
    how.covered = &out.covered;
    try {
        Surface lit, dark;
        if (!bake(model, 0, mat, atlasDiffuse, atlasNormal, stop, nullptr, lit, how)) return false;
        out.lit = std::move(lit.tex);
        if (!with_dark) return true;
        how.dark = true;
        how.covered = nullptr;
        how.turns = &out.turns;   // without a sun, which stands elsewhere in every view
        if (!bake(model, 0, mat, atlasDiffuse, atlasNormal, stop, nullptr, dark, how)) return false;
        out.dark = std::move(dark.tex);
    } catch (const std::exception&) {
        return false;   // no memory
    }
    return true;
}

void bake_surfaces(ModelPreview& model, const ModelTextureCPU* atlasDiffuse, const ModelTextureCPU* atlasNormal, const StopFn& stop) {
    for (uint32_t i : surfaces_to_bake(model)) {
        if (stop && stop()) return;
        bake_surface(model, i, atlasDiffuse, atlasNormal, stop);
    }
}

std::vector<Surface> make_surfaces(const ModelPreview& model, const std::vector<ModelMaterialCPU>& materials,
                                   const std::vector<uint32_t>& which, const ModelTextureCPU* atlasDiffuse,
                                   const ModelTextureCPU* atlasNormal, const StopFn& stop) {
    std::vector<Surface> out;
    for (uint32_t i : which) {
        if (i < materials.size()) out.push_back(make_surface(model, i, materials[i], atlasDiffuse, atlasNormal, stop, nullptr));
        if (stop && stop()) return {};
    }
    return out;
}

}  // namespace castlemist::extract
