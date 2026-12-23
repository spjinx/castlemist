/// @file
/// @brief The "colour by" debug view's colours and UV islands (render/debug_colors.h).

#include "test_framework.h"

#include "debug_colors.h"
#include "detail/shaders.h"

#include "castlemist/render/model_renderer.h"

#include <windows.h>
#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#define CHECK_MSG(expr, msg)                                                           \
    do {                                                                               \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace dc = castlemist::render::debug_colors;
using Microsoft::WRL::ComPtr;

namespace {

int rgb_distance(dc::Rgb a, dc::Rgb b) {
    return std::abs(int(a.r) - int(b.r)) + std::abs(int(a.g) - int(b.g)) + std::abs(int(a.b) - int(b.b));
}

dc::Corner corner(float x, float y, float z, float u, float v) { return {x, y, z, u, v}; }

}  // namespace

// The light pass draws the model with the model shader's input layout, which D3D11
// matches by register: were `uv` in another place, the cut-out test would read the
// tangent and drop areas of opaque armor and skin.
CM_TEST(debug_colors, the_light_pass_reads_the_vertices_as_the_model_shader_does) {
    const auto inputs = [](const char* src, const char* entry) {
        ComPtr<ID3DBlob> code, err;
        ComPtr<ID3D11ShaderReflection> refl;
        std::vector<std::pair<std::string, unsigned>> out;
        CHECK(SUCCEEDED(D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, entry, "vs_5_0", 0, 0, &code, &err)));
        CHECK(SUCCEEDED(D3DReflect(code->GetBufferPointer(), code->GetBufferSize(), IID_ID3D11ShaderReflection,
                                   reinterpret_cast<void**>(refl.GetAddressOf()))));
        D3D11_SHADER_DESC desc{};
        refl->GetDesc(&desc);
        for (UINT i = 0; i < desc.InputParameters; ++i) {
            D3D11_SIGNATURE_PARAMETER_DESC p{};
            refl->GetInputParameterDesc(i, &p);
            out.emplace_back(p.SemanticName + std::to_string(p.SemanticIndex), p.Register);
        }
        return out;
    };
    const auto model = inputs(castlemist::render::shaders::kModel, "VSMain");
    const auto light = inputs(castlemist::render::shaders::kNormalGBuffer, "VSNrm");
    CHECK(!light.empty());
    for (const auto& in : light)
        CHECK_MSG(std::find(model.begin(), model.end(), in) != model.end(), in.first + " sits in another register");
}

// The same index is the same colour on every call: a submesh keeps its colour
// across loads, views and modes.
CM_TEST(debug_colors, same_index_same_colour) {
    for (uint32_t i : {0u, 1u, 7u, 63u, 4096u, 1000000u}) {
        const dc::Rgb a = dc::debug_color(i), b = dc::debug_color(i);
        CHECK(a.r == b.r && a.g == b.g && a.b == b.b);
        CHECK_EQ(dc::debug_color_packed(i), dc::debug_color_packed(i));
    }
}

// Neighbouring indices -- submesh 3 next to submesh 4 -- must not look alike, and
// no two of the first 64 may come close. The golden-ratio hue keeps them apart on
// the wheel; the band (index mod 4) separates the ones whose hues meet.
CM_TEST(debug_colors, first_indices_are_distinct) {
    constexpr uint32_t kN = 64;
    int worst = 1 << 30;
    for (uint32_t i = 0; i < kN; ++i)
        for (uint32_t j = i + 1; j < kN; ++j) worst = std::min(worst, rgb_distance(dc::debug_color(i), dc::debug_color(j)));
    CHECK_MSG(worst >= 40, "two of the first 64 colours are within " + std::to_string(worst) + " (sum of |dR|+|dG|+|dB|)");
    // Consecutive indices: far apart, not just different.
    int worst_next = 1 << 30;
    for (uint32_t i = 0; i + 1 < 256; ++i)
        worst_next = std::min(worst_next, rgb_distance(dc::debug_color(i), dc::debug_color(i + 1)));
    CHECK_MSG(worst_next >= 120, "consecutive colours within " + std::to_string(worst_next));
}

// No colour reads as the viewer's dark background (0.10, 0.11, 0.13): the brightest
// channel stays at 0.78 of full or more, for indices far past the first few.
CM_TEST(debug_colors, never_dark) {
    for (uint32_t i = 0; i < 5000; ++i) {
        const dc::Rgb c = dc::debug_color(i);
        const int top = std::max({int(c.r), int(c.g), int(c.b)});
        if (top < 198) {
            CHECK_MSG(false, "index " + std::to_string(i) + " is dark");
            return;
        }
    }
}

