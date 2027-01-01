/// @file
/// @brief The model texture atlas bake (bake_model_atlas) against a real Gw2.dat: each test
///        names one model that came out wrong, and what a right bake of it has.
///
/// Built only with external/bgfx (tests/CMakeLists.txt). Skips without the archive
/// (GW2_TEST_DAT) or the struct template (GW2_TEST_TEMPLATE), and without a D3D11 device.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/gw2bgfx_view.h"

#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace bv = castlemist::gw2bgfxview;

namespace {

constexpr int kW = 64, kH = 64;
constexpr int kSize = 512;   // small atlases: the unwrap is most of the time

Gw2Dat& dat_or_skip() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried && !::castlemist::test::gate_data_free()) {
        tried = true;
        const char* env = std::getenv("GW2_TEST_DAT");
        if (env && *env) {
            if (FILE* f = std::fopen(env, "rb")) {
                std::fclose(f);
                try {
                    load_dat_file(dat, env);
                    ok = !dat.mft_data_list.empty();
                } catch (const std::exception&) {
                    ok = false;
                }
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!::castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return dat;
}

/// True when this machine has a hardware D3D11 device, which bgfx's Direct3D 11 backend needs.
bool have_device() {
    ID3D11Device* dev = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                 nullptr, nullptr)))
        return false;
    dev->Release();
    return true;
}

/// Sets environment variable @p name to @p value (nullptr: unset) for the scope, then puts
/// back what was there. The render DLL reads the same (UCRT) environment.
struct ScopedEnv {
    std::string name;
    std::optional<std::string> old;
    ScopedEnv(const char* n, const char* value) : name(n) {
        if (const char* o = std::getenv(n)) old = o;
        set(value);
    }
    void set(const char* value) { _putenv_s(name.c_str(), value ? value : ""); }
    ~ScopedEnv() { _putenv_s(name.c_str(), old ? old->c_str() : ""); }
};

/// The Game 1:1 surface on a hidden window, shut down at the end of the test. Time is pinned
/// (GW2_GAME11_TIME, read at initialize) so a material that animates by the wall clock draws
/// the same in every shot.
struct Surface {
    HWND wnd = nullptr;
    bool up = false;
    ~Surface() {
        if (up) bv::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
    void start() {
        CHECK(bv::available());   // this file is only built with external/bgfx
        if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_gw2bgfx_bake";
        RegisterClassA(&wc);   // fails harmlessly when already registered
        wnd = CreateWindowExA(0, wc.lpszClassName, "gw2bgfx bake test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                              wc.hInstance, nullptr);
        CHECK(wnd != nullptr);
        {
            ScopedEnv pin("GW2_GAME11_TIME", "12.5");
            up = bv::initialize(wnd);
        }
        CHECK(up);
        bv::on_resize(kW, kH);
    }
};

/// Model @p fileId as the export reads it, loaded in the Game 1:1 view too.
ModelPreview load(Gw2Dat& dat, uint32_t fileId) {
    const uint32_t row = FIXTURE_ROW(dat, fileId, "MODL");
    std::string err;
    if (!bv::set_model(dat, row, err)) ::castlemist::test::fail(__FILE__, __LINE__, "set_model failed: " + err);
    const ExtractedEntry e = extract_entry(dat, row);
    CHECK(e.model != nullptr);
    return *e.model;
}

/// @p model's baked texture of material number @p slot; null when it was not baked.
const ModelTextureCPU* baked(const ModelPreview& model, uint32_t slot) {
    for (const ModelTextureCPU& t : model.textures)
        if (t.fileId == (0x80000000u | slot)) return &t;
    return nullptr;
}

/// Bakes only material number @p slot of a copy of @p model.
ModelTextureCPU bake_one(ModelPreview model, uint32_t slot) {
    const std::set<uint32_t> only{slot};
    CHECK(bv::bake_model_atlas(model, kSize, &only));
    const ModelTextureCPU* t = baked(model, slot);
    CHECK(t != nullptr);
    return *t;
}

/// Means over the texels of one 0..3 channel, all texels or only those with some colour.
std::array<double, 4> mean(const ModelTextureCPU& t, bool colouredOnly) {
    std::array<double, 4> sum{};
    size_t n = 0;
    for (size_t p = 0; p + 3 < t.rgba.size(); p += 4) {
        if (colouredOnly && !t.rgba[p] && !t.rgba[p + 1] && !t.rgba[p + 2]) continue;
        for (size_t c = 0; c < 4; ++c) sum[c] += t.rgba[p + c];
        ++n;
    }
    for (double& s : sum) s /= static_cast<double>(std::max<size_t>(n, 1));
    return sum;
}

double mean_difference(const ModelTextureCPU& a, const ModelTextureCPU& b) {
    CHECK_EQ(a.rgba.size(), b.rgba.size());
    double sum = 0;
    for (size_t i = 0; i < a.rgba.size(); ++i) sum += std::abs(int(a.rgba[i]) - int(b.rgba[i]));
    return sum / static_cast<double>(std::max<size_t>(a.rgba.size(), 1));
}

}  // namespace

// 506639, a pile of skulls: its one material is number 1, and mesh 0 (a helper) has none.
CM_TEST(gw2bgfx_bake, ingame_real_skipped_material_number_is_baked) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 506639);
    CHECK_EQ(m.materials.size(), size_t(1));
    CHECK_EQ(m.materials[0].index, 1u);
    const std::vector<GVertex> helper = m.meshes[0].vertices;
    const std::string label = m.meshes[1].meshLabel;
    CHECK(!label.empty());

    const std::set<uint32_t> none{0}, only{1};
    CHECK(!bv::bake_model_atlas(m, kSize, &none));
    CHECK(bv::bake_model_atlas(m, kSize, &only));
    const ModelTextureCPU* t = baked(m, 1);
    CHECK(t != nullptr);
    CHECK(&m.textures[static_cast<size_t>(m.materials[0].diffuseTex)] == t);
    const auto c = mean(*t, true);
    CHECK(c[0] > 60 && c[0] > c[2]);   // yellow-grey bone

    CHECK_EQ(m.meshes[0].vertices.size(), helper.size());
    CHECK(std::memcmp(m.meshes[0].vertices.data(), helper.data(), helper.size() * sizeof(GVertex)) == 0);
    CHECK_EQ(m.meshes[1].materialIndex, 0u);
    CHECK_EQ(m.meshes[1].meshLabel, label);   // the export names its node by it
}

