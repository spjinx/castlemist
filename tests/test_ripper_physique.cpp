/// @file
/// @brief Body types (ripper/physique.h) by the game's bone scale rule (ripper/bone_rule.h): sizes
///        and places are factors, a size reaches the child bones unless the record keeps it (flag
///        1). Small rigs with worked numbers, the rule written out again (ripper_physique_rule.h)
///        as the reference, and -- with GW2_TEST_DAT -- every race's presets.

#include "test_framework.h"

#include "ripper_physique_rule.h"
#include "ripper_real_data.h"

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/clip_rebase.h"
#include "castlemist/ripper/physique.h"
#include "castlemist/ripper/skeleton_merge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace ch = castlemist::character;
namespace rule = castlemist::test_ripper::rule;
using castlemist::composite::BoneScaleGroup;
using castlemist::composite::BoneScalePreset;
using castlemist::composite::BoneScaleSub;

namespace {

using P3 = std::array<double, 3>;

struct Bone {
    const char* name;
    int parent;
    P3 at;                          // model space
    P3 axis = {0, 0, 1};
    double degrees = 0;             // the bone's frame is turned about `axis`
};

rule::Xform frame(const Bone& b) {
    const double k = 3.14159265358979323846 / 180.0, c = std::cos(b.degrees * k), s = std::sin(b.degrees * k);
    const double l = std::sqrt(b.axis[0] * b.axis[0] + b.axis[1] * b.axis[1] + b.axis[2] * b.axis[2]);
    const double x = b.axis[0] / l, y = b.axis[1] / l, z = b.axis[2] / l;
    rule::Xform w;
    const double m[9] = {c + x * x * (1 - c),     x * y * (1 - c) - z * s, x * z * (1 - c) + y * s,
                         y * x * (1 - c) + z * s, c + y * y * (1 - c),     y * z * (1 - c) - x * s,
                         z * x * (1 - c) - y * s, z * y * (1 - c) + x * s, c + z * z * (1 - c)};
    for (int i = 0; i < 9; ++i) w.m[i] = m[i];
    for (size_t i = 0; i < 3; ++i) w.t[i] = b.at[i];
    return w;
}

// A rig with one skinned mesh: per bone three vertices near it, and one shared with its parent.
ModelPreview rig(const std::vector<Bone>& bones) {
    ModelPreview m;
    for (const Bone& b : bones) {
        ModelJoint j;
        j.name = b.name;
        j.parent = b.parent;
        rule::Xform inv;
        rule::inverse(frame(b), inv);
        for (size_t r = 0; r < 3; ++r) {
            for (size_t c = 0; c < 3; ++c) j.invWorld[c * 4 + r] = static_cast<float>(inv.m[r * 3 + c]);
            j.invWorld[12 + r] = static_cast<float>(inv.t[r]);
            j.pos[r] = static_cast<float>(b.at[r]);
        }
        m.joints.push_back(j);
    }
    for (size_t j = 0; j < m.joints.size(); ++j) {
        const std::array<float, 7> l = local_from_bind(m, j);
        for (size_t k = 0; k < 3; ++k) m.joints[j].localPos[k] = l[k];
        for (size_t k = 0; k < 4; ++k) m.joints[j].localQuat[k] = l[3 + k];
    }
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (uint32_t b = 0; b < bones.size(); ++b) {
        const P3 offsets[] = {{0.5, 0.2, 0}, {-0.3, 0.4, 0.6}, {0.1, -0.7, -0.2}, {0.4, 0.1, 0.3}};
        for (size_t i = 0; i < 4; ++i) {
            GVertex v{};
            v.px = static_cast<float>(bones[b].at[0] + offsets[i][0]);
            v.py = static_cast<float>(bones[b].at[1] + offsets[i][1]);
            v.pz = static_cast<float>(bones[b].at[2] + offsets[i][2]);
            v.ny = 1.0f;
            v.tx = 1.0f;
            v.bz = 1.0f;
            v.bidx[0] = b;
            v.bwt[0] = 1.0f;
            if (i == 3 && bones[b].parent >= 0) {  // half its parent's
                v.bidx[1] = static_cast<uint32_t>(bones[b].parent);
                v.bwt[0] = v.bwt[1] = 0.5f;
            }
            mesh.vertices.push_back(v);
        }
    }
    m.meshes.push_back(mesh);
    return m;
}

BoneScaleSub record(const char* bone, uint8_t flag, std::array<float, 9> values) {
    BoneScaleSub s;
    s.bone = castlemist::model::tokenizeBoneName(bone);
    s.flag = flag;
    s.min = -1;
    s.max = 1;
    s.values = values;
    return s;
}

BoneScalePreset preset(std::vector<BoneScaleSub> subs, float weight = 1) {
    BoneScaleGroup g;
    g.weight = weight;
    g.subs = std::move(subs);
    BoneScalePreset p;
    p.groups.push_back(std::move(g));
    return p;
}

const GVertex& first_on(const ModelPreview& m, size_t joint) { return m.meshes[0].vertices[joint * 4]; }

// A hand: Root, then a wrist with one finger, on each side. Every frame is the model's.
std::vector<Bone> hands() {
    return {{"bone:Root", -1, {0, 0, 0}},
            {"bone:WristL", 0, {2, 0, 0}},
            {"bone:IndexL", 1, {3, 0, 0}},
            {"bone:WristR", 0, {-2, 0, 0}},
            {"bone:IndexR", 3, {-3, 0, 0}}};
}

// A chain with turned frames, and a side branch.
std::vector<Bone> turned_chain() {
    return {{"bone:Root", -1, {0, 0, 0}},
            {"bone:Spine01", 0, {0, 0, -30}, {1, 0, 0}, 20},
            {"bone:Spine02", 1, {1, 2, -38}, {0, 1, 0}, -35},
            {"bone:ShoulderL", 2, {6, 3, -44}, {0, 0, 1}, 50},
            {"bone:ElbowL", 3, {14, 1, -43}, {1, 1, 0}, 25},
            {"bone:WristL", 4, {21, 0, -40}, {0, 1, 1}, -15},
            {"bone:Head", 2, {1, 3, -52}, {1, 0, 0}, -10}};
}

// Records of every kind on the turned chain: an uneven size that carries, with a turn and a
// move; a size kept to its bone; both on one bone; an even size that carries.
BoneScalePreset mixed() {
    return preset({record("bone:Spine01", 0, {4, -6, 3, 0.30f, -0.20f, 0.10f, 0.4f, 0, -0.3f}),
                   record("bone:Spine02", 1, {0, 8, 0, 0.25f, 0.10f, -0.15f, 0, 0.2f, 0}),
                   record("bone:ShoulderL", 0, {0, 0, 0, 0.10f, 0.10f, 0.10f, 0, 0, 0}),
                   record("bone:ShoulderL", 1, {5, 0, 0, 0.00f, 0.40f, 0.00f, 0.1f, 0, 0}),
                   record("bone:ElbowL", 0, {0, 0, -7, 0, 0, 0, 0, 0, 0.2f}),
                   record("bone:Head", 0, {0, 0, 0, -0.12f, -0.12f, -0.12f, 0, 0, 0})});
}

double worst(const std::vector<P3>& a, const std::vector<P3>& b) {
    CHECK_EQ(a.size(), b.size());
    double w = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const double gap = rule::distance(a[i], b[i]);
        CHECK(std::isfinite(gap));
        w = std::max(w, gap);
    }
    return w;
}

