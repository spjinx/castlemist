/// @file
/// @brief The window of Tools > Books (tool_windows.h): ui/books.slint over the model of
///        castlemist/ui/shell_books.h.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "books.h"  // generated from ui/books.slint, in namespace cmbooks

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_books.h"

#include <shellapi.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace bui = cmbooks;
using std::chrono::milliseconds;
using Tool = cm::BookTool;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(int w, int h, const std::vector<uint8_t>& px) {
    const size_t bytes = w > 0 && h > 0 ? static_cast<size_t>(w) * static_cast<size_t>(h) * 4 : 0;
    if (!bytes || px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    std::memcpy(buf.begin(), px.data(), bytes);
    return slint::Image(buf);
}

// The list's rows, made when Slint asks for them: it asks only for those on show.
class BookRows : public slint::Model<bui::BoRow> {
public:
    const Tool* tool = nullptr;
    size_t row_count() const override { return tool ? tool->row_count() : 0; }
    std::optional<bui::BoRow> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const Tool::Row t = tool->row(i);
        bui::BoRow r{};
        r.title = ss(t.title);
        r.faint = t.locked;
        r.pages = ss(t.pages);
        return r;
    }
    void reset() { this->notify_reset(); }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height
bool g_mute = false;           // the tour makes no sound

struct BooksWin {
    App& app;
    slint::ComponentHandle<bui::BooksWindow> ui = bui::BooksWindow::create();
    WikiHook<bui::Wiki> wiki;
    StarJoin<bui::Star> star;
    std::shared_ptr<BookRows> rows = std::make_shared<BookRows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, copied_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit BooksWin(App& a) : app(a) {}
    ~BooksWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<bui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    /// The text, for the pixels the paper has on the screen.
    void show_ink() {
        const auto image = tool->ink(ui->get_paper_w() * ui->window().scale_factor() / castlemist::ui::kPaperWidth);
        ui->set_ink(to_image(image.w, image.h, image.px));
    }

    void show_page() {
        ui->set_page(static_cast<int>(tool->picked().page));
        ui->set_page_words(ss(tool->page_words()));
        auto pictures = std::make_shared<slint::VectorModel<bui::BoPicture>>();
        for (const castlemist::ui::BookPicture& p : tool->page_pictures()) {
            bui::BoPicture b{};
            b.x = p.x / castlemist::ui::kPaperWidth, b.w = p.w / castlemist::ui::kPaperWidth;
            b.y = p.y / castlemist::ui::kPaperHeight, b.h = p.h / castlemist::ui::kPaperHeight;
            b.url = ss(p.url);
            pictures->push_back(b);
        }
        ui->set_pictures(pictures);
        show_ink();
    }

    void show_detail() {
        const Tool::Picked& p = tool->picked();
        ui->set_picked(p.any);
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_no_text(ss(p.no_text));
        ui->set_achievement(ss(p.achievement));
        ui->set_item(ss(p.item));
        ui->set_link(ss(p.link));
        ui->set_pages(static_cast<int>(p.pages));
        wiki.pick(p.wiki);
        ui->set_current(tool->picked_row());
        star.refresh();
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Art) {
            const cm::ImagePixels& p = tool->paper();
            ui->set_has_paper(p.valid());
            ui->set_paper(p.valid() ? to_image(p.width, p.height, *p.rgba) : slint::Image());
        }
        if (c & Tool::Rows) {
            rows->reset();
            ui->set_readable(tool->readable_only());
        }
        if (c & (Tool::Rows | Tool::Detail)) show_detail();
        if (c & Tool::Page) show_page();
        if (c & Tool::Top) {
            if (tool->typed().empty() && !search_timer.running()) ui->set_search_text({});
            if (tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
        }
        ui->set_empty_text(ss(tool->empty_text()));
        ui->set_status(ss(tool->status()));
        ui->set_page_sound(tool->page_sound());
        ui->set_busy(tool->busy());
        ui->set_progress(tool->progress());
    }

    void copy(const std::string& text, const char* what) {
        if (text.empty() || !copy_text(top, to_wide(text))) return;
        ui->set_copied(ss(what));
        copied_timer.start(slint::TimerMode::SingleShot, milliseconds(1500), [this] { ui->set_copied(""); });
    }

    void wire() {
        wiki.join(ui->global<bui::Wiki>());
        star.join(ui->global<bui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        ui->set_rows(rows);
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this] { search(); });
        });
        ui->on_readable_toggled([this] {
            act([this](Tool& t) {
                t.only_readable(!t.readable_only());
                ui->invoke_to_top();
                if (t.picked_row() > 0) ui->invoke_reveal(t.picked_row());
            });
        });
        ui->on_row_picked([this](int row) { act([row](Tool& t) { t.pick(row); }); });
        ui->on_page_sound_toggled([this] { act([](Tool& t) { t.set_page_sound(!t.page_sound()); }); });
        ui->on_turned([this](int by) { act([by](Tool& t) { t.turn(by); }); });
        ui->on_paper_resized([this] { act([this](Tool&) { show_ink(); }); });
        ui->on_copy_text([this] { act([this](Tool& t) { copy(t.text(), "text"); }); });
        ui->on_copy_link([this] { act([this](Tool& t) { copy(t.picked().link, "link"); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_object(); }); });
        ui->on_open_picture([this](slint::SharedString url) {
            // The address comes out of a game file: only a web page, never a program.
            if (const std::string u = str(url); u.starts_with("https://")) ShellExecuteW(top, L"open", to_wide(u).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_books_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void search() {
        if (!tool) return;
        tool->search(str(ui->get_search_text()));
        ui->invoke_to_top();
        if (tool->picked_row() > 0) ui->invoke_reveal(tool->picked_row());
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.open_object = [this](const castlemist::cschema::ContentObjectId& id) {
            if (app.content_tree) app.content_tree->show_object(id);
        };
        if (g_mute) host.play = {};
        tool = std::make_unique<Tool>(std::move(host));
        rows->tool = tool.get();
        tool->on_change = [this](unsigned c) { changed(c); };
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
            if (g_place) place_books_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &copied_timer}) t->stop();
        rows->tool = nullptr;
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<BooksWin> g_books;

} // namespace

void install_books_window(App& app) { g_app_shell = &app; }

void open_books_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_books) {
        g_books = std::make_unique<BooksWin>(*g_app_shell);
        if (g_place) place_books_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_books->open();
    } else if (g_books->top) {
        raise_tool_window(g_books->top);
    }
}

void close_books_window() {
    if (!g_books) return;
    const std::unique_ptr<BooksWin> gone = std::move(g_books);
    gone->close();
}

void mute_books_window() { g_mute = true; }
void point_at_books_window(float x, float y) {
    if (g_books) g_books->ui->window().dispatch_pointer_move_event(slint::LogicalPosition({x, y}));
}
HWND books_top() { return g_books ? g_books->top : nullptr; }
cm::BookTool* book_tool() { return g_books ? g_books->tool.get() : nullptr; }

void place_books_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_books) return;
    g_books->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_books->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void books_search_box(const std::string& text) {
    if (!g_books) return;
    g_books->ui->set_search_text(ss(text));
    g_books->search();
}

void books_key(const std::string& key) {
    if (!g_books) return;
    slint::Window& w = g_books->ui->window();
    w.dispatch_key_press_event(ss(key));
    w.dispatch_key_release_event(ss(key));
}

} // namespace castlemist::shell
