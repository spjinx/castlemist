/// @file
/// @brief The window of Tools > Files nothing uses (tool_windows.h): ui/unused_files.slint over
///        the model of castlemist/ui/shell_unused.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "unused_files.h"  // generated from ui/unused_files.slint, in namespace cmunused

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_unused.h"

#include <commdlg.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace uui = cmunused;
using std::chrono::milliseconds;
using Tool = cm::UnusedTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const castlemist::ripper::ImageRgba& im) {
    const size_t bytes = im.w > 0 && im.h > 0 ? static_cast<size_t>(im.w) * static_cast<size_t>(im.h) * 4 : 0;
    if (!bytes || im.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(im.w), static_cast<uint32_t>(im.h));
    std::memcpy(buf.begin(), im.px.data(), bytes);
    return slint::Image(buf);
}

// A kind's sign (Segoe Fluent Icons), as extract::UnusedGroup numbers them.
const char* sign_of(int kind) {
    static constexpr const char* signs[] = {"\uE7B8", "\uE945", "\uEB9F", "\uE8D6", "\uE805", "\uE8B2", "\uE707", "\uE8A5", "\uE7C3"};
    static_assert(std::size(signs) == castlemist::extract::kUnusedGroups);
    return kind >= 0 && kind < static_cast<int>(std::size(signs)) ? signs[kind] : "";
}

