/// @file
/// @brief Tests for the VRChat (Poiyomi) export helpers: blend decode, shader
///        profiles, map building, the export folder.

#include "test_framework.h"
#include "internal.h"

#include "castlemist/exportgltf/blend_mode.h"
#include "castlemist/exportgltf/shader_profiles.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/exportgltf/vrchat_maps.h"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/extract/material_tint.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"

// sizeof(ShaderProfile) on the UCRT64 g++ build (wp04_field_list_guard).
#ifndef WP04_SHADER_PROFILE_SIZE
#define WP04_SHADER_PROFILE_SIZE 400
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

using namespace castlemist::exportgltf;

CM_TEST(vrchat, decode_opaque) {
    BlendInfo a = decode_blend(0x0, true, false, false);
    CHECK(a.preset == BlendPreset::Opaque);
    CHECK(a.exact);
    BlendInfo b = decode_blend(0x0, true, false, true);
    CHECK(b.preset == BlendPreset::Cutout);
    CHECK(b.exact);
    CHECK(b.alphaTest);
}

CM_TEST(vrchat, decode_fade) {
    BlendInfo a = decode_blend(0x6565000, true, false, false);
    CHECK(a.preset == BlendPreset::Fade);
    CHECK(a.exact);
    CHECK_EQ(a.srcRgb, 5);
    CHECK_EQ(a.dstRgb, 6);
    BlendInfo b = decode_blend(0x6565000, true, false, true);
    CHECK(b.preset == BlendPreset::TransClipping);
}

CM_TEST(vrchat, decode_one_invsrccolor) {
    BlendInfo a = decode_blend(0x4242000, true, false, false);
    CHECK(a.preset == BlendPreset::SoftAdditive);
    CHECK_FALSE(a.exact);
    CHECK_EQ(a.srcRgb, 2);
    CHECK_EQ(a.dstRgb, 4);
}

CM_TEST(vrchat, decode_premultiplied) {
    BlendInfo a = decode_blend(0x6262000, true, false, false);
    CHECK(a.preset == BlendPreset::Transparent);
    CHECK(a.exact);
}

CM_TEST(vrchat, decode_additive) {
    BlendInfo a = decode_blend(0x2525000, true, false, false);
    CHECK(a.preset == BlendPreset::Additive);
    CHECK(a.exact);
    BlendInfo b = decode_blend(0x2222000, true, false, false);
    CHECK(b.preset == BlendPreset::Additive);
    CHECK(b.exact);
}

CM_TEST(vrchat, decode_multiply) {
    BlendInfo a = decode_blend(0x1919000, true, false, false);
    CHECK(a.preset == BlendPreset::Multiplicative);
    CHECK(a.exact);
    BlendInfo b = decode_blend(0x3939000, true, false, false);
    CHECK(b.preset == BlendPreset::Multiplicative2x);
    CHECK(b.exact);
}

CM_TEST(vrchat, decode_soft_additive_exact) {
    uint64_t s = (uint64_t(10) << 12) | (uint64_t(2) << 16);
    BlendInfo a = decode_blend(s, true, false, false);
    CHECK(a.preset == BlendPreset::SoftAdditive);
    CHECK(a.exact);
}

CM_TEST(vrchat, decode_revsub) {
    BlendInfo a = decode_blend(0x2222000 | (uint64_t(0x12) << 28), true, false, false);
    CHECK(a.preset == BlendPreset::Custom);
    CHECK(a.nearest == BlendPreset::Multiplicative);
    CHECK_EQ(a.eqRgb, 2);
    CHECK_FALSE(a.exact);
}

CM_TEST(vrchat, decode_unknown_pair) {
    BlendInfo a = decode_blend((uint64_t(7) << 12) | (uint64_t(2) << 16), true, false, false);
    CHECK(a.preset == BlendPreset::Custom);
    CHECK(a.nearest == BlendPreset::Additive);
    CHECK_FALSE(a.exact);
    BlendInfo b = decode_blend((uint64_t(7) << 12) | (uint64_t(6) << 16), true, false, false);
    CHECK(b.preset == BlendPreset::Custom);
    CHECK(b.nearest == BlendPreset::Fade);
}

CM_TEST(vrchat, decode_blend_without_render_state) {
    BlendInfo a = decode_blend(0x6565000, false, true, false);
    CHECK(a.preset == BlendPreset::Additive);
    CHECK(a.exact);
    CHECK_EQ(a.srcRgb, 0);
    CHECK_EQ(a.dstRgb, 0);
    BlendInfo b = decode_blend(0x6565000, false, false, false);
    CHECK(b.preset == BlendPreset::Opaque);
    BlendInfo c = decode_blend(0x6565000, false, false, true);
    CHECK(c.preset == BlendPreset::Cutout);
}

CM_TEST(vrchat, poiyomi_names_and_modes) {
    struct Row { BlendPreset p; const char* name; int mode; };
    const Row rows[] = {
        {BlendPreset::Opaque, "Opaque", 0},
        {BlendPreset::Cutout, "Cutout", 1},
        {BlendPreset::Fade, "Fade", 2},
        {BlendPreset::TransClipping, "TransClipping", 9},
        {BlendPreset::Transparent, "Transparent", 3},
        {BlendPreset::Additive, "Additive", 4},
        {BlendPreset::SoftAdditive, "Soft Additive", 5},
        {BlendPreset::Multiplicative, "Multiplicative", 6},
        {BlendPreset::Multiplicative2x, "2x Multiplicative", 7},
    };
    for (const Row& r : rows) {
        CHECK(std::strcmp(poiyomi_preset_name(r.p), r.name) == 0);
        CHECK_EQ(poiyomi_mode_value(r.p), r.mode);
    }
    CHECK(std::strcmp(poiyomi_preset_name(BlendPreset::Custom), "Custom") == 0);
}

CM_TEST(vrchat, gltf_alpha_modes) {
    auto mode = [](BlendPreset p, BlendPreset nearest) {
        BlendInfo b;
        b.preset = p;
        b.nearest = nearest;
        return gltf_alpha_mode(b);
    };
    CHECK(mode(BlendPreset::Opaque, BlendPreset::Opaque) == GltfAlphaMode::Opaque);
    CHECK(mode(BlendPreset::Cutout, BlendPreset::Cutout) == GltfAlphaMode::Mask);
    CHECK(mode(BlendPreset::TransClipping, BlendPreset::TransClipping) == GltfAlphaMode::Mask);
    CHECK(mode(BlendPreset::Fade, BlendPreset::Fade) == GltfAlphaMode::Blend);
    CHECK(mode(BlendPreset::Additive, BlendPreset::Additive) == GltfAlphaMode::Blend);
    CHECK(mode(BlendPreset::Custom, BlendPreset::Additive) == GltfAlphaMode::Blend);
    CHECK(mode(BlendPreset::Custom, BlendPreset::Opaque) == GltfAlphaMode::Opaque);
}

namespace {
ModelMaterialCPU mat_with_file(uint32_t file) {
    ModelMaterialCPU m;
    m.materialFile = file;
    return m;
}
}  // namespace

CM_TEST(vrchat, profile_by_amat) {
    const ShaderProfile& wg = profile_for(mat_with_file(561567), 0);
    CHECK(wg.name == "weapon-glow");
    CHECK(wg.clips);
    CHECK(wg.diffuseAlpha == AlphaUse::HolesAndShine);

    const ShaderProfile& ws = profile_for(mat_with_file(2348484), 0);
    CHECK(ws.name == "weapon-spec");
    CHECK(ws.specLayer == SpecLayer::GlossInAlpha);
    CHECK(ws.glowOnUv2MaskOnUv0);

    const ShaderProfile& ls = profile_for(mat_with_file(13822), 0);
    CHECK(ls.name == "legacy-spec");
    CHECK_FALSE(ls.clips);
    CHECK(ls.diffuseAlpha == AlphaUse::ReflectionOnly);
    CHECK(ls.specLayer == SpecLayer::ExponentInAlpha);

    const ShaderProfile& lc = profile_for(mat_with_file(14149), 0);
    CHECK(lc.name == "legacy-spec");
    CHECK(lc.clips);
    CHECK(lc.maskGlowGate == Channel::R);
    // 2026-11-02: Mad King Thorn's body (model 498997): ps 96 discards on 2a-1 of the diffuse, takes the
    // spec alpha x128 as the exponent and gates the glow by saturate(mask.R + gloover).
    const ShaderProfile& mk = profile_for(mat_with_file(498990), 0);
    CHECK(mk.name == "legacy-spec");
    CHECK(mk.clips);
    CHECK(mk.maskGlowGate == Channel::R);

    const ShaderProfile& am = profile_for(mat_with_file(2449347), 0);
    CHECK(am.name == "armor-mask");
    CHECK(am.maskMetal == Channel::R);
    CHECK(am.maskGloss == Channel::G);
    CHECK(am.maskSheen == Channel::B);
    CHECK(am.maskGlow == Channel::A);

    const ShaderProfile& an = profile_for(mat_with_file(1171332), 0);
    CHECK(an.name == "armor-mask-noglowA");
    CHECK(an.maskGlow == Channel::None);

    const ShaderProfile& pn = profile_for(mat_with_file(15999), 0);
    CHECK(pn.name == "prop-lit-noclip");
    CHECK_FALSE(pn.clips);

    const ShaderProfile& jd = profile_for(mat_with_file(2472137), 0);
    CHECK(jd.name == "jade-interior");
    CHECK_FALSE(jd.supported);
    CHECK(jd.diffuseAlpha == AlphaUse::InteriorWeight);

    const ShaderProfile& as = profile_for(mat_with_file(2507831), 0);
    CHECK(as.name == "armor-silk");
    CHECK_FALSE(as.supported);
}

CM_TEST(vrchat, profile_by_amat_second_survey) {
    // New profiles (docs/research/gw2-material-channels.md section 8.4).
    const ShaderProfile& ps = profile_for(mat_with_file(1729747), 0);
    CHECK(ps.name == "prop-spec");
    CHECK(ps.supported);
    CHECK(ps.clips);
    CHECK(ps.diffuseAlpha == AlphaUse::HolesAndShine);
    CHECK(ps.specLayer == SpecLayer::GlossInAlpha);
    CHECK_FALSE(ps.glowOnUv2MaskOnUv0);

    const ShaderProfile& uh = profile_for(mat_with_file(77876), 0);
    CHECK(uh.name == "prop-unlit-holes");
    CHECK(uh.clips);
    CHECK(uh.diffuseAlpha == AlphaUse::Unused);

    for (uint32_t id : {77598u, 189570u}) {
        const ShaderProfile& dd = profile_for(mat_with_file(id), 0);
        CHECK(dd.name == "prop-diffuse-only");
        CHECK_FALSE(dd.clips);
        CHECK(dd.diffuseAlpha == AlphaUse::Unused);
    }

    for (uint32_t id : {23507u, 19255u}) {
        const ShaderProfile& fa = profile_for(mat_with_file(id), 0);
        CHECK(fa.name == "fx-alpha");
        CHECK(fa.supported);
        CHECK(fa.diffuseAlpha == AlphaUse::Opacity);
        CHECK_FALSE(fa.clips);
        CHECK_FALSE(fa.premultiplyRgbByAlpha);
    }

    const ShaderProfile& ap = profile_for(mat_with_file(2329259), 0);
    CHECK(ap.name == "armor-prism");
    CHECK(ap.supported);
    CHECK_FALSE(ap.clips);
    CHECK(ap.diffuseAlpha == AlphaUse::Shine);
    CHECK(ap.animatedGlowLayers);
    CHECK(ap.maskMetal == Channel::None);

    const ShaderProfile& cg = profile_for(mat_with_file(511663), 0);
    CHECK(cg.name == "weapon-cutout-glow");
    CHECK(cg.supported);
    CHECK_FALSE(cg.clips);
    CHECK(cg.diffuseAlpha == AlphaUse::Shine);

    for (uint32_t id : {157432u, 3718974u}) {
        const ShaderProfile& fm = profile_for(mat_with_file(id), 0);
        CHECK(fm.name == "fx-multiply-bump");
        CHECK(fm.supported);
        CHECK(fm.unlit);
    }
    CHECK(profile_for(mat_with_file(15206), 0).name == "fx-multiply");
    CHECK(profile_for(mat_with_file(15206), 0).unlit);

    const ShaderProfile& fc = profile_for(mat_with_file(221571), 0);
    CHECK(fc.name == "fx-cubemap");
    CHECK(fc.supported);
    CHECK(fc.unlit);

    CHECK(profile_for(mat_with_file(49659), 0).name == "glass-refract");
    CHECK(profile_for(mat_with_file(63923), 0).name == "glass-refract-mask");
    CHECK(profile_for(mat_with_file(57026), 0).name == "water-refract");
    for (uint32_t id : {49659u, 63923u, 57026u}) {
        const ShaderProfile& gr = profile_for(mat_with_file(id), 0);
        CHECK(gr.supported);
        CHECK_FALSE(gr.clips);
        CHECK(gr.diffuseAlpha == AlphaUse::Unused);
    }

    // More ids on existing profiles.
    for (uint32_t id : {20041u, 62080u, 57752u, 16104u, 58654u}) {
        const ShaderProfile& p = profile_for(mat_with_file(id), 0);
        CHECK(p.name == "prop-lit");
        CHECK(p.clips);
        CHECK(p.diffuseAlpha == AlphaUse::HolesAndShine);
    }
    for (uint32_t id : {14084u, 27305u, 231183u, 75778u}) {
        const ShaderProfile& p = profile_for(mat_with_file(id), 0);
        CHECK(p.name == "prop-lit-noclip");
        CHECK_FALSE(p.clips);
    }
    const ShaderProfile& lc = profile_for(mat_with_file(13361), 0);
    CHECK(lc.name == "legacy-spec");
    CHECK(lc.clips);
    CHECK(lc.specLayer == SpecLayer::ExponentInAlpha);
    CHECK(profile_for(mat_with_file(3423592), 0).name == "weapon-spec");
    CHECK(profile_for(mat_with_file(1203843), 0).name == "weapon-glow");
    CHECK(profile_for(mat_with_file(2212806), 0).name == "weapon-glow");
    CHECK(profile_for(mat_with_file(87345), 0).name == "fx-soft-additive");
    CHECK(profile_for(mat_with_file(1053007), 0).premultiplyRgbByAlpha);
    CHECK(profile_for(mat_with_file(48767), 0).name == "fx-premultiplied");
    CHECK(profile_for(mat_with_file(1171330), 0).name == "fx-premultiplied");
    CHECK(profile_for(mat_with_file(977200), 0).name == "fx-fire");
    CHECK(profile_for(mat_with_file(2037995), 0).name == "fx-fire");
    CHECK(profile_for(mat_with_file(1171331), 0).supported);
    CHECK(profile_for(mat_with_file(740364), 0).unlit);
}

CM_TEST(vrchat, profile_decal_modes) {
    // docs/research/gw2-material-channels.md section 8: prop-decal, 57806, 57131; section 4: 54632.
    for (uint32_t id : {56533u, 60027u, 62212u, 44479u, 60145u, 19910u, 525886u, 69887u, 69913u,
                        79884u, 60530u, 69713u, 2597095u}) {
        const ShaderProfile& p = profile_for(mat_with_file(id), 0);
        CHECK(p.name == "prop-decal");
        CHECK(p.supported);
        CHECK_FALSE(p.clips);
        CHECK(p.diffuseAlpha == AlphaUse::Shine);
        CHECK(p.decalMode == DecalMode::DecalOverDiffuse);
        CHECK(p.decalGlow == DecalGlow::None);
    }
    for (uint32_t id : {19910u, 525886u}) {
        const ShaderProfile& p = profile_for(mat_with_file(id), 0);
        CHECK(p.decalMaskRole == "decalmask");
        CHECK(p.decalMaskChannel == Channel::R);
    }
    CHECK(profile_for(mat_with_file(69887), 0).decalMaskRole == "mask");
    CHECK(profile_for(mat_with_file(69887), 0).decalMaskChannel == Channel::R);
    CHECK(profile_for(mat_with_file(60530), 0).decalMaskRole == "blend");
    CHECK(profile_for(mat_with_file(60530), 0).decalMaskChannel == Channel::G);
    CHECK(profile_for(mat_with_file(60027), 0).decalMaskRole.empty());
    CHECK(profile_for(mat_with_file(60027), 0).decalMaskChannel == Channel::None);

    const ShaderProfile& g = profile_for(mat_with_file(57806), 0);
    CHECK(g.name == "prop-decal");
    CHECK(g.decalMode == DecalMode::DecalOverDiffuse);
    CHECK(g.decalGlow == DecalGlow::AboveHalf);
    CHECK(g.diffuseAlpha == AlphaUse::Shine);

    const ShaderProfile& dg = profile_for(mat_with_file(57131), 0);
    CHECK(dg.name == "decal-glow");
    CHECK(dg.supported);
    CHECK_FALSE(dg.clips);
    CHECK(dg.diffuseAlpha == AlphaUse::Shine);
    CHECK(dg.decalMode == DecalMode::DiffuseOverDecal);
    CHECK(dg.decalGlow == DecalGlow::BelowHalf);

    const ShaderProfile& sd = profile_for(mat_with_file(54632), 0);
    CHECK(sd.name == "subsurface-decal");
    CHECK(sd.decalMode == DecalMode::DiffuseOverDecal);
    CHECK(sd.decalGlow == DecalGlow::None);

    // 62170 was signature-only until its ps was read (2026-11-10): now a prop decal.
    CHECK(profile_for(mat_with_file(62170), 0).name == "prop-decal");
    // 2026-10-25, read: 76643 a decal over the diffuse; 81309 its decal x decalmask.
    CHECK(profile_for(mat_with_file(76643), 0).decalMode == DecalMode::DecalOverDiffuse);
    CHECK(profile_for(mat_with_file(81309), 0).decalMaskRole == "decalmask");
    CHECK(profile_for(mat_with_file(62552), 0).clips);
    // 69623, read (2026-10-23): prop-decal with holes.
    const ShaderProfile& ch = profile_for(mat_with_file(69623), 0);
    CHECK(ch.name == "prop-decal");
    CHECK(ch.clips);
    CHECK(ch.diffuseAlpha == AlphaUse::HolesAndShine);
    CHECK(ch.decalMode == DecalMode::DecalOverDiffuse);
    CHECK(default_profile().decalMode == DecalMode::None);
}

CM_TEST(vrchat, profile_table_has_no_duplicate_amat) {
    std::vector<uint32_t> ids = all_profile_amats();
    CHECK(ids.size() > 100);
    std::sort(ids.begin(), ids.end());
    CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());
}

CM_TEST(vrchat, profile_by_untagged_trait) {
    ModelMaterialCPU m = mat_with_file(123456789);
    m.materialId = 0;
    m.materialFlags = 0;
    m.extraTextures.resize(2);  // roles left empty
    const ShaderProfile& p = profile_for(m, 0x6565000);
    CHECK(p.name == "legacy-untagged");
    CHECK_EQ(p.opacityTexture, 2);
}

CM_TEST(vrchat, profile_default_cuts_when_game_shader_discards) {
    // A shader outside the table whose prepass or colour pass discards: the diffuse alpha is holes.
    // AMAT 73019 (Hearth's Glow / homestead props, unread as of 2026-11-10); it was Lion's Arch's
    // foliage 184994 until census r6 profiled that one.
    ModelMaterialCPU m = mat_with_file(73019);
    m.shaderDiscards = true;
    const ShaderProfile& p = profile_for(m, 0);
    CHECK(&p == &default_cutout_profile());
    CHECK(p.name == "default");
    CHECK(p.clips);
    CHECK(alpha_tested(p));
    m.shaderDiscards = false;
    CHECK(&profile_for(m, 0) == &default_profile());
}

