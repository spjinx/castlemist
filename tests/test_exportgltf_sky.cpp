/// @file
/// @brief Tests for the sky export: projection writers (face table, equirect,
///        PNG output), the sky sampler (docs/research/gw2-sky.md) and the
///        skybox export folder.

#include "test_framework.h"
#include "fs_sandbox.h"

#include "castlemist/exportgltf/sky_bake.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/exportgltf/sky_project.h"
#include "castlemist/exportgltf/star_export.h"
#include "castlemist/exportgltf/world_folder.h"
#include "castlemist/core/write_atomic.h"
#include "long_path.h"
#include "transient_lock.h"
#include "world_export_synthetic.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <chrono>
#include <cstdlib>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// Static so this test's private decoder never clashes with the copy the format
// layer builds (that one has no stdio, so stbi_info on a path is not in it).
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

using namespace castlemist::exportgltf::sky;

namespace {

constexpr Face kFaces[] = {Face::PX, Face::NX, Face::PY, Face::NY, Face::PZ, Face::NZ};

float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

float angle_between(const float a[3], const float b[3]) {
    float d = dot3(a, b) / std::sqrt(dot3(a, a) * dot3(b, b));
    return std::acos(std::fmax(-1.0f, std::fmin(1.0f, d)));
}

/// Colour that encodes the direction itself, so a pixel decodes back to it.
Rgb encode_dir(const float d[3]) {
    return Rgb{(d[0] + 1) * 0.5f, (d[1] + 1) * 0.5f, (d[2] + 1) * 0.5f};
}

void decode_pixel(const Image& img, int x, int y, float out[3]) {
    const uint8_t* p = &img.rgba[(static_cast<size_t>(y) * img.width + x) * 4];
    for (int i = 0; i < 3; ++i) out[i] = p[i] / 255.0f * 2.0f - 1.0f;
}

/// Texel direction at position @p i along one edge of a face.
enum class Edge { Left, Right, Top, Bottom };
void edge_dir(Face f, Edge e, int i, int size, float out[3]) {
    switch (e) {
    case Edge::Left:   face_texel_dir(f, 0, i, size, out); break;
    case Edge::Right:  face_texel_dir(f, size - 1, i, size, out); break;
    case Edge::Top:    face_texel_dir(f, i, 0, size, out); break;
    case Edge::Bottom: face_texel_dir(f, i, size - 1, size, out); break;
    }
}

} // namespace

CM_TEST(skyproject, face_centres_point_forward) {
    for (Face f : kFaces) {
        float d[3];
        face_texel_dir(f, 63, 63, 128, d);
        const FaceBasis& b = face_basis(f);
        for (int i = 0; i < 3; ++i) CHECK_NEAR(d[i], b.forward[i], 0.01f);
    }
}

CM_TEST(skyproject, axis_marker_lands_on_its_face) {
    for (Face axis : kFaces) {
        const float* fwd = face_basis(axis).forward;
        Radiance r = [fwd](const float d[3]) {
            return dot3(d, fwd) > 0.99f ? Rgb{1, 0, 0} : Rgb{};
        };
        for (Face f : kFaces) {
            Image img = render_face(r, f, 64);
            CHECK_EQ(img.width, 64);
            CHECK_EQ(img.height, 64);
            int red = 0;
            for (size_t p = 0; p < img.rgba.size(); p += 4) red += img.rgba[p] > 0 ? 1 : 0;
            if (f == axis) {
                CHECK_EQ(int(img.rgba[(32 * 64 + 32) * 4]), 255);
                CHECK(red > 0);
            } else {
                CHECK_EQ(red, 0);
            }
        }
    }
}

CM_TEST(skyproject, neighbouring_face_edges_agree) {
    constexpr int kSize = 64;
    struct Seam { Face a; Edge ea; Face b; Edge eb; };
    const Seam seams[] = {
        {Face::PZ, Edge::Right,  Face::PX, Edge::Left},
        {Face::PZ, Edge::Top,    Face::PY, Edge::Bottom},
        {Face::PZ, Edge::Bottom, Face::NY, Edge::Top},
        {Face::PX, Edge::Right,  Face::NZ, Edge::Left},
        {Face::NZ, Edge::Right,  Face::NX, Edge::Left},
        {Face::NX, Edge::Right,  Face::PZ, Edge::Left},
    };
    Radiance r = encode_dir;
    for (const Seam& s : seams) {
        Image ia = render_face(r, s.a, kSize);
        Image ib = render_face(r, s.b, kSize);
        for (int i = 0; i < kSize; ++i) {
            float da[3], db[3];
            edge_dir(s.a, s.ea, i, kSize, da);
            edge_dir(s.b, s.eb, i, kSize, db);
            CHECK(angle_between(da, db) < 2.0f / kSize);
        }
        // The pixels agree too, not just the directions.
        float pa[3], pb[3];
        int ax = s.ea == Edge::Right ? kSize - 1 : s.ea == Edge::Left ? 0 : kSize / 2;
        int ay = s.ea == Edge::Bottom ? kSize - 1 : s.ea == Edge::Top ? 0 : kSize / 2;
        int bx = s.eb == Edge::Right ? kSize - 1 : s.eb == Edge::Left ? 0 : kSize / 2;
        int by = s.eb == Edge::Bottom ? kSize - 1 : s.eb == Edge::Top ? 0 : kSize / 2;
        decode_pixel(ia, ax, ay, pa);
        decode_pixel(ib, bx, by, pb);
        for (int i = 0; i < 3; ++i) CHECK_NEAR(pa[i], pb[i], 0.05f);
    }
}

CM_TEST(skyproject, equirect_known_directions) {
    Image img = render_equirect(encode_dir, 512, 256);
    CHECK_EQ(img.width, 512);
    CHECK_EQ(img.height, 256);
    float d[3];
    decode_pixel(img, 256, 128, d);
    CHECK_NEAR(d[0], 1.0f, 0.02f); CHECK_NEAR(d[1], 0.0f, 0.02f); CHECK_NEAR(d[2], 0.0f, 0.02f);
    decode_pixel(img, 384, 128, d);
    CHECK_NEAR(d[0], 0.0f, 0.02f); CHECK_NEAR(d[1], 0.0f, 0.02f); CHECK_NEAR(d[2], -1.0f, 0.02f);
    decode_pixel(img, 128, 128, d);
    CHECK_NEAR(d[0], 0.0f, 0.02f); CHECK_NEAR(d[1], 0.0f, 0.02f); CHECK_NEAR(d[2], 1.0f, 0.02f);
    for (int x = 0; x < 512; x += 37) {
        decode_pixel(img, x, 0, d);
        CHECK_NEAR(d[1], 1.0f, 0.02f);
        decode_pixel(img, x, 255, d);
        CHECK_NEAR(d[1], -1.0f, 0.02f);
    }
}

CM_TEST(skyproject, png_round_trip) {
    Image img;
    img.width = 8;
    img.height = 4;
    img.rgba.assign(8 * 4 * 4, 200);
    auto dir = std::filesystem::temp_directory_path() / "cm_test_skyproject" / "nested";
    std::filesystem::remove_all(dir.parent_path());
    std::string path = (dir / "out.png").string();
    std::string error;
    CHECK(write_png(img, path, error));
    CHECK(error.empty());
    int w = 0, h = 0, comp = 0;
    CHECK(stbi_info(path.c_str(), &w, &h, &comp) != 0);
    CHECK_EQ(w, 8);
    CHECK_EQ(h, 4);
    CHECK_EQ(comp, 4);
    std::filesystem::remove_all(dir.parent_path());
}

// ---------------------------------------------------------------------------
// Sky sampler (gw2-sky.md). Synthetic textures only, no dat.
// ---------------------------------------------------------------------------

namespace {

using MapSky = castlemist::model::Extractor::MapSky;
using MapSkyMode = castlemist::model::Extractor::MapSkyMode;

constexpr uint32_t kNE = 11, kSW = 12, kT = 13;
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

enum class Tex { NE, SW, T };

/// One sky mode with a panorama (NE/SW/T = 11/12/13), brightness 1.
MapSky one_mode_sky() {
    MapSky sky;
    sky.present = true;
    MapSkyMode m;
    m.ne = kNE; m.sw = kSW; m.top = kT;
    sky.modes.push_back(m);
    sky.params.dayBrightness = 1.0f;
    sky.params.nightBrightness = 1.0f;
    return sky;
}

Image solid(int size, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    Image img;
    img.width = img.height = size;
    img.rgba.resize(static_cast<size_t>(size) * size * 4);
    for (size_t p = 0; p < img.rgba.size(); p += 4) {
        img.rgba[p] = r; img.rgba[p + 1] = g; img.rgba[p + 2] = b; img.rgba[p + 3] = a;
    }
    return img;
}

/// GW2 sky direction of texture coordinate (u, v), straight from the vertex
/// table in gw2-sky.md §2 (the forward mapping, written independently of the
/// sampler's inverse). Unnormalised; R = 1. Inset e = 1.4/W, the seamless
/// inset §2 measured (the game's own is 25/F0).
void forward_dir(Tex t, float u, float v, int width, float out[3]) {
    const float a = 1.4f / width, b = 1.0f - a;
    const float s = (u - a) / (b - a);            // 0..1 across the face
    if (t == Tex::T) {                            // face 4, z = -R
        out[0] = 2 * s - 1;
        out[1] = 2 * (v - a) / (b - a) - 1;
        out[2] = -1;
        return;
    }
    if (v < 0.5f) {                               // faces 1 (east) / 3 (west), upright
        const float tt = (v - a) / (0.5f - a);    // 0 at zenith edge, 1 at horizon
        out[2] = -(1 - tt);
        if (t == Tex::NE) { out[0] = 1;  out[1] = 1 - 2 * s; }
        else              { out[0] = -1; out[1] = 2 * s - 1; }
    } else {                                      // faces 0 (north) / 2 (south), rotated 180°
        const float tt = (v - 0.5f) / (b - 0.5f); // 0 at horizon, 1 at zenith edge
        out[2] = -tt;
        if (t == Tex::NE) { out[1] = 1;  out[0] = 1 - 2 * s; }
        else              { out[1] = -1; out[0] = 2 * s - 1; }
    }
}

void normalize3(float d[3]) {
    float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int i = 0; i < 3; ++i) d[i] /= l;
}

/// gw2-sky.md §1, written out here so the tests don't lean on the code under test.
void to_unity(const float gw2[3], float u[3]) { u[0] = gw2[0]; u[1] = -gw2[2]; u[2] = gw2[1]; }
void to_gw2(const float u[3], float g[3]) { g[0] = u[0]; g[1] = u[2]; g[2] = -u[1]; }

/// Unity direction at compass azimuth @p az (0 = north, 90 = east) and
/// elevation @p el above the horizon, both in degrees.
void unity_dir(float az, float el, float out[3]) {
    float a = az * kDegToRad, e = el * kDegToRad;
    out[0] = std::cos(e) * std::sin(a);
    out[1] = std::sin(e);
    out[2] = std::cos(e) * std::cos(a);
}

/// Texture whose every texel encodes (as colour) the GW2 direction §2 gives it.
Image direction_texture(Tex t, int size) {
    Image img = solid(size, 0, 0, 0, 255);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float d[3];
            forward_dir(t, (x + 0.5f) / size, (y + 0.5f) / size, size, d);
            normalize3(d);
            uint8_t* p = &img.rgba[(static_cast<size_t>(y) * size + x) * 4];
            for (int i = 0; i < 3; ++i)
                p[i] = static_cast<uint8_t>(std::lround((d[i] + 1) * 0.5f * 255));
        }
    return img;
}

bool has_warning(const BakeResult& r, const std::string& needle) {
    for (const std::string& w : r.warnings)
        if (w.find(needle) != std::string::npos && w.find("UNPROVEN") != std::string::npos) return true;
    return false;
}

float max_channel(const Rgb& c) { return std::max({c.r, c.g, c.b}); }

/// The note every baked mode carries about its seam cross-fade (gw2-sky.md §2).
bool is_seam_note(const std::string& w) { return w.rfind("seams cross-faded", 0) == 0; }

/// Warnings other than the seam note.
std::vector<std::string> other_warnings(const BakeResult& r) {
    std::vector<std::string> out;
    for (const std::string& w : r.warnings)
        if (!is_seam_note(w)) out.push_back(w);
    return out;
}

bool any_warning(const BakeResult& r, const std::string& a, const std::string& b = std::string()) {
    for (const std::string& w : r.warnings)
        if (w.find(a) != std::string::npos && (b.empty() || w.find(b) != std::string::npos)) return true;
    return false;
}

} // namespace

CM_TEST(skybake, gw2_to_unity_up_is_plus_y) {
    struct Case { float g[3]; float u[3]; };
    const Case cases[] = {
        {{0, 0, -1}, {0, 1, 0}},   // up
        {{0, 0, 1}, {0, -1, 0}},   // down
        {{0, 1, 0}, {0, 0, 1}},    // north
        {{1, 0, 0}, {1, 0, 0}},    // east
        {{0, -1, 0}, {0, 0, -1}},  // south
        {{-1, 0, 0}, {-1, 0, 0}},  // west
    };
    for (const Case& c : cases) {
        float u[3];
        gw2_to_unity(c.g, u);
        for (int i = 0; i < 3; ++i) CHECK_NEAR(u[i], c.u[i], 1e-6f);
    }
}

CM_TEST(skybake, missing_base_is_not_ok) {
    float up[3] = {0, 1, 0};
    {   // NE listed but not decoded
        MapSky sky = one_mode_sky();
        TextureMap tex;
        tex[kSW] = solid(8, 255, 255, 255, 255);
        tex[kT] = solid(8, 255, 255, 255, 255);
        BakeResult r = make_sky_sampler(sky, 0, tex);
        CHECK_FALSE(r.ok);
        CHECK_FALSE(r.warnings.empty());
        CHECK(std::find(r.layers.begin(), r.layers.end(), "base") == r.layers.end());
        CHECK(r.radiance != nullptr);
        CHECK_EQ(max_channel(r.radiance(up)), 0.0f);
    }
    {   // cube-only mode (map 3264516): no panorama at all
        MapSky sky;
        sky.present = true;
        MapSkyMode m;
        for (uint32_t i = 0; i < 6; ++i) m.cube[i] = 100 + i;
        sky.modes.push_back(m);
        BakeResult r = make_sky_sampler(sky, 0, TextureMap{});
        CHECK_FALSE(r.ok);
        CHECK_FALSE(r.warnings.empty());
        CHECK(r.radiance != nullptr);
    }
    {   // mode index past the end
        MapSky sky = one_mode_sky();
        BakeResult r = make_sky_sampler(sky, 3, TextureMap{});
        CHECK_FALSE(r.ok);
        CHECK_FALSE(r.warnings.empty());
    }
    {   // all present -> ok, base baked
        MapSky sky = one_mode_sky();
        TextureMap tex;
        tex[kNE] = solid(8, 255, 255, 255, 255);
        tex[kSW] = solid(8, 255, 255, 255, 255);
        tex[kT] = solid(8, 255, 255, 255, 255);
        BakeResult r = make_sky_sampler(sky, 0, tex);
        CHECK(r.ok);
        CHECK(r.layers == std::vector<std::string>{"base"});
        // gw2-sky.md §2: the seam cross-fade is a choice, and says so.
        CHECK_EQ(r.warnings.size(), size_t(1));
        CHECK(any_warning(r, "seams cross-faded over 2 texels", "authored overlap as-is (gw2-sky.md §2)"));
        CHECK_NEAR(r.radiance(up).r, 1.0f, 1e-6f);
    }
}

// The six-sided sky of newer maps: every texel lands where the client's cube has it (gw2-sky.md §6). The
// pictures hold their own direction as colour, written with the vertex table, so any turn or flip shows.
CM_TEST(skybake, cube_texel_maps_to_its_direction) {
    MapSky sky;
    sky.present = true;
    sky.params.dayBrightness = 1;
    MapSkyMode m;
    TextureMap tex;
    constexpr int N = 128;
    for (uint32_t side = 0; side < 6; ++side) {   // E, W, N, S, B, T
        m.cube[side] = 100 + side;
        Image img = solid(N, 0, 0, 0, 255);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                const float X = 2 * (x + 0.5f) / N - 1, Y = 2 * (y + 0.5f) / N - 1;
                const float at[6][3] = {{1, -X, Y}, {-1, X, Y}, {X, 1, Y}, {-X, -1, Y}, {X, -Y, 1}, {X, Y, -1}};
                float d[3] = {at[side][0], at[side][1], at[side][2]};
                normalize3(d);
                for (int i = 0; i < 3; ++i)
                    img.rgba[(static_cast<size_t>(y) * N + x) * 4 + i] =
                        static_cast<uint8_t>(std::lround((d[i] + 1) * 0.5f * 255));
            }
        tex[100 + side] = img;
    }
    sky.modes.push_back(m);
    const BakeResult r = make_sky_sampler(sky, 0, tex);
    CHECK(r.ok);
    CHECK(r.layers == std::vector<std::string>{"base"});
    CHECK(r.warnings.empty());
    float worst = 0;
    for (int az = 0; az < 360; az += 7)
        for (int el = -90; el <= 90; el += 5) {
            float u[3], g[3];
            unity_dir(static_cast<float>(az), static_cast<float>(el), u);
            to_gw2(u, g);
            const Rgb c = r.radiance(u);
            worst = std::max({worst, std::fabs(c.r - (g[0] + 1) / 2), std::fabs(c.g - (g[1] + 1) / 2),
                              std::fabs(c.b - (g[2] + 1) / 2)});
        }
    CHECK(worst < 0.01f);
    // Brightness and the horizon haze work as on the older skies.
    sky.params.dayBrightness = 0.5f;
    float up[3] = {0, 1, 0};
    CHECK_NEAR(make_sky_sampler(sky, 0, tex).radiance(up).r, 0.25f, 5e-3f);
    sky.params.dayHazeDensity = 1;
    sky.params.dayHazeFalloff = 0.2f;
    ApproxInputs ai;
    ai.haveFog = true;
    ai.fogFar[1] = 1;
    float level[3] = {1, 0, 0};
    const Rgb h = make_sky_sampler(sky, 0, tex, nullptr, &ai).radiance(level);
    CHECK_NEAR(h.r, 0.0f, 1e-3f);
    CHECK_NEAR(h.g, 1.0f, 1e-3f);
}

CM_TEST(skybake, brightness_follows_mode) {
    // gw2-sky.md §5: radiance = clamp(tex.rgb * tex.a * Brightness, 0, 1);
    // Brightness = dayBrightness for modes 0/2, nightBrightness for 1/3.
    MapSky sky = one_mode_sky();
    sky.modes.resize(4, sky.modes[0]);
    sky.params.dayBrightness = 1.5f;
    sky.params.nightBrightness = 0.5f;
    TextureMap tex;
    tex[kNE] = solid(8, 128, 128, 128, 255);
    tex[kSW] = solid(8, 128, 128, 128, 255);
    tex[kT] = solid(8, 128, 128, 128, 255);
    const float grey = 128.0f / 255.0f;
    const float expected[4] = {grey * 1.5f, grey * 0.5f, grey * 1.5f, grey * 0.5f};
    float dirs[3][3] = {{0, 1, 0}, {0.6f, 0.3f, 0.74f}, {-0.2f, -0.9f, 0.3f}};
    for (auto& d : dirs) normalize3(d);
    for (size_t mode = 0; mode < 4; ++mode) {
        BakeResult r = make_sky_sampler(sky, mode, tex);
        CHECK(r.ok);
        for (auto& d : dirs) {
            Rgb c = r.radiance(d);
            CHECK_NEAR(c.r, expected[mode], 1e-4f);
            CHECK_NEAR(c.g, expected[mode], 1e-4f);
            CHECK_NEAR(c.b, expected[mode], 1e-4f);
        }
    }
    // Alpha premultiplies; the result is clamped to 1.
    tex[kNE] = solid(8, 128, 128, 128, 128);
    tex[kSW] = solid(8, 128, 128, 128, 128);
    tex[kT] = solid(8, 128, 128, 128, 128);
    float up[3] = {0, 1, 0};
    BakeResult r = make_sky_sampler(sky, 0, tex);
    CHECK_NEAR(r.radiance(up).r, grey * grey * 1.5f, 1e-4f);
    sky.params.dayBrightness = 4.0f;
    tex[kT] = solid(8, 255, 255, 255, 255);
    r = make_sky_sampler(sky, 0, tex);
    CHECK_EQ(r.radiance(up).r, 1.0f);
}

