/// @file
/// @brief The dye helper's window (dyes_window.h): ui/dyes.slint and the glue to DyeHelper.

#include "dyes_window.h"

#include "dyes.h"  // generated from ui/dyes.slint, in namespace cmdyes
#include "drawn_side.h"
#include "shell_swap.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/theme.h"

#include <commdlg.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <optional>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace ce = castlemist::ui::char_editor;
using castlemist::colour::Rgb8;
using std::chrono::milliseconds;
using Tool = cm::DyeHelper;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}
slint::Color rgb(Rgb8 c) { return slint::Color::from_rgb_uint8(c[0], c[1], c[2]); }

// Shows @p rows in @p model: a list as long as before keeps its rows, and with them the keyboard's place. True when
// it is another model now.
template <typename T>
bool show(std::shared_ptr<slint::VectorModel<T>>& model, const std::vector<T>& rows) {
    if (model->row_count() != rows.size()) {
        model = std::make_shared<slint::VectorModel<T>>(rows);
        return true;
    }
    for (size_t i = 0; i < rows.size(); ++i)
        if (model->row_data(i) != std::optional<T>(rows[i])) model->set_row_data(i, rows[i]);
    return false;
}

std::optional<POINT> g_place;   // where the next one opens

struct DyesWin {
    slint::ComponentHandle<cmdyes::DyesWindow> ui = cmdyes::DyesWindow::create();
    HWND top = nullptr, owner = nullptr;
    cm::DyeHost host;
    std::function<std::string()> undo_tip;
    std::unique_ptr<Tool> tool;
    cm::SkinFinder::Host skin_host = cm::SkinFinder::app_host();
    std::unique_ptr<cm::SkinFinder> skins;
    std::vector<uint32_t> skin_order;
    slint::Timer wait, tick;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    cm::Palette palette{};
    std::shared_ptr<slint::VectorModel<cmdyes::DyeRow>> rows = std::make_shared<slint::VectorModel<cmdyes::DyeRow>>();
    std::shared_ptr<slint::VectorModel<cmdyes::DyeFound>> found = std::make_shared<slint::VectorModel<cmdyes::DyeFound>>();
    std::shared_ptr<slint::VectorModel<cmdyes::DyeReady>> sets = std::make_shared<slint::VectorModel<cmdyes::DyeReady>>();
    std::vector<uint32_t> order;               // the dyes of `found`
    std::optional<Rgb8> shown_want, before;    // in the field; before the dropper was picked up
    unsigned shown_picture = 0;
    float room_w = 0, room_h = 0;              // for the picture, points

    void apply_theme() {
        const auto& t = ui->global<cmdyes::Theme>();
        t.set_dark(palette.dark);
        t.set_bg(rgb(palette.bg));
        t.set_panel(rgb(palette.panel));
        t.set_raised(rgb(palette.card));
        t.set_hairline(rgb(palette.border));
        t.set_text(rgb(palette.text));
        t.set_muted(rgb(palette.subtle));
        t.set_accent(rgb(palette.accent));
        t.set_icons(ss(icon_font_family()));
    }

    void show_undo() {
        ui->set_can_undo(tool->can_undo());
        ui->set_undo_tip(ss(undo_tip()));
    }

    void show_worn() {
        const auto box = [](const Tool::Box& b) {
            cmdyes::DyeBox out{};
            out.kind = static_cast<int>(b.kind);
            out.rgb = rgb(b.rgb);
            out.name = ss(b.name);
            return out;
        };
        std::vector<cmdyes::DyeRow> worn;
        for (const Tool::Row& r : tool->rows()) {
            cmdyes::DyeRow row{};
            row.label = ss(r.name);
            row.a = box(r.boxes[0]);
            row.b = box(r.boxes[1]);
            row.c = box(r.boxes[2]);
            row.d = box(r.boxes[3]);
            worn.push_back(row);
        }
        if (show(rows, worn)) ui->set_rows(rows);
        ui->set_row_count(static_cast<int>(worn.size()));
        ui->set_at_row(tool->row());
        ui->set_at_channel(tool->channel());
        ui->set_target(ss(tool->target_text()));
        show_undo();
        ui->set_can_own(!worn.empty() && tool->rows()[static_cast<size_t>(tool->row())].boxes[static_cast<size_t>(tool->channel())].kind == Tool::Box::Kind::Dye);
        std::vector<cmdyes::DyeReady> ready;
        for (const ce::ReadySet& s : tool->ready_sets()) {
            cmdyes::DyeReady row{};
            row.label = ss(s.name);
            row.a = rgb(tool->swatch(s.dyes[0], 0));
            row.b = rgb(tool->swatch(s.dyes[1], 1));
            row.c = rgb(tool->swatch(s.dyes[2], 2));
            row.d = rgb(tool->swatch(s.dyes[3], 3));
            ready.push_back(row);
        }
        if (show(sets, ready)) ui->set_ready(sets);
        ui->set_ready_from(ss(tool->ready_from()));
    }

