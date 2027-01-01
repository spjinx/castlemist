/// @file
/// @brief The windows of Tools > Add-ons (tool_windows.h): ui/addons.slint over the controller of
///        castlemist/ui/shell_addons.h, and the buttons of the main window's header that start one.
///
/// The list, the answer and the buttons share one controller. It is made when it is first needed:
/// at the start only when an add-on was ever switched on.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "addons.h"  // generated from ui/addons.slint, in namespace cmaddons

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_addons.h"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

namespace castlemist::shell {
namespace {

namespace cui = cmaddons;
namespace addon = castlemist::addon;
using std::chrono::milliseconds;
using Tool = cm::AddonTool;

constexpr UINT_PTR kSubclassId = 0x414F, kSyncTimer = 0x414F;   // 'AO'
constexpr UINT kFirstMenuId = 50000;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

App* g_app_shell = nullptr;
std::optional<RECT> g_place;   // where the tour wants them: left, top, width, height

LRESULT CALLBACK addons_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native 3D view
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, addons_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

/// What both windows do the same way: their native window, their colours, their end.
template <class Ui>
struct Frame {
    slint::ComponentHandle<Ui> ui = Ui::create();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    std::function<void()> on_sync;

    ~Frame() { *alive = false; }
    // On the next turn of the event loop, never inside a Slint callback.
    void later(std::function<void()> fn) {
        slint::invoke_from_event_loop([weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock()) fn();
        });
    }
    void colours() {
        palette = cm::palette();
        apply_theme(ui->template global<cui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }
    void place(int x, int y, int w, int h) {
        ui->window().set_position(slint::PhysicalPosition({x, y}));
        ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
    }
    /// @p sync: also before every frame; for a window with a native view.
    void open(std::function<void()> ready, std::function<void()> sync = {}) {
        on_sync = std::move(sync);
        colours();
        if (g_place) place(g_place->left, g_place->top, g_place->right, g_place->bottom);
        const auto error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            if (state == slint::RenderingState::BeforeRendering && on_sync) on_sync();
        });
        const bool notifier = !error.has_value();
        ui->show();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this, notifier, ready = std::move(ready)] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            const auto go = ready;   // stopping the timer lets go of this function
            top = h;
            SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            const HWND over = g_app_shell ? g_app_shell->top : nullptr;
            if (over && over != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(over));
            dress_tool_window(top, over);
            if (g_place) place(g_place->left, g_place->top, g_place->right, g_place->bottom);
            SetWindowSubclass(top, addons_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
            if (on_sync) SetTimer(top, kSyncTimer, notifier ? 100 : 16, nullptr);
            open_timer.stop();
            if (go) go();
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }
    void close() {
        *alive = false;
        open_timer.stop();
        theme_timer.stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            SetWindowSubclass(top, addons_proc, kSubclassId, 0);
        }
    }
};

void close_list();
void close_answer();

struct ListWin {
    Tool& tool;
    Frame<cui::AddonsWindow> frame;
    std::string asking, message;

    explicit ListWin(Tool& t) : tool(t) {}

