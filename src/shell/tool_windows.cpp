/// @file
/// @brief The shell's own tool windows (tool_windows.h): four Slint windows
///        (ui/tools.slint) and the glue between them and their controllers.
///
/// Each window is a Slint top-level window owned by the shell's. Like the shell
/// it clips its children and is made opaque, because it hosts a native child: the
/// 3D preview (castlemist::ui::ModelSurface) or the key field, kept over a
/// placeholder of the Slint layout before every frame. Slint draws nothing over
/// such a child, so the choice lists are native popup menus.
///
/// A Slint callback never runs a controller directly: it posts the action to the
/// next turn of the event loop. The action may rebuild the model of the list that
/// was clicked, open a system dialog with a loop of its own, or close the window.

#include "closet_panel.h"
#include "export_strip.h"
#include "move_pad_feed.h"
#include "dyes_window.h"
#include "photo_window.h"
#include "pose_window.h"
#include "print_window.h"
#include "simple_obj_window.h"
#include "tool_windows.h"

#include "drawn_side.h"

#include "shell_app.h"
#include "shell_model_facts.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"
#include "tools.h"  // generated from ui/tools.slint, in namespace cmtools

#include "castlemist/ripper/move_data.h"
#include "castlemist/render/character_rig.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/char_closet.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/char_export.h"
#include "castlemist/ui/char_face_code.h"
#include "castlemist/ui/char_npc_look.h"
#include "castlemist/ui/char_poses.h"
#include "castlemist/ui/char_wardrobe_link.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/owner_listeners.h"
#include "castlemist/ui/shell_armor.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_whats_new.h"
#include "shell_swap.h"

#include <filesystem>
#include <algorithm>
#include <commctrl.h>
#include <commdlg.h>

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <cctype>
#include <charconv>
#include <map>

namespace castlemist::shell {
namespace ce = castlemist::ui::char_editor;
namespace {

using std::chrono::milliseconds;
using castlemist::ui::CharacterView;
using castlemist::ui::ModelSurface;
namespace anchor = castlemist::ui::anchor;

constexpr UINT_PTR kToolSubclassId = 0x5454;  // 'TT'
constexpr UINT_PTR kToolSyncTimer = 0x5453;   // 'TS'

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}

// A click on the Slint part while a native child (the preview, the key field) has the
// keyboard focus: Windows leaves the focus where it is, so take it back.
// The timer places the native children too: a Win32 one, because Slint's timers and frames
// stop while a classic dialog (File > Open, the colour picker) runs its own message loop.
LRESULT CALLBACK tool_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kToolSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, tool_proc, id);
        break;
    default:
        break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

template <class W>
void apply_theme(const slint::ComponentHandle<W>& ui, const cm::Palette& p) {
    const auto& t = ui->template global<cmtools::Theme>();
    t.set_dark(p.dark);
    t.set_bg(rgb(p.bg));
    t.set_panel(rgb(p.panel));
    t.set_raised(rgb(p.card));
    t.set_hairline(rgb(p.border));
    t.set_text(rgb(p.text));
    t.set_muted(rgb(p.subtle));
    t.set_accent(rgb(p.accent));
    t.set_icons(ss(icon_font_family()));
}

// What every tool window does with its Slint window: show it, and once it has its
// HWND make it a window that can host native children, owned by the shell's.
struct Frame {
    HWND top = nullptr;
    slint::Timer start, theme;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::function<void()> on_ready;     ///< the HWND exists
    std::function<void()> on_sync;      ///< before every frame: place the native children
    std::function<void()> on_theme;     ///< the palette changed (View > Theme)
    cm::Palette palette{};
    bool notifier = false;
    int frames = 0;                     ///< frames Slint has drawn (GPU renderers only)

    /// Runs @p fn on the next turn of the event loop, unless the window is gone by then.
    void later(std::function<void()> fn) {
        slint::invoke_from_event_loop([weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock()) fn();
        });
    }

    template <class W>
    void open(slint::ComponentHandle<W>& ui, HWND owner) {
        palette = cm::palette();
        apply_theme(ui, palette);
        const auto error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            if (state == slint::RenderingState::BeforeRendering && on_sync) on_sync();
            if (state == slint::RenderingState::AfterRendering) ++frames;
        });
        notifier = !error.has_value();
        ui->show();
        // Slint's window has its HWND once the event loop has created it.
        start.start(slint::TimerMode::Repeated, milliseconds(10), [this, &ui, owner] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            start.stop();
            top = h;
            SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (owner && owner != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            dress_tool_window(top, owner);   // over the browser, and whole on a small or scaled screen
            SetWindowSubclass(top, tool_proc, kToolSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
            // The software renderer has no rendering notifier, so this timer is all that
            // follows the placeholders there; with one it only covers a stopped frame loop.
            if (on_sync) SetTimer(top, kToolSyncTimer, notifier ? 100 : 16, nullptr);
            // View > Theme changes the palette under the open window.
            theme.start(slint::TimerMode::Repeated, milliseconds(500), [this, &ui] {
                const cm::Palette p = cm::palette();
                if (p.bg == palette.bg && p.text == palette.text && p.accent == palette.accent && p.dark == palette.dark) return;
                palette = p;
                apply_theme(ui, p);
                cm::apply_titlebar(top);
                if (on_theme) on_theme();
            });
            if (on_ready) on_ready();
        });
    }

    void stop() {
        *alive = false;
        start.stop();
        theme.stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kToolSyncTimer);
            SetWindowSubclass(top, tool_proc, kToolSubclassId, 0);   // on_sync goes with this Frame
        }
    }

    RECT rect(float scale, float x, float y, float w, float h) const {
        RECT r;
        r.left = static_cast<LONG>(std::lround(x * scale));
        r.top = static_cast<LONG>(std::lround(y * scale));
        r.right = static_cast<LONG>(std::lround((x + w) * scale));
        r.bottom = static_cast<LONG>(std::lround((y + h) * scale));
        return r;
    }
};

HWND root_of(HWND owner) { return owner ? GetAncestor(owner, GA_ROOT) : nullptr; }

void bring_up(HWND top) {
    if (!top) return;
    if (IsIconic(top)) ShowWindow(top, SW_RESTORE);
    SetForegroundWindow(top);
}

// A table's rows, made when the list asks for them (it asks only for those on show).
class Rows : public slint::Model<cmtools::TableRow> {
public:
    std::function<size_t()> count;
    std::function<cmtools::TableRow(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<cmtools::TableRow> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { notify_reset(); }
};

// The wardrobe's rows, made the same way; a row is made again when its icon comes in.
class SkinRows : public slint::Model<cmtools::SkinRow> {
public:
    std::function<size_t()> count;
    std::function<cmtools::SkinRow(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<cmtools::SkinRow> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) notify_row_changed(i);
    }
};

cmtools::TableRow table_row(std::initializer_list<std::string> cells, bool dim = false, const std::vector<uint32_t>& dots = {}) {
    std::vector<slint::SharedString> c;
    for (const std::string& s : cells) c.push_back(ss(s));
    std::vector<slint::Color> d;
    for (uint32_t v : dots) d.push_back(rgb(v));
    cmtools::TableRow r{};   // Slint's structs leave a bool or a number unset without the {}
    r.cells = std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(c));
    r.dots = std::make_shared<slint::VectorModel<slint::Color>>(std::move(d));
    r.dim = dim;
    return r;
}

// Puts a list's view at an offset its ListView may not accept yet (App::set_list_scroll:
// until the new rows are laid out the offset is clamped to the old rows' range, so an
// offset found at one of those bounds is set again for a few frames).
struct ScrollSetter {
    slint::Timer timer;
    std::function<float()> get, visible;
    std::function<void(float)> set;
    float target = 0, old_bottom = 0;
    int ticks = 0;

    /// Where the view stands: an offset set and not yet taken is where it stands.
    anchor::View view() const {
        anchor::View v;
        v.scroll = static_cast<int64_t>(std::lround(-(timer.running() ? target : get())));
        v.row_h = static_cast<int>(kRowHeight);
        v.viewport_h = static_cast<int>(visible());
        return v;
    }
    /// Brings a row on show, with some rows above it.
    void show(int row, size_t old_rows) { apply(std::max(0.0f, static_cast<float>(row) * kRowHeight - visible() / 3), old_rows); }
    void apply(float scroll, size_t old_rows) {
        target = -scroll;
        old_bottom = -std::max(0.0f, old_rows * kRowHeight - visible());
        ticks = 0;
        set(target);
        timer.start(slint::TimerMode::Repeated, milliseconds(16), [this] {
            const float now = get();
            const bool stale_clamp = now != target && (std::abs(now) < 0.5f || std::abs(now - old_bottom) < 0.5f);
            if (++ticks > 12 || (now != target && !stale_clamp)) timer.stop();
            else if (stale_clamp) set(target);
        });
    }
};

void sync_surface(ModelSurface* s, const Frame& f, float scale, float x, float y, float w, float h) {
    if (!s || !f.top) return;
    const RECT r = f.rect(scale, x, y, w, h);
    if (IsIconic(f.top) || r.right - r.left < 8 || r.bottom - r.top < 8) return s->hide();
    s->place(r);
}

template <class W>
void refresh_view(const slint::ComponentHandle<W>& ui, ModelSurface* s) {
    ui->set_view_mode(s ? static_cast<int>(s->mode()) : 0);
    ui->set_shader_ok(s && s->shader_available());
    ui->set_view_grid(s && s->grid());
    ui->set_view_skeleton(s && s->skeleton());
    ui->set_has_skeleton(s && s->has_skeleton());
    ui->set_has_model(s && s->has_model());
}

// The preview toolbar's four callbacks, the same for both windows.
template <class W>
void wire_view(const slint::ComponentHandle<W>& ui, std::function<ModelSurface*()> surface) {
    // A callback that held the window would keep it, and its picture on the graphics card, after it closed.
    const auto refresh = [weak = slint::ComponentWeakHandle<W>(ui), surface] {
        if (const auto ui = weak.lock()) refresh_view(*ui, surface());
    };
    ui->on_view_mode_picked([surface, refresh](int m) {
        if (ModelSurface* s = surface(); s && m >= 0 && m <= 3) s->set_mode(static_cast<ModelSurface::Mode>(m));
        refresh();
    });
    ui->on_view_grid_toggled([surface, refresh] {
        if (ModelSurface* s = surface()) s->set_grid(!s->grid());
        refresh();
    });
    ui->on_view_skeleton_toggled([surface, refresh] {
        if (ModelSurface* s = surface()) s->set_skeleton(!s->skeleton());
        refresh();
    });
    ui->on_view_reset([surface] {
        if (ModelSurface* s = surface()) s->reset_view();
    });
}

// A camera button of a character window: remembered, and from now on the choice is the user's.
bool g_face_shown = false;
CharacterView::Camera camera_picked(int button) {
    const auto camera = static_cast<CharacterView::Camera>(std::clamp(button, 0, 2));
    CharacterView::save_camera(camera);
    return camera;
}
// Whether the face sliders are opened for the first time: the camera then goes to the face by
// itself, once in a run of the program.
bool first_look_at_a_face() { return !std::exchange(g_face_shown, true); }

// A native popup menu of @p items at (@p x, @p y) of the window's Slint coordinates;
// the row picked, or -1.
int pick_from_menu(HWND top, float scale, float x, float y, const std::vector<std::string>& items, int current) {
    if (!top || items.empty()) return -1;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < items.size(); ++i)
        AppendMenuW(menu, MF_STRING | (static_cast<int>(i) == current ? MF_CHECKED : 0), i + 1, to_wide(items[i]).c_str());
    POINT p{static_cast<LONG>(std::lround(x * scale)), static_cast<LONG>(std::lround(y * scale))};
    ClientToScreen(top, &p);
    SetForegroundWindow(top);
    const BOOL id = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, p.x, p.y, top, nullptr);
    DestroyMenu(menu);
    return static_cast<int>(id) - 1;
}

// ---- the sounds of a character's moves (SoundRow in ui/viewer.slint): the main window's switches ----

template <class Ui>
void show_sounds(Ui& ui, const std::string& note) {
    const cm::ModelSoundState s = cm::sound_switches();
    ui.set_sounds_on(s.on);
    ui.set_sound_volume(s.volume);
    ui.set_sound_ground(ss(cm::sound_ground_labels()[static_cast<size_t>(std::max(0, cm::sound_ground_row(s.ground)))]));
    ui.set_sound_note(ss(note));
}

/// @p w has a `ui`, a `frame`, a `tool` and follow_sounds().
template <class Win>
void wire_sounds(Win& w) {
    w.ui->on_sounds_toggled([&w] {
        w.frame.later([&w] {
            cm::set_model_sounds(!cm::sound_switches().on);
            if (w.tool) w.follow_sounds();
        });
    });
    w.ui->on_sound_volume_moved([&w](int volume) {
        cm::set_model_sound_volume(volume);
        if (w.tool) w.follow_sounds();
    });
    w.ui->on_sound_ground_open([&w](float x, float y) {
        w.frame.later([&w, x, y] {
            const std::weak_ptr<bool> there = w.frame.alive;   // the menu runs a loop of its own
            const int row = pick_from_menu(w.frame.top, w.ui->window().scale_factor(), x, y, cm::sound_ground_labels(),
                                           cm::sound_ground_row(cm::sound_switches().ground));
            if (row >= 0) cm::set_model_sound_ground(castlemist::extract::character_grounds()[static_cast<size_t>(row)].first);
            if (!there.expired() && w.tool) w.follow_sounds();
        });
    });
}

/// The export buttons (ExportButtons in ui/tools.slint) and the line of the exports that run, for a window with a
/// character: the choosers, then CharacterExporter. @p w has a `ui`, a `frame` and `exports`. @p files: its exporter,
/// null when it is gone; it is asked again after each chooser, which runs a loop of its own.
template <class Win>
void wire_exports(Win& w, castlemist::ui::ExportOwner owner, std::function<castlemist::ui::CharacterExporter*()> files) {
    using Exporter = castlemist::ui::CharacterExporter;
    w.exports.start(w.ui, owner);
    w.ui->on_combine_toggled([&w, files](bool on) {
        if (Exporter* const e = files()) e->set_combine(on);
        w.ui->set_combine(on);
    });
    // Why not comes first, then the chooser, then the export.
    const auto to = [&w, files](std::function<std::optional<std::wstring>(HWND, const Exporter&)> choose, void (Exporter::*save)(const std::wstring&)) {
        return [&w, files, choose, save] {
            w.frame.later([&w, files, choose, save] {
                const Exporter* const e = files();
                if (!e) return;
                if (const std::string why = e->blocker(); !why.empty()) return w.ui->set_status(ss(why));
                const auto target = choose(w.frame.top, *e);
                if (Exporter* const still = files(); still && target) (still->*save)(*target);
            });
        };
    };
    w.ui->on_save_manifest([&w, files] {
        w.frame.later([&w, files] {
            Exporter* const e = files();
            if (!e) return;
            if (e->file_name().empty()) return e->save_manifest({});   // nobody there: it says so, and writes nothing
            const auto path = cm::pick_save_file(w.frame.top, L"Save character manifest", L"Character manifest (*.json)\0*.json\0All files\0*.*\0",
                                                 L"json", e->file_name() + L".json");
            if (Exporter* const still = files(); still && path) still->save_manifest(*path);
        });
    });
    w.ui->on_export_pieces(to([](HWND top, const Exporter&) { return cm::pick_folder(top, L"Export the character's pieces (.glb) into:"); },
                              &Exporter::export_pieces));
    w.ui->on_export_character(to(
        [](HWND top, const Exporter& e) {
            return e.combine() ? cm::pick_save_file(top, L"Export the whole character as one rigged .glb",
                                                    L"glTF binary (*.glb)\0*.glb\0All files\0*.*\0", L"glb", e.file_name() + L".glb")
                               : cm::pick_folder(top, L"Export the body and each piece (.glb, one skeleton) into:");
        },
        &Exporter::export_character));
    w.ui->on_export_vrchat(to([](HWND top, const Exporter&) { return cm::pick_folder(top, L"Export the VRChat avatar (.fbx + .glb + setup notes) into:"); },
                              &Exporter::export_vrchat));
    w.ui->on_export_unity([&w, files] {
        w.frame.later([&w, files] {
            Exporter* const e = files();
            if (!e) return;
            if (const std::string why = e->blocker(); !why.empty()) return w.ui->set_status(ss(why));
            e->export_unity(w.frame.top);
        });
    });
}

std::string seconds_text(float s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f s", static_cast<double>(s));
    return b;
}

slint::Image to_image(const ce::WardrobeIcon& icon) {
    if (icon.width <= 0) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> px(static_cast<uint32_t>(icon.width), static_cast<uint32_t>(icon.height));
    std::memcpy(px.begin(), icon.rgba.data(), icon.rgba.size());
    return slint::Image(px);
}

const char kRipperEmblem = 0, kCreatorEmblem = 0;   // their addresses: whose emblem the Guild emblem window makes

// ============================================================ NPC catalogue ==

/// What a window was asked to show before it was ready: a favorite's kind and id.
using AskedFavorite = std::optional<std::pair<std::string, int64_t>>;

struct NpcWin {
    slint::ComponentHandle<cmtools::NpcWindow> ui = cmtools::NpcWindow::create();
    castlemist::shell::WikiHook<cmtools::Wiki> wiki;
    castlemist::shell::StarJoin<cmtools::Star> star;
    AskedFavorite asked;
    Frame frame;
    castlemist::shell::ExportStripFeed<cmtools::ExportJobRow> exports;
    std::unique_ptr<cm::NpcTool> tool;
    std::shared_ptr<Rows> groups = std::make_shared<Rows>(), npcs = std::make_shared<Rows>(), clips = std::make_shared<Rows>(),
                          uses = std::make_shared<Rows>(), lines = std::make_shared<Rows>(), about = std::make_shared<Rows>();
    std::shared_ptr<SkinRows> skills = std::make_shared<SkinRows>();
    ScrollSetter group_scroll, npc_scroll;
    size_t group_rows = 0, npc_rows = 0;
    uint32_t details_of = 0;            ///< the NPC the uses and lines are of
    bool search_shows_lines = false;    ///< the search changed: a line it finds is brought on show, once
    DWORD last_click = 0;               ///< a double click counts as one
    int last_row = -1;

    // A use or a line was clicked (a double click sends more than one): true for the first.
    bool first_click(int row) {
        const DWORD now = GetTickCount();
        const bool first = row != last_row || now - last_click > GetDoubleClickTime();
        last_click = now;
        last_row = row;
        return first;
    }

