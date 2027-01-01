/// @file
/// @brief Live tests for piece / character export (ripper/piece_export.h,
///        ripper/character_export.h). They need a real Gw2.dat: set
///        GW2_TEST_DAT; without it every test here skips.

#include "test_framework.h"
#include "internal.h"

#include "ripper_real_data.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ripper/physique.h"
#include "castlemist/ripper/piece_export.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ripper/unity_export.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_set>
#include <vector>

using namespace castlemist::ripper;
namespace ch = castlemist::character;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

// Every test here starts with test_ripper::real_dat() (the dat, the template), so this is set.
const char* dat_env() { return castlemist::test_ripper::real_dat(); }

struct Live {
    Gw2Dat dat;
    std::optional<castlemist::composite::Composite> comp;
};

Live& live() {
    static std::unique_ptr<Live> l;
    if (!l) {
        l = std::make_unique<Live>();
        load_dat_file(l->dat, dat_env());
        l->comp = load_composite(l->dat);
    }
    return *l;
}

fs::path scratch(const char* name) {
    fs::path d = fs::temp_directory_path() / (std::string("cm_test_ripper_") + name);
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

ch::ManifestPiece warden_coat() {
    ch::ManifestPiece p;
    p.slot = "Coat";
    p.item_id = 78611;
    p.skin_id = 517;
    p.skin_name = "Warden Coat";
    p.skin_type = "Armor";
    p.skin_token = 0x00000348C28A32A3ull;
    p.file_ids = {41610, 61170};
    p.status = ch::PieceStatus::Ok;
    p.dyes.push_back(ch::ManifestDye{0, 6, "Celestial", "cloth", {211, 208, 207}, true,
                                     ch::DyeShift{57, 1.25f, 0, 0, 1.40625f}});
    p.dyes.push_back(ch::ManifestDye{1, 1682, "Abyssal Sun", "leather", {0, 0, 0}, true,
                                     ch::DyeShift{-128, 1, 0, 0, 0}});
    return p;
}

// The JSON chunk and the BIN chunk of a .glb.
std::pair<json, std::vector<uint8_t>> read_glb(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto u32 = [&](size_t at) { uint32_t v; std::memcpy(&v, b.data() + at, 4); return v; };
    uint32_t jlen = u32(12);
    json j = json::parse(std::string(b.begin() + 20, b.begin() + 20 + jlen));
    size_t bin = 20 + jlen;
    uint32_t blen = u32(bin);
    return {j, std::vector<uint8_t>(b.begin() + bin + 8, b.begin() + bin + 8 + blen)};
}

} // namespace

CM_TEST(export, armor_tokens_from_live_content_map) {
    namespace cmap = castlemist::cmap;
    castlemist::test_ripper::real_dat();
    CHECK(live().comp.has_value());
    auto& dat = live().dat;

    // The 32 cntc packs have consecutive fileIds (December 2026). Use the dat's
    // fileId table so this regression test needs neither an index nor a saved map.
    std::vector<MftData> entries;
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < 32; ++i) {
        const uint32_t id = castlemist::cschema::CONTENT_ROOT_FILE_ID + i;
        const uint32_t base = get_by_base_id(dat, id);
        CHECK(base > 0 && base <= dat.mft_data_list.size());
        entries.push_back(dat.mft_data_list[base - 1]);
        ids.push_back(id);
    }
    cmap::clear();
    cmap::build(dat.file_info.file_path, entries, ids, nullptr);

    // Count skins, not unique tokens (some share a look). Require a real armor
    // FileData match so reading a large unrelated field cannot pass this test.
    std::unordered_set<uint64_t> armor;
    for (const char* name : {"AsuraFemale", "AsuraMale", "CharrFemale", "CharrMale",
                             "HumanFemale", "HumanMale", "NornFemale", "NornMale",
                             "SylvariFemale", "SylvariMale"}) {
        const auto* race = live().comp->race(name);
        CHECK(race != nullptr);
        for (const auto& part : race->file_data_entries)
            if (part.type >= 8 && part.type <= 14 && part.token) armor.insert(part.token);
    }
    size_t tokens = 0, matched = 0;
    for (const auto& obj : cmap::objects()) {
        if (obj.type != cmap::CONTENT_TYPE_SKIN) continue;
        const uint64_t token = cmap::skin_token(obj.id);
        if (token) ++tokens;
        if (armor.contains(token)) ++matched;
    }
    auto coat = warden_coat();
    coat.skin_token = cmap::skin_token(coat.skin_id);
    const auto helm = cmap::skin_token(152);
    cmap::clear();
    std::printf("    %zu skin tokens, %zu matching playable armor\n", tokens, matched);
    CHECK(matched >= 4700);
    CHECK_EQ(coat.skin_token, 0x00000348C28A32A3ull);
    CHECK_EQ(castlemist::model::detokenizeName64(helm), std::string("dragonih"));

    PieceContext ctx{&dat, &*live().comp, "SylvariFemale"};
    const auto out = scratch("mapped_coat") / "coat.glb";
    const auto result = export_piece(ctx, coat, out.string());
    CHECK(result.ok);
    CHECK_EQ(result.status, std::string("armor"));
    CHECK_EQ(result.mesh, 40405u);
    CHECK(fs::file_size(out) > 0);
    fs::remove(out);
    fs::remove(out.parent_path());
}

