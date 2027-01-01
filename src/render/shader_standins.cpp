/// @file
/// @brief The shapes, textures and values the pictures of the program's shaders are made with
///        (detail/shader_standins.h).

#include "detail/shader_standins.h"

#include "castlemist/extract/map_types.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace castlemist::render {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kFov = 0.6f;
constexpr float kNear = 20.0f, kFar = 520.0f;

Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 scale(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3 lerp(Vec3 a, Vec3 b, float t) { return add(scale(a, 1 - t), scale(b, t)); }
float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
float smooth(float a, float b, float x) {
    const float t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}

// ------------------------------------------------------------------ noise --

float cell(int x, int y, int period, uint32_t seed) {
    x = ((x % period) + period) % period;
    y = ((y % period) + period) % period;
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
// Soft noise that repeats after 1 in u and v.
float noise(float u, float v, int cells, uint32_t seed) {
    const float x = u * float(cells), y = v * float(cells);
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    const float fx = smooth(0, 1, x - float(ix)), fy = smooth(0, 1, y - float(iy));
    const float a = cell(ix, iy, cells, seed), b = cell(ix + 1, iy, cells, seed);
    const float c = cell(ix, iy + 1, cells, seed), d = cell(ix + 1, iy + 1, cells, seed);
    return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}
float clouds(float u, float v, uint32_t seed) {
    return 0.55f * noise(u, v, 4, seed) + 0.3f * noise(u, v, 8, seed + 1) + 0.15f * noise(u, v, 16, seed + 2);
}

// ----------------------------------------------------------------- shapes --

StandInVertex vertex(Vec3 p, Vec3 n, Vec3 t, Vec3 b, float u, float v) {
    StandInVertex o;
    o.pos = scale(p, kStandInRadius);
    o.normal = n;
    o.tangent = t;
    o.bitangent = b;
    o.u = u;
    o.v = v;
    o.height = clamp01(0.5f - p.z * 0.5f);   // up is -Z
    return o;
}

template <class At> void grid(std::vector<StandInVertex>& out, int nu, int nv, const At& at) {
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const float u0 = float(i) / float(nu), u1 = float(i + 1) / float(nu);
            const float v0 = float(j) / float(nv), v1 = float(j + 1) / float(nv);
            const StandInVertex a = at(u0, v0), b = at(u1, v0), c = at(u1, v1), d = at(u0, v1);
            for (const StandInVertex& v : {a, b, c, a, c, d}) out.push_back(v);
        }
}

int steps(float detail, int n) { return std::max(2, int(std::lround(float(n) * detail))); }

// A flat piece: its middle, half its width along u, half its height along v.
void sheet(std::vector<StandInVertex>& out, Vec3 middle, Vec3 right, Vec3 down, Vec3 normal, int n) {
    grid(out, n, n, [&](float u, float v) {
        return vertex(add(middle, add(scale(right, 2 * u - 1), scale(down, 2 * v - 1))), normal, norm(right), norm(down), u, v);
    });
}

constexpr float kColumn = 0.3f;   // its radius, of the shape's

} // namespace

const char* standin_shape_name(StandInShape shape) {
    switch (shape) {
        case StandInShape::Best: return "Best for it";
        case StandInShape::Sphere: return "Sphere";
        case StandInShape::Box: return "Box";
        case StandInShape::Square: return "Flat square";
        case StandInShape::Ground: return "Ground";
        case StandInShape::Column: return "Column";
        case StandInShape::Screen: return "Whole screen";
    }
    return "";
}

const char* shader_picture_kind_name(ShaderPictureKind kind) {
    switch (kind) {
        case ShaderPictureKind::Varied: return "structure";
        case ShaderPictureKind::Plain: return "flat by nature";
        case ShaderPictureKind::Flat: return "flat";
        case ShaderPictureKind::Nothing: return "nothing";
        case ShaderPictureKind::Failed: return "failed";
    }
    return "";
}

