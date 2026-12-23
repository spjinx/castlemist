/// @file
/// @brief Tests for the star-field preview's pure parts (src/ui/detail/star_view.h):
///        the dome and panorama projections, the compass, sprite axes and size,
///        hover hit-testing, the CPU renderer and the readout texts.

#include "test_framework.h"

#include "detail/app_state.h"
#include "detail/star_view.h"

#include <commctrl.h>

#include <cmath>
#include <cstdint>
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