// A surface is cut exactly where its meshes' UVs move to the piece's own picture.
CM_TEST(export, a_surface_is_cut_with_the_meshes_that_are_moved) {
    ModelPreview m;
    const auto add = [&m](uint8_t uv) {
        ModelTextureCPU t;
        t.width = t.height = 64;
        for (int i = 0; i < 64 * 64; ++i) t.rgba.insert(t.rgba.end(), {uint8_t(i % 64), uint8_t(i / 64), 0, 128});
        ModelMaterialCPU mat;
        mat.index = static_cast<uint32_t>(m.materials.size());
        mat.surfaceTex = static_cast<int>(m.textures.size());
        mat.surfaceUv = uv;
        m.textures.push_back(t);
        m.materials.push_back(mat);
    };
    add(0), add(0), add(0), add(1);
    m.meshes.resize(5);
    const uint32_t uses[] = {0, 1, 1, 2, 3};   // 1: one mesh moves, one stays; 2 stays
    for (size_t i = 0; i < 5; ++i) m.meshes[i].materialIndex = uses[i];
    castlemist::composite::BlitRect rect{};
    rect.x0 = 512, rect.y0 = 256, rect.x1 = 1024, rect.y1 = 512;
    detail::cut_surfaces(m, {0, 1, 4}, rect);
    const auto picture = [&](size_t mesh) -> const ModelTextureCPU& {
        return m.textures.at(static_cast<size_t>(m.materials.at(m.meshes[mesh].materialIndex).surfaceTex));
    };
    for (const size_t cut : {size_t(0), size_t(1)}) {
        CHECK_EQ(picture(cut).width, 32);
        CHECK_EQ(picture(cut).height, 16);
        CHECK_EQ(int(picture(cut).rgba[0]), 32);
        CHECK_EQ(int(picture(cut).rgba[1]), 16);
    }
    for (const size_t whole : {size_t(2), size_t(3), size_t(4)}) CHECK_EQ(picture(whole).width, 64);
    CHECK_EQ(m.materials.size(), size_t(5));
    CHECK_EQ(m.meshes[1].materialIndex, 4u);
    CHECK_EQ(m.materials[4].index, 4u);
}

CM_TEST(export, exports_sylvari_female_warden_coat) {
    castlemist::test_ripper::real_dat();
    CHECK(live().comp.has_value());
    PieceContext ctx{&live().dat, &*live().comp, "SylvariFemale"};
    fs::path out = scratch("coat") / "coat.glb";
    PieceExportResult r = export_piece(ctx, warden_coat(), out.string());
    CHECK(r.ok);
    CHECK_EQ(r.status, std::string("armor"));
    CHECK_EQ(r.mesh, 40405u);
    CHECK_EQ(r.texture_base, 151455u);
    CHECK_EQ(r.dyed_channels, 2);  // both of the piece's dyes reached a mask
    CHECK(fs::exists(out));

    auto [j, bin] = read_glb(out);
    bool found_384x512 = false;  // the full-resolution copy (the reduced one is 192x256)
    CHECK(j.contains("images"));
    for (const auto& img : j.value("images", json::array())) {
        if (!img.contains("bufferView")) continue;
        const auto& bv = j["bufferViews"][img["bufferView"].get<size_t>()];
        size_t off = bv.value("byteOffset", size_t{0});
        auto be32 = [&](size_t at) {
            return (uint32_t(bin[at]) << 24) | (uint32_t(bin[at + 1]) << 16) | (uint32_t(bin[at + 2]) << 8) | bin[at + 3];
        };
        if (be32(off + 16) == 384 && be32(off + 20) == 512) found_384x512 = true;  // PNG IHDR
    }
    CHECK(found_384x512);

    // Every primitive whose material has a baseColorTexture samples UVs in [0,1].
    size_t textured = 0;
    for (const auto& mesh : j.value("meshes", json::array())) {
        for (const auto& prim : mesh.value("primitives", json::array())) {
            if (!prim.contains("material") || !prim["attributes"].contains("TEXCOORD_0")) continue;
            const auto& mat = j["materials"][prim["material"].get<size_t>()];
            if (!mat.value("pbrMetallicRoughness", json::object()).contains("baseColorTexture")) continue;
            const json acc = j["accessors"][prim["attributes"]["TEXCOORD_0"].get<size_t>()];
            const json bv = j["bufferViews"][acc["bufferView"].get<size_t>()];
            size_t at = bv.value("byteOffset", size_t{0}) + acc.value("byteOffset", size_t{0});
            size_t stride = bv.value("byteStride", size_t{8});
            float lo = 1e9f, hi = -1e9f;
            for (size_t k = 0; k < acc["count"].get<size_t>(); ++k) {
                float uv[2];
                std::memcpy(uv, bin.data() + at + k * stride, 8);
                lo = std::min({lo, uv[0], uv[1]});
                hi = std::max({hi, uv[0], uv[1]});
            }
            CHECK(lo >= -0.01f);
            CHECK(hi <= 1.01f);
            ++textured;
        }
    }
    CHECK(textured >= 1);
}

