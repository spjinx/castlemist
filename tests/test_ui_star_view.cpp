/// @file
/// @brief Tests for the star-field preview's pure parts (src/ui/detail/star_view.h):
///        the dome and panorama projections, the compass, sprite axes and size,
///        hover hit-testing, the CPU renderer and the readout texts.

#include "test_framework.h"

#include "detail/app_state.h"
#include "detail/star_view.h"
#include "detail/star_view_3d.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using namespace castlemist::ui::stars;

namespace {

constexpr float kPi = 3.14159265358979323846f;

StarField field_of(std::vector<Star> stars, float scale = 0.125f) {
    StarField f;
    f.present = true;
    f.scale = scale;
    f.atlas = 187543;
    f.stars = std::move(stars);
    return f;
}

void check_at(const Layout& l, float e0, float e1, float x, float y) {
    float px = -1, py = -1;
    CHECK(project(l, e0, e1, px, py));
    CHECK_NEAR(px, x, 1e-3f);
    CHECK_NEAR(py, y, 1e-3f);
}

bool has(const std::wstring& s, const wchar_t* part) { return s.find(part) != std::wstring::npos; }

uint8_t red(uint32_t px) { return static_cast<uint8_t>(px >> 16); }

} // namespace

CM_TEST(star_view, dome_layout_and_directions) {
    const Layout l = make_layout(Projection::Dome, 400, 300);
    CHECK_EQ(l.cx, 200.0f);
    CHECK_EQ(l.cy, 150.0f);
    CHECK_EQ(l.radius, 150.0f - kMargin);
    const float r = l.radius;
    // Zenith in the centre, whatever the azimuth.
    check_at(l, 1.0f, kPi / 2, 200, 150);
    // §8.3: e0 = 0 is east, growing toward south. Seen from below, east is LEFT.
    check_at(l, 0.0f, 0.0f, 200 - r, 150);          // east
    check_at(l, kPi / 2, 0.0f, 200, 150 + r);       // south: bottom
    check_at(l, kPi, 0.0f, 200 + r, 150);           // west: right
    check_at(l, -kPi / 2, 0.0f, 200, 150 - r);      // north: top
    check_at(l, 3 * kPi / 2, 0.0f, 200, 150 - r);   // north again, the other way round
    // Equidistant in elevation: 45 degrees is half way to the rim.
    check_at(l, kPi / 2, kPi / 4, 200, 150 + r / 2);
    float x, y;
    CHECK_FALSE(project(l, 0.0f, -0.01f, x, y));    // below the horizon
    CHECK_FALSE(project(l, std::numeric_limits<float>::quiet_NaN(), 0.5f, x, y));
    CHECK_FALSE(project(l, 0.5f, std::numeric_limits<float>::infinity(), x, y));
}

CM_TEST(star_view, panorama_layout_and_directions) {
    const Layout l = make_layout(Projection::Panorama, 1000, 400);
    CHECK_EQ(l.w, 1000.0f - 2 * kMargin);
    CHECK_EQ(l.h, l.w / 4);
    CHECK_EQ(l.left, static_cast<float>(kMargin));
    CHECK_NEAR(l.top, (400 - l.h) / 2, 1e-4f);
    const float bottom = l.top + l.h;
    // N, E, S, W from left to right; horizon at the bottom, zenith at the top.
    check_at(l, -kPi / 2, 0.0f, l.left, bottom);
    check_at(l, 0.0f, 0.0f, l.left + l.w / 4, bottom);
    check_at(l, kPi / 2, 0.0f, l.left + l.w / 2, bottom);
    check_at(l, kPi, 0.0f, l.left + 3 * l.w / 4, bottom);
    check_at(l, 0.0f, kPi / 2, l.left + l.w / 4, l.top);
    check_at(l, kPi / 2, kPi / 4, l.left + l.w / 2, l.top + l.h / 2);
    // 187544's widest azimuth, 4.702 rad, is 2 pi past -1.581: just short of north again.
    float x, y;
    CHECK(project(l, 4.702f, 0.0f, x, y));
    CHECK_NEAR(x, l.left + l.w * (4.702f + kPi / 2) / (2 * kPi), 1e-2f);
    CHECK(x < l.left + l.w);
    CHECK_FALSE(project(l, 0.0f, -0.5f, x, y));
    CHECK_FALSE(project(l, 0.0f, kPi / 2 + 0.1f, x, y));
    // Tall views keep the 4:1 rectangle and centre it.
    const Layout t = make_layout(Projection::Panorama, 200, 900);
    CHECK_EQ(t.w, 200.0f - 2 * kMargin);
    CHECK_EQ(t.h, t.w / 4);
}

CM_TEST(star_view, compass_matches_the_projection) {
    CHECK_EQ(compass_azimuth(Compass::E), 0.0f);
    CHECK_NEAR(compass_azimuth(Compass::S), kPi / 2, 1e-6f);
    CHECK_NEAR(compass_azimuth(Compass::W), kPi, 1e-6f);
    CHECK_NEAR(compass_azimuth(Compass::N), -kPi / 2, 1e-6f);
    const Layout d = make_layout(Projection::Dome, 400, 400);
    float x, y;
    compass_point(d, Compass::N, x, y);
    CHECK_NEAR(x, d.cx, 1e-3f);
    CHECK(y < d.cy - d.radius);
    compass_point(d, Compass::E, x, y);
    CHECK(x < d.cx - d.radius);
    CHECK_NEAR(y, d.cy, 1e-3f);
    compass_point(d, Compass::S, x, y);
    CHECK(y > d.cy + d.radius);
    compass_point(d, Compass::W, x, y);
    CHECK(x > d.cx + d.radius);
    // Every label sits on the ray from the zenith through its direction's horizon point.
    for (Compass c : {Compass::N, Compass::E, Compass::S, Compass::W}) {
        float hx, hy;
        CHECK(project(d, compass_azimuth(c), 0.0f, hx, hy));
        compass_point(d, c, x, y);
        CHECK_NEAR((hx - d.cx) * (y - d.cy) - (hy - d.cy) * (x - d.cx), 0.0f, 1e-2f);
        CHECK((hx - d.cx) * (x - d.cx) + (hy - d.cy) * (y - d.cy) > 0);
    }
    const Layout p = make_layout(Projection::Panorama, 1000, 400);
    for (Compass c : {Compass::N, Compass::E, Compass::S, Compass::W}) {
        float hx, hy;
        CHECK(project(p, compass_azimuth(c), 0.0f, hx, hy));
        compass_point(p, c, x, y);
        CHECK_NEAR(x, hx, 1e-3f);
        CHECK(y > p.top + p.h);
    }
}

