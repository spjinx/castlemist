/// @file
/// @brief The window of Tools > Favorites (tool_windows.h): ui/favorites.slint over the
///        model of castlemist/ui/shell_favorites.h.

#include "tool_windows.h"

#include "open_thing.h"
#include "drawn_side.h"
#include "shell_app.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "favorites.h"  // generated from ui/favorites.slint, in namespace cmfavorites

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_collectibles.h"
#include "castlemist/ui/shell_favorites.h"
#include "castlemist/ui/shell_tools.h"

#include <commdlg.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace aui = cmfavorites;
using castlemist::character::kFileKind;
using std::chrono::milliseconds;
using Tool = cm::FavoritesTool;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

/// The clipboard's text; nothing when it has none or far too much.
std::string clipboard_text(HWND owner) {
    std::string out;
    if (!OpenClipboard(owner)) return out;
    if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        const size_t most = GlobalSize(h) / sizeof(wchar_t);
        if (const auto* w = static_cast<const wchar_t*>(GlobalLock(h))) {
            if (most <= castlemist::character::kSharedBytesMost) out = to_utf8(std::wstring(w, wcsnlen(w, most)));
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct FavoritesWin {
    App& app;
    slint::ComponentHandle<aui::FavoritesWindow> ui = aui::FavoritesWindow::create();
    std::shared_ptr<slint::VectorModel<aui::FvRow>> rows = std::make_shared<slint::VectorModel<aui::FvRow>>();
    std::shared_ptr<slint::VectorModel<aui::FvSide>> side = std::make_shared<slint::VectorModel<aui::FvSide>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, note_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    std::string noted;            ///< the thing the note box is of
    std::string revealed;         ///< the thing that was scrolled to last
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit FavoritesWin(App& a) : app(a) {}
    ~FavoritesWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    // What is typed in the note box is kept first.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (!weak.lock() || !tool) return;
            keep_note();
            fn(*tool);
        });
    }

    void keep_note() {
        if (!note_timer.running()) return;   // nothing was typed
        note_timer.stop();
        if (tool && !noted.empty() && tool->picked().row.key == noted) tool->set_note(str(ui->get_note()));
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<aui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    const aui::Drawn& drawn() const { return ui->global<aui::Drawn>(); }
    /// @p points: how large the window draws the picture.
    aui::FvRow to_row(const Tool::Row& r, size_t at, float points) {
        aui::FvRow c{};
        c.at = static_cast<int>(at);
        c.name = ss(r.name);
        c.about = ss(r.about);
        c.note = ss(r.note);
        c.gone = r.gone;
        c.icon = r.icon;
        c.tone = r.tone;
        const Tool::Picture* p = tool->picture(r.file, r.model, drawn_side(ui, points));
        c.state = !p ? 0 : p->px.empty() ? 2 : 1;
        if (c.state == 1) c.picture = to_image(*p);
        return c;
    }

    size_t first() const { return static_cast<size_t>(std::max(0, ui->get_first())); }

    /// Fills the rows on show; the others do not exist.
    void fill_rows() {
        const size_t from = first();
        const size_t end = std::min(tool->row_count(), from + static_cast<size_t>(std::max(0, ui->get_shown())));
        const size_t n = end > from ? end - from : 0;
        while (rows->row_count() > n) rows->erase(rows->row_count() - 1);
        const size_t had = rows->row_count();
        // From the last to the first: the pictures asked for last are read first.
        std::vector<aui::FvRow> made(n);
        for (size_t i = n; i-- > 0;) made[i] = to_row(tool->row(from + i), from + i, drawn().get_row());
        for (size_t i = 0; i < n; ++i) {
            if (i < had) rows->set_row_data(i, made[i]);
            else rows->push_back(made[i]);
        }
    }

    void picture_here(uint32_t file) {
        for (size_t i = 0; i < rows->row_count(); ++i)
            if (const Tool::Row r = tool->row(first() + i); r.file == file) rows->set_row_data(i, to_row(r, first() + i, drawn().get_row()));
        if (const Tool::Picked p = tool->picked(); p.any && p.row.file == file) ui->set_one(to_row(p.row, 0, drawn().get_picked()));
    }

    void show_side() {
        const std::vector<Tool::SideRow> lines = tool->side();
        while (side->row_count() > lines.size()) side->erase(side->row_count() - 1);
        for (size_t i = 0; i < lines.size(); ++i) {
            aui::FvSide s{};
            s.name = ss(lines[i].name);
            s.count = ss(cm::format_count(lines[i].count));
            s.current = lines[i].current;
            if (i < side->row_count()) side->set_row_data(i, s);
            else side->push_back(s);
        }
        const std::string name = tool->list_name();
        if (str(ui->get_list_name()) != name) ui->set_renaming(false);
        ui->set_list_name(ss(name));
        ui->set_collection(tool->is_collection());
    }

    void show_detail() {
        const Tool::Picked p = tool->picked();
        ui->set_current(tool->picked_row());
        ui->set_picked(p.any);
        ui->set_one(p.any ? to_row(p.row, 0, drawn().get_picked()) : aui::FvRow{});
        ui->set_line(ss(p.line));
        ui->set_warning(ss(p.warning));
        ui->set_can_open(p.can_open);
        ui->set_can_up(p.can_up);
        ui->set_can_down(p.can_down);
        // Only for another thing: the user may be typing.
        if (noted != p.row.key) {
            noted = p.row.key;
            note_timer.stop();
            ui->set_note(ss(p.row.note));
        }
        const auto lists = std::make_shared<slint::VectorModel<aui::FvIn>>();
        for (const Tool::In& l : p.lists) {
            aui::FvIn in{};
            in.name = ss(l.name);
            in.is_in = l.in;
            lists->push_back(in);
        }
        ui->set_lists(lists);
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Side) show_side();
        if (c & Tool::Rows) {
            ui->set_count(static_cast<int>(tool->row_count()));
            ui->set_empty_text(ss(tool->empty_text()));
        }
        if (c & Tool::Top) ui->invoke_to_top();
        if (c & (Tool::Rows | Tool::Top)) fill_rows();
        if (c & (Tool::Rows | Tool::Detail)) {
            show_detail();
            // Where the picked one is now, but only when it moved: the user may have scrolled away.
            const std::string now = tool->list() + noted + std::to_string(tool->picked_row());
            if (now != revealed) ui->invoke_reveal(tool->picked_row());
            revealed = now;
        }
        ui->set_status(ss(tool->status()));
        ui->set_problem(tool->problem());
    }

    /// What the main list says of a file.
    Tool::FileFacts facts(uint32_t base) const {
        Tool::FileFacts f;
        if (!app.cat) return f;
        const auto it = app.cat->row_of_base.find(base);
        if (it == app.cat->row_of_base.end()) return f;
        f.type = app.cat->labels[app.cat->label[it->second]];
        if (!app.cat->indexed) return f;
        f.tone = app.cat->leaf_tone[app.cat->leaf[it->second]];
        f.icon = cm::category_icon(cm::kind_path(app.cat->kind_of_row(it->second)));
        f.texture = f.tone == cm::kTextures;
        f.model = cm::is_mesh_kind(app.cat->kind_of_row(it->second));
        return f;
    }

    // ---- sharing ----

    std::string text_to_share() { return tool->shared_text(ui->get_with_notes()); }

    void save_list() {
        const std::string name = tool->list_name(), text = text_to_share();
        if (text.empty()) return;
        const std::weak_ptr<bool> here = alive;
        const auto path = cm::pick_save_file(top, L"Save the collection", L"Castlemist collection (*.json)\0*.json\0", L"json",
                                             to_wide(castlemist::character::shared_file_name(name)));
        if (!here.lock() || !tool || !path) return;
        std::string error;
        const bool ok = castlemist::core::write_atomic(std::filesystem::path(*path), text, error);
        tool->say(ok ? "Saved. A friend can add it with Open file." : "The file was not saved: " + error);
    }

    void copy_list() {
        const std::string text = text_to_share();
        if (!text.empty()) tool->say(copy_text(top, to_wide(text)) ? "Copied. A friend can add it with Paste." : "The clipboard is busy. Try again.");
    }

    void open_list() {
        wchar_t path[2048] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = top;
        ofn.lpstrTitle = L"Open a collection";
        ofn.lpstrFilter = L"Castlemist collection (*.json)\0*.json\0All files\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = 2048;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        const std::weak_ptr<bool> here = alive;
        if (!GetOpenFileNameW(&ofn) || !here.lock() || !tool) return;
        std::string text, error;
        if (!castlemist::character::read_shared_file(path, text, error)) return tool->say(error);
        tool->add_shared(text);
    }

    void paste_list() {
        const std::string text = clipboard_text(top);
        if (text.empty()) return tool->say("There is no text to paste. Copy a collection first.");
        tool->add_shared(text);
    }

    void delete_list() {
        if (!tool->is_collection()) return;
        const std::string id = tool->list();
        const std::weak_ptr<bool> here = alive;
        const std::string words = "Delete the collection \"" + tool->list_name() + "\"?\n\nOnly the list goes. The things in it stay in your other lists and in the game files.";
        const int answer = MessageBoxW(top, to_wide(words).c_str(), L"Favorites", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        if (here.lock() && tool && answer == IDYES && tool->list() == id) tool->remove();
    }

    void rename_now() {
        // The box is there on the next turn.
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive)] {
            if (weak.lock() && tool) ui->invoke_start_renaming();
        });
    }

    static std::string list_at(const Tool& t, std::ptrdiff_t at) {
        const auto lines = t.side();
        return at >= 0 && at < static_cast<std::ptrdiff_t>(lines.size()) ? lines[static_cast<size_t>(at)].id : t.list();
    }

    void wire() {
        ui->set_rows(rows);
        ui->set_side(side);
        ui->on_side_picked([this](int at) { act([at](Tool& t) { t.pick_list(list_at(t, at)); }); });
        ui->on_side_stepped([this](int by) {
            act([by](Tool& t) {
                const auto lines = t.side();
                const auto now = std::ranges::find_if(lines, [](const Tool::SideRow& l) { return l.current; }) - lines.begin();
                t.pick_list(list_at(t, now + by));
            });
        });
        ui->on_rows_moved([this] { act([this](Tool&) { fill_rows(); }); });
        ui->on_row_picked([this](int at) { act([at](Tool& t) { t.pick(at); }); });
        ui->on_stepped([this](int by) { act([by](Tool& t) { t.step(by); }); });
        ui->on_open_one([this] { act([](Tool& t) { t.open(); }); });
        ui->on_moved([this](int by) { act([by](Tool& t) { t.move(by); }); });
        ui->on_take_out([this] { act([](Tool& t) { t.take_out(); }); });
        ui->on_note_edited([this] {
            note_timer.start(slint::TimerMode::Repeated, milliseconds(900), [this] { keep_note(); });   // which stops it
        });
        ui->on_in_toggled([this](int at) {
            act([at](Tool& t) {
                const auto lists = t.picked().lists;
                if (at >= 0 && static_cast<size_t>(at) < lists.size()) t.toggle_in(lists[static_cast<size_t>(at)].id);
            });
        });
        ui->on_new_list([this] {
            act([this](Tool& t) {
                if (t.create()) rename_now();
            });
        });
        ui->on_rename([this](slint::SharedString name) {
            act([this, name = str(name)](Tool& t) {
                if (!t.rename(name)) return;   // the box stays, the status says why
                ui->set_renaming(false);
                ui->invoke_focus_list();
            });
        });
        ui->on_delete_list([this] { act([this](Tool&) { delete_list(); }); });
        ui->on_save_list([this] { act([this](Tool&) { save_list(); }); });
        ui->on_copy_list([this] { act([this](Tool&) { copy_list(); }); });
        ui->on_open_list([this] { act([this](Tool&) { open_list(); }); });
        ui->on_paste_list([this] { act([this](Tool&) { paste_list(); }); });
        ui->global<aui::Theme>().on_rescaled([this] { act([this](Tool&) { fill_rows(), show_detail(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_favorites_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_favorites_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.facts = [this](uint32_t base) { return facts(base); };
        host.open = [this](const cm::FavoriteThing& t, uint32_t base, std::string& why) { return castlemist::shell::open_thing(app, t, base, why); };
        tool = std::make_unique<Tool>(cm::favorites(), std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_picture = [this](uint32_t file) { picture_here(file); };
        colours();
        (void)ui->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
        ui->show();
        tool->start();
        ui->invoke_focus_list();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_favorites_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this, cat = app.cat]() mutable {
            if (!same_palette(cm::palette(), palette)) colours();
            // The main list read its index: what the files are is known now.
            if (cat != app.cat) {
                cat = app.cat;
                fill_rows();
                show_detail();
            }
        });
    }

    void close() {
        keep_note();
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &note_timer}) t->stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<FavoritesWin> g_favorites;

} // namespace

void install_favorites_window(App& app) { g_app_shell = &app; }

void open_favorites_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_favorites) {
        g_favorites = std::make_unique<FavoritesWin>(*g_app_shell);
        if (g_place) place_favorites_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_favorites->open();
    } else if (g_favorites->top) {
        raise_tool_window(g_favorites->top);
    }
}

void show_favorites_list(const std::string& id, bool rename) {
    open_favorites_window();
    if (!g_favorites) return;
    g_favorites->act([id](cm::FavoritesTool& t) { t.pick_list(id); });
    if (rename) g_favorites->rename_now();
}

void close_favorites_window() {
    if (!g_favorites) return;
    const std::unique_ptr<FavoritesWin> gone = std::move(g_favorites);
    gone->close();
}

HWND favorites_top() { return g_favorites ? g_favorites->top : nullptr; }
cm::FavoritesTool* favorites_tool() { return g_favorites ? g_favorites->tool.get() : nullptr; }

void place_favorites_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_favorites) return;
    g_favorites->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_favorites->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