std::vector<StandInVertex> standin_mesh(StandInShape shape, float detail) {
    std::vector<StandInVertex> out;
    switch (shape) {
        case StandInShape::Best:
        case StandInShape::Sphere:
            grid(out, steps(detail, 48), steps(detail, 24), [](float u, float v) {
                const float a = (u - 0.5f) * 2 * kPi, b = v * kPi, r = std::sin(b);
                const Vec3 n{-std::sin(a) * r, std::cos(a) * r, -std::cos(b)};
                const Vec3 t{-std::cos(a), -std::sin(a), 0};
                const Vec3 d{-std::sin(a) * std::cos(b), std::cos(a) * std::cos(b), std::sin(b)};
                return vertex(n, n, t, d, u, v);
            });
            break;
        case StandInShape::Box: {
            const float h = 0.62f;
            const int n = steps(detail, 8);
            for (int side = 0; side < 4; ++side) {
                const float a = float(side) * kPi / 2;
                const Vec3 outward{std::round(std::sin(a)), std::round(std::cos(a)), 0};
                const Vec3 right{-outward.y, outward.x, 0};
                sheet(out, scale(outward, h), scale(right, h), {0, 0, h}, outward, n);
            }
            sheet(out, {0, 0, -h}, {-h, 0, 0}, {0, h, 0}, {0, 0, -1}, n);
            sheet(out, {0, 0, h}, {-h, 0, 0}, {0, -h, 0}, {0, 0, 1}, n);
            break;
        }
        case StandInShape::Square:
            sheet(out, {0, 0, 0}, {-0.9f, 0, 0}, {0, 0, 0.9f}, {0, 1, 0}, steps(detail, 16));
            break;
        case StandInShape::Ground:
            sheet(out, {0, 0, 0}, {-1.35f, 0, 0}, {0, 1.35f, 0}, {0, 0, -1}, steps(detail, 40));
            break;
        case StandInShape::Column:
            grid(out, steps(detail, 28), steps(detail, 28), [](float u, float v) {
                const float a = (u - 0.5f) * 2 * kPi;
                const Vec3 n{-std::sin(a), std::cos(a), 0};
                return vertex({n.x * kColumn, n.y * kColumn, 2 * v - 1}, n, {-std::cos(a), -std::sin(a), 0}, {0, 0, 1}, u, v);
            });
            grid(out, steps(detail, 28), 3, [](float u, float v) {
                const float a = (u - 0.5f) * 2 * kPi, r = kColumn * v;
                return vertex({-std::sin(a) * r, std::cos(a) * r, -1}, {0, 0, -1}, {-1, 0, 0}, {0, 1, 0},
                              0.5f + 0.5f * v * std::sin(a), 0.5f + 0.5f * v * std::cos(a));
            });
            break;
        case StandInShape::Screen:
            // On the screen itself: x and y from -1 to 1.
            grid(out, steps(detail, 16), steps(detail, 16), [](float u, float v) {
                StandInVertex o;
                o.pos = {2 * u - 1, 1 - 2 * v, 0.5f};
                o.normal = {0, 1, 0};
                o.tangent = {-1, 0, 0};
                o.bitangent = {0, 0, 1};
                o.u = u;
                o.v = v;
                o.height = 1 - v;
                return o;
            });
            break;
    }
    return out;
}

StandInCamera standin_camera(StandInShape shape) {
    Vec3 dir{0, 1, 0};
    float distance = 3.5f, drop = 0;
    switch (shape) {
        case StandInShape::Best:
        case StandInShape::Sphere: dir = {-0.15f, 1, -0.25f}; break;
        case StandInShape::Box: dir = {-0.75f, 1, -0.7f}; break;
        case StandInShape::Square: distance = 3.1f; break;
        case StandInShape::Ground: dir = {0, 1, -0.55f}; distance = 3.6f; drop = 0.12f; break;
        case StandInShape::Column: dir = {-0.3f, 1, -0.3f}; break;
        case StandInShape::Screen: dir = {-0.1f, 1, -0.35f}; distance = 3.4f; break;
    }
    StandInCamera c;
    c.at = add(kStandInPlace, {0, 0, drop * kStandInRadius});
    c.eye = add(c.at, scale(norm(dir), distance * kStandInRadius));
    c.near_z = kNear;
    c.far_z = kFar;
    c.view = lookAt(c.eye, c.at, kWorldUp);
    c.proj = perspective(kFov, 1.0f, kNear, kFar);
    c.both = mul(c.view, c.proj);
    return c;
}

