/// @file
/// @brief The window of Tools > Mounts and more (tool_windows.h): ui/mounts.slint over the model of
///        castlemist/ui/shell_mounts.h. The 3D view is a native child laid over a placeholder before
///        every frame, as in collectibles_window.cpp.

#include "tool_windows.h"

#include "export_strip.h"
#include "drawn_side.h"
#include "shell_app.h"
#include "shell_stars.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "wiki_hook.h"

#include "mounts.h"  // generated from ui/mounts.slint, in namespace cmmounts

#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/shell_tools.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace mui = cmmounts;
using std::chrono::milliseconds;
using Tool = cm::MountTool;

constexpr UINT_PTR kSubclassId = 0x4D4F, kSyncTimer = 0x4D4F;   // 'MO'

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }
slint::Color color_of(uint32_t rgb) { return slint::Color::from_rgb_uint8(rgb >> 16 & 0xFF, rgb >> 8 & 0xFF, rgb & 0xFF); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

std::string seconds_text(float s) {
    char b[24];
    std::snprintf(b, sizeof b, "%.1f s", s);
    return b;
}

LRESULT CALLBACK mounts_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native 3D view
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, mounts_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height
bool g_mute = false;           // the tour makes no sound
int g_unheard = 0;             // but counts them

struct MountsWin {
    App& app;
    slint::ComponentHandle<mui::MountsWindow> ui = mui::MountsWindow::create();
    WikiHook<mui::Wiki> wiki;
    ExportStripFeed<mui::ExportJobRow> exports;
    std::shared_ptr<slint::VectorModel<mui::MoCell>> cells = std::make_shared<slint::VectorModel<mui::MoCell>>();
    std::shared_ptr<slint::VectorModel<mui::MoSide>> side = std::make_shared<slint::VectorModel<mui::MoSide>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, clock_timer;
    std::function<void()> on_sync;
    cm::Palette palette{};
    HWND top = nullptr;
    StarHook star{[this] { return tool ? tool->picked_thing() : std::nullopt; }, [this](int state) { ui->set_star(state); }};
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit MountsWin(App& a) : app(a) {}
    ~MountsWin() { *alive = false; }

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

    mui::MoCell cell(size_t at) {
        const Tool::Row row = tool->row(at);
        mui::MoCell c{};
        c.at = static_cast<int>(at);
        c.name = ss(row.name);
        c.faint = row.locked;
        c.number = ss(row.number);
        if (const Tool::Picture* p = tool->picture(at, drawn_side(ui, ui->global<mui::Drawn>().get_cell()))) {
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
        std::vector<mui::MoCell> made(n);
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
            mui::MoSide s{};
            s.kind = rows[i].kind;
            s.label = ss(rows[i].label);
            s.count = ss(cm::format_count(rows[i].count));
            s.current = rows[i].current;
            s.empty = rows[i].count == 0;
            s.part = rows[i].part;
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
        ui->set_picked_files(ss(p.files));
        ui->set_models(static_cast<int>(p.models));
        ui->set_model_at(static_cast<int>(p.model_at));
        ui->set_can_open(p.models > 0);
        star.refresh();
        wiki.pick(p.wiki);
    }

    void show_dyes() {
        const auto rows = std::make_shared<slint::VectorModel<mui::MoDye>>();
        for (int i = 0; i < 4; ++i) {
            const Tool::DyeSlot& s = tool->dyes()[static_cast<size_t>(i)];
            if (!s.there) continue;
            mui::MoDye d{};
            d.slot = i;
            d.name = ss(s.shows ? s.name : "Not used");
            d.swatch = color_of(s.rgb);
            d.set = s.set;
            d.shows = s.shows;
            d.picked = tool->dye_slot() == i;
            rows->push_back(d);
        }
        ui->set_dyes(rows);
        ui->set_can_dye(tool->can_dye());
        ui->set_dyed(tool->dyed());
        ui->set_dye_note(ss(tool->dye_note()));
        ui->set_dye_slot(tool->dye_slot());
        ui->set_palette_current(tool->palette_current());
    }

    void show_palette() {
        std::vector<mui::MoColor> all;
        for (const Tool::DyeCell& d : tool->palette()) all.push_back({ss(d.name), color_of(d.rgb)});
        ui->set_palette(std::make_shared<slint::VectorModel<mui::MoColor>>(std::move(all)));
    }

    void show_moves(bool all) {
        if (all) {
            std::vector<mui::MoMove> rows;
            std::string group;
            const std::vector<cm::MountMove>& moves = tool->moves();
            for (size_t i = 0; i < moves.size(); ++i) {
                if (moves[i].group != group) {
                    group = moves[i].group;
                    rows.push_back({-1, ss(group), {}, {}});
                }
                rows.push_back({static_cast<int>(i), ss(moves[i].label), ss(moves[i].clip), ss(seconds_text(moves[i].seconds))});
            }
            ui->set_moves(std::make_shared<slint::VectorModel<mui::MoMove>>(std::move(rows)));
        }
        ui->set_move(tool->move());
        ui->set_playing(tool->playing());
        show_clock();
    }

    void show_clock() {
        if (!tool || !tool->has_view()) return;
        const float at = tool->move_time(), length = tool->move_length();
        ui->set_move_place(length > 0 ? static_cast<int>(std::lround(std::clamp(at / length, 0.0f, 1.0f) * 1000)) : 0);
        ui->set_move_time(ss(length > 0 ? seconds_text(at) : ""));
    }

    void show_view() {
        ui->set_view_there(tool->has_view());
        ui->set_view_text(ss(tool->view_text()));
        ui->set_view_note(ss(tool->view_note()));
        ui->set_can_ride(tool->can_ride());
        ui->set_rider(tool->rider());
        ui->set_rider_note(ss(tool->rider_note()));
        ui->set_can_save(tool->can_save() && !tool->saving());
        ui->set_has_sound(tool->has_sounds());
        ui->set_sound(tool->sound());
        ui->set_volume(static_cast<float>(tool->volume()) / 100.0f);
        const auto thing = tool->picked_thing();
        ui->set_is_finisher(thing && thing->kind == cm::favorite::kFinisher);
        sync();
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Side) show_side();
        if (c & Tool::Rows) {
            ui->set_count(static_cast<int>(tool->row_count()));
            fill_cells();
        }
        if (c & (Tool::Rows | Tool::Status)) ui->set_empty_text(ss(tool->empty_text()));
        if (c & (Tool::Rows | Tool::Detail)) show_detail();
        if (c & Tool::Palette) show_palette();
        if (c & (Tool::Dyes | Tool::Palette)) show_dyes();
        if (c & Tool::Moves) show_moves((c & Tool::View) != 0);   // the list is another one with another model
        if (c & (Tool::View | Tool::Detail | Tool::Status)) show_view();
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
        tool->view_placed();
    }

    /// The choosers run messages: the window may be gone when they come back.
    void save(bool fbx) {
        if (!tool || !tool->can_save() || tool->saving()) return;
        const std::weak_ptr<bool> here = alive;
        const std::wstring name = to_wide(tool->save_name());
        const std::optional<std::wstring> path =
            fbx ? cm::pick_folder(top, L"Pick a folder. The export makes one of its own in it.")
                : cm::pick_save_file(top, L"Export the model", L"glTF Binary (*.glb)\0*.glb\0All files\0*.*\0", L"glb", name + L".glb");
        if (path && here.lock() && tool) tool->save(fbx, to_utf8(*path));
    }

    void wire() {
        wiki.join(ui->global<mui::Wiki>());
        exports.start(ui, castlemist::ui::ExportOwner::Mounts);
        ui->set_cells(cells);
        ui->set_side(side);
        const auto riders = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const std::string& r : Tool::rider_choices()) riders->push_back(ss(r));
        ui->set_riders(riders);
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
        ui->on_view_reset([this] {
            act([](Tool& t) {
                t.reset_view();
            });
        });
        ui->on_dye_slot_picked([this](int i) { act([i](Tool& t) { t.open_dye_slot(i); }); });
        ui->on_dye_picked([this](int i) { act([i](Tool& t) { t.pick_dye(i); }); });
        ui->on_dye_filter_edited([this](slint::SharedString text) { act([text = str(text)](Tool& t) { t.set_dye_filter(text); }); });
        ui->on_own_dyes([this] { act([](Tool& t) { t.own_dyes(); }); });
        ui->on_rider_picked([this](int who) { act([who](Tool& t) { t.set_rider(who); }); });
        ui->on_move_picked([this](int at) { act([at](Tool& t) { t.pick_move(at); }); });
        ui->on_play_toggled([this] { act([](Tool& t) { t.set_playing(!t.playing()); }); });
        ui->on_move_sought([this](int place) {
            act([this, place](Tool& t) {
                t.seek(static_cast<float>(place) / 1000 * t.move_length());
                show_clock();
            });
        });
        ui->on_sound_toggled([this] { act([](Tool& t) { t.set_sound(!t.sound()); }); });
        ui->on_volume_changed([this](float v) { act([v](Tool& t) { t.set_volume(static_cast<int>(v * 100.0f + 0.5f)); }); });
        ui->on_open_model([this] { act([](Tool& t) { t.open_model(); }); });
        ui->on_play_finisher([this] {
            act([](Tool& t) {
                if (const auto thing = t.picked_thing(); thing && thing->kind == cm::favorite::kFinisher) play_finisher(cm::favorite_number(thing->id));
            });
        });
        ui->on_save_glb([this] { act([this](Tool&) { save(false); }); });
        ui->on_save_fbx([this] { act([this](Tool&) { save(true); }); });
        ui->global<mui::Theme>().on_rescaled([this] { act([this](Tool&) { fill_cells(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_mounts_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        if (g_mute)
            host.sounds = [sounds = host.sounds] {
                auto env = sounds();
                env.play = [](castlemist::snd::Pcm&&) { ++g_unheard; };
                return env;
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
            if (g_place) place_mounts_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            SetWindowSubclass(top, mounts_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
            SetTimer(top, kSyncTimer, notifier ? 100 : 16, nullptr);
            tool->attach(top);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
        clock_timer.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
            if (tool && tool->playing()) show_clock();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &clock_timer}) t->stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            SetWindowSubclass(top, mounts_proc, kSubclassId, 0);
        }
        tool.reset();   // the native view goes before its window
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<MountsWin> g_mounts;

} // namespace

void install_mounts_window(App& app) { g_app_shell = &app; }

void open_mounts_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_mounts) {
        g_mounts = std::make_unique<MountsWin>(*g_app_shell);
        if (g_place) place_mounts_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_mounts->open();
    } else if (g_mounts->top) {
        raise_tool_window(g_mounts->top);
    }
}

void close_mounts_window() {
    if (!g_mounts) return;
    const std::unique_ptr<MountsWin> gone = std::move(g_mounts);
    gone->close();
}

void mute_mounts() {
    g_mute = true;
    cm::mounts_of_this_run();
}
int mount_sounds() { return g_unheard; }

HWND mounts_top() { return g_mounts ? g_mounts->top : nullptr; }
cm::MountTool* mount_tool() { return g_mounts ? g_mounts->tool.get() : nullptr; }

void place_mounts_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_mounts) return;
    g_mounts->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_mounts->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void mounts_search_box(const std::string& text) {
    if (!g_mounts) return;
    g_mounts->ui->set_search_text(ss(text));
    g_mounts->tool->search(text);
    g_mounts->ui->invoke_to_top();
}

void scroll_mounts(int px) {
    if (g_mounts) g_mounts->ui->invoke_scroll_moves(static_cast<float>(px));
}

} // namespace castlemist::shell
