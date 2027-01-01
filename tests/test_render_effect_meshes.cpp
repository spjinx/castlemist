/// @file
/// @brief The Direct3D 11 view's Full mode on blended (effect) meshes: each alpha rule draws, a
///        fade constant fades and is no tint, a black colour gate and an invisible material draw
///        nothing, a black diffuse takes the specular map, and effect lights stay in bounds.
///
/// Synthetic models only. The device tests skip without a D3D11 device (hardware or WARP).

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/render/model_renderer.h"
#include "detail/effect_alpha.h"
#include "detail/particle_sprites.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace r = castlemist::render;

namespace {

constexpr uint64_t kBlendPremultiplied = 0x4242000;       // One / InvSrcAlpha, as AMAT 23497 sets it
constexpr uint64_t kBlendAlpha = 0x10006565000ull;        // SrcAlpha / InvSrcAlpha, as AMAT 23507
constexpr uint64_t kBlendSubtract = 0x122222000ull;       // One / One, dest - source, as AMAT 54544

bool fx_have_device() {
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
            dev->Release();
            return true;
        }
    }
    return false;
}

HWND fx_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_effect_meshes";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "effect meshes test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance,
                           nullptr);
}

// The token32 a lowercase name packs to (the inverse of the base-23 decode).
uint32_t fx_token23(const std::string& name) {
    static const std::string kAlpha = "abcdefghiklmnopvrstuwxy";
    uint32_t v = 0;
    for (size_t i = name.size(); i-- > 0;) v = v * 23u + static_cast<uint32_t>(kAlpha.find(name[i]));
    return v + 0x30000000u;
}

ModelTextureCPU solid(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha) {
    ModelTextureCPU t;
    t.width = t.height = 2;
    for (int i = 0; i < 4; ++i) t.rgba.insert(t.rgba.end(), {red, green, blue, alpha});
    return t;
}

/// A square facing the camera on material 0, whose diffuse is one orange colour.
ModelPreview square_on_material(ModelMaterialCPU mat) {
    ModelMeshCPU m;
    const float xy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (const auto& p : xy) {
        GVertex v{};
        v.px = p[0];
        v.py = p[1];
        v.nz = -1.0f;
        v.u = v.v = 0.5f;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 0, 2, 3};
    m.vertexCount = 4;
    m.materialIndex = 0;
    ModelPreview mp;
    mp.meshes.push_back(std::move(m));
    mp.radius = 1.5f;
    mp.textures.push_back(solid(255, 128, 0, 200));
    mat.index = 0;
    mat.diffuseTex = 0;
    mp.materials.push_back(std::move(mat));
    return mp;
}

/// A blended material whose shader was read: @p output "opacity" or "premultiplied", lit or not.
ModelMaterialCPU blended(const char* output, bool lit) {
    ModelMaterialCPU m;
    m.isEffect = true;
    m.hasRenderState = true;
    m.renderState = std::string(output) == "premultiplied" ? kBlendPremultiplied : kBlendAlpha;
    auto rec = std::make_shared<castlemist::extract::ShaderRecipe>();
    rec->decoded = true;
    rec->alpha.diffuseAlpha = "opacity";
    rec->alpha.output = output;
    rec->lighting.lit = lit;
    m.recipe = rec;
    return m;
}

void set_constant(ModelMaterialCPU& m, const char* name, float x, float y = 0, float z = 0, float w = 0) {
    m.namedConstants.push_back({name, x});
    m.namedConstantVectors.push_back({name, {x, y, z, w}});
}

/// Marks @p name as a pixel uniform of @p m's shader, feeding @p feeds. As the recipe lists
/// `fadedif`: kind "fade", not bound.
void feeds(ModelMaterialCPU& m, const char* name, std::vector<std::string> into, const char* components = "x") {
    auto rec = std::make_shared<castlemist::extract::ShaderRecipe>(*m.recipe);
    castlemist::extract::RecipeUniform u;
    u.name = name;
    u.stage = 1;
    u.components = components;
    u.kind = "fade";
    u.feeds = std::move(into);
    rec->uniforms.push_back(u);
    m.recipe = rec;
}
void feeds_opacity(ModelMaterialCPU& m, const char* name) { feeds(m, name, {"emission", "opacity"}); }

/// The shader's first texture is @p role, and its channels in @p used ("g") are read.
void first_texture(ModelMaterialCPU& m, const char* role, const std::string& used) {
    auto rec = std::make_shared<castlemist::extract::ShaderRecipe>(*m.recipe);
    castlemist::extract::RecipeSampler t;
    t.slot = 0;
    t.role = role;
    for (size_t k = 0; k < 4; ++k)
        if (used.find("rgba"[k]) != std::string::npos) t.channels[k].uses.push_back("opacity");
    rec->samplers.push_back(t);
    m.recipe = rec;
}