Mat4 inverse(const Mat4& m) {
    double a[4][8] = {};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) a[r][c] = m.m[r * 4 + c];
        a[r][4 + r] = 1;
    }
    for (int c = 0; c < 4; ++c) {
        int best = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::abs(a[r][c]) > std::abs(a[best][c])) best = r;
        if (std::abs(a[best][c]) < 1e-20) return identity();
        for (int k = 0; k < 8; ++k) std::swap(a[c][k], a[best][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; ++k) a[c][k] /= d;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
        }
    }
    Mat4 out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out.m[r * 4 + c] = float(a[r][4 + c]);
    return out;
}

Vec3 standin_sun() { return norm({0.55f, 0.65f, -0.7f}); }

Mat4 standin_shadow_view() {
    const float half = 2.2f * kStandInRadius;
    const Mat4 look = lookAt(add(kStandInPlace, scale(standin_sun(), 2 * half)), kStandInPlace, kWorldUp);
    Mat4 box = identity();   // to u, v and depth
    box.m[0] = 0.5f / half;
    box.m[5] = -0.5f / half;
    box.m[10] = 1.0f / (4 * half);
    box.m[12] = box.m[13] = 0.5f;
    return mul(look, box);
}

// --------------------------------------------------------------- textures --

bool of_the_scene(StandInTexture t) { return t >= StandInTexture::Scene; }

StandInTexture standin_texture_for(const std::string& name, const std::string& sampler, int engine, uint32_t dimension,
                                   bool device_depth, bool compares) {
    using T = StandInTexture;
    if (dimension == 6 || dimension == 10) return T::Cube;
    if (dimension == 5) return T::Lut3D;
    if (dimension == 2 || dimension == 7) return T::Curve1D;
    if (compares) return T::ShadowCompare;
    const T depth = device_depth ? T::SceneDepth : T::SceneLinearDepth;
    switch (engine) {   // the engine's own slots (docs/research/gw2-exe-shaders.md)
        case 16: return T::Noise;
        case 34: return T::SceneLight;
        case 35: return depth;
        case 38: return T::Black;   // how far two eyes are apart: not at all
        case 36: return T::SceneMarked;
        case 37: case 39: return T::Shadow;
        case 40: case 43: return T::SceneRadiance;
        case 41: case 44: return T::SceneNormal;
        case 42: return T::SceneAlbedo;
        case 45: return T::SceneLight;
        default: break;
    }
    std::string n = name + " " + sampler;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const auto has = [&](std::initializer_list<const char*> words) {
        return std::any_of(words.begin(), words.end(), [&](const char* w) { return n.find(w) != std::string::npos; });
    };
    if (has({"normalspec", "ssnormal"})) return T::SceneNormal;
    if (has({"sparse"})) return T::White;
    if (has({"ssoffset"})) return T::Black;
    if (has({"sourcetex"})) return T::Picture;
    if (has({"shadow"})) return T::Shadow;
    if (has({"depth", "zbuffer"})) return depth;
    if (has({"normal", "perturb", "bump"})) return T::Normal;
    if (has({"blur", "bloom", "glow"})) return T::SceneBlurred;
    if (has({"framebuffer", "screen", "sscolor", "source", "scene", "edge", "sobel"})) return T::Scene;
    if (has({"occlusion", "ssao", "light"})) return T::SceneLight;
    if (has({"wipe"})) return T::Wipe;
    if (has({"noise", "morph"})) return T::Noise;
    if (has({"gobo"})) return T::Gobo;
    if (has({"mask"})) return T::Mask;
    if (has({"gradient", "ramp", "transfer", "curve"})) return T::Ramp;
    if (has({"rema"})) return T::Remap;
    if (has({"texy"})) return T::Luma;
    if (has({"texcr"})) return T::Cr;
    if (has({"texcb"})) return T::Cb;
    return T::Picture;
}

