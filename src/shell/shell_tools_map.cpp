/// @file
/// @brief The shell's Map window (shell_tools.h): a Slint window whose toolbar,
///        warnings pane and status lines surround the classic Map window's world
///        view, hosted as a bare native child (castlemist/ui/shell_map_window.h).
///
/// The window is the shell's; the view, the loaders and every rule stay the
/// classic window's. Ten times a second this file reads each classic control and
/// shows it (ui/map_window_ui.slint); a click goes back to the classic control.
///
/// Airspace: the native view covers whatever Slint draws under it, so every
/// control sits around the viewport. The view follows its Slint placeholder before
/// every frame (and from a timer, for the software renderer).
///
/// Slint may keep the native window between a hide and the next show, or make a
/// new one: the HWND is asked for again on every open, everything that hangs on it
/// (the clip style, the opaque frame, the icon) is done again, and the hosted view
/// is closed before the window hides.

#include "shell_tools.h"

#include "shell_app.h"
#include "shell_map_props.h"
#include "shell_win32.h"

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
using std::chrono::milliseconds;
using MC = cm::MapControl;

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }
slint::SharedString ss(const std::wstring& s) { return ss(to_utf8(s)); }

struct MapTool {
    App& app;
    slint::ComponentHandle<mui::MapWindow> win = mui::MapWindow::create();
    MapPropsList props{win};     ///< the prop list beside the view
    slint::ComponentHandle<mui::MapPrompt> prompt = mui::MapPrompt::create();
    std::shared_ptr<slint::VectorModel<mui::MapItem>> controls = std::make_shared<slint::VectorModel<mui::MapItem>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> warnings = std::make_shared<slint::VectorModel<slint::SharedString>>();
    bool ids_ok = false;
    HWND hwnd = nullptr;         ///< the Slint window's, while it is shown
    HWND placed = nullptr;       ///< the native window already put in its place once
    uint32_t pending = 0;        ///< the map to open once the window has its HWND
    bool opening = false;        ///< map_open_hosted is replacing the view: its "closed" is not a close
    bool closing = false;        ///< the shell is closing the view itself
    bool prompt_open = false;
    HWND prompt_hwnd = nullptr;
    cm::Palette palette{};
    bool palette_set = false;
    std::wstring line_seen, warnings_seen;
    uint32_t shown_id = 0;       ///< the map file in the window's heading
    uint64_t names_seen = 0;     ///< map_names_serial() of the heading and of the prompt's list
    std::vector<cm::MapChoice> choices;
    std::shared_ptr<slint::VectorModel<mui::MapChoiceItem>> choice_items = std::make_shared<slint::VectorModel<mui::MapChoiceItem>>();
    slint::Timer open_timer, poll_timer, place_timer, prompt_timer;

    explicit MapTool(App& a) : app(a) {}

    // ---- the window ----

