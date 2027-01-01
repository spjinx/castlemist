/// @file
/// @brief Tests for character looks (ripper/look.h): palette table and names.

#include "test_framework.h"

#include "castlemist/ripper/dye.h"
#include "castlemist/ripper/look.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace castlemist::ripper;

CM_TEST(look, names_creator_and_dye_colours) {
    CHECK_EQ(color_name(1097), std::string("Banana"));          // sylvari skin
    CHECK_EQ(color_name(80), std::string("Midnight Green"));    // sylvari hair (a dye too)
    CHECK_EQ(color_name(1513), std::string("Aquamarine"));      // makeover-kit eye colour
    CHECK_EQ(color_name(975), std::string("Dark Pine"));        // sylvari pattern
    CHECK_EQ(color_name(1), std::string("Dye Remover"));        // API dye
    CHECK(color_name(999999).empty());
}

CM_TEST(look, the_games_shaders_glow_only_with_a_glow_colour) {
    AssemblyOptions o;
    CHECK((shader_glow(o) == std::array<float, 4>{}));
    o.glow_rgb = std::array<uint8_t, 3>{255, 173, 0};
    o.glow_swatch = std::array<uint8_t, 3>{90, 61, 0};   // the dim swatch: the shader brightens it
    o.glow_intensity = 0.5f;
    CHECK((shader_glow(o) == std::array<float, 4>{90 / 255.0f, 61 / 255.0f, 0, 0.5f}));
    o.glow_intensity = 1.9f;   // the game's own strongest is 2
    CHECK_NEAR(shader_glow(o)[3], 1.9, 1e-6);
    o.glow_intensity = 5;
    CHECK_NEAR(shader_glow(o)[3], 2.0, 1e-6);
    o.glow_intensity = 0;
    CHECK((shader_glow(o) == std::array<float, 4>{}));
}

CM_TEST(look, an_eye_without_a_chosen_colour_has_a_new_characters) {
    // Its texture is only the base for the colour: a Charr's eyes came out bright red.
    for (const char* race : {"Asura", "Charr", "Human", "Norn", "Sylvari"}) {
        AssemblyOptions chosen, fresh;
        castlemist::character::CharacterLook look;
        look.skin_color = 494;
        apply_look(chosen, look, race, "Male");
        apply_first_colours(fresh, race, "Male", false);
        CHECK(chosen.eye_tint && fresh.eye_tint);
        CHECK_EQ(chosen.eye_tint->hue, fresh.eye_tint->hue);
        CHECK_EQ(chosen.eye_tint->lightness, fresh.eye_tint->lightness);
    }
}

CM_TEST(look, a_plain_body_is_not_white) {
    // The first skin of a palette is its lightest: a Charr's was so white that daylight on a map washed it out.
    for (const char* race : {"Asura", "Charr", "Human", "Norn"}) {
        AssemblyOptions fresh;
        apply_first_colours(fresh, race, "Male", false);
        CHECK(fresh.skin_tint && fresh.hair_tint);
        const std::array<uint8_t, 3> paint{128, 90, 70};
        const auto rgb = apply_dye(dye_matrix(*fresh.skin_tint), paint);
        CHECK(*std::max_element(rgb.begin(), rgb.end()) < 150);
    }
    AssemblyOptions charr;
    apply_first_colours(charr, "Charr", "Female", false);
    CHECK_EQ(charr.skin_tint->saturation, charr.hair_tint->saturation);   // the mane goes with the fur
}

CM_TEST(look, race_palettes_cover_every_playable_race) {
    RacePalettes s = race_palettes("Sylvari", "Female");
    CHECK_EQ(s.skin, 70u);
    CHECK_EQ(s.hair, 50u);
    CHECK_EQ(s.eye, 25u);
    CHECK_EQ(s.pattern, 75u);
    CHECK_EQ(s.glow, 52u);
    CHECK_EQ(race_palettes("Norn", "Male").pattern, 66u);   // tattoos
    CHECK_EQ(race_palettes("Charr", "Female").hair, 57u);
    CHECK_EQ(race_palettes("Human", "Male").eye, 6u);
    CHECK_EQ(race_palettes("Asura", "Female").eye, 15u);
    CHECK_EQ(race_palettes("Kodan", "Male").skin, 0u);
}

CM_TEST(look, underwear_has_the_games_colours_by_race_and_sex) {
    using castlemist::character::DyeShift;
    const DyeShift skin{1, 2, 3, 4, 5};
    const auto ids = [&](const char* race, const std::optional<DyeShift>& tint) {
        std::vector<std::pair<int, uint32_t>> out;
        for (const auto& d : underwear_dyes(race, tint)) {
            CHECK(d.shift.has_value());
            CHECK_EQ(d.color_name, d.color_id ? color_name(d.color_id) : std::string());
            out.emplace_back(d.slot, d.color_id);
        }
        return out;
    };
    using Ids = std::vector<std::pair<int, uint32_t>>;
    CHECK(ids("AsuraMale", skin) == (Ids{{0, 9}, {1, 10}}));
    CHECK(ids("CharrFemale", skin) == (Ids{{0, 447}}));
    CHECK(ids("HumanMale", skin) == (Ids{{0, 39}}));
    CHECK(ids("NornMale", {}) == (Ids{{0, 465}, {1, 81}}));
    CHECK(ids("SylvariFemale", skin) == (Ids{{0, 0}, {1, 370}, {2, 93}}));
    CHECK(ids("SylvariFemale", {}) == (Ids{{1, 370}, {2, 93}}));   // the first channel stays as the texture is
    CHECK(underwear_dyes("SylvariMale", skin)[0].shift->hue == skin.hue);
    CHECK(ids("KodanMale", skin).empty());
}

CM_TEST(look, eye_swatches_use_the_iris_red_when_the_palette_has_no_base) {
    castlemist::cmap::Palette eyes;  // base 0,0,0
    castlemist::cmap::PaletteColor plain{1, {castlemist::cmap::ColorShift{}}};
    CHECK(swatch_rgb(eyes, plain) == (std::array<uint8_t, 3>{192, 0, 0}));
}

#include "castlemist/ripper/thumbnail.h"

CM_TEST(look, thumbnail_draws_a_textured_front_facing_triangle) {
    ModelPreview m;
    ModelMeshCPU mesh;
    auto vert = [](float x, float z) {
        GVertex v{};
        v.px = x; v.py = 0; v.pz = z;  // in the x/-z plane, facing the camera (-y)
        v.ny = -1;
        v.u = 0.5f; v.v = 0.5f;
        return v;
    };
    mesh.vertices = {vert(-1, 1), vert(1, 1), vert(0, -1)};
    mesh.indices = {0, 1, 2};
    m.meshes.push_back(mesh);
    ModelMaterialCPU mat;
    mat.diffuseTex = 0;
    m.materials.push_back(mat);
    ModelTextureCPU tex;
    tex.width = tex.height = 1;
    tex.rgba = {200, 20, 20, 255};
    m.textures.push_back(tex);
    ImageRgba img = render_thumbnail(m, 32);
    const uint8_t* c = img.px.data() + (16 * 32 + 16) * 4;  // the middle: inside the triangle
    CHECK(c[0] > 100 && c[1] < 60);                          // textured red, lit
    const uint8_t* corner = img.px.data();
    CHECK_EQ(int(corner[0]), 118);                           // background
}