namespace {

Vec3 test_picture(float u, float v) {
    // Coloured tiles with a soft light across them, thin lines and a ring in each.
    static const Vec3 tiles[4] = {{0.78f, 0.36f, 0.22f}, {0.24f, 0.52f, 0.72f}, {0.86f, 0.70f, 0.34f}, {0.30f, 0.62f, 0.38f}};
    const float x = u * 4, y = v * 4;
    const int i = int(std::floor(x)) & 3, j = int(std::floor(y)) & 3;
    Vec3 c = tiles[(i + 2 * (j & 1) + (j >> 1)) & 3];
    const float fx = x - std::floor(x), fy = y - std::floor(y);
    c = scale(c, 0.72f + 0.45f * clouds(u, v, 7));
    if (std::min({fx, fy, 1 - fx, 1 - fy}) < 0.045f) c = {0.13f, 0.12f, 0.12f};
    const float r = std::hypot(fx - 0.5f, fy - 0.5f);
    if (r > 0.22f && r < 0.30f) c = lerp(c, {0.95f, 0.93f, 0.88f}, 0.75f);
    return {clamp01(c.x), clamp01(c.y), clamp01(c.z)};
}

// Bumps in rows, as a height.
float bumps(float u, float v) {
    const float x = u * 5 - std::floor(u * 5) - 0.5f, y = v * 5 - std::floor(v * 5) - 0.5f;
    return smooth(0.42f, 0.12f, std::hypot(x, y)) * 0.06f + 0.05f * clouds(u, v, 3);
}

Vec3 sky(Vec3 d) {   // up is -Z
    const float up = -d.z;
    Vec3 c = up > 0 ? lerp({0.80f, 0.84f, 0.88f}, {0.24f, 0.42f, 0.72f}, std::sqrt(up))
                    : lerp({0.52f, 0.47f, 0.40f}, {0.20f, 0.18f, 0.16f}, std::sqrt(-up));
    if (up > 0.02f) {
        const float s = smooth(0.52f, 0.72f, clouds(d.x / (up + 0.4f) * 0.35f + 5, d.y / (up + 0.4f) * 0.35f + 5, 21));
        c = lerp(c, {0.96f, 0.96f, 0.97f}, s * 0.8f);
    }
    const float g = clamp01(dot(d, standin_sun()));
    return lerp(c, {1.0f, 0.95f, 0.80f}, clamp01(std::pow(g, 60.0f) * 1.2f));
}

template <class At> StandInPixels plane(int w, int h, const At& at) {
    StandInPixels p;
    p.width = w;
    p.height = h;
    p.rgba.resize(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::array<float, 4> c = at((float(x) + 0.5f) / float(w), (float(y) + 0.5f) / float(h));
            std::copy(c.begin(), c.end(), &p.rgba[(size_t(y) * size_t(w) + size_t(x)) * 4]);
        }
    return p;
}
using Rgba = std::array<float, 4>;
Rgba grey(float v) { return {v, v, v, v}; }
float luma(Vec3 c) { return 0.299f * c.x + 0.587f * c.y + 0.114f * c.z; }

} // namespace

