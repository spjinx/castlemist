/// @file
/// @brief The window of the simple .obj export (simple_obj_window.h). The 3D picture is a native
///        child laid over a placeholder before every frame, as in photo_window.cpp.

#include "simple_obj_window.h"

#include "simple_obj.h"  // generated from ui/simple_obj.slint, in namespace cmsimple
#include "shell_swap.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/theme.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <optional>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace eg = castlemist::exportgltf;
using std::chrono::milliseconds;
using Tool = cm::SimpleObjTool;

constexpr UINT_PTR kSubclassId = 0x534F;  // 'SO'
constexpr UINT_PTR kSyncTimer = 0x534F;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}

LRESULT CALLBACK simple_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native picture
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, simple_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

struct SimpleWin {
    slint::ComponentHandle<cmsimple::SimpleObjWindow> ui = cmsimple::SimpleObjWindow::create();
    HWND top = nullptr, owner = nullptr;
    std::unique_ptr<Tool> tool;
    cm::SimpleObjModel source;
    slint::Timer start, tick;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::function<void()> on_sync;
    cm::Palette palette{};
    bool wrong = false;      // what is typed is no face count
    bool pictured = false;

    void apply_theme() {
        const auto& t = ui->global<cmsimple::Theme>();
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
        const auto* at = std::find(std::begin(Tool::kChoices), std::end(Tool::kChoices), tool->faces());
        ui->set_choice(wrong || at == std::end(Tool::kChoices) ? -1 : static_cast<int>(at - std::begin(Tool::kChoices)));
        ui->set_faces_wrong(wrong);
        pictured = pictured || (tool->surface() && tool->result());
        ui->set_has_picture(pictured);
        ui->set_before(tool->shows_before());
        ui->set_lines(tool->shows_lines());
        ui->set_working(tool->busy());
        ui->set_can_save(!wrong && !tool->busy() && tool->result());
        ui->set_result(ss(tool->result_text()));
        ui->set_note(ss(tool->note()));
        ui->set_status(ss(tool->status()));
        sync();
    }

    void sync() {
        castlemist::ui::ModelSurface* s = tool ? tool->surface() : nullptr;
        if (!s || !top) return;
        const float k = ui->window().scale_factor();
        const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
        const RECT r{px(ui->get_host_x()), px(ui->get_host_y()), px(ui->get_host_x() + ui->get_host_w()), px(ui->get_host_y() + ui->get_host_h())};
        if (IsIconic(top) || !pictured || r.right - r.left < 8 || r.bottom - r.top < 8) return s->hide();
        s->place(r);
    }

    void typed() {
        if (!tool) return;
        const std::optional<int> n = cm::parse_faces(str(ui->get_faces()));
        wrong = !n;
        if (n) tool->set_faces(*n);
        changed();
    }

    void ready() {
        tool = std::make_unique<Tool>(top, std::move(source));
        tool->on_change = [this] { changed(); };
        ui->set_subject(ss(tool->name()));
        ui->set_faces(ss(std::to_string(tool->faces())));
        ui->set_range(ss("Type a number from " + std::to_string(eg::kSimpleFacesMin) + " to " + cm::format_count(eg::kSimpleFacesMax) + "."));
        const auto names = std::make_shared<slint::VectorModel<slint::SharedString>>();
        const char* const words[] = {"Very simple", "Simple", "More detail"};
        for (size_t i = 0; i < std::size(words); ++i) names->push_back(ss(std::string(words[i]) + " (" + cm::format_count(static_cast<size_t>(Tool::kChoices[i])) + " faces)"));
        ui->set_choices(names);
        changed();
        tick.start(slint::TimerMode::Repeated, milliseconds(200), [this] {
            const cm::Palette p = cm::palette();   // View > Theme
            if (p.bg == palette.bg && p.text == palette.text && p.accent == palette.accent && p.dark == palette.dark) return;
            palette = p;
            apply_theme();
            cm::apply_titlebar(top);
        });
    }

    void wire() {
        const auto act = [this](std::function<void(Tool&)> fn) {
            slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
                if (weak.lock() && tool) fn(*tool);
            });
        };
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_simple_obj_window(); }); });
        ui->on_typed([this] { typed(); });
        ui->on_choice_picked([this](int i) {
            ui->set_faces(ss(std::to_string(Tool::kChoices[std::clamp(i, 0, 2)])));
            typed();
        });
        ui->on_before_picked([act](bool on) { act([on](Tool& t) { t.show_before(on); }); });
        ui->on_lines_toggled([act] { act([](Tool& t) { t.show_lines(!t.shows_lines()); }); });
        ui->on_view_reset([act] {
            act([](Tool& t) {
                if (t.surface()) t.surface()->reset_view();
            });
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
            SetWindowSubclass(top, simple_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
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
            SetWindowSubclass(top, simple_proc, kSubclassId, 0);
        }
        tool.reset();   // the native picture goes before its window
        ui->hide();
    }
};

std::unique_ptr<SimpleWin> g_simple;
std::optional<POINT> g_place;   // where the next one opens

} // namespace

void open_simple_obj_window(HWND owner, cm::SimpleObjModel source) {
    close_simple_obj_window();
    g_simple = std::make_unique<SimpleWin>();
    g_simple->owner = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    g_simple->source = std::move(source);
    g_simple->wire();
    g_simple->ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_simple_obj_window(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    if (g_place) place_simple_obj_window(g_place->x, g_place->y);
    g_simple->open();
}

void close_simple_obj_window() {
    if (!g_simple) return;
    const std::unique_ptr<SimpleWin> gone = std::move(g_simple);
    gone->close();
    if (gone->owner && IsWindow(gone->owner)) SetFocus(gone->owner);
}

HWND simple_obj_top() { return g_simple ? g_simple->top : nullptr; }
const slint::Window* simple_obj_ui() { return g_simple ? &g_simple->ui->window() : nullptr; }
void pick_simple_obj_choice(int i) {
    if (g_simple) g_simple->ui->invoke_choice_picked(i);
}
cm::SimpleObjTool* simple_obj_tool() { return g_simple ? g_simple->tool.get() : nullptr; }

void place_simple_obj_window(int x, int y) {
    g_place = POINT{x, y};
    if (g_simple) g_simple->ui->window().set_position(slint::PhysicalPosition({x, y}));
}

} // namespace castlemist::shell