    void changed(unsigned c) {
        using T = cm::NpcTool;
        if (c & T::Groups) {
            groups->reset();
            ui->set_group(tool->group());
            group_scroll.apply(static_cast<float>(tool->scroll(T::Creatures)), group_rows);
            group_rows = tool->groups().size();
            ui->set_families(tool->families_shown());
        }
        if (c & T::Npcs) {
            npcs->reset();
            ui->set_group(tool->group());   // the tool may have moved the creature too
            ui->set_npc(tool->npc());
            npc_scroll.apply(static_cast<float>(tool->scroll(T::Npcs_)), npc_rows);
            npc_rows = tool->npc_count();
            ui->set_has_npc(tool->current() != nullptr);
            ui->set_wear_why(ss(tool->wear_blocker()));
            wiki.pick(tool->wiki());
            star.refresh();
        }
        if (c & (T::Uses | T::Lines | T::About | T::Skills)) {
            if (const uint32_t id = tool->preview_id(); id != details_of) {
                details_of = id;
                ui->set_use(-1);
                ui->set_line(-1);
                ui->set_about_scroll_y(0);
                ui->set_skills_scroll_y(0);
                ui->set_uses_scroll_y(0);
                ui->set_lines_scroll_y(0);
            }
        }
        if (c & T::About) about->reset();
        if (c & T::Skills) {
            skills->reset();
            ui->set_skills_count(static_cast<int>(tool->skills().size()));
        }
        if (c & (T::Skills | T::Status)) ui->set_skills_note(ss(tool->skills_note()));
        if (c & T::Uses) uses->reset();
        if (c & T::Lines) {
            lines->reset();
            if (tool->line() >= 0) ui->set_line(tool->line());
            ui->set_lines_count(static_cast<int>(tool->lines().size()));
            ui->set_lines_note(ss(tool->lines_note()));
            if (search_shows_lines && tool->found_by_line()) {
                search_shows_lines = false;
                ui->set_tab(4);
            }
        }
        if (c & T::Clips) {
            clips->reset();
            ui->set_current_clip(tool->clip());
        }
        if (c & T::Status) {
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy());
            ui->set_whole_body(tool->whole_body());
            ui->set_named_only(tool->named_only());
            ui->set_has_skills(tool->has_skills());
            ui->set_has_body(tool->has_model());
            ui->set_rank_name(tool->rank() < 0 ? "" : castlemist::npc::rank_name(static_cast<castlemist::npc::Rank>(tool->rank())));
            ui->set_reading(tool->reading());
            const std::vector<std::string>& languages = tool->languages();
            ui->set_has_languages(!languages.empty());
            ui->set_language_name(ss(languages.empty() ? std::string() : languages[static_cast<size_t>(tool->language())]));
            ui->set_lines_note(ss(tool->lines_note()));
        }
        if (c & T::Preview) {
            ui->set_preview_busy(tool->preview_busy());
            ui->set_preview_note(ss(tool->preview_note()));
            refresh_view(ui, tool->surface());
        }
    }

    void rescaled() {
        if (!tool) return;
        tool->set_icon_side(drawn_side(ui, ui->global<cmtools::Drawn>().get_skin()));
        skills->reset();
    }

    void ready() {
        tool = std::make_unique<cm::NpcTool>(frame.top);
        rescaled();
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_skill_icon = [this](int row) { skills->changed(static_cast<size_t>(row)); };
        tool->show_skill = [](uint32_t skill) { show_skill_link(skill); };
        tool->play_skill = play_creature_skill;
        tool->set_by_family(true);
        tool->on_shown = [this](int row) {
            if (tool->typed().empty()) ui->set_filter_text({});
            npc_scroll.show(row, npc_rows);
        };
        tool->view_of = [this](cm::NpcTool::List l) { return l == cm::NpcTool::Creatures ? group_scroll.view() : npc_scroll.view(); };
        changed(~0u);
        ui->invoke_focus_filter();
        tool->start();
        if (asked) tool->show_favorite(asked->first, asked->second);
        asked.reset();
    }

    void sync() {
        if (!tool) return;
        sync_surface(tool->surface(), frame, ui->window().scale_factor(), ui->get_host_x(), ui->get_host_y(), ui->get_host_w(),
                     ui->get_host_h());
    }

    void wire() {
        star.join(ui->global<cmtools::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        exports.start(ui, castlemist::ui::ExportOwner::Npc);
        wiki.join(ui->global<cmtools::Wiki>());
        groups->count = [this] { return tool ? tool->groups().size() : size_t(0); };
        groups->make = [this](size_t i) {
            const cm::NpcTool::GroupRow& g = tool->groups()[i];
            return table_row({g.label, std::to_string(g.npcs)});
        };
        npcs->count = [this] { return tool ? tool->npc_count() : size_t(0); };
        npcs->make = [this](size_t i) {
            const cm::NpcTool::NpcRow n = tool->npc_row(static_cast<int>(i));
            const auto count = [](int v) { return v ? std::to_string(v) : std::string(); };
            return table_row({n.name.empty() ? "No name" : n.name, n.rank, n.family, count(n.skills), count(n.lines), std::to_string(n.id)}, !n.named);
        };
        about->count = [this] { return tool ? tool->about().size() : size_t(0); };
        about->make = [this](size_t i) {
            const cm::NpcTool::AboutRow& a = tool->about()[i];
            return table_row({a.what, a.value}, a.unsure);
        };
        skills->count = [this] { return tool ? tool->skills().size() : size_t(0); };
        skills->make = [this](size_t i) {
            const cm::NpcTool::SkillRow& s = tool->skills()[i];
            cmtools::SkinRow r{};
            r.name = ss(s.name);
            r.detail = ss(s.detail);
            r.dim = !s.named;
            if (const ce::WardrobeIcon* icon = tool->skill_icon(static_cast<int>(i))) r.picture = to_image(*icon);
            return r;
        };
        uses->count = [this] { return tool ? tool->uses().size() : size_t(0); };
        uses->make = [this](size_t i) {
            const cm::NpcTool::UseRow& u = tool->uses()[i];
            return table_row({u.what, u.note, u.file ? std::to_string(u.file) : std::string()}, !u.file);
        };
        lines->count = [this] { return tool ? tool->lines().size() : size_t(0); };
        lines->make = [this](size_t i) {
            const cm::NpcTool::LineRow& l = tool->lines()[i];
            const std::string sound = static_cast<int>(i) == tool->line() ? "Playing" : l.checked ? cm::pack_voice_action(l.state) : "\xE2\x80\xA6";
            return table_row({sound, l.text, l.scene ? "Scene " + std::to_string(l.scene) : std::string("This NPC")}, !l.open);
        };
        clips->count = [this] { return tool ? tool->clips().size() : size_t(0); };
        clips->make = [this](size_t i) {
            const cm::NpcTool::ClipRow& c = tool->clips()[i];
            return table_row({c.name, c.group, seconds_text(c.seconds)});
        };
        ui->set_groups(groups);
        ui->set_npcs(npcs);
        ui->set_clips(clips);
        ui->set_uses(uses);
        ui->set_lines(lines);
        ui->set_about(about);
        ui->set_skills(skills);
        group_scroll.get = [this] { return ui->get_groups_scroll_y(); };
        group_scroll.set = [this](float y) { ui->set_groups_scroll_y(y); };
        group_scroll.visible = [this] { return ui->get_groups_visible_height(); };
        npc_scroll.get = [this] { return ui->get_npcs_scroll_y(); };
        npc_scroll.set = [this](float y) { ui->set_npcs_scroll_y(y); };
        npc_scroll.visible = [this] { return ui->get_npcs_visible_height(); };

        ui->on_filter_edited([this](slint::SharedString t) {
            frame.later([this, text = str(t)] {
                if (!tool) return;
                search_shows_lines = !text.empty();
                tool->set_filter(text);
            });
        });
        ui->on_named_only_toggled([this](bool on) {
            frame.later([this, on] {
                if (tool) tool->set_named_only(on);
            });
        });
        ui->on_has_skills_toggled([this](bool on) {
            frame.later([this, on] {
                if (tool) tool->set_has_skills(on);
            });
        });
        ui->on_has_body_toggled([this](bool on) {
            frame.later([this, on] {
                if (tool) tool->set_has_model(on);
            });
        });
        ui->on_families_picked([this](bool on) {
            frame.later([this, on] {
                if (tool) tool->set_by_family(on);
            });
        });
        ui->on_rank_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                std::vector<std::string> ranks{"Any rank"};
                for (int r = 0; r < castlemist::npc::kRanks; ++r) ranks.push_back(castlemist::npc::rank_name(static_cast<castlemist::npc::Rank>(r)));
                const int pick = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, ranks, tool->rank() + 1);
                if (pick >= 0 && tool) tool->set_rank(pick - 1);
            });
        });
        ui->on_skill_picked([this](int row) {
            frame.later([this, row] {
                if (tool) tool->open_skill(row);
            });
        });
        ui->on_watch_fight([this] {
            frame.later([this] {
                if (tool) tool->watch_fight();
            });
        });
        ui->on_language_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (tool) tool->set_language(pick_from_menu(frame.top, ui->window().scale_factor(), x, y, tool->languages(), tool->language()));
            });
        });
        ui->on_use_picked([this](int row) {
            frame.later([this, row] {
                if (tool && first_click(row)) tool->open_use(row);
            });
        });
        ui->on_line_picked([this](int row) {
            frame.later([this, row] {
                if (tool && first_click(row)) tool->play_line(row);
            });
        });
        ui->on_group_picked([this](int row) {
            frame.later([this, row] {
                if (tool) tool->select_group(row);
            });
        });
        ui->on_npc_picked([this](int row, bool now) {
            frame.later([this, row, now] {
                if (tool) tool->select_npc(row, now);
            });
        });
        ui->on_clip_picked([this](int row) {
            frame.later([this, row] {
                if (tool) tool->play_clip(row);
            });
        });
        ui->on_clips_toggled([](bool) {});   // the list shows or hides in the window itself
        ui->on_open_model([this] {
            frame.later([this] {
                if (tool) tool->open_model();
            });
        });
        ui->on_wear_look([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                const int what = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, {"Clothes only", "Whole look"}, -1);
                if (what >= 0 && tool) tool->wear(what == 1);
            });
        });
        ui->on_whole_body_toggled([this](bool on) {
            frame.later([this, on] {
                if (tool) tool->set_whole_body(on);
            });
        });
        ui->on_export_npc([this] {
            frame.later([this] {
                if (!tool) return;
                if (const std::string why = tool->export_blocker(); !why.empty()) {
                    ui->set_status(ss(why));
                    return;
                }
                if (auto folder = cm::pick_folder(frame.top, L"Export the NPC (body.glb, weapons, manifest.json) into:"))
                    tool->export_to(*folder);
            });
        });
        ui->on_export_unity([this] {
            frame.later([this] {
                if (tool) tool->export_unity(frame.top);
            });
        });
        ui->on_fetch_names([this] {
            frame.later([this] {
                if (tool) tool->fetch_names();
            });
        });
        wire_view(ui, [this]() -> ModelSurface* { return tool ? tool->surface() : nullptr; });
    }
};

std::unique_ptr<NpcWin> g_npc;

void close_npc() {
    if (!g_npc) return;
    g_npc->frame.stop();
    g_npc->tool.reset();   // the preview's window and swap chain go before their parent
    g_npc->ui->hide();
    g_npc.reset();
}

// =============================================================== Armor sets ==

struct ArmorWin {
    slint::ComponentHandle<cmtools::ArmorSetsWindow> ui = cmtools::ArmorSetsWindow::create();
    castlemist::shell::StarJoin<cmtools::Star> star;
    AskedFavorite asked;
    Frame frame;
    castlemist::shell::ExportStripFeed<cmtools::ExportJobRow> exports;
    std::unique_ptr<cm::ArmorTool> tool;
    std::shared_ptr<Rows> sets = std::make_shared<Rows>();
    std::shared_ptr<slint::VectorModel<cmtools::ArmorPieceRow>> pieces = std::make_shared<slint::VectorModel<cmtools::ArmorPieceRow>>();
    std::shared_ptr<slint::VectorModel<cmtools::ArmorDye>> dyes = std::make_shared<slint::VectorModel<cmtools::ArmorDye>>();
    std::shared_ptr<slint::VectorModel<cmtools::PaletteCell>> palette = std::make_shared<slint::VectorModel<cmtools::PaletteCell>>();
    ScrollSetter set_scroll;
    size_t set_rows = 0;

    // Writes over the rows there are, so a click keeps its row and its hover.
    template <class Row>
    static void put(slint::VectorModel<Row>& model, size_t i, const Row& row) {
        if (i < model.row_count()) model.set_row_data(i, row);
        else model.push_back(row);
    }

    void fill_page() {
        star.refresh();
        ui->set_has_set(tool->current() != nullptr);
        ui->set_set_title(ss(tool->title()));
        ui->set_race_name(ss(cm::ArmorTool::races()[static_cast<size_t>(tool->race())]));
        ui->set_female(tool->female());
        const std::vector<std::string> types = tool->body_types();
        ui->set_has_body_types(types.size() > 1);
        ui->set_body_type_name(tool->body_type() == 0 ? slint::SharedString("Body type") : ss(types[static_cast<size_t>(tool->body_type())]));
        for (size_t i = 0; i < tool->pieces().size(); ++i) {
            const cm::ArmorTool::PieceRow& p = tool->pieces()[i];
            cmtools::ArmorPieceRow r{};
            r.slot = ss(p.slot);
            r.name = ss(p.name);
            r.note = ss(p.note);
            r.in_set = p.in_set;
            r.fits = p.fits;
            r.on = p.on;
            r.more = p.options > 1;
            if (const ce::WardrobeIcon* icon = tool->piece_icon(static_cast<int>(i))) r.picture = to_image(*icon);
            put(*pieces, i, r);
        }
    }

    void fill_dyes() {
        for (size_t i = 0; i < tool->dyes().size(); ++i) {
            const cm::ArmorTool::DyeRow& d = tool->dyes()[i];
            cmtools::ArmorDye r{};
            r.name = ss(d.name);
            r.swatch = rgb(d.rgb);
            r.set = d.set;
            r.used = d.used;
            r.picked = tool->dye_channel() == static_cast<int>(i);
            put(*dyes, i, r);
        }
        ui->set_dye_channel(tool->dye_channel());
        ui->set_dyed(tool->dyed());
        ui->set_palette_current(tool->palette_current());
    }