StandInPixels standin_pixels(StandInTexture t) {
    using T = StandInTexture;
    switch (t) {
        case T::Picture:
            return plane(256, 256, [](float u, float v) {
                const Vec3 c = test_picture(u, v);
                return Rgba{c.x, c.y, c.z, 1};
            });
        case T::PictureAlpha:
            return plane(256, 256, [](float u, float v) {
                const Vec3 c = test_picture(u, v);
                return Rgba{c.x, c.y, c.z, smooth(0.28f, 0.68f, clouds(u, v, 11))};
            });
        case T::Mask:
            return plane(128, 128, [](float u, float v) {
                const auto spot = [&](float x, float y) { return smooth(0.42f, 0.18f, std::hypot(u - x, v - y)); };
                return Rgba{spot(0.35f, 0.4f), spot(0.65f, 0.4f), spot(0.5f, 0.65f), clouds(u, v, 13)};
            });
        case T::Wipe:   // what a wipe goes over: low first, high last
            return plane(128, 128, [](float u, float v) {
                const float s = clamp01(0.6f * (1 - v) + 0.4f * clouds(u, v, 17));
                return Rgba{s, clouds(u, v, 18), 1 - s, s};
            });
        case T::Normal:
            return plane(256, 256, [](float u, float v) {
                const float e = 1.0f / 256;
                const Vec3 n = norm({(bumps(u - e, v) - bumps(u + e, v)) / (2 * e), (bumps(u, v - e) - bumps(u, v + e)) / (2 * e), 2.2f});
                return Rgba{n.x * 0.5f + 0.5f, n.y * 0.5f + 0.5f, n.z * 0.5f + 0.5f, 0.5f + 0.5f * clouds(u, v, 5)};
            });
        case T::Noise:
            return plane(128, 128, [](float u, float v) {
                return Rgba{clouds(u, v, 31), clouds(u, v, 32), clouds(u, v, 33), clouds(u, v, 34)};
            });
        case T::Gobo:
            return plane(128, 128, [](float u, float v) { return grey(smooth(0.38f, 0.58f, clouds(u, v, 41))); });
        case T::Ramp:
            return plane(256, 16, [](float u, float) {
                const Vec3 c = u < 0.5f ? lerp({0.10f, 0.08f, 0.30f}, {0.90f, 0.30f, 0.20f}, u * 2)
                                        : lerp({0.90f, 0.30f, 0.20f}, {1.00f, 0.95f, 0.70f}, u * 2 - 1);
                return Rgba{c.x, c.y, c.z, u};
            });
        case T::White: return plane(4, 4, [](float, float) { return grey(1); });
        case T::Black: return plane(4, 4, [](float, float) { return grey(0); });
        case T::Luma: return plane(256, 256, [](float u, float v) { return grey(luma(test_picture(u, v)) * 0.86f + 0.06f); });
        case T::Cr:
            return plane(256, 256, [](float u, float v) {
                const Vec3 c = test_picture(u, v);
                return grey(clamp01(0.5f + 0.713f * (c.x - luma(c))));
            });
        case T::Cb:
            return plane(256, 256, [](float u, float v) {
                const Vec3 c = test_picture(u, v);
                return grey(clamp01(0.5f + 0.564f * (c.z - luma(c))));
            });
        case T::Layers:   // how deep the layer in front is: stripes, some of them behind the shape
            return plane(128, 128, [](float u, float v) { return grey(0.27f + 0.09f * smooth(-0.3f, 0.3f, std::sin((u + v) * 40))); });
        case T::Remap: return plane(256, 256, [](float u, float v) { return Rgba{u, v, 1 - u, 1}; });
        case T::Cube: {
            StandInPixels p;
            p.width = p.height = 64;
            for (int face = 0; face < 6; ++face) {
                const StandInPixels one = plane(64, 64, [&](float u, float v) {
                    const float a = 2 * u - 1, b = 2 * v - 1;
                    const Vec3 d[6] = {{1, -b, -a}, {-1, -b, a}, {a, 1, b}, {a, -1, -b}, {a, -b, 1}, {-a, -b, -1}};
                    const Vec3 c = sky(norm(d[face]));
                    return Rgba{c.x, c.y, c.z, 1};
                });
                p.rgba.insert(p.rgba.end(), one.rgba.begin(), one.rgba.end());
            }
            return p;
        }
        case T::Lut3D: {
            StandInPixels p;
            p.width = p.height = p.depth = 16;
            for (int z = 0; z < 16; ++z)
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x)
                        for (const float v : {float(x) / 15, float(y) / 15, float(z) / 15, 1.0f}) p.rgba.push_back(v);
            return p;
        }
        case T::Curve1D: return plane(256, 1, [](float u, float) { return grey(std::pow(u, 0.8f)); });
        default: return {};
    }
}

// ------------------------------------------------------------------ scene --