// The exported bones keep unit scale: each bind frame is a turn and a place.
void check_unit_scale(const ModelPreview& m) {
    for (const ModelJoint& j : m.joints)
        for (int a = 0; a < 3; ++a)
            for (int b = a; b < 3; ++b) {
                double dot = 0;
                for (int k = 0; k < 3; ++k) dot += double(j.invWorld[a * 4 + k]) * j.invWorld[b * 4 + k];
                CHECK_NEAR(dot, a == b ? 1.0 : 0.0, 1e-5);
            }
}

// On a real rig some bind frames come with a scale of their own: a body type gives a bone no
// scale it did not have (the frame's axes keep their lengths and the angles between them).
void check_scale_kept(const ModelPreview& now, const ModelPreview& was) {
    CHECK_EQ(now.joints.size(), was.joints.size());
    for (size_t j = 0; j < now.joints.size(); ++j)
        for (int a = 0; a < 3; ++a)
            for (int b = a; b < 3; ++b) {
                double dot = 0, dot_was = 0;
                for (int k = 0; k < 3; ++k) {
                    dot += double(now.joints[j].invWorld[k * 4 + a]) * now.joints[j].invWorld[k * 4 + b];
                    dot_was += double(was.joints[j].invWorld[k * 4 + a]) * was.joints[j].invWorld[k * 4 + b];
                }
                CHECK_NEAR(dot, dot_was, 1e-4 * std::max(1.0, std::fabs(dot_was)));
            }
}

} // namespace