bool near4(const float a[4], std::array<float, 4> b) {
    for (size_t k = 0; k < 4; ++k)
        if (std::fabs(a[k] - b[k]) > 1e-4f) {
            std::printf("  got %g %g %g %g\n", a[0], a[1], a[2], a[3]);
            return false;
        }
    return true;
}

/// @p mat on the square, with a rest clip that holds @p name as the file has it and a clip 1 that
/// holds it at @p v.
ModelPreview with_clip(ModelMaterialCPU mat, const char* name, std::array<float, 4> v) {
    mat.materialId = 21;
    const std::array<float, 4> atRest = *r::material_constant(mat, name);
    ModelPreview mp = square_on_material(std::move(mat));
    castlemist::granny::Anim rest, on;
    rest.name = "zeropose";
    on.name = "on";
    rest.valid = on.valid = true;
    rest.duration = 0.1f;
    on.duration = 2.0f;
    mp.animClips = {rest, on};
    ModelMatConstAnimCPU c;
    c.materialId = 21;
    c.constToken = fx_token23(name);
    std::copy_n(v.begin(), 4, c.initial);
    ModelMatConstAnimCPU before = c;
    std::copy_n(atRest.begin(), 4, before.initial);
    mp.animClipConsts = {{before}, {c}};
    mp.animClipUvs = {{}, {}};
    return mp;
}

/// A square on @p mat, with a shader that draws the scene behind it (@p glass) or only discards by it.
ModelPreview glass_pane(const ModelMaterialCPU& mat, bool glass) {
    ModelPreview mp = square_on_material(mat);
    mp.materials[0].diffuseTex = -1;
    mp.materials[0].index = 5;
    GameMaterial gm;
    gm.index = 5;
    gm.renderState = mat.renderState;
    auto rec = std::make_shared<castlemist::extract::ShaderRecipe>();
    rec->decoded = true;
    castlemist::extract::RecipeSampler scene;
    scene.textureIndex = 36;
    scene.channels[0].uses = {glass ? "unclassified" : "discard"};
    rec->samplers.push_back(scene);
    gm.recipe = rec;
    GameShaderUniform u;   // the scene at half its brightness
    u.name = "modxcol";
    gm.psUniforms.push_back(u);
    GameConstOverride half{};
    half.byteOff = u.byteOff;
    for (float& v : half.value) v = 0.25f;
    gm.psConsts.push_back(half);
    mp.gameMaterials.push_back(gm);
    return mp;
}

/// The frame, 3 bytes (B, G, R) a pixel, bottom row first.
struct FxFrame {
    int w = 0, h = 0;
    size_t stride = 0;
    std::vector<uint8_t> bmp;
    const uint8_t* at(int x, int y) const { return bmp.data() + 54 + stride * size_t(y) + size_t(x) * 3; }
};

FxFrame fx_frame() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("cm_test_effect_meshes_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path path = dir / "frame.bmp";
    r::save_screenshot(path.string().c_str());
    std::vector<uint8_t> bmp;
    if (FILE* fp = std::fopen(path.string().c_str(), "rb")) {
        uint8_t buf[4096];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, fp)) > 0) bmp.insert(bmp.end(), buf, buf + got);
        std::fclose(fp);
    }
    std::filesystem::remove_all(dir, ec);
    FxFrame f;
    if (bmp.size() < 54) return f;
    int32_t w = 0, h = 0;
    std::memcpy(&w, bmp.data() + 18, 4);
    std::memcpy(&h, bmp.data() + 22, 4);
    f.stride = (size_t(w) * 3 + 3) & ~size_t(3);
    if (w <= 0 || h <= 0 || bmp.size() < 54 + f.stride * size_t(h)) return f;
    f.w = w;
    f.h = h;
    f.bmp = std::move(bmp);
    return f;
}

/// How many pixels of the frame differ from its top-left (background) pixel.
int fx_covered_pixels() {
    const FxFrame f = fx_frame();
    if (!f.w) return -1;
    const uint8_t* bg = f.at(0, f.h - 1);   // the top row is the last one stored
    int n = 0;
    for (int y = 0; y < f.h; ++y)
        for (int x = 0; x < f.w; ++x) {
            const uint8_t* px = f.at(x, y);
            if (std::abs(px[0] - bg[0]) > 3 || std::abs(px[1] - bg[1]) > 3 || std::abs(px[2] - bg[2]) > 3) ++n;
        }
    return n;
}

/// The middle of the frame is green, more than it is red or blue.
bool fx_green_middle() {
    const FxFrame f = fx_frame();
    if (!f.w) return false;
    const uint8_t* px = f.at(f.w / 2, f.h / 2);
    return px[1] > px[0] + 30 && px[1] > px[2] + 30;
}

/// A Full view on its own window, for the life of one test.
struct FullView {
    HWND wnd = nullptr;
    bool ok = false;
    FullView() {
        wnd = fx_window(160, 160);
        ok = wnd && r::initialize(wnd);
        if (!ok) return;
        r::set_show_grid(false);
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_mode(r::RenderMode::Full);
        r::set_show_effects(false);
    }
    ~FullView() {
        r::clear_model();
        r::set_show_effects(true);
        r::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
};

}  // namespace

