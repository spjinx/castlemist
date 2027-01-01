/// @file
/// @brief The feet on a sloping ground (castlemist/extract/foot_pose.h) with the archive's own rigs: people
///        of five races with their own clips, a plant hound the game leaves alone, and a tank on many legs.

#include "test_framework.h"
#include "gw2_fixture.h"

#include "castlemist/extract/aim_ik.h"
#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/grounded_rig.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <vector>

namespace {

namespace ex = castlemist::extract;
using castlemist::granny::PoseXform;
using Pose = ex::FootPose::Pose;

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static bool tried = false;
    if (!tried) {
        tried = true;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try { load_dat_file(dat, path); } catch (const std::exception&) {}
        }
    }
    if (dat.mft_data_list.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

struct Rig {
    std::shared_ptr<ModelPreview> model;
    std::vector<castlemist::granny::PoseBone> bones;
    ex::GroundedRig feet;
    explicit Rig(uint32_t file) : model(load_model_by_fileid(shared_dat(), file, false)) {
        if (!model) return;
        ex::read_aim_settings(*model, shared_dat());
        for (const ModelJoint& j : model->joints) bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
        feet.set_rig(model->rigProps, model->aimSettings, bones);
        feet.set_clips(model->rigProps, model->animClipTokens, model->animClips);
    }
    int bone(const char* name) const {
        for (size_t i = 0; i < bones.size(); ++i)
            if (castlemist::model::tokenizeBoneName(bones[i].name) == castlemist::model::tokenizeBoneName(name)) return int(i);
        return -1;
    }
    /// @p clip on @p g, all the way.
    Pose on(const Pose& clip, const ex::SlopedGround& g, int index = -1) {
        feet.set_ground({});
        feet.step(clip, index, 0, false, 0, true);
        feet.set_ground(g);
        feet.step(clip, index, 0, false, 0, true);
        Pose p = clip;
        feet.apply(p);
        feet.apply_chains(p);
        return p;
    }
};

float apart(const PoseXform& a, const PoseXform& b) { return std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1], a.pos[2] - b.pos[2]); }
bool sound(const Pose& p) {
    return std::all_of(p.begin(), p.end(), [](const PoseXform& b) { return std::isfinite(b.pos[0] + b.pos[1] + b.pos[2] + b.lin[0] + b.lin[4] + b.lin[8]); });
}

} // namespace

