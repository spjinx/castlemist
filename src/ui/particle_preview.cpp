/// @file
/// @brief The Particle viewer's live preview (castlemist/ui/particle_preview.h):
///        the scene of a model's effects, the sprite renderer and the player.
///
/// The renderer follows src/render/particles.cpp step for step, so the two
/// previews agree: the same quad per client alignment case (castlemist::fx), the
/// same corner-to-texture mapping, the same pixel rule as its PSPart shader
/// (texture * colour, a soft rim over the outer 28 %, output premultiplied by
/// alpha), the same additive stand-in, soft disc and effect-light glow, and the
/// material's own blend factors where it has a render state.

#include "castlemist/ui/particle_preview.h"

#include "castlemist/extract/shader_recipe.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace castlemist::ui::pview {
namespace {

using Clock = std::chrono::steady_clock;

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 normalized(V3 a) {
    const float l = std::sqrt(dot(a, a));
    return l > 1e-12f ? a * (1.0f / l) : V3{0, 0, 1};
}
V3 v3(const fx::Vec3& a) { return {a.x, a.y, a.z}; }

fx::Range rng2(const float p[2]) { return fx::Range::from_min_max(p[0], p[1]); }
float mid(const float p[2]) { return 0.5f * (p[0] + p[1]); }

std::string num(float v, int digits = 2) {
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", digits, static_cast<double>(v));
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}
std::string span_text(const float p[2], const char* unit = "") {
    const float lo = std::min(p[0], p[1]), hi = std::max(p[0], p[1]);
    std::string s = lo == hi ? num(lo) : num(lo) + " to " + num(hi);
    if (*unit) s += std::string(" ") + unit;
    return s;
}

// GW2 refraction emitters store a flat surface normal as their "colour" and bend
// the frame instead of adding light: the classic preview's own test
// (src/render/particles.cpp, fxIsDistortion), kept identical.
bool is_distortion(const ParticleEmitterCPU& e) {
    const float r = e.colorBegin[0][0], g = e.colorBegin[0][1], b = e.colorBegin[0][2];
    const float er = e.colorEnd[0][0], eg = e.colorEnd[0][1];
    return (b > 0.8f && r < 0.2f && g < 0.2f) && (er > 0.8f && eg < 0.2f);
}

const char* factor_name(Factor f) {
    switch (f) {
    case Factor::Zero: return "Zero";
    case Factor::One: return "One";
    case Factor::SrcColor: return "SrcColor";
    case Factor::InvSrcColor: return "InvSrcColor";
    case Factor::SrcAlpha: return "SrcAlpha";
    case Factor::InvSrcAlpha: return "InvSrcAlpha";
    case Factor::DstAlpha: return "DstAlpha";
    case Factor::InvDstAlpha: return "InvDstAlpha";
    case Factor::DstColor: return "DstColor";
    case Factor::InvDstColor: return "InvDstColor";
    }
    return "One";
}

// ---- the frame ------------------------------------------------------------

/// The frame while it is drawn: RGB floats, each clamped to 0..1 on every write,
/// as an 8-bit UNORM render target clamps.
struct Canvas {
    int w = 0, h = 0;
    std::vector<float> rgb;
};

struct View {
    V3 eye, right, up, fwd;
    float tan_x = 1, tan_y = 1, near_z = 0.01f;
    int w = 1, h = 1;
};

constexpr V3 kUp{0, 0, -1};   // the game's

View make_view(const Scene& scene, const Camera& cam, int w, int h) {
    View v;
    v.w = w;
    v.h = h;
    const float pitch = std::clamp(cam.pitch, -1.5f, 1.5f);
    const float radius = std::max(scene.radius, 1e-4f);
    const float d = radius * std::max(cam.distance, 0.05f);
    const V3 target{scene.centre[0], scene.centre[1], scene.centre[2]};
    // Yaw 0, pitch 0: the eye sits back along -Y, as the model view's camera at home (home_view).
    const V3 back{-std::sin(cam.yaw) * std::cos(pitch), -std::cos(cam.yaw) * std::cos(pitch), -std::sin(pitch)};
    v.eye = target + back * d;
    v.fwd = normalized(target - v.eye);
    v.right = normalized(cross(kUp, v.fwd));   // left-handed: +X is screen right at yaw 0
    if (cam.shake[0] != 0 || cam.shake[1] != 0) {
        v.eye = v.eye + v.right * cam.shake[0] + cross(v.fwd, v.right) * cam.shake[1];
        v.fwd = normalized(target - v.eye);
        v.right = normalized(cross(kUp, v.fwd));
    }
    v.up = cross(v.fwd, v.right);
    v.tan_y = std::tan(0.5f * std::clamp(cam.fov_y, 0.1f, 2.5f));
    v.tan_x = v.tan_y * static_cast<float>(w) / static_cast<float>(std::max(1, h));
    v.near_z = std::max(1e-4f, d * 0.02f);
    return v;
}

struct Projected {
    float x = 0, y = 0, inv_z = 0;
};
bool project(const View& v, V3 p, Projected& out) {
    const V3 d = p - v.eye;
    const float z = dot(d, v.fwd);
    if (!(z > v.near_z) || !std::isfinite(z)) return false;
    out.inv_z = 1.0f / z;
    out.x = (0.5f + 0.5f * dot(d, v.right) * out.inv_z / v.tan_x) * static_cast<float>(v.w);
    out.y = (0.5f - 0.5f * dot(d, v.up) * out.inv_z / v.tan_y) * static_cast<float>(v.h);
    return std::isfinite(out.x) && std::isfinite(out.y);
}

float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Bilinear, wrapping, 0..1 floats.
void sample(const Image& img, float u, float v, float out[4]) {
    const float fx = (u - std::floor(u)) * static_cast<float>(img.w) - 0.5f;
    const float fy = (v - std::floor(v)) * static_cast<float>(img.h) - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
    auto wrap = [](int i, int n) { return ((i % n) + n) % n; };
    const int xa = wrap(x0, img.w), xb = wrap(x0 + 1, img.w), ya = wrap(y0, img.h), yb = wrap(y0 + 1, img.h);
    const uint8_t* p00 = &img.rgba[(static_cast<size_t>(ya) * img.w + xa) * 4];
    const uint8_t* p10 = &img.rgba[(static_cast<size_t>(ya) * img.w + xb) * 4];
    const uint8_t* p01 = &img.rgba[(static_cast<size_t>(yb) * img.w + xa) * 4];
    const uint8_t* p11 = &img.rgba[(static_cast<size_t>(yb) * img.w + xb) * 4];
    const float w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty), w01 = (1 - tx) * ty, w11 = tx * ty;
    for (int k = 0; k < 4; ++k)
        out[k] = (p00[k] * w00 + p10[k] * w10 + p01[k] * w01 + p11[k] * w11) * (1.0f / 255.0f);
}

float factor_value(Factor f, float src, float src_a, float dst) {
    switch (f) {
    case Factor::Zero: return 0;
    case Factor::One: return 1;
    case Factor::SrcColor: return src;
    case Factor::InvSrcColor: return 1 - src;
    case Factor::SrcAlpha: return src_a;
    case Factor::InvSrcAlpha: return 1 - src_a;
    case Factor::DstAlpha: return 1;      // the frame is opaque
    case Factor::InvDstAlpha: return 0;
    case Factor::DstColor: return dst;
    case Factor::InvDstColor: return 1 - dst;
    }
    return 1;
}

