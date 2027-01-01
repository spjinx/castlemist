/// @file
/// @brief Two pictures against each other (castlemist/format/picture_compare.h).

#include "test_framework.h"

#include "castlemist/format/picture_compare.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace img = castlemist::img;

namespace {

struct Pic {
    int w, h;
    std::vector<uint8_t> px;
    Pic(int w_, int h_) : w(w_), h(h_), px(static_cast<size_t>(w_) * h_ * 4, 255) {}
    void set(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 4];
        p[0] = r, p[1] = g, p[2] = b;
    }
    img::PictureView view() const { return {w, h, px.data()}; }
};

/// Soft hills of light with hard blocks on them, as a place has: any point of the plane has its colour.
double scene(double x, double y) {
    double v = 90 + 40 * std::sin(x * 0.021 + 1.3 * std::sin(y * 0.013)) + 30 * std::sin(y * 0.034 + x * 0.007);
    const double cx = std::floor(x / 37), cy = std::floor(y / 29);
    const double n = std::fabs(std::sin(cx * 12.9898 + cy * 78.233) * 43758.5453);
    const double lx = x / 37 - cx, ly = y / 29 - cy, size = 0.25 + 0.5 * (n - std::floor(n));
    if (lx > 0.1 && lx < 0.1 + size && ly > 0.15 && ly < 0.15 + size) v += 60;
    return v;
}

/// The scene seen @p right and @p down pixels aside, @p bigger percent larger and @p turned degrees about the middle.
Pic seen(int w, int h, double right, double down, double bigger, double turned, double gain = 1, double add = 0) {
    Pic p(w, h);
    const double s = 1 + bigger / 100, a = turned / 57.29577951, c = std::cos(a), n = std::sin(a);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double v = 0;
            for (int k = 0; k < 4; ++k) {   // softened edges, as a drawn picture has
                const double dx = x + (k & 1 ? 0.25 : -0.25) - w / 2.0 - right, dy = y + (k & 2 ? 0.25 : -0.25) - h / 2.0 - down;
                v += scene((dx * c + dy * n) / s + 500, (-dx * n + dy * c) / s + 500) / 4;
            }
            const auto b = static_cast<uint8_t>(std::lround(std::min(255.0, std::max(0.0, v * gain + add))));
            p.set(x, y, b, b, static_cast<uint8_t>(b / 2));
        }
    return p;
}

} // namespace

CM_TEST(picture_compare, a_file_is_whole_or_not) {
    // The smallest of each: a head, something, the end.
    std::vector<uint8_t> jpg = {0xff, 0xd8, 0xff, 0xe0, 0, 4, 1, 2, 0xff, 0xda, 0, 3, 0, 9, 9, 9, 0xff, 0xd9};
    CHECK(img::picture_finished(jpg));
    CHECK_FALSE(img::picture_finished(std::span(jpg).first(jpg.size() - 1)));
    CHECK_FALSE(img::picture_finished(std::span(jpg).first(10)));
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};
    CHECK(img::picture_finished(png));
    CHECK_FALSE(img::picture_finished(std::span(png).first(png.size() - 4)));
    std::vector<uint8_t> bmp(100, 0);
    bmp[0] = 'B', bmp[1] = 'M', bmp[2] = 100, bmp[10] = 54, bmp[14] = 40, bmp[18] = 3, bmp[22] = 3, bmp[26] = 1, bmp[28] = 24;
    CHECK(img::picture_finished(bmp));
    CHECK_FALSE(img::picture_finished(std::span(bmp).first(80)));
    CHECK_FALSE(img::picture_finished({}));
}