CM_TEST(star_view, sprite_axes_follow_the_documented_frame) {
    const Layout d = make_layout(Projection::Dome, 400, 400);
    // e0 = 0 (east, left of the zenith): u0 side is north (up), v1 side away from the zenith (left).
    Axes a = sprite_axes(d, 0.0f);
    CHECK_NEAR(a.lx, 0.0f, 1e-6f);
    CHECK_NEAR(a.ly, -1.0f, 1e-6f);
    CHECK_NEAR(a.dx, -1.0f, 1e-6f);
    CHECK_NEAR(a.dy, 0.0f, 1e-6f);
    // e0 = pi/2 (south, below): u0 side is east (left), v1 side down.
    a = sprite_axes(d, kPi / 2);
    CHECK_NEAR(a.lx, -1.0f, 1e-6f);
    CHECK_NEAR(a.ly, 0.0f, 1e-6f);
    CHECK_NEAR(a.dx, 0.0f, 1e-6f);
    CHECK_NEAR(a.dy, 1.0f, 1e-6f);
    // Panorama: upright, u0 on the left, at any azimuth.
    const Layout p = make_layout(Projection::Panorama, 1000, 400);
    for (float e0 : {0.0f, 1.0f, 4.0f}) {
        a = sprite_axes(p, e0);
        CHECK_EQ(a.lx, -1.0f);
        CHECK_EQ(a.ly, 0.0f);
        CHECK_EQ(a.dx, 0.0f);
        CHECK_EQ(a.dy, 1.0f);
    }
}

CM_TEST(star_view, sprite_size_from_scale_rect_and_slider) {
    View v;
    v.atlas_w = 256;
    v.atlas_h = 256;
    v.size = 2.0f;
    float hu, hv;
    sprite_half_px(v, 0.125f, Star{0, 0, 0.0f, 0.125f, 0.0f, 0.25f}, hu, hv);   // 32 x 64 atlas px
    CHECK_NEAR(hu, 4.0f, 1e-5f);
    CHECK_NEAR(hv, 8.0f, 1e-5f);
    v.size = 4.0f;
    sprite_half_px(v, 0.125f, Star{0, 0, 0.0f, 0.125f, 0.0f, 0.25f}, hu, hv);
    CHECK_NEAR(hu, 8.0f, 1e-5f);
    // Never below half a pixel.
    sprite_half_px(v, 0.125f, Star{0, 0, 0.0f, 0.001f, 0.0f, 0.0f}, hu, hv);
    CHECK_EQ(hu, 0.5f);
    CHECK_EQ(hv, 0.5f);
    // No atlas: sized as if it were 256 square.
    View n;
    n.size = 2.0f;
    sprite_half_px(n, 0.125f, Star{0, 0, 0.0f, 0.125f, 0.0f, 0.125f}, hu, hv);
    CHECK_NEAR(hu, 4.0f, 1e-5f);
}

CM_TEST(star_view, hover_hit_test) {
    View v;
    v.layout = make_layout(Projection::Dome, 400, 300);   // centre (200, 150), radius 128
    v.atlas_w = v.atlas_h = 256;
    const StarField f = field_of({
        {0.0f, 0.0f, 0.0f, 0.01f, 0.0f, 0.01f},        // east horizon: (72, 150)
        {0.0f, kPi / 2, 0.0f, 0.01f, 0.0f, 0.01f},     // zenith: (200, 150)
        {0.0f, -0.3f, 0.0f, 0.01f, 0.0f, 0.01f},       // below the horizon: never hit
    });
    CHECK_EQ(hit_test(v, f, 75, 151), 0);
    CHECK_EQ(hit_test(v, f, 200, 154), 1);
    CHECK_EQ(hit_test(v, f, 300, 50), -1);
    CHECK_EQ(hit_test(v, f, 72 + 7, 150), -1);           // outside the 6 px pick radius
    CHECK_EQ(hit_test(v, f, 72 + 7, 150, 8.0f), 0);
    // Nearest wins when two are in reach.
    const StarField g = field_of({{0.0f, kPi / 2, 0, 0.01f, 0, 0.01f}, {0.0f, kPi / 2 - 0.02f, 0, 0.01f, 0, 0.01f}});
    float x1, y1;
    CHECK(project(v.layout, 0.0f, kPi / 2 - 0.02f, x1, y1));
    CHECK_EQ(hit_test(v, g, x1 - 0.5f, y1), 1);
    // A big sprite is hit anywhere on it.
    View big = v;
    big.size = 8.0f;
    const StarField h = field_of({{0.0f, kPi / 2, 0.0f, 0.25f, 0.0f, 0.25f}}, 1.0f);   // half 256 px
    CHECK_EQ(hit_test(big, h, 200 + 100, 150), 0);
    CHECK_EQ(hit_test(v, StarField{}, 200, 150), -1);
}

CM_TEST(star_view, render_adds_atlas_sprites) {
    View v;
    v.layout = make_layout(Projection::Dome, 64, 64);   // centre (32, 32)
    Image atlas;
    atlas.width = atlas.height = 2;
    atlas.rgba.assign(16, 128);
    for (int i = 3; i < 16; i += 4) atlas.rgba[i] = 255;
    v.atlas_w = v.atlas_h = 2;
    v.size = 4.0f;
    // S = 1, whole 2 x 2 atlas: half-extent 0.5 x 4 x 1 x 2 = 4 px, at the zenith.
    const StarField one = field_of({{0.0f, kPi / 2, 0.0f, 1.0f, 0.0f, 1.0f}}, 1.0f);
    std::vector<uint32_t> px;
    render_stars(v, one, &atlas, px);
    CHECK_EQ(px.size(), size_t{64 * 64});
    // 2 T.rgb^2 with T = 128/255: 128.5.
    CHECK(red(px[32 * 64 + 32]) >= 126);
    CHECK(red(px[32 * 64 + 32]) <= 130);
    CHECK_EQ(px[2 * 64 + 2], 0xFF000000u);              // black sky elsewhere
    CHECK_EQ(px[32 * 64 + 32 + 8], 0xFF000000u);        // past the sprite's edge
    // ONE, ONE: two stars on the same spot add up (and clamp).
    const StarField two = field_of({{0.0f, kPi / 2, 0.0f, 1.0f, 0.0f, 1.0f}, {1.0f, kPi / 2, 0.0f, 1.0f, 0.0f, 1.0f}},
                                   1.0f);
    render_stars(v, two, &atlas, px);
    CHECK_EQ(red(px[32 * 64 + 32]), 255);
}