CM_TEST(skybake, panorama_seams_are_continuous) {
    // Every texel encodes the GW2 direction §2's vertex table gives it, so the
    // sampler must return (about) the encoded query direction everywhere above
    // the horizon, with no jump at the seams between the five hemicube faces,
    // and repeat the horizon row below the horizon.
    constexpr int kSize = 128;
    MapSky sky = one_mode_sky();
    TextureMap tex;
    tex[kNE] = direction_texture(Tex::NE, kSize);
    tex[kSW] = direction_texture(Tex::SW, kSize);
    tex[kT] = direction_texture(Tex::T, kSize);
    BakeResult r = make_sky_sampler(sky, 0, tex);
    CHECK(r.ok);
    float worst_step = 0, worst_err = 0, worst_below = 0;
    for (int az = 0; az < 360; ++az) {
        for (int el = -30; el <= 89; ++el) {
            float d[3], dn[3], de[3];
            unity_dir(float(az), float(el), d);
            unity_dir(float(az + 1), float(el), dn);
            unity_dir(float(az), float(el + 1), de);
            Rgb c = r.radiance(d), cn = r.radiance(dn), ce = r.radiance(de);
            worst_step = std::max({worst_step, std::fabs(c.r - cn.r), std::fabs(c.g - cn.g),
                                   std::fabs(c.b - cn.b), std::fabs(c.r - ce.r),
                                   std::fabs(c.g - ce.g), std::fabs(c.b - ce.b)});
            if (el >= 0) {
                float g[3];
                to_gw2(d, g);
                worst_err = std::max({worst_err, std::fabs(c.r - (g[0] + 1) * 0.5f),
                                      std::fabs(c.g - (g[1] + 1) * 0.5f),
                                      std::fabs(c.b - (g[2] + 1) * 0.5f)});
            } else {
                // §2: below the horizon the skirt repeats the horizon row.
                float h[3];
                unity_dir(float(az), 0.0f, h);
                Rgb ch = r.radiance(h);
                worst_below = std::max({worst_below, std::fabs(c.r - ch.r),
                                        std::fabs(c.g - ch.g), std::fabs(c.b - ch.b)});
            }
        }
    }
    CHECK(worst_step < 0.05f);
    CHECK(worst_err < 0.03f);
    CHECK(worst_below < 1e-6f);
}

namespace {

/// Like direction_texture, but the colour is 0.5 + 0.4 d + @p offset, so
/// neighbouring faces deliberately disagree by the offset difference.
Image offset_direction_texture(Tex t, int size, float offset) {
    Image img = solid(size, 0, 0, 0, 255);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float d[3];
            forward_dir(t, (x + 0.5f) / size, (y + 0.5f) / size, size, d);
            normalize3(d);
            uint8_t* p = &img.rgba[(static_cast<size_t>(y) * size + x) * 4];
            for (int i = 0; i < 3; ++i)
                p[i] = static_cast<uint8_t>(std::lround(std::clamp(0.5f + 0.4f * d[i] + offset, 0.0f, 1.0f) * 255));
        }
    return img;
}

/// Equirect seam metric (as seam2.py): the largest colour step next to a seam
/// over the median step a few pixels either side. Vertical seams at Unity
/// azimuth 45/135/225/315 deg (elevation 5..40), top-cap seams at elevation 45
/// deg over the side-face centres (azimuth 0/90/180/270).
float worst_seam_ratio(const Image& eq) {
    const int W = eq.width, H = eq.height;
    auto px = [&](int x, int y) {
        x = ((x % W) + W) % W;
        return &eq.rgba[(static_cast<size_t>(y) * W + x) * 4];
    };
    auto diff = [](const uint8_t* a, const uint8_t* b) {
        return (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2])) / 3.0f;
    };
    auto col_x = [&](float azDeg) {
        const float phi = azDeg * kDegToRad;
        float u = (phi + 3.14159265f / 2) / (2 * 3.14159265f);
        u -= std::floor(u);
        return static_cast<int>(std::lround(u * W));
    };
    auto median = [](std::vector<float> v) {
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    float worst = 0;
    const int r0 = static_cast<int>((90 - 40) / 180.0f * H), r1 = static_cast<int>((90 - 5) / 180.0f * H);
    for (float az : {45.0f, 135.0f, 225.0f, 315.0f}) {
        const int c = col_x(az);
        auto step = [&](int k) {
            float s = 0;
            for (int y = r0; y < r1; ++y) s += diff(px(c + k, y), px(c + k - 1, y));
            return s / (r1 - r0);
        };
        std::vector<float> ref;
        for (int k = 4; k <= 24; ++k) { ref.push_back(step(k)); ref.push_back(step(-k)); }
        worst = std::max(worst, std::max({step(-1), step(0), step(1)}) / median(ref));
    }
    const int r = static_cast<int>(std::lround((90 - 45) / 180.0f * H));
    for (float az : {0.0f, 90.0f, 180.0f, 270.0f}) {
        const int c = col_x(az);
        auto step = [&](int k) {
            float s = 0;
            for (int x = c - 20; x <= c + 20; ++x) s += diff(px(x, r + k), px(x, r + k - 1));
            return s / 41;
        };
        std::vector<float> ref;
        for (int k = 4; k <= 24; ++k) { ref.push_back(step(k)); ref.push_back(step(-k)); }
        worst = std::max(worst, std::max({step(-1), step(0), step(1)}) / median(ref));
    }
    return worst;
}

} // namespace

CM_TEST(skybake, mismatched_face_edges_are_cross_faded) {
    // The textures' authored edges disagree (§2 seam table); the bake
    // cross-fades them over 2 texels either side of each face boundary.
    constexpr int kSize = 32;
    MapSky sky = one_mode_sky();
    TextureMap tex;
    tex[kNE] = offset_direction_texture(Tex::NE, kSize, 0.006f);
    tex[kSW] = offset_direction_texture(Tex::SW, kSize, -0.006f);
    tex[kT] = offset_direction_texture(Tex::T, kSize, 0.0f);
    BakeResult r = make_sky_sampler(sky, 0, tex);
    CHECK(r.ok);
    const float ratio = worst_seam_ratio(render_equirect(r.radiance, 512, 256));
    std::printf("      worst seam step / in-face step: %.2f\n", ratio);
    CHECK(ratio < 1.5f);
    CHECK(any_warning(r, "seams cross-faded over 2 texels", "gw2-sky.md §2"));
}

CM_TEST(skybake, panorama_texel_maps_to_its_direction) {
    // One bright texel at a time; the radiance at the direction §2 gives that
    // texel is bright, and everything more than 10 degrees away is dark.
    constexpr int kSize = 64;
    struct Probe { Tex t; int x, y; };
    const Probe probes[] = {
        {Tex::NE, 20, 10}, {Tex::NE, 55, 25},   // east (upper half)
        {Tex::NE, 40, 50},                      // north (lower half, rotated)
        {Tex::SW, 10, 20},                      // west (upper half)
        {Tex::SW, 50, 45}, {Tex::SW, 30, 40},   // south (lower half, rotated)
        {Tex::T, 32, 32}, {Tex::T, 5, 58},      // top cap
    };
    std::vector<std::array<float, 3>> sphere;   // Fibonacci sphere of test directions
    constexpr int kN = 4000;
    for (int i = 0; i < kN; ++i) {
        float y = 1 - 2 * (i + 0.5f) / kN, rr = std::sqrt(1 - y * y);
        float phi = i * 2.39996323f;
        sphere.push_back({rr * std::cos(phi), y, rr * std::sin(phi)});
    }
    for (const Probe& p : probes) {
        MapSky sky = one_mode_sky();
        TextureMap tex;
        tex[kNE] = solid(kSize, 0, 0, 0, 255);
        tex[kSW] = solid(kSize, 0, 0, 0, 255);
        tex[kT] = solid(kSize, 0, 0, 0, 255);
        uint32_t id = p.t == Tex::NE ? kNE : p.t == Tex::SW ? kSW : kT;
        uint8_t* px = &tex[id].rgba[(static_cast<size_t>(p.y) * kSize + p.x) * 4];
        px[0] = px[1] = px[2] = 255;
        BakeResult r = make_sky_sampler(sky, 0, tex);
        CHECK(r.ok);
        float g[3], u[3];
        forward_dir(p.t, (p.x + 0.5f) / kSize, (p.y + 0.5f) / kSize, kSize, g);
        normalize3(g);
        to_unity(g, u);
        CHECK(r.radiance(u).r > 0.9f);
        int stray = 0;
        for (const auto& s : sphere)
            if (angle_between(s.data(), u) > 10.0f * kDegToRad && max_channel(r.radiance(s.data())) > 0.01f)
                ++stray;
        CHECK_EQ(stray, 0);
    }
}

// ---- stars (gw2-sky.md §8) and texture sky cards (§9) ----

namespace {

using MapStars = castlemist::model::Extractor::MapStars;
using MapStar = castlemist::model::Extractor::MapStar;
using MapSkyCard = castlemist::model::Extractor::MapSkyCard;

constexpr uint32_t kStarFile = 500, kAtlas = 501, kCardDay = 600, kCardNight = 601;
constexpr float kPi = 3.14159265358979323846f;

/// One mode, black opaque hemicube, day and night star density 1, no haze.
MapSky black_sky(TextureMap& tex) {
    MapSky sky = one_mode_sky();
    sky.modes.resize(4, sky.modes[0]);
    tex[kNE] = solid(8, 0, 0, 0, 255);
    tex[kSW] = solid(8, 0, 0, 0, 255);
    tex[kT] = solid(8, 0, 0, 0, 255);
    return sky;
}

/// §8.3 star centre, GW2 space: (cos e1 cos e0, -cos e1 sin e0, -sin e1).
void star_centre(float e0, float e1, float g[3]) {
    g[0] = std::cos(e1) * std::cos(e0);
    g[1] = -std::cos(e1) * std::sin(e0);
    g[2] = -std::sin(e1);
}

/// §9.2 card centre, GW2 space: (cos lat cos az, cos lat sin az, -sin lat).
void card_centre(float az, float lat, float g[3]) {
    g[0] = std::cos(lat) * std::cos(az);
    g[1] = std::cos(lat) * std::sin(az);
    g[2] = -std::sin(lat);
}

/// Unity direction at tangent offsets (@p a, @p b) from GW2 centre @p c along
/// GW2 axes @p eL / @p eD: the gnomonic point c + a*eL + b*eD, normalised.
void offset_dir(const float c[3], const float eL[3], const float eD[3], float a, float b, float u[3]) {
    float g[3];
    for (int i = 0; i < 3; ++i) g[i] = c[i] + a * eL[i] + b * eD[i];
    normalize3(g);
    to_unity(g, u);
}

/// A star field of one star with atlas rect u0..u1, v0..v1.
MapStars one_star(float e0, float e1, float scale, float u0 = 0, float u1 = 0.25f, float v0 = 0,
                  float v1 = 0.25f) {
    MapStars st;
    st.present = true;
    st.scale = scale;
    st.atlas = kAtlas;
    st.stars.push_back(MapStar{e0, e1, u0, u1, v0, v1});
    return st;
}

/// Sky with one texture card (day and night attributes alike).
MapSky card_sky(TextureMap& tex, float az, float latStored, float scale) {
    MapSky sky = black_sky(tex);
    MapSkyCard c;
    c.day.texture = kCardDay;
    c.day.azimuth = az;
    c.day.latitude = latStored;
    c.day.scale[0] = c.day.scale[1] = scale;
    c.day.density = 1;
    c.day.brightness = 1;
    c.day.textureUV[0] = 0; c.day.textureUV[1] = 1; c.day.textureUV[2] = 1; c.day.textureUV[3] = 0;
    c.night = c.day;
    sky.cards.push_back(c);
    return sky;
}

} // namespace

CM_TEST(skybake, star_lights_its_direction) {
    TextureMap tex;
    MapSky sky = black_sky(tex);
    sky.starFile = kStarFile;
    sky.params.dayStarDensity = 1;
    tex[kAtlas] = solid(16, 128, 128, 128, 255);
    const float e0 = 0.7f, e1 = 0.4f;
    MapStars st = one_star(e0, e1, 0.125f);
    BakeResult r = make_sky_sampler(sky, 0, tex, &st);
    CHECK(r.ok);
    CHECK(r.layers == (std::vector<std::string>{"base", "stars"}));
    float g[3], u[3];
    star_centre(e0, e1, g);
    to_unity(g, u);
    // §8.4 with tw = 0: add = 2 T.rgb^2 * att * StarDensity, att = 1 (no haze).
    const float t = 128.0f / 255.0f;
    CHECK_NEAR(r.radiance(u).r, 2 * t * t, 1e-3f);
    // 2 degrees away, in elevation and in azimuth: nothing.
    star_centre(e0, e1 + 2 * kDegToRad, g);
    to_unity(g, u);
    CHECK_EQ(max_channel(r.radiance(u)), 0.0f);
    star_centre(e0 + 2 * kDegToRad / std::cos(e1), e1, g);
    to_unity(g, u);
    CHECK_EQ(max_channel(r.radiance(u)), 0.0f);
    // §8.4: the twinkle phase is not reproducible; the bake says it used tw = 0.
    CHECK(any_warning(r, "stars:", "tw"));
}

CM_TEST(skybake, star_size_scales_with_one_over_f0) {
    TextureMap tex;
    tex[kAtlas] = solid(16, 255, 255, 255, 255);
    const float e0 = -0.3f, e1 = 0.9f;
    float c[3], eL[3], eD[3];
    star_centre(e0, e1, c);
    eL[0] = std::sin(e0); eL[1] = std::cos(e0); eL[2] = 0;          // §8.3 eL
    eD[0] = std::sin(e1) * std::cos(e0); eD[1] = -std::sin(e1) * std::sin(e0); eD[2] = std::cos(e1);
    for (float f0 : {24576.0f, 49152.0f}) {
        MapSky sky = black_sky(tex);
        sky.skyDistance = f0;
        sky.starFile = kStarFile;
        sky.params.dayStarDensity = 1;
        MapStars st = one_star(e0, e1, 0.5f, 0.0f, 0.5f, 0.0f, 0.25f);
        BakeResult r = make_sky_sampler(sky, 0, tex, &st);
        const float R = 0.5f * f0;
        const float au = 2500 * 0.5f * 0.5f / R, av = 2500 * 0.5f * 0.25f / R;
        float u[3];
        for (float k : {0.95f, -0.95f}) {
            offset_dir(c, eL, eD, k * au, 0, u);
            CHECK(r.radiance(u).r > 0.5f);
            offset_dir(c, eL, eD, 0, k * av, u);
            CHECK(r.radiance(u).r > 0.5f);
        }
        for (float k : {1.05f, -1.05f}) {
            offset_dir(c, eL, eD, k * au, 0, u);
            CHECK_EQ(r.radiance(u).r, 0.0f);
            offset_dir(c, eL, eD, 0, k * av, u);
            CHECK_EQ(r.radiance(u).r, 0.0f);
        }
    }
}

CM_TEST(skybake, star_sprite_is_upright_and_unmirrored) {
    // §8.3: +eL (north at e0 = 0) is the u0 side, +eD (down) the v1 side.
    TextureMap tex;
    MapSky sky = black_sky(tex);
    sky.starFile = kStarFile;
    sky.params.dayStarDensity = 1;
    Image atlas = solid(16, 0, 0, 0, 255);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            uint8_t* p = &atlas.rgba[(static_cast<size_t>(y) * 16 + x) * 4];
            p[0] = x < 8 ? 255 : 0;   // red: left half (u < 0.5)
            p[1] = y < 8 ? 255 : 0;   // green: top half (v < 0.5)
        }
    tex[kAtlas] = atlas;
    MapStars st = one_star(0, 0, 1.0f, 0, 1, 0, 1);
    BakeResult r = make_sky_sampler(sky, 0, tex, &st);
    const float au = 2500.0f / (0.5f * sky.skyDistance);
    float c[3] = {1, 0, 0}, eL[3] = {0, 1, 0}, eD[3] = {0, 0, 1}, u[3];
    offset_dir(c, eL, eD, 0.6f * au, -0.6f * au, u);   // north and up: u0, v0
    Rgb nw = r.radiance(u);
    CHECK(nw.r > 0.5f);
    CHECK(nw.g > 0.5f);
    offset_dir(c, eL, eD, -0.6f * au, 0.6f * au, u);   // south and down: u1, v1
    Rgb se = r.radiance(u);
    CHECK_EQ(se.r, 0.0f);
    CHECK_EQ(se.g, 0.0f);
}

CM_TEST(skybake, stars_add_to_the_base_with_haze_attenuation) {
    TextureMap tex;
    MapSky sky = black_sky(tex);
    tex[kNE] = solid(8, 77, 77, 77, 255);
    tex[kSW] = solid(8, 77, 77, 77, 255);
    tex[kT] = solid(8, 77, 77, 77, 255);
    tex[kAtlas] = solid(16, 100, 100, 100, 255);
    sky.starFile = kStarFile;
    sky.params.nightStarDensity = 0.5f;
    const float e0 = 2.0f, e1 = 0.5f;
    MapStars st = one_star(e0, e1, 0.125f);
    float g[3], u[3];
    star_centre(e0, e1, g);
    to_unity(g, u);
    const float base = 77.0f / 255.0f, t = 100.0f / 255.0f, add = 2 * t * t;
    BakeResult r = make_sky_sampler(sky, 1, tex, &st);   // night: night* values
    CHECK_NEAR(r.radiance(u).r, base + add * 0.5f, 1e-3f);
    // §8.4: att = 1 - (1 - f^2 (3 - 2f)) HazeDensity, f = saturate((|d.z| - HazeBottom) / HazeFalloff).
    sky.params.nightHazeDensity = 1.0f;
    sky.params.nightHazeBottom = 0.0f;
    sky.params.nightHazeFalloff = 1.0f;
    r = make_sky_sampler(sky, 1, tex, &st);
    const float f = std::sin(e1), att = 1 - (1 - f * f * (3 - 2 * f));
    CHECK_NEAR(r.radiance(u).r, base + add * 0.5f * att, 1e-3f);
    // Day density 0: the game hides the mesh; no stars layer for day.
    BakeResult d = make_sky_sampler(sky, 0, tex, &st);
    CHECK(d.layers == std::vector<std::string>{"base"});
    CHECK_NEAR(d.radiance(u).r, base, 1e-4f);
}

CM_TEST(skybake, sky_card_sits_at_azimuth_latitude) {
    // §9.2: az radians (0 = east, toward north), latitude stored 0..1 x pi/2;
    // §9.3: half-angle atan(1000 scale / F), F = F0.
    TextureMap tex;
    const float az = 1.0f, latStored = 0.3f, scale = 2.0f;
    MapSky sky = card_sky(tex, az, latStored, scale);
    constexpr int kTex = 16;
    tex[kCardDay] = solid(kTex, 255, 255, 255, 255);
    BakeResult r = make_sky_sampler(sky, 0, tex);
    CHECK(r.ok);
    CHECK(r.layers == (std::vector<std::string>{"base", "cards"}));
    const float lat = latStored * kPi / 2;
    float c[3], u[3];
    card_centre(az, lat, c);
    to_unity(c, u);
    CHECK_NEAR(r.radiance(u).r, 1.0f, 1e-4f);
    // Not at the mirrored azimuth or the unscaled latitude.
    card_centre(-az, lat, c);
    to_unity(c, u);
    CHECK_EQ(r.radiance(u).r, 0.0f);
    card_centre(az, latStored, c);
    to_unity(c, u);
    CHECK_EQ(r.radiance(u).r, 0.0f);
    // Edge within half a texel of tan = 1000 scale / F0.
    card_centre(az, lat, c);
    const float eL[3] = {-std::sin(az), std::cos(az), 0};
    const float eD[3] = {std::sin(lat) * std::cos(az), std::sin(lat) * std::sin(az), std::cos(lat)};
    const float tu = 1000 * scale / sky.skyDistance, texel = 2 * tu / kTex;
    for (float s : {1.0f, -1.0f}) {
        offset_dir(c, eL, eD, s * (tu - 0.5f * texel), 0, u);
        CHECK_NEAR(r.radiance(u).r, 1.0f, 1e-4f);
        offset_dir(c, eL, eD, s * (tu + 0.5f * texel), 0, u);
        CHECK_EQ(r.radiance(u).r, 0.0f);
        offset_dir(c, eL, eD, 0, s * (tu - 0.5f * texel), u);
        CHECK_NEAR(r.radiance(u).r, 1.0f, 1e-4f);
        offset_dir(c, eL, eD, 0, s * (tu + 0.5f * texel), u);
        CHECK_EQ(r.radiance(u).r, 0.0f);
    }
    CHECK(any_warning(r, "sky cards:", "UNPROVEN"));
    CHECK(any_warning(r, "layer order", "UNPROVEN"));
}