    void show_list() {
        std::vector<cmdyes::DyeFound> list;
        std::vector<uint32_t> ids;
        for (const Tool::Found& f : tool->found()) {
            cmdyes::DyeFound row{};
            row.label = ss(f.name);
            row.how_near = ss(f.how_near);
            row.rgb = rgb(f.rgb);
            row.cloth = rgb(f.on[0]);
            row.leather = rgb(f.on[1]);
            row.metal = rgb(f.on[2]);
            row.worn = f.worn;
            list.push_back(row);
            ids.push_back(f.id);
        }
        if (show(found, list)) ui->set_found(found);
        ui->set_found_count(static_cast<int>(list.size()));
        if (ids == order) return;
        order = std::move(ids);
        ui->invoke_list_top();
    }

    // The picture, as large as its place shows it.
    void fit_picture() {
        const cm::DyePicture& p = tool->picture();
        if (p.w > 0 && room_w >= 1 && room_h >= 1) ui->set_picture(fitted_image(ui, room_w, room_h, p.w, p.h, p.rgba));
    }

    void show_picture() {
        if (tool->picture_version() == shown_picture) return;
        shown_picture = tool->picture_version();
        const cm::DyePicture& p = tool->picture();
        std::vector<cmdyes::DyeMain> mains;
        for (const auto& m : p.main) {
            cmdyes::DyeMain row{};
            row.rgb = rgb(m.rgb);
            row.share = ss(std::to_string(std::max(1, static_cast<int>(m.share * 100 + 0.5f))) + " %");
            mains.push_back(row);
        }
        fit_picture();
        ui->set_mains(std::make_shared<slint::VectorModel<cmdyes::DyeMain>>(mains));
        ui->set_has_picture(p.w > 0);
    }

    void show_skins() {
        if (!skins) return;
        std::vector<cmdyes::DyeSkin> list;
        std::vector<uint32_t> ids;
        for (const cm::SkinFinder::Found& f : skins->found()) {
            cmdyes::DyeSkin row{};
            row.label = ss(f.name);
            row.detail = ss(f.fixed ? f.what + ", takes no dye" : f.what);
            row.share = ss(f.share);
            std::vector<cmdyes::DyePart> parts;
            for (const auto& c : f.main) {
                cmdyes::DyePart part{};
                part.rgb = rgb(c.rgb);
                part.share = static_cast<float>(c.share) / 255.0f;
                parts.push_back(part);
            }
            row.parts = std::make_shared<slint::VectorModel<cmdyes::DyePart>>(parts);
            list.push_back(row);
            ids.push_back(f.skin);
        }
        ui->set_skins_empty(ss(skins->empty_text()));
        std::string note = "The number is how much of the skin has the color, in its own dyes. The bar shows all its colors. A click opens the skin.";
        if (skins->progress() >= 0) note = "Reading the colors of all skins, once: " + std::to_string(static_cast<int>(skins->progress() * 100)) + "%. More skins come in while it reads.";
        else if (skins->found_in_all() > skins->found().size())
            note = "The " + std::to_string(skins->found().size()) + " skins with the most of it, of " + std::to_string(skins->found_in_all()) + ". " + note;
        ui->set_skins_note(ss(note));
        ui->set_skins_kind(skins->kind());
        if (ids != skin_order) {
            ui->set_skins(std::make_shared<slint::VectorModel<cmdyes::DyeSkin>>(list));
            ui->set_skins_count(static_cast<int>(list.size()));
            skin_order = std::move(ids);
            if (skins->progress() < 0) ui->invoke_skins_top();   // while more come in the list stays where it is
        }
        show_status();
    }

