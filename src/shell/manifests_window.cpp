/// @file
/// @brief The window of Tools > Manifests (tool_windows.h): ui/manifests.slint over the model
///        of castlemist/ui/shell_manifests.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "manifests.h"  // generated from ui/manifests.slint, in namespace cmmanifests

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_manifests.h"

#include <commdlg.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace mui = cmmanifests;
using std::chrono::milliseconds;
using Tool = cm::ManifestTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const castlemist::ripper::ImageRgba& im) {
    const size_t bytes = im.w > 0 && im.h > 0 ? static_cast<size_t>(im.w) * static_cast<size_t>(im.h) * 4 : 0;
    if (!bytes || im.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(im.w), static_cast<uint32_t>(im.h));
    std::memcpy(buf.begin(), im.px.data(), bytes);
    return slint::Image(buf);
}

// A list's rows, made when Slint asks for them: it asks only for those on show.
template <class Row>
class Rows : public slint::Model<Row> {
public:
    std::function<size_t()> count;
    std::function<Row(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<Row> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { this->notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) this->notify_row_changed(i);
    }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct ManifestWin {
    App& app;
    slint::ComponentHandle<mui::ManifestWindow> ui = mui::ManifestWindow::create();
    std::shared_ptr<Rows<mui::MfGroup>> groups = std::make_shared<Rows<mui::MfGroup>>();
    std::shared_ptr<Rows<mui::MfFile>> files = std::make_shared<Rows<mui::MfFile>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, group_timer, file_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit ManifestWin(App& a) : app(a) {}
    ~ManifestWin() { *alive = false; }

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

    void show_tabs() {
        auto tabs = std::make_shared<slint::VectorModel<mui::MfTab>>();
        for (const Tool::Tab& t : tool->tabs()) {
            mui::MfTab m{};
            m.category = t.category;
            m.label = ss(t.label);
            m.count = ss(cm::format_count(t.count));
            tabs->push_back(m);
        }
        ui->set_tabs(tabs);
        ui->set_tab(tool->category());
    }

    void show_picked() {
        const Tool::Picked& p = tool->picked();
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_picked_ids(ss(p.ids));
        ui->set_picked_note(ss(p.note));
        ui->set_picked_groups(ss(p.groups));
        ui->set_picked_caption(ss(p.caption));
        ui->set_picked_text(ss(p.text));
        ui->set_can_open(p.can_open);
        ui->set_can_open_larger(p.can_open_larger);
        ui->set_can_play(p.can_play);
        const auto& drawn = ui->global<mui::Drawn>();
        ui->set_picture(p.state == Tool::PictureState::Ready ? fitted_image(ui, drawn.get_preview_w(), drawn.get_preview_h(), p.picture.w, p.picture.h, p.picture.px) : slint::Image());
        ui->set_picture_state(static_cast<int>(p.state));
        ui->set_file_at(tool->picked_row());
        ui->set_picked(p.any);
    }

    void changed(unsigned c) {
        if (c & Tool::Boxes) {
            ui->set_group_filter(ss(tool->group_filter()));
            ui->set_file_filter(ss(tool->file_filter()));
        }
        if (c & Tool::Groups) {
            groups->reset();
            ui->set_group_order(static_cast<int>(tool->group_order()));
            ui->set_failed(tool->failed());
        }
        if (c & Tool::Files) {
            files->reset();
            show_tabs();
        }
        if (c & (Tool::Groups | Tool::Files)) ui->set_group_at(tool->group_at());
        if (c & (Tool::Files | Tool::Detail)) show_picked();
        if (c & (Tool::Groups | Tool::Files | Tool::Status)) {
            ui->set_group_name(ss(tool->group_name()));
            ui->set_group_line(ss(tool->files_line()));
            ui->set_groups_empty(ss(tool->groups_empty_text()));
            ui->set_files_empty(ss(tool->files_empty_text()));
            ui->set_column(static_cast<int>(tool->column()));
            ui->set_ascending(tool->ascending());
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy());
        }
        if (c & Tool::Boxes) {
            ui->invoke_groups_to_top();
            ui->invoke_files_to_top();
        }
    }