// A bigger hand has bigger fingers: the finger's vertices grow and the finger sits further out.
CM_TEST(physique, a_size_reaches_the_child_bones) {
    ModelPreview m = rig(hands());
    CHECK_EQ(apply_physique(m, preset({record("bone:WristL", 0, {0, 0, 0, 0.5f, 0.5f, 0.5f, 0, 0, 0})})), size_t{1});
    CHECK_NEAR(first_on(m, 1).px, 2.75f, 1e-5);   // the wrist's own: 2 + 0.5 * 1.5
    CHECK_NEAR(first_on(m, 1).py, 0.30f, 1e-5);
    CHECK_NEAR(m.joints[2].pos[0], 3.5f, 1e-5);   // the finger's place: 2 + 1 * 1.5
    CHECK_NEAR(m.joints[2].localPos[0], 1.5f, 1e-5);
    CHECK_NEAR(first_on(m, 2).px, 4.25f, 1e-5);   // 3.5 + 0.5 * 1.5
    CHECK_NEAR(first_on(m, 2).py, 0.30f, 1e-5);
    CHECK_NEAR(first_on(m, 4).px, -2.5f, 1e-6);   // the other hand is not asked
    check_unit_scale(m);
}

// Flag 1: the size is the bone's own. Its child neither grows nor moves.
CM_TEST(physique, a_kept_size_stays_on_its_bone) {
    ModelPreview m = rig(hands());
    CHECK_EQ(apply_physique(m, preset({record("bone:WristL", 1, {0, 0, 0, 0.5f, 0.5f, 0.5f, 0, 0, 0})})), size_t{1});
    CHECK_NEAR(first_on(m, 1).px, 2.75f, 1e-5);
    CHECK_NEAR(first_on(m, 1).py, 0.30f, 1e-5);
    CHECK_NEAR(m.joints[2].pos[0], 3.0f, 1e-6);
    CHECK_NEAR(first_on(m, 2).px, 3.5f, 1e-6);
    CHECK_NEAR(first_on(m, 2).py, 0.2f, 1e-6);
}

// An uneven size: only the stretched axis grows, on the bone and under it; normals follow.
CM_TEST(physique, an_uneven_size_reaches_the_child_bones) {
    ModelPreview m = rig(hands());
    m.meshes[0].vertices[2 * 4].nx = m.meshes[0].vertices[2 * 4].ny = 0.70710678f;  // a slanted normal on the finger
    apply_physique(m, preset({record("bone:WristL", 0, {0, 0, 0, 0, 1, 0, 0, 0, 0})}));
    CHECK_NEAR(m.joints[2].pos[0], 3.0f, 1e-6);   // along x nothing changes
    CHECK_NEAR(first_on(m, 2).px, 3.5f, 1e-6);
    CHECK_NEAR(first_on(m, 2).py, 0.4f, 1e-6);    // twice as wide
    CHECK_NEAR(first_on(m, 2).nx, 0.894427f, 1e-5);  // (1, 1/2), unit length
    CHECK_NEAR(first_on(m, 2).ny, 0.447214f, 1e-5);
    check_unit_scale(m);
}

// Two records on one bone multiply, and the first one says whether the size carries.
CM_TEST(physique, records_on_one_bone_multiply) {
    ModelPreview m = rig(hands());
    apply_physique(m, preset({record("bone:WristL", 0, {0, 0, 0, 0.5f, 0.5f, 0.5f, 0.1f, 0, 0}),
                              record("bone:WristL", 1, {0, 0, 0, 0, 1, 0, 0.2f, 0, 0})}));
    CHECK_NEAR(m.joints[1].pos[0], 2.64f, 1e-5);      // 2 * 1.1 * 1.2
    CHECK_NEAR(first_on(m, 1).py, 0.6f, 1e-5);        // 0.2 * 1.5 * 2
    CHECK_NEAR(m.joints[2].pos[0], 4.14f, 1e-5);      // the finger 1 * 1.5 further
    CHECK_NEAR(first_on(m, 2).py, 0.6f, 1e-5);
}

// The place values are factors on the bone's place on its parent, 0 = no change: both hands go
// out alike. As a way to add, 0.5 along x would push both to the same side.
CM_TEST(physique, a_place_is_a_factor) {
    ModelPreview m = rig(hands());
    CHECK_EQ(apply_physique(m, preset({record("bone:WristL", 2, {0, 0, 0, 0, 0, 0, 0.5f, 0.5f, 0.5f})})), size_t{2});
    CHECK_NEAR(m.joints[1].pos[0], 3.0f, 1e-5);
    CHECK_NEAR(m.joints[3].pos[0], -3.0f, 1e-5);
    for (size_t j : {size_t{1}, size_t{3}}) {
        CHECK_NEAR(m.joints[j].pos[1], 0.0f, 1e-6);   // nothing to multiply there
        CHECK_NEAR(m.joints[j].pos[2], 0.0f, 1e-6);
    }
    CHECK_NEAR(m.joints[2].pos[0], 4.0f, 1e-5);       // the finger comes along, as far from the wrist as before
    CHECK_NEAR(first_on(m, 2).px, 4.5f, 1e-5);
}