CM_TEST(export, armor_without_race_entry_is_reported) {
    castlemist::test_ripper::real_dat();
    PieceContext ctx{&live().dat, &*live().comp, "CharrFemale"};
    ch::ManifestPiece p = warden_coat();
    p.slot = "Boots";
    p.skin_token = 0x0125089844F38644ull;  // Holographic greaves: no CharrFemale entry
    PieceExportResult r = export_piece(ctx, p, (scratch("norace") / "x.glb").string());
    CHECK_FALSE(r.ok);
    CHECK_EQ(r.status, std::string("skipped"));
    CHECK(r.reason.rfind("no appearance for CharrFemale", 0) == 0);
}

CM_TEST(export, weapon_exports_own_model) {
    castlemist::test_ripper::real_dat();
    PieceContext ctx{&live().dat, &*live().comp, "SylvariFemale"};
    ch::ManifestPiece p;
    p.slot = "WeaponA1";
    p.skin_id = 8813;
    p.skin_name = "Holographic Dawn";
    p.skin_type = "Weapon";
    p.file_ids = {2163020, 2163007};
    p.status = ch::PieceStatus::Ok;
    fs::path out = scratch("weapon") / "w.glb";
    PieceExportResult r = export_piece(ctx, p, out.string());
    CHECK(r.ok);
    CHECK_EQ(r.status, std::string("model"));
    CHECK_EQ(r.mesh, 2163020u);
    CHECK(fs::exists(out));
}

CM_TEST(export, a_weapon_leaves_out_its_far_copies) {
    castlemist::test_ripper::real_dat();
    PieceContext ctx{&live().dat, &*live().comp, "SylvariFemale"};
    ch::ManifestPiece p;
    p.slot = "WeaponA1";
    p.skin_id = 8045;
    p.skin_type = "Weapon";
    p.file_ids = {1947287};
    p.status = ch::PieceStatus::Ok;
    const fs::path dir = scratch("farcopy");
    const PieceExportResult cut = export_piece(ctx, p, (dir / "cut.glb").string());
    ctx.keep_far_copies = true;
    const PieceExportResult kept = export_piece(ctx, p, (dir / "kept.glb").string());
    CHECK(cut.ok && kept.ok);
    CHECK_EQ(cut.far_copies, size_t{2});
    CHECK_EQ(kept.far_copies, size_t{0});
    CHECK(fs::file_size(dir / "cut.glb") < fs::file_size(dir / "kept.glb"));

    ch::CharacterManifest m;
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(p);
    CHECK(export_character(m, dat_env(), (dir / "all").string()).note.starts_with("2 far copies were left out"));
}

CM_TEST(export, export_character_writes_report) {
    castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(warden_coat());
    ch::ManifestPiece ring;
    ring.slot = "Ring1";
    ring.status = ch::PieceStatus::NoSkin;
    m.pieces.push_back(ring);
    fs::path dir = scratch("character");
    CharacterExportReport rep = export_character(m, dat_env(), dir.string());
    CHECK(rep.error.empty());
    CHECK_EQ(rep.pieces.size(), size_t{4});  // + the undergarment top and bottom (female)
    CHECK_EQ(rep.exported(), size_t{3});
    CHECK(fs::exists(dir / "export_report.json"));
    CHECK(fs::exists(dir / "manifest.json"));
    CHECK(fs::exists(dir / "01_Coat_Warden_Coat.glb"));
    CHECK(fs::exists(dir / "00_UndergarmentTop.glb"));
    CHECK(fs::exists(dir / "00_UndergarmentBottom.glb"));
}