    void show_status() {
        ui->set_status(ss(ui->get_skins_page() && skins && !skins->status().empty() ? skins->status() : tool->status()));
    }

    void changed() {
        if (!tool) return;
        show_worn();
        ui->set_has_want(tool->wanted().has_value());
        if (tool->wanted()) ui->set_want(rgb(*tool->wanted()));
        if (tool->wanted() != shown_want) {
            shown_want = tool->wanted();
            ui->set_hex(ss(shown_want ? castlemist::colour::to_hex(*shown_want) : std::string()));
        }
        show_list();
        ui->set_material(tool->material());
        ui->set_reading(tool->reading());
        show_picture();
        if (skins) skins->want(tool->wanted());
        show_status();
    }

    void ready() {
        tool = std::make_unique<Tool>(host);
        tool->on_change = [this] { changed(); };
        skins = std::make_unique<cm::SkinFinder>(skin_host);
        skins->on_change = [this] { show_skins(); };
        ui->set_can_wear(skins->can_wear());
        tool->poll();
        changed();
        tick.start(slint::TimerMode::Repeated, milliseconds(50), [this] {
            if (owner && !IsWindow(owner)) return slint::invoke_from_event_loop([] { close_dyes_window(); });
            tool->poll();
            skins->poll();
            show_undo();
            const cm::Palette p = cm::palette();   // View > Theme
            if (p.bg == palette.bg && p.text == palette.text && p.accent == palette.accent && p.dark == palette.dark) return;
            palette = p;
            apply_theme();
            cm::apply_titlebar(top);
        });
    }

