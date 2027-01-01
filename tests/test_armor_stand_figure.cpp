/// @file
/// @brief What a homestead stand holds (armor/stand_figure.h): where the pieces go, on made-up
///        models; and with GW2_TEST_DAT + GW2_TEST_INDEX_DB the game's own ready-made looks, a
///        dressed figure in its pose and a weapon of each type.

#include "test_framework.h"

#include "armor_real_data.h"

#include "castlemist/armor/stand_figure.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/saved_look.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace ar = castlemist::armor;
namespace cmap = castlemist::cmap;
namespace face = castlemist::face;
namespace lk = castlemist::look;
namespace rp = castlemist::ripper;

namespace {

ModelJoint joint_at(const std::string& name, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    j.invWorld[12] = -x, j.invWorld[13] = -y, j.invWorld[14] = -z;   // no turn
    return j;
}

ModelPreview triangle(std::array<float, 3> a, std::array<float, 3> b, std::array<float, 3> c) {
    ModelPreview m;
    ModelMeshCPU mesh;
    for (const auto& p : {a, b, c}) {
        GVertex v{};
        v.px = p[0], v.py = p[1], v.pz = p[2];
        v.nz = -1, v.tx = 1, v.by = 1;
        mesh.vertices.push_back(v);
    }
    mesh.indices = {0, 1, 2};
    m.meshes.push_back(mesh);
    return m;
}

bool at(const GVertex& v, float x, float y, float z) {
    return std::fabs(v.px - x) < 1e-3f && std::fabs(v.py - y) < 1e-3f && std::fabs(v.pz - z) < 1e-3f;
}

} // namespace

CM_TEST(armor_stand, a_weapon_hangs_by_its_grip) {
    // The grip itself, one along x, two along z.
    ModelPreview display, weapon = triangle({1, 2, 3}, {2, 2, 3}, {1, 2, 5});
    display.joints = {joint_at("actionpoint:AttachPoint", 10, 20, 30)};
    weapon.joints = {joint_at("actionpoint:RGripHand", 1, 2, 3)};
    ar::WeaponHold hold;
    CHECK(ar::weapon_hold(0, 1, hold));   // a sword: 27 up from the hook
    ar::hold_weapon(weapon, display, hold);
    const auto& v = weapon.meshes[0].vertices;
    CHECK(at(v[0], 10, 20, 3));
    CHECK(at(v[1], 10, 21, 3));   // its x is the display's y
    CHECK(at(v[2], 12, 20, 3));   // its z is the display's x
    CHECK(weapon.joints.empty());
    CHECK(std::fabs(v[0].nx + 1) < 1e-5f);
    CHECK(std::fabs(weapon.radius - std::sqrt(5.0f) / 2) < 1e-3f);
}

CM_TEST(armor_stand, weapon_types) {
    ar::WeaponHold h;
    for (int type = 0; type < 256; ++type) CHECK_EQ(ar::weapon_hold(static_cast<uint8_t>(type), 1, h), type < 22 && type != 17 && type != 18);
    for (uint32_t skin : {1u, 700u, 12989u, 5606u, 1207u})   // by hand or not, a turn is a turn
        for (uint8_t type : {uint8_t(0), uint8_t(10), uint8_t(15)}) {
            CHECK(ar::weapon_hold(type, skin, h));
            for (size_t r = 0; r < 3; ++r)
                for (size_t s = 0; s < 3; ++s) {
                    const float dot = h.turn[r][0] * h.turn[s][0] + h.turn[r][1] * h.turn[s][1] + h.turn[r][2] * h.turn[s][2];
                    CHECK(std::fabs(dot - (r == s ? 1.0f : 0.0f)) < 1e-4f);
                }
        }
}

CM_TEST(armor_stand, a_still_figure) {
    ModelPreview m = triangle({0, 0, 0}, {10, 0, 0}, {0, 0, -70});
    MorphTargetCPU nose;
    nose.delta = {0, 0, 0, 2, 0, 0, 0, 0, 0};
    nose.weight = 0.5f;
    m.meshes[0].morphs.push_back(nose);
    m.joints = {joint_at("bone:Root", 0, 0, 0)};
    m.animClips.resize(1);
    ar::make_still(m, 1.1f, {-3, 5, -10});
    const auto& v = m.meshes[0].vertices;
    CHECK(at(v[0], -3, 5, -10));
    CHECK(at(v[1], 9.1f, 5, -10));   // 11 wide with its nose, 1.1 times
    CHECK(at(v[2], -3, 5, -87));
    CHECK(m.joints.empty() && m.animClips.empty() && m.meshes[0].morphs.empty());
}