namespace {

struct Hit {
    bool sky = true;
    float along = 0;   // along the ray
    Vec3 at{}, normal{}, color{};
    float gloss = 0.2f;
    bool tiles = false;
};

bool closer(Hit& s, float t, Vec3 from, Vec3 ray, Vec3 normal, Vec3 color, float gloss, bool tiles = false) {
    if (t <= 1e-3f || (!s.sky && t >= s.along)) return false;
    s = {false, t, add(from, scale(ray, t)), normal, color, gloss, tiles};
    return true;
}

void hit_ball(Hit& s, Vec3 from, Vec3 ray, Vec3 middle, float r, Vec3 color) {
    const Vec3 o = sub(from, middle);
    const float b = dot(o, ray), d = b * b - dot(o, o) + r * r;
    if (d < 0) return;
    const float t = -b - std::sqrt(d);
    closer(s, t, from, ray, norm(add(o, scale(ray, t))), color, 0.6f);
}

// A box turned about the up axis.
void hit_box(Hit& s, Vec3 from, Vec3 ray, Vec3 middle, float r, float turn, Vec3 color) {
    const float c = std::cos(turn), n = std::sin(turn);
    const auto in = [&](Vec3 v) { return Vec3{v.x * c + v.y * n, -v.x * n + v.y * c, v.z}; };
    const auto out = [&](Vec3 v) { return Vec3{v.x * c - v.y * n, v.x * n + v.y * c, v.z}; };
    const Vec3 o = in(sub(from, middle)), d = in(ray);
    const float os[3] = {o.x, o.y, o.z}, ds[3] = {d.x, d.y, d.z};
    float enter = 0, leave = 1e30f;
    int axis = -1;
    for (int k = 0; k < 3; ++k) {
        if (std::abs(ds[k]) < 1e-9f) {
            if (std::abs(os[k]) > r) return;
            continue;
        }
        float a = (-r - os[k]) / ds[k], b = (r - os[k]) / ds[k];
        if (a > b) std::swap(a, b);
        if (a > enter) {
            enter = a;
            axis = k;
        }
        leave = std::min(leave, b);
    }
    if (axis < 0 || enter > leave) return;
    float side[3] = {};
    side[axis] = ds[axis] > 0 ? -1.0f : 1.0f;
    closer(s, enter, from, ray, out({side[0], side[1], side[2]}), color, 0.3f);
}

void hit_shape(Hit& s, StandInShape shape, Vec3 from, Vec3 ray) {
    const float r = kStandInRadius;
    const Vec3 p = kStandInPlace, clay{0.72f, 0.70f, 0.66f};
    switch (shape) {
        case StandInShape::Best:
        case StandInShape::Sphere: hit_ball(s, from, ray, p, r, clay); break;
        case StandInShape::Box: hit_box(s, from, ray, p, 0.62f * r, 0, clay); break;
        case StandInShape::Square: {
            const float t = ray.y != 0 ? (p.y - from.y) / ray.y : -1;
            const Vec3 h = add(from, scale(ray, t));
            if (std::abs(h.x - p.x) < 0.9f * r && std::abs(h.z - p.z) < 0.9f * r) closer(s, t, from, ray, {0, 1, 0}, clay, 0.3f);
            break;
        }
        case StandInShape::Ground: {
            const float t = ray.z != 0 ? (p.z - from.z) / ray.z : -1;
            const Vec3 h = add(from, scale(ray, t));
            if (std::abs(h.x - p.x) < 1.35f * r && std::abs(h.y - p.y) < 1.35f * r) closer(s, t, from, ray, {0, 0, -1}, clay, 0.3f);
            break;
        }
        case StandInShape::Column: {
            const float x = from.x - p.x, y = from.y - p.y, a = ray.x * ray.x + ray.y * ray.y;
            const float b = x * ray.x + y * ray.y, c = x * x + y * y - kColumn * kColumn * r * r, d = b * b - a * c;
            if (d < 0 || a <= 0) break;
            const float t = (-b - std::sqrt(d)) / a;
            const Vec3 h = add(from, scale(ray, t));
            if (std::abs(h.z - p.z) < r) closer(s, t, from, ray, norm({h.x - p.x, h.y - p.y, 0}), clay, 0.3f);
            break;
        }
        case StandInShape::Screen: break;
    }
}

// The ground: level for the whole scene, a slope behind a shape, so that a sheet of water has a
// shore and a decal's box has something in it.
void hit_ground(Hit& s, Vec3 from, Vec3 ray, bool slope) {
    const float r = kStandInRadius;
    const Vec3 n = slope ? norm({-0.35f, 0.25f, -1}) : Vec3{0, 0, -1};
    const float d = dot(ray, n);
    if (d >= -1e-4f) return;
    const Vec3 p = add(kStandInPlace, {0, 0, (slope ? 0.3f : 0.62f) * r});
    closer(s, dot(sub(p, from), n) / d, from, ray, n, {}, 0.1f, true);
}

void hit_things(Hit& s, Vec3 from, Vec3 ray) {   // the whole scene's ball and box
    const float r = kStandInRadius;
    hit_ball(s, from, ray, add(kStandInPlace, {0.42f * r, 0, 0.12f * r}), 0.5f * r, {0.80f, 0.42f, 0.26f});
    hit_box(s, from, ray, add(kStandInPlace, {-0.5f * r, -0.15f * r, 0.24f * r}), 0.38f * r, 0.6f, {0.30f, 0.52f, 0.72f});
}

} // namespace