    void changed(unsigned c) {
        using T = cm::ArmorTool;
        if (c & T::Sets) {
            sets->reset();
            ui->set_set(tool->row());
            set_scroll.apply(static_cast<float>(tool->scroll()), set_rows);
            set_rows = tool->set_count();
            ui->set_count_text(ss(tool->count_text()));
            ui->set_empty_text(ss(tool->empty_text()));
            ui->set_weight(tool->weight());
            ui->set_full_only(tool->full_only());
        }
        if (c & (T::Sets | T::Status)) {
            ui->set_can_retry(!tool->loaded() && !tool->busy());
            ui->set_names_missing(tool->names_missing());
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy());
        }
        if (c & (T::Page | T::Icons)) fill_page();
        if (c & T::Palette) {
            std::vector<cmtools::PaletteCell> cells;
            for (const T::DyeCell& d : tool->palette()) {
                cmtools::PaletteCell r{};
                r.swatch = rgb(d.rgb);
                r.name = ss(d.name);
                cells.push_back(r);
            }
            palette->set_vector(std::move(cells));
        }
        if (c & (T::Dyes | T::Palette)) fill_dyes();
        if (c & T::Preview) {
            ui->set_preview_busy(tool->preview_busy());
            ui->set_preview_note(ss(tool->preview_note()));
            refresh_view(ui, tool->surface());
        }
    }

    void rescaled() {
        if (!tool) return;
        tool->set_icon_side(drawn_side(ui, ui->global<cmtools::Drawn>().get_piece()));
        fill_page();
    }

    void ready() {
        tool = std::make_unique<cm::ArmorTool>(frame.top);
        rescaled();
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->view_of = [this] { return set_scroll.view(); };
        tool->on_shown = [this](int row) {
            if (tool->filter().empty()) ui->set_filter_text({});
            set_scroll.show(row, set_rows);
        };
        changed(~0u);
        ui->invoke_focus_filter();
        tool->start();
        if (asked) tool->show_favorite(asked->first, asked->second);
        asked.reset();
    }

    void sync() {
        if (!tool) return;
        sync_surface(tool->surface(), frame, ui->window().scale_factor(), ui->get_host_x(), ui->get_host_y(), ui->get_host_w(),
                     ui->get_host_h());
    }

    /// An export: what is in the way first, then the chooser, then the tool.
    void exporting(cm::ArmorTool::Export kind) {
        frame.later([this, kind] {
            if (!tool) return;
            if (const std::string why = tool->export_blocker(kind); !why.empty()) {
                ui->set_status(ss(why));
                return;
            }
            using E = cm::ArmorTool::Export;
            const std::optional<std::wstring> target =
                kind == E::Character ? cm::pick_save_file(frame.top, L"Save the character in this armor",
                                                          L"glTF binary (*.glb)\0*.glb\0All files\0*.*\0", L"glb",
                                                          tool->file_name() + L".glb")
                : kind == E::Pieces  ? cm::pick_folder(frame.top, L"Save the body and each piece in a new folder in:")
                                     : cm::pick_folder(frame.top, L"Save the VRChat avatar in a new folder in:");
            if (!target) return;
            // The .glb chooser asks by itself; the other two write into a folder that may have files.
            const std::filesystem::path folder = tool->export_target(kind, *target);
            std::error_code ec;
            if (kind != E::Character && std::filesystem::exists(folder, ec) && !std::filesystem::is_empty(folder, ec) &&
                MessageBoxW(frame.top, (L"\"" + folder.filename().wstring() + L"\" is already there. Replace the files in it?").c_str(),
                            L"Armor sets", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                return;
            if (tool) tool->export_set(kind, *target);   // the question let messages run
        });
    }

    void wire() {
        star.join(ui->global<cmtools::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        exports.start(ui, castlemist::ui::ExportOwner::Armor);
        sets->count = [this] { return tool ? tool->set_count() : size_t(0); };
        sets->make = [this](size_t i) {
            const cm::ArmorTool::SetRow r = tool->set_row(i);
            return table_row({r.name, r.weight, std::to_string(r.pieces)}, r.code_name);
        };
        ui->set_sets(sets);
        ui->set_pieces(pieces);
        ui->set_dyes(dyes);
        ui->set_palette(palette);
        set_scroll.get = [this] { return ui->get_sets_scroll_y(); };
        set_scroll.set = [this](float y) { ui->set_sets_scroll_y(y); };
        set_scroll.visible = [this] { return ui->get_sets_visible_height(); };

        const auto act = [this](std::function<void(cm::ArmorTool&)> fn) {
            frame.later([this, fn = std::move(fn)] {
                if (tool) fn(*tool);
            });
        };
        using T = cm::ArmorTool;
        ui->on_filter_edited([act](slint::SharedString t) { act([text = str(t)](T& a) { a.set_filter(text); }); });
        ui->on_weight_picked([act](int w) { act([w](T& a) { a.set_weight(w); }); });
        ui->on_full_only_toggled([act](bool on) { act([on](T& a) { a.set_full_only(on); }); });
        ui->on_set_picked([act](int row, bool now) { act([row, now](T& a) { a.select_set(row, now); }); });
        ui->on_retry([act] { act([](T& a) { a.start(); }); });
        ui->on_get_names([act] { act([](T& a) { a.get_names(); }); });
        ui->on_race_open([this, act](float x, float y) {
            act([this, x, y](T& a) {
                a.set_race(pick_from_menu(frame.top, ui->window().scale_factor(), x, y, T::races(), a.race()));
            });
        });
        ui->on_female_picked([act](bool on) { act([on](T& a) { a.set_female(on); }); });
        ui->on_body_type_open([this, act](float x, float y) {
            act([this, x, y](T& a) {
                a.set_body_type(pick_from_menu(frame.top, ui->window().scale_factor(), x, y, a.body_types(), a.body_type()));
            });
        });
        ui->on_piece_toggled([act](int row, bool on) { act([row, on](T& a) { a.set_piece_on(row, on); }); });
        ui->on_piece_more([this, act](int row, float x, float y) {
            act([this, row, x, y](T& a) {
                a.choose_piece(row, pick_from_menu(frame.top, ui->window().scale_factor(), x, y, a.piece_options(row), a.piece_option(row)));
            });
        });
        ui->on_piece_opened([act](int row) { act([row](T& a) { a.open_piece(row); }); });
        ui->on_dye_picked([act](int channel) { act([channel](T& a) { a.open_channel(channel); }); });
        ui->on_dyes_cleared([act] { act([](T& a) { a.clear_dyes(); }); });
        ui->on_dye_own([act] { act([](T& a) { a.set_dye(a.dye_channel(), castlemist::armor::kDyeOwn); }); });
        ui->on_dye_filter_edited([act](slint::SharedString t) { act([text = str(t)](T& a) { a.set_dye_filter(text); }); });
        ui->on_palette_picked([act](int cell) { act([cell](T& a) { a.pick_dye(cell); }); });
        ui->on_export_character([this] { exporting(T::Export::Character); });
        ui->on_export_pieces([this] { exporting(T::Export::Pieces); });
        ui->on_export_vrchat([this] { exporting(T::Export::VRChat); });
        wire_view(ui, [this]() -> ModelSurface* { return tool ? tool->surface() : nullptr; });
    }
};

std::unique_ptr<ArmorWin> g_armor;

void close_armor() {
    if (!g_armor) return;
    g_armor->frame.stop();
    g_armor->tool.reset();   // the preview's window and swap chain go before their parent
    g_armor->ui->hide();
    g_armor.reset();
}

// ========================================================= Character Ripper ==

slint::Image to_image(const castlemist::ripper::ImageRgba& im) {
    if (im.w <= 0 || im.h <= 0 || im.px.size() < static_cast<size_t>(im.w) * static_cast<size_t>(im.h) * 4) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(im.w), static_cast<uint32_t>(im.h));
    slint::Rgba8Pixel* d = buf.begin();
    const size_t n = static_cast<size_t>(im.w) * static_cast<size_t>(im.h);
    for (size_t i = 0; i < n; ++i) d[i] = slint::Rgba8Pixel{im.px[i * 4], im.px[i * 4 + 1], im.px[i * 4 + 2], 255};
    return slint::Image(buf);
}

struct RipperWin {
    slint::ComponentHandle<cmtools::RipperWindow> ui = cmtools::RipperWindow::create();
    castlemist::shell::WikiHook<cmtools::Wiki> wiki;
    Frame frame;
    castlemist::shell::ExportStripFeed<cmtools::ExportJobRow> exports;
    std::unique_ptr<cm::RipperTool> tool;
    std::shared_ptr<Rows> characters = std::make_shared<Rows>(), pieces = std::make_shared<Rows>(), parts = std::make_shared<Rows>();
    std::shared_ptr<slint::VectorModel<cmtools::LookOption>> options = std::make_shared<slint::VectorModel<cmtools::LookOption>>();
    std::shared_ptr<slint::VectorModel<cmtools::LookColour>> colours = std::make_shared<slint::VectorModel<cmtools::LookColour>>();
    std::shared_ptr<slint::VectorModel<cmtools::PaletteCell>> palette = std::make_shared<slint::VectorModel<cmtools::PaletteCell>>();
    std::shared_ptr<slint::VectorModel<cmtools::FaceSlider>> sliders = std::make_shared<slint::VectorModel<cmtools::FaceSlider>>();
    std::shared_ptr<Rows> clips = std::make_shared<Rows>();
    std::shared_ptr<slint::VectorModel<bool>> armor_on = std::make_shared<slint::VectorModel<bool>>();
    std::shared_ptr<slint::VectorModel<cmtools::BackPart>> back_parts = std::make_shared<slint::VectorModel<cmtools::BackPart>>();
    unsigned clips_shown = ~0u;   // RipperTool::clips_version of the list
    slint::Timer frame_tick;   // the View page's frame slider follows a playing clip
    std::shared_ptr<Rows> dress_slots = std::make_shared<Rows>();
    std::shared_ptr<SkinRows> dress_skins = std::make_shared<SkinRows>();
    std::vector<cm::DressTool::SlotRow> dress_rows;
    std::vector<uint32_t> dress_shown;        // DressTool::found() as the list has it
    std::set<size_t> dress_made;              // the rows the list has asked for: only they can need an icon
    std::shared_ptr<slint::VectorModel<cmtools::ArmorDye>> dress_dyes = std::make_shared<slint::VectorModel<cmtools::ArmorDye>>();
    std::shared_ptr<slint::VectorModel<cmtools::PaletteCell>> dress_palette = std::make_shared<slint::VectorModel<cmtools::PaletteCell>>();
    std::string dress_named;                  // the look whose name is in the name field
    bool dress_seen = false;                  // the page was opened: until then nothing is looked up for it

    // The Dress up page.
    void dress_changed(unsigned c) {
        using D = cm::DressTool;
        if (!tool) return;
        D& d = tool->dress();
        if (c & D::Slots) {
            dress_rows = tool->has_character() ? d.slots() : std::vector<D::SlotRow>{};
            dress_slots->reset();
            ui->set_dress_slot(d.slot());
            ui->set_dress_changed(d.changed());
            ui->set_dress_slot_changed(d.slot_changed());
            ui->set_emblem_place(tool->has_character() && d.takes_emblem());
            ui->set_emblem_set(d.emblem().any());
            ui->set_emblem_changed(d.emblem_changed());
            ui->set_dress_slot_worn(tool->has_character() && d.slot_worn());
            std::string label = d.slot_label();
            for (char& ch : label) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            ui->set_dress_label(ss(label));
            ui->set_outfit_helm(d.outfit_helm());
            if (dress_seen) wiki.pick(tool->has_character() ? d.wiki() : cm::WikiThing{});
        }
        if (c & D::Skins) {
            if (dress_shown != d.found()) {
                dress_shown = d.found();
                dress_made.clear();
                dress_skins->reset();
            }
            c |= D::Icons;   // the same rows: only which one is on
            ui->set_dress_count(ss(d.skins_count_text()));
            ui->set_dress_empty(ss(d.skins_empty_text()));
            ui->set_dress_need_names(d.need_names());
            ui->set_dress_owned(d.owned_only());
            ui->set_dress_owned_busy(d.owned_busy());
        }
        if (c & D::Icons)
            for (size_t i = 0; i < dress_skins->row_count(); ++i)
                if (dress_made.count(i)) dress_skins->changed(i);
        if (c & D::Dyes) {
            std::vector<cmtools::ArmorDye> v;
            for (const D::DyeBox& b : tool->has_character() ? d.dyes() : std::vector<D::DyeBox>(D::kAllChannels + 1)) {
                cmtools::ArmorDye o{};
                o.name = ss(v.size() == D::kAllChannels || !b.used ? std::string() : b.name);
                o.swatch = rgb(b.rgb);
                o.used = b.used;
                o.set = b.used && v.size() < D::kAllChannels;
                o.picked = b.picked;
                v.push_back(o);
            }
            dress_dyes->set_vector(std::move(v));
            ui->set_dress_channel(d.channel());
            ui->set_dress_every_piece(d.every_piece());
            ui->set_dress_palette_current(d.palette_current());
        }
        if (c & D::Palette) {
            std::vector<cmtools::PaletteCell> v;
            for (const D::DyeCell& p : d.palette()) {
                cmtools::PaletteCell o{};
                o.swatch = rgb(p.rgb);
                o.name = ss(p.name);
                v.push_back(o);
            }
            dress_palette->set_vector(std::move(v));
        }
        if (c & D::Looks) {
            ui->set_dress_look(ss(d.look_name()));
            ui->set_dress_look_dirty(d.look_dirty());
            if (dress_named != d.look_name()) {
                dress_named = d.look_name();
                ui->set_dress_look_name(ss(dress_named));
            }
        }
        if (c & D::Note) ui->set_dress_note(ss(d.note()));
    }

    void wire_dress() {
        using D = cm::DressTool;
        dress_slots->count = [this] { return dress_rows.size(); };
        dress_slots->make = [this](size_t i) {
            const D::SlotRow& r = dress_rows[i];
            return table_row({(r.changed ? "\u2022 " : "") + r.label, r.empty ? "\u2013" : r.skin}, r.empty || r.covered, r.dye_rgb);
        };
        dress_skins->count = [this] { return dress_shown.size(); };
        dress_skins->make = [this](size_t i) {
            cmtools::SkinRow r{};
            D& d = tool->dress();
            dress_made.insert(i);
            if (dress_shown[i] == D::kBundlesHead) {
                r.head = true;
                r.name = "Bundles";
                r.detail = "Things you pick up and hold";
                return r;
            }
            if (dress_shown[i] >= d.rows().size() || !d.wardrobe()) return r;
            const ce::WardrobeRow& skin = d.rows()[dress_shown[i]];
            r.name = ss(ce::wardrobe_name(skin));
            r.detail = ss(ce::wardrobe_detail(skin, d.race()));
            r.dim = !skin.fits;
            r.worn = d.on_now(skin);
            if (const ce::WardrobeIcon* icon = d.wardrobe()->icon(skin, drawn_side(ui, ui->global<cmtools::Drawn>().get_skin()))) r.picture = to_image(*icon);
            return r;
        };
        ui->set_dress_slots(dress_slots);
        ui->set_dress_skins(dress_skins);
        ui->set_dress_dyes(dress_dyes);
        ui->set_dress_palette(dress_palette);
        const auto act = [this](std::function<void(D&)> fn) {
            frame.later([this, fn = std::move(fn)] {
                if (tool) fn(tool->dress());
            });
        };
        wiki.join(ui->global<cmtools::Wiki>());
        ui->on_dress_opened([this, act] {
            act([this](D& d) {
                d.open();
                dress_seen = true;
                wiki.pick(tool->has_character() ? d.wiki() : cm::WikiThing{});
            });
        });
        ui->on_dress_slot_picked([act](int i) { act([i](D& d) { d.select_slot(i); }); });
        ui->on_dress_take_off([act] { act([](D& d) { d.take_off(); }); });
        ui->on_dress_reset_slot([act] { act([](D& d) { d.reset_slot(); }); });
        ui->on_dress_reset_all([act] { act([](D& d) { d.reset_all(); }); });
        ui->on_dress_skin_picked([act](int i) { act([i](D& d) { d.pick(i); }); });
        ui->on_dress_filter_edited([act](slint::SharedString t) { act([text = str(t)](D& d) { d.set_filter(text); }); });
        ui->on_dress_get_names([act] { act([](D& d) { d.download_names(); }); });
        ui->on_dress_owned_toggled([act](bool on) { act([on](D& d) { d.set_owned_only(on); }); });
        ui->on_dress_dye_picked([act](int i) { act([i](D& d) { d.open_channel(i); }); });
        ui->on_dress_every_toggled([act](bool on) { act([on](D& d) { d.set_every_piece(on); }); });
        ui->on_dress_dye_filter_edited([act](slint::SharedString t) { act([text = str(t)](D& d) { d.set_dye_filter(text); }); });
        ui->on_dress_own_color([act] { act([](D& d) { d.own_color(); }); });
        ui->on_dress_palette_picked([act](int i) { act([i](D& d) { d.pick_dye(i); }); });
        ui->on_dress_look_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                std::string error;
                const std::vector<std::string> names = tool->dress().looks(&error);
                if (names.empty()) return ui->set_dress_note(error.empty() ? "No looks saved for this character yet." : ss(error));
                const auto now = std::find(names.begin(), names.end(), tool->dress().look_name());
                const int row = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, names,
                                               now == names.end() ? -1 : static_cast<int>(now - names.begin()));
                if (row >= 0) tool->dress().load_look(names[static_cast<size_t>(row)]);
            });
        });
        ui->on_dress_look_save([this, act] { act([name = str(ui->get_dress_look_name())](D& d) { d.save_look(name); }); });
        ui->on_dress_look_rename([this, act] { act([name = str(ui->get_dress_look_name())](D& d) { d.rename_look(name); }); });
        ui->on_emblem_choose([act] {
            act([](D& d) {
                open_emblem_window_for(&kRipperEmblem, d.emblem(), [](const castlemist::character::GuildEmblem& e) {
                    if (!ripper_tool()) return std::string("The Character Ripper was closed.");
                    D& now = ripper_tool()->dress();
                    if (!now.takes_emblem()) return std::string("Nothing the character wears shows an emblem.");
                    now.set_emblem(e);
                    return std::string("The character wears it now.");
                });
            });
        });
        ui->on_emblem_off([act] { act([](D& d) { d.set_emblem({}); }); });
        ui->on_emblem_reset([act] { act([](D& d) { d.reset_emblem(); }); });
        ui->on_dress_look_delete([act] { act([](D& d) { d.delete_look(); }); });
    }

    // The View page: armor on show, light, clips and pose.
    void fill_view() {
        namespace pv = castlemist::ui::preview;
        std::vector<bool> on;
        for (int i = 0; i < (int)pv::kArmorSlots.size(); ++i) on.push_back(tool->armor().shown(i));
        if (armor_on->row_count() != on.size()) armor_on->set_vector(on);
        for (size_t i = 0; i < on.size(); ++i)
            if (*armor_on->row_data(i) != on[i]) armor_on->set_row_data(i, on[i]);
        std::vector<cmtools::BackPart> back;
        for (const auto& p : tool->back_parts()) {
            cmtools::BackPart row{};
            row.name = ss(p.name);
            row.shown = p.shown;
            back.push_back(row);
        }
        ui->set_back_parts_all(!back.empty() && std::all_of(back.begin(), back.end(), [](const auto& p) { return p.shown; }));
        // Row by row while the parts are the same: the list keeps its place.
        if (back_parts->row_count() != back.size()) back_parts->set_vector(back);
        for (size_t i = 0; i < back.size(); ++i)
            if (!(*back_parts->row_data(i) == back[i])) back_parts->set_row_data(i, back[i]);
        ui->set_outfit_name(ss(tool->outfit_name()));
        ui->set_outfit_helm(tool->outfit_helm_shown());
        const pv::Light& l = tool->light();
        ui->set_light_turn((int)std::lround(l.turn) + 180);
        ui->set_light_height((int)std::lround(l.height * 100.0f));
        ui->set_light_bright((int)std::lround(l.brightness * 100.0f));
        ui->set_light_ambient((int)std::lround(l.ambient * 100.0f));
        ui->set_light_default(l.is_default());
        ui->set_combat_ok(tool->surface() && tool->surface()->has_combat_look());
        ui->set_in_combat(tool->surface() && tool->surface()->in_combat());
        ui->set_preview_moves(tool->preview_moves());
        if (clips_shown != tool->clips_version()) {
            clips_shown = tool->clips_version();
            clips->reset();
        }
        const pv::Pose& pose = tool->pose();
        ui->set_clip_row(pose.clip);
        ui->set_clip_playing(pose.kind == pv::Pose::Kind::Playing);
        ui->set_frame_count(tool->frame_count());
        ui->set_frame(tool->frame());
        if (pose.kind == pv::Pose::Kind::Playing) {
            if (!frame_tick.running())
                frame_tick.start(slint::TimerMode::Repeated, milliseconds(33), [this] {   // short: a step is heard on time
                    if (!tool) return;
                    ui->set_frame(tool->frame());
                    follow_sounds();
                });
        } else {
            frame_tick.stop();
        }
        follow_sounds();
    }

    void follow_sounds() {
        tool->follow_sounds();
        show_sounds(*ui, tool->sound_note());
    }

    cmtools::LookOption look_option(int i) const {
        static const char* const kNames[cm::RipperTool::kLookTabs] = {"Face", "Hair", "Ears", "Pattern", "Face details", "Beard"};
        cmtools::LookOption o{};
        o.picture = to_image((*tool->options())[static_cast<size_t>(i)]);
        o.label = ss(std::string(kNames[tool->look_tab()]) + " " + std::to_string(i + 1) + (tool->option_available(i) ? "" : " (no model)"));
        return o;
    }

    void fill_options() {
        using T = cm::RipperTool;
        std::vector<cmtools::LookOption> v;
        const auto* shown = tool->options();
        const int tab = tool->look_tab();
        const bool none = tool->options_have_none();
        if (shown && tab != T::kFaceDetailsTab) {
            if (none) {
                cmtools::LookOption o{};
                o.none = true;
                o.label = tab == T::kBeardTab ? "No beard" : "No pattern";
                v.push_back(o);
            }
            for (int i = 0; i < static_cast<int>(shown->size()); ++i) v.push_back(look_option(i));
        }
        const bool have = !v.empty();
        options->set_vector(std::move(v));
        ui->set_look_tab(tab);
        ui->set_option_w((tab == T::kPatternTab ? 2 : 1) * ui->global<cmtools::Drawn>().get_look_h());
        ui->set_look_option(have ? tool->option() + (none ? 1 : 0) : -1);
        ui->set_look_pending(tool->options_pending());
    }

    void fill_look() {
        std::vector<cmtools::LookColour> c;
        for (const cm::RipperTool::ColourRow& r : tool->colours()) {
            cmtools::LookColour o{};
            o.label = ss(r.label);
            o.name = ss(r.name);
            o.swatch = rgb(r.rgb);
            o.set = r.set;
            o.usable = r.usable;
            c.push_back(o);
        }
        colours->set_vector(std::move(c));
        std::vector<cmtools::FaceSlider> s;
        std::string group;
        for (const cm::RipperTool::SliderRow& r : tool->face_sliders()) {
            cmtools::FaceSlider o{};
            o.name = ss(r.label);
            if (r.group != group) o.heading = ss(r.group);
            group = r.group;
            o.value = r.percent;
            o.note = ss(r.note);
            s.push_back(o);
        }
        // Row by row: a new list would make the sliders anew and end the drag of the one held.
        if (sliders->row_count() != s.size()) sliders->set_vector(std::move(s));
        else
            for (size_t i = 0; i < s.size(); ++i)
                if (!(*sliders->row_data(i) == s[i])) sliders->set_row_data(i, s[i]);
        ui->set_glow(tool->glow_percent());
        ui->set_glow_note(ss(tool->glow_note()));
        const std::vector<std::string> ph = tool->physiques();
        const int at = tool->physique();
        ui->set_physique_name(ss(at >= 0 && static_cast<size_t>(at) < ph.size() ? ph[static_cast<size_t>(at)] : std::string()));
        ui->set_look_dirty(tool->look_dirty());
    }

    void fill_palette() {
        std::vector<cmtools::PaletteCell> v;
        for (const cm::RipperTool::PaletteCell& r : tool->palette()) {
            cmtools::PaletteCell o{};
            o.swatch = rgb(r.rgb);
            o.name = ss(r.name);
            o.selected = r.selected;
            o.none = r.id == 0;
            v.push_back(o);
        }
        palette->set_vector(std::move(v));
        ui->set_palette_target(tool->palette_target());
    }

    void changed(unsigned c) {
        using T = cm::RipperTool;
        if (c & T::Keys) {
            const auto& k = tool->keys();
            const int at = tool->key();
            ui->set_has_keys(!k.empty());
            ui->set_key_name(ss(at >= 0 && static_cast<size_t>(at) < k.size() ? k[static_cast<size_t>(at)] : std::string()));
        }
        if (c & T::Characters) {
            characters->reset();
            ui->set_character(tool->character());
        }
        if (c & T::Pieces) {
            pieces->reset();
            ui->set_piece(tool->piece());
            const auto& t = tool->tabs();
            const int at = tool->tab();
            ui->set_tab_name(ss(at >= 0 && static_cast<size_t>(at) < t.size() ? t[static_cast<size_t>(at)] : std::string()));
            ui->set_has_character(tool->has_character());
            ui->set_character_title(ss(tool->title()));
        }
        if (c & T::Status) {
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy());
            ui->set_combine(tool->combine());
            ui->set_hide_covered(tool->hide_covered());
        }
        if (c & T::Preview) {
            parts->reset();
            ui->set_preview_busy(tool->preview_busy());
            ui->set_preview_note(ss(tool->preview_note()));
            ui->set_preview_weapons(tool->preview_weapons());
            refresh_view(ui, tool->surface());
        }
        if (c & T::Look) fill_look();
        if (c & T::Options) fill_options();
        if (c & T::Palette) fill_palette();
        if (c & (T::View | T::Preview)) {
            ui->set_camera(static_cast<int>(tool->camera()));
            fill_view();
        }
    }

    void rescaled() {
        if (!tool) return;
        tool->set_look_side(drawn_side(ui, ui->global<cmtools::Drawn>().get_look_h()));
        dress_skins->reset();
    }

    void ready(HWND owner) {
        tool = std::make_unique<cm::RipperTool>(frame.top);
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->dress().on_change = [this](unsigned c) { dress_changed(c); };
        tool->on_option = [this](int i) {
            const size_t row = static_cast<size_t>(i + (tool->options_have_none() ? 1 : 0));
            if (row < options->row_count()) options->set_row_data(row, look_option(i));
        };
        tool->set_look_side(drawn_side(ui, ui->global<cmtools::Drawn>().get_look_h()));
        tool->set_camera(CharacterView::saved_camera());
        changed(~0u);
        dress_changed(~0u);
        if (ui->get_page() == 4) tool->dress().open();
        tool->start(owner ? owner : frame.top);
    }

    void sync() {
        if (!tool) return;
        sync_surface(tool->surface(), frame, ui->window().scale_factor(), ui->get_host_x(), ui->get_host_y(), ui->get_host_w(),
                     ui->get_host_h());
    }

    void wire() {
        wire_exports(*this, castlemist::ui::ExportOwner::Character, [] {
            cm::RipperTool* const t = ripper_tool();
            return t ? &t->exporter() : nullptr;
        });
        wire_dress();
        characters->count = [this] { return tool ? tool->characters().size() : size_t(0); };
        characters->make = [this](size_t i) { return table_row({tool->characters()[i]}); };
        pieces->count = [this] { return tool ? tool->pieces().size() : size_t(0); };
        pieces->make = [this](size_t i) {
            const cm::RipperTool::PieceRow& p = tool->pieces()[i];
            return table_row({p.slot, p.item, p.skin, p.dyes, p.status}, !p.ok, p.dye_rgb);
        };
        parts->count = [this] { return tool ? tool->parts().size() : size_t(0); };
        parts->make = [this](size_t i) {
            const cm::RipperTool::PartRow& p = tool->parts()[i];
            return table_row({p.name, p.status, p.reason}, p.status != "used");
        };
        ui->set_characters(characters);
        ui->set_pieces(pieces);
        ui->set_parts(parts);
        ui->set_look_options(options);
        ui->set_look_colours(colours);
        ui->set_palette_cells(palette);
        ui->set_face_sliders(sliders);
        clips->count = [this] { return tool ? tool->clips().size() : size_t(0); };
        clips->make = [this](size_t i) {
            const cm::RipperTool::ClipRow& c = tool->clips()[i];
            char len[32];
            std::snprintf(len, sizeof len, "%.2f s", c.seconds);
            return table_row({c.name, len});
        };
        ui->set_clips(clips);
        ui->set_armor_on(armor_on);
        ui->set_back_parts(back_parts);

        const auto act = [this](std::function<void(cm::RipperTool&)> fn) {
            frame.later([this, fn = std::move(fn)] {
                if (tool) fn(*tool);
            });
        };
        ui->on_key_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                const int row = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, tool->keys(), tool->key());
                if (row >= 0) tool->select_key(row);
            });
        });
        ui->on_manage_keys([this] {
            frame.later([this] {
                open_keys_window(frame.top, [] {
                    if (cm::RipperTool* t = ripper_tool()) t->reload_keys();
                });
                if (tool) tool->reload_keys();   // R12: a migration that failed before may have gone through just now
            });
        });
        ui->on_fetch_characters([act] { act([](cm::RipperTool& t) { t.fetch_characters(); }); });
        ui->on_character_picked([act](int row) { act([row](cm::RipperTool& t) { t.select_character(row); }); });
        ui->on_tab_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                const int row = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, tool->tabs(), tool->tab());
                if (row >= 0) tool->select_tab(row);
            });
        });
        ui->on_piece_picked([this](int row) {
            if (tool) tool->select_piece(row);
        });
        ui->on_piece_opened([act](int row) {
            act([row](cm::RipperTool& t) {
                t.select_piece(row);
                t.open_model();
            });
        });
        ui->on_open_model([act] { act([](cm::RipperTool& t) { t.open_model(); }); });
        ui->on_build_map([act] { act([](cm::RipperTool& t) { t.build_map(); }); });
        ui->on_hide_covered_toggled([act](bool on) { act([on](cm::RipperTool& t) { t.set_hide_covered(on); }); });
        ui->on_look_toggled([](bool) {});   // the page changes in the window itself
        ui->on_export_print([this] { frame.later([] { ripper_print(); }); });

        ui->on_look_tab_picked([act](int tab) {
            act([tab](cm::RipperTool& t) {
                t.set_look_tab(tab);
                if (tab == cm::RipperTool::kFaceDetailsTab && t.has_character() && first_look_at_a_face()) t.set_camera(CharacterView::Camera::Face);
            });
        });
        ui->on_camera_picked([act](int c) { act([c](cm::RipperTool& t) { t.set_camera(camera_picked(c)); }); });
        ui->on_look_in_view([this](int first, int count) {
            if (tool) tool->set_options_in_view(first - (tool->options_have_none() ? 1 : 0), count);
        });
        ui->on_look_option_picked([act](int cell) {
            act([cell](cm::RipperTool& t) { t.pick_option(cell - (t.options_have_none() ? 1 : 0)); });
        });
        ui->on_look_colour_picked([act](int which) { act([which](cm::RipperTool& t) { t.open_palette(which); }); });
        ui->on_palette_picked([act](int cell) { act([cell](cm::RipperTool& t) { t.pick_colour(cell); }); });
        // A slider reports every step of a drag; the glow, painted into the textures, takes the value it is let go at.
        ui->on_glow_moved([this, act](int v, bool final) {
            ui->set_glow(v);
            if (final) act([v](cm::RipperTool& t) { t.set_glow(v); });
        });
        ui->on_face_reset([act] { act([](cm::RipperTool& t) { t.reset_face(); }); });
        ui->on_face_slider_moved([this, act](int index, int v, bool final) {
            if (index >= 0 && static_cast<size_t>(index) < sliders->row_count()) {
                cmtools::FaceSlider s = *sliders->row_data(static_cast<size_t>(index));
                s.value = v;
                sliders->set_row_data(static_cast<size_t>(index), s);
            }
            // Live while dragging, as the light: the face is posed again, nothing is composed.
            if (tool) tool->set_face_slider(index, v, final);
        });
        ui->on_physique_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                const int row = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, tool->physiques(), tool->physique());
                if (row >= 0) tool->set_physique(row);
            });
        });
        ui->on_save_look([act] { act([](cm::RipperTool& t) { t.save_look(); }); });
        ui->on_photo_mode([this] {
            frame.later([this] {
                if (tool && tool->surface() && tool->surface()->has_model()) open_photo_window(frame.top, tool->photo());
            });
        });
        ui->on_preview_weapons_toggled([act] { act([](cm::RipperTool& t) { t.set_preview_weapons(!t.preview_weapons()); }); });
        wire_view(ui, [this]() -> ModelSurface* { return tool ? tool->surface() : nullptr; });
        // The View page.
        ui->on_armor_toggled([act](int i, bool on) { act([i, on](cm::RipperTool& t) { t.set_armor_shown(i, on); }); });
        ui->on_in_combat_toggled([this](bool on) {
            if (!tool || !tool->surface()) return;
            tool->surface()->set_in_combat(on);
            fill_view();
        });
        ui->on_outfit_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                const auto outfits = tool->outfits();
                if (outfits.empty()) return tool->set_outfit(0);   // says why
                std::vector<std::string> items = {"None"};
                int now = 0;
                for (const auto& [id, name] : outfits) {
                    if (id == tool->outfit()) now = (int)items.size();
                    items.push_back(name);
                }
                const int row = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, items, now);
                if (row >= 0) tool->set_outfit(row ? outfits[(size_t)row - 1].first : 0);
            });
        });
        ui->on_outfit_helm_toggled([act](bool on) { act([on](cm::RipperTool& t) { t.show_outfit_helm(on); }); });
        ui->on_back_part_toggled([act](int i, bool on) { act([i, on](cm::RipperTool& t) { t.show_back_part(i, on); }); });
        ui->on_armor_all([act](bool on) { act([on](cm::RipperTool& t) { t.set_all_armor(on); }); });
        ui->on_light_moved([this](int which, int v, bool) {
            // Live while dragging: a light change is cheap (no recomposition).
            if (!tool) return;
            namespace pv = castlemist::ui::preview;
            pv::Light l = tool->light();
            switch (which) {
            case 0: pv::set_turn(l, (float)(v - 180)); break;
            case 1: pv::set_height(l, (float)v / 100.0f); break;
            case 2: l.brightness = (float)v / 100.0f; break;
            default: l.ambient = (float)v / 100.0f; break;
            }
            tool->set_light(l);
        });
        ui->on_light_reset([act] { act([](cm::RipperTool& t) { t.set_light(castlemist::ui::preview::Light{}); }); });
        ui->on_moves_toggled([act](bool on) { act([on](cm::RipperTool& t) { t.set_preview_moves(on); }); });
        ui->on_clip_picked([act](int row) { act([row](cm::RipperTool& t) { t.play_clip(row); }); });
        ui->on_idle_pose([act] { act([](cm::RipperTool& t) { t.idle_pose(); }); });
        ui->on_bind_pose([act] { act([](cm::RipperTool& t) { t.bind_pose(); }); });
        ui->on_play_toggled([act] { act([](cm::RipperTool& t) { t.toggle_playing(); }); });
        ui->on_frame_moved([this](int f, bool) {
            if (tool) tool->pause_on_frame(f);
        });
        wire_sounds(*this);
        ui->on_open_game11([act] { act([](cm::RipperTool& t) { t.open_game11(); }); });
        ui->on_add_to_closet([act] {
            act([](cm::RipperTool& t) {
                if (t.add_to_closet() && char_closet()) char_closet()->refresh();
            });
        });
    }
};