/// One sprite, ready to rasterise: its centre, its two half-axes, what it shows.
struct Sprite {
    V3 c, ax, ay;
    float col[4] = {1, 1, 1, 1};
    float uv[4] = {0, 0, 1, 1};   ///< u0, v0, u1, v1
    const Texture* tex = nullptr;
    Blend blend;
    float own[4] = {1, 1, 1, 1};  ///< the particle's colour as it is, and
    float intensity = 1;          ///< how much of it shows: for a law
};

/// Rasterises @p s. Returns the pixels shaded, or -1 when it is behind the eye.
int64_t draw_sprite(Canvas& cv, const View& view, const Sprite& s) {
    // Corners in the classic order: (-1,-1), (1,-1), (1,1), (-1,1).
    static const float kLx[4] = {-1, 1, 1, -1}, kLy[4] = {-1, -1, 1, 1};
    Projected p[4];
    for (int i = 0; i < 4; ++i)
        if (!project(view, s.c + s.ax * kLx[i] + s.ay * kLy[i], p[i])) return -1;
    float minx = p[0].x, maxx = p[0].x, miny = p[0].y, maxy = p[0].y;
    for (int i = 1; i < 4; ++i) {
        minx = std::min(minx, p[i].x); maxx = std::max(maxx, p[i].x);
        miny = std::min(miny, p[i].y); maxy = std::max(maxy, p[i].y);
    }
    if (maxx < 0 || maxy < 0 || minx >= static_cast<float>(cv.w) || miny >= static_cast<float>(cv.h)) return 0;
    // The mip whose texels are about a pixel wide across the sprite.
    const Image* img = nullptr;
    if (s.tex && !s.tex->mips.empty()) {
        const float across = std::max(1.0f, std::max(maxx - minx, maxy - miny));
        const float texels = std::max(std::fabs(s.uv[2] - s.uv[0]) * static_cast<float>(s.tex->mips[0].w),
                                      std::fabs(s.uv[3] - s.uv[1]) * static_cast<float>(s.tex->mips[0].h));
        int level = 0;
        for (float r = texels / across; r > 1.5f && level + 1 < static_cast<int>(s.tex->mips.size()); r *= 0.5f) ++level;
        img = &s.tex->mips[static_cast<size_t>(level)];
    }
    int64_t shaded = 0;
    static const int kTri[2][3] = {{0, 1, 2}, {0, 2, 3}};
    for (const auto& t : kTri) {
        const Projected &a = p[t[0]], &b = p[t[1]], &c = p[t[2]];
        const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!(std::fabs(area) > 1e-6f)) continue;
        const float inv_area = 1.0f / area;
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
        const int x1 = std::min(cv.w - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
        const int y1 = std::min(cv.h - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
        // Perspective-correct: interpolate the corner's local coordinate over z, and 1/z.
        const float la[3] = {kLx[t[0]] * a.inv_z, kLx[t[1]] * b.inv_z, kLx[t[2]] * c.inv_z};
        const float lb[3] = {kLy[t[0]] * a.inv_z, kLy[t[1]] * b.inv_z, kLy[t[2]] * c.inv_z};
        const float iz[3] = {a.inv_z, b.inv_z, c.inv_z};
        for (int y = y0; y <= y1; ++y) {
            const float py = static_cast<float>(y) + 0.5f;
            float* row = &cv.rgb[(static_cast<size_t>(y) * cv.w + x0) * 3];
            for (int x = x0; x <= x1; ++x, row += 3) {
                const float px = static_cast<float>(x) + 0.5f;
                // Barycentric weights (signed by the triangle's winding, so both faces draw).
                const float w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) * inv_area;
                const float w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) * inv_area;
                const float w2 = 1.0f - w0 - w1;
                // The shared edge belongs to the first triangle only.
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                if (&t == &kTri[1] && w1 == 0) continue;
                const float z = w0 * iz[0] + w1 * iz[1] + w2 * iz[2];
                if (!(z > 0)) continue;
                const float lx = (w0 * la[0] + w1 * la[1] + w2 * la[2]) / z;
                const float ly = (w0 * lb[0] + w1 * lb[1] + w2 * lb[2]) / z;
                const float r = std::sqrt(lx * lx + ly * ly);
                const float rim = 1.0f - smoothstep(0.72f, 1.0f, r);
                if (!(rim > 0)) continue;
                float tex[4] = {1, 1, 1, 1};
                if (img) {
                    // The classic quad: u0 at the left corner, v1 at the bottom one.
                    const float u = s.uv[0] + (lx * 0.5f + 0.5f) * (s.uv[2] - s.uv[0]);
                    const float v = s.uv[3] + (ly * 0.5f + 0.5f) * (s.uv[1] - s.uv[3]);
                    sample(*img, u, v, tex);
                } else {
                    // The soft round sprite that stands in for a missing texture.
                    const float d = std::clamp(1.0f - r, 0.0f, 1.0f);
                    tex[3] = d * d;
                }
                const castlemist::extract::SpriteLaw& law = s.blend.law;
                std::array<float, 4> own{};
                if (law.known) own = law.apply(tex, s.own);
                const float shown = s.intensity * rim;
                const float alpha = law.known ? own[3] * shown : tex[3] * s.col[3] * rim;
                ++shaded;
                if (!(alpha > 0.0005f) && !law.known) continue;
                // A material that blends by SrcAlpha gets the colour as it is: the blend applies
                // the alpha, so multiplying here too would count it twice (PSPartStraight).
                // Every other blend gets it premultiplied, as PSPart writes it.
                const bool straight = s.blend.from_material && s.blend.src == Factor::SrcAlpha;
                const float weight = (straight ? 1.0f : alpha) * s.blend.colour_gain;
                for (int k = 0; k < 3; ++k) {
                    const float src = law.known ? own[static_cast<size_t>(k)] * (straight ? 1.0f : shown) : tex[k] * s.col[k] * weight;
                    const float dst = row[k];
                    const float out = src * factor_value(s.blend.src, src, alpha, dst) +
                                      dst * factor_value(s.blend.dst, src, alpha, dst);
                    row[k] = std::clamp(out, 0.0f, 1.0f);
                }
            }
        }
    }
    return shaded;
}

void blend_px(Canvas& cv, int x, int y, const float c[3], float a) {
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h) return;
    float* p = &cv.rgb[(static_cast<size_t>(y) * cv.w + x) * 3];
    for (int k = 0; k < 3; ++k) p[k] = p[k] * (1 - a) + c[k] * a;
}

/// A one-pixel line between two points of the scene, clipped at the near plane.
void draw_line(Canvas& cv, const View& view, V3 a, V3 b, const float c[3], float alpha) {
    float za = dot(a - view.eye, view.fwd), zb = dot(b - view.eye, view.fwd);
    const float nz = view.near_z * 1.01f;
    if (za <= nz && zb <= nz) return;
    if (za <= nz) a = a + (b - a) * ((nz - za) / (zb - za));
    else if (zb <= nz) b = b + (a - b) * ((nz - zb) / (za - zb));
    Projected pa, pb;
    if (!project(view, a, pa) || !project(view, b, pb)) return;
    const float dx = pb.x - pa.x, dy = pb.y - pa.y;
    const float len = std::max(std::fabs(dx), std::fabs(dy));
    if (!(len < 8192.0f)) return;   // a line that shoots far off the frame is not worth its pixels
    const int n = std::max(1, static_cast<int>(std::ceil(len)));
    for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        blend_px(cv, static_cast<int>(std::floor(pa.x + dx * t)), static_cast<int>(std::floor(pa.y + dy * t)), c, alpha);
    }
}

