/// @file
/// @brief The window of Export for 3D printing (print_window.h). The 3D picture is a native child
///        laid over a placeholder before every frame, as in photo_window.cpp.

#include "print_window.h"

#include "print.h"  // generated from ui/print.slint, in namespace cmprint
#include "shell_swap.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/theme.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace eg = castlemist::exportgltf;
using std::chrono::milliseconds;
using Tool = cm::PrintTool;

constexpr UINT_PTR kSubclassId = 0x5033;  // 'P3'
constexpr UINT_PTR kSyncTimer = 0x5033;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}
std::string number(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

LRESULT CALLBACK print_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native picture
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, print_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

struct PrintWin {
    slint::ComponentHandle<cmprint::PrintWindow> ui = cmprint::PrintWindow::create();
    HWND top = nullptr, owner = nullptr;
    std::unique_ptr<Tool> tool;
    cm::PrintSource source;
    slint::Timer start, tick;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::function<void()> on_sync;
    cm::Palette palette{};
    bool filled = false;     // the height box has the model's start value
    eg::PrintTurn turned = eg::PrintTurn::AsShown;   // which one's

    void later(std::function<void()> fn) {
        slint::invoke_from_event_loop([weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock()) fn();
        });
    }

    void apply_theme() {
        const auto& t = ui->global<cmprint::Theme>();
        t.set_dark(palette.dark);
        t.set_bg(rgb(palette.bg));
        t.set_panel(rgb(palette.panel));
        t.set_raised(rgb(palette.card));
        t.set_hairline(rgb(palette.border));
        t.set_text(rgb(palette.text));
        t.set_muted(rgb(palette.subtle));
        t.set_accent(rgb(palette.accent));
        t.set_icons(ss(icon_font_family()));
    }

    void changed() {
        if (!tool) return;
        const eg::PrintOptions& o = tool->options();
        const bool reading = tool->busy() == Tool::Busy::Reading;
        if (!reading && (!filled || turned != tool->turn())) {
            filled = true;
            turned = tool->turn();
            ui->set_model_height(ss(number(o.height_mm)));
        }
        ui->set_turn(static_cast<int>(tool->turn()));
        ui->set_stand(static_cast<int>(o.stand));
        ui->set_loose(static_cast<int>(o.loose));
        ui->set_see_through(static_cast<int>(o.see_through));
        ui->set_glow(std::max(0, static_cast<int>(o.glow) - 1));   // no Automatic there: it would always make them solid
        ui->set_has_see_through(tool->has(eg::PrintKind::SeeThrough));
        ui->set_has_glow(tool->has(eg::PrintKind::Glow));
        ui->set_shows_see_through(tool->prints(eg::PrintKind::SeeThrough));
        ui->set_shows_glow(tool->prints(eg::PrintKind::Glow));
        ui->set_gap_on(tool->two_files());
        ui->set_picture(static_cast<int>(tool->picture()));
        ui->set_two_files(tool->result() && !tool->result()->extra.triangles.empty());
        ui->set_files(static_cast<int>(tool->files()));
        ui->set_reading(reading);
        ui->set_making(tool->busy() == Tool::Busy::Making);
        ui->set_saving(tool->busy() == Tool::Busy::Saving);
        ui->set_automatic(ss(tool->automatic_text()));
        ui->set_left_out(ss(tool->left_out_text()));
        ui->set_result(ss(tool->result_text()));
        const auto notes = std::make_shared<slint::VectorModel<slint::SharedString>>();
        if (tool->result())
            for (const std::string& n : tool->result()->notes) notes->push_back(ss(n));
        ui->set_notes(notes);
        ui->set_status(ss(tool->status()));
        size_line(true);
        progress();
        sync();
    }

    void sync() {
        castlemist::ui::ModelSurface* s = tool ? tool->surface() : nullptr;
        if (!s || !top) return;
        const float k = ui->window().scale_factor();
        const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
        const RECT r{px(ui->get_host_x()), px(ui->get_host_y()), px(ui->get_host_x() + ui->get_host_w()), px(ui->get_host_y() + ui->get_host_h())};
        if (IsIconic(top) || tool->picture() == Tool::Picture::None || r.right - r.left < 8 || r.bottom - r.top < 8) return s->hide();
        s->place(r);
    }

    void size_line(bool numbers) {
        ui->set_size_text(ss(numbers ? tool->size_text() : "Type a number of millimetres."));
        ui->set_size_wrong(!numbers || !tool->options_ok());
        ui->set_can_make(numbers && tool->options_ok());
    }

    void progress() {
        ui->set_step(ss(tool->step_text()));
        ui->set_progress(tool->progress());
    }

    /// What is in the boxes goes to the tool; what is not a number yet stops the button.
    void typed() {
        if (!tool || !filled) return;
        eg::PrintOptions o = tool->options();
        const auto height = cm::parse_mm(str(ui->get_model_height())), wall = cm::parse_mm(str(ui->get_wall()));
        const auto high = cm::parse_mm(str(ui->get_stand_height()));
        const std::string wide = str(ui->get_stand_size());
        const auto width = wide.empty() ? std::optional<double>(0) : cm::parse_mm(wide);
        const bool stand = o.stand != eg::PrintStand::None;
        const auto gap = cm::parse_mm(str(ui->get_gap()));
        const bool apart = tool->two_files();
        if (!height || !wall || (apart && !gap) || (stand && (!high || !width))) return size_line(false);
        o.height_mm = *height;
        o.wall_mm = *wall;
        if (apart) o.gap_mm = *gap;
        if (stand) o.stand_height_mm = *high, o.stand_size_mm = *width;
        tool->set_options(o);
    }

    void extra(eg::PrintExtra eg::PrintOptions::*what, int i) {
        if (!tool) return;
        eg::PrintOptions o = tool->options();
        o.*what = static_cast<eg::PrintExtra>(i);
        tool->set_options(o);
        typed();
    }

    void ready() {
        tool = std::make_unique<Tool>(top, std::move(source));
        tool->on_change = [this] { changed(); };
        ui->set_subject(ss(tool->name()));
        ui->set_wall(ss(number(tool->options().wall_mm)));
        ui->set_stand_height(ss(number(tool->options().stand_height_mm)));
        ui->set_gap(ss(number(tool->options().gap_mm)));
        ui->set_see_through_colour(rgb(cm::kSeeThroughColour));
        ui->set_glow_colour(rgb(cm::kGlowColour));
        changed();
        tick.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
            if (tool && tool->busy() == Tool::Busy::Making) progress();
            const cm::Palette p = cm::palette();   // View > Theme
            if (p.bg == palette.bg && p.text == palette.text && p.accent == palette.accent && p.dark == palette.dark) return;
            palette = p;
            apply_theme();
            cm::apply_titlebar(top);
        });
    }

    void wire() {
        const auto act = [this](std::function<void(Tool&)> fn) {
            later([this, fn = std::move(fn)] {
                if (tool) fn(*tool);
            });
        };
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_print_window(); }); });
        ui->on_typed([this] { typed(); });
        ui->on_printer_picked([this](int i) {
            ui->set_printer(i);
            ui->set_wall(ss(number(i ? eg::kPrintWallFilament : eg::kPrintWallResin)));
            typed();
        });
        ui->on_turn_picked([act](int i) { act([i](Tool& t) { t.set_turn(static_cast<eg::PrintTurn>(i)); }); });
        ui->on_stand_picked([this](int i) {
            if (!tool) return;
            eg::PrintOptions o = tool->options();
            o.stand = static_cast<eg::PrintStand>(i);
            tool->set_options(o);
            typed();
        });
        ui->on_loose_picked([this](int i) {
            if (!tool) return;
            eg::PrintOptions o = tool->options();
            o.loose = static_cast<eg::PrintLoose>(i);
            tool->set_options(o);
            typed();
        });
        ui->on_see_through_picked([this](int i) { extra(&eg::PrintOptions::see_through, i); });
        ui->on_glow_picked([this](int i) { extra(&eg::PrintOptions::glow, i + 1); });
        ui->on_files_picked([act](int i) { act([i](Tool& t) { t.show_files(static_cast<Tool::Files>(i)); }); });
        ui->on_view_reset([act] {
            act([](Tool& t) {
                if (t.surface()) t.surface()->reset_view();
            });
        });
        ui->on_make([act] { act([](Tool& t) { t.make(); }); });
        ui->on_cancel([this] {
            if (tool) tool->cancel();
        });
        ui->on_save([act] { act([](Tool& t) { t.save(); }); });
    }

    void open() {
        palette = cm::palette();
        apply_theme();
        on_sync = [this] { sync(); };
        const auto error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            if (state == slint::RenderingState::BeforeRendering) sync();
        });
        const bool notifier = !error.has_value();
        ui->show();
        start.start(slint::TimerMode::Repeated, milliseconds(10), [this, notifier] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            start.stop();
            top = h;
            SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (owner && owner != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            set_window_icon(top);
            cm::apply_titlebar(top);
            SetWindowSubclass(top, print_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
            SetTimer(top, kSyncTimer, notifier ? 100 : 16, nullptr);
            ready();
        });
    }

    void close() {
        *alive = false;
        start.stop();
        tick.stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            SetWindowSubclass(top, print_proc, kSubclassId, 0);
        }
        tool.reset();   // the native picture goes before its window
        ui->hide();
    }
};

std::unique_ptr<PrintWin> g_print;
std::optional<POINT> g_place;   // where the next one opens

} // namespace

void open_print_window(HWND owner, cm::PrintSource source) {
    close_print_window();
    g_print = std::make_unique<PrintWin>();
    g_print->owner = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    g_print->source = std::move(source);
    g_print->wire();
    g_print->ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_print_window(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    if (g_place) place_print_window(g_place->x, g_place->y);
    g_print->open();
}

void close_print_window() {
    if (!g_print) return;
    const std::unique_ptr<PrintWin> gone = std::move(g_print);
    gone->close();
    if (gone->owner && IsWindow(gone->owner)) SetFocus(gone->owner);
}

void close_print_of(HWND owner) {
    if (g_print && owner && g_print->owner == owner) close_print_window();
}

const slint::Window* print_ui() { return g_print ? &g_print->ui->window() : nullptr; }
HWND print_top() { return g_print ? g_print->top : nullptr; }
cm::PrintTool* print_tool() { return g_print ? g_print->tool.get() : nullptr; }

void place_print_window(int x, int y) {
    g_place = POINT{x, y};
    if (g_print) g_print->ui->window().set_position(slint::PhysicalPosition({x, y}));
}

} // namespace castlemist::shell