CM_TEST(export, weapon_with_stray_token_exports_model) {
    castlemist::test_ripper::real_dat();
    PieceContext ctx{&live().dat, &*live().comp, "SylvariFemale"};
    ch::ManifestPiece p;
    p.slot = "WeaponB2";
    p.skin_id = 11871;
    p.skin_name = "Soulfire Lantern Torch";
    p.skin_type = "Weapon";
    p.skin_token = 1;  // weapons carry unrelated data at +208 (seen live on skin 11871)
    p.file_ids = {3171942};
    p.status = ch::PieceStatus::Ok;
    PieceExportResult r = export_piece(ctx, p, (scratch("torch") / "t.glb").string());
    CHECK(r.ok);
    CHECK_EQ(r.status, std::string("model"));
}

CM_TEST(export, old_manifest_armor_is_not_exported_as_default_model) {
    // A sub-project-1 manifest: no skin_type, no skin_token, but armor has a weight class.
    ch::ManifestPiece p = warden_coat();
    p.skin_type.clear();
    p.skin_token = 0;
    p.weight_class = "Heavy";
    PieceContext ctx{nullptr, nullptr, "SylvariFemale"};  // never reaches the dat
    PieceExportResult r = export_piece(ctx, p, (scratch("oldmanifest") / "x.glb").string());
    CHECK_FALSE(r.ok);
    CHECK_EQ(r.status, std::string("skipped"));
    CHECK(r.reason.rfind("no appearance token", 0) == 0);
}

CM_TEST(export, export_character_into_a_non_ascii_folder) {
    castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(warden_coat());
    fs::path dir = fs::temp_directory_path() / fs::path(u8"cm_test_ripper_José");
    fs::remove_all(dir);
    std::u8string u8 = dir.u8string();
    CharacterExportReport rep = export_character(m, dat_env(), std::string(u8.begin(), u8.end()));
    CHECK(rep.error.empty());
    CHECK_EQ(rep.pieces.size(), size_t{3});  // the coat + the undergarment top and bottom
    if (!rep.pieces.empty()) CHECK_EQ(rep.pieces[0].second.reason, std::string());
    CHECK_EQ(rep.exported(), size_t{3});
    CHECK(fs::exists(dir / "01_Coat_Warden_Coat.glb"));
    fs::remove_all(dir);
}

CM_TEST(export, mirrored_uv_angler_vest_textures_its_big_meshes) {
    castlemist::test_ripper::real_dat();
    PieceContext ctx{&live().dat, &*live().comp, "SylvariFemale"};
    ch::ManifestPiece p;
    p.slot = "Coat";
    p.skin_id = 10484;
    p.skin_name = "Angler Vest";
    p.skin_type = "Armor";
    p.weight_class = "Heavy";
    p.skin_token = 0x0000694226933823ull;  // its meshes' UVs run from -0.99 (mirrored half) to 0.37
    p.file_ids = {2585035};
    p.status = ch::PieceStatus::Ok;
    fs::path out = scratch("angler") / "vest.glb";
    PieceExportResult r = export_piece(ctx, p, out.string());
    CHECK(r.ok);
    CHECK_EQ(r.status, std::string("armor"));

    auto [j, bin] = read_glb(out);
    size_t textured_verts = 0, untextured_verts = 0;
    for (const auto& mesh : j["meshes"]) {
        for (const auto& prim : mesh["primitives"]) {
            size_t n = j["accessors"][prim["attributes"]["POSITION"].get<size_t>()]["count"].get<size_t>();
            bool tex = prim.contains("material") &&
                       j["materials"][prim["material"].get<size_t>()].value("pbrMetallicRoughness", json::object()).contains("baseColorTexture");
            (tex ? textured_verts : untextured_verts) += n;
        }
    }
    CHECK(textured_verts > 15000);   // both big vest meshes (5999 + 10130 vertices)
    CHECK(untextured_verts < 1000);  // only the small skin patch stays bare
}

CM_TEST(export, sylvari_female_physiques_name_skeleton_bones) {
    castlemist::test_ripper::real_dat();
    const castlemist::composite::CompositeRace* race = live().comp->race("SylvariFemale");
    CHECK(race != nullptr);
    if (!race) return;
    CHECK_EQ(race->body_bone_scales.size(), size_t{6});  // the creator's six body types
    // Every record is a bone of the race skeleton, by 5-bit packed name.
    bool clavicle = false;
    for (const auto& g : race->body_bone_scales[3].groups)
        for (const auto& s : g.subs)
            if (s.bone == castlemist::model::tokenizeBoneName("bone:ClavicleL")) clavicle = true;
    CHECK(clavicle);
    CHECK(race->file_data.count(castlemist::composite::kUndergarmentTopToken) == 1);
    CHECK(race->file_data.count(castlemist::composite::kUndergarmentBottomToken) == 1);
}