CM_TEST(star_view, render_keeps_a_tiny_sprites_light) {
    View v;
    v.layout = make_layout(Projection::Dome, 64, 64);
    Image atlas;
    atlas.width = atlas.height = 2;
    atlas.rgba.assign(16, 255);
    v.atlas_w = v.atlas_h = 2;
    v.size = 0.5f;
    // Half-extent 0.5 x 0.5 x 0.25 x 2 = 0.125 px: area 0.0625 px^2 of 2 x 1^2 = 2 (510 levels).
    const StarField one = field_of({{0.0f, kPi / 2, 0.0f, 1.0f, 0.0f, 1.0f}}, 0.25f);
    std::vector<uint32_t> px;
    render_stars(v, one, &atlas, px);
    double sum = 0;
    for (uint32_t p : px) sum += red(p);
    CHECK_NEAR(sum, 0.0625 * 510, 6.0);
}

CM_TEST(star_view, render_falls_back_to_dots) {
    View v;
    v.layout = make_layout(Projection::Panorama, 200, 100);
    v.size = 4.0f;
    const StarField f = field_of({{0.0f, 0.5f, 0.0f, 0.05f, 0.0f, 0.05f}});
    float x, y;
    CHECK(project(v.layout, 0.0f, 0.5f, x, y));
    std::vector<uint32_t> px;
    render_stars(v, f, nullptr, px);
    CHECK(red(px[static_cast<int>(y) * 200 + static_cast<int>(x)]) > 100);
    CHECK_EQ(px[0], 0xFF000000u);
    Image broken;   // not ok: also dots
    broken.width = 4;
    render_stars(v, f, &broken, px);
    CHECK(red(px[static_cast<int>(y) * 200 + static_cast<int>(x)]) > 100);
    // A zero-sized view draws nothing and does not crash.
    View z;
    render_stars(z, f, nullptr, px);
    CHECK(px.empty());
}

CM_TEST(star_view, atlas_rect_and_hover_text) {
    const Star s{-1.5f, 1.25f, 0.5f, 0.625f, 0.75f, 1.0f};
    const PixelRect r = atlas_rect_px(s, 256, 256);
    CHECK_EQ(r.x, 128);
    CHECK_EQ(r.y, 192);
    CHECK_EQ(r.w, 32);
    CHECK_EQ(r.h, 64);
    const StarField f = field_of({Star{}, s});
    const std::wstring t = hover_text(f, 1, 256, 256);
    CHECK(has(t, L"Star #1 of 2"));                        // 0-based, as the CSV numbers them
    CHECK(has(t, L"-85.94°"));
    CHECK(has(t, L"-1.5000 rad"));
    CHECK(has(t, L"71.62°"));
    CHECK(has(t, L"1.2500 rad"));
    CHECK(has(t, L"x 128, y 192, 32 x 64 px"));
    const std::wstring n = hover_text(f, 1, 0, 0);       // no atlas: the rectangle in u / v
    CHECK(has(n, L"u 0.5000-0.6250"));
    CHECK(has(n, L"v 0.7500-1.0000"));
    CHECK(hover_text(f, 5, 256, 256).empty());
    CHECK(hover_text(f, -1, 256, 256).empty());
}

CM_TEST(star_view, info_text_summary_and_error) {
    StarField f = field_of({{-1.5f, 0.0f, 0, 0, 0, 0}, {4.5f, 1.25f, 0, 0, 0, 0}});
    const std::wstring t = info_text(f, "256 x 256 DDS");
    CHECK(has(t, L"Star field (STAR)"));
    CHECK(has(t, L"Stars: 2"));
    CHECK(has(t, L"Size scale S: 0.125"));
    CHECK(has(t, L"Atlas fileId: 187543  (256 x 256 DDS)"));
    CHECK(has(t, L"Azimuth e0: -1.5000 .. 4.5000 rad"));
    CHECK(has(t, L"-85.94° .. 257.83°"));
    CHECK(has(t, L"Elevation e1: 0.0000 .. 1.2500 rad"));
    StarField bad;
    bad.present = true;
    bad.error = "STAR: 3 stars run past the chunk";
    const std::wstring e = info_text(bad, "");
    CHECK(has(e, L"could not be read"));
    CHECK(has(e, L"3 stars run past the chunk"));
    f.atlas = 0;
    CHECK(has(info_text(f, ""), L"Atlas fileId: none"));
}

// ------------------------------------------------------------- zoom and pan --

namespace {

/// The map point under (mx, my), in the fitted map's pixels.
Point map_point(const Layout& fit, const ZoomPan& zp, float mx, float my) {
    const PictureRect p = picture_rect(fit, zoom_layout(fit, zp));
    const float k = p.w / fit.width;
    return {(mx - p.x) / k, (my - p.y) / k};
}

} // namespace

CM_TEST(star_view, zoom_keeps_the_point_under_the_pointer) {
    for (Projection proj : {Projection::Dome, Projection::Panorama}) {
        const Layout fit = make_layout(proj, 1000, 600);
        ZoomPan zp;
        // In at one place, further in at another, back out a little: each step keeps its point.
        const struct { int dir; float x, y; } steps[] = {{1, 400, 330}, {1, 400, 330}, {1, 620, 280},
                                                         {1, 620, 280}, {1, 90, 590},  {-1, 500, 300}};
        for (const auto& s : steps) {
            const Point before = map_point(fit, zp, s.x, s.y);
            const float z = zoom_step(zp.zoom, s.dir);
            CHECK(s.dir > 0 ? z > zp.zoom : z < zp.zoom);
            zp = zoom_at(fit, zp, z, s.x, s.y);
            CHECK_EQ(zp.zoom, z);
            const Point after = map_point(fit, zp, s.x, s.y);
            CHECK_NEAR(after.x, before.x, 0.02f);
            CHECK_NEAR(after.y, before.y, 0.02f);
        }
        // A star under the pointer is still the one hovered after zooming all the way in.
        View v;
        v.layout = fit;
        const StarField f = field_of({{0.4f, 0.7f, 0, 0.01f, 0, 0.01f}, {0.41f, 0.7f, 0, 0.01f, 0, 0.01f}});
        float x, y;
        CHECK(project(fit, 0.4f, 0.7f, x, y));
        ZoomPan deep;
        while (deep.zoom < kZoomMax) deep = zoom_at(fit, deep, zoom_step(deep.zoom, 1), x, y);
        v.layout = zoom_layout(fit, deep);
        CHECK_EQ(hit_test(v, f, x, y), 0);
        // Its neighbour, on top of it in the whole map, now stands clear of it.
        float x1, y1;
        CHECK(project(v.layout, 0.41f, 0.7f, x1, y1));
        CHECK(std::hypot(x1 - x, y1 - y) > 15);
        CHECK_EQ(hit_test(v, f, x1, y1), 1);
    }
}

