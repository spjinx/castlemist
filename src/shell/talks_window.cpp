/// @file
/// @brief The window of Tools > Dialogs (tool_windows.h): ui/talks.slint over the model of
///        castlemist/ui/shell_talks.h.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"

#include "talks.h"  // generated from ui/talks.slint, in namespace cmtalks

#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_spoken_list.h"
#include "castlemist/ui/shell_talks.h"

#include <chrono>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace tui = cmtalks;
using std::chrono::milliseconds;
using Tool = cm::TalkTool;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

// The list's rows, made when Slint asks for them: it asks only for those on show.
class TalkRows : public slint::Model<tui::TaRow> {
public:
    const Tool* tool = nullptr;
    size_t row_count() const override { return tool ? tool->row_count() : 0; }
    std::optional<tui::TaRow> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const Tool::Row t = tool->row(i);
        tui::TaRow r{};
        r.title = ss(t.title);
        r.about = ss(t.about);
        r.faint = t.locked;
        return r;
    }
    void reset() { this->notify_reset(); }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct TalksWin {
    App& app;
    slint::ComponentHandle<tui::TalksWindow> ui = tui::TalksWindow::create();
    std::shared_ptr<TalkRows> rows = std::make_shared<TalkRows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, copied_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    StarJoin<tui::Star> star;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit TalksWin(App& a) : app(a) {}
    ~TalksWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<tui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    void show_side() {
        auto rows = std::make_shared<slint::VectorModel<tui::TaGroup>>();
        for (const cm::TalkGroup& g : tool->groups()) {
            tui::TaGroup t{};
            t.label = ss(g.label);
            t.count = ss(g.head ? std::string() : cm::format_count(g.count));
            t.head = g.head, t.current = g.current;
            rows->push_back(t);
        }
        ui->set_groups(rows);
    }

    void show_detail() {
        const Tool::Picked& p = tool->picked();
        ui->set_picked(p.any);
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_note(ss(p.note));
        auto says = std::make_shared<slint::VectorModel<tui::TaSay>>();
        const castlemist::talk::Say* before = nullptr;
        for (const castlemist::talk::Say& s : p.says) {
            tui::TaSay t{};
            if (!before || before->turn != s.turn || before->who != s.who) t.who = ss(s.who);
            t.words = ss(s.words);
            t.why = ss(s.why);
            t.note = ss(s.note);
            t.player = s.player, t.gap = s.first, t.can_hear = s.text != 0;
            says->push_back(t);
            before = &s;
        }
        ui->set_says(says);
        ui->invoke_says_to_top();
        star.refresh();
        ui->set_current(tool->picked_row());
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Side) show_side();
        if (c & Tool::Rows) {
            rows->reset();
            ui->set_readable(tool->readable_only());
            ui->set_current(tool->picked_row());
        }
        if (c & Tool::Detail) show_detail();
        if (c & Tool::Top) {
            if (tool->typed().empty() && !search_timer.running()) ui->set_search_text({});
            if (tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
        }
        ui->set_empty_text(ss(tool->empty_text()));
        ui->set_status(ss(tool->status()));
        ui->set_busy(tool->busy());
        ui->set_progress(tool->progress());
    }

    void copy() {
        const std::string text = tool->text();
        if (text.empty() || !copy_text(top, to_wide(text))) return;
        ui->set_copied(true);
        copied_timer.start(slint::TimerMode::SingleShot, milliseconds(1500), [this] { ui->set_copied(false); });
    }

    void list_moved() {
        ui->invoke_to_top();
        if (tool->picked_row() > 0) ui->invoke_reveal(tool->picked_row());
    }

    void wire() {
        star.join(ui->global<tui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        ui->set_rows(rows);
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this] { search(); });
        });
        ui->on_readable_toggled([this] {
            act([this](Tool& t) {
                t.only_readable(!t.readable_only());
                list_moved();
            });
        });
        ui->on_group_picked([this](int at) {
            act([this, at](Tool& t) {
                t.pick_group(at);
                list_moved();
            });
        });
        ui->on_row_picked([this](int row) { act([row](Tool& t) { t.pick(row); }); });
        ui->on_copy_text([this] { act([this](Tool&) { copy(); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_object(); }); });
        ui->on_hear([this](int say) { act([say](Tool& t) { t.hear(say); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_talks_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void search() {
        if (!tool) return;
        tool->search(str(ui->get_search_text()));
        list_moved();
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.open_object = [this](const castlemist::cschema::ContentObjectId& id) {
            if (app.content_tree) app.content_tree->show_object(id);
        };
        host.open_spoken = [](uint32_t text) {
            open_spoken_window();
            spoken_boxes(cm::SpokenQuery{.words = std::to_string(text)});
        };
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
            if (g_place) place_talks_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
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
std::unique_ptr<TalksWin> g_talks;

} // namespace

void install_talks_window(App& app) { g_app_shell = &app; }

void open_talks_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_talks) {
        g_talks = std::make_unique<TalksWin>(*g_app_shell);
        if (g_place) place_talks_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_talks->open();
    } else if (g_talks->top) {
        raise_tool_window(g_talks->top);
    }
}

void close_talks_window() {
    if (!g_talks) return;
    const std::unique_ptr<TalksWin> gone = std::move(g_talks);
    gone->close();
}

HWND talks_top() { return g_talks ? g_talks->top : nullptr; }
cm::TalkTool* talk_tool() { return g_talks ? g_talks->tool.get() : nullptr; }

void place_talks_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_talks) return;
    g_talks->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_talks->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void talks_search_box(const std::string& text) {
    if (!g_talks) return;
    g_talks->ui->set_search_text(ss(text));
    g_talks->search();
}

} // namespace castlemist::shell