    void wire() {
        // The Slint side must number the controls as the ui layer does, or a click
        // would reach the wrong classic control: then the classic window stays.
        const auto& ids = win->global<mui::MapCtl>();
        ids_ok = ids.get_count() == cm::kMapControlCount && ids.get_walk() == static_cast<int>(MC::Walk) &&
                 ids.get_fly() == static_cast<int>(MC::Fly) && ids.get_reset_view() == static_cast<int>(MC::ResetView) &&
                 ids.get_shade_geometry() == static_cast<int>(MC::ShadeGeometry) &&
                 ids.get_shade_materials() == static_cast<int>(MC::ShadeMaterials) &&
                 ids.get_shade_shader() == static_cast<int>(MC::ShadeShader) &&
                 ids.get_shade_in_game() == static_cast<int>(MC::ShadeInGame) && ids.get_fog() == static_cast<int>(MC::Fog) &&
                 ids.get_motion() == static_cast<int>(MC::Motion) && ids.get_sky() == static_cast<int>(MC::Sky) &&
                 ids.get_sky_approx() == static_cast<int>(MC::SkyApprox) && ids.get_terrain() == static_cast<int>(MC::Terrain) &&
                 ids.get_props() == static_cast<int>(MC::Props) && ids.get_collision() == static_cast<int>(MC::Collision) &&
                 ids.get_water() == static_cast<int>(MC::Water) && ids.get_foliage() == static_cast<int>(MC::Foliage) &&
                 ids.get_foliage_colliders() == static_cast<int>(MC::FoliageColliders) &&
                 ids.get_foliage_all() == static_cast<int>(MC::FoliageAll) && ids.get_effects() == static_cast<int>(MC::Effects) &&
                 ids.get_sounds() == static_cast<int>(MC::Sounds) &&
                 ids.get_warnings() == static_cast<int>(MC::Warnings) &&
                 ids.get_warnings_text() == static_cast<int>(MC::WarningsText) && ids.get_status() == static_cast<int>(MC::Status) &&
                 ids.get_help() == static_cast<int>(MC::Help) && ids.get_homestead() == static_cast<int>(MC::Homestead) &&
                 ids.get_homestead_open() == static_cast<int>(MC::HomesteadOpen) &&
                 ids.get_homestead_frame() == static_cast<int>(MC::HomesteadFrame) &&
                 ids.get_homestead_off() == static_cast<int>(MC::HomesteadOff) &&
                 ids.get_homestead_text() == static_cast<int>(MC::HomesteadText);
        for (int i = 0; i < cm::kMapControlCount; ++i) {
            mui::MapItem it{};
            it.label = cm::map_control_label(static_cast<MC>(i));
            controls->push_back(it);
        }
        win->set_controls(controls);
        win->set_warnings(warnings);

        win->on_click([this](int id) {
            if (id < 0 || id >= cm::kMapControlCount) return;
            cm::map_control_click(static_cast<MC>(id));
            refresh();
            // The keys (WASD, Tab, F) belong to the view again, not to the button.
            cm::map_focus_view();
        });
        props.wire([this] { return hwnd; });
        win->window().on_close_requested([this] {
            close_view();
            return slint::CloseRequestResponse::HideWindow;
        });
        // The view follows its placeholder before every frame. The software renderer has
        // no notifier: the timer below does it alone then (it runs either way).
        win->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            if (state == slint::RenderingState::BeforeRendering) place();
        });

        prompt->set_choices(choice_items);
        prompt->on_edited([this](slint::SharedString text) {
            list_choices(std::string(text.data(), text.size()), true);
            prompt->set_error("");
        });
        prompt->on_moved([this](int by) {
            if (choices.empty()) return;
            const int last = static_cast<int>(choices.size()) - 1;
            const int row = std::clamp(prompt->get_current() + by, 0, last);
            prompt->set_current(row);
            prompt->set_valid(true);
            prompt->invoke_show_row(row);
        });
        prompt->on_picked([this](int row) {
            if (row >= 0 && static_cast<size_t>(row) < choices.size()) open_picked(choices[static_cast<size_t>(row)].file_id);
        });
        prompt->on_accepted([this](slint::SharedString text) { accept_prompt(std::string(text.data(), text.size())); });
        prompt->on_cancelled([this] { end_prompt(); });
        prompt->window().on_close_requested([this] {
            end_prompt(false);
            return slint::CloseRequestResponse::HideWindow;
        });
    }

    void theme() {
        const cm::Palette p = cm::palette();
        if (palette_set && same_palette(p, palette)) return;
        palette = p;
        palette_set = true;
        const std::string icons = icon_font_family();
        apply_theme(win->global<mui::Theme>(), p, icons);
        apply_theme(prompt->global<mui::Theme>(), p, icons);
        if (hwnd) cm::apply_titlebar(hwnd);
        if (prompt_hwnd) cm::apply_titlebar(prompt_hwnd);
    }

    /// Tools > Map Window, Open in Map Window, the prompt: show the window, then put the view in it.
    void open(uint32_t file_id) {
        if (app.quitting || !file_id) return;
        theme();
        pending = file_id;
        if (hwnd && win->window().is_visible()) {
            host_pending();
            return;
        }
        head(file_id);
        win->set_map_open(false);
        win->set_stage("Opening the map…");
        win->show();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(win->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            hwnd = h;
            // Slint must not paint over the view, and the view's GDI siblings must not
            // show the desktop through the window (shell_win32.h, make_window_opaque).
            SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(hwnd);
            cm::map_accept_drops(hwnd);   // on the view the drop lands on its own window (map_window.cpp)
            dress_tool_window(hwnd, app.top, hwnd != placed);
            placed = hwnd;
            host_pending();
        });
    }

    /// The heading and the caption: the map's name and its file id.
    void head(uint32_t file_id) {
        cm::want_map_names();
        shown_id = file_id;
        const std::string title = cm::map_file_title(cm::map_names(), file_id);
        win->set_heading(ss("Map " + title));
        win->set_caption(ss("Map Window - " + title));
    }

    /// Map names came: the heading and the prompt's list show them.
    void names_changed() {
        if (names_seen == cm::map_names_serial()) return;
        names_seen = cm::map_names_serial();
        if (hwnd && shown_id) head(shown_id);
        if (prompt_open) {
            const slint::SharedString t = prompt->get_value();
            list_choices(std::string(t.data(), t.size()), prompt_typed);
        }
    }

    void host_pending() {
        const uint32_t file_id = pending;
        pending = 0;
        if (!hwnd || !file_id) return;
        opening = true;   // an open view is destroyed first, which reports "closed"
        const bool ok = cm::map_open_hosted(hwnd, file_id);
        opening = false;
        if (!ok) {
            // The classic code has said why (no archive, no Direct3D device).
            hide();
            return;
        }
        line_seen.clear();
        warnings_seen.clear();
        head(file_id);
        raise_tool_window(hwnd);
        refresh();
        place();
        cm::map_focus_view();
        poll_timer.start(slint::TimerMode::Repeated, milliseconds(100), [this] { refresh(); });
        place_timer.start(slint::TimerMode::Repeated, milliseconds(16), [this] { place(); });
    }

    /// The classic controls, the status line, the warnings pane and the loading progress.
    void refresh() {
        if (app.quitting) return;
        theme();
        const bool open = cm::map_is_open();
        if (win->get_map_open() != open) win->set_map_open(open);
        if (!open) return;
        for (int i = 0; i < cm::kMapControlCount; ++i) {
            const cm::MapControlState s = cm::map_control_state(static_cast<MC>(i));
            const mui::MapItem old = *controls->row_data(i);
            mui::MapItem it = old;
            it.enabled = s.enabled;
            it.checked = s.checked;
            it.text = ss(s.text);
            it.tip = ss(s.tip);
            if (!(it == old)) controls->set_row_data(i, it);
        }
        const cm::MapStatus st = cm::map_status();
        if (st.line != line_seen) {
            line_seen = st.line;
            std::wstring rest;
            for (size_t i = 1; i < st.parts.size(); ++i) rest += (i > 1 ? L"   |   " : L"") + st.parts[i];
            win->set_status_head(st.parts.empty() ? slint::SharedString() : ss(st.parts.front()));
            win->set_status_rest(ss(rest));
        }
        if (st.warnings != warnings_seen) {
            warnings_seen = st.warnings;
            std::vector<slint::SharedString> v;
            size_t at = 0;
            while (at <= st.warnings.size()) {
                const size_t end = st.warnings.find(L'\n', at);
                const std::wstring line = st.warnings.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at);
                if (!line.empty()) v.push_back(ss(line));
                if (end == std::wstring::npos) break;
                at = end + 1;
            }
            warnings->set_vector(std::move(v));
        }
        const slint::SharedString stage = ss(st.stage);
        if (win->get_stage() != stage) win->set_stage(stage);
        if (win->get_loading() != st.loading) win->set_loading(st.loading);
        if (win->get_failed() != st.failed) win->set_failed(st.failed);
        if (win->get_progress() != st.progress) win->set_progress(st.progress);
        if (win->get_warning_count() != st.warning_count) win->set_warning_count(st.warning_count);
        std::wstring help = cm::map_control_state(MC::Help).text;
        // With the prop list open a click chooses instead (MapPropsList::picked).
        const std::wstring opens = L"click a prop to open it";
        if (const size_t at = help.find(opens); props.is_open() && at != std::wstring::npos)
            help.replace(at, opens.size(), L"click a prop to choose it, N next one, P previous one, Esc take it off");
        const slint::SharedString keys = ss(help);
        if (win->get_keys() != keys) win->set_keys(keys);
        props.tick();
    }

    /// The native view over its Slint placeholder.
    void place() {
        if (!hwnd || opening || closing || !cm::map_is_open()) return;
        const float s = win->window().scale_factor();
        RECT r;
        r.left = static_cast<LONG>(std::lround(win->get_host_x() * s));
        r.top = static_cast<LONG>(std::lround(win->get_host_y() * s));
        r.right = static_cast<LONG>(std::lround((win->get_host_x() + win->get_host_w()) * s));
        r.bottom = static_cast<LONG>(std::lround((win->get_host_y() + win->get_host_h()) * s));
        if (r.right - r.left < 8 || r.bottom - r.top < 8) {
            cm::map_hide();
            return;
        }
        cm::map_place(r);
    }

    /// Destroys the hosted view (its "closed" report is ours, not a surprise).
    void close_view() {
        poll_timer.stop();
        place_timer.stop();
        open_timer.stop();
        pending = 0;
        closing = true;
        cm::map_close();
        closing = false;
        props.forget();
        hwnd = nullptr;   // asked for again at the next show
    }

    void hide() {
        close_view();
        win->hide();
    }

    /// The classic window reports its view gone: replaced (ours), closed by us, or lost
    /// (the Direct3D device went away). Only the last hides the window.
    void on_closed() {
        if (opening || closing || app.quitting) return;
        slint::invoke_from_event_loop([this] {
            if (cm::map_is_open() || !hwnd) return;
            hide();
        });
    }

    // ---- the prompt ----

    bool prompt_typed = false;   ///< the box was edited since the prompt opened

    /// The prompt's list for @p text. A name picks the first match; a number is a file id
    /// (the list then only shows the maps it fits). Until the box is edited, every map.
    void list_choices(const std::string& text, bool typed) {
        prompt_typed = typed;
        choices = cm::map_choices(cm::map_names(), typed ? text : std::string());
        std::vector<mui::MapChoiceItem> items;
        items.reserve(choices.size());
        const std::optional<uint32_t> id = cm::parse_map_file_id(to_wide(text));
        int current = -1;
        if (id) {
            // A number is a file id, or a map id when no map file has it.
            const uint32_t base = cm::base_of_file_id(*id);
            bool is_file = base != 0;
            if (base && app.cat && app.cat->indexed) {
                const auto row = app.cat->row_of_base.find(base);
                is_file = row != app.cat->row_of_base.end() && app.cat->kind_of_row(row->second) == cm::Kind::Map;
            }
            current = cm::map_choice_of(cm::map_names(), choices, *id, is_file);
        }
        for (const cm::MapChoice& c : choices) {
            mui::MapChoiceItem it{};
            it.name = ss(c.name);
            it.detail = ss(c.detail);
            it.file = ss(std::to_string(c.file_id));
            it.asset = c.codename;
            items.push_back(it);
        }
        if (current < 0 && !id && typed && !text.empty() && !items.empty()) current = 0;
        choice_items->set_vector(std::move(items));
        const std::string status = cm::map_names_status();
        prompt->set_list_note(ss(status.empty() ? "No map matches." : status));
        prompt->set_current(current);
        prompt->set_valid(id.has_value() || current >= 0);
        prompt->invoke_show_row(std::max(current, 0));
    }

    /// Tools > Map Window...: asks for a map (its name or its fileId), modal to the browser, as the classic prompt.
    void ask(uint32_t initial) {
        if (app.quitting || prompt_open) {
            if (prompt_hwnd) raise_tool_window(prompt_hwnd);
            return;
        }
        theme();
        prompt_open = true;
        const std::string text = initial ? std::to_string(initial) : std::string();
        prompt->set_value(ss(text));
        cm::want_map_names();
        list_choices(text, false);
        prompt->set_error("");
        prompt->show();
        prompt_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(prompt->window().win32_hwnd());
            if (!h) return;
            prompt_timer.stop();
            prompt_hwnd = h;
            // Owned by the browser (it stays above it and leaves the taskbar alone), with
            // a dialog's frame, and modal: the browser takes no input until it closes.
            SetWindowLongPtrW(h, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            SetWindowLongPtrW(h, GWL_STYLE, GetWindowLongPtrW(h, GWL_STYLE) & ~(WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME));
            SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
            dress_tool_window(h, app.top);
            if (app.top) EnableWindow(app.top, FALSE);
            raise_tool_window(h);
            prompt->invoke_focus_input();
        });
    }

    void accept_prompt(const std::string& text) {
        // The picked row (the arrow keys may have left the typed text behind), else the number typed.
        const int row = prompt->get_current();
        if (row >= 0 && static_cast<size_t>(row) < choices.size()) return open_picked(choices[static_cast<size_t>(row)].file_id);
        const std::optional<uint32_t> id = cm::parse_map_file_id(to_wide(text));
        if (!id) {
            prompt->set_error("No map matches. Type a map's name, or its file id.");
            prompt->invoke_focus_input();
            return;
        }
        open_picked(*id);
    }

    void open_picked(uint32_t file_id) {
        end_prompt();
        // On the next turn: the open may show a message box of its own.
        slint::invoke_from_event_loop([this, file_id] {
            if (!app.quitting) cm::map_open(file_id);
        });
    }

    void end_prompt(bool hide_it = true) {
        if (!prompt_open) return;
        prompt_open = false;
        prompt_timer.stop();
        // The browser first, so the activation goes back to it and not to another application.
        if (app.top) {
            EnableWindow(app.top, TRUE);
            SetForegroundWindow(app.top);
        }
        prompt_hwnd = nullptr;
        if (hide_it) prompt->hide();
    }
};

