/// @file
/// @brief The material card (src/shell/ui/amat_view.slint) drawn headless by Slint's
///        software renderer: the preview picture is whole, centred and inside its box at
///        every pane size and scale, and the model names keep their room.
///
/// CM_TEST_SHOTS=<folder> also writes each drawing there as a .ppm, to look at.

#include "test_framework.h"

#include "amat_card.h"

#include <slint-platform.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace sp = slint::platform;

struct Adapter final : sp::WindowAdapter {
    sp::SoftwareRenderer soft{sp::SoftwareRenderer::RepaintBufferType::NewBuffer};
    slint::PhysicalSize now{{800, 600}};
    slint::PhysicalSize size() override { return now; }
    sp::AbstractRenderer& renderer() override { return soft; }
};
Adapter* g_adapter = nullptr;

struct HeadlessPlatform final : sp::Platform {
    std::unique_ptr<sp::WindowAdapter> create_window_adapter() override {
        auto a = std::make_unique<Adapter>();
        g_adapter = a.get();
        return a;
    }
};

struct Drawing {
    int w = 0, h = 0;
    std::vector<slint::Rgb8Pixel> px;
    slint::Rgb8Pixel at(int x, int y) const { return px[static_cast<size_t>(y) * w + x]; }
};

struct Card {
    slint::ComponentHandle<AmatCardWindow> ui;
    Card() : ui(make()) { ui->show(); }
    static slint::ComponentHandle<AmatCardWindow> make() {
        static const bool once = [] {
            sp::set_platform(std::make_unique<HeadlessPlatform>());
            return true;
        }();
        (void)once;
        return AmatCardWindow::create();
    }
    const AmatView& view() { return ui->global<AmatView>(); }
    /// Draws the card in a pane of @p w x @p h logical pixels.
    Drawing draw(int w, int h, float scale, const char* name) {
        Drawing d;
        d.w = static_cast<int>(w * scale);
        d.h = static_cast<int>(h * scale);
        g_adapter->now = slint::PhysicalSize({static_cast<uint32_t>(d.w), static_cast<uint32_t>(d.h)});
        ui->window().dispatch_scale_factor_change_event(scale);
        ui->window().dispatch_resize_event(slint::LogicalSize({d.w / scale, d.h / scale}));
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
};

/// What the card shows for a material two models use.
void fill(Card& c) {
    const auto& v = c.view();
    auto facts = std::make_shared<slint::VectorModel<AmatFactItem>>();
    for (const char* label : {"Sort order", "Flags", "Texture array range", "Texture count", "Shaders", "Effects", "Sampler states", "Chunks"}) {
        AmatFactItem f{};
        f.label = label;
        f.value = "0x0000004C";
        facts->push_back(f);
    }
    v.set_facts(facts);
    auto slots = std::make_shared<slint::VectorModel<AmatChipItem>>();
    for (const char* name : {"diffuse", "normal", "specular"}) {
        AmatChipItem s{};
        s.index = "0";
        s.name = name;
        slots->push_back(s);
    }
    v.set_slots(slots);
    auto tree = std::make_shared<slint::VectorModel<AmatTreeItem>>();
    for (int i = 0; i < 12; ++i) {
        AmatTreeItem t{};
        t.kind = i ? 2 : 0;
        t.title = i ? "base" : "Technique 0";
        t.pixel = i ? 157 : -1;
        tree->push_back(t);
    }
    v.set_tree(tree);
    v.set_summary("BGFX v3, 4 techniques");
    v.set_usage("Used by 2 models");
    v.set_models(std::make_shared<slint::VectorModel<slint::SharedString>>(
        std::vector<slint::SharedString>{"Model 23435", "Model 2718006"}));
    v.set_preview_row(0);
    v.set_has_models(true);
    v.set_can_preview(true);
    v.set_picture_label("Simple look: color texture only");
}

/// A picture nothing else on the card looks like: magenta, a different colour per corner.
slint::Image marker(int w, int h) {
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool l = x < w / 4, r = x >= w - w / 4, t = y < h / 4, b = y >= h - h / 4;
            slint::Rgba8Pixel p{255, 0, 255, 255};
            if (l && t) p = {255, 0, 0, 255};
            if (r && t) p = {0, 255, 0, 255};
            if (l && b) p = {0, 0, 255, 255};
            if (r && b) p = {255, 255, 0, 255};
            buf.begin()[y * w + x] = p;
        }
    return slint::Image(buf);
}

bool is(slint::Rgb8Pixel p, int r, int g, int b) {
    return std::abs(p.r - r) < 40 && std::abs(p.g - g) < 40 && std::abs(p.b - b) < 40;
}

} // namespace

