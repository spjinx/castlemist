/// @file
/// @brief The maths that plays a cinematic (castlemist/extract/cinematic_play.h), on
///        made-up keys: curves, axes and turns, cuts, clip times, damaged values.

#include "test_framework.h"

#include "castlemist/extract/cinematic_play.h"
#include "castlemist/native/gw2model_types.hpp"

#include <cmath>
#include <limits>

using namespace castlemist::extract;

namespace {

CinematicTrackView curve(int type, std::vector<CinematicCurveKey> keys) {
    CinematicTrackView t;
    t.type = static_cast<uint8_t>(type);
    t.curveKey = std::move(keys);
    return t;
}
CinematicTrackView still(int type, float v) { return curve(type, {{0, v, 0, 0}}); }

CinematicGroupView group(CinematicGroupKind kind, uint64_t name, std::vector<CinematicTrackView> tracks) {
    CinematicGroupView g;
    g.kind = kind;
    g.name = name;
    g.track = std::move(tracks);
    return g;
}

CinematicView scene(std::vector<CinematicGroupView> groups, int version = 36, float length = 10) {
    CinematicView v;
    v.ok = true;
    v.version = version;
    auto& s = v.sequence.emplace_back();
    s.length = length;
    s.map = L"Map\\Kryta\\ValleyHill.amap2";
    s.trackGroup = std::move(groups);
    return v;
}

void check_vec(const std::array<float, 3>& a, float x, float y, float z) {
    CHECK_NEAR(a[0], x, 1e-4);
    CHECK_NEAR(a[1], y, 1e-4);
    CHECK_NEAR(a[2], z, 1e-4);
}
std::array<float, 3> column(const std::array<float, 16>& m, int c) { return {m[c * 4], m[c * 4 + 1], m[c * 4 + 2]}; }

CinematicTrigger clip(float time, uint64_t token, std::array<uint8_t, 4> flags = {}, std::array<float, 4> value = {}) {
    CinematicTrigger t;
    t.time = time;
    t.token1 = token;
    t.flags = flags;
    t.value = value;
    return t;
}

} // namespace

CM_TEST(cinematic_play, a_straight_key_pair_is_a_straight_line) {
    // Both slopes equal to the change: the client's linear key.
    const CineCurve c{{{2, 10, 30, 30}, {6, 40, 0, 0}}, 5};
    CHECK_NEAR(c.at(3), 17.5, 1e-9);
    CHECK_NEAR(c.at(5), 32.5, 1e-9);
    CHECK_EQ(c.at(-1), 10.0);
    CHECK_EQ(c.at(99), 40.0);
    CHECK_EQ(CineCurve({}, 5).at(3), 5.0);
}

CM_TEST(cinematic_play, area_is_the_sum_under_the_curve) {
    const CineCurve c{{{0, 1, -3, 4}, {2, 3, 2, -1}, {3, 0, 0, 0}, {5, 2, 0, 0}}, 1};
    for (auto [from, to] : {std::pair{-1.0, 6.0}, {0.3, 1.1}, {1.5, 2.7}, {2.9, 4.9}, {-3.0, -1.0}, {5.5, 8.0}}) {
        double sum = 0;
        constexpr int n = 20000;
        for (int i = 0; i < n; ++i) sum += c.at(from + (to - from) * (i + 0.5) / n) * (to - from) / n;
        CHECK_NEAR(c.area(from, to), sum, 1e-3);
    }
    CHECK_EQ(c.area(2, 1), 0.0);
    CHECK_EQ(CineCurve({}, 2).area(1, 4), 6.0);
}

