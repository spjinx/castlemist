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

#include "piece_window.h"
#include "shell_app.h"
#include "shell_map_compare.h"
#include "shell_map_flight.h"
#include "shell_map_markers.h"
#include "shell_map_props.h"
#include "shell_map_states.h"
#include "shell_map_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "wiki_hook.h"
#include "tool_windows.h"

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

#include "castlemist/core/env.h"
#include "castlemist/ui/shell_map_flight.h"
#include "castlemist/ui/shell_map_live.h"
#include "castlemist/ui/shell_map_markers.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/theme.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_states.h"
#include "castlemist/ui/shell_map_paths.h"
#include "castlemist/ui/shell_map_tools.h"
#include "castlemist/ui/shell_map_window.h"
#include "shell_swap.h"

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

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
slint::SharedString ss(const std::wstring& s) { return ss(to_utf8(s)); }

void read_map_pictures_again();

struct MapTool {
    App& app;
    slint::ComponentHandle<mui::MapWindow> win = mui::MapWindow::create();
    WikiHook<mui::Wiki> wiki;
    MapPropsList props{win};     ///< the prop list beside the view
    MapMarkerList markers{win};  ///< the markers' switches and their list, in the same place
    MapStatesList on_map{win};   ///< what is on the map: a normal day, a festival; in the same place
    MapComparePanel compare{win};   ///< screenshots of the game beside the view, and their list there too
    MapToolsPanel tools{win};    ///< the ground by kind, the measuring tape, the search for a place; there too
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
                 ids.get_sounds() == static_cast<int>(MC::Sounds) && ids.get_echo() == static_cast<int>(MC::Echo) &&
                 ids.get_warnings() == static_cast<int>(MC::Warnings) &&
                 ids.get_warnings_text() == static_cast<int>(MC::WarningsText) && ids.get_status() == static_cast<int>(MC::Status) &&
                 ids.get_help() == static_cast<int>(MC::Help) && ids.get_homestead() == static_cast<int>(MC::Homestead) &&
                 ids.get_homestead_open() == static_cast<int>(MC::HomesteadOpen) &&
                 ids.get_homestead_frame() == static_cast<int>(MC::HomesteadFrame) &&
                 ids.get_homestead_off() == static_cast<int>(MC::HomesteadOff) &&
                 ids.get_homestead_text() == static_cast<int>(MC::HomesteadText) && ids.get_markers() == static_cast<int>(MC::Markers) &&
                 ids.get_filter() == static_cast<int>(MC::Filter) &&
                 ids.get_event_weather() == static_cast<int>(MC::EventWeather) &&
                 ids.get_shadows() == static_cast<int>(MC::Shadows) &&
                 ids.get_follow() == static_cast<int>(MC::Follow) &&
                 ids.get_game_view() == static_cast<int>(MC::GameView) &&
                 ids.get_travel() == static_cast<int>(MC::Travel) &&
                 ids.get_wind() == static_cast<int>(MC::Wind) &&
                 ids.get_walls() == static_cast<int>(MC::Walls) &&
                 ids.get_picture() == static_cast<int>(MC::Picture) && ids.get_who() == static_cast<int>(MC::Who);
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
            if (!compare.covers_view()) cm::map_focus_view();
        });
        win->on_sky_menu([this](float x, float y) { sky_menu(x, y); });
        win->on_show_on_world_map([] { slint::invoke_from_event_loop([] { open_world_map_window(true); }); });
        win->on_export_piece([this] { slint::invoke_from_event_loop([this] { open_piece_window(hwnd, cm::map_file_id()); }); });
        win->on_travel_menu([this](float x, float y) { travel_menu(x, y); });
        win->on_who_menu([this](float x, float y) { who_menu(x, y); });
        win->on_live_picked([this](int how) {
            cm::map_live_pick(how);
            refresh();
            if (!compare.covers_view()) cm::map_focus_view();
        });
        win->on_live_open_map([] { cm::map_live_open(); });
        props.wire([this] { return hwnd; }, [this] { markers.show(false), on_map.show(false), compare.show(false), tools.show(false); });
        wiki.join(win->global<mui::Wiki>());
        markers.on_chosen([this](const cm::MapMarkerChoice& c) { show_wiki(c); });
        wire_map_flight(win);
        markers.wire([this] { return hwnd; }, [this] { props.show(false), on_map.show(false), compare.show(false), tools.show(false); });
        on_map.wire([this] { return hwnd; }, [this] { props.show(false), markers.show(false), compare.show(false), tools.show(false); });
        compare.wire([this] { return hwnd; }, [this] { props.show(false), markers.show(false), on_map.show(false), tools.show(false); });
        tools.wire([this] { return hwnd; }, [this] { props.show(false), markers.show(false), on_map.show(false), compare.show(false); });
        win->global<mui::Theme>().on_rescaled([] {
            slint::invoke_from_event_loop([] { read_map_pictures_again(); });
        });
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

    /// The sky's other switches, under its button. A native menu: Slint cannot draw over the view.
    void sky_menu(float x, float y) {
        if (!hwnd || !cm::map_is_open()) return;
        const MC which[] = {MC::SkyApprox, MC::EventWeather};
        std::vector<MenuSwitch> items;
        for (MC c : which) {
            const cm::MapControlState s = cm::map_control_state(c);
            std::string text = cm::map_control_label(c);
            if (c == MC::EventWeather && !s.enabled) text += s.tip.empty() ? " (still loading)" : " (this map has none)";
            items.push_back({text, s.checked && s.enabled, s.enabled});
        }
        const int pick = pick_from_menu(hwnd, items, tool_to_screen(hwnd, win->window().scale_factor(), x, y));
        // The menu ran its own message loop: the window or its view may be gone.
        if (pick >= 0 && !app.quitting && cm::map_is_open()) cm::map_control_click(which[pick]);
        refresh();
        cm::map_focus_view();
    }

    /// Whose body walks: under its button.
    void who_menu(float x, float y) {
        if (!hwnd) return;
        std::vector<MenuSwitch> items;
        for (const cm::MapTravelChoice& c : cm::map_who()) items.push_back({c.text, c.on, c.enabled});
        if (items.empty()) return;
        const int pick = pick_from_menu(hwnd, items, tool_to_screen(hwnd, win->window().scale_factor(), x, y));
        if (pick >= 0 && !app.quitting && cm::map_is_open()) cm::map_who_pick(pick);
        refresh();
        cm::map_focus_view();
    }

    /// On foot, or which mount: under its button.
    void travel_menu(float x, float y) {
        if (!hwnd) return;
        const cm::MapTravel t = cm::map_travel();
        std::vector<MenuSwitch> items;
        for (const cm::MapTravelChoice& c : t.choices) items.push_back({c.text, c.on, c.enabled});
        if (items.empty()) return;
        const int pick = pick_from_menu(hwnd, items, tool_to_screen(hwnd, win->window().scale_factor(), x, y));
        if (pick >= 0 && !app.quitting && cm::map_is_open()) cm::map_travel_pick(pick);
        refresh();
        cm::map_focus_view();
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
        (void)win->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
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
            castlemist::ui::pace_paints(hwnd);
            cm::map_accept_drops(hwnd);   // on the view the drop lands on its own window (map_window.cpp)
            dress_tool_window(hwnd, app.top, hwnd != placed);
            placed = hwnd;
            host_pending();
        });
    }

    /// The Wiki button: the chosen marker's page, else the map's.
    void show_wiki(const cm::MapMarkerChoice& c) {
        wiki.pick(c.marker >= 0 ? c.wiki : cm::WikiThing{cm::WikiKind::Map, 0, shown_id ? cm::map_names().file_name(shown_id) : std::string()});
    }

    /// The heading and the caption: the map's name and its file id.
    void head(uint32_t file_id) {
        cm::want_map_names();
        shown_id = file_id;
        const std::string title = cm::map_file_title(cm::map_names(), file_id);
        win->set_heading(ss("Map " + title));
        win->set_caption(ss("Map Window - " + title));
        show_wiki(cm::map_marker_choice());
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
        const bool asked = !compare.opens_map();   // else a new screenshot did, and the user is in the game
        if (asked) raise_tool_window(hwnd);
        refresh();
        place();
        if (asked && !compare.covers_view()) cm::map_focus_view();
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
        if (cm::map_control_state(MC::Markers).checked) help += L", click a marker for its name";
        if (tools.measuring()) help = L"Measure: click a point, then the next one, Esc end it   |   " + help;
        if (cm::map_path_drawing()) help = L"Path: click a point, then the next one, Esc end it   |   " + help;
        if (compare.covers_view()) help = L"drag to measure a box, wheel closer, right-drag move, double-click see all, hold Space the game's picture (Flip)";
        const slint::SharedString keys = ss(help);
        if (win->get_keys() != keys) win->set_keys(keys);
        const cm::MapTravel travel = cm::map_travel();
        if (win->get_energy() != travel.energy[0]) win->set_energy(travel.energy[0]);
        if (win->get_height_left() != travel.energy[1]) win->set_height_left(travel.energy[1]);
        const cm::MapLive live = cm::map_live();
        if (const slint::SharedString words = ss(live.words); win->get_live_words() != words) win->set_live_words(words);
        if (win->get_live_follow() != live.follow) win->set_live_follow(live.follow);
        if (const slint::SharedString other = ss(live.other); win->get_live_open() != other) win->set_live_open(other);
        props.tick();
        markers.tick();
        tick_map_flight(win);
        on_map.tick();
        compare.tick();
        tools.tick();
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
        wiki.pick({});
        poll_timer.stop();
        place_timer.stop();
        open_timer.stop();
        pending = 0;
        closing = true;
        close_piece_window();
        cm::map_close();
        closing = false;
        props.forget();
        markers.forget();
        on_map.forget();
        compare.forget();
        tools.forget();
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
        cm::map_prepare();
        list_choices(text, false);
        prompt->set_error("");
        prompt->show();
        prompt_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(prompt->window().win32_hwnd());
            if (!h) return;
            prompt_timer.stop();
            prompt_hwnd = h;
            castlemist::ui::pace_paints(h);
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

// The screen scale changed: its small pictures are drawn at another size now.
void read_map_pictures_again() {
    if (g_map) g_map->props.rescaled(), g_map->markers.rescaled();
}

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
    host.find_place = [] {
        if (g_map && !g_map->compare.covers_view()) g_map->tools.find_place();
    };
    cm::set_map_host(std::move(host));
}

