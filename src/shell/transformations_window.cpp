/// @file
/// @brief The window of Tools > Transformations (tool_windows.h): ui/transformations.slint over the
///        model of castlemist/ui/shell_transformations.h. The 3D view is a native child laid over a
///        placeholder before every frame, as in print_window.cpp.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "transformations.h"  // generated from ui/transformations.slint, in namespace cmtransform

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_transformations.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace castlemist::shell {
namespace {

namespace cui = cmtransform;
using std::chrono::milliseconds;
using Tool = cm::TransformationTool;

constexpr UINT_PTR kSubclassId = 0x5452, kSyncTimer = 0x5452;   // 'TR'

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

LRESULT CALLBACK transformations_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native 3D view
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, transformations_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct TransformationsWin {
    App& app;
    slint::ComponentHandle<cui::TransformationsWindow> ui = cui::TransformationsWindow::create();
    WikiHook<cui::Wiki> wiki;
    StarJoin<cui::Star> star;
    std::shared_ptr<slint::VectorModel<cui::TrRow>> rows = std::make_shared<slint::VectorModel<cui::TrRow>>();
    std::shared_ptr<slint::VectorModel<cui::TrSide>> side = std::make_shared<slint::VectorModel<cui::TrSide>>();
    std::shared_ptr<slint::VectorModel<cui::TrLine>> lines = std::make_shared<slint::VectorModel<cui::TrLine>>();
    std::unordered_map<uint64_t, slint::Image> images;   // icons, by file; pictures, by number; and by size
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer;
    std::function<void()> on_sync;
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit TransformationsWin(App& a) : app(a) {}
    ~TransformationsWin() { *alive = false; }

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

    /// An icon or a picture for Slint, made once.
    slint::Image image_of(uint64_t key, const Tool::Picture& p) {
        if (const auto it = images.find(key); it != images.end()) return it->second;
        if (images.size() > 2000) images.clear();   // the tool keeps the pictures: they are made again
        return images.emplace(key, to_image(p)).first->second;
    }
    const cui::Drawn& drawn() const { return ui->global<cui::Drawn>(); }
    bool fill_icon(uint32_t file, float points, slint::Image& to) {
        const int side = drawn_side(ui, points);
        const Tool::Picture* p = tool->icon(file, side);
        if (!p || p->px.empty()) return false;
        to = image_of(castlemist::ui::sized_key(file, side), *p);
        return true;
    }

    cui::TrRow made_row(size_t at) {
        const Tool::Row row = tool->row(at);
        cui::TrRow c{};
        c.at = static_cast<int>(at);
        c.name = ss(row.name);
        c.faint = row.locked;
        c.number = ss(row.number);
        c.cause = ss(row.cause);
        const auto skills = std::make_shared<slint::VectorModel<cui::TrSkill>>();
        for (const Tool::RowSkill& s : row.skills) {
            cui::TrSkill k{};
            k.key = ss(s.key);
            k.name = ss(s.name);
            k.there = fill_icon(s.icon, drawn().get_skill(), k.picture);
            skills->push_back(k);
        }
        c.skills = skills;
        const int side = drawn_side(ui, drawn().get_row());
        if (const Tool::Picture* p = tool->picture(at, side)) {
            c.state = p->px.empty() ? 2 : 1;
            // Its own key, beside the icons': files have far smaller numbers.
            if (c.state == 1) c.picture = image_of(castlemist::ui::sized_key(0x80000000u | tool->at(at)->number, side), *p);
        }
        return c;
    }

    /// Fills the rows on show; the others do not exist.
    void fill_rows() {
        const size_t first = static_cast<size_t>(std::max(0, ui->get_first()));
        const size_t end = std::min(tool->row_count(), first + static_cast<size_t>(std::max(0, ui->get_shown())));
        const size_t n = end > first ? end - first : 0;
        while (rows->row_count() > n) rows->erase(rows->row_count() - 1);
        const size_t had = rows->row_count();
        // From the last to the first: the pictures asked for last are read first.
        std::vector<cui::TrRow> made(n);
        for (size_t i = n; i-- > 0;) made[i] = made_row(first + i);
        for (size_t i = 0; i < n; ++i) {
            if (i < had) rows->set_row_data(i, made[i]);
            else rows->push_back(made[i]);
        }
    }

    void show_side() {
        const std::vector<Tool::SideRow> all = tool->side();
        for (size_t i = 0; i < all.size(); ++i) {
            cui::TrSide s{};
            s.kind = all[i].kind;
            s.label = ss(all[i].label);
            s.count = ss(cm::format_count(all[i].count));
            s.current = all[i].current;
            s.empty = all[i].count == 0;
            if (i < side->row_count()) side->set_row_data(i, s);
            else side->push_back(s);
        }
    }

    void fill_lines() {
        const std::vector<cm::TransformationLine>& all = tool->picked().lines;
        while (lines->row_count() > all.size()) lines->erase(lines->row_count() - 1);
        for (size_t i = 0; i < all.size(); ++i) {
            cui::TrLine l{};
            l.look = static_cast<int>(all[i].look);
            l.key = ss(all[i].key);
            l.text = ss(all[i].text);
            l.note = ss(all[i].note);
            l.faint = all[i].faint;
            l.icon = all[i].icon != 0;
            l.there = fill_icon(all[i].icon, drawn().get_line(), l.picture);
            if (i < lines->row_count()) lines->set_row_data(i, l);
            else lines->push_back(l);
        }
    }

    void show_detail() {
        const Tool::Picked& p = tool->picked();
        ui->set_current(tool->picked_row());
        ui->set_picked(p.any);
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_worn(p.worn);
        ui->set_body(tool->body());
        ui->set_can_open(p.can_open);
        wiki.pick(p.wiki);
        star.refresh();
        fill_lines();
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
        if (!tool->all()) images.clear();   // of an archive that was closed
        if (c & Tool::Rows) {
            ui->set_count(static_cast<int>(tool->row_count()));
            ui->set_with_model(tool->query().with_model);
            ui->set_empty_ones(tool->query().empty_ones);
            fill_rows();
        }
        if (c & Tool::Pictures) fill_rows(), fill_lines();
        if (c & (Tool::Rows | Tool::Status)) ui->set_empty_text(ss(tool->empty_text()));
        if (c & (Tool::Rows | Tool::Detail)) show_detail();
        if (c & Tool::Top) {
            if (tool->typed().empty() && !search_timer.running()) ui->set_search_text({});
            if (tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
        }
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
        star.join(ui->global<cui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        ui->set_rows(rows);
        ui->set_lines(lines);
        ui->set_side(side);
        const auto bodies = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const std::string& b : Tool::bodies()) bodies->push_back(ss(b));
        ui->set_bodies(bodies);
        ui->on_side_picked([this](int kind) {
            act([this, kind](Tool& t) {
                t.pick_side(kind);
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
        ui->on_with_model_toggled([this] {
            act([this](Tool& t) {
                t.only_with_model(!t.query().with_model);
                ui->invoke_to_top();
            });
        });
        ui->on_empty_ones_toggled([this] {
            act([this](Tool& t) {
                t.show_empty_ones(!t.query().empty_ones);
                ui->invoke_to_top();
            });
        });
        ui->on_rows_moved([this] { act([this](Tool&) { fill_rows(); }); });
        ui->on_row_picked([this](int at) { act([at](Tool& t) { t.pick(at); }); });
        ui->on_row_opened([this](int at) {
            act([at](Tool& t) {
                t.pick(at);
                t.open_model();
            });
        });
        ui->on_body_picked([this](int i) { act([i](Tool& t) { t.set_body(i); }); });
        ui->on_moving_toggled([this] { act([](Tool& t) { t.set_moving(!t.moving()); }); });
        ui->on_view_reset([this] {
            act([](Tool& t) {
                if (t.surface()) t.surface()->reset_view();
            });
        });
        ui->on_open_model([this] { act([](Tool& t) { t.open_model(); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_object(); }); });
        ui->global<cui::Theme>().on_rescaled([this] { act([this](Tool&) { fill_rows(), fill_lines(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_transformations_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_transformations_window(); });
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
            if (g_place) place_transformations_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            SetWindowSubclass(top, transformations_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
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
            SetWindowSubclass(top, transformations_proc, kSubclassId, 0);
        }
        tool.reset();   // the native view goes before its window
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<TransformationsWin> g_transformations;

} // namespace

void install_transformations_window(App& app) { g_app_shell = &app; }

void open_transformations_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_transformations) {
        g_transformations = std::make_unique<TransformationsWin>(*g_app_shell);
        if (g_place) place_transformations_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_transformations->open();
    } else if (g_transformations->top) {
        raise_tool_window(g_transformations->top);
    }
}

void close_transformations_window() {
    if (!g_transformations) return;
    const std::unique_ptr<TransformationsWin> gone = std::move(g_transformations);
    gone->close();
}

HWND transformations_top() { return g_transformations ? g_transformations->top : nullptr; }
cm::TransformationTool* transformation_tool() { return g_transformations ? g_transformations->tool.get() : nullptr; }

void place_transformations_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_transformations) return;
    g_transformations->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_transformations->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void scroll_transformations(int row) {
    if (g_transformations) g_transformations->ui->invoke_scroll_to(row);
}

void transformations_search_box(const std::string& text) {
    if (!g_transformations) return;
    g_transformations->ui->set_search_text(ss(text));
    g_transformations->tool->search(text);
    g_transformations->ui->invoke_to_top();
}

} // namespace castlemist::shell