std::unique_ptr<RipperWin> g_ripper;

// ================================================================= API keys ==

struct KeysWin {
    slint::ComponentHandle<cmtools::KeysWindow> ui = cmtools::KeysWindow::create();
    Frame frame;
    std::unique_ptr<cm::KeysTool> tool;
    std::shared_ptr<Rows> keys = std::make_shared<Rows>();
    castlemist::ui::OwnerListeners on_changed;   ///< every window that asked for the keys, not only the first

    void changed() {
        keys->reset();
        ui->set_key(tool->selected());
        ui->set_name(ss(tool->name()));
        ui->set_show_key(tool->shown());
        ui->set_message(ss(tool->message()));
    }

    void colours() {
        if (tool) tool->set_field_colors(frame.palette.bg, frame.palette.text);
    }

    void ready() {
        tool = std::make_unique<cm::KeysTool>(frame.top);
        tool->on_change = [this] { changed(); };
        tool->on_keys_changed = [this] { on_changed.tell(); };
        colours();
        changed();
    }

    void sync() {
        if (!tool || !frame.top) return;
        const RECT r = frame.rect(ui->window().scale_factor(), ui->get_key_host_x(), ui->get_key_host_y(), ui->get_key_host_w(),
                                  ui->get_key_host_h());
        if (IsIconic(frame.top) || r.right - r.left < 8 || r.bottom - r.top < 8) return tool->hide_field();
        tool->place_field(r);
    }

    void wire() {
        keys->count = [this] { return tool ? tool->names().size() : size_t(0); };
        keys->make = [this](size_t i) { return table_row({tool->names()[i]}); };
        ui->set_keys(keys);
        const auto act = [this](std::function<void(cm::KeysTool&)> fn) {
            frame.later([this, fn = std::move(fn)] {
                if (tool) fn(*tool);
            });
        };
        ui->on_key_picked([act](int row) { act([row](cm::KeysTool& t) { t.select(row); }); });
        ui->on_name_edited([this](slint::SharedString t) {
            if (tool) tool->set_name(str(t));
        });
        ui->on_show_toggled([act](bool on) { act([on](cm::KeysTool& t) { t.show_key(on); }); });
        ui->on_save_key([act] { act([](cm::KeysTool& t) { t.save(); }); });
        ui->on_rename_key([act] { act([](cm::KeysTool& t) { t.rename(); }); });
        ui->on_remove_key([act] { act([](cm::KeysTool& t) { t.remove(); }); });
        ui->set_ask_guild(cm::KeysTool::ask_guild_emblem());
        ui->on_ask_guild_toggled([this](bool on) {
            cm::KeysTool::set_ask_guild_emblem(on);
            ui->set_ask_guild(on);
        });
    }
};

std::unique_ptr<KeysWin> g_keys;

void close_keys() {
    if (!g_keys) return;
    g_keys->frame.stop();
    g_keys->tool.reset();   // the key field is wiped and destroyed before its parent
    g_keys->ui->hide();
    g_keys.reset();
}

void close_ripper() {
    if (!g_ripper) return;
    close_keys();   // owned by the Ripper's window when opened from it
    forget_emblem_owner(&kRipperEmblem);
    close_photo_of(g_ripper->frame.top);   // it shows this window's character
    close_print_of(g_ripper->frame.top);
    g_ripper->frame.stop();
    g_ripper->tool.reset();
    g_ripper->ui->hide();
    g_ripper.reset();
}


// ======================================================= Character Creation ==

namespace chr = castlemist::render::character;

// The editor's window. The character is in its own 3D pane (CharCreator), placed over the
// layout's placeholder like the other previews.
struct CharEditWin {
    slint::ComponentHandle<cmtools::CharEditorWindow> ui = cmtools::CharEditorWindow::create();
    castlemist::shell::WikiHook<cmtools::Wiki> wiki;
    Frame frame;
    std::unique_ptr<ce::CharCreator> tool;
    std::unique_ptr<ce::CharWardrobe> wardrobe;
    std::unique_ptr<ClosetPanel> closet;         // goes before the tool: it holds on to it
    std::vector<uint32_t> found;                 // the wardrobe's rows on the list
    int found_slot = -1;                         // for this slot
    std::map<uint32_t, size_t> icon_rows;        // the icons awaited (WardrobeRow::icon_key) -> their row
    std::shared_ptr<SkinRows> skins = std::make_shared<SkinRows>();
    int race = -1;      // chosen, built or not
    int source_slot = -1;   // the slot whose text the Slot page's box has
    std::map<int, ce::SlotRequest> requests;   // what each slot's controls say
    std::shared_ptr<Rows> slots = std::make_shared<Rows>();
    std::shared_ptr<Rows> draws = std::make_shared<Rows>();
    std::shared_ptr<slint::VectorModel<cmtools::FaceSlider>> face = std::make_shared<slint::VectorModel<cmtools::FaceSlider>>();
    slint::Timer frame_tick;   // the frame slider follows a playing clip
    castlemist::shell::ExportStripFeed<cmtools::ExportJobRow> exports;
    castlemist::shell::MovePadFeed<cmtools::MovePadView, cmtools::MovePadDot, cmtools::MovePadRing> pad;
    std::vector<ce::ReadyPose> poses;
    int weapon_pose = -1;      // the clip of a picked pose that goes with the weapon: another weapon, another clip
    std::shared_ptr<slint::VectorModel<slint::SharedString>> pose_names = std::make_shared<slint::VectorModel<slint::SharedString>>();
    std::shared_ptr<slint::VectorModel<bool>> weapon_sets = std::make_shared<slint::VectorModel<bool>>(std::vector<bool>(ce::kWeaponSets));
    std::string infusion_said; // when the infusion on its way is on
    std::string building;      // the ripped character being built, "" for a race by hand
    std::map<int, std::pair<ce::SlotRequest, std::string>> trying;   // by slot: what is being put on, and a skin's name
    std::map<int, std::pair<std::string, uint32_t>> worn;            // by slot: the skin on it, and its model
    std::optional<ce::RandomPick> picked_what;   // the last random button; none: the dye helper
    // From the Ripper, before ready().
    std::optional<std::tuple<castlemist::character::CharacterManifest, castlemist::ripper::AssemblyOptions, castlemist::character::WornOutfit>> pending;
    std::optional<castlemist::look::SavedLook> saved_look, coming_look;   // the numbers the character on show, or on its way, was made from
    std::string look_said;     // for when a character from a face code or a wardrobe link is there
    // The wardrobe link the character on show, or on its way, was dressed with.
    std::optional<castlemist::chat::LookLink> wardrobe_link, coming_link;
    // The same for an NPC's look.
    struct NpcLook {
        std::string who;
        std::vector<castlemist::character::ManifestPiece> kept;   // the clothes the race on show has no model of
    };
    std::optional<NpcLook> npc_look, coming_npc;
    // All that a character on show was made from, for when an undo brings it back (CharCreator::keep).
    struct Kept {
        std::optional<castlemist::look::SavedLook> saved_look;
        std::optional<castlemist::chat::LookLink> wardrobe_link;
        std::optional<NpcLook> npc_look;
        std::string link_note;
    };
    int on_race = -1;          // the race of the character on show
    std::string link_note;     // what of coming_link or coming_npc did not go on
    ce::Editor::EmblemPicture emblem_shown;   // the picture beside "Guild emblem..."
    // The character on show when another archive was opened: it comes back as soon as that one can build it.
    std::optional<castlemist::character::ClosetLook> kept;
    slint::Timer kept_wait;
    std::function<void()> waiting;   // a look that waits for the window or the game's item data
    slint::Timer link_wait;

    static inline CharEditWin* open = nullptr;
    CharEditWin() { open = this; }
    ~CharEditWin() { open = nullptr; }
    // After a menu or a dialog, which run messages: whether @p w still is there, with its character.
    static bool there(const CharEditWin* w) { return w == open && w->tool; }

    // Builds a ripped character (the Character Ripper's "Show in Game 1:1").
    void build(const castlemist::character::CharacterManifest& m, const castlemist::ripper::AssemblyOptions& look, castlemist::character::WornOutfit outfit,
               const castlemist::look::SavedLook* numbers = nullptr, std::shared_ptr<const ce::Extras> extras = nullptr,
               const std::string& step = "Character from the Ripper") {
        coming_look = numbers ? std::optional(*numbers) : std::nullopt;
        if (!tool) {
            pending.emplace(m, look, outfit);
            return;
        }
        building = m.name;
        look_said.clear();
        coming_link.reset();
        coming_npc.reset();
        link_note.clear();
        std::string error;
        if (!tool->build(m, look, error, outfit, std::move(extras), step)) return changed("Could not build " + m.name + ": " + error);
        changed();
    }

    void built(const std::string& error, const std::vector<std::string>& notes) {
        // While another is on its way this is the one before it, put in all the same.
        const std::string name = tool->building() ? std::string() : std::exchange(building, {});
        if (!error.empty()) return changed("Could not build " + (name.empty() ? std::string("it") : name) + ": " + error);
        requests.clear();
        source_slot = -1;
        trying.clear();
        worn.clear();
        race = on_race = ed().race();
        if (slot() < 0) ui->set_slot(static_cast<int>(chr::Slot::Chest));   // the wardrobe shows something
        wardrobe->load(ed());
        if (!tool->building()) {
            kept.reset();
            saved_look = std::exchange(coming_look, std::nullopt);
            wardrobe_link = std::exchange(coming_link, std::nullopt);
            npc_look = std::exchange(coming_npc, std::nullopt);
            for (const std::string& n : notes) link_note += (link_note.empty() ? "" : " ") + n + ".";
            ui->set_link_note(ss(wardrobe_link || npc_look ? link_note : std::string()));
            tool->keep(std::make_shared<Kept>(Kept{saved_look, wardrobe_link, npc_look, link_note}));
        } else {
            tool->keep(std::make_shared<Kept>());
        }
        std::string msg = name.empty() ? tool->building() ? std::string() : std::exchange(look_said, {}) : "Built " + name + " from the Character Ripper.";
        if (!notes.empty()) msg += " Left out: " + notes.front() + (notes.size() > 1 ? " (+" + std::to_string(notes.size() - 1) + " more)" : "");
        changed(msg);
    }

    // A character to change: not while another is on its way.
    bool live() const { return tool && tool->live() && !tool->building(); }
    ce::Editor& ed() const { return tool->editor(); }
    int slot() const { return ui->get_slot(); }
    ce::SlotRequest& request() { return requests[slot()]; }

    static constexpr int kInfusionSlot = chr::kSlotCount;   // the row under the slots; no slot of the editor's
    bool on_infusion() const { return slot() == kInfusionSlot; }
    // Puts an infusion on, 0 = none. @p hint: what of it is not shown.
    void infuse(uint32_t id, const std::string& hint = {}) {
        if (!live()) return;
        infusion_said = hint;
        tool->infuse(id);
        view_changed();
    }
    void infused(const std::string& error) {
        changed(!error.empty() ? "The infusion: " + error + "." : !ed().infusion() ? "No infusion." : infusion_said);
        if (on_infusion())
            for (size_t i = 0; i < found.size(); ++i) skins->changed(i);   // which one is worn
    }
    void emblem_on(const std::string& error) {
        changed(!error.empty() ? "The guild emblem: " + error + "." : ed().emblem().any() ? "The guild emblem is on." : "No guild emblem.");
    }
    std::string infusion_name(uint32_t id) const {
        if (wardrobe)
            for (const ce::WardrobeRow& r : wardrobe->rows())
                if (r.infusion && r.skin == id) return r.name;
        return "Infusion " + std::to_string(id);
    }

    // What the slot on show wears, for the button to its page.
    cm::WikiThing wiki_thing() const {
        if (!live()) return {};
        if (on_infusion()) return ed().infusion() ? cm::WikiThing{cm::WikiKind::Item, ed().infusion(), {}} : cm::WikiThing{};
        if (slot() == static_cast<int>(chr::Slot::Outfit)) {
            const uint32_t id = ed().outfit();
            if (id && wardrobe)
                for (const ce::WardrobeRow& r : wardrobe->rows())
                    if (r.outfit && r.skin == id) return {cm::WikiKind::Outfit, id, r.name};
            return {};
        }
        const auto on = worn.find(slot());
        uint32_t skin = 0;
        if (on != worn.end()) std::from_chars(on->second.first.data(), on->second.first.data() + on->second.first.size(), skin);
        return skin ? cm::WikiThing{cm::WikiKind::Skin, skin, {}} : cm::WikiThing{};
    }

    static constexpr uint32_t kBundlesHead = UINT32_MAX;   // in found: the line over the bundles
    // The wardrobe's list: what the slot can wear, by what is typed.
    void rescaled() {
        if (!tool) return;
        skins->reset();
        ui->set_emblem_picture(emblem_image(emblem_shown, drawn_side(ui, ui->global<cmtools::Drawn>().get_emblem())));
        if (closet) closet->rescaled();
    }

    void find_skins() {
        using State = ce::CharWardrobe::State;
        const int s = slot();
        const bool infusions = s == kInfusionSlot, any = s >= 0 && s < chr::kSlotCount + 1;
        const std::string query = str(ui->get_skin_filter());
        found = any && wardrobe ? ce::find_in_wardrobe(wardrobe->rows(), 1u << s, query) : std::vector<uint32_t>{};
        const bool hand = is_hand(s), water = tool && ce::is_water_set(ed().weapon_set());
        const bool taken = hand && water && s != static_cast<int>(chr::Slot::MainHand);   // a water weapon needs both hands
        if (hand)
            std::erase_if(found, [&](uint32_t i) { return taken || !ce::fits_water(wardrobe->rows()[i].facts.part, water); });
        found_slot = s;
        const size_t count = found.size();
        const auto bundle = std::find_if(found.begin(), found.end(), [this](uint32_t i) { return ce::is_bundle(wardrobe->rows()[i].facts); });
        if (bundle != found.end()) found.insert(bundle, kBundlesHead);
        icon_rows.clear();
        skins->reset();
        const State state = wardrobe ? wardrobe->state() : State::NoRace;
        const bool listed = state == State::Ready || state == State::NoNames;
        ui->set_skins_note(ss(wardrobe && listed ? wardrobe->note() : std::string()));
        ui->set_skins_need_names(state == State::NoNames && !wardrobe->downloading());
        const chr::Slot at = any ? static_cast<chr::Slot>(s) : chr::Slot::Count;
        const size_t none = infusions && !found.empty() && !wardrobe->rows()[found.front()].skin ? 1 : 0;
        ui->set_skins_count(ss(!listed || !any ? std::string()
                               : infusions     ? std::to_string(count - none) + (count - none == 1 ? " infusion" : " infusions")
                                               : std::to_string(count) + (at == chr::Slot::Outfit ? " outfit" : " skin") + (count == 1 ? "" : "s")));
        ui->set_skins_empty(ss(!listed && wardrobe                                ? wardrobe->note()
                               : !any                                             ? "Pick a slot on the left."
                               : infusions                                        ? "No infusion with that name."
                               : taken                                            ? "A water weapon needs both hands."
                               : at == chr::Slot::Hair || at == chr::Slot::Face   ? "This slot has no skins. Use < and > on the Slot page."
                               : !query.empty()                                   ? (at == chr::Slot::Outfit ? "No outfit with that name." : "No skin with that name for this slot.")
                               : at == chr::Slot::Outfit                          ? "No outfits in this archive."
                                                                                  : "No skins for this slot."));
    }