CM_TEST(star_view, zoom_limits_and_reset) {
    CHECK_EQ(zoom_step(1.0f, -1), 1.0f);
    CHECK_EQ(zoom_step(1.0f, 1), 1.5f);
    CHECK_EQ(zoom_step(64.0f, 1), 64.0f);
    CHECK(zoom_text(1.0f) == L"100 %");
    CHECK(zoom_text(1.5f) == L"150 %");
    const Layout fit = make_layout(Projection::Dome, 1000, 600);
    CHECK_EQ(zoom_at(fit, {}, 1000.0f, 500, 300).zoom, kZoomMax);
    // Back at the whole map it is centred, wherever the pointer is.
    const ZoomPan in = zoom_at(fit, {}, 4.0f, 300, 200);
    CHECK(in != ZoomPan{});
    CHECK(zoom_at(fit, in, 0.2f, 300, 200) == ZoomPan{});
    CHECK(zoom_layout(fit, {}) == fit);
    // The whole map does not pan.
    CHECK(pan_by(fit, {}, 50, 20) == ZoomPan{});
    // An empty view (hidden, or no room) changes nothing.
    CHECK(zoom_at(make_layout(Projection::Dome, 0, 0), in, 8.0f, 0, 0) == in);
    CHECK(pan_by(make_layout(Projection::Panorama, 10, 10), in, 5, 5) == in);
}

CM_TEST(star_view, pan_follows_the_pointer_and_stays_on_the_map) {
    for (Projection proj : {Projection::Dome, Projection::Panorama}) {
        const Layout fit = make_layout(proj, 1000, 600);
        const ZoomPan in = zoom_at(fit, {}, 8.0f, 500, 300);
        float x0, y0, x1, y1;
        CHECK(project(zoom_layout(fit, in), 0.4f, 0.7f, x0, y0));
        CHECK(project(zoom_layout(fit, pan_by(fit, in, 30, -12)), 0.4f, 0.7f, x1, y1));
        CHECK_NEAR(x1 - x0, 30.0f, 0.01f);
        CHECK_NEAR(y1 - y0, -12.0f, 0.01f);
        // However far it is dragged, the view's centre stays on the map.
        const Layout edge = zoom_layout(fit, pan_by(fit, in, 1e6f, 1e6f));
        if (proj == Projection::Dome) {
            CHECK_NEAR(std::hypot(500 - edge.cx, 300 - edge.cy), edge.radius, 0.1f);
        } else {
            CHECK_NEAR(edge.left, 500.0f, 0.1f);
            CHECK_NEAR(edge.top, 300.0f, 0.1f);
        }
        // The same map point stays in the middle when the pane changes size.
        const ZoomPan off = pan_by(fit, in, 200, 100);
        const Layout shrunk = make_layout(proj, 500, 300);
        const Point a = map_point(fit, off, 500, 300), b = map_point(shrunk, off, 250, 150);
        const float k = proj == Projection::Dome ? shrunk.radius / fit.radius : shrunk.w / fit.w;
        CHECK_NEAR(b.x - 250, (a.x - 500) * k, 0.05f);
        CHECK_NEAR(b.y - 150, (a.y - 300) * k, 0.05f);
    }
}

CM_TEST(star_view, stars_grow_to_their_own_size_and_no_further) {
    CHECK_EQ(zoomed_star_size(2.0f, 0.125f, 1.0f), 2.0f);
    CHECK_NEAR(zoomed_star_size(2.0f, 0.125f, 4.0f), 4.0f, 1e-5f);
    CHECK_NEAR(zoomed_star_size(2.0f, 0.125f, 64.0f), 8.0f, 1e-5f);    // 1 / S: one atlas pixel a pixel
    CHECK_EQ(zoomed_star_size(8.0f, 0.25f, 64.0f), 8.0f);              // the slider asked for more already
    CHECK_EQ(zoomed_star_size(2.0f, 0.0f, 64.0f), 2.0f);
}

CM_TEST(star_view, render_zoomed_is_drawn_at_screen_size) {
    // Two stars a tenth of a pixel apart in the whole map; zoomed 64 times there is sky between them.
    const Layout fit = make_layout(Projection::Dome, 200, 200);
    Image atlas;
    atlas.width = atlas.height = 4;
    atlas.rgba.assign(64, 255);
    const float half = 0.05f / fit.radius * (kPi / 2);
    const StarField f = field_of({{0.0f, 0.8f - half, 0, 1, 0, 1}, {0.0f, 0.8f + half, 0, 1, 0, 1}}, 1.0f);
    float x, y;
    CHECK(project(fit, 0.0f, 0.8f, x, y));
    View v;
    v.atlas_w = v.atlas_h = 4;
    v.layout = zoom_layout(fit, zoom_at(fit, {}, kZoomMax, x, y));
    v.size = zoomed_star_size(0.5f, f.scale, kZoomMax);
    CHECK_EQ(v.size, 1.0f);                                    // 4 x 4 pixels each
    std::vector<uint32_t> px;
    render_stars(v, f, &atlas, px);
    const int row = static_cast<int>(y);
    int lit = 0;
    for (int i = 0; i < 200; ++i) lit += red(px[row * 200 + i]) > 0;
    CHECK(lit >= 8);
    CHECK(lit <= 10);                                          // stretched, they would fill far more
    CHECK_EQ(red(px[row * 200 + static_cast<int>(x)]), 0);     // black between them
    CHECK(red(px[row * 200 + static_cast<int>(x - 3.2f)]) > 200);
    CHECK(red(px[row * 200 + static_cast<int>(x + 3.2f)]) > 200);
}