std::unique_ptr<MapTool> g_map;

} // namespace

void install_map_tool(App& app) {
    if (g_map) return;
    g_map = std::make_unique<MapTool>(app);
    g_map->wire();
    if (!g_map->ids_ok) return;   // the classic Map window stays
    cm::MapHost host;
    host.open = [](uint32_t file_id) {
        if (g_map) g_map->open(file_id);
    };
    host.prompt = [](uint32_t initial) {
        if (g_map) g_map->ask(initial);
    };
    host.closed = [] {
        if (g_map) g_map->on_closed();
    };
    host.prop_picked = [](uint32_t prop) { return g_map && g_map->props.picked(prop); };
    host.prop_step = [](int by) {
        if (g_map) g_map->props.step(by);
    };
    cm::set_map_host(std::move(host));
}

void map_tool_names_changed() {
    if (g_map) g_map->names_changed();
}

bool save_map_controls(const std::string& path, RECT& screen) {
    if (!g_map || !g_map->hwnd) return false;
    const auto px = g_map->win->window().take_snapshot();
    if (!px) return false;
    const LONG w = static_cast<LONG>(px->width()), h = static_cast<LONG>(px->height());
    POINT at{0, 0};
    ClientToScreen(g_map->hwnd, &at);
    screen = {at.x, at.y, at.x + w, at.y + h};
    std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
    size_t i = 0;
    for (const slint::Rgba8Pixel& p : *px) {
        bgra[i++] = p.b; bgra[i++] = p.g; bgra[i++] = p.r; bgra[i++] = 255;
    }
    BITMAPFILEHEADER f{};
    BITMAPINFOHEADER b{};
    f.bfType = 0x4D42;
    f.bfOffBits = sizeof f + sizeof b;
    f.bfSize = f.bfOffBits + static_cast<DWORD>(bgra.size());
    b.biSize = sizeof b;
    b.biWidth = w;
    b.biHeight = -h;
    b.biPlanes = 1;
    b.biBitCount = 32;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&f), sizeof f);
    out.write(reinterpret_cast<const char*>(&b), sizeof b);
    out.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
    return static_cast<bool>(out);
}