CM_TEST(skybake, sky_card_texture_uv_crop_and_orientation) {
    // §9.3: textureUV = (uLeft, uRight, 1 - vTop, 1 - vBottom); (0,1,1,0) is the
    // whole texture upright and unmirrored (left = +eL, top = up).
    TextureMap tex;
    const float az = -2.0f, latStored = 0.5f;
    MapSky sky = card_sky(tex, az, latStored, 1.0f);
    Image quad = solid(16, 0, 0, 0, 255);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            uint8_t* p = &quad.rgba[(static_cast<size_t>(y) * 16 + x) * 4];
            const bool right = x >= 8, bottom = y >= 8;
            p[0] = (!right && !bottom) ? 255 : 0;   // top-left red
            p[1] = (right && !bottom) ? 255 : 0;    // top-right green
            p[2] = (!right && bottom) ? 255 : 0;    // bottom-left blue
        }
    tex[kCardDay] = quad;
    const float lat = latStored * kPi / 2;
    float c[3], u[3];
    card_centre(az, lat, c);
    const float eL[3] = {-std::sin(az), std::cos(az), 0};
    const float eD[3] = {std::sin(lat) * std::cos(az), std::sin(lat) * std::sin(az), std::cos(lat)};
    const float tu = 1000.0f / sky.skyDistance;
    {
        BakeResult r = make_sky_sampler(sky, 0, tex);
        offset_dir(c, eL, eD, 0.5f * tu, -0.5f * tu, u);    // left, up
        Rgb tl = r.radiance(u);
        CHECK(tl.r > 0.9f && tl.g < 0.1f && tl.b < 0.1f);
        offset_dir(c, eL, eD, -0.5f * tu, -0.5f * tu, u);   // right, up
        Rgb tr = r.radiance(u);
        CHECK(tr.g > 0.9f && tr.r < 0.1f);
        offset_dir(c, eL, eD, 0.5f * tu, 0.5f * tu, u);     // left, down
        Rgb bl = r.radiance(u);
        CHECK(bl.b > 0.9f && bl.r < 0.1f);
    }
    // (0.5, 1, 1, 0.5): u 0.5..1, v 0..0.5 -> the top-right (green) quadrant fills the card.
    sky.cards[0].day.textureUV[0] = 0.5f;
    sky.cards[0].day.textureUV[1] = 1.0f;
    sky.cards[0].day.textureUV[2] = 1.0f;
    sky.cards[0].day.textureUV[3] = 0.5f;
    BakeResult r = make_sky_sampler(sky, 0, tex);
    for (float a : {0.8f, 0.0f, -0.8f})
        for (float b : {0.8f, 0.0f, -0.8f}) {
            offset_dir(c, eL, eD, a * tu, b * tu, u);
            Rgb p = r.radiance(u);
            CHECK(p.g > 0.9f && p.r < 0.1f && p.b < 0.1f);
        }
}

CM_TEST(skybake, sky_card_alpha_blends_over_the_base) {
    // §9.4/§9.5 reduced form: rgb = T.rgb * brightness, a = T.a * density,
    // dst = rgb a + dst (1 - a) (SRC_ALPHA, INV_SRC_ALPHA).
    TextureMap tex;
    const float az = 0.4f, latStored = 0.2f;
    MapSky sky = card_sky(tex, az, latStored, 1.0f);
    tex[kNE] = solid(8, 77, 77, 77, 255);
    tex[kSW] = solid(8, 77, 77, 77, 255);
    tex[kT] = solid(8, 77, 77, 77, 255);
    tex[kCardDay] = solid(8, 100, 0, 0, 128);
    sky.cards[0].day.density = 0.5f;
    sky.cards[0].day.brightness = 2.0f;
    BakeResult r = make_sky_sampler(sky, 0, tex);
    float c[3], u[3];
    card_centre(az, latStored * kPi / 2, c);
    to_unity(c, u);
    const float base = 77.0f / 255.0f, a = 128.0f / 255.0f * 0.5f, red = 100.0f / 255.0f * 2.0f;
    Rgb p = r.radiance(u);
    CHECK_NEAR(p.r, red * a + base * (1 - a), 1e-3f);
    CHECK_NEAR(p.g, base * (1 - a), 1e-3f);
}

CM_TEST(skybake, sky_card_day_and_night_attributes_follow_mode) {
    // §3: modes 0/2 use `day` (t = 1), modes 1/3 `night` (t = 0).
    TextureMap tex;
    MapSky sky = card_sky(tex, 0.0f, 0.2f, 1.0f);
    sky.cards[0].night.texture = kCardNight;
    sky.cards[0].night.azimuth = kPi;
    tex[kCardDay] = solid(8, 255, 0, 0, 255);
    tex[kCardNight] = solid(8, 0, 0, 255, 255);
    float dayDir[3], nightDir[3], g[3];
    card_centre(0.0f, 0.2f * kPi / 2, g);
    to_unity(g, dayDir);
    card_centre(kPi, 0.2f * kPi / 2, g);
    to_unity(g, nightDir);
    for (size_t mode = 0; mode < 4; ++mode) {
        BakeResult r = make_sky_sampler(sky, mode, tex);
        const bool day = mode % 2 == 0;
        Rgb atDay = r.radiance(dayDir), atNight = r.radiance(nightDir);
        CHECK_NEAR(atDay.r, day ? 1.0f : 0.0f, 1e-4f);
        CHECK_NEAR(atNight.b, day ? 0.0f : 1.0f, 1e-4f);
    }
}

CM_TEST(skybake, haze_dominated_cards_are_left_out_and_warned) {
    // §9.4: minHaze lifts the haze weight h toward FogColorFar (UNPROVEN); the
    // reduced form would draw such a card un-hazed, so it stays out.
    TextureMap tex;
    MapSky sky = card_sky(tex, 0.0f, 0.2f, 1.0f);
    tex[kCardDay] = solid(8, 255, 255, 255, 255);
    float g[3], u[3];
    card_centre(0.0f, 0.2f * kPi / 2, g);
    to_unity(g, u);
    sky.cards[0].day.minHaze = 0.73f;
    BakeResult r = make_sky_sampler(sky, 0, tex);
    CHECK(r.layers == std::vector<std::string>{"base"});
    CHECK(any_warning(r, "card 0", "minHaze > 0: haze-dominated, FogColorFar UNPROVEN (gw2-sky.md §9.4)"));
    CHECK_EQ(r.radiance(u).r, 0.0f);
    CHECK(r.cardTextures.empty());
    sky.cards[0].day.minHaze = 0.0f;
    r = make_sky_sampler(sky, 0, tex);
    CHECK(r.layers == (std::vector<std::string>{"base", "cards"}));
    CHECK_NEAR(r.radiance(u).r, 1.0f, 1e-4f);
    CHECK_FALSE(any_warning(r, "minHaze"));
}

CM_TEST(skybake, material_cards_are_left_out_and_warned) {
    TextureMap tex;
    MapSky sky = card_sky(tex, 0.0f, 0.2f, 1.0f);
    sky.cards[0].day.texture = 0;
    sky.cards[0].night.texture = 0;
    sky.cards[0].materialFile = 3135800;
    BakeResult r = make_sky_sampler(sky, 0, tex);
    CHECK(r.ok);
    CHECK(r.layers == std::vector<std::string>{"base"});
    CHECK(any_warning(r, "material", "UNPROVEN"));
    CHECK(any_warning(r, "3135800"));
}

CM_TEST(skybake, unproven_layers_are_warned_not_baked) {
    TextureMap tex;
    tex[kNE] = solid(8, 128, 128, 128, 255);
    tex[kSW] = solid(8, 128, 128, 128, 255);
    tex[kT] = solid(8, 128, 128, 128, 255);
    float d[3] = {0.3f, 0.5f, 0.81f};
    normalize3(d);

    MapSky plain = one_mode_sky();
    plain.modes.push_back(plain.modes[0]);
    Rgb base = make_sky_sampler(plain, 0, tex).radiance(d);

    // Clouds (§10.5), haze and sun glow (§5) stay out; a star file that was
    // not read and a card texture that did not decode are named.
    MapSky sky = plain;
    sky.starFile = 187544;
    sky.params.dayStarDensity = sky.params.nightStarDensity = 1;
    sky.clouds.resize(1);
    sky.clouds[0].texture = 77;
    sky.cards.resize(1);
    sky.cards[0].day.texture = 78;
    sky.cards[0].day.density = 1;
    sky.cards[0].night = sky.cards[0].day;
    sky.params.dayHazeDensity = 0.5f;
    sky.params.dayLightIntensity = 0.7f;
    sky.params.nightHazeDensity = 0.5f;
    sky.params.nightLightIntensity = 0.7f;
    for (size_t mode = 0; mode < 2; ++mode) {
        BakeResult r = make_sky_sampler(sky, mode, tex);
        CHECK(r.ok);
        CHECK(r.layers == std::vector<std::string>{"base"});
        CHECK(any_warning(r, "stars:", "187544"));
        CHECK(has_warning(r, "clouds"));
        CHECK(any_warning(r, "sky cards:", "78"));
        CHECK(has_warning(r, "haze"));
        CHECK(has_warning(r, "sun glow"));
        CHECK_EQ(other_warnings(r).size(), size_t(5));
        Rgb c = r.radiance(d);                  // left out: base colour alone
        CHECK_NEAR(c.r, base.r, 1e-6f);
        CHECK_NEAR(c.g, base.g, 1e-6f);
        CHECK_NEAR(c.b, base.b, 1e-6f);
    }
    // Haze is warned only for the mode whose parameter set (§3) has it.
    MapSky dayHaze = plain;
    dayHaze.params.dayHazeDensity = 0.5f;
    CHECK(has_warning(make_sky_sampler(dayHaze, 0, tex), "haze"));
    CHECK(other_warnings(make_sky_sampler(dayHaze, 1, tex)).empty());
    // A map without those layers gets no such warnings.
    CHECK(other_warnings(make_sky_sampler(plain, 0, tex)).empty());
}

// ---------------------------------------------------------------------------
// Approximate sky (gw2-sky.md amendment 2026-10-17)
// ---------------------------------------------------------------------------

namespace {

using Extractor = castlemist::model::Extractor;

/// Approx inputs with a known FogColorFar and no sun.
ApproxInputs fog_inputs(float r, float g, float b) {
    ApproxInputs a;
    a.haveFog = true;
    a.fogFar[0] = r; a.fogFar[1] = g; a.fogFar[2] = b; a.fogFar[3] = 1;
    a.labels.push_back({"FogColorFar", InputSource::Derived, "(test)", "test fog"});
    return a;
}

/// The Labyrinth's sky params: Brightness 0, full haze below ~0.37 elevation sine.
void labyrinth_params(MapSky& sky) {
    for (float* p : {&sky.params.dayBrightness, &sky.params.nightBrightness}) *p = 0;
    sky.params.dayHazeBottom = sky.params.nightHazeBottom = 0.171598f;
    sky.params.dayHazeFalloff = sky.params.nightHazeFalloff = 0.199211f;
    sky.params.dayHazeDensity = sky.params.nightHazeDensity = 1;
}

} // namespace

// Without approx inputs the bake is the proven one, pixel for pixel.
CM_TEST(skyapprox, no_inputs_is_the_proven_bake) {
    TextureMap tex;
    MapSky sky = card_sky(tex, 0.3f, 0.2f, 3.0f);
    tex[kCardDay] = solid(8, 200, 100, 50, 180);
    sky.clouds.resize(1);
    sky.params.dayHazeDensity = 0.5f;
    BakeResult a = make_sky_sampler(sky, 0, tex);
    BakeResult b = make_sky_sampler(sky, 0, tex, nullptr, nullptr);
    CHECK(a.warnings == b.warnings);
    CHECK(a.layers == b.layers);
    for (int i = 0; i < 64; ++i) {
        float u[3];
        unity_dir(i * 37.0f, -20.0f + i * 1.7f, u);
        Rgb x = a.radiance(u), y = b.radiance(u);
        CHECK_EQ(x.r, y.r);
        CHECK_EQ(x.g, y.g);
        CHECK_EQ(x.b, y.b);
    }
}

// §5 haze: out = lerp(col, FogColorFar, (1 - smoothstep) * HazeDensity) over
// max(n.z, 0); with Brightness 0 the sky is FogColorFar at and below the
// horizon and black above HazeBottom + HazeFalloff.
CM_TEST(skyapprox, base_haze_goes_to_fog_colour_at_the_horizon) {
    TextureMap tex;
    MapSky sky = black_sky(tex);
    labyrinth_params(sky);
    ApproxInputs in = fog_inputs(0.23f, 0.51f, 0.35f);
    BakeResult r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    CHECK(r.ok);
    CHECK(r.layers == (std::vector<std::string>{"base", "haze"}));
    float u[3];
    unity_dir(10.0f, 0.0f, u);
    Rgb h = r.radiance(u);
    CHECK_NEAR(h.r, 0.23f, 1e-5f);
    CHECK_NEAR(h.g, 0.51f, 1e-5f);
    CHECK_NEAR(h.b, 0.35f, 1e-5f);
    unity_dir(10.0f, -30.0f, u);   // below: n.z clamps to 0
    CHECK_NEAR(r.radiance(u).g, 0.51f, 1e-5f);
    unity_dir(10.0f, 40.0f, u);    // sin 40 = 0.64 > 0.37
    CHECK_EQ(r.radiance(u).g, 0.0f);
    unity_dir(10.0f, asinf(0.171598f + 0.5f * 0.199211f) / kDegToRad, u);   // f = 0.5: weight 0.5
    CHECK_NEAR(r.radiance(u).g, 0.51f * 0.5f, 1e-3f);
    CHECK(any_warning(r, "approx input: FogColorFar", "derived from static code"));
    CHECK_FALSE(any_warning(r, "haze: inputs UNPROVEN"));
}

// No FogColorFar: no haze, said so.
CM_TEST(skyapprox, missing_fog_leaves_haze_out) {
    TextureMap tex;
    MapSky sky = black_sky(tex);
    labyrinth_params(sky);
    ApproxInputs in;
    BakeResult r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    CHECK(r.layers == std::vector<std::string>{"base"});
    CHECK(any_warning(r, "haze: no FogColorFar"));
    float u[3];
    unity_dir(0.0f, 0.0f, u);
    CHECK_EQ(r.radiance(u).g, 0.0f);
}

// §9.4: a haze-dominated card (minHaze 1) draws FogColorFar * brightness
// with alpha T.a * density, instead of being left out.
CM_TEST(skyapprox, haze_dominated_card_takes_the_fog_colour) {
    TextureMap tex;
    MapSky sky = card_sky(tex, 0.0f, 0.5f, 3.0f);
    tex[kCardDay] = solid(8, 255, 0, 0, 255);
    sky.cards[0].day.minHaze = 1.0f;
    sky.cards[0].day.brightness = 2.0f;
    sky.cards[0].day.density = 0.5f;
    ApproxInputs in = fog_inputs(0.2f, 0.3f, 0.4f);
    BakeResult r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    CHECK(r.layers == (std::vector<std::string>{"base", "cards"}));
    float g[3], u[3];
    card_centre(0.0f, 0.5f * kPi / 2, g);
    to_unity(g, u);
    Rgb c = r.radiance(u);
    CHECK_NEAR(c.r, 0.2f * 2 * 0.5f, 1e-4f);   // base black, alpha 0.5
    CHECK_NEAR(c.g, 0.3f * 2 * 0.5f, 1e-4f);
    CHECK_NEAR(c.b, 0.4f * 2 * 0.5f, 1e-4f);
}

// §10.5: an opaque cloud plane overhead covers the zenith with its texture
// (haze 0, no light), and never reaches the horizon.
CM_TEST(skyapprox, cloud_layer_covers_the_zenith) {
    TextureMap tex;
    MapSky sky = black_sky(tex);
    sky.skyDistance = 24576;
    Extractor::MapSkyCloudLayer L;
    L.texture = 90;
    L.altitude = 5000;
    L.extent = 1;
    L.scale = 1;
    Extractor::MapSkyCloudAttr A;
    A.brightness = 1;
    A.density = 1;
    L.attributes = {A, A, A};
    sky.clouds.push_back(L);
    tex[90] = solid(8, 100, 150, 200, 255);
    ApproxInputs in = fog_inputs(0, 0, 0);
    in.cameraZ = 0;
    BakeResult r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    CHECK(r.layers == (std::vector<std::string>{"base", "clouds"}));
    float u[3] = {0, 1, 0};
    Rgb c = r.radiance(u);
    CHECK_NEAR(c.r, 100 / 255.0f, 2e-3f);
    CHECK_NEAR(c.b, 200 / 255.0f, 2e-3f);
    unity_dir(0.0f, 1.0f, u);   // 1 degree up: the plane is 286000 units away, past F m
    CHECK_EQ(r.radiance(u).r, 0.0f);
    // §10.4 distance fog: plane 5000 away, distRange 0..10000: fz = 0.5, so
    // half of the layer's haze 1 goes to FogColorFar.
    sky.clouds[0].attributes[0].haze = 1;
    ApproxInputs fogged = fog_inputs(1, 0, 0);
    fogged.haveFogDist = true;
    fogged.fogDist[0] = 0;
    fogged.fogDist[1] = 10000;
    float zen[3] = {0, 1, 0};
    Rgb fc = make_sky_sampler(sky, 0, tex, nullptr, &fogged).radiance(zen);
    CHECK_NEAR(fc.r, 0.5f + 0.5f * 100 / 255.0f, 3e-3f);
    CHECK_NEAR(fc.b, 0.5f * 200 / 255.0f, 3e-3f);
    // Camera above the plane: the layer is below, the sky above stays black.
    in.cameraZ = -6000;
    r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    float up[3] = {0, 1, 0};
    CHECK_EQ(r.radiance(up).r, 0.0f);
}

// The flow-fire material card (AMAT 1262294) is drawn; other materials stay out.
CM_TEST(skyapprox, flow_fire_material_card_is_drawn_others_are_not) {
    TextureMap tex;
    MapSky sky = card_sky(tex, 0.0f, 1.0f, 50.0f);   // overhead
    MapSkyCard& c = sky.cards[0];
    c.day.texture = c.night.texture = 0;
    c.materialFile = kFlowFireMaterial;
    c.day.hazeDensity = c.night.hazeDensity = 0;
    for (uint32_t id = 700; id < 705; ++id) {
        tex[id] = solid(8, 128, 255, 128, 255);
        Extractor::MapSkyCard::Texture t;
        t.fileId = id;
        c.materialTextures.push_back(t);
    }
    auto constant = [&](const char* name, float x, float y, float z, float w) {
        // base-23 Token of a <= 7-letter name (gw2-uniform-hash.md)
        static const std::string kAlpha = "abcdefghiklmnopvrstuwxy";
        uint32_t v = 0, mul = 1;
        for (const char* p = name; *p; ++p) { v += static_cast<uint32_t>(kAlpha.find(*p)) * mul; mul *= 23; }
        Extractor::MapSkyCard::Constant k;
        k.token = v + 0x30000000u;
        k.value[0] = x; k.value[1] = y; k.value[2] = z; k.value[3] = w;
        c.materialConstants.push_back(k);
    };
    constant("colorl", 0.6f, 0.5f, 0.2f, 1);
    constant("colorh", 0.6f, 0.1f, 0.0f, 1);
    constant("fireduv", 0, 0, 0, 1);
    constant("flowuv", 0, 0, 1, 1);
    constant("flowbuv", 0, 0, 1, 1);
    constant("ramprmp", 1, 1, 0, 1);
    constant("opacity", 1, 1, 1, 1);
    ApproxInputs in = fog_inputs(0, 0, 0);
    BakeResult r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    CHECK(r.layers == (std::vector<std::string>{"base", "cards"}));
    float up[3] = {0, 1, 0};
    Rgb col = r.radiance(up);
    CHECK(col.r > 0.05f);
    CHECK(col.r > col.b);
    CHECK(any_warning(r, "card 0", "transcribed PS 12"));
    c.materialFile = 3135800;
    r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    CHECK(r.layers == std::vector<std::string>{"base"});
    CHECK(any_warning(r, "3135800", "no transcribed shader"));
    CHECK_EQ(r.radiance(up).r, 0.0f);
}

// §5 sun glow with LightIntensity: col = T + w (G - T) changes a lit texel.
CM_TEST(skyapprox, sun_glow_changes_the_base_with_light_intensity) {
    TextureMap tex;
    tex[kNE] = solid(8, 128, 128, 128, 255);
    tex[kSW] = solid(8, 128, 128, 128, 255);
    tex[kT] = solid(8, 128, 128, 128, 255);
    MapSky sky = one_mode_sky();
    sky.params.dayLightIntensity = 1;
    ApproxInputs in;
    in.haveSun = true;
    in.sunColor[0] = 1; in.sunColor[1] = 0.5f; in.sunColor[2] = 0.25f;
    in.sunDir[0] = 0; in.sunDir[1] = 0; in.sunDir[2] = 1;   // straight down
    float up[3] = {0, 1, 0};
    BakeResult r = make_sky_sampler(sky, 0, tex, nullptr, &in);
    CHECK(r.layers == (std::vector<std::string>{"base", "sun glow"}));
    // Looking up, n = -view = (0, 0, 1): g = ((1 - 1) + 1 * 1) * (1 * 0.25 + 0.75)^2 = 1,
    // so C = sunClr and col = T + 1 * (X - T) = X.
    const float T = 128 / 255.0f, g = 1.0f, lum = T;
    auto expect = [&](float C) {
        const float X = C * T + lum * lum * (T + C - 2 * C * T);
        const float M = 0.5f * X + 0.5f * T;
        return T + ((M + (X - M) * g) - T);
    };
    Rgb c = r.radiance(up);
    CHECK_NEAR(c.r, expect(1.0f), 1e-4f);
    CHECK_NEAR(c.g, expect(0.5f), 1e-4f);
    CHECK(c.r > c.g);
}

// ---------------------------------------------------------------------------
// Skybox export, pure stage: hand-built SkyInputs, output under the temp dir.
// ---------------------------------------------------------------------------