namespace {

// A curved sheet of n x n squares, about one unit wide around (cx, 0, cz).
ModelMeshCPU sheet(float cx = 0, float cz = 0, int n = 20) {
    ModelMeshCPU m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            GVertex v{};
            v.px = cx + static_cast<float>(i) / n - 0.5f;
            v.pz = cz + static_cast<float>(j) / n - 0.5f;
            v.ny = -1;
            v.u = static_cast<float>(i) / n;
            v.v = static_cast<float>(j) / n;
            m.vertices.push_back(v);
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const auto a = static_cast<uint32_t>(j * (n + 1) + i), b = a + n + 1;
            m.indices.insert(m.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    return m;
}

struct DrawnBox { int x0 = 1000, x1 = -1, y0 = 1000, y1 = -1; };
// The pixels the model covers, on a clear background.
DrawnBox drawn_box(const ModelPreview& m, bool frame_drawn, int size = 100) {
    ThumbnailView v = front_view();
    v.background = {0, 0, 0, 0};
    v.frame_drawn = frame_drawn;
    const ImageRgba img = render_thumbnail(m, size, v);
    DrawnBox b;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            if (img.px[(static_cast<size_t>(y) * size + x) * 4 + 3]) {
                b.x0 = std::min(b.x0, x); b.x1 = std::max(b.x1, x);
                b.y0 = std::min(b.y0, y); b.y1 = std::max(b.y1, y);
            }
    return b;
}
bool fills(const DrawnBox& b) { return b.x0 >= 4 && b.x0 <= 8 && b.x1 >= 91 && b.x1 <= 95 && b.y0 >= 4 && b.y0 <= 8 && b.y1 >= 91 && b.y1 <= 95; }

GVertex at(float x, float z) {
    GVertex v{};
    v.px = x;
    v.pz = z;
    v.ny = -1;
    return v;
}

} // namespace

CM_TEST(look, frame_drawn_ignores_vertices_nothing_uses) {
    ModelPreview m;
    m.meshes = {sheet()};
    CHECK(fills(drawn_box(m, false)));
    CHECK(fills(drawn_box(m, true)));
    m.meshes[0].vertices.push_back(at(9, 4));             // in no triangle
    m.meshes.push_back({});
    m.meshes[1].vertices = {at(-30, 0), at(0, 50)};       // a mesh with no triangle at all
    CHECK(fills(drawn_box(m, true)));
    // The character tiles' framing keeps counting them: hidden parts hold their place.
    const DrawnBox tile = drawn_box(m, false);
    CHECK(tile.x1 - tile.x0 < 10);
}

CM_TEST(look, frame_drawn_leaves_out_far_strays_but_no_long_parts) {
    // Two scraps and a spike far away, in different directions.
    ModelPreview m;
    m.meshes = {sheet()};
    ModelMeshCPU& mesh = m.meshes[0];
    auto add = [&](std::array<GVertex, 3> t) {
        for (const GVertex& v : t) {
            mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
            mesh.vertices.push_back(v);
        }
    };
    add({at(40, 0), at(40.1f, 0), at(40, 0.1f)});
    add({at(0, -25), at(0.1f, -25), at(0, -25.1f)});
    mesh.vertices.push_back(at(-60, 10));
    mesh.indices.insert(mesh.indices.end(), {0, 1, static_cast<uint32_t>(mesh.vertices.size() - 1)});
    const DrawnBox strays = drawn_box(m, true);
    CHECK(strays.x1 - strays.x0 >= 85 && strays.y1 - strays.y0 >= 85);
    // A staff: a detailed head on a long plain shaft of two triangles. All of it shows.
    m.meshes = {sheet()};
    ModelMeshCPU& staff = m.meshes[0];
    const auto n = static_cast<uint32_t>(staff.vertices.size());
    staff.vertices.insert(staff.vertices.end(), {at(0, 8), at(0.05f, 8)});
    staff.indices.insert(staff.indices.end(), {430, 431, n, 431, n, n + 1});
    const DrawnBox all = drawn_box(m, true);
    CHECK(all.y0 >= 4 && all.y0 <= 8 && all.y1 >= 91 && all.y1 <= 95);
    CHECK(all.x1 - all.x0 < 20);
    // Many small pieces side by side are the model, not strays.
    m.meshes.clear();
    for (int i = 0; i < 150; ++i) m.meshes.push_back(sheet(static_cast<float>(i % 15) * 1.5f, static_cast<float>(i / 15) * 1.5f, 1));
    const DrawnBox pieces = drawn_box(m, true);
    CHECK(pieces.x0 >= 4 && pieces.x0 <= 8 && pieces.x1 >= 91 && pieces.x1 <= 95);
}

CM_TEST(look, frame_drawn_closes_in_on_what_the_alpha_leaves) {
    ModelPreview m;
    m.meshes = {sheet()};
    m.materials.resize(1);
    m.materials[0].diffuseTex = 0;
    ModelTextureCPU& t = m.textures.emplace_back();
    t.width = t.height = 4;
    for (int i = 0; i < 16; ++i) t.rgba.insert(t.rgba.end(), {200, 200, 200, static_cast<uint8_t>(i == 0 ? 255 : 0)});
    const DrawnBox tile = drawn_box(m, false), close = drawn_box(m, true);
    CHECK(tile.x1 - tile.x0 < 30);   // one texel of sixteen
    CHECK(fills(close));
}

CM_TEST(look, views_stay_upright_and_unmirrored) {
    const ThumbnailView f = front_view();
    CHECK_NEAR(f.right[0], 1.0, 1e-6);   // the default basis
    CHECK_NEAR(f.up[2], -1.0, 1e-6);
    const ThumbnailView s = side_view();
    CHECK_NEAR(s.forward[0], -1.0, 1e-6);
    CHECK_NEAR(s.up[2], -1.0, 1e-6);
    const ThumbnailView t = three_quarter_top_view();
    CHECK(t.forward[2] > 0.5);            // looking down (+Z is down)
    CHECK(t.up[2] < -0.5);                // still upright
    const float dot = t.up[0] * t.forward[0] + t.up[1] * t.forward[1] + t.up[2] * t.forward[2];
    CHECK_NEAR(dot, 0.0, 1e-5);
}

// A card for a head, 60 away from the portrait's eye: as large as the game's lens makes it, and in the middle.
CM_TEST(look, portrait_is_taken_from_the_models_own_points) {
    ModelPreview m;
    m.meshes.push_back(sheet(0, -90, 8));
    for (GVertex& v : m.meshes[0].vertices) {
        v.px *= 10;
        v.pz = -90 + (v.pz + 90) * 10;
    }
    CHECK(render_portrait(m, 100).px.empty());   // no points
    const struct { const char* name; float at[3]; } bones[] = {
        {"head", {0, 0, -90}}, {"PortraitCamL", {0, -60, -90}}, {"PortraitAimL", {0, -59, -90}},
        {"PortraitCamR", {60, 0, -90}}, {"PortraitAimR", {59, 0, -90}}};
    for (const auto& b : bones) {
        ModelJoint j;
        j.name = b.name;
        for (int k = 0; k < 3; ++k) j.pos[k] = j.localPos[k] = b.at[k];
        for (float& q : j.localQuat) q = 0;
        j.localQuat[3] = 1;
        for (int k = 0; k < 9; ++k) j.localScale[k] = k % 4 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -b.at[k];
        m.joints.push_back(j);
    }
    ThumbnailView v;
    v.background = {0, 0, 0, 0};
    const ImageRgba img = render_portrait(m, 100, 0, v);
    CHECK(img.w == 100 && img.h == 100);
    int x0 = 100, x1 = -1, y0 = 100, y1 = -1;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x)
            if (img.px[(static_cast<size_t>(y) * img.w + x) * 4 + 3] > 127) {
                x0 = std::min(x0, x); x1 = std::max(x1, x);
                y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
    // 10 of the 21.55 the picture is wide there
    CHECK(std::abs(x1 - x0 + 1 - 46) <= 1 && std::abs(y1 - y0 + 1 - 46) <= 1);
    CHECK(std::abs(x0 + x1 - 99) <= 1 && std::abs(y0 + y1 - 99) <= 1);
    // From the other point the card is seen edge on.
    const ImageRgba side = render_portrait(m, 100, 1, v);
    CHECK(std::all_of(side.px.begin(), side.px.end(), [](uint8_t c) { return c == 0; }));
    CHECK(render_portrait(m, 100, 7, v).px == side.px);   // no such one: the last

    // A list takes it only when it shows something where the head is.
    ThumbnailView whole = three_quarter_top_view();
    whole.frame_drawn = true;
    CHECK(render_list_picture(m, 100).px == render_portrait(m, 100, 0, whole).px);
    CHECK(render_list_picture(m, 100, ListHead::None).px == render_thumbnail(m, 100, whole).px);
    ModelPreview mount = m;   // the same with a seat: all of it
    mount.joints[0].name = "actionpoint:MountA";
    CHECK(render_list_picture(mount, 100).px == render_thumbnail(mount, 100, whole).px);
    CHECK(render_list_picture(mount, 100, ListHead::All).px == render_portrait(mount, 100, 0, whole).px);
    for (GVertex& q : m.meshes[0].vertices) q.pz += 60;   // a boot
    CHECK(render_list_picture(m, 100).px == render_thumbnail(m, 100, whole).px);
}

CM_TEST(look, missing_thumbnail_is_a_crossed_out_tile) {
    const ImageRgba img = missing_thumbnail(40);
    CHECK(is_missing_thumbnail(img));
    CHECK(!is_missing_thumbnail(render_thumbnail(ModelPreview{}, 40)));  // an empty picture is not crossed out
    CHECK(!is_missing_thumbnail(ImageRgba{}));
    CHECK_EQ(img.w, 40);
    CHECK_EQ(img.h, 40);
    CHECK_EQ(int(img.px[0]), 118);                              // the corner: background
    const uint8_t* mid = img.px.data() + (20 * 40 + 20) * 4;    // the middle: on the cross, darker
    CHECK(mid[0] < 100);
}

CM_TEST(look, glow_goes_onto_a_copy_of_the_diffuse) {
    // The preview renderer draws no emissive textures (bug: the glow slider did nothing there).
    ModelPreview m;
    auto tex = [](uint8_t r, uint8_t g, uint8_t b) {
        ModelTextureCPU t;
        t.width = t.height = 2;
        for (int i = 0; i < 4; ++i) t.rgba.insert(t.rgba.end(), {r, g, b, 255});
        return t;
    };
    m.textures = {tex(100, 100, 100), tex(200, 10, 0)};
    ModelMaterialCPU lit, plain;
    lit.diffuseTex = 0;
    lit.emissiveTex = 1;
    plain.index = 1;
    plain.diffuseTex = 0;
    m.materials = {lit, plain};
    CHECK_EQ(glow_into_diffuse(m), 1);
    CHECK_EQ(m.materials[1].diffuseTex, 0);                   // no glow: untouched
    const int t = m.materials[0].diffuseTex;
    CHECK(t == 2);
    CHECK_EQ(int(m.textures[2].rgba[0]), 255);                // 100 + 200, clamped
    CHECK_EQ(int(m.textures[2].rgba[1]), 110);
    CHECK_EQ(int(m.textures[0].rgba[0]), 100);                // the shared diffuse itself is kept
}

#include "castlemist/ripper/vrchat.h"

CM_TEST(vrchat, humanoid_names_follow_unity) {
    CHECK_EQ(humanoid_name("bone:COG"), std::string("Hips"));
    CHECK_EQ(humanoid_name("bone:Spine03"), std::string("Chest"));  // the shoulders' and neck's parent
    CHECK(humanoid_name("bone:Spine02").empty());                   // folded into Spine
    CHECK_EQ(humanoid_name("bone:ShoulderL"), std::string("LeftUpperArm"));
    CHECK_EQ(humanoid_name("bone:KneeR"), std::string("RightLowerLeg"));
    CHECK_EQ(humanoid_name("bone:PinkyL02"), std::string("LeftLittleIntermediate"));
    CHECK_EQ(humanoid_name("bone:EyeR"), std::string("RightEye"));
    CHECK(humanoid_name("bone:Hair01").empty());
    CHECK_EQ(humanoid_name("bone:Jaw"), std::string("JawBone"));  // the exported name; the manifest maps it as Jaw
}

CM_TEST(vrchat, prepares_merges_prunes_and_renames) {
    ModelPreview m;
    auto joint = [](const char* n, int parent) { ModelJoint j; j.name = n; j.parent = parent; return j; };
    m.joints = {joint("bone:root", -1), joint("bone:COG", 0), joint("actionpoint:BodyCam", 0), joint("bone:Hair01", 1),
                joint("bone:Hair02", 3)};
    auto mesh = [](uint32_t bone) {
        ModelMeshCPU me;
        GVertex v{};
        v.bidx[0] = bone;
        v.bwt[0] = 1;
        me.vertices = {v, v, v};
        me.indices = {0, 1, 2};
        me.hasSkin = true;
        return me;
    };
    m.meshes = {mesh(1), mesh(4)};  // same material: merged
    m.materials.resize(1);
    m.materials[0].materialName = "import2:AmatShader1";
    const std::vector<std::string> chains = make_vrchat_ready(m);
    CHECK_EQ(m.meshes.size(), size_t{1});
    CHECK_EQ(m.meshes[0].vertices.size(), size_t{6});
    CHECK_EQ(m.joints.size(), size_t{4});               // the unweighted camera point is gone
    CHECK_EQ(m.joints[1].name, std::string("Hips"));
    CHECK_EQ(m.joints[2].name, std::string("Hair01"));  // kept: an ancestor of a weighted bone
    CHECK_EQ(m.materials[0].materialName, std::string("AmatShader1"));
    CHECK_EQ(chains.size(), size_t{1});
    CHECK_EQ(chains[0], std::string("Hair01"));
    CHECK_EQ(m.meshes[0].vertices[3].bidx[0], 3u);       // Hair02, remapped
}

CM_TEST(vrchat, clip_tracks_follow_the_renamed_joints) {
    ModelPreview m;
    auto joint = [](const char* n, int parent) { ModelJoint j; j.name = n; j.parent = parent; return j; };
    m.joints = {joint("bone:root", -1), joint("bone:COG", 0), joint("bone:Hair01", 1)};
    ModelMeshCPU me;
    GVertex v{};
    v.bidx[0] = 2;
    v.bwt[0] = 1;
    me.vertices = {v, v, v};
    me.indices = {0, 1, 2};
    me.hasSkin = true;
    m.meshes = {me};
    m.materials.resize(1);
    castlemist::granny::Anim clip;
    for (const char* n : {"bone:COG", "bone:Hair01", "bone:Gone"}) {
        castlemist::granny::Track t;
        t.name = n;
        clip.tracks.push_back(t);
    }
    m.animClips = {clip};
    make_vrchat_ready(m);
    CHECK_EQ(m.animClips[0].tracks.size(), size_t{2});  // bone:Gone (no joint) is dropped, never renamed into one
    if (m.animClips[0].tracks.size() < 2) return;
    CHECK_EQ(m.animClips[0].tracks[0].name, std::string("Hips"));
    CHECK_EQ(m.animClips[0].tracks[1].name, std::string("Hair01"));
}

// ---------------------------------------------------------------- avatar manifest (G2-T2)

#include "castlemist/ripper/avatar_manifest.h"
#include "castlemist/ripper/face_morphs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

namespace {

// A small head-and-spine rig in GW2 space (up is -Z, the face looks along -Y): the
// folded spine and pelvis, eyes, the face bones the VRChat keys move, a hair chain,
// two unweighted actionpoints and an unweighted extra bone.
ModelPreview avatar_rig() {
    ModelPreview m;
    auto joint = [](const char* n, int parent, float x, float y, float z) {
        ModelJoint j;
        j.name = n;
        j.parent = parent;
        j.pos[0] = x;
        j.pos[1] = y;
        j.pos[2] = z;
        j.invWorld[12] = -x;  // translation only: model -> bone (row vectors)
        j.invWorld[13] = -y;
        j.invWorld[14] = -z;
        return j;
    };
    m.joints = {
        joint("bone:root", -1, 0, 0, 0),            // 0
        joint("bone:COG", 0, 0, 0, -40),            // 1  Hips
        joint("bone:Pelvis", 1, 0, 0, -39),         // 2  folded into Hips
        joint("bone:Spine01", 1, 0, 0, -44),        // 3  Spine
        joint("bone:Spine02", 3, 0, 0, -48),        // 4  folded into Spine
        joint("bone:Spine03", 4, 0, 0, -52),        // 5  Chest
        joint("bone:Neck01", 5, 0, 0, -56),         // 6
        joint("bone:Head", 6, 0, 0, -60),           // 7
        joint("bone:EyeL", 7, 1.25f, -3, -62),      // 8
        joint("bone:EyeR", 7, -1.25f, -3, -62),     // 9
        joint("bone:Jaw", 7, 0, -1, -58),           // 10 JawBone (humanoid Jaw)
        joint("bone:MouthTop", 7, 0, -3.5f, -59),   // 11
        joint("bone:MouthL", 7, 1, -3.4f, -58.5f),  // 12
        joint("bone:EyelidUpperL", 7, 1.25f, -3.3f, -62.4f),  // 13
        joint("bone:EyelidUpperR", 7, -1.25f, -3.3f, -62.4f), // 14
        joint("bone:Hair01", 7, 0, 2, -63),         // 15
        joint("bone:Hair02", 15, 0, 3, -60),        // 16
        joint("actionpoint:RightHand", 5, -10, 0, -45),  // 17 unweighted
        joint("actionpoint:BodyCam", 0, 0, -50, -60),    // 18 unweighted
        joint("bone:Unused", 7, 0, 0, -61),         // 19 unweighted, not humanoid
    };
    auto mesh = [&](const char* name, uint32_t material, std::vector<uint32_t> bones) {
        ModelMeshCPU me;
        me.meshName = name;
        me.materialIndex = material;
        me.hasSkin = true;
        for (uint32_t b : bones) {
            GVertex v{};
            const ModelJoint& j = m.joints[b];
            v.px = j.pos[0] + 0.3f;  // off the pivot in every axis, so any turn moves it
            v.py = j.pos[1] - 0.4f;
            v.pz = j.pos[2] + 0.5f;
            v.bidx[0] = b;
            v.bwt[0] = 1;
            me.vertices.push_back(v);
        }
        for (uint32_t i = 0; i + 2 < me.vertices.size(); i += 3) me.indices.insert(me.indices.end(), {i, i + 1, i + 2});
        me.vertexCount = static_cast<uint32_t>(me.vertices.size());
        return me;
    };
    m.meshes = {mesh("Body", 0, {1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14}), mesh("Hair", 1, {15, 16, 7})};
    m.materials.resize(2);
    m.materials[0].materialName = "import2:BodyAtlas";
    m.materials[1].materialName = "import2:CharacterAtlas";
    return m;
}

// The subset of JSON Schema avatar-manifest.schema.json uses. Every keyword anywhere in
// the schema ($defs included) must be one this implements, so the schema cannot quietly
// grow past what this checks. A "$ref" applies its target and then its siblings
// (Draft 2020-12: "$ref" is one assertion among the others).
struct MiniSchema {
    const nlohmann::json& root;
    std::vector<std::string> errors;
    bool audited = false;