Image scaled_copy(const uint8_t* src, int sw, int sh, int dw, int dh) {
    // Box filter (area average): each destination pixel averages the source pixels under it.
    Image out;
    out.w = dw;
    out.h = dh;
    out.rgba.resize(static_cast<size_t>(dw) * dh * 4);
    for (int y = 0; y < dh; ++y) {
        const int ya = y * sh / dh, yb = std::max(ya + 1, (y + 1) * sh / dh);
        for (int x = 0; x < dw; ++x) {
            const int xa = x * sw / dw, xb = std::max(xa + 1, (x + 1) * sw / dw);
            uint32_t sum[4] = {0, 0, 0, 0}, n = 0;
            for (int yy = ya; yy < yb && yy < sh; ++yy)
                for (int xx = xa; xx < xb && xx < sw; ++xx) {
                    const uint8_t* p = src + (static_cast<size_t>(yy) * sw + xx) * 4;
                    for (int k = 0; k < 4; ++k) sum[k] += p[k];
                    ++n;
                }
            uint8_t* d = &out.rgba[(static_cast<size_t>(y) * dw + x) * 4];
            for (int k = 0; k < 4; ++k) d[k] = static_cast<uint8_t>(n ? (sum[k] + n / 2) / n : 0);
        }
    }
    return out;
}

/// A dark checker, the backdrop of the details' thumbnails.
void checker(Image& img, int w, int h, int cell = 6) {
    img.w = w;
    img.h = h;
    img.rgba.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t v = ((x / cell + y / cell) & 1) ? 34 : 24;
            uint8_t* p = &img.rgba[(static_cast<size_t>(y) * w + x) * 4];
            p[0] = p[1] = p[2] = v;
            p[3] = 255;
        }
}

void over(Image& img, int x, int y, const float c[3], float a) {
    if (x < 0 || y < 0 || x >= img.w || y >= img.h) return;
    uint8_t* p = &img.rgba[(static_cast<size_t>(y) * img.w + x) * 4];
    a = std::clamp(a, 0.0f, 1.0f);
    for (int k = 0; k < 3; ++k)
        p[k] = static_cast<uint8_t>(std::lround(p[k] * (1 - a) + std::clamp(c[k], 0.0f, 1.0f) * 255.0f * a));
}

const char* alignment_kind(const ParticleEmitterCPU& e) {
    if (e.hasMesh) return "mesh particle (drawn as a sprite)";
    switch (fx::plane_alignment_case(e.alignmentType)) {
    case 1: return "camera-facing sprite";
    case 5: return "axis billboard along its motion";
    case 4: return "sprite along its on-screen motion";
    case 0: return "plane facing alignmentDir";
    case 2: return "plane facing its motion";
    case 3: return "plane facing away from its motion";
    default: return "sprite (alignment type outside the client's table: drawn camera-facing)";
    }
}

std::string hex_colour(const float c[4]) {
    char buf[16];
    auto b = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", b(c[0]), b(c[1]), b(c[2]));
    return buf;
}

} // namespace

// ------------------------------------------------------------------ blend --

Blend blend_of_state(bool has_state, uint64_t state) {
    Blend b;
    if (!has_state) return b;
    const uint32_t blend = static_cast<uint32_t>((state >> 12) & 0xffff);
    if (blend == 0) return b;   // opaque or unknown: no blend bits (make_blend_state_from_bgfx gives none either)
    const uint32_t src = blend & 0xf, dst = (blend >> 4) & 0xf;
    const uint32_t equation = static_cast<uint32_t>((state >> 28) & 0x7);
    b.from_material = true;
    auto take = [&](uint32_t v) {
        if (v >= 1 && v <= 10) return static_cast<Factor>(v);
        b.exact = false;   // 0 (ignored), alpha saturate, the blend constant: D3D11 would use One
        return Factor::One;
    };
    b.src = take(src);
    b.dst = take(dst);
    if (equation != 0) b.exact = false;   // subtract, min, max: drawn as add
    return b;
}

std::string blend_label(const Blend& b) {
    std::string name;
    if (b.src == Factor::One && b.dst == Factor::One) name = "Additive";
    else if (b.src == Factor::One && b.dst == Factor::InvSrcAlpha) name = "Premultiplied alpha";
    else if (b.src == Factor::SrcAlpha && b.dst == Factor::InvSrcAlpha) name = "Alpha";
    else if (b.src == Factor::One && b.dst == Factor::InvSrcColor) name = "Screen";
    else if (b.src == Factor::SrcAlpha && b.dst == Factor::One) name = "Additive by alpha";
    else if (b.src == Factor::DstColor && b.dst == Factor::Zero) name = "Multiply";
    else name = "Custom";
    name += std::string(" (") + factor_name(b.src) + ", " + factor_name(b.dst) + ")";
    if (!b.from_material) name += ", stand-in: the material has no render state";
    else if (!b.exact) name += ", nearest match";
    return name;
}

// ---------------------------------------------------------------- textures --

std::shared_ptr<const Texture> make_texture(const ModelTextureCPU& t) {
    if (t.width <= 0 || t.height <= 0 || t.rgba.size() < static_cast<size_t>(t.width) * t.height * 4) return nullptr;
    auto out = std::make_shared<Texture>();
    out->file_id = t.fileId;
    out->source_w = t.width;
    out->source_h = t.height;
    int w = t.width, h = t.height;
    while (std::max(w, h) > kTextureSize) {
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
    }
    out->mips.push_back(scaled_copy(t.rgba.data(), t.width, t.height, w, h));
    while (std::max(w, h) > 1 && out->mips.size() < 9) {
        const Image& prev = out->mips.back();
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
        out->mips.push_back(scaled_copy(prev.rgba.data(), prev.w, prev.h, w, h));
    }
    return out;
}

// ------------------------------------------------------------------ scene --

fxsim::Sim preview_sim(const Scene& scene, uint32_t seed, bool stats) {
    fxsim::Sim sim(scene.input, seed, stats);
    sim.set_wind({});
    sim.set_filled(true);
    sim.set_luck(fxsim::Luck::UntilSeen, seed);
    return sim;
}

