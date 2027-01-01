/// @file
/// @brief The particle materials' own rule for colour and opacity (castlemist/extract/sprite_law.h), and that the
///        sprites' pixel shader draws by it. The shaders are made up here; nothing is copied from the game.

#include "test_framework.h"

#include "../src/extract/dxbc_run.h"
#include "castlemist/extract/sprite_law.h"
#include "detail/particle_sprites.h"
#include "detail/shaders.h"

#include <array>
#include <cmath>
#include <cstring>
#include <d3dcompiler.h>
#include <vector>
#include <wrl/client.h>

namespace ex = castlemist::extract;
namespace r = castlemist::render;

namespace {

/// The laws the game's materials follow most, some that fade by the dark parts, and the trails', whose colour runs
/// between two of the material's.
std::vector<ex::SpriteLaw> laws() {
    ex::SpriteLaw doubled, premultiplied, red, dust;
    doubled.known = premultiplied.known = red.known = dust.known = true;
    doubled.gain = 2;
    premultiplied.gain = 2, premultiplied.colour_fade = true;
    red.tint = false, red.solid_red = true, red.solid_picture = false, red.fade = ex::SpriteFade::Alpha, red.from = 0.75f;
    dust.colour_fade = true, dust.solid = 0.5f, dust.fade = ex::SpriteFade::Picture, dust.from = 0.75f;
    ex::SpriteLaw dark = red, bolt = dust, trail, turned;
    dark.fade = ex::SpriteFade::Light, dark.colour_red = dark.colour_fade = dark.solid_picture = true;
    bolt.gain = 2, bolt.solid = 1, bolt.from = 0.5f, bolt.weak = 0.4f, bolt.weak_colour = bolt.weak_solid = true;
    trail.known = turned.known = true;
    trail.tint = turned.tint = trail.solid_picture = turned.solid_picture = false;
    trail.gain = turned.gain = 2;
    trail.fade = ex::SpriteFade::Between, turned.fade = ex::SpriteFade::BetweenFaded;
    trail.pair = {ex::SpritePair::ByFade, {0.2f, 0.1f, 0.4f}, {0.9f, 0.7f, 0.3f}, 0.8f, {0.1f, 0.9f}};
    turned.pair = {ex::SpritePair::ByRed, {0.8f, 0.5f, 0.1f}, {0.1f, 0.3f, 0.6f}, 2.0f, {0, 1}};
    turned.colour_fade = true;
    ex::SpriteLaw late = trail;
    late.pair.by = ex::SpritePair::ByAlpha;
    return {doubled, premultiplied, red, dust, dark, bolt, trail, turned, late};
}

/// What the constants of a shader with law @p l say.
ex::SpriteHints hints(const ex::SpriteLaw& l) {
    ex::SpriteHints h;
    h.step = l.from, h.pair = l.pair;
    if (h.pair.by == ex::SpritePair::ByAlpha) h.pair.by = ex::SpritePair::ByRed;
    return h;
}

/// One whose colour is the material's own, by the green of the picture.
ex::SpriteLaw smoke() {
    ex::SpriteLaw l;
    l.known = true;
    l.tint = false, l.solid = 0.7f, l.mask = 1;
    l.pair = {ex::SpritePair::ByAlpha, {0.02f, 0.11f, 0.06f}, {0.0f, 0.9f, 0.3f}, 1, {0, 1}};
    return l;
}

}  // namespace

CM_TEST(sprite_law, is_read_from_what_a_shader_writes) {
    const float t[4] = {0.7f, 0.5f, 0.3f, 0.6f}, v[4] = {0.8f, 0.2f, 0.9f, 0.9f};
    for (const ex::SpriteLaw& want : laws()) {
        const auto shader = [&](const float* a, const float* b, float* out) {
            const auto c = want.apply(a, b);
            std::copy(c.begin(), c.end(), out);
            return true;
        };
        const ex::SpriteLaw got = ex::fit_sprite_law(shader, hints(want));
        CHECK(got.known);
        CHECK_EQ(got.tint, want.tint);
        CHECK_EQ(got.solid_red, want.solid_red);
        CHECK(got.fade == want.fade && got.pair.by == want.pair.by);
        const auto a = got.apply(t, v), b = want.apply(t, v);
        for (size_t k = 0; k < 4; ++k) CHECK_NEAR(a[k], b[k], 0.02f);
    }
    // A shader that does something else has none, and one that draws nothing.
    CHECK(!ex::fit_sprite_law([](const float* a, const float* b, float* out) {
               for (int k = 0; k < 3; ++k) out[k] = a[k] * a[k] + b[k];
               out[3] = a[3] * b[3];
               return true;
           }).known);
    CHECK(!ex::fit_sprite_law([](const float*, const float*, float*) { return false; }).known);
}