    static const std::set<std::string>& known() {
        static const std::set<std::string> k = {"$schema", "$id", "title", "description", "$defs", "$ref",
                                                "type", "const", "enum", "required", "properties",
                                                "additionalProperties", "items", "minItems", "maxItems",
                                                "minimum", "maximum"};
        return k;
    }

    // Walks every subschema: unknown keywords anywhere are errors.
    void audit(const nlohmann::json& s, const std::string& at) {
        if (!s.is_object()) return;
        for (auto it = s.begin(); it != s.end(); ++it) {
            if (!known().count(it.key())) errors.push_back(at + ": schema keyword not implemented: " + it.key());
            if ((it.key() == "properties" || it.key() == "$defs") && it.value().is_object())
                for (auto p = it.value().begin(); p != it.value().end(); ++p) audit(p.value(), at + "/" + it.key() + "/" + p.key());
            else if (it.key() == "items" || it.key() == "additionalProperties")
                audit(it.value(), at + "/" + it.key());
        }
    }

    const nlohmann::json* target(const nlohmann::json& s) {
        const std::string ref = s["$ref"];
        const std::string prefix = "#/$defs/";
        if (ref.rfind(prefix, 0) != 0 || !root.contains("$defs") || !root["$defs"].contains(ref.substr(prefix.size()))) {
            errors.push_back("unresolved $ref " + ref);
            return nullptr;
        }
        return &root["$defs"][ref.substr(prefix.size())];
    }

    static bool is_type(const nlohmann::json& v, const std::string& t) {
        if (t == "object") return v.is_object();
        if (t == "array") return v.is_array();
        if (t == "string") return v.is_string();
        if (t == "integer") return v.is_number_integer();
        if (t == "number") return v.is_number();
        if (t == "boolean") return v.is_boolean();
        if (t == "null") return v.is_null();
        return false;
    }

    void check(const nlohmann::json& v, const nlohmann::json& s, const std::string& at) {
        if (!audited) {
            audited = true;
            audit(root, "#");
        }
        if (!s.is_object()) return;
        if (s.contains("$ref"))
            if (const nlohmann::json* t = target(s)) check(v, *t, at);
        if (s.contains("type")) {
            bool ok = false;
            if (s["type"].is_string()) ok = is_type(v, s["type"]);
            else
                for (const auto& t : s["type"]) ok = ok || is_type(v, t);
            if (!ok) {
                errors.push_back(at + ": wrong type");
                return;
            }
        }
        if (s.contains("const") && v != s["const"]) errors.push_back(at + ": not the const");
        if (s.contains("enum") && std::find(s["enum"].begin(), s["enum"].end(), v) == s["enum"].end())
            errors.push_back(at + ": not in enum");
        if (s.contains("minimum") && v.is_number() && v.get<double>() < s["minimum"].get<double>())
            errors.push_back(at + ": below minimum");
        if (s.contains("maximum") && v.is_number() && v.get<double>() > s["maximum"].get<double>())
            errors.push_back(at + ": above maximum");
        if (v.is_object()) {
            if (s.contains("required"))
                for (const auto& r : s["required"])
                    if (!v.contains(r.get<std::string>())) errors.push_back(at + ": missing " + r.get<std::string>());
            for (auto it = v.begin(); it != v.end(); ++it) {
                if (s.contains("properties") && s["properties"].contains(it.key()))
                    check(it.value(), s["properties"][it.key()], at + "." + it.key());
                else if (s.contains("additionalProperties")) {
                    const auto& ap = s["additionalProperties"];
                    if (ap.is_boolean()) {
                        if (!ap.get<bool>()) errors.push_back(at + ": unexpected " + it.key());
                    } else {
                        check(it.value(), ap, at + "." + it.key());
                    }
                }
            }
        }
        if (v.is_array()) {
            if (s.contains("minItems") && v.size() < s["minItems"].get<size_t>()) errors.push_back(at + ": too few items");
            if (s.contains("maxItems") && v.size() > s["maxItems"].get<size_t>()) errors.push_back(at + ": too many items");
            if (s.contains("items"))
                for (size_t i = 0; i < v.size(); ++i) check(v[i], s["items"], at + "[" + std::to_string(i) + "]");
        }
    }
};

nlohmann::json load_schema() {
    std::ifstream f(std::string(CM_TEST_DATA_DIR) + "/../../tools/unity/CastlemistAvatar/avatar-manifest.schema.json");
    std::stringstream ss;
    ss << f.rdbuf();
    return nlohmann::json::parse(ss.str(), nullptr, false);
}

std::string to_of(const nlohmann::json& manifest, const std::string& original) {
    for (const auto& j : manifest["joints"])
        if (j["original"] == original) return j["to"];
    return "<missing>";
}

std::string test_dir(const char* name) {
    std::error_code ec;
    const std::filesystem::path p = std::filesystem::temp_directory_path(ec) / name;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p, ec);
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// The JSON chunk of a .glb.
nlohmann::json glb_json(const std::string& path) {
    std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.size() < 20) return nullptr;
    uint32_t n = 0;
    std::memcpy(&n, b.data() + 12, 4);
    if (b.size() < 20 + static_cast<size_t>(n)) return nullptr;
    return nlohmann::json::parse(b.begin() + 20, b.begin() + 20 + n, nullptr, false);
}

// Writes the prepared model as `<dir>/<stem>.glb` with the avatar export's root and
// clips, and fills prep's meshes and clips from what the writer reports. Returns the
// .glb's JSON, so a test can check the manifest against the file itself.
nlohmann::json export_and_describe(const ModelPreview& m, const std::string& dir, const std::string& stem,
                                   const std::vector<std::pair<std::string, std::string>>& maps, VrchatPrep& prep) {
    castlemist::exportgltf::GltfExportOptions g;
    g.rootRotation = {0.0, -0.70710678, 0.70710678, 0.0};
    g.rootScale = 0.0254;
    g.animFps = 30;
    const std::string glb = dir + "/" + stem + ".glb";
    const castlemist::exportgltf::GltfExportResult r = castlemist::exportgltf::export_model_gltf(m, glb, g);
    CHECK(r.ok);
    std::vector<AvatarClip> clips;
    for (size_t i = 0; i < m.animClips.size(); ++i)
        clips.push_back({m.animClips[i].name, m.animClips[i].duration, i < m.animClipTokens.size() ? m.animClipTokens[i] : 0});
    describe_avatar_export(m, r, maps, clips, prep);
    return glb_json(glb);
}

} // namespace

CM_TEST(vrchat, avatar_prep_leaves_the_model_unchanged) {
    ModelPreview a = avatar_rig(), b = avatar_rig();
    const std::vector<std::string> ca = make_vrchat_ready(a);
    VrchatPrep prep;
    const std::vector<std::string> cb = make_vrchat_ready(b, &prep);
    CHECK(prep.valid);
    CHECK(ca == cb);
    CHECK_EQ(a.joints.size(), b.joints.size());
    for (size_t i = 0; i < std::min(a.joints.size(), b.joints.size()); ++i) {
        CHECK_EQ(a.joints[i].name, b.joints[i].name);
        CHECK_EQ(a.joints[i].parent, b.joints[i].parent);
    }
    CHECK_EQ(a.meshes.size(), b.meshes.size());
    for (size_t i = 0; i < std::min(a.meshes.size(), b.meshes.size()); ++i) {
        CHECK_EQ(a.meshes[i].vertices.size(), b.meshes[i].vertices.size());
        for (size_t v = 0; v < std::min(a.meshes[i].vertices.size(), b.meshes[i].vertices.size()); ++v)
            CHECK(std::equal(a.meshes[i].vertices[v].bidx, a.meshes[i].vertices[v].bidx + 4, b.meshes[i].vertices[v].bidx));
        CHECK_EQ(a.meshes[i].morphs.size(), b.meshes[i].morphs.size());
    }
    // The unweighted actionpoints are pruned by default, as before.
    for (const ModelJoint& j : b.joints) CHECK(j.name.rfind("AP_", 0) != 0);
}