CM_TEST(vrchat, profile_default_for_unknown) {
    ModelMaterialCPU m = mat_with_file(999999999);
    m.extraTextures.resize(1);
    m.extraTextures[0].role = "mask";
    const ShaderProfile& p = profile_for(m, 0x6565000);
    CHECK(&p == &default_profile());
    CHECK(p.name == "default");
    CHECK_FALSE(p.clips);
    CHECK(p.diffuseAlpha == AlphaUse::Shine);
    CHECK(p.maskMetal == Channel::None);
    CHECK(p.maskGloss == Channel::None);
    CHECK(p.maskSheen == Channel::None);
    CHECK(p.maskGlow == Channel::None);
    CHECK(p.maskGlowGate == Channel::None);
}

// ---------------------------------------------------------------- map building --

namespace {

ModelTextureCPU tex_from(int w, int h, const std::vector<std::array<uint8_t, 4>>& texels,
                         uint32_t fileId) {
    ModelTextureCPU t;
    t.fileId = fileId;
    t.width = w;
    t.height = h;
    for (const auto& p : texels) t.rgba.insert(t.rgba.end(), p.begin(), p.end());
    return t;
}

ModelTextureCPU solid(int w, int h, std::array<uint8_t, 4> p, uint32_t fileId) {
    return tex_from(w, h, std::vector<std::array<uint8_t, 4>>(static_cast<size_t>(w * h), p),
                    fileId);
}

/// A 2x2 diffuse with the four alpha bands {30, 90, 128, 255}.
ModelTextureCPU banded_diffuse() {
    return tex_from(2, 2,
                    {{100, 100, 100, 30}, {100, 100, 100, 90}, {100, 100, 100, 128},
                     {100, 100, 100, 255}},
                    1000);
}

int add_tex(ModelPreview& m, ModelTextureCPU t) {
    m.textures.push_back(std::move(t));
    return static_cast<int>(m.textures.size()) - 1;
}

void add_layer(ModelPreview& m, ModelMaterialCPU& mat, const char* role, int texIndex,
               uint8_t uv) {
    ModelMaterialCPU::ExtraTexture x;
    x.texIndex = texIndex;
    x.uvIndex = uv;
    x.fileId = texIndex >= 0 ? m.textures[static_cast<size_t>(texIndex)].fileId : 4242;
    x.role = role;
    mat.extraTextures.push_back(x);
}

int px(const ModelTextureCPU& t, int i, int c) {
    return t.rgba[static_cast<size_t>(i * 4 + c)];
}

bool any_warning(const MaterialMaps& m, const char* needle) {
    for (const std::string& w : m.warnings)
        if (w.find(needle) != std::string::npos) return true;
    return false;
}

BlendInfo blend_of(BlendPreset p) {
    BlendInfo b;
    b.preset = b.nearest = p;
    return b;
}

MaterialMaps build(const ModelPreview& model, const ModelMaterialCPU& mat, BlendPreset p) {
    return build_material_maps(model, mat, blend_of(p), profile_for(mat, 0));
}

}  // namespace

// 2026-11-02: a baked character atlas (no game shader) carries the ripper's per-texel surface as glTF
// metallic-roughness (G roughness, B metal): Packed reads it, not "smoothness 0.5" everywhere (the Mad
// Prince's matte leather coat shone silver in Unity).
CM_TEST(vrchat, packed_reads_a_baked_metal_rough_layer) {
    ModelPreview model;
    ModelMaterialCPU mat;
    mat.materialName = "CharacterAtlas";
    mat.hasRenderState = false;
    mat.diffuseTex = add_tex(model, solid(2, 1, {90, 20, 20, 255}, 0));
    mat.metalRoughTex = add_tex(model, tex_from(2, 1, {{255, 170, 0, 255}, {255, 40, 255, 255}}, 0));
    MaterialMaps m = build_material_maps(model, mat, blend_of(BlendPreset::Cutout), profile_for(mat, 0));
    CHECK(m.packed.present);
    CHECK(m.metalSource == "metalRough.B");
    CHECK(m.smoothSource == "1 - metalRough.G");
    CHECK_EQ(px(m.packed.tex, 0, 0), 0);     // leather: not metal
    CHECK_EQ(px(m.packed.tex, 0, 1), 85);    // rough 170 -> smooth 85
    CHECK_EQ(px(m.packed.tex, 1, 0), 255);   // a buckle: metal
    CHECK_EQ(px(m.packed.tex, 1, 1), 215);
}

CM_TEST(vrchat, alpha_bands_with_clipping_profile) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);  // weapon-glow
    mat.diffuseTex = add_tex(model, banded_diffuse());
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.baseColor.present);
    CHECK(m.packed.present);
    const int wantA[4] = {0, 255, 255, 255};
    const int wantG[4] = {0, 0, 0, 255};
    for (int i = 0; i < 4; ++i) {
        CHECK_EQ(px(m.baseColor.tex, i, 3), wantA[i]);
        CHECK_NEAR(px(m.packed.tex, i, 1), wantG[i], 1);
        CHECK_EQ(px(m.packed.tex, i, 3), px(m.packed.tex, i, 1));
    }
    CHECK(m.smoothSource == "diffuseAlpha");
    CHECK(m.specularSource == "diffuseAlpha");
}

/// The recipe of the paint shader 188773 (ps 27): o0.w = sat(2 t0.a), discarded below AlphaRef, blended, no depth.
std::shared_ptr<castlemist::extract::ShaderRecipe> paint_recipe() {
    auto r = std::make_shared<castlemist::extract::ShaderRecipe>();
    r->psIndex = 27;
    r->decoded = true;
    r->alpha.output = "opacity";
    r->effect.depthWrite = false;
    castlemist::extract::RecipeSampler s;
    s.slot = 0;
    s.textureIndex = 0;   // no role: the model names none
    s.channels[3].uses = {"discard", "lit", "opacity"};
    s.channels[3].curves = {"0.8549(sat(2a-1))", "sat(2a)"};
    r->samplers = {s};
    return r;
}

CM_TEST(vrchat, blended_paint_keeps_its_thin_alpha) {
    // Map 969663: thin paint (alpha at most 70) was baked solid, so it stood as pure white patches.
    for (uint32_t amat : {188773u, 189639u}) {   // prop-lit; legacy-untagged without its opacity texture
        ModelPreview model;
        ModelMaterialCPU mat = mat_with_file(amat);
        mat.diffuseTex = add_tex(model, tex_from(4, 1, {{255, 255, 255, 0}, {255, 255, 255, 20},
                                                        {255, 255, 255, 70}, {255, 255, 255, 200}}, 996366));
        mat.textureFileIds = {996366};
        mat.recipe = paint_recipe();
        const int want[4] = {0, 40, 140, 255};
        MaterialMaps m = build(model, mat, BlendPreset::TransClipping);
        CHECK(m.baseColor.present);
        for (int i = 0; i < 4; ++i) CHECK_EQ(px(m.baseColor.tex, i, 3), want[i]);
        if (amat == 189639u) {   // with the opacity texture (187842's shader): the two multiply
            ModelPreview both = model;
            ModelMaterialCPU m2 = mat;
            add_tex(both, solid(4, 1, {128, 0, 0, 255}, 186149));
            m2.textureFileIds = {996366, 1, 186149};
            // 1261260: the shader does not read that texture as opacity, so nothing is proved.
            CHECK_EQ(px(build(both, m2, BlendPreset::TransClipping).baseColor.tex, 2, 3), 128);
            auto masked = paint_recipe();
            castlemist::extract::RecipeSampler s;
            s.slot = s.textureIndex = 2;
            s.channels[0].uses = {"discard", "opacity"};
            masked->samplers.push_back(s);
            m2.recipe = masked;
            const MaterialMaps o = build(both, m2, BlendPreset::TransClipping);
            CHECK_EQ(px(o.baseColor.tex, 2, 3), 70);
            CHECK_EQ(px(o.baseColor.tex, 3, 3), 128);
        }
        // The same shader on a solid state, or one that writes depth, still cuts or stays as it was.
        CHECK_EQ(px(build(model, mat, BlendPreset::Cutout).baseColor.tex, 2, 3), 255);
        auto solid = paint_recipe();
        solid->effect.depthWrite = true;
        mat.recipe = solid;
        CHECK_EQ(px(build(model, mat, BlendPreset::TransClipping).baseColor.tex, 2, 3), 255);
    }
}

CM_TEST(vrchat, alpha_bands_without_clipping) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(13822);  // legacy-spec, ReflectionOnly
    mat.diffuseTex = add_tex(model, banded_diffuse());
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    const int wantB[4] = {0, 0, 0, 255};
    for (int i = 0; i < 4; ++i) {
        CHECK_EQ(px(m.baseColor.tex, i, 3), 255);
        CHECK_NEAR(px(m.packed.tex, i, 2), wantB[i], 1);
    }
    CHECK(m.reflectionSource == "diffuseAlpha");
}

CM_TEST(vrchat, armor_mask_channels) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(2449347);  // armor-mask
    mat.diffuseTex = add_tex(model, solid(8, 8, {120, 60, 30, 255}, 1000));
    add_layer(model, mat, "mask", add_tex(model, solid(2, 2, {200, 100, 50, 30}, 1001)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.packed.present);
    CHECK_EQ(m.packed.tex.width, 8);  // diffuse size, mask nearest-sampled
    CHECK_EQ(px(m.packed.tex, 9, 0), 200);
    CHECK_EQ(px(m.packed.tex, 9, 1), 100);
    CHECK(m.metalSource == "mask.R");
    CHECK(m.smoothSource == "mask.G");
    CHECK(m.emissionMask.present);
    CHECK(m.emissionMask.source == "mask.A");
    CHECK_EQ(px(m.emissionMask.tex, 0, 0), 30);
    CHECK(m.emissionMap.present);  // the base colour
}

CM_TEST(vrchat, mask_role_reads_named_layer) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(3121953);  // prop-metalmask
    mat.diffuseTex = add_tex(model, solid(8, 8, {120, 60, 30, 255}, 1000));
    add_layer(model, mat, "metalmask", add_tex(model, solid(2, 2, {10, 180, 50, 30}, 1001)), 0);
    add_layer(model, mat, "mask", add_tex(model, solid(2, 2, {1, 2, 3, 4}, 1002)), 0);
    mat.namedConstants = {{"conduct", 1.0f}};
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(profile_for(mat, 0).name == "prop-metalmask");
    // metalmask.G only tints the specular/reflection in the game: no PBR metal, from it or
    // from conduct (2026-10-21; as metal it drew the Mists vault near black).
    CHECK(m.metalSource == "none");
    CHECK_EQ(px(m.packed.tex, 9, 0), 0);
    CHECK(profile_for(mat, 0).maskTintsReflection == Channel::G);
    CHECK(any_warning(m, "specular/reflection tint lerp(envcr, 0.6*albedo+0.2, metalmask.G) not "
                         "mapped"));

    // A hand-built profile reading metalmask.G: same result, metalmask is no extra.
    ShaderProfile p;
    p.name = "t";
    p.maskRole = "metalmask";
    p.maskMetal = Channel::G;
    ModelPreview model2;
    ModelMaterialCPU mat2 = mat_with_file(1);
    mat2.diffuseTex = add_tex(model2, solid(8, 8, {120, 60, 30, 255}, 1000));
    add_layer(model2, mat2, "metalmask", add_tex(model2, solid(2, 2, {10, 180, 50, 30}, 1001)), 0);
    MaterialMaps m2 = build_material_maps(model2, mat2, blend_of(BlendPreset::Opaque), p);
    CHECK_EQ(px(m2.packed.tex, 9, 0), 180);
    CHECK(m2.metalSource == "metalmask.G");
    for (const auto& e : m2.extras) CHECK(e.role != "metalmask");
    CHECK_FALSE(any_warning(m2, "reflection tint"));  // field off: no warning
}

CM_TEST(vrchat, mask_role_layer_missing_warns) {
    // A profile reading metalmask.G as metal without its metalmask layer: metal falls to
    // conduct (1.5 -> 255, fully chrome). Said, once.
    ShaderProfile p;
    p.name = "t";
    p.maskRole = "metalmask";
    p.maskMetal = Channel::G;
    const auto run = [&](const ModelPreview& mp, const ModelMaterialCPU& mt) {
        return build_material_maps(mp, mt, blend_of(BlendPreset::Cutout), p);
    };
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(1);
    mat.diffuseTex = add_tex(model, solid(8, 8, {120, 60, 30, 255}, 1000));
    mat.namedConstants = {{"conduct", 1.5f}};
    MaterialMaps m = run(model, mat);
    CHECK(m.metalSource == "none");   // conduct is not metal (2026-11-10)
    CHECK_EQ(std::count_if(m.warnings.begin(), m.warnings.end(),
                           [](const std::string& w) {
                               return w.find("no metalmask layer: metal (metalmask.G) left at the "
                                             "default") != std::string::npos;
                           }),
             1);

    // Failed to decode: resolve already said so; no second "no layer" warning.
    ModelMaterialCPU bad = mat;
    add_layer(model, bad, "metalmask", -1, 0);
    MaterialMaps b = run(model, bad);
    CHECK(any_warning(b, "metalmask layer (fileId 4242) failed to decode"));
    CHECK_FALSE(any_warning(b, "no metalmask layer"));

    // Present: no warning.
    ModelMaterialCPU ok = mat;
    add_layer(model, ok, "metalmask", add_tex(model, solid(2, 2, {10, 180, 50, 30}, 1001)), 0);
    CHECK_FALSE(any_warning(run(model, ok), "no metalmask layer"));
}

CM_TEST(vrchat, weapon_glow_emission) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    add_layer(model, mat, "glowmask", add_tex(model, solid(2, 2, {128, 128, 128, 255}, 2002)), 2);
    add_layer(model, mat, "glowperturb",
              add_tex(model, solid(2, 2, {128, 128, 255, 255}, 2003)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.emissionMap.present);
    CHECK_EQ(m.emissionMap.uv, 0);
    CHECK_EQ(m.emissionMap.fileId, 2001u);
    CHECK(m.emissionMask.present);
    CHECK_EQ(m.emissionMask.uv, 2);
    CHECK(m.emissionBaked.present);
    CHECK_NEAR(m.emissionColor[0], 1.0f, 0.001f);
    CHECK_NEAR(m.emissionColor[1], 64.0f / 255.0f, 0.001f);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 0), 128, 1);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 1), 32, 1);
    CHECK(m.distortion.present);
    CHECK_EQ(m.distortion.uv, 1);
    CHECK(m.distortion.source == "glowperturb");
    CHECK(m.extras.empty());
}

CM_TEST(vrchat, weapon_spec_swapped_uvs) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(2348484);  // weapon-spec
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {0, 200, 255, 255}, 2001)), 2);
    add_layer(model, mat, "glowmask", add_tex(model, solid(2, 2, {255, 255, 255, 255}, 2002)), 0);
    add_layer(model, mat, "specular", add_tex(model, solid(2, 2, {90, 90, 90, 77}, 2004)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK_EQ(m.emissionMap.uv, 2);
    CHECK_EQ(m.emissionMask.uv, 0);
    CHECK(m.smoothSource == "specular.A");
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(m.packed.tex, i, 1), 77);
    bool specExtra = false;
    for (const auto& x : m.extras)
        if (x.role == "specular" && x.use == "specular-color" && x.slot.present) specExtra = true;
    CHECK(specExtra);
}

CM_TEST(vrchat, conduct_not_metal) {
    // 2026-11-10: `conduct` only tints the specular / reflection toward the albedo, never the diffuse:
    // as metal it blacked lit props (the Mists vault 3576632; Comosus Isle's rocks 3429816, 510615).
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    for (float c : {0.4f, 1.5f}) {
        mat.namedConstants = {{"conduct", c}};
        MaterialMaps m = build(model, mat, BlendPreset::Cutout);
        CHECK(m.metalSource != "conduct");
        for (int i = 0; i < 4; ++i) CHECK_EQ(px(m.packed.tex, i, 0), 0);
    }
    ModelMaterialCPU unknown = mat_with_file(3576632);
    unknown.diffuseTex = mat.diffuseTex;
    unknown.namedConstants = {{"conduct", 1.0f}, {"envcr", 0.5f}};
    MaterialMaps u = build(model, unknown, BlendPreset::Opaque);
    CHECK(u.metalSource != "conduct");
    CHECK_EQ(px(u.packed.tex, 0, 0), 0);
}

CM_TEST(vrchat, normal_rebuilt_from_rg) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    mat.normalTex = add_tex(model, solid(2, 2, {255, 128, 0, 0}, 3000));
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.normal.present);
    CHECK_EQ(px(m.normal.tex, 0, 0), 255);
    CHECK_EQ(px(m.normal.tex, 0, 1), 127);  // 255 - 128: green flipped
    CHECK_NEAR(px(m.normal.tex, 0, 2), 128, 1);
    CHECK_EQ(px(m.normal.tex, 0, 3), 255);
}

CM_TEST(vrchat, premultiplied_effect_rgb) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(19092);  // fx-soft-additive
    mat.diffuseTex = add_tex(model, solid(2, 2, {200, 100, 50, 128}, 1000));
    MaterialMaps m = build(model, mat, BlendPreset::SoftAdditive);
    CHECK_NEAR(px(m.baseColor.tex, 0, 0), 100, 1);
    CHECK_NEAR(px(m.baseColor.tex, 0, 1), 50, 1);
    CHECK_NEAR(px(m.baseColor.tex, 0, 2), 25, 1);
    CHECK_EQ(px(m.baseColor.tex, 0, 3), 128);
    CHECK(m.emissionMap.present);  // additive-style with no glow layer: base colour
}

CM_TEST(vrchat, missing_layer_is_skipped_with_warning) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    mat.normalTex = add_tex(model, solid(2, 2, {128, 128, 255, 255}, 3000));
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    add_layer(model, mat, "glowmask", -1, 2);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK_FALSE(m.emissionMask.present);
    CHECK(any_warning(m, "glowmask"));
    CHECK(m.baseColor.present);
    CHECK(m.normal.present);
    CHECK(m.packed.present);
    CHECK(m.emissionMap.present);
}

CM_TEST(vrchat, placeholder_texture_becomes_constant) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(2449347);  // armor-mask
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "mask", add_tex(model, solid(4, 4, {255, 255, 255, 255}, 13368)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(any_warning(m, "placeholder"));
    CHECK_FALSE(m.emissionMask.present);
    for (const auto& x : m.extras) CHECK(x.slot.fileId != 13368u);
    // The constant still reaches the packed map.
    CHECK_EQ(px(m.packed.tex, 0, 0), 255);
    CHECK(m.metalSource == "mask.R");
}

CM_TEST(vrchat, uv_above_three_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    add_layer(model, mat, "glowmask", add_tex(model, solid(2, 2, {9, 9, 9, 255}, 2002)), 4);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(any_warning(m, "UV4"));
}

CM_TEST(vrchat, unsupported_profile_exports_layers_raw) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(2507831);  // armor-silk
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "mask", add_tex(model, solid(2, 2, {200, 100, 50, 30}, 1001)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(any_warning(m, "armor-silk"));
    CHECK(m.baseColor.present);
    CHECK_EQ(px(m.baseColor.tex, 0, 3), 30);  // raw, not banded
    CHECK_FALSE(m.packed.present);
    CHECK_FALSE(m.emissionMask.present);
    CHECK_EQ(m.extras.size(), size_t{1});
    CHECK(m.extras[0].role == "mask");
}

CM_TEST(vrchat, legacy_untagged_opacity_from_texture) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(185120);  // legacy-untagged
    mat.diffuseTex = add_tex(model, solid(2, 2, {10, 20, 30, 0}, 1000));
    mat.normalTex = add_tex(model, solid(2, 2, {128, 128, 255, 255}, 1001));
    add_tex(model,
            tex_from(2, 2, {{11, 0, 0, 255}, {22, 0, 0, 255}, {33, 0, 0, 255}, {44, 0, 0, 255}},
                     1002));
    mat.textureFileIds = {1000, 1001, 1002};
    MaterialMaps m = build(model, mat, BlendPreset::TransClipping);
    const int want[4] = {11, 22, 33, 44};
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(m.baseColor.tex, i, 3), want[i]);
}