    void wear(int row) {
        if (!live() || row < 0 || static_cast<size_t>(row) >= found.size() || found[static_cast<size_t>(row)] >= wardrobe->rows().size()) return;
        const ce::WardrobeRow& skin = wardrobe->rows()[found[static_cast<size_t>(row)]];
        if (skin.infusion && skin.fits) return infuse(skin.skin, skin.hint);
        if (skin.infusion) return changed(ce::wardrobe_name(skin) + " does nothing on " + ce::race_label(ed().races()[static_cast<size_t>(ed().race())]) + ".");
        if (!skin.fits)
            return changed(!skin.model ? ce::wardrobe_name(skin) + ": " + (skin.facts.type == castlemist::cmap::SkinFacts::kArmor ? "no race has a piece for it." : "no model was found for it.")
                                       : ce::wardrobe_name(skin) + " is not made for " + ce::race_label(ed().races()[static_cast<size_t>(ed().race())]) + ".");
        ce::SlotRequest rq = request();
        rq.version = 0;   // it was of the weapon before
        rq.kind = skin.outfit ? ce::SourceKind::Outfit : ce::SourceKind::Skin;
        rq.text = std::to_string(skin.skin);
        const std::string name = ce::wardrobe_name(skin);
        trying[slot()] = {rq, name};
        changed("Putting on " + name + "...");
        tool->wear(static_cast<chr::Slot>(slot()), rq);
        view_changed();
    }

    // A skin the dye helper found: into the slot on show when it can go there. "" when it is on its way.
    std::string wear_skin(uint32_t skin) {
        if (!live() || tool->building()) return "Build a character first.";
        const auto facts = castlemist::cmap::skin_facts().find(skin);
        const uint32_t slots = facts == castlemist::cmap::skin_facts().end() ? 0 : ce::wardrobe_slots(facts->second);
        if (!slots) return "There is no place for this skin.";
        const int s = slot() >= 0 && slot() < chr::kSlotCount && (slots >> slot() & 1) ? slot() : std::countr_zero(slots);
        ce::SlotRequest rq = requests[s];
        rq.version = 0;
        rq.kind = ce::SourceKind::Skin;
        rq.text = std::to_string(skin);
        trying[s] = {rq, {}};
        tool->wear(static_cast<chr::Slot>(s), rq);
        view_changed();
        return {};
    }

    // A face code on the character on show.
    void use_code(const std::string& text) {
        if (!tool || tool->building()) return changed("Wait until the character is built.");
        tool->settle();
        castlemist::look::SavedLook look;
        std::string why;
        if (!castlemist::look::read_face_code(text, look, why)) return changed(why);
        const std::string who = ce::saved_look_who(look);
        const std::string now = live() ? ce::race_label(ed().races()[static_cast<size_t>(ed().race())]) : who;
        if (who != now) {
            const std::wstring ask = to_wide("This face code is for a " + who + ". The character on show is a " + now + ".\n\nSwitch to " + who + "?");
            const int answer = MessageBoxW(frame.top, ask.c_str(), L"Face code", MB_YESNO | MB_ICONQUESTION);
            if (!there(this) || tool->building()) return;
            if (answer != IDYES) return changed("The face code was not used: it is for a " + who + ".");
        }
        wear_look(look);
    }
    void wear_look(const castlemist::look::SavedLook& look) {
        tool->settle();
        ce::LookChange to = ce::with_saved_look(ed(), *dat, look);
        if (!to.error.empty()) return changed(to.error);
        const std::string note = str(ui->get_link_note());
        build(to.manifest, to.options, to.outfit, &look, to.extras, "Face code");
        coming_link = wardrobe_link;   // the armor stays
        coming_npc = npc_look;
        link_note = note;
        look_said = "The face code is on." + (to.left_out.empty() ? std::string() : " Not used: " + ce::words_of(to.left_out) + ".");
        ui->set_code_open(false);
        ui->set_face_code("");
    }

    // Whether a look has to wait for the window, for a character on its way or for the game's item data. @p then
    // runs once they are there; the last one that waits is the one.
    bool has_to_wait(std::function<void()> then) {
        if (tool && !ce::wardrobe_links_ready())
            if (const std::string missing = ce::want_wardrobe_links(frame.top); !missing.empty()) return changed(missing), true;
        waiting = nullptr;
        if (tool && !tool->building() && ce::wardrobe_links_ready()) return tool->settle(), false;
        waiting = std::move(then);
        link_wait.start(slint::TimerMode::Repeated, milliseconds(200), [this] {
            if (waiting && !(tool && !tool->building() && ce::wardrobe_links_ready())) return;
            link_wait.stop();
            if (const auto now = std::exchange(waiting, nullptr)) now();
        });
        if (tool && !tool->building()) changed("Reading the game's item data. The look comes right after.");
        return true;
    }

    // An NPC's look (the NPC catalogue's "Wear this look"): its clothes on the race chosen, or all of it.
    void wear_npc(const castlemist::npc::NpcRecord& npc, const std::string& who, bool whole) {
        if (has_to_wait([this, npc, who, whole] { wear_npc(npc, who, whole); })) return;
        const ce::NpcLookChange to = ce::with_npc_look(ed(), npc, whole, race >= 0 ? race : ed().race());
        if (!to.error.empty()) return changed(to.error);
        put_clothes(to, who, whole, (whole ? "Look of " : "Clothes of ") + who);
    }
    // @p step: for undo, "" for another race.
    void put_clothes(const ce::NpcLookChange& to, const std::string& who, bool whole, const std::string& step) {
        const auto numbers = !whole && live() && ed().race() == to.race ? saved_look : std::nullopt;
        race = to.race;
        build(to.manifest, to.options, to.outfit, numbers ? &*numbers : nullptr, nullptr, step);
        coming_npc = NpcLook{who, to.kept};
        link_note = to.said;
        look_said = whole ? "This is the look of " + who + "." : "The clothes of " + who + " are on the " + ce::race_label(ed().races()[static_cast<size_t>(to.race)]) + ".";
        ui->set_page(2);
        ui->set_link_open(false);
    }

    // A wardrobe link on the race chosen, once everything it needs is there.
    void wear_link(const castlemist::chat::LookLink& link, const std::string& step = "Wardrobe link") {
        if (has_to_wait([this, link, step] { wear_link(link, step); })) return;
        const auto& races = ed().races();
        int on = race >= 0 ? race : ed().race();
        const bool chosen = on >= 0;
        if (!chosen) {   // a link has no race; somebody has to wear it
            const auto human = std::find(races.begin(), races.end(), "HumanFemale");
            on = races.empty() ? -1 : human == races.end() ? 0 : static_cast<int>(human - races.begin());
        }
        ce::WardrobeChange to = ce::with_wardrobe_link(ed(), link, on);
        if (!to.error.empty()) return changed(to.error);
        race = on;
        const auto numbers = live() && ed().race() == on ? saved_look : std::nullopt;
        build(to.manifest, to.options, to.outfit, numbers ? &*numbers : nullptr, nullptr, step);
        coming_link = link;
        link_note = to.said;
        look_said = "The wardrobe link is on the " + ce::race_label(races[static_cast<size_t>(on)]) + "." +
                    (chosen ? std::string() : " For another race, pick it on the left and press Rebuild.") +
                    (to.hidden.empty() ? std::string() : " " + to.hidden);
        ui->set_page(2);
        ui->set_link_open(false);
        ui->set_wardrobe_link("");
    }
    void use_link(const std::string& text) {
        std::string why;
        const auto link = ce::read_wardrobe_link(text, why);
        if (!link) return changed(why);
        wear_link(*link);
    }
    void copy_link() {
        if (!live()) return changed("Build a character first.");
        if (!ce::wardrobe_links_ready()) return changed("The game's item data is still being read. Try again in a moment.");
        std::vector<std::string> left_out;
        bool close_dyes = false;
        const auto link = ce::wardrobe_link_on_show(ed(), wardrobe_link, left_out, &close_dyes);
        const std::string text = link ? castlemist::chat::encode_look(*link) : std::string();
        if (text.empty() || !copy_text(frame.top, to_wide(text))) return changed("Could not reach the clipboard.");
        changed("Wardrobe link copied." + (left_out.empty() ? std::string() : " Not in it, as players have no such skin: " + ce::words_of(left_out) + ".") +
                (close_dyes ? " Some colors are no dyes: the link has the closest ones." : ""));
    }

    std::string face_code_on_show(std::string& said) {
        std::vector<std::string> close_to;
        const auto look = live() ? ce::saved_look_on_show(ed(), *dat, saved_look, close_to) : std::nullopt;
        if (!look) return {};
        said = close_to.empty() ? std::string() : " Only close to it: " + ce::words_of(close_to) + ".";
        return castlemist::look::face_code(*look);
    }

    // The race's face sliders. Row by row where the list is the same, as the Ripper's: a new
    // list would end the drag of the slider held.
    void fill_face() {
        std::vector<cmtools::FaceSlider> rows;
        const castlemist::face::SliderSet* set = live() ? ed().face_sliders() : nullptr;
        std::string group;
        if (set)
            for (const castlemist::face::Slider& s : set->sliders) {
                cmtools::FaceSlider o{};
                o.name = ss(s.label);
                if (s.group != group) o.heading = ss(s.group);
                group = s.group;
                o.value = static_cast<int>(std::lround(ed().face_slider(s.name) * 100.0f));
                if (!ed().face_slider_works(s)) o.note = "Does nothing on this face";
                rows.push_back(o);
            }
        if (face->row_count() != rows.size()) return face->set_vector(std::move(rows));
        for (size_t i = 0; i < rows.size(); ++i)
            if (!(*face->row_data(i) == rows[i])) face->set_row_data(i, rows[i]);
    }

    // A slot's change ended (CharCreator::on_changed).
    void slot_changed(int s, const std::string& error) {
        std::string name;
        if (const auto it = trying.find(s); it != trying.end()) {
            name = it->second.second;
            if (error.empty()) {
                if (!name.empty()) {   // a skin of the list; an Apply's own text stays, also what was typed since
                    requests[s] = it->second.first;
                    if (s == slot()) ui->set_source(ss(it->second.first.text));
                }
                worn.erase(s);
                if (it->second.first.kind == ce::SourceKind::Skin) worn[s] = {it->second.first.text, ed().equipped((chr::Slot)s)};
            }
            trying.erase(it);
        }
        if (!error.empty()) return changed(name.empty() ? error : name + ": " + error);
        // A step or Remove: another model is no longer that skin.
        if (const auto it = worn.find(s); it != worn.end() && it->second.second != ed().equipped((chr::Slot)s)) worn.erase(it);
        if (is_hand(s))   // a weapon for both hands took the other one off
            for (const chr::Slot h : kHands)
                if (!ed().equipped(h)) worn.erase(static_cast<int>(h)), requests[static_cast<int>(h)].text.clear();
        std::string said = name.empty() ? std::string() : "Wearing " + name + ".";
        const chr::Slot at = static_cast<chr::Slot>(s);
        if (!said.empty() && at != chr::Slot::Outfit && at >= chr::Slot::Head && ed().outfit_seen()) said += " The outfit hides it.";
        changed(said);
        for (size_t i = 0; i < found.size(); ++i) skins->changed(i);   // which one is worn
    }

    static constexpr chr::Slot kHands[] = {chr::Slot::MainHand, chr::Slot::OffHand, chr::Slot::Shield};
    static bool is_hand(int s) { return std::find(std::begin(kHands), std::end(kHands), static_cast<chr::Slot>(s)) != std::end(kHands); }
    void show_weapon_set(int set) {
        if (!live() || set == ed().weapon_set()) return;
        tool->show_weapon_set(set);
        view_changed();
    }
    // Another weapon set is in the hands (CharCreator::on_weapon_set).
    void weapon_set_shown(const std::string& error) {
        if (!error.empty()) return changed("The weapons stay as they are: " + error + ".");
        hands_changed();
        const int set = ed().weapon_set();
        changed(std::string(ce::weapon_set_label(set)) + (ed().weapon_set_filled(set) ? " is in the hands." : " is empty. Pick Main hand and a weapon to fill it."));
        for (size_t i = 0; i < found.size(); ++i) skins->changed(i);   // which one is worn
    }
    void hands_changed() {
        for (const chr::Slot h : kHands) trying.erase(static_cast<int>(h));
        read_back({std::begin(kHands), std::end(kHands)});
        if (is_hand(found_slot)) found_slot = -1;   // land and water have lists of their own
    }

    // The round pad: it came, went, or has the moves of another stance (CharCreator::on_moves).
    void moves_changed() {
        const auto& p = ui->global<cmtools::MovePadView>();
        pad.open(tool->pad());
        ui->set_moving(tool->moving_about());
        ui->set_move_note(ss(tool->move_note()));
        const castlemist::ripper::MoveModel* const m = tool->moves();
        p.set_has_stances(m && m->stances.size() > 1);
        if (m) p.set_stance(ss(cm::stance_choice(m->setup.stance) + (tool->move_note().empty() ? "" : " (reading)")));
        if (tool->pad()) pad.show_dots(*tool->pad());
        view_changed();
    }
    void pose_picked(int i) {
        if (!live() || i < 0 || static_cast<size_t>(i) >= poses.size()) return;
        const ce::ReadyPose& p = poses[static_cast<size_t>(i)];
        tool->play_clip(p.clip);
        weapon_pose = p.of_weapon ? p.clip : -1;
        if (tool->camera() == CharacterView::Camera::Face) tool->set_camera(CharacterView::Camera::Preview);   // the whole body, to see it
        view_changed();
    }
    // The poses the race has, for the weapon in its hands.
    void fill_poses() {
        std::vector<std::string> clips;
        for (int i = 0; live() && i < ed().clip_count(); ++i) clips.push_back(ed().clip_name(i));
        poses = clips.empty() ? std::vector<ce::ReadyPose>{} : ce::ready_poses(clips, ed().weapon_drawn(), ce::is_water_set(ed().weapon_set()));
        std::vector<slint::SharedString> names;
        for (const ce::ReadyPose& p : poses) names.push_back(ss(p.label));
        castlemist::shell::fill_rows(*pose_names, std::move(names));
        if (weapon_pose < 0 || !live() || tool->clip() != weapon_pose) return;
        for (const ce::ReadyPose& p : poses)
            if (p.of_weapon && p.clip != weapon_pose) tool->play_clip(weapon_pose = p.clip);
    }

    // A random button. The list decides what fits, so it has to be there.
    void random(ce::RandomPick what) {
        if (!live()) return;
        using State = ce::CharWardrobe::State;
        if (!wardrobe || (wardrobe->state() != State::Ready && wardrobe->state() != State::NoNames))
            return changed(wardrobe ? wardrobe->note() : std::string());
        picked_what = what;
        tool->randomize(what, wardrobe->rows());
        view_changed();
    }
    void undo(bool again) {
        if (again) tool->redo();
        else tool->undo();
        view_changed();
    }
    // The character is as it was at another step (CharCreator::on_undone).
    void undone(const std::string& what, bool again, const std::string& error) {
        if (!error.empty()) return changed((again ? "Could not redo: " : "Could not undo: ") + error + ".");
        const auto kept = std::static_pointer_cast<const Kept>(tool->kept());
        const Kept now = kept ? *kept : Kept{};
        saved_look = now.saved_look;
        wardrobe_link = now.wardrobe_link;
        npc_look = now.npc_look;
        link_note = now.link_note;
        ui->set_link_note(ss(wardrobe_link || npc_look ? link_note : std::string()));
        trying.clear();
        if (std::exchange(on_race, ed().race()) != ed().race()) {
            race = ed().race();
            requests.clear();
            source_slot = -1;
            wardrobe->load(ed());
        }
        std::vector<chr::Slot> all;
        for (int i = 0; i < chr::kSlotCount; ++i) all.push_back(static_cast<chr::Slot>(i));
        read_back(all);
        if (is_hand(found_slot)) found_slot = -1;   // another weapon set can be in the hands
        changed((again ? "Redone: " : "Undone: ") + what + ".");
        for (size_t i = 0; i < found.size(); ++i) skins->changed(i);   // which one is worn
    }
    // Undo stopped what was still being read (CharCreator::on_stopped).
    void stopped(std::optional<chr::Slot> at) {
        if (at) trying.erase(static_cast<int>(*at));
        else infusion_said.clear();
        changed("Stopped. The character stays as it was.");
    }

    // What the slots @p at say now, from the editor; the names of what is on them.
    std::string read_back(const std::vector<chr::Slot>& at) {
        std::string names;
        for (const chr::Slot s : at) {
            const int i = static_cast<int>(s);
            const ce::SlotRequest* now = ed().equipped(s) ? ed().request(s) : nullptr;
            worn.erase(i);
            if (now) requests[i] = *now;
            else requests[i].text.clear();
            if (i == source_slot) ui->set_source(ss(requests[i].text));
            if (!now || (now->kind != ce::SourceKind::Skin && now->kind != ce::SourceKind::Outfit)) continue;
            if (now->kind == ce::SourceKind::Skin) worn[i] = {now->text, ed().equipped(s)};
            const auto row = std::find_if(wardrobe->rows().begin(), wardrobe->rows().end(), [&](const ce::WardrobeRow& r) {
                return !r.infusion && r.outfit == (now->kind == ce::SourceKind::Outfit) && std::to_string(r.skin) == now->text;
            });
            if (row != wardrobe->rows().end() && s != chr::Slot::Back) names += (names.empty() ? "" : " and ") + ce::wardrobe_name(*row);
        }
        return names;
    }

    // What a random pick or the dye helper put on (CharCreator::on_picked).
    void picked(const std::vector<chr::Slot>& at, const std::string& error) {
        const std::string names = read_back(at);
        std::string said;
        if (at.empty()) said = error.empty() ? "Nothing was changed." : "Nothing picked: " + error + ".";
        else if (!picked_what) said = "The dyes are on.";
        else if (*picked_what == ce::RandomPick::Weapons) said = "Random weapons: " + names + ".";
        else if (*picked_what == ce::RandomPick::Look) said = "A random look.";
        else if (*picked_what == ce::RandomPick::Dyes) said = "Random dyes.";
        else if (ed().outfit_seen()) said = "A random outfit: " + names + ".";
        else said = "Random armor.";
        if (!at.empty() && !error.empty()) said += " Not changed: " + error + ".";
        dyes_character_changed(error);
        changed(said);
        for (size_t i = 0; i < found.size(); ++i) skins->changed(i);   // which one is worn
    }

    // The pane's buttons, its line, and the clip's place.
    void view_changed() {
        ui->set_can_undo(tool->can_undo());
        ui->set_can_redo(tool->can_redo());
        ui->set_undo_tip(ss(tool->undo_tip()));
        ui->set_redo_tip(ss(tool->redo_tip()));
        ui->set_view_mode(static_cast<int>(tool->mode()));
        ui->set_camera(static_cast<int>(tool->camera()));
        ui->set_grid_ok(tool->has_grid());
        ui->set_view_grid(tool->grid());
        ui->set_ground(tool->ground().on);
        ui->set_ground_slope(static_cast<int>(tool->ground().slope));
        ui->set_ground_turn(static_cast<int>(tool->ground().turn));
        ui->set_ground_step(static_cast<int>(tool->ground().step));
        ui->set_combat_ok(tool->has_combat_look());
        ui->set_in_combat(tool->in_combat());
        ui->set_view_skeleton(tool->skeleton());
        const bool two = closet && closet->comparing();
        if (two && tool->moving_about()) return tool->move_about(false);   // the other one can't follow; this comes again
        if (closet) closet->pose_changed();
        ui->set_preview_busy(tool->busy() || (two && closet->side()->busy()));
        ui->set_preview_note(ss(two && !tool->busy() ? closet->note() : tool->note()));
        ui->set_clip_name(ss(live() && tool->clip() >= 0 ? ed().clip_label(tool->clip()) : std::string()));
        ui->set_has_clip(live() && tool->clip() >= 0);
        const auto pose = std::find_if(poses.begin(), poses.end(), [this](const ce::ReadyPose& p) { return p.clip == tool->clip(); });
        ui->set_pose(live() && pose != poses.end() ? static_cast<int>(pose - poses.begin()) : -1);
        ui->set_playing(tool->playing());
        frame_changed();
        if (!tool->playing()) frame_tick.stop();
        else if (!frame_tick.running())
            frame_tick.start(slint::TimerMode::Repeated, milliseconds(33), [this] { frame_changed(); });
    }

    void frame_changed() {
        const int frames = tool->frame_count(), at = tool->frame();
        ui->set_frame_count(frames);
        ui->set_frame(at);
        ui->set_frame_text(ss(ce::frame_text(at, frames)));
        follow_sounds();
    }

    void follow_sounds() {
        tool->follow_sounds();
        show_sounds(*ui, tool->sound_note());
    }

    // Changes the character at once: a step for undo, then everything is read again.
    void edit(const std::function<void(ce::Editor&)>& fn) {
        tool->edit(fn);
        changed();
    }

    // The versions of the weapon in the slot, and the place of the one on show.
    std::pair<std::vector<castlemist::extract::ItemVersion>, size_t> versions_on_show() {
        const int s = slot();
        if (!live() || s < 0 || s >= chr::kSlotCount || !chr::is_socket_slot((chr::Slot)s)) return {};
        auto list = ed().versions((chr::Slot)s);
        const ce::SlotRequest* on = ed().request((chr::Slot)s);
        for (size_t i = 0; on && on->version && i < list.size(); ++i)
            if (list[i].letter == on->version) return {std::move(list), i};
        return {std::move(list), 0};
    }