// Large indices (an island number in a big model) still spread over the wheel: the
// hue is taken from the fraction in double, so they do not collapse onto a few hues.
CM_TEST(debug_colors, large_indices_still_vary) {
    std::set<uint32_t> seen;
    for (uint32_t i = 1000000; i < 1000064; ++i) seen.insert(dc::debug_color_packed(i));
    CHECK_MSG(seen.size() >= 60, "only " + std::to_string(seen.size()) + " colours over 64 large indices");
}

// Packed as 0xAABBGGRR with alpha 0xFF: the layout the island pixel shader unpacks.
CM_TEST(debug_colors, packed_layout) {
    for (uint32_t i : {0u, 5u, 99u}) {
        const dc::Rgb c = dc::debug_color(i);
        const uint32_t p = dc::debug_color_packed(i);
        CHECK_EQ(p >> 24, 0xFFu);
        CHECK_EQ((p >> 16) & 0xFFu, uint32_t(c.b));
        CHECK_EQ((p >> 8) & 0xFFu, uint32_t(c.g));
        CHECK_EQ(p & 0xFFu, uint32_t(c.r));
    }
}

CM_TEST(debug_colors, hsv_primaries) {
    const dc::Rgb red = dc::hsv_to_rgb(0.0f, 1.0f, 1.0f);
    CHECK(red.r == 255 && red.g == 0 && red.b == 0);
    const dc::Rgb green = dc::hsv_to_rgb(1.0f / 3.0f, 1.0f, 1.0f);
    CHECK(green.r == 0 && green.g == 255 && green.b == 0);
    const dc::Rgb grey = dc::hsv_to_rgb(0.5f, 0.0f, 0.5f);
    CHECK(grey.r == grey.g && grey.g == grey.b);
}

// Two triangles over one edge with the same positions and UVs there: one island.
CM_TEST(uv_islands, shared_edge_is_one_island) {
    const std::vector<dc::Corner> c = {corner(0, 0, 0, 0, 0), corner(1, 0, 0, 1, 0), corner(0, 1, 0, 0, 1),
                                       corner(1, 1, 0, 1, 1)};
    const uint32_t idx[] = {0, 1, 2, 2, 1, 3};
    const dc::Islands is = dc::uv_islands(c, idx, 6);
    CHECK_EQ(is.islands.size(), size_t(1));
    CHECK_EQ(is.of_triangle.size(), size_t(2));
    CHECK_EQ(is.islands[0].triangles, 2u);
}

// The same edge in space but other UVs on each side -- a UV seam: two islands.
CM_TEST(uv_islands, uv_seam_splits) {
    const std::vector<dc::Corner> c = {corner(0, 0, 0, 0, 0),    corner(1, 0, 0, 1, 0),    corner(0, 1, 0, 0, 1),
                                       // the second triangle's own copies of the shared corners, elsewhere in UV
                                       corner(0, 1, 0, 0.5f, 0.5f), corner(1, 0, 0, 0.9f, 0.5f), corner(1, 1, 0, 0.9f, 0.9f)};
    const uint32_t idx[] = {0, 1, 2, 3, 4, 5};
    const dc::Islands is = dc::uv_islands(c, idx, 6);
    CHECK_EQ(is.islands.size(), size_t(2));
    CHECK(is.of_triangle[0] != is.of_triangle[1]);
}

// Split vertices for normals or tangents -- same position and UV, separate
// indices -- are one island: the split is not a seam in the texture.
CM_TEST(uv_islands, split_normals_weld) {
    const std::vector<dc::Corner> c = {corner(0, 0, 0, 0, 0), corner(1, 0, 0, 1, 0), corner(0, 1, 0, 0, 1),
                                       corner(0, 1, 0, 0, 1), corner(1, 0, 0, 1, 0), corner(1, 1, 0, 1, 1)};
    const uint32_t idx[] = {0, 1, 2, 3, 4, 5};
    const dc::Islands is = dc::uv_islands(c, idx, 6);
    CHECK_EQ(is.islands.size(), size_t(1));
}