// Only a constant named as a colour is a tint. `diffade` (1,0,0,0) used to become "red, alpha 0"
// and `speccp` "half as bright, alpha 32".
CM_TEST(effect_meshes, only_a_colour_constant_is_a_tint) {
    using castlemist::extract::is_tint_constant;
    for (const char* n : {"modxcol", "ghotint", "tinter", "coltint", "difcol", "dcolor", "watcol"}) CHECK(is_tint_constant(n));
    for (const char* n : {"diffade", "fadedif", "opacity", "perturb", "distort", "speccp", "step", ""}) CHECK(!is_tint_constant(n));
}

// Rules 1 to 5 (detail/effect_alpha.h) each put the square on the screen.
CM_TEST(effect_meshes, each_alpha_rule_draws) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    struct Case { const char* output; bool lit; float rule; };
    for (const Case& c : {Case{"opacity", true, 2.0f}, Case{"premultiplied", true, 3.0f}, Case{"opacity", false, 4.0f},
                          Case{"premultiplied", false, 5.0f}}) {
        const ModelMaterialCPU m = blended(c.output, c.lit);
        CHECK_EQ(r::effect_alpha_mode(m), c.rule);
        r::set_model(square_on_material(m));
        const int n = fx_covered_pixels();
        if (n < 500) std::printf("  rule %.0f: %d pixels\n", c.rule, n);
        CHECK(n > 500);
    }
    ModelMaterialCPU guess = blended("opacity", true);
    guess.recipe.reset();   // no shader read: the old guess
    CHECK_EQ(r::effect_alpha_mode(guess), 1.0f);
    r::set_model(square_on_material(guess));
    CHECK(fx_covered_pixels() > 500);
}

// The light cones 1422148: rule 5, and their one constant is diffade = (1,0,0,0). It is the
// shader's fade (AMAT 23497: alpha x diffade.x), not a tint: 1 draws, 0 draws nothing, and a
// tint's alpha is never an opacity under rules 2 to 5.
CM_TEST(effect_meshes, a_rule_5_material_with_one_diffade_constant_draws) {
    ModelMaterialCPU m = blended("premultiplied", false);
    set_constant(m, "diffade", 1.0f);
    CHECK_EQ(r::effect_fade(m).alpha, 1.0f);   // the shader does not read it: no fade
    feeds_opacity(m, "diffade");
    CHECK_EQ(r::effect_alpha_mode(m), 5.0f);
    CHECK_EQ(r::effect_fade(m).alpha, 1.0f);
    ModelMaterialCPU faint = m;
    faint.namedConstantVectors[0].second[0] = 0.25f;
    CHECK_EQ(r::effect_fade(faint).alpha, 0.25f);
    ModelMaterialCPU gone = m;
    gone.namedConstantVectors[0].second[0] = 0.0f;

    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    r::set_model(square_on_material(m));
    CHECK(fx_covered_pixels() > 500);
    r::set_model(square_on_material(gone));
    CHECK_EQ(fx_covered_pixels(), 0);
}

// The haunted door 499261's energy planes: colhi and collow are black at rest, so the game draws
// nothing, and a clip sets them. Decided at the playhead, not at load.
CM_TEST(effect_meshes, a_black_colour_gate_draws_nothing_until_a_clip_opens_it) {
    ModelMaterialCPU m = blended("premultiplied", false);
    m.recipe = nullptr;   // AMAT 45571 takes no opacity from its diffuse: the old guess draws it
    m.materialId = 21;
    set_constant(m, "colhi", 0, 0, 0, 1);
    set_constant(m, "collow", 0, 0, 0, 1);
    CHECK(r::effect_look(m).hidden);
    const r::LiveConstants red = {{"collow", {1, 0, 0, 1}}};
    CHECK(!r::effect_look(m, &red).hidden);

    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    ModelPreview mp = square_on_material(m);
    castlemist::granny::Anim rest, open;
    rest.name = "zeropose";
    open.name = "open";
    rest.valid = open.valid = true;
    rest.duration = 0.1f;
    open.duration = 2.0f;
    mp.animClips = {rest, open};
    ModelMatConstAnimCPU lit;   // holds its value through the clip
    lit.materialId = 21;
    lit.constToken = fx_token23("colhi");
    lit.initial[0] = 1.0f;
    lit.initial[3] = 1.0f;
    ModelMatConstAnimCPU dark = lit;   // the rest clip's word comes first (clip_material_anim.h)
    dark.initial[0] = 0.0f;
    mp.animClipConsts = {{dark}, {lit}};
    mp.animClipUvs = {{}, {}};
    r::set_model(mp);
    r::set_animation(-1);
    CHECK_EQ(fx_covered_pixels(), 0);
    r::set_animation(1);
    r::set_anim_time(0.5f);
    CHECK(fx_covered_pixels() > 500);
    r::set_animation(-1);
    CHECK_EQ(fx_covered_pixels(), 0);
    r::set_mode(r::RenderMode::Plain);   // the shape is still there to look at
    CHECK(fx_covered_pixels() > 500);
    r::set_mode(r::RenderMode::Full);

    ModelMaterialCPU on = m;   // the file itself sets a colour: drawn at rest
    on.namedConstantVectors[0].second[0] = 0.5f;
    r::set_model(square_on_material(on));
    CHECK(fx_covered_pixels() > 500);
}