CM_TEST(feet_dat, people_stand_and_walk_on_a_slope) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    for (const uint32_t file : {28187u, 28835u, 29175u, 29193u, 29213u, 30126u}) {
        FIXTURE_ROW(shared_dat(), file, "MODL");
        Rig rig(file);
        CHECK(rig.model && rig.model->rigProps.found && rig.model->rigProps.foot_ik);
        CHECK(rig.feet.can_stand());
        if (!rig.feet.can_stand()) continue;
        Pose rest;
        for (const ModelJoint& j : rig.model->joints) rest.push_back(ex::bind_pose(j.invWorld));
        const int legs[2][3] = {{rig.bone("bone:HipL"), rig.bone("bone:KneeL"), rig.bone("bone:AnkleL")}, {rig.bone("bone:HipR"), rig.bone("bone:KneeR"), rig.bone("bone:AnkleR")}};
        for (const auto& l : legs) for (const int b : l) CHECK(b >= 0);
        if (legs[0][0] < 0 || legs[1][0] < 0) continue;

        // At rest: flat ground changes nothing, a slope has both ankles as high over it as before.
        const auto same = [](const Pose& a, const Pose& b) { return std::memcmp(a.data(), b.data(), a.size() * sizeof(PoseXform)) == 0; };
        CHECK(same(rig.on(rest, {true, 0, 0, 0}), rest));
        float worst = 0;
        for (const float slope : {10.0f, 20.0f, 30.0f})
            for (const float turn : {0.0f, 90.0f, 180.0f, 270.0f}) {
                const ex::SlopedGround g{true, slope, turn, 0};
                const Pose p = rig.on(rest, g);
                CHECK(sound(p));
                for (const auto& l : legs) {
                    const float* was = rest[size_t(l[2])].pos;
                    worst = std::max(worst, std::fabs((-p[size_t(l[2])].pos[2] - g.height(was[0], was[1])) - -was[2]));
                }
            }
        CHECK(worst < 0.5f);

        // With its own clips: no bone of the legs gets longer, and the knees go on bending the way they did.
        size_t poses = 0, turned_over = 0, afloat = 0, stretched = 0, flat = 0;
        for (size_t c = 0; c < rig.model->animClips.size() && poses < 4000; ++c) {
            const castlemist::granny::Anim& clip = rig.model->animClips[c];
            if (!clip.valid || clip.duration <= 0) continue;
            const bool swims = ex::off_the_ground(clip.name);
            afloat += swims;
            for (int f = 0; f < 6; ++f) {
                Pose at;
                castlemist::granny::composePose(rig.bones, &clip, clip.duration * float(f) / 6, at, nullptr);
                if (!sound(at)) continue;
                ++poses;
                if (swims) {
                    CHECK(same(rig.on(at, {true, 40, 90, 10}, int(c)), at));
                    continue;
                }
                flat += !same(rig.on(at, {true, 0, 0, 0}, int(c)), at);
                for (const ex::SlopedGround& g : {ex::SlopedGround{true, 20, 0, 0}, ex::SlopedGround{true, 40, 90, 10}}) {
                    const Pose p = rig.on(at, g, int(c));
                    CHECK(sound(p));
                    for (const auto& l : legs) {
                        const size_t h = size_t(l[0]), k = size_t(l[1]), a = size_t(l[2]);
                        stretched += std::fabs(apart(p[h], p[k]) - apart(at[h], at[k])) > 0.01f || std::fabs(apart(p[k], p[a]) - apart(at[k], at[a])) > 0.01f;
                        // Which way the knee bends, along its own hinge: the same sign as in the clip.
                        const auto bend = [&](const Pose& q) {
                            float u[3], v[3];
                            for (int i = 0; i < 3; ++i) u[i] = q[k].pos[i] - q[h].pos[i], v[i] = q[a].pos[i] - q[k].pos[i];
                            const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                            float d = 0;
                            for (int i = 0; i < 3; ++i) d += n[i] * q[k].lin[3 * i + 2];
                            return d / (apart(q[h], q[k]) * apart(q[k], q[a]));
                        };
                        // A few clips bend a knee a little backward themselves.
                        const float was = bend(at), now = bend(p);
                        if (!(now < -0.02f && now < was - 0.01f)) continue;   // also a clip that folds a leg to nothing
                        ++turned_over;
                        std::printf("  %s, picture %d, leg %d, slope %g: the knee bends %.3f, in the clip %.3f\n", clip.name.c_str(), f, int(&l - legs), g.slope, now, was);
                    }
                }
            }
        }
        std::printf("  %u: %zu clips, %zu poses, ankles at rest within %.3f, %zu clips off the ground\n", file, rig.model->animClips.size(), poses, worst, afloat);
        CHECK(poses > 20);
        CHECK_EQ(flat, size_t(0));
        CHECK_EQ(stretched, size_t(0));
        CHECK_EQ(turned_over, size_t(0));
        CHECK(afloat > 10 && afloat < rig.model->animClips.size() / 2);
    }
}

CM_TEST(feet_dat, other_creatures) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    FIXTURE_ROW(shared_dat(), 830707, "MODL");
    const Rig wolf(830707);
    CHECK(wolf.model && wolf.model->rigProps.found && !wolf.feet.can_stand());

    FIXTURE_ROW(shared_dat(), 1759898, "MODL");
    Rig tank(1759898);
    CHECK(tank.model && tank.model->rigProps.chain_group && tank.model->rigProps.chains);
    CHECK(tank.feet.can_stand());
    Pose rest;
    for (const ModelJoint& j : tank.model->joints) rest.push_back(ex::bind_pose(j.invWorld));
    const Pose p = tank.on(rest, {true, 15, 0, 0});
    CHECK(sound(p) && tank.feet.active());
    size_t moved = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        moved += apart(p[i], rest[i]) > 0.1f;
        const int up = tank.bones[i].parent;
        if (up >= 0) CHECK(std::fabs(apart(p[i], p[size_t(up)]) - apart(rest[i], rest[size_t(up)])) < 0.02f);
    }
    std::printf("  1759898: %zu of %zu bones moved, %zu clips say something of the legs\n", moved, p.size(), tank.model->rigProps.clip_chains.size());
    CHECK(moved > 3 && moved < p.size());
}
