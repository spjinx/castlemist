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

#include "export_strip.h"
#include "photo_window.h"
#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "tools.h"  // generated from ui/tools.slint, in namespace cmtools

#include "castlemist/render/character_rig.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/owner_listeners.h"
#include "castlemist/ui/shell_armor.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_whats_new.h"

#include <filesystem>
#include <algorithm>
#include <commctrl.h>
#include <commdlg.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <cctype>
#include <map>

namespace castlemist::shell {
namespace ce = castlemist::ui::char_editor;
namespace {

using std::chrono::milliseconds;
using castlemist::ui::ModelSurface;
namespace anchor = castlemist::ui::anchor;

constexpr UINT_PTR kToolSubclassId = 0x5454;  // 'TT'
constexpr UINT_PTR kToolSyncTimer = 0x5453;   // 'TS'

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }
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
            if (owner && owner != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            set_window_icon(top);
            cm::apply_titlebar(top);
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
    const auto refresh = [ui, surface] { refresh_view(ui, surface()); };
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

std::string seconds_text(float s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f s", static_cast<double>(s));
    return b;
}

// ============================================================ NPC catalogue ==

struct NpcWin {
    slint::ComponentHandle<cmtools::NpcWindow> ui = cmtools::NpcWindow::create();
    Frame frame;
    castlemist::shell::ExportStripFeed<cmtools::ExportJobRow> exports;
    std::unique_ptr<cm::NpcTool> tool;
    std::shared_ptr<Rows> groups = std::make_shared<Rows>(), npcs = std::make_shared<Rows>(), clips = std::make_shared<Rows>(),
                          uses = std::make_shared<Rows>(), lines = std::make_shared<Rows>();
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
        }
        if (c & T::Npcs) {
            npcs->reset();
            ui->set_group(tool->group());   // the tool may have moved the creature too
            ui->set_npc(tool->npc());
            npc_scroll.apply(static_cast<float>(tool->scroll(T::Npcs_)), npc_rows);
            npc_rows = tool->npc_count();
            ui->set_has_npc(tool->current() != nullptr);
        }
        if (c & (T::Uses | T::Lines)) {
            if (const uint32_t id = tool->preview_id(); id != details_of) {
                details_of = id;
                ui->set_use(-1);
                ui->set_line(-1);
                ui->set_uses_scroll_y(0);
                ui->set_lines_scroll_y(0);
            }
        }
        if (c & T::Uses) uses->reset();
        if (c & T::Lines) {
            lines->reset();
            if (tool->line() >= 0) ui->set_line(tool->line());
            ui->set_lines_count(static_cast<int>(tool->lines().size()));
            ui->set_lines_note(ss(tool->lines_note()));
            if (search_shows_lines && tool->found_by_line()) {
                search_shows_lines = false;
                ui->set_tab(2);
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

    void ready() {
        tool = std::make_unique<cm::NpcTool>(frame.top);
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->view_of = [this](cm::NpcTool::List l) { return l == cm::NpcTool::Creatures ? group_scroll.view() : npc_scroll.view(); };
        changed(~0u);
        ui->invoke_focus_filter();
        tool->start();
    }

    void sync() {
        if (!tool) return;
        sync_surface(tool->surface(), frame, ui->window().scale_factor(), ui->get_host_x(), ui->get_host_y(), ui->get_host_w(),
                     ui->get_host_h());
    }

    void wire() {
        exports.start(ui, castlemist::ui::ExportOwner::Npc);
        groups->count = [this] { return tool ? tool->groups().size() : size_t(0); };
        groups->make = [this](size_t i) {
            const cm::NpcTool::GroupRow& g = tool->groups()[i];
            return table_row({g.label, std::to_string(g.npcs)});
        };
        npcs->count = [this] { return tool ? tool->npc_count() : size_t(0); };
        npcs->make = [this](size_t i) {
            const cm::NpcTool::NpcRow n = tool->npc_row(static_cast<int>(i));
            const auto count = [](int v) { return v ? std::to_string(v) : std::string(); };
            return table_row({n.name, n.race, count(n.lines), count(n.weapons), count(n.skills), std::to_string(n.id)}, !n.named);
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

slint::Image to_image(const ce::WardrobeIcon& icon) {
    if (icon.width <= 0) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> px(static_cast<uint32_t>(icon.width), static_cast<uint32_t>(icon.height));
    std::memcpy(px.begin(), icon.rgba.data(), icon.rgba.size());
    return slint::Image(px);
}

struct ArmorWin {
    slint::ComponentHandle<cmtools::ArmorSetsWindow> ui = cmtools::ArmorSetsWindow::create();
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

    void ready() {
        tool = std::make_unique<cm::ArmorTool>(frame.top);
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->view_of = [this] { return set_scroll.view(); };
        changed(~0u);
        ui->invoke_focus_filter();
        tool->start();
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
            ui->set_dress_slot_worn(tool->has_character() && d.slot_worn());
            std::string label = d.slot_label();
            for (char& ch : label) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            ui->set_dress_label(ss(label));
            ui->set_outfit_helm(d.outfit_helm());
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
            if (const ce::WardrobeIcon* icon = d.wardrobe()->icon(skin)) r.picture = to_image(*icon);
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
        ui->on_dress_opened([act] { act([](D& d) { d.open(); }); });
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
        ui->set_outfit_name(ss(tool->outfit_name()));
        ui->set_outfit_helm(tool->outfit_helm_shown());
        const pv::Light& l = tool->light();
        ui->set_light_turn((int)std::lround(l.turn) + 180);
        ui->set_light_height((int)std::lround(l.height * 100.0f));
        ui->set_light_bright((int)std::lround(l.brightness * 100.0f));
        ui->set_light_ambient((int)std::lround(l.ambient * 100.0f));
        ui->set_light_default(l.is_default());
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
                frame_tick.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
                    if (tool) ui->set_frame(tool->frame());
                });
        } else {
            frame_tick.stop();
        }
    }

    void fill_options() {
        using T = cm::RipperTool;
        static const char* const kNames[T::kLookTabs] = {"Face", "Hair", "Ears", "Pattern", "Face details", "Beard"};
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
            int i = 0;
            for (const auto& im : *shown) {
                cmtools::LookOption o{};
                o.picture = to_image(im);
                o.label = ss(std::string(kNames[tab]) + " " + std::to_string(i + 1) +
                             (tool->option_available(i) ? "" : " (no model)"));
                ++i;
                v.push_back(o);
            }
        }
        const bool have = !v.empty();
        options->set_vector(std::move(v));
        ui->set_look_tab(tab);
        ui->set_option_w(tab == T::kPatternTab ? 224.0f : 112.0f);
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
        if (c & (T::View | T::Preview)) fill_view();
    }

    void ready(HWND owner) {
        tool = std::make_unique<cm::RipperTool>(frame.top);
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->dress().on_change = [this](unsigned c) { dress_changed(c); };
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

    /// An export: the classic refusals first, then the chooser, then the tool.
    void exporting(std::function<void()> ask) {
        frame.later([this, ask = std::move(ask)] {
            if (!tool) return;
            if (const std::string why = tool->export_blocker(); !why.empty()) {
                ui->set_status(ss(why));
                return;
            }
            ask();
        });
    }

    void wire() {
        exports.start(ui, castlemist::ui::ExportOwner::Character);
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
        ui->on_combine_toggled([this](bool on) {
            if (tool) tool->set_combine(on);
            ui->set_combine(on);
        });
        ui->on_hide_covered_toggled([act](bool on) { act([on](cm::RipperTool& t) { t.set_hide_covered(on); }); });
        ui->on_look_toggled([](bool) {});   // the page changes in the window itself
        ui->on_save_manifest([this] {
            frame.later([this] {
                if (!tool) return;
                if (!tool->has_character()) return ui->set_status("Fetch a character first.");
                if (auto path = cm::pick_save_file(frame.top, L"Save character manifest",
                                                   L"Character manifest (*.json)\0*.json\0All files\0*.*\0", L"json",
                                                   tool->file_name() + L".json"))
                    tool->save_manifest(*path);
            });
        });
        ui->on_export_pieces([this] {
            exporting([this] {
                if (auto folder = cm::pick_folder(frame.top, L"Export the character's pieces (.glb) into:")) tool->export_pieces(*folder);
            });
        });
        ui->on_export_character([this] {
            exporting([this] {
                std::optional<std::wstring> target =
                    tool->combine() ? cm::pick_save_file(frame.top, L"Export the whole character as one rigged .glb",
                                                         L"glTF binary (*.glb)\0*.glb\0All files\0*.*\0", L"glb",
                                                         tool->file_name() + L".glb")
                                    : cm::pick_folder(frame.top, L"Export the body and each piece (.glb, one skeleton) into:");
                if (target) tool->export_character(*target);
            });
        });
        ui->on_export_vrchat([this] {
            exporting([this] {
                if (auto folder = cm::pick_folder(frame.top, L"Export the VRChat avatar (.fbx + .glb + setup notes) into:"))
                    tool->export_vrchat(*folder);
            });
        });
        ui->on_export_unity([this] {
            exporting([this] { tool->export_unity(frame.top); });
        });

        ui->on_look_tab_picked([act](int tab) { act([tab](cm::RipperTool& t) { t.set_look_tab(tab); }); });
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
        ui->on_open_game11([act] { act([](cm::RipperTool& t) { t.open_game11(); }); });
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
    close_photo_of(g_ripper->frame.top);   // it shows this window's character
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
    Frame frame;
    std::unique_ptr<ce::CharCreator> tool;
    std::unique_ptr<ce::CharWardrobe> wardrobe;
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
    std::string infusion_said; // when the infusion on its way is on
    std::string building;      // the ripped character being built, "" for a race by hand
    std::map<int, std::pair<ce::SlotRequest, std::string>> trying;   // by slot: what is being put on, and a skin's name
    std::map<int, std::pair<std::string, uint32_t>> worn;            // by slot: the skin on it, and its model
    // From the Ripper, before ready().
    std::optional<std::tuple<castlemist::character::CharacterManifest, castlemist::ripper::AssemblyOptions, castlemist::character::WornOutfit>> pending;

    static inline const CharEditWin* open = nullptr;
    CharEditWin() { open = this; }
    ~CharEditWin() { open = nullptr; }
    // After a menu or a dialog, which run messages: whether @p w still is there, with its character.
    static bool there(const CharEditWin* w) { return w == open && w->tool; }

    // Builds a ripped character (the Character Ripper's "Show in Game 1:1").
    void build(const castlemist::character::CharacterManifest& m, const castlemist::ripper::AssemblyOptions& look, castlemist::character::WornOutfit outfit) {
        if (!tool) {
            pending.emplace(m, look, outfit);
            return;
        }
        building = m.name;
        std::string error;
        if (!tool->build(m, look, error, outfit)) return changed("Could not build " + m.name + ": " + error);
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
        race = ed().race();
        if (slot() < 0) ui->set_slot(static_cast<int>(chr::Slot::Chest));   // the wardrobe shows something
        wardrobe->load(ed());
        std::string msg = name.empty() ? std::string() : "Built " + name + " from the Character Ripper.";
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
    std::string infusion_name(uint32_t id) const {
        if (wardrobe)
            for (const ce::WardrobeRow& r : wardrobe->rows())
                if (r.infusion && r.skin == id) return r.name;
        return "Infusion " + std::to_string(id);
    }

    static constexpr uint32_t kBundlesHead = UINT32_MAX;   // in found: the line over the bundles
    // The wardrobe's list: what the slot can wear, by what is typed.
    void find_skins() {
        using State = ce::CharWardrobe::State;
        const int s = slot();
        const bool infusions = s == kInfusionSlot, any = s >= 0 && s < chr::kSlotCount + 1;
        const std::string query = str(ui->get_skin_filter());
        found = any && wardrobe ? ce::find_in_wardrobe(wardrobe->rows(), 1u << s, query) : std::vector<uint32_t>{};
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
        rq.kind = skin.outfit ? ce::SourceKind::Outfit : ce::SourceKind::Skin;
        rq.text = std::to_string(skin.skin);
        const std::string name = ce::wardrobe_name(skin);
        trying[slot()] = {rq, name};
        changed("Putting on " + name + "...");
        tool->wear(static_cast<chr::Slot>(slot()), rq);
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
        std::string said = name.empty() ? std::string() : "Wearing " + name + ".";
        const chr::Slot at = static_cast<chr::Slot>(s);
        if (!said.empty() && at != chr::Slot::Outfit && at >= chr::Slot::Head && ed().equipped(chr::Slot::Outfit)) said += " The outfit hides it.";
        changed(said);
        for (size_t i = 0; i < found.size(); ++i) skins->changed(i);   // which one is worn
    }

    // The pane's buttons, its line, and the clip's place.
    void view_changed() {
        ui->set_view_mode(static_cast<int>(tool->mode()));
        ui->set_grid_ok(tool->has_grid());
        ui->set_view_grid(tool->grid());
        ui->set_view_skeleton(tool->skeleton());
        ui->set_preview_busy(tool->busy());
        ui->set_preview_note(ss(tool->note()));
        ui->set_clip_name(ss(live() && tool->clip() >= 0 ? ed().clip_label(tool->clip()) : std::string()));
        ui->set_has_clip(live() && tool->clip() >= 0);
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
    }

    // The character was changed: the pane draws it, then everything is read again.
    void edited(const std::string& message = {}) {
        tool->edited();
        changed(message);
    }

    // Everything the window shows, from the editor and the surface.
    void changed(const std::string& message = {}) {
        const auto& races = ed().races();
        if (race < 0) race = ed().race();
        ui->set_race_name(ss(race >= 0 && race < (int)races.size() ? ce::race_label(races[(size_t)race]) : std::string()));
        ui->set_live(live());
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
        ui->set_socket_name(ss(rq.socket));
        ui->set_grip_name(ss(rq.grip));
        ui->set_item_pose(rq.item_pose);
        ui->set_note(ss(any ? ed().note((chr::Slot)s) : std::string()));
        ui->set_outfit_headgear(s == (int)chr::Slot::Outfit && live() && ed().outfit_has_helm());
        ui->set_outfit_headgear_on(ed().outfit_helm_shown());
        const auto swatch = [](std::optional<ce::Rgb> c) { return c ? slint::Color::from_rgb_uint8(c->r, c->g, c->b) : slint::Color{}; };
        const std::optional<ce::Rgb> piece = any ? ed().piece_color((chr::Slot)s) : std::nullopt;
        ui->set_piece_set(piece.has_value());
        ui->set_piece_swatch(swatch(piece));
        ui->set_skin_set(ed().skin_tone().has_value());
        ui->set_skin_swatch(swatch(ed().skin_tone()));
        std::string status = message;
        if (status.empty())
            status = tool->building() ? "Building the character..." : !live() ? "Choose a race, then Build." : any ? ed().status((chr::Slot)s) : on_infusion() ? "An infusion changes the body and what is worn on it, not weapons and back items." : "Pick a slot to change what it holds.";
        ui->set_status(ss(status));
        if (s != found_slot) find_skins();
        fill_face();
        view_changed();
    }

    void ready() {
        tool = std::make_unique<ce::CharCreator>(frame.top, *dat);
        if (!tool->error().empty()) {
            const std::string why = "No 3D view: " + tool->error() + ".";
            tool.reset();
            ui->set_status(ss(why));
            return;
        }
        tool->on_change = [this] { view_changed(); };
        tool->on_emptied = [this] { changed(tool->note()); };
        tool->on_changed = [this](chr::Slot s, const std::string& error) { slot_changed(static_cast<int>(s), error); };
        tool->on_infused = [this](const std::string& error) { infused(error); };
        tool->on_built = [this](const std::string& error, const std::vector<std::string>& notes) { built(error, notes); };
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
        changed();
        if (pending) {
            const auto [m, look, outfit] = std::move(*pending);
            pending.reset();
            build(m, look, outfit);
        }
    }

    // Another archive is in *dat now: the character, its lists and what is being read are the old
    // one's. All of it goes, and the window starts over.
    void archive_changed() {
        if (!tool) return;   // not ready yet: nothing read
        frame_tick.stop();
        building.clear();
        trying.clear();
        requests.clear();
        worn.clear();
        icon_rows.clear();
        found.clear();
        found_slot = race = source_slot = -1;
        close_photo_of(frame.top);   // it shows the character that goes now
        wardrobe.reset();
        tool.reset();
        ready();
        sync();
        if (tool) changed("Another Gw2.dat was opened. Choose a race, then Build.");
    }

    void sync() {
        if (!tool || !frame.top) return;
        const RECT r = frame.rect(ui->window().scale_factor(), ui->get_host_x(), ui->get_host_y(), ui->get_host_w(), ui->get_host_h());
        if (IsIconic(frame.top) || r.right - r.left < 8 || r.bottom - r.top < 8) return tool->hide();
        tool->place(r);
    }

    // A choice from a native popup menu at (x, y) of this window.
    int pick(float x, float y, const std::vector<std::string>& items, int current) {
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
            return table_row({chr::slot_label((chr::Slot)i), m ? ed().model_label(m) : std::string("-")}, m == 0);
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
            if (const ce::WardrobeIcon* icon = wardrobe->icon(skin)) {
                r.picture = to_image(*icon);
            } else {
                icon_rows[skin.icon_key()] = i;
            }
            return r;
        };
        ui->set_skins(skins);
        const auto act = [this](std::function<void(CharEditWin&)> fn) {
            frame.later([this, fn = std::move(fn)] {
                if (tool) fn(*this);
            });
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
                std::string error;
                w.building.clear();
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
        ui->on_view_grid_toggled([act] { act([](CharEditWin& w) { w.tool->set_grid(!w.tool->grid()); w.view_changed(); }); });
        ui->on_view_skeleton_toggled([act] { act([](CharEditWin& w) { w.tool->set_skeleton(!w.tool->skeleton()); w.view_changed(); }); });
        ui->on_view_reset([act] { act([](CharEditWin& w) { w.tool->reset_view(); }); });
        ui->on_photo_mode([act] {
            act([](CharEditWin& w) {
                if (w.tool->live()) open_photo_window(w.frame.top, w.tool->photo());
            });
        });
        ui->on_speed_moved([this](int v, bool) {
            ui->set_speed(v);
            if (tool) tool->set_speed((float)v / 100.0f);
        });
        ui->on_slot_picked([act](int) { act([](CharEditWin& w) { w.changed(); }); });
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
        ui->on_face_slider_moved([this](int i, int v, bool) {   // live while dragging
            const castlemist::face::SliderSet* set = live() ? ed().face_sliders() : nullptr;
            if (!set || i < 0 || static_cast<size_t>(i) >= set->sliders.size()) return;
            ed().set_face_slider(set->sliders[static_cast<size_t>(i)].name, static_cast<float>(v) / 100.0f);
            fill_face();
            tool->edited();
            view_changed();
        });
        ui->on_face_reset([act] {
            act([](CharEditWin& w) {
                if (!w.live()) return;
                w.ed().reset_face();
                w.edited();
            });
        });
        ui->on_skin_filter_edited([this](slint::SharedString) { find_skins(); });
        ui->on_skin_picked([act](int i) { act([i](CharEditWin& w) { w.wear(i); }); });
        ui->on_outfit_headgear_toggled([act](bool on) {
            act([on](CharEditWin& w) {
                w.ed().show_outfit_helm(on);
                w.edited();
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
                if (w.on_infusion()) return w.changed("An infusion has its own colours.");
                const chr::Slot s = (chr::Slot)w.slot();
                std::string error;
                const std::optional<ce::Rgb> c = w.choose(w.ed().piece_color(s));
                if (!there(&w)) return;
                if (c)
                    if (!w.ed().set_piece_color(s, c, error)) return w.changed(error);
                w.edited();
            });
        });
        ui->on_piece_reset([act] {
            act([](CharEditWin& w) {
                std::string error;
                if (w.slot() >= 0 && !w.on_infusion()) w.ed().set_piece_color((chr::Slot)w.slot(), std::nullopt, error);
                w.edited();
            });
        });
        ui->on_skin_colour([act] {
            act([](CharEditWin& w) {
                const std::optional<ce::Rgb> c = w.choose(w.ed().skin_tone());
                if (!there(&w)) return;
                if (c) w.ed().set_skin_tone(c);
                w.edited();
            });
        });
        ui->on_skin_reset([act] { act([](CharEditWin& w) { w.ed().set_skin_tone(std::nullopt); w.edited(); }); });
        ui->on_draw_toggled([act](int i) {
            act([i](CharEditWin& w) {
                w.ed().hide_draw(i, !w.ed().draw_hidden(i));
                w.edited();
            });
        });
        ui->on_show_all([act] {
            act([](CharEditWin& w) {
                w.ed().show_all_draws();
                w.edited();
            });
        });
        ui->on_flip([act] {
            act([](CharEditWin& w) {
                w.ed().flip();
                w.edited();
            });
        });
    }
};

std::unique_ptr<CharEditWin> g_char_edit;

void close_char_edit() {
    if (!g_char_edit) return;
    close_photo_of(g_char_edit->frame.top);
    g_char_edit->frame_tick.stop();
    g_char_edit->frame.stop();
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

    static cmtools::NewsSide side(const T::Side& s) {
        cmtools::NewsSide out{};
        out.state = static_cast<int>(s.state);
        out.caption = ss(s.caption);
        if (s.state == T::PictureState::Ready) out.picture = to_clear_image(s.picture);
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
            ui->set_before(side(p.before));
            ui->set_now(side(p.now));
            const bool any = p.any && tool->picked_row() >= 0;
            const auto change = any ? tool->entry(static_cast<size_t>(tool->picked_row())).change : dbn::Change::New;
            ui->set_has_before(any && change != dbn::Change::New);
            ui->set_has_now(any && change != dbn::Change::Gone);
            ui->set_picked(any);
        }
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
            if (const auto* picture = tool->picture(i)) {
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
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_whats_new(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_whats_new(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    w.frame.on_ready = [&w] { w.ready(); };
    w.frame.open(w.ui, root_of(owner));
}

void open_npc_window(HWND owner) {
    if (g_npc) return bring_up(g_npc->frame.top);
    g_npc = std::make_unique<NpcWin>();
    NpcWin& w = *g_npc;
    w.wire();
    w.ui->on_close_window([] { slint::invoke_from_event_loop([] { close_npc(); }); });
    w.ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_npc(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    w.frame.on_ready = [&w] { w.ready(); };
    w.frame.on_sync = [&w] { w.sync(); };
    w.frame.open(w.ui, root_of(owner));
}

void open_armor_window(HWND owner) {
    if (g_armor) return bring_up(g_armor->frame.top);
    g_armor = std::make_unique<ArmorWin>();
    ArmorWin& w = *g_armor;
    w.wire();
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
    o.whats_new_again = [] {
        if (g_whats_new) g_whats_new->again();
    };
    o.keys = [](HWND owner, std::function<void()> on_changed) { open_keys_window(owner, std::move(on_changed)); };
    o.char_editor = [](HWND owner, Gw2Dat& dat) { open_char_editor_window(owner, dat); };
    o.char_editor_build = [](const castlemist::character::CharacterManifest& m,
                             const castlemist::ripper::AssemblyOptions& look, const castlemist::character::WornOutfit& outfit) {
        if (g_char_edit) g_char_edit->build(m, look, outfit);
    };
    o.char_editor_archive = [] {
        if (g_char_edit) g_char_edit->archive_changed();
        return g_char_edit != nullptr;
    };
    cm::set_tool_openers(std::move(o));
    install_manifests_window(app);
    const char* dir = std::getenv("CASTLEMIST_SHELL_TOOLS_TOUR");
    if (dir && *dir) return start_tools_tour(app, dir);
    const char* armor = std::getenv("CASTLEMIST_SHELL_ARMOR_TOUR");
    if (armor && *armor) return start_armor_tour(app, armor);
    const char* chars = std::getenv("CASTLEMIST_SHELL_CHAR_TOUR");
    if (chars && *chars) return start_char_tour(app, chars);
    const char* news = std::getenv("CASTLEMIST_SHELL_WHATS_NEW_TOUR");
    if (news && *news) return start_whats_new_tour(app, news);
    const char* photo = std::getenv("CASTLEMIST_SHELL_PHOTO_TOUR");
    if (photo && *photo) return start_photo_tour(app, photo);
    const char* lists = std::getenv("CASTLEMIST_SHELL_MANIFESTS_TOUR");
    if (lists && *lists) start_manifests_tour(app, lists);
}

void close_tool_windows() {
    stop_tools_tour();
    stop_char_tour();
    stop_whats_new_tour();
    stop_photo_tour();
    stop_manifests_tour();
    cm::set_tool_openers({});
    close_photo_window();
    close_keys();
    close_ripper();
    close_npc();
    close_armor();
    close_char_edit();
    close_whats_new();
    close_manifests_window();
}

HWND npc_top() { return g_npc ? g_npc->frame.top : nullptr; }
cm::NpcTool* npc_tool() { return g_npc ? g_npc->tool.get() : nullptr; }
void npc_tab(int tab) {
    if (g_npc) g_npc->ui->set_tab(tab);
}
void npc_search_box(const std::string& text) {
    if (g_npc) g_npc->ui->set_filter_text(ss(text));
}
HWND armor_top() { return g_armor ? g_armor->frame.top : nullptr; }
cm::ArmorTool* armor_tool() { return g_armor ? g_armor->tool.get() : nullptr; }
HWND ripper_top() { return g_ripper ? g_ripper->frame.top : nullptr; }
cm::RipperTool* ripper_tool() { return g_ripper ? g_ripper->tool.get() : nullptr; }
void ripper_show_page(int page) {
    if (g_ripper) g_ripper->ui->set_page(page);
}
HWND keys_top() { return g_keys ? g_keys->frame.top : nullptr; }
cm::KeysTool* keys_tool() { return g_keys ? g_keys->tool.get() : nullptr; }

HWND whats_new_top() { return g_whats_new ? g_whats_new->frame.top : nullptr; }
cm::WhatsNewTool* whats_new_tool() { return g_whats_new ? g_whats_new->tool.get() : nullptr; }

HWND char_top() { return g_char_edit ? g_char_edit->frame.top : nullptr; }
ce::CharCreator* char_tool() { return g_char_edit ? g_char_edit->tool.get() : nullptr; }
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

void char_show(int page, int slot) {
    if (!g_char_edit || !g_char_edit->tool) return;
    g_char_edit->ui->set_page(page);
    g_char_edit->ui->set_slot(slot);
    g_char_edit->changed();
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
