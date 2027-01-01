/// @file
/// @brief Tests for the material editor's edits to a game-shader material
///        (material_edit.cpp): uniforms, sampler rebinding and the JSON form.

#include "test_framework.h"

#include "castlemist/extract/material_edit.h"

#include "internal.h"

#include <string>
#include <vector>

using namespace castlemist::extract;

namespace {

// A material whose VS reads `World` (engine) and `scroll`, and whose PS reads
// `gloover`, the two-register array `tints` and `AlphaRef` (engine), plus two
// samplers. `gloover` carries a MODL constant.
GameMaterial sample_material() {
    GameMaterial g;
    g.index = 3;
    g.ok = true;
    g.vsUniforms = {{"World", 4, 0, 0, 4}, {"scroll", 2, 0, 64, 1}};
    g.psUniforms = {{"s_diffuse", 0, 2, 0, 1}, {"AlphaRef", 2, 1, 0, 1}, {"gloover", 2, 1, 16, 1},
                    {"tints", 2, 1, 32, 2}, {"scroll", 2, 1, 64, 1}};
    g.psConsts = {{16, {0.5f, 0.25f, 0.0f, 1.0f}}};
    g.samplers = {{0, 4, 0, 1, "diffuse"}, {1, -1, 1, 0, ""}};
    return g;
}

const MaterialUniform* find(const std::vector<MaterialUniform>& us, const std::string& key) {
    for (const auto& u : us)
        if (u.key == key) return &u;
    return nullptr;
}

}  // namespace

CM_TEST(material_edit, lists_material_uniforms_per_register_without_engine_ones) {
    const auto us = material_uniforms(sample_material());
    CHECK(find(us, "World") == nullptr);
    CHECK(find(us, "AlphaRef") == nullptr);
    CHECK(find(us, "s_diffuse") == nullptr);  // a sampler, not a constant
    CHECK_EQ(us.size(), size_t{4});           // scroll, gloover, tints, tints[1]

    const MaterialUniform* glo = find(us, "gloover");
    CHECK(glo != nullptr && glo->set && glo->ps && !glo->vs);
    if (glo) CHECK_NEAR(glo->value[1], 0.25f, 1e-6f);

    const MaterialUniform* t1 = find(us, "tints[1]");
    CHECK(t1 != nullptr && t1->name == "tints" && t1->reg == 1 && !t1->set);

    const MaterialUniform* sc = find(us, "scroll");
    CHECK(sc != nullptr && sc->vs && sc->ps);
}

CM_TEST(material_edit, set_uniform_writes_every_stage_at_the_register_offset) {
    GameMaterial g = sample_material();
    CHECK(set_material_uniform(g, "scroll", {1, 2, 3, 4}));
    CHECK(set_material_uniform(g, "tints[1]", {9, 9, 9, 9}));
    CHECK(set_material_uniform(g, "gloover", {7, 0, 0, 0}));
    CHECK_FALSE(set_material_uniform(g, "nosuch", {1, 1, 1, 1}));
    CHECK_FALSE(set_material_uniform(g, "tints[2]", {1, 1, 1, 1}));  // past the array

    CHECK_EQ(g.vsConsts.size(), size_t{1});
    CHECK_EQ(g.vsConsts[0].byteOff, 64);
    CHECK_EQ(g.psConsts.size(), size_t{3});  // gloover (rewritten in place), scroll, tints[1]
    bool tints1 = false, glo = false;
    for (const auto& c : g.psConsts) {
        if (c.byteOff == 48) tints1 = c.value[0] == 9.0f;
        if (c.byteOff == 16) glo = c.value[0] == 7.0f;
    }
    CHECK(tints1);
    CHECK(glo);
}

CM_TEST(material_edit, sampler_rebind_clears_global_and_atlas) {
    GameMaterial g = sample_material();
    CHECK(set_sampler_texture(g, 1, 6));
    CHECK_EQ(g.samplers[1].gameTex, 6);
    CHECK_EQ(g.samplers[1].global, 0);
    CHECK(set_sampler_texture(g, 0, 2));
    CHECK_EQ(g.samplers[0].atlas, 0);
    CHECK_FALSE(set_sampler_texture(g, 9, 2));
}

CM_TEST(material_edit, edits_apply_and_count_misses) {
    GameMaterial g = sample_material();
    MaterialEdit e;
    e.index = 3;
    e.textures = {{1, 500}, {1, 500}, {7, 501}, {0, 999}};  // slot 7 missing, 999 will not "decode"
    e.uniforms = {{"gloover", {2, 2, 2, 2}}, {"nosuch", {0, 0, 0, 0}}};
    const TextureLookup lookup = [](uint32_t fid) { return fid == 500 ? 8 : fid == 501 ? 9 : -1; };
    CHECK_EQ(apply_texture_and_uniform_edits(g, e, lookup), 3);
    CHECK_EQ(g.samplers[1].gameTex, 8);
    CHECK_EQ(g.samplers[0].gameTex, 4);  // 999 failed: slot left alone
}