CM_TEST(star_view, grid_gets_finer_and_stays_in_the_view) {
    for (Projection proj : {Projection::Dome, Projection::Panorama}) {
        const Layout fit = make_layout(proj, 1000, 600);
        CHECK_EQ(grid_step(fit, 1.0f), 30);
        const ZoomPan zp = zoom_at(fit, {}, 64.0f, 420, 350);
        const Layout l = zoom_layout(fit, zp);
        CHECK_EQ(grid_step(l, zp.zoom), 1);
        const std::vector<Line> lines = grid_lines(l, 1);
        CHECK_FALSE(lines.empty());
        size_t points = 0;
        for (const Line& p : lines) {
            points += p.size();
            for (const Point& q : p) {   // on the view, or a ring's short overrun of it
                CHECK(q.x > -1500 && q.x < 2500);
                CHECK(q.y > -1500 && q.y < 2100);
            }
        }
        CHECK(points < 5000);
        CHECK(horizon_lines(l).empty());   // far outside
        CHECK_FALSE(horizon_lines(fit).empty());
    }
    // The whole dome: two rings and twelve spokes, each ring closed.
    const Layout d = make_layout(Projection::Dome, 400, 400);
    const std::vector<Line> g = grid_lines(d, 30);
    CHECK_EQ(g.size(), size_t{14});
    CHECK_NEAR(g[0].front().x, g[0].back().x, 0.01f);
    CHECK_NEAR(g[0].front().y, g[0].back().y, 0.01f);
}

// ------------------------------------------------------------ the dome in 3D --

namespace {

DomeView dome_of(Look look, float bearing_deg, float pitch_deg, float zoom = 1, int w = 1000, int h = 600) {
    DomeView v;
    v.camera = {look, bearing_deg * kPi / 180, pitch_deg * kPi / 180, zoom};
    v.width = w;
    v.height = h;
    return v;
}

uint64_t light_of(const std::vector<uint32_t>& px) {
    uint64_t sum = 0;
    for (size_t i = 0; i < px.size() / 2 + 20000; ++i) sum += red(px[i]);   // above the ground
    return sum;
}

} // namespace

CM_TEST(star_view, inside_the_dome_east_is_right_of_north) {
    const DomeView v = dome_of(Look::Inside, 0, 0);
    float x, y;
    // Looking north and level: north in the middle, on the horizon.
    CHECK(project_dome(v, compass_azimuth(Compass::N), 0, x, y));
    CHECK_NEAR(x, 500.0f, 1e-2f);
    CHECK_NEAR(y, 300.0f, 1e-2f);
    // Zoom 1 is 90 degrees across: north-east on the right edge, north-west on the left.
    CHECK(project_dome(v, -kPi / 4, 0, x, y));
    CHECK_NEAR(x, 1000.0f, 0.05f);
    CHECK(project_dome(v, -3 * kPi / 4, 0, x, y));
    CHECK_NEAR(x, 0.0f, 0.05f);
    // Higher is up, and 20 degrees is tan(20) of the focal length.
    CHECK(project_dome(v, -kPi / 2, 20 * kPi / 180, x, y));
    CHECK_NEAR(x, 500.0f, 1e-2f);
    CHECK_NEAR(y, 300.0f - 500 * std::tan(20 * kPi / 180), 0.05f);
    // South is behind, the ground is not shown.
    CHECK_FALSE(project_dome(v, kPi / 2, 0.1f, x, y));
    CHECK_FALSE(project_dome(v, -kPi / 2, -0.1f, x, y));
    CHECK_FALSE(project_dome(v, std::numeric_limits<float>::quiet_NaN(), 0.1f, x, y));
    // Turned to the east, east is in the middle. Straight up, the zenith is.
    CHECK(project_dome(dome_of(Look::Inside, 90, 0), 0, 0, x, y));
    CHECK_NEAR(x, 500.0f, 1e-2f);
    CHECK(project_dome(dome_of(Look::Inside, 200, 90), 1.0f, kPi / 2, x, y));
    CHECK_NEAR(x, 500.0f, 1e-2f);
    CHECK_NEAR(y, 300.0f, 1e-2f);
}

CM_TEST(star_view, outside_the_dome_like_a_globe_with_north_at_the_back) {
    const DomeView v = dome_of(Look::Outside, 0, 25);
    float nx, ny, ex, ey, sx, sy, wx, wy, zx, zy;
    CHECK(project_dome(v, compass_azimuth(Compass::N), 0, nx, ny));
    CHECK(project_dome(v, compass_azimuth(Compass::E), 0, ex, ey));
    CHECK(project_dome(v, compass_azimuth(Compass::S), 0, sx, sy));
    CHECK(project_dome(v, compass_azimuth(Compass::W), 0, wx, wy));
    CHECK(project_dome(v, 0, kPi / 2, zx, zy));
    CHECK_NEAR(nx, 500.0f, 1e-2f);
    CHECK_NEAR(sx, 500.0f, 1e-2f);
    CHECK(ex > 600);
    CHECK(wx < 400);
    CHECK(ny < sy);          // the far side is higher on the screen
    CHECK(zy < ny);          // and the top of the dome highest
    for (float c : {nx, ex, sx, wx, zx}) CHECK(c > 0 && c < 1000);
    for (float c : {ny, ey, sy, wy, zy}) CHECK(c > 0 && c < 600);
}

CM_TEST(star_view, dome_pixel_and_direction_there_and_back) {
    int checked = 0;
    for (Look look : {Look::Inside, Look::Outside})
        for (float bearing : {0.0f, 90.0f, 179.9f, -179.9f, 250.0f})
            for (float pitch : {0.0f, 25.0f, 70.0f, 89.0f})
                for (float zoom : {0.5f, 1.0f, 2.0f}) {
                    const DomeView v = dome_of(look, bearing, pitch, zoom);
                    for (float px : {120.5f, 500.0f, 870.25f})
                        for (float py : {90.0f, 300.0f, 510.0f}) {
                            float e0, e1, x, y;
                            if (!unproject_dome(v, px, py, e0, e1)) {
                                CHECK(look == Look::Outside);   // beside the globe
                                continue;
                            }
                            if (e1 < 0) continue;   // the ground
                            CHECK(project_dome(v, e0, e1, x, y));
                            CHECK_NEAR(x, px, 0.2f);
                            CHECK_NEAR(y, py, 0.2f);
                            ++checked;
                        }
                }
    CHECK(checked > 200);
}