    // The colour window; nullopt when cancelled.
    std::optional<Rgb8> choose(std::optional<Rgb8> start) const {
        static COLORREF custom[16] = {};
        CHOOSECOLORW cc{};
        cc.lStructSize = sizeof cc;
        cc.hwndOwner = top;
        cc.lpCustColors = custom;
        cc.rgbResult = start ? RGB((*start)[0], (*start)[1], (*start)[2]) : RGB(255, 255, 255);
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (!ChooseColorW(&cc)) return std::nullopt;
        return Rgb8{GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult)};
    }

    std::wstring ask_picture() const {
        std::wstring file(4096, L'\0');
        OPENFILENAMEW o{};
        o.lStructSize = sizeof o;
        o.hwndOwner = top;
        o.lpstrFilter = L"Pictures (*.png;*.jpg;*.webp;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.webp;*.bmp;*.gif\0";
        o.lpstrFile = file.data();
        o.nMaxFile = static_cast<DWORD>(file.size());
        o.lpstrTitle = L"Open a picture to pick a color from";
        o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        if (!GetOpenFileNameW(&o)) return {};
        file.resize(std::wcslen(file.c_str()));
        return file;
    }

    // The dropper: only while the button is held is the screen read, one pixel at a time.
    void drop(int what, bool inside, std::optional<POINT> at = std::nullopt) {
        if (!tool) return;
        if (what == 0) before = tool->wanted();
        if (what == 1 && !inside) {
            POINT p{};
            if (at) p = *at;
            else if (!GetCursorPos(&p)) return;
            if (const auto c = cm::screen_colour(p); c && c != tool->wanted()) tool->want(*c);
        }
        if (what == 3 || (what == 2 && inside)) {   // let go on the button: as it was
            if (before) tool->want(*before);
            else tool->want_none();
        }
    }

    void wire() {
        ui->set_rows(rows);
        ui->set_found(found);
        ui->set_ready(sets);
        const auto act = [this](std::function<void(Tool&)> fn) {
            slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
                if (weak.lock() && tool) fn(*tool);
            });
        };
        // A window of Windows' own runs messages: this one can be gone after it.
        const auto ask = [this](std::function<void(const std::weak_ptr<bool>&)> fn) {
            slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
                if (weak.lock() && tool) fn(weak);
            });
        };
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_dyes_window(); }); });
        ui->on_select([act](int row, int c) { act([row, c](Tool& t) { t.select(row, c); }); });
        ui->on_put_on([act] { act([](Tool& t) { t.put_on(); }); });
        ui->on_clear_set([act] { act([](Tool& t) { t.clear_set(); }); });
        ui->on_own_color([act] { act([](Tool& t) { t.own_colour(); }); });
        ui->on_undo([act] { act([](Tool& t) { t.undo(); }); });
        ui->on_redo([act] { act([](Tool& t) { t.redo(); }); });
        ui->on_use_ready([act](int i) { act([i](Tool& t) { t.use_ready(i); }); });
        ui->on_hex_edited([this](slint::SharedString text) {
            const auto c = castlemist::colour::parse_hex(str(text));
            if (!c || !tool) return;
            shown_want = *c;   // the field stays as it is typed
            tool->want(*c);
        });
        ui->on_hex_entered([act](slint::SharedString text) { act([text = str(text)](Tool& t) { t.want_text(text); }); });
        ui->on_palette([this, ask] {
            ask([this](const std::weak_ptr<bool>& weak) {
                const auto c = choose(tool->wanted());
                if (c && weak.lock() && tool) tool->want(*c);
            });
        });
        ui->on_want_none([act] { act([](Tool& t) { t.want_none(); }); });
        ui->on_drop([this](int what, bool inside) { drop(what, inside); });
        ui->on_open_picture([this, ask] {
            ask([this](const std::weak_ptr<bool>& weak) {
                const std::wstring file = ask_picture();
                if (!file.empty() && weak.lock() && tool) tool->open_picture(file);
            });
        });
        ui->on_paste_picture([this, act] { act([this](Tool& t) { t.paste_picture(top); }); });
        ui->on_picture_room([this, act](float w, float h) {
            if (w == room_w && h == room_h) return;
            room_w = w, room_h = h;
            act([this](Tool&) { fit_picture(); });
        });
        ui->global<cmdyes::Theme>().on_rescaled([this, act] { act([this](Tool&) { fit_picture(); }); });
        ui->on_close_picture([act] { act([](Tool& t) { t.close_picture(); }); });
        ui->on_in_picture([this](float x, float y) {
            if (tool) tool->want_in_picture(x, y);
        });
        ui->on_use_main([act](int i) { act([i](Tool& t) { t.want_main(i); }); });
        ui->on_picture_set([act] { act([](Tool& t) { t.set_from_picture(); }); });
        ui->on_searched([this, act](slint::SharedString words) {
            act([this, words = str(words)](Tool& t) {
                t.search(words);
                skins->search(words);
            });
        });
        ui->on_page_picked([this, act](bool on) {
            act([this, on](Tool&) {
                ui->set_skins_page(on);
                skins->say({});
                skins->show(on);
                show_skins();
            });
        });
        ui->on_skins_kind_picked([this, act](int kind) { act([this, kind](Tool&) { skins->set_kind(kind); }); });
        ui->on_skin_open([this, act](int i) { act([this, i](Tool&) { skins->open(static_cast<size_t>(i)); }); });
        ui->on_skin_wear([this, act](int i) { act([this, i](Tool&) { skins->wear(static_cast<size_t>(i)); }); });
        ui->on_material_picked([act](int m) { act([m](Tool& t) { t.set_material(m); }); });
        ui->on_pick([this, act](int i) {
            if (i >= 0 && static_cast<size_t>(i) < order.size()) act([dye = order[static_cast<size_t>(i)]](Tool& t) { t.pick(dye); });
        });
    }

    // Beside its owner where the screen has room, else over its left edge.
    POINT place(const SIZE& size) const {
        RECT o{};
        if (!owner || !GetWindowRect(owner, &o)) return {80, 80};
        MONITORINFO m{};
        m.cbSize = sizeof m;
        GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &m);
        const RECT& w = m.rcWork;
        LONG x = o.right;
        if (x + size.cx > w.right) x = o.left - size.cx >= w.left ? o.left - size.cx : std::max(o.left, w.left) + 12;
        return {x, std::clamp(o.top + 60, w.top, std::max(w.top, w.bottom - size.cy))};
    }

    void open() {
        palette = cm::palette();
        apply_theme();
        ui->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
        ui->show();
        wait.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            wait.stop();
            top = h;
            make_window_opaque(top);
            if (owner && owner != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            set_window_icon(top);
            cm::apply_titlebar(top);
            if (!g_place) {
                RECT now{};
                GetWindowRect(top, &now);
                const POINT at = place({now.right - now.left, now.bottom - now.top});
                ui->window().set_position(slint::PhysicalPosition({at.x, at.y}));
            }
            ready();
        });
    }

    void close() {
        *alive = false;
        wait.stop();
        tick.stop();
        skins.reset();
        tool.reset();
        ui->hide();
    }
};