// The aquarium shield 1601555's hull: no render state came back and its one constant is
// opacity 0. Full drew it as a black blob.
CM_TEST(effect_meshes, a_material_that_draws_nothing_is_skipped_in_full) {
    ModelMaterialCPU m;
    set_constant(m, "opacity", 0.0f);
    CHECK(r::material_draws_nothing(m));
    ModelMaterialCPU withState = m;
    withState.hasRenderState = true;
    CHECK(!r::material_draws_nothing(withState));
    ModelMaterialCPU half;
    set_constant(half, "opacity", 0.5f);
    CHECK(!r::material_draws_nothing(half));
    CHECK(!r::material_draws_nothing(ModelMaterialCPU{}));
    ModelMaterialCPU haze;   // the door 499261's distortion plane: blended, bends the scene, no diffuse
    haze.isEffect = haze.hasRenderState = haze.sceneDistortion = true;
    CHECK(r::material_draws_nothing(haze));
    haze.isEffect = false;   // glass keeps its surface
    CHECK(!r::material_draws_nothing(haze));
    haze.isEffect = true;
    haze.diffuseTex = 0;     // it has a picture of its own
    CHECK(!r::material_draws_nothing(haze));
    ModelMaterialCPU hull;   // no effect of its shader file writes colour
    hull.paintsNothing = true;
    CHECK(r::material_draws_nothing(hull));

    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    for (const ModelMaterialCPU& none : {m, hull}) {
        r::set_mode(r::RenderMode::Full);
        r::set_model(square_on_material(none));
        CHECK_EQ(fx_covered_pixels(), 0);
        r::set_mode(r::RenderMode::GameShader);   // nor a stand-in for the shader it has not
        CHECK_EQ(fx_covered_pixels(), 0);
    }
    r::set_model(square_on_material(half));
    CHECK(fx_covered_pixels() > 500);
    r::set_mode(r::RenderMode::Full);
    r::set_model(square_on_material(m));
    r::set_mode(r::RenderMode::Plain);
    CHECK(fx_covered_pixels() > 500);
    r::set_mode(r::RenderMode::Full);
    r::set_model(square_on_material(half));
    CHECK(fx_covered_pixels() > 500);
}

// A pane of heat haze with no diffuse of its own: skipped as "draws nothing" until Full had a
// glass pass, which draws it. It is found by its place in the list, not by the file's number (5
// here), and a black colour gate still hides it.
CM_TEST(effect_meshes, glass_is_drawn_unless_its_colour_gate_is_black) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    ModelMaterialCPU m;
    m.isEffect = m.hasRenderState = m.sceneDistortion = true;
    m.renderState = kBlendAlpha;
    CHECK(r::material_draws_nothing(glass_pane(m, true).materials[0]));
    r::set_model(glass_pane(m, true));
    CHECK(fx_covered_pixels() > 500);
    r::set_model(glass_pane(m, false));   // the scene only feeds a discard: no glass, and nothing to draw
    CHECK_EQ(fx_covered_pixels(), 0);
    set_constant(m, "colhi", 0, 0, 0, 1);
    set_constant(m, "collow", 0, 0, 0, 1);
    r::set_model(glass_pane(m, true));
    CHECK_EQ(fx_covered_pixels(), 0);
    m.namedConstantVectors[0].second[0] = 0.5f;
    r::set_model(glass_pane(m, true));
    CHECK(fx_covered_pixels() > 500);
}

// Heat haze writes no depth: the glow behind it, or inside a shell of it, still shows. Glass that does write it hides
// that glow, as in the game.
CM_TEST(effect_meshes, a_glow_shows_through_heat_haze) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    ModelMaterialCPU m;
    m.hasRenderState = m.sceneDistortion = true;
    for (uint32_t flags : {0x41u, 0x1u}) {
        int shown = 0;
        for (float z : {-0.5f, 0.5f}) {   // one of them is behind the pane
            ModelPreview mp = glass_pane(m, true);
            mp.gameMaterials[0].shaderPassFlags = flags;
            ModelPreview glow = square_on_material(blended("opacity", false));
            for (GVertex& v : glow.meshes[0].vertices) v.pz = z;
            glow.meshes[0].materialIndex = 1;
            glow.materials[0].index = 6;
            glow.materials[0].diffuseTex = static_cast<int>(mp.textures.size());
            mp.textures.push_back(solid(0, 255, 0, 200));
            mp.meshes.push_back(glow.meshes[0]);
            mp.materials.push_back(glow.materials[0]);
            r::set_model(mp);
            shown += fx_green_middle();
        }
        CHECK_EQ(shown, flags & 0x40 ? 2 : 1);
    }
}