CM_TEST(star_view, dome_has_no_seam_where_the_azimuth_wraps) {
    // e0 runs to 4.702 in 187544: -pi/2 and 3 pi/2 are both north, pi and -pi both west.
    for (Look look : {Look::Inside, Look::Outside})
        for (float a : {-kPi / 2, kPi}) {
            const DomeView v = dome_of(look, a > 0 ? 270.0f : 0.0f, 20);
            float x0, y0, x1, y1;
            CHECK(project_dome(v, a, 0.3f, x0, y0));
            CHECK(project_dome(v, a > 0 ? a - 2 * kPi : a + 2 * kPi, 0.3f, x1, y1));
            CHECK_NEAR(x0, x1, 0.01f);
            CHECK_NEAR(y0, y1, 0.01f);
        }
    // The ring is whole across north: one stroke covers the view's width.
    const DomeView v = dome_of(Look::Inside, 0, 0);
    float left = 1e9f, right = -1e9f;
    for (const Stroke& s : dome_horizon(v))
        for (size_t i = 0; i < s.points.size(); ++i) {
            CHECK_NEAR(s.points[i].y, 300.0f, 0.01f);
            CHECK_FALSE(s.far_side);
            if (i) CHECK(std::fabs(s.points[i].x - s.points[i - 1].x) < 60);
            left = std::min(left, s.points[i].x);
            right = std::max(right, s.points[i].x);
        }
    CHECK(left < 0);
    CHECK(right > 1000);
}

CM_TEST(star_view, dome_ring_and_grid) {
    // From outside the back half of the ring is told apart from the front half.
    const DomeView out = dome_of(Look::Outside, 0, 25);
    bool front = false, back = false;
    for (const Stroke& s : dome_horizon(out)) (s.far_side ? back : front) = true;
    CHECK(front);
    CHECK(back);
    CHECK_EQ(dome_grid_step(out), 30);
    CHECK_FALSE(dome_grid(out, 30).empty());
    // From inside it gets finer with the zoom, and only what shows is drawn.
    CHECK_EQ(dome_grid_step(dome_of(Look::Inside, 0, 35, 1, 400, 600)), 30);
    const DomeView deep = dome_of(Look::Inside, 40, 35, 16);
    CHECK_EQ(dome_grid_step(deep), 1);
    size_t points = 0;
    for (const Stroke& s : dome_grid(deep, 1)) points += s.points.size();
    CHECK(points > 20);
    CHECK(points < 5000);
    float x, y;
    CHECK(dome_compass_point(dome_of(Look::Inside, 0, 10), Compass::N, x, y));
    CHECK_NEAR(x, 500.0f, 1e-2f);
    CHECK_FALSE(dome_compass_point(dome_of(Look::Inside, 0, 10), Compass::S, x, y));
    for (Compass c : {Compass::N, Compass::E, Compass::S, Compass::W}) CHECK(dome_compass_point(out, c, x, y));
}

CM_TEST(star_view, dome_drag_zoom_and_limits) {
    // Inside, the sky goes with the pointer: a star in the middle stays under it.
    DomeView v = dome_of(Look::Inside, 0, 0);
    float x, y;
    v.camera = drag_camera(v, 40, 30);
    CHECK(project_dome(v, compass_azimuth(Compass::N), 0, x, y));
    CHECK_NEAR(x, 540.0f, 1.0f);
    CHECK_NEAR(y, 330.0f, 1.0f);
    // Outside, the near side does.
    DomeView g = dome_of(Look::Outside, 0, 25);
    float x0, y0;
    CHECK(project_dome(g, compass_azimuth(Compass::S), 0.2f, x0, y0));
    g.camera = drag_camera(g, 40, 0);
    CHECK(project_dome(g, compass_azimuth(Compass::S), 0.2f, x, y));
    CHECK(x > x0 + 25 && x < x0 + 55);
    // Never upside down, never lost.
    CHECK_NEAR(drag_camera(v, 0, 1e6f).pitch, kPi / 2, 1e-5f);
    CHECK(drag_camera(v, 0, -1e6f).pitch > -0.5f);
    CHECK(std::fabs(drag_camera(v, 1e6f, 0).bearing) <= kPi + 1e-4f);
    CHECK(drag_camera(dome_of(Look::Inside, 0, 0, 1, 0, 0), 5, 5) == dome_of(Look::Inside, 0, 0).camera);
    // The wheel keeps the sky under the pointer, up to the limits.
    DomeView z = dome_of(Look::Inside, 30, 35);
    float e0, e1;
    CHECK(unproject_dome(z, 700, 200, e0, e1));
    for (int i = 0; i < 5; ++i) z.camera = zoom_camera(z, 1, 700, 200);
    CHECK(z.camera.zoom > 4);
    CHECK(project_dome(z, e0, e1, x, y));
    CHECK_NEAR(x, 700.0f, 1.0f);
    CHECK_NEAR(y, 200.0f, 1.0f);
    for (Look look : {Look::Inside, Look::Outside}) {
        DomeView l = dome_of(look, 0, 30);
        for (int i = 0; i < 30; ++i) l.camera = zoom_camera(l, 1, 500, 300);
        CHECK_EQ(l.camera.zoom, camera_zoom_max(look));
        for (int i = 0; i < 30; ++i) l.camera = zoom_camera(l, -1, 500, 300);
        CHECK_EQ(l.camera.zoom, camera_zoom_min(look));
    }
}

