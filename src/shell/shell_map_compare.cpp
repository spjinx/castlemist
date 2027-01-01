/// @file
/// @brief Compare with my screenshot on the Map window (shell_map_compare.h).

#include "shell_map_compare.h"

#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_map_compare.h"
#include "castlemist/ui/shell_map_window.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

slint::Image picture(const castlemist::img::Image& i) {
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(i.width, i.height);
    std::memcpy(buf.begin(), i.rgba.data(), i.rgba.size());
    for (slint::Rgba8Pixel* p = buf.begin(); p != buf.end(); ++p) p->a = 255;
    return slint::Image(buf);
}

slint::Color colour(uint32_t rgb) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb));
}

enum View { SideBySide, Wipe, Flip, Difference, LineUp };

} // namespace

struct MapComparePanel::Impl {
    slint::ComponentHandle<mui::MapWindow> win;
    cm::MapCompare compare{CASTLEMIST_VERSION_STRING};
    std::function<HWND()> hwnd;
    std::function<void()> opening;
    std::shared_ptr<slint::VectorModel<mui::CompareRowItem>> rows = std::make_shared<slint::VectorModel<mui::CompareRowItem>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> nudges = std::make_shared<slint::VectorModel<slint::SharedString>>(std::vector<slint::SharedString>(7));
    std::vector<cm::CompareRow> rows_seen;
    uint64_t game_seen = 0, ours_seen = 0, pair_seen = 0;
    std::array<uint64_t, 3> difference_of{};
    std::array<float, 4> box_of{};
    std::array<uint64_t, 2> box_pictures{};
    bool covered = false;

    explicit Impl(slint::ComponentHandle<mui::MapWindow> w) : win(std::move(w)) {}

    const mui::CompareUi& ui() const { return win->global<mui::CompareUi>(); }

    void facts() {
        const cm::CompareFacts& f = compare.facts();
        const auto* game = compare.game();
        mui::CompareState s{};
        s.on = f.on;
        s.words = ss(f.words);
        s.pair = static_cast<int>(f.pair);
        s.title = ss(f.title);
        s.camera = ss(f.camera);
        s.time = ss(f.time);
        s.sky = f.sky;
        s.has_dusk = f.has_dusk;
        s.nudged = f.nudged;
        s.line_up = ss(f.line_up);
        s.warning = ss(f.warning);
        s.ready = f.ready;
        s.can_save = f.can_save;
        s.saved = f.saved;
        s.as_saved = f.as_saved;
        s.aspect = game && game->height ? static_cast<float>(game->width) / static_cast<float>(game->height) : 16.f / 9.f;
        s.scale = game ? static_cast<float>(game->width) : 1.f;
        if (!(ui().get_s() == s)) ui().set_s(s);
        for (size_t k = 0; k < 7; ++k) {
            char b[64];
            if (k == 6) std::snprintf(b, sizeof b, "(%.1f\u00b0)", static_cast<double>(f.angle));
            else std::snprintf(b, sizeof b, k < 3 ? "%+.1f" : "%+.1f\u00b0", static_cast<double>(f.nudge[k]));
            if (const slint::SharedString t(b); *nudges->row_data(k) != t) nudges->set_row_data(k, t);
        }
    }

    void list() {
        if (compare.rows() == rows_seen) return;
        rows_seen = compare.rows();
        std::vector<mui::CompareRowItem> v;
        for (const cm::CompareRow& r : rows_seen) {
            mui::CompareRowItem it{};
            it.title = ss(r.title);
            it.note = ss(r.note);
            it.current = r.current;
            v.push_back(it);
        }
        rows->set_vector(std::move(v));
    }

    void pictures() {
        const auto *game = compare.game(), *ours = compare.ours();
        if (compare.game_serial() != game_seen) {
            game_seen = compare.game_serial();
            ui().set_game(game ? picture(*game) : slint::Image());
        }
        if (compare.ours_serial() != ours_seen) {
            ours_seen = compare.ours_serial();
            ui().set_ours(ours ? picture(*ours) : slint::Image());
        }
        const std::array<uint64_t, 3> of{game_seen, ours_seen, static_cast<uint64_t>(ui().get_boost())};
        if (ui().get_view() == Difference && of != difference_of) {
            difference_of = of;
            ui().set_difference(game && ours ? picture(cm::compare_difference(*game, *ours, ui().get_boost())) : slint::Image());
        }
    }