// Harbinger Shroud: the particles are red, the smoke is not. No picture and no particle colours it.
CM_TEST(sprite_law, a_material_may_have_the_colour_alone) {
    std::vector<ex::SpriteLaw> all(5, smoke());
    all[1].colour_fade = all[1].colour_picture = true;
    all[2].mask = -1, std::copy_n(all[2].pair.low, 3, all[2].pair.high);   // the picture in one colour
    all[3] = all[2], all[3].fade = ex::SpriteFade::Between, all[3].solid_picture = false;
    all[4].mask = 2, all[4].fade = ex::SpriteFade::Alpha, all[4].from = 0.6f, all[4].colour_fade = true;
    for (const ex::SpriteLaw& want : all) {
        const auto shader = [&](const float* t, const float* v, float* out) {
            const auto c = want.apply(t, v);
            std::copy(c.begin(), c.end(), out);
            return true;
        };
        CHECK(!ex::fit_sprite_law(shader).known);
        const ex::SpriteLaw got = ex::fit_own_colour(shader, want.from);
        CHECK(got.known && !got.tint && !got.solid_red);
        CHECK_EQ(got.mask, want.mask);
        const float t[4] = {0.7f, 0.5f, 0.3f, 0.6f}, red[4] = {1, 0, 0.8f, 0.9f};
        const auto a = got.apply(t, red), b = want.apply(t, red);
        for (size_t k = 0; k < 4; ++k) CHECK_NEAR(a[k], b[k], 2e-3f);
        CHECK(a[1] > a[0]);
    }
    // One that takes a colour from the particle has none of its own.
    CHECK(!ex::fit_own_colour([](const float* t, const float* v, float* out) {
               for (int k = 0; k < 3; ++k) out[k] = 0.2f + 0.3f * v[k];
               out[3] = t[3] * v[3];
               return true;
           }).known);
}

// A shader whose colour comes from a second picture: a rule where that is one even colour. One with a few bright spots has a
// dark mean and is not dark, and what the game's dye table holds is not known here.
CM_TEST(sprite_law, a_second_picture_gives_the_colour_only_where_it_is_even) {
    const auto compiled = [](const char* src, const char* target) {
        Microsoft::WRL::ComPtr<ID3DBlob> code;
        CHECK(SUCCEEDED(D3DCompile(src, std::strlen(src), "second", nullptr, nullptr, "main", target, 0, 0, &code, nullptr)));
        const auto* p = static_cast<const uint8_t*>(code->GetBufferPointer());
        return std::vector<uint8_t>(p, p + code->GetBufferSize());
    };
    GameMaterial g;
    g.ok = true;
    g.renderState = 0x6262ull << 12;
    g.vsDXBC = compiled("void main(float3 p : POSITION, float2 uv : TEXCOORD0, float4 c : COLOR0, out float2 ouv : TEXCOORD0, out float4 oc : COLOR0,"
                        " out float4 pos : SV_Position) { pos = float4(p, 1); ouv = uv; oc = c; }", "vs_5_0");
    g.psDXBC = compiled("Texture2D a : register(t0); Texture2D b : register(t1); SamplerState s : register(s0); SamplerState z : register(s1);"
                        "float4 main(float2 uv : TEXCOORD0, float4 c : COLOR0) : SV_Target {"
                        " float3 k = b.Sample(z, uv).rgb; return float4(k * k, a.Sample(s, uv).a * c.a); }", "ps_5_0");
    g.samplers.resize(2);
    g.samplers[0].gameTex = 0;
    g.samplers[1].slot = g.samplers[1].gameTex = 1;
    ex::PictureMean second{{0.2f, 0.8f, 0.4f, 1}, {}};
    const auto read = [&] {
        return ex::read_sprite_law(g, 0, [&](int texture) {
            CHECK_EQ(texture, 1);
            return second;
        });
    };
    const ex::SpriteLaw even = read();
    CHECK(even.known && !even.tint && even.solid_picture && even.solid_fade);
    const float t[4] = {0.3f, 0.3f, 0.3f, 0.5f}, red[4] = {1, 0, 0, 0.5f};
    const auto out = even.apply(t, red);
    CHECK_NEAR(out[0], 0.04f, 1e-3f);
    CHECK_NEAR(out[1], 0.64f, 1e-3f);
    CHECK_NEAR(out[3], 0.25f, 1e-3f);
    CHECK(!ex::read_sprite_law(g, 0).known);
    second.stray = {0.3f, 0.3f, 0.3f, 0};
    CHECK(!read().known);
    // Black smoke covers what is behind it. A black light shows nothing: a clip may raise it, so it is left alone.
    second = {{0, 0, 0, 1}, {}};
    CHECK(read().known);
    g.renderState = 0x4242ull << 12;
    CHECK(!read().known);
    g.renderState = 0x6262ull << 12;
    g.samplers[1].gameTex = -1, g.samplers[1].global = 1;
    CHECK(!read().known);
    // Half of the texels white, half black.
    const ex::PictureMean m = ex::picture_mean({255, 0, 255, 255, 0, 0, 255, 255});
    CHECK_NEAR(m.colour[0], 0.5f, 1e-5f);
    CHECK_NEAR(m.stray[0], 0.5f, 1e-5f);
    CHECK_NEAR(m.stray[2], 0.0f, 1e-5f);
}