CM_TEST(shell_ui_amat, the_picture_is_whole_and_inside_its_box_at_every_size) {
    Card c;
    fill(c);
    const struct { int w, h; } panes[] = {{420, 700}, {460, 820}, {560, 765}, {700, 500}, {760, 940}, {1200, 900}, {1700, 1300}};
    const struct { int w, h; } pictures[] = {{512, 512}, {64, 64}, {2000, 500}};
    for (const auto& pane : panes)
        for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f})
            for (const auto& pic : pictures) {
                const auto& v = c.view();
                v.set_picture({});
                const Drawing empty = c.draw(pane.w, pane.h, scale, "empty");
                v.set_picture(marker(pic.w, pic.h));
                const Drawing d = c.draw(pane.w, pane.h, scale, pic.w == pic.h ? "marker" : "marker-wide");
                // The picture is all that changes, and it changes one solid rectangle.
                int x0 = d.w, x1 = -1, y0 = d.h, y1 = -1;
                size_t changed = 0;
                for (int y = 0; y < d.h; ++y)
                    for (int x = 0; x < d.w; ++x) {
                        const auto a = d.at(x, y), b = empty.at(x, y);
                        if (a.r == b.r && a.g == b.g && a.b == b.b) continue;
                        ++changed;
                        x0 = std::min(x0, x); x1 = std::max(x1, x);
                        y0 = std::min(y0, y); y1 = std::max(y1, y);
                    }
                CHECK(x1 > x0 && y1 > y0);
                if (x1 <= x0 || y1 <= y0) continue;
                const int pw = x1 - x0 + 1, ph = y1 - y0 + 1;
                CHECK(changed >= static_cast<size_t>(pw) * ph * 97 / 100);
                CHECK(std::abs(static_cast<double>(pw) / ph - static_cast<double>(pic.w) / pic.h) < 0.06 * pic.w / pic.h);
                if (scale == 1 && pic.w == 512) std::printf("  pane %d x %d: picture %d x %d\n", pane.w, pane.h, pw, ph);
                if (pic.w == pic.h) CHECK(ph >= (pane.h >= 700 ? 90 : 60) * scale);   // big enough to see something
                // Whole: all four corners are there.
                const int ix = std::max(2, pw / 10), iy = std::max(2, ph / 10);
                CHECK(is(d.at(x0 + ix, y0 + iy), 255, 0, 0));
                CHECK(is(d.at(x1 - ix, y0 + iy), 0, 255, 0));
                CHECK(is(d.at(x0 + ix, y1 - iy), 0, 0, 255));
                CHECK(is(d.at(x1 - ix, y1 - iy), 255, 255, 0));
                // Inside its box and centred in it: the box is the flat colour around it.
                const auto box = empty.at((x0 + x1) / 2, y0);
                auto in_box = [&](int x, int y) {
                    if (x < 0 || y < 0 || x >= d.w || y >= d.h) return false;
                    const auto p = empty.at(x, y);
                    return p.r == box.r && p.g == box.g && p.b == box.b;
                };
                const int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
                int l = cx, r = cx, t = cy, b = cy;
                while (in_box(l - 1, cy)) --l;
                while (in_box(r + 1, cy)) ++r;
                while (in_box(cx, t - 1)) --t;
                while (in_box(cx, b + 1)) ++b;
                CHECK(l < x0 && r > x1 && t < y0 && b > y1);
                CHECK(std::abs((l + r) - (x0 + x1)) <= 4);
                CHECK(std::abs((t + b) - (y0 + y1)) <= 4);
            }
}

namespace {

struct Changed {
    int x0, x1 = -1, y0, y1 = -1;
    int w() const { return x1 - x0 + 1; }
    int h() const { return y1 - y0 + 1; }
};
/// The box around everything two drawings of one size show differently.
Changed difference(const Drawing& a, const Drawing& b) {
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

std::shared_ptr<slint::VectorModel<slint::SharedString>> names(const char* name) {
    return std::make_shared<slint::VectorModel<slint::SharedString>>(std::vector<slint::SharedString>{name, ""});
}

} // namespace

CM_TEST(shell_ui_amat, model_names_and_the_technique_table_keep_their_room) {
    Card c;
    fill(c);
    const auto& v = c.view();
    int full = 0;   // the name's width where there is room to spare
    // 420 is the narrowest the preview pane goes; the shader list takes 180 of it.
    for (const auto& [w, h] : {std::pair{1700, 1300}, {420, 700}, {460, 765}, {560, 765}, {640, 765}, {760, 765}}) {
        v.set_picture(marker(512, 512));
        v.set_models(names(""));
        const Drawing without = c.draw(w, h, 1, "no-name");
        v.set_models(names("Model 2718006"));
        const Drawing with = c.draw(w, h, 1, "name");
        const Changed name = difference(without, with);
        CHECK(name.w() > 50);
        if (!full) full = name.w();
        CHECK(std::abs(name.w() - full) <= 2);   // the same letters: nothing cut off
        // The technique table still shows several rows.
        const auto tree = v.get_tree();
        v.set_tree(std::make_shared<slint::VectorModel<AmatTreeItem>>());
        const Changed table = difference(with, c.draw(w, h, 1, "no-table"));
        v.set_tree(tree);
        CHECK(table.h() > 60);
        CHECK(h - table.y0 >= 130);   // it goes down to the pane's edge; its last text may end higher
        CHECK(table.y0 > name.y1);
    }
}

CM_TEST(shell_ui_amat, with_nothing_to_show_the_card_says_why_and_leaves_the_room) {
    Card c;
    fill(c);
    const auto& v = c.view();
    v.set_picture({});
    v.set_models(names(""));
    v.set_has_models(false);
    v.set_can_preview(false);
    v.set_picture_label("");
    v.set_picture_note("");
    const Drawing silent = c.draw(560, 765, 1, "no-note");
    v.set_picture_note("No model uses this material, so there are no textures to preview it with.");
    const Drawing d = c.draw(560, 765, 1, "note");
    const Changed note = difference(silent, d);
    CHECK(note.w() > 150);
    v.set_can_preview(true);   // a material that needs no model: the picture alone
    v.set_picture_note("");
    const Drawing bare = c.draw(560, 765, 1, "bare-empty");
    v.set_picture(marker(512, 512));
    const Changed pic = difference(bare, c.draw(560, 765, 1, "bare"));
    CHECK(pic.h() >= 90 && std::abs(pic.w() - pic.h()) <= 2);
}