// A green prop that has glass: a tool's flat colour wins over whatever its material would do. Each
// kind is drawn in its colour where the material is glass, has a black colour gate and draws
// nothing. Between two solid squares only OnTop is seen.
CM_TEST(effect_meshes, a_flat_colour_wins_over_glass_and_hiding) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    using Flat = ModelMaterialCPU::Flat;
    ModelMaterialCPU m;
    m.isEffect = m.hasRenderState = m.sceneDistortion = true;
    m.renderState = kBlendAlpha;
    set_constant(m, "colhi", 0, 0, 0, 1);
    set_constant(m, "collow", 0, 0, 0, 1);
    m.tint[0] = m.tint[2] = 0.0f;
    r::set_model(glass_pane(m, true));
    CHECK_EQ(fx_covered_pixels(), 0);   // the material by itself
    for (Flat flat : {Flat::Solid, Flat::SeeThrough, Flat::OnTop}) {
        m.flat = flat;
        const std::string kind = "flat " + std::to_string(static_cast<int>(flat));
        ModelPreview mp = glass_pane(m, true);
        r::set_model(mp);
        if (fx_covered_pixels() <= 500) ::castlemist::test::fail(__FILE__, __LINE__, kind + ": not drawn");
        if (!fx_green_middle()) ::castlemist::test::fail(__FILE__, __LINE__, kind + ": not green");
        // An orange square on each side of it: one of them is in front.
        const ModelPreview solid_square = square_on_material(ModelMaterialCPU{});
        for (float z : {-0.5f, 0.5f}) {
            ModelMeshCPU side = solid_square.meshes[0];
            side.materialIndex = 1;
            for (GVertex& v : side.vertices) v.pz = z;
            mp.meshes.push_back(std::move(side));
        }
        mp.materials.push_back(solid_square.materials[0]);
        mp.materials[1].index = 6;
        r::set_model(mp);
        if (fx_green_middle() != (flat == Flat::OnTop)) ::castlemist::test::fail(__FILE__, __LINE__, kind + ": between two squares");
    }
}

// The warclaw 3376226's crystal: a solid material whose diffuse is black all over and that has
// a specular map takes the specular map as its base colour.
CM_TEST(effect_meshes, a_black_diffuse_takes_the_specular_map) {
    std::vector<ModelTextureCPU> tex = {solid(0, 0, 0, 255), solid(90, 20, 20, 255), solid(200, 200, 200, 255)};
    ModelMaterialCPU m;
    m.diffuseTex = 0;
    CHECK_EQ(r::material_base_texture(m, tex), 0);   // no specular map: the diffuse
    ModelMaterialCPU::ExtraTexture x;
    x.texIndex = 1;
    x.role = "specular";
    m.extraTextures.push_back(x);
    CHECK_EQ(r::material_base_texture(m, tex), 1);
    m.diffuseTex = 2;                                // a diffuse with colour stays
    CHECK_EQ(r::material_base_texture(m, tex), 2);
    m.diffuseTex = 0;
    m.isEffect = true;                               // a blended material's black is its own
    CHECK_EQ(r::material_base_texture(m, tex), 0);
    m.isEffect = false;
    m.extraTextures[0].role = "mask";
    CHECK_EQ(r::material_base_texture(m, tex), 0);
    m.diffuseTex = -1;
    CHECK_EQ(r::material_base_texture(m, tex), -1);
}

// The wolf statue 74146: the alpha of its stone is shine. It looks like holes, and Full showed only dots.
CM_TEST(effect_meshes, the_games_shader_says_what_has_holes) {
    ModelTextureCPU t = solid(90, 90, 90, 255);
    ModelMaterialCPU m;
    CHECK(!r::diffuse_has_holes(m, t));
    t.hasCutout = true;
    CHECK(r::diffuse_has_holes(m, t));    // no game shader: as the pixels look
    m.hasRenderState = true;
    CHECK(!r::diffuse_has_holes(m, t));   // a shader that cuts nothing
    m.shaderDiscards = true;
    CHECK(r::diffuse_has_holes(m, t));    // leaves, hair, fences
}