StandInScene::StandInScene(const StandInCamera& camera, StandInShape shape, StandInView what, int size) : size_(size), camera_(camera) {
    const Mat4 back = inverse(camera.both);
    const Vec3 forward = norm(sub(camera.at, camera.eye));
    seen_.resize(size_t(size) * size_t(size));
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float q[4] = {2 * (float(x) + 0.5f) / float(size) - 1, 1 - 2 * (float(y) + 0.5f) / float(size), 1, 1};
            float w[4] = {};
            for (int c = 0; c < 4; ++c)
                for (int k = 0; k < 4; ++k) w[c] += q[k] * back.m[k * 4 + c];
            const Vec3 ray = norm(sub({w[0] / w[3], w[1] / w[3], w[2] / w[3]}, camera.eye));
            Hit s;
            if (what == StandInView::Whole) hit_things(s, camera.eye, ray);
            if (what == StandInView::Shape) hit_shape(s, shape, camera.eye, ray);
            hit_ground(s, camera.eye, ray, what != StandInView::Whole);
            if (s.tiles) {
                const Vec3 g = sub(s.at, kStandInPlace);
                const float tile = 0.45f * kStandInRadius;
                const bool dark = (int(std::floor(g.x / tile)) + int(std::floor(g.y / tile))) & 1;
                s.color = scale(dark ? Vec3{0.42f, 0.46f, 0.36f} : Vec3{0.62f, 0.62f, 0.52f}, 0.8f + 0.4f * clouds(g.x / 200, g.y / 200, 3));
            }
            One& o = seen_[size_t(y) * size_t(size) + size_t(x)];
            o.sky = s.sky;
            o.normal = s.normal;
            o.gloss = s.gloss;
            o.ray = ray;
            o.color = s.sky ? sky(ray) : s.color;
            o.view_z = s.sky ? camera.far_z : std::min(camera.far_z, dot(sub(s.at, camera.eye), forward));
            Hit shade;
            if (!s.sky && what == StandInView::Whole)
                hit_things(shade, add(s.at, scale(s.normal, 0.02f * kStandInRadius)), standin_sun());
            o.sun = shade.sky ? 1.0f : 0.0f;
        }
}