CM_TEST(vrchat, tints_from_constant_vectors) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    mat.namedConstantVectors = {{"speccp", {0.5f, 0.25f, 0.125f, 32.0f}},
                                {"envcr", {0.1f, 0.2f, 0.3f, 0.9f}}};
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.specularTint.has_value());
    CHECK_NEAR((*m.specularTint)[1], 0.25f, 1e-6f);
    CHECK(m.reflectionTint.has_value());
    CHECK_NEAR((*m.reflectionTint)[2], 0.3f, 1e-6f);
    CHECK(m.reflectionSource == "envcr");
    CHECK_EQ(px(m.packed.tex, 0, 2), 255);

    // A scalar stored as (x, 0, 0) is grey, not red (the Mists vault's envcr 0.5).
    mat.namedConstantVectors = {{"envcr", {0.5f, 0.0f, 0.0f, 0.0f}}};
    MaterialMaps s = build(model, mat, BlendPreset::Cutout);
    CHECK_NEAR((*s.reflectionTint)[1], 0.5f, 1e-6f);
    CHECK_NEAR((*s.reflectionTint)[2], 0.5f, 1e-6f);
    // The prop-metalmask lit core family (3576633) reads envcr.x only, whatever .yz hold.
    ModelMaterialCPU core = mat_with_file(3576633);
    core.diffuseTex = mat.diffuseTex;
    core.namedConstantVectors = {{"envcr", {0.14f, 0.498f, 0.498f, 0.0f}}};
    MaterialMaps c = build(model, core, BlendPreset::Opaque);
    CHECK_NEAR((*c.reflectionTint)[1], 0.14f, 1e-6f);
}

CM_TEST(vrchat, placeholder_glow_with_real_glowmask) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", add_tex(model, solid(4, 4, {255, 128, 0, 255}, 958179)), 0);
    add_layer(model, mat, "glowmask", add_tex(model, solid(2, 2, {200, 200, 200, 255}, 2002)), 2);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK_FALSE(m.emissionMap.present);  // no base-colour substitute
    CHECK_NEAR(m.emissionColor[0], 1.0f, 0.001f);
    CHECK_NEAR(m.emissionColor[1], 128.0f / 255.0f, 0.001f);
    CHECK_NEAR(m.emissionColor[2], 0.0f, 0.001f);
    CHECK(m.emissionMask.present);
    CHECK(m.emissionBaked.present);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 0), 200, 1);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 1), 100, 1);
    CHECK(any_warning(m, "placeholder"));
}

CM_TEST(vrchat, failed_glow_does_not_fall_back_to_base_color) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", -1, 0);
    add_layer(model, mat, "glowmask", add_tex(model, solid(2, 2, {200, 200, 200, 255}, 2002)), 2);
    MaterialMaps m = build(model, mat, BlendPreset::Additive);
    CHECK_FALSE(m.emissionMap.present);
    CHECK(any_warning(m, "glow layer"));
    CHECK_NEAR(m.emissionColor[0], 1.0f, 0.001f);
    CHECK_NEAR(m.emissionColor[1], 1.0f, 0.001f);
    CHECK_NEAR(m.emissionColor[2], 1.0f, 0.001f);
    CHECK(m.emissionMask.present);
}

CM_TEST(vrchat, black_placeholder_glowmask_means_no_emission) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    add_layer(model, mat, "glowmask", add_tex(model, solid(4, 4, {0, 0, 0, 255}, 27338)), 2);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK_FALSE(m.emissionMap.present);
    CHECK_FALSE(m.emissionMask.present);
    CHECK_FALSE(m.emissionBaked.present);
    CHECK(any_warning(m, "black placeholder"));
}

CM_TEST(vrchat, uniform_placeholder_glowmask_scales_emission) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    add_layer(model, mat, "glowmask", add_tex(model, solid(4, 4, {128, 128, 128, 255}, 4444)), 2);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.emissionMap.present);
    CHECK_FALSE(m.emissionMask.present);
    CHECK_NEAR(m.emissionColor[0], 128.0f / 255.0f, 0.001f);
    CHECK(m.emissionBaked.present);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 0), 128, 1);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 1), 32, 1);
}

CM_TEST(vrchat, legendary_animated_glow_layers_are_raw_extras) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(2083141);  // weapon-glow-legendary
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glowmask", add_tex(model, solid(2, 2, {200, 200, 200, 255}, 2002)), 2);
    add_layer(model, mat, "glowfringe", add_tex(model, solid(2, 2, {1, 2, 3, 255}, 2005)), 0);
    add_layer(model, mat, "ramp", add_tex(model, solid(2, 2, {4, 5, 6, 255}, 2006)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(profile_for(mat, 0).animatedGlowLayers);
    bool fringe = false, ramp = false;
    for (const auto& x : m.extras) {
        if (x.role == "glowfringe" && x.slot.present) fringe = true;
        if (x.role == "ramp" && x.slot.present) ramp = true;
    }
    CHECK(fringe);
    CHECK(ramp);
    CHECK(any_warning(m, "animated legendary glow"));
}

CM_TEST(vrchat, default_profile_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(999999999);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(any_warning(m, "default profile"));
    MaterialMaps w = build(model, mat_with_file(561567), BlendPreset::Opaque);
    CHECK_FALSE(any_warning(w, "default profile"));
}

// M5: one default-profile warning that also says the clip is unknown.
CM_TEST(vrchat, default_profile_warning_names_clip_unknown) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(999999999);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    size_t n = 0;
    for (const std::string& w : m.warnings)
        if (w.find("default profile used") != std::string::npos) {
            ++n;
            CHECK(w.find("clip unknown") != std::string::npos);
        }
    CHECK_EQ(n, size_t{1});
}

// I1 / R8: on the default profile a uniform diffuse alpha carries no shine.
CM_TEST(vrchat, default_profile_uniform_alpha_is_unused) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(999999999);
    mat.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 255}, 1000));
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.packed.present);
    for (int i = 0; i < 4; ++i) {
        CHECK_EQ(px(m.packed.tex, i, 1), 128);
        CHECK_EQ(px(m.packed.tex, i, 3), 255);
    }
    CHECK(m.smoothSource == "default");
    CHECK(m.specularSource == "default");
    CHECK(any_warning(m, "diffuse alpha is uniform (255): read as unused, not shine (default profile)"));

    mat.namedConstants = {{"specstr", 0.3f}};
    MaterialMaps s = build(model, mat, BlendPreset::Opaque);
    for (int i = 0; i < 4; ++i) CHECK_NEAR(px(s.packed.tex, i, 1), 77, 1);
    CHECK(s.smoothSource == "specstr");

    // A profiled shader keeps alpha 255 as full shine.
    ModelMaterialCPU wg = mat_with_file(561567);
    wg.diffuseTex = mat.diffuseTex;
    MaterialMaps p = build(model, wg, BlendPreset::Cutout);
    CHECK_EQ(px(p.packed.tex, 0, 1), 255);
    CHECK(p.smoothSource == "diffuseAlpha");
    CHECK_FALSE(any_warning(p, "uniform"));
}

// I4: the default profile on a blended preset keeps the alpha as opacity.
CM_TEST(vrchat, default_profile_blended_keeps_alpha_as_opacity) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(999999999);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    MaterialMaps m = build(model, mat, BlendPreset::Fade);
    const int wantA[4] = {30, 90, 128, 255};
    for (int i = 0; i < 4; ++i) {
        CHECK_EQ(px(m.baseColor.tex, i, 0), 100);  // no premultiply
        CHECK_EQ(px(m.baseColor.tex, i, 3), wantA[i]);
        CHECK_EQ(px(m.packed.tex, i, 1), 128);
        CHECK_EQ(px(m.packed.tex, i, 3), 255);
    }
    CHECK(m.smoothSource == "default");
    CHECK(any_warning(m, "default profile on a blended preset: diffuse alpha kept as opacity, not shine"));
}

// I3: legacy-spec's specular alpha is the highlight's Blinn-Phong power / 128 (at least 1): the smoothness is the one
// whose highlight is as wide, by Unity's own rule. 13822's sibling 1749692 takes the power from speccp.w.
CM_TEST(vrchat, legacy_spec_specular_alpha_feeds_smoothness) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(13822);  // legacy-spec
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "specular",
              add_tex(model, tex_from(2, 2, {{90, 90, 90, 0}, {90, 90, 90, 85}, {90, 90, 90, 170},
                                             {90, 90, 90, 255}},
                                      2004)),
              0);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    const double power[4] = {1.0, 128.0 / 3, 256.0 / 3, 128.0};
    for (int i = 0; i < 4; ++i) {
        const double s = px(m.packed.tex, i, 1) / 255.0, rough = 1.0 - s;
        std::printf("power %.1f: smoothness %.3f\n", power[i], s);
        CHECK_NEAR(2.0 / std::pow(rough, 4) - 2.0, power[i], 0.05 * power[i] + 0.05);
    }
    CHECK(m.smoothSource == "Blinn power 128 x specular.A");
    mat.materialFile = 1749692;
    mat.namedConstantVectors.push_back({"speccp", {1.0f, 1.0f, 1.0f, 32.0f}});
    const MaterialMaps c = build(model, mat, BlendPreset::Opaque);
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(c.packed.tex, i, 1), 129);   // 1 - (2 / 34)^(1/4) = 0.5075
    CHECK(c.smoothSource == "Blinn power speccp.w");
    bool specExtra = false;
    for (const auto& x : m.extras)
        if (x.role == "specular" && x.use == "specular-color" && x.slot.present) specExtra = true;
    CHECK(specExtra);
}

// M1: a mask / specular layer on another UV than the diffuse is named.
CM_TEST(vrchat, packed_layer_uv_differs_from_diffuse_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(2449347);  // armor-mask
    mat.diffuseTex = add_tex(model, solid(2, 2, {120, 60, 30, 255}, 1000));
    add_layer(model, mat, "mask", add_tex(model, solid(2, 2, {200, 100, 50, 30}, 1001)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(any_warning(m, "mask layer uses UV1, the diffuse UV0"));

    ModelMaterialCPU ws = mat_with_file(2348484);  // weapon-spec
    ws.diffuseTex = mat.diffuseTex;
    add_layer(model, ws, "specular", add_tex(model, solid(2, 2, {90, 90, 90, 77}, 2004)), 2);
    MaterialMaps s = build(model, ws, BlendPreset::Cutout);
    CHECK(any_warning(s, "specular layer uses UV2, the diffuse UV0"));

    ModelMaterialCPU same = mat_with_file(2449347);
    same.diffuseTex = mat.diffuseTex;
    add_layer(model, same, "mask", 1, 0);
    CHECK_FALSE(any_warning(build(model, same, BlendPreset::Cutout), "the diffuse UV"));
}

// I2: a supported material with no diffuse says so.
CM_TEST(vrchat, missing_diffuse_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(561567);
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK_FALSE(m.baseColor.present);
    CHECK(any_warning(m, "no diffuse texture: BaseColor left out"));

    ModelMaterialCPU silk = mat_with_file(2507831);  // unsupported: raw, no such warning
    CHECK_FALSE(any_warning(build(model, silk, BlendPreset::Cutout), "no diffuse texture"));
}

// --------------------------------------------------------------------- decals --

namespace {

/// One texel per alpha in `alphas`, colour {200, 100, 50}.
ModelTextureCPU decal_strip(std::initializer_list<uint8_t> alphas, uint32_t fileId) {
    std::vector<std::array<uint8_t, 4>> t;
    for (uint8_t a : alphas) t.push_back({200, 100, 50, a});
    return tex_from(static_cast<int>(t.size()), 1, t, fileId);
}

bool has_extra(const MaterialMaps& m, const char* role) {
    for (const auto& x : m.extras)
        if (x.role == role) return true;
    return false;
}

size_t count_warnings(const MaterialMaps& m, const char* needle) {
    size_t n = 0;
    for (const std::string& w : m.warnings)
        if (w.find(needle) != std::string::npos) ++n;
    return n;
}

}  // namespace

CM_TEST(vrchat, decal_over_diffuse_coverage) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(60027);  // prop-decal
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({0, 64, 128, 255}, 7001)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decal.present);
    CHECK_EQ(m.decal.uv, 1);
    CHECK_EQ(m.decal.fileId, 7001u);
    CHECK(m.decalMode == "decal-over-diffuse");
    CHECK(m.decal.source == "decal saturate(2a)");
    const int wantA[4] = {0, 128, 255, 255};
    for (int i = 0; i < 4; ++i) {
        CHECK_NEAR(px(m.decal.tex, i, 3), wantA[i], 1);
        CHECK_EQ(px(m.decal.tex, i, 0), 200);
        CHECK_EQ(px(m.decal.tex, i, 1), 100);
        CHECK_EQ(px(m.decal.tex, i, 2), 50);
    }
    CHECK_FALSE(has_extra(m, "decal"));
    CHECK_EQ(count_warnings(m, "decal shine not mapped (decal is on UV1)"), size_t{1});
    // The decal is not baked into BaseColor and Packed keeps the diffuse shine.
    CHECK_EQ(px(m.baseColor.tex, 0, 0), 100);
    CHECK(m.smoothSource == "diffuseAlpha");
    CHECK_FALSE(m.emissionMap.present);
}

CM_TEST(vrchat, decal_mask_on_same_uv_multiplies) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(19910);  // prop-decal, decalmask.R
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({255, 255, 255, 64}, 7001)), 1);
    add_layer(model, mat, "decalmask",
              add_tex(model, tex_from(4, 1, {{255, 0, 0, 255}, {128, 0, 0, 255}, {0, 0, 0, 255},
                                             {255, 0, 0, 255}}, 7002)),
              1);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decal.present);
    CHECK(m.decal.source == "decal saturate(2a) x decalmask.R");
    const int wantA[4] = {255, 128, 0, 128};
    for (int i = 0; i < 4; ++i) CHECK_NEAR(px(m.decal.tex, i, 3), wantA[i], 1);
    CHECK_FALSE(has_extra(m, "decal"));
    CHECK_FALSE(has_extra(m, "decalmask"));

    // 60530 reads blend.G.
    ModelMaterialCPU b = mat_with_file(60530);
    b.diffuseTex = mat.diffuseTex;
    add_layer(model, b, "decal", add_tex(model, decal_strip({255, 255}, 7003)), 1);
    add_layer(model, b, "blend",
              add_tex(model, tex_from(2, 1, {{0, 255, 0, 255}, {255, 0, 0, 255}}, 7004)), 1);
    MaterialMaps mb = build(model, b, BlendPreset::Opaque);
    CHECK(mb.decal.source == "decal saturate(2a) x blend.G");
    CHECK_NEAR(px(mb.decal.tex, 0, 3), 255, 1);
    CHECK_NEAR(px(mb.decal.tex, 1, 3), 0, 1);
}

CM_TEST(vrchat, decal_mask_on_other_uv_is_its_own_map) {
    // 19910's PS samples the decalmask at TEXCOORD2 and the decal at TEXCOORD1:
    // the mask cannot be folded into the decal's alpha, so it ships as its own map.
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(19910);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({255, 255}, 7001)), 1);
    add_layer(model, mat, "decalmask",
              add_tex(model, tex_from(2, 1, {{40, 90, 0, 255}, {200, 10, 0, 255}}, 7002)), 2);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decal.present);
    CHECK(m.decal.source == "decal saturate(2a) (x decalMask on UV2)");
    CHECK_NEAR(px(m.decal.tex, 0, 3), 255, 1);  // not multiplied in
    CHECK(m.decalMask.present);
    CHECK_EQ(m.decalMask.uv, 2);
    CHECK_EQ(m.decalMask.fileId, 7002u);
    CHECK(m.decalMask.source == "decalmask.R");
    CHECK(m.decalMaskChannel == "R");
    CHECK_EQ(px(m.decalMask.tex, 0, 0), 40);
    CHECK_EQ(px(m.decalMask.tex, 1, 0), 200);
    CHECK_EQ(px(m.decalMask.tex, 1, 1), 200);  // greyscale
    CHECK(any_warning(m, "decal coverage must be multiplied by maps.decalMask (UV2)"));
    CHECK_FALSE(has_extra(m, "decalmask"));
}

CM_TEST(vrchat, decal_placeholder_mask_multiplies_on_any_uv) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(19910);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({255, 64}, 7001)), 1);
    add_layer(model, mat, "decalmask", add_tex(model, solid(4, 4, {128, 0, 0, 255}, 7002)), 2);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decal.source == "decal saturate(2a) x decalmask.R");
    CHECK_NEAR(px(m.decal.tex, 0, 3), 128, 1);
    CHECK_NEAR(px(m.decal.tex, 1, 3), 64, 1);
    CHECK_FALSE(m.decalMask.present);
    CHECK_FALSE(any_warning(m, "maps.decalMask"));
}

CM_TEST(vrchat, decal_mask_specular_b_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(69887);  // prop-decal, mask.R; specular x mask.B
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({255, 255}, 7001)), 1);
    add_layer(model, mat, "mask", add_tex(model, decal_strip({255, 255}, 7002)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decal.source == "decal saturate(2a) x mask.R");
    CHECK_EQ(count_warnings(m, "specular x mask.B not mapped"), size_t{1});
    ModelMaterialCPU plain = mat_with_file(60027);
    plain.diffuseTex = mat.diffuseTex;
    add_layer(model, plain, "decal", add_tex(model, decal_strip({255, 255}, 7003)), 1);
    CHECK_FALSE(any_warning(build(model, plain, BlendPreset::Opaque), "mask.B"));
}

CM_TEST(vrchat, decal_parallax_warns) {
    for (uint32_t id : {54632u, 57131u}) {
        ModelPreview model;
        ModelMaterialCPU mat = mat_with_file(id);
        mat.diffuseTex = add_tex(model, banded_diffuse());
        add_layer(model, mat, "decal", add_tex(model, decal_strip({0, 255}, 7001)), 1);
        CHECK_EQ(count_warnings(build(model, mat, BlendPreset::Opaque), "decal parallax not mapped"),
                 size_t{1});
    }
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(60027);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({0, 255}, 7001)), 1);
    CHECK_FALSE(any_warning(build(model, mat, BlendPreset::Opaque), "parallax"));
}

CM_TEST(vrchat, diffuse_over_decal_inverts_alpha) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(54632);  // subsurface-decal
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({0, 128, 255}, 7001)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decal.present);
    CHECK_EQ(m.decal.uv, 1);
    CHECK(m.decalMode == "diffuse-over-decal");
    CHECK(m.decal.source == "decal 1-a");
    const int wantA[3] = {255, 127, 0};
    for (int i = 0; i < 3; ++i) CHECK_NEAR(px(m.decal.tex, i, 3), wantA[i], 1);
    CHECK_FALSE(has_extra(m, "decal"));
    CHECK_FALSE(any_warning(m, "decal shine not mapped"));
    CHECK_FALSE(m.emissionMap.present);
}

CM_TEST(vrchat, decal_missing_layer_warns_without_slot) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(60027);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", -1, 1);  // failed to decode
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK_FALSE(m.decal.present);
    CHECK(m.decalMode.empty());
    CHECK(any_warning(m, "decal layer (fileId 4242) failed to decode"));
}

