/// @file
/// @brief The window of Tools > Museum (tool_windows.h): ui/museum.slint over the model of
///        castlemist/ui/shell_museum.h. The 3D view is a native child laid over a placeholder
///        before every frame, as in collectibles_window.cpp.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "museum.h"  // generated from ui/museum.slint, in namespace cmmuseum

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_museum.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace mui = cmmuseum;
using std::chrono::milliseconds;
using Tool = cm::MuseumTool;

constexpr UINT_PTR kSubclassId = 0x4D55, kSyncTimer = 0x4D55;   // 'MU'
constexpr int kPixelSide = 128;   // a picture no larger than this is shown with sharp pixels

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

LRESULT CALLBACK museum_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native 3D view
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, museum_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct MuseumWin {
    App& app;
    slint::ComponentHandle<mui::MuseumWindow> ui = mui::MuseumWindow::create();
    std::shared_ptr<slint::VectorModel<mui::MuCard>> cards = std::make_shared<slint::VectorModel<mui::MuCard>>();
    std::shared_ptr<slint::VectorModel<mui::MuRoom>> rooms = std::make_shared<slint::VectorModel<mui::MuRoom>>();
    std::shared_ptr<slint::VectorModel<mui::MuSide>> side = std::make_shared<slint::VectorModel<mui::MuSide>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer;
    std::function<void()> on_sync;
    cm::Palette palette{};
    HWND top = nullptr;
    std::shared_ptr<const Tool::Picture> large;   // the one the window has
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit MuseumWin(App& a) : app(a) {}
    ~MuseumWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<mui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    mui::MuCard card(size_t at) {
        const Tool::Card from = tool->card(at);
        mui::MuCard c{};
        c.title = ss(from.title);
        c.sure = ss(from.sure);
        if (const Tool::Picture* p = tool->card_picture(at)) {
            const auto& drawn = ui->global<mui::Drawn>();
            c.state = p->px.empty() ? 2 : 1;
            if (c.state == 1) c.picture = fitted_image(ui, drawn.get_card_w(), drawn.get_card_h(), p->w, p->h, p->px);
        }
        return c;
    }

    void show_rows() {
        const std::vector<Tool::SideRow> lines = tool->side();
        for (size_t i = 0; i < lines.size(); ++i) {
            mui::MuSide s{};
            s.room = lines[i].room;
            s.label = ss(lines[i].label);
            s.count = ss(cm::format_count(lines[i].count));
            s.current = lines[i].current;
            s.empty = lines[i].count == 0;
            if (i < side->row_count()) side->set_row_data(i, s);
            else side->push_back(s);
        }
        // The rooms go first: none may ask for a card that is not there.
        rooms->clear();
        std::vector<mui::MuCard> all;
        for (size_t i = 0; i < tool->shown(); ++i) all.push_back(card(i));
        cards->set_vector(std::move(all));
        for (const Tool::RoomRow& from : tool->rooms()) {
            mui::MuRoom r{};
            r.name = ss(from.name);
            r.about = ss(from.about);
            r.first = static_cast<int>(from.cards.front());
            r.count = static_cast<int>(from.cards.size());
            rooms->push_back(r);
        }
        count_rows();
        ui->set_empty_text(ss(tool->empty_text()));
    }
    void count_rows() {
        const int cols = std::max(1, ui->get_cols());
        int rows = 0;
        for (const int n : tool->counts()) rows += (n + cols - 1) / cols;
        ui->set_card_rows(rows);
    }

    void show_detail() {
        const Tool::Picked& p = tool->picked();
        ui->set_current(tool->picked_card());
        ui->set_picked(p.any);
        ui->set_picked_title(ss(p.title));
        ui->set_picked_about(ss(p.about));
        ui->set_picked_sure(ss(p.sure));
        ui->set_picked_sure_text(ss(p.sure_text));
        ui->set_picked_line(ss(p.line));
        ui->set_picked_open(ss(p.open));
        ui->set_files(static_cast<int>(p.files));
        ui->set_file_step(ss(p.step));
    }

    void show_view() {
        const std::shared_ptr<const Tool::Picture> now = tool->large();
        if (now != large) {
            large = now;
            ui->set_large(now ? to_image(*now) : slint::Image());
            ui->set_large_pixels(now && now->w <= kPixelSide && now->h <= kPixelSide);
        }
        ui->set_large_there(now != nullptr);
        ui->set_view_there(tool->has_view());
        ui->set_view_text(ss(tool->view_text()));
        sync();
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Rows) show_rows();
        if (c & (Tool::Rows | Tool::Detail)) show_detail();
        if (c & (Tool::View | Tool::Detail)) show_view();
        ui->set_status(ss(tool->status()));
        ui->set_busy(tool->busy());
    }

    void step(int dx, int dy) {
        const std::vector<int> counts = tool->counts();
        const int cols = ui->get_cols(), at = cm::museum_step(counts, cols, tool->picked_card(), dx, dy);
        if (at < 0) return;
        tool->pick(at);
        const cm::MuseumPlace place = cm::museum_place(counts, cols, at);
        ui->invoke_reveal(place.heads, place.rows);
    }

    void sync() {
        castlemist::ui::ModelSurface* s = tool ? tool->surface() : nullptr;
        if (!s || !top) return;
        const float k = ui->window().scale_factor();
        const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
        const RECT r{px(ui->get_host_x()), px(ui->get_host_y()), px(ui->get_host_x() + ui->get_host_w()), px(ui->get_host_y() + ui->get_host_h())};
        if (IsIconic(top) || !tool->has_view() || r.right - r.left < 8 || r.bottom - r.top < 8) return s->hide();
        s->place(r);
    }

    void wire() {
        ui->set_cards(cards);
        ui->set_rooms(rooms);
        ui->set_side(side);
        ui->on_room_picked([this](int room) {
            act([this, room](Tool& t) {
                t.pick_room(room);
                ui->invoke_to_top();
            });
        });
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this] {
                if (!tool) return;
                tool->search(str(ui->get_search_text()));
                ui->invoke_to_top();
            });
        });
        ui->on_cols_moved([this] { act([this](Tool&) { count_rows(); }); });
        ui->on_card_picked([this](int at) { act([at](Tool& t) { t.pick(at); }); });
        ui->on_card_opened([this](int at) {
            act([at](Tool& t) {
                t.pick(at);
                t.open();
            });
        });
        ui->on_moved([this](int dx, int dy) { act([this, dx, dy](Tool&) { step(dx, dy); }); });
        ui->on_file_stepped([this](int by) { act([by](Tool& t) { t.step_file(by); }); });
        ui->on_view_reset([this] {
            act([](Tool& t) {
                if (t.surface()) t.surface()->reset_view();
            });
        });
        ui->on_open_it([this] { act([](Tool& t) { t.open(); }); });
        ui->global<mui::Theme>().on_rescaled([this] { act([this](Tool&) { show_rows(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_museum_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_museum_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        tool = std::make_unique<Tool>(Tool::app_host());
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_card = [this](size_t at) {
            if (at < cards->row_count()) cards->set_row_data(at, card(at));
        };
        colours();
        changed(~0u);
        on_sync = [this] { sync(); };
        const auto error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            if (state == slint::RenderingState::BeforeRendering) sync();
        });
        const bool notifier = !error.has_value();
        ui->show();
        tool->start();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this, notifier] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_museum_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            SetWindowSubclass(top, museum_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
            SetTimer(top, kSyncTimer, notifier ? 100 : 16, nullptr);
            tool->attach(top);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer}) t->stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            SetWindowSubclass(top, museum_proc, kSubclassId, 0);
        }
        tool.reset();   // the native view goes before its window
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<MuseumWin> g_museum;

} // namespace

void install_museum_window(App& app) { g_app_shell = &app; }

void open_museum_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_museum) {
        g_museum = std::make_unique<MuseumWin>(*g_app_shell);
        if (g_place) place_museum_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_museum->open();
    } else if (g_museum->top) {
        raise_tool_window(g_museum->top);
    }
}

void close_museum_window() {
    if (!g_museum) return;
    const std::unique_ptr<MuseumWin> gone = std::move(g_museum);
    gone->close();
}

HWND museum_top() { return g_museum ? g_museum->top : nullptr; }
cm::MuseumTool* museum_tool() { return g_museum ? g_museum->tool.get() : nullptr; }

void place_museum_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_museum) return;
    g_museum->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_museum->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void museum_search_box(const std::string& text) {
    if (!g_museum) return;
    g_museum->ui->set_search_text(ss(text));
    g_museum->tool->search(text);
    g_museum->ui->invoke_to_top();
}

void museum_step(int dx, int dy) {
    if (g_museum) g_museum->step(dx, dy);
}

} // namespace castlemist::shell