// 2599148, a plant: its leaves' shader reads the vertex colour as how far wind moves them. The
// view has no wind, so the test blows some: with the colour taken away the bake must differ.
CM_TEST(gw2bgfx_bake, ingame_real_vertex_colour_reaches_the_shader) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 2599148);
    ModelPreview plain = m;
    for (ModelMeshCPU& mesh : plain.meshes)
        for (GVertex& v : mesh.vertices) std::fill(std::begin(v.col), std::end(v.col), uint8_t{0});
    CHECK_EQ(mean_difference(bake_one(m, 2), bake_one(plain, 2)), 0.0);   // no wind, no difference
    bv::set_uniform_overrides({{"Wind", {0.5f, 0.5f, 0.0f, 1.0f}}, {"WindGust", {1.0f, 1.0f, 1.0f, 1.0f}}});
    const ModelTextureCPU blown = bake_one(m, 2), blownPlain = bake_one(plain, 2);
    bv::set_uniform_overrides({});
    CHECK(mean_difference(blown, blownPlain) > 0.5);
}

// 81068, a gate: lit from the side the view is lit from, so turning the model turns the light.
CM_TEST(gw2bgfx_bake, ingame_real_light_follows_the_view) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 81068);
    const ModelTextureCPU up = bake_one(m, 0);
    bv::set_rotation_trim(180, 0, 0);
    load(dat, 81068);
    const ModelTextureCPU down = bake_one(m, 0);
    bv::set_rotation_trim(0, 0, 0);
    CHECK(mean_difference(up, down) > 2.0);
}

// 3376226, the prismatic warclaw: seen only from in front, all that faces away was white rim glow.
CM_TEST(gw2bgfx_bake, ingame_real_far_side_is_not_all_rim_glow) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const auto c = mean(bake_one(load(dat, 3376226), 9), true);
    CHECK(c[0] > c[1] * 1.5 && c[0] > c[2] * 1.5);
}

// 3806316, a sword: its white blade core is a glow drawn by the material's second pass.
CM_TEST(gw2bgfx_bake, ingame_real_second_pass_and_glow_alpha) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelTextureCPU t = bake_one(load(dat, 3806316), 3);
    CHECK(mean(t, false)[0] > 40);
    // Added light: what is black adds nothing, so it must be clear.
    size_t blackOpaque = 0;
    for (size_t p = 0; p + 3 < t.rgba.size(); p += 4)
        blackOpaque += !t.rgba[p] && !t.rgba[p + 1] && !t.rgba[p + 2] && t.rgba[p + 3];
    CHECK_EQ(blackOpaque, size_t(0));
}