CM_TEST(cinematic_play, camera_axes_and_turns) {
    auto pose = [](float yaw, float pitch, float roll) {
        const auto v = scene({group(CinematicGroupKind::Camera, 1,
                                    {still(24, 1), still(25, 2), still(26, 3), still(27, pitch), still(28, roll),
                                     still(29, yaw), still(13, 60)})});
        const auto p = make_cinematic_play(v, 0);
        CHECK(p.ok);
        return p.cameras.at(0).at(1);
    };
    const auto flat = pose(0, 0, 0);
    check_vec(flat.pos, 1, 2, 3);
    check_vec(flat.forward, 1, 0, 0);  // yaw 0 looks along +X
    check_vec(flat.up, 0, 0, -1);
    CHECK_NEAR(flat.fovY, 3.14159265 / 3, 1e-5);
    check_vec(pose(90, 0, 0).forward, 0, 1, 0);
    check_vec(pose(0, 90, 0).forward, 0, 0, -1);  // pitch up looks up (-Z)
    check_vec(pose(0, 90, 0).up, -1, 0, 0);
    check_vec(pose(0, 0, 90).up, 0, 1, 0);
    check_vec(pose(90, 0, 90).up, -1, 0, 0);      // roll first, then yaw
    const auto any = pose(33, -21, 47);
    float dot = 0, len = 0;
    for (int k = 0; k < 3; ++k) dot += any.forward[k] * any.up[k], len += any.up[k] * any.up[k];
    CHECK_NEAR(dot, 0, 1e-5);
    CHECK_NEAR(len, 1, 1e-5);
}

CM_TEST(cinematic_play, actor_matrix) {
    auto make = [](float yaw, float pitch, float roll, bool screen) {
        auto g = group(CinematicGroupKind::Model, 1,
                       {still(24, 10), still(25, 20), still(26, 30), still(27, pitch), still(28, roll), still(29, yaw), still(30, 2)});
        g.prop = {{0, 777, 38}, {screen ? 1u : 0u, 0, 44}};
        const auto p = make_cinematic_play(scene({g}), 0);
        CHECK_EQ(p.actors.at(0).fileId, 777u);
        CHECK_EQ(p.actors.at(0).screen, screen);
        return p.actors.at(0).matrix(0);
    };
    const auto flat = make(0, 0, 0, false);
    check_vec(column(flat, 0), 2, 0, 0);
    check_vec(column(flat, 2), 0, 0, 2);
    check_vec(column(flat, 3), 10, 20, 30);
    check_vec(column(make(90, 0, 0, false), 1), -2, 0, 0);  // the model's back turns with +yaw
    check_vec(column(make(0, 90, 0, false), 1), 0, 0, 2);   // nose (-Y) up for a pitch up
    check_vec(column(make(0, 0, 90, false), 0), 0, 0, 2);   // roll turns the other way round Y
    check_vec(column(make(90, 0, 90, false), 2), 0, -2, 0); // roll, then pitch, then yaw
    check_vec(column(make(0, 0, 0, true), 3), 10, 30, -20); // screen layer: right, up, depth
}

CM_TEST(cinematic_play, cuts_pick_the_camera) {
    CinematicTrackView cuts;
    cuts.type = 6;
    cuts.triggerKey = {clip(5, 12), clip(1, 11), clip(8, 99)};
    const auto p = make_cinematic_play(
        scene({group(CinematicGroupKind::Camera, 11, {}), group(CinematicGroupKind::Camera, 12, {}),
               group(CinematicGroupKind::CameraCuts, 1, {cuts})}), 0);
    CHECK_EQ(p.camera_at(0), 0);
    CHECK_EQ(p.camera_at(4.99), 0);
    CHECK_EQ(p.camera_at(5), 1);
    CHECK_EQ(p.camera_at(9), 0);  // a name no camera has
    CHECK_NEAR(p.cameras.at(0).at(0).fovY, 75 * 3.14159265 / 180, 1e-4);  // the client's default
}

CM_TEST(cinematic_play, clip_times_follow_speed_and_flags) {
    CinematicTrackView t;
    t.type = 3;
    t.triggerKey = {clip(1, 21, {0, 0, 0, 0}, {9, 0, 0, 0.5f}), clip(4, 22, {1, 1, 1, 0}, {2, 0, 0, 7}),
                    clip(8, 23, {0, 0, 0, 0}, {0, 0, 0.5f, 0})};
    const auto p = make_cinematic_play(scene({group(CinematicGroupKind::Model, 1, {t, still(2, 2)})}), 0);
    const auto& a = p.actors.at(0);
    CHECK_EQ(a.clip_at(0.5).command, -1);
    CHECK_NEAR(a.clip_at(3).time, 0.5 + 2 * 2, 1e-6);
    CHECK_FALSE(a.clips.at(0).once);
    CHECK_NEAR(a.clips.at(0).blendIn, 0.25, 1e-9);  // its own value counts with the flag only
    const auto b = a.clip_at(5);
    CHECK_EQ(b.command, 1);
    CHECK_NEAR(b.time, 0.5 + 3 * 2 + 1 * 2, 1e-6);  // keeps in step with the clip before
    CHECK_NEAR(b.weight, 0.5, 1e-6);
    CHECK_NEAR(b.before, 0.5 + 4 * 2, 1e-6);
    CHECK(a.clips.at(1).once);
    CHECK_NEAR(a.clip_at(10).time, 1.0, 1e-6);      // stops after its limit
}