CM_TEST(vrchat, decal_glow_below_half) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(57131);  // decal-glow
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({0, 128, 255}, 7001)), 1);
    mat.namedConstantVectors = {{"glowcol", {1.0f, 0.5f, 0.0f, 1.0f}}};
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decal.present);
    CHECK(m.emissionMap.present);
    CHECK_EQ(m.emissionMap.uv, 1);
    CHECK(m.emissionMap.source == "decal");
    CHECK_EQ(px(m.emissionMap.tex, 0, 0), 200);
    CHECK(m.emissionMask.present);
    CHECK_EQ(m.emissionMask.uv, 1);
    CHECK(m.emissionMask.source == "decal 1-a");
    const int wantMask[3] = {255, 127, 0};
    for (int i = 0; i < 3; ++i) CHECK_NEAR(px(m.emissionMask.tex, i, 0), wantMask[i], 1);
    // glowcol x 2 = (2, 1, 0): colour at peak 1, the peak as strength.
    CHECK_NEAR(m.emissionColor[0], 1.0f, 0.001f);
    CHECK_NEAR(m.emissionColor[1], 0.5f, 0.001f);
    CHECK_NEAR(m.emissionColor[2], 0.0f, 0.001f);
    CHECK_NEAR(m.emissionStrength, 2.0f, 0.001f);
    CHECK(m.emissionBaked.present);
    CHECK_EQ(m.emissionBaked.uv, 1);
    // Baked = decal.rgb x mask x colour: texel 0 has a = 0 (mask 255), rgb {200, 100, 50}.
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 0), 200, 1);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 1), 50, 1);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 2), 0, 1);
    CHECK_NEAR(px(m.emissionBaked.tex, 2, 0), 0, 1);  // a = 255: no glow

    // No glowcol: white, with a warning.
    mat.namedConstantVectors.clear();
    MaterialMaps w = build(model, mat, BlendPreset::Opaque);
    CHECK(w.emissionMask.present);
    CHECK_NEAR(w.emissionColor[1], 1.0f, 0.001f);
    CHECK(any_warning(w, "glowcol"));
}

CM_TEST(vrchat, decal_glow_above_half) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(57806);  // prop-decal + AboveHalf glow
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({0, 128, 192, 255}, 7001)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.decalMode == "decal-over-diffuse");
    CHECK(m.emissionMask.present);
    CHECK(m.emissionMask.source == "decal saturate(2a-1)");
    const int wantMask[4] = {0, 1, 129, 255};
    for (int i = 0; i < 4; ++i) CHECK_NEAR(px(m.emissionMask.tex, i, 0), wantMask[i], 1);
    CHECK_NEAR(m.emissionColor[0], 1.0f, 0.001f);
    CHECK_NEAR(m.emissionStrength, 1.0f, 0.001f);
}

CM_TEST(vrchat, decal_glow_slot_in_use_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(57131);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "decal", add_tex(model, decal_strip({0, 255}, 7001)), 1);
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.emissionMap.present);
    CHECK_EQ(m.emissionMap.fileId, 2001u);
    CHECK(m.emissionMap.source == "glow");
    CHECK(any_warning(m, "decal glow not mapped: emission slot in use"));
    CHECK(m.decal.present);  // the decal map itself is still built
}

CM_TEST(vrchat, opacity_and_glow_splits_alpha) {
    const ShaderProfile& p = profile_for(mat_with_file(44709), 0);
    CHECK(p.name == "fx-alpha-glow");
    CHECK(p.diffuseAlpha == AlphaUse::OpacityAndGlow);
    CHECK_FALSE(p.clips);

    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(44709);
    mat.diffuseTex = add_tex(
        model, tex_from(5, 1,
                        {{10, 20, 30, 0}, {10, 20, 30, 64}, {10, 20, 30, 127}, {10, 20, 30, 128},
                         {10, 20, 30, 255}},
                        1000));
    MaterialMaps m = build(model, mat, BlendPreset::Fade);
    CHECK(m.baseColor.present);
    const int wantA[5] = {0, 128, 254, 255, 255};
    for (int i = 0; i < 5; ++i) CHECK_NEAR(px(m.baseColor.tex, i, 3), wantA[i], 1);
    CHECK(m.emissionMask.present);
    CHECK(m.emissionMap.present);
    CHECK(m.emissionMap.source == "baseColor");
    const int wantG[5] = {0, 0, 0, 0, 255};
    for (int i = 0; i < 5; ++i) CHECK_NEAR(px(m.emissionMask.tex, i, 0), wantG[i], 1);
    CHECK_EQ(px(m.emissionMap.tex, 4, 0), 10);
    CHECK_NEAR(m.emissionStrength, 2.0f, 0.001f);
    CHECK(m.emissionBaked.present);
    CHECK_NEAR(px(m.emissionBaked.tex, 4, 1), 20, 1);
    CHECK_NEAR(px(m.emissionBaked.tex, 0, 1), 0, 1);
    CHECK(any_warning(m, "ramp"));
    CHECK(any_warning(m, "diffade"));
}

CM_TEST(vrchat, opacity_and_glow_without_bright_texels) {
    // No alpha above half: nothing self-illuminates, so no emission maps.
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(44709);
    mat.diffuseTex = add_tex(
        model, tex_from(3, 1, {{10, 20, 30, 0}, {10, 20, 30, 64}, {10, 20, 30, 128}}, 1000));
    MaterialMaps m = build(model, mat, BlendPreset::Fade);
    CHECK(m.baseColor.present);
    CHECK_FALSE(m.emissionMask.present);
    CHECK_FALSE(m.emissionMap.present);
    CHECK_FALSE(m.emissionBaked.present);
    CHECK(any_warning(m, "no self-illumination texels"));
}

CM_TEST(vrchat, opacity_and_glow_with_glow_layer_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(44709);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    MaterialMaps m = build(model, mat, BlendPreset::Fade);
    CHECK(m.emissionMap.present);
    CHECK_EQ(m.emissionMap.fileId, 2001u);
    CHECK(m.emissionMap.source == "glow");
    CHECK(any_warning(m, "self-illumination"));
    CHECK_NEAR(px(m.baseColor.tex, 3, 3), 255, 1);  // the opacity half is still built
}

// ------------------------------------------------------------- export folder --

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

fs::path fresh_dir(const char* label) {
    fs::path dir = fs::temp_directory_path() / (std::string("cm_vrchat_") + label);
    std::error_code ec;
    fs::remove_all(dir, ec);
    return dir;
}

json read_json(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return json::parse(in);
}

/// The JSON chunk of a .glb.
json glb_json(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto u32 = [&](size_t i) {
        return static_cast<uint32_t>(b[i]) | (static_cast<uint32_t>(b[i + 1]) << 8) |
               (static_cast<uint32_t>(b[i + 2]) << 16) | (static_cast<uint32_t>(b[i + 3]) << 24);
    };
    if (b.size() < 20) return json();
    const uint32_t len = u32(12);
    return json::parse(std::string(reinterpret_cast<const char*>(&b[20]), len));
}

GVertex vtx(float x, float y, float u, float v) {
    GVertex g{};
    g.px = x; g.py = y; g.pz = 0;
    g.nz = 1; g.tx = 1; g.by = 1;
    g.u = u; g.v = v;
    return g;
}

ModelMeshCPU quad_mesh(uint32_t materialIndex) {
    ModelMeshCPU m;
    m.vertices = {vtx(0, 0, 0, 0), vtx(1, 0, 1, 0), vtx(1, 1, 1, 1), vtx(0, 1, 0, 1)};
    m.indices = {0, 1, 2, 0, 2, 3};
    m.vertexCount = 4;
    m.hasTangents = true;
    m.materialIndex = materialIndex;
    return m;
}

/// A quad drawn with one weapon-glow material: banded diffuse, normal, glow.
ModelPreview glow_quad() {
    ModelPreview model;
    model.meshes.push_back(quad_mesh(0));
    ModelMaterialCPU mat = mat_with_file(561567);
    mat.materialName = "Blade";
    mat.hasRenderState = true;
    mat.renderState = 0;  // no blend: Opaque, Cutout with the clipping profile
    mat.diffuseTex = add_tex(model, banded_diffuse());
    mat.normalTex = add_tex(model, solid(2, 2, {128, 128, 255, 255}, 3000));
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 0);
    mat.namedConstants = {{"specstr", 0.5f}, {"glofade", 0.7f}, {"gloptrb", 0.4f}};
    model.materials.push_back(mat);
    castlemist::granny::Anim clip;
    clip.name = "StowedA";
    model.animClips.push_back(clip);
    return model;
}

const json* material_named(const json& doc, const std::string& name) {
    for (const json& m : doc["materials"])
        if (m["name"] == name) return &m;
    return nullptr;
}

bool any_of_warnings(const std::vector<std::string>& ws, const char* needle) {
    for (const std::string& w : ws)
        if (w.find(needle) != std::string::npos) return true;
    return false;
}

}  // namespace

CM_TEST(vrchat, folder_layout) {
    ModelPreview model = glow_quad();
    fs::path dir = fresh_dir("layout");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Dagger", 1766522);
    CHECK(r.ok);
    CHECK(fs::exists(dir / "Dagger.glb"));
    CHECK(fs::exists(dir / "materials.json"));
    CHECK(fs::exists(dir / "Textures" / "Blade - BaseColor.png"));
    CHECK(fs::exists(dir / "Textures" / "Blade - Normal.png"));
    CHECK(fs::exists(dir / "Textures" / "Blade - Packed.png"));
    CHECK(fs::exists(dir / "Textures" / "Blade - EmissionMap.png"));
    CHECK_EQ(r.materials, size_t{1});
    CHECK_EQ(r.clips, size_t{1});
    CHECK(fs::path(r.glb) == dir / "Dagger.glb");
    json doc = read_json(dir / "materials.json");
    CHECK(!doc.contains("missingTextures"));
    CHECK(!fs::exists(dir / "export.log"));
    const json& maps = doc["materials"][0]["maps"];
    CHECK(maps["baseColor"]["file"] == "Textures/Blade - BaseColor.png");
    CHECK(maps["normal"]["file"] == "Textures/Blade - Normal.png");
    CHECK(maps["packed"]["file"] == "Textures/Blade - Packed.png");
    CHECK(maps["emissionMap"]["file"] == "Textures/Blade - EmissionMap.png");
    for (const char* key : {"baseColor", "normal", "packed", "emissionMap"})
        CHECK(fs::exists(dir / fs::path(maps[key]["file"].get<std::string>())));
}

CM_TEST(vrchat, every_material_gets_its_own_maps_when_pictures_repeat) {
    ModelPreview model = glow_quad();   // the pictures repeat: each is encoded once, for many files
    for (int i = 0; i < 6; ++i) {
        ModelMaterialCPU mat = model.materials[0];
        mat.materialName = "Blade" + std::to_string(i);
        if (i % 2) std::swap(mat.diffuseTex, mat.normalTex);
        model.materials.push_back(mat);
    }
    const fs::path dir = fresh_dir("repeats");
    const VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Dagger", 1);
    CHECK(r.ok);
    size_t files = 0;
    for (const ModelMaterialCPU& mat : model.materials) {
        const MaterialShading shading = material_shading(mat);
        const MaterialMaps maps = build_material_maps(model, mat, shading.blend, *shading.profile);
        const std::pair<const MapSlot*, const char*> slots[] = {{&maps.baseColor, "BaseColor"}, {&maps.normal, "Normal"},
                                                                {&maps.packed, "Packed"}, {&maps.emissionMap, "EmissionMap"}};
        for (const auto& [slot, name] : slots) {
            const fs::path file = dir / "Textures" / (mat.materialName + " - " + name + ".png");
            CHECK_EQ(fs::exists(file), slot->present);
            if (!slot->present) continue;
            ++files;
            std::ifstream in(file, std::ios::binary);
            const std::vector<uint8_t> png((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(png == encode_png(slot->tex));
        }
    }
    CHECK(files >= 14);
}

CM_TEST(vrchat, failed_texture_write_names_model_material_role_and_file) {
    ModelPreview model = glow_quad();
    const fs::path dir = fresh_dir("missing_textures");
    const fs::path blocked = dir / "Textures" / "Blade - BaseColor.png";
    fs::create_directories(blocked);
    const auto r = write_vrchat_folder(model, dir.string(), "Dagger", 1766522);
    CHECK(r.ok);
    CHECK(fs::is_directory(blocked));
    CHECK_EQ(r.missingTextures.size(), size_t{1});
    CHECK(fs::is_regular_file(dir / "export.log"));
    const json doc = read_json(dir / "materials.json");
    CHECK(doc["materials"][0]["maps"]["baseColor"].is_null());
    const json expected{{"modelFileId", 1766522u}, {"materialIndex", 0u}, {"material", "Blade"},
                        {"role", "BaseColor"}, {"fileId", model.textures[0].fileId}, {"reason", "write_failed"}};
    CHECK(doc["missingTextures"] == json::array({expected}));
}

CM_TEST(vrchat, materials_json_fields) {
    ModelPreview model = glow_quad();
    // A second material on the default profile (not clipping) with a scroll.
    ModelMaterialCPU plain = mat_with_file(999999999);
    plain.index = 1;
    plain.materialName = "Plain";
    plain.hasRenderState = true;
    plain.renderState = 0x6565000;  // SrcAlpha / InvSrcAlpha
    plain.diffuseTex = add_tex(model, solid(2, 2, {9, 9, 9, 255}, 5000));
    plain.namedConstants = {{"intscru", 0.25f}, {"intscrv", -1.5f}};
    add_layer(model, plain, "glow", add_tex(model, solid(2, 2, {0, 64, 255, 255}, 5001)), 0);
    model.materials.push_back(plain);
    model.meshes.push_back(quad_mesh(1));

    model.materials[0].sortLayer = 3;
    model.materials[0].sortOrder = 7;

    fs::path dir = fresh_dir("fields");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Dagger", 1766522);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    CHECK(doc["model"] == 1766522);
    CHECK(doc["poiyomi"] == "10");
    CHECK(doc["castlemist"].is_string());
    CHECK(doc["animations"] == json::array({"StowedA"}));
    CHECK(doc["particles"].is_null());
    CHECK(r.particlesJson.empty());

    const json& blade = *material_named(doc, "Blade");
    CHECK(blade["amat"] == 561567);
    CHECK(blade["profile"] == "weapon-glow");
    CHECK(blade["preset"] == "Cutout");
    CHECK(blade["renderPreset"] == "Cutout");
    CHECK(blade["mode"] == 1);
    CHECK(blade["exact"] == true);
    CHECK(blade["usedByMeshes"] == true);
    CHECK(blade["cull"] == "Back");
    CHECK_NEAR(blade["alphaCutoff"].get<double>(), 0.25, 1e-9);
    CHECK(blade["alphaCutoffIsDefault"] == false);  // the clipping shader's own threshold
    CHECK(blade["renderQueueOffset"] == 3);  // the fixture's sortLayer
    CHECK(blade["sortOrder"] == 7);
    CHECK(blade["gw2"].size() == 3);
    CHECK_NEAR(blade["gw2"]["glofade"].get<double>(), 0.7, 1e-6);
    CHECK_NEAR(blade["gw2"]["gloptrb"].get<double>(), 0.4, 1e-6);
    CHECK_NEAR(blade["gw2"]["specstr"].get<double>(), 0.5, 1e-6);
    CHECK(blade["maps"]["packed"]["sources"]["smooth"] == "diffuseAlpha");
    CHECK(blade["maps"]["baseColor"]["source"] == "diffuse");
    CHECK(blade["maps"]["baseColor"]["fileId"] == 1000);
    CHECK(blade["maps"]["emissionMap"]["panning"].is_null());
    CHECK(blade["maps"]["distortion"].is_null());
    CHECK(blade["emission"]["color"].size() == 3);
    CHECK(blade["emission"]["colorSpace"] == "sRGB");

    const json& p = *material_named(doc, "Plain");
    CHECK(p["profile"] == "default");
    CHECK(p["preset"] == "Fade");
    CHECK(p["mode"] == 2);
    CHECK(p["exact"] == true);
    CHECK(p["blend"]["srcRgb"] == 5);
    CHECK(p["blend"]["dstRgb"] == 6);
    CHECK(p["blend"]["eqRgb"] == 0);
    CHECK(p["blend"]["eqA"] == 0);
    CHECK_NEAR(p["alphaCutoff"].get<double>(), 0.25, 1e-9);
    CHECK(p["alphaCutoffIsDefault"] == true);
    CHECK(p["gw2"].size() == 2);
    CHECK_NEAR(p["gw2"]["intscru"].get<double>(), 0.25, 1e-6);
    const json& pan = p["maps"]["emissionMap"]["panning"];
    CHECK(pan["unit"] == "gw2-raw");
    CHECK_NEAR(pan["u"].get<double>(), 0.25, 1e-6);
    CHECK_NEAR(pan["v"].get<double>(), -1.5, 1e-6);
    CHECK(any_of_warnings(r.warnings, "Plain: default profile"));
    // M5: one warning for the default profile, naming the unknown clip too.
    size_t plainDefault = 0;
    for (const std::string& w : r.warnings)
        if (w.rfind("Plain: ", 0) == 0 &&
            (w.find("default profile used") != std::string::npos ||
             w.find("clip unknown") != std::string::npos)) {
            ++plainDefault;
            CHECK(w.find("clip unknown") != std::string::npos);
        }
    CHECK_EQ(plainDefault, size_t{1});
}

CM_TEST(vrchat, distortion_strength_and_missing_packed) {
    ModelPreview model = glow_quad();
    add_layer(model, model.materials[0], "glowperturb",
              add_tex(model, solid(2, 2, {128, 128, 255, 255}, 2003)), 1);
    // An effect with no diffuse: nothing to pack.
    ModelMaterialCPU fx = mat_with_file(999999999);
    fx.index = 1;
    fx.materialName = "Fx";
    fx.isEffect = true;
    model.materials.push_back(fx);
    fs::path dir = fresh_dir("distort");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Dagger", 1);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    const json& blade = *material_named(doc, "Blade");
    CHECK(blade["maps"]["distortion"]["file"] == "Textures/Blade - Distortion.png");
    CHECK_NEAR(blade["maps"]["distortion"]["strength"].get<double>(), 0.4, 1e-6);
    CHECK(fs::exists(dir / "Textures" / "Blade - Distortion.png"));
    const json& f = *material_named(doc, "Fx");
    CHECK(f["maps"]["packed"].is_null());
    CHECK(f["cull"] == "Off");
    CHECK_FALSE(fs::exists(dir / "Textures" / "Fx - Packed.png"));
}

CM_TEST(vrchat, zero_triangle_material) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU spare = model.materials[0];
    spare.index = 1;
    spare.materialName = "Spare";
    model.materials.push_back(spare);  // no mesh draws with it
    fs::path dir = fresh_dir("zero_tri");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Dagger", 1);
    CHECK(r.ok);
    CHECK_EQ(r.materials, size_t{2});
    json doc = read_json(dir / "materials.json");
    CHECK(material_named(doc, "Blade")->at("usedByMeshes") == true);
    const json& s = *material_named(doc, "Spare");
    CHECK(s["usedByMeshes"] == false);
    CHECK(s["maps"]["baseColor"]["file"] == "Textures/Spare - BaseColor.png");
    CHECK(fs::exists(dir / "Textures" / "Spare - BaseColor.png"));
}

CM_TEST(vrchat, material_file_names_are_unique_and_legal) {
    ModelPreview model = glow_quad();
    model.materials[0].materialName = "A:B";
    ModelMaterialCPU second = model.materials[0];
    second.index = 1;
    second.materialName = "A?B";
    model.materials.push_back(second);
    ModelMaterialCPU third = model.materials[0];
    third.index = 2;
    third.materialName = "\xC3\xA9p\xC3\xA9" "e";  // "epee" with accents: non-ASCII stays
    model.materials.push_back(third);
    ModelMaterialCPU fourth = model.materials[0];
    fourth.index = 3;
    fourth.materialName = "a_b";  // collides with "A_B" on a case-insensitive disk
    model.materials.push_back(fourth);

    fs::path dir = fresh_dir("names");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Dag/ger", 1);
    CHECK(r.ok);
    CHECK(fs::exists(dir / "Dag_ger.glb"));
    json doc = read_json(dir / "materials.json");
    CHECK_EQ(doc["materials"].size(), size_t{4});
    std::vector<std::string> files;
    for (const json& m : doc["materials"]) {
        const std::string f = m["maps"]["baseColor"]["file"].get<std::string>();
        files.push_back(f);
        const std::string leaf = f.substr(std::string("Textures/").size());
        for (char c : std::string("/\\:*?\"<>|")) CHECK(leaf.find(c) == std::string::npos);
        CHECK(fs::exists(dir / fs::path(std::u8string(f.begin(), f.end()))));
    }
    for (size_t i = 0; i < files.size(); ++i)
        for (size_t j = i + 1; j < files.size(); ++j) {
            std::string a = files[i], b = files[j];
            for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            CHECK(a != b);
        }
    CHECK(doc["materials"][0]["name"] == "A:B");  // the real name is kept in the JSON

    CHECK(safe_file_name("") == "_");
    CHECK(safe_file_name("  . ") == "_");
    CHECK(safe_file_name(" a|b ") == "a_b");
    CHECK(safe_file_name("CON") != "CON");
}

CM_TEST(vrchat, folder_for_material_without_game_shader) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU& m = model.materials[0];
    m.materialFile = 0;
    m.materialName.clear();
    m.hasRenderState = false;
    m.isEffect = true;
    fs::path dir = fresh_dir("no_shader");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Prop", 0);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    const json& j = doc["materials"][0];
    CHECK(j["name"] == "Mat_0");
    CHECK(j["amat"].is_null());
    CHECK(j["preset"] == "Additive");
    CHECK(j["mode"] == 4);
    CHECK(j["profile"] == "default");
    CHECK(j["blend"].is_null());  // no game blend word: no table of zeros
    CHECK(any_of_warnings(r.warnings, "Mat_0: no game shader"));
    CHECK(any_of_warnings(r.warnings, "Mat_0: default profile"));
    CHECK(fs::exists(dir / "Prop.glb"));
    CHECK(fs::exists(dir / "materials.json"));
    CHECK(fs::exists(dir / "Textures" / "Mat_0 - BaseColor.png"));
}