// A region's value goes to the record's own ends: below 0 by its min, above by its max. It is
// not cut off there, and no factor is under 0.1.
CM_TEST(physique, a_value_runs_to_the_records_own_ends) {
    for (const auto& [value, want] : std::vector<std::pair<float, float>>{{-0.5f, 1.7f}, {1.2f, 3.92f}, {0.5f, 2.8f}, {-9.0f, 0.2f}}) {
        BoneScalePreset p = preset({record("bone:WristL", 0, {0, 0, 0, 0, 0, 0, 1, 0, 0})}, value);
        p.groups[0].subs[0].min = -0.3f;
        p.groups[0].subs[0].max = 0.8f;
        ModelPreview m = rig(hands());
        apply_physique(m, p);
        CHECK_NEAR(m.joints[1].pos[0], want, 1e-5);
    }
}

// A record on the right wrist that is for both replaces the left one's, on both.
CM_TEST(physique, the_last_change_for_both_sides_wins) {
    ModelPreview m = rig(hands());
    apply_physique(m, preset({record("bone:WristL", 3, {0, 0, 0, 0, 0, 0, 1, 0, 0}), record("bone:WristR", 2, {0, 0, 0, 0, 0, 0, 0.5f, 0, 0})}));
    CHECK_NEAR(m.joints[1].pos[0], 3.0f, 1e-5);
    CHECK_NEAR(m.joints[3].pos[0], -3.0f, 1e-5);
}

// Flag 2: the record is for the bone's twin too, each in its own frame, carried or kept.
CM_TEST(physique, a_mirrored_record_reaches_both_sides) {
    ModelPreview m = rig(hands());
    CHECK_EQ(apply_physique(m, preset({record("bone:WristL", 2, {0, 0, 0, 0.5f, 1.0f, 0.5f, 0, 0, 0})})), size_t{2});
    for (size_t left : {size_t{1}, size_t{2}}) {
        const GVertex &l = first_on(m, left), &r = first_on(m, left + 2);
        // The rig is mirrored in x but the test vertices are not: the right ones sit at -at + offset.
        CHECK_NEAR(l.py, r.py, 1e-6);
        CHECK_NEAR(l.pz, r.pz, 1e-6);
    }
    CHECK_NEAR(m.joints[2].pos[0], 3.5f, 1e-5);
    CHECK_NEAR(m.joints[4].pos[0], -3.5f, 1e-5);
    CHECK_NEAR(first_on(m, 4).px, -3.5f + 0.75f, 1e-5);
    CHECK_NEAR(first_on(m, 4).py, 0.4f, 1e-5);

    ModelPreview kept = rig(hands());
    CHECK_EQ(apply_physique(kept, preset({record("bone:WristL", 3, {0, 0, 0, 0.5f, 1.0f, 0.5f, 0, 0, 0})})), size_t{2});
    CHECK_NEAR(first_on(kept, 3).py, 0.4f, 1e-5);
    CHECK_NEAR(kept.joints[4].pos[0], -3.0f, 1e-6);
    CHECK_NEAR(first_on(kept, 4).py, 0.2f, 1e-6);

    for (uint8_t flag : {uint8_t{2}, uint8_t{3}}) {
        const ModelPreview was = rig(hands());
        const BoneScalePreset p = preset({record("bone:WristL", flag, {10, 0, -20, 0.5f, 1.0f, -0.2f, 0.3f, 0, 0.1f})}, 0.8f);
        ModelPreview now = was;
        apply_physique(now, p);
        const auto frames = rule::worlds(was.joints, rule::deltas(was, p), rule::bind_locals(was.joints));
        CHECK(worst(rule::stored(now), rule::skinned(was, frames)) < 1e-5);
    }
}

// Turned frames, uneven sizes, turns and moves, kept and carried records together: the vertices
// and the joints' places are the game's rule, and the bones keep unit scale.
CM_TEST(physique, a_baked_preset_is_the_games_rule) {
    const ModelPreview was = rig(turned_chain());
    const BoneScalePreset p = mixed();
    ModelPreview now = was;
    CHECK_EQ(apply_physique(now, p), size_t{5});
    const std::vector<rule::Delta> d = rule::deltas(was, p);
    const std::vector<rule::Xform> frames = rule::worlds(was.joints, d, rule::bind_locals(was.joints));
    CHECK(worst(rule::stored(now), rule::skinned(was, frames)) < 2e-5);
    for (size_t j = 0; j < now.joints.size(); ++j)
        for (size_t k = 0; k < 3; ++k) CHECK_NEAR(now.joints[j].pos[k], frames[j].t[k], 2e-5);
    check_unit_scale(now);
}