CM_TEST(vrchat, avatar_manifest_maps_every_joint_face_and_viewpoint) {
    ModelPreview m = avatar_rig();
    const ModelPreview input = m;
    VrchatPrep prep;
    const std::vector<std::string> chains = make_vrchat_ready(m, &prep);
    export_and_describe(m, test_dir("cm_test_avatar_manifest_maps"), "Avatar",
                        {{"BodyAtlas", "BodyAtlas - BaseColor.png"}}, prep);
    AvatarManifestInput in;
    in.prep = &prep;
    in.glb = "Avatar.glb";
    in.textures_dir = "Avatar Textures";
    const nlohmann::json j = avatar_manifest_json(in);

    CHECK_EQ(j["manifestVersion"].get<int>(), 1);
    // The joint map covers every input joint, once, in input order.
    CHECK_EQ(j["joints"].size(), input.joints.size());
    for (size_t i = 0; i < std::min(j["joints"].size(), input.joints.size()); ++i)
        CHECK_EQ(j["joints"][i]["original"].get<std::string>(), input.joints[i].name);
    std::set<std::string> exported;
    for (const ModelJoint& jt : m.joints) exported.insert(jt.name);
    size_t kept = 0;
    for (const auto& e : j["joints"]) {
        const std::string to = e["to"];
        if (to == "pruned") continue;
        if (to.rfind("folded-into:", 0) == 0) {
            // A folded joint names an exported joint: its parent's, or where that went.
            const std::string original = e["original"];
            int parent = -1;
            for (const ModelJoint& jt : input.joints)
                if (jt.name == original) parent = jt.parent;
            CHECK(parent >= 0);
            if (parent >= 0) {
                const std::string pto = to_of(j, input.joints[static_cast<size_t>(parent)].name);
                CHECK(to.substr(12) == pto || "folded-into:" + to.substr(12) == pto);
            }
            CHECK(!to.substr(12).empty());
            CHECK(exported.count(to.substr(12)) == 1);
            continue;
        }
        CHECK(exported.count(to) == 1);
        ++kept;
    }
    CHECK_EQ(kept, m.joints.size());
    CHECK_EQ(to_of(j, "bone:Spine02"), std::string("folded-into:Spine"));
    CHECK_EQ(to_of(j, "bone:Pelvis"), std::string("folded-into:Hips"));
    CHECK_EQ(to_of(j, "bone:COG"), std::string("Hips"));
    CHECK_EQ(to_of(j, "actionpoint:BodyCam"), std::string("pruned"));
    CHECK_EQ(to_of(j, "bone:Unused"), std::string("pruned"));

    // Humanoid: Unity bone -> GW2 joint. The jaw is the humanoid Jaw (owner Q8); its bone
    // keeps the exported name "JawBone".
    CHECK_EQ(j["humanoid"].value("Hips", ""), std::string("bone:COG"));
    CHECK_EQ(j["humanoid"].value("LeftEye", ""), std::string("bone:EyeL"));
    CHECK_EQ(j["humanoid"].value("Jaw", ""), std::string("bone:Jaw"));
    CHECK_FALSE(j["humanoid"].contains("JawBone"));
    CHECK_EQ(to_of(j, "bone:Jaw"), std::string("JawBone"));

    // Visemes and blink: what the meshes carry, equal to face_morphs' VRChat keys.
    std::vector<std::string> face;
    for (const auto& k : j["face"]["blink"]) face.push_back(k);
    for (const auto& k : j["face"]["visemes"]) face.push_back(k);
    CHECK(face == vrchat_face_key_names());
    CHECK_EQ(j["face"]["visemes"].size(),
             static_cast<size_t>(std::count_if(vrchat_face_key_names().begin(), vrchat_face_key_names().end(),
                                               [](const std::string& k) { return k.rfind("vrc.v_", 0) == 0; })));
    CHECK_EQ(j["face"]["blink"].size(), size_t{3});
    CHECK_EQ(j["face"]["mesh"].get<std::string>(), std::string("Body"));

    // The viewpoint lies between the eye joints (the midpoint, exported frame, metres).
    const auto& l = j["eyes"]["left"]["position"];
    const auto& r = j["eyes"]["right"]["position"];
    const auto& v = j["viewpoint"];
    CHECK(v.is_array() && v.size() == 3);
    for (size_t k = 0; k < 3 && v.is_array() && v.size() == 3; ++k) {
        const double lo = std::min(l[k].get<double>(), r[k].get<double>());
        const double hi = std::max(l[k].get<double>(), r[k].get<double>());
        CHECK(v[k].get<double>() >= lo - 1e-9 && v[k].get<double>() <= hi + 1e-9);
        CHECK_NEAR(v[k].get<double>(), (l[k].get<double>() + r[k].get<double>()) / 2, 1e-6);
    }
    CHECK_NEAR(v[0].get<double>(), 0.0, 1e-9);          // centred
    CHECK_NEAR(v[1].get<double>(), 62 * 0.0254, 1e-6);  // GW2 -Z is up
    CHECK_NEAR(v[2].get<double>(), 3 * 0.0254, 1e-6);   // GW2 -Y (the face) is +Z
    CHECK_EQ(j["eyes"]["left"]["bone"].get<std::string>(), std::string("LeftEye"));

    // PhysBones: the returned roots, with members and kind.
    CHECK_EQ(j["physBones"].size(), chains.size());
    CHECK(!chains.empty());
    if (!chains.empty() && !j["physBones"].empty()) {
        CHECK_EQ(j["physBones"][0]["root"].get<std::string>(), chains[0]);
        CHECK_EQ(j["physBones"][0]["kind"].get<std::string>(), std::string("hair"));
        CHECK(j["physBones"][0]["members"] == nlohmann::json::array({"Hair01", "Hair02"}));
    }

    // Actionpoints: kept as transforms, hung from their nearest exported ancestor.
    CHECK_EQ(j["actionpoints"].size(), size_t{2});
    if (!j["actionpoints"].empty()) {
        const auto& ap = j["actionpoints"][0];
        CHECK_EQ(ap["name"].get<std::string>(), std::string("AP_RightHand"));
        CHECK_EQ(ap["parent"].get<std::string>(), std::string("Chest"));
        CHECK_FALSE(ap["inSkeleton"].get<bool>());
        CHECK_NEAR(ap["position"][0].get<double>(), -10 * 0.0254, 1e-6);
        CHECK_NEAR(ap["position"][1].get<double>(), 45 * 0.0254, 1e-6);
        // An unrotated bind is oriented as the avatar root: (0, -0.7071, 0.7071, 0) up to sign.
        CHECK_NEAR(ap["rotation"][0].get<double>(), 0.0, 1e-6);
        CHECK_NEAR(std::fabs(ap["rotation"][1].get<double>()), 0.70710678, 1e-6);
        CHECK_NEAR(ap["rotation"][1].get<double>(), -ap["rotation"][2].get<double>(), 1e-6);
        CHECK_NEAR(ap["rotation"][3].get<double>(), 0.0, 1e-6);
    }

    // Meshes and maps.
    CHECK_EQ(j["meshes"].size(), size_t{2});
    CHECK(j["materials"][0]["maps"] == nlohmann::json::array({"BodyAtlas - BaseColor.png"}));
    CHECK_EQ(j["files"]["textures"].get<std::string>(), std::string("Avatar Textures"));
    CHECK(j["clips"].empty());

    // The JSON validates against the checked-in schema.
    const nlohmann::json schema = load_schema();
    CHECK(schema.is_object());
    if (schema.is_object()) {
        MiniSchema ms{schema, {}};
        ms.check(j, schema, "$");
        for (const std::string& e : ms.errors) CHECK_EQ(e, std::string());
    }
}

CM_TEST(vrchat, keeps_listed_actionpoints_on_request) {
    ModelPreview m = avatar_rig();
    ModelPreview plain = avatar_rig();
    make_vrchat_ready(plain);
    VrchatPrep prep;
    make_vrchat_ready(m, &prep, kVrchatActionpoints);
    CHECK_EQ(m.joints.size(), plain.joints.size() + 1);  // AP_RightHand; BodyCam is not listed
    bool found = false;
    for (const ModelJoint& jt : m.joints)
        if (jt.name == "AP_RightHand") found = true;
    CHECK(found);
    AvatarManifestInput in;
    in.prep = &prep;
    const nlohmann::json j = avatar_manifest_json(in);
    CHECK_EQ(to_of(j, "actionpoint:RightHand"), std::string("AP_RightHand"));
    CHECK(j["actionpoints"][0]["inSkeleton"].get<bool>());
    CHECK_EQ(to_of(j, "actionpoint:BodyCam"), std::string("pruned"));
}

CM_TEST(vrchat, avatar_manifest_frame_clips_and_sources) {
    const float p[3] = {1, 2, 3};
    const std::array<double, 3> e = gw2_to_export(p, 1);
    CHECK_NEAR(e[0], 1, 1e-12);
    CHECK_NEAR(e[1], -3, 1e-12);
    CHECK_NEAR(e[2], -2, 1e-12);
    // A rotation as the .glb carries the joint node: root turn (assemble.cpp write_glb)
    // times the mirrored rotation (parts.cpp mirror_x: x, -y, -z, w). Equal up to sign.
    auto qmul = [](const std::array<double, 4>& a, const std::array<double, 4>& b) {
        return std::array<double, 4>{a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
                                     a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                                     a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
                                     a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    };
    const std::array<double, 4> root = {0.0, -0.70710678, 0.70710678, 0.0};
    const float samples[3][4] = {{0, 0, 0, 1}, {0, 0, -0.70710678f, 0.70710678f}, {0.1825742f, 0.3651484f, 0.5477226f, 0.7302967f}};
    for (const auto& q : samples) {
        const std::array<double, 4> got = gw2_rotation_to_export(q);
        const std::array<double, 4> want = qmul(root, {q[0], -q[1], -q[2], q[3]});
        const double dot = got[0] * want[0] + got[1] * want[1] + got[2] * want[2] + got[3] * want[3];
        CHECK_NEAR(std::fabs(dot), 1.0, 1e-5);
    }
    // joint_bind_rotation: a bone turned a quarter about +Z (its x axis along model +y).
    ModelJoint turned;
    const float inv3[3][3] = {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}};  // model -> bone, row vectors
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) turned.invWorld[r * 4 + c] = inv3[r][c];
    float qb[4];
    joint_bind_rotation(turned, qb);
    CHECK_NEAR(qb[0], 0, 1e-6);
    CHECK_NEAR(qb[1], 0, 1e-6);
    CHECK_NEAR(qb[2], 0.70710678, 1e-6);
    CHECK_NEAR(qb[3], 0.70710678, 1e-6);

    castlemist::character::CharacterManifest cm;
    cm.name = "Test";
    cm.race = "Sylvari";
    castlemist::character::ManifestPiece piece;
    piece.slot = "Coat";
    piece.skin_id = 42;
    piece.file_ids = {100, 200};
    castlemist::character::ManifestDye dye;
    dye.slot = 1;
    dye.color_id = 7;
    piece.dyes = {dye};
    cm.pieces = {piece};
    VrchatPrep prep;
    AvatarManifestInput in;
    in.character = &cm;
    in.prep = &prep;
    in.glb = "Test.glb";
    in.animations = true;
    const uint64_t u = 21;  // 'u', slot 0
    in.clips = {{"run", 1, u}, {"emote_loop", 2, u | (8ull << 60)}, {"emote_in", 1, u | (4ull << 60)}, {"x", 1, 0}};
    in.commit = "0123456789abcdef0123456789abcdef01234567";
    in.commit_dirty = true;
    const nlohmann::json j = avatar_manifest_json(in);
    CHECK(j["castlemistCommitDirty"].get<bool>());
    CHECK(avatar_manifest_json(AvatarManifestInput{})["castlemistCommitDirty"].is_null());
    CHECK_EQ(j["source"]["race"].get<std::string>(), std::string("Sylvari"));
    CHECK(j["source"]["pieces"][0]["fileIds"] == nlohmann::json::array({100, 200}));
    CHECK_EQ(j["source"]["pieces"][0]["dyes"][0]["colorId"].get<int>(), 7);
    CHECK_EQ(j["castlemistCommit"].get<std::string>(), in.commit);
    CHECK_EQ(j["clips"].size(), size_t{4});
    CHECK_EQ(j["clips"][0]["stance"].get<std::string>(), std::string("u"));
    CHECK(j["clips"][0]["loop"].is_null());  // a whole clip: the token does not say
    CHECK(j["clips"][1]["loop"].get<bool>());
    CHECK_FALSE(j["clips"][2]["loop"].get<bool>());
    CHECK(j["clips"][3]["stance"].is_null());
    CHECK(j["viewpoint"].is_null());  // no eyes
    const nlohmann::json schema = load_schema();
    if (schema.is_object()) {
        MiniSchema ms{schema, {}};
        ms.check(j, schema, "$");
        for (const std::string& err : ms.errors) CHECK_EQ(err, std::string());
        // The validator does reject: a missing key, a wrong kind, an extra field.
        nlohmann::json bad = j;
        bad.erase("joints");
        bad["physBones"] = nlohmann::json::array({{{"root", "X"}, {"kind", "tail"}, {"members", {"X"}}}});
        bad["extra"] = 1;
        MiniSchema mb{schema, {}};
        mb.check(bad, schema, "$");
        CHECK_EQ(mb.errors.size(), size_t{3});
    }
    CHECK(schema.is_object());
}

CM_TEST(vrchat, avatar_manifest_names_the_build_commit) {
    // Embedded at build time (cmake/BuildCommit.cmake), never read from a checkout at run time.
    const std::string c = castlemist_build_commit();
    const bool sha = c.size() == 40 && std::all_of(c.begin(), c.end(), [](char ch) {
                         return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
                     });
    CHECK(sha || c == "unknown");
    if (!sha) CHECK_FALSE(castlemist_build_dirty().has_value());
}