CM_TEST(vrchat, empty_model_is_refused_before_writing) {
    ModelPreview model;
    fs::path dir = fresh_dir("empty");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Empty", 0);
    CHECK_FALSE(r.ok);
    CHECK_FALSE(r.error.empty());
    CHECK_FALSE(fs::exists(dir));
}

// Skill effect models are often particles only (e.g. Firebrand's Scorched Aftermath, 1764457):
// they still export materials, textures and the particle sidecar.
CM_TEST(vrchat, gltf_effects_only_model) {
    ModelPreview model = glow_quad();
    model.meshes.clear();
    ParticleCloudCPU c;
    c.materialIndex = 0;
    model.clouds.push_back(c);
    fs::path dir = fresh_dir("effects_only");
    fs::create_directories(dir);
    GltfExportResult r = export_model_gltf(model, (dir / "fx.glb").string());
    CHECK(r.ok);
    CHECK(fs::exists(dir / "fx_particles.json"));
    json g = glb_json(dir / "fx.glb");
    CHECK_EQ(g["materials"].size(), size_t{1});
    for (const auto& [key, value] : g.items())   // glTF has no empty lists
        if (value.is_array()) CHECK_FALSE(value.empty());
    CHECK_FALSE(g.contains("meshes"));

    model.clouds.clear();  // nothing at all to export: still refused
    CHECK_FALSE(export_model_gltf(model, (dir / "none.glb").string()).ok);
}

// A material's one constant reaches the glTF's baseColorFactor as the colour or the fade its name
// and its shader make it (extract/material_tint.h).
CM_TEST(vrchat, gltf_base_colour_from_a_lone_constant) {
    using castlemist::extract::lone_constant_tint;
    using castlemist::extract::ShaderRecipe;
    auto read = [](const char* name, std::vector<std::string> feeds) {
        auto r = std::make_shared<ShaderRecipe>();
        r->decoded = true;
        castlemist::extract::RecipeUniform u;
        u.name = name;
        u.stage = 1;
        u.kind = "fade";   // as the recipe lists fadedif, and not bound
        u.feeds = std::move(feeds);
        r->uniforms.push_back(u);
        return r;
    };
    const std::shared_ptr<ShaderRecipe> none;
    struct Case { const char* name; std::array<float, 4> v; std::shared_ptr<ShaderRecipe> recipe; bool effect; std::array<double, 4> want; };
    const Case cases[] = {
        {"difcol", {0.2f, 0.4f, 0.6f, 0.0f}, none, false, {0.2, 0.4, 0.6, 1}},
        {"dcolor", {0.0f, 0.63f, 1.0f, 1.0f}, none, false, {0, 0.63, 1, 1}},
        {"modxcol", {0.5f, 0.5f, 0.5f, 0.0f}, none, true, {0.5, 0.5, 0.5, 1}},
        {"watcol", {0.3f, 0.7f, 0.4f, 0.1f}, none, true, {0.3, 0.7, 0.4, 0.1}},
        {"ghotint", {0, 0, 0, 0}, none, true, {0, 0, 0, 0}},
        {"ghotint", {0.5f, 1, 1, 0}, none, true, {0.5, 1, 1, 1}},   // its w is no opacity (AMAT 16068)
        {"speccp", {0.5f, 0.5f, 0.5f, 32}, none, false, {1, 1, 1, 1}},
        {"opacity", {0, 0, 0, 0}, none, false, {1, 1, 1, 0}},   // AMAT 1465535, no shader read
        {"diffade", {9, 0, 0, 0}, none, true, {1, 1, 1, 1}},
        {"fadedif", {0.5f, 0.5f, 0.5f, 0.5f}, read("fadedif", {"discard", "opacity"}), true, {1, 1, 1, 0.5}},
        {"fadedif", {0.5f, 0, 0, 0}, read("fadedif", {"emission"}), true, {0.5, 0.5, 0.5, 1}},
        {"fadedif", {0, 0, 0, 0}, read("fadedif", {"emission"}), true, {0, 0, 0, 0}},
        {"diffade", {0.2f, 0, 0, 0}, read("diffade", {"emission", "opacity"}), true, {1, 1, 1, 0.2}},
        {"diffade", {0.2f, 0, 0, 0}, read("other", {"opacity"}), true, {1, 1, 1, 1}},      // not used
        {"diffade", {0.2f, 0, 0, 0}, read("diffade", {"emission"}), false, {1, 1, 1, 1}},  // a solid
    };
    ModelPreview model = glow_quad();
    const ModelMaterialCPU base = model.materials[0];
    model.materials.clear();
    for (const Case& c : cases) {
        ModelMaterialCPU m = base;
        m.index = static_cast<uint32_t>(model.materials.size());
        const auto t = lone_constant_tint(c.name, c.v.data(), c.recipe.get(), c.effect);
        std::copy_n(t.begin(), 4, m.tint);
        model.materials.push_back(std::move(m));
    }
    fs::path dir = fresh_dir("lone_constant");
    fs::create_directories(dir);
    CHECK(export_model_gltf(model, (dir / "a.glb").string()).ok);
    const json g = glb_json(dir / "a.glb");
    CHECK_EQ(g["materials"].size(), std::size(cases));
    for (size_t i = 0; i < std::size(cases); ++i)
        for (size_t k = 0; k < 4; ++k)
            CHECK_NEAR(g["materials"][i]["pbrMetallicRoughness"]["baseColorFactor"][k].get<double>(), cases[i].want[k], 1e-5);
}

// A fade below 1 needs BLEND: MASK cuts a faint decal away and OPAQUE ignores the alpha. Another
// lone constant with an alpha (`watcol`) leaves the mode alone.
CM_TEST(vrchat, gltf_faded_material_is_blended) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU decal = model.materials[0];
    model.textures[static_cast<size_t>(decal.diffuseTex)].hasCutout = true;
    decal.hasRenderState = true;
    decal.renderState = 0x6565000;  // SrcAlpha / InvSrcAlpha
    decal.shaderDiscards = true;
    decal.isEffect = true;
    decal.namedConstantVectors = {{"fadedif", {0.4f, 0, 0, 0}}};
    decal.tint[3] = 0.4f;
    ModelMaterialCPU hidden = model.materials[0];
    hidden.hasRenderState = false;
    hidden.isEffect = false;
    hidden.namedConstantVectors = {{"opacity", {0, 0, 0, 0}}};
    hidden.tint[3] = 0.0f;
    ModelMaterialCPU full = hidden;
    full.namedConstantVectors[0].second[0] = 1.0f;
    full.tint[3] = 1.0f;
    ModelMaterialCPU water = hidden;
    water.namedConstantVectors = {{"watcol", {1, 1, 1, 0.1f}}};
    water.tint[3] = 0.1f;
    model.materials = {decal, hidden, full, water};
    for (size_t i = 0; i < model.materials.size(); ++i) model.materials[i].index = static_cast<uint32_t>(i);
    fs::path dir = fresh_dir("faded");
    fs::create_directories(dir);
    CHECK(export_model_gltf(model, (dir / "a.glb").string()).ok);
    const json g = glb_json(dir / "a.glb");
    const char* want[] = {"BLEND", "BLEND", "MASK", "MASK"};
    const double alpha[] = {0.4, 0.0, 1.0, 0.1};
    for (size_t i = 0; i < 4; ++i) {
        CHECK(g["materials"][i]["alphaMode"] == want[i]);
        CHECK_NEAR(g["materials"][i]["pbrMetallicRoughness"]["baseColorFactor"][3].get<double>(), alpha[i], 1e-5);
    }
}

CM_TEST(vrchat, gltf_alpha_mode_from_profile) {
    ModelPreview model = glow_quad();
    model.textures[static_cast<size_t>(model.materials[0].diffuseTex)].hasCutout = true;
    fs::path dir = fresh_dir("alpha");
    fs::create_directories(dir);
    CHECK(export_model_gltf(model, (dir / "a.glb").string()).ok);
    json g = glb_json(dir / "a.glb");
    const json& wm = g["materials"][0];
    CHECK(wm["alphaMode"] == "MASK");
    CHECK_NEAR(wm["alphaCutoff"].get<double>(), 0.25, 1e-9);
    // The packed map rides as metallicRoughness (G = 1 - smooth, B = metal).
    CHECK(wm["pbrMetallicRoughness"].contains("metallicRoughnessTexture"));

    model.materials[0].materialFile = 999999999;  // default profile: never clips
    CHECK(export_model_gltf(model, (dir / "b.glb").string()).ok);
    json h = glb_json(dir / "b.glb");
    CHECK(h["materials"][0].value("alphaMode", std::string("OPAQUE")) == "OPAQUE");
    CHECK_FALSE(h["materials"][0].contains("alphaCutoff"));
}

CM_TEST(vrchat, gltf_blended_paint_is_not_a_cutout) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU& mat = model.materials[0];
    ModelTextureCPU& t = model.textures[static_cast<size_t>(mat.diffuseTex)];
    t.fileId = 996366;
    t.hasCutout = true;
    mat.materialFile = 188773;
    mat.hasRenderState = true;
    mat.renderState = 0x10006565000;   // SrcAlpha / InvSrcAlpha
    mat.textureFileIds = {996366};
    fs::path dir = fresh_dir("alpha_paint");
    fs::create_directories(dir);
    CHECK(export_model_gltf(model, (dir / "a.glb").string()).ok);   // no recipe: nothing proves it
    CHECK(glb_json(dir / "a.glb")["materials"][0]["alphaMode"] == "MASK");
    mat.recipe = paint_recipe();
    CHECK(export_model_gltf(model, (dir / "b.glb").string()).ok);
    const json g = glb_json(dir / "b.glb");
    CHECK(g["materials"][0]["alphaMode"] == "BLEND");
    CHECK_FALSE(g["materials"][0].contains("alphaCutoff"));
    const size_t tex = g["materials"][0]["pbrMetallicRoughness"]["baseColorTexture"]["index"].get<size_t>();
    const size_t img = g["textures"][tex]["source"].get<size_t>();
    CHECK(g["images"][img].value("name", std::string()).find("_opacity") != std::string::npos);
    // Unity's Standard fallback blends only what says so: hair and leaves write depth and stay cut.
    CHECK(write_vrchat_folder(model, (dir / "p").string(), "Paint", 1).ok);
    CHECK(read_json(dir / "p" / "materials.json")["materials"][0]["thinPaint"] == true);
    mat.recipe = nullptr;
    CHECK(write_vrchat_folder(model, (dir / "h").string(), "Hair", 1).ok);
    CHECK(read_json(dir / "h" / "materials.json")["materials"][0]["thinPaint"] == false);
}

CM_TEST(vrchat, gltf_alpha_mask_kept_for_baked_textures_without_game_shader) {
    // Character pieces, map props and baked atlases carry no game shader: their
    // diffuse alpha is real coverage (hair cards, foliage), so the texture's own
    // hasCutout still makes the .glb material MASK, as before the profiles.
    ModelPreview model = glow_quad();
    model.materials[0].hasRenderState = false;
    model.materials[0].materialFile = 0;
    model.textures[static_cast<size_t>(model.materials[0].diffuseTex)].hasCutout = true;
    fs::path dir = fresh_dir("alpha_legacy");
    fs::create_directories(dir);
    CHECK(export_model_gltf(model, (dir / "a.glb").string()).ok);
    json g = glb_json(dir / "a.glb");
    CHECK(g["materials"][0]["alphaMode"] == "MASK");
    CHECK_NEAR(g["materials"][0]["alphaCutoff"].get<double>(), 0.25, 1e-9);
    // Their alpha is not shine either: no packed map, the glb stays matte.
    CHECK_FALSE(g["materials"][0]["pbrMetallicRoughness"].contains("metallicRoughnessTexture"));

    model.textures[static_cast<size_t>(model.materials[0].diffuseTex)].hasCutout = false;
    CHECK(export_model_gltf(model, (dir / "b.glb").string()).ok);
    CHECK(glb_json(dir / "b.glb")["materials"][0]["alphaMode"] == "OPAQUE");

    // An effect with a cutout (e.g. a map-path DXT1a flagged as effect): MASK
    // still wins over BLEND, as before the profiles.
    model.materials[0].isEffect = true;
    model.textures[static_cast<size_t>(model.materials[0].diffuseTex)].hasCutout = true;
    CHECK(export_model_gltf(model, (dir / "c.glb").string()).ok);
    json c = glb_json(dir / "c.glb");
    CHECK(c["materials"][0]["alphaMode"] == "MASK");
    CHECK_NEAR(c["materials"][0]["alphaCutoff"].get<double>(), 0.25, 1e-9);
    model.textures[static_cast<size_t>(model.materials[0].diffuseTex)].hasCutout = false;
    CHECK(export_model_gltf(model, (dir / "d.glb").string()).ok);
    CHECK(glb_json(dir / "d.glb")["materials"][0]["alphaMode"] == "BLEND");
}

// 2026-11-02: materials.json follows the glTF there: a baked character atlas whose alpha cuts is Cutout, not
// Opaque (the Mad Prince's hair strands drew as solid cards in Unity).
CM_TEST(vrchat, materials_json_cutout_for_baked_textures_without_game_shader) {
    ModelPreview model = glow_quad();
    model.materials[0].hasRenderState = false;
    model.materials[0].materialFile = 0;
    model.materials[0].isEffect = false;
    model.textures[static_cast<size_t>(model.materials[0].diffuseTex)].hasCutout = true;
    fs::path dir = fresh_dir("atlas_cutout");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Npc", 0);
    CHECK(r.ok);
    CHECK(read_json(dir / "materials.json")["materials"][0]["preset"] == "Cutout");
    CHECK(any_of_warnings(r.warnings, "diffuse alpha kept as coverage"));   // the BaseColor keeps its alpha
    model.textures[static_cast<size_t>(model.materials[0].diffuseTex)].hasCutout = false;
    fs::path dir2 = fresh_dir("atlas_opaque");
    CHECK(write_vrchat_folder(model, dir2.string(), "Npc", 0).ok);
    CHECK(read_json(dir2 / "materials.json")["materials"][0]["preset"] == "Opaque");
}

CM_TEST(vrchat, materials_json_decal_entry) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU prop = mat_with_file(60027);  // prop-decal
    prop.index = 1;
    prop.materialName = "Wall";
    prop.hasRenderState = true;
    prop.renderState = 0;
    prop.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, prop, "decal", add_tex(model, decal_strip({0, 64, 128, 255}, 7001)), 1);
    model.materials.push_back(prop);
    model.meshes.push_back(quad_mesh(1));
    ModelMaterialCPU metal = mat_with_file(19910);  // decalmask on another UV
    metal.index = 2;
    metal.materialName = "Metal";
    metal.hasRenderState = true;
    metal.diffuseTex = prop.diffuseTex;
    add_layer(model, metal, "decal", add_tex(model, decal_strip({255, 255}, 7005)), 1);
    add_layer(model, metal, "decalmask",
              add_tex(model, tex_from(2, 1, {{40, 0, 0, 255}, {200, 0, 0, 255}}, 7006)), 2);
    model.materials.push_back(metal);
    model.meshes.push_back(quad_mesh(2));

    fs::path dir = fresh_dir("decal");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Prop", 1);
    CHECK(r.ok);
    CHECK(fs::exists(dir / "Textures" / "Wall - Decal.png"));
    json doc = read_json(dir / "materials.json");
    const json& wall = *material_named(doc, "Wall");
    CHECK(wall["maps"].contains("decal"));
    json decal = wall["maps"].value("decal", json());
    if (!decal.is_object()) decal = json::object();
    CHECK_FALSE(decal.empty());
    CHECK(decal.value("file", json()) == "Textures/Wall - Decal.png");
    CHECK(decal.value("uv", json()) == 1);
    CHECK(decal.value("fileId", json()) == 7001);
    CHECK(decal.value("source", json()) == "decal saturate(2a)");
    CHECK(decal.value("mode", json()) == "decal-over-diffuse");
    for (const json& x : wall["maps"]["extras"]) CHECK(x["role"] != "decal");
    CHECK(wall["maps"].value("decalMask", json(1)).is_null());
    const json& blade = *material_named(doc, "Blade");
    CHECK(blade["maps"].contains("decal"));
    CHECK(blade["maps"].value("decal", json(1)).is_null());
    CHECK_NEAR(blade["emission"]["strength"].get<double>(), 1.0, 1e-9);

    CHECK(fs::exists(dir / "Textures" / "Metal - DecalMask.png"));
    const json& mt = *material_named(doc, "Metal");
    json dm = mt["maps"].value("decalMask", json());
    if (!dm.is_object()) dm = json::object();
    CHECK(dm.value("file", json()) == "Textures/Metal - DecalMask.png");
    CHECK(dm.value("uv", json()) == 2);
    CHECK(dm.value("fileId", json()) == 7006);
    CHECK(dm.value("channel", json()) == "R");
    CHECK(dm.value("source", json()) == "decalmask.R");
    for (const json& x : mt["maps"]["extras"]) CHECK(x["role"] != "decalmask");
}

// ------------------------------------------------------------- cutout layers --
// docs/research/gw2-material-channels.md 8.2 (511663) and 8.3 "cutout + mod" (53858):
// the clip is on a `cutout` layer on its own UV, so it ships as maps.alphaMask.