std::shared_ptr<const Scene> make_scene(const ModelPreview& model, uint32_t file_id) {
    auto scene = std::make_shared<Scene>();
    Scene& s = *scene;
    s.file_id = file_id;
    s.input = fxsim::make_input(model, fxsim::Bones::AtRest);
    // An effect that waits for a clip with all it has would leave the preview empty: then all of it runs.
    const auto hidden = std::count_if(s.input.emitters.begin(), s.input.emitters.end(), [](const fxsim::EmitterIn& e) { return e.hidden; });
    const bool all_hidden = hidden && static_cast<size_t>(hidden) == s.input.emitters.size();
    if (all_hidden) s.input = fxsim::make_input(model);
    s.lights = model.effectLights;
    s.streaks = static_cast<int>(model.streaks.size());
    s.bolts = static_cast<int>(model.lightning.size());

    // Each cloud material's diffuse texture, decoded once per material slot.
    std::vector<std::shared_ptr<const Texture>> by_material(model.materials.size());
    std::vector<bool> tried(model.materials.size(), false);
    int no_state = 0, inexact = 0, no_texture = 0, facing_dir = 0;
    for (const fxsim::EmitterIn& in : s.input.emitters) {
        SceneEmitter e;
        e.cloud = in.cloud;
        if (in.cloud >= 0 && static_cast<size_t>(in.cloud) < s.input.clouds.size()) {
            const uint32_t m = s.input.clouds[static_cast<size_t>(in.cloud)].materialIndex;
            if (m < model.materials.size()) {
                e.material = static_cast<int>(m);
                const ModelMaterialCPU& mat = model.materials[m];
                if (!tried[m]) {
                    tried[m] = true;
                    if (mat.diffuseTex >= 0 && static_cast<size_t>(mat.diffuseTex) < model.textures.size())
                        by_material[m] = make_texture(model.textures[static_cast<size_t>(mat.diffuseTex)]);
                }
                e.texture = by_material[m];
                e.blend = blend_of_state(mat.hasRenderState, mat.renderState);
                if (e.blend.from_material && mat.colourTimesTwo) e.blend.colour_gain = 2;
                if (e.blend.from_material) e.blend.law = castlemist::extract::sprite_colour(mat).law;
            }
        }
        // ... or its material's shader reads the scene behind it (ModelMaterialCPU::sceneDistortion).
        e.distortion = (is_distortion(in.e) && !e.blend.law.known) || (e.material >= 0 && model.materials[static_cast<size_t>(e.material)].sceneDistortion);
        if (e.distortion) ++s.distortion;
        else {
            if (!e.blend.from_material) ++no_state;
            else if (!e.blend.exact) ++inexact;
            if (!e.texture) ++no_texture;
        }
        if (in.e.hasMesh) ++s.mesh_emitters;
        if (in.e.emitterFlags & 0x8) ++s.bursts;
        else if (in.e.spawnPeriod > 0 && in.e.spawnProbability > 0) ++s.periodic;
        if (!in.e.hasMesh && fx::plane_alignment_case(in.e.alignmentType) == 0) ++facing_dir;
        s.emitters.push_back(std::move(e));
    }

    // Framing: where the particles go over the first three seconds (seed 1), by
    // the 2nd and 98th percentile per axis so a few fliers do not shrink the rest.
    std::vector<float> axis[3];
    float reach = 0;
    auto add_point = [&](V3 p, float size) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
        axis[0].push_back(p.x);
        axis[1].push_back(p.y);
        axis[2].push_back(p.z);
        if (std::isfinite(size)) reach = std::max(reach, size);
    };
    std::vector<float> sizes;
    std::vector<std::string> sim_notes;
    bool filled = false;
    if (!s.input.emitters.empty()) {
        fxsim::Sim sim = preview_sim(s, 1);
        const size_t kSamples = 30000;
        for (int step = 0; step < 90; ++step) {
            sim.step(1.0f / 30.0f);
            if (step % 3 != 2) continue;
            const auto& ps = sim.frame().particles;
            const size_t stride = std::max<size_t>(1, ps.size() / 600);
            for (size_t i = 0; i < ps.size() && axis[0].size() < kSamples; i += stride) {
                if (static_cast<size_t>(ps[i].emitter) < s.emitters.size() && s.emitters[ps[i].emitter].distortion) continue;
                add_point(v3(ps[i].pos), 0);
                const float sz = std::max(ps[i].size[0], ps[i].size[1]);
                if (std::isfinite(sz)) sizes.push_back(sz);
            }
        }
        sim_notes = sim.approximations();
        filled = sim.filled();
        for (size_t i = 0; i < s.input.emitters.size(); ++i) {
            const ParticleEmitterCPU& e = s.input.emitters[i].e;
            if (!(sim.rate(i) > 0) && !(e.emitterFlags & 0x8) && e.spawnPeriod > 0 && e.spawnProbability > 0) ++s.silent;
        }
    }
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    const bool any_particles = !axis[0].empty();
    if (any_particles) {
        for (int k = 0; k < 3; ++k) {
            std::sort(axis[k].begin(), axis[k].end());
            const size_t n = axis[k].size();
            lo[k] = axis[k][n * 2 / 100];
            hi[k] = axis[k][std::min(n - 1, n * 98 / 100)];
        }
        if (!sizes.empty()) {
            std::sort(sizes.begin(), sizes.end());
            reach = sizes[std::min(sizes.size() - 1, sizes.size() * 90 / 100)];   // a typical big sprite's half-size
        }
    }
    bool first = !any_particles;
    auto grow = [&](V3 p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
        const float v[3] = {p.x, p.y, p.z};
        for (int k = 0; k < 3; ++k) {
            lo[k] = first ? v[k] : std::min(lo[k], v[k]);
            hi[k] = first ? v[k] : std::max(hi[k], v[k]);
        }
        first = false;
    };
    for (const fxsim::EmitterIn& in : s.input.emitters) grow(v3(in.origin));
    for (const EffectLightCPU& l : s.lights) grow(V3{l.pos[0], l.pos[1], l.pos[2]});
    float diag2 = 0;
    for (int k = 0; k < 3; ++k) {
        s.centre[k] = 0.5f * (lo[k] + hi[k]);
        diag2 += (hi[k] - lo[k]) * (hi[k] - lo[k]);
    }
    s.radius = 0.5f * std::sqrt(diag2) + reach;
    if (!(s.radius > 1e-3f) || !std::isfinite(s.radius)) s.radius = 1.0f;
    s.ground = hi[2] + reach * 0.5f;   // up is -Z

    // What is approximated, for this model.
    auto note = [&](const std::string& text) { s.notes.push_back("UNPROVEN: " + text); };
    if (s.input.emitters.empty()) {
        s.notes.push_back(s.lights.empty() && !s.streaks && !s.bolts
                              ? "This model has no particle emitters."
                              : "This model has no particle emitters (it has lights, streaks or lightning only).");
    }
    if (all_hidden)
        s.notes.push_back("This effect shows only in the model's clips, often a part in each. Here all its parts run together.");
    else if (hidden)
        s.notes.push_back(std::to_string(hidden) + " of " + std::to_string(s.input.emitters.size()) +
                          " emitters are hidden until a clip shows them. Open the model in the main window and play its clips to see them.");
    if (filled)
        s.notes.push_back("This effect shows only in the wind or while its model moves. The preview has neither, so it runs all the time here.");
    else if (s.silent)
        s.notes.push_back(std::to_string(s.silent) + " of " + std::to_string(s.input.emitters.size()) +
                          " emitters are silent here: they wait for wind, or for the model to move.");
    {
        const auto own = std::count_if(s.emitters.begin(), s.emitters.end(), [](const SceneEmitter& e) { return e.blend.law.known; });
        if (static_cast<size_t>(own) < s.emitters.size())
            note(std::to_string(s.emitters.size() - static_cast<size_t>(own)) + " emitter(s) are drawn as their texture times the particle color: the preview does not know their shader's own rule");
    }
    note("every sprite gets a soft round edge (its outer 28 % fades), as the classic preview draws them");
    note("sprite alpha is scaled by 0.55 (the classic preview's moderation); the game's exposure is not read");
    note("no depth: the model's meshes are not drawn here, so nothing hides a particle");
    note("draw order is oldest first within a material, materials in slot order; the game's sort is not read");
    if (no_state) note(std::to_string(no_state) + " emitter(s) draw additively: their material has no render state");
    if (inexact)
        note(std::to_string(inexact) + " emitter(s) use a blend equation or factor the preview does not run; the nearest is drawn");
    if (no_texture) note(std::to_string(no_texture) + " emitter(s) have no decoded texture: a soft round sprite stands in");
    if (s.distortion)
        note(std::to_string(s.distortion) + " refraction emitter(s) are not drawn (in game they bend the frame behind them)");
    if (s.mesh_emitters) note(std::to_string(s.mesh_emitters) + " mesh emitter(s) are drawn as sprites, not as their meshes");
    if (facing_dir) note(std::to_string(facing_dir) + " emitter(s) face alignmentDir in model space (the client uses the cloud's matrix)");
    if (s.streaks) note(std::to_string(s.streaks) + " streak(s) are not drawn");
    if (s.bolts) note(std::to_string(s.bolts) + " lightning bolt(s) are not drawn");
    if (!s.lights.empty())
        note(std::to_string(s.lights.size()) + " effect light(s) are drawn as soft additive discs, half their far distance wide");
    if (s.bursts) note(std::to_string(s.bursts) + " burst emitter(s) fire once at the start; the preview replays the effect when it has run out");
    note("textures are reduced to " + std::to_string(kTextureSize) + " px on their longer side");
    for (const std::string& a : sim_notes) note("sim: " + a);
    for (const std::string& w : s.input.warnings) s.notes.push_back("Warning: " + w);
    return scene;
}