CM_TEST(cinematic_play, who_is_seen_and_which_space_plays) {
    CinematicTrackView on;
    on.type = 0;
    on.flagKey = {{1, 1}, {3, 0}};
    auto g = group(CinematicGroupKind::Model, 1, {on, curve(22, {{0, 100, -100, -100}, {2, 0, 0, 0}})});
    g.prop = {{1, 0, 44}};
    auto v = scene({g});
    const auto p = make_cinematic_play(v, 0);
    CHECK(p.actors.at(0).visible(1.5));
    CHECK_NEAR(p.actors.at(0).opacity_at(1.5), 0.25, 1e-5);
    CHECK_FALSE(p.actors.at(0).visible(2));
    CHECK_FALSE(p.actors.at(0).visible(4));
    CHECK_FALSE(p.in_map());
    CHECK(p.plays(p.actors.at(0)));
    v.sequence[0].trackGroup.push_back(group(CinematicGroupKind::Camera, 2, {}));
    const auto q = make_cinematic_play(v, 0);
    CHECK(q.in_map());
    CHECK_FALSE(q.plays(q.actors.at(0)));
}

CM_TEST(cinematic_play, a_bare_body_the_game_dresses_is_left_out) {
    // The kind property is 51 in v33 and 52 in v35 and v36; no older file has one.
    const auto file_of = [](int version, int type, uint32_t file, const char* who) {
        CinematicProperty body, kind;
        body.type = static_cast<uint8_t>(cinematic_file_property(version));
        body.fileId = file;
        kind.type = static_cast<uint8_t>(type);
        kind.value = castlemist::model::tokenizeBoneName(who);
        auto g = group(CinematicGroupKind::Model, 1, {});
        g.prop = {kind, body};
        return make_cinematic_play(scene({g}, version), 0).actors.at(0).fileId;
    };
    for (const char* who : {"playerlocal", "playerlocalh", "playerref", "species"}) {
        CHECK_EQ(file_of(36, 52, 42871, who), 0u);
        CHECK_EQ(file_of(35, 52, 46722, who), 0u);
        CHECK_EQ(file_of(33, 51, 43680, who), 0u);
    }
    CHECK_EQ(file_of(36, 52, 12345, "playerlocal"), 12345u);  // a model of its own
    CHECK_EQ(file_of(36, 52, 42871, "kasmeer"), 42871u);
    CHECK_EQ(file_of(36, 51, 42871, "playerlocal"), 42871u);
    CHECK_EQ(file_of(31, 52, 42871, "playerlocal"), 42871u);
}

CM_TEST(cinematic_play, a_model_can_have_a_file_of_further_clips) {
    for (const int version : {17, 33, 35, 36}) {
        CinematicProperty body, clips;
        body.type = static_cast<uint8_t>(cinematic_file_property(version));
        body.fileId = 2586641;
        clips.type = static_cast<uint8_t>(cinematic_animation_property(version));
        clips.fileId = 13376;
        CHECK_EQ(int(clips.type), int(body.type) - 1);
        auto g = group(CinematicGroupKind::Model, 1, {});
        g.prop = {clips, body};
        const auto both = make_cinematic_play(scene({g}, version), 0);
        CHECK_EQ(both.actors.at(0).fileId, 2586641u);
        CHECK_EQ(both.actors.at(0).animFileId, 13376u);
        g.prop = {body};
        CHECK_EQ(make_cinematic_play(scene({g}, version), 0).actors.at(0).animFileId, 0u);
    }
}

