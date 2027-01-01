/// @file
/// @brief Three real scenes played by the numbers (castlemist/extract/cinematic_play.h):
///        the cameras see their actors, the cuts name their cameras, the clips exist.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/cinematic_play.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/world/anim.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

Gw2Dat& play_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

ex::CinematicPlay play_of(uint32_t row) {
    const auto p = ex::make_cinematic_play(ex::read_cinematic(gw2::row_bytes(play_dat(), row)), 0);
    CHECK(p.ok);
    CHECK(p.in_map());
    return p;
}

/// Degrees between where the camera on at @p t looks and the actor named @p name.
double off_centre(const ex::CinematicPlay& p, const char* name, double t) {
    const auto c = p.cameras.at(static_cast<size_t>(p.camera_at(t))).at(t);
    for (const auto& a : p.actors) {
        if (ex::cinematic_name(a.name) != name) continue;
        CHECK(a.visible(t));
        const auto m = a.matrix(t);
        double dot = 0, len = 0;
        for (int k = 0; k < 3; ++k) {
            const double d = m[12 + k] - c.pos[k];
            dot += d * c.forward[k];
            len += d * d;
        }
        return std::acos(std::clamp(dot / std::sqrt(len), -1.0, 1.0)) * 180.0 / 3.14159265358979;
    }
    CHECK(false);
    return 180;
}

std::string camera_name(const ex::CinematicPlay& p, double t) {
    return ex::cinematic_name(p.cameras.at(static_cast<size_t>(p.camera_at(t))).name);
}

} // namespace

// Base 405094: Zhaitan arrives. One camera, one dragon, no cut list.
CM_TEST(cinematic_play_dat, zhaitan_is_in_front_of_the_camera) {
    const auto p = play_of(FIXTURE_ROW(play_dat(), 454458, "CINP"));
    CHECK_EQ(ex::cinematic_map_codename(p.map), std::string("risendragonstory"));
    CHECK_NEAR(p.length, 22, 1e-4);
    CHECK(p.cuts.empty());
    CHECK_NEAR(off_centre(p, "modela", 0.92), 36, 1.5);
    CHECK_NEAR(off_centre(p, "modela", 13.75), 20, 1.5);
}

// Base 438926: Kasmeer unveils the tower. Five cameras in the order the cut list gives.
CM_TEST(cinematic_play_dat, kasmeer_stays_in_the_picture) {
    const auto p = play_of(FIXTURE_ROW(play_dat(), 665486, "CINP"));
    CHECK_EQ(p.cameras.size(), 5u);
    CHECK_EQ(camera_name(p, 0), std::string("cama"));
    CHECK_EQ(camera_name(p, 6.8), std::string("camb"));
    CHECK_EQ(camera_name(p, 31), std::string("came"));  // not in the order of the list of cameras
    CHECK_EQ(camera_name(p, 50), std::string("camd"));
    CHECK(off_centre(p, "kasmeer", 2.3) < 15);
    CHECK(off_centre(p, "kasmees", 6.9) < 13);
    CHECK(off_centre(p, "kasmeev", 20.7) < 3);
    // The clips she is told to play are clips of her model.
    const auto tpl = std::getenv("GW2_TEST_TEMPLATE");
    std::string err;
    if (!tpl || !castlemist::tpl::load_from_file(tpl, err)) SKIP_NO_DATA("needs GW2_TEST_TEMPLATE");
    size_t named = 0;
    for (const auto& a : p.actors) {
        if (ex::cinematic_name(a.name) != "kasmeer") continue;
        const auto m = load_model_by_fileid(play_dat(), a.fileId, ModelLoadOptions{false, false});
        CHECK(m != nullptr);
        for (const auto& c : a.clips)
            named += !castlemist::world::resolve_prop_sequence(m->animClipTokens, c.clip).empty();  // kneel is kneel04, kneel08
        CHECK(named > 0);
        CHECK(named == a.clips.size());
    }
    CHECK(named > 0);
}

// Base 611301, Soo-Won's three models have more bones than a byte can number, and one
// actor plays a clip its model does not have, but the animation file beside it.
CM_TEST(cinematic_play_dat, soo_won_has_her_clips) {
    const auto p = play_of(FIXTURE_ROW(play_dat(), 2586647, "CINP"));
    const auto tpl = std::getenv("GW2_TEST_TEMPLATE");
    std::string err;
    if (!tpl || !castlemist::tpl::load_from_file(tpl, err)) SKIP_NO_DATA("needs GW2_TEST_TEMPLATE");
    size_t big = 0, further = 0;
    for (const auto& a : p.actors) {
        if (!a.fileId || a.clips.empty()) continue;
        const auto m = load_model_by_fileid(play_dat(), a.fileId, ModelLoadOptions{false, false});
        CHECK(m != nullptr);
        if (!m) continue;
        big += m->joints.size() > 256;
        for (const auto& c : a.clips) {
            if (!castlemist::world::resolve_prop_sequence(m->animClipTokens, c.clip).empty()) continue;
            CHECK(a.animFileId != 0 && a.animFileId != a.fileId);
            const auto more = load_model_by_fileid(play_dat(), a.animFileId, ModelLoadOptions{false, false});
            CHECK(more != nullptr);
            CHECK(more && !castlemist::world::resolve_prop_sequence(more->animClipTokens, c.clip).empty());
            ++further;
        }
    }
    CHECK_EQ(big, size_t{3});
    CHECK_EQ(further, size_t{1});
}

// Base 611306: the Jade Sea. Fifteen cameras, each cut naming one that exists.
CM_TEST(cinematic_play_dat, jade_sea_cuts_through_fifteen_cameras) {
    const auto p = play_of(FIXTURE_ROW(play_dat(), 2586650, "CINP"));
    CHECK_EQ(p.cuts.size(), 15u);
    for (const auto& c : p.cuts) CHECK(c.camera >= 0);
    CHECK_EQ(camera_name(p, 80), std::string("cameraa"));
    CHECK(off_centre(p, "modelz", 60.96) < 8);
    CHECK_NEAR(off_centre(p, "modela", 70.34), 11, 1.5);
}