// 347780's ring fades by its one constant, diffade 0.0158, which the glTF writes as the base
// colour's alpha. The bake has it in the picture's alpha: not once more on top.
CM_TEST(gw2bgfx_bake, a_baked_fade_is_not_exported_twice) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 347780);
    const auto ring = std::find_if(m.materials.begin(), m.materials.end(), [](const ModelMaterialCPU& x) { return x.tint[3] < 0.5f; });
    CHECK(ring != m.materials.end());
    if (ring == m.materials.end()) return;
    const std::set<uint32_t> only{ring->index};
    CHECK(bv::bake_model_atlas(m, kSize, &only));
    CHECK(baked(m, ring->index) != nullptr);
    for (const float v : ring->tint) CHECK_EQ(v, 1.0f);

    // The door's heat haze is alpha 0 and stays so: baked, it is a grey plane.
    ModelPreview door = load(dat, 499261);
    const auto haze = std::find_if(door.materials.begin(), door.materials.end(),
                                   [](const ModelMaterialCPU& x) { return x.sceneDistortion && x.tint[3] == 0.0f; });
    CHECK(haze != door.materials.end());
    if (haze == door.materials.end()) return;
    CHECK(bv::bake_model_atlas(door, kSize, nullptr));
    CHECK_EQ(haze->tint[3], 0.0f);
}

// 499261, the haunted door: at rest its dark fade discards every texel. It baked solid black.
CM_TEST(gw2bgfx_bake, ingame_real_discarded_glass_is_clear) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    CHECK(mean(bake_one(load(dat, 499261), 0), false)[3] < 8);
}

// 1676758: one long thin piece made a sheet 387271 wide, and the bake crashed.
CM_TEST(gw2bgfx_bake, ingame_real_long_thin_piece_fits) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelTextureCPU t = bake_one(load(dat, 1676758), 2);
    CHECK(t.width <= kSize * 4 && t.height <= kSize * 4);
    CHECK(mean(t, true)[0] > 10);
}

// 675115, spore rocks of many small charts: a bilinear read anywhere on a triangle's edge finds
// colour in all four texels, not the black between the charts.
CM_TEST(gw2bgfx_bake, ingame_real_seams_hold_no_black) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 675115);
    const std::set<uint32_t> only{3};
    CHECK(bv::bake_model_atlas(m, kSize, &only));
    const ModelTextureCPU* t = baked(m, 3);
    CHECK(t != nullptr);
    size_t reads = 0, black = 0;
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (mesh.materialIndex >= m.materials.size() || m.materials[mesh.materialIndex].index != 3) continue;
        for (size_t i = 0; i < mesh.indices.size(); ++i) {
            const GVertex& a = mesh.vertices[mesh.indices[i]];
            const GVertex& b = mesh.vertices[mesh.indices[i % 3 == 2 ? i - 2 : i + 1]];
            const float x = (a.u + b.u) / 2 * t->width - 0.5f, y = (a.v + b.v) / 2 * t->height - 0.5f;
            for (int k = 0; k < 4; ++k) {
                const int tx = std::clamp(int(std::floor(x)) + (k & 1), 0, t->width - 1);
                const int ty = std::clamp(int(std::floor(y)) + (k >> 1), 0, t->height - 1);
                const uint8_t* px = &t->rgba[(size_t(ty) * t->width + tx) * 4];
                ++reads;
                black += !px[0] && !px[1] && !px[2];
            }
        }
    }
    CHECK(reads > 10000);
    // 0.15 before the padding was filled; what is left is charts too small to hold a texel.
    CHECK(double(black) / double(reads) < 0.03);
}

// 2599148's leaves are cut by more than the diffuse's alpha, and so are 499261's vines, which are
// not there at all at rest: what the shader discards is a hole, not black.
CM_TEST(gw2bgfx_bake, ingame_real_what_the_shader_cuts_is_a_hole) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelTextureCPU leaves = bake_one(load(dat, 2599148), 2);
    CHECK(leaves.hasCutout);
    size_t black = 0, seen = 0;
    for (size_t p = 0; p + 3 < leaves.rgba.size(); p += 4) {
        if (leaves.rgba[p + 3] < 64) continue;
        ++seen;
        black += !leaves.rgba[p] && !leaves.rgba[p + 1] && !leaves.rgba[p + 2];
    }
    CHECK(seen > 1000);
    CHECK(double(black) / double(seen) < 0.01);

    const ModelTextureCPU vines = bake_one(load(dat, 499261), 7);
    CHECK(vines.hasCutout);
    CHECK(mean(vines, false)[3] < 8);
}

