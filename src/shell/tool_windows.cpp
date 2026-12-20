/// @file
/// @brief The shell's own tool windows (tool_windows.h): three Slint windows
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

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "tools.h"  // generated from ui/tools.slint, in namespace cmtools

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_tools.h"

#include <commctrl.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
using castlemist::ui::ModelSurface;
namespace anchor = castlemist::ui::anchor;

constexpr UINT_PTR kToolSubclassId = 0x5454;  // 'TT'

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}

// A click on the Slint part while a native child (the preview, the key field) has the
// keyboard focus: Windows leaves the focus where it is, so take it back.
LRESULT CALLBACK tool_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    switch (msg) {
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
    slint::Timer start, host, theme;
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
            SetWindowSubclass(top, tool_proc, kToolSubclassId, 0);
            // The software renderer has no rendering notifier: follow the placeholders
            // from a 16 ms timer instead (as the shell does).
            if (!notifier) host.start(slint::TimerMode::Repeated, milliseconds(16), [this] {
                if (on_sync) on_sync();
            });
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
        host.stop();
        theme.stop();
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
    std::unique_ptr<cm::NpcTool> tool;
    std::shared_ptr<Rows> groups = std::make_shared<Rows>(), npcs = std::make_shared<Rows>(), clips = std::make_shared<Rows>();
    ScrollSetter group_scroll, npc_scroll;
    size_t group_rows = 0, npc_rows = 0;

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
            npc_rows = tool->npcs().size();
            ui->set_has_npc(tool->current() != nullptr);
        }
        if (c & T::Clips) {
            clips->reset();
            ui->set_current_clip(tool->clip());
        }
        if (c & T::Status) {
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy());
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
        groups->count = [this] { return tool ? tool->groups().size() : size_t(0); };
        groups->make = [this](size_t i) {
            const cm::NpcTool::GroupRow& g = tool->groups()[i];
            return table_row({g.label, std::to_string(g.npcs)});
        };
        npcs->count = [this] { return tool ? tool->npcs().size() : size_t(0); };
        npcs->make = [this](size_t i) {
            const cm::NpcTool::NpcRow& n = tool->npcs()[i];
            return table_row({std::to_string(n.id), n.name, n.codename, n.race, std::to_string(n.weapons), std::to_string(n.skills)});
        };
        clips->count = [this] { return tool ? tool->clips().size() : size_t(0); };
        clips->make = [this](size_t i) {
            const cm::NpcTool::ClipRow& c = tool->clips()[i];
            return table_row({c.name, c.group, seconds_text(c.seconds)});
        };
        ui->set_groups(groups);
        ui->set_npcs(npcs);
        ui->set_clips(clips);
        group_scroll.get = [this] { return ui->get_groups_scroll_y(); };
        group_scroll.set = [this](float y) { ui->set_groups_scroll_y(y); };
        group_scroll.visible = [this] { return ui->get_groups_visible_height(); };
        npc_scroll.get = [this] { return ui->get_npcs_scroll_y(); };
        npc_scroll.set = [this](float y) { ui->set_npcs_scroll_y(y); };
        npc_scroll.visible = [this] { return ui->get_npcs_visible_height(); };

        ui->on_filter_edited([this](slint::SharedString t) {
            frame.later([this, text = str(t)] {
                if (tool) tool->set_filter(text);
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
    std::unique_ptr<cm::RipperTool> tool;
    std::shared_ptr<Rows> characters = std::make_shared<Rows>(), pieces = std::make_shared<Rows>(), parts = std::make_shared<Rows>();
    std::shared_ptr<slint::VectorModel<cmtools::LookOption>> options = std::make_shared<slint::VectorModel<cmtools::LookOption>>();
    std::shared_ptr<slint::VectorModel<cmtools::LookColour>> colours = std::make_shared<slint::VectorModel<cmtools::LookColour>>();
    std::shared_ptr<slint::VectorModel<cmtools::PaletteCell>> palette = std::make_shared<slint::VectorModel<cmtools::PaletteCell>>();
    std::shared_ptr<slint::VectorModel<cmtools::FaceSlider>> sliders = std::make_shared<slint::VectorModel<cmtools::FaceSlider>>();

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
                o.label = ss(std::string(kNames[tab]) + " " + std::to_string(++i));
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
        for (const cm::RipperTool::SliderRow& r : tool->face_sliders()) {
            cmtools::FaceSlider o{};
            o.name = ss(r.name);
            o.value = r.percent;
            s.push_back(o);
        }
        sliders->set_vector(std::move(s));
        ui->set_glow(tool->glow_percent());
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
    }

    void ready(HWND owner) {
        tool = std::make_unique<cm::RipperTool>(frame.top);
        tool->on_change = [this](unsigned c) { changed(c); };
        changed(~0u);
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
        // A slider reports every step of a drag; the look takes the value it is let go at.
        ui->on_glow_moved([this, act](int v, bool final) {
            ui->set_glow(v);
            if (final) act([v](cm::RipperTool& t) { t.set_glow(v); });
        });
        ui->on_face_slider_moved([this, act](int index, int v, bool final) {
            if (index >= 0 && static_cast<size_t>(index) < sliders->row_count()) {
                cmtools::FaceSlider s = *sliders->row_data(static_cast<size_t>(index));
                s.value = v;
                sliders->set_row_data(static_cast<size_t>(index), s);
            }
            if (final) act([index, v](cm::RipperTool& t) { t.set_face_slider(index, v); });
        });
        ui->on_physique_open([this](float x, float y) {
            frame.later([this, x, y] {
                if (!tool) return;
                const int row = pick_from_menu(frame.top, ui->window().scale_factor(), x, y, tool->physiques(), tool->physique());
                if (row >= 0) tool->set_physique(row);
            });
        });
        ui->on_save_look([act] { act([](cm::RipperTool& t) { t.save_look(); }); });
        ui->on_preview_weapons_toggled([act] { act([](cm::RipperTool& t) { t.set_preview_weapons(!t.preview_weapons()); }); });
        wire_view(ui, [this]() -> ModelSurface* { return tool ? tool->surface() : nullptr; });
    }
};

std::unique_ptr<RipperWin> g_ripper;

// ================================================================= API keys ==

struct KeysWin {
    slint::ComponentHandle<cmtools::KeysWindow> ui = cmtools::KeysWindow::create();
    Frame frame;
    std::unique_ptr<cm::KeysTool> tool;
    std::shared_ptr<Rows> keys = std::make_shared<Rows>();
    std::function<void()> on_changed;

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
        tool->on_keys_changed = on_changed;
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
    g_ripper->frame.stop();
    g_ripper->tool.reset();
    g_ripper->ui->hide();
    g_ripper.reset();
}

} // namespace

// ------------------------------------------------------------------ openers --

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
    if (g_keys) return bring_up(g_keys->frame.top);
    const HWND root = root_of(owner);
    if (!cm::KeysTool::prepare(root)) return;   // its own message boxes said why
    g_keys = std::make_unique<KeysWin>();
    KeysWin& w = *g_keys;
    w.on_changed = std::move(on_changed);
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

void install_tool_windows(App& app) {
    cm::ToolOpeners o;
    o.character = [](HWND owner) { open_ripper_window(owner); };
    o.npc = [](HWND owner) { open_npc_window(owner); };
    o.keys = [](HWND owner, std::function<void()> on_changed) { open_keys_window(owner, std::move(on_changed)); };
    cm::set_tool_openers(std::move(o));
    const char* dir = std::getenv("CASTLEMIST_SHELL_TOOLS_TOUR");
    if (dir && *dir) start_tools_tour(app, dir);
}

void close_tool_windows() {
    stop_tools_tour();
    cm::set_tool_openers({});
    close_keys();
    close_ripper();
    close_npc();
}

HWND npc_top() { return g_npc ? g_npc->frame.top : nullptr; }
cm::NpcTool* npc_tool() { return g_npc ? g_npc->tool.get() : nullptr; }
HWND ripper_top() { return g_ripper ? g_ripper->frame.top : nullptr; }
cm::RipperTool* ripper_tool() { return g_ripper ? g_ripper->tool.get() : nullptr; }
void ripper_show_page(int page) {
    if (g_ripper) g_ripper->ui->set_page(page);
}
HWND keys_top() { return g_keys ? g_keys->frame.top : nullptr; }
cm::KeysTool* keys_tool() { return g_keys ? g_keys->tool.get() : nullptr; }

void close_tool_window(HWND top) {
    if (!top) return;
    if (g_keys && g_keys->frame.top == top) return close_keys();
    if (g_ripper && g_ripper->frame.top == top) return close_ripper();
    if (g_npc && g_npc->frame.top == top) return close_npc();
}

int tool_window_frames(HWND top) {
    if (g_keys && g_keys->frame.top == top) return g_keys->frame.frames;
    if (g_ripper && g_ripper->frame.top == top) return g_ripper->frame.frames;
    if (g_npc && g_npc->frame.top == top) return g_npc->frame.frames;
    return 0;
}

void place_tool_window(HWND top, int x, int y, int w, int h) {
    const auto place = [&](slint::Window& win) {
        win.set_position(slint::PhysicalPosition({x, y}));
        win.set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
    };
    if (g_npc && g_npc->frame.top == top) place(g_npc->ui->window());
    if (g_ripper && g_ripper->frame.top == top) place(g_ripper->ui->window());
    if (g_keys && g_keys->frame.top == top) place(g_keys->ui->window());
}

} // namespace castlemist::shell