CM_TEST(export, physique_scales_a_bones_vertices_and_mirrors_its_twin) {
    // Two side bones at x = +-1, each skinning one vertex 1 unit above it.
    ModelPreview m;
    for (float x : {1.0f, -1.0f}) {
        ModelJoint j;
        j.name = x > 0 ? "bone:ClavicleL" : "bone:ClavicleR";
        j.pos[0] = x;
        j.invWorld[12] = -x;  // model -> bone: translate by -x
        m.joints.push_back(j);
    }
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (uint32_t b = 0; b < 2; ++b) {
        GVertex v{};
        v.px = b == 0 ? 1.0f : -1.0f;
        v.py = 1.0f;
        v.ny = 1.0f;
        v.bidx[0] = b;
        v.bwt[0] = 1.0f;
        mesh.vertices.push_back(v);
    }
    m.meshes.push_back(mesh);
    castlemist::composite::BoneScalePreset preset;
    castlemist::composite::BoneScaleGroup g;
    g.weight = 0.5f;
    castlemist::composite::BoneScaleSub sub;
    sub.bone = castlemist::model::tokenizeBoneName("bone:ClavicleL");
    sub.flag = 3;  // and its twin
    sub.max = 1;
    sub.min = -1;
    sub.values[4] = 1.0f;  // y scale +100% at full weight
    g.subs.push_back(sub);
    preset.groups.push_back(g);
    CHECK_EQ(apply_physique(m, preset), size_t{2});
    for (const GVertex& v : m.meshes[0].vertices) CHECK(std::fabs(v.py - 1.5f) < 1e-4f);  // 1 + 0.5 * 1
    CHECK(std::fabs(m.meshes[0].vertices[0].px - 1.0f) < 1e-4f);
}