    // Everything the window shows, from the editor and the surface.
    void changed(const std::string& message = {}) {
        const auto& races = ed().races();
        if (race < 0) race = ed().race();
        ui->set_race_name(ss(race >= 0 && race < (int)races.size() ? ce::race_label(races[(size_t)race]) : std::string()));
        ui->set_live(live());
        ui->set_weapon_set(live() ? ed().weapon_set() : 0);
        for (int i = 0; i < ce::kWeaponSets; ++i) weapon_sets->set_row_data(static_cast<size_t>(i), live() && ed().weapon_set_filled(i));
        ui->set_export_note(ss(live() ? ce::not_in_files(ed()) : std::string()));
        fill_poses();
        slots->reset();
        draws->reset();
        const int s = slot();
        const bool any = s >= 0 && s < chr::kSlotCount;
        const ce::SlotRequest rq = any ? request() : ce::SlotRequest{};
        if (s != source_slot) {   // each slot keeps its own text
            source_slot = s;
            ui->set_source(ss(rq.text));
        }
        ui->set_slot_name(ss(any ? chr::slot_label((chr::Slot)s) : on_infusion() ? "Infusion" : ""));
        ui->set_socket_slot(any && chr::is_socket_slot((chr::Slot)s));
        ui->set_kind_name(ss(ce::source_label(rq.kind)));
        ui->set_wield_name(rq.wield == (int)chr::Wield::Stowed ? "Stowed" : "Held");
        const auto [versions, version] = versions_on_show();
        ui->set_version_name(ss(versions.size() > 1 ? versions[version].name : std::string()));
        ui->set_socket_name(ss(rq.socket));
        ui->set_grip_name(ss(rq.grip));
        ui->set_item_pose(rq.item_pose);
        ui->set_note(ss(any ? ed().note((chr::Slot)s) : std::string()));
        ui->set_piece_can_hide(any && live() && ce::Editor::can_hide((chr::Slot)s) && ed().equipped((chr::Slot)s));
        ui->set_piece_seen(!any || ed().piece_shown((chr::Slot)s));
        ui->set_piece_seen_text(s == (int)chr::Slot::Outfit ? "Show the outfit" : "Show this piece");
        ui->set_outfit_headgear(s == (int)chr::Slot::Outfit && live() && ed().outfit_has_helm());
        ui->set_outfit_headgear_on(ed().outfit_helm_shown());
        wiki.pick(wiki_thing());
        const auto swatch = [](std::optional<ce::Rgb> c) { return c ? slint::Color::from_rgb_uint8(c->r, c->g, c->b) : slint::Color{}; };
        const std::optional<ce::Rgb> piece = any ? ed().piece_color((chr::Slot)s) : std::nullopt;
        ui->set_piece_set(piece.has_value());
        ui->set_piece_swatch(swatch(piece));
        ui->set_skin_set(ed().skin_tone().has_value());
        ui->set_skin_swatch(swatch(ed().skin_tone()));
        ui->set_emblem_place(live() && !tool->building() && ed().takes_emblem());
        ui->set_emblem_set(ed().emblem().any());
        if (emblem_shown != ed().emblem_picture()) {
            emblem_shown = ed().emblem_picture();
            ui->set_emblem_picture(emblem_image(emblem_shown, drawn_side(ui, ui->global<cmtools::Drawn>().get_emblem())));
        }
        std::string status = message;
        if (status.empty())
            status = tool->building() ? "Building the character..." : !live() ? "Choose a race, then Build." : any ? ed().status((chr::Slot)s) : on_infusion() ? "An infusion changes the body and what is worn on it, not weapons and back items." : "Pick a slot to change what it holds.";
        ui->set_status(ss(status));
        if (s != found_slot) find_skins();
        fill_face();
        view_changed();
        if (closet) closet->character_changed();
        dyes_character_changed();
    }

    // A look of the closet: everything of it, or its clothes.
    void wear_saved(const ce::ClosetChange& to, const std::string& said) {
        ui->invoke_take_keys();
        build(to.manifest, to.options, to.outfit, nullptr, to.extras, "Look from the closet");
        look_said = said;
    }

    void ready() {
        tool = std::make_unique<ce::CharCreator>(frame.top, *dat);
        if (!tool->error().empty()) {
            const std::string why = "No 3D view: " + tool->error() + ".";
            tool.reset();
            ui->set_status(ss(why));
            return;
        }
        tool->set_camera(CharacterView::saved_camera());
        tool->on_change = [this] { view_changed(); };
        tool->on_emptied = [this] { changed(tool->note()); };
        tool->on_changed = [this](chr::Slot s, const std::string& error) { slot_changed(static_cast<int>(s), error); };
        tool->on_infused = [this](const std::string& error) { infused(error); };
        tool->on_emblem = [this](const std::string& error) { emblem_on(error); };
        tool->on_picked = [this](const std::vector<chr::Slot>& at, const std::string& error) { picked(at, error); };
        tool->on_built = [this](const std::string& error, const std::vector<std::string>& notes) { built(error, notes); };
        tool->on_undone = [this](const std::string& what, bool again, const std::string& error) { undone(what, again, error); };
        tool->on_stopped = [this](std::optional<chr::Slot> at) { stopped(at); };
        tool->on_weapon_set = [this](const std::string& error) { weapon_set_shown(error); };
        tool->on_moves = [this] { moves_changed(); };
        tool->on_moved = [this] {
            if (tool->pad()) pad.show_dots(*tool->pad());
        };
        tool->on_export_said = [this](const std::string& text) { ui->set_status(ss(text)); };
        tool->on_export_busy = [this] { ui->set_export_busy(tool->exporter().busy()); };
        tool->exporter().set_combine(ui->get_combine());   // as they were set, for another archive too
        tool->exporter().set_hide_covered(ui->get_hide_covered());
        ui->set_export_busy(false);
        moves_changed();
        tool->on_key = [this](WPARAM key) {
            const auto down = [](int vk) { return GetKeyState(vk) < 0; };
            if ((key != 'Z' && key != 'Y') || !down(VK_CONTROL) || down(VK_MENU)) return false;
            frame.later([this, again = key == 'Y' || down(VK_SHIFT)] {
                if (tool) undo(again);
            });
            return true;
        };
        wardrobe = std::make_unique<ce::CharWardrobe>(*dat);
        wardrobe->on_rows = [this] { find_skins(); };
        wardrobe->on_icons = [this](const std::vector<uint32_t>& came) {
            for (uint32_t skin : came)
                if (const auto it = icon_rows.find(skin); it != icon_rows.end()) {
                    const size_t row = it->second;
                    icon_rows.erase(it);
                    skins->changed(row);
                }
        };
        find_skins();
        if (ed().races().empty()) return changed("No playable race in this archive's Composite file.");
        closet = std::make_unique<ClosetPanel>(ui, ClosetHost{frame.top, dat, tool.get(), [this](const std::string& s) { changed(s); },
                                                              [this](const ce::ClosetChange& to, const std::string& said) { wear_saved(to, said); },
                                                              [this] { sync(); }});
        changed();
        if (pending) {
            const auto [m, look, outfit] = std::move(*pending);
            pending.reset();
            const auto numbers = coming_look;
            build(m, look, outfit, numbers ? &*numbers : nullptr);
        }
    }

    // The character from before, from the files that are open now. It stays kept where they cannot build it.
    void bring_back() {
        if (!kept) return kept_wait.stop();
        if (!tool || tool->building()) return;
        const auto comp = tool->live() || ed().races().empty() ? nullptr : ed().composite_file();
        if (tool->live()) kept.reset();   // another one was built meanwhile
        const std::string race_key = kept ? kept->race + kept->gender : std::string();
        if (!comp || !comp->race(race_key)) {
            kept_wait.stop();
            if (kept) changed("This Gw2.dat does not have the race of your character. It comes back when you open one that does.");
            return;
        }
        if (!ce::wardrobe_links_ready()) return;   // its armor is found with the index: the timer asks again
        kept_wait.stop();
        const ce::ClosetChange to = ce::with_closet_look(*kept, *comp);
        if (!to.error.empty()) return changed(to.error);
        build(to.manifest, to.options, to.outfit, nullptr, to.extras, "Another Gw2.dat");
        look_said = "Another Gw2.dat was opened. Your character is made from it now." +
                    (to.left_out.empty() ? std::string() : " Not in these files: " + ce::words_of(to.left_out) + ".");
    }

    // Another archive is in *dat now: the lists and what is being read are the old one's. They go, the
    // window starts over, and the character on show is made again from the new files.
    void archive_changed() {
        if (!tool) return;   // not ready yet: nothing read
        if (live())
            if (auto look = ce::closet_look_on_show(ed())) kept = std::move(*look);
        frame_tick.stop();
        building.clear();
        look_said.clear();
        saved_look.reset();
        coming_look.reset();
        wardrobe_link.reset();
        coming_link.reset();
        npc_look.reset();
        coming_npc.reset();
        waiting = nullptr;
        ui->set_link_note("");
        trying.clear();
        requests.clear();
        worn.clear();
        icon_rows.clear();
        found.clear();
        found_slot = race = on_race = source_slot = -1;
        close_photo_of(frame.top);   // it shows the character that goes now
        closet.reset();
        close_dyes_of(frame.top);
        wardrobe.reset();
        tool.reset();
        ready();
        sync();
        if (!tool) return;
        changed(!kept ? "Another Gw2.dat was opened. Choose a race, then Build." : "Another Gw2.dat was opened. Your character waits for its index.");
        if (!kept) return;
        kept_wait.start(slint::TimerMode::Repeated, milliseconds(300), [this] {
            frame.later([this] { bring_back(); });
        });
        bring_back();
    }

    void sync() {
        if (!tool || !frame.top) return;
        const RECT r = frame.rect(ui->window().scale_factor(), ui->get_host_x(), ui->get_host_y(), ui->get_host_w(), ui->get_host_h());
        const bool two = closet && closet->comparing();
        if (IsIconic(frame.top) || r.right - r.left < 8 || r.bottom - r.top < 8) return two ? closet->hide() : tool->hide();
        if (two) closet->place(r);
        else tool->place(r);
    }

    // A choice from a native popup menu at (x, y) of this window.
    int pick(float x, float y, const std::vector<std::string>& items, int current) {
        ui->invoke_take_keys();
        return pick_from_menu(frame.top, ui->window().scale_factor(), x, y, items, current);
    }

    // The colour dialog; nullopt when cancelled.
    std::optional<ce::Rgb> choose(std::optional<ce::Rgb> start) {
        static COLORREF custom[16] = {};
        CHOOSECOLORW cc{};
        cc.lStructSize = sizeof cc;
        cc.hwndOwner = frame.top;
        cc.lpCustColors = custom;
        cc.rgbResult = start ? RGB(start->r, start->g, start->b) : RGB(255, 255, 255);
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (!ChooseColorW(&cc)) return std::nullopt;
        return ce::Rgb{GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult)};
    }

    Gw2Dat* dat = nullptr;

    void wire() {
        slots->count = [this] { return tool && live() ? (size_t)chr::kSlotCount + 1 : size_t(0); };
        slots->make = [this](size_t i) {
            if (i == (size_t)kInfusionSlot) return table_row({"Infusion", ed().infusion() ? infusion_name(ed().infusion()) : std::string("-")}, !ed().infusion());
            const uint32_t m = ed().equipped((chr::Slot)i);
            const bool seen = ed().piece_shown((chr::Slot)i);
            return table_row({chr::slot_label((chr::Slot)i), !m ? std::string("-") : seen ? ed().model_label(m) : "hidden  " + ed().model_label(m)}, m == 0 || !seen);
        };
        ui->set_slots(slots);
        draws->count = [this] { return tool ? (size_t)ed().draw_count() : size_t(0); };
        draws->make = [this](size_t i) {
            const bool hidden = ed().draw_hidden((int)i);
            return table_row({ed().draw_label((int)i), hidden ? "hidden" : "shown"}, hidden);
        };
        ui->set_draws(draws);
        ui->set_face_sliders(face);
        skins->count = [this] { return found.size(); };
        skins->make = [this](size_t i) {
            cmtools::SkinRow r{};
            if (found[i] == kBundlesHead) {
                r.head = true;
                r.name = "Bundles";
                r.detail = "Things you pick up and hold";
                return r;
            }
            if (!wardrobe || found[i] >= wardrobe->rows().size()) return r;
            const ce::WardrobeRow& skin = wardrobe->rows()[found[i]];
            r.name = ss(ce::wardrobe_name(skin));
            r.detail = ss(ce::wardrobe_detail(skin, ed().race() >= 0 ? ce::race_label(ed().races()[(size_t)ed().race()]) : ""));
            r.dim = !skin.fits;
            const auto on = worn.find(found_slot);
            r.worn = skin.infusion ? ed().infusion() == skin.skin : skin.outfit ? ed().outfit() == skin.skin : on != worn.end() && on->second.first == std::to_string(skin.skin);
            if (const ce::WardrobeIcon* icon = wardrobe->icon(skin, drawn_side(ui, ui->global<cmtools::Drawn>().get_skin()))) {
                r.picture = to_image(*icon);
            } else {
                icon_rows[skin.icon_key()] = i;
            }
            return r;
        };
        ui->set_skins(skins);
        // A list has the keyboard itself, for its arrows.
        const auto act_in_list = [this](std::function<void(CharEditWin&)> fn) {
            frame.later([this, fn = std::move(fn)] {
                if (tool) fn(*this);
            });
        };
        // A button has none: it goes from a text field to the window, whose Ctrl+Z is the character's.
        const auto act = [this, act_in_list](std::function<void(CharEditWin&)> fn) {
            ui->invoke_take_keys();
            act_in_list(std::move(fn));
        };
        ui->on_race_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                std::vector<std::string> labels;
                for (const std::string& name : ed().races()) labels.push_back(ce::race_label(name));
                const int r = pick(x, y, labels, race);
                if (!there(this)) return;
                if (r >= 0) race = r;
                changed();
            });
        });
        ui->on_build([act] {
            act([](CharEditWin& w) {
                if (w.race < 0) return w.changed("Choose a race first.");
                w.tool->settle();
                // Another race for a character dressed by a wardrobe link or as an NPC: the clothes come along.
                if (w.npc_look && w.live() && w.race != w.ed().race() && ce::wardrobe_links_ready()) {
                    const std::string who = w.npc_look->who;
                    const ce::NpcLookChange to = ce::with_clothes_on(w.ed(), w.npc_look->kept, w.race);
                    return to.error.empty() ? w.put_clothes(to, who, false, "") : w.changed(to.error);
                }
                if (w.wardrobe_link && w.live() && w.race != w.ed().race() && ce::wardrobe_links_ready()) {
                    std::vector<std::string> left_out;
                    return w.wear_link(ce::wardrobe_link_on_show(w.ed(), w.wardrobe_link, left_out).value_or(*w.wardrobe_link), "");
                }
                std::string error;
                w.building.clear();
                w.look_said.clear();
                w.coming_look.reset();
                w.coming_link.reset();
                w.coming_npc.reset();
                if (!w.tool->build(w.race, error)) return w.changed("Could not build: " + error);
                w.changed();
            });
        });
        ui->on_clip_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!live()) return;
                std::vector<std::string> items = {"Bind pose"};
                for (int i = 0; i < ed().clip_count(); ++i) items.push_back(ed().clip_label(i));
                const int r = pick(x, y, items, tool->clip() + 1);
                if (r < 0 || !there(this) || !live()) return;
                tool->play_clip(r - 1);
                view_changed();
            });
        });
        ui->on_play_toggled([act] { act([](CharEditWin& w) { w.tool->toggle_playing(); w.view_changed(); }); });
        ui->on_frame_moved([this](int f, bool) {
            if (!tool) return;
            tool->pause_on_frame(f);   // live while dragging
            view_changed();
        });
        ui->on_view_mode_picked([act](int m) {
            act([m](CharEditWin& w) {
                w.tool->set_mode(static_cast<ce::PaneMode>(m));
                w.view_changed();
            });
        });
        ui->on_ground_toggled([act] {
            act([](CharEditWin& w) {
                castlemist::extract::SlopedGround g = w.tool->ground();
                g.on = !g.on;
                if (g.on && g.slope == 0.0f && g.step == 0.0f) g.slope = 20.0f;
                w.tool->set_ground(g);
                w.view_changed();
            });
        });
        ui->on_in_combat_toggled([act] {
            act([](CharEditWin& w) {
                w.tool->set_in_combat(!w.tool->in_combat());
                w.view_changed();
            });
        });
        ui->on_ground_moved([this](int slope, int turn, int step) {
            if (!tool) return;
            tool->set_ground({true, static_cast<float>(slope), static_cast<float>(turn), static_cast<float>(step)});
            view_changed();
        });
        ui->on_view_grid_toggled([act] { act([](CharEditWin& w) { w.tool->set_grid(!w.tool->grid()); w.view_changed(); }); });
        ui->on_view_skeleton_toggled([act] { act([](CharEditWin& w) { w.tool->set_skeleton(!w.tool->skeleton()); w.view_changed(); }); });
        ui->on_view_reset([act] { act([](CharEditWin& w) { w.tool->reset_view(); }); });
        ui->on_camera_picked([act](int c) {
            act([c](CharEditWin& w) {
                if (!c && w.closet && w.closet->comparing()) return w.changed("Two looks turn together with Game preview and Face only.");
                w.tool->set_camera(camera_picked(c));
                w.view_changed();
            });
        });
        ui->on_page_shown([act](int page) {
            act([page](CharEditWin& w) {
                if (page != 3 || !w.live() || !first_look_at_a_face()) return;
                w.tool->set_camera(CharacterView::Camera::Face);
                w.view_changed();
            });
        });
        ui->on_photo_mode([act] {
            act([](CharEditWin& w) {
                if (w.tool->live()) open_photo_window(w.frame.top, w.tool->photo());
            });
        });
        wire_sounds(*this);
        ui->on_speed_moved([this](int v, bool) {
            ui->set_speed(v);
            if (tool) tool->set_speed((float)v / 100.0f);
        });
        ui->on_slot_picked([act_in_list](int) { act_in_list([](CharEditWin& w) { w.changed(); }); });
        ui->on_kind_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool || slot() < 0) return;
                std::vector<std::string> items;
                for (int k = 0; k < (int)ce::SourceKind::Count; ++k) items.push_back(ce::source_label((ce::SourceKind)k));
                const int s = slot(), r = pick(x, y, items, (int)request().kind);
                if (!there(this) || slot() != s) return;
                if (r >= 0) request().kind = (ce::SourceKind)r;
                changed();
            });
        });
        ui->on_source_edited([this](slint::SharedString t) {
            if (slot() >= 0) request().text = str(t);
        });
        ui->on_apply([act] {
            act([](CharEditWin& w) {
                if (w.slot() < 0) return;
                w.request().text = str(w.ui->get_source());
                if (std::string why; const auto link = ce::read_wardrobe_link(w.request().text, why)) {   // it is for all slots
                    w.request().text.clear();
                    w.ui->set_source("");
                    return w.wear_link(*link);
                }
                if (w.on_infusion()) {
                    const uint32_t id = static_cast<uint32_t>(std::strtoul(w.request().text.c_str(), nullptr, 10));
                    return id ? w.infuse(id) : w.changed("Type an infusion's item number, or pick one in the Wardrobe.");
                }
                if (ce::parse_pasted(w.request().text).kind == ce::Pasted::Kind::OutfitLink && w.slot() != (int)chr::Slot::Outfit) {
                    const std::string link = w.request().text;   // it says itself where it goes
                    w.ui->set_slot((int)chr::Slot::Outfit);
                    w.request().text = link;
                    w.changed();
                }
                if (const ce::SlotRequest* on = w.ed().request((chr::Slot)w.slot()); !on || on->kind != w.request().kind || on->text != w.request().text)
                    w.request().version = 0;   // it was of the weapon before
                w.trying[w.slot()] = {w.request(), {}};
                w.tool->wear((chr::Slot)w.slot(), w.request());
                w.view_changed();
            });
        });
        ui->on_step([act](int dir) {
            act([dir](CharEditWin& w) {
                if (w.slot() < 0) return;
                if (w.on_infusion()) return w.changed("Pick an infusion in the Wardrobe list.");
                w.trying.erase(w.slot());
                w.tool->step((chr::Slot)w.slot(), dir);
                w.view_changed();
            });
        });
        ui->on_remove_piece([act] {
            act([](CharEditWin& w) {
                if (w.slot() < 0) return;
                if (w.on_infusion()) return w.infuse(0);
                w.trying.erase(w.slot());
                w.tool->remove((chr::Slot)w.slot());
                w.view_changed();
            });
        });
        // Wielding: the slot's request changes; a weapon already equipped is equipped again with it.
        const auto rewield = [](CharEditWin& w) {
            const chr::Slot s = (chr::Slot)w.slot();
            if (!w.ed().equipped(s)) return w.changed();
            w.request().text = std::to_string(w.ed().equipped(s));
            w.request().kind = ce::SourceKind::ModelFile;
            w.ui->set_source(ss(w.request().text));
            w.trying.erase(w.slot());
            w.tool->wear(s, w.request());
            w.view_changed();
        };
        ui->on_face_slider_moved([this](int i, int v, bool let_go) {   // live while dragging
            const castlemist::face::SliderSet* set = live() ? ed().face_sliders() : nullptr;
            if (!set || i < 0 || static_cast<size_t>(i) >= set->sliders.size()) return;
            tool->edit([&, name = set->sliders[static_cast<size_t>(i)].name](ce::Editor& e) { e.set_face_slider(name, static_cast<float>(v) / 100.0f); }, !let_go);
            fill_face();
            view_changed();
        });
        ui->on_face_reset([act] {
            act([](CharEditWin& w) {
                if (!w.live()) return;
                w.edit([](ce::Editor& e) { e.reset_face(); });
            });
        });
        ui->on_face_code_use([act] { act([](CharEditWin& w) { w.use_code(str(w.ui->get_face_code())); }); });
        ui->on_face_code_file([this] {
            frame.later([this] {
                if (!tool) return;
                wchar_t path[2048] = L"";
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = frame.top;
                ofn.lpstrTitle = L"Open a face code";
                ofn.lpstrFilter = L"Text files (*.txt)\0*.txt\0All files\0*.*\0";
                ofn.lpstrFile = path;
                ofn.nMaxFile = 2048;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
                if (!GetOpenFileNameW(&ofn) || !there(this)) return;
                use_code(ce::face_code_file(path));
            });
        });
        ui->on_face_code_copy([act] {
            act([](CharEditWin& w) {
                std::string said;
                const std::string code = w.face_code_on_show(said);
                if (code.empty()) return w.changed("Build a character first.");
                w.changed(copy_text(w.frame.top, to_wide(code)) ? "Face code copied." + said : "Could not reach the clipboard.");
            });
        });
        ui->on_skin_filter_edited([this](slint::SharedString) { find_skins(); });
        ui->on_skin_picked([act_in_list](int i) { act_in_list([i](CharEditWin& w) { w.wear(i); }); });
        ui->on_outfit_headgear_toggled([act](bool on) {
            act([on](CharEditWin& w) { w.edit([on](ce::Editor& e) { e.show_outfit_helm(on); }); });
        });
        wiki.join(ui->global<cmtools::Wiki>());
        ui->on_wardrobe_link_use([act] { act([](CharEditWin& w) { w.use_link(str(w.ui->get_wardrobe_link())); }); });
        ui->on_from_npc([act] { act([](CharEditWin& w) { open_npc_window(GetWindow(w.frame.top, GW_OWNER)); }); });
        ui->on_wardrobe_link_copy([act] { act([](CharEditWin& w) { w.copy_link(); }); });
        ui->on_piece_seen_toggled([act](bool on) {
            act([on](CharEditWin& w) {
                if (w.slot() < 0 || w.on_infusion()) return;
                w.edit([on, s = static_cast<chr::Slot>(w.slot())](ce::Editor& e) { e.show_piece(s, on); });
            });
        });
        ui->on_skins_get_names([act] { act([](CharEditWin& w) { w.wardrobe->download_names(); }); });
        ui->on_wield_open([this, rewield](float x, float y) {
            frame.later([this, x, y, rewield] {
                if (!tool || slot() < 0) return;
                const int s = slot(), r = pick(x, y, {"Held", "Stowed"}, request().wield);
                if (r < 0 || !there(this) || slot() != s) return;
                request().wield = r;
                rewield(*this);
            });
        });
        ui->on_version_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                const auto [versions, on] = versions_on_show();
                std::vector<std::string> items;
                for (const auto& v : versions) items.push_back(v.name);
                if (items.empty()) return;
                const int s = slot();
                const uint32_t model = ed().equipped((chr::Slot)s);
                const int r = pick(x, y, items, (int)on);
                if (r < 0 || !there(this) || !live() || slot() != s || ed().equipped((chr::Slot)s) != model) return;
                trying.erase(s);
                tool->wear((chr::Slot)s, ed().with_version((chr::Slot)s, versions[(size_t)r].letter));
                view_changed();
            });
        });
        const auto bone_menu = [this, rewield](float x, float y, bool socket) {
            frame.later([this, x, y, socket, rewield] {
                if (!tool || slot() < 0) return;
                std::vector<std::string> items = {"Automatic"};
                for (std::string& b : socket ? ed().socket_bones() : ed().grip_bones((chr::Slot)slot())) items.push_back(std::move(b));
                const auto field = [this, socket]() -> std::string& { return socket ? request().socket : request().grip; };
                int current = 0;
                for (size_t i = 1; i < items.size(); ++i)
                    if (items[i] == field()) current = (int)i;
                // The menu runs messages: the character, the slot and what is asked for can be others after it.
                const int s = slot(), r = pick(x, y, items, current);
                if (r < 0 || !there(this) || slot() != s) return;
                field() = r == 0 ? std::string() : items[(size_t)r];
                rewield(*this);
            });
        };
        ui->on_socket_open([bone_menu](float x, float y) { bone_menu(x, y, true); });
        ui->on_grip_open([bone_menu](float x, float y) { bone_menu(x, y, false); });
        ui->on_item_pose_toggled([act, rewield](bool on) {
            act([on, rewield](CharEditWin& w) {
                if (w.slot() < 0) return;
                w.request().item_pose = on;
                rewield(w);
            });
        });
        ui->on_piece_colour([act] {
            act([](CharEditWin& w) {
                if (w.slot() < 0) return;
                if (w.on_infusion()) return w.changed("An infusion has its own colors.");
                const chr::Slot s = (chr::Slot)w.slot();
                std::string error;
                const std::optional<ce::Rgb> c = w.choose(w.ed().piece_color(s));
                if (!there(&w)) return;
                if (c) w.tool->edit([&](ce::Editor& e) { e.set_piece_color(s, c, error); });
                w.changed(error);
            });
        });
        ui->on_piece_reset([act] {
            act([](CharEditWin& w) {
                if (w.slot() < 0 || w.on_infusion()) return;
                w.edit([s = static_cast<chr::Slot>(w.slot())](ce::Editor& e) {
                    std::string error;
                    e.set_piece_color(s, std::nullopt, error);
                });
            });
        });
        ui->on_skin_colour([act] {
            act([](CharEditWin& w) {
                const std::optional<ce::Rgb> c = w.choose(w.ed().skin_tone());
                if (!there(&w)) return;
                w.edit([&](ce::Editor& e) {
                    if (c) e.set_skin_tone(c);
                });
            });
        });
        ui->on_skin_reset([act] { act([](CharEditWin& w) { w.edit([](ce::Editor& e) { e.set_skin_tone(std::nullopt); }); }); });
        ui->on_emblem_choose([act] {
            act([](CharEditWin& w) {
                open_emblem_window_for(&kCreatorEmblem, w.ed().emblem(), [](const castlemist::character::GuildEmblem& e) {
                    if (!open || !open->tool || !open->live()) return std::string("There is no character to put it on.");
                    if (!open->ed().takes_emblem()) return std::string("Nothing the character wears shows an emblem.");
                    open->tool->wear_emblem(e);
                    return std::string("The character wears it now.");
                });
            });
        });
        ui->on_emblem_off([act] { act([](CharEditWin& w) { w.tool->wear_emblem({}); }); });
        ui->on_draw_toggled([act_in_list](int i) {
            act_in_list([i](CharEditWin& w) { w.edit([i](ce::Editor& e) { e.hide_draw(i, !e.draw_hidden(i)); }); });
        });
        ui->on_show_all([act] {
            act([](CharEditWin& w) { w.edit([](ce::Editor& e) { e.show_all_draws(); }); });
        });
        ui->on_random([act](int what) { act([what](CharEditWin& w) { w.random(static_cast<ce::RandomPick>(what)); }); });
        ui->on_dye_helper([act] {
            act([](CharEditWin& w) {
                open_dyes_window(w.frame.top, [] { return open ? open->tool.get() : nullptr; }, [] {
                    if (open) open->picked_what.reset();
                }, [](uint32_t skin) { return open ? open->wear_skin(skin) : std::string("Build a character first."); });
            });
        });
        ui->set_weapon_sets(weapon_sets);
        ui->on_weapon_set_picked([act](int set) { act([set](CharEditWin& w) { w.show_weapon_set(set); }); });
        ui->set_poses(pose_names);
        ui->on_pose_picked([act](int i) { act([i](CharEditWin& w) { w.pose_picked(i); }); });
        ui->on_move_toggled([act] {
            act([](CharEditWin& w) {
                if (w.closet && w.closet->comparing()) return w.changed("Two looks side by side cannot walk. Close the comparison first.");
                w.tool->move_about(!w.tool->moving_about());
            });
        });
        pad.start([this]() -> const cmtools::MovePadView& { return ui->global<cmtools::MovePadView>(); }, [this] { return tool ? tool->pad() : nullptr; },
                  [this](float right, float ahead) {
                      if (!tool || !tool->pad()) return;
                      tool->ask(right, ahead);
                      pad.show_ring(*tool->pad());
                  });
        ui->global<cmtools::MovePadView>().on_stance_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool || !tool->moves()) return;
                const std::vector<char> stances = tool->moves()->stances;
                std::vector<std::string> names;
                for (const char c : stances) names.push_back(cm::stance_choice(c));
                const auto now = std::find(stances.begin(), stances.end(), tool->moves()->setup.stance);
                const int r = pick(x, y, names, static_cast<int>(now - stances.begin()));
                if (r >= 0 && there(this)) tool->set_stance(stances[static_cast<size_t>(r)]);
            });
        });
        wire_exports(*this, castlemist::ui::ExportOwner::Creation, []() -> castlemist::ui::CharacterExporter* {
            if (!open || !open->tool) return nullptr;
            open->tool->settle();
            return &open->tool->exporter();
        });
        ui->on_hide_covered_toggled([this](bool on) {
            if (tool) tool->exporter().set_hide_covered(on);
            ui->set_hide_covered(on);
        });
        ui->on_export_print([act] {
            act([](CharEditWin& w) {
                if (!w.live()) return;
                const std::string name = castlemist::shell::to_utf8(w.tool->exporter().file_name());
                if (auto source = cm::print_source_of(w.tool->model_view(), name)) return open_print_window(w.frame.top, std::move(*source));
                w.changed(w.tool->mode() == ce::PaneMode::Game11 ? "For a 3D print, pick Full or Plain over the character first."
                                                                 : "Wait until the character is in the 3D view.");
            });
        });
        ui->on_undo([act] { act([](CharEditWin& w) { w.undo(false); }); });
        ui->on_redo([act] { act([](CharEditWin& w) { w.undo(true); }); });
        ui->on_flip([act] {
            act([](CharEditWin& w) { w.edit([](ce::Editor& e) { e.flip(); }); });
        });
    }
};