CM_TEST(star_view, dome_star_has_the_games_size) {
    // 0.25 of the atlas at S = 0.125: half-size 2500 x 0.125 x 0.25 = 78.1 of 18432.
    const StarField f = field_of({{-kPi / 2, 0.5f, 0, 0.25f, 0, 0.25f}});
    DomeView v = dome_of(Look::Inside, 0, 0.5f * 180 / kPi, 16);
    const float half = 500 * 16 * 78.125f / 18432;
    CHECK_NEAR(dome_star_reach(v, f.scale, f.stars[0]), half * std::sqrt(2.0f), 0.1f);
    v.size = 2;
    CHECK_NEAR(dome_star_reach(v, f.scale, f.stars[0]), 2 * half * std::sqrt(2.0f), 0.2f);
    v.size = 1;
    std::vector<uint32_t> px;
    render_dome(v, f, nullptr, px);
    CHECK_EQ(px.size(), size_t{1000 * 600});
    CHECK(red(px[300 * 1000 + 500]) > 240);
    CHECK_EQ(red(px[300 * 1000 + 500 + static_cast<int>(half) + 2]), 0);
    // Upright: the u0 side on the left, v0 on top.
    Image atlas{4, 4, std::vector<uint8_t>(64, 0)};
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) atlas.rgba[static_cast<size_t>(y * 4 + x) * 4 + (x < 2 ? 0 : 1)] = y < 2 ? 160 : 60;
    StarField whole = field_of({{-kPi / 2, 0.5f, 0, 1, 0, 1}}, 0.03f);
    render_dome(v, whole, &atlas, px);
    const uint32_t ul = px[290 * 1000 + 490], ur = px[290 * 1000 + 510], ll = px[310 * 1000 + 490];
    CHECK(red(ul) > 100);
    CHECK_EQ((ul >> 8) & 0xFF, 0u);
    CHECK_EQ(red(ur), 0);
    CHECK(((ur >> 8) & 0xFF) > 100);
    CHECK(red(ll) > 0 && red(ll) < red(ul));
    // Below a pixel it keeps its light: twice as far away, a quarter of it.
    const StarField tiny = field_of({{-kPi / 2, 0.5f, 0, 0.25f, 0, 0.25f}}, 0.04f);
    DomeView a = dome_of(Look::Inside, 0, 0.5f * 180 / kPi, 2), b = a;
    b.camera.zoom = 1;
    render_dome(a, tiny, nullptr, px);
    const double la = static_cast<double>(light_of(px));
    render_dome(b, tiny, nullptr, px);
    const double lb = static_cast<double>(light_of(px));
    CHECK(lb > 0);
    CHECK(la / lb > 2.5 && la / lb < 6);
}

CM_TEST(star_view, dome_hover_picks_the_nearest_star) {
    const StarField f = field_of({{-kPi / 2, 0.5f, 0, 0.1f, 0, 0.1f},
                                  {-kPi / 2 + 0.05f, 0.5f, 0, 0.1f, 0, 0.1f},
                                  {kPi / 2, 0.5f, 0, 0.1f, 0, 0.1f},
                                  {-kPi / 2, -0.2f, 0, 0.1f, 0, 0.1f}});
    for (Look look : {Look::Inside, Look::Outside}) {
        const DomeView v = dome_of(look, 0, 20);
        for (int i : {0, 1}) {
            float x, y;
            CHECK(project_dome(v, f.stars[static_cast<size_t>(i)].e0, 0.5f, x, y));
            CHECK_EQ(hit_test_dome(v, f, x + 1, y - 1), i);
        }
        CHECK_EQ(hit_test_dome(v, f, 30, 560), -1);
    }
    // The one behind the viewer and the one under the horizon are never picked.
    const DomeView in = dome_of(Look::Inside, 0, 20);
    for (int y = 0; y < 600; y += 10)
        for (int x = 0; x < 1000; x += 10) CHECK(hit_test_dome(in, f, static_cast<float>(x), static_cast<float>(y)) < 2);
}