// No size is under a tenth, so the child bones always have a way back.
CM_TEST(physique, a_carried_size_of_nothing_is_a_tenth) {
    const ModelPreview was = rig(turned_chain());
    const BoneScalePreset p = preset({record("bone:ShoulderL", 0, {0, 0, 0, 0, 0, -1, 0, 0, 0})});
    ModelPreview now = was;
    apply_physique(now, p);
    const auto frames = rule::worlds(was.joints, rule::deltas(was, p), rule::bind_locals(was.joints));
    CHECK(worst(rule::stored(now), rule::skinned(was, frames)) < 2e-5);
    check_unit_scale(now);
}

// body_shape hands a view the same rule per joint: `place` times the joint's place on its parent,
// `local` before it (carried down, sizes too), `skin` on what the joint itself moves. In the bind pose that is what
// apply_physique bakes; in any other pose it is the game's rule on that pose.
CM_TEST(physique, body_shape_is_the_rule_in_every_pose) {
    const ModelPreview was = rig(turned_chain());
    const BoneScalePreset p = mixed();
    const std::vector<JointShape> shape = body_shape(was, &p, nullptr, {});
    CHECK_EQ(shape.size(), was.joints.size());
    const std::vector<rule::Delta> d = rule::deltas(was, p);
    for (int pose = 0; pose < 2; ++pose) {
        std::vector<rule::Xform> locals = rule::bind_locals(was.joints);
        if (pose) {  // the arm and the head turn
            locals[3] = locals[3] * rule::turn(0, 40, -25);
            locals[4] = locals[4] * rule::turn(70, 0, 10);
            locals[6] = locals[6] * rule::turn(-15, 20, 0);
        }
        // As render/gw2bgfx_view.cpp poses a shaped rig (column vectors here).
        std::vector<rule::Xform> view(was.joints.size());
        for (size_t j = 0; j < was.joints.size(); ++j) {
            CHECK_EQ(shape[j].joint, was.joints[j].name);
            const int parent = was.joints[j].parent;
            rule::Xform own = locals[j];
            for (size_t k = 0; k < 3; ++k) own.t[k] *= shape[j].place[k];
            own = own * rule::from_rows(shape[j].local);
            view[j] = (parent >= 0 ? view[static_cast<size_t>(parent)] * own : own) ;
        }
        std::vector<rule::Xform> skin = view;
        for (size_t j = 0; j < skin.size(); ++j) skin[j] = view[j] * rule::from_rows(shape[j].skin);
        const std::vector<P3> got = rule::skinned(was, skin), want = rule::skinned(was, rule::worlds(was.joints, d, locals));
        CHECK(worst(got, want) < 1e-4);
        if (!pose) {
            ModelPreview baked = was;
            apply_physique(baked, p);
            CHECK(worst(got, rule::stored(baked)) < 1e-4);
        }
    }
}

// ---------------------------------------------------------------- real data --

namespace {

struct Live {
    Gw2Dat dat;
    std::optional<castlemist::composite::Composite> comp;
};

Live& live() {
    static std::unique_ptr<Live> l;
    if (!l) {
        l = std::make_unique<Live>();
        load_dat_file(l->dat, castlemist::test_ripper::real_dat());
        l->comp = load_composite(l->dat);
    }
    return *l;
}

struct RaceSex {
    const char* race;
    const char* gender;
};
constexpr RaceSex kRaces[] = {{"Asura", "Male"}, {"Asura", "Female"}, {"Charr", "Male"},   {"Charr", "Female"}, {"Human", "Male"},
                              {"Human", "Female"}, {"Norn", "Male"},  {"Norn", "Female"}, {"Sylvari", "Male"}, {"Sylvari", "Female"}};

// The race with nothing on: body, face, ears, the first hair; the models as they come.
ModelPreview bare(const RaceSex& r, bool animations) {
    ch::CharacterManifest m;
    m.race = r.race;
    m.gender = r.gender;
    AssemblyOptions opt;
    opt.face_morphs = false;
    opt.weapons = WeaponPlacement::None;
    opt.animations = animations;
    ModelPreview model;
    const AssemblyReport rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt);
    CHECK(rep.ok);
    return model;
}

