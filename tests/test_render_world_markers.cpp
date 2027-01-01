/// @file
/// @brief Tests for the signs over the world view (render/world_markers.h): which show, where, and
///        which one a click means. No device.

#include "test_framework.h"

#include "castlemist/render/world_markers.h"
#include "castlemist/render/world_view.h"
#include "world_camera.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace cr = castlemist::render;

namespace {

constexpr int kW = 1280, kH = 720;

/// At the origin, looking along +X, 1,000 units above the ground (up is -Z).
struct View {
    cr::WorldCamera cam;
    castlemist::render::Mat4 vp;
    View() {
        cam.pos[2] = -1000;
        cam.fwd[0] = 1, cam.fwd[1] = 0, cam.fwd[2] = 0;
        cam.up[0] = 0, cam.up[1] = 0, cam.up[2] = -1;
        cam.fovY = 1.15f;
        cam.farDist = 40000;
        vp = cr::world_camera_viewproj(cam, static_cast<float>(kW) / kH);
    }
    std::vector<cr::WorldMarkerSpot> lay(const cr::WorldMarkerSet& s, const cr::WorldMarkerLook& look = {}) const {
        return cr::lay_out_markers(s, vp.m, cam.pos, kW, kH, look,
                                   [](const std::wstring& t) { return std::array<float, 2>{static_cast<float>(t.size()) * 8, 20}; });
    }
};

cr::WorldMarker sign(float x, float y, const wchar_t* label = L"", uint8_t kind = 0) {
    cr::WorldMarker m;
    m.pos[0] = x, m.pos[1] = y, m.pos[2] = -890;   // its icon is level with the camera
    m.icon = 0;
    m.kind = kind;
    m.label = label;
    return m;
}

cr::WorldMarkerSet with(std::vector<cr::WorldMarker> markers) {
    cr::WorldMarkerSet s;
    s.icons = {{1, 1, {255, 255, 255, 255}}};
    s.markers = std::move(markers);
    return s;
}

const cr::WorldMarkerSpot* spot(const std::vector<cr::WorldMarkerSpot>& v, int marker) {
    const auto it = std::find_if(v.begin(), v.end(), [&](const auto& s) { return s.marker == marker; });
    return it == v.end() ? nullptr : &*it;
}

} // namespace

CM_TEST(world_markers, icons_stand_over_their_place_and_shrink_with_distance) {
    const View v;
    // Near, far, past the far plane, and behind the camera.
    const auto s = v.lay(with({sign(2000, 0), sign(20000, 8000), sign(90000, -30000), sign(-2000, 0)}));
    CHECK_EQ(s.size(), size_t(3));
    const auto *close = spot(s, 0), *away = spot(s, 1), *past = spot(s, 2);
    CHECK(close && away && past);
    CHECK(std::abs(close->x - kW / 2) < 1 && std::abs(close->y - kH / 2) < 1);
    CHECK(close->foot_y > close->y + 10);   // up is -Z: the place is below its icon
    CHECK(close->size > away->size && away->size >= past->size && past->size >= 22);
    CHECK(s.back().marker == 0);   // the nearest is drawn last, over the others
}

CM_TEST(world_markers, the_nearer_sign_stays_where_there_is_no_room) {
    const View v;
    const cr::WorldMarkerSet set = with({sign(9000, 0), sign(3000, 0), sign(3000, 1500)});
    auto s = v.lay(set);
    CHECK(!spot(s, 0) && spot(s, 1) && spot(s, 2));
    // The chosen one shows in any case, and so does one whose kind is off.
    cr::WorldMarkerLook look;
    look.chosen = 0;
    look.kinds = 0;
    s = v.lay(set, look);
    CHECK(s.size() == 1 && s[0].marker == 0);
    // A weight counts as nearness.
    cr::WorldMarkerSet heavy = set;
    heavy.markers[0].weight = 4;
    CHECK(spot(v.lay(heavy), 0) != nullptr);
}

CM_TEST(world_markers, names_near_by_and_under_the_pointer) {
    const View v;
    const cr::WorldMarkerSet set = with({sign(3000, 0, L"Near"), sign(12000, 6000, L"Far away")});
    auto s = v.lay(set);
    CHECK(spot(s, 0)->label && !spot(s, 1)->label);
    cr::WorldMarkerLook look;
    look.hover = 1;
    s = v.lay(set, look);
    CHECK(spot(s, 1)->label);
    // Never two names over each other.
    std::vector<cr::WorldMarker> many;
    for (int i = 0; i < 40; ++i) many.push_back(sign(2500 + 40.0f * static_cast<float>(i), -1200 + 60.0f * static_cast<float>(i), L"A rather long name"));
    s = v.lay(with(many));
    int named = 0;
    for (const auto& a : s) {
        named += a.label;
        for (const auto& b : s)
            if (&a != &b && a.label && b.label) CHECK(a.lx + a.lw <= b.lx || b.lx + b.lw <= a.lx || a.ly + a.lh <= b.ly || b.ly + b.lh <= a.ly);
    }
    CHECK(named > 0 && named <= 12);
}