CM_TEST(vrchat, cutout_layer_becomes_alpha_mask) {
    const ShaderProfile& p = profile_for(mat_with_file(511663), 0);
    CHECK(p.name == "weapon-cutout-glow");
    CHECK(p.cutoutRole == "cutout");
    CHECK(p.cutoutChannels == CutoutChannels::RxA);
    CHECK(alpha_tested(p));
    CHECK(decode_blend(0, true, false, alpha_tested(p)).preset == BlendPreset::Cutout);

    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(511663);
    mat.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 164}, 1000));
    add_layer(model, mat, "cutout",
              add_tex(model, tex_from(4, 1, {{255, 0, 0, 255}, {255, 0, 0, 128},
                                             {128, 0, 0, 128}, {0, 0, 0, 255}}, 8001)),
              1);
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.alphaMask.present);
    CHECK_EQ(m.alphaMask.uv, 1);
    CHECK_EQ(m.alphaMask.fileId, 8001u);
    CHECK(m.alphaMask.source == "cutout.R x cutout.A");
    CHECK_NEAR(m.alphaMaskCutoff, 0.5f, 1e-6);
    const int want[4] = {255, 128, 64, 0};
    for (int i = 0; i < 4; ++i) {
        CHECK_NEAR(px(m.alphaMask.tex, i, 0), want[i], 1);
        CHECK_EQ(px(m.alphaMask.tex, i, 1), px(m.alphaMask.tex, i, 0));
        CHECK_EQ(px(m.alphaMask.tex, i, 2), px(m.alphaMask.tex, i, 0));
        CHECK_EQ(px(m.alphaMask.tex, i, 3), 255);
    }
    CHECK_FALSE(has_extra(m, "cutout"));
    // The diffuse alpha is shine only: no holes in BaseColor; the glow is still mapped.
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(m.baseColor.tex, i, 3), 255);
    CHECK(m.emissionMap.present);
    CHECK(m.smoothSource == "diffuseAlpha");
    CHECK_FALSE(any_warning(m, "never cuts at rest"));

    // Every texel >= 0.5 (3123167): a dissolve, said once, naming cutfade.
    ModelMaterialCPU rest = mat_with_file(511663);
    rest.diffuseTex = mat.diffuseTex;
    rest.namedConstants = {{"cutfade", 1.0f}};
    add_layer(model, rest, "cutout",
              add_tex(model, tex_from(2, 1, {{255, 0, 0, 255}, {200, 0, 0, 200}}, 8002)), 1);
    MaterialMaps r = build(model, rest, BlendPreset::Cutout);
    CHECK(r.alphaMask.present);
    CHECK_EQ(count_warnings(r, "never cuts at rest"), size_t{1});
    CHECK(any_warning(r, "cutfade"));
}

CM_TEST(vrchat, cutout_layer_with_diffuse_holes) {
    const ShaderProfile& p = profile_for(mat_with_file(53858), 0);
    CHECK(p.supported);
    CHECK(p.clips);
    CHECK(p.diffuseAlpha == AlphaUse::HolesAndShine);
    CHECK(p.cutoutRole == "cutout");
    CHECK(p.cutoutChannels == CutoutChannels::R);

    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(53858);
    mat.diffuseTex = add_tex(model, banded_diffuse());
    add_layer(model, mat, "cutout",
              add_tex(model, tex_from(2, 1, {{200, 10, 0, 40}, {50, 0, 0, 255}}, 8003)), 2);
    add_layer(model, mat, "mod", add_tex(model, solid(2, 2, {128, 128, 128, 255}, 8004)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    // BaseColor keeps the diffuse holes saturate(2a) < 0.5.
    const int wantA[4] = {0, 255, 255, 255};
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(m.baseColor.tex, i, 3), wantA[i]);
    CHECK(m.alphaMask.present);
    CHECK_EQ(m.alphaMask.uv, 2);
    CHECK(m.alphaMask.source == "cutout.R");
    CHECK_NEAR(m.alphaMaskCutoff, 0.5f, 1e-6);
    CHECK_EQ(px(m.alphaMask.tex, 0, 0), 200);  // R only, the alpha is ignored
    CHECK_EQ(px(m.alphaMask.tex, 1, 0), 50);
    CHECK_FALSE(has_extra(m, "cutout"));
    CHECK(has_extra(m, "mod"));
    CHECK(any_warning(m, "alphaMask (cutout.R) uses UV2"));
    // The game multiplies the two before one test: splitting them is an approximation.
    CHECK(any_warning(m, "cutout.R x saturate(2a)"));

    // Never cuts at rest, but 53858 (cutout.R, no cutfade) is no dissolve.
    ModelMaterialCPU rest = mat_with_file(53858);
    rest.diffuseTex = mat.diffuseTex;
    add_layer(model, rest, "cutout",
              add_tex(model, tex_from(2, 1, {{200, 0, 0, 40}, {150, 0, 0, 255}}, 8008)), 2);
    MaterialMaps r = build(model, rest, BlendPreset::Cutout);
    CHECK_EQ(count_warnings(r, "never cuts at rest"), size_t{1});
    CHECK_FALSE(any_warning(r, "dissolve"));
}

CM_TEST(vrchat, cutout_layer_missing_warns) {
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(511663);
    mat.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 164}, 1000));
    add_layer(model, mat, "glow", add_tex(model, solid(2, 2, {255, 64, 0, 255}, 2001)), 1);
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK_FALSE(m.alphaMask.present);
    CHECK_EQ(count_warnings(m, "no cutout layer: alpha mask not built"), size_t{1});
    CHECK(m.baseColor.present);
    CHECK(m.emissionMap.present);

    ModelMaterialCPU bad = mat;
    add_layer(model, bad, "cutout", -1, 1);  // failed to decode
    MaterialMaps b = build(model, bad, BlendPreset::Cutout);
    CHECK_FALSE(b.alphaMask.present);
    CHECK(any_warning(b, "cutout layer (fileId 4242) failed to decode"));
    CHECK(any_warning(b, "alpha mask not built"));
    CHECK_FALSE(has_extra(b, "cutout"));
    CHECK(b.baseColor.present);
    CHECK(b.emissionMap.present);
}

CM_TEST(vrchat, cutout_placeholder_is_constant) {
    ModelPreview model;
    const int diffuse = add_tex(model, solid(2, 2, {100, 100, 100, 164}, 1000));

    ModelMaterialCPU keep = mat_with_file(511663);
    keep.diffuseTex = diffuse;
    add_layer(model, keep, "cutout", add_tex(model, solid(4, 4, {255, 0, 0, 200}, 8005)), 1);
    MaterialMaps k = build(model, keep, BlendPreset::Cutout);
    CHECK_FALSE(k.alphaMask.present);
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(k.baseColor.tex, i, 3), 255);
    CHECK_FALSE(any_warning(k, "whole material"));
    CHECK_FALSE(any_warning(k, "alpha mask not built"));

    ModelMaterialCPU cut = mat_with_file(511663);
    cut.diffuseTex = diffuse;
    add_layer(model, cut, "cutout", add_tex(model, solid(4, 4, {100, 0, 0, 255}, 8006)), 1);
    MaterialMaps c = build(model, cut, BlendPreset::Cutout);
    CHECK_FALSE(c.alphaMask.present);
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(c.baseColor.tex, i, 3), 0);
    CHECK_EQ(count_warnings(c, "cuts the whole material"), size_t{1});
    CHECK(any_warning(c, "BaseColor alpha 0"));
    CHECK_FALSE(has_extra(c, "cutout"));

    // No BaseColor: the warning must not claim its alpha was zeroed.
    ModelMaterialCPU bare = mat_with_file(511663);
    add_layer(model, bare, "cutout", add_tex(model, solid(4, 4, {100, 0, 0, 255}, 8009)), 1);
    MaterialMaps b = build(model, bare, BlendPreset::Cutout);
    CHECK_FALSE(b.baseColor.present);
    CHECK_EQ(count_warnings(b, "cuts the whole material"), size_t{1});
    CHECK_FALSE(any_warning(b, "BaseColor alpha 0"));
}

CM_TEST(vrchat, cutout_placeholder_leaves_alpha_mask_to_opacity) {
    // A placeholder cutout >= 0.5 writes no alphaMask: the opacity layer gets the slot
    // and nothing says it was taken.
    ShaderProfile p;
    p.name = "test-both";
    p.diffuseAlpha = AlphaUse::Opacity;
    p.cutoutRole = "cutout";
    p.opacityRole = "mask";
    p.opacityChannel = Channel::R;
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(1);
    mat.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 255}, 1000));
    add_layer(model, mat, "cutout", add_tex(model, solid(4, 4, {255, 0, 0, 255}, 8010)), 1);
    add_layer(model, mat, "mask",
              add_tex(model, tex_from(2, 1, {{50, 0, 0, 255}, {90, 0, 0, 255}}, 9001)), 2);
    MaterialMaps m = build_material_maps(model, mat, blend_of(BlendPreset::Cutout), p);
    CHECK(m.alphaMask.present);
    CHECK(m.alphaMask.source == "mask.R");
    CHECK(m.alphaMaskCutoff < 0.0f);
    CHECK_FALSE(any_warning(m, "taken by the cutout"));
    CHECK_FALSE(has_extra(m, "mask"));
}

CM_TEST(vrchat, materials_json_alpha_mask_entry) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU hammer = mat_with_file(511663);
    hammer.index = 1;
    hammer.materialName = "Hammer";
    hammer.hasRenderState = true;
    hammer.renderState = 0;
    hammer.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 164}, 1000));
    add_layer(model, hammer, "cutout",
              add_tex(model, tex_from(2, 1, {{255, 0, 0, 255}, {40, 0, 0, 255}}, 8007)), 1);
    model.materials.push_back(hammer);
    model.meshes.push_back(quad_mesh(1));

    fs::path dir = fresh_dir("alphamask");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Hammer", 1);
    CHECK(r.ok);
    CHECK(fs::exists(dir / "Textures" / "Hammer - AlphaMask.png"));
    json doc = read_json(dir / "materials.json");
    const json& h = *material_named(doc, "Hammer");
    CHECK(h["preset"] == "Cutout");
    // 511663 discards on the cutout layer only (cutoff 0.5 in the alphaMask): the
    // BaseColor's 0.25 was never disassembled for it.
    CHECK(h["alphaCutoffIsDefault"] == true);
    json am = h["maps"].value("alphaMask", json());
    if (!am.is_object()) am = json::object();
    CHECK(am.value("file", json()) == "Textures/Hammer - AlphaMask.png");
    CHECK(am.value("uv", json()) == 1);
    CHECK(am.value("fileId", json()) == 8007);
    CHECK(am.value("source", json()) == "cutout.R x cutout.A");
    CHECK_NEAR(am.value("cutoff", json(-9.0)).get<double>(), 0.5, 1e-6);
    for (const json& x : h["maps"]["extras"]) CHECK(x["role"] != "cutout");
    const json& blade = *material_named(doc, "Blade");
    CHECK(blade["alphaCutoffIsDefault"] == false);  // 561567 clips on its diffuse alpha
    CHECK(blade["maps"].contains("alphaMask"));
    CHECK(blade["maps"].value("alphaMask", json(1)).is_null());
    // The .glb keeps the BaseColor alpha test: MASK.
    json g = glb_json(dir / "Hammer.glb");
    CHECK(g["materials"][1]["alphaMode"] == "MASK");
}

// ------------------------------------------------- base colour / opacity layers --
// docs/research/gw2-material-channels.md 8.2 (842652, Astralaria): the colour is the
// `parallax` layer (UV0); castlemist's "diffuse" (UV3) is a UV-offset map; opacity =
// parallax.A x mask.R (mask on UV1) x diffade; unlit.

namespace {

const MaterialMaps::Extra* extra_named(const MaterialMaps& m, const char* role) {
    for (const auto& x : m.extras)
        if (x.role == role) return &x;
    return nullptr;
}

/// An 842652 material: diffuse (UV-offset map) on UV3, parallax colour on UV0,
/// mask on UV1, mskptrb (the diffuse file again) on UV2.
ModelMaterialCPU parallax_mat(ModelPreview& model, bool withParallax = true,
                              bool withMask = true) {
    ModelMaterialCPU mat = mat_with_file(842652);
    mat.diffuseTex = add_tex(model, solid(2, 2, {128, 128, 0, 255}, 57890));
    mat.diffuseUv = 3;
    if (withParallax)
        add_layer(model, mat, "parallax",
                  add_tex(model, tex_from(2, 2, {{10, 20, 30, 255}, {40, 50, 60, 128},
                                                 {70, 80, 90, 0}, {200, 210, 220, 255}},
                                          842653)),
                  0);
    if (withMask)
        add_layer(model, mat, "mask",
                  add_tex(model, tex_from(2, 1, {{0, 9, 9, 9}, {200, 9, 9, 9}}, 9001)), 1);
    add_layer(model, mat, "mskptrb", mat.diffuseTex, 2);
    return mat;
}

}  // namespace

CM_TEST(vrchat, base_color_from_named_role) {
    const ShaderProfile& p = profile_for(mat_with_file(842652), 0);
    CHECK(p.name == "fx-parallax-layer");
    CHECK(p.supported);
    CHECK_FALSE(alpha_tested(p));
    CHECK(p.diffuseAlpha == AlphaUse::Opacity);
    CHECK(p.baseColorRole == "parallax");
    CHECK(p.diffuseUse == "uv-offset");
    CHECK(p.opacityRole == "mask");
    CHECK(p.opacityChannel == Channel::R);
    CHECK(p.unlit);
    // Every other profile keeps the diffuse as colour and has no opacity layer.
    CHECK(profile_for(mat_with_file(561567), 0).baseColorRole.empty());
    CHECK(profile_for(mat_with_file(561567), 0).opacityRole.empty());
    CHECK_FALSE(profile_for(mat_with_file(561567), 0).unlit);

    ModelPreview model;
    ModelMaterialCPU mat = parallax_mat(model);
    MaterialMaps m = build(model, mat, BlendPreset::Fade);
    CHECK(m.baseColor.present);
    CHECK_EQ(m.baseColor.uv, 0);
    CHECK_EQ(m.baseColor.fileId, 842653u);
    CHECK(m.baseColor.source == "parallax");
    CHECK_EQ(m.baseColor.tex.width, 2);
    CHECK_EQ(px(m.baseColor.tex, 1, 0), 40);
    CHECK_EQ(px(m.baseColor.tex, 3, 2), 220);
    CHECK_FALSE(has_extra(m, "parallax"));
    // The castlemist "diffuse" goes out raw as a UV-offset extra on its own UV.
    const MaterialMaps::Extra* d = extra_named(m, "diffuse");
    CHECK(d != nullptr);
    if (d) {
        CHECK(d->use == "uv-offset");
        CHECK_EQ(d->slot.uv, 3);
        CHECK_EQ(d->slot.fileId, 57890u);
    }
    CHECK_FALSE(m.packed.present);  // no shine: the diffuse alpha is not read
    CHECK(any_warning(m, "uv-offset"));
    CHECK(any_warning(m, "pardist"));
    CHECK(any_warning(m, "unlit"));
    CHECK_FALSE(any_warning(m, "no diffuse texture"));
}

CM_TEST(vrchat, opacity_layer_becomes_alpha_mask) {
    ModelPreview model;
    ModelMaterialCPU mat = parallax_mat(model);
    mat.namedConstants = {{"cutptrb", 0.05f}, {"diffade", 1.0f}};
    MaterialMaps m = build(model, mat, BlendPreset::Fade);
    CHECK(m.alphaMask.present);
    CHECK_EQ(m.alphaMask.uv, 1);
    CHECK_EQ(m.alphaMask.fileId, 9001u);
    CHECK(m.alphaMask.source == "mask.R");
    CHECK(m.alphaMaskCutoff < 0.0f);  // opacity, not a cutoff
    CHECK_EQ(px(m.alphaMask.tex, 0, 0), 0);
    CHECK_EQ(px(m.alphaMask.tex, 1, 0), 200);
    CHECK_EQ(px(m.alphaMask.tex, 1, 1), 200);
    CHECK_EQ(px(m.alphaMask.tex, 1, 3), 255);
    CHECK_FALSE(has_extra(m, "mask"));
    // BaseColor A = parallax.A (the mask multiplies it in the shader).
    const int wantA[4] = {255, 128, 0, 255};
    for (int i = 0; i < 4; ++i) CHECK_EQ(px(m.baseColor.tex, i, 3), wantA[i]);
    CHECK(any_warning(m, "cutptrb"));
    CHECK_FALSE(any_warning(m, "diffade"));  // 1.0: nothing lost

    ModelMaterialCPU fade = parallax_mat(model);
    fade.namedConstants = {{"diffade", 0.5f}};
    CHECK(any_warning(build(model, fade, BlendPreset::Fade), "diffade"));
}

CM_TEST(vrchat, cutout_and_opacity_both_warn) {
    ShaderProfile p;
    p.name = "test-both";
    p.diffuseAlpha = AlphaUse::Opacity;
    p.cutoutRole = "cutout";
    p.cutoutChannels = CutoutChannels::R;
    p.opacityRole = "mask";
    p.opacityChannel = Channel::R;

    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(1);
    mat.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 255}, 1000));
    add_layer(model, mat, "cutout",
              add_tex(model, tex_from(2, 1, {{255, 0, 0, 255}, {0, 0, 0, 255}}, 8001)), 1);
    add_layer(model, mat, "mask",
              add_tex(model, tex_from(2, 1, {{50, 0, 0, 255}, {90, 0, 0, 255}}, 9001)), 2);
    MaterialMaps m = build_material_maps(model, mat, blend_of(BlendPreset::Cutout), p);
    CHECK(m.alphaMask.present);
    CHECK(m.alphaMask.source == "cutout.R");
    CHECK_NEAR(m.alphaMaskCutoff, 0.5f, 1e-6);
    CHECK_EQ(count_warnings(m, "opacity (mask.R) not mapped"), size_t{1});
    CHECK(any_warning(m, "taken by the cutout layer"));
    CHECK(has_extra(m, "mask"));  // the loser still ships raw
    CHECK_FALSE(has_extra(m, "cutout"));
}

CM_TEST(vrchat, parallax_and_opacity_layers_missing_or_placeholder) {
    ModelPreview model;
    // No parallax layer: no BaseColor (the diffuse is not colour), the rest exports.
    ModelMaterialCPU noColour = parallax_mat(model, false, true);
    MaterialMaps a = build(model, noColour, BlendPreset::Fade);
    CHECK_FALSE(a.baseColor.present);
    CHECK_EQ(count_warnings(a, "no parallax layer: BaseColor left out"), size_t{1});
    CHECK(a.alphaMask.present);
    CHECK(has_extra(a, "diffuse"));

    // Parallax failed to decode: said by resolve, plus what is lost.
    ModelMaterialCPU badColour = parallax_mat(model, false, true);
    add_layer(model, badColour, "parallax", -1, 0);
    MaterialMaps b = build(model, badColour, BlendPreset::Fade);
    CHECK_FALSE(b.baseColor.present);
    CHECK(any_warning(b, "parallax layer (fileId 4242) failed to decode"));
    CHECK(any_warning(b, "BaseColor left out"));
    CHECK(b.alphaMask.present);

    // No mask layer: no alphaMask, said once; BaseColor stays.
    ModelMaterialCPU noMask = parallax_mat(model, true, false);
    MaterialMaps c = build(model, noMask, BlendPreset::Fade);
    CHECK(c.baseColor.present);
    CHECK_FALSE(c.alphaMask.present);
    CHECK_EQ(count_warnings(c, "no mask layer: opacity (mask.R) not built"), size_t{1});

    // A placeholder mask is a constant: multiplied into BaseColor A, no map.
    ModelMaterialCPU flatMask = parallax_mat(model, true, false);
    add_layer(model, flatMask, "mask", add_tex(model, solid(4, 4, {128, 0, 0, 255}, 9002)), 1);
    MaterialMaps d = build(model, flatMask, BlendPreset::Fade);
    CHECK_FALSE(d.alphaMask.present);
    CHECK_FALSE(has_extra(d, "mask"));
    const int wantA[4] = {128, 64, 0, 128};
    for (int i = 0; i < 4; ++i) CHECK_NEAR(px(d.baseColor.tex, i, 3), wantA[i], 1);
    CHECK(any_warning(d, "multiplied into the BaseColor alpha"));

    // A placeholder parallax is a constant: no BaseColor map, the value is named.
    ModelMaterialCPU flatColour = parallax_mat(model, false, true);
    add_layer(model, flatColour, "parallax",
              add_tex(model, solid(4, 4, {10, 20, 30, 255}, 842654)), 0);
    MaterialMaps e = build(model, flatColour, BlendPreset::Fade);
    CHECK_FALSE(e.baseColor.present);
    CHECK_FALSE(has_extra(e, "parallax"));
    CHECK(any_warning(e, "BaseColor is the parallax constant (10, 20, 30, 255)"));
    CHECK(e.alphaMask.present);
}