std::unique_ptr<DyesWin> g_dyes;

} // namespace

void open_dyes_window(HWND owner, std::function<ce::CharCreator*()> creator, std::function<void()> coming, std::function<std::string(uint32_t)> wear) {
    owner = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    if (g_dyes && g_dyes->owner == owner) {
        if (g_dyes->top) SetForegroundWindow(g_dyes->top);
        return;
    }
    close_dyes_window();
    g_dyes = std::make_unique<DyesWin>();
    g_dyes->owner = owner;
    g_dyes->skin_host.wear = std::move(wear);
    cm::DyeHost& h = g_dyes->host;
    h.palette = [] { return castlemist::ripper::dye_palette(); };
    h.things = [creator] {
        const ce::CharCreator* c = creator();
        return c && c->live() ? ce::dyeable(c->editor()) : std::vector<ce::DyeThing>{};
    };
    h.busy = [creator] {
        const ce::CharCreator* c = creator();
        return c && (c->building() || c->changing());
    };
    h.put = [creator, coming](const ce::Editor::Picks& picks) {
        ce::CharCreator* c = creator();
        if (!c) return;
        coming();
        c->dye(picks);
    };
    h.undo = [creator] {
        if (ce::CharCreator* c = creator()) c->undo();
    };
    h.redo = [creator] {
        if (ce::CharCreator* c = creator()) c->redo();
    };
    h.can_undo = [creator] {
        const ce::CharCreator* c = creator();
        return c && c->can_undo();
    };
    h.can_redo = [creator] {
        const ce::CharCreator* c = creator();
        return c && c->can_redo();
    };
    g_dyes->undo_tip = [creator] {
        const ce::CharCreator* c = creator();
        return c ? c->undo_tip() : std::string();
    };
    g_dyes->wire();
    g_dyes->ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_dyes_window(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    if (g_place) place_dyes_window(g_place->x, g_place->y);
    g_dyes->open();
}

void close_dyes_window() {
    if (!g_dyes) return;
    const std::unique_ptr<DyesWin> gone = std::move(g_dyes);
    gone->close();
    if (gone->owner && IsWindow(gone->owner)) SetFocus(gone->owner);
}

void close_dyes_of(HWND owner) {
    if (g_dyes && owner && g_dyes->owner == owner) close_dyes_window();
}

void dyes_character_changed(const std::string& error) {
    if (!g_dyes || !g_dyes->tool) return;
    if (g_dyes->skins) g_dyes->skins->say({});   // what it said is done, or was not
    g_dyes->tool->stale(error);
}

HWND dyes_top() { return g_dyes ? g_dyes->top : nullptr; }
const slint::Window* dyes_ui() { return g_dyes ? &g_dyes->ui->window() : nullptr; }
cm::SkinFinder* dyes_skins() { return g_dyes ? g_dyes->skins.get() : nullptr; }
void dyes_page(bool skins) {
    if (g_dyes) g_dyes->ui->invoke_page_picked(skins);
}
cm::DyeHelper* dyes_tool() { return g_dyes ? g_dyes->tool.get() : nullptr; }

void place_dyes_window(int x, int y) {
    g_place = POINT{x, y};
    if (g_dyes) g_dyes->ui->window().set_position(slint::PhysicalPosition({x, y}));
}

void dyes_drop(POINT at) {
    if (!g_dyes) return;
    g_dyes->drop(0, true);
    g_dyes->drop(1, false, at);
    g_dyes->drop(2, false);
}

} // namespace castlemist::shell
