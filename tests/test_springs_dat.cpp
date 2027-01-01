/// @file
/// @brief Bones that swing, on the real archive: plush toys, a staff, a cape, a tree, the body all armour of a
///        human shares. Each is shaken about in the wind at three frame rates, held to its own limits, and
///        must come to rest again.

#include "test_framework.h"
#include "gw2_fixture.h"

#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/spring_bones.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <numbers>
#include <vector>

namespace {

namespace ex = castlemist::extract;
using castlemist::granny::PoseXform;
using castlemist::granny::detail::poseM3Vec;
using castlemist::model::SpringBone;
using castlemist::model::SpringValue;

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

/// Where bone @p b is in its parent, by a pose whose bones only turn.
void in_parent(const ex::SpringRig::Pose& pose, size_t b, size_t p, float out[3]) {
    const float* m = pose[p].lin;
    const float size = m[0] * m[0] + m[3] * m[3] + m[6] * m[6];
    const float d[3] = {pose[b].pos[0] - pose[p].pos[0], pose[b].pos[1] - pose[p].pos[1], pose[b].pos[2] - pose[p].pos[2]};
    for (int k = 0; k < 3; ++k) out[k] = (m[k] * d[0] + m[3 + k] * d[1] + m[6 + k] * d[2]) / std::max(size, 1e-12f);
}

/// Whether every spring of @p m is inside its own limits in @p pose; says which is not.
bool inside(const ModelPreview& m, const ex::SpringRig::Pose& bind, const ex::SpringRig::Pose& pose) {
    using namespace castlemist::model;
    for (size_t b = 0; b < m.joints.size(); ++b) {
        const auto& s = m.joints[b].spring;
        const int up = m.joints[b].parent;
        if (!s || up < 0) continue;
        float was[3], now[3];
        in_parent(bind, b, static_cast<size_t>(up), was);
        in_parent(pose, b, static_cast<size_t>(up), now);
        const float a = std::hypot(was[0], was[1], was[2]), c = std::hypot(now[0], now[1], now[2]);
        if (a < 1e-3f) continue;
        for (const float v : pose[b].lin) if (!std::isfinite(v)) return false;
        if (s->links.empty()) {   // a link may push it past the others
            const float longer = s->flags & kSpringStretch ? std::max((*s)[SpringValue::OuterStop], 0.0f) : 0.0f;
            const float shorter = s->flags & kSpringStretch ? std::max((*s)[SpringValue::InnerStop], 0.0f) : 0.0f;
            const float slack = 0.002f * a + 0.01f;
            if (c > a + longer + slack || c < std::max(a - shorter, 0.0f) - slack) {
                std::printf("    %s is %.3f long, made %.3f\n", m.joints[b].name.c_str(), c, a);
                return false;
            }
            if ((s->flags & kSpringTurnsParent) || c < 1e-3f) continue;   // seen from the turned parent it never leans
            const float wide = s->flags & kSpringEllipse ? std::max(1.0f, (*s)[SpringValue::EllipseRatio]) : 1.0f;
            const float lean = std::acos(std::clamp((was[0] * now[0] + was[1] * now[1] + was[2] * now[2]) / (a * c), -1.0f, 1.0f));
            const float most = s->flags & kSpringCone ? (*s)[SpringValue::AngleStop] * wide : 0.0f;
            if (lean > most + 0.01f) {
                std::printf("    %s leans %.3f, at most %.3f\n", m.joints[b].name.c_str(), lean, most);
                return false;
            }
        }
    }
    return true;
}

struct Known { uint32_t file; size_t bones, springs; bool wind; };

} // namespace