// ----------------------------------------------------------------- render --

void render(const Scene& scene, const std::vector<fxsim::Particle>& particles, const Camera& camera,
            const std::vector<bool>& shown, const RenderOptions& options, int w, int h, Image& out, RenderStats& stats) {
    stats = RenderStats{};
    stats.live = static_cast<int>(particles.size());
    w = std::max(1, w);
    h = std::max(1, h);
    static thread_local Canvas cv;
    cv.w = w;
    cv.h = h;
    cv.rgb.resize(static_cast<size_t>(w) * h * 3);
    // A calm dark backdrop, a little lighter towards the bottom.
    for (int y = 0; y < h; ++y) {
        const float t = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
        const float c[3] = {0.050f + 0.030f * t, 0.056f + 0.032f * t, 0.070f + 0.040f * t};
        float* row = &cv.rgb[static_cast<size_t>(y) * w * 3];
        for (int x = 0; x < w; ++x, row += 3) {
            row[0] = c[0]; row[1] = c[1]; row[2] = c[2];
        }
    }
    const View view = make_view(scene, camera, w, h);
    const V3 centre{scene.centre[0], scene.centre[1], scene.centre[2]};

    if (options.grid) {
        const float kLine[3] = {0.36f, 0.40f, 0.48f};
        const float half = scene.radius * 1.5f;
        const int n = 8;
        for (int i = -n; i <= n; ++i) {
            const float o = half * static_cast<float>(i) / static_cast<float>(n);
            const float a = i == 0 ? 0.34f : 0.16f;
            draw_line(cv, view, V3{centre.x + o, centre.y - half, scene.ground}, V3{centre.x + o, centre.y + half, scene.ground}, kLine, a);
            draw_line(cv, view, V3{centre.x - half, centre.y + o, scene.ground}, V3{centre.x + half, centre.y + o, scene.ground}, kLine, a);
        }
    }

    const bool solo = shown.size() == scene.emitters.size();
    // The classic order: every drawn particle, stably sorted by its cloud's material.
    std::vector<uint32_t> order;
    order.reserve(particles.size());
    for (size_t i = 0; i < particles.size(); ++i) {
        const size_t e = particles[i].emitter;
        if (e >= scene.emitters.size() || scene.emitters[e].distortion || (solo && !shown[e])) {
            ++stats.hidden;
            continue;
        }
        order.push_back(static_cast<uint32_t>(i));
    }
    if (options.max_sprites > 0 && order.size() > static_cast<size_t>(options.max_sprites)) {
        // Thinned evenly, so every emitter and every age keeps its share.
        std::vector<uint32_t> kept;
        kept.reserve(static_cast<size_t>(options.max_sprites));
        const double stride = static_cast<double>(order.size()) / options.max_sprites;
        for (int k = 0; k < options.max_sprites; ++k) kept.push_back(order[static_cast<size_t>(k * stride)]);
        stats.thinned = static_cast<int>(order.size() - kept.size());
        order.swap(kept);
    }
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        return scene.emitters[particles[a].emitter].material < scene.emitters[particles[b].emitter].material;
    });

    // right x up, as the classic renderer names its view axis (its sign only mirrors
    // an axis billboard across its own axis).
    const V3 to_eye = cross(view.right, view.up);
    const fx::Vec3 to_eye_fx{to_eye.x, to_eye.y, to_eye.z};
    auto in_view_plane = [&](const fx::SpriteAxes& a, V3& ax, V3& ay) {
        ax = view.right * a.u.x + view.up * a.u.y;
        ay = view.right * a.v.x + view.up * a.v.y;
    };
    for (size_t k = 0; k < order.size(); ++k) {
        if (stats.pixels >= options.max_pixels) {
            stats.over_budget = static_cast<int>(order.size() - k);
            break;
        }
        const fxsim::Particle& p = particles[order[k]];
        const SceneEmitter& se = scene.emitters[p.emitter];
        const ParticleEmitterCPU& em = scene.input.emitters[p.emitter].e;
        Sprite s;
        s.c = v3(p.pos);
        s.tex = se.texture.get();
        s.blend = se.blend;
        for (int c = 0; c < 3; ++c) s.col[c] = p.colour[c];
        s.col[3] = std::clamp(p.colour[3], 0.0f, 1.0f) * options.intensity;
        for (int c = 0; c < 3; ++c) s.own[c] = p.colour[c];
        s.own[3] = std::clamp(p.colour[3], 0.0f, 1.0f);
        s.intensity = options.intensity;
        const std::array<float, 4> uv = se.blend.law.frame(p.uv, p.colour[0]);
        std::copy(uv.begin(), uv.end(), s.uv);
        switch (fx::plane_alignment_case(em.alignmentType)) {
        case 5: {
            const fx::Axes3 a = fx::axis_sprite_axes(p.vel, to_eye_fx, p.size[0], p.size[1]);
            s.ax = v3(a.u);
            s.ay = v3(a.v);
            break;
        }
        case 4: {
            const fx::Vec2 sv{dot(v3(p.vel), view.right), dot(v3(p.vel), view.up)};
            in_view_plane(fx::screen_velocity_axes(sv, p.size[0], p.size[1]), s.ax, s.ay);
            break;
        }
        case 0:
        case 2:
        case 3: {
            const int c = fx::plane_alignment_case(em.alignmentType);
            const fx::Vec3 n = c == 0 ? fx::Vec3{em.alignmentDir[0], em.alignmentDir[1], em.alignmentDir[2]}
                               : c == 2 ? p.vel : fx::Vec3{-p.vel.x, -p.vel.y, -p.vel.z};
            const fx::Axes3 a = fx::facing_axes(n, p.rotation, p.size[0], p.size[1]);
            s.ax = v3(a.u);
            s.ay = v3(a.v);
            break;
        }
        default:
            in_view_plane(fx::camera_sprite_axes(p.rotation, p.size[0], p.size[1]), s.ax, s.ay);
        }
        const int64_t px = draw_sprite(cv, view, s);
        if (px < 0) continue;   // behind the eye
        stats.pixels += static_cast<uint64_t>(px);
        ++stats.drawn;
    }

    // Effect lights: a soft additive glow disc at the light, as the classic preview.
    for (const EffectLightCPU& l : scene.lights) {
        Sprite s;
        s.c = V3{l.pos[0], l.pos[1], l.pos[2]};
        const float rad = std::max(0.02f, l.farDistance * 0.5f);
        const float inten = std::clamp(l.intensity, 0.05f, 4.0f);
        in_view_plane(fx::camera_sprite_axes(0, rad, rad), s.ax, s.ay);
        for (int c = 0; c < 3; ++c) s.col[c] = l.color[c] * inten;
        s.col[3] = 1.0f;
        const int64_t px = draw_sprite(cv, view, s);
        if (px < 0) continue;
        stats.pixels += static_cast<uint64_t>(px);
        ++stats.drawn;
    }

    if (options.markers) {
        const float kMark[3] = {0.43f, 0.66f, 1.0f};
        for (size_t i = 0; i < scene.input.emitters.size(); ++i) {
            if (solo && !shown[i]) continue;
            Projected p;
            if (!project(view, v3(scene.input.emitters[i].origin), p)) continue;
            const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
            for (int d = -4; d <= 4; ++d) {
                blend_px(cv, x + d, y, kMark, 0.85f);
                blend_px(cv, x, y + d, kMark, 0.85f);
            }
        }
    }

    out.w = w;
    out.h = h;
    out.rgba.resize(static_cast<size_t>(w) * h * 4);
    const float* src = cv.rgb.data();
    uint8_t* dst = out.rgba.data();
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i, src += 3, dst += 4) {
        dst[0] = static_cast<uint8_t>(std::clamp(src[0], 0.0f, 1.0f) * 255.0f + 0.5f);
        dst[1] = static_cast<uint8_t>(std::clamp(src[1], 0.0f, 1.0f) * 255.0f + 0.5f);
        dst[2] = static_cast<uint8_t>(std::clamp(src[2], 0.0f, 1.0f) * 255.0f + 0.5f);
        dst[3] = 255;
    }
}