// The red of such a particle is the time in a film: the picture holds its frames in rows.
CM_TEST(sprite_law, red_may_say_which_frame_shows) {
    ex::SpriteLaw l = smoke();
    const float all[4] = {0, 0, 1, 1};
    CHECK(l.frame(all, 0.5f) == (std::array<float, 4>{0, 0, 1, 1}));
    l.frames[0] = 4, l.frames[1] = 2;
    const auto alike = [](const std::array<float, 4>& a, const std::array<float, 4>& b) {
        for (size_t k = 0; k < 4; ++k) CHECK_NEAR(a[k], b[k], 1e-5f);
    };
    alike(l.frame(all, 0), {0, 0, 0.25f, 0.5f});
    alike(l.frame(all, 5.5f / 8), {0.25f, 0.5f, 0.5f, 1});
    alike(l.frame(all, 1), {0.75f, 0.5f, 1, 1});
    const auto film = [](float red) {
        const int k = static_cast<int>(red * 8);
        return std::vector<float>{0.5f, 0.5f, 2 + (float(k % 4) + 0.5f) / 4 + 0.01f, (float(k / 4) + 0.5f) / 2};
    };
    CHECK(ex::picks_frames(l.frames, film));
    CHECK(!ex::picks_frames(l.frames, [](float) { return std::vector<float>{0.5f, 0.5f}; }));
    const int one[2] = {1, 1};
    CHECK(!ex::picks_frames(one, film));
}

CM_TEST(sprite_law, dust_loses_its_thin_parts_first) {
    const float thin[4] = {0.2f, 0.2f, 0.2f, 0.2f}, thick[4] = {0.8f, 0.8f, 0.8f, 0.9f};
    const float full[4] = {1, 1, 1, 1}, half[4] = {1, 1, 1, 0.5f};
    for (const auto how : {ex::SpriteFade::Alpha, ex::SpriteFade::Picture, ex::SpriteFade::Light}) {
        CHECK_NEAR(ex::sprite_fade(how, thick, full, 0.75f), 1.0f, 1e-5f);
        CHECK(ex::sprite_fade(how, thin, half, 0.75f) == 0.0f);
        CHECK(ex::sprite_fade(how, thick, half, 0.75f) > 0.9f);
    }
    CHECK_NEAR(ex::sprite_fade(ex::SpriteFade::Even, thin, half, 0.75f), 0.5f, 1e-6f);
}

// A trail's green and blue say how much alpha the picture needs to show; they may stand the wrong way round, or be alike.
CM_TEST(sprite_law, a_trail_shows_between_two_alphas) {
    const float t[4] = {0.5f, 0.5f, 0.5f, 0.6f};
    const auto shown = [&](float none, float all) {
        const float v[4] = {1, none, all, 0.8f};
        return ex::sprite_fade(ex::SpriteFade::Between, t, v, 0);
    };
    CHECK_NEAR(shown(0.4f, 0.8f), 0.4f, 1e-5f);
    CHECK(shown(0.7f, 0.9f) == 0.0f);
    CHECK_NEAR(shown(0.1f, 0.5f), 0.8f, 1e-5f);
    CHECK_NEAR(shown(0.8f, 0.4f), 0.4f, 1e-5f);
    CHECK_NEAR(shown(0.5f, 0.5f), 0.8f, 1e-5f);
    CHECK(shown(0.6f, 0.6f) == 0.0f);   // 0 / 0
}