namespace {

namespace fs = std::filesystem;

/// A fresh, empty parent folder for one test.
fs::path export_parent(const char* test) {
    fs::path p = fs::path(CM_TEST_SCRATCH_DIR) / "skyexport" / test;   // under the build tree
    std::error_code ec;
    castlemist::exportgltf::remove_tree(p, ec);   // remove_all fails past MAX_PATH (long_path.h)
    fs::create_directories(p);
    return p;
}

bool png_size(const fs::path& p, int& w, int& h) {
    int comp = 0;
    return stbi_info(p.string().c_str(), &w, &h, &comp) != 0;
}

nlohmann::json read_json(const fs::path& p) {
    std::ifstream f(p);
    return nlohmann::json::parse(f, nullptr, false);
}

bool any_contains(const nlohmann::json& arr, const std::string& needle) {
    if (!arr.is_array()) return false;
    for (const auto& w : arr)
        if (w.is_string() && w.get<std::string>().find(needle) != std::string::npos) return true;
    return false;
}

/// One panorama mode (NE/SW/T = 11/12/13), all three decoded (8x8).
SkyInputs panorama_inputs() {
    SkyInputs in;
    in.sky = one_mode_sky();
    in.sky.envVersion = 76;
    in.textures[kNE] = solid(8, 200, 100, 50, 255);
    in.textures[kSW] = solid(8, 50, 100, 200, 255);
    in.textures[kT] = solid(8, 255, 255, 255, 255);
    in.mapFileId = 999;
    return in;
}

constexpr uint32_t kCube = 100;   // cube faces 100..105, stored order E W N S B T

SkyInputs cube_inputs() {
    SkyInputs in;
    in.sky.present = true;
    MapSkyMode m;
    for (uint32_t i = 0; i < 6; ++i) {
        m.cube[i] = kCube + i;
        in.textures[kCube + i] = solid(8, static_cast<uint8_t>(40 * i), 0, 0, 255);
    }
    in.sky.modes.push_back(m);
    return in;
}

const char* const kFaceFiles[] = {"px", "nx", "py", "ny", "pz", "nz"};

} // namespace

CM_TEST(skyexport, mode_names) {
    MapSky s = one_mode_sky();
    s.modes.resize(4, s.modes[0]);
    const auto names = [&] { return mode_name(s, 0) + " " + mode_name(s, 1) + " " + mode_name(s, 2) + " " + mode_name(s, 3); };
    CHECK_EQ(names(), std::string("day night mode2 mode3"));
    s.params.flags = 1;   // the map shows sets 2 and 3
    CHECK_EQ(names(), std::string("mode0 mode1 day night"));
    s.modes[3] = {};      // no night picture there: set 1 stays the night
    CHECK_EQ(names(), std::string("mode0 night day mode3"));
}

CM_TEST(skyexport, no_sky_writes_nothing) {
    const castlemist::test::FsSandbox sb("skyexport", "no_sky", true);
    fs::path parent = sb.dir;
    SkyInputs in;   // sky.present == false
    SkyExportReport r = write_skybox(in, parent.string(), "Sky");
    CHECK_FALSE(r.ok);
    CHECK_EQ(r.error, std::string("no sky"));
    CHECK_FALSE(fs::exists(parent / "Sky"));

    // present, but no mode has a whole panorama or cube
    in.sky.present = true;
    in.sky.modes.resize(2);
    in.sky.modes[0].ne = 5;
    r = write_skybox(in, parent.string(), "Sky");
    CHECK_FALSE(r.ok);
    CHECK_EQ(r.error, std::string("no sky"));
    CHECK_FALSE(fs::exists(parent / "Sky"));
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skyexport, panorama_mode_writes_baked_files) {
    const castlemist::test::FsSandbox sb("skyexport", "panorama", true);
    fs::path parent = sb.dir;
    SkyExportOptions opt;
    opt.faceSize = 16;
    opt.equirectWidth = 32;
    SkyExportReport r = write_skybox(panorama_inputs(), parent.string(), "Sky", opt);
    CHECK(r.ok);
    CHECK_EQ(r.modesWritten, 1);
    CHECK_EQ(r.rawSkyboxes, 0);
    CHECK(fs::path(r.folder) == parent / "Sky");
    fs::path day = parent / "Sky" / "day";
    int w = 0, h = 0;
    CHECK(png_size(day / "baked" / "equirect.png", w, h));
    CHECK_EQ(w, 32);
    CHECK_EQ(h, 16);
    for (const char* f : kFaceFiles) {
        w = h = 0;
        CHECK(png_size(day / "baked" / (std::string(f) + ".png"), w, h));
        CHECK_EQ(w, 16);
        CHECK_EQ(h, 16);
    }
    CHECK_FALSE(fs::exists(day / "skybox"));

    nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    CHECK(j.is_object());
    CHECK_EQ(j["map"].get<int>(), 999);
    CHECK_EQ(j["envVersion"].get<int>(), 76);
    CHECK_EQ(j["modes"].size(), size_t(1));
    const auto& m = j["modes"][0];
    CHECK_EQ(m["name"].get<std::string>(), std::string("day"));
    CHECK(m["aliasOf"].is_null());
    CHECK(m["baked"].get<bool>());
    CHECK_FALSE(m["skybox"].get<bool>());
    CHECK(m["layers"] == nlohmann::json::array({"base"}));
    CHECK_EQ(m["sources"]["ne"].get<int>(), int(kNE));
    CHECK_EQ(m["sources"]["sw"].get<int>(), int(kSW));
    CHECK_EQ(m["sources"]["top"].get<int>(), int(kT));
    CHECK(m["sources"]["cube"].is_null());
    CHECK_EQ(m["unitySlots"]["px"].get<std::string>(), std::string("_LeftTex"));
    CHECK(m["sun"].is_null());   // no env light in these inputs
    CHECK(j["warnings"].is_array());
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skyexport, day_mode_carries_the_env_sun) {
    const castlemist::test::FsSandbox sb("skyexport", "sun", true);
    fs::path parent = sb.dir;
    SkyInputs in = panorama_inputs();
    in.sky.modes.push_back(in.sky.modes[0]);
    in.sky.modes[1].ne = kSW;   // night differs from day
    in.daySun.present = true;
    in.daySun.sunDir[0] = 0; in.daySun.sunDir[1] = 0; in.daySun.sunDir[2] = -1;   // GW2 up
    in.daySun.sunColor[0] = 1; in.daySun.sunColor[1] = 0.5f; in.daySun.sunColor[2] = 0.25f;
    in.daySun.sunIntensity = 2.0f;
    SkyExportReport r = write_skybox(in, parent.string(), "Sky", SkyExportOptions{8, 16});
    CHECK(r.ok);
    nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    const auto& sun = j["modes"][0]["sun"];
    CHECK(sun.is_object());
    CHECK_NEAR(sun["direction"][0].get<float>(), 0.0f, 1e-6f);
    CHECK_NEAR(sun["direction"][1].get<float>(), 1.0f, 1e-6f);   // Unity up
    CHECK_NEAR(sun["direction"][2].get<float>(), 0.0f, 1e-6f);
    CHECK_NEAR(sun["color"][1].get<float>(), 0.5f, 1e-6f);
    CHECK_NEAR(sun["intensity"].get<float>(), 2.0f, 1e-6f);
    CHECK(j["modes"][1]["sun"].is_null());
    CHECK(sb.intact());
    fs::remove_all(parent);
}

// A flagged map's "day" and "night" folders hold sets 2 and 3, first in sky.json; the sets it never shows follow.
CM_TEST(skyexport, flagged_map_exports_the_pictures_it_shows) {
    const castlemist::test::FsSandbox sb("skyexport", "flag", true);
    fs::path parent = sb.dir;
    SkyInputs in = panorama_inputs();
    in.sky.modes.resize(4, in.sky.modes[0]);
    in.sky.modes[2].top = in.sky.modes[2].ne = in.sky.modes[2].sw = kNE;
    in.sky.modes[3].top = in.sky.modes[3].ne = in.sky.modes[3].sw = kSW;
    in.sky.params.flags = 1;
    in.daySun.present = true;
    SkyExportReport r = write_skybox(in, parent.string(), "Sky", SkyExportOptions{8, 16});
    CHECK(r.ok);
    const nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    CHECK_EQ(j["modes"].size(), size_t(4));
    const std::pair<const char*, int> want[] = {{"day", 2}, {"night", 3}, {"mode0", 0}, {"mode1", 1}};
    for (size_t i = 0; i < 4 && i < j["modes"].size(); ++i) {
        CHECK_EQ(j["modes"][i]["name"].get<std::string>(), std::string(want[i].first));
        CHECK_EQ(j["modes"][i]["set"].get<int>(), want[i].second);
    }
    CHECK(j["modes"][0]["sun"].is_object());
    CHECK(j["modes"][2]["sun"].is_null());
    CHECK_EQ(j["modes"][3]["aliasOf"].get<std::string>(), std::string("mode0"));
    const auto red = [&](const char* mode) {
        int w = 0, h = 0, comp = 0, out = -1;
        const std::string path = (parent / "Sky" / mode / "baked" / "py.png").string();
        if (unsigned char* px = stbi_load(path.c_str(), &w, &h, &comp, 4)) {
            out = px[(static_cast<size_t>(h / 2) * w + w / 2) * 4];
            stbi_image_free(px);
        }
        return out;
    };
    CHECK_EQ(red("day"), 200);
    CHECK_EQ(red("night"), 50);
    CHECK_EQ(red("mode0"), 255);
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skyexport, cube_mode_writes_raw_and_baked_faces) {
    const castlemist::test::FsSandbox sb("skyexport", "cube", true);
    fs::path parent = sb.dir;
    SkyInputs in = cube_inputs();
    in.sky.params.dayBrightness = 1;
    SkyExportReport r = write_skybox(in, parent.string(), "Sky", SkyExportOptions{16, 32});
    CHECK(r.ok);
    CHECK_EQ(r.rawSkyboxes, 1);
    CHECK_EQ(r.modesWritten, 1);
    fs::path day = parent / "Sky" / "day";
    for (const char* f : kFaceFiles) {
        int w = 0, h = 0;
        CHECK(png_size(day / "skybox" / (std::string(f) + ".png"), w, h));
        CHECK_EQ(w, 8);
        CHECK_EQ(h, 8);
    }
    // gw2-sky.md §6: E->px W->nx N->pz S->nz B->ny T->py, pixels untouched.
    const std::pair<const char*, int> expect[] = {
        {"px", 0}, {"nx", 1}, {"pz", 2}, {"nz", 3}, {"ny", 4}, {"py", 5}};
    for (const auto& [f, stored] : expect) {
        int w = 0, h = 0, comp = 0;
        std::string path = (day / "skybox" / (std::string(f) + ".png")).string();
        unsigned char* px = stbi_load(path.c_str(), &w, &h, &comp, 4);
        CHECK(px != nullptr);
        if (!px) continue;
        CHECK_EQ(int(px[0]), 40 * stored);
        stbi_image_free(px);
    }
    // The baked pictures come from the same six sides: the top one is overhead.
    CHECK(fs::exists(day / "baked" / "equirect.png"));
    {
        int w = 0, h = 0, comp = 0;
        unsigned char* px = stbi_load((day / "baked" / "py.png").string().c_str(), &w, &h, &comp, 4);
        CHECK(px != nullptr);
        if (px) CHECK_EQ(int(px[(static_cast<size_t>(h / 2) * w + w / 2) * 4]), 40 * 5);
        stbi_image_free(px);
    }
    nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    CHECK(j["modes"][0]["skybox"].get<bool>());
    CHECK(j["modes"][0]["baked"].get<bool>());
    CHECK_EQ(j["modes"][0]["sources"]["cube"]["E"].get<int>(), int(kCube));
    CHECK_EQ(j["modes"][0]["sources"]["cube"]["T"].get<int>(), int(kCube + 5));
    CHECK_EQ(j["modes"][0]["warnings"].size(), size_t(1));   // one note: the ground fill
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skyexport, duplicate_modes_alias) {
    const castlemist::test::FsSandbox sb("skyexport", "alias", true);
    fs::path parent = sb.dir;
    SkyInputs in = panorama_inputs();
    in.sky.modes.resize(4, in.sky.modes[0]);
    in.sky.modes[1].ne = kSW;             // night and mode2 differ from day
    in.sky.modes[2].sw = kNE;
    const SkyExportOptions opt{8, 16};
    SkyExportReport r = write_skybox(in, parent.string(), "Sky", opt);
    CHECK(r.ok);
    CHECK_EQ(r.modesWritten, 3);
    CHECK_FALSE(fs::exists(parent / "Sky" / "mode3"));
    CHECK(fs::exists(parent / "Sky" / "mode2" / "baked" / "equirect.png"));
    nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    CHECK_EQ(j["modes"].size(), size_t(4));
    CHECK_EQ(j["modes"][3]["aliasOf"].get<std::string>(), std::string("day"));
    CHECK(j["modes"][2]["aliasOf"].is_null());

    // Same textures but a different Brightness (mode 3 uses night*): no alias.
    in.sky.params.nightBrightness = 0.5f;
    r = write_skybox(in, parent.string(), "Sky", opt);
    CHECK(r.ok);
    CHECK_EQ(r.modesWritten, 4);
    CHECK(fs::exists(parent / "Sky" / "mode3" / "baked" / "equirect.png"));
    j = read_json(parent / "Sky" / "sky.json");
    CHECK(j["modes"][3]["aliasOf"].is_null());
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skyexport, sky_json_lists_baked_star_and_card_sources) {
    const castlemist::test::FsSandbox sb("skyexport", "sources", true);
    fs::path parent = sb.dir;
    SkyInputs in = panorama_inputs();
    in.sky.modes.push_back(in.sky.modes[0]);
    in.sky.skyDistance = 36864;
    in.sky.starFile = kStarFile;
    in.sky.params.nightStarDensity = 1;   // stars at night only
    in.stars = one_star(1.0f, 0.5f, 0.125f);
    in.textures[kAtlas] = solid(16, 255, 255, 255, 255);
    MapSkyCard c;
    c.day.texture = kCardDay;
    c.day.density = 1;
    c.day.brightness = 1;
    c.day.scale[0] = c.day.scale[1] = 1;
    c.night = c.day;
    c.night.texture = kCardNight;
    in.sky.cards.push_back(c);
    in.textures[kCardDay] = solid(8, 255, 0, 0, 255);
    in.textures[kCardNight] = solid(8, 0, 0, 255, 255);
    SkyExportReport r = write_skybox(in, parent.string(), "Sky", SkyExportOptions{8, 16});
    CHECK(r.ok);
    // Same hemicube and Brightness, but night has stars and its own card: no alias.
    CHECK_EQ(r.modesWritten, 2);
    nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    const auto& day = j["modes"][0];
    const auto& night = j["modes"][1];
    CHECK(night["aliasOf"].is_null());
    CHECK_EQ(day["skyDistance"].get<float>(), 36864.0f);
    CHECK(day["layers"] == nlohmann::json::array({"base", "cards"}));
    CHECK(night["layers"] == nlohmann::json::array({"base", "stars", "cards"}));
    CHECK(day["sources"]["stars"].is_null());
    CHECK_EQ(night["sources"]["stars"]["file"].get<int>(), int(kStarFile));
    CHECK_EQ(night["sources"]["stars"]["atlas"].get<int>(), int(kAtlas));
    CHECK(day["sources"]["cards"] == nlohmann::json::array({kCardDay}));
    CHECK(night["sources"]["cards"] == nlohmann::json::array({kCardNight}));
    CHECK(any_contains(day["warnings"], "seams cross-faded over 2 texels"));
    CHECK(any_contains(night["warnings"], "layer order"));
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skyexport, missing_layer_is_warned) {
    const castlemist::test::FsSandbox sb("skyexport", "missing", true);
    fs::path parent = sb.dir;
    SkyInputs in = panorama_inputs();
    in.sky.modes.push_back(in.sky.modes[0]);
    in.sky.modes[0].ne = 4242;            // day's NE never decoded
    in.decodeWarnings.push_back("fileId 4242: not a decodable texture");
    SkyExportReport r = write_skybox(in, parent.string(), "Sky", SkyExportOptions{8, 16});
    CHECK(r.ok);
    CHECK_EQ(r.modesWritten, 1);
    CHECK_FALSE(fs::exists(parent / "Sky" / "day"));
    CHECK(fs::exists(parent / "Sky" / "night" / "baked" / "equirect.png"));
    nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    CHECK_FALSE(j["modes"][0]["baked"].get<bool>());
    CHECK(any_contains(j["modes"][0]["warnings"], "4242"));
    CHECK(j["modes"][1]["baked"].get<bool>());
    CHECK(any_contains(j["warnings"], "fileId 4242"));
    bool reported = false;
    for (const std::string& w : r.warnings)
        if (w.find("4242") != std::string::npos) reported = true;
    CHECK(reported);
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skyexport, warnings_are_deduplicated) {
    const castlemist::test::FsSandbox sb("skyexport", "dedup", true);
    fs::path parent = sb.dir;
    SkyInputs in = panorama_inputs();
    in.sky.starFile = 187544;             // stars shown but not read: warned by every mode
    in.sky.params.dayStarDensity = in.sky.params.nightStarDensity = 1;
    in.sky.modes.push_back(in.sky.modes[0]);
    in.sky.modes[1].ne = kSW;
    in.decodeWarnings = {"fileId 187544: not a decodable texture",
                         "fileId 187544: not a decodable texture"};
    SkyExportReport r = write_skybox(in, parent.string(), "Sky", SkyExportOptions{8, 16});
    CHECK(r.ok);
    nlohmann::json j = read_json(parent / "Sky" / "sky.json");
    CHECK_EQ(j["warnings"].size(), size_t(1));
    CHECK(any_contains(j["modes"][0]["warnings"], "stars"));
    CHECK(any_contains(j["modes"][1]["warnings"], "stars"));
    std::vector<std::string> sorted = r.warnings;
    std::sort(sorted.begin(), sorted.end());
    CHECK(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end());
    CHECK(sb.intact());
    fs::remove_all(parent);
}

namespace {

namespace eg = castlemist::exportgltf;
using json = nlohmann::json;

/// A sandbox for the folder-rule cases, under the build tree:
/// <root>/outer/parent is the parent folder, <root>/victim a folder beside
/// "outer", <root>/cwd the current folder while the test runs (put back on
/// exit). Every level holds sentinel.txt; sentinels_intact() checks them all.
struct SkySandbox {
    fs::path root, outer, parent, victim, cwd, was;
    std::vector<fs::path> levels;
    explicit SkySandbox(const char* test) {
        root = export_parent(test);
        outer = root / "outer";
        parent = outer / "parent";
        victim = root / "victim";
        cwd = root / "cwd";
        fs::create_directories(parent);
        fs::create_directories(victim);
        fs::create_directories(cwd / "cwd_child");
        const fs::path scratch(CM_TEST_SCRATCH_DIR);
        levels = {scratch, scratch / "skyexport", root, outer, parent, victim, cwd, cwd / "cwd_child"};
        for (const fs::path& d : levels) std::ofstream(d / "sentinel.txt") << "keep";
        was = fs::current_path();
        fs::current_path(cwd);
    }
    /// Also a sentinel in every level of @p chain (folders created below parent).
    void add_levels(const std::vector<fs::path>& chain) {
        for (const fs::path& d : chain) {
            std::ofstream(eg::long_path(d / "sentinel.txt"), std::ios::binary) << "keep";
            levels.push_back(d);
        }
    }
    bool sentinels_intact() const {
        std::error_code ec;
        for (const fs::path& d : levels)
            if (eg::entry_kind(d / "sentinel.txt", ec) != eg::EntryKind::File) return false;
        return true;
    }
    ~SkySandbox() {
        std::error_code ec;
        fs::current_path(was, ec);
        eg::remove_tree(root, ec);   // remove_all fails past MAX_PATH (long_path.h); links are unlinked, not followed
    }
};

std::string text_of(const fs::path& p) {
    std::ifstream f(eg::long_path(p), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void put(const fs::path& p, const std::string& text) {
    std::error_code ec;
    eg::make_dirs(p.parent_path(), ec);
    std::ofstream(eg::long_path(p), std::ios::binary) << text;
}

/// The names directly in @p dir (Win32 listing, also past MAX_PATH).
std::vector<std::string> names_in(const fs::path& dir) {
    std::vector<fs::path> entries;
    std::error_code ec;
    std::vector<std::string> out;
    if (eg::list_entries(dir, entries, ec))
        for (const fs::path& e : entries) out.push_back(e.filename().string());
    std::sort(out.begin(), out.end());
    return out;
}

/// panorama_inputs() whose mode also has a stored cube: writes skybox/ too.
SkyInputs cube_and_panorama_inputs() {
    SkyInputs in = panorama_inputs();
    for (uint32_t i = 0; i < 6; ++i) {
        in.sky.modes[0].cube[i] = kCube + i;
        in.textures[kCube + i] = solid(8, static_cast<uint8_t>(40 * i), 0, 0, 255);
    }
    return in;
}

SkyExportReport sky_to(const fs::path& parent, const std::string& name, const SkyInputs& in = panorama_inputs()) {
    return write_skybox(in, parent.string(), name, SkyExportOptions{8, 16});
}

json marker_of(const fs::path& folder) {
    return json::parse(text_of(folder / ".castlemist-sky"), nullptr, false);
}

/// The marker's hash of @p bytes (FNV-1a 64, 16 hex digits).
std::string fnv1a64(const std::string& bytes) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (unsigned char c : bytes) h = (h ^ c) * 0x100000001b3ull;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
    return out;
}

/// The marker's record of @p rel, or null.
json record_of(const fs::path& folder, const std::string& rel) {
    const json m = marker_of(folder);
    if (m.is_object() && m.contains("files"))
        for (const json& a : m["files"])
            if (a.value("path", "") == rel) return a;
    return nullptr;
}

/// Every file below @p dir except the marker, as '/'-separated relative paths.
std::vector<std::string> files_below(const fs::path& dir) {
    std::vector<std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(dir))
        if (e.is_regular_file() && e.path().filename() != ".castlemist-sky")
            out.push_back(fs::relative(e.path(), dir).generic_string());
    std::sort(out.begin(), out.end());
    return out;
}

/// The paths the marker of @p folder records.
std::vector<std::string> recorded(const fs::path& folder) {
    std::vector<std::string> out;
    const json m = marker_of(folder);
    if (m.is_object() && m.contains("files"))
        for (const json& a : m["files"]) out.push_back(a.value("path", ""));
    std::sort(out.begin(), out.end());
    return out;
}

#ifdef _WIN32
/// A junction @p link -> @p target (cmd's mklink /J; needs no privilege).
bool make_junction(const fs::path& link, const fs::path& target) {
    const std::string cmd = "cmd /c mklink /J \"" + link.string() + "\" \"" + target.string() + "\" >NUL 2>&1";
    return std::system(cmd.c_str()) == 0 && fs::exists(link);
}
#endif

} // namespace

