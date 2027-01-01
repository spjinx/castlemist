/// @file
/// @brief The window of Tools > Search by picture (tool_windows.h): ui/picture_search.slint over the
///        model of castlemist/ui/shell_picture_search.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "picture_search.h"  // generated from ui/picture_search.slint, in namespace cmpicture

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_picture_search.h"

#include <commdlg.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace pui = cmpicture;
using std::chrono::milliseconds;
using Tool = cm::PictureSearchTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

slint::Image to_image(int w, int h, const std::vector<uint8_t>& px) {
    const size_t bytes = w > 0 && h > 0 ? static_cast<size_t>(w) * static_cast<size_t>(h) * 4 : 0;
    if (!bytes || px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    std::memcpy(buf.begin(), px.data(), bytes);
    return slint::Image(buf);
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct PictureWin {
    App& app;
    slint::ComponentHandle<pui::PictureSearchWindow> ui = pui::PictureSearchWindow::create();
    std::shared_ptr<slint::VectorModel<pui::PsCard>> cards = std::make_shared<slint::VectorModel<pui::PsCard>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, size_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    unsigned shown = 0;               // its picture_version()
    std::unique_ptr<Tool> tool;       // last: it calls into the rest

    explicit PictureWin(App& a) : app(a) {}
    ~PictureWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<pui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    const pui::Drawn& drawn() const { return ui->global<pui::Drawn>(); }
    /// Read as large as the one picked is drawn; the cards are smaller.
    const castlemist::ripper::ImageRgba* small_of(size_t at) { return tool->small_picture(at, drawn_side(ui, std::max(drawn().get_picked_w(), drawn().get_picked_h()))); }

    pui::PsCard card(size_t at) {
        const Tool::Card c = tool->card(at);
        pui::PsCard r{};
        r.name = ss(c.name);
        r.size = ss(c.size);
        r.alike = ss(c.alike);
        r.files = ss(c.files);
        r.guess = c.guess;
        r.same = c.same;
        if (const auto* small = small_of(at)) {
            r.small = fitted_image(ui, drawn().get_card_w(), drawn().get_card_h(), small->w, small->h, small->px);
            r.has_small = true;
        }
        return r;
    }

    void show_picture() {
        const auto& p = tool->picture();
        if (shown != tool->picture_version()) {
            shown = tool->picture_version();
            ui->set_picture(to_image(p.width, p.height, p.rgba));
            ui->invoke_new_picture();
        }
        ui->set_has_picture(tool->has_picture());
        ui->set_picture_line(ss(tool->picture_line()));
        const auto& box = tool->crop();
        ui->set_x0(static_cast<float>(box.x0));
        ui->set_y0(static_cast<float>(box.y0));
        ui->set_x1(static_cast<float>(box.x1));
        ui->set_y1(static_cast<float>(box.y1));
    }

    void show_picked() {
        const Tool::Picked& p = tool->picked();
        auto belongs = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const std::string& line : p.belongs) belongs->push_back(ss(line));
        auto files = std::make_shared<slint::VectorModel<pui::PsFile>>();
        for (const Tool::File& f : p.files) {
            pui::PsFile r{};
            r.id = ss(f.id);
            r.size = ss(f.size);
            files->push_back(r);
        }
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_belongs(belongs);
        ui->set_files(files);
        const auto* small = p.card >= 0 ? small_of(static_cast<size_t>(p.card)) : nullptr;
        ui->set_picked_small(small ? fitted_image(ui, drawn().get_picked_w(), drawn().get_picked_h(), small->w, small->h, small->px) : slint::Image());
        ui->set_card_at(p.card);
    }

    void changed(unsigned c) {
        if (c & Tool::Picture) show_picture();
        if (c & Tool::Results) {
            std::vector<pui::PsCard> all;
            for (size_t i = 0; i < tool->count(); ++i) all.push_back(card(i));
            ui->set_card_at(-1);
            cards->set_vector(std::move(all));
            ui->set_same(static_cast<int>(tool->same_count()));
            ui->invoke_to_top();
        }
        if (c & (Tool::Results | Tool::Detail)) show_picked();
        if (c & (Tool::Results | Tool::Status)) {
            ui->set_state(static_cast<int>(tool->state()));
            ui->set_prints(ss(tool->prints_line()));
            ui->set_progress(tool->progress());
            ui->set_answer(ss(tool->answer_line()));
            ui->set_searching(tool->searching());
            ui->set_status(ss(tool->status()));
        }
    }

    // Windows is asked not to list the file among the recent ones.
    void choose() {
        std::wstring file(4096, L'\0');
        OPENFILENAMEW o{};
        o.lStructSize = sizeof o;
        o.hwndOwner = top;
        o.lpstrFilter = L"Pictures (*.png;*.jpg;*.webp;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.webp;*.avif;*.bmp;*.gif;*.tif;*.tga\0All files\0*.*\0";
        o.lpstrFile = file.data();
        o.nMaxFile = static_cast<DWORD>(file.size());
        o.lpstrTitle = L"Choose a picture to look for";
        o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        const std::weak_ptr<bool> here = alive;
        if (GetOpenFileNameW(&o) && here.lock() && tool) tool->open_file(file.c_str());   // the window may have closed meanwhile
    }

    void wire() {
        ui->set_cards(cards);
        ui->on_choose([this] { act([this](Tool&) { choose(); }); });
        ui->on_paste([this] { act([this](Tool& t) { t.paste(top); }); });
        ui->on_boxed([this](float x0, float y0, float x1, float y1) { act([=](Tool& t) { t.set_crop({x0, y0, x1, y1}); }); });
        ui->on_scan([this] { act([](Tool& t) { t.scan(); }); });
        ui->on_stop([this] { act([](Tool& t) { t.stop(); }); });
        ui->on_card_clicked([this](int i) {
            act([i](Tool& t) {
                t.pick(i);
                t.open();
            });
        });
        ui->on_file_clicked([this](int i) { act([i](Tool& t) { t.open(static_cast<size_t>(i)); }); });
        // Also while the window is made wider: only when that is over.
        ui->global<pui::Theme>().on_rescaled([this] {
            size_timer.start(slint::TimerMode::SingleShot, milliseconds(100), [this] {
                if (!tool) return;
                for (size_t i = 0; i < cards->row_count(); ++i) cards->set_row_data(i, card(i));
                show_picked();
            });
        });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_picture_search_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_picture_search_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        tool = std::make_unique<Tool>(Tool::app_host());
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_card = [this](size_t i) {
            if (i < cards->row_count()) cards->set_row_data(i, card(i));
        };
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
            cm::accept_picture_drop(top, [this, weak = std::weak_ptr<bool>(alive)](const std::wstring& file) {
                if (weak.lock() && tool) tool->open_file(file);
            });
            if (g_place) place_picture_search_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer}) t->stop();
        if (top) cm::refuse_picture_drop(top);
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<PictureWin> g_picture;

} // namespace

void install_picture_search_window(App& app) { g_app_shell = &app; }

void open_picture_search_window(uint32_t like) {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_picture) {
        g_picture = std::make_unique<PictureWin>(*g_app_shell);
        if (g_place) place_picture_search_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_picture->open();
    } else if (g_picture->top) {
        raise_tool_window(g_picture->top);
    }
    if (like) g_picture->tool->like(like);
}

void close_picture_search_window() {
    if (!g_picture) return;
    g_picture->close();
    g_picture.reset();
}

HWND picture_search_top() { return g_picture ? g_picture->top : nullptr; }
cm::PictureSearchTool* picture_search_tool() { return g_picture ? g_picture->tool.get() : nullptr; }

void place_picture_search_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_picture) return;
    g_picture->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_picture->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