const std::vector<BoneScalePreset>& presets_of(const RaceSex& r) {
    CHECK(live().comp.has_value());
    const castlemist::composite::CompositeRace* race = live().comp->race(std::string(r.race) + r.gender);
    CHECK(race != nullptr);
    return race->body_bone_scales;
}

std::string short_name(const std::string& joint) { return joint.rfind("bone:", 0) == 0 ? joint.substr(5) : joint; }

// The joint that weighs most on vertex `at` of the skinned meshes, in rule::stored's order.
std::string heaviest_joint(const ModelPreview& m, size_t at) {
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (!mesh.hasSkin) continue;
        if (at >= mesh.vertices.size()) {
            at -= mesh.vertices.size();
            continue;
        }
        const GVertex& v = mesh.vertices[at];
        int best = 0;
        for (int k = 1; k < 4; ++k)
            if (v.bwt[k] > v.bwt[best]) best = k;
        return v.bidx[best] < m.joints.size() ? short_name(m.joints[v.bidx[best]].name) : std::string("?");
    }
    return "?";
}

} // namespace

// Every race, sex and body type, on the bare character: each is the game's rule. The table (lines
// that start with "SIZE|") says how far each moves the vertices from the model as it came.
CM_TEST(physique_dat, every_body_type_is_the_games_rule) {
    castlemist::test_ripper::real_dat();
    std::printf("SIZE|race sex|type|joints with a carried size|largest move|mean move|vertices moved > 0.05|where|joints carrying\n");
    size_t unchanged = 0, changed = 0;
    for (const RaceSex& r : kRaces) {
        const ModelPreview was = bare(r, false);
        const std::vector<BoneScalePreset>& presets = presets_of(r);
        CHECK(!presets.empty());
        for (size_t p = 0; p < presets.size(); ++p) {
            const std::vector<rule::Delta> d = rule::deltas(was, presets[p]);
            std::string carrying;
            size_t carriers = 0;
            for (size_t j = 0; j < d.size(); ++j)
                if (d[j].any && d[j].carries()) {
                    ++carriers;
                    carrying += (carrying.empty() ? "" : " ") + short_name(was.joints[j].name);
                }
            ModelPreview now = was;
            const size_t moved = apply_physique(now, presets[p]);
            CHECK_EQ(moved, size_t(std::count_if(d.begin(), d.end(), [](const rule::Delta& x) { return x.any; })));
            ++(moved ? changed : unchanged);
            // The game's rule, to what a float holds at a character's size (~100 units).
            const std::vector<rule::Xform> frames = rule::worlds(was.joints, d, rule::bind_locals(was.joints));
            const std::vector<P3> got = rule::stored(now), want = rule::skinned(was, frames), old = rule::stored(was);
            CHECK(worst(got, want) < 2e-3);
            for (size_t j = 0; j < now.joints.size(); ++j)
                CHECK(rule::distance({now.joints[j].pos[0], now.joints[j].pos[1], now.joints[j].pos[2]},
                                     {frames[j].t[0], frames[j].t[1], frames[j].t[2]}) < 2e-3);
            check_scale_kept(now, was);
            double largest = 0, sum = 0;
            size_t where = 0, over = 0;
            for (size_t i = 0; i < got.size(); ++i) {
                const double move = rule::distance(got[i], old[i]);
                sum += move;
                over += move > 0.05;
                if (move > largest) largest = move, where = i;
            }
            std::printf("SIZE|%s %s|%zu|%zu|%.2f|%.3f|%zu of %zu|%s|%s\n", r.race, r.gender, p, carriers, largest,
                        got.empty() ? 0.0 : sum / double(got.size()), over, got.size(), heaviest_joint(was, where).c_str(),
                        carrying.c_str());
        }
    }
    CHECK(unchanged > 0);
    CHECK(changed > 0);
    std::fflush(stdout);
}