CM_TEST(material_edit, json_round_trips_and_drops_empty_edits) {
    MaterialEdits edits;
    MaterialEdit& a = edit_for(edits, 2);
    a.fromModel = 1234;
    a.fromMaterial = 5;
    a.amatFile = 777;
    a.blended = true;
    a.textures[3] = 4242;
    a.uniforms["gloover"] = {0.5f, 1, 0, 1};
    edit_for(edits, 4);  // empty: not written
    CHECK(&edit_for(edits, 2) == &edits[0]);

    const nlohmann::json j = material_edits_to_json(edits, 99);
    CHECK_EQ(j["model"].get<uint32_t>(), 99u);
    CHECK_EQ(j["materials"].size(), size_t{1});

    const MaterialEdits back = material_edits_from_json(nlohmann::json::parse(j.dump()));
    CHECK_EQ(back.size(), size_t{1});
    const MaterialEdit& b = back[0];
    CHECK_EQ(b.index, 2u);
    CHECK_EQ(b.fromModel, 1234u);
    CHECK_EQ(b.fromMaterial, 5u);
    CHECK_EQ(b.amatFile, 777u);
    CHECK(b.blended);
    CHECK_EQ(b.textures.at(3), 4242u);
    CHECK_NEAR(b.uniforms.at("gloover")[0], 0.5f, 1e-6f);
}

CM_TEST(material_edit, json_reader_skips_what_it_cannot_read) {
    const auto j = nlohmann::json::parse(R"({"materials":[
        {"index":-1},
        {"amat":5},
        {"index":1,"uniforms":{"a":[1,2,3],"b":[1,"x",3,4],"c":[1,2,3,4]},"textures":{"0":"x"}}
    ]})");
    const MaterialEdits e = material_edits_from_json(j);
    CHECK_EQ(e.size(), size_t{1});
    CHECK_EQ(e[0].uniforms.size(), size_t{1});
    CHECK(e[0].uniforms.count("c") == 1);
    CHECK(e[0].textures.empty());

    bool threw = false;
    try { material_edits_from_json(nlohmann::json::array()); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
}

// The MODL constants reach the game shader through bind_material_constants, the
// binding extract_game_material runs for both stages. AMAT 69856 ps 64's live
// uniforms, in its order; its MODL constant (MODL 196088 slot 0) is token
// 2350094666, which decodes as `prkfall`, while the uniform is spelled `prjfall`.
// The token cannot spell `j` (see test_native_amat.cpp), so the two must meet.
CM_TEST(material_edit, a_prjfall_uniform_takes_the_constant_decoded_as_prkfall) {
    const std::vector<GameShaderUniform> ps = {
        {"LightBuffer", 2, 1, 0, 1}, {"StencilId", 2, 1, 16, 1}, {"ScreenDims", 2, 1, 32, 1},
        {"shSunColor", 2, 1, 48, 1}, {"TexelOffset", 2, 1, 64, 1}, {"prjfall", 2, 1, 80, 1},
        {"speccp", 2, 1, 96, 1}, {"ss0", 0, 2, 0, 1}};
    castlemist::model::MatConstant fall;
    fall.name = 2350094666u;  // `prkfall`
    fall.value[0] = 0.33f; fall.value[1] = 0.66f;
    castlemist::model::MatConstant spec;
    spec.name = 896001641u;   // `speccp`, spelled the same on both sides
    spec.value[0] = 2.0f;
    std::vector<GameConstOverride> out;
    castlemist::extract::bind_material_constants({fall, spec}, ps, 0, out);
    CHECK_EQ(out.size(), size_t{2});
    if (out.size() != 2) return;
    CHECK_EQ(out[0].byteOff, 80);   // prjfall
    CHECK_NEAR(out[0].value[0], 0.33f, 1e-6f);
    CHECK_NEAR(out[0].value[1], 0.66f, 1e-6f);
    CHECK_EQ(out[1].byteOff, 96);   // speccp
}

// A plant's `VegPara` has a constant of another name, `grvegp`: how far its leaves and branches swing.
CM_TEST(material_edit, a_plants_sway_reaches_its_shader) {
    const std::vector<GameShaderUniform> vs = {{"Wind", 2, 0, 0, 1}, {"VegPara", 2, 0, 16, 1}};
    castlemist::model::MatConstant sway;
    sway.name = 897151193u;
    sway.value[0] = 14, sway.value[1] = 100, sway.value[2] = 0.2f, sway.value[3] = 1;
    std::vector<GameConstOverride> out;
    castlemist::extract::bind_material_constants({sway}, vs, 0, out);
    CHECK_EQ(out.size(), size_t{1});
    if (out.size() != 1) return;
    CHECK_EQ(out[0].byteOff, 16);
    CHECK_NEAR(out[0].value[1], 100, 1e-6f);

    // Grass or tree: the code of a tree's shader has 1.975 in it.
    std::vector<uint8_t> code = {'V', 'e', 'g', 'P', 'a', 'r', 'a', 0, 1, 2};
    CHECK_EQ(int(castlemist::extract::plant_kind(code)), 1);
    code.insert(code.end(), {0xCD, 0xCC, 0xFC, 0x3F});
    CHECK_EQ(int(castlemist::extract::plant_kind(code)), 2);
    CHECK_EQ(int(castlemist::extract::plant_kind(code, vs)), 2);
    CHECK_EQ(int(castlemist::extract::plant_kind(code, {{"Wind", 2, 0, 0, 1}})), 0);
    code[0] = 'v';
    CHECK_EQ(int(castlemist::extract::plant_kind(code)), 0);
}