// The body type as a change per joint (body_shape, for a view that skins on the GPU) puts a skinned
// point where apply_physique puts it.
CM_TEST(export, body_shape_moves_points_as_the_physique_does) {
    ModelPreview m;
    const float at[3][3] = {{0, 0, 0}, {2, 1, 0}, {5, 1, 0}};   // model space; a chain
    const char* names[] = {"bone:COGSkel", "bone:ClavicleL", "bone:UpperArmL"};
    for (int i = 0; i < 3; ++i) {
        ModelJoint j;
        j.name = names[i];
        j.parent = i - 1;
        for (int k = 0; k < 3; ++k) j.pos[k] = at[i][k] - (i ? at[i - 1][k] : 0.0f);
        for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -at[i][k];
        m.joints.push_back(j);
    }
    castlemist::composite::BoneScalePreset preset;
    castlemist::composite::BoneScaleGroup g;
    g.weight = 0.5f;
    castlemist::composite::BoneScaleSub sub;
    sub.bone = castlemist::model::tokenizeBoneName("bone:ClavicleL");
    sub.flag = 1;
    sub.max = 1;
    sub.min = -1;
    sub.values[0] = 20.0f;   // turned, scaled and moved
    sub.values[4] = 1.0f;
    sub.values[6] = 0.5f;
    g.subs.push_back(sub);
    preset.groups.push_back(g);
    const std::vector<JointShape> shape = body_shape(m, &preset, nullptr, {});
    CHECK_EQ(shape.size(), size_t{3});
    CHECK(body_shape(m, nullptr, nullptr, {}).empty());

    ModelPreview shaped = m;
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (uint32_t b = 0; b < 3; ++b) {
        GVertex v{};
        v.px = at[b][0] + 1;
        v.py = at[b][1] + 2;
        v.pz = at[b][2] + 3;
        v.bidx[0] = b;
        v.bwt[0] = 1.0f;
        mesh.vertices.push_back(v);
    }
    shaped.meshes.push_back(mesh);
    CHECK(apply_physique(shaped, preset) > 0);

    using M = std::array<float, 16>;
    const auto mul = [](const M& a, const M& b) {
        M r{};
        for (int i = 0; i < 4; ++i)
            for (int c = 0; c < 4; ++c)
                for (int k = 0; k < 4; ++k) r[i * 4 + c] += a[i * 4 + k] * b[k * 4 + c];
        return r;
    };
    M parent{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float moved = 0;
    for (size_t b = 0; b < 3; ++b) {
        CHECK(shape[b].joint == names[b]);
        M place{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, m.joints[b].pos[0] * shape[b].place[0],
                m.joints[b].pos[1] * shape[b].place[1], m.joints[b].pos[2] * shape[b].place[2], 1};
        parent = mul(mul(shape[b].local, place), parent);   // the renderer's pose
        const M all = mul(shape[b].skin, parent);           // from the joint's own axes to the model's
        const float in[4] = {1, 2, 3, 1};
        const GVertex& want = shaped.meshes[0].vertices[b];
        const float to[3] = {want.px, want.py, want.pz};
        for (int c = 0; c < 3; ++c) {
            float got = 0;
            for (int k = 0; k < 4; ++k) got += in[k] * all[k * 4 + c];
            CHECK(std::fabs(got - to[c]) < 1e-3f);
            moved = std::max(moved, std::fabs(to[c] - (at[b][c] + in[c])));
        }
    }
    CHECK(moved > 0.1f);
}

CM_TEST(export, no_blender_still_writes_folder) {
    ModelPreview model;
    ModelMeshCPU m;
    auto vtx = [](float x, float y, float u, float v) {
        GVertex g{};
        g.px = x; g.py = y; g.nz = 1; g.tx = 1; g.by = 1; g.u = u; g.v = v;
        return g;
    };
    m.vertices = {vtx(0, 0, 0, 0), vtx(1, 0, 1, 0), vtx(1, 1, 1, 1), vtx(0, 1, 0, 1)};
    m.indices = {0, 1, 2, 0, 2, 3};
    m.vertexCount = 4;
    m.materialIndex = 0;
    model.meshes.push_back(m);
    ModelMaterialCPU mat;
    mat.materialName = "Quad";
    model.materials.push_back(mat);

    const fs::path parent = fs::temp_directory_path() / "cm_vrchat_model_test";
    fs::remove_all(parent);
    fs::create_directories(parent);
    VrchatOptions vrc;
    vrc.blender_exe = "-";
    const VrchatModelReport r = export_vrchat_model(model, parent.string(), "Test Quad", 123, vrc);
    CHECK(r.ok);
    CHECK(r.fbx.empty());
    CHECK(!r.blender.empty());
    CHECK(r.blender.find("skipped") != std::string::npos);
    CHECK(fs::exists(fs::path(r.glb)));
    CHECK(fs::exists(fs::path(r.folder) / "materials.json"));
    CHECK_EQ(r.materials, size_t{1});
    fs::remove_all(parent);
}

namespace {

ModelPreview vrchat_quad() {
    ModelPreview model;
    ModelMeshCPU m;
    auto vtx = [](float x, float y, float u, float v) {
        GVertex g{};
        g.px = x; g.py = y; g.nz = 1; g.tx = 1; g.by = 1; g.u = u; g.v = v;
        return g;
    };
    m.vertices = {vtx(0, 0, 0, 0), vtx(1, 0, 1, 0), vtx(1, 1, 1, 1), vtx(0, 1, 0, 1)};
    m.indices = {0, 1, 2, 0, 2, 3};
    m.vertexCount = 4;
    model.meshes.push_back(m);
    ModelMaterialCPU mat;
    mat.materialName = "Quad";
    model.materials.push_back(mat);
    return model;
}

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

}  // namespace

CM_TEST(ripper_unity, failed_blender_never_replaces_the_last_model) {
    namespace eg = castlemist::exportgltf;
    const auto project = scratch("unity_blender");
    fs::create_directories(project / "Assets");
    fs::create_directories(project / "ProjectSettings");
    VrchatOptions vrc;
    vrc.blender_exe = CM_FAKE_BLENDER;
    vrc.script = (project / "script.py").string();
    std::ofstream(vrc.script) << "\n";
    for (const std::string name : {"crash", "missing", "empty", "invalid", "truncated", "good"}) {
        auto plan = [&] { return eg::plan_unity_export(project, eg::UnityKind::Model, name, "model 123"); };
        const auto first = plan();
        const auto claim = eg::claim_unity_target(first);
        CHECK(claim.ok);
        const auto file = name + ".fbx";
        std::ofstream(claim.writeTo / file) << "previous";
        CHECK(eg::commit_unity_export(first, claim).ok);
        const auto marker = first.folder / eg::kUnityMarker;
        const auto before = slurp(marker);
        const auto s = export_unity_model(vrchat_quad(), plan(), 123, vrc);
        if (name == "good") {
            CHECK(s.ok && s.fbx);
            CHECK(slurp(first.folder / file) != "previous");
            const auto committed = slurp(marker);
            std::atomic<bool> cancelled{true};
            vrc.cancel = &cancelled;
            const auto stopped = export_unity_model(vrchat_quad(), plan(), 123, vrc);
            CHECK_FALSE(stopped.ok);
            CHECK(stopped.error.find("cancelled") != std::string::npos);
            CHECK_EQ(slurp(marker), committed);
            vrc.cancel = nullptr;
        } else {
            CHECK_FALSE(s.ok);
            CHECK(s.error.find(name == "crash" ? "exited with 7" : "incomplete") != std::string::npos);
            CHECK(s.error.find("unchanged") != std::string::npos);
            CHECK_EQ(slurp(first.folder / file), std::string("previous"));
            CHECK_EQ(slurp(marker), before);
            CHECK_FALSE(fs::exists(first.folder / (name + ".glb")));
        }
    }
    fs::remove_all(project);
}

CM_TEST(ripper_unity, npc_conversion_requires_every_requested_fbx) {
    const auto folder = scratch("npc_blender");
    const auto good = (folder / "good.glb").string();
    const auto bad = (folder / "truncated.glb").string();
    std::ofstream(good) << "glb";
    std::ofstream(bad) << "glb";
    std::string log;
    CHECK_FALSE(convert_files_to_fbx(folder.string(), {good, bad}, log, CM_FAKE_BLENDER));
    CHECK(log.find("truncated.fbx") != std::string::npos);
    castlemist::exportgltf::UnityExportSummary s;
    s.ok = true;
    unity_check_fbx(s, true, false, log);
    CHECK_FALSE(s.ok);
    CHECK(s.error.find("truncated.fbx") != std::string::npos);
    CHECK(convert_files_to_fbx(folder.string(), {good}, log, CM_FAKE_BLENDER));
    fs::remove_all(folder);
}

// A failing Blender leaves its own output in "<Name> blender.log", then
// castlemist's reason; a stale log from an earlier run is not kept.
CM_TEST(export, failing_blender_log_holds_its_output) {
    const fs::path parent = fs::temp_directory_path() / "cm_vrchat_model_log_test";
    fs::remove_all(parent);
    fs::create_directories(parent / "Test Quad");
    const fs::path log = parent / "Test Quad" / "Test Quad blender.log";
    std::ofstream(log) << "STALE FROM AN EARLIER RUN\n";
    const fs::path script = parent / "script.py";
    std::ofstream(script) << "raise SystemExit(1)\n";

    VrchatOptions vrc;
    // A stand-in "Blender" that prints an error and exits 2 for these arguments.
    vrc.blender_exe = "C:\\Windows\\System32\\where.exe";
    vrc.script = script.string();
    const VrchatModelReport r = export_vrchat_model(vrchat_quad(), parent.string(), "Test Quad", 123, vrc);
    CHECK(r.ok);
    CHECK(r.fbx.empty());
    CHECK(fs::path(r.blenderLog) == log);
    const std::string text = slurp(log);
    CHECK(text.find("ERROR:") != std::string::npos);  // the process's own output (where.exe's)
    CHECK(text.find("[castlemist] Blender exited with 2") != std::string::npos);  // then the reason
    CHECK(text.find("STALE") == std::string::npos);
    fs::remove_all(parent);
}

// The window's line follows the script's own lines; other output changes nothing.
CM_TEST(export, blender_lines_move_the_progress) {
    castlemist::core::JobProgress p;
    p.plan(6);
    p.next("Saving the model and its textures");
    p.next("Opening the model in Blender");
    CHECK_FALSE(read_blender_line("Info: read 12 of 40", p));
    CHECK_FALSE(read_blender_line("", p));
    CHECK_FALSE(read_blender_line("CM_COUNT 3", p));
    CHECK_FALSE(read_blender_line("CM_STEP nonsense", p));
    CHECK_EQ(p.state().step, 2);
    CHECK(read_blender_line("CM_STEP textures\r", p));
    CHECK_EQ(p.state().step, 3);
    CHECK(read_blender_line("CM_STEP clips", p));
    CHECK(castlemist::core::job_fraction(p.state()) < 0);
    CHECK(read_blender_line("CM_COUNT 10 40 animations", p));
    CHECK_EQ(castlemist::core::job_step_text(p.state()), std::string("4 of 6: Adding the animations in Blender (10 of 40 animations)"));
    CHECK(read_blender_line("CM_STEP fbx", p));
    CHECK_EQ(p.state().step, 6);   // the last one, also when no .blend was written
}

CM_TEST(export, a_vrchat_export_reports_its_steps) {
    const fs::path parent = scratch("vrchat_progress");
    const fs::path script = parent / "script.py";
    std::ofstream(script) << "\n";
    castlemist::core::JobProgress p;
    VrchatOptions vrc;
    vrc.blender_exe = CM_FAKE_BLENDER;
    vrc.script = script.string();
    vrc.progress = &p;
    const VrchatModelReport r = export_vrchat_model(vrchat_quad(), parent.string(), "good", 123, vrc);
    CHECK(r.ok);
    CHECK_FALSE(r.fbx.empty());
    CHECK_FALSE(fs::exists(parent / "good" / "good blender.log"));
    const auto s = p.state();   // read from the stand-in's output
    CHECK_EQ(s.text, std::string("Adding the animations in Blender"));
    CHECK_EQ(s.done, size_t(1));
    CHECK_EQ(s.total, size_t(2));
    p.cancel();
    vrc.cancel = p.cancel_flag();
    const VrchatModelReport stopped = export_vrchat_model(vrchat_quad(), parent.string(), "stopped", 123, vrc);
    CHECK_FALSE(stopped.ok);   // before the textures are done, so Blender is not started
    CHECK_EQ(stopped.error, std::string("export cancelled"));
    CHECK(stopped.fbx.empty() && stopped.blender.empty());
    CHECK_FALSE(fs::exists(parent / "stopped" / "stopped.glb"));
    // A run that ends while the .fbx is written leaves no cut-off file.
    vrc.cancel = nullptr;
    const VrchatModelReport crashed = export_vrchat_model(vrchat_quad(), parent.string(), "crash", 123, vrc);
    CHECK(crashed.fbx.empty());
    CHECK_FALSE(fs::exists(parent / "crash" / "crash.fbx"));
    // Without Blender there is one step, so no number.
    castlemist::core::JobProgress alone;
    VrchatOptions none;
    none.blender_exe = "-";
    none.progress = &alone;
    CHECK(export_vrchat_model(vrchat_quad(), parent.string(), "alone", 123, none).ok);
    CHECK_EQ(castlemist::core::job_step_text(alone.state()), std::string("Saving the model and its textures"));
    fs::remove_all(parent);
}

CM_TEST(export, unstartable_blender_log_says_why) {
    const fs::path parent = fs::temp_directory_path() / "cm_vrchat_model_nostart_test";
    fs::remove_all(parent);
    fs::create_directories(parent);
    const fs::path script = parent / "script.py";
    std::ofstream(script) << "\n";
    VrchatOptions vrc;
    vrc.blender_exe = (parent / "no such blender.exe").string();
    vrc.script = script.string();
    const VrchatModelReport r = export_vrchat_model(vrchat_quad(), parent.string(), "Test Quad", 123, vrc);
    CHECK(r.ok);
    CHECK(r.fbx.empty());
    CHECK(r.blender.find("could not start Blender") != std::string::npos);
    CHECK(slurp(r.blenderLog).find("could not start Blender") != std::string::npos);
    fs::remove_all(parent);
}

// Skill effects: a folder of .glb files with no world manifest still goes to Blender (the
// stand-in exits 2, so the call fails, but past the manifest check and with Blender's reason).
CM_TEST(export, folder_to_fbx_needs_no_manifest) {
    const fs::path dir = fs::temp_directory_path() / "cm_folder_fbx_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "models" / "1");
    std::ofstream(dir / "models" / "1" / "1.glb") << "glb";
    std::string log;
    const bool ok = castlemist::ripper::convert_folder_to_fbx(dir.string(), log, "C:\\Windows\\System32\\where.exe");
    CHECK_FALSE(ok);
    CHECK(log.find("manifest") == std::string::npos);
    CHECK(log.find("exited with 2") != std::string::npos);
    fs::remove_all(dir);
}

// Review M4: find_blender picks the numerically newest "Blender <v>" folder.
CM_TEST(export, blender_folder_order_is_numeric) {
    using castlemist::ripper::blender_folder_newer;
    CHECK(blender_folder_newer("Blender 4.10", "Blender 4.5"));
    CHECK_FALSE(blender_folder_newer("Blender 4.5", "Blender 4.10"));
    CHECK(blender_folder_newer("Blender 5.0", "Blender 4.10"));
    CHECK(blender_folder_newer("Blender 4.5", "Blender 4.1"));
    CHECK_FALSE(blender_folder_newer("Blender 4.5", "Blender 4.5"));
    CHECK(blender_folder_newer("Blender 4.5.1", "Blender 4.5"));
}

CM_TEST(export, blender_preferences_override_and_restore_auto_detection) {
    const auto automatic = find_blender();
    const auto dir = scratch("blender_prefs");
    struct Restore {
        fs::path dir;
        ~Restore() {
            set_blender_locations({}, {});
            std::error_code error;
            fs::remove_all(dir, error);
        }
    } restore{dir};

    const auto executable = dir / "blender.exe";
    std::ofstream(executable) << "finder fixture";
    set_blender_locations(executable, dir);
    const auto utf8 = executable.u8string();
    CHECK_EQ(find_blender(), std::string(utf8.begin(), utf8.end()));

    // The converter should report the missing script in the selected folder
    // before attempting to launch Blender.
    std::string log;
    CHECK_FALSE(convert_folder_to_fbx(dir.string(), log));
    CHECK(log.find("castlemist_world.py") != std::string::npos);
    CHECK(log.find("cm_test_ripper_blender_prefs") != std::string::npos);

    set_blender_locations({}, {});
    CHECK_EQ(find_blender(), automatic);
}