// Effect lights are drawn as discs, which is the preview's own choice: none for a light with no
// strength, and none wider than the cap (a quarter of the model's size).
CM_TEST(effect_meshes, effect_light_discs_stay_in_bounds) {
    EffectLightCPU off, room, small;
    off.intensity = 0.0f;
    off.farDistance = 50.0f;
    room.farDistance = 4000.0f;   // made to reach a whole room
    small.farDistance = 2.0f;
    const auto none = [](int) { return 1.0f; };
    const auto half_width = [&](const EffectLightCPU& l, float cap) {
        const auto s = r::build_sprites(nullptr, {l}, {1, 0, 0}, {0, 1, 0}, none, {}, 1.0f, cap);
        float lo = 1e30f, hi = -1e30f;
        for (const auto& v : s.vtx) lo = std::min(lo, v.x), hi = std::max(hi, v.x);
        return s.vtx.empty() ? 0.0f : (hi - lo) * 0.5f;
    };
    CHECK_EQ(half_width(off, 10.0f), 0.0f);
    CHECK(r::build_sprites(nullptr, {off}, {1, 0, 0}, {0, 1, 0}, none, {}, 1.0f, 10.0f).spans.empty());
    CHECK_NEAR(half_width(room, 10.0f), 10.0f, 1e-3f);
    CHECK_NEAR(half_width(room, 0.0f), 2000.0f, 1e-1f);   // no model to measure against: as it was
    CHECK_NEAR(half_width(small, 10.0f), 1.0f, 1e-4f);
}

// Every fade the shader multiplies by counts (extract::is_fade_constant), under every rule, and
// goes where the shader puts it.
CM_TEST(effect_meshes, fades_go_to_the_alpha_or_the_colour_as_the_shader_does) {
    // AMAT 185120: alpha = mask x fadedif.x, and the diffuse alpha is not an opacity (rule 1).
    ModelMaterialCPU decal = blended("opacity", true);
    {
        auto rec = std::make_shared<castlemist::extract::ShaderRecipe>(*decal.recipe);
        rec->alpha.diffuseAlpha = "unused";
        decal.recipe = rec;
    }
    set_constant(decal, "fadedif", 0.5f, 0.5f, 0.5f, 0.5f);
    CHECK_EQ(r::effect_alpha_mode(decal), 1.0f);
    CHECK(near4(r::effect_look(decal).tint, {1, 1, 1, 1}));   // the shader does not read it
    feeds(decal, "fadedif", {"discard", "opacity"});
    decal.tint[3] = 0.5f;   // as the extractor sets it: counted once
    CHECK(near4(r::effect_look(decal).tint, {1, 1, 1, 0.5f}));

    // AMAT 54544: subtractive, colour x fadedif.x.
    ModelMaterialCPU shadow = decal;
    {
        auto rec = std::make_shared<castlemist::extract::ShaderRecipe>(*shadow.recipe);
        rec->uniforms[0].feeds = {"emission"};
        rec->alpha.output = "constant";
        shadow.recipe = rec;
    }
    shadow.renderState = kBlendSubtract;
    CHECK(near4(r::effect_look(shadow).tint, {0.5f, 0.5f, 0.5f, 1}));

    // AMAT 19116: One source, rgba x diffade.x, and the pass does not multiply by alpha itself.
    ModelMaterialCPU glow = blended("opacity", false);
    glow.renderState = kBlendPremultiplied;
    set_constant(glow, "diffade", 0.25f);
    feeds_opacity(glow, "diffade");
    CHECK(near4(r::effect_look(glow).tint, {0.25f, 0.25f, 0.25f, 0.25f}));
    // AMAT 23497: the pass multiplies the colour by that alpha, so once is enough.
    ModelMaterialCPU premul = blended("premultiplied", false);
    set_constant(premul, "diffade", 0.25f);
    feeds_opacity(premul, "diffade");
    CHECK(near4(r::effect_look(premul).tint, {1, 1, 1, 0.25f}));

    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    for (ModelMaterialCPU m : {decal, shadow, glow}) {
        r::set_model(square_on_material(m));
        CHECK(fx_covered_pixels() > 500);
        const char* name = m.namedConstantVectors[0].first.c_str();
        ModelMaterialCPU gone = m;
        gone.namedConstantVectors[0].second = {0, 0, 0, 0};
        r::set_model(with_clip(gone, name, {1, 0, 0, 0}));   // and a clip fades it in
        r::set_animation(-1);
        CHECK_EQ(fx_covered_pixels(), 0);
        r::set_animation(1);
        CHECK(fx_covered_pixels() > 500);
    }
}

// 2592265's outerbubble (AMAT 2591868): subtractive, colour x the constant `color`, which is
// black. Full drew a black oval.
CM_TEST(effect_meshes, a_colour_constant_the_shader_multiplies_by) {
    ModelMaterialCPU m = blended("opacity", false);
    {
        auto rec = std::make_shared<castlemist::extract::ShaderRecipe>(*m.recipe);
        rec->alpha.diffuseAlpha = "unused";
        m.recipe = rec;
    }
    set_constant(m, "color", 0, 0, 0, 1);
    set_constant(m, "perturb", 0.26f);
    CHECK(near4(r::effect_look(m).tint, {1, 1, 1, 1}));   // not read by the shader
    feeds(m, "color", {"emission", "opacity"}, "xyzw");
    ModelMaterialCPU half = m;
    half.namedConstantVectors[0].second = {1, 0.5f, 0.25f, 0.5f};
    CHECK(near4(r::effect_look(half).tint, {1, 0.5f, 0.25f, 0.5f}));
    m.renderState = kBlendSubtract;
    CHECK(near4(r::effect_look(m).tint, {0, 0, 0, 1}));

    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    r::set_model(with_clip(m, "color", {1, 1, 1, 1}));
    r::set_animation(-1);
    CHECK_EQ(fx_covered_pixels(), 0);
    r::set_animation(1);
    CHECK(fx_covered_pixels() > 500);
}