CM_TEST(springs_dat, known_models_stay_inside_their_limits_and_come_to_rest) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    for (const Known k : {Known{1518918, 57, 37, false}, {543812, 32, 19, false}, {3584561, 37, 14, false},
                          {2229210, 46, 9, false}, {3193390, 32, 7, false}, {969351, 20, 7, true}}) {
        FIXTURE_ROW(dat, k.file, "MODL");
        const auto m = load_model_by_fileid(dat, k.file, false);
        CHECK(m != nullptr);
        const ex::SpringRig rig = ex::spring_rig(*m);
        CHECK_EQ(m->joints.size(), k.bones);
        CHECK_EQ(rig.size(), k.springs);
        CHECK_EQ(rig.feels_wind(), k.wind);
        ex::SpringRig::Pose bind;
        for (const ModelJoint& j : m->joints) bind.push_back(ex::bind_pose(j.invWorld));
        for (const float rate : {24.0f, 60.0f, 144.0f}) {
            ex::SpringState state;
            ex::SpringFrame f;
            f.seconds = 1 / rate;
            float most = 0;
            for (int i = 0; i < static_cast<int>(3 * rate); ++i) {
                const float t = static_cast<float>(i) / rate, a = 2 * std::sin(2.5f * t);
                const float place[16] = {std::cos(a), std::sin(a), 0, 0, -std::sin(a), std::cos(a), 0, 0, 0, 0, 1, 0,
                                         50 * std::sin(3 * t), 40 * std::sin(5 * t), 15 * std::sin(7 * t), 1};
                f.placement = place;
                f.wind[0] = 300 * std::sin(t);
                rig.advance(state, bind, f);
                ex::SpringRig::Pose pose = bind;
                rig.apply(state, pose);
                CHECK(inside(*m, bind, pose));
                for (size_t b = 0; b < pose.size(); ++b)
                    most = std::max(most, std::hypot(pose[b].pos[0] - bind[b].pos[0], pose[b].pos[1] - bind[b].pos[1], pose[b].pos[2] - bind[b].pos[2]));
            }
            f.placement = nullptr;
            f.wind[0] = 0;
            float seconds = 0;
            for (; seconds < 30 && (seconds == 0 || state.moving()); seconds += f.seconds) rig.advance(state, bind, f);
            std::printf("    %u at %.0f a second: moved up to %.1f units, still after %.1f s\n", k.file, rate, most, seconds);
            CHECK(most > 0.5f);
            CHECK_FALSE(state.moving());
        }
    }
}

CM_TEST(springs_dat, armour_shares_the_springs_of_its_body) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    FIXTURE_ROW(dat, 16150, "MODL");
    const auto body = load_model_by_fileid(dat, 16150, false);
    CHECK(body != nullptr);
    size_t flaps = 0;
    for (const ModelJoint& j : body->joints)
        if (j.spring) {
            ++flaps;
            CHECK(j.name.find("Cloth03") != std::string::npos);
            CHECK_NEAR((*j.spring)[SpringValue::Gravity], 0.02f, 1e-4f);
            CHECK_FALSE(j.spring->own);
        }
    CHECK_EQ(flaps, size_t{8});
}

CM_TEST(springs_dat, a_piece_has_its_own_say_and_clips_change_numbers) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    FIXTURE_ROW(dat, 22879, "MODL");
    const auto piece = load_model_by_fileid(dat, 22879, false);
    CHECK(piece != nullptr);
    size_t own = 0, all = 0;
    for (const ModelJoint& j : piece->joints)
        if (j.spring) ++all, own += j.spring->own;
    CHECK_EQ(all, size_t{12});          // the body, 22877, has 14
    CHECK(own > 0);

    FIXTURE_ROW(dat, 15828, "MODL");
    const auto clips = load_model_by_fileid(dat, 15828, false);
    CHECK(clips != nullptr);
    size_t with = 0;
    for (const auto& c : clips->animClips) {
        with += !c.springTracks.empty();
        for (const auto& t : c.springTracks) {
            CHECK(t.value < castlemist::model::kSpringValues);
            CHECK(t.track < static_cast<int>(c.vectorTracks.size()));
            CHECK(std::isfinite(t.initial));
        }
    }
    CHECK(with > 0);
}
