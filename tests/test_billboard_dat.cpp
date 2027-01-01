/// @file
/// @brief Bones that turn to the camera on the real archive: a campfire's glow, a candle's flame, the Wizard's
///        orb and a big fire. Their cards must lie as the turn expects them: Y is the way they face.

#include "test_framework.h"
#include "gw2_fixture.h"

#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/billboard_pose.h"
#include "castlemist/extract/entry_extractor.h"

#include <cmath>
#include <cstdlib>
#include <exception>
#include <vector>

namespace {

namespace ex = castlemist::extract;
using castlemist::granny::PoseXform;
using castlemist::granny::detail::poseM3Vec;

/// How the faces on bones of one kind lie towards the viewer: 1 = every one is square on to them.
struct Facing { int triangles = 0; double sum = 0, area = 0; double mean() const { return area > 0 ? sum / area : 0; } };

Facing facing(const ModelPreview& m, uint8_t kind, const ex::BillboardRig::Pose& pose, const float viewer[3]) {
    Facing f;
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (!mesh.hasSkin) continue;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            float p[3][3];
            bool mine = true;
            for (int c = 0; c < 3 && mine; ++c) {
                const GVertex& v = mesh.vertices[mesh.indices[i + c]];
                const size_t b = v.bidx[0];
                mine = v.bwt[0] > 0.99f && b < m.joints.size() && m.joints[b].billboard == kind;
                if (!mine) break;
                // Into the bone and out again: the bind matrix of row vectors, then the pose.
                const float* w = m.joints[b].invWorld;
                const float at[3] = {v.px, v.py, v.pz};
                float local[3], out[3];
                for (int k = 0; k < 3; ++k) local[k] = at[0] * w[k] + at[1] * w[4 + k] + at[2] * w[8 + k] + w[12 + k];
                poseM3Vec(pose[b].lin, local, out);
                for (int k = 0; k < 3; ++k) p[c][k] = out[k] + pose[b].pos[k];
            }
            if (!mine) continue;
            float a[3], b[3];
            for (int k = 0; k < 3; ++k) { a[k] = p[1][k] - p[0][k]; b[k] = p[2][k] - p[0][k]; }
            const float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
            const double len = std::hypot(n[0], n[1], n[2]);
            if (len < 1e-9) continue;
            ++f.triangles;
            f.area += len;
            f.sum += std::fabs(n[0] * viewer[0] + n[1] * viewer[1] + n[2] * viewer[2]);
        }
    }
    return f;
}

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

struct Known { uint32_t file; size_t bones, full, upright; };

} // namespace

CM_TEST(billboard_dat, known_models_turn_their_cards_to_the_viewer) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    for (const Known k : {Known{72815, 3, 1, 0}, {80820, 3, 0, 1}, {3124823, 4, 1, 0}, {1765072, 57, 17, 8}}) {
        FIXTURE_ROW(dat, k.file, "MODL");
        const auto m = load_model_by_fileid(dat, k.file, false);
        CHECK(m != nullptr);
        size_t full = 0, upright = 0;
        ex::BillboardRig::Pose bind;
        for (const ModelJoint& j : m->joints) {
            full += j.billboard == ex::kBillboardFull;
            upright += j.billboard == ex::kBillboardUpright;
            bind.push_back(ex::bind_pose(j.invWorld));
        }
        CHECK_EQ(m->joints.size(), k.bones);
        CHECK_EQ(full, k.full);
        CHECK_EQ(upright, k.upright);
        const ex::BillboardRig rig = ex::BillboardRig::of(m->joints);
        const float up[3] = {0, 0, -1};
        double ball = -1;
        for (const auto& look : {std::array{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.6f, 0.0f, 0.8f}}) {
            ex::BillboardRig::Pose pose = bind;
            rig.turn(pose, ex::billboard_view(look.data(), up));
            const float viewer[3] = {-look[0], -look[1], -look[2]};
            const Facing f = facing(*m, ex::kBillboardFull, pose, viewer), u = facing(*m, ex::kBillboardUpright, pose, viewer);
            if (k.file == 72815) {   // a flat card, square on from everywhere
                CHECK_EQ(f.triangles, 2);
                CHECK_NEAR(f.mean(), 1.0, 1e-4);
            }
            if (k.file == 80820) {   // upright: as far as the camera is level
                CHECK_EQ(u.triangles, 2);
                CHECK_NEAR(u.mean(), std::hypot(look[0], look[1]), 1e-4);
            }
            if (k.file == 3124823) {   // a ball that shows the same side to everyone
                CHECK(f.triangles > 0);
                if (ball < 0) ball = f.mean();
                CHECK_NEAR(f.mean(), ball, 1e-4);
            }
            for (size_t b = 0; b < bind.size(); ++b) {
                int above = m->joints[b].parent;
                while (above >= 0 && !m->joints[above].billboard) above = m->joints[above].parent;
                if (above >= 0) continue;   // it goes where the turned one above it takes it
                for (int i = 0; i < 3; ++i) CHECK_NEAR(pose[b].pos[i], bind[b].pos[i], 1e-3f);
            }
        }
    }
}