namespace {

void add_weighted_mesh(ModelPreview& m, const char* name, uint32_t material, std::vector<uint32_t> bones) {
    ModelMeshCPU me;
    me.meshName = name;
    me.materialIndex = material;
    me.hasSkin = true;
    for (uint32_t b : bones) {
        GVertex v{};
        v.px = m.joints[b].pos[0] + 0.3f;
        v.py = m.joints[b].pos[1] - 0.4f;
        v.pz = m.joints[b].pos[2] + 0.5f;
        v.bidx[0] = b;
        v.bwt[0] = 1;
        me.vertices.push_back(v);
    }
    for (uint32_t i = 0; i + 2 < me.vertices.size(); i += 3) me.indices.insert(me.indices.end(), {i, i + 1, i + 2});
    me.vertexCount = static_cast<uint32_t>(me.vertices.size());
    m.meshes.push_back(std::move(me));
}

ModelJoint bare_joint(const char* name, int parent, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    j.pos[0] = x;
    j.pos[1] = y;
    j.pos[2] = z;
    j.invWorld[12] = -x;
    j.invWorld[13] = -y;
    j.invWorld[14] = -z;
    return j;
}

} // namespace

CM_TEST(vrchat, every_fold_destination_is_an_exported_joint) {
    ModelPreview m = avatar_rig();
    const int n = static_cast<int>(m.joints.size());
    // An unweighted helper root (not humanoid) with an unweighted twist bone under it, beside
    // the weighted humanoid tree: the fold succeeds, then the whole helper branch is pruned.
    m.joints.push_back(bare_joint("bone:HelperRoot", -1, 0, 5, -50));          // n
    m.joints.push_back(bare_joint("bone:TwistElbowR", n, -5, 5, -50));         // n + 1
    // A chain: TwistElbowL folds into TwistWristL, which then folds into the Chest.
    m.joints.push_back(bare_joint("bone:TwistWristL", 5, 8, 0, -50));          // n + 2
    m.joints.push_back(bare_joint("bone:TwistElbowL", n + 2, 6, 0, -50));      // n + 3
    add_weighted_mesh(m, "Arm", 0, {static_cast<uint32_t>(n + 2), static_cast<uint32_t>(n + 3), 5});
    VrchatPrep prep;
    make_vrchat_ready(m, &prep);
    AvatarManifestInput in;
    in.prep = &prep;
    const nlohmann::json j = avatar_manifest_json(in);
    CHECK_EQ(to_of(j, "bone:TwistElbowR"), std::string("pruned"));  // its destination did not survive
    CHECK_EQ(to_of(j, "bone:HelperRoot"), std::string("pruned"));
    CHECK_EQ(to_of(j, "bone:TwistWristL"), std::string("folded-into:Chest"));
    CHECK_EQ(to_of(j, "bone:TwistElbowL"), std::string("folded-into:Chest"));  // followed through the chain
    std::set<std::string> exported;
    for (const ModelJoint& jt : m.joints) exported.insert(jt.name);
    for (const auto& e : j["joints"]) {
        const std::string to = e["to"];
        if (to.rfind("folded-into:", 0) != 0) continue;
        CHECK(!to.substr(12).empty());
        CHECK(exported.count(to.substr(12)) == 1);
    }
}

// G2-T3: the Unity import builds the HumanDescription from the manifest alone, so a full
// GW2 body must give every humanoid bone it maps -- Unity's 15 required ones, the
// shoulders, toes, eyes, Jaw and all 30 finger bones -- each on an exported bone.
CM_TEST(vrchat, avatar_manifest_maps_the_full_humanoid_set) {
    ModelPreview m;
    auto add = [&](const std::string& n, int parent, float x, float y, float z) {
        m.joints.push_back(bare_joint(n.c_str(), parent, x, y, z));
        return static_cast<int>(m.joints.size() - 1);
    };
    const int root = add("bone:root", -1, 0, 0, 0);
    const int cog = add("bone:COG", root, 0, 0, -40);
    const int s1 = add("bone:Spine01", cog, 0, 0, -44);
    const int s2 = add("bone:Spine02", s1, 0, 0, -48);
    const int s3 = add("bone:Spine03", s2, 0, 0, -52);
    const int neck = add("bone:Neck01", s3, 0, 0, -56);
    const int head = add("bone:Head", neck, 0, 0, -60);
    add("bone:Jaw", head, 0, -1, -58);
    add("bone:EyeL", head, 1.25f, -3, -62);
    add("bone:EyeR", head, -1.25f, -3, -62);
    for (const char* side : {"L", "R"}) {
        const std::string s = side;
        const float x = s == "L" ? 1.0f : -1.0f;
        const int clav = add("bone:Clavicle" + s, s3, 2 * x, 0, -54);
        const int up = add("bone:Shoulder" + s, clav, 6 * x, 0, -54);
        const int low = add("bone:Elbow" + s, up, 12 * x, 0, -54);
        const int hand = add("bone:Wrist" + s, low, 18 * x, 0, -54);
        float fy = -1.0f;
        for (const char* f : {"Thumb", "Index", "Middle", "Ring", "Pinky"}) {
            int p = hand;
            for (int k = 1; k <= 3; ++k) p = add("bone:" + std::string(f) + s + "0" + std::to_string(k), p, (18 + k) * x, fy, -54);
            fy += 0.5f;
        }
        const int hip = add("bone:Hip" + s, cog, 2 * x, 0, -38);
        const int knee = add("bone:Knee" + s, hip, 2 * x, 0, -20);
        const int ankle = add("bone:Ankle" + s, knee, 2 * x, 0, -3);
        add("bone:Ball" + s, ankle, 2 * x, -3, 0);
    }
    std::vector<uint32_t> all;
    for (uint32_t i = 1; i < m.joints.size(); ++i) all.push_back(i);
    add_weighted_mesh(m, "Body", 0, all);
    m.materials.resize(1);
    m.materials[0].materialName = "import2:BodyAtlas";

    VrchatPrep prep;
    make_vrchat_ready(m, &prep);
    AvatarManifestInput in;
    in.prep = &prep;
    const nlohmann::json j = avatar_manifest_json(in);
    const nlohmann::json& h = j["humanoid"];

    CHECK_EQ(h.size(), static_cast<size_t>(54));
    for (const char* req : {"Hips", "Spine", "Head", "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "RightUpperLeg",
                            "RightLowerLeg", "RightFoot", "LeftUpperArm", "LeftLowerArm", "LeftHand", "RightUpperArm",
                            "RightLowerArm", "RightHand"})
        CHECK(h.contains(req));
    for (const char* opt : {"Chest", "Neck", "LeftShoulder", "RightShoulder", "LeftToes", "RightToes", "LeftEye",
                            "RightEye", "Jaw", "LeftThumbProximal", "RightLittleDistal"})
        CHECK(h.contains(opt));
    std::set<std::string> exported;
    for (const ModelJoint& jt : m.joints) exported.insert(jt.name);
    std::set<std::string> bones;
    for (auto it = h.begin(); it != h.end(); ++it) {
        // Each maps to a kept, exported bone named after it (Jaw: "JawBone"), and no two share one.
        const std::string to = to_of(j, it.value().get<std::string>());
        CHECK_EQ(to, it.key() == "Jaw" ? std::string("JawBone") : it.key());
        CHECK(exported.count(to) == 1);
        CHECK(bones.insert(to).second);
    }
}

CM_TEST(vrchat, a_parent_index_outside_the_skeleton_is_not_folded) {
    // A foldable leaf whose parent index names no joint: never read through, pruned when unweighted.
    ModelPreview m = avatar_rig();
    m.joints.push_back(bare_joint("bone:TwistWristR", 100000, 0, 0, -50));
    VrchatPrep prep;
    make_vrchat_ready(m, &prep);
    AvatarManifestInput in;
    in.prep = &prep;
    CHECK_EQ(to_of(avatar_manifest_json(in), "bone:TwistWristR"), std::string("pruned"));
    ModelPreview plain = avatar_rig();
    plain.joints.push_back(bare_joint("bone:TwistWristR", 100000, 0, 0, -50));
    make_vrchat_ready(plain);  // the same without the manifest's bookkeeping
    // Weighted, it stays, as a root (prune_joints treats the bad parent as none).
    ModelPreview w = avatar_rig();
    w.joints.push_back(bare_joint("bone:TwistWristR", 100000, 0, 0, -50));
    const uint32_t bad = static_cast<uint32_t>(w.joints.size() - 1);
    add_weighted_mesh(w, "Arm", 0, {bad, bad, bad});
    VrchatPrep wp;
    make_vrchat_ready(w, &wp);
    AvatarManifestInput wi;
    wi.prep = &wp;
    CHECK_EQ(to_of(avatar_manifest_json(wi), "bone:TwistWristR"), std::string("TwistWristR"));
    for (const ModelJoint& jt : w.joints)
        if (jt.name == "TwistWristR") CHECK_EQ(jt.parent, -1);
}

CM_TEST(vrchat, avatar_manifest_lists_what_the_glb_carries) {
    ModelPreview m = avatar_rig();
    // A second Body node (another material), a mesh with no triangle, one whose material
    // index names no material (the writer skips both), and clips: one on exported joints,
    // one whose only track is on a helper that is pruned, one unnamed.
    add_weighted_mesh(m, "Body", 1, {7, 10, 11});
    add_weighted_mesh(m, "Empty", 1, {});
    add_weighted_mesh(m, "Helper", 7, {3, 5, 6});
    auto clip = [](const char* name, float d, std::vector<const char*> tracks) {
        castlemist::granny::Anim a;
        a.valid = true;
        a.name = name;
        a.duration = d;
        for (const char* t : tracks) {
            castlemist::granny::Track tr;
            tr.name = t;
            a.tracks.push_back(tr);
        }
        return a;
    };
    m.animClips = {clip("run", 1.0f, {"bone:COG", "bone:Head"}), clip("helper only", 0.5f, {"bone:Unused"}),
                   clip("", 0.25f, {"bone:Hair01"})};
    m.animClipBank = {0, 0, 0};
    m.animClipTokens = {21, 21 | (8ull << 60), 0};
    m.hasAnimation = true;
    VrchatPrep prep;
    make_vrchat_ready(m, &prep);
    const nlohmann::json g = export_and_describe(m, test_dir("cm_test_avatar_manifest_glb"), "Avatar", {}, prep);
    CHECK(g.is_object());
    if (!g.is_object()) return;
    AvatarManifestInput in;
    in.prep = &prep;
    in.glb = "Avatar.glb";
    in.animations = true;
    in.clips = prep.clips;
    const nlohmann::json j = avatar_manifest_json(in);

    // Clips: exactly the .glb's animations, in order, named as written.
    std::vector<std::string> glb_clips, manifest_clips;
    for (const auto& a : g.value("animations", nlohmann::json::array())) glb_clips.push_back(a["name"].get<std::string>());
    for (const auto& c : j["clips"]) manifest_clips.push_back(c["name"].get<std::string>());
    CHECK(manifest_clips == glb_clips);
    CHECK(glb_clips == (std::vector<std::string>{"run", "Clip_2"}));  // "helper only" has no channel
    if (j["clips"].size() == 2) {
        CHECK_EQ(j["clips"][0]["stance"].get<std::string>(), std::string("u"));
        CHECK(j["clips"][1]["stance"].is_null());  // Clip_2's token is 0, not "helper only"'s
        CHECK_NEAR(j["clips"][1]["duration"].get<double>(), 0.25, 1e-6);
    }

    // Meshes: one per mesh node of the .glb, by index and name.
    size_t mesh_nodes = 0;
    for (const auto& node : g["nodes"]) mesh_nodes += node.contains("mesh") ? 1 : 0;
    CHECK_EQ(j["meshes"].size(), mesh_nodes);
    size_t body_nodes = 0;
    for (const auto& me : j["meshes"]) {
        const int idx = me["gltfNodeIndex"];
        CHECK(idx >= 0 && static_cast<size_t>(idx) < g["nodes"].size());
        if (idx < 0 || static_cast<size_t>(idx) >= g["nodes"].size()) continue;
        CHECK(g["nodes"][static_cast<size_t>(idx)]["name"] == me["gltfNode"]);
        CHECK(g["nodes"][static_cast<size_t>(idx)].contains("mesh"));
        if (me["piece"] == "Body") {
            ++body_nodes;
            CHECK_EQ(me["fbxObject"].get<std::string>(), std::string("Body"));
        }
    }
    CHECK_EQ(body_nodes, size_t{2});
    // The skipped meshes are named, with the reason.
    std::set<std::pair<std::string, std::string>> omitted;
    for (const auto& o : j["omittedMeshes"]) omitted.emplace(o["piece"].get<std::string>(), o["reason"].get<std::string>());
    CHECK(omitted.count({"Empty", "empty"}) == 1);
    CHECK(omitted.count({"Helper", "no material"}) == 1);
    CHECK_EQ(omitted.size(), size_t{2});

    // The face: a .glb node whose mesh carries the face keys, and the .fbx object.
    CHECK_EQ(j["face"]["mesh"].get<std::string>(), std::string("Body"));
    const int fi = j["face"]["gltfNodeIndex"].is_number_integer() ? j["face"]["gltfNodeIndex"].get<int>() : -1;
    CHECK(fi >= 0 && static_cast<size_t>(fi) < g["nodes"].size());
    if (fi >= 0 && static_cast<size_t>(fi) < g["nodes"].size()) {
        const auto& node = g["nodes"][static_cast<size_t>(fi)];
        CHECK(node["name"] == j["face"]["gltfNode"]);
        const auto& mesh = g["meshes"][node["mesh"].get<size_t>()];
        const auto names = mesh.value("extras", nlohmann::json::object()).value("targetNames", nlohmann::json::array());
        for (const auto& k : j["face"]["visemes"])
            CHECK(std::find(names.begin(), names.end(), k) != names.end());
        CHECK(!j["face"]["visemes"].empty());
    }

    const nlohmann::json schema = load_schema();
    CHECK(schema.is_object());
    if (schema.is_object()) {
        MiniSchema ms{schema, {}};
        ms.check(j, schema, "$");
        for (const std::string& e : ms.errors) CHECK_EQ(e, std::string());
    }
}