// `diffade` makes it weaker, and what a clip makes of it is used in its place.
CM_TEST(sprite_law, a_clip_may_make_it_weaker) {
    ModelMaterialCPU m;
    m.hasRenderState = true;
    m.renderState = 0x6262ull << 12;
    m.spriteLaw = laws()[5];
    const float colour[4] = {0.5f, 0.5f, 0.5f, 1};
    r::PartVtx strong{}, weak{};
    r::SpriteInk ink = r::sprite_ink(m);
    ink.law.weak = 1;
    r::ink_corner(strong, ink, colour, 1);
    ink.law.weak = 0.25f;
    r::ink_corner(weak, ink, colour, 1);
    CHECK_NEAR(strong.r, 1.0f, 1e-5f);
    CHECK_NEAR(weak.r, 0.25f, 1e-5f);
    CHECK_NEAR(weak.solid, 0.25f, 1e-5f);
}

// The pixel shader does what apply() says, for both kinds of blend. Run on the processor: no device.
CM_TEST(sprite_law, the_pixel_shader_draws_by_it) {
    const D3D_SHADER_MACRO hard[] = {{"NO_SOFT", "1"}, {nullptr, nullptr}};
    const char* src = r::shaders::kParticle;
    for (const char* entry : {"PSPart", "PSPartStraight"}) {
        Microsoft::WRL::ComPtr<ID3DBlob> code, err;
        const HRESULT hr = D3DCompile(src, std::strlen(src), "sprites", hard, nullptr, entry, "ps_5_0", 0, 0, &code, &err);
        if (FAILED(hr) && err) std::fprintf(stderr, "%s\n", static_cast<const char*>(err->GetBufferPointer()));
        CHECK(SUCCEEDED(hr));
        const auto* p = static_cast<const uint8_t*>(code->GetBufferPointer());
        const ex::ShaderRun run(castlemist::dxbc::decode(std::vector<uint8_t>(p, p + code->GetBufferSize())));
        CHECK(run.ok());
        const bool straight = std::strcmp(entry, "PSPartStraight") == 0;
        auto all = laws();
        all.push_back(smoke()), all.push_back(smoke());
        all.back().mask = 2, all.back().colour_fade = true;
        for (const ex::SpriteLaw& law : all) {
            const float t[4] = {0.7f, 0.5f, 0.3f, 0.6f}, v[4] = {0.8f, 0.3f, 0.9f, 0.9f}, share = 0.55f;
            std::vector<float> cb(16, 0.0f);
            const auto told = r::sprite_constants(r::sprite_rule(law));
            cb.insert(cb.end(), told.begin(), told.end());
            r::PartVtx vtx{};
            r::ink_corner(vtx, r::SpriteInk(1, law), v, share);
            auto st = run.make_state();
            for (const auto& e : run.program().isgn) {
                ex::Reg4 in{};
                if (e.semantic == "COLOR") in.f[0] = vtx.r, in.f[1] = vtx.g, in.f[2] = vtx.b, in.f[3] = vtx.a;
                else if (e.semantic == "TEXCOORD" && e.semanticIndex == 2) in.f[0] = vtx.fade, in.f[1] = vtx.solid;
                for (int k = 0; k < 4; ++k)
                    if ((e.mask >> k) & 1) st.in[e.reg].f[k] = in.f[e.semantic == "TEXCOORD" && e.semanticIndex == 1 ? 3 : k];
            }
            // TEXCOORD0 and 1 may share a register: both are 0 here, the middle of the sprite.
            CHECK(run.run(st, cb, [&](uint32_t, const float*, float* o) { std::copy_n(t, 4, o); }));
            const auto want = law.apply(t, v);
            for (size_t k = 0; k < 4; ++k) CHECK_NEAR(st.out[0].f[k], want[k] * (k == 3 || !straight ? share : 1.0f), 2e-3f);
        }
    }
}

CM_TEST(sprite_law, a_material_that_does_not_blend_has_none) {
    ModelMaterialCPU m;
    m.hasRenderState = true;
    m.spriteLaw = laws()[1];
    m.renderState = 0x6262ull << 12;
    CHECK(r::sprite_ink(m).law.known);
    CHECK(r::sprite_rule(r::sprite_ink(m).law).law > 0);
    m.renderState = 0;
    CHECK(!r::sprite_ink(m).law.known);
    CHECK(r::sprite_rule(r::sprite_ink(m).law) == r::SpriteRule{});
    m.renderState = 0x6262ull << 12;
    m.sceneDistortion = true;
    CHECK(r::sprite_ink(m).gain < 0 && !r::sprite_ink(m).law.known);
}