CM_TEST(cinematic_play, older_versions_number_some_tracks_lower) {
    CHECK_EQ(cinematic_track_type(36, 29), 29);
    CHECK_EQ(cinematic_track_type(31, 48), 49);
    CHECK_EQ(cinematic_track_type(31, 30), 30);
    CHECK_EQ(cinematic_track_type(9, 23), 24);
    CHECK_EQ(cinematic_track_type(9, 3), 3);
    CHECK_EQ(cinematic_track_type(12, 24), -1);
    CHECK_EQ(cinematic_file_property(31), 37);
    CHECK_EQ(cinematic_space_property(35), 44);
    CHECK_EQ(cinematic_file_property(8), -1);
    CHECK_EQ(cinematic_track_default(13), 75.f);
    CHECK_EQ(cinematic_track_default(22), 100.f);
    CHECK_EQ(cinematic_track_default(59), 0.f);
    CHECK_EQ(cinematic_track_default(-1), 0.f);
}

CM_TEST(cinematic_play, damaged_keys_never_leak_out) {
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity(), big = 3e38f;
    CinematicTrackView t;
    t.type = 3;
    t.triggerKey = {clip(nan, 1), clip(1, 2, {1, 1, 1, 1}, {nan, inf, nan, -inf}), clip(inf, 3), clip(2, 4, {0, 1, 0, 0})};
    CinematicTrackView on;
    on.type = 0;
    on.flagKey = {{nan, 1}, {0, nan}, {0, 1}};
    std::vector<CinematicTrackView> tracks{t, on};
    for (int type : {2, 13, 22, 24, 25, 26, 27, 28, 29, 30, 7, 8, 9, 15})
        tracks.push_back(curve(type, {{5, big, big, big}, {nan, 1, 0, 0}, {0, -big, -big, big}, {3, inf, 0, 0}, {4, 1, nan, 0}}));
    CinematicTrackView cuts;
    cuts.type = 6;
    cuts.triggerKey = {clip(nan, 5), clip(-inf, 5), clip(2, 5)};
    const auto v = scene({group(CinematicGroupKind::Camera, 5, tracks), group(CinematicGroupKind::Model, 6, tracks),
                          group(CinematicGroupKind::DirectionalLight, 7, tracks), group(CinematicGroupKind::CameraCuts, 8, {cuts})},
                         36, inf);
    const auto p = make_cinematic_play(v, 0);
    CHECK(std::isfinite(p.length));
    for (double at : {-1.0, 0.0, 0.001, 1.5, 2.5, 4.999, 5.0, 1e300, double(nan)}) {
        const int cam = p.camera_at(at);
        CHECK(cam >= 0 && cam < static_cast<int>(p.cameras.size()));
        const auto c = p.cameras.at(0).at(at);
        for (int k = 0; k < 3; ++k) CHECK(std::isfinite(c.pos[k]) && std::isfinite(c.forward[k]) && std::isfinite(c.up[k]));
        CHECK(c.fovY > 0 && c.fovY < 3.15f);
        for (float x : p.actors.at(0).matrix(at)) CHECK(std::isfinite(x));
        const auto k = p.actors.at(0).clip_at(at);
        CHECK(k.command < static_cast<int>(p.actors.at(0).clips.size()));
        CHECK(p.actors.at(0).opacity_at(at) >= 0 && p.actors.at(0).opacity_at(at) <= 1);
        for (float x : p.lights.at(0).at(at)) CHECK(x >= 0 && x <= 10);
    }
    CHECK_FALSE(make_cinematic_play(v, 1).ok);
    CHECK_FALSE(make_cinematic_play(v, -1).ok);
    CHECK_FALSE(make_cinematic_play(CinematicView{}, 0).ok);
    CHECK_FALSE(make_cinematic_play(scene({}), 0).ok);
}

CM_TEST(cinematic_play, map_codename_is_the_last_part_of_the_path) {
    CHECK_EQ(cinematic_map_codename(L"Map\\Kryta/ValleyHill.amap2"), std::string("valleyhill"));
    CHECK_EQ(cinematic_map_codename(L""), std::string());
    CHECK_EQ(cinematic_map_codename(L"a/\x4e2d"), std::string());
}