// Without light, 231293 (one plain colour texture) is that texture, as bright on one side as on
// the other.
CM_TEST(gw2bgfx_bake, ingame_real_no_light_is_the_materials_own_colour) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 231293);
    const std::set<uint32_t> only{0};
    auto at = [](const ModelTextureCPU& t, float u, float v) {
        const int x = std::min(int((u - std::floor(u)) * t.width), t.width - 1);
        const int y = std::min(int((v - std::floor(v)) * t.height), t.height - 1);
        const uint8_t* px = &t.rgba[(size_t(y) * t.width + x) * 4];
        return (px[0] + px[1] + px[2]) / 3.0;
    };
    // How bright the bake is next to the texture, for the triangles facing either way of each
    // axis: read at the middle of each triangle (the bake keeps their order).
    ModelPreview b = m;
    CHECK(bv::bake_model_atlas(b, kSize, &only, bv::BakeLight::None));
    const ModelTextureCPU* t = baked(b, 0);
    CHECK(t != nullptr);
    std::array<double, 6> sum{}, src{};
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const ModelMeshCPU &from = m.meshes[i], &to = b.meshes[i];
        if (from.materialIndex >= m.materials.size() || m.materials[from.materialIndex].index != 0) continue;
        const ModelTextureCPU& tex = m.textures[size_t(m.materials[from.materialIndex].diffuseTex)];
        CHECK_EQ(from.indices.size(), to.indices.size());
        for (size_t k = 0; k + 2 < from.indices.size(); k += 3) {
            float n[3] = {}, u = 0, v = 0, bu = 0, bv = 0;
            for (size_t c = 0; c < 3; ++c) {
                const GVertex &a = from.vertices[from.indices[k + c]], &d = to.vertices[to.indices[k + c]];
                n[0] += a.nx / 3; n[1] += a.ny / 3; n[2] += a.nz / 3;
                u += a.u / 3; v += a.v / 3; bu += d.u / 3; bv += d.v / 3;
            }
            for (size_t axis = 0; axis < 3; ++axis)
                if (std::fabs(n[axis]) > 0.7f) {
                    sum[axis * 2 + (n[axis] < 0)] += at(*t, bu, bv);
                    src[axis * 2 + (n[axis] < 0)] += at(tex, u, v);
                }
        }
    }
    double all = 0, allSrc = 0;
    for (size_t i = 0; i < 6; ++i) {
        if (src[i] <= 0) continue;   // nothing faces that way
        CHECK_NEAR(sum[i] / src[i], 1.0, 0.2);   // few triangles on some sides, and the two are not read alike
        all += sum[i];
        allSrc += src[i];
    }
    CHECK_NEAR(all / allSrc, 1.0, 0.05);
}

// 347384, a sylvari: a character's shader, with a back light, a light curve and a reflection.
// Turned round under the view's light, it keeps its colour.
CM_TEST(gw2bgfx_bake, ingame_real_no_light_has_no_dark_side) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const std::set<uint32_t> only{0};
    auto bake = [&](float turn, bv::BakeLight light) {
        bv::set_rotation_trim(turn, 0, 0);
        ModelPreview m = load(dat, 347384);
        CHECK(bv::bake_model_atlas(m, kSize, &only, light));
        const ModelTextureCPU* t = baked(m, 0);
        CHECK(t != nullptr);
        return *t;
    };
    const ModelTextureCPU up = bake(0, bv::BakeLight::None), down = bake(180, bv::BakeLight::None);
    const ModelTextureCPU litUp = bake(0, bv::BakeLight::Game), litDown = bake(180, bv::BakeLight::Game);
    bv::set_rotation_trim(0, 0, 0);
    CHECK(mean_difference(up, down) < 0.5);
    CHECK(mean_difference(litUp, litDown) > 2.0);
    const auto c = mean(up, true);
    CHECK(c[1] > 30 && c[1] > c[2] * 1.5);   // green, not grey
}