// A mirrored half: at the mirror line both sides share positions and UVs, but one
// side's UVs wind the other way. Two islands, one marked clockwise -- the worm's
// centre seam (MODL 24471) is this.
CM_TEST(uv_islands, mirror_line_splits_and_marks_the_flipped_side) {
    // Left half x in [-1, 0], right half x in [0, 1]; both map to u in [0, 1] with
    // u = |x|, so the corners on x = 0 have u = 0 on both sides.
    const std::vector<dc::Corner> c = {corner(0, 0, 0, 0, 0),  corner(0, 1, 0, 0, 1),   // shared mirror line
                                       corner(1, 0, 0, 1, 0),  corner(-1, 0, 0, 1, 0)};
    const uint32_t idx[] = {0, 2, 1,    // right half
                            0, 1, 3};   // left half, its UVs mirrored
    const dc::Islands is = dc::uv_islands(c, idx, 6);
    CHECK_EQ(is.islands.size(), size_t(2));
    CHECK(is.islands[0].clockwise != is.islands[1].clockwise);
}

// Island numbers follow the first triangle, so the labelling depends only on the
// range; a trailing partial triangle is ignored and out-of-range indices do not crash.
CM_TEST(uv_islands, numbering_and_edges) {
    const std::vector<dc::Corner> c = {corner(0, 0, 0, 0, 0), corner(1, 0, 0, 1, 0), corner(0, 1, 0, 0, 1),
                                       corner(5, 0, 0, 0, 0), corner(6, 0, 0, 1, 0), corner(5, 1, 0, 0, 1)};
    const uint32_t idx[] = {3, 4, 5, 0, 1, 2, 0, 1};   // two lone triangles, then two stray indices
    const dc::Islands is = dc::uv_islands(c, idx, 8);
    CHECK_EQ(is.of_triangle.size(), size_t(2));
    CHECK_EQ(is.of_triangle[0], 0u);
    CHECK_EQ(is.of_triangle[1], 1u);
    CHECK_EQ(is.islands[1].first_triangle, 1u);

    const uint32_t bad[] = {0, 1, 99};
    const dc::Islands b = dc::uv_islands(c, bad, 3);
    CHECK_EQ(b.islands.size(), size_t(1));
    CHECK(dc::uv_islands(c, idx, 0).islands.empty());
}

// The view's own shader is compiled at startup, where a mistake only shows as a view
// that draws nothing: compile both stages here.
CM_TEST(debug_colors, colour_by_shader_compiles) {
    namespace sh = castlemist::render::shaders;
    for (const char* stage : {"VSColorBy", "PSColorBy"}) {
        ID3DBlob* b = nullptr;
        ID3DBlob* err = nullptr;
        const char* target = stage[0] == 'V' ? "vs_5_0" : "ps_5_0";
        const bool ok = SUCCEEDED(D3DCompile(sh::kColorBy, std::strlen(sh::kColorBy), "kColorBy", nullptr, nullptr, stage,
                                             target, 0, 0, &b, &err));
        if (!ok && err) std::fprintf(stderr, "%s: %s\n", stage, static_cast<const char*>(err->GetBufferPointer()));
        CHECK_MSG(ok, std::string(stage) + " does not compile");
        if (b) b->Release();
        if (err) err->Release();
    }
}

// The normal views' shaders compile; without them the model keeps its shading.
CM_TEST(debug_colors, normal_view_shaders_compile) {
    namespace sh = castlemist::render::shaders;
    for (const char* stage : {"VSNormal", "PSNormalMap", "PSWorldNormal"}) {
        ID3DBlob* b = nullptr;
        ID3DBlob* err = nullptr;
        const bool ok = SUCCEEDED(D3DCompile(sh::kNormalView, std::strlen(sh::kNormalView), "kNormalView", nullptr, nullptr,
                                             stage, stage[0] == 'V' ? "vs_5_0" : "ps_5_0", 0, 0, &b, &err));
        if (!ok && err) std::fprintf(stderr, "%s: %s\n", stage, static_cast<const char*>(err->GetBufferPointer()));
        CHECK_MSG(ok, std::string(stage) + " does not compile");
        if (b) b->Release();
        if (err) err->Release();
    }
}

// With no model there is no cutout to move, and a value set is one the slider can show.
CM_TEST(debug_colors, alpha_cutoff_starts_at_the_materials_own) {
    namespace r = castlemist::render;
    CHECK(r::alpha_cutoff_state() == r::CutoffState::NoShaders);
    CHECK(r::alpha_cutoff() < 0.0f);
    r::set_alpha_cutoff(3.0f);
    CHECK_EQ(r::alpha_cutoff(), 1.0f);
    r::set_alpha_cutoff(-1.0f);
    CHECK(r::alpha_cutoff() < 0.0f);
}