// S1: a replacement deletes exactly the files the previous generation wrote
// (here its skybox/ faces, which the new export no longer writes) and keeps
// every file the user added, also inside the export's own folders.
CM_TEST(skyexport, overwrites_previous_export) {
    SkySandbox sb("overwrite");
    const fs::path sky = sb.parent / "Sky";
    // R8-3: folders are never removed. One the previous generation created
    // stays, empty: by name alone it cannot be told from a folder the user
    // made in its place since.
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(fs::is_regular_file(sky / "day" / "skybox" / "px.png"));
    CHECK(sky_to(sb.parent, "Sky").ok);
    CHECK(fs::is_directory(sky / "day" / "skybox"));
    CHECK(names_in(sky / "day" / "skybox").empty());

    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(fs::is_regular_file(sky / "day" / "skybox" / "px.png"));
    CHECK(fs::is_regular_file(sky / ".castlemist-sky"));
    put(sky / "stale.txt", "user");
    put(sky / "day" / "skybox" / "user.png", "user");
    put(sky / "day" / "baked" / "notes.txt", "user");

    const SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK(r.ok);
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    for (const char* f : kFaceFiles) CHECK_FALSE(fs::exists(sky / "day" / "skybox" / (std::string(f) + ".png")));
    CHECK_EQ(text_of(sky / "stale.txt"), std::string("user"));
    CHECK_EQ(text_of(sky / "day" / "skybox" / "user.png"), std::string("user"));
    CHECK_EQ(text_of(sky / "day" / "baked" / "notes.txt"), std::string("user"));
    CHECK(fs::exists(sky / "day" / "baked" / "equirect.png"));
    CHECK(names_in(sky) == (std::vector<std::string>{".castlemist-sky", "day", "sky.json", "stale.txt"}));
    // The marker lists the new generation's files only, each with size and hash.
    const json m = marker_of(sky);
    CHECK(m.is_object() && m["version"] == json(2) && m["complete"] == json(true));
    bool anySkybox = false, allHashed = true;
    for (const json& a : m["files"]) {
        anySkybox |= a["path"].get<std::string>().find("skybox") != std::string::npos;
        allHashed &= a.contains("fnv1a64") && a.contains("size");
    }
    CHECK_FALSE(anySkybox);
    CHECK(allHashed);
    CHECK(sb.sentinels_intact());
}

// T09b-F02 / T10A-N01: a name that is not one plain folder name is refused
// before anything is deleted or created.
CM_TEST(skyexport, unsafe_names_are_refused) {
    SkySandbox sb("unsafe_names");
    const std::string victimAbs = fs::absolute(sb.victim).string();
    const std::string names[] = {"",      ".",      "..",     "../victim", "..\\victim", "a/b",  "a\\b",
                                 victimAbs, "C:x",  "CON",    "nul.txt",   "com1",       "Sky.", "Sky ",
                                 " Sky",  "a:b",    "a*b",    "a?b",       "a|b",        "a<b",  "a\"b",
                                 std::string("a\x01" "b")};
    for (const std::string& name : names) {
        SkyExportReport r = sky_to(sb.parent, name);
        CHECK_FALSE(r.ok);
        CHECK(r.error.find("skybox folder name") != std::string::npos);
        CHECK(sb.sentinels_intact());
    }
    CHECK(names_in(sb.parent) == std::vector<std::string>{"sentinel.txt"});   // nothing created
}

// S1: a listed file that was changed since (or replaced by a folder) is not
// the previous export's any more: the whole replacement is refused before
// anything is deleted.
CM_TEST(skyexport, changed_artifact_refuses_replacement) {
    SkySandbox sb("changed");
    const fs::path sky = sb.parent / "Sky";
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    // A same-size edit (one byte flipped), so the size check alone cannot catch it: the hash must.
    std::string edited = text_of(sky / "day" / "baked" / "equirect.png");
    CHECK(edited.size() > 40);
    edited[edited.size() / 2] = static_cast<char>(edited[edited.size() / 2] ^ 0x5a);
    put(sky / "day" / "baked" / "equirect.png", edited);
    CHECK_EQ(text_of(sky / "day" / "baked" / "equirect.png").size(), size_t(record_of(sky, "day/baked/equirect.png")["size"].get<uint64_t>()));
    const std::vector<std::string> before = names_in(sky / "day" / "skybox");
    SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("was changed") != std::string::npos);
    CHECK(text_of(sky / "day" / "baked" / "equirect.png") == edited);
    CHECK(names_in(sky / "day" / "skybox") == before);   // nothing deleted
    CHECK(sb.sentinels_intact());
}

// S1/S4: a marker that is not a valid version-2 artifact list never grants
// ownership: an old version-1 marker, wrong types, an unsafe listed path.
CM_TEST(skyexport, invalid_marker_is_refused) {
    SkySandbox sb("bad_marker");
    const fs::path sky = sb.parent / "Sky";
    put(sky / "user.txt", "mine");
    const std::pair<const char*, const char*> cases[] = {
        {R"({"format":"castlemist-sky-export","version":1})", "version 1"},
        {R"({"format":42})", "format"},
        {R"([1,2,3])", "JSON object"},
        {R"({"format":"castlemist-sky-export","version":"2","files":[],"dirs":[]})", "version"},
        {R"({"format":"castlemist-sky-export","version":3,"files":[],"dirs":[]})", "version 3"},
        {R"({"format":"castlemist-sky-export","version":2,"files":{},"dirs":[]})", "files"},
        {R"({"format":"castlemist-sky-export","version":2,"files":[{"path":"../victim/sentinel.txt","pending":true}],"dirs":[]})",
         "plain relative path"},
        {R"({"format":"castlemist-sky-export","version":2,"files":[{"path":"C:/x","pending":true}],"dirs":[]})",
         "plain relative path"},
        {R"({"format":"castlemist-sky-export","version":2,"files":[{"path":"user.txt"}],"dirs":[]})", "size and hash"},
        // R8-1: a pending record without the expected size and hash grants nothing.
        {R"({"format":"castlemist-sky-export","version":2,"files":[{"path":"user.txt","pending":true}],"dirs":[]})",
         "size and hash"},
        // R8-1: a finished export has no write in flight.
        {R"({"format":"castlemist-sky-export","version":2,"complete":true,"files":[{"path":"user.txt","pending":true,"size":4,"fnv1a64":"0123456789abcdef"}],"dirs":[]})",
         "marked complete"},
        {R"({"format":"castlemist-sky-export","version":2,"files":[{"path":".CASTLEMIST-sky","pending":true}],"dirs":[]})",
         "plain relative path"},
    };
    for (const auto& [marker, why] : cases) {
        put(sky / ".castlemist-sky", marker);
        SkyExportReport r;
        bool threw = false;
        try { r = sky_to(sb.parent, "Sky"); } catch (...) { threw = true; }
        CHECK_FALSE(threw);
        CHECK_FALSE(r.ok);
        if (r.error.find(why) == std::string::npos) std::printf("    marker %s -> %s\n", marker, r.error.c_str());
        CHECK(r.error.find(why) != std::string::npos);
        CHECK_EQ(text_of(sky / "user.txt"), std::string("mine"));
        CHECK_FALSE(fs::exists(sky / "day"));
    }
    // R8-1: a pending entry (an export that stopped mid-write) carries the
    // size and hash of the bytes it was writing. A file at that name with
    // other bytes is not that write: it is kept, and the replacement is
    // refused naming it.
    const auto pending_marker = [](const std::string& expected) {
        return std::string(R"({"format":"castlemist-sky-export","version":2,"files":[{"path":"day/baked/equirect.png","pending":true,"size":)") +
               std::to_string(expected.size()) + R"(,"fnv1a64":")" + fnv1a64(expected) +
               R"("}],"dirs":["day","day/baked"]})";
    };
    put(sky / "day" / "baked" / "equirect.png", "half");
    put(sky / ".castlemist-sky", pending_marker("the bytes that export was writing"));
    SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("day/baked/equirect.png is not the file the previous export was writing") != std::string::npos);
    CHECK(r.error.find("kept") != std::string::npos);
    CHECK_EQ(text_of(sky / "day" / "baked" / "equirect.png"), std::string("half"));
    // Same size, other bytes: still not that write.
    put(sky / ".castlemist-sky", pending_marker("hals"));
    CHECK_FALSE(sky_to(sb.parent, "Sky").ok);
    CHECK_EQ(text_of(sky / "day" / "baked" / "equirect.png"), std::string("half"));
    // Exactly the bytes it was writing: that is the interrupted write, removed and replaced.
    put(sky / ".castlemist-sky", pending_marker("half"));
    r = sky_to(sb.parent, "Sky");
    CHECK(r.ok);
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK(text_of(sky / "day" / "baked" / "equirect.png") != std::string("half"));
    CHECK_EQ(text_of(sky / "user.txt"), std::string("mine"));
    CHECK(sb.sentinels_intact());
}

// R8-1: an export that stops after recording a file as pending but before
// writing it (here an exception out of the write) leaves a record of the bytes
// it meant to write. A user file put at that name before the retry is not
// those bytes: the retry keeps it and is refused, naming it. Without it, the
// retry succeeds.
CM_TEST(skyexport, interrupted_write_keeps_a_user_file_at_the_pending_name) {
    SkySandbox sb("interrupted");
    const fs::path sky = sb.parent / "Sky";
    const fs::path png = sky / "day" / "baked" / "equirect.png";
    struct Crash {};
    castlemist::core::set_write_atomic_fault_hook([](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
        if (step == castlemist::core::AtomicStep::Write && temp.find("equirect.png.tmp") != std::string::npos) throw Crash{};
        return 0;
    });
    bool crashed = false;
    try {
        sky_to(sb.parent, "Sky");
    } catch (const Crash&) {
        crashed = true;
    }
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(crashed);
    const json rec = record_of(sky, "day/baked/equirect.png");
    CHECK(rec.is_object() && rec.value("pending", false) && rec.contains("size") && rec.contains("fnv1a64"));
    CHECK_FALSE(fs::exists(png));
    CHECK(names_in(sky / "day" / "baked").empty());   // the temporary file went too

    put(png, "the user's own equirect");
    SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    if (r.error.find("equirect.png is not the file") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
    CHECK(r.error.find("equirect.png is not the file") != std::string::npos);
    CHECK_EQ(text_of(png), std::string("the user's own equirect"));

    fs::remove(png);
    r = sky_to(sb.parent, "Sky");
    CHECK(r.ok);
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK(fs::is_regular_file(png));
    CHECK(sb.sentinels_intact());
}

// A non-empty folder without the marker is not a previous skybox export:
// refused, and every file in it survives. A marker folder proves nothing.
CM_TEST(skyexport, unmarked_folder_is_refused) {
    SkySandbox sb("unmarked");
    const fs::path user = sb.parent / "Sky" / "notes" / "user.txt";
    put(user, "mine");
    put(sb.parent / "Sky" / "sky.json", "{\"modes\":[]}");   // an old sky.json is not proof
    SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find(".castlemist-sky") != std::string::npos);
    CHECK_EQ(text_of(user), std::string("mine"));
    CHECK(fs::exists(sb.parent / "Sky" / "sky.json"));
    CHECK_FALSE(fs::exists(sb.parent / "Sky" / "day"));

    put(sb.parent / "Sky" / ".castlemist-sky", "something else");
    r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK_EQ(text_of(user), std::string("mine"));
    fs::remove(sb.parent / "Sky" / ".castlemist-sky");
    fs::create_directories(sb.parent / "Sky" / ".castlemist-sky");   // S7: a marker that is a folder
    r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("not a marker file") != std::string::npos);
    CHECK_EQ(text_of(user), std::string("mine"));
    CHECK(sb.sentinels_intact());
}

// S3: the marker is found whatever its case, that exact entry is kept and
// rewritten (never deleted), and the next replacement still finds it.
CM_TEST(skyexport, marker_in_another_case_is_kept) {
    SkySandbox sb("marker_case");
    const fs::path sky = sb.parent / "Sky";
    CHECK(sky_to(sb.parent, "Sky").ok);
    fs::rename(sky / ".castlemist-sky", sky / ".CASTLEMIST-SKY");
    put(sky / "user.txt", "mine");
    for (int i = 0; i < 2; ++i) {
        const SkyExportReport r = sky_to(sb.parent, "Sky");
        CHECK(r.ok);
        if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
        const std::vector<std::string> names = names_in(sky);
        CHECK_EQ(std::count_if(names.begin(), names.end(), [](const std::string& n) {
                     std::string l = n;
                     std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return std::tolower(c); });
                     return l == ".castlemist-sky";
                 }),
                 std::ptrdiff_t(1));
        CHECK(marker_of(sky)["complete"] == json(true));
        CHECK_EQ(text_of(sky / "user.txt"), std::string("mine"));
    }
    CHECK(sb.sentinels_intact());
}

// A file where the folder would go is refused and left alone; an empty
// folder is used as it is.
CM_TEST(skyexport, file_in_the_way_is_refused_empty_folder_is_used) {
    SkySandbox sb("in_the_way");
    put(sb.parent / "Sky", "a file");
    SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK_EQ(text_of(sb.parent / "Sky"), std::string("a file"));

    fs::create_directories(sb.parent / "Empty");
    r = sky_to(sb.parent, "Empty");
    CHECK(r.ok);
    CHECK(fs::is_regular_file(sb.parent / "Empty" / ".castlemist-sky"));
    CHECK(fs::exists(sb.parent / "Empty" / "day" / "baked" / "equirect.png"));
    CHECK(sb.sentinels_intact());
}

#ifdef _WIN32
// A previous export whose files are read-only (a Perforce-style checkout) is
// still replaced: its listed files are deleted through their handle, and the
// read-only marker is made writable and rewritten. User files stay.
CM_TEST(skyexport, read_only_previous_export_is_replaced) {
    SkySandbox sb("read_only");
    CHECK(sky_to(sb.parent, "Sky").ok);
    const fs::path marker = sb.parent / "Sky" / ".castlemist-sky";
    const fs::path png = sb.parent / "Sky" / "day" / "baked" / "equirect.png";
    fs::permissions(marker, fs::perms::owner_write, fs::perm_options::remove);
    fs::permissions(png, fs::perms::owner_write, fs::perm_options::remove);
    put(sb.parent / "Sky" / "stale.txt", "user");
    const SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK(r.ok);
    CHECK(r.error.empty());
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK_EQ(text_of(sb.parent / "Sky" / "stale.txt"), std::string("user"));
    CHECK(fs::is_regular_file(png));
    CHECK(fs::is_regular_file(marker));
    CHECK(marker_of(sb.parent / "Sky")["complete"] == json(true));
    CHECK(sb.sentinels_intact());
}

// A marker with another hard link may be a copy of another folder's: refused.
CM_TEST(skyexport, hard_linked_marker_is_refused) {
    SkySandbox sb("hard_link");
    CHECK(sky_to(sb.parent, "Sky").ok);
    put(sb.parent / "Sky" / "user.txt", "mine");
    CHECK(CreateHardLinkW((sb.victim / "marker-link").c_str(), (sb.parent / "Sky" / ".castlemist-sky").c_str(), nullptr));
    const SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("hard links") != std::string::npos);
    CHECK(fs::exists(sb.parent / "Sky" / "day" / "baked" / "equirect.png"));
    CHECK_EQ(text_of(sb.parent / "Sky" / "user.txt"), std::string("mine"));
    CHECK(sb.sentinels_intact());
}

// S2: links and junctions. The output folder as a junction is refused; a
// listed folder swapped for a junction is not followed; parentDir itself may
// be a junction (a parent alias is supported: resolved once, then held).
CM_TEST(skyexport, links_and_junctions) {
    SkySandbox sb("links");
    // A victim folder holding the very names the export lists.
    put(sb.victim / "baked" / "equirect.png", "victim");
    put(sb.victim / "inner" / "equirect.png", "victim");

    // The output folder is a junction to the victim: refused, victim intact.
    if (!make_junction(sb.parent / "Sky", sb.victim)) {
        std::printf("    skipped: cannot create a junction with mklink /J here\n");
        return;
    }
    SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("link or junction") != std::string::npos);
    CHECK_EQ(text_of(sb.victim / "baked" / "equirect.png"), std::string("victim"));
    fs::remove(sb.parent / "Sky");   // removes the junction, not the victim
    CHECK(fs::exists(sb.victim / "baked" / "equirect.png"));

    // A previous export whose day/baked was swapped for a junction to the
    // victim: refused, and nothing in the victim is deleted.
    CHECK(sky_to(sb.parent, "Sky").ok);
    const fs::path baked = sb.parent / "Sky" / "day" / "baked";
    std::error_code ec;
    eg::remove_tree(baked, ec);
    CHECK(make_junction(baked, sb.victim / "baked"));
    r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("link or junction") != std::string::npos);
    CHECK_EQ(text_of(sb.victim / "baked" / "equirect.png"), std::string("victim"));
    fs::remove(baked);

    // The marker as a junction (a link entry, not a file): proves nothing.
    eg::remove_tree(sb.parent / "Sky", ec);
    put(sb.parent / "Sky" / "user.txt", "mine");
    CHECK(make_junction(sb.parent / "Sky" / ".castlemist-sky", sb.victim));
    r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("not a marker file") != std::string::npos);
    fs::remove(sb.parent / "Sky" / ".castlemist-sky");

    // The marker as a file symlink, where this account may create one.
    eg::remove_tree(sb.parent / "Sky", ec);
    CHECK(sky_to(sb.parent, "Sky").ok);
    put(sb.victim / "real-marker", text_of(sb.parent / "Sky" / ".castlemist-sky"));
    fs::remove(sb.parent / "Sky" / ".castlemist-sky");
    if (CreateSymbolicLinkW((sb.parent / "Sky" / ".castlemist-sky").c_str(), (sb.victim / "real-marker").c_str(),
                            0x2 /*SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE*/)) {
        r = sky_to(sb.parent, "Sky");
        CHECK_FALSE(r.ok);
        CHECK(r.error.find("not a marker file") != std::string::npos);
        CHECK(fs::exists(sb.parent / "Sky" / "day" / "baked" / "equirect.png"));
        fs::remove(sb.parent / "Sky" / ".castlemist-sky");
    } else {
        std::printf("    skipped (marker symlink): CreateSymbolicLinkW failed with %lu "
                    "(needs Developer Mode or the symlink privilege)\n", GetLastError());
    }

    // parentDir is a junction: supported, the export lands in its target.
    eg::remove_tree(sb.parent / "Sky", ec);
    fs::create_directories(sb.root / "real_parent");
    CHECK(make_junction(sb.outer / "alias", sb.root / "real_parent"));
    r = sky_to(sb.outer / "alias", "Sky");
    CHECK(r.ok);
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK(fs::exists(sb.root / "real_parent" / "Sky" / "day" / "baked" / "equirect.png"));
    fs::remove(sb.outer / "alias");
    CHECK(sb.sentinels_intact());
}