// 814077, the asura gate: material 2 has a glow over its stone. The light bakes both into one;
// without light the glow is a texture of its own.
CM_TEST(gw2bgfx_bake, ingame_real_no_light_keeps_the_glow_apart) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 814077);
    const std::set<uint32_t> only{2, 9};
    ModelPreview lit = m, own = m;
    CHECK(bv::bake_model_atlas(lit, kSize, &only));
    CHECK(bv::bake_model_atlas(own, kSize, &only, bv::BakeLight::None));
    auto glow = [](const ModelPreview& p, uint32_t slot) -> const ModelTextureCPU* {
        for (const ModelMaterialCPU& mat : p.materials)
            if (mat.index == slot && mat.emissiveTex >= 0) return &p.textures[size_t(mat.emissiveTex)];
        return nullptr;
    };
    CHECK(glow(lit, 2) == nullptr);
    CHECK(glow(own, 9) == nullptr);   // plain stone
    CHECK(glow(own, 2) != nullptr);
    CHECK_EQ(glow(own, 2)->width, baked(own, 2)->width);
    CHECK(glow(own, 2)->fileId != baked(own, 2)->fileId);
    CHECK(mean(*glow(own, 2), false)[0] > 2);
}

// 17797, a risen: its two eyes are all that glows on the body, about 400 texels of 1.4 million.
CM_TEST(gw2bgfx_bake, ingame_real_no_light_keeps_a_small_glow) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 17797);
    const std::set<uint32_t> only{2};
    CHECK(bv::bake_model_atlas(m, kSize, &only, bv::BakeLight::None));
    const auto body = std::find_if(m.materials.begin(), m.materials.end(), [](const auto& mat) { return mat.index == 2; });
    CHECK(body != m.materials.end() && body->emissiveTex >= 0);
    const std::vector<uint8_t>& glow = m.textures[size_t(body->emissiveTex)].rgba;
    size_t bright = 0;
    for (size_t p = 0; p + 3 < glow.size(); p += 4) bright += glow[p] >= 200;
    CHECK(bright > 10);
}

// 347384: some vertices' bone weights add up to 0.99, and the skinning moved those points in the
// atlas: triangles whose texture is solid came out as holes.
CM_TEST(gw2bgfx_bake, ingame_real_uneven_bone_weights_leave_no_gap) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 347384);
    ModelPreview b = m;
    const std::set<uint32_t> only{0};
    CHECK(bv::bake_model_atlas(b, kSize, &only));
    const ModelTextureCPU* t = baked(b, 0);
    CHECK(t != nullptr);
    // Alpha of a triangle's middle and of three points around it: the lowest and the highest.
    auto alpha = [](const ModelTextureCPU& tex, const ModelMeshCPU& mesh, size_t k) {
        std::array<int, 2> range{255, 0};
        for (size_t p = 0; p < 4; ++p) {
            float u = 0, v = 0;
            for (size_t c = 0; c < 3; ++c) {
                const float w = p == 3 ? 1.0f / 3 : p == c ? 0.5f : 0.25f;
                u += w * mesh.vertices[mesh.indices[k + c]].u;
                v += w * mesh.vertices[mesh.indices[k + c]].v;
            }
            const int x = std::min(int((u - std::floor(u)) * tex.width), tex.width - 1);
            const int y = std::min(int((v - std::floor(v)) * tex.height), tex.height - 1);
            const int a = tex.rgba[(size_t(y) * tex.width + x) * 4 + 3];
            range = {std::min(range[0], a), std::max(range[1], a)};
        }
        return range;
    };
    size_t solid = 0, lost = 0;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const ModelMeshCPU &from = m.meshes[i], &to = b.meshes[i];
        if (from.materialIndex >= m.materials.size() || m.materials[from.materialIndex].index != 0) continue;
        CHECK_EQ(from.indices.size(), to.indices.size());
        for (size_t k = 0; k + 2 < from.indices.size(); k += 3) {
            const GVertex &p = to.vertices[to.indices[k]], &q = to.vertices[to.indices[k + 1]], &r = to.vertices[to.indices[k + 2]];
            const float area = std::fabs((q.u - p.u) * (r.v - p.v) - (r.u - p.u) * (q.v - p.v)) * t->width * t->height / 2;
            const ModelTextureCPU& tex = m.textures[size_t(m.materials[from.materialIndex].diffuseTex)];
            if (area < 20 || alpha(tex, from, k)[0] < 90) continue;
            ++solid;
            lost += alpha(*t, to, k)[1] < 64;
        }
    }
    CHECK(solid > 200);
    CHECK_EQ(lost, size_t(0));
}

