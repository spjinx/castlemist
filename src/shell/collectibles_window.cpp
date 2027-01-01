/// @file
/// @brief The window of Tools > Collectibles (tool_windows.h): ui/collectibles.slint over the
///        model of castlemist/ui/shell_collectibles.h. The 3D view is a native child laid over a
///        placeholder before every frame, as in print_window.cpp.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_stars.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "wiki_hook.h"

#include "collectibles.h"  // generated from ui/collectibles.slint, in namespace cmcollect

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_collectibles.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace cui = cmcollect;
using std::chrono::milliseconds;
using Tool = cm::CollectibleTool;

constexpr UINT_PTR kSubclassId = 0x434F, kSyncTimer = 0x434F;   // 'CO'

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

LRESULT CALLBACK collectibles_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native 3D view
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, collectibles_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct CollectiblesWin {
    App& app;
    slint::ComponentHandle<cui::CollectiblesWindow> ui = cui::CollectiblesWindow::create();
    WikiHook<cui::Wiki> wiki;
    std::shared_ptr<slint::VectorModel<cui::CoCell>> cells = std::make_shared<slint::VectorModel<cui::CoCell>>();
    std::shared_ptr<slint::VectorModel<cui::CoSide>> side = std::make_shared<slint::VectorModel<cui::CoSide>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, copied_timer;
    std::function<void()> on_sync;
    cm::Palette palette{};
    HWND top = nullptr;
    StarHook star{[this] { return tool ? tool->picked_thing() : std::nullopt; }, [this](int state) { ui->set_star(state); }};
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit CollectiblesWin(App& a) : app(a) {}
    ~CollectiblesWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<cui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    cui::CoCell cell(size_t at) {
        const Tool::Row row = tool->row(at);
        cui::CoCell c{};
        c.at = static_cast<int>(at);
        c.name = ss(row.name);
        c.faint = row.locked;
        c.number = ss(row.number);
        if (const Tool::Picture* p = tool->picture(at, drawn_side(ui, ui->global<cui::Drawn>().get_cell()))) {
            c.state = p->px.empty() ? 2 : 1;
            if (c.state == 1) c.picture = to_image(*p);
        }
        return c;
    }

    /// Fills the cells on show; the others do not exist.
    void fill_cells() {
        const size_t first = static_cast<size_t>(std::max(0, ui->get_first()));
        const size_t end = std::min(tool->row_count(), first + static_cast<size_t>(std::max(0, ui->get_shown())));
        const size_t n = end > first ? end - first : 0;
        while (cells->row_count() > n) cells->erase(cells->row_count() - 1);
        const size_t had = cells->row_count();
        // From the last to the first: the pictures asked for last are read first.
        std::vector<cui::CoCell> made(n);
        for (size_t i = n; i-- > 0;) made[i] = cell(first + i);
        for (size_t i = 0; i < n; ++i) {
            if (i < had) cells->set_row_data(i, made[i]);
            else cells->push_back(made[i]);
        }
    }

    void row_changed(size_t at) {
        const auto first = static_cast<size_t>(std::max(0, ui->get_first()));
        if (at >= first && at - first < cells->row_count()) cells->set_row_data(at - first, cell(at));
    }

    void show_side() {
        const std::vector<Tool::SideRow> rows = tool->side();
        for (size_t i = 0; i < rows.size(); ++i) {
            cui::CoSide s{};
            s.kind = rows[i].kind;
            s.group = rows[i].group;
            s.label = ss(rows[i].label);
            s.count = ss(cm::format_count(rows[i].count));
            s.current = rows[i].current;
            s.empty = rows[i].count == 0;
            if (i < side->row_count()) side->set_row_data(i, s);
            else side->push_back(s);
        }
    }

    void show_detail() {
        const Tool::Picked& p = tool->picked();
        ui->set_current(tool->picked_row());
        ui->set_picked(p.any);
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_picked_about(ss(p.about));
        ui->set_picked_not_public(ss(p.not_public));
        ui->set_picked_files(ss(p.files));
        ui->set_picked_link(ss(p.link));
        ui->set_link_note(ss(p.link_note));
        ui->set_models(static_cast<int>(p.models));
        ui->set_model_at(static_cast<int>(p.model_at));
        ui->set_worn(p.worn);
        ui->set_body(tool->body());
        ui->set_can_open(p.can_open);
        star.refresh();
        wiki.pick(p.wiki);
    }

    void show_view() {
        ui->set_view_there(tool->has_view());
        ui->set_view_text(ss(tool->view_text()));
        ui->set_view_note(ss(tool->view_note()));
        ui->set_can_move(tool->can_move());
        ui->set_moving(tool->moving());
        sync();
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Side) show_side();
        if (c & Tool::Rows) {
            ui->set_count(static_cast<int>(tool->row_count()));
            ui->set_not_public(tool->not_public());
            fill_cells();
        }
        if (c & (Tool::Rows | Tool::Status)) ui->set_empty_text(ss(tool->empty_text()));
        if (c & (Tool::Rows | Tool::Detail)) show_detail();
        if (c & (Tool::View | Tool::Detail)) show_view();
        ui->set_status(ss(tool->status()));
        ui->set_busy(tool->busy());
        ui->set_progress(tool->progress());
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
        wiki.join(ui->global<cui::Wiki>());
        ui->set_cells(cells);
        ui->set_side(side);
        const auto bodies = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const std::string& b : Tool::bodies()) bodies->push_back(ss(b));
        ui->set_bodies(bodies);
        ui->on_side_picked([this](int kind, int group) {
            act([this, kind, group](Tool& t) {
                t.pick_side(kind, group);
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
        ui->on_not_public_toggled([this] {
            act([this](Tool& t) {
                t.only_not_public(!t.not_public());
                ui->set_not_public(t.not_public());
                ui->invoke_to_top();
            });
        });
        ui->on_about_clicked([this] { act([](Tool& t) { open_page_of(t.picked_thing()); }); });
        ui->on_star_clicked([this] { act([this](Tool&) { ui->set_status(ss(star.click())); }); });
        ui->on_cells_moved([this] { act([this](Tool&) { fill_cells(); }); });
        ui->on_cell_picked([this](int at) { act([at](Tool& t) { t.pick(at); }); });
        ui->on_cell_opened([this](int at) {
            act([at](Tool& t) {
                t.pick(at);
                t.open_model();
            });
        });
        ui->on_model_stepped([this](int by) { act([by](Tool& t) { t.step_model(by); }); });
        ui->on_body_picked([this](int i) { act([i](Tool& t) { t.set_body(i); }); });
        ui->on_moving_toggled([this] { act([](Tool& t) { t.set_moving(!t.moving()); }); });
        ui->on_view_reset([this] {
            act([](Tool& t) {
                if (t.surface()) t.surface()->reset_view();
            });
        });
        ui->on_open_model([this] { act([](Tool& t) { t.open_model(); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_object(); }); });
        ui->on_copy_link([this] {
            act([this](Tool& t) {
                const std::string& link = t.picked().link;
                if (link.empty() || !copy_text(top, std::wstring(link.begin(), link.end()))) return;   // a link is ASCII
                ui->set_copied(true);
                copied_timer.start(slint::TimerMode::SingleShot, milliseconds(1500), [this] { ui->set_copied(false); });
            });
        });
        ui->global<cui::Theme>().on_rescaled([this] { act([this](Tool&) { fill_cells(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_collectibles_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_collectibles_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.open_object = [this](const castlemist::cschema::ContentObjectId& id) {
            if (app.content_tree) app.content_tree->show_object(id);
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_row = [this](size_t at) { row_changed(at); };
        tool->on_shown = [this](int row) {
            ui->set_search_text({});
            // Once the grid has the rows.
            slint::invoke_from_event_loop([this, here = alive, row] { if (*here) ui->invoke_reveal(row); });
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
            if (g_place) place_collectibles_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            SetWindowSubclass(top, collectibles_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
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
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &copied_timer}) t->stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            SetWindowSubclass(top, collectibles_proc, kSubclassId, 0);
        }
        tool.reset();   // the native view goes before its window
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<CollectiblesWin> g_collectibles;

} // namespace

void install_collectibles_window(App& app) { g_app_shell = &app; }

void open_collectibles_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_collectibles) {
        g_collectibles = std::make_unique<CollectiblesWin>(*g_app_shell);
        if (g_place) place_collectibles_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_collectibles->open();
    } else if (g_collectibles->top) {
        raise_tool_window(g_collectibles->top);
    }
}

void close_collectibles_window() {
    if (!g_collectibles) return;
    const std::unique_ptr<CollectiblesWin> gone = std::move(g_collectibles);
    gone->close();
}

HWND collectibles_top() { return g_collectibles ? g_collectibles->top : nullptr; }
cm::CollectibleTool* collectible_tool() { return g_collectibles ? g_collectibles->tool.get() : nullptr; }

void place_collectibles_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_collectibles) return;
    g_collectibles->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_collectibles->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void scroll_collectibles(int row) {
    if (g_collectibles) g_collectibles->ui->invoke_scroll_to(row);
}

void collectibles_search_box(const std::string& text) {
    if (!g_collectibles) return;
    g_collectibles->ui->set_search_text(ss(text));
    g_collectibles->tool->search(text);
    g_collectibles->ui->invoke_to_top();
}

} // namespace castlemist::shell