// S2, controlled swap: while the export runs (the write seam fires before
// each file), the output folder and its parent cannot be renamed away, so no
// junction can be put in their place. Measured on a local NTFS volume.
CM_TEST(skyexport, folder_cannot_be_swapped_during_export) {
    SkySandbox sb("swap");
    CHECK(sky_to(sb.parent, "Sky").ok);
    int attempts = 0, moved = 0;
    castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep step, const std::string&) -> unsigned long {
        if (step != castlemist::core::AtomicStep::Create) return 0;
        ++attempts;
        if (MoveFileW((sb.parent / "Sky").c_str(), (sb.parent / "Sky_moved").c_str())) ++moved;
        if (MoveFileW(sb.parent.c_str(), (sb.outer / "parent_moved").c_str())) ++moved;
        return 0;
    });
    const SkyExportReport r = sky_to(sb.parent, "Sky");
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(r.ok);
    CHECK(attempts > 0);   // the seam fired across the DLL boundary
    CHECK_EQ(moved, 0);
    CHECK(fs::exists(sb.parent / "Sky" / "sky.json"));
    CHECK(sb.sentinels_intact());
}

// S6: sky.json that cannot be published fails the export (ok=false), even
// though the images were written.
CM_TEST(skyexport, sky_json_failure_fails_the_export) {
    SkySandbox sb("sky_json_fail");
    castlemist::core::set_write_atomic_fault_hook([](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
        return step == castlemist::core::AtomicStep::Replace && temp.find("sky.json.tmp") != std::string::npos ? ERROR_ACCESS_DENIED : 0;
    });
    const SkyExportReport r = sky_to(sb.parent, "Sky");
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK_FALSE(r.ok);
    CHECK(r.modesWritten > 0);
    CHECK(r.error.find("sky.json not written") != std::string::npos);
    CHECK_FALSE(fs::exists(sb.parent / "Sky" / "sky.json"));
    CHECK(report_json(r)["ok"] == json(false));
    // The marker still owns what was written, so the next run replaces it.
    CHECK(marker_of(sb.parent / "Sky")["complete"] == json(false));
    CHECK(sky_to(sb.parent, "Sky").ok);
    CHECK(sb.sentinels_intact());
}

// R8-2: one export at a time per folder. A second export started while the
// first is writing its marker (at every marker write, fresh folder and
// replacement) finds the folder's lock and stops with "busy or stale lock",
// touching nothing; the first finishes and its marker records exactly the
// files in the folder. The lock is gone afterwards, and a lock file left
// there blocks an export until it is removed.
CM_TEST(skyexport, overlapping_exports_take_turns) {
    SkySandbox sb("overlap");
    const fs::path sky = sb.parent / "Sky";
    int inner = 0, busy = 0;
    bool inside = false;
    std::string innerError;
    castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
        if (inside || step != castlemist::core::AtomicStep::Write || temp.find(".castlemist-sky.tmp") == std::string::npos) return 0;
        inside = true;
        const SkyExportReport r = sky_to(sb.parent, "Sky");   // panorama only: other files than the outer export
        ++inner;
        if (!r.ok && r.error.find("busy or stale lock: ") != std::string::npos) ++busy;
        else innerError = r.ok ? "ok" : r.error;
        inside = false;
        return 0;
    });
    const SkyExportReport first = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
    const SkyExportReport second = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(first.ok);
    CHECK(second.ok);
    if (!first.ok || !second.ok) std::printf("    error: %s / %s\n", first.error.c_str(), second.error.c_str());
    CHECK(inner > 4);
    CHECK_EQ(busy, inner);
    if (busy != inner) std::printf("    inner export: %s\n", innerError.c_str());
    CHECK(files_below(sky) == recorded(sky));
    CHECK(fs::is_regular_file(sky / "day" / "skybox" / "px.png"));
    CHECK(marker_of(sky)["complete"] == json(true));
    CHECK_FALSE(fs::exists(sky / ".castlemist-sky.lock"));

    // A lock file left behind (or any file of that name): refused, nothing touched.
    put(sky / ".castlemist-sky.lock", "stale");
    const std::string markerBefore = text_of(sky / ".castlemist-sky");
    SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("busy or stale lock: ") != std::string::npos);
    CHECK(r.error.find(".castlemist-sky.lock") != std::string::npos);
    CHECK_EQ(text_of(sky / ".castlemist-sky.lock"), std::string("stale"));
    CHECK_EQ(text_of(sky / ".castlemist-sky"), markerBefore);
    CHECK(fs::is_regular_file(sky / "day" / "skybox" / "px.png"));
    fs::remove(sky / ".castlemist-sky.lock");
    CHECK(sky_to(sb.parent, "Sky").ok);
    CHECK(sb.sentinels_intact());
}

// R8-2: the first marker never replaces a file put at its name, and a later
// marker write replaces only the marker this export validated or last wrote:
// one rewritten in place (other bytes) or swapped for a copy (same bytes,
// another file) by something else is kept, and the export fails.
CM_TEST(skyexport, marker_is_replaced_only_while_it_is_ours) {
    SkySandbox sb("marker_cas");
    const fs::path sky = sb.parent / "Sky";
    const fs::path marker = sky / ".castlemist-sky";

    // Fresh folder: a marker appears while the first one is being written.
    bool done = false;
    castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
        if (!done && step == castlemist::core::AtomicStep::Write && temp.find(".castlemist-sky.tmp") != std::string::npos) {
            done = true;
            put(marker, "foreign marker");
        }
        return 0;
    });
    SkyExportReport r = sky_to(sb.parent, "Sky");
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(done);
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("already exists") != std::string::npos);
    CHECK_EQ(text_of(marker), std::string("foreign marker"));
    CHECK_FALSE(fs::exists(sky / "day"));
    std::error_code ec;
    eg::remove_tree(sky, ec);

    // Later writes: the marker changes after validation, before the next marker write.
    for (int swap = 0; swap < 2; ++swap) {
        eg::remove_tree(sky, ec);
        CHECK(sky_to(sb.parent, "Sky").ok);
        std::string planted;
        done = false;
        castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (!done && step == castlemist::core::AtomicStep::Write && temp.find("sky.json.tmp") != std::string::npos) {
                done = true;
                if (swap) {   // the same bytes in another file, renamed over the marker
                    planted = text_of(marker);
                    put(sky / "copy", planted);
                    MoveFileExW((sky / "copy").c_str(), marker.c_str(), MOVEFILE_REPLACE_EXISTING);
                } else {      // rewritten in place
                    planted = "{\"format\":\"someone else\"}";
                    put(marker, planted);
                }
            }
            return 0;
        });
        r = sky_to(sb.parent, "Sky");
        castlemist::core::set_write_atomic_fault_hook(nullptr);
        CHECK(done);
        CHECK_FALSE(r.ok);
        if (r.error.find("was replaced or changed") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
        CHECK(r.error.find("was replaced or changed") != std::string::npos);
        CHECK(text_of(marker) == planted);
    }
    CHECK(sb.sentinels_intact());
}

// R8-5: a file that was published but whose final close failed is still the
// export's: the marker records it with its size and hash, and the retry
// replaces it instead of refusing it as somebody else's.
CM_TEST(skyexport, published_file_with_failed_close_stays_owned) {
    SkySandbox sb("close_fault");
    const fs::path sky = sb.parent / "Sky";
    bool armed = false, fired = false;
    castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
        if (step == castlemist::core::AtomicStep::Replace && temp.find("equirect.png.tmp") != std::string::npos) armed = true;
        if (step == castlemist::core::AtomicStep::Close && armed && !fired) {
            fired = true;
            return ERROR_WRITE_FAULT;
        }
        return 0;
    });
    SkyExportReport r = sky_to(sb.parent, "Sky");
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(fired);
    CHECK(fs::is_regular_file(sky / "day" / "baked" / "equirect.png"));
    bool warned = false;
    for (const std::string& w : r.warnings) warned |= w.find("after publishing") != std::string::npos;
    CHECK(warned);
    const json rec = record_of(sky, "day/baked/equirect.png");
    CHECK(rec.is_object() && !rec.value("pending", false));
    CHECK(rec.is_object() && rec.value("fnv1a64", "") == fnv1a64(text_of(sky / "day" / "baked" / "equirect.png")));
    const SkyExportReport retry = sky_to(sb.parent, "Sky");
    CHECK(retry.ok);
    if (!retry.ok) std::printf("    error: %s\n", retry.error.c_str());
    CHECK(files_below(sky) == recorded(sky));
    CHECK(sb.sentinels_intact());
}

// S3: an 8.3 short alias of a marked folder selects the same folder; an alias
// of an unmarked folder grants nothing.
CM_TEST(skyexport, short_name_alias) {
    SkySandbox sb("short_alias");
    CHECK(sky_to(sb.parent, "LongSkyFolderName").ok);
    put(sb.parent / "UnmarkedLongName" / "user.txt", "mine");
    wchar_t buf[1024];
    const DWORD n = GetShortPathNameW((sb.parent / "LongSkyFolderName").c_str(), buf, 1024);
    const fs::path shortMarked = n ? fs::path(std::wstring(buf, n)).filename() : fs::path();
    const DWORD m = GetShortPathNameW((sb.parent / "UnmarkedLongName").c_str(), buf, 1024);
    const fs::path shortUnmarked = m ? fs::path(std::wstring(buf, m)).filename() : fs::path();
    if (shortMarked.empty() || shortMarked == "LongSkyFolderName") {
        std::printf("    skipped: no 8.3 short names on this volume\n");
        return;
    }
    CHECK(sky_to(sb.parent, shortMarked.string()).ok);
    CHECK(fs::exists(sb.parent / "LongSkyFolderName" / "sky.json"));
    CHECK_FALSE(sky_to(sb.parent, shortUnmarked.string()).ok);
    CHECK_EQ(text_of(sb.parent / "UnmarkedLongName" / "user.txt"), std::string("mine"));
    CHECK(sb.sentinels_intact());
}

// Transient locks (fs-transient; review R21): handles held as a scanner holds
// them, released or changed from the retry observer (transient_lock.h).
using castlemist::test::HeldFile;
using castlemist::test::kNoDeleteShare;
using castlemist::test::kShareAll;
using castlemist::test::ScopedClassicDelete;
using castlemist::test::ScopedFaultHook;
using castlemist::test::ScopedRetryObserver;
using castlemist::test::ScopedWaitLimits;

// fs-transient (2026-12-06, the Real Data gate under -Jobs 8): a virus scanner
// still reading a file of the previous export while the next export clears it.
// The delete used to leave the name "delete pending" until the scanner let go,
// so the new file's pre-write check failed with access denied and the mode was
// dropped with only a warning (duplicate_modes_alias: modesWritten 3 of 4, ok
// true). The POSIX delete frees the name at once: all four modes are written.
// A volume without POSIX delete leaves the name pending; there the export
// waits it out (R21 M1), and the scanner here lets go once it has been seen.
CM_TEST(skyexport, previous_file_held_by_a_scanner_is_replaced) {
    SkySandbox sb("scanner_holds_png");
    const bool posix = castlemist::test::posix_delete_supported(sb.parent);
    SkyInputs in = panorama_inputs();
    in.sky.modes.resize(4, in.sky.modes[0]);
    in.sky.modes[1].ne = kSW;
    in.sky.modes[2].sw = kNE;
    const SkyExportOptions opt{8, 16};
    SkyExportReport r = write_skybox(in, sb.parent.string(), "Sky", opt);
    CHECK(r.ok);
    CHECK_EQ(r.modesWritten, 3);
    in.sky.params.nightBrightness = 0.5f;   // as duplicate_modes_alias: mode3 now has its own folder
    for (const char* mode : {"day", "night", "mode2"}) {
        const fs::path png = sb.parent / "Sky" / mode / "baked" / "equirect.png";
        HeldFile scanner(png, kShareAll);
        CHECK(scanner.held());
        int pending = 0;
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (e.pending) ++pending;
            scanner.release();
        });
        r = write_skybox(in, sb.parent.string(), "Sky", opt);
        if (!r.ok) std::printf("    %s held: %s\n", mode, r.error.c_str());
        CHECK(r.ok);
        CHECK_EQ(r.modesWritten, 4);
        if (!posix) CHECK(pending >= 1);   // on a POSIX volume a real scanner may still refuse something
        for (const std::string& w : r.warnings) CHECK(w.find("not written") == std::string::npos);
        CHECK(fs::is_regular_file(png));
    }
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// R21 M1, forced legacy (classic) delete: the previous export's file a scanner
// has open stays "delete pending" after it is cleared. The new file's check
// waits it out: released after the first pending refusal is seen, every mode
// is written; held past the budget, the file is not written (said to be still
// being deleted, not access denied) and the export fails; nothing is lost and
// the next export is whole again.
CM_TEST(skyexport, previous_file_left_delete_pending_is_waited_out) {
    SkySandbox sb("legacy_pending_png");
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    const fs::path png = sb.parent / "Sky" / "day" / "skybox" / "px.png";
    ScopedClassicDelete classic;
    {
        HeldFile scanner(png, kShareAll);
        CHECK(scanner.held());
        int pending = 0;
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (!e.pending) return;   // a real scanner's refusal elsewhere
            ++pending;
            scanner.release();
        });
        const SkyExportReport r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
        if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
        CHECK(r.ok);
        CHECK(pending >= 1);
        CHECK_FALSE(scanner.held());
        CHECK_EQ(r.rawSkyboxes, 1);
        CHECK(fs::is_regular_file(png));
    }
    {
        using namespace std::chrono_literals;
        const ScopedWaitLimits quick(200ms, 400ms);   // held past the budget: not the production 30 s
        HeldFile scanner(png, kShareAll);
        CHECK(scanner.held());
        int pending = 0;
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) { pending += e.pending; });
        const SkyExportReport r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
        CHECK_FALSE(r.ok);
        CHECK(pending >= 2);
        if (r.error.find("still being deleted") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
        CHECK(r.error.find("day/skybox/px.png") != std::string::npos);
        CHECK(r.error.find("still being deleted") != std::string::npos);
        CHECK(read_json(sb.parent / "Sky" / "sky.json")["modes"][0]["notWritten"] == json::array({"skybox/px.png"}));
        CHECK(marker_of(sb.parent / "Sky")["complete"] == json(false));
    }
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(fs::is_regular_file(png));
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// The marker held for a moment by a reader without delete sharing (it is
// rewritten around every file): the rename over it is waited out, the reader
// letting go once the rename has been refused.
CM_TEST(skyexport, marker_held_for_a_moment_is_waited_out) {
    SkySandbox sb("scanner_holds_marker");
    CHECK(sky_to(sb.parent, "Sky").ok);
    const fs::path marker = sb.parent / "Sky" / ".castlemist-sky";
    std::unique_ptr<HeldFile> scanner;
    ScopedFaultHook hold([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
        if (!scanner && step == castlemist::core::AtomicStep::Write && temp.find("equirect.png.tmp") != std::string::npos)
            scanner = std::make_unique<HeldFile>(marker, kNoDeleteShare);
        return 0;
    });
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (std::string(e.op) != "rename" || !scanner) return;
        ++refused;
        scanner->release();
    });
    const SkyExportReport r = sky_to(sb.parent, "Sky");
    CHECK(scanner && scanner->held() == false);
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK(r.ok);
    CHECK(refused >= 1);
    CHECK_EQ(r.modesWritten, 1);
    CHECK(marker_of(sb.parent / "Sky")["complete"] == json(true));
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// R21 H1 (reproduced on f6cd6c2: the foreign bytes were overwritten and the
// export reported ok): a marker held by another program is changed -- rewritten
// in place, or swapped for another file -- after the export's rename over it was
// refused. The check before the next attempt sees it, no rename happens, the
// foreign marker survives every later save, and the export fails.
CM_TEST(skyexport, marker_changed_while_its_rename_waited_is_kept) {
    SkySandbox sb("marker_changed_waiting");
    const fs::path sky = sb.parent / "Sky";
    const fs::path marker = sky / ".castlemist-sky";
    for (int swap = 0; swap < 2; ++swap) {
        std::error_code ec;
        eg::remove_tree(sky, ec);
        CHECK(sky_to(sb.parent, "Sky").ok);
        std::unique_ptr<HeldFile> scanner;
        ScopedFaultHook hold([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (!scanner && step == castlemist::core::AtomicStep::Write && temp.find("equirect.png.tmp") != std::string::npos)
                scanner = std::make_unique<HeldFile>(marker, kNoDeleteShare);
            return 0;
        });
        const std::string foreign = swap ? std::string("{\"format\":\"swapped in\"}") : std::string("{\"format\":\"changed\"}");
        bool mutated = false;
        int after = 0;   // rename refusals seen after the change: none, the check stops first
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (std::string(e.op) != "rename" || !scanner) return;
            if (mutated) {
                ++after;
                return;
            }
            mutated = true;
            scanner->release();
            if (swap) {   // another file renamed over it
                put(sky / "copy", foreign);
                MoveFileExW((sky / "copy").c_str(), marker.c_str(), MOVEFILE_REPLACE_EXISTING);
            } else {      // rewritten in place
                put(marker, foreign);
            }
        });
        const SkyExportReport r = sky_to(sb.parent, "Sky");
        CHECK(scanner != nullptr);
        CHECK(mutated);
        CHECK_EQ(after, 0);   // stopped by the check before another rename
        CHECK_FALSE(r.ok);
        if (r.error.find("was replaced or changed") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
        CHECK(r.error.find("was replaced or changed by something other than this export") != std::string::npos);
        CHECK(r.error.rfind("cannot ", 0) != 0);   // worded as before: a world export warns, it does not stop
        CHECK_EQ(text_of(marker), foreign);
        // Nothing written after: the first image (equirect.png) only, not one face.
        size_t baked = 0;
        for (const auto& e : fs::directory_iterator(sky / "day" / "baked")) baked += e.is_regular_file();
        CHECK_EQ(baked, size_t(1));
    }
    CHECK(sb.sentinels_intact());
}

// R21 M2 (reproduced on f6cd6c2: ok=false): a user's file that appears at an
// image's name after the export checked it is kept and is the same documented
// warning as one found by the check -- not an I/O failure. Here it costs the
// day mode (a cube only) its skybox; the night mode (a bake) is another usable
// mode, so the export is ok. The marker does not claim the user's file, and
// the next export keeps it too.
CM_TEST(skyexport, user_file_appearing_after_the_check_is_kept) {
    SkySandbox sb("late_user_file");
    const fs::path sky = sb.parent / "Sky";
    const fs::path px = sky / "day" / "skybox" / "px.png";
    SkyInputs in = cube_and_panorama_inputs();
    in.sky.modes.resize(2, in.sky.modes[0]);
    in.sky.modes[0].ne = in.sky.modes[0].sw = in.sky.modes[0].top = 0;   // day: from the cube
    for (auto& f : in.sky.modes[1].cube) f = 0;                          // night: the bake only
    SkyExportReport r;
    {
        ScopedFaultHook plant([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (step == castlemist::core::AtomicStep::Replace && temp.find("skybox/px.png.tmp") != std::string::npos &&
                !fs::exists(px))
                put(px, "the user's own");
            return 0;
        });
        r = sky_to(sb.parent, "Sky", in);
    }
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK(r.ok);
    CHECK_EQ(r.modesWritten, 2);   // the day's cube is baked too
    CHECK_EQ(r.rawSkyboxes, 0);
    CHECK(any_contains(json(r.warnings), "skybox/px.png not written"));
    CHECK(any_contains(json(r.warnings), "already exists and is not from a previous export"));
    const json j = read_json(sky / "sky.json");
    CHECK(j["modes"][0]["notWritten"].empty());
    CHECK_FALSE(j["modes"][0]["skybox"].get<bool>());
    CHECK(j["modes"][1]["baked"].get<bool>());
    CHECK_FALSE(any_contains(j["warnings"], "could not be written"));
    CHECK_EQ(text_of(px), std::string("the user's own"));
    CHECK(record_of(sky, "day/skybox/px.png").is_null());
    CHECK(marker_of(sky)["complete"] == json(true));
    const SkyExportReport again = sky_to(sb.parent, "Sky", in);
    CHECK(again.ok);
    CHECK_EQ(text_of(px), std::string("the user's own"));
    CHECK(sb.sentinels_intact());
}