// The light falls as the user has the model turned. A reload starts the turn afresh, and the
// saved one puts it back (the export reloads the model before it bakes).
CM_TEST(gw2bgfx_bake, ingame_real_light_follows_the_users_turn) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 81068);
    const ModelTextureCPU opened = bake_one(m, 0);
    bv::orbit(0, 3.14159f);
    bv::zoom(1.5f);
    const ModelTextureCPU turned = bake_one(m, 0);
    CHECK(mean_difference(opened, turned) > 2.0);
    const bv::ViewTurn turn = bv::view_turn();
    load(dat, 81068);
    CHECK_EQ(mean_difference(opened, bake_one(m, 0)), 0.0);
    bv::set_view_turn(turn);
    CHECK_EQ(mean_difference(turned, bake_one(m, 0)), 0.0);
}

/// Mean brightness of @p t, material number @p slot's bake, in the middle of the triangles of @p m
/// that face up and of those that face down (game axes: up is -Z).
std::array<double, 2> up_and_down(const ModelPreview& m, const ModelTextureCPU& t, uint32_t slot) {
    std::array<double, 2> sum{};
    std::array<size_t, 2> n{};
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (mesh.materialIndex >= m.materials.size() || m.materials[mesh.materialIndex].index != slot) continue;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            float u = 0, v = 0, nz = 0;
            for (size_t k = 0; k < 3; ++k) {
                const GVertex& c = mesh.vertices[mesh.indices[i + k]];
                u += c.u / 3;
                v += c.v / 3;
                nz += c.nz / 3;
            }
            if (std::abs(nz) < 0.5f) continue;
            const int x = std::clamp(int(u * t.width), 0, t.width - 1), y = std::clamp(int(v * t.height), 0, t.height - 1);
            const uint8_t* px = &t.rgba[(size_t(y) * t.width + x) * 4];
            sum[nz > 0] += (px[0] + px[1] + px[2]) / 3.0;
            ++n[nz > 0];
        }
    }
    CHECK(n[0] > 50 && n[1] > 50);
    return {sum[0] / double(n[0]), sum[1] / double(n[1])};
}

// 506639, the pile of skulls: the game's key light and its backlight are above, so what faces up
// is baked brighter than what faces down. With the lights in the wrong axes it was darker.
CM_TEST(gw2bgfx_bake, ingame_real_light_comes_from_above) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 506639);
    const std::set<uint32_t> only{1};
    CHECK(bv::bake_model_atlas(m, kSize, &only));
    const auto c = up_and_down(m, *baked(m, 1), 1);
    std::printf("  up %.1f, down %.1f\n", c[0], c[1]);
    CHECK(c[0] > 1.2 * c[1]);

    // The user's turn of the light is baked in, and only in the game's light.
    const ModelPreview fresh = load(dat, 506639);
    const auto bake = [&](bv::BakeLight light) {
        ModelPreview copy = fresh;
        CHECK(bv::bake_model_atlas(copy, kSize, &only, light));
        return *baked(copy, 1);
    };
    const ModelTextureCPU lit = bake(bv::BakeLight::Game), plain = bake(bv::BakeLight::None);
    bv::set_rig_turn(180, 0);
    CHECK(mean_difference(lit, bake(bv::BakeLight::Game)) > 2.0);
    CHECK_EQ(mean_difference(plain, bake(bv::BakeLight::None)), 0.0);
    bv::set_rig_turn(0, 0);
    CHECK_EQ(mean_difference(lit, bake(bv::BakeLight::Game)), 0.0);
}

// 49912: its skin (AMAT 16082, a light curve and a sun) glows nowhere: no false glow without light.
CM_TEST(gw2bgfx_bake, ingame_real_skin_has_no_glow) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 49912);
    const std::set<uint32_t> only{3};
    CHECK(bv::bake_model_atlas(m, kSize, &only, bv::BakeLight::None));
    CHECK(baked(m, 3) != nullptr);
    for (const ModelMaterialCPU& mat : m.materials)
        if (mat.index == 3) CHECK_EQ(mat.emissiveTex, -1);
}