// 2752518's cloth (the fire AMAT 2351649): the first texture is a shape, read by its green, and
// the colour is colorl to colorh. Rule 1 drew the shape itself, black.
CM_TEST(effect_meshes, a_fire_shader_with_a_shape_map_takes_rule_6) {
    ModelMaterialCPU m = blended("opacity", false);
    {
        auto rec = std::make_shared<castlemist::extract::ShaderRecipe>(*m.recipe);
        rec->alpha.diffuseAlpha = "unknown";
        m.recipe = rec;
    }
    m.renderState = kBlendPremultiplied;
    set_constant(m, "colorl", 0, 0, 1, 1);
    set_constant(m, "colorh", 1, 0.5f, 1, 1);
    ModelMaterialCPU red = m, named = m, straight = m;
    first_texture(m, "fireshape", "g");
    first_texture(red, "mask", "rg");
    first_texture(named, "diffuse", "g");
    first_texture(straight, "fireshape", "g");
    straight.renderState = kBlendAlpha;
    CHECK_EQ(r::effect_alpha_mode(m), 6.0f);
    CHECK_EQ(r::effect_alpha_mode(red), 1.0f);
    CHECK_EQ(r::effect_alpha_mode(named), 1.0f);
    CHECK_EQ(r::effect_alpha_mode(straight), 1.0f);
    CHECK(near4(r::effect_look(m).tint, {0.5f, 0.25f, 1, 1}));
    set_constant(m, "firefad", 0.0f, 1.0f);
    feeds_opacity(m, "firefad");

    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    r::set_model(with_clip(m, "firefad", {1, 0, 0, 0}));
    r::set_animation(-1);
    CHECK_EQ(fx_covered_pixels(), 0);
    r::set_animation(1);
    CHECK(fx_covered_pixels() > 500);
    ModelPreview empty = with_clip(m, "firefad", {1, 0, 0, 0});
    empty.textures[0] = solid(255, 0, 255, 255);   // no green: outside the shape
    r::set_model(empty);
    r::set_animation(1);
    CHECK_EQ(fx_covered_pixels(), 0);
}

// "Draws nothing" is asked again when a clip moves `opacity`.
CM_TEST(effect_meshes, an_invisible_material_shows_when_a_clip_sets_its_opacity) {
    ModelMaterialCPU m;
    set_constant(m, "opacity", 0.0f);
    m.tint[3] = 0.0f;
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    r::set_model(with_clip(m, "opacity", {1, 0, 0, 0}));
    r::set_animation(-1);
    CHECK_EQ(fx_covered_pixels(), 0);
    r::set_animation(1);
    CHECK(fx_covered_pixels() > 500);
    r::set_animation(-1);
    CHECK_EQ(fx_covered_pixels(), 0);
}

namespace {

std::vector<uint8_t> fx_compile(const char* src, const char* target) {
    ID3DBlob* b = nullptr;
    std::vector<uint8_t> out;
    if (SUCCEEDED(D3DCompile(src, std::strlen(src), "fx", nullptr, nullptr, "main", target, 0, 0, &b, nullptr))) {
        const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
        out.assign(p, p + b->GetBufferSize());
    }
    if (b) b->Release();
    return out;
}

/// The square with a game shader of its own, for the Shader view.
ModelPreview game_square(const char* ps) {
    ModelPreview mp = square_on_material(ModelMaterialCPU{});
    GameMaterial gm;
    gm.ok = true;
    gm.vsDXBC = fx_compile("cbuffer C : register(b0) { float4x4 wvp; };"
                           "float4 main(float3 p : POSITION) : SV_Position { return mul(float4(p, 1), wvp); }", "vs_5_0");
    GameShaderUniform u;
    u.name = "WorldViewProjection";
    u.type = 4;   // a matrix
    u.vec4s = 4;
    u.byteOff = 0;
    gm.vsUniforms.push_back(u);
    gm.vsConstBuf = 64;
    gm.psDXBC = fx_compile(ps, "ps_5_0");
    mp.gameMaterials.push_back(gm);
    return mp;
}

}  // namespace