CM_TEST(extract, cinematic_play_colour_filter) {
    // From all white to nothing in two seconds, over a scene of ten.
    auto view = scene({group(CinematicGroupKind::Camera, 1, {still(13, 60)}),
                       group(CinematicGroupKind::ColourFilter, 2, {still(9, 255), still(8, 128), still(7, 0), curve(22, {{0, 100, 0, 0}, {2, 0, 0, 0}})})});
    CinematicPlay p = make_cinematic_play(view, 0);
    CHECK_EQ(p.filters.size(), size_t{1});
    auto c = p.filter_at(0);
    CHECK_NEAR(c[0], 1, 1e-4);
    CHECK_NEAR(c[1], 128 / 255.0, 1e-4);
    CHECK_NEAR(c[2], 0, 1e-4);
    CHECK_NEAR(c[3], 1, 1e-4);
    CHECK_NEAR(p.filter_at(1)[3], 0.5, 1e-4);
    CHECK_NEAR(p.filter_at(5)[3], 0, 1e-4);
    CHECK_FALSE(p.covered);
    CHECK(p.fade_at(1) == p.filter_at(1));
    // Without keys it is all white, unless it is switched off. That is no fade: it would hide the whole scene.
    view.sequence[0].trackGroup[1].track.clear();
    p = make_cinematic_play(view, 0);
    c = p.filter_at(5);
    CHECK_NEAR(c[1], 1, 1e-4);
    CHECK_NEAR(c[3], 1, 1e-4);
    CHECK(p.covered);
    CHECK_NEAR(p.fade_at(5)[3], 0, 1e-4);
    CinematicTrackView off;
    off.type = 0;
    off.flagKey = {{0, 0}};
    view.sequence[0].trackGroup[1].track = {off};
    CHECK_NEAR(make_cinematic_play(view, 0).filter_at(5)[3], 0, 1e-4);
    // One that mixes in another way is told, not shown.
    view.sequence[0].trackGroup[1].track.clear();
    view.sequence[0].trackGroup[1].prop.push_back({1, 0, 7});
    p = make_cinematic_play(view, 0);
    CHECK(p.filters[0].special);
    CHECK_NEAR(p.filter_at(5)[3], 0, 1e-4);
}

CM_TEST(extract, cinematic_play_a_screen_effect_stops_the_light_adjustment) {
    const auto flag = [](int type, std::vector<CinematicFlagKey> keys) {
        CinematicTrackView t;
        t.type = static_cast<uint8_t>(type);
        t.flagKey = std::move(keys);
        return t;
    };
    constexpr auto kind = static_cast<CinematicGroupKind>(10);
    CHECK(make_cinematic_play(scene({}), 0).adjusts_light(1));
    // On from 2 to 6; from 4 on it asks for the adjustment.
    const auto one = group(kind, 1, {flag(0, {{0, 0}, {2, 1}, {6, 0}}), flag(58, {{0, 0}, {4, 1}})});
    CinematicPlay p = make_cinematic_play(scene({one}), 0);
    CHECK_EQ(p.effects.size(), size_t{1});
    CHECK(p.adjusts_light(1));
    CHECK_FALSE(p.adjusts_light(3));
    CHECK(p.adjusts_light(5));
    CHECK(p.adjusts_light(7));
    // Without tracks it is on and asks for nothing; one that stops it is enough.
    CHECK_FALSE(make_cinematic_play(scene({group(kind, 2, {})}), 0).adjusts_light(1));
    CHECK_FALSE(make_cinematic_play(scene({one, group(kind, 2, {})}), 0).adjusts_light(5));
}

CM_TEST(extract, cinematic_play_picks_the_scene_with_a_camera) {
    auto view = scene({group(CinematicGroupKind::Audio, 1, {})});
    CHECK_EQ(cinematic_camera_sequence(view), -1);
    view.sequence.push_back(scene({group(CinematicGroupKind::Camera, 1, {})}).sequence[0]);
    view.startIndex = 0;
    CHECK_EQ(cinematic_camera_sequence(view), 1);
    CHECK_EQ(cinematic_camera_sequence(CinematicView{}), -1);
}