// R21 L1: a marker another program holds for good (no delete sharing) costs
// one operation's wait: the save that gives up stops the export -- no later
// image waits again, and nothing is written that the marker cannot record.
// (Limits shortened by the test seam: 400 ms per operation and an export total
// well above it, so only the stop keeps the 13 images from waiting each.)
CM_TEST(skyexport, marker_held_for_good_costs_one_wait) {
    using namespace std::chrono_literals;
    SkySandbox sb("marker_stuck");
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    constexpr auto kOp = 400ms;
    const ScopedWaitLimits quick(kOp, 10000ms);
    const fs::path marker = sb.parent / "Sky" / ".castlemist-sky";
    std::string held;   // the marker as it was when the scanner took it
    std::unique_ptr<HeldFile> scanner;
    SkyExportReport r;
    int gaveUp = 0;
    const auto t0 = std::chrono::steady_clock::now();
    {
        ScopedFaultHook hold([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (!scanner && step == castlemist::core::AtomicStep::Write && temp.find("px.png.tmp") != std::string::npos) {
                held = text_of(marker);
                scanner = std::make_unique<HeldFile>(marker, kNoDeleteShare);
            }
            return 0;
        });
        r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
        gaveUp = scanner && scanner->held();
    }
    const auto took = std::chrono::steady_clock::now() - t0;
    std::printf("    took %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
    CHECK(gaveUp);
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("still refused") != std::string::npos);
    CHECK(took < kOp * 2 + 2000ms);   // one wait, not one per image (13 here: 5.2 s)
    scanner.reset();
    CHECK_EQ(text_of(marker), held);   // the marker the export could not replace
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// A mode's file that cannot be written is never silent: the export fails
// (ok=false, the error names the file), sky.json lists it in the mode's
// notWritten and says so in its warnings -- even when the mode still counts
// as written through its other half (here the bake, with one cube face lost).
CM_TEST(skyexport, mode_file_write_failure_fails_the_export) {
    SkySandbox sb("mode_file_fails");
    SkyExportReport r;
    {
        ScopedFaultHook fail([](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            return step == castlemist::core::AtomicStep::Replace && temp.find("skybox/px.png.tmp") != std::string::npos
                       ? ERROR_ACCESS_DENIED : 0;
        });
        r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
    }
    CHECK_FALSE(r.ok);
    if (r.error.find("1 sky file(s)") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
    CHECK(r.error.find("1 sky file(s) could not be written, first day/skybox/px.png") != std::string::npos);
    CHECK_EQ(r.modesWritten, 1);
    CHECK(report_json(r)["ok"] == json(false));
    const json j = read_json(sb.parent / "Sky" / "sky.json");
    CHECK(j["modes"][0]["notWritten"] == json::array({"skybox/px.png"}));
    CHECK(j["modes"][0]["baked"].get<bool>());
    CHECK(any_contains(j["warnings"], "could not be written"));
    CHECK(any_contains(j["modes"][0]["warnings"], "skybox/px.png not written"));
    CHECK_FALSE(fs::exists(sb.parent / "Sky" / "day" / "skybox" / "px.png"));
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(marker_of(sb.parent / "Sky")["complete"] == json(false));
    // Nothing failed on the retry: ok again, and notWritten empty.
    const SkyExportReport again = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
    CHECK(again.ok);
    CHECK(read_json(sb.parent / "Sky" / "sky.json")["modes"][0]["notWritten"].empty());
    CHECK(marker_of(sb.parent / "Sky")["complete"] == json(true));
    CHECK(sb.sentinels_intact());
}

// A previous export's file held without delete sharing (a scanner that does
// not share delete): held for a moment (until the clearing was refused once),
// the clearing waits it out and every mode is written; held throughout, the
// export fails, naming the file, and the previous export is left as it was.
CM_TEST(skyexport, previous_file_locked_for_a_moment_or_for_good) {
    SkySandbox sb("locked_png");
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    const fs::path png = sb.parent / "Sky" / "day" / "skybox" / "px.png";
    {
        HeldFile scanner(png, kNoDeleteShare);
        CHECK(scanner.held());
        int refused = 0;
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (std::string(e.op) != "remove") return;
            ++refused;
            scanner.release();
        });
        const SkyExportReport r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
        if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
        CHECK(r.ok);
        CHECK(refused >= 1);
        CHECK_FALSE(scanner.held());
        CHECK_EQ(r.modesWritten, 1);
        CHECK_EQ(r.rawSkyboxes, 1);
    }
    {
        using namespace std::chrono_literals;
        const ScopedWaitLimits quick(200ms, 400ms);   // held throughout: not the production 30 s
        const std::string now = text_of(png);
        HeldFile scanner(png, kNoDeleteShare);
        CHECK(scanner.held());
        int refused = 0;
        ScopedRetryObserver seen([&](const eg::RetryEvent&) { ++refused; });
        const SkyExportReport r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
        scanner.release();
        CHECK_FALSE(r.ok);
        CHECK(refused >= 2);
        if (r.error.find("px.png") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
        CHECK(r.error.find("cannot clear") != std::string::npos);
        CHECK(r.error.find("day/skybox/px.png") != std::string::npos);
        CHECK_EQ(text_of(png), now);
    }
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// The owner's choice (2026-12-06): a held file is retried for up to 30 s, and
// one export waits 30 s in all, shared by its files (owned_dir.h
// kTransientBudget, kExportWait; the defaults are checked in
// writeatomic.wait_defaults_are_thirty_seconds). Here the six cube faces of the
// previous export are held by a scanner and, cleared with the classic delete,
// stay "delete pending": the first face waits its own budget, the second what
// is left of the export's, and every later face gets exactly one attempt -- the
// export waits its total once, not once per file. The limits are shortened by
// the test seam (300 ms per file, 500 ms in all: 1.8 s if not shared), and on
// a fake clock (R24 L3) the split is exact, so both bounds are checked: the
// first face is charged 300 ms, its 9 attempts at 0, 1, 3 ... 255 ms; the
// second the 200 ms left, 8 attempts; the export 500 ms. The waits also pass
// for real, so a real scanner refusing another file of the export meanwhile
// still gets time to let go; it then takes part of the same budget, and only
// the shape is checked (the run says so).
CM_TEST(skyexport, held_files_share_one_export_wait) {
    using namespace std::chrono_literals;
    SkySandbox sb("held_faces_share_wait");
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    const fs::path skybox = sb.parent / "Sky" / "day" / "skybox";
    const std::vector<std::string> faces = {"px.png", "nx.png", "py.png", "ny.png", "pz.png", "nz.png"};
    std::map<std::wstring, std::vector<long long>> at;   // each held face's refusals, fake ms
    for (const std::string& face : faces) at[fs::path(face).wstring()];
    std::vector<std::wstring> order;   // the held faces, in the order first refused
    int foreign = 0;                   // refusals of anything else (a real scanner)
    SkyExportReport r;
    std::chrono::steady_clock::duration took{}, fake{};
    {
        std::vector<std::unique_ptr<HeldFile>> scanners;
        for (const std::string& face : faces) {
            scanners.push_back(std::make_unique<HeldFile>(skybox / face, kShareAll));
            CHECK(scanners.back()->held());
        }
        ScopedClassicDelete classic;
        const ScopedWaitLimits quick(300ms, 500ms);
        castlemist::test::ScopedFakeWaitClock clock(true);
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            const auto it = at.find(e.name);
            if (it == at.end() || !e.pending || std::string(e.op) != "stat") {
                ++foreign;
                return;
            }
            if (it->second.empty()) order.push_back(e.name);
            it->second.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(clock.elapsed()).count());
        });
        const auto t0 = std::chrono::steady_clock::now();
        r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
        took = std::chrono::steady_clock::now() - t0;
        fake = clock.elapsed();
    }   // the scanners let go; the limits and the clock are the defaults again
    std::printf("    took %lld ms (fake %lld ms)\n",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()),
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(fake).count()));
    CHECK_FALSE(r.ok);
    if (r.error.find("sky file(s) could not be written") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
    CHECK(r.error.find("sky file(s) could not be written") != std::string::npos);
    CHECK_EQ(order.size(), faces.size());   // every held face was refused
    if (order.size() == faces.size()) {
        const std::vector<long long>& first = at[order[0]];
        const std::vector<long long>& second = at[order[1]];
        if (foreign == 0) {
            CHECK(first == (std::vector<long long>{0, 1, 3, 7, 15, 31, 63, 127, 255}));
            CHECK(second == (std::vector<long long>{300, 301, 303, 307, 315, 331, 363, 427}));
            CHECK(fake == 500ms);
        } else {
            std::printf("    %d refusal(s) of other files (a real scanner): exact charges not checked\n", foreign);
            CHECK(fake <= 500ms);
        }
        for (size_t i = 2; i < order.size(); ++i) CHECK_EQ(at[order[i]].size(), size_t(1));   // the export's budget spent
    }
    CHECK(took < 5000ms);   // loose watchdog (the waits are 500 ms of real time)
    const json notWritten = read_json(sb.parent / "Sky" / "sky.json")["modes"][0]["notWritten"];
    for (const std::string& face : faces) CHECK(any_contains(notWritten, "skybox/" + face));
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);   // nothing lost: whole again
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// R24 L3: the export's budget is one, whatever the operation that spends it.
// Removing the previous px.png waits for a scanner that lets go at the first
// refusal past 100 ms (fake clock: refused at 0, 1 ... 127, removed at
// 255 ms); later the new nx.png meets its previous file still "delete
// pending" (classic delete, held for good) and gets the 245 ms the removal
// left of the export's 500, not its own 300. A real scanner refusing another
// file meanwhile takes part of the same budget; then only the shape is checked.
CM_TEST(skyexport, wait_spent_on_a_removal_is_gone_for_a_later_file) {
    using namespace std::chrono_literals;
    SkySandbox sb("removal_then_stat");
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    const fs::path skybox = sb.parent / "Sky" / "day" / "skybox";
    std::vector<long long> removes, stats;
    int foreign = 0;
    SkyExportReport r;
    std::chrono::steady_clock::duration fake{};
    bool released = false;
    {
        auto px = std::make_unique<HeldFile>(skybox / "px.png", kNoDeleteShare);   // refuses the delete
        auto nx = std::make_unique<HeldFile>(skybox / "nx.png", kShareAll);        // lets it, keeps the name
        CHECK(px->held());
        CHECK(nx->held());
        ScopedClassicDelete classic;
        const ScopedWaitLimits quick(300ms, 500ms);
        castlemist::test::ScopedFakeWaitClock clock(true);
        const auto ms = [&] { return std::chrono::duration_cast<std::chrono::milliseconds>(clock.elapsed()).count(); };
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            const std::string op = e.op;
            if (op == "remove" && e.name == L"px.png") {
                removes.push_back(ms());
                if (clock.elapsed() >= 100ms) px->release();
            } else if (op == "stat" && e.name == L"nx.png") {
                stats.push_back(ms());
            } else {
                ++foreign;
            }
        });
        r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
        fake = clock.elapsed();
        released = !px->held();
    }
    CHECK_FALSE(r.ok);
    if (foreign == 0) {
        CHECK(released);
        CHECK(removes == (std::vector<long long>{0, 1, 3, 7, 15, 31, 63, 127}));
        CHECK(stats == (std::vector<long long>{255, 256, 258, 262, 270, 286, 318, 382}));
        CHECK(fake == 500ms);
        if (r.error.find("after 245 ms") == std::string::npos) std::printf("    error: %s\n", r.error.c_str());
        CHECK(r.error.find("1 sky file(s) could not be written, first day/skybox/nx.png") != std::string::npos);
        CHECK(r.error.find("still being deleted") != std::string::npos);
        CHECK(r.error.find("after 245 ms") != std::string::npos);
    } else {
        std::printf("    %d refusal(s) of other files (a real scanner): exact charges not checked\n", foreign);
        CHECK(removes.size() >= 1);
        CHECK(fake <= 500ms);
    }
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// R24 M3: a reader that denies read sharing for a moment (it lets go once the
// export has been refused) is waited out, not taken for a changed marker: when
// the export inspects the marker before replacing the previous export, and when
// it checks the marker before each rename over it (R21 H1). Before, the first
// refused the folder and the second stopped the export as if the marker had
// been replaced.
CM_TEST(skyexport, marker_unreadable_for_a_moment_is_waited_out) {
    constexpr DWORD kDenyRead = FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    SkySandbox sb("marker_unreadable");
    const fs::path marker = sb.parent / "Sky" / ".castlemist-sky";
    CHECK(sky_to(sb.parent, "Sky").ok);
    for (const bool during : {false, true}) {
        std::unique_ptr<HeldFile> scanner;
        if (!during) {
            scanner = std::make_unique<HeldFile>(marker, kDenyRead);
            CHECK(scanner->held());
        }
        ScopedFaultHook hold([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (during && !scanner && step == castlemist::core::AtomicStep::Write &&
                temp.find("equirect.png.tmp") != std::string::npos)
                scanner = std::make_unique<HeldFile>(marker, kDenyRead);
            return 0;
        });
        int reads = 0;
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (std::string(e.op) != "read" || e.name != L".castlemist-sky" || !scanner) return;
            ++reads;
            scanner->release();
        });
        const SkyExportReport r = sky_to(sb.parent, "Sky");
        CHECK(scanner != nullptr);
        if (!r.ok) std::printf("    %s: %s\n", during ? "during" : "before", r.error.c_str());
        CHECK(r.ok);
        CHECK(reads >= 1);
        CHECK(scanner && !scanner->held());
        CHECK(marker_of(sb.parent / "Sky")["complete"] == json(true));
        CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    }
    CHECK(sb.sentinels_intact());
}

// R24 M3: a previous export's file that a reader denying read sharing holds for
// a moment, while the export checks it before clearing it, is waited out too.
CM_TEST(skyexport, previous_file_unreadable_for_a_moment_is_waited_out) {
    constexpr DWORD kDenyRead = FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    SkySandbox sb("previous_unreadable");
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    const fs::path png = sb.parent / "Sky" / "day" / "skybox" / "px.png";
    HeldFile scanner(png, kDenyRead);
    CHECK(scanner.held());
    int reads = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (std::string(e.op) != "read" || e.name != L"px.png") return;
        ++reads;
        scanner.release();
    });
    const SkyExportReport r = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK(r.ok);
    CHECK_EQ(reads, 1);
    CHECK_FALSE(scanner.held());
    CHECK_EQ(r.rawSkyboxes, 1);
    CHECK(files_below(sb.parent / "Sky") == recorded(sb.parent / "Sky"));
    CHECK(sb.sentinels_intact());
}

// R24 M1: cancelled (the user closes the application) while the export waits
// for the marker a scanner holds for good, with the production limits (30 s):
// the export stops at once -- one refusal, no second wait -- reports cancelled,
// leaves no temporary file, the marker on disk says incomplete, and no sky.json
// is written. The next export, once the scanner lets go, replaces it whole.
CM_TEST(skyexport, cancel_while_the_marker_is_held_stops_at_once) {
    using namespace std::chrono_literals;
    const ScopedWaitLimits production(eg::kTransientBudget, eg::kExportWait);
    SkySandbox sb("cancel_marker_held");
    const fs::path sky = sb.parent / "Sky";
    const fs::path marker = sky / ".castlemist-sky";
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    std::unique_ptr<HeldFile> scanner;
    std::atomic<bool> cancel{false};
    int refused = 0;
    SkyExportReport r;
    const auto t0 = std::chrono::steady_clock::now();
    {
        ScopedFaultHook hold([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (!scanner && step == castlemist::core::AtomicStep::Write && temp.find("px.png.tmp") != std::string::npos)
                scanner = std::make_unique<HeldFile>(marker, kNoDeleteShare);
            return 0;
        });
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (std::string(e.op) != "rename" || e.name != L".castlemist-sky" || !scanner) return;
            ++refused;
            cancel = true;
        });
        SkyExportOptions opt{8, 16};
        opt.cancel = &cancel;
        r = write_skybox(cube_and_panorama_inputs(), sb.parent.string(), "Sky", opt);
    }
    const auto took = std::chrono::steady_clock::now() - t0;
    std::printf("    took %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
    CHECK(scanner && scanner->held());
    CHECK_FALSE(r.ok);
    CHECK(r.cancelled);
    CHECK_EQ(r.error, std::string("export cancelled"));
    CHECK_EQ(refused, 1);
    CHECK(took < 5s);   // well under the 30 s the marker would otherwise be waited for
    std::vector<std::string> temps;
    for (const auto& e : fs::recursive_directory_iterator(sky))
        if (e.path().filename().string().find(".tmp") != std::string::npos) temps.push_back(e.path().string());
    CHECK(temps.empty());
    CHECK_FALSE(fs::exists(sky / "sky.json"));
    CHECK(marker_of(sky)["complete"] == json(false));
    scanner.reset();
    const SkyExportReport again = sky_to(sb.parent, "Sky", cube_and_panorama_inputs());
    if (!again.ok) std::printf("    again: %s\n", again.error.c_str());
    CHECK(again.ok);
    CHECK(marker_of(sky)["complete"] == json(true));
    CHECK(files_below(sky) == recorded(sky));
    CHECK(sb.sentinels_intact());
}