// ----------------------------------------------------------------- player --

std::string cost_line(const PlayerStats& s) {
    char buf[320];
    std::snprintf(buf, sizeof buf, "%.0f fps, sim %.2f ms (max %.2f), draw %.2f ms (max %.2f), %d live, %d drawn, %d x %d",
                  static_cast<double>(s.fps), static_cast<double>(s.sim_ms), static_cast<double>(s.sim_ms_max),
                  static_cast<double>(s.render_ms), static_cast<double>(s.render_ms_max), s.render.live, s.render.drawn,
                  s.width, s.height);
    std::string line = buf;
    if (s.render.thinned) line += ", " + std::to_string(s.render.thinned) + " thinned (sprite cap)";
    if (s.render.over_budget) line += ", " + std::to_string(s.render.over_budget) + " skipped (pixel budget)";
    if (s.dropped) line += ", " + std::to_string(s.dropped) + " spawns over the particle cap";
    if (s.late_steps) line += ", " + std::to_string(s.late_steps) + " sim steps dropped";
    return line;
}

struct Player::State {
    mutable std::mutex m;
    std::condition_variable cv;
    bool quit = false;
    // Asked for by the UI thread.
    std::shared_ptr<const Scene> scene;
    uint64_t scene_serial = 0;
    bool paused = false, restart = false, loop = true, dirty = true;
    uint32_t seed = 1;
    float speed = 1, seek_to = -1;
    std::vector<bool> shown;
    bool grid = true, markers = true, shaking = false;
    std::vector<std::pair<skillfx::CameraShake, float>> shakes;
    int w = 480, h = 320;
    Camera cam;
    // Made by the worker.
    Image frame;
    bool frame_new = false;
    PlayerStats stats;
};

Player::Player() : s_(std::make_unique<State>()) {
    thread_ = std::thread([this] { run(); });
}