CM_TEST(vrchat, face_and_blend_shapes_come_from_the_emitted_morphs) {
    // The prepared model's face pick would be Body (every key). Two of Body's face morphs have a
    // delta of the wrong size, so the .glb writer drops them; Hair carries all but one key, valid.
    // The manifest must list what the .glb carries and pick Hair, the node with the most emitted keys.
    ModelPreview m = avatar_rig();
    VrchatPrep prep;
    make_vrchat_ready(m, &prep);
    ModelMeshCPU* body = nullptr;
    ModelMeshCPU* hair = nullptr;
    for (ModelMeshCPU& me : m.meshes) {
        if (me.meshName == "Body") body = &me;
        if (me.meshName == "Hair") hair = &me;
    }
    CHECK(body != nullptr && hair != nullptr);
    if (!body || !hair) return;
    const std::vector<std::string>& keys = vrchat_face_key_names();
    CHECK(keys.size() >= 3);
    std::vector<std::string> broken;
    for (MorphTargetCPU& t : body->morphs)
        if (broken.size() < 2 && std::find(keys.begin(), keys.end(), t.name) != keys.end()) {
            t.delta.resize(3);  // not 3 floats per vertex: the writer skips it
            broken.push_back(t.name);
        }
    CHECK_EQ(broken.size(), size_t{2});
    hair->morphs.clear();
    for (size_t k = 0; k + 1 < keys.size(); ++k) hair->morphs.push_back({keys[k], std::vector<float>(hair->vertices.size() * 3, 0.01f), 0});
    const nlohmann::json g = export_and_describe(m, test_dir("cm_test_avatar_manifest_bad_morph"), "Avatar", {}, prep);
    CHECK(g.is_object());
    if (!g.is_object()) return;
    AvatarManifestInput in;
    in.prep = &prep;
    in.glb = "Avatar.glb";
    const nlohmann::json j = avatar_manifest_json(in);
    // Every node's blendShapes are exactly its glTF mesh's extras.targetNames.
    bool saw_body = false;
    for (const auto& me : j["meshes"]) {
        const auto& node = g["nodes"][me["gltfNodeIndex"].get<size_t>()];
        const auto& mesh = g["meshes"][node["mesh"].get<size_t>()];
        const auto names = mesh.value("extras", nlohmann::json::object()).value("targetNames", nlohmann::json::array());
        CHECK(me["blendShapes"] == names);
        if (me["piece"] == "Body") {
            saw_body = true;
            for (const std::string& b : broken)
                CHECK(std::find(me["blendShapes"].begin(), me["blendShapes"].end(), b) == me["blendShapes"].end());
        }
    }
    CHECK(saw_body);
    CHECK_EQ(j["face"]["mesh"].get<std::string>(), std::string("Hair"));
    CHECK_EQ(j["face"]["visemes"].size() + j["face"]["blink"].size(), keys.size() - 1);
    // Every face key the manifest names is on the face node in the .glb.
    const auto& fnode = g["nodes"][j["face"]["gltfNodeIndex"].get<size_t>()];
    const auto fnames = g["meshes"][fnode["mesh"].get<size_t>()]["extras"]["targetNames"];
    for (const char* group : {"visemes", "blink"})
        for (const auto& k : j["face"][group]) CHECK(std::find(fnames.begin(), fnames.end(), k) != fnames.end());
}

CM_TEST(vrchat, a_manifest_from_before_the_additive_fields_still_validates) {
    // manifestVersion 1 grows additively: the shape a361332's writer emitted (no castlemistCommitDirty,
    // omittedMeshes, meshes[].gltfNodeIndex / fbxObject, face.gltfNode / gltfNodeIndex) validates.
    ModelPreview m = avatar_rig();
    VrchatPrep prep;
    make_vrchat_ready(m, &prep);
    export_and_describe(m, test_dir("cm_test_avatar_manifest_v1_old"), "Avatar", {}, prep);
    AvatarManifestInput in;
    in.prep = &prep;
    in.glb = "Avatar.glb";
    const nlohmann::json now = avatar_manifest_json(in);
    // Today's writer still emits every optional property (the schema no longer enforces that).
    for (const char* k : {"castlemistCommitDirty", "omittedMeshes"}) CHECK(now.contains(k));
    CHECK(!now["meshes"].empty());
    for (const auto& me : now["meshes"]) CHECK(me.contains("gltfNodeIndex") && me.contains("fbxObject"));
    CHECK(now["face"].contains("gltfNode") && now["face"].contains("gltfNodeIndex"));
    nlohmann::json old = now;
    old.erase("castlemistCommitDirty");
    old.erase("omittedMeshes");
    for (auto& me : old["meshes"]) {
        me.erase("gltfNodeIndex");
        me.erase("fbxObject");
    }
    old["face"].erase("gltfNode");
    old["face"].erase("gltfNodeIndex");
    old["face"]["mesh"] = "Body";  // the old writer named the piece
    // Exactly the old key sets.
    std::set<std::string> root_keys, mesh_keys, face_keys;
    for (auto it = old.begin(); it != old.end(); ++it) root_keys.insert(it.key());
    for (auto it = old["meshes"][0].begin(); it != old["meshes"][0].end(); ++it) mesh_keys.insert(it.key());
    for (auto it = old["face"].begin(); it != old["face"].end(); ++it) face_keys.insert(it.key());
    CHECK(root_keys == (std::set<std::string>{"format", "manifestVersion", "castlemistCommit", "frame", "files", "source",
                                              "materials", "meshes", "humanoid", "joints", "physBones", "face", "eyes",
                                              "viewpoint", "actionpoints", "clips"}));
    CHECK(mesh_keys == (std::set<std::string>{"piece", "gltfNode", "material", "materialName", "vertices", "blendShapes"}));
    CHECK(face_keys == (std::set<std::string>{"mesh", "visemes", "blink"}));
    const nlohmann::json schema = load_schema();
    CHECK(schema.is_object());
    if (!schema.is_object()) return;
    CHECK_EQ(schema["properties"]["manifestVersion"]["const"].get<int>(), 1);
    MiniSchema ms{schema, {}};
    ms.check(old, schema, "$");
    for (const std::string& e : ms.errors) CHECK_EQ(e, std::string());
    MiniSchema mn{schema, {}};
    mn.check(now, schema, "$");
    for (const std::string& e : mn.errors) CHECK_EQ(e, std::string());
    // Still strict on what v1 always had.
    nlohmann::json bad = old;
    bad["face"].erase("visemes");
    MiniSchema mb{schema, {}};
    mb.check(bad, schema, "$");
    CHECK_EQ(mb.errors.size(), size_t{1});
}

// An extra atlas page (CharacterAtlas2: armor on another layout, assemble.cpp) gets its maps; a glow
// material shares its page's and gets none.
CM_TEST(vrchat, extra_atlas_pages_get_their_maps) {
    const std::string dir = test_dir("cm_test_avatar_atlas_pages");
    ModelPreview m;
    ModelTextureCPU t;
    t.width = t.height = 2;
    t.rgba.assign(16, 7);
    m.textures.push_back(t);
    for (const char* name : {"CharacterAtlas", "CharacterAtlasGlow", "CharacterAtlas2", "CharacterAtlasGlow2"}) {
        ModelMaterialCPU mat;
        mat.materialName = name;
        mat.diffuseTex = 0;
        m.materials.push_back(mat);
    }
    std::vector<std::pair<std::string, std::string>> maps;
    std::string error;
    write_vrchat_maps(m, dir + "/Avatar.glb", &maps, &error);
    CHECK(error.empty());
    CHECK(maps == (std::vector<std::pair<std::string, std::string>>{
                      {"CharacterAtlas", "CharacterAtlas - BaseColor.png"},
                      {"CharacterAtlas2", "CharacterAtlas2 - BaseColor.png"}}));
}

CM_TEST(vrchat, export_write_failures_are_reported_and_not_listed) {
    namespace fs = std::filesystem;
    auto u8 = [](const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); };
    const std::string dir = test_dir("cm_test_avatar_write_failures");
    ModelPreview m;
    for (uint8_t seed : {1, 2}) {
        ModelTextureCPU t;
        t.width = t.height = 2;
        t.rgba.assign(16, seed);
        m.textures.push_back(t);
    }
    m.materials.resize(1);
    m.materials[0].materialName = "CharacterAtlas";
    m.materials[0].diffuseTex = 0;
    m.materials[0].normalTex = 1;
    // A directory where the normal map's PNG goes: that write fails.
    std::error_code ec;
    fs::create_directories(u8(dir + "/Avatar Textures/CharacterAtlas - Normal.png"), ec);
    std::vector<std::pair<std::string, std::string>> maps;
    std::string error;
    write_vrchat_maps(m, dir + "/Avatar.glb", &maps, &error);
    CHECK(error.find("CharacterAtlas - Normal.png") != std::string::npos);
    CHECK_EQ(maps.size(), size_t{1});  // only what was written
    if (!maps.empty()) CHECK_EQ(maps[0].second, std::string("CharacterAtlas - BaseColor.png"));
    CHECK(fs::is_regular_file(u8(dir + "/Avatar Textures/CharacterAtlas - BaseColor.png")));
    std::vector<std::pair<std::string, std::string>> maps2;
    std::string error2;
    write_vrchat_maps(m, dir + "/Other.glb", &maps2, &error2);
    CHECK(error2.empty());
    CHECK_EQ(maps2.size(), size_t{2});

    // Files beside `name` other than the ones listed: a temporary file left behind shows here.
    auto siblings = [&](const std::string& name) {
        std::set<std::string> out;
        for (const auto& e : fs::directory_iterator(u8(dir))) {
            const std::u8string f = e.path().filename().u8string();
            const std::string s(f.begin(), f.end());
            if (s.rfind(name, 0) == 0) out.insert(s);
        }
        return out;
    };
    auto read_text = [&](const std::string& path) {
        std::ifstream f(u8(path), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        return ss.str();
    };
    // The manifest: a directory at its path fails the write, says so, and leaves no temporary file.
    const std::string blocked = dir + "/Avatar.avatar.json";
    fs::create_directories(u8(blocked), ec);
    std::string why;
    CHECK_FALSE(write_avatar_manifest(blocked, nlohmann::json{{"a", 1}}, why));
    CHECK(!why.empty());
    CHECK(siblings("Avatar.avatar.json") == std::set<std::string>{"Avatar.avatar.json"});
    // A free path: written whole, and a second write replaces the first. An unrelated file at
    // the old fixed temporary name "<path>.tmp" is neither truncated, used nor removed.
    const std::string good = dir + "/Good.avatar.json";
    {
        std::ofstream sentinel(u8(good + ".tmp"), std::ios::binary);
        sentinel << "not ours";
    }
    why.clear();
    CHECK(write_avatar_manifest(good, nlohmann::json{{"a", 1}}, why));
    CHECK(write_avatar_manifest(good, nlohmann::json{{"a", 2}}, why));
    CHECK(why.empty());
    const nlohmann::json back = nlohmann::json::parse(read_text(good), nullptr, false);
    CHECK(back.is_object() && back.value("a", 0) == 2);
    CHECK_EQ(read_text(good + ".tmp"), std::string("not ours"));
    CHECK(siblings("Good.avatar.json") == (std::set<std::string>{"Good.avatar.json", "Good.avatar.json.tmp"}));
    // No staging file (".<8 hex>.tmp") is left behind by either the failed or the good writes.
    CHECK(siblings(".").empty());
    fs::remove_all(u8(dir), ec);
}