std::unique_ptr<CharEditWin> g_char_edit;

void close_char_edit() {
    if (!g_char_edit) return;
    close_photo_of(g_char_edit->frame.top);
    close_dyes_of(g_char_edit->frame.top);
    forget_emblem_owner(&kCreatorEmblem);
    g_char_edit->frame_tick.stop();
    g_char_edit->frame.stop();
    g_char_edit->closet.reset();
    g_char_edit->wardrobe.reset();
    g_char_edit->tool.reset();   // its 3D windows go before the window that holds them
    g_char_edit->ui->hide();
    g_char_edit.reset();
}

// ============================================================== What's new ==

namespace dbn = castlemist::db;

class NewsRows : public slint::Model<cmtools::NewsRow> {
public:
    std::function<size_t()> count;
    std::function<cmtools::NewsRow(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<cmtools::NewsRow> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) notify_row_changed(i);
    }
};

// As to_image, with what is see-through in a texture left so.
slint::Image to_clear_image(const castlemist::ripper::ImageRgba& im) {
    if (im.w <= 0 || im.h <= 0 || im.px.size() < static_cast<size_t>(im.w) * static_cast<size_t>(im.h) * 4) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(im.w), static_cast<uint32_t>(im.h));
    std::memcpy(buf.begin(), im.px.data(), static_cast<size_t>(im.w) * static_cast<size_t>(im.h) * 4);
    return slint::Image(buf);
}

// The Segoe Fluent glyph of a category, where an entry has no picture.
const char* news_glyph(dbn::NewsCategory c) {
    using C = dbn::NewsCategory;
    switch (c) {
    case C::Skins:
    case C::Items: return "\uE8EC";
    case C::Models: return "\uF158";
    case C::Textures: return "\uE8B9";
    case C::Maps: return "\uE707";
    case C::Sounds: return "\uE767";
    case C::Text: return "\uE8D2";
    default: return "\uE7C3";
    }
}

struct WhatsNewWin {
    using T = cm::WhatsNewTool;
    slint::ComponentHandle<cmtools::WhatsNewWindow> ui = cmtools::WhatsNewWindow::create();
    Frame frame;
    std::unique_ptr<T> tool;
    std::shared_ptr<NewsRows> rows = std::make_shared<NewsRows>();
    bool asked_again = false;

    cmtools::NewsSide side(const T::Side& s) {
        cmtools::NewsSide out{};
        out.state = static_cast<int>(s.state);
        out.caption = ss(s.caption);
        if (s.state == T::PictureState::Ready) {
            const float box = ui->get_side_box() - 8;
            out.picture = fitted_image(ui, box, box, s.picture.w, s.picture.h, s.picture.px);
        }
        return out;
    }

    void counts() {
        auto kinds = std::make_shared<slint::VectorModel<cmtools::TableRow>>();
        for (int c = -1; c < static_cast<int>(dbn::kNewsCategories); ++c) {
            const size_t n = tool->count(c);
            kinds->push_back(table_row({c < 0 ? "Everything" : dbn::news_category_name(static_cast<dbn::NewsCategory>(c)),
                                        std::to_string(n)}, n == 0));
        }
        ui->set_categories(kinds);
        ui->set_category(tool->category());
        auto changes = std::make_shared<slint::VectorModel<slint::SharedString>>();
        const char* names[] = {"All", "New", "Changed", "Gone"};
        for (int c = -1; c < 3; ++c) changes->push_back(ss(std::string(names[c + 1]) + "  " + std::to_string(tool->change_count(c))));
        ui->set_changes(changes);
        ui->set_change(tool->change());
    }

    void changed(unsigned c) {
        if (c & T::Updates) {
            ui->set_has_updates(!tool->updates().empty());
            ui->set_update_name(tool->update() < 0 ? ss(tool->updates().empty() ? "" : "Pick one") : ss(tool->updates()[static_cast<size_t>(tool->update())]));
        }
        if (c & T::List) {
            rows->reset();
            counts();
        }
        if (c & (T::List | T::Status)) {
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy());
            ui->set_empty_text(ss(tool->busy() && tool->updates().empty() ? "Reading the history..." : tool->empty_text()));
        }
        if (c & (T::List | T::Detail)) {
            const T::Picked& p = tool->picked();
            ui->set_row_at(tool->picked_row());
            ui->set_picked_name(ss(p.title));
            ui->set_picked_line(ss(p.line));
            ui->set_picked_note(ss(p.note));
            ui->set_can_open(p.can_open);
            ui->set_can_show(p.can_show);
            ui->set_before(side(p.before));
            ui->set_now(side(p.now));
            const bool any = p.any && tool->picked_row() >= 0;
            const auto change = any ? tool->entry(static_cast<size_t>(tool->picked_row())).change : dbn::Change::New;
            ui->set_has_before(any && change != dbn::Change::New);
            ui->set_has_now(any && change != dbn::Change::Gone);
            ui->set_picked(any);
        }
    }

    void rescaled() {
        if (!tool) return;
        rows->reset();
        ui->set_before(side(tool->picked().before));
        ui->set_now(side(tool->picked().now));
    }

    void ready() {
        tool = std::make_unique<T>();
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_picture = [this](size_t row) { rows->changed(row); };
        changed(~0u);
        tool->start();
    }

    // Reads the list again on the next turn of the event loop, once for all who ask before it.
    void again() {
        if (!tool || asked_again) return;
        asked_again = true;
        frame.later([this] {
            asked_again = false;
            if (tool) tool->start();
        });
    }

    // Runs @p fn on the tool on the next turn of the event loop.
    void act(std::function<void(T&)> fn) {
        frame.later([this, fn = std::move(fn)] {
            if (tool) fn(*tool);
        });
    }

    void wire() {
        rows->count = [this] { return tool ? tool->row_count() : size_t(0); };
        rows->make = [this](size_t i) {
            const T::Row row = tool->row(i);
            cmtools::NewsRow r{};
            r.name = ss(row.name);
            r.detail = ss(row.detail);
            r.change = static_cast<int>(row.change);
            r.glyph = slint::SharedString(news_glyph(row.category));
            if (const auto* picture = tool->picture(i, drawn_side(ui, ui->global<cmtools::Drawn>().get_skin()))) {
                r.picture = to_clear_image(*picture);
                r.pictured = true;
            }
            return r;
        };
        ui->set_rows(rows);
        ui->on_update_open([this](float x, float y) {
            act([this, x, y](T& t) {
                const std::weak_ptr<bool> alive = frame.alive;
                const int at = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, t.updates(), t.update());
                if (!alive.lock() || at < 0) return;
                t.pick_update(at);
                ui->invoke_list_to_top();
            });
        });
        ui->on_change_picked([this](int c) { act([this, c](T& t) { t.pick_change(c); ui->invoke_list_to_top(); }); });
        ui->on_category_picked([this](int c) { act([this, c](T& t) { t.pick_category(c); ui->invoke_list_to_top(); }); });
        ui->on_row_picked([this](int row) { act([row](T& t) { t.pick(row); }); });
        ui->on_open_row([this](int row) {
            act([row](T& t) {
                if (row != t.picked_row()) t.pick(row);
                t.open_picked();
            });
        });
        ui->on_show_row([this] { act([](T& t) { t.show_picked(); }); });
    }
};

std::unique_ptr<WhatsNewWin> g_whats_new;

void close_whats_new() {
    if (!g_whats_new) return;
    g_whats_new->frame.stop();
    g_whats_new->tool.reset();
    g_whats_new->ui->hide();
    g_whats_new.reset();
}

} // namespace

// ------------------------------------------------------------------ openers --