// Clips on a body type, against the game's rule on the animated skeleton. At every sample each
// joint's origin is where the rule puts it. A vertex that one joint moves, with even sizes only
// above that joint, is where the rule puts it. Two things the baked form cannot follow, and the
// lines "T66c|" say by how much:
//  - a vertex shared by joints the body type moves differently: its bind place is the blend of
//    theirs, and in a pose the joints pull that one place (the rule as it was had this too);
//  - a joint that turns under an uneven size keeps its bind pose's stretch (the bones keep unit
//    scale; the game shears it).
CM_TEST(physique_dat, clips_play_the_games_rule) {
    castlemist::test_ripper::real_dat();
    std::printf("T66c|race sex|type|samples|joint origins, largest|one joint, even above: largest|shared, even above: largest|mean|"
                "uneven above: largest|mean|vertices|where\n");
    for (const RaceSex& r : {kRaces[7], kRaces[5], kRaces[0]}) {  // norn women, human women, asura men
        ModelPreview authored = bare(r, true);
        CHECK(!authored.animClips.empty());
        // Eight clips spread over the set, each with many joints moving.
        std::vector<size_t> busy;
        for (size_t c = 0; c < authored.animClips.size(); ++c)
            if (authored.animClips[c].valid && authored.animClips[c].duration > 0.2f && authored.animClips[c].tracks.size() >= 20)
                busy.push_back(c);
        CHECK(busy.size() >= 8);
        std::vector<castlemist::granny::Anim> clips;
        for (size_t i = 0; i < 8; ++i) clips.push_back(authored.animClips[busy[i * (busy.size() - 1) / 7]]);
        authored.animClips = clips;
        const std::vector<BoneScalePreset>& presets = presets_of(r);
        for (size_t p = 0; p < presets.size(); ++p) {
            const std::vector<rule::Delta> d = rule::deltas(authored, presets[p]);
            if (std::none_of(d.begin(), d.end(), [](const rule::Delta& x) { return x.any && x.carries(); })) continue;
            // A joint under an uneven size: some joint above it carries one.
            std::vector<char> uneven_above(d.size(), 0);
            for (size_t j = 0; j < d.size(); ++j) {
                const int parent = authored.joints[j].parent;
                if (parent < 0 || static_cast<size_t>(parent) >= j) continue;
                const rule::Delta& u = d[static_cast<size_t>(parent)];
                uneven_above[j] = uneven_above[static_cast<size_t>(parent)] ||
                                  u.uneven();
            }
            ModelPreview m = authored;
            ClipRebaseReport rep;
            CHECK(apply_physique(m, presets[p], &rep) > 0);
            CHECK(rep.holds());
            const auto floats = [](const ModelPreview& x) {
                size_t k = 0;
                for (const auto& clip : x.animClips)
                    for (const auto& t : clip.tracks)
                        for (const auto* c : {&t.pos, &t.ori, &t.sca}) k += c->knots.size() + c->controls.size();
                return k;
            };
            std::printf("T66m|%s %s|%zu|tracks keyed again %zu, only stretched %zu|clip data x%.2f\n", r.race, r.gender, p, rep.baked,
                        rep.stretched, double(floats(m)) / double(floats(authored)));
            struct Stat {
                double largest = 0, sum = 0;
                size_t n = 0, where = 0;
                void add(double e, size_t at) {
                    sum += e, ++n;
                    if (e > largest) largest = e, where = at;
                }
                double mean() const { return n ? sum / double(n) : 0.0; }
            } one, shared, uneven;
            double origin = 0;
            size_t samples = 0;
            for (size_t c = 0; c < m.animClips.size(); ++c) {
                const std::vector<float> times = castlemist::exportgltf::animation_sample_times(m.animClips[c].duration, kCharacterClipFps);
                for (size_t s = 0; s < 5; ++s) {
                    const float t = times[s * (times.size() - 1) / 4];
                    std::vector<char> ok;
                    const std::vector<rule::Xform> locals = rule::pose_locals(authored.joints, clip_world_pose(authored, c, t), &ok);
                    const std::vector<rule::Xform> game = rule::worlds(authored.joints, d, locals);
                    const std::vector<JointMatrix> posed = clip_world_pose(m, c, t);
                    std::vector<rule::Xform> exported(posed.size());
                    for (size_t j = 0; j < posed.size(); ++j) {
                        exported[j] = rule::from_rows(posed[j]);
                        if (ok[j]) origin = std::max(origin, rule::distance({exported[j].t[0], exported[j].t[1], exported[j].t[2]},
                                                                           {game[j].t[0], game[j].t[1], game[j].t[2]}));
                    }
                    const std::vector<P3> got = rule::skinned(m, exported), want = rule::skinned(authored, game);
                    CHECK_EQ(got.size(), want.size());
                    size_t i = 0;
                    for (const ModelMeshCPU& mesh : authored.meshes) {
                        if (!mesh.hasSkin) continue;
                        for (const GVertex& v : mesh.vertices) {
                            bool sound = true, under = false;
                            int joints = 0;
                            for (int k = 0; k < 4; ++k)
                                if (v.bwt[k] > 0 && v.bidx[k] < ok.size()) {
                                    sound = sound && ok[v.bidx[k]];
                                    under = under || uneven_above[v.bidx[k]];
                                    joints += v.bwt[k] > 0.001f;
                                }
                            if (sound) (under ? uneven : joints <= 1 ? one : shared).add(rule::distance(got[i], want[i]), i);
                            ++i;
                        }
                    }
                    ++samples;
                }
            }
            CHECK(origin < 5e-3);
            CHECK(one.largest < 5e-3);
            std::printf("T66c|%s %s|%zu|%zu|%.5f|%.5f|%.3f|%.4f|%.3f|%.4f|%zu|%s\n", r.race, r.gender, p, samples, origin,
                        one.largest, shared.largest, shared.mean(), uneven.largest, uneven.mean(), uneven.n / std::max<size_t>(1, samples),
                        uneven.n ? heaviest_joint(authored, uneven.where).c_str() : "-");
        }
    }
    std::fflush(stdout);
}