CM_TEST(world_markers, a_wide_place_is_a_name_seen_from_far) {
    const View v;
    cr::WorldMarkerSet set = with({sign(2000, 0, L"Here"), sign(9000, 3000, L"There")});
    for (auto& m : set.markers) m.icon = -1, m.pos[2] = 0;
    const auto s = v.lay(set);
    CHECK(!spot(s, 0) && spot(s, 1) && spot(s, 1)->size == 0 && spot(s, 1)->label);
    // Not at the horizon, where the names of the whole map would stand in one row.
    for (auto& m : set.markers) m.pos[2] = -950;
    CHECK(v.lay(set).empty());
}

CM_TEST(world_markers, a_name_that_stays_near_by_stands_over_its_place) {
    const View v;
    cr::WorldMarkerSet set = with({sign(600, 0, L"Here"), sign(9000, 3000, L"There")});
    for (auto& m : set.markers) m.icon = -1, m.near_too = true;
    const auto s = v.lay(set);
    const auto *near_by = spot(s, 0), *far_off = spot(s, 1);
    CHECK(near_by && near_by->label && near_by->alpha == 1.0f);
    CHECK(far_off && far_off->label && far_off->alpha == 1.0f);
}

CM_TEST(world_markers, a_click_takes_the_icon_on_top) {
    const View v;
    const auto s = v.lay(with({sign(3000, 0, L"Near"), sign(3000, 1500)}));
    const auto *a = spot(s, 0), *b = spot(s, 1);
    CHECK_EQ(cr::marker_at(s, a->x, a->y), 0);
    CHECK_EQ(cr::marker_at(s, b->x + 3, b->y), 1);
    CHECK_EQ(cr::marker_at(s, a->lx + 1, a->ly + a->lh - 1), 0);   // its name counts too
    CHECK_EQ(cr::marker_at(s, 5, 5), -1);
}

CM_TEST(world_markers, quiet_lines_wait_for_the_pointer) {
    const View v;
    cr::WorldMarkerSet set;
    set.markers.resize(3);
    for (auto& m : set.markers) m.quiet = true, m.pos[0] = 3000, m.label = L"Way";
    cr::WorldMarkerLine across, dot, loud;
    across.marker = 0;
    across.quiet = across.apart = true;
    across.points = {{3000, -2000, 0}, {3000, 2000, 0}, {-500, 300, 0}, {4000, 300, 0}};   // the second starts behind the camera
    dot.marker = 1;
    dot.quiet = dot.apart = true;
    dot.points = {{3000, 0, 0}, {3000, 0, 0}};
    loud.marker = 2;
    loud.points = {{2000, -2000, 0}, {2000, 2000, 0}};
    set.lines = {across, dot, loud};
    CHECK(v.lay(set).empty());
    cr::WorldMarkerLook look;
    look.hover = 0;
    CHECK(v.lay(set, look).size() == 1);

    const auto at = [&](float x, float y, float z) {
        const float p[4] = {x, y, z, 1};
        float c[4] = {};
        for (int k = 0; k < 4; ++k)
            for (int r = 0; r < 4; ++r) c[k] += p[r] * v.vp.m[4 * r + k];
        return std::array<float, 2>{(c[0] / c[3] * 0.5f + 0.5f) * kW, (0.5f - c[1] / c[3] * 0.5f) * kH};
    };
    const auto find = [&](std::array<float, 2> p, uint32_t kinds = ~0u) {
        cr::WorldMarkerLook l;
        l.kinds = kinds;
        return cr::line_at(set, v.vp.m, v.cam.pos, kW, kH, l, p[0], p[1]);
    };
    CHECK_EQ(find(at(3000, 1500, 0)), 0);
    CHECK_EQ(find(at(1500, 300, 0)), 0);
    CHECK_EQ(find(at(3000, 0, 0)), 1);     // the dot, though the line goes through it
    CHECK_EQ(find(at(2000, 1500, 0)), -1); // not a quiet one
    CHECK_EQ(find(at(3000, 1500, 0), 0), -1);
    CHECK_EQ(find({5, 5}), -1);
}
