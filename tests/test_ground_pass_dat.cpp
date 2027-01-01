/// @file
/// @brief Effects and the ground with the game's own files: which clips say how the ground passes under them
///        (castlemist/extract/ground_pass.h), and the push of the view of the siege turtle.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/ground_pass.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/skillfx/effects.h"
#include "castlemist/skillfx/skill_book.h"
#include "skillfx/detail/content_reader.h"
#include "ui/detail/map_window_shake.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <vector>

namespace ex = castlemist::extract;
namespace fx = castlemist::skillfx;
namespace cntc = castlemist::cntc;
namespace gr = castlemist::granny;

namespace {

/// What the bones do that are at their lowest and go as fast as @p speed: the way most of them go, times the speed.
std::array<float, 2> under_the_feet(const std::vector<gr::PoseBone>& rig, const gr::Anim& clip, float speed) {
    constexpr int kLooks = 60;
    std::vector<std::vector<gr::PoseXform>> look(kLooks + 1);
    for (int i = 0; i <= kLooks; ++i) gr::composePose(rig, &clip, clip.duration * float(i) / kLooks, look[size_t(i)]);
    std::vector<std::array<float, 2>> ways;
    for (size_t b = 0; b < rig.size(); ++b) {
        float low = -1e30f;
        for (const auto& pose : look) low = std::max(low, pose[b].pos[2]);
        for (size_t i = 0; i < kLooks; ++i) {
            const float *p = look[i][b].pos, *q = look[i + 1][b].pos;
            const float x = (q[0] - p[0]) * kLooks / clip.duration, y = (q[1] - p[1]) * kLooks / clip.duration, fast = std::hypot(x, y);
            if (low - p[2] < 0.7f && std::fabs(fast - speed) < 0.15f * speed) ways.push_back({x / fast, y / fast});
        }
    }
    std::array<float, 2> best{};
    for (const auto& a : ways) {
        std::array<float, 2> sum{};
        for (const auto& b : ways)
            if (a[0] * b[0] + a[1] * b[1] > 0.94f) sum[0] += b[0], sum[1] += b[1];
        if (std::hypot(sum[0], sum[1]) > std::hypot(best[0], best[1])) best = sum;
    }
    const float all = std::max(std::hypot(best[0], best[1]), 1e-6f);
    return {best[0] / all * speed, best[1] / all * speed};
}

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static bool tried = false;
    if (!tried) {
        tried = true;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) load_dat_file(dat, path);
    }
    if (dat.mft_data_list.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

}  // namespace

// The names against the feet: what stands goes back as fast as the clip says. A wolf and a tank on many legs, whose
// legs go plainly to and fro; the feet of people are not as easy to read.
CM_TEST(ground_pass_dat, the_ways_of_real_clips) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    for (const auto& [file, least] : {std::pair{830707u, 3}, {1759898u, 8}}) {
        FIXTURE_ROW(dat, file, "MODL");
        const auto m = load_model_by_fileid(dat, file, false);
        CHECK(m != nullptr);
        std::vector<gr::PoseBone> rig;
        for (const ModelJoint& j : m->joints) rig.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
        int named = 0;
        for (size_t c = 0; c < m->animClips.size() && c < m->animClipMoveSpeed.size(); ++c) {
            const float speed = m->animClipMoveSpeed[c];
            const auto by = ex::ground_under(m->animClips[c].name, speed);
            if (by[0] == 0 && by[1] == 0) continue;
            ++named;
            const auto feet = under_the_feet(rig, m->animClips[c], speed);
            CHECK_NEAR(by[0], feet[0], 0.1f * speed);
            CHECK_NEAR(by[1], feet[1], 0.1f * speed);
        }
        CHECK_EQ(named, least);
    }
    // People: every clip with a speed that is a walk of its own.
    size_t moving = 0, said = 0;
    for (const uint32_t file : {28187u, 28835u, 29175u, 29193u, 29213u, 30126u}) {
        FIXTURE_ROW(dat, file, "MODL");
        const auto m = load_model_by_fileid(dat, file, false);
        CHECK(m != nullptr);
        for (size_t c = 0; c < m->animClips.size() && c < m->animClipMoveSpeed.size(); ++c) {
            if (!(m->animClipMoveSpeed[c] > 1)) continue;
            const auto by = ex::ground_under(m->animClips[c].name, m->animClipMoveSpeed[c]);
            ++moving, said += by[0] != 0 || by[1] != 0;
        }
    }
    std::printf("    people: %zu clips with a speed, %zu say the way\n", moving, said);
    CHECK(said * 5 > moving * 4);
}

// What the Map window shows for the turtle is what its landing starts.
CM_TEST(ground_pass_dat, the_push_of_the_turtle) {
    Gw2Dat& dat = shared_dat();
    const cntc::PackSet set = fx::read_content_packs([&](uint32_t id) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(dat, id);
        if (!base || base > dat.mft_data_list.size()) return {};
        const auto& row = dat.mft_data_list[base - 1];
        return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
    });
    std::vector<fx::CameraShake> pushes;
    for (size_t pack = 0; pack < set.packs.size(); ++pack)
        for (const cntc::Object& o : set.packs[pack].objects) {
            if (o.type != 158 || o.code_name != "tbPUM.VxOWz") continue;
            for (const cntc::Ref& ref : o.refs) {
                const auto [p, to] = set.resolve(pack, ref);
                if (!p || !to || to->type != 183) continue;
                for (const fx::SkillPart& leaf : fx::detail::read_effect(fx::detail::Reader(set), {size_t(p - set.packs.data()), to->begin}, {}))
                    if (leaf.shake) pushes.push_back(*leaf.shake);
            }
        }
    CHECK(!pushes.empty());
    const fx::CameraShake ours = castlemist::ui::turtle_shake();
    for (const fx::CameraShake& s : pushes) {
        CHECK(s.push == ours.push && s.weaker == ours.weaker && s.any_way == ours.any_way);
        CHECK_EQ(s.damping, ours.damping);
        CHECK_EQ(s.stiffness, ours.stiffness);
        CHECK_EQ(s.speed, ours.speed);
        CHECK_EQ(s.reach, ours.reach);
        CHECK(s.way == ours.way);
    }
}