// What says that the place values are factors, 0 = no change, and not something to add. A body
// type's left and right records name bones whose places on their parents are each other's
// negative: the pair stays one with equal values if they multiply, with opposite ones if they
// add. The file has them equal. And no value is over 1, whatever the bone's length.
CM_TEST(physique_dat, place_values_are_factors) {
    castlemist::test_ripper::real_dat();
    size_t values = 0, nothing_to_multiply = 0, equal = 0, opposite = 0;
    for (const RaceSex& r : kRaces) {
        const ModelPreview m = bare(r, false);
        const std::vector<rule::Xform> locals = rule::bind_locals(m.joints);
        std::map<uint64_t, size_t> by_token;
        std::map<std::string, size_t> by_name;
        for (size_t j = 0; j < m.joints.size(); ++j) {
            by_token.emplace(castlemist::model::tokenizeBoneName(m.joints[j].name), j);
            by_name.emplace(m.joints[j].name, j);
        }
        for (const BoneScalePreset& p : presets_of(r))
            for (const BoneScaleGroup& g : p.groups)
                for (const BoneScaleSub& s : g.subs) {
                    const auto at = by_token.find(s.bone);
                    for (size_t k = 6; k < 9; ++k) CHECK(std::fabs(s.values[k]) <= 1.0f);
                    if (at == by_token.end()) continue;
                    // The right one of a left bone: WristL, IndexL01, FLCloth01.
                    auto other = by_name.end();
                    std::string name = m.joints[at->second].name;
                    for (size_t c = 0; c < name.size() && other == by_name.end(); ++c)
                        if (name[c] == 'L') name[c] = 'R', other = by_name.find(name), name[c] = 'L';
                    const BoneScaleSub* pair = nullptr;
                    for (const BoneScaleSub& o : g.subs)
                        if (other != by_name.end() && o.bone == castlemist::model::tokenizeBoneName(other->first)) pair = &o;
                    for (size_t k = 0; k < 3; ++k) {
                        const double v = s.values[6 + k], here = locals[at->second].t[k];
                        if (v == 0) continue;
                        ++values;
                        nothing_to_multiply += std::fabs(here) < 1e-3;
                        if (!pair) continue;
                        const double there = locals[other->second].t[k];
                        if (std::fabs(here) < 0.5 || std::fabs(here + there) > 0.05 * std::fabs(here)) continue;
                        equal += std::fabs(v - pair->values[6 + k]) < 1e-4;
                        opposite += std::fabs(v + pair->values[6 + k]) < 1e-4;
                    }
                }
    }
    std::printf("PLACE|values %zu|on a coordinate of 0: %zu|mirrored pairs: equal %zu, opposite %zu\n", values, nothing_to_multiply, equal, opposite);
    CHECK(values > 100);
    CHECK(nothing_to_multiply * 20 < values);
    CHECK(equal > 20);
    CHECK(opposite * 10 < equal);
    std::fflush(stdout);
}

// The left wrist's effect point is a mirror of the right one: its scale has one negative axis. Its
// rotation must stay a rotation, and rotation x scale must still give the stored bind.
CM_TEST(physique, a_mirrored_joint_keeps_a_true_rotation) {
    for (int axis = 0; axis < 3; ++axis) {
        ModelPreview m = rig(hands());
        ModelJoint& finger = m.joints[2];
        for (int r = 0; r < 4; ++r) finger.invWorld[r * 4 + axis] = -finger.invWorld[r * 4 + axis];   // its own frame, mirrored
        finger.localScale[axis * 4] = -1;
        apply_physique(m, preset({record("bone:WristL", 0, {0, 0, 0, 0.5f, 0.5f, 0.5f, 0, 0, 0})}));
        const float* q = m.joints[2].localQuat;
        CHECK_NEAR(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3], 1.0f, 1e-5);
        CHECK_NEAR(std::fabs(q[3]), 1.0f, 1e-5);   // unturned: the mirror is in the scale alone
    }
}
