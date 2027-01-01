/// @file
/// @brief The window of Tools > All about it (tool_windows.h): ui/one_page.slint over the model of
///        castlemist/ui/shell_one_page.h. The 3D view is a native child laid over a placeholder
///        before every frame, as in collectibles_window.cpp.

#include "tool_windows.h"

#include "open_thing.h"
#include "drawn_side.h"
#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "one_page.h"  // generated from ui/one_page.slint, in namespace cmonepage

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_one_page.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace oui = cmonepage;
using std::chrono::milliseconds;
using Tool = cm::OnePageTool;

constexpr UINT_PTR kSubclassId = 0x4F50, kSyncTimer = 0x4F50;   // 'OP'
constexpr int kSmallSide = 256;   // a picture no larger than this is not made larger

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

LRESULT CALLBACK one_page_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native 3D view
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, one_page_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct OnePageWin {
    App& app;
    slint::ComponentHandle<oui::OnePageWindow> ui = oui::OnePageWindow::create();
    std::shared_ptr<slint::VectorModel<oui::OpLine>> lines = std::make_shared<slint::VectorModel<oui::OpLine>>();
    std::shared_ptr<slint::VectorModel<oui::OpFound>> found = std::make_shared<slint::VectorModel<oui::OpFound>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> notes = std::make_shared<slint::VectorModel<slint::SharedString>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer;
    StarJoin<oui::Star, false> star;
    WikiHook<oui::Wiki> wiki;
    std::function<void()> on_sync;
    cm::Palette palette{};
    HWND top = nullptr;
    std::shared_ptr<const Tool::Picture> large;   // the one the window has
    std::map<uint32_t, slint::Image> icons;       // of the lines on show
    cm::PageThing on_show;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit OnePageWin(App& a) : app(a) {}
    ~OnePageWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<oui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    static std::string home_of(const cm::PageThing& t) { return cm::favorite_home_name(cm::favorite_home(t.kind)); }

    oui::OpLine line(size_t at) {
        const Tool::Line& from = tool->lines()[at];
        oui::OpLine l{};
        l.kind = static_cast<int>(from.kind);
        l.text = ss(from.text);
        l.waits = from.waits;
        const cm::OneRow* r = tool->row(at);
        if (!r) return l;
        l.label = ss(r->label);
        l.text = ss(r->text);
        l.note = ss(r->note);
        l.guess = r->guess;
        using Opens = cm::OneRow::Opens;
        const char *opens = "", *tip = "";
        std::string home;
        switch (r->opens) {
        case Opens::Nothing: break;
        case Opens::Window:
            home = home_of(r->window);
            opens = home.c_str(), tip = "Open the window that shows it";
            break;
        case Opens::File: opens = "Open", tip = "Open the file in the main window"; break;
        case Opens::Map: opens = "Map", tip = r->at ? "Go there in the Map Window" : "Open it in the Map Window"; break;
        case Opens::Object: opens = "Tree", tip = "Show it in the content tree"; break;
        }
        l.opens = ss(opens);
        l.open_tip = ss(tip);
        l.clicks = static_cast<bool>(r->page) || l.opens != "";
        if (r->color) {
            l.has_colour = true;
            l.colour = slint::Color::from_rgb_uint8(static_cast<uint8_t>(*r->color >> 16), static_cast<uint8_t>(*r->color >> 8), static_cast<uint8_t>(*r->color));
        } else if (r->icon) {
            auto it = icons.find(r->icon);
            if (it == icons.end())
                if (const Tool::Picture* p = tool->icon(r->icon, drawn_side(ui, ui->global<oui::Drawn>().get_line()))) it = icons.emplace(r->icon, to_image(*p)).first;
            if (it != icons.end()) l.has_icon = true, l.icon = it->second;
        }
        return l;
    }

    // The same lines stay where they are: the page is made again while it is read.
    template <class T>
    static void fill(slint::VectorModel<T>& model, size_t n, const std::function<T(size_t)>& make) {
        while (model.row_count() > n) model.erase(model.row_count() - 1);
        for (size_t i = 0; i < n; ++i) {
            T now = make(i);
            if (i >= model.row_count()) model.push_back(std::move(now));
            else if (!(*model.row_data(i) == now)) model.set_row_data(i, std::move(now));
        }
    }

    void show_page() {
        const cm::OnePage& p = tool->page();
        const bool other = tool->has_page() && !(p.thing == on_show);
        if (other || !tool->has_page()) icons.clear();
        ui->set_can_back(tool->can_back());
        ui->set_can_forward(tool->can_forward());
        ui->set_back_tip(ss(tool->can_back() && !tool->back_name().empty() ? "Back to " + tool->back_name() : "Back"));
        ui->set_forward_tip(ss(tool->can_forward() && !tool->forward_name().empty() ? "Forward to " + tool->forward_name() : "Forward"));
        if (!tool->has_page() && on_show && tool->busy()) return;   // the page before stays until the new one is there
        ui->set_has_page(tool->has_page());
        ui->set_page_title(ss(p.title));
        ui->set_page_line(ss(p.line));
        ui->set_page_number(ss(p.number));
        ui->set_page_link(ss(p.link));
        const bool file = p.thing.kind == castlemist::character::kFileKind;
        ui->set_page_home(ss(p.map && !file ? "Open in the Map Window" : p.home.empty() ? "" : file ? "Open the file" : "Open in " + p.home));
        fill<oui::OpLine>(*lines, tool->lines().size(), [this](size_t i) { return line(i); });
        fill<slint::SharedString>(*notes, p.notes.size(), [&p](size_t i) { return ss(p.notes[i]); });
        if (other) {
            on_show = p.thing;
            ui->set_copied(false);
            ui->invoke_to_top();
        }
        star.refresh();
        wiki.pick(p.wiki);
    }

    void show_found() {
        if (tool->typed().empty() && !search_timer.running()) ui->set_search_text("");   // a page was picked from it
        const std::vector<cm::OneFound>& all = tool->found();
        fill<oui::OpFound>(*found, all.size(), [&all](size_t i) {
            oui::OpFound f{};
            f.name = ss(all[i].name.empty() ? all[i].note : all[i].name);
            f.note = all[i].name.empty() ? ss("") : ss(all[i].note);
            return f;
        });
        ui->set_found_text(ss(tool->typed().empty() ? "" : tool->searching() ? "Looking..." : all.empty() ? "Nothing found. Names need the content map: it may still be read." : ""));
    }

    void show_view() {
        const std::shared_ptr<const Tool::Picture> now = tool->large();
        if (now != large) {
            large = now;
            ui->set_large(now ? to_image(*now) : slint::Image());
            ui->set_large_small(now && now->w <= kSmallSide && now->h <= kSmallSide);
        }
        const cm::OnePage& p = tool->page();
        ui->set_large_there(now != nullptr);
        ui->set_view_there(tool->has_view());
        ui->set_view_text(ss(tool->view_text()));
        ui->set_can_switch(tool->can_switch());
        ui->set_shows_picture(tool->shows_picture());
        ui->set_can_open_view(tool->has_view() ? p.model != 0 : p.picture || p.map);
        sync();
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Page) show_page();
        if (c & Tool::Found) show_found();
        if (c & (Tool::Page | Tool::View)) show_view();
        ui->set_status(ss(tool->status()));
        ui->set_busy(tool->busy());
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
        ui->set_lines(lines);
        ui->set_found(found);
        ui->set_notes(notes);
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(60), [this] {
                if (tool) tool->search(str(ui->get_search_text()));
            });
        });
        ui->on_search_entered([this] {
            act([this](Tool& t) {
                search_timer.stop();
                t.search(str(ui->get_search_text()));
                t.enter();
            });
        });
        ui->on_found_picked([this](int at) {
            act([at](Tool& t) { t.pick_found(static_cast<size_t>(at)); });
        });
        ui->on_go_back([this] { act([](Tool& t) { t.back(); }); });
        ui->on_go_forward([this] { act([](Tool& t) { t.forward(); }); });
        ui->on_line_clicked([this](int at) { act([at](Tool& t) { t.click(static_cast<size_t>(at)); }); });
        ui->on_line_opened([this](int at) { act([at](Tool& t) { t.open_row(static_cast<size_t>(at)); }); });
        ui->on_line_unfolded([this](int at) { act([at](Tool& t) { t.unfold(static_cast<size_t>(at)); }); });
        ui->on_copy_link([this] {
            act([this](Tool& t) { ui->set_copied(copy_text(top, to_wide(t.page().link))); });
        });
        ui->on_copy_page([this] {
            act([this](Tool& t) {
                if (copy_text(top, to_wide(cm::one_page_text(t.page())))) ui->set_status("The page is on the clipboard as text.");
            });
        });
        ui->on_open_home([this] { act([](Tool& t) { t.open_home(); }); });
        ui->on_open_view([this] { act([](Tool& t) { t.open_view(); }); });
        ui->on_view_switched([this] { act([](Tool& t) { t.switch_view(); }); });
        ui->on_view_reset([this] {
            act([](Tool& t) {
                if (t.surface()) t.surface()->reset_view();
            });
        });
        ui->global<oui::Theme>().on_rescaled([this] { act([this](Tool&) { icons.clear(), show_page(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_one_page_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_one_page_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
        wiki.join(ui->global<oui::Wiki>());
        star.join(ui->global<oui::Star>(), [this]() -> std::optional<cm::FavoriteThing> { return tool && tool->has_page() ? tool->page().star : std::nullopt; },
                  [this](const std::string& said) { ui->set_status(ss(said)); });
    }

    void open(const cm::PageThing& first) {
        wire();
        Tool::Host host = Tool::app_host();
        host.open_window = [this](const cm::PageThing& t) {
            std::string why;
            if (!open_thing(app, cm::favorite_thing(t.kind.c_str(), t.id, {}), 0, why) && !why.empty()) ui->set_status(ss(why));
        };
        host.open_object = [this](const cschema::ContentObjectId& id) {
            if (app.content_tree) app.content_tree->show_object(id);
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_icon = [this](uint32_t file) {
            for (size_t i = 0; i < lines->row_count() && i < tool->lines().size(); ++i)
                if (const cm::OneRow* r = tool->row(i); r && r->icon == file) lines->set_row_data(i, line(i));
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
        if (first) tool->go(first);
        else ui->invoke_focus_search();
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
            if (g_place) place_one_page_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            SetWindowSubclass(top, one_page_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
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
        star.leave();
        wiki.leave();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            SetWindowSubclass(top, one_page_proc, kSubclassId, 0);
        }
        tool.reset();   // the native view goes before its window
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<OnePageWin> g_one_page;

} // namespace

void install_one_page_window(App& app) { g_app_shell = &app; }

void open_one_page_window() { open_one_page_window(cm::PageThing{}); }

void open_one_page_window(const cm::PageThing& thing) {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_one_page) {
        g_one_page = std::make_unique<OnePageWin>(*g_app_shell);
        if (g_place) place_one_page_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_one_page->open(thing);
        return;
    }
    if (thing) g_one_page->tool->go(thing);
    if (g_one_page->top) raise_tool_window(g_one_page->top);
}

void close_one_page_window() {
    if (!g_one_page) return;
    const std::unique_ptr<OnePageWin> gone = std::move(g_one_page);
    gone->close();
}

bool has_page(const std::optional<cm::FavoriteThing>& thing) { return thing && cm::page_of(*thing); }

void open_page_of(const std::optional<cm::FavoriteThing>& thing) {
    if (!thing) return;
    if (const auto page = cm::page_of(*thing)) open_one_page_window(*page);
}

HWND one_page_top() { return g_one_page ? g_one_page->top : nullptr; }
cm::OnePageTool* one_page_tool() { return g_one_page ? g_one_page->tool.get() : nullptr; }

void place_one_page_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_one_page) return;
    g_one_page->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_one_page->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void one_page_search_box(const std::string& text) {
    if (!g_one_page) return;
    g_one_page->ui->set_search_text(ss(text));
    g_one_page->tool->search(text);
}

void one_page_scroll(float down) {
    if (!g_one_page) return;
    const auto& ui = g_one_page->ui;
    ui->set_scrolled(down == 0 ? 0 : ui->get_scrolled() - down);
}

} // namespace castlemist::shell