Player::~Player() {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->quit = true;
    }
    s_->cv.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Player::set_scene(std::shared_ptr<const Scene> scene) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->scene = std::move(scene);
        ++s_->scene_serial;
        s_->shown.clear();
        s_->seek_to = -1;
        s_->cam = Camera{};
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::set_paused(bool paused) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->paused = paused;
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
bool Player::paused() const {
    std::lock_guard<std::mutex> l(s_->m);
    return s_->paused;
}
void Player::restart() {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->restart = true;
        s_->seek_to = -1;
    }
    s_->cv.notify_all();
}
void Player::set_seed(uint32_t seed) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        if (seed == 0 || seed == s_->seed) return;
        s_->seed = seed;
        s_->restart = true;
        s_->seek_to = -1;
    }
    s_->cv.notify_all();
}
void Player::set_speed(float factor) {
    std::lock_guard<std::mutex> l(s_->m);
    s_->speed = std::clamp(factor, 0.05f, 8.0f);
}
void Player::seek(float seconds) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->seek_to = std::clamp(seconds, 0.0f, 60.0f);
        s_->paused = true;
    }
    s_->cv.notify_all();
}
void Player::set_loop(bool on) {
    std::lock_guard<std::mutex> l(s_->m);
    s_->loop = on;
}
void Player::set_shown(std::vector<bool> shown) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->shown = std::move(shown);
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::set_options(bool grid, bool markers) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->grid = grid;
        s_->markers = markers;
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::set_shakes(std::vector<std::pair<skillfx::CameraShake, float>> shakes) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->shakes = std::move(shakes);
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::set_shaking(bool on) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->shaking = on;
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::set_size(int w, int h) {
    w = std::max(16, w);
    h = std::max(16, h);
    // Scaled down to kMaxImageSide on the longer side: the shell stretches the image back.
    const int longer = std::max(w, h);
    if (longer > kMaxImageSide) {
        w = std::max(16, w * kMaxImageSide / longer);
        h = std::max(16, h * kMaxImageSide / longer);
    }
    {
        std::lock_guard<std::mutex> l(s_->m);
        if (s_->w == w && s_->h == h) return;
        s_->w = w;
        s_->h = h;
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::orbit(float dyaw, float dpitch) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->cam.yaw = std::fmod(s_->cam.yaw + dyaw, 6.2831853f);
        s_->cam.pitch = std::clamp(s_->cam.pitch + dpitch, -1.5f, 1.5f);
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::zoom(float factor) {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->cam.distance = std::clamp(s_->cam.distance * factor, 0.2f, 40.0f);
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
void Player::reset_camera() {
    {
        std::lock_guard<std::mutex> l(s_->m);
        s_->cam = Camera{};
        s_->dirty = true;
    }
    s_->cv.notify_all();
}
Camera Player::camera() const {
    std::lock_guard<std::mutex> l(s_->m);
    return s_->cam;
}
bool Player::take_frame(Image& out) {
    std::lock_guard<std::mutex> l(s_->m);
    if (!s_->frame_new) return false;
    out = s_->frame;
    s_->frame_new = false;
    return true;
}
PlayerStats Player::stats() const {
    std::lock_guard<std::mutex> l(s_->m);
    return s_->stats;
}

void Player::run() {
    State& st = *s_;
    std::shared_ptr<const Scene> scene;
    std::unique_ptr<fxsim::Sim> sim;
    uint64_t serial = 0, frames = 0, late = 0;
    uint32_t seed = 1;
    int loops = 0;
    float acc = 0, idle = 0;
    auto last = Clock::now();
    // Cost over about the last second.
    struct Sample {
        Clock::time_point at;
        float sim_ms, render_ms;
    };
    std::vector<Sample> recent;
    Image frame;
    const auto frame_time = std::chrono::microseconds(16667);
    // The frame pace. A plain timed wait wakes on the system's 15.6 ms tick, which
    // makes every other frame late (about 32 frames a second); a high-resolution
    // waitable timer (Windows 10 1803 on) keeps 60. Without one, the plain wait.
    struct Pace {
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                              TIMER_ALL_ACCESS);
        ~Pace() {
            if (timer) CloseHandle(timer);
        }
    } pace;

    for (;;) {
        const auto tick = Clock::now();
        std::shared_ptr<const Scene> want;
        bool paused, restart, loop, dirty, grid, markers;
        float speed, seek_to;
        std::vector<bool> shown;
        std::vector<std::pair<skillfx::CameraShake, float>> shakes;
        int w, h;
        Camera cam;
        uint64_t want_serial;
        {
            std::unique_lock<std::mutex> l(st.m);
            if (st.quit) return;
            want = st.scene;
            want_serial = st.scene_serial;
            paused = st.paused;
            restart = st.restart;
            st.restart = false;
            loop = st.loop;
            dirty = st.dirty;
            st.dirty = false;
            grid = st.grid;
            markers = st.markers;
            speed = st.speed;
            seek_to = st.seek_to;
            st.seek_to = -1;
            if (st.seed != seed) restart = true;
            seed = st.seed;
            shown = st.shown;
            if (st.shaking) shakes = st.shakes;
            w = st.w;
            h = st.h;
            cam = st.cam;
        }
        if (want_serial != serial) {
            serial = want_serial;
            scene = std::move(want);
            restart = true;
            loops = 0;
            late = 0;
            recent.clear();
        }
        const bool playable = scene && !scene->input.emitters.empty();
        if (restart) {
            sim = playable ? std::make_unique<fxsim::Sim>(preview_sim(*scene, seed)) : nullptr;
            acc = idle = 0;
            dirty = true;
        }
        float sim_ms = 0;
        if (playable && seek_to >= 0) {
            // Exact: re-run from 0 at the fixed step (the sim is deterministic). A newer
            // request (another seek, a scene, quitting) ends this one early.
            const auto t0 = Clock::now();
            sim = std::make_unique<fxsim::Sim>(preview_sim(*scene, seed));
            const long steps = std::lround(seek_to / kStep);
            for (long i = 0; i < steps; ++i) {
                sim->step(kStep);
                if ((i & 31) == 31) {
                    std::lock_guard<std::mutex> l(st.m);
                    if (st.quit || st.seek_to >= 0 || st.scene_serial != serial) break;
                }
            }
            sim_ms = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
            acc = idle = 0;
            dirty = true;
        }
        const auto now = Clock::now();
        const float dt = std::min(0.25f, std::chrono::duration<float>(now - last).count());
        last = now;
        if (sim && !paused && seek_to < 0) {
            acc += dt * speed;
            int steps = static_cast<int>(acc / kStep);
            if (steps > kMaxStepsPerFrame) {
                // Too far behind: drop the time rather than the frame rate.
                late += static_cast<uint64_t>(steps - kMaxStepsPerFrame);
                acc -= static_cast<float>(steps - kMaxStepsPerFrame) * kStep;
                steps = kMaxStepsPerFrame;
            }
            if (steps > 0) {
                const auto t0 = Clock::now();
                for (int i = 0; i < steps; ++i) sim->step(kStep);
                acc -= static_cast<float>(steps) * kStep;
                sim_ms = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
                dirty = true;
            }
            // A burst-only effect has run out: play it again after a short rest.
            if (loop && scene->periodic == scene->silent && scene->bursts > 0 && sim->frame().particles.empty() &&
                sim->frame().time > 0.2f) {
                idle += dt;
                if (idle > 0.5f) {
                    sim = std::make_unique<fxsim::Sim>(preview_sim(*scene, seed));
                    acc = idle = 0;
                    ++loops;
                    sim->set_luck(fxsim::Luck::UntilSeen, seed + static_cast<uint32_t>(loops));   // another throw each time round
                    dirty = true;
                }
            }
        }
        if (dirty) {
            static const std::vector<fxsim::Particle> kNone;
            static const Scene kEmpty;
            RenderOptions opt;
            opt.grid = grid;
            opt.markers = markers;
            RenderStats rs;
            if (sim && !shakes.empty()) {
                skillfx::ShakeSum sum;
                const float time = sim->frame().time;
                for (size_t i = 0; i < shakes.size(); ++i)
                    sum.add(shakes[i].first, time - shakes[i].second, 0, static_cast<uint32_t>(i + loops * 64));
                cam.shake = sum.at(time, std::max(scene->radius, 1e-4f) * cam.distance);
            }
            const auto t0 = Clock::now();
            render(scene ? *scene : kEmpty, sim ? sim->frame().particles : kNone, cam, shown, opt, w, h, frame, rs);
            const float render_ms = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
            const auto done = Clock::now();
            recent.push_back({done, sim_ms, render_ms});
            while (recent.size() > 1 && done - recent.front().at > std::chrono::seconds(1)) recent.erase(recent.begin());
            PlayerStats ps;
            ps.scene_serial = serial;
            ps.frame_serial = ++frames;
            ps.time = sim ? sim->frame().time : 0.0f;
            ps.speed = speed;
            ps.seed = seed;
            ps.looping = loop && scene && scene->periodic == 0 && scene->bursts > 0;
            ps.loops = loops;
            ps.render = rs;
            ps.dropped = sim ? sim->dropped() : 0;
            ps.late_steps = late;
            ps.width = w;
            ps.height = h;
            for (const Sample& s : recent) {
                ps.sim_ms += s.sim_ms;
                ps.render_ms += s.render_ms;
                ps.sim_ms_max = std::max(ps.sim_ms_max, s.sim_ms);
                ps.render_ms_max = std::max(ps.render_ms_max, s.render_ms);
            }
            ps.sim_ms /= static_cast<float>(recent.size());
            ps.render_ms /= static_cast<float>(recent.size());
            const float window = std::chrono::duration<float>(done - recent.front().at).count();
            ps.fps = recent.size() > 1 && window > 0 ? static_cast<float>(recent.size() - 1) / window : 0.0f;
            std::lock_guard<std::mutex> l(st.m);
            st.frame = frame;
            st.frame_new = true;
            ps.paused = st.paused;
            st.stats = ps;
        }
        // The next frame is due 1/60 s after this one began; while nothing plays, a
        // request wakes the thread.
        std::unique_lock<std::mutex> l(st.m);
        const bool idle_now = !sim || st.paused;
        const auto wake = [&] { return st.quit || st.dirty || st.restart || st.seek_to >= 0 || st.scene_serial != serial; };
        if (idle_now) {
            st.cv.wait_for(l, std::chrono::milliseconds(200), wake);
            last = Clock::now();   // time does not pile up while paused
        } else if (pace.timer) {
            l.unlock();
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(tick + frame_time - Clock::now()).count();
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>(left) * 10;   // relative, in 100 ns
            if (left > 0 && SetWaitableTimer(pace.timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(pace.timer, 50);
        } else {
            st.cv.wait_until(l, tick + frame_time, [&] { return st.quit; });
        }
    }
}

// ---------------------------------------------------------------- details --

void emitter_appearance(const ParticleEmitterCPU& e, float t, float rgba[4], float& size_x) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float w = fx::colour_weight(t, e.colorPeriod, rng2(e.colorFalloff));
    for (int k = 0; k < 4; ++k) {
        const float begin = 0.5f * (e.colorBegin[0][k] + e.colorBegin[1][k]);
        const float end = 0.5f * (e.colorEnd[0][k] + e.colorEnd[1][k]);
        rgba[k] = begin * (1 - w) + end * w;
    }
    rgba[3] *= !e.opacityCurve.empty() ? fx::curve_eval(e.opacityCurve, t, 1.0f)
                                       : fx::opacity_preset_value(e.opacityCurvePreset, t, e.flags);
    const float sc = !e.scaleCurve.empty() ? fx::curve_eval(e.scaleCurve, t, 1.0f)
                                           : fx::scale_preset_value(e.scaleCurvePreset, t, e.flags);
    const float life = std::max(1e-4f, mid(e.lifetime));
    size_x = std::max(0.0f, (mid(e.scaleInitial[0]) + mid(e.scaleChange[0]) * t * life) * sc);
}

std::vector<EmitterCard> emitter_cards(const Scene& scene) {
    std::vector<EmitterCard> cards;
    for (size_t i = 0; i < scene.input.emitters.size(); ++i) {
        const ParticleEmitterCPU& e = scene.input.emitters[i].e;
        const SceneEmitter& se = scene.emitters[i];
        EmitterCard c;
        c.title = "Emitter " + std::to_string(i) + (se.cloud >= 0 ? "  -  cloud " + std::to_string(se.cloud) : "");
        c.kind = alignment_kind(e);
        c.drawn = !se.distortion;
        if (se.distortion) c.note = "UNPROVEN: a refraction emitter (it bends the frame behind it in game); not drawn";
        else if (e.hasMesh) c.note = "UNPROVEN: mesh " + std::to_string(e.meshFileId) + " is drawn as a sprite";
        c.texture = se.texture ? "file " + std::to_string(se.texture->file_id) + ", " + std::to_string(se.texture->source_w) +
                                     " x " + std::to_string(se.texture->source_h)
                               : "none decoded: a soft round sprite stands in";
        if (e.flipbook.present && e.flipbook.columns && e.flipbook.rows)
            c.texture += ", flipbook " + std::to_string(e.flipbook.columns) + " x " + std::to_string(e.flipbook.rows) + ", " +
                         std::to_string(e.flipbook.count) + " frames" +
                         (e.flipbook.fps > 0 ? " at " + num(e.flipbook.fps) + " fps" : (e.flags & 0x800) ? ", a random one each" : ", stands still");
        c.blend = blend_label(se.blend);
        c.lifetime = span_text(e.lifetime, "s");
        const float group = std::max(0.0f, mid(e.spawnGroupSize));
        if (e.emitterFlags & 0x8) {
            c.spawn = "one burst of " + span_text(e.spawnGroupSize);
            c.looping = "once, when its bone turns visible (the preview replays it)";
        } else if (e.spawnPeriod > 0 && e.spawnProbability > 0) {
            const float rate = group * std::min(1.0f, e.spawnProbability * 0.01f) / e.spawnPeriod;
            c.spawn = "every " + num(e.spawnPeriod, 3) + " s, " + span_text(e.spawnGroupSize) + " per group" +
                      (e.spawnProbability < 100 ? ", " + num(e.spawnProbability) + " % chance" : "") + ": about " +
                      num(rate, rate < 10 ? 1 : 0) + " a second";
            c.looping = "continuous while visible";
        } else {
            c.spawn = "never (no spawn period)";
            c.looping = "does not spawn";
        }
        float c0[4], c1[4], s0 = 0, s1 = 0, smax = 0;
        emitter_appearance(e, 0, c0, s0);
        emitter_appearance(e, 1, c1, s1);
        c.colour = hex_colour(c0) + " to " + hex_colour(c1) + ", opacity " +
                   (e.opacityCurve.empty() ? "preset " + std::to_string(e.opacityCurvePreset)
                                           : std::to_string(e.opacityCurve.size()) + " keys");
        // Colour over the life: the plain colour above, colour times opacity over a checker below.
        const int kW = 120;
        checker(c.colour_strip, kW, 16);
        std::vector<float> sizes(kW);
        for (int x = 0; x < kW; ++x) {
            float rgba[4], sz = 0;
            emitter_appearance(e, static_cast<float>(x) / static_cast<float>(kW - 1), rgba, sz);
            sizes[static_cast<size_t>(x)] = sz;
            smax = std::max(smax, sz);
            for (int y = 0; y < 16; ++y) over(c.colour_strip, x, y, rgba, y < 8 ? 1.0f : rgba[3]);
        }
        c.size = "half-size " + num(s0) + " to " + num(s1) + " (peak " + num(smax) + "), " +
                 (e.scaleCurve.empty() ? "preset " + std::to_string(e.scaleCurvePreset)
                                       : std::to_string(e.scaleCurve.size()) + " keys");
        // Size over the life: a filled plot, the peak at the top.
        const int kH = 30;
        c.size_plot.w = kW;
        c.size_plot.h = kH;
        c.size_plot.rgba.assign(static_cast<size_t>(kW) * kH * 4, 0);
        for (int x = 0; x < kW; ++x) {
            const float v = smax > 0 ? sizes[static_cast<size_t>(x)] / smax : 0.0f;
            const int top = kH - 1 - static_cast<int>(std::lround(v * static_cast<float>(kH - 2)));
            for (int y = 0; y < kH; ++y) {
                uint8_t* p = &c.size_plot.rgba[(static_cast<size_t>(y) * kW + x) * 4];
                const bool line = y == top || y == top - 1;
                const bool fill = y > top;
                p[0] = line ? 110 : fill ? 46 : 22;
                p[1] = line ? 168 : fill ? 66 : 24;
                p[2] = line ? 254 : fill ? 100 : 30;
                p[3] = 255;
            }
        }
        // The sprite's cell of the texture: texCoordRect, then the first flipbook frame.
        if (se.texture && !se.texture->mips.empty()) {
            const Image& img = se.texture->mips[0];
            float uv[4];
            fxsim::sprite_cell(e, fxsim::sprite_frame(e, 0, 0), uv);
            const float u0 = uv[0], v0 = uv[1], u1 = uv[2], v1 = uv[3];
            const float cell_w = std::max(1.0f, (u1 - u0) * static_cast<float>(img.w));
            const float cell_h = std::max(1.0f, (v1 - v0) * static_cast<float>(img.h));
            const float scale = static_cast<float>(kCardPicture) / std::max(cell_w, cell_h);
            const int tw = std::clamp(static_cast<int>(std::lround(cell_w * scale)), 1, kCardPicture);
            const int th = std::clamp(static_cast<int>(std::lround(cell_h * scale)), 1, kCardPicture);
            checker(c.thumb, tw, th, 12);
            // Level whose cell is closest to the thumbnail's size.
            const Image* level = &img;
            for (size_t m = 1; m < se.texture->mips.size(); ++m) {
                if ((u1 - u0) * static_cast<float>(se.texture->mips[m].w) < static_cast<float>(tw)) break;
                level = &se.texture->mips[m];
            }
            for (int y = 0; y < th; ++y)
                for (int x = 0; x < tw; ++x) {
                    float t[4];
                    sample(*level, u0 + (static_cast<float>(x) + 0.5f) / static_cast<float>(tw) * (u1 - u0),
                           v0 + (static_cast<float>(y) + 0.5f) / static_cast<float>(th) * (v1 - v0), t);
                    over(c.thumb, x, y, t, t[3]);
                }
        } else {
            // The soft round sprite that stands in.
            checker(c.thumb, kCardPicture, kCardPicture, 12);
            const float white[3] = {1, 1, 1};
            constexpr float kHalf = kCardPicture / 2.0f;
            for (int y = 0; y < kCardPicture; ++y)
                for (int x = 0; x < kCardPicture; ++x) {
                    const float dx = (static_cast<float>(x) + 0.5f) / kHalf - 1, dy = (static_cast<float>(y) + 0.5f) / kHalf - 1;
                    const float d = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                    over(c.thumb, x, y, white, d * d);
                }
        }
        cards.push_back(std::move(c));
    }
    return cards;
}

} // namespace castlemist::ui::pview