// The list's rows, made when Slint asks for them: it asks only for those on show.
class Rows : public slint::Model<uui::UfFile> {
public:
    std::function<size_t()> count;
    std::function<uui::UfFile(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<uui::UfFile> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { this->notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) this->notify_row_changed(i);
    }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct UnusedWin {
    App& app;
    slint::ComponentHandle<uui::UnusedWindow> ui = uui::UnusedWindow::create();
    std::shared_ptr<Rows> files = std::make_shared<Rows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, filter_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit UnusedWin(App& a) : app(a) {}
    ~UnusedWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<uui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    void show_tabs() {
        auto tabs = std::make_shared<slint::VectorModel<uui::UfTab>>();
        for (const Tool::Tab& t : tool->tabs()) {
            uui::UfTab m{};
            m.group = t.group;
            m.label = ss(t.label);
            m.count = ss(cm::format_count(t.count));
            tabs->push_back(m);
        }
        ui->set_tabs(tabs);
        ui->set_tab(tool->group());
    }

    void show_picked() {
        const Tool::Picked& p = tool->picked();
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_picked_ids(ss(p.ids));
        ui->set_picked_note(ss(p.note));
        ui->set_picked_caption(ss(p.caption));
        ui->set_picked_text(ss(p.text));
        ui->set_can_play(p.can_play);
        const auto& drawn = ui->global<uui::Drawn>();
        ui->set_picture(p.state == Tool::PictureState::Ready ? fitted_image(ui, drawn.get_preview_w(), drawn.get_preview_h(), p.picture.w, p.picture.h, p.picture.px) : slint::Image());
        ui->set_picture_state(static_cast<int>(p.state));
        ui->set_file_at(tool->picked_row());
        ui->set_picked(p.any);
    }

    void changed(unsigned c) {
        if (c & Tool::Files) {
            files->reset();
            show_tabs();
            ui->set_line(ss(tool->files_line()));
            ui->set_column(static_cast<int>(tool->column()));
            ui->set_ascending(tool->ascending());
        }
        if (c & (Tool::Files | Tool::Detail)) show_picked();
        if (c & (Tool::Files | Tool::Status)) {
            ui->set_state(static_cast<int>(tool->state()));
            ui->set_message(ss(tool->message()));
            ui->set_warning(ss(tool->warning()));
            ui->set_progress(tool->progress());
            ui->set_busy(tool->busy());
            ui->set_status(ss(tool->status()));
        }
    }

    void save() {
        wchar_t path[MAX_PATH] = L"files-nothing-uses.csv";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof ofn;
        ofn.hwndOwner = top;
        ofn.lpstrFilter = L"Table for a spreadsheet (*.csv)\0*.csv\0Text (*.txt)\0*.txt\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"csv";
        ofn.lpstrTitle = L"Save the list";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        const std::weak_ptr<bool> here = alive;
        if (!GetSaveFileNameW(&ofn) || !here.lock() || !tool) return;   // the window may have closed meanwhile
        std::string error;
        const bool ok = tool->save(path, error);
        ui->set_status(ss(ok ? "The list is saved." : "The list was not saved: " + error));
    }

    void wire() {
        files->count = [this] { return tool ? tool->row_count() : size_t(0); };
        files->make = [this](size_t i) {
            const Tool::Row f = tool->row(i);
            uui::UfFile r{};
            r.name = ss(f.name);
            r.note = ss(f.note);
            r.type = ss(f.type);
            r.tone = f.tone;
            r.file_id = ss(f.file_id);
            r.size = ss(f.size);
            r.lists = ss(f.lists);
            r.sign = ss(sign_of(f.kind));
            r.guess = f.guess;
            r.member = f.member;
            r.can_unfold = f.can_unfold;
            r.unfolded = f.unfolded;
            if (const auto* small = tool->small_picture(i, drawn_side(ui, ui->global<uui::Drawn>().get_row()))) {
                r.small = to_image(*small);
                r.has_small = true;
            }
            return r;
        };
        ui->set_files(files);
        ui->on_scan([this] { act([](Tool& t) { t.scan(); }); });
        ui->on_cancel([this] { act([](Tool& t) { t.cancel(); }); });
        ui->on_save([this] { act([this](Tool&) { save(); }); });
        // Not on every key: a search looks at every name.
        ui->on_filter_edited([this](slint::SharedString text) {
            filter_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this, text] {
                if (!tool) return;
                tool->filter_files(str(text));
                ui->invoke_to_top();
            });
        });
        ui->on_tab_picked([this](int group) {
            act([this, group](Tool& t) {
                t.pick_group(group);
                ui->invoke_to_top();
            });
        });
        ui->on_file_sorted([this](int column) {
            act([this, column](Tool& t) {
                t.sort_by(static_cast<cm::UnusedColumn>(column));
                ui->invoke_to_top();
            });
        });
        ui->on_file_picked([this](int row) { act([row](Tool& t) { t.pick(row); }); });
        ui->on_file_unfold([this](int row) { act([row](Tool& t) { t.unfold(static_cast<size_t>(row)); }); });
        ui->on_file_opened([this](int row) {
            act([row](Tool& t) {
                if (row != t.picked_row()) t.pick(row);
                t.open_picked();
            });
        });
        ui->on_play([this] { act([](Tool& t) { t.play(); }); });
        ui->global<uui::Theme>().on_rescaled([this] { act([this](Tool&) { files->reset(), show_picked(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_unused_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_unused_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        tool = std::make_unique<Tool>(Tool::app_host());
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_row = [this](size_t row) { files->changed(row); };
        colours();
        changed(~0u);
        ui->show();
        tool->start();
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
            if (g_place) place_unused_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &filter_timer}) t->stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<UnusedWin> g_unused;

} // namespace

void install_unused_window(App& app) { g_app_shell = &app; }

void open_unused_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (g_unused) {
        if (g_unused->top) raise_tool_window(g_unused->top);
        return;
    }
    g_unused = std::make_unique<UnusedWin>(*g_app_shell);
    if (g_place) place_unused_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
    g_unused->open();
}

void close_unused_window() {
    if (!g_unused) return;
    g_unused->close();
    g_unused.reset();
}

HWND unused_top() { return g_unused ? g_unused->top : nullptr; }
cm::UnusedTool* unused_tool() { return g_unused ? g_unused->tool.get() : nullptr; }
void unused_reveal(int row) {
    if (g_unused) g_unused->ui->invoke_reveal(row);
}

void place_unused_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_unused) return;
    g_unused->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_unused->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