StandInPixels StandInScene::pixels(StandInTexture t) const {
    using T = StandInTexture;
    const auto put = [&](const auto& of) {
        StandInPixels p;
        p.width = p.height = size_;
        p.rgba.resize(seen_.size() * 4);
        for (size_t i = 0; i < seen_.size(); ++i) {
            const Rgba c = of(seen_[i]);
            std::copy(c.begin(), c.end(), &p.rgba[i * 4]);
        }
        return p;
    };
    const Vec3 sun = standin_sun();
    const auto light = [&](const One& o) {   // the sky's and the sun's
        const float l = clamp01(dot(o.normal, sun)) * o.sun, a = 0.34f - 0.12f * o.normal.z;
        return Vec3{a * 0.92f + l * 0.85f, a + l * 0.80f, a * 1.12f + l * 0.68f};
    };
    const auto shine = [&](const One& o) {
        return o.sun * std::pow(clamp01(dot(o.normal, norm(sub(sun, o.ray)))), 8 + 60 * o.gloss) * o.gloss;
    };
    const auto lit = [&](const One& o) {
        if (o.sky) return o.color;
        const Vec3 l = light(o);
        const float s = shine(o);
        return Vec3{o.color.x * l.x + s, o.color.y * l.y + s, o.color.z * l.z + s};
    };
    switch (t) {
        case T::Scene:
        case T::SceneMarked:
            return put([&](const One& o) {
                const Vec3 c = lit(o);
                return Rgba{c.x, c.y, c.z, t == T::Scene ? 1.0f : 0.0f};   // the marks say what a decal must leave alone
            });
        case T::SceneBlurred: {
            StandInPixels p = put([&](const One& o) {
                const Vec3 c = lit(o);
                return Rgba{c.x, c.y, c.z, luma(c)};
            });
            const int reach = std::max(1, size_ / 16);
            for (int pass = 0; pass < 4; ++pass) {   // along x and y, twice
                const std::vector<float> from = p.rgba;
                const bool down = pass & 1;
                for (int y = 0; y < size_; ++y)
                    for (int x = 0; x < size_; ++x)
                        for (int c = 0; c < 4; ++c) {
                            float sum = 0;
                            for (int k = -reach; k <= reach; ++k) {
                                const int xx = std::clamp(x + (down ? 0 : k), 0, size_ - 1), yy = std::clamp(y + (down ? k : 0), 0, size_ - 1);
                                sum += from[size_t(yy * size_ + xx) * 4 + size_t(c)];
                            }
                            p.rgba[size_t(y * size_ + x) * 4 + size_t(c)] = sum / float(2 * reach + 1);
                        }
            }
            return p;
        }
        case T::SceneDepth:
            return put([&](const One& o) {
                const float n = camera_.near_z, f = camera_.far_z;
                return grey(clamp01(f / (f - n) - n * f / (f - n) / o.view_z));
            });
        case T::SceneLinearDepth: return put([&](const One& o) { return grey(o.view_z / camera_.far_z); });
        case T::SceneNormal:
            return put([&](const One& o) {
                const Vec3 n = o.sky ? Vec3{0, 0, -1} : o.normal;
                return Rgba{n.x * 0.5f + 0.5f, n.y * 0.5f + 0.5f, n.z * 0.5f + 0.5f, o.gloss};
            });
        case T::SceneLight:
            return put([&](const One& o) {
                const Vec3 l = o.sky ? Vec3{1, 1, 1} : light(o);
                return Rgba{l.x * 0.25f, l.y * 0.25f, l.z * 0.25f, o.sky ? 0.0f : shine(o) * 0.25f};
            });
        case T::SceneRadiance:
            return put([&](const One& o) {
                const Vec3 l = o.sky ? o.color : light(o);
                return Rgba{l.x, l.y, l.z, 1};
            });
        case T::SceneAlbedo:
            return put([&](const One& o) { return Rgba{o.color.x, o.color.y, o.color.z, 1.0f / 255.0f}; });
        case T::Shadow:
        case T::ShadowCompare: {   // from the light: something small beside the shape, so that a shadow falls on it
            const Mat4 back = inverse(standin_shadow_view());
            const float r = kStandInRadius;
            const Vec3 thing = add(kStandInPlace, add(scale(sun, 1.3f * r), {0.25f * r, 0, 0}));
            return plane(256, 256, [&](float u, float v) {
                const Vec3 from = transformPoint({u, v, 0}, back), way = sub(transformPoint({u, v, 1}, back), from);
                const float length = std::sqrt(dot(way, way));
                Hit s;
                hit_ball(s, from, scale(way, 1 / length), thing, 0.35f * r, {});
                const float d = s.sky ? 1.0f : s.along / length;
                return t == T::Shadow ? Rgba{d, d * d, 0, 1} : grey(d);
            });
        }
        default: return standin_pixels(t);
    }
}

} // namespace castlemist::render