// Prints how long a whole sky takes, both ways to look; the bound is for a very busy PC.
CM_TEST(star_view, dome_draws_a_whole_sky_quickly) {
    StarField f = field_of({});
    for (int i = 0; i < 1699; ++i) {
        const float u = (i % 32) / 32.0f, v = (i / 32 % 32) / 32.0f;
        f.stars.push_back({std::fmod(i * 2.399963f, 2 * kPi), std::asin(i / 1699.0f), u, u + 0.03f, v, v + 0.03f});
    }
    const Image atlas{256, 256, std::vector<uint8_t>(256 * 256 * 4, 180)};
    std::vector<uint32_t> px;
    for (Look look : {Look::Inside, Look::Outside})
        for (float size : {1.0f, 8.0f}) {
            DomeView v = dome_of(look, 0, 35, 1, 1400, 900);
            v.size = size;
            double best = 1e9;
            for (int i = 0; i < 9; ++i) {
                v.camera.bearing = i * 0.05f;
                const auto t0 = std::chrono::steady_clock::now();
                render_dome(v, f, &atlas, px);
                best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            std::printf("    %s, size %g: %.2f ms\n", look == Look::Inside ? "inside" : "outside", static_cast<double>(size), best);
            CHECK(best < 200);
        }
}

// --------------------------------------------------------------- the window --

namespace {

/// The star view in a window of its own, off the screen, so it paints for real.
struct StarWindow {
    static constexpr int kW = 1000, kH = 640;
    StarWindow() {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP | WS_CLIPCHILDREN, -4000,
                               -4000, kW, kH, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        view = castlemist::ui::star_view_create(host);
        MoveWindow(view, 0, 0, kW, kH, FALSE);
        ShowWindow(view, SW_SHOWNA);
        ShowWindow(host, SW_SHOWNOACTIVATE);
    }
    ~StarWindow() { DestroyWindow(host); }
    StarWindow(const StarWindow&) = delete;
    StarWindow& operator=(const StarWindow&) = delete;

    void pump(int ms) {
        const ULONGLONG end = GetTickCount64() + ms;
        do {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            Sleep(2);
        } while (GetTickCount64() < end);
    }
    std::wstring text_of(int nth_static) {
        int n = 0;
        for (HWND c = GetWindow(view, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
            wchar_t cls[32];
            GetClassNameW(c, cls, 32);
            if (_wcsicmp(cls, L"STATIC") != 0 || n++ != nth_static) continue;
            wchar_t t[64];
            GetWindowTextW(c, t, 64);
            return t;
        }
        return {};
    }
    std::wstring zoom() { return text_of(0); }
    HWND button(const wchar_t* text) { return FindWindowExW(view, nullptr, L"BUTTON", text); }
    void wheel(int notches, int x, int y) {
        POINT p{x, y};
        ClientToScreen(view, &p);
        SendMessageW(view, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(notches * WHEEL_DELTA)), MAKELPARAM(p.x, p.y));
    }
    void mouse(UINT msg, int x, int y) { SendMessageW(view, msg, 0, MAKELPARAM(x, y)); }

    HWND host = nullptr, view = nullptr;
};

} // namespace

CM_TEST(star_view, window_zooms_pans_and_resets) {
    StarFieldPreview sky;
    sky.field = field_of({{0.4f, 0.7f, 0, 0.1f, 0, 0.1f}, {2.0f, 0.3f, 0, 0.1f, 0, 0.1f}});
    StarWindow w;
    CHECK(w.view != nullptr);
    if (!w.view) return;
    CHECK_FALSE(IsWindowEnabled(w.button(L"Reset")) != FALSE);   // nothing to zoom yet
    castlemist::ui::star_view_set_entry(&sky);
    w.pump(50);
    CHECK(w.zoom() == L"100 %");
    const HWND reset = w.button(L"Reset");
    CHECK(reset != nullptr);
    CHECK_FALSE(IsWindowEnabled(reset) != FALSE);
    CHECK(IsWindowEnabled(w.button(L"+")) != FALSE);

    w.wheel(1, 500, 300);
    CHECK(w.zoom() == L"150 %");
    w.wheel(2, 500, 300);
    CHECK(w.zoom() == L"300 %");
    CHECK(IsWindowEnabled(reset) != FALSE);
    w.wheel(1, 500, 10);                                         // over the toolbar: not the map's
    CHECK(w.zoom() == L"300 %");
    w.wheel(-1, 500, 300);
    CHECK(w.zoom() == L"200 %");
    w.mouse(WM_LBUTTONDOWN, 500, 300);
    CHECK(GetCapture() == w.view);
    w.mouse(WM_MOUSEMOVE, 540, 320);
    w.mouse(WM_LBUTTONUP, 540, 320);
    CHECK(GetCapture() != w.view);
    w.mouse(WM_LBUTTONDBLCLK, 540, 320);
    CHECK(w.zoom() == L"100 %");
    SendMessageW(w.view, WM_KEYDOWN, VK_OEM_PLUS, 0);
    CHECK(w.zoom() == L"150 %");
    SendMessageW(reset, BM_CLICK, 0, 0);
    CHECK(w.zoom() == L"100 %");
    // Another sky opens whole, and one that did not read does not zoom.
    w.wheel(3, 500, 300);
    castlemist::ui::star_view_set_entry(&sky);
    CHECK(w.zoom() == L"100 %");
    castlemist::ui::star_view_set_entry(nullptr);
    w.wheel(1, 500, 300);
    CHECK(w.zoom() == L"100 %");
    // Closing with a picture on its way is safe.
    castlemist::ui::star_view_set_entry(&sky);
    w.pump(30);
    w.wheel(4, 500, 300);
    UpdateWindow(w.view);
}

CM_TEST(star_view, window_switches_between_2d_and_3d) {
    StarFieldPreview sky;
    sky.field = field_of({{-kPi / 2, 35 * kPi / 180, 0, 0.1f, 0, 0.1f}, {2.0f, 0.3f, 0, 0.1f, 0, 0.1f}});
    StarWindow w;
    CHECK(w.view != nullptr);
    if (!w.view) return;
    castlemist::ui::star_view_set_entry(&sky);
    w.pump(30);
    auto visible = [&](const wchar_t* t) { return (GetWindowLongW(w.button(t), GWL_STYLE) & WS_VISIBLE) != 0; };
    auto checked = [&](const wchar_t* t) { return SendMessageW(w.button(t), BM_GETCHECK, 0, 0) == BST_CHECKED; };
    // It opens in 2D, as before.
    CHECK(checked(L"2D"));
    CHECK(visible(L"Dome") && visible(L"Panorama"));
    CHECK_FALSE(visible(L"Inside") || visible(L"Outside"));
    CHECK(w.text_of(1) == L"Size \u00D72.00");
    w.wheel(1, 500, 300);
    CHECK(w.zoom() == L"150 %");

    SendMessageW(w.button(L"3D"), BM_CLICK, 0, 0);
    CHECK(checked(L"3D"));
    CHECK_FALSE(checked(L"2D"));
    CHECK(visible(L"Inside") && visible(L"Outside"));
    CHECK_FALSE(visible(L"Dome") || visible(L"Panorama"));
    CHECK(checked(L"Inside"));
    CHECK(w.zoom() == L"100 %");
    CHECK(w.text_of(1) == L"Size \u00D74.00");   // of the game's size
    UpdateWindow(w.view);
    // A drag turns it at zoom 1 already, and Reset turns it back.
    const HWND reset = w.button(L"Reset");
    CHECK_FALSE(IsWindowEnabled(reset) != FALSE);
    w.mouse(WM_LBUTTONDOWN, 500, 300);
    CHECK(GetCapture() == w.view);
    w.mouse(WM_MOUSEMOVE, 560, 330);
    w.mouse(WM_LBUTTONUP, 560, 330);
    CHECK(IsWindowEnabled(reset) != FALSE);
    UpdateWindow(w.view);
    SendMessageW(reset, BM_CLICK, 0, 0);
    CHECK_FALSE(IsWindowEnabled(reset) != FALSE);
    SendMessageW(w.button(L"Outside"), BM_CLICK, 0, 0);
    CHECK(checked(L"Outside"));
    w.wheel(1, 500, 300);
    CHECK(w.zoom() == L"150 %");
    UpdateWindow(w.view);
    // 2D is where it was left.
    SendMessageW(w.button(L"2D"), BM_CLICK, 0, 0);
    CHECK(w.zoom() == L"150 %");
    CHECK(visible(L"Dome"));
    CHECK(w.text_of(1) == L"Size \u00D72.00");
}

CM_TEST(star_view, toolbar_fits_a_narrow_pane) {
    StarWindow w;
    CHECK(w.view != nullptr);
    if (!w.view) return;
    for (const wchar_t* mode : {L"3D", L"2D"}) {
        SendMessageW(w.button(mode), BM_CLICK, 0, 0);
        for (int width : {900, 420, 260}) {
            MoveWindow(w.view, 0, 0, width, 500, FALSE);
            std::vector<RECT> placed;
            for (HWND c = GetWindow(w.view, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
                if (!(GetWindowLongW(c, GWL_STYLE) & WS_VISIBLE)) continue;
                RECT rc{};
                GetWindowRect(c, &rc);
                MapWindowPoints(nullptr, w.view, reinterpret_cast<POINT*>(&rc), 2);
                CHECK(rc.left >= 0 && rc.right <= width);
                for (const RECT& o : placed) {
                    RECT both{};
                    CHECK_FALSE(IntersectRect(&both, &rc, &o) != FALSE);
                }
                placed.push_back(rc);
            }
            CHECK_EQ(placed.size(), size_t{14});
        }
    }
}