// Review A11: the staging name is short and independent of the manifest's, so a 235-character
// avatar name (247 with ".avatar.json", inside the 255-character component limit) still writes,
// and nothing is left beside it. The full path passes MAX_PATH; the writer opens it long-form.
CM_TEST(vrchat, manifest_write_long_avatar_name_fits) {
    namespace fs = std::filesystem;
    const std::string dir = test_dir("cm_test_avatar_long_name");
    const std::string name(235, 'n');
    const std::string path = dir + "/" + name + ".avatar.json";
    std::string why;
    CHECK(write_avatar_manifest(path, nlohmann::json{{"a", 1}}, why));
    CHECK(write_avatar_manifest(path, nlohmann::json{{"a", 2}}, why));
    CHECK(why.empty());
    std::set<std::string> names;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(fs::path(std::u8string(dir.begin(), dir.end())), ec)) {
        const std::u8string f = e.path().filename().u8string();
        names.insert(std::string(f.begin(), f.end()));
    }
    CHECK(names == std::set<std::string>{name + ".avatar.json"});
    // Read back through the extended-length form (the path is past MAX_PATH).
    fs::path abs = fs::absolute(fs::path(std::u8string(path.begin(), path.end())), ec);
    abs.make_preferred();
    const fs::path longform(L"\\\\?\\" + abs.lexically_normal().native());
    std::ifstream f(longform, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const nlohmann::json back = nlohmann::json::parse(ss.str(), nullptr, false);
    CHECK(back.is_object() && back.value("a", 0) == 2);
    f.close();
    fs::remove(longform, ec);
    fs::remove_all(fs::path(std::u8string(dir.begin(), dir.end())), ec);
}

CM_TEST(vrchat, mini_schema_applies_ref_siblings_and_audits_every_keyword) {
    const nlohmann::json schema = nlohmann::json::parse(R"({
      "type": "object",
      "properties": { "v": { "$ref": "#/$defs/vec", "maxItems": 2 } },
      "$defs": { "vec": { "type": "array", "items": { "type": "number" } } }
    })");
    MiniSchema ok{schema, {}};
    ok.check(nlohmann::json{{"v", {1, 2}}}, schema, "$");
    CHECK(ok.errors.empty());
    MiniSchema many{schema, {}};  // the sibling of the $ref applies
    many.check(nlohmann::json{{"v", {1, 2, 3}}}, schema, "$");
    CHECK_EQ(many.errors.size(), size_t{1});
    MiniSchema typed{schema, {}};  // and so does the target
    typed.check(nlohmann::json{{"v", {"x"}}}, schema, "$");
    CHECK_EQ(typed.errors.size(), size_t{1});
    // An unsupported keyword beside a $ref, or inside $defs, is reported.
    const nlohmann::json unknown = nlohmann::json::parse(R"({
      "type": "object",
      "properties": { "v": { "$ref": "#/$defs/vec", "pattern": "x" } },
      "$defs": { "vec": { "type": "array", "uniqueItems": true } }
    })");
    MiniSchema u{unknown, {}};
    u.check(nlohmann::json{{"v", {1}}}, unknown, "$");
    CHECK_EQ(u.errors.size(), size_t{2});
}

// ---- The humanoid bone map of a plain model export ----

#include "ripper_real_data.h"
#include "castlemist/exportgltf/humanoid_map.h"
#include "castlemist/extract/entry_extractor.h"

#include <cstdio>

namespace {

// avatar_rig() with arms and legs: a whole standing body under its GW2 names.
ModelPreview body_rig() {
    ModelPreview m = avatar_rig();
    auto add = [&](const std::string& name, const std::string& parent, float x, float y, float z) {
        ModelJoint j;
        j.name = name;
        for (size_t i = 0; i < m.joints.size(); ++i)
            if (m.joints[i].name == parent) j.parent = static_cast<int>(i);
        j.pos[0] = x;
        j.pos[1] = y;
        j.pos[2] = z;
        j.invWorld[12] = -x;
        j.invWorld[13] = -y;
        j.invWorld[14] = -z;
        m.joints.push_back(j);
    };
    for (const char* side : {"L", "R"}) {
        const std::string s = side;
        const float d = s == "L" ? 1.0f : -1.0f;
        add("bone:Hip" + s, "bone:Pelvis", d * 4, 0, -38);
        add("bone:Knee" + s, "bone:Hip" + s, d * 4, 0, -20);
        add("bone:Ankle" + s, "bone:Knee" + s, d * 4, 0, -3);
        add("bone:Clavicle" + s, "bone:Spine03", d * 2, 0, -54);
        add("bone:Shoulder" + s, "bone:Clavicle" + s, d * 7, 0, -54);
        add("bone:Elbow" + s, "bone:Shoulder" + s, d * 17, 0, -54);
        add("bone:Wrist" + s, "bone:Elbow" + s, d * 27, 0, -54);
        add("bone:Index" + s + "01", "bone:Wrist" + s, d * 29, 0, -54);
    }
    return m;
}

std::string read_text(const std::string& path) {
    std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

std::vector<std::string> files_in(const std::filesystem::path& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::recursive_directory_iterator(dir, ec)) out.push_back(e.path().filename().string());
    std::sort(out.begin(), out.end());
    return out;
}

/// Where a .glb has a node, in its own (+Y up) space; every turn on the way applied.
std::array<double, 3> glb_node_at(const nlohmann::json& doc, const std::string& name) {
    const auto& nodes = doc["nodes"];
    size_t at = 0;
    while (at < nodes.size() && nodes[at].value("name", std::string()) != name) ++at;
    std::array<double, 3> p{};
    for (bool more = at < nodes.size(); more;) {
        const auto& n = nodes[at];
        const auto t = n.value("translation", std::vector<double>{0, 0, 0}), q = n.value("rotation", std::vector<double>{0, 0, 0, 1});
        const auto s = n.value("scale", std::vector<double>{1, 1, 1});
        for (size_t k = 0; k < 3; ++k) p[k] *= s[k];
        const double c[3] = {2 * (q[1] * p[2] - q[2] * p[1]), 2 * (q[2] * p[0] - q[0] * p[2]), 2 * (q[0] * p[1] - q[1] * p[0])};
        p = {p[0] + q[3] * c[0] + q[1] * c[2] - q[2] * c[1] + t[0], p[1] + q[3] * c[1] + q[2] * c[0] - q[0] * c[2] + t[1],
             p[2] + q[3] * c[2] + q[0] * c[1] - q[1] * c[0] + t[2]};
        more = false;
        for (size_t i = 0; i < nodes.size() && !more; ++i)
            for (const auto& ch : nodes[i].value("children", nlohmann::json::array()))
                if (ch.get<size_t>() == at) {
                    at = i;
                    more = true;
                    break;
                }
    }
    return p;
}

} // namespace

CM_TEST(humanoid_export, the_ripper_table_is_the_shared_one) {
    // humanoid_name is a view of exportgltf's table: "bone:" joints only, Jaw as "JawBone".
    // Every human bone the table can name is one Unity knows.
    const auto& known = castlemist::exportgltf::humanoid_known_bones();
    CHECK_EQ(std::set<std::string>(known.begin(), known.end()).size(), known.size());
    for (const std::string& h : castlemist::exportgltf::humanoid_required_bones())
        CHECK(std::find(known.begin(), known.end(), h) != known.end());
    for (const char* bare : {"COG", "Spine01", "Spine03", "Neck01", "Head", "ClavicleL", "ShoulderR", "ElbowL", "WristR",
                             "HipL", "KneeR", "AnkleL", "BallR", "EyeL", "ThumbR01", "PinkyL03"}) {
        const std::string human = castlemist::exportgltf::humanoid_bone_name(bare);
        CHECK_EQ(humanoid_name(std::string("bone:") + bare), human);
        CHECK(std::find(known.begin(), known.end(), human) != known.end());
    }
    CHECK_EQ(castlemist::exportgltf::humanoid_bone_name("Jaw"), std::string("Jaw"));
    CHECK_EQ(humanoid_name("bone:Jaw"), std::string("JawBone"));
    CHECK(humanoid_name("COG").empty());
    CHECK(humanoid_name("actionpoint:Head").empty());
}

CM_TEST(humanoid_export, a_humanoid_model_gets_a_manifest_the_schema_accepts) {
    const ModelPreview m = body_rig();
    const std::string dir = test_dir("cm_test_t62_humanoid_manifest");
    const std::string glb = dir + "/Bandit.glb";
    CHECK(castlemist::exportgltf::export_model_gltf(m, glb).ok);
    const ModelHumanoidReport r = write_model_humanoid_manifest(m, glb, "Bandit.fbx");
    CHECK(r.humanoid);
    CHECK(r.error.empty());
    CHECK(std::filesystem::path(r.manifest) == std::filesystem::path(dir) / "Bandit.avatar.json");
    CHECK_EQ(r.note, std::string("Humanoid rig: wrote the bone map Bandit.avatar.json (24 bones). "
                                 "To use it as a Humanoid in Unity: Castlemist > Make Humanoid."));
    const nlohmann::json j = nlohmann::json::parse(read_text(r.manifest), nullptr, false);
    CHECK(j.is_object());
    if (!j.is_object()) return;
    CHECK_EQ(j["format"].get<std::string>(), std::string("castlemist-avatar"));
    CHECK_EQ(j["kind"].get<std::string>(), std::string("model"));
    CHECK_EQ(j["files"]["glb"].get<std::string>(), std::string("Bandit.glb"));
    CHECK_EQ(j["files"]["fbx"].get<std::string>(), std::string("Bandit.fbx"));
    CHECK_EQ(j["frame"]["units"].get<std::string>(), std::string("gw2"));
    // The map names GW2 joints, and every joint is exported under its own name.
    CHECK_EQ(j["humanoid"]["Hips"].get<std::string>(), std::string("bone:COG"));
    CHECK_EQ(j["humanoid"]["LeftUpperArm"].get<std::string>(), std::string("bone:ShoulderL"));
    CHECK_EQ(j["humanoid"]["Jaw"].get<std::string>(), std::string("bone:Jaw"));
    CHECK_EQ(j["humanoid"].size(), size_t{24});
    CHECK_EQ(j["joints"].size(), m.joints.size());
    for (const auto& e : j["joints"]) CHECK(e["original"] == e["to"]);
    // ... which is the name the .glb gives that node.
    const nlohmann::json doc = glb_json(glb);
    std::set<std::string> nodes;
    for (const auto& n : doc["nodes"]) nodes.insert(n.value("name", ""));
    for (const auto& [human, gw2] : j["humanoid"].items()) CHECK(nodes.count(gw2.get<std::string>()) == 1);
    CHECK_EQ(j["eyes"]["left"]["bone"].get<std::string>(), std::string("bone:EyeL"));
    CHECK_EQ(j["actionpoints"].size(), size_t{2});
    CHECK(j["meshes"].empty());
    CHECK(j["clips"].empty());

    const nlohmann::json schema = load_schema();
    CHECK(schema.is_object());
    if (schema.is_object()) {
        MiniSchema ms{schema, {}};
        ms.check(j, schema, "$");
        for (const std::string& e : ms.errors) CHECK_EQ(e, std::string());
    }
    // The prep alone, for callers that build their own manifest.
    const VrchatPrep prep = model_humanoid_prep(m);
    CHECK(prep.valid);
    CHECK_EQ(prep.humanoid.size(), size_t{24});
}