// The same through `zotile` (AMAT 728777 ps 12) fed by `xotile` (token 833957328),
// and a constant that names no live uniform binds nothing.
CM_TEST(material_edit, a_zotile_uniform_takes_the_constant_decoded_as_xotile) {
    const std::vector<GameShaderUniform> ps = {
        {"ScreenDims", 2, 1, 0, 1}, {"Time", 2, 1, 16, 1}, {"AlphaRef", 2, 1, 32, 1},
        {"zotile", 2, 1, 48, 1}, {"uvss", 2, 1, 64, 1}};
    castlemist::model::MatConstant tile;
    tile.name = 833957328u;  // `xotile`
    tile.value[0] = 4.0f;
    castlemist::model::MatConstant stray;
    stray.name = 2350094666u;  // `prkfall`: this shader has no projector
    std::vector<GameConstOverride> out;
    castlemist::extract::bind_material_constants({tile, stray}, ps, 0, out);
    CHECK_EQ(out.size(), size_t{1});
    if (out.empty()) return;
    CHECK_EQ(out[0].byteOff, 48);
    CHECK_NEAR(out[0].value[0], 4.0f, 1e-6f);
}

namespace {
// The token32 a lowercase name packs to (the inverse of the base-23 decode).
uint32_t token23(const std::string& name) {
    static const std::string kAlpha = "abcdefghiklmnopvrstuwxy";
    uint32_t v = 0;
    for (size_t i = name.size(); i-- > 0;) v = v * 23u + static_cast<uint32_t>(kAlpha.find(name[i]));
    return v + 0x30000000u;
}
castlemist::model::MatConstant constant(const char* name, float x) {
    castlemist::model::MatConstant c;
    c.name = token23(name);
    c.value[0] = x;
    return c;
}
} // namespace

// AMAT 187551 PS 3 (the env water shader): its uniforms in table order and the
// shader's own constant tokens, one per non-sampler uniform. The water preset's
// `spclr` and `shrclr` cannot meet `SpecularCp` and `ShoreColor` by name; they
// pair by position in the token list. An engine uniform (`ScreenDims`) is never
// written, a constant already bound by name keeps its value, and a token list
// whose length differs from the uniforms binds nothing.
CM_TEST(material_edit, water_constants_pair_with_their_uniforms_through_the_shader_tokens) {
    const std::vector<GameShaderUniform> ps = {
        {"FogColorNearMinusFar", 2, 1, 0, 1}, {"FogColorFar", 2, 1, 16, 1}, {"FogColorHeight", 2, 1, 32, 1},
        {"ScreenDims", 2, 1, 48, 1},          {"WorldToShadowD", 2, 1, 64, 1}, {"shSunColor", 2, 1, 80, 1},
        {"shSunData", 2, 1, 96, 1},           {"BlurryWater", 2, 1, 112, 1}, {"SpecularCp", 2, 1, 144, 1},
        {"ShoreColor", 2, 1, 160, 1},         {"wtrprmp", 2, 1, 240, 1},     {"ssBump", 0, 2, 0, 1}};
    std::vector<uint32_t> tokens;
    for (const char* n : {"grhaxc", "grhaxcb", "grhaxcc", "grscrnd", "grsmvpd", "shsuncl", "shsundi", "blurwat", "spclr",
                          "shrclr", "wtrprmp"})
        tokens.push_back(token23(n));
    const std::vector<castlemist::model::MatConstant> c = {constant("spclr", 0.871f), constant("shrclr", 0.659f),
                                                           constant("wtrprmp", 7.0f), constant("grscrnd", 9.0f)};
    std::vector<GameConstOverride> out;
    castlemist::extract::bind_material_constants(c, ps, 0, out);   // by name: only wtrprmp
    CHECK_EQ(out.size(), size_t{1});
    castlemist::extract::bind_constants_by_shader_tokens(c, ps, tokens, out);
    CHECK_EQ(out.size(), size_t{3});
    if (out.size() != 3) return;
    CHECK_EQ(out[0].byteOff, 240);   // wtrprmp, by name, kept once
    CHECK_NEAR(out[0].value[0], 7.0f, 1e-6f);
    CHECK_EQ(out[1].byteOff, 144);   // SpecularCp <- spclr
    CHECK_NEAR(out[1].value[0], 0.871f, 1e-6f);
    CHECK_EQ(out[2].byteOff, 160);   // ShoreColor <- shrclr
    // ScreenDims (engine-filled) took nothing from `grscrnd`.
    tokens.pop_back();
    std::vector<GameConstOverride> none;
    castlemist::extract::bind_constants_by_shader_tokens(c, ps, tokens, none);
    CHECK(none.empty());
}