    void choose() {
        wchar_t path[MAX_PATH] = L"";
        const std::wstring folder = castlemist::extract::default_local_dat().parent_path().wstring();
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof ofn;
        ofn.hwndOwner = top;
        ofn.lpstrFilter = L"Local.dat\0Local.dat\0Game data (*.dat)\0*.dat\0All files\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
        ofn.lpstrTitle = L"Choose the game's Local.dat";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        const std::weak_ptr<bool> here = alive;
        if (!GetOpenFileNameW(&ofn) || !here.lock() || !tool) return;   // the window may have closed meanwhile
        tool->choose(path);
    }

    void wire() {
        groups->count = [this] { return tool ? tool->group_count() : size_t(0); };
        groups->make = [this](size_t i) {
            const Tool::GroupRow g = tool->group_row(i);
            mui::MfGroup r{};
            r.name = ss(g.name);
            r.note = ss(g.note);
            r.files = ss(g.files);
            r.size = ss(g.size);
            r.dim = g.dim;
            return r;
        };
        files->count = [this] { return tool ? tool->file_count() : size_t(0); };
        files->make = [this](size_t i) {
            const Tool::FileRow f = tool->file_row(i);
            mui::MfFile r{};
            r.name = ss(f.name);
            r.type = ss(f.type);
            r.tone = f.tone;
            r.file_id = ss(f.file_id);
            r.asset_id = ss(f.asset_id);
            r.size = ss(f.size);
            r.guess = f.guess;
            r.missing = f.missing;
            r.link = f.link;
            return r;
        };
        ui->set_groups(groups);
        ui->set_files(files);
        ui->on_group_picked([this](int row) {
            act([this, row](Tool& t) {
                t.pick_group(row);
                ui->invoke_files_to_top();
            });
        });
        ui->on_group_ordered([this](int by) {
            act([this, by](Tool& t) {
                t.order_groups(static_cast<Tool::GroupOrder>(by));
                ui->invoke_groups_to_top();
            });
        });
        // Not on every key: a search looks at every file.
        ui->on_group_filter_edited([this](slint::SharedString text) {
            group_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this, text] {
                if (!tool) return;
                tool->filter_groups(str(text));
                ui->invoke_groups_to_top();
            });
        });
        ui->on_file_filter_edited([this](slint::SharedString text) {
            file_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this, text] {
                if (!tool) return;
                tool->filter_files(str(text));
                ui->invoke_files_to_top();
            });
        });
        ui->on_tab_picked([this](int category) {
            act([this, category](Tool& t) {
                t.pick_category(category);
                ui->invoke_files_to_top();
            });
        });
        ui->on_file_sorted([this](int column) {
            act([this, column](Tool& t) {
                t.sort_by(static_cast<cm::FileColumn>(column));
                ui->invoke_files_to_top();
            });
        });
        ui->on_file_picked([this](int row) { act([row](Tool& t) { t.pick(row); }); });
        ui->on_file_opened([this](int row) {
            act([row](Tool& t) {
                if (row != t.picked_row()) t.pick(row);
                t.open_picked();
            });
        });
        ui->on_open_larger([this] { act([](Tool& t) { t.open_larger(); }); });
        ui->on_play([this] { act([](Tool& t) { t.play(); }); });
        ui->on_choose_file([this] { act([this](Tool&) { choose(); }); });
        ui->on_read_again([this] { act([](Tool& t) { t.start(); }); });
        ui->global<mui::Theme>().on_rescaled([this] { act([this](Tool&) { show_picked(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_manifests_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_manifests_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.catalog = [this] { return app.cat; };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_named = [this](size_t row) { files->changed(row); };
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
            if (g_place) place_manifests_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &group_timer, &file_timer}) t->stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<ManifestWin> g_manifests;

} // namespace

void install_manifests_window(App& app) { g_app_shell = &app; }

void open_manifests_window(uint32_t base) {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_manifests) {
        g_manifests = std::make_unique<ManifestWin>(*g_app_shell);
        if (g_place) place_manifests_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_manifests->open();
    } else if (g_manifests->top) {
        raise_tool_window(g_manifests->top);
    }
    if (base) g_manifests->tool->find(base);
}

void close_manifests_window() {
    if (!g_manifests) return;
    g_manifests->close();
    g_manifests.reset();
}

HWND manifests_top() { return g_manifests ? g_manifests->top : nullptr; }
cm::ManifestTool* manifests_tool() { return g_manifests ? g_manifests->tool.get() : nullptr; }

void place_manifests_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_manifests) return;
    g_manifests->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_manifests->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