    void fill() {
        const auto rows = std::make_shared<slint::VectorModel<cui::AoRow>>();
        for (const Tool::Row& r : tool.rows()) {
            cui::AoRow c{};
            c.id = ss(r.id);
            c.name = ss(r.name);
            c.by = ss(r.by);
            c.about = ss(r.about);
            c.files = ss(r.files);
            c.trouble = ss(r.trouble);
            c.on = r.on;
            c.can_switch = r.can_switch;
            rows->push_back(c);
        }
        const auto& ui = frame.ui;
        ui->set_rows(rows);
        ui->set_looked(tool.looked());
        ui->set_busy(tool.looking());
        ui->set_asking(ss(asking));
        ui->set_message(ss(message));
    }
    void ask(const std::string& id) {
        asking = id;
        fill();
    }
    void switched(const std::string& id) {
        for (const Tool::Row& r : tool.rows()) {
            if (r.id != id) continue;
            if (!r.on) return ask(id);
            asking.clear();
            return tool.switch_off(id);
        }
    }
    void open_folder(const std::string& id) {
        std::error_code ec;
        const std::filesystem::path folder = id.empty() ? tool.folder() : tool.folder_of(id);
        if (id.empty()) std::filesystem::create_directories(folder, ec);
        message = !folder.empty() && std::filesystem::is_directory(folder, ec) ? "" : "The folder is not there.";
        // "explore" opens a folder and nothing else, whatever its name is.
        if (message.empty() && reinterpret_cast<INT_PTR>(ShellExecuteW(frame.top, L"explore", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            message = "The folder could not be opened.";
        fill();
    }
    void open() {
        const auto& ui = frame.ui;
        ui->set_warning(ss(cm::kAddonWarning));
        ui->on_switched([this](slint::SharedString id) { frame.later([this, id = str(id)] { switched(id); }); });
        ui->on_yes([this] {
            frame.later([this] {
                const std::string id = std::exchange(asking, {});
                tool.switch_on(id);
            });
        });
        ui->on_no([this] { frame.later([this] { ask({}); }); });
        ui->on_open_folder([this](slint::SharedString id) { frame.later([this, id = str(id)] { open_folder(id); }); });
        ui->on_look_again([this] {
            frame.later([this] {
                asking.clear();
                message.clear();
                tool.look();
            });
        });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_list(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_list(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
        frame.open({});
        tool.look();
    }
};

struct AnswerWin {
    Tool& tool;
    Frame<cui::AnswerWindow> frame;
    std::shared_ptr<slint::VectorModel<cui::AoLine>> rows = std::make_shared<slint::VectorModel<cui::AoLine>>();
    slint::Timer clock;
    size_t tab = 0;
    std::vector<int> at;   // where each column of the table starts, in characters
    std::unique_ptr<castlemist::ui::ModelSurface> surface;
    bool no_view = false;

    explicit AnswerWin(Tool& t) : tool(t) {}

    const cm::AddonPart* part() const {
        const cm::AddonRun& r = tool.run();
        return !r.running && tab < r.parts.size() ? &r.parts[tab] : nullptr;
    }
    static cui::AoCell cell(std::string_view text, int at, int wide) {
        cui::AoCell c{};
        c.text = ss(text);
        c.at = at;
        c.wide = wide;
        return c;
    }

    /// Fills the rows on show; the others do not exist.
    void fill_rows() {
        const cm::AddonPart* p = part();
        const bool text = p && p->kind == addon::Part::Kind::Text && p->text, table = p && p->kind == addon::Part::Kind::Table;
        const size_t count = text ? p->rows.rows.size() : table ? p->table.rows.size() : 0;
        const size_t first = std::min(count, static_cast<size_t>(std::max(0, frame.ui->get_first())));
        const size_t n = std::min(count - first, static_cast<size_t>(std::max(0, frame.ui->get_shown())));
        std::vector<cui::AoLine> made(n);
        for (size_t i = 0; i < n; ++i) {
            cui::AoLine& l = made[i];
            l = cui::AoLine{};
            l.at = static_cast<int>(first + i);
            const auto cells = std::make_shared<slint::VectorModel<cui::AoCell>>();
            if (text) {
                const cm::TextRowView row = cm::text_row(*p->text, p->rows, first + i, true);
                l.head = row.heading;
                for (const cm::TextRun& run : row.runs) {
                    l.head = l.head || run.tone == cm::TextTone::Heading;
                    cells->push_back(cell(run.text, run.col, static_cast<int>(run.text.size())));
                }
            } else {
                const std::vector<std::string>& row = p->table.rows[first + i];
                for (size_t c = 0; c < row.size(); ++c) cells->push_back(cell(row[c], at[c], p->widths[c]));
            }
            l.cells = cells;
        }
        while (rows->row_count() > n) rows->erase(rows->row_count() - 1);
        for (size_t i = 0; i < n; ++i) {
            if (i < rows->row_count()) rows->set_row_data(i, made[i]);
            else rows->push_back(made[i]);
        }
    }

    void show_part() {
        const auto& ui = frame.ui;
        const cm::AddonPart* p = part();
        const auto heads = std::make_shared<slint::VectorModel<cui::AoCell>>();
        int columns = 0, count = 0, look = -1;
        at.clear();
        ui->set_picture({});
        if (p) {
            look = static_cast<int>(p->kind);
            if (p->kind == addon::Part::Kind::Text) {
                count = static_cast<int>(p->rows.rows.size());
                columns = p->rows.max_cols;
            } else if (p->kind == addon::Part::Kind::Table) {
                count = static_cast<int>(p->table.rows.size());
                for (size_t c = 0; c < p->widths.size(); ++c) {
                    at.push_back(columns);
                    heads->push_back(cell(p->table.columns[c], columns, p->widths[c]));
                    columns += p->widths[c] + 2;
                }
            } else if (p->kind == addon::Part::Kind::Picture) {
                slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(p->picture.width, p->picture.height);
                std::memcpy(buf.begin(), p->picture.rgba.data(), std::min(p->picture.rgba.size(), size_t(p->picture.width) * p->picture.height * 4));
                ui->set_picture(slint::Image(buf));
            }
        }
        const bool model = p && p->kind == addon::Part::Kind::Model && p->model;
        if (model && !surface && frame.top) {
            surface = castlemist::ui::ModelSurface::create(frame.top);
            no_view = !surface;
        }
        if (surface) surface->set_model(model ? p->model : nullptr);
        ui->set_no_view(no_view);
        ui->set_heads(heads);
        ui->set_columns(columns);
        ui->set_count(count);
        ui->set_tab(static_cast<int>(tab));
        ui->set_look(look);
        ui->invoke_home();
        std::string note = p ? p->note : "";
        if (const std::string& left_out = tool.run().notes; !left_out.empty()) note += (note.empty() ? "" : " ") + left_out;
        ui->set_note(ss(note));
        fill_rows();
        sync();
    }

    void show_run() {
        const auto& ui = frame.ui;
        const cm::AddonRun& r = tool.run();
        tab = 0;
        ui->set_name(ss(r.name));
        ui->set_file(ss(r.file));
        ui->set_foot(ss("This is the add-on " + r.name + (r.author.empty() ? "" : " by " + r.author) + ". Castlemist does not check what it shows."));
        ui->set_running(r.running);
        ui->set_seconds(static_cast<int>(tool.running_for()));
        ui->set_error(ss(r.error));
        ui->set_said(ss(r.said));
        const auto tabs = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const cm::AddonPart& p : r.parts) tabs->push_back(ss(p.name));
        ui->set_tabs(tabs);
        show_part();
        if (r.running) clock.start(slint::TimerMode::Repeated, milliseconds(500), [this] { frame.ui->set_seconds(static_cast<int>(tool.running_for())); });
        else clock.stop();
    }

    void sync() {
        if (!surface || !frame.top) return;
        const auto& ui = frame.ui;
        const float k = ui->window().scale_factor();
        const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
        const RECT r{px(ui->get_host_x()), px(ui->get_host_y()), px(ui->get_host_x() + ui->get_host_w()), px(ui->get_host_y() + ui->get_host_h())};
        if (IsIconic(frame.top) || !surface->has_model() || r.right - r.left < 8 || r.bottom - r.top < 8) return surface->hide();
        surface->place(r);
    }

    void copy() {
        const cm::AddonPart* p = part();
        if (!p) return;
        std::string text;
        if (p->kind == addon::Part::Kind::Table) text = cm::addon_table_text(p->table);
        else if (p->text)
            for (const char c : cm::text_plain(*p->text)) text += c == '\n' ? std::string("\r\n") : std::string(1, c);
        copy_text(frame.top, to_wide(text));
    }

    void open() {
        const auto& ui = frame.ui;
        ui->set_rows(rows);
        ui->on_tab_picked([this](int i) {
            frame.later([this, i] {
                tab = static_cast<size_t>(std::max(0, i));
                show_part();
            });
        });
        ui->on_rows_moved([this] { frame.later([this] { fill_rows(); }); });
        ui->on_stop([this] { frame.later([this] { tool.stop(); }); });
        ui->on_copy([this] { frame.later([this] { copy(); }); });
        ui->on_view_reset([this] {
            frame.later([this] {
                if (surface) surface->reset_view();
            });
        });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_answer(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_answer(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
        show_run();
        frame.open([this] { show_part(); }, [this] { sync(); });
    }
};

std::unique_ptr<Tool> g_tool;
std::unique_ptr<ListWin> g_list;
std::unique_ptr<AnswerWin> g_answer;

/// What the file on show is, read once for each file.
struct Shown {
    uint32_t serial = 0;
    const void* bytes = nullptr;
    addon::FileFacts facts;
} g_shown;

Tool& the_tool() {
    if (!g_tool) {
        g_tool = std::make_unique<Tool>(Tool::app_host());
        g_tool->on_change = [](unsigned changed) {
            if (g_list && (changed & Tool::Rows)) g_list->fill();
            if (g_answer && (changed & Tool::Answer)) g_answer->show_run();
            if ((changed & Tool::Rows) && g_app_shell && g_app_shell->core_ready && !g_app_shell->quitting) g_app_shell->refresh_viewer();
        };
    }
    return *g_tool;
}

void close_list() {
    if (!g_list) return;
    const std::unique_ptr<ListWin> gone = std::move(g_list);
    gone->frame.close();
    gone->frame.ui->hide();
}

void close_answer() {
    if (!g_answer) return;
    if (g_tool) g_tool->stop();   // nobody waits for it any more
    const std::unique_ptr<AnswerWin> gone = std::move(g_answer);
    gone->clock.stop();
    gone->frame.close();
    gone->surface.reset();   // the native view goes before its window
    gone->frame.ui->hide();
}

std::vector<Tool::Offer> offers() {
    if (!g_app_shell || !g_tool || !g_tool->any_on()) return {};
    const auto bytes = cm::bytes_on_show();
    if (!bytes) return {};
    if (g_shown.bytes != bytes->data() || g_shown.serial != g_app_shell->applied_serial)
        g_shown = {g_app_shell->applied_serial, bytes->data(), addon::facts_of(*bytes)};
    return g_tool->offers(g_shown.facts);
}

void start(const std::string& id) {
    if (!g_tool || !g_app_shell) return;
    cm::AddonFile file;
    file.bytes = cm::bytes_on_show();
    if (!file.bytes) return;
    file.base_id = g_app_shell->applied_base;
    if (file.base_id) file.file_ids = cm::file_ids_of_base(file.base_id);
    file.title = str(g_app_shell->ui->get_preview_title());
    if (file.title.empty()) file.title = file.base_id ? "File " + std::to_string(file.base_id) : "A file";
    g_tool->start(id, std::move(file));
    if (!g_tool->run().running) return;
    if (!g_answer) {
        g_answer = std::make_unique<AnswerWin>(*g_tool);
        g_answer->open();
    } else if (g_answer->frame.top) {
        raise_tool_window(g_answer->frame.top);
    }
}

} // namespace

void install_addons_window(App& app) {
    g_app_shell = &app;
    std::error_code ec;
    if (std::filesystem::exists(cm::default_addon_switches_file(), ec)) the_tool().look();
}

void open_addons_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_list) {
        g_list = std::make_unique<ListWin>(the_tool());
        g_list->open();
    } else if (g_list->frame.top) {
        raise_tool_window(g_list->frame.top);
    }
}

void close_addon_windows() {
    close_answer();
    close_list();
    g_tool.reset();   // ends what runs
}

std::vector<std::pair<std::string, std::string>> addon_buttons() {
    const std::vector<Tool::Offer> all = offers();
    if (all.empty()) return {};
    if (all.size() > 1) return {{"@addons", "Add-ons..."}};
    return {{"addon:" + all[0].id, all[0].name}};
}

bool addon_clicked(const std::string& action, float x, float y) {
    if (action.starts_with("addon:")) {
        start(action.substr(6));
        return true;
    }
    if (action != "@addons") return false;
    const std::vector<Tool::Offer> all = offers();
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < all.size() && i < 200; ++i) {
        std::wstring name;
        for (const wchar_t c : to_wide(all[i].name)) name += c == L'&' ? std::wstring(L"&&") : std::wstring(1, c);
        AppendMenuW(menu, MF_STRING, kFirstMenuId + i, name.c_str());
    }
    const POINT p = g_app_shell->to_screen(x, y);
    const cm::ShownEntry shown = cm::shown_entry();
    const UINT_PTR id = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (cm::shown_entry() != shown) return true;   // the menu was the last entry's
    if (id >= kFirstMenuId && id - kFirstMenuId < all.size()) start(all[id - kFirstMenuId].id);
    return true;
}

HWND addons_top() { return g_list ? g_list->frame.top : nullptr; }
HWND addon_answer_top() { return g_answer ? g_answer->frame.top : nullptr; }
cm::AddonTool* addon_tool() { return g_tool.get(); }
castlemist::ui::ModelSurface* addon_surface() { return g_answer && g_answer->surface && g_answer->surface->has_model() ? g_answer->surface.get() : nullptr; }
void addon_ask(const std::string& id) {
    if (g_list) g_list->ask(id);
}
void addon_answer_tab(int tab) {
    if (!g_answer) return;
    g_answer->tab = static_cast<size_t>(std::max(0, tab));
    g_answer->show_part();
}
void place_addon_windows(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (g_list) g_list->frame.place(x, y, w, h);
    if (g_answer) g_answer->frame.place(x, y, w, h);
}

} // namespace castlemist::shell