CM_TEST(humanoid_export, a_model_that_is_no_humanoid_gets_no_manifest) {
    const ModelPreview head = avatar_rig();  // a head and a spine: no limbs
    const std::string dir = test_dir("cm_test_t62_not_humanoid");
    const std::string glb = dir + "/Thing.glb";
    const std::filesystem::path manifest = std::filesystem::path(dir) / "Thing.avatar.json";
    ModelHumanoidReport r = write_model_humanoid_manifest(head, glb);
    CHECK_FALSE(r.humanoid);
    CHECK(r.manifest.empty());
    CHECK_FALSE(std::filesystem::exists(manifest));
    CHECK_EQ(r.note, std::string("Not a humanoid: it has only 3 of the 15 bones a human rig needs. No humanoid bone map was written."));
    CHECK_FALSE(model_humanoid_prep(head).valid);

    // A model map an earlier export left under this name is removed ...
    CHECK(write_model_humanoid_manifest(body_rig(), glb).humanoid);
    CHECK(std::filesystem::exists(manifest));
    r = write_model_humanoid_manifest(head, glb);
    CHECK_FALSE(std::filesystem::exists(manifest));
    // ... an avatar's manifest (no "kind") is not ours to remove.
    { std::ofstream(manifest) << R"({"format": "castlemist-avatar", "manifestVersion": 1})"; }
    r = write_model_humanoid_manifest(head, glb);
    CHECK(std::filesystem::exists(manifest));

    // A file there with other types in it, or no JSON at all, is left alone and ends nothing.
    for (const char* text : {R"({"format": "castlemist-avatar", "kind": null})", R"({"format": 5, "kind": "model"})",
                             R"(["castlemist-avatar"])", "not json"}) {
        { std::ofstream(manifest) << text; }
        CHECK_FALSE(write_model_humanoid_manifest(head, glb).humanoid);
        CHECK_EQ(read_text(manifest.string()), std::string(text));
    }
    // A joint name that is not UTF-8 does not stop the map of a body.
    ModelPreview odd = body_rig();
    ModelJoint extra;
    extra.name = "bone:Tail\xFF\xFE";
    extra.parent = 0;
    odd.joints.push_back(extra);
    CHECK(write_model_humanoid_manifest(odd, glb).humanoid);
    CHECK(nlohmann::json::parse(read_text(manifest.string()), nullptr, false).is_object());

    ModelPreview none;
    CHECK_EQ(write_model_humanoid_manifest(none, dir + "/Rock.glb").note,
             std::string("Not a humanoid: the model has no skeleton. No humanoid bone map was written."));
}

CM_TEST(humanoid_export, the_model_folder_export_writes_it_only_for_a_humanoid) {
    namespace fs = std::filesystem;
    const fs::path parent = fs::path(test_dir("cm_test_t62_folder"));
    VrchatOptions vrc;
    vrc.blender_exe = "-";
    auto with_material = [](ModelPreview m) {
        m.materials.clear();
        ModelMaterialCPU mat;
        mat.materialName = "Skin";
        m.materials.push_back(mat);
        for (ModelMeshCPU& me : m.meshes) me.materialIndex = 0;
        return m;
    };
    ModelPreview person = with_material(body_rig());
    for (ModelJoint& j : person.joints)
        for (int k = 0; k < 3; ++k)
            j.localPos[k] = j.pos[k] - (j.parent < 0 ? 0.0f : person.joints[static_cast<size_t>(j.parent)].pos[k]);
    const VrchatModelReport h = export_vrchat_model(person, parent.string(), "Human", 1, vrc);
    CHECK(h.ok);
    CHECK_EQ(fs::path(h.avatarManifest).filename().string(), std::string("Human.avatar.json"));
    CHECK(fs::exists(fs::path(h.avatarManifest)));
    CHECK(h.humanoidNote.rfind("Humanoid rig: wrote the bone map Human.avatar.json", 0) == 0);
    {   // The model is no mirror image: its left eye is on its own left (it looks along +Z, so +X), and
        // the map says where the .glb has it.
        const nlohmann::json doc = glb_json(h.glb), map = nlohmann::json::parse(read_text(h.avatarManifest), nullptr, false);
        for (const char* side : {"left", "right"}) {
            const nlohmann::json& eye = map["eyes"][side];
            const std::array<double, 3> at = glb_node_at(doc, eye["bone"].get<std::string>());
            for (size_t k = 0; k < 3; ++k) CHECK_NEAR(at[k], eye["position"][k].get<double>(), 1e-3);
            CHECK((at[0] > 0) == (side[0] == 'l'));
        }
    }

    const VrchatModelReport n = export_vrchat_model(with_material(avatar_rig()), parent.string(), "Head", 2, vrc);
    CHECK(n.ok);
    CHECK(n.avatarManifest.empty());
    CHECK(n.humanoidNote.rfind("Not a humanoid: ", 0) == 0);
    // The folders hold the same files, but for the map.
    std::vector<std::string> a = files_in(parent / "Human"), b = files_in(parent / "Head");
    for (std::string& s : a) if (s.rfind("Human", 0) == 0) s = "X" + s.substr(5);
    for (std::string& s : b) if (s.rfind("Head", 0) == 0) s = "X" + s.substr(4);
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    std::vector<std::string> extra;
    std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(extra));
    CHECK(extra == std::vector<std::string>{"X.avatar.json"});
    std::vector<std::string> lost;
    std::set_difference(b.begin(), b.end(), a.begin(), a.end(), std::back_inserter(lost));
    CHECK(lost.empty());
}

// Real models: one of each playable build that differs most, and two that are no humanoid.
CM_TEST(humanoid_export, real_rigs_get_the_right_verdict) {
    const char* dat_path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    ModelLoadOptions lo;
    lo.wantGame = false;
    lo.decodeTextures = false;
    lo.resolveAnimImports = false;
    // bones: a human has three bones a finger on five fingers (54 in all); asura have four
    // fingers and charr two bones a finger (44 each).
    struct Case { uint32_t file; const char* what; bool humanoid; size_t bones; };
    for (const Case& c : {Case{16010, "human (Bipedhumanfemale Bandit)", true, 54}, Case{3592186, "asura (Npcsnaff)", true, 44},
                          Case{3592196, "charr (Prrytlock)", true, 44}, Case{24671, "dolyak", false, 0},
                          Case{1891578, "teen Aurene (griffon rig, shared skeleton)", false, 0}}) {
        std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, c.file, lo);
        CHECK(m != nullptr);
        if (!m) continue;
        const castlemist::exportgltf::HumanoidMap map = castlemist::exportgltf::humanoid_map(m->joints);
        std::printf("    [t62] %u %s: joints %zu humanoid %d bones %zu upright %.2f hands %.2f %s\n", c.file, c.what,
                    m->joints.size(), map.humanoid ? 1 : 0, map.bones.size(), map.upright, map.handHeight, map.reason.c_str());
        CHECK_EQ(map.humanoid, c.humanoid);
        if (!c.humanoid) {
            CHECK(map.reason.rfind("Not a humanoid: ", 0) == 0);
            continue;
        }
        // Fingers, toes, eyes and jaw where the rig has them: these three do.
        for (const char* b : {"Hips", "Chest", "Neck", "LeftShoulder", "RightToes", "LeftEye", "RightEye", "Jaw",
                              "LeftThumbProximal", "RightIndexIntermediate"})
            CHECK(map.find(b) != nullptr);
        // Humans have five fingers a hand (54 bones); asura and charr have fewer.
        CHECK_EQ(map.bones.size(), c.bones);
        CHECK_EQ(map.find("LeftLittleDistal") != nullptr, c.bones == 54);
        const VrchatPrep prep = model_humanoid_prep(*m);
        CHECK(prep.valid);
        CHECK_EQ(prep.joints.size(), m->joints.size());
    }
}

// ---- The model folder export keeps the basic clips of a big set ----

CM_TEST(clip_export, a_big_clip_set_exports_the_basic_ones_and_says_so) {
    namespace fs = std::filesystem;
    const fs::path parent = fs::path(test_dir("cm_test_t67_clips"));
    ModelPreview m = body_rig();
    m.materials.clear();
    ModelMaterialCPU mat;
    mat.materialName = "Skin";
    m.materials.push_back(mat);
    for (ModelMeshCPU& me : m.meshes) me.materialIndex = 0;
    m.hasAnimation = true;
    for (size_t i = 0; i < 100; ++i) {
        castlemist::granny::Anim a;
        a.name = i < 7 ? "ugmwalk   f0" + std::to_string(i) : "wgaslash" + std::to_string(i);
        a.duration = 1.0f;
        m.animClips.push_back(a);
        m.animClipTokens.push_back(5000 + i);
    }
    VrchatOptions vrc;
    vrc.blender_exe = "-";
    const VrchatModelReport basic = export_vrchat_model(m, parent.string(), "Basic", 1, vrc);
    CHECK(basic.ok);
    CHECK_EQ(basic.clips, size_t{7});
    CHECK_EQ(basic.clipsTotal, size_t{100});
    CHECK_EQ(basic.clipNote,
             std::string("Exported 7 of 100 animations (walk and the like). To get them all, export again and answer Yes."));
    CHECK_EQ(m.animClips.size(), size_t{100});   // the caller's model is untouched

    vrc.clips.choice = ClipChoice::All;
    const VrchatModelReport all = export_vrchat_model(m, parent.string(), "All", 1, vrc);
    CHECK(all.ok);
    CHECK_EQ(all.clips, size_t{100});
    CHECK_EQ(all.clipNote, std::string("Exported all 100 animations."));   // 100 still get a .blend
    vrc.clips_hint = "Use --clips all to get them all.";
    vrc.clips.choice = ClipChoice::Basic;
    CHECK_EQ(export_vrchat_model(m, parent.string(), "Basic2", 1, vrc).clipNote,
             std::string("Exported 7 of 100 animations (walk and the like). Use --clips all to get them all."));

    // Past kBlendClips: no .blend, with the size it would have.
    ModelPreview huge = m;
    while (huge.animClips.size() < 648) {
        huge.animClips.push_back(m.animClips.back());
        huge.animClipTokens.push_back(9000 + huge.animClips.size());
    }
    vrc.clips.choice = ClipChoice::All;
    CHECK_EQ(export_vrchat_model(huge, parent.string(), "Huge", 1, vrc).clipNote,
             std::string("Exported all 648 animations. No .blend was written: with 648 animations it would be about 3.9 GB."));
    vrc.big_blend = true;
    CHECK_EQ(export_vrchat_model(huge, parent.string(), "HugeBlend", 1, vrc).clipNote,
             std::string("Exported all 648 animations."));
    CHECK_EQ(blend_size_text(151), std::string("900 MB"));
    CHECK_EQ(blend_size_text(1), std::string("10 MB"));
    CHECK_EQ(blend_size_text(500), std::string("3 GB"));

    // Names that match nothing: an error, and no folder.
    CHECK(parse_clip_pick("nosuch", vrc.clips));
    const VrchatModelReport bad = export_vrchat_model(m, parent.string(), "Bad", 1, vrc);
    CHECK_FALSE(bad.ok);
    CHECK(bad.error.rfind("No animation starts with nosuch. This model has 100: ugmwalk_f00, ", 0) == 0);
    CHECK_FALSE(fs::exists(parent / "Bad"));

    m.animClips.resize(kManyClips);   // few clips: all of them, and no line
    m.animClipTokens.resize(kManyClips);
    const VrchatModelReport few = export_vrchat_model(m, parent.string(), "Few", 1, VrchatOptions{"-"});
    CHECK_EQ(few.clips, kManyClips);
    CHECK(few.clipNote.empty());

    CHECK_EQ(vrchat_model_timeout_ms(kManyClips), 600000ul);
    CHECK(vrchat_model_timeout_ms(1202) > 3000000ul);
    std::error_code ec;
    fs::remove_all(parent, ec);
}
