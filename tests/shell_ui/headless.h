/// @file
/// @brief A Slint window without a screen, for the shell_ui tests: Slint's software renderer draws it
///        into memory, at any size and scale.
///
/// CM_TEST_SHOTS=<folder> also writes each drawing there as a .ppm, to look at.
#pragma once

#include <slint-platform.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <span>
#include <vector>

namespace castlemist::test::headless {

namespace sp = slint::platform;

struct Adapter final : sp::WindowAdapter {
    sp::SoftwareRenderer soft{sp::SoftwareRenderer::RepaintBufferType::NewBuffer};
    slint::PhysicalSize now{{800, 600}};
    slint::PhysicalSize size() override { return now; }
    sp::AbstractRenderer& renderer() override { return soft; }
};
inline Adapter* g_adapter = nullptr;   ///< the last window made

struct Platform final : sp::Platform {
    std::unique_ptr<sp::WindowAdapter> create_window_adapter() override {
        auto a = std::make_unique<Adapter>();
        g_adapter = a.get();
        return a;
    }
};

/// One platform for the program, whichever window comes first.
inline void use_platform() {
    static const bool once = [] {
        sp::set_platform(std::make_unique<Platform>());
        return true;
    }();
    (void)once;
}

struct Drawing {
    int w = 0, h = 0;
    std::vector<slint::Rgb8Pixel> px;
    slint::Rgb8Pixel at(int x, int y) const { return px[static_cast<size_t>(y) * w + x]; }
};

struct Changed {
    int x0, x1 = -1, y0, y1 = -1;
    int w() const { return x1 - x0 + 1; }
    int h() const { return y1 - y0 + 1; }
};
/// The box around everything two drawings of one size show differently.
inline Changed difference(const Drawing& a, const Drawing& b) {
    Changed c{a.w, -1, a.h, -1};
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x) {
            const auto p = a.at(x, y), q = b.at(x, y);
            if (p.r == q.r && p.g == q.g && p.b == q.b) continue;
            c.x0 = std::min(c.x0, x); c.x1 = std::max(c.x1, x);
            c.y0 = std::min(c.y0, y); c.y1 = std::max(c.y1, y);
        }
    return c;
}

/// Draws @p window (the one made last) at @p w x @p h logical pixels.
inline Drawing draw_window(slint::Window& window, int w, int h, float scale, const char* name) {
    Drawing d;
    d.w = static_cast<int>(w * scale);
    d.h = static_cast<int>(h * scale);
    g_adapter->now = slint::PhysicalSize({static_cast<uint32_t>(d.w), static_cast<uint32_t>(d.h)});
    window.dispatch_scale_factor_change_event(scale);
    window.dispatch_resize_event(slint::LogicalSize({d.w / scale, d.h / scale}));
    d.px.resize(static_cast<size_t>(d.w) * d.h);
    for (int i = 0; i < 2; ++i) {   // a second pass once the lists have measured themselves
        sp::update_timers_and_animations();
        g_adapter->soft.render(std::span(d.px), static_cast<size_t>(d.w));
    }
    if (const char* dir = std::getenv("CM_TEST_SHOTS"); dir && *dir) {
        char file[512];
        std::snprintf(file, sizeof file, "%s/%s-%dx%d@%d.ppm", dir, name, w, h, static_cast<int>(scale * 100));
        if (std::FILE* f = std::fopen(file, "wb")) {
            std::fprintf(f, "P6\n%d %d\n255\n", d.w, d.h);
            std::fwrite(d.px.data(), 3, d.px.size(), f);
            std::fclose(f);
        }
    }
    return d;
}

/// Window @p W, shown.
template <class W>
struct Window {
    slint::ComponentHandle<W> ui;
    Window() : ui(make()) { ui->show(); }
    static slint::ComponentHandle<W> make() {
        use_platform();
        return W::create();
    }
    Drawing draw(int w, int h, float scale, const char* name) { return draw_window(ui->window(), w, h, scale, name); }
};

} // namespace castlemist::test::headless