MapComparePanel* map_compare_panel() { return g_map ? &g_map->compare : nullptr; }
MapPropsList* map_props_list() { return g_map ? &g_map->props : nullptr; }

void map_tool_names_changed() {
    if (g_map) g_map->names_changed();
}

HWND map_tool_window() { return g_map ? g_map->hwnd : nullptr; }

bool save_map_controls(const std::string& path, RECT& screen) {
    return g_map && g_map->hwnd && save_window_controls(g_map->win->window(), g_map->hwnd, path, screen);
}

bool save_window_controls(const slint::Window& window, HWND hwnd, const std::string& path, RECT& screen) {
    const auto px = window.take_snapshot();
    if (!px) return false;
    const LONG w = static_cast<LONG>(px->width()), h = static_cast<LONG>(px->height());
    POINT at{0, 0};
    ClientToScreen(hwnd, &at);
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
    void shot(const std::string& name, std::function<void()> then) {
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
                self->states_list();
            });
        });
    }
    /// What is on the map: the list, on a normal day and with its first festival (CASTLEMIST_SHELL_TOUR_MAP_STATE names another
    /// row); then a normal day again.
    void states_list() {
        auto self = shared_from_this();
        if (cm::map_control_state(MC::Warnings).checked) cm::map_control_click(MC::Warnings);   // room for the picture
        g_map->on_map.show(true);
        if (!g_map->on_map.is_open()) {
            log << "on the map: nothing to pick here\n";
            return marker_list();
        }
        shot("04-map-states.png", [self] {
            const std::string want = castlemist::core::env::text("CASTLEMIST_SHELL_TOUR_MAP_STATE");
            const bool ok = g_map && g_map->on_map.pick(want.empty() ? "Halloween" : want);
            self->log << "on the map: " << (want.empty() ? "Halloween" : want) << (ok ? " picked" : " NOT found") << "\n";
            self->after(3000, [self] {   // the textures of what came
                self->shot("04-map-states-picked.png", [self] {
                    cm::map_state_normal_day();
                    // As small as the window goes (min-width in map_window_ui.slint): the buttons still fit.
                    RECT was{}, in{};
                    if (g_map && g_map->hwnd && GetWindowRect(g_map->hwnd, &was) && GetClientRect(g_map->hwnd, &in))
                        SetWindowPos(g_map->hwnd, nullptr, 0, 0, was.right - was.left - in.right + static_cast<int>(960 * g_map->win->window().scale_factor()), was.bottom - was.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                    self->after(1000, [self, was] {
                        self->shot("04-map-states-narrow.png", [self, was] {
                            if (g_map && g_map->hwnd && was.right > was.left) SetWindowPos(g_map->hwnd, nullptr, 0, 0, was.right - was.left, was.bottom - was.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                            if (g_map) g_map->on_map.show(false);
                            self->marker_list();
                        });
                    });
                });
            });
        });
    }
    /// The markers: switched on (as they were again after it), their list open, one flown to.
    void marker_list() {
        auto self = shared_from_this();
        const bool was = cm::map_control_state(MC::Markers).checked;
        if (!was) cm::map_control_click(MC::Markers);
        until([] { return cm::map_markers_stamp() != 0 || !cm::map_control_state(MC::Markers).enabled; }, 30000, [self, was](bool) {
            if (!g_map) return self->done();
            g_map->refresh();
            g_map->markers.show(true);
            const bool chosen = g_map->markers.choose_first("waypoint");
            self->log << "marker list: " << g_map->markers.row_count() << " rows, first marker " << (chosen ? "chosen" : "NOT chosen") << ", \""
                      << cm::map_marker_choice().title << "\" " << cm::map_marker_choice().link << "\n";
            self->after(3000, [self, was] {   // the textures round the new place
                self->shot("04-map-markers.png", [self, was] {
                    if (g_map) g_map->markers.show(false);
                    self->vista_flight([self, was] {
                        if (!was) cm::map_control_click(MC::Markers);
                        self->ground_tool();
                    });
                });
            });
        });
    }
    /// The window as it is, in the light theme, and as small as it goes (dark after it; nothing is saved).
    void both_themes(const std::string& name, std::function<void()> then) {
        auto self = shared_from_this();
        shot(name + ".png", [self, name, then] {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
            RECT was{}, in{};
            const bool narrow = g_map && g_map->hwnd && GetWindowRect(g_map->hwnd, &was) && GetClientRect(g_map->hwnd, &in);
            if (narrow) SetWindowPos(g_map->hwnd, nullptr, 0, 0, was.right - was.left - in.right + static_cast<int>(960 * g_map->win->window().scale_factor()), was.bottom - was.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            self->after(700, [self, name, then, was, narrow] {
                self->shot(name + "-light-narrow.png", [self, then, was, narrow] {
                    if (narrow && g_map && g_map->hwnd) SetWindowPos(g_map->hwnd, nullptr, 0, 0, was.right - was.left, was.bottom - was.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                    castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);
                    self->after(500, then);
                });
            });
        });
    }
    /// The first vista: its card, then its flight for a few seconds, and back.
    void vista_flight(std::function<void()> then) {
        auto self = shared_from_this();
        if (!g_map || !g_map->markers.choose_first("vista") || !cm::map_flight().vista) {
            log << "vista: none here\n";
            return then();
        }
        until([] { return cm::map_flight().can_play; }, 20000, [self, then](bool found) {
            if (!g_map) return self->done();
            g_map->refresh();
            self->log << "vista: its flight was " << (found ? "found" : "NOT found") << " " << cm::map_flight().word << "\n";
            self->both_themes("04-map-vista", [self, then] {
                uint32_t file = 0;
                float was[3] = {}, ahead[3] = {};
                cm::map_camera(file, was, ahead);
                cm::map_flight_play();
                self->until([] { return cm::map_flight().time > 5; }, 60000, [self, then, x = was[0], y = was[1], z = was[2]](bool flew) {
                    if (!g_map) return self->done();
                    g_map->refresh();
                    const cm::MapFlight f = cm::map_flight();
                    self->log << "  flight: " << (flew ? "flies" : "does NOT fly") << ", " << f.clock << ", \"" << f.note << "\"\n";
                    self->both_themes("04-map-flight", [self, then, x, y, z] {
                        cm::map_flight_stop();
                        uint32_t file = 0;
                        float now[3] = {}, ahead[3] = {};
                        cm::map_camera(file, now, ahead);
                        self->log << "  after it the view is " << (now[0] == x && now[1] == y && now[2] == z ? "back" : "NOT back") << "\n";
                        then();
                    });
                });
            });
        });
    }
    /// A click in the view, at that part of it.
    void click_view(float x, float y) {
        struct Seen { HWND view = nullptr; LONG best = 0; } seen;
        EnumChildWindows(g_map->hwnd, [](HWND h, LPARAM to) -> BOOL {
            RECT r{};
            GetClientRect(h, &r);
            Seen& s = *reinterpret_cast<Seen*>(to);
            if (r.right * r.bottom >= s.best) s.best = r.right * r.bottom, s.view = h;   // the surface fills its window
            return TRUE;
        }, reinterpret_cast<LPARAM>(&seen));
        RECT r{};
        if (!seen.view || !GetClientRect(seen.view, &r)) return;
        const LPARAM at = MAKELPARAM(static_cast<int>(static_cast<float>(r.right) * x), static_cast<int>(static_cast<float>(r.bottom) * y));
        SendMessageW(seen.view, WM_LBUTTONDOWN, MK_LBUTTON, at);
        SendMessageW(seen.view, WM_LBUTTONUP, 0, at);
    }
    /// The Tools: the collision by kind and the walls you can not see.
    void ground_tool() {
        auto self = shared_from_this();
        g_map->tools.show_tab(MapToolsPanel::Ground);
        cm::map_ground_look(cm::MapGroundLook::Kinds);
        shot("04-map-tools-ground.png", [self] {
            const cm::MapToolsView v = cm::map_tools_view();
            self->log << "tools: " << v.kinds.size() << " kinds, " << v.triangles << " triangles, " << v.wall_count << " walls\n";
            for (const cm::MapGroundRow& k : v.kinds) self->log << "  " << k.name << ": " << k.triangles << "\n";
            cm::map_ground_look(cm::MapGroundLook::Off);
            cm::map_walls(true);
            cm::map_control_click(MC::ResetView);   // they stand round the whole map
            self->shot("04-map-tools-walls.png", [self] {
                cm::map_walls(false);
                self->measure_tool();
            });
        });
    }
    /// The tape from one waypoint to the next: flown to, and a click in the middle of the view for each. Then a short way.
    void measure_tool() {
        auto self = shared_from_this();
        g_map->tools.show_tab(MapToolsPanel::Measure);
        cm::map_measure(true);
        std::vector<cm::MapPlace> two;
        for (const cm::MapPlace& p : cm::map_places())
            if (p.kind == castlemist::format::MarkerKind::Waypoint && two.size() < 2) two.push_back(p);
        for (const cm::MapPlace& p : two) {
            const bool there = cm::map_place_go(p.marker);
            click_view(0.5f, 0.5f);
            log << "measure: at " << p.name << (there ? "" : " NOT reached") << "\n";
        }
        for (const auto& [name, value] : cm::map_tools_view().measure) log << "  " << name << ": " << value << "\n";
        for (const auto& p : cm::map_tools_view().points) log << "  point " << p[0] << ", " << p[1] << ", " << p[2] << "\n";
        cm::map_measure_clear();
        after(3000, [self] {
            if (!g_map) return self->done();
            for (const auto& [x, y] : {std::pair{0.35f, 0.75f}, std::pair{0.55f, 0.55f}, std::pair{0.75f, 0.7f}}) self->click_view(x, y);
            self->shot("04-map-tools-measure.png", [self] {
                cm::map_measure(false);
                self->log << "  measured in one view: " << cm::map_tools_view().points.size() << " points left after it ended\n";
                self->paths_tool();
            });
        });
    }
    /// A wolf on a path of three points in the same view: while it is drawn, and on its way.
    void paths_tool() {
        auto self = shared_from_this();
        g_map->tools.show_tab(MapToolsPanel::Paths);
        cm::map_path_who({});
        cm::map_path_draw(true);
        for (const auto& [x, y] : {std::pair{0.4f, 0.75f}, std::pair{0.55f, 0.6f}, std::pair{0.7f, 0.72f}}) click_view(x, y);
        both_themes("04-map-tools-paths-draw", [self] {
            cm::map_path_draw(false);
            self->until([] { return !cm::map_paths_view().rows.empty() && !cm::map_paths_view().rows[0].words.starts_with("Loading"); }, 60000, [self](bool) {
                self->after(4000, [self] {
                    if (!g_map) return self->done();
                    for (const cm::MapPathRow& r : cm::map_paths_view().rows) self->log << "paths: " << r.name << ": " << r.words << "\n";
                    self->both_themes("04-map-tools-paths", [self] {
                        cm::map_paths_clear();
                        self->go_tool();
                    });
                });
            });
        });
    }
    /// Ctrl+G: the search, a place and a point flown to; then as small as the window goes.
    void go_tool() {
        auto self = shared_from_this();
        g_map->tools.find_place();
        after(500, [self] {
            const auto say = [](const std::string& why) { return why.empty() ? std::string("there") : "\"" + why + "\""; };
            self->log << "go to: three numbers " << say(g_map->tools.go("0, 0, 0")) << "; far off " << say(g_map->tools.go("9999999, 0, 0")) << "; no such place "
                      << say(g_map->tools.go("zzzz")) << "; \"way\" " << say(g_map->tools.go("way")) << ", " << g_map->tools.ui().get_places()->row_count() << " found\n";
            RECT was{}, in{};
            if (GetWindowRect(g_map->hwnd, &was) && GetClientRect(g_map->hwnd, &in))
                SetWindowPos(g_map->hwnd, nullptr, 0, 0, was.right - was.left - in.right + static_cast<int>(960 * g_map->win->window().scale_factor()), was.bottom - was.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            self->after(3000, [self, was] {
                self->shot("04-map-tools-go-narrow.png", [self, was] {
                    if (!g_map) return self->done();
                    if (was.right > was.left) SetWindowPos(g_map->hwnd, nullptr, 0, 0, was.right - was.left, was.bottom - was.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                    cm::map_place_clear();
                    g_map->tools.show(false);
                    self->follow_me();
                });
            });
        });
    }
    /// Follow me: what it says with the game that runs, a made-up one (CASTLEMIST_MUMBLE_LINK) or none.
    void follow_me() {
        auto self = shared_from_this();
        const bool was = cm::map_control_state(MC::Follow).checked;
        if (!was) cm::map_control_click(MC::Follow);
        after(3000, [self, was] {
            if (!g_map) return self->done();
            g_map->refresh();
            self->log << "follow me: " << cm::map_live().words << "\n";
            self->shot("04-map-follow.png", [self, was] {
                const auto end = [self, was] {
                    if (!was) cm::map_control_click(MC::Follow);
                    self->finish();
                };
                if (cm::map_live().other.empty()) return end();
                // The character is on another map: the row's button opens that one.
                const uint32_t before = cm::map_file_id();
                cm::map_live_open();
                self->until([before] { return cm::map_is_open() && cm::map_file_id() != before && !cm::map_status().loading; }, 240000,
                            [self, end](bool open) {
                                self->after(3000, [self, end, open] {
                                    self->log << "  its map: " << (open ? "opened" : "NOT opened") << ", " << cm::map_file_id() << "; "
                                              << cm::map_live().words << "\n";
                                    self->log.flush();
                                    end();
                                });
                            });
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