    void box() {
        const std::array<float, 4> b{ui().get_x0(), ui().get_y0(), ui().get_x1(), ui().get_y1()};
        const std::array<uint64_t, 2> of{game_seen, ours_seen};
        if (b == box_of && of == box_pictures) return;
        box_of = b;
        box_pictures = of;
        mui::CompareBoxItem m{};
        if (const auto *game = compare.game(), *ours = compare.ours(); game && ours && b[0] != b[2] && b[1] != b[3]) {
            const cm::CompareBox c = cm::compare_box(*game, *ours, b[0], b[1], b[2], b[3]);
            m.there = true;
            m.game = ss(c.game);
            m.ours = ss(c.ours);
            m.difference = ss(c.difference);
            m.game_colour = colour(c.game_colour);
            m.ours_colour = colour(c.ours_colour);
        }
        ui().set_measured(m);
    }

    /// All of it on the window, and what the window's own switches ask for.
    void refresh() {
        if (const cm::CompareFacts& f = compare.facts(); f.pair != pair_seen) {
            pair_seen = f.pair;
            ui().invoke_whole();
            ui().set_x0(0), ui().set_x1(0), ui().set_y0(0), ui().set_y1(0);
            if (f.by_hand) ui().set_view(LineUp);
            else if (ui().get_view() == LineUp) ui().set_view(SideBySide);
        }
        compare.set_live(compare.facts().pair && ui().get_view() == LineUp);
        facts();
        list();
        pictures();
        box();
        const bool covers = ui().get_stills();
        if (covers != covered) {
            covered = covers;
            // The hidden view must not keep the keys, nor the pictures those of the view.
            if (const HWND h = hwnd ? hwnd() : nullptr; covers && h && GetForegroundWindow() == h) {
                SetFocus(h);
                ui().set_focus_ask(ui().get_focus_ask() + 1);
            } else if (!covers) {
                cm::map_focus_view();
            }
        }
    }

    void show(bool on) {
        if (on) opening();
        ui().set_list_open(on);
    }
};

MapComparePanel::MapComparePanel(slint::ComponentHandle<mui::MapWindow> win) : i_(std::make_unique<Impl>(std::move(win))) {}
MapComparePanel::~MapComparePanel() = default;

void MapComparePanel::wire(std::function<HWND()> hwnd, std::function<void()> opening) {
    i_->hwnd = std::move(hwnd);
    i_->opening = std::move(opening);
    const mui::CompareUi& ui = i_->ui();
    ui.set_rows(i_->rows);
    ui.set_nudges(i_->nudges);
    Impl* const m = i_.get();
    ui.on_toggled([m] {
        const bool on = !m->compare.on();
        m->compare.turn(on);
        if (on) m->ui().set_folder(ss(to_utf8(m->compare.pairs_folder())));
        if (!on) m->ui().set_list_open(false);
        m->refresh();
    });
    ui.on_list_toggled([m] { m->show(!m->ui().get_list_open()); });
    ui.on_ask_picture([m] { m->compare.ask_picture(m->hwnd()); m->refresh(); });
    ui.on_ask_folder([m] { m->compare.ask_folder(m->hwnd()); m->refresh(); });
    ui.on_pick([m](int row) { m->compare.pick(row); m->refresh(); });
    ui.on_remove([m](int row) { m->compare.remove(row); m->refresh(); });
    ui.on_close_pair([m] { m->compare.close_pair(); m->refresh(); });
    ui.on_save([m] { m->compare.save(); m->refresh(); });
    ui.on_draw_again([m] { m->compare.draw_again(); m->refresh(); });
    ui.on_nudge([m](int part, int steps) {
        const float step = (part < 3 ? 1.f : 0.1f) * (m->ui().get_big_steps() ? 10.f : 1.f);
        m->compare.nudge(part, step * static_cast<float>(steps));
        m->refresh();
    });
    ui.on_nudge_off([m] { m->compare.nudge_off(); m->refresh(); });
    ui.on_pick_sky([m](int sky) { m->compare.set_sky(sky); m->refresh(); });
    ui.on_show_folder([m] { m->compare.show_pairs_folder(); });
}

void MapComparePanel::show(bool on) { i_->show(on); }

void MapComparePanel::tick() {
    if (!i_->compare.on()) return;
    i_->compare.tick();
    i_->refresh();
}

void MapComparePanel::forget() {
    i_->compare.turn(false);
    i_->ui().set_list_open(false);
    i_->refresh();
}

bool MapComparePanel::covers_view() const { return i_->ui().get_stills(); }
bool MapComparePanel::opens_map() const { return i_->compare.opens_map(); }
castlemist::ui::shell::MapCompare& MapComparePanel::compare() { return i_->compare; }
const mui::CompareUi& MapComparePanel::ui() const { return i_->ui(); }
const mui::MapWindow& MapComparePanel::window() const { return *i_->win; }

} // namespace castlemist::shell