CM_TEST(vrchat, materials_json_opacity_mask_and_glb_base_color) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU axe = parallax_mat(model);
    axe.index = 1;
    axe.materialName = "Axe";
    axe.hasRenderState = true;
    axe.renderState = 0x6565000;  // SrcA/InvSrcA
    model.materials.push_back(axe);
    model.meshes.push_back(quad_mesh(1));

    fs::path dir = fresh_dir("opacitymask");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Axe", 1);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    const json& a = *material_named(doc, "Axe");
    CHECK(a["profile"] == "fx-parallax-layer");
    CHECK(a["preset"] == "Fade");
    json bc = a["maps"].value("baseColor", json());
    if (!bc.is_object()) bc = json::object();
    CHECK(bc.value("source", json()) == "parallax");
    CHECK(bc.value("uv", json()) == 0);
    json am = a["maps"].value("alphaMask", json());
    if (!am.is_object()) am = json::object();
    CHECK(am.value("source", json()) == "mask.R");
    CHECK(am.value("uv", json()) == 1);
    CHECK(am.contains("cutoff"));
    CHECK(am.value("cutoff", json(1)).is_null());  // opacity: no cutoff
    bool offset = false;
    for (const json& x : a["maps"]["extras"])
        if (x["role"] == "diffuse" && x["use"] == "uv-offset" && x["uv"] == 3) offset = true;
    CHECK(offset);

    // The .glb's baseColorTexture is the parallax layer on UV0, not the UV3 diffuse.
    json g = glb_json(dir / "Axe.glb");
    const json& pbr = g["materials"][1]["pbrMetallicRoughness"];
    CHECK(pbr.contains("baseColorTexture"));
    CHECK(pbr.value("baseColorTexture", json::object()).value("index", -1) >= 0);
    CHECK_FALSE(pbr.value("baseColorTexture", json::object()).contains("texCoord"));
}

CM_TEST(vrchat, a_baked_material_shows_its_baked_picture) {
    // 842652 takes its colour from another layer. A bake folds the layers into one picture and
    // drops them: that picture is then the colour, or the material came out white.
    ModelPreview model = glow_quad();
    ModelMaterialCPU axe = parallax_mat(model);
    axe.index = 1;
    axe.extraTextures.clear();
    axe.diffuseTex = add_tex(model, solid(4, 4, {10, 20, 90, 255}, 0x80000001u));
    axe.diffuseUv = 0;
    axe.hasRenderState = true;
    axe.renderState = 0x10006565000;  // SrcA/InvSrcA, as Astralaria's stars
    model.materials.push_back(axe);
    model.meshes.push_back(quad_mesh(1));
    const fs::path path = fresh_dir("bakedlayer") / "axe.glb";
    CHECK(export_model_gltf(model, path.string()).ok);
    const json g = glb_json(path);
    CHECK(g["materials"][1]["pbrMetallicRoughness"].contains("baseColorTexture"));
    CHECK(g["materials"][1]["alphaMode"] == "BLEND");  // a clear picture is clear, not black
}

CM_TEST(vrchat, glb_effect_emissive_bakes_colour_layer) {
    // An effect material whose colour is the parallax layer: the .glb's glow bake comes
    // from that layer on its own UV, never from the UV-offset "diffuse" (57890).
    ModelPreview model = glow_quad();
    ModelMaterialCPU axe = parallax_mat(model);
    for (auto& x : axe.extraTextures)
        if (x.role == "parallax") x.uvIndex = 1;
    axe.index = 1;
    axe.materialName = "Axe";
    axe.isEffect = true;
    axe.hasRenderState = true;
    axe.renderState = 0x6565000;
    model.materials.push_back(axe);
    model.meshes.push_back(quad_mesh(1));

    fs::path dir = fresh_dir("effectemissive");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Axe", 1);
    CHECK(r.ok);
    json g = glb_json(dir / "Axe.glb");
    const json& mat = g["materials"][1];
    CHECK(mat.contains("emissiveTexture"));
    const json em = mat.value("emissiveTexture", json::object());
    CHECK(em.value("texCoord", 0) == 1);
    const int tex = em.value("index", -1);
    CHECK(tex >= 0);
    if (tex >= 0) {
        const int img = g["textures"][static_cast<size_t>(tex)]["source"].get<int>();
        const std::string name = g["images"][static_cast<size_t>(img)].value("name", "");
        CHECK(name == "842653_emissive");
        CHECK(name != "57890_emissive");
    }

    // No colour layer: no bake from the UV-offset map either.
    ModelPreview bare = glow_quad();
    ModelMaterialCPU none = parallax_mat(bare, false, true);
    none.index = 1;
    none.materialName = "Axe";
    none.isEffect = true;
    none.hasRenderState = true;
    none.renderState = 0x6565000;
    bare.materials.push_back(none);
    bare.meshes.push_back(quad_mesh(1));
    fs::path dir2 = fresh_dir("effectemissive_none");
    CHECK(write_vrchat_folder(bare, dir2.string(), "Axe", 1).ok);
    json g2 = glb_json(dir2 / "Axe.glb");
    CHECK_FALSE(g2["materials"][1].contains("emissiveTexture"));
}

CM_TEST(vrchat, packed_follows_base_color_layer) {
    // With a baseColorRole, Packed takes the colour layer's UV and size, not the diffuse's.
    ShaderProfile p;
    p.name = "test-colour-role";
    p.diffuseAlpha = AlphaUse::Opacity;
    p.baseColorRole = "parallax";
    p.diffuseUse = "uv-offset";
    p.maskMetal = Channel::R;
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(1);
    mat.diffuseTex = add_tex(model, solid(2, 2, {128, 128, 0, 255}, 57890));
    mat.diffuseUv = 3;
    add_layer(model, mat, "parallax", add_tex(model, solid(8, 8, {10, 20, 30, 255}, 842653)), 0);
    add_layer(model, mat, "mask", add_tex(model, solid(2, 2, {200, 0, 0, 255}, 9001)), 0);
    MaterialMaps m = build_material_maps(model, mat, blend_of(BlendPreset::Fade), p);
    CHECK(m.packed.present);
    CHECK_EQ(m.packed.uv, 0);
    CHECK_EQ(m.packed.tex.width, 8);
    CHECK(m.metalSource == "mask.R");
    CHECK_FALSE(any_warning(m, "Packed follows"));  // mask and colour share UV0
}

CM_TEST(vrchat, profile_table_base_color_role_excludes_diffuse_alpha_readers) {
    // build_packed's ReflectionOnly shine and build_alpha_glow read the castlemist
    // diffuse; with a baseColorRole that is not colour, so no profile may combine them.
    for (uint32_t id : all_profile_amats()) {
        const ShaderProfile& p = profile_for(mat_with_file(id), 0);
        if (p.baseColorRole.empty()) continue;
        CHECK(p.diffuseAlpha != AlphaUse::OpacityAndGlow);
        CHECK(p.diffuseAlpha != AlphaUse::ReflectionOnly);
    }
}

CM_TEST(vrchat, mskptrb_hint_only_with_an_opacity_layer) {
    // A default-profile material (1195172 is not hand-read) keeps the raw use null.
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(1195172);
    mat.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 255}, 1000));
    add_layer(model, mat, "mskptrb", add_tex(model, solid(2, 2, {128, 128, 0, 255}, 57890)), 2);
    MaterialMaps m = build(model, mat, BlendPreset::Fade);
    const MaterialMaps::Extra* x = extra_named(m, "mskptrb");
    CHECK(x != nullptr);
    if (x) CHECK(x->use.empty());

    ModelMaterialCPU axe = parallax_mat(model);
    const MaterialMaps::Extra* y = extra_named(build(model, axe, BlendPreset::Fade), "mskptrb");
    CHECK(y != nullptr);
    if (y) CHECK(y->use == "uv-offset");
}

CM_TEST(vrchat, opacity_takes_alpha_mask_when_cutout_missing) {
    ShaderProfile p;
    p.name = "test-both";
    p.diffuseAlpha = AlphaUse::Opacity;
    p.cutoutRole = "cutout";
    p.opacityRole = "mask";
    p.opacityChannel = Channel::R;
    ModelPreview model;
    ModelMaterialCPU mat = mat_with_file(1);
    mat.diffuseTex = add_tex(model, solid(2, 2, {100, 100, 100, 255}, 1000));
    add_layer(model, mat, "mask",
              add_tex(model, tex_from(2, 1, {{50, 0, 0, 255}, {90, 0, 0, 255}}, 9001)), 2);
    MaterialMaps m = build_material_maps(model, mat, blend_of(BlendPreset::Cutout), p);
    CHECK(m.alphaMask.present);
    CHECK(m.alphaMask.source == "mask.R");
    CHECK(m.alphaMaskCutoff < 0.0f);
    CHECK_FALSE(any_warning(m, "taken by the cutout layer"));
    CHECK(any_warning(m, "no cutout layer"));

    ModelMaterialCPU bad = mat;
    add_layer(model, bad, "cutout", -1, 1);  // failed to decode
    MaterialMaps b = build_material_maps(model, bad, blend_of(BlendPreset::Cutout), p);
    CHECK(b.alphaMask.present);
    CHECK(b.alphaMask.source == "mask.R");
}

CM_TEST(vrchat, parallax_placeholder_wording) {
    ModelPreview model;
    // A placeholder diffuse is not exported: the warning must not say it is.
    ModelMaterialCPU flatDiffuse = parallax_mat(model);
    flatDiffuse.diffuseTex = add_tex(model, solid(4, 4, {128, 128, 0, 255}, 57891));
    MaterialMaps a = build(model, flatDiffuse, BlendPreset::Fade);
    CHECK_FALSE(has_extra(a, "diffuse"));
    CHECK(any_warning(a, "a placeholder, not exported"));
    CHECK_FALSE(any_warning(a, "exported raw as an extra"));

    // A placeholder mask with no BaseColor: nothing to multiply into.
    ModelMaterialCPU none = parallax_mat(model, false, false);
    add_layer(model, none, "mask", add_tex(model, solid(4, 4, {128, 0, 0, 255}, 9003)), 1);
    MaterialMaps b = build(model, none, BlendPreset::Fade);
    CHECK_FALSE(b.baseColor.present);
    CHECK_FALSE(any_warning(b, "multiplied into the BaseColor alpha"));
    CHECK(any_warning(b, "no BaseColor to multiply it into"));
}

// ------------------------------------------------------------------ rim ramp --
// Note 8.2 "1465623" (Astral Ribbons): glow = ramp(N.V, mask.R + voffset) x mask.R, a
// view-angle lookup. Described for the importer, never faked as emission.

namespace {

ModelMaterialCPU rim_mat(ModelPreview& model, bool withRamp = true) {
    ModelMaterialCPU mat = mat_with_file(1465623);
    mat.diffuseTex = add_tex(model, tex_from(2, 2, {{100, 100, 100, 200}, {100, 100, 100, 200},
                                                    {100, 100, 100, 200}, {100, 100, 100, 200}},
                                             1000));
    if (withRamp)
        add_layer(model, mat, "ramp",
                  add_tex(model, tex_from(4, 1, {{0, 0, 0, 255}, {40, 40, 80, 255},
                                                 {100, 100, 200, 255}, {200, 200, 254, 255}},
                                          80599)),
                  0);
    add_layer(model, mat, "mask", add_tex(model, solid(4, 4, {255, 0, 0, 255}, 1459277)), 0);
    return mat;
}

}  // namespace

CM_TEST(vrchat, rim_ramp_records_colour_and_mask) {
    const ShaderProfile& p = profile_for(mat_with_file(1465623), 0);
    CHECK(p.name == "weapon-rim-ramp");
    CHECK(p.clips);
    CHECK(p.rimRampRole == "ramp");
    CHECK(p.rimMaskChannel == Channel::R);
    CHECK(profile_for(mat_with_file(561567), 0).rimRampRole.empty());

    ModelPreview model;
    ModelMaterialCPU mat = rim_mat(model);
    mat.namedConstantVectors = {{"voffset", {0.25f, 0, 0, 0}}};
    MaterialMaps m = build(model, mat, BlendPreset::Cutout);
    CHECK(m.rim.present);
    CHECK_NEAR(m.rim.color[0], 150.0f / 255.0f, 1e-3);
    CHECK_NEAR(m.rim.color[1], 150.0f / 255.0f, 1e-3);
    CHECK_NEAR(m.rim.color[2], 227.0f / 255.0f, 1e-3);
    CHECK_FALSE(m.rim.mask.present);
    CHECK(m.rim.maskConstant.has_value());
    if (m.rim.maskConstant) CHECK_NEAR(*m.rim.maskConstant, 1.0f, 1e-6);
    CHECK(m.rim.maskSource == "mask.R");
    CHECK(m.rim.scroll.has_value());
    if (m.rim.scroll) CHECK_NEAR(*m.rim.scroll, 0.25f, 1e-6);
    CHECK(any_warning(m, "rim ramp is a view-angle lookup"));
    // The ramp ships raw with its use; it is not emission.
    const MaterialMaps::Extra* r = extra_named(m, "ramp");
    CHECK(r != nullptr);
    if (r) CHECK(r->use == "rim-ramp");
    CHECK_FALSE(m.emissionMap.present);
    CHECK_FALSE(m.emissionMask.present);
    CHECK_FALSE(m.emissionBaked.present);

    // No voffset: scroll null. A real mask: greyscale R map, not a constant.
    ModelMaterialCPU real = rim_mat(model);
    add_layer(model, real, "mask",
              add_tex(model, tex_from(2, 1, {{10, 0, 0, 255}, {200, 0, 0, 255}}, 1459278)), 0);
    real.extraTextures.erase(real.extraTextures.begin() + 1);  // drop the placeholder mask
    MaterialMaps n = build(model, real, BlendPreset::Cutout);
    CHECK(n.rim.present);
    CHECK_FALSE(n.rim.scroll.has_value());
    CHECK(n.rim.mask.present);
    CHECK_FALSE(n.rim.maskConstant.has_value());
    if (n.rim.mask.present) CHECK_EQ(px(n.rim.mask.tex, 1, 0), 200);
    CHECK_FALSE(n.emissionMask.present);

    // Other profiles never get a rim or the hint.
    ModelMaterialCPU other = mat_with_file(561567);
    other.diffuseTex = mat.diffuseTex;
    add_layer(model, other, "ramp", mat.extraTextures[0].texIndex, 0);
    MaterialMaps o = build(model, other, BlendPreset::Cutout);
    CHECK_FALSE(o.rim.present);
    const MaterialMaps::Extra* ox = extra_named(o, "ramp");
    CHECK(ox != nullptr);
    if (ox) CHECK(ox->use.empty());
}

CM_TEST(vrchat, rim_ramp_missing_warns) {
    ModelPreview model;
    ModelMaterialCPU none = rim_mat(model, false);
    MaterialMaps a = build(model, none, BlendPreset::Cutout);
    CHECK_FALSE(a.rim.present);
    CHECK(any_warning(a, "no ramp layer: rim not built"));
    CHECK(a.baseColor.present);

    ModelMaterialCPU bad = rim_mat(model, false);
    add_layer(model, bad, "ramp", -1, 0);
    MaterialMaps b = build(model, bad, BlendPreset::Cutout);
    CHECK_FALSE(b.rim.present);
    CHECK(any_warning(b, "ramp layer (fileId 4242) failed to decode"));
    CHECK(any_warning(b, "ramp layer failed to decode: rim not built"));
    CHECK(b.baseColor.present);
}

CM_TEST(vrchat, rim_warning_wording_and_mask_uv) {
    // No rimMaskChannel: the warning names no gate (no empty "x :").
    ShaderProfile p = profile_for(mat_with_file(1465623), 0);
    p.rimMaskChannel = Channel::None;
    ModelPreview model;
    ModelMaterialCPU mat = rim_mat(model);
    MaterialMaps m = build_material_maps(model, mat, blend_of(BlendPreset::Cutout), p);
    CHECK(m.rim.present);
    CHECK(any_warning(m, "ramp(N.V, voffset): described in materials.json"));
    CHECK_FALSE(any_warning(m, "x :"));
    CHECK_FALSE(any_warning(m, "(N.V,  +"));

    // A real rim mask on UV2 is checked like every other map.
    ModelMaterialCPU uv2 = rim_mat(model);
    uv2.extraTextures.pop_back();  // drop the placeholder mask
    add_layer(model, uv2, "mask",
              add_tex(model, tex_from(2, 1, {{10, 0, 0, 255}, {200, 0, 0, 255}}, 1459279)), 2);
    MaterialMaps n = build(model, uv2, BlendPreset::Cutout);
    CHECK(n.rim.mask.present);
    CHECK(any_warning(n, "rimMask (mask.R) uses UV2"));
}

CM_TEST(vrchat, rim_ramp_in_materials_json) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU rib = rim_mat(model);
    rib.index = 1;
    rib.materialName = "Ribbons";
    rib.namedConstantVectors = {{"voffset", {0.5f, 0, 0, 0}}};
    model.materials.push_back(rib);
    model.meshes.push_back(quad_mesh(1));

    fs::path dir = fresh_dir("rimramp");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Ribbons", 1);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    const json& m = *material_named(doc, "Ribbons");
    CHECK(m["profile"] == "weapon-rim-ramp");
    CHECK(m.contains("rim"));
    const json& rim = m["rim"];
    CHECK(rim.is_object());
    if (rim.is_object()) {
        CHECK(rim["color"].size() == 3);
        CHECK(rim["colorSpace"] == "sRGB");
        CHECK_NEAR(rim["scroll"].get<double>(), 0.5, 1e-6);
        CHECK(rim["mask"]["constant"].get<double>() == 1.0);
        CHECK(rim["mask"]["channel"] == "R");
        CHECK(rim["mask"]["file"].is_null());
    }
    bool ramp = false;
    for (const json& x : m["maps"]["extras"])
        if (x["role"] == "ramp" && x["use"] == "rim-ramp") ramp = true;
    CHECK(ramp);
    // Materials without a rim ramp carry rim: null.
    CHECK(material_named(doc, "Blade")->contains("rim"));
    CHECK((*material_named(doc, "Blade"))["rim"].is_null());
}

// ----------------------------------------------------------------- projector --
// Note 8.3 "prop-projector" (77238 family): moss/snow weighted by the world normal,
// w = smoothstep(prjfall.x, prjfall.y, f(N)) x saturate(2 * projector.a). Not a UV
// bake: the projector layer ships as its own map and the weight is described.

namespace {

ModelMaterialCPU projector_mat(ModelPreview& model, bool withProjector = true) {
    ModelMaterialCPU mat = mat_with_file(77238);
    mat.diffuseTex = add_tex(model, tex_from(2, 2, {{100, 100, 100, 200}, {100, 100, 100, 200},
                                                    {100, 100, 100, 200}, {100, 100, 100, 200}},
                                             1000));
    if (withProjector)
        add_layer(model, mat, "projector",
                  add_tex(model, tex_from(2, 1, {{10, 200, 30, 255}, {20, 210, 40, 128}}, 77300)), 1);
    add_layer(model, mat, "mod", add_tex(model, solid(2, 2, {128, 128, 128, 255}, 77301)), 1);
    return mat;
}

}  // namespace