// Refracting glass (AMAT 49659, the flask 3769964) draws the scene behind it. The Shader view
// bound its light buffer there, and the glass was solid white. The copy's alpha is 0, as Game
// 1:1 has it.
CM_TEST(effect_meshes, shader_view_glass_shows_the_scene_behind_it) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    r::set_mode(r::RenderMode::GameShader);
    ModelPreview mp = game_square("float4 main(float4 p : SV_Position) : SV_Target { return float4(0, 1, 0, 1); }");
    r::set_model(mp);
    CHECK(fx_green_middle());   // the shader does draw

    mp = game_square("Texture2D t : register(t14);"
                     "float4 main(float4 p : SV_Position) : SV_Target { float4 c = t.Load(int3(p.xy, 0)); return float4(c.rgb + c.a, 1); }");
    GameSamplerCPU s;
    s.slot = 14;
    s.global = 1;
    s.engineRole = 36;
    mp.gameMaterials[0].samplers.push_back(s);
    r::set_model(mp);
    CHECK_EQ(fx_covered_pixels(), 0);
    CHECK_EQ(fx_covered_pixels(), 0);   // and on the next frame, with the copy already made
}

// The game draws into 8-bit targets: a colour below 0 adds nothing. The door 499261's energy
// planes (AMAT 45571) go below 0 and took the picture's green away: a purple ball.
CM_TEST(effect_meshes, shader_view_never_adds_a_colour_below_zero) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    r::set_mode(r::RenderMode::GameShader);
    ModelPreview mp = game_square("float4 main(float4 p : SV_Position) : SV_Target { return float4(-0.5, -0.5, -0.5, -0.5); }");
    mp.gameMaterials[0].renderState = 0x4242000;   // One / InvSrcColor
    r::set_model(mp);
    CHECK_EQ(fx_covered_pixels(), 0);
}

// The same planes in Full: d = texmult x ramp - diffuse, coloured by colhi and collow. Full drew
// the diffuse alone, tinted: a solid yellow ball.
CM_TEST(effect_meshes, a_two_texture_glow_draws_as_its_shader_does) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    const auto planes = [](uint8_t diffuse, uint8_t ramp) {
        ModelMaterialCPU m = blended("premultiplied", false);
        set_constant(m, "colhi", 0, 1, 0, 1);
        set_constant(m, "collow", 0, 0, 0, 1);
        set_constant(m, "texmult", 1);
        ModelPreview mp = square_on_material(m);
        mp.textures = {solid(diffuse, diffuse, diffuse, 255), solid(ramp, ramp, ramp, 255)};
        GameMaterial gm;
        auto rec = std::make_shared<castlemist::extract::ShaderRecipe>();
        rec->decoded = true;
        rec->psNormHash = r::kGateShader;
        gm.recipe = rec;
        for (int k = 0; k < 2; ++k) {
            GameSamplerCPU s;
            s.slot = s.gameTex = k;
            gm.samplers.push_back(s);
        }
        mp.gameMaterials.push_back(gm);
        return mp;
    };
    r::set_model(planes(0, 255));
    CHECK(fx_green_middle());
    r::set_model(planes(255, 128));   // d below 0: nothing
    CHECK_EQ(fx_covered_pixels(), 0);
}

// A blade that is a window onto a cube texture of its own: its "diffuse", black here, is no color. It is solid.
CM_TEST(effect_meshes, a_window_onto_its_own_cube_shows_the_cube) {
    if (!fx_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    FullView view;
    CHECK(view.ok);
    if (!view.ok) return;
    std::vector<uint8_t> dds(128, 0);   // one texel a face, all green
    const auto put = [&](size_t at, uint32_t v) { std::memcpy(&dds[at], &v, 4); };
    std::memcpy(dds.data(), "DDS ", 4);
    put(4, 124), put(8, 0x1007), put(12, 1), put(16, 1), put(28, 1);
    put(76, 32), put(80, 0x41), put(88, 32), put(92, 0xff0000), put(96, 0xff00), put(100, 0xff), put(104, 0xff000000);
    put(108, 0x1008), put(112, 0xfe00);
    for (int face = 0; face < 6; ++face) dds.insert(dds.end(), {0, 220, 0, 255});

    ModelPreview mp = square_on_material(ModelMaterialCPU{});
    mp.textures = {solid(0, 0, 0, 255)};
    mp.materials[0].diffuseTex = 0;
    GameMaterial gm;
    auto rec = std::make_shared<castlemist::extract::ShaderRecipe>();
    rec->decoded = true;
    rec->psNormHash = r::kCubeWindowShader;
    gm.recipe = rec;
    GameSamplerCPU diffuse, cube;
    diffuse.slot = diffuse.gameTex = 0;
    cube.slot = 1;
    cube.isCube = true;
    cube.cube = std::make_shared<const std::vector<uint8_t>>(dds);
    gm.samplers = {diffuse, cube};
    mp.gameMaterials = {gm};
    r::set_model(mp);
    CHECK(fx_green_middle());
    CHECK(fx_covered_pixels() > 500);
    mp.gameMaterials[0].samplers[1].cube = nullptr;   // the file is gone: as any other material
    r::set_model(mp);
    CHECK(!fx_green_middle());
    CHECK(fx_covered_pixels() > 500);
}