CM_TEST(picture_compare, the_colour_of_a_box) {
    Pic p(100, 50);
    for (int y = 0; y < 50; ++y)
        for (int x = 0; x < 100; ++x) x < 50 ? p.set(x, y, 200, 100, 50) : p.set(x, y, 0, 0, 0);
    const auto left = img::box_colour(p.view(), 0, 0, 0.5, 1);
    CHECK_EQ(left.pixels, 2500);
    CHECK_EQ(left.r, 200.0);
    CHECK_EQ(left.g, 100.0);
    CHECK_EQ(left.b, 50.0);
    // CIE L* of sRGB (200, 100, 50), D65.
    CHECK_NEAR(left.brightness, 53.62, 0.05);
    const auto both = img::box_colour(p.view(), 1, 1, 0, 0);   // any corner first
    CHECK_EQ(both.pixels, 5000);
    CHECK_EQ(both.r, 100.0);
    CHECK_NEAR(both.light, left.light / 2, 1e-9);
    CHECK_EQ(img::box_colour(p.view(), 0.75, 0, 1, 1).brightness, 0.0);
}

CM_TEST(picture_compare, white_is_100_and_grey_is_known) {
    Pic p(4, 4);
    CHECK_NEAR(img::box_colour(p.view(), 0, 0, 1, 1).brightness, 100, 1e-6);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) p.set(x, y, 119, 119, 119);
    CHECK_NEAR(img::box_colour(p.view(), 0, 0, 1, 1).brightness, 50.0, 0.2);
}

CM_TEST(picture_compare, the_difference) {
    Pic a(2, 1), b(2, 1);
    a.set(0, 0, 10, 20, 30), b.set(0, 0, 15, 10, 30);
    const auto once = img::difference_picture(a.view(), b.view(), 1), four = img::difference_picture(a.view(), b.view(), 4);
    CHECK(once == (std::vector<uint8_t>{5, 10, 0, 255, 0, 0, 0, 255}));
    CHECK(four == (std::vector<uint8_t>{20, 40, 0, 255, 0, 0, 0, 255}));
}

CM_TEST(picture_compare, the_same_picture_lines_up) {
    const Pic a = seen(800, 450, 0, 0, 0, 0);
    const auto l = img::line_up(a.view(), a.view());
    CHECK(l.known);
    CHECK_NEAR(l.worst, 0, 0.05);
}

CM_TEST(picture_compare, a_known_shift_is_found) {
    const Pic a = seen(1280, 720, 0, 0, 0, 0);
    struct { double right, down, bigger, turned; } cases[] = {{3, -2, 0, 0}, {-14.5, 6.25, 0, 0}, {0, 0, 2, 0}, {5, 5, -1, 0.5}};
    for (const auto& c : cases) {
        const Pic b = seen(1280, 720, c.right, c.down, c.bigger, c.turned);
        const auto l = img::line_up(a.view(), b.view());
        CHECK(l.known);
        CHECK_NEAR(l.right, c.right, 0.3);
        CHECK_NEAR(l.down, c.down, 0.3);
        CHECK_NEAR(l.bigger, c.bigger, 0.1);
        CHECK_NEAR(l.turned, c.turned, 0.05);
    }
}

CM_TEST(picture_compare, other_light_does_not_move_it) {
    const Pic a = seen(1280, 720, 0, 0, 0, 0), b = seen(1280, 720, 4, 0, 0, 0, 0.6, 25);
    const auto l = img::line_up(a.view(), b.view());
    CHECK(l.known);
    CHECK_NEAR(l.right, 4, 0.3);
    CHECK_NEAR(l.down, 0, 0.3);
}

CM_TEST(picture_compare, other_places_do_not_line_up) {
    // Turned and far away: the scene's blocks stand in a grid, which would lie on itself again.
    const Pic a = seen(800, 450, 0, 0, 0, 0), b = seen(800, 450, 4321, 1777, 30, 33);
    CHECK_FALSE(img::line_up(a.view(), b.view()).known);
    const Pic plain(800, 450);
    CHECK_FALSE(img::line_up(plain.view(), plain.view()).known);
}

CM_TEST(picture_compare, side_by_side) {
    Pic a(2, 2), b(2, 2);
    a.set(1, 1, 1, 2, 3), b.set(0, 0, 4, 5, 6);
    const auto s = img::side_by_side(a.view(), b.view(), 1);
    CHECK_EQ(s.size(), size_t{5 * 2 * 3});
    CHECK_EQ(int{s[2 * 3]}, 0);            // the gap
    CHECK_EQ(int{s[3 * 3]}, 4);
    CHECK_EQ(int{s[(5 + 1) * 3 + 2]}, 3);
}