CM_TEST(armor_stand, wide_effect_sheets_are_left_out) {
    ModelPreview m = triangle({0, 0, 0}, {10, 0, 0}, {0, 0, -70});
    m.meshes.push_back(triangle({-300, 0, 0}, {300, 0, 0}, {0, 0, -300}).meshes[0]);   // a sheet
    m.meshes.push_back(m.meshes[1]);   // as wide, but no effect
    m.meshes.push_back(m.meshes[0]);   // an effect, but small
    m.materials.resize(2);
    m.materials[1].isEffect = true;
    m.meshes[1].materialIndex = m.meshes[3].materialIndex = 1;
    ar::drop_wide_effects(m);
    CHECK_EQ(m.meshes.size(), size_t{3});
    CHECK_EQ(int(m.meshes[1].materialIndex), 0);
}

CM_TEST(armor_stand, nothing_known_is_an_empty_stand) {
    lk::StandPayload p;
    CHECK(!ar::find_stand(p, {}).ready());
    p.kind = lk::StandKind::Weapon;
    p.weapon = 5;
    ar::StandLook s = ar::find_stand(p, {});
    CHECK(!s.ready());
    CHECK_EQ(s.notes.size(), size_t{1});
    p.kind = lk::StandKind::Armor;
    p.skins[0] = 77;
    s = ar::find_stand(p, {});   // no game files at all
    CHECK(!s.ready());
    CHECK(!s.notes.empty());
    CHECK(s.lines.size() >= 3 && s.lines[1].first == "Chest" && s.lines[1].second == "skin 77");
}

CM_TEST(armor_stand_dat, ready_made_looks_go_round) {
    castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    Gw2Dat dat;
    load_dat_file(dat, rd.dat_path.c_str());
    const auto comp = rp::load_composite(dat);
    CHECK(comp.has_value());
    if (!comp) return;
    const auto sets = rp::face_slider_sets(dat);
    size_t looks = 0, same = 0, shown = 0;
    std::map<std::string, int> left_out;
    for (const face::SliderSet& set : *sets) {
        rp::LookLists lists;
        lists.race = comp->race(set.race);
        lists.sliders = &set;
        if (!lists.race) continue;
        CHECK(!set.looks.empty());
        CHECK(!set.bodies.empty());
        if (set.looks.empty()) continue;
        lk::SavedLook other;
        other.bytes = set.looks.back();
        for (const auto& bytes : set.looks) {
            lk::SavedLook s;
            s.bytes = bytes;
            CHECK_EQ(s.race_key(), set.race);
            rp::AssemblyOptions o, again;
            std::vector<std::string> left;
            rp::apply_saved_look(o, s, lists, &left);
            for (const std::string& what : left) ++left_out[what];
            ++looks;
            same += rp::saved_look_of(o, lists, s) == s;
            // From another look of the race: every choice, colour and slider on show comes back.
            rp::apply_saved_look(again, rp::saved_look_of(o, lists, other), lists);
            const auto tint = [](const auto& a, const auto& b) { return a.has_value() == b.has_value() && (!a || a->lightness == b->lightness); };
            shown += again.face == o.face && again.hair == o.hair && again.ears == o.ears && again.beard == o.beard && again.pattern == o.pattern &&
                     again.physique == o.physique && again.skin_style == o.skin_style && tint(again.skin_tint, o.skin_tint) &&
                     tint(again.hair_tint, o.hair_tint) && tint(again.hair_tint2, o.hair_tint2) && tint(again.eye_tint, o.eye_tint) &&
                     again.face_sliders == o.face_sliders && again.glow_rgb == o.glow_rgb;
        }
    }
    std::printf("\n  %zu ready-made looks: %zu with all 45 numbers back, %zu the same from another look\n", looks, same, shown);
    for (const auto& [what, n] : left_out) std::printf("  not used: %s, %d times\n", what.c_str(), n);
    CHECK(looks >= 50);
    CHECK_EQ(same, looks);
    CHECK_EQ(shown, looks);
}