// R24 M1: the world export's cancel flag reaches its sky stage. Closing the
// application while the sky export waits for its marker, which a scanner holds
// for good, used to leave the world export in that wait for up to 30 s (the
// sky export had no cancel flag, and the world export looked at its own only
// after the sky stage) -- past the application's 5 s shutdown wait. Now the
// sky export stops at the refusal and the world export reports cancelled,
// without a manifest; the sky folder's marker says incomplete.
CM_TEST(skyexport, world_export_cancel_reaches_a_sky_file_wait) {
    using namespace std::chrono_literals;
    const ScopedWaitLimits production(eg::kTransientBudget, eg::kExportWait);
    const castlemist::world::WorldScene s = castlemist::test_world::synthetic_world();
    castlemist::test_world::SyntheticModelSource src;
    SkyInputs in;   // one sky mode: a stored cube, nothing to bake
    in.sky.present = true;
    MapSkyMode mode;
    for (uint32_t i = 0; i < 6; ++i) {
        mode.cube[i] = 100 + i;
        in.textures[100 + i] = Image{8, 8, std::vector<uint8_t>(8 * 8 * 4, static_cast<uint8_t>(40 * i))};
    }
    in.sky.modes.push_back(mode);
    SkySandbox sb("world_cancel_sky");
    const fs::path dir = sb.parent / "world";
    const fs::path marker = dir / "sky" / ".castlemist-sky";
    std::atomic<bool> cancel{false};
    std::unique_ptr<HeldFile> scanner;
    int refused = 0;
    eg::WorldFolderReport r;
    const auto t0 = std::chrono::steady_clock::now();
    {
        ScopedFaultHook hold([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (!scanner && step == castlemist::core::AtomicStep::Write && temp.find("px.png.tmp") != std::string::npos)
                scanner = std::make_unique<HeldFile>(marker, kNoDeleteShare);
            return 0;
        });
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (std::string(e.op) != "rename" || e.name != L".castlemist-sky" || !scanner) return;
            ++refused;
            cancel = true;   // the user closes the application
        });
        eg::WorldFolderOptions o;
        o.threads = 1;
        o.texelsPerChunk = 16;   // small images keep the test fast
        o.cancel = &cancel;
        r = eg::export_world_folder(s, src, &in, dir.string(), o);
    }
    const auto took = std::chrono::steady_clock::now() - t0;
    std::printf("    took %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
    CHECK(scanner && scanner->held());
    CHECK_FALSE(r.ok);
    if (r.error != "export cancelled") std::printf("    error: %s\n", r.error.c_str());
    CHECK_EQ(r.error, std::string("export cancelled"));
    CHECK_EQ(refused, 1);
    CHECK(took < 10s);   // the sky wait alone would be 30 s
    CHECK_FALSE(fs::exists(dir / "manifest.json"));
    CHECK_FALSE(fs::exists(dir / "sky" / "sky.json"));
    {
        std::ifstream f(marker, std::ios::binary);
        const json m = json::parse(f, nullptr, false);
        CHECK(m.is_object() && m.value("complete", true) == false);
    }
    scanner.reset();
    // The sky folder is whole again on the next export.
    const SkyExportReport again = write_skybox(in, dir.string(), "sky", SkyExportOptions{8, 16});
    if (!again.ok) std::printf("    again: %s\n", again.error.c_str());
    CHECK(again.ok);
    CHECK(sb.sentinels_intact());
}
// R24 M1: cancelled while clearing the previous export, after a file of it is
// already gone: the journal on disk is the previous generation's list, marked
// incomplete, so nothing it recorded is orphaned, and the next export replaces
// what is left. The previous marker is read-only here (a Perforce-style
// checkout): it is made writable for that, as after a full clear.
CM_TEST(skyexport, cancel_while_clearing_keeps_the_previous_journal) {
    const ScopedWaitLimits production(eg::kTransientBudget, eg::kExportWait);
    SkySandbox sb("cancel_clearing");
    const fs::path sky = sb.parent / "Sky";
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    const std::vector<std::string> before = recorded(sky);
    fs::permissions(sky / ".castlemist-sky", fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    fs::perm_options::remove);
    const fs::path png = sky / "day" / "skybox" / "nx.png";
    HeldFile scanner(png, kNoDeleteShare);
    CHECK(scanner.held());
    std::atomic<bool> cancel{false};
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (std::string(e.op) != "remove" || e.name != L"nx.png") return;
        ++refused;
        cancel = true;
    });
    SkyExportOptions opt{8, 16};
    opt.cancel = &cancel;
    const SkyExportReport r = write_skybox(cube_and_panorama_inputs(), sb.parent.string(), "Sky", opt);
    CHECK_FALSE(r.ok);
    CHECK(r.cancelled);
    CHECK_EQ(refused, 1);
    CHECK(fs::exists(png));
    const json m = marker_of(sky);
    CHECK(m["complete"] == json(false));
    CHECK(recorded(sky) == before);   // every file of the previous export still recorded
    scanner.release();
    CHECK(sky_to(sb.parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(files_below(sky) == recorded(sky));
    CHECK(sb.sentinels_intact());
}
#endif

// Past MAX_PATH (an export deep under a Unity project): a previous export is
// replaced, a user file named like the current folder's sentinel survives in
// it, an unmarked folder is refused, and nothing else is touched.
CM_TEST(skyexport, long_path_folder_is_guarded) {
    SkySandbox sb("long_path");
    fs::path parent = sb.parent;
    std::vector<fs::path> chain;
    std::error_code ec;
    while (parent.native().size() < 280) {
        parent /= "a_rather_long_folder_name_0123456789";
        CHECK(eg::make_dirs(parent, ec));
        chain.push_back(parent);
    }
    sb.add_levels(chain);
    const fs::path sky = parent / "Sky";

    CHECK(sky_to(parent, "Sky", cube_and_panorama_inputs()).ok);
    CHECK(eg::entry_kind(sky / "day" / "skybox" / "px.png", ec) == eg::EntryKind::File);
    put(sky / "sentinel.txt", "user, named like the cwd's sentinel");
    put(sky / "stale.txt", "user");
    const SkyExportReport r = sky_to(parent, "Sky");
    CHECK(r.ok);
    if (!r.ok) std::printf("    error: %s\n", r.error.c_str());
    CHECK(eg::entry_kind(sky / "day" / "skybox" / "px.png", ec) == eg::EntryKind::None);
    CHECK(eg::entry_kind(sky / "day" / "baked" / "equirect.png", ec) == eg::EntryKind::File);
    CHECK(names_in(sky) == (std::vector<std::string>{".castlemist-sky", "day", "sentinel.txt", "sky.json", "stale.txt"}));
    CHECK_EQ(text_of(sky / "sentinel.txt"), std::string("user, named like the cwd's sentinel"));
    CHECK(sb.sentinels_intact());

    put(parent / "Mine" / "user.txt", "mine");
    CHECK_FALSE(sky_to(parent, "Mine").ok);
    CHECK(names_in(parent / "Mine") == std::vector<std::string>{"user.txt"});
    CHECK(sb.sentinels_intact());
}

CM_TEST(skyexport, report_json_fields) {
    SkyExportReport r;
    r.ok = true;
    r.folder = "C:/x/Sky";
    r.modesWritten = 2;
    r.rawSkyboxes = 1;
    r.warnings = {"a"};
    nlohmann::json j = report_json(r);
    CHECK(j["ok"].get<bool>());
    CHECK_EQ(j["folder"].get<std::string>(), std::string("C:/x/Sky"));
    CHECK_EQ(j["modesWritten"].get<int>(), 2);
    CHECK_EQ(j["rawSkyboxes"].get<int>(), 1);
    CHECK_EQ(j["warnings"].size(), size_t(1));
    CHECK(j["error"].is_null());
    r.ok = false;
    r.error = "no sky";
    CHECK_EQ(report_json(r)["error"].get<std::string>(), std::string("no sky"));
}

// ---------------------------------------------------------------------------
// Approximate sky, export side (gw2-sky.md amendment 2026-10-17)
// ---------------------------------------------------------------------------

namespace {

using MapHaze = castlemist::model::Extractor::MapHaze;
using MapEnvZone = castlemist::model::Extractor::MapEnvZone;

MapHaze haze_far(float r, float g, float b) {
    MapHaze h;
    h.farColor[0] = r; h.farColor[1] = g; h.farColor[2] = b; h.farColor[3] = 1;
    return h;
}

MapEnvZone square_zone(float half, MapHaze h) {
    MapEnvZone z;
    z.shapes.push_back({{-half, -half}, {half, -half}, {half, half}, {-half, half}});
    z.area = 4 * half * half;
    z.haze = {h, h, h};
    return z;
}

const InputLabel* find_label(const ApproxInputs& a, const std::string& input) {
    for (const InputLabel& l : a.labels)
        if (l.input == input) return &l;
    return nullptr;
}

} // namespace

// dataGlobal unless a zone's shapes cover more of parm.rect than the rest.
CM_TEST(skyexport, env_block_is_the_one_covering_most_of_the_map) {
    MapSky s = one_mode_sky();
    s.mapRect[0] = s.mapRect[1] = -100;
    s.mapRect[2] = s.mapRect[3] = 100;   // 40000
    CHECK_EQ(choose_env_block(s).zone, -1);
    s.zones.push_back(square_zone(50, haze_far(1, 0, 0)));   // 10000: global keeps 30000
    s.zones.push_back(square_zone(30, haze_far(0, 1, 0)));
    EnvBlockChoice c = choose_env_block(s);
    CHECK_EQ(c.zone, -1);
    CHECK(c.note.find("dataGlobal") != std::string::npos);
    s.zones[0] = square_zone(90, haze_far(1, 0, 0));        // 32400 > 40000 - 32400 - 3600
    c = choose_env_block(s);
    CHECK_EQ(c.zone, 0);
    CHECK(c.note.find("dataLocalArray[0]") != std::string::npos);
    CHECK(c.note.find("UNPROVEN") != std::string::npos);
}

// FogColorFar is haze[slot].farColor of the chosen block (slot 0 day, 1
// night), dataGlobal's when that zone has no haze; the light colour is taken
// as parseMapEnv gives it (R, G, B); every input is labelled.
CM_TEST(skyexport, approx_inputs_take_haze_slots_and_label_them) {
    SkyInputs in = panorama_inputs();
    in.sky.haze = {haze_far(0.1f, 0.2f, 0.3f), haze_far(0.4f, 0.5f, 0.6f), haze_far(0.7f, 0.8f, 0.9f)};
    castlemist::model::Extractor::MapEnvLight l;
    l.present = true;
    // R, G, B as parseMapEnv now gives them (it reorders the file's B, G, R at the
    // source; final review I1), so the sky takes them as they are, no second swap.
    l.sunColor[0] = 1.0f; l.sunColor[1] = 0.5f; l.sunColor[2] = 0.25f;
    l.sunDir[0] = 0; l.sunDir[1] = 0; l.sunDir[2] = 2;
    in.sky.lighting = {l, l, l};
    in.sky.hasGroundZ = true;
    in.sky.groundZ = -7000;
    ApproxInputs day = approx_inputs(in, 0), night = approx_inputs(in, 1), m2 = approx_inputs(in, 2);
    CHECK(day.haveFog);
    CHECK_NEAR(day.fogFar[2], 0.3f, 1e-6f);
    CHECK_NEAR(night.fogFar[0], 0.4f, 1e-6f);
    CHECK_NEAR(m2.fogFar[0], 0.1f, 1e-6f);   // mode 2 reads the day slot
    CHECK(day.haveSun);
    CHECK_NEAR(day.sunColor[0], 1.0f, 1e-6f);   // unchanged from parseMapEnv's R, G, B
    CHECK_NEAR(day.sunColor[2], 0.25f, 1e-6f);
    CHECK_NEAR(day.sunDir[2], 1.0f, 1e-6f);     // normalized
    in.sky.lighting[0].sunIntensity = in.sky.lighting[1].sunIntensity = 0.5f;
    CHECK_NEAR(approx_inputs(in, 0).sunColor[0], 0.5f, 1e-6f);   // colour times intensity, by day too
    CHECK_NEAR(approx_inputs(in, 1).sunColor[0], 0.5f, 1e-6f);
    CHECK_EQ(day.cameraZ, -7000.0f);
    const InputLabel* fog = find_label(day, "FogColorFar");
    CHECK(fog != nullptr);
    if (fog) CHECK(fog->source == InputSource::Derived);
    const InputLabel* sun = find_label(day, "sunClr.rgb");
    CHECK(sun != nullptr);
    if (sun) CHECK(sun->source == InputSource::Guess);
    CHECK(find_label(day, "camera z") != nullptr);
    CHECK(find_label(day, "env block") != nullptr);
    // A zone that covers most of the map gives its own haze.
    in.sky.mapRect[0] = in.sky.mapRect[1] = -100;
    in.sky.mapRect[2] = in.sky.mapRect[3] = 100;
    in.sky.zones.push_back(square_zone(95, haze_far(0.9f, 0.0f, 0.0f)));
    CHECK_NEAR(approx_inputs(in, 0).fogFar[0], 0.9f, 1e-6f);
    in.sky.zones[0].haze.clear();   // no haze of its own: dataGlobal's
    CHECK_NEAR(approx_inputs(in, 0).fogFar[0], 0.1f, 1e-6f);
    // No haze anywhere: no fog, labelled.
    in.sky.haze.clear();
    ApproxInputs none = approx_inputs(in, 0);
    CHECK_FALSE(none.haveFog);
    const InputLabel* nf = find_label(none, "FogColorFar");
    CHECK(nf != nullptr);
    if (nf) CHECK(nf->source == InputSource::Guess);
}

// sky.json records whether the bake is approximate, and the approximate one
// lists every mode's labelled inputs; the proven bake's images are unchanged.
CM_TEST(skyexport, approximate_flag_and_labels_in_sky_json) {
    SkyInputs in = panorama_inputs();
    in.sky.params.dayHazeDensity = 1;
    in.sky.params.dayHazeFalloff = 0.2f;
    in.sky.haze = {haze_far(0, 1, 0), haze_far(0, 1, 0)};
    SkyExportOptions opt;
    opt.faceSize = 8;
    opt.equirectWidth = 32;
    const castlemist::test::FsSandbox sb("skyexport", "approx_flag", true);
    fs::path parent = sb.dir;
    CHECK(write_skybox(in, parent.string(), "P", opt).ok);
    nlohmann::json p = read_json(parent / "P" / "sky.json");
    CHECK(p["approximate"] == false);
    CHECK_FALSE(p["modes"][0].contains("approxInputs"));
    CHECK(any_contains(p["modes"][0]["warnings"], "haze: inputs UNPROVEN"));
    opt.approximate = true;
    CHECK(write_skybox(in, parent.string(), "A", opt).ok);
    nlohmann::json a = read_json(parent / "A" / "sky.json");
    CHECK(a["approximate"] == true);
    const auto& m = a["modes"][0];
    CHECK(m["approxInputs"].is_array());
    bool fogDerived = false;
    for (const auto& l : m["approxInputs"])
        if (l["input"] == "FogColorFar" && l["source"] == "derived from static code") fogDerived = true;
    CHECK(fogDerived);
    CHECK(m["layers"] == nlohmann::json::array({"base", "haze"}));
    CHECK(any_contains(a["warnings"], "approximate sky"));
    CHECK(sb.intact());
    fs::remove_all(parent);
}

CM_TEST(skybake, ground_fill_fades_below_horizon) {
    const float upDir[3] = {0, 1, 0}, horizon[3] = {1, 0, 0}, down[3] = {0, -1, 0};
    const float s5 = std::sin(5.0f * 3.14159265f / 180), c5 = std::cos(5.0f * 3.14159265f / 180);
    const float below5[3] = {c5, -s5, 0};
    CHECK_EQ(ground_weight(upDir, 10), 0.0f);
    CHECK_EQ(ground_weight(horizon, 10), 0.0f);
    CHECK_EQ(ground_weight(down, 10), 1.0f);
    CHECK(std::fabs(ground_weight(below5, 10) - 0.5f) < 1e-3f);   // smoothstep midpoint
    CHECK_EQ(ground_weight(below5, 0), 1.0f);                     // band 0: hard edge

    GroundFill f{};
    Radiance grey = [](const float*) { return Rgb{0.5f, 0.5f, 0.5f}; };
    Radiance black = with_ground(grey, GroundOptions{GroundFill::Black, 10});
    Radiance white = with_ground(grey, GroundOptions{GroundFill::White, 10});
    Radiance skirt = with_ground(grey, GroundOptions{GroundFill::Skirt, 10});
    CHECK_EQ(black(upDir).r, 0.5f);
    CHECK_EQ(black(down).r, 0.0f);
    CHECK_EQ(white(down).g, 1.0f);
    CHECK_EQ(skirt(down).b, 0.5f);
    // Mirror: below the horizon is the sky above it (y flipped).
    Radiance updown = [](const float* d) { return Rgb{d[1], 0.0f, 0.0f}; };
    Radiance mirror = with_ground(updown, GroundOptions{GroundFill::Mirror, 10});
    CHECK(std::fabs(mirror(down).r + down[1]) < 1e-6f);
    CHECK(parse_ground_fill("mirror", f) && f == GroundFill::Mirror);

    CHECK(parse_ground_fill("white", f) && f == GroundFill::White);
    CHECK(parse_ground_fill(ground_fill_name(GroundFill::Skirt), f) && f == GroundFill::Skirt);
    CHECK(!parse_ground_fill("grey", f));
}

// ---- the stars as a 3D model, and live for Unity (star_export.h) ----

CM_TEST(star_export, glb_has_every_star_where_the_game_puts_it) {
    const castlemist::test::FsSandbox sb("star_export", "glb", true);
    const fs::path file = sb.dir / "stars.glb";
    castlemist::format::StarField f;
    f.present = true;
    f.scale = 0.125f;
    f.atlas = kAtlas;
    const float north = -kPi / 2;
    f.stars = {{north, 0, 0, 0.25f, 0, 0.5f},                       // on the horizon, due north
               {0, kPi / 6, 0.25f, 0.5f, 0, 0.25f},                 // east, 30 degrees up
               {1.0f, kPi / 2, 0.5f, 0.75f, 0.5f, 0.75f},           // the zenith
               {std::nanf(""), 0.5f, 0, 0.25f, 0, 0.25f},           // left out
               {0.5f, 0.5f, 0.25f, 0.25f, 0, 0.25f}};               // no width: left out
    const eg::StarAtlas atlas{4, 4, std::vector<uint8_t>(64, 128)};
    const std::string path = file.string();
    const eg::StarDomeReport r = eg::write_star_dome_glb(f, atlas, path);
    CHECK_EQ(r.error, std::string());
    CHECK_EQ(r.stars, size_t{3});

    std::ifstream in(file, std::ios::binary);
    const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    auto u32 = [&](size_t at) { uint32_t v = 0; std::memcpy(&v, all.data() + at, 4); return v; };
    CHECK(all.size() > 28);
    if (all.size() <= 28) return;
    CHECK_EQ(u32(0), 0x46546C67u);
    const uint32_t jsonLen = u32(12);
    const nlohmann::json doc = nlohmann::json::parse(all.substr(20, jsonLen));
    const char* const bin = all.data() + 20 + jsonLen + 8;
    const auto& prim = doc["meshes"][0]["primitives"][0];
    auto floats = [&](int accessor) {
        const auto& a = doc["accessors"][static_cast<size_t>(accessor)];
        const auto& bv = doc["bufferViews"][a["bufferView"].get<size_t>()];
        const size_t n = a["count"].get<size_t>() * (a["type"] == "VEC3" ? 3 : 2);
        std::vector<float> v(n);
        std::memcpy(v.data(), bin + bv.value("byteOffset", size_t{0}), n * 4);
        return v;
    };
    const std::vector<float> pos = floats(prim["attributes"]["POSITION"]), nrm = floats(prim["attributes"]["NORMAL"]),
                             uv = floats(prim["attributes"]["TEXCOORD_0"]);
    CHECK_EQ(pos.size(), size_t{3 * 4 * 3});
    CHECK_EQ(doc["accessors"][prim["indices"].get<size_t>()]["count"].get<int>(), 18);
    // glTF: east +X, up +Y, north -Z.
    const float want[3][3] = {{0, 0, -1}, {std::cos(kPi / 6), 0.5f, 0}, {0, 1, 0}};
    for (size_t s = 0; s < 3; ++s) {
        float mid[3] = {0, 0, 0};
        for (size_t k = 0; k < 4; ++k) {
            const float* p = &pos[(s * 4 + k) * 3];
            CHECK_NEAR(std::sqrt(dot3(p, p)), eg::kStarModelRadius, 1e-2f);
            for (int i = 0; i < 3; ++i) mid[i] += p[i] / 4;
        }
        CHECK(angle_between(mid, want[s]) < 1e-3f);
        CHECK(angle_between(&nrm[s * 12], want[s]) > 3.14f);   // toward the middle
    }
    // The north star: the u0 side to the west (left, looking north), v0 on top.
    // Half-sizes 2500 S du / 18432 and 2500 S dv / 18432 of the radius.
    const float hu = 2500 * 0.125f * 0.25f / 18432 * 100, hv = 2 * hu;
    CHECK_NEAR(pos[0], -hu, 1e-3f);
    CHECK_NEAR(pos[1], hv, 1e-3f);
    CHECK_EQ(uv[0], 0.0f);
    CHECK_EQ(uv[1], 0.0f);
    CHECK_NEAR(pos[9], hu, 1e-3f);
    CHECK_NEAR(pos[10], -hv, 1e-3f);
    CHECK_EQ(uv[6], 0.25f);
    CHECK_EQ(uv[7], 0.5f);
    // The first triangle faces the middle.
    float a[3], b[3];
    for (int i = 0; i < 3; ++i) { a[i] = pos[3 + i] - pos[i]; b[i] = pos[6 + i] - pos[i]; }
    const float cross[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    CHECK(dot3(cross, &nrm[0]) > 0);
    const auto& m = doc["materials"][0];
    CHECK_EQ(m["alphaMode"].get<std::string>(), std::string("BLEND"));
    CHECK(m.contains("emissiveTexture"));
    CHECK_EQ(doc["images"].size(), size_t{1});

    castlemist::format::StarField none = f;
    none.stars.clear();
    CHECK_FALSE(eg::write_star_dome_glb(none, atlas, path).error.empty());
    CHECK_FALSE(eg::write_star_dome_glb(f, atlas, (sb.dir / "no" / "such" / "x.glb").string()).error.empty());
    CHECK(sb.intact());
}

// The world export's 3D stars: off, the stars are in the baked sky and nowhere else;
// on, they are in files of their own and not in the sky. Never both.
CM_TEST(star_export, world_has_the_stars_baked_or_live_never_both) {
    castlemist::world::WorldScene s = castlemist::test_world::synthetic_world();
    castlemist::test_world::SyntheticModelSource src;
    SkyInputs in = panorama_inputs();
    in.textures[kNE] = in.textures[kSW] = in.textures[kT] = solid(8, 10, 10, 10, 255);
    in.sky.modes.push_back(in.sky.modes[0]);
    in.sky.skyDistance = 24576;
    in.sky.starFile = kStarFile;
    in.sky.params.dayStarDensity = 0;
    in.sky.params.nightStarDensity = 0.5f;
    in.stars = one_star(-kPi / 2, 0.5f, 10.0f);   // a big one, so the small test picture shows it
    in.textures[kAtlas] = solid(16, 200, 200, 200, 255);
    s.environment.sky = in.sky;
    const castlemist::test::FsSandbox sb("star_export", "world", true);
    auto brightest = [](const fs::path& p) {
        int w = 0, h = 0, n = 0;
        std::ifstream f(p, std::ios::binary);
        const std::string b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        uint8_t* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(b.data()), static_cast<int>(b.size()), &w, &h, &n, 4);
        int best = -1;
        for (int i = 0; px && i < w * h; ++i) best = std::max(best, static_cast<int>(px[i * 4]));
        stbi_image_free(px);
        return best;
    };
    eg::WorldFolderOptions o;
    o.threads = 1;
    o.texelsPerChunk = 16;
    for (const bool live : {false, true}) {
        const fs::path dir = sb.dir / (live ? "live" : "baked");
        o.stars3d = live;
        const eg::WorldFolderReport r = eg::export_world_folder(s, src, &in, dir.string(), o);
        if (!r.ok) std::printf("    %s\n", r.error.c_str());
        CHECK(r.ok);
        if (!r.ok) return;
        const nlohmann::json man = read_json(dir / "manifest.json"), sky = read_json(dir / "sky" / "sky.json");
        const int light = brightest(dir / "sky" / "night" / "baked" / "equirect.png");
        CHECK_EQ(man["environment"].contains("stars"), live);
        CHECK_EQ(fs::exists(dir / "environment" / ("stars_" + std::to_string(kAtlas) + ".png")), live);
        const nlohmann::json layers = sky["modes"][1]["layers"];
        CHECK_EQ(std::count(layers.begin(), layers.end(), "stars"), live ? 0 : 1);
        if (live) CHECK(light < 20);
        else CHECK(light > 100);
        if (!live) continue;
        const nlohmann::json& b = man["environment"]["stars"];
        CHECK_EQ(b["count"].get<int>(), 1);
        CHECK_EQ(b["radius"].get<float>(), 12288.0f);
        CHECK_EQ(b["density"][0].get<float>(), 0.0f);
        CHECK_EQ(b["density"][1].get<float>(), 0.5f);
        const nlohmann::json list = read_json(dir / b["file"].get<std::string>());
        CHECK_EQ(list["scale"].get<float>(), 10.0f);
        CHECK_NEAR(list["stars"][0][0].get<float>(), -kPi / 2, 1e-6f);
    }
    // A dome without a size cannot be built: the stars stay in the baked sky.
    const float distance = in.sky.skyDistance;
    in.sky.skyDistance = 0;
    CHECK_FALSE(eg::can_export_live_stars(in));
    in.sky.skyDistance = distance;
    CHECK(eg::can_export_live_stars(in));
    // No atlas: the option changes nothing, and says so.
    in.textures.erase(kAtlas);
    CHECK_FALSE(eg::can_export_live_stars(in));
    const eg::WorldFolderReport r = eg::export_world_folder(s, src, &in, (sb.dir / "none").string(), o);
    CHECK(r.ok);
    CHECK_FALSE(read_json(sb.dir / "none" / "manifest.json")["environment"].contains("stars"));
    CHECK(sb.intact());
}