CM_TEST(vrchat, projector_layer_described) {
    for (uint32_t id : {77238u, 835499u, 69856u, 69792u}) {
        const ShaderProfile& p = profile_for(mat_with_file(id), 0);
        CHECK(p.name == "prop-projector");
        CHECK(p.supported);
        CHECK_FALSE(p.clips);
        CHECK(p.projectorRole == "projector");
    }
    for (uint32_t id : {512093u, 512112u}) {
        const ShaderProfile& p = profile_for(mat_with_file(id), 0);
        CHECK(p.name == "prop-projector");
        CHECK(p.clips);
        CHECK(p.diffuseAlpha == AlphaUse::HolesAndShine);
        CHECK(p.projectorRole == "projector");
    }
    CHECK(profile_for(mat_with_file(561567), 0).projectorRole.empty());

    ModelPreview model;
    ModelMaterialCPU mat = projector_mat(model);
    mat.namedConstantVectors = {{"prjfall", {0.25f, 0.75f, 0, 0}}};
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.projector.present);
    CHECK_EQ(m.projector.uv, 1);
    CHECK_EQ(m.projector.fileId, 77300u);
    CHECK(m.projector.source == "projector");
    CHECK_EQ(px(m.projector.tex, 1, 1), 210);
    CHECK(m.projectorFalloff.has_value());
    if (m.projectorFalloff) {
        CHECK_NEAR((*m.projectorFalloff)[0], 0.25f, 1e-6);
        CHECK_NEAR((*m.projectorFalloff)[1], 0.75f, 1e-6);
    }
    CHECK_FALSE(has_extra(m, "projector"));  // consumed, not an extra
    CHECK(has_extra(m, "mod"));
    CHECK(any_warning(m, "projector blends by world-up facing: not baked"));
    CHECK(any_warning(m, "weight = smoothstep(falloff constant (prjfall/prkfall)) x saturate(2a)"));

    // No prjfall: falloff unknown (null), still described.
    ModelMaterialCPU none = projector_mat(model);
    MaterialMaps n = build(model, none, BlendPreset::Opaque);
    CHECK(n.projector.present);
    CHECK_FALSE(n.projectorFalloff.has_value());

    // Other profiles never consume a "projector" layer.
    ModelMaterialCPU other = mat_with_file(561567);
    other.diffuseTex = mat.diffuseTex;
    add_layer(model, other, "projector", mat.extraTextures[0].texIndex, 1);
    MaterialMaps o = build(model, other, BlendPreset::Cutout);
    CHECK_FALSE(o.projector.present);
    CHECK(has_extra(o, "projector"));
}

CM_TEST(vrchat, projector_missing_warns) {
    ModelPreview model;
    ModelMaterialCPU none = projector_mat(model, false);
    MaterialMaps a = build(model, none, BlendPreset::Opaque);
    CHECK_FALSE(a.projector.present);
    CHECK(any_warning(a, "no projector layer: projector not built"));
    CHECK(a.baseColor.present);

    ModelMaterialCPU bad = projector_mat(model, false);
    add_layer(model, bad, "projector", -1, 1);
    MaterialMaps b = build(model, bad, BlendPreset::Opaque);
    CHECK_FALSE(b.projector.present);
    CHECK(any_warning(b, "projector layer failed to decode: projector not built"));
    CHECK(b.baseColor.present);

    // A placeholder is a constant, not a missing map.
    ModelMaterialCPU flat = projector_mat(model, false);
    add_layer(model, flat, "projector", add_tex(model, solid(4, 4, {10, 200, 30, 255}, 77302)), 1);
    MaterialMaps c = build(model, flat, BlendPreset::Opaque);
    CHECK_FALSE(c.projector.present);
    CHECK(c.projectorConstant.has_value());
    if (c.projectorConstant) CHECK_EQ((*c.projectorConstant)[1], 200);
    CHECK_FALSE(has_extra(c, "projector"));
    CHECK_FALSE(any_warning(c, "projector not built"));
    CHECK(any_warning(c, "not baked"));
}

CM_TEST(vrchat, projector_in_materials_json) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU rock = projector_mat(model);
    rock.index = 1;
    rock.materialName = "Rock";
    rock.namedConstantVectors = {{"prjfall", {0.1f, 0.6f, 0, 0}}};
    model.materials.push_back(rock);
    model.meshes.push_back(quad_mesh(1));

    fs::path dir = fresh_dir("projector");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Rock", 1);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    const json& m = *material_named(doc, "Rock");
    CHECK(m["profile"] == "prop-projector");
    const json& p = m["projector"];
    CHECK(p.is_object());
    if (p.is_object()) {
        CHECK(p["file"].get<std::string>().find(" - Projector.png") != std::string::npos);
        CHECK(p["uv"] == 1);
        CHECK(p["fileId"] == 77300);
        CHECK_NEAR(p["falloff"][0].get<double>(), 0.1, 1e-6);
        CHECK_NEAR(p["falloff"][1].get<double>(), 0.6, 1e-6);
        CHECK(p["coverage"] == "saturate(2a)");
        CHECK(fs::exists(dir / p["file"].get<std::string>()));
    }
    CHECK(material_named(doc, "Blade")->contains("projector"));
    CHECK((*material_named(doc, "Blade"))["projector"].is_null());
}

CM_TEST(vrchat, projector_placeholder_constant_in_materials_json) {
    ModelPreview model = glow_quad();
    ModelMaterialCPU rock = projector_mat(model, false);
    rock.index = 1;
    rock.materialName = "Rock";
    add_layer(model, rock, "projector", add_tex(model, solid(4, 4, {10, 200, 30, 255}, 77302)), 1);
    rock.namedConstantVectors = {{"prkfall", {0.33f, 0.66f, 0, 0}}};
    model.materials.push_back(rock);
    model.meshes.push_back(quad_mesh(1));

    fs::path dir = fresh_dir("projector_const");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Rock", 1);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    const json& p = (*material_named(doc, "Rock"))["projector"];
    CHECK(p.is_object());
    if (p.is_object()) {
        CHECK(p["file"].is_null());
        CHECK(p["uv"].is_null());
        CHECK(p["fileId"].is_null());
        CHECK(p["constant"].size() == 4);
        CHECK(p["constant"][1] == 200);
        CHECK_NEAR(p["falloff"][1].get<double>(), 0.66, 1e-6);
        CHECK(p["coverage"] == "saturate(2a)");
    }
}

CM_TEST(vrchat, projector_falloff_reads_prkfall_spelling) {
    // The MODL constant of 77238 decodes as `prkfall` (2141433 mat 7), not `prjfall`.
    ModelPreview model;
    ModelMaterialCPU mat = projector_mat(model);
    mat.namedConstantVectors = {{"prkfall", {0.33f, 0.66f, 0, 0}}};
    MaterialMaps m = build(model, mat, BlendPreset::Opaque);
    CHECK(m.projectorFalloff.has_value());
    if (m.projectorFalloff) CHECK_NEAR((*m.projectorFalloff)[1], 0.66f, 1e-6);
}

namespace {
/// A DXT1 cube DDS of `size`^2 with `mips` levels, each face's bytes = its index.
std::vector<uint8_t> dxt1_cube(uint32_t size, uint32_t mips) {
    std::vector<uint8_t> d(128, 0);
    std::memcpy(d.data(), "DDS ", 4);
    auto put = [&d](size_t o, uint32_t v) { std::memcpy(d.data() + o, &v, 4); };
    put(4, 124);
    put(12, size);
    put(16, size);
    put(28, mips);
    std::memcpy(d.data() + 84, "DXT1", 4);
    put(112, 0xFE00u);
    for (int f = 0; f < 6; ++f)
        for (uint32_t l = 0; l < mips; ++l) {
            const size_t b = std::max<size_t>(1, (size >> l) / 4);
            d.insert(d.end(), b * b * 8, static_cast<uint8_t>(f));
        }
    return d;
}
}  // namespace

CM_TEST(vrchat, cube_mips_completed_for_unity) {
    // GW2's water cube 3124565: 512^2 DXT1 with 8 of 10 levels; Unity wants all 10.
    const std::vector<uint8_t> in = dxt1_cube(512, 8);
    const std::vector<uint8_t> out = complete_dds_cube_mips(in);
    uint32_t mips = 0;
    std::memcpy(&mips, out.data() + 28, 4);
    CHECK(mips == 10);
    CHECK(out.size() == in.size() + 6 * 2 * 8);   // + 2 x 2 and 1 x 1, one block each, per face
    // Face 1 starts after face 0's complete chain, still face 1's bytes.
    const size_t face = (in.size() - 128) / 6 + 16;
    CHECK(out[128 + face] == 1);
    CHECK(out.back() == 5);
    // Already complete, or not a cube: unchanged.
    CHECK(complete_dds_cube_mips(out) == out);
    std::vector<uint8_t> flat = in;
    std::memset(flat.data() + 112, 0, 4);
    CHECK(complete_dds_cube_mips(flat) == flat);
}

CM_TEST(vrchat, cube_layers_written_as_dds) {
    ModelPreview model;
    ModelMaterialCPU mat;
    mat.materialFile = 3121604;
    mat.cubeTextures.push_back({-1, 0, 3124565, "reflect"});
    model.cubeMaps[3124565] = dxt1_cube(16, 2);
    model.materials.push_back(mat);
    model.meshes.push_back(quad_mesh(0));

    fs::path dir = fresh_dir("cube_layers");
    VrchatFolderResult r = write_vrchat_folder(model, dir.string(), "Water", 1);
    CHECK(r.ok);
    json doc = read_json(dir / "materials.json");
    const json& cubes = doc["materials"][0]["maps"]["cubemaps"];
    CHECK(cubes.size() == 1);
    if (cubes.size() == 1) {
        CHECK(cubes[0]["role"] == "reflect");
        CHECK(cubes[0]["fileId"] == 3124565);
        const std::string file = cubes[0]["file"].get<std::string>();
        CHECK(file.size() > 4 && file.substr(file.size() - 4) == ".dds");
        CHECK(fs::exists(dir / file));
    }
}

// ---- WP04: the material harness (provenance, profile_match, derive / diff, shaderFacts) -------------------

CM_TEST(vrchat, wp04_profile_match_equals_profile_for) {
    // profile_match never changes the lookup: every tabled id gives profile_for's row, by id.
    for (uint32_t id : all_profile_amats()) {
        const ModelMaterialCPU m = mat_with_file(id);
        const ProfileMatch pm = profile_match(m, 0);
        CHECK(pm.p == &profile_for(m, 0));
        CHECK(pm.how == ProfileMatch::How::ById);
    }
    ModelMaterialCPU none = mat_with_file(1);   // not in the table
    CHECK(profile_match(none, 0).how == ProfileMatch::How::Default);
    CHECK(profile_match(none, 0).p == &default_profile());
    none.shaderDiscards = true;
    CHECK(profile_match(none, 0).how == ProfileMatch::How::DefaultCutout);
    // legacy-untagged trait: materialId 0, flags 0, SrcAlpha/InvSrcAlpha, no extra roles
    ModelMaterialCPU lu = mat_with_file(2);
    const uint64_t srcAlpha = (uint64_t(5) << 12) | (uint64_t(6) << 16);
    CHECK(profile_match(lu, srcAlpha).how == ProfileMatch::How::ByTrait);
    CHECK(profile_match(lu, srcAlpha).source == ProfileSource::Signature);
    CHECK(profile_match(lu, srcAlpha).p->name == "legacy-untagged");
}

CM_TEST(vrchat, wp04_provenance_tiers) {
    ProfileSource s = ProfileSource::Read;
    uint32_t ref = 0;
    CHECK(profile_source_of(13843, s, ref) && s == ProfileSource::Read && ref == 0);        // hand-read prop-lit
    CHECK(profile_source_of(1199914, s, ref) && s == ProfileSource::Alias && ref == 13822);  // census r4 copy
    CHECK(profile_source_of(930313, s, ref) && s == ProfileSource::Alias && ref == 19910);   // likeHoles (11-18)
    CHECK(profile_source_of(106915, s, ref) && s == ProfileSource::Alias && ref == 27303);   // census r5 like()
    CHECK(profile_source_of(575994, s, ref) && s == ProfileSource::Alias && ref == 0);       // census r6 .inc
    CHECK(profile_source_of(512071, s, ref) && s == ProfileSource::Signature);               // census r8
    CHECK(profile_source_of(1261260, s, ref) && s == ProfileSource::Alias && ref == 835943); // census r2 twin
    CHECK(profile_source_of(835943, s, ref) && s == ProfileSource::Read);                    // the row it joined
    CHECK(!profile_source_of(1, s, ref));
    std::vector<uint32_t> covered;
    for (const ProfileRow& r : profile_table_rows()) covered.insert(covered.end(), r.amats.begin(), r.amats.end());
    std::sort(covered.begin(), covered.end());
    for (uint32_t id : all_profile_amats()) CHECK(std::binary_search(covered.begin(), covered.end(), id));
}

CM_TEST(vrchat, wp04_field_list_guard) {
    // Every ShaderProfile field is listed (plus the envScalar pseudo-field). A new field changes the
    // struct size: add it to profile_field_names / profile_field_value (and derive / gated_profile), then here.
    const auto& f = profile_field_names();
    CHECK_EQ(f.size(), size_t{35});
    CHECK(f.back() == "envScalar");
    CHECK_EQ(sizeof(ShaderProfile), size_t{WP04_SHADER_PROFILE_SIZE});
    for (const std::string& n : f)
        if (n != "envScalar") CHECK(profile_field_value(default_profile(), n) != "?");
    std::vector<std::string> sorted = f;
    std::sort(sorted.begin(), sorted.end());
    CHECK(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end());
}

CM_TEST(vrchat, wp04_diff_profiles_kinds) {
    const ShaderProfile& lu = profile_for(mat_with_file(835943), 0);   // legacy-untagged: Shine + clips
    DerivedProfile d;
    d.derivable = true;
    d.profile = default_profile();
    d.profile.clips = true;
    d.profile.diffuseAlpha = AlphaUse::HolesAndShine;
    d.profile.unlit = true;
    d.known = {"clips", "diffuseAlpha", "unlit"};
    const auto diffs = diff_profiles(lu, d, false);
    CHECK_EQ(diffs.size(), profile_field_names().size());
    auto kind = [&](const char* f) {
        for (const auto& x : diffs)
            if (x.field == f) return x.kind;
        return FieldDiff::Kind::NotDerivable;
    };
    CHECK(kind("clips") == FieldDiff::Kind::Agree);
    CHECK(kind("diffuseAlpha") == FieldDiff::Kind::DerivedSuperset);   // the 1261260 case
    CHECK(kind("unlit") == FieldDiff::Kind::Conflict);
    CHECK(kind("name") == FieldDiff::Kind::NotDerivable);
    CHECK(kind("cutoutRole") == FieldDiff::Kind::NotDerivable);
    d.derivable = false;
    for (const auto& x : diff_profiles(lu, d, false)) CHECK(x.kind == FieldDiff::Kind::NotDerivable);
}

CM_TEST(vrchat, wp04_derive_from_recipe) {
    using castlemist::extract::ShaderRecipe;
    ShaderRecipe r;
    r.psIndex = 43;
    r.decoded = true;
    r.lighting.lit = true;
    r.lighting.litAddends = 3;
    r.alpha.output = "constant";
    r.alpha.diffuseAlpha = "holesAndShine";
    castlemist::extract::RecipeSampler s0;
    s0.slot = 0; s0.textureIndex = 0; s0.role = "diffuse";
    s0.channels[3].uses = {"discard", "lit"};
    castlemist::extract::RecipeSampler s1;
    s1.slot = 1; s1.textureIndex = 1; s1.role = "cutout";
    s1.channels[0].uses = {"discard"};
    r.samplers = {s0, s1};
    castlemist::extract::RecipeDiscard x;
    x.pass = "colour"; x.kind = "texture"; x.slot = 1; x.textureIndex = 1; x.channel = 0; x.role = "cutout";
    x.expr = "lt(mad(t1.x,sat(add(t0.w,t0.w)),-0.5),0)";   // 53858: the diffuse alpha is in the condition
    r.discard = {x};
    castlemist::extract::RecipeUniform env;
    env.name = "envcr"; env.stage = 1; env.components = "x";
    r.uniforms = {env};
    const DerivedProfile d = derive_profile(r);
    CHECK(d.derivable);
    CHECK(d.is_known("clips") && d.profile.clips);
    CHECK(d.is_known("cutoutRole") && d.profile.cutoutRole == "cutout");
    CHECK(d.is_known("diffuseAlpha") && d.profile.diffuseAlpha == AlphaUse::HolesAndShine);
    CHECK(d.is_known("unlit") && !d.profile.unlit);
    CHECK(d.is_known("envScalar") && d.envScalar);
    for (const auto& f : diff_profiles(profile_for(mat_with_file(53858), 0), d, false))
        if (f.field == "clips" || f.field == "cutoutRole" || f.field == "diffuseAlpha")
            CHECK(f.kind == FieldDiff::Kind::Agree);
    ShaderRecipe none;   // psIndex -1 (1465535): nothing derivable
    CHECK(!derive_profile(none).derivable);
}

CM_TEST(vrchat, wp04_shader_facts_stay_out_of_the_key) {
    // The same model with and without a recipe: shaderFacts differ, the material key does not.
    // 561567 is weapon-glow (hand-read, tabled); 1 is not in the table (default, derivedProfile written).
    auto key_of = [](uint32_t amat, bool withRecipe, const char* tag) {
        ModelPreview model = glow_quad();
        model.materials[0].materialFile = amat;
        if (withRecipe) {
            auto r = std::make_shared<castlemist::extract::ShaderRecipe>();
            r->psIndex = 7;
            r->decoded = true;
            r->alpha.output = "opacity";
            model.materials[0].recipe = r;
        }
        fs::path dir = fresh_dir(tag);
        VrchatFolderOptions vo;
        vo.materialKeys = true;
        VrchatFolderResult res = write_vrchat_folder(model, dir.string(), "Dagger", 1, vo);
        CHECK(res.ok);
        json doc = read_json(dir / "materials.json");
        const json& m = doc["materials"][0];
        // WP07: the facts are in the model's sidecar (no shared table given), named by shaderFactsRef.
        CHECK(!m.contains("shaderFacts"));
        CHECK(doc["shaderFactsFile"] == "Dagger_shaderfacts.json");
        const json side = read_json(dir / "Dagger_shaderfacts.json");
        CHECK(side["format"] == "castlemist-shader-facts");
        CHECK(m.contains("shaderFactsRef") && m["shaderFactsRef"].is_string());
        const std::string ref = m.value("shaderFactsRef", std::string());
        CHECK_EQ(ref.size(), size_t(40));
        CHECK(side["facts"].contains(ref));
        if (side["facts"].contains(ref)) {
            const json& f = side["facts"][ref];
            const bool tabled = amat == 561567;
            CHECK(f["source"] == (!withRecipe ? "none" : tabled ? "table" : "dataflow"));
            CHECK(f["profileMatch"]["how"] == (tabled ? "id" : "default"));
            CHECK(f["profileMatch"]["tier"] == (tabled ? json("read") : json()));
            CHECK(f.contains("derivedProfile") == (withRecipe && !tabled));
        }
        return m.value("key", std::string());
    };
    for (uint32_t amat : {561567u, 1u}) {
        const std::string a = key_of(amat, false, "wp04_key_a"), b = key_of(amat, true, "wp04_key_b");
        CHECK(!a.empty());
        CHECK(a == b);
    }
}

// WP07: with a shared table the facts go there (once per distinct object) and materials.json names the file
// it was given; nothing is written beside the model.
CM_TEST(vrchat, wp07_shared_shader_facts_table) {
    auto table = std::make_shared<ShaderFactsTable>();
    std::string refs[2];
    for (int k = 0; k < 2; ++k) {
        ModelPreview model = glow_quad();
        model.materials[0].materialFile = 561567;
        fs::path dir = fresh_dir(k ? "wp07_table_b" : "wp07_table_a");
        VrchatFolderOptions vo;
        vo.materialKeys = true;
        vo.shaderFacts = table;
        vo.shaderFactsFile = "../../shader_facts.json";
        VrchatFolderResult res = write_vrchat_folder(model, dir.string(), "Dagger", 1, vo);
        CHECK(res.ok);
        CHECK(!fs::exists(dir / "Dagger_shaderfacts.json"));
        const json doc = read_json(dir / "materials.json");
        CHECK(doc["shaderFactsFile"] == "../../shader_facts.json");
        refs[k] = doc["materials"][0].value("shaderFactsRef", std::string());
    }
    CHECK(!refs[0].empty());
    CHECK(refs[0] == refs[1]);           // the same facts: one entry
    CHECK_EQ(table->size(), size_t(1));
    const json t = json::parse(table->dump());
    CHECK(t["version"] == 1);
    CHECK(t["facts"].contains(refs[0]));
}