void close_map_tool() {
    if (!g_map) return;
    cm::set_map_host({});
    g_map->end_prompt();
    g_map->hide();
    g_map.reset();
}

// ------------------------------------------------------------------- tour --

namespace {

/// The tour's own little state machine: waits on a timer, never blocks the loop.
struct MapTour : std::enable_shared_from_this<MapTour> {
    App& app;
    std::filesystem::path dir;
    std::ostream& log;
    std::function<void()> done;
    slint::Timer timer;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    bool reopened = false;

    MapTour(App& a, std::filesystem::path d, std::ostream& l, std::function<void()> f)
        : app(a), dir(std::move(d)), log(l), done(std::move(f)) {}

    double waited_s() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); }
    void after(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void until(std::function<bool()> cond, int budget_ms, std::function<void(bool)> then) {
        auto self = shared_from_this();
        const auto t0 = std::chrono::steady_clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [self, cond, budget_ms, then, t0, poll] {
            const bool late = std::chrono::steady_clock::now() - t0 > milliseconds(budget_ms);
            if (cond() || late) then(!late);
            else self->timer.start(slint::TimerMode::SingleShot, milliseconds(50), *poll);
        };
        (*poll)();
    }
    void shot(const char* name, std::function<void()> then) {
        auto self = shared_from_this();
        after(700, [self, name, then] {
            const HWND w = g_map ? g_map->hwnd : nullptr;
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (self->dir / "map-view.bmp").string();
            if (cm::save_map_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = w && save_window_png(w, (self->dir / name).string(), overlays);
            RECT wr{};
            if (w) GetWindowRect(w, &wr);
            self->log << "shot " << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x " << (wr.bottom - wr.top)
                      << ", view overlay " << (overlays.empty() ? "none" : "pasted") << ")\n";
            self->log.flush();
            then();
        });
    }
    void states(const char* when) {
        log << "  " << when << ":";
        for (int i = 0; i < cm::kMapControlCount; ++i) {
            const MC c = static_cast<MC>(i);
            if (cm::map_control_kind(c) == cm::MapControlKind::Label) continue;
            const cm::MapControlState s = cm::map_control_state(c);
            log << " " << cm::map_control_label(c) << (s.checked ? "*" : "") << (s.enabled ? "" : "(off)");
            if (!s.text.empty()) log << "[" << to_utf8(s.text) << "]";
        }
        log << "\n";
    }
    /// Closes the window; the first time round, opens it once more (a new map after a
    /// close is the usual second use) and closes that too.
    void finish() {
        auto self = shared_from_this();
        const HWND was = g_map ? g_map->hwnd : nullptr;
        const uint32_t file_id = cm::map_file_id();
        if (was) PostMessageW(was, WM_CLOSE, 0, 0);
        until([] { return !cm::map_is_open() && g_map && !g_map->hwnd; }, 15000, [self, was, file_id](bool ok) {
            self->log << "map window closed: " << (ok ? "yes" : "NO") << "\n";
            self->log.flush();
            if (self->reopened || !ok || !file_id) return self->after(300, [self] { self->done(); });
            self->reopened = true;
            self->after(300, [self, was, file_id] {
                cm::map_open(file_id);   // as the prompt's Open does
                self->until([] { return g_map && g_map->hwnd && cm::map_is_open(); }, 30000, [self, was](bool open) {
                    self->log << "map window opened again: " << (open ? "yes" : "NO");
                    if (open) self->log << " (" << (g_map->hwnd == was ? "the same native window" : "a new native window") << ")";
                    self->log << "\n";
                    if (!open) return self->done();
                    self->until([] { return !cm::map_status().loading; }, 240000, [self](bool loaded) {
                        self->log << "  load " << (loaded ? "finished" : "NOT finished") << "; viewport " << g_map->win->get_host_w()
                                  << " x " << g_map->win->get_host_h() << " logical px\n";
                        self->finish();
                    });
                });
            });
        });
    }
    void run() {
        auto self = shared_from_this();
        log << "map window (shell): MapCtl numbering " << (g_map && g_map->ids_ok ? "ok" : "MISMATCH (classic window)") << "\n";
        // Tools > Map Window... first: the fileId prompt, checked and cancelled.
        log << "tools.map-window: " << (app.run_command("tools.map-window") ? "routed" : "NOT routed") << "\n";
        until([] { return g_map && g_map->prompt_hwnd; }, 10000, [self](bool shown) {
            if (!shown) {
                self->log << "map prompt: the shell's prompt did not open\n";
                if (g_map) g_map->end_prompt();
                return self->open_map();
            }
            const std::string initial(std::string_view(g_map->prompt->get_value()));
            self->log << "map prompt: opened on \"" << initial << "\" (the selected map), Open "
                      << (g_map->prompt->get_valid() ? "enabled" : "disabled") << ", browser "
                      << (IsWindowEnabled(self->app.top) ? "NOT disabled" : "disabled while it is open") << "\n";
            // The classic prompt's rule: 0, text and numbers past 32 bits are refused.
            for (const char* bad : {"0", "12abc", "4294967296", ""}) {
                g_map->prompt->set_value(bad);
                g_map->prompt->invoke_edited(bad);
                const bool refused = !g_map->prompt->get_valid();
                g_map->prompt->invoke_accepted(bad);
                self->log << "  \"" << bad << "\": " << (refused && g_map->prompt_open && !cm::map_is_open() ? "refused" : "NOT refused") << "\n";
            }
            self->log << "  message: " << std::string(std::string_view(g_map->prompt->get_error())) << "\n";
            g_map->prompt->set_value(ss(initial));
            g_map->prompt->invoke_edited(ss(initial));
            self->after(500, [self] {
                const bool ok = save_window_png(g_map->prompt_hwnd, (self->dir / "04-map-prompt.png").string());
                RECT wr{};
                GetWindowRect(g_map->prompt_hwnd, &wr);
                self->log << "shot 04-map-prompt.png" << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x "
                          << (wr.bottom - wr.top) << ")\n";
                g_map->prompt->invoke_cancelled();
                self->log << "  cancelled: prompt " << (g_map->prompt_open ? "STILL open" : "closed") << ", browser "
                          << (IsWindowEnabled(self->app.top) ? "enabled again" : "STILL disabled") << "\n";
                self->after(400, [self] { self->open_map(); });
            });
        });
    }
    /// The prop list: opened, its first model chosen, the next placement, then closed.
    void prop_list() {
        auto self = shared_from_this();
        g_map->props.show(true);
        const bool chosen = g_map->props.choose_first("setdressing");   // an effect has no body to turn green
        g_map->props.step(1);
        log << "prop list: " << g_map->props.row_count() << " rows, first model " << (chosen ? "chosen" : "NOT chosen") << ", \""
            << std::string(std::string_view(g_map->win->get_prop_position())) << "\"\n";
        until([] { return g_map && g_map->props.picture_count() >= 8; }, 20000, [self](bool) {
            self->log << "  pictures made: " << (g_map ? g_map->props.picture_count() : 0) << "\n";
            self->shot("04-map-props.png", [self] {
                if (g_map) g_map->props.show(false);
                self->finish();
            });
        });
    }
    void open_map() {
        auto self = shared_from_this();
        log << "go.open-in-map-window: " << (app.run_command("go.open-in-map-window") ? "routed" : "NOT routed") << "\n";
        until([] { return g_map && g_map->hwnd && cm::map_is_open(); }, 30000, [self](bool ok) {
            if (!ok) {
                self->log << "map window: the shell's window did not open\n";
                return self->done();
            }
            wchar_t title[200] = L"";
            GetWindowTextW(g_map->hwnd, title, 200);
            self->log << "map window: \"" << to_utf8(title) << "\", map " << cm::map_file_id() << ", hosted view "
                      << (cm::map_is_open() ? "open" : "missing") << "\n";
            // The whole map in: the world, its models and its collision.
            self->until([] { return !cm::map_status().loading; }, 240000, [self](bool loaded) {
                const cm::MapStatus st = cm::map_status();
                self->log << "  load " << (loaded ? "finished" : "NOT finished") << " after " << self->waited_s() << " s; stage \""
                          << to_utf8(st.stage) << "\"; " << st.warning_count << " warnings" << (st.failed ? "; FAILED" : "") << "\n";
                self->states("as opened");
                // Each look through the shell's own group, the last of them In-game.
                for (MC look : {MC::ShadeGeometry, MC::ShadeMaterials, MC::ShadeShader, MC::ShadeInGame}) {
                    cm::map_control_click(look);
                    self->log << "  look " << cm::map_control_label(look) << ": "
                              << (cm::map_control_state(look).checked ? "ok" : "FAILED") << "\n";
                }
                // Fog through the shell's switch: off and on again (the classic handler saves it).
                const bool fog = cm::map_control_state(MC::Fog).checked;
                cm::map_control_click(MC::Fog);
                const bool flipped = cm::map_control_state(MC::Fog).checked != fog;
                cm::map_control_click(MC::Fog);
                self->log << "  Fog switch: " << (flipped && cm::map_control_state(MC::Fog).checked == fog ? "ok" : "FAILED")
                          << " (left " << (fog ? "on" : "off") << ")\n";
                // The warnings pane, opened for the shot.
                if (!cm::map_control_state(MC::Warnings).checked) cm::map_control_click(MC::Warnings);
                // Near the props, as the headless capture's GW2_MAPWIN_FOCUS=props: the whole-map
                // view the window opens on is mostly fog in this look.
                self->log << "  framed on the props: " << (cm::map_frame_props() ? "yes" : "no (the whole map)") << "\n";
                g_map->refresh();
                self->states("for the shot");
                // In-game shading compiles the map's shaders: let it settle.
                self->after(12000, [self] {
                    const cm::MapStatus now = cm::map_status();
                    self->log << "  status: " << to_utf8(now.line) << "\n";
                    self->shot("04-map-window.png", [self] { self->prop_list(); });
                });
            });
        });
    }
};

} // namespace

void tour_map_window(App& app, const std::filesystem::path& dir, std::ostream& log, std::function<void()> done) {
    std::make_shared<MapTour>(app, dir, log, std::move(done))->run();
}

} // namespace castlemist::shell