// 49912 as in Game 1:1: its skin keeps its colour. Without CharLightCurve it was grey.
CM_TEST(gw2bgfx_bake, ingame_real_lit_skin_has_its_colour) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ModelPreview m = load(dat, 49912);
    const std::set<uint32_t> only{9};   // the face
    CHECK(bv::bake_model_atlas(m, kSize, &only, bv::BakeLight::Game));
    const ModelTextureCPU* t = baked(m, 9);
    CHECK(t != nullptr);
    const auto c = mean(*t, true);
    CHECK(c[0] > 1.15 * c[1] && c[1] > 1.05 * c[2]);
}

// A texture that no material uses any more after the bake loses its pixels, so an export leaves
// it out; one that a material still uses keeps them.
CM_TEST(gw2bgfx_bake, ingame_real_unused_textures_lose_their_pixels) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 347384);
    const std::set<uint32_t> one{0};
    for (const std::set<uint32_t>* only : {&one, static_cast<const std::set<uint32_t>*>(nullptr)}) {
        ModelPreview b = m;
        CHECK(bv::bake_model_atlas(b, kSize, only));
        size_t shared = 0;
        for (const ModelMaterialCPU& mat : b.materials) {
            CHECK(mat.diffuseTex >= 0 && !b.textures[size_t(mat.diffuseTex)].rgba.empty());
            shared += size_t(mat.diffuseTex) < m.textures.size();
        }
        CHECK_EQ(shared, size_t(only ? 1 : 0));   // material 1 kept the texture of both
        const size_t diffuse = size_t(m.materials[0].diffuseTex);
        CHECK_EQ(b.textures[diffuse].rgba.empty(), only == nullptr);
    }
}

// 1200313 (Astralaria): the stars on the blade fade in with `diffade`, which rests at 0: clear at
// rest, as in the Game 1:1 view, and a blue night sky with the fade on.
CM_TEST(gw2bgfx_bake, ingame_real_the_stars_of_astralaria_fade_in) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 1200313);
    CHECK(mean(bake_one(m, 3), false)[3] < 0.1);
    bv::set_uniform_overrides({{"diffade", {1.0f, 0.0f, 0.0f, 0.0f}}});
    const ModelTextureCPU shown = bake_one(m, 3);
    bv::set_uniform_overrides({});
    const auto c = mean(shown, true);
    CHECK(c[2] > 40 && c[2] > c[0]);
}

// 3122017: its long hanging cloth is the only mesh of its material, so the bake left it with no
// atlas of its own while Game 1:1 did not draw it.
CM_TEST(gw2bgfx_bake, ingame_real_cloth_is_baked) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 3122017);
    CHECK(!m.meshes.empty() && castlemist::extract::is_cloth_mesh(m.meshes.back()));
    const ModelTextureCPU t = bake_one(m, m.materials[m.meshes.back().materialIndex].index);
    const auto c = mean(t, true);
    std::printf("    mean colour %.0f %.0f %.0f\n", c[0], c[1], c[2]);
    CHECK(c[0] + c[1] + c[2] > 30);
}

// Cloth is lit by its own normals: the model turned half round is lit as one that stays put whose
// normals are turned. The skinned shaders unpack bytes, 2 * n - 1, so plain floats lean every one the same way.
CM_TEST(gw2bgfx_bake, ingame_real_cloth_is_lit_by_its_normals) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    const ModelPreview m = load(dat, 3122017);
    CHECK(!m.meshes.empty() && castlemist::extract::is_cloth_mesh(m.meshes.back()));
    const uint32_t cloth = m.materials[m.meshes.back().materialIndex].index;
    const auto lit = [&](const ModelPreview& of) {
        ModelPreview copy = of;
        const std::set<uint32_t> only{cloth};
        CHECK(bv::bake_model_atlas(copy, kSize, &only, bv::BakeLight::Game));
        return *baked(copy, cloth);
    };
    const ModelTextureCPU still = lit(m);
    ModelPreview half = m;
    for (GVertex& v : half.meshes.back().vertices)
        for (float* n : {&v.nx, &v.ny, &v.tx, &v.ty, &v.bx, &v.by}) *n = -*n;   // up is the model's z
    const ModelTextureCPU normals = lit(half);
    bv::set_rig_turn(180, 0);
    const ModelTextureCPU turned = lit(m);
    bv::set_rig_turn(0, 0);
    const double off = mean_difference(turned, normals), moved = mean_difference(turned, still);
    std::printf("    turned model against turned normals %.2f, against the still one %.2f\n", off, moved);
    CHECK(moved > 2.0);
    CHECK(off < 0.25 * moved);
}