void open_whats_new_window(HWND owner) {
    if (g_whats_new) {
        g_whats_new->again();
        return bring_up(g_whats_new->frame.top);
    }
    g_whats_new = std::make_unique<WhatsNewWin>();
    WhatsNewWin& w = *g_whats_new;
    w.wire();
    w.ui->global<cmtools::Theme>().on_rescaled([&w] { w.frame.later([&w] { w.rescaled(); }); });
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_whats_new(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_whats_new(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    w.frame.on_ready = [&w] { w.ready(); };
    w.frame.open(w.ui, root_of(owner));
}

void open_npc_window(HWND owner, const RECT* at) {
    if (g_npc) return bring_up(g_npc->frame.top);
    g_npc = std::make_unique<NpcWin>();
    NpcWin& w = *g_npc;
    w.wire();
    w.ui->global<cmtools::Theme>().on_rescaled([&w] { w.frame.later([&w] { w.rescaled(); }); });
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_npc(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_npc(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    w.frame.on_ready = [&w] { w.ready(); };
    w.frame.on_sync = [&w] { w.sync(); };
    if (at) {
        w.ui->window().set_position(slint::PhysicalPosition({at->left, at->top}));
        w.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(at->right), static_cast<uint32_t>(at->bottom)}));
    }
    w.frame.open(w.ui, root_of(owner));
}

void open_armor_window(HWND owner) {
    if (g_armor) return bring_up(g_armor->frame.top);
    g_armor = std::make_unique<ArmorWin>();
    ArmorWin& w = *g_armor;
    w.wire();
    w.ui->global<cmtools::Theme>().on_rescaled([&w] { w.frame.later([&w] { w.rescaled(); }); });
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_armor(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_armor(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    w.frame.on_ready = [&w] { w.ready(); };
    w.frame.on_sync = [&w] { w.sync(); };
    w.frame.open(w.ui, root_of(owner));
}

void open_ripper_window(HWND owner) {
    if (g_ripper) return bring_up(g_ripper->frame.top);
    g_ripper = std::make_unique<RipperWin>();
    RipperWin& w = *g_ripper;
    w.wire();
    w.ui->global<cmtools::Theme>().on_rescaled([&w] { w.frame.later([&w] { w.rescaled(); }); });
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_ripper(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_ripper(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    const HWND root = root_of(owner);
    w.frame.on_ready = [&w, root] { w.ready(root); };
    w.frame.on_sync = [&w] { w.sync(); };
    w.frame.open(w.ui, root);
}

void open_keys_window(HWND owner, std::function<void()> on_changed) {
    if (g_keys) {
        g_keys->on_changed.set(owner, std::move(on_changed));
        return bring_up(g_keys->frame.top);
    }
    const HWND root = root_of(owner);
    if (!cm::KeysTool::prepare(root)) return;   // its own message boxes said why
    g_keys = std::make_unique<KeysWin>();
    KeysWin& w = *g_keys;
    w.on_changed.set(owner, std::move(on_changed));
    w.wire();
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_keys(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_keys(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    w.frame.on_ready = [&w] { w.ready(); };
    w.frame.on_sync = [&w] { w.sync(); };
    w.frame.on_theme = [&w] { w.colours(); };
    w.frame.open(w.ui, root);
}

void open_char_editor_window(HWND owner, Gw2Dat& dat) {
    if (g_char_edit) return bring_up(g_char_edit->frame.top);
    g_char_edit = std::make_unique<CharEditWin>();
    CharEditWin& w = *g_char_edit;
    w.dat = &dat;
    w.wire();
    w.ui->global<cmtools::Theme>().on_rescaled([&w] { w.frame.later([&w] { w.rescaled(); }); });
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_char_edit(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_char_edit(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    w.frame.on_ready = [&w] { w.ready(); };
    w.frame.on_sync = [&w] { w.sync(); };
    w.frame.open(w.ui, root_of(owner));
}

void install_tool_windows(App& app) {
    cm::ToolOpeners o;
    o.character = [](HWND owner) { open_ripper_window(owner); };
    o.npc = [](HWND owner) { open_npc_window(owner); };
    o.armor = [](HWND owner) { open_armor_window(owner); };
    o.whats_new = [](HWND owner) { open_whats_new_window(owner); };
    o.manifests = [](HWND) { open_manifests_window(); };
    o.music = [](HWND) { open_music_window(); };
    o.unused = [](HWND) { open_unused_window(); };
    o.picture_search = [](HWND) { open_picture_search_window(); };
    o.exe_shaders = [](HWND) { open_exe_shaders_window(); };
    o.spoken = [](HWND) { open_spoken_window(); };
    o.chat_links = [](HWND) { open_chat_links_window(); };
    o.achievements = [](HWND) { open_achievements_window(); };
    o.gem_store = [](HWND) { open_gem_store_window(); };
    o.compare = [](HWND) { open_compare_window(); };
    o.mounts = [](HWND) { open_mounts_window(); };
    o.museum = [](HWND) { open_museum_window(); };
    o.emotes = [](HWND) { open_emotes_window(); };
    o.one_page = [](HWND) { open_one_page_window(); };
    o.builds = [](HWND) { open_builds_window(); };
    o.world_map = [](HWND) { open_world_map_window(); };
    // From the menu it starts with the model on show.
    o.find_prop = [&app](HWND) {
        const bool model = !prop_finder_top() && app.model_facts && app.ui->get_has_entry() && (app.view_kind == 1 || app.view_kind == 6 || app.view_kind == 7);
        open_prop_finder_window(model ? app.model_facts->shown_base() : 0);
    };
    o.collectibles = [](HWND) { open_collectibles_window(); };
    o.books = [](HWND) { open_books_window(); };
    o.talks = [](HWND) { open_talks_window(); };
    o.guild_emblem = [](HWND) { open_emblem_window(); };
    o.skill_preview = [](HWND) { open_skill_preview_window(); };
    o.transformations = [](HWND) { open_transformations_window(); };
    o.addons = [](HWND) { open_addons_window(); };
    o.recipes = [](HWND) { open_recipes_window(); };
    o.stories = [](HWND) { open_stories_window(); };
    o.favorites = [](HWND) { open_favorites_window(); };
    o.whats_new_again = [] {
        if (g_whats_new) g_whats_new->again();
    };
    o.keys = [](HWND owner, std::function<void()> on_changed) { open_keys_window(owner, std::move(on_changed)); };
    o.char_editor = [](HWND owner, Gw2Dat& dat) { open_char_editor_window(owner, dat); };
    o.char_editor_build = [](const castlemist::character::CharacterManifest& m,
                             const castlemist::ripper::AssemblyOptions& look, const castlemist::character::WornOutfit& outfit,
                             const castlemist::look::SavedLook* numbers) {
        if (g_char_edit) g_char_edit->build(m, look, outfit, numbers);
    };
    o.char_editor_wardrobe = [](const castlemist::chat::LookLink& link) {
        if (g_char_edit) g_char_edit->wear_link(link);
    };
    o.char_editor_npc = [](const castlemist::npc::NpcRecord& npc, const std::string& name, bool whole) {
        if (g_char_edit) g_char_edit->wear_npc(npc, name, whole);
    };
    o.char_editor_archive = [] {
        if (g_char_edit) g_char_edit->archive_changed();
        return g_char_edit != nullptr;
    };
    o.print3d = [](HWND owner) {
        if (auto source = cm::print_source_of_viewer()) open_print_window(owner, std::move(*source));
    };
    o.simple_obj = [](HWND owner) {
        if (auto source = cm::simple_obj_model_of_viewer()) open_simple_obj_window(owner, std::move(*source));
    };
    o.pose = [](HWND owner) { open_pose_window(owner, cm::viewer_pose()); };
    cm::set_tool_openers(std::move(o));
    install_manifests_window(app);
    install_music_window(app);
    install_unused_window(app);
    install_picture_search_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_PICTURE_TOUR"); dir && *dir) return start_picture_search_tour(app, dir);
    install_exe_shaders_window(app);
    if (const char* exe = std::getenv("CASTLEMIST_SHELL_EXE_SHADERS_TOUR"); exe && *exe) return start_exe_shaders_tour(app, exe);
    install_spoken_window(app);
    install_chat_links_window(app);
    install_achievements_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_ACHIEVEMENTS_TOUR"); dir && *dir) return start_achievements_tour(app, dir);
    install_transformations_window(app);
    if (const char* all = std::getenv("CASTLEMIST_SHELL_TRANSFORMATIONS_TOUR"); all && *all) return start_transformations_tour(app, all);
    install_stories_window(app);
    if (const char* stories = std::getenv("CASTLEMIST_SHELL_STORIES_TOUR"); stories && *stories) return start_stories_tour(app, stories);
    install_addons_window(app);
    if (const char* all = std::getenv("CASTLEMIST_SHELL_ADDONS_TOUR"); all && *all) return start_addons_tour(app, all);
    install_favorites_window(app);
    install_collectibles_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_FAVORITES_TOUR"); dir && *dir) return start_favorites_tour(app, dir);
    install_gem_store_window(app);
    install_world_map_window(app);
    install_prop_finder_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_FIND_PROP_TOUR"); dir && *dir) return start_prop_finder_tour(app, dir);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_WORLD_MAP_TOUR"); dir && *dir) return start_world_map_tour(app, dir);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_GEM_STORE_TOUR"); dir && *dir) return start_gem_store_tour(app, dir);
    install_compare_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_FILE_COMPARE_TOUR"); dir && *dir) return start_file_compare_tour(app, dir);
    install_builds_window(app);
    install_emotes_window(app);
    install_mounts_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_MOUNTS_TOUR"); dir && *dir) return start_mounts_tour(app, dir);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_EMOTES_TOUR"); dir && *dir) return start_emotes_tour(app, dir);
    install_one_page_window(app);
    install_museum_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_MUSEUM_TOUR"); dir && *dir) return start_museum_tour(app, dir);
    install_books_window(app);
    if (const char* books = std::getenv("CASTLEMIST_SHELL_BOOKS_TOUR"); books && *books) return start_books_tour(app, books);
    install_recipes_window(app);
    if (const char* made = std::getenv("CASTLEMIST_SHELL_RECIPES_TOUR"); made && *made) return start_recipes_tour(app, made);
    install_talks_window(app);
    if (const char* talks = std::getenv("CASTLEMIST_SHELL_DIALOGS_TOUR"); talks && *talks) return start_talks_tour(app, talks);
    if (const char* all = std::getenv("CASTLEMIST_SHELL_COLLECTIBLES_TOUR"); all && *all) return start_collectibles_tour(app, all);
    install_emblem_window(app);
    install_skill_preview_window(app);
    if (const char* dir = std::getenv("CASTLEMIST_SHELL_ONE_PAGE_TOUR"); dir && *dir) return start_one_page_tour(app, dir);
    if (const char* builds = std::getenv("CASTLEMIST_SHELL_BUILDS_TOUR"); builds && *builds) return start_builds_tour(app, builds);
    if (const char* dyes = std::getenv("CASTLEMIST_SHELL_DYES_TOUR"); dyes && *dyes) return start_dyes_tour(app, dyes);
    if (const char* stars = std::getenv("CASTLEMIST_SHELL_STARS_TOUR"); stars && *stars) return start_stars_tour(app, stars);
    const char* dir = std::getenv("CASTLEMIST_SHELL_TOOLS_TOUR");
    if (dir && *dir) return start_tools_tour(app, dir);
    if (const char* npcs = std::getenv("CASTLEMIST_SHELL_NPC_TOUR"); npcs && *npcs) return start_npc_tour(app, npcs);
    const char* armor = std::getenv("CASTLEMIST_SHELL_ARMOR_TOUR");
    if (armor && *armor) return start_armor_tour(app, armor);
    const char* chars = std::getenv("CASTLEMIST_SHELL_CHAR_TOUR");
    if (chars && *chars) return start_char_tour(app, chars);
    const char* news = std::getenv("CASTLEMIST_SHELL_WHATS_NEW_TOUR");
    if (news && *news) return start_whats_new_tour(app, news);
    const char* photo = std::getenv("CASTLEMIST_SHELL_PHOTO_TOUR");
    if (photo && *photo) return start_photo_tour(app, photo);
    const char* pose = std::getenv("CASTLEMIST_SHELL_POSE_TOUR");
    if (pose && *pose) return start_pose_tour(app, pose);
    const char* print = std::getenv("CASTLEMIST_SHELL_PRINT_TOUR");
    if (print && *print) return start_print_tour(app, print);
    const char* simple = std::getenv("CASTLEMIST_SHELL_SIMPLE_OBJ_TOUR");
    if (simple && *simple) return start_simple_obj_tour(app, simple);
    const char* lists = std::getenv("CASTLEMIST_SHELL_MANIFESTS_TOUR");
    if (lists && *lists) return start_manifests_tour(app, lists);
    const char* music = std::getenv("CASTLEMIST_SHELL_MUSIC_TOUR");
    if (music && *music) start_music_tour(app, music);
    const char* unused = std::getenv("CASTLEMIST_SHELL_UNUSED_TOUR");
    if (unused && *unused) start_unused_tour(app, unused);
    const char* lines = std::getenv("CASTLEMIST_SHELL_SPOKEN_TOUR");
    if (lines && *lines) start_spoken_tour(app, lines);
    const char* links = std::getenv("CASTLEMIST_SHELL_CHAT_LINKS_TOUR");
    if (links && *links) start_chat_links_tour(app, links);
    if (const char* all = std::getenv("CASTLEMIST_SHELL_SMALL_TOUR"); all && *all) start_small_windows_tour(app, all);
    const char* tips = std::getenv("CASTLEMIST_SHELL_TOOLTIP_TOUR");
    if (tips && *tips) start_tooltip_tour(app, tips);
    const char* emblem = std::getenv("CASTLEMIST_SHELL_EMBLEM_TOUR");
    if (emblem && *emblem) start_emblem_tour(app, emblem);
    const char* skills = std::getenv("CASTLEMIST_SHELL_SKILLS_TOUR");
    if (skills && *skills) start_skill_preview_tour(app, skills);
}

void close_tool_windows() {
    stop_tools_tour();
    stop_npc_tour();
    stop_char_tour();
    stop_dyes_tour();
    stop_whats_new_tour();
    stop_photo_tour();
    stop_pose_tour();
    stop_print_tour();
    stop_simple_obj_tour();
    stop_manifests_tour();
    stop_music_tour();
    stop_unused_tour();
    stop_picture_search_tour();
    stop_exe_shaders_tour();
    stop_spoken_tour();
    stop_chat_links_tour();
    stop_small_windows_tour();
    stop_achievements_tour();
    stop_gem_store_tour();
    stop_file_compare_tour();
    stop_mounts_tour();
    stop_museum_tour();
    stop_emotes_tour();
    stop_one_page_tour();
    stop_builds_tour();
    stop_world_map_tour();
    stop_prop_finder_tour();
    stop_collectibles_tour();
    stop_books_tour();
    stop_talks_tour();
    stop_tooltip_tour();
    stop_emblem_tour();
    stop_skill_preview_tour();
    stop_transformations_tour();
    stop_recipes_tour();
    stop_stories_tour();
    stop_addons_tour();
    stop_favorites_tour();
    stop_stars_tour();
    cm::set_tool_openers({});
    close_pose_window();
    close_photo_window();
    close_print_window();
    close_simple_obj_window();
    close_keys();
    close_ripper();
    close_npc();
    close_armor();
    close_char_edit();
    close_whats_new();
    close_manifests_window();
    close_music_window();
    close_unused_window();
    close_picture_search_window();
    close_exe_shaders_window();
    close_spoken_window();
    close_chat_links_window();
    close_achievements_window();
    close_gem_store_window();
    close_compare_window();
    close_mounts_window();
    close_museum_window();
    close_emotes_window();
    close_one_page_window();
    close_builds_window();
    close_prop_finder_window();
    close_world_map_window();
    close_collectibles_window();
    close_books_window();
    close_talks_window();
    close_emblem_window();
    close_skill_preview_window();
    close_transformations_window();
    close_recipes_window();
    close_stories_window();
    close_addon_windows();
    close_favorites_window();
}

HWND npc_top() { return g_npc ? g_npc->frame.top : nullptr; }
cm::NpcTool* npc_tool() { return g_npc ? g_npc->tool.get() : nullptr; }
void npc_tab(int tab) {
    if (g_npc) g_npc->ui->set_tab(tab);
}
void npc_search_box(const std::string& text) {
    if (g_npc) g_npc->ui->set_filter_text(ss(text));
}
void npc_show_favorite(const std::string& kind, int64_t id) {
    if (!g_npc) return;
    if (g_npc->tool) g_npc->tool->show_favorite(kind, id);
    else g_npc->asked = {kind, id};
}
void armor_show_favorite(const std::string& kind, int64_t id) {
    if (!g_armor) return;
    if (g_armor->tool) g_armor->tool->show_favorite(kind, id);
    else g_armor->asked = {kind, id};
}
HWND armor_top() { return g_armor ? g_armor->frame.top : nullptr; }
cm::ArmorTool* armor_tool() { return g_armor ? g_armor->tool.get() : nullptr; }
HWND ripper_top() { return g_ripper ? g_ripper->frame.top : nullptr; }
cm::RipperTool* ripper_tool() { return g_ripper ? g_ripper->tool.get() : nullptr; }
const slint::Window* ripper_ui() { return g_ripper ? &g_ripper->ui->window() : nullptr; }
void ripper_print() {
    cm::RipperTool* t = ripper_tool();
    if (!t) return;
    if (auto source = cm::print_source_of(t->surface(), t->photo().name)) return open_print_window(g_ripper->frame.top, std::move(*source));
    g_ripper->ui->set_status("Wait until the character is in the 3D view.");
}
void ripper_show_page(int page) {
    if (g_ripper) g_ripper->ui->set_page(page);
}
HWND keys_top() { return g_keys ? g_keys->frame.top : nullptr; }
cm::KeysTool* keys_tool() { return g_keys ? g_keys->tool.get() : nullptr; }

HWND whats_new_top() { return g_whats_new ? g_whats_new->frame.top : nullptr; }
cm::WhatsNewTool* whats_new_tool() { return g_whats_new ? g_whats_new->tool.get() : nullptr; }

void npc_point(float x, float y) {
    if (g_npc) g_npc->ui->window().dispatch_pointer_move_event(slint::LogicalPosition({x, y}));
}

HWND char_top() { return g_char_edit ? g_char_edit->frame.top : nullptr; }
ce::CharCreator* char_tool() { return g_char_edit ? g_char_edit->tool.get() : nullptr; }
ClosetPanel* char_closet() { return g_char_edit ? g_char_edit->closet.get() : nullptr; }
void char_find(const std::string& query) {
    if (!g_char_edit || !g_char_edit->tool) return;
    g_char_edit->ui->set_skin_filter(ss(query));
    g_char_edit->find_skins();
}

ce::CharWardrobe* char_wardrobe() { return g_char_edit ? g_char_edit->wardrobe.get() : nullptr; }

void char_get_names() {
    if (g_char_edit && g_char_edit->tool) g_char_edit->ui->invoke_skins_get_names();
}

int char_found() { return g_char_edit ? static_cast<int>(g_char_edit->found.size()) : 0; }

void char_wear(int row) {
    if (g_char_edit && g_char_edit->tool) g_char_edit->wear(row);
}

void char_point(float x, float y) {
    if (g_char_edit) g_char_edit->ui->window().dispatch_pointer_move_event(slint::LogicalPosition({x, y}));
}

void char_click(float x, float y) {
    if (!g_char_edit) return;
    slint::Window& w = g_char_edit->ui->window();
    w.dispatch_pointer_press_event(slint::LogicalPosition({x, y}), slint::PointerEventButton::Left);
    w.dispatch_pointer_release_event(slint::LogicalPosition({x, y}), slint::PointerEventButton::Left);
}
void char_key(const std::string& key, bool ctrl, bool shift) {
    if (!g_char_edit) return;
    slint::Window& w = g_char_edit->ui->window();
    const slint::SharedString c = slint::platform::key_codes::Control, s = slint::platform::key_codes::Shift, k = ss(key);
    if (ctrl) w.dispatch_key_press_event(c);
    if (shift) w.dispatch_key_press_event(s);
    w.dispatch_key_press_event(k);
    w.dispatch_key_release_event(k);
    if (shift) w.dispatch_key_release_event(s);
    if (ctrl) w.dispatch_key_release_event(c);
}
std::string char_typed() { return g_char_edit ? str(g_char_edit->ui->get_skin_filter()) : std::string(); }

const slint::Window* char_ui() { return g_char_edit ? &g_char_edit->ui->window() : nullptr; }
void char_emblem_window() {
    if (g_char_edit) g_char_edit->ui->invoke_emblem_choose();
}
void char_dye_helper() {
    if (g_char_edit) g_char_edit->ui->invoke_dye_helper();
}
void char_random(int what) {
    if (!g_char_edit || !g_char_edit->tool) return;
    g_char_edit->random(static_cast<ce::RandomPick>(what));
}
void char_undo(bool again) {
    if (g_char_edit && g_char_edit->tool) g_char_edit->undo(again);
}
void char_weapon_set(int set) {
    if (g_char_edit) g_char_edit->ui->invoke_weapon_set_picked(set);
}
void char_pose(int pose) {
    if (g_char_edit) g_char_edit->ui->invoke_pose_picked(pose);
}
void char_move() {
    if (g_char_edit) g_char_edit->ui->invoke_move_toggled();
}
void char_versions() {
    if (g_char_edit && g_char_edit->tool) g_char_edit->ui->invoke_version_open(560, 420);
}

void char_exports(bool open) {
    if (g_char_edit) g_char_edit->ui->set_export_open(open);
}

void char_pick_skin_tone() {
    if (g_char_edit && g_char_edit->tool) g_char_edit->ui->invoke_skin_colour();
}

void char_show(int page, int slot) {
    if (!g_char_edit || !g_char_edit->tool) return;
    g_char_edit->ui->set_page(page);
    g_char_edit->ui->set_slot(slot);
    g_char_edit->changed();
}

void char_link(const std::string& text, bool use) {
    if (!g_char_edit || !g_char_edit->tool) return;
    g_char_edit->ui->set_page(2);
    g_char_edit->ui->set_link_open(true);
    g_char_edit->ui->set_wardrobe_link(ss(text));
    if (use) g_char_edit->ui->invoke_wardrobe_link_use();
}

void char_build(int race) {
    if (!g_char_edit || !g_char_edit->tool) return;
    g_char_edit->race = race;
    g_char_edit->ui->invoke_build();
}

void close_tool_window(HWND top) {
    if (!top) return;
    if (g_keys && g_keys->frame.top == top) return close_keys();
    if (g_ripper && g_ripper->frame.top == top) return close_ripper();
    if (g_npc && g_npc->frame.top == top) return close_npc();
    if (g_armor && g_armor->frame.top == top) return close_armor();
    if (g_char_edit && g_char_edit->frame.top == top) return close_char_edit();
    if (g_whats_new && g_whats_new->frame.top == top) return close_whats_new();
}

int tool_window_frames(HWND top) {
    if (g_keys && g_keys->frame.top == top) return g_keys->frame.frames;
    if (g_ripper && g_ripper->frame.top == top) return g_ripper->frame.frames;
    if (g_npc && g_npc->frame.top == top) return g_npc->frame.frames;
    if (g_armor && g_armor->frame.top == top) return g_armor->frame.frames;
    if (g_char_edit && g_char_edit->frame.top == top) return g_char_edit->frame.frames;
    if (g_whats_new && g_whats_new->frame.top == top) return g_whats_new->frame.frames;
    return 0;
}

void place_tool_window(HWND top, int x, int y, int w, int h) {
    const auto place = [&](slint::Window& win) {
        win.set_position(slint::PhysicalPosition({x, y}));
        win.set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
    };
    if (g_npc && g_npc->frame.top == top) place(g_npc->ui->window());
    if (g_armor && g_armor->frame.top == top) place(g_armor->ui->window());
    if (g_ripper && g_ripper->frame.top == top) place(g_ripper->ui->window());
    if (g_keys && g_keys->frame.top == top) place(g_keys->ui->window());
    if (g_char_edit && g_char_edit->frame.top == top) place(g_char_edit->ui->window());
    if (g_whats_new && g_whats_new->frame.top == top) place(g_whats_new->ui->window());
}

} // namespace castlemist::shell