CM_TEST(armor_stand_dat, figures_in_their_pose) {
    castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    const ar::ArmorSet* set = rd.catalogue.find("dragon.h");
    CHECK(set != nullptr);
    if (!set) return;
    Gw2Dat dat;
    load_dat_file(dat, rd.dat_path.c_str());
    const auto comp = rp::load_composite(dat);
    const auto sets = rp::face_slider_sets(dat);
    ar::StandSource source;
    source.comp = &*comp;
    source.sliders = sets.get();
    source.skins = ar::dress_source(&*comp);
    ar::StandBuilder builder(rd.dat_path);
    std::map<std::string, float> top;   // by race and pose
    for (const char* race : {"NornMale", "AsuraFemale"})
        for (const char* pose : {"statuesalute", "statuecheer", "statuerelax", "statueattack"}) {
            lk::StandPayload p;
            p.kind = lk::StandKind::Armor;
            for (const face::SliderSet& s : *sets)
                if (s.race == race && !s.looks.empty()) p.look.bytes = s.looks.front();
            p.look.bytes[lk::look_byte::kHeight] = 7;
            p.pose = pose;
            for (const ar::SetSlot& worn : set->slots)
                if (const auto skin = source.skins.skin(worn.primary.skin_id))
                    for (size_t i = 0; i < lk::kStandSlots.size(); ++i)
                        if (ar::fits_slot(lk::kStandSlots[i], skin->facts)) p.skins[i] = worn.primary.skin_id;
            p.dyes[0] = {673, 1, 0, 0};
            const ar::StandLook look = ar::find_stand(p, source);
            for (const std::string& n : look.notes) std::printf("\n  %s: %s", race, n.c_str());
            CHECK(look.ready());
            CHECK(look.manifest.pieces.size() >= 5);
            std::string why;
            const auto t0 = std::chrono::steady_clock::now();
            const auto m = builder.figure(look, why);
            const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            CHECK(m != nullptr);
            CHECK_EQ(why, std::string());
            if (!m) continue;
            float lo = 1e9f, hi = -1e9f;
            size_t verts = 0;
            for (const ModelMeshCPU& mesh : m->meshes)
                for (const GVertex& v : mesh.vertices) lo = std::min(lo, v.pz), hi = std::max(hi, v.pz), ++verts;
            std::printf("\n  %s %s: %.2f s, %zu meshes, %zu vertices, %zu textures, z %.1f to %.1f", race, pose, s, m->meshes.size(), verts,
                        m->textures.size(), lo, hi);
            CHECK(std::fabs(hi + 10) < 6);   // its feet on the stand, 10 up
            top[race + std::string(pose)] = lo;
            CHECK(m->joints.empty());
        }
    std::printf("\n");
    CHECK(top["NornMalestatuesalute"] < top["AsuraFemalestatuesalute"] - 30);
    CHECK(std::fabs(top["NornMalestatuesalute"] - top["NornMalestatuecheer"]) > 1);   // not one pose for all
}

CM_TEST(armor_stand_dat, a_face_variant_is_another_picture) {
    castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    Gw2Dat dat;
    load_dat_file(dat, rd.dat_path.c_str());
    const auto comp = rp::load_composite(dat);
    const castlemist::composite::CompositeRace* race = comp ? comp->race("HumanFemale") : nullptr;
    CHECK(race != nullptr);
    if (!race) return;
    ar::StandLook look;
    look.manifest.race = "Human", look.manifest.gender = "Female";
    look.options.hide_covered_body = true;
    for (size_t i = 0; i < race->faces.size() && !look.options.face; ++i)
        if (comp->piece(*race, race->faces[i] | 1ull << 60)) look.options.face = static_cast<int>(i);
    CHECK(look.options.face > 0);
    ar::StandBuilder builder(rd.dat_path);
    const auto pixels = [&](int variant) {
        look.options.face_variant = variant;
        std::string why;
        const auto m = builder.figure(look, why);
        std::vector<uint8_t> all;
        if (m)
            for (const ModelTextureCPU& t : m->textures) all.insert(all.end(), t.rgba.begin(), t.rgba.end());
        return all;
    };
    const std::vector<uint8_t> own = pixels(0);
    CHECK(!own.empty());
    CHECK(pixels(1) != own);
    CHECK(pixels(0) == own);
    CHECK(pixels(15) == own);   // the race has none: the face's own
}

CM_TEST(armor_stand_dat, a_weapon_of_each_type) {
    castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    Gw2Dat dat;
    load_dat_file(dat, rd.dat_path.c_str());
    ar::StandSource source;
    source.skins = ar::dress_source(nullptr);
    const ModelLoadOptions opts{false, false};
    const auto display = load_model_by_fileid(dat, 3378039, opts);
    CHECK(display != nullptr);
    if (!display) return;
    std::map<uint8_t, int> done;
    std::vector<uint32_t> ids;
    for (const auto& [id, facts] : cmap::skin_facts())
        if (facts.type == cmap::SkinFacts::kWeapon && facts.part < 22) ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    size_t grips = 0, all = 0;
    for (uint32_t id : ids) {
        const uint8_t type = cmap::skin_facts().at(id).part;
        if (done[type] >= 2) continue;
        lk::StandPayload p;
        p.kind = lk::StandKind::Weapon;
        p.weapon = id;
        const ar::StandLook look = ar::find_stand(p, source);
        if (!look.weapon_file) continue;
        const auto m = load_model_by_fileid(dat, look.weapon_file, opts);
        if (!m || m->meshes.empty()) continue;
        ++done[type];
        ++all;
        for (const ModelJoint& j : m->joints) grips += j.name == "actionpoint:RGripHand";
        ar::WeaponHold hold;
        CHECK(ar::weapon_hold(look.weapon_type, id, hold));
        ar::hold_weapon(*m, *display, hold);
        float lo = 1e9f, hi = -1e9f;
        for (const ModelMeshCPU& mesh : m->meshes)
            for (const GVertex& v : mesh.vertices) lo = std::min(lo, v.pz), hi = std::max(hi, v.pz);
        std::printf("\n  type %2d skin %5u: z %.1f to %.1f", type, id, lo, hi);
        CHECK(hi < 40 && lo > -200);
    }
    std::printf("\n  %zu weapons, %zu with a right grip\n", all, grips);
    CHECK(done.size() >= 18);
}
