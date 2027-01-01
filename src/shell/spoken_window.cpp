/// @file
/// @brief The window of Tools > Spoken lines (tool_windows.h): ui/spoken.slint over the model of
///        castlemist/ui/shell_spoken.h.

#include "tool_windows.h"

#include "export_strip.h"
#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"

#include "spoken.h"  // generated from ui/spoken.slint, in namespace cmspoken

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_spoken.h"
#include "castlemist/ui/shell_tools.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace sui = cmspoken;
using std::chrono::milliseconds;
using Tool = cm::SpokenTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

// The list's rows, made when Slint asks for them: it asks only for those on show.
class LineRows : public slint::Model<sui::SpRow> {
public:
    const Tool* tool = nullptr;
    size_t row_count() const override { return tool ? tool->count() : 0; }
    std::optional<sui::SpRow> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const Tool::Row t = tool->row(static_cast<int>(i));
        sui::SpRow r{};
        r.line = ss(t.line);
        r.open = t.open;
        r.who = ss(t.who);
        r.known = t.known;
        r.voice = ss(t.voice);
        r.length = ss(t.length);
        r.sound = !t.checked ? 0 : t.state == cm::PackVoice::Play ? 1 : t.state == cm::PackVoice::Locked ? 2 : 3;
        r.playing = t.playing;
        return r;
    }
    void reset() { this->notify_reset(); }
    void changed(int i) {
        if (i >= 0 && static_cast<size_t>(i) < row_count()) this->notify_row_changed(static_cast<size_t>(i));
    }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height
bool g_mute = false;           // the tour makes no sound

struct SpokenWin {
    App& app;
    slint::ComponentHandle<sui::SpokenWindow> ui = sui::SpokenWindow::create();
    std::shared_ptr<LineRows> rows = std::make_shared<LineRows>();
    ExportStripFeed<sui::ExportJobRow> exports;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, filter_timer, npc_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    int marked = -1;           ///< the row shown as playing
    DWORD last_click = 0;
    int last_row = -1;
    std::vector<uint32_t> only;   ///< the texts of what only-of says
    StarJoin<sui::Star> star;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit SpokenWin(App& a) : app(a) {}
    ~SpokenWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<sui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    void show_picked() {
        const Tool::Detail d = tool->detail();
        ui->set_picked_line(ss(d.line));
        ui->set_picked_open(d.open);
        ui->set_picked_who(ss(d.who));
        ui->set_picked_voice(ss(d.voice));
        ui->set_picked_note(ss(d.who_note));
        ui->set_picked_sound(ss(d.sound));
        ui->set_picked_ids(ss(d.ids));
        ui->set_picked_plays(d.plays);
        ui->set_picked_playing(d.playing);
        ui->set_has_file(d.has_file);
        ui->set_has_npc(!d.npc.empty());
        ui->set_can_save(!tool->save_name().empty());
        ui->set_picked(d.any);
        star.refresh();
        const int at = tool->picked();
        const bool moved = at != ui->get_current();
        ui->set_current(at);
        ui->set_play_all_text(at > 0 ? "Play all from here" : "Play all");
        if (moved && at >= 0 && tool->playing_all()) ui->invoke_reveal(at);
    }

    void changed(unsigned c) {
        if (c & Tool::Languages) {
            auto names = std::make_shared<slint::VectorModel<slint::SharedString>>();
            for (const std::string& l : tool->languages()) names->push_back(ss(l));
            ui->set_languages(names);
            ui->set_language(tool->language());
        }
        if (c & Tool::Rows) rows->reset();
        if (c & (Tool::Marks | Tool::Rows)) {
            const int now = tool->playing_at();
            if (!(c & Tool::Rows)) {
                rows->changed(marked);
                if (now != marked) rows->changed(now);
            }
            marked = now;
            ui->set_playing_all(tool->playing_all());
        }
        if (c & (Tool::Picked | Tool::Rows | Tool::Marks)) show_picked();
        if (c & (Tool::Status | Tool::Rows)) {
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->reading());
            ui->set_progress(tool->progress());
            ui->set_counts(ss(tool->counts()));
            ui->set_empty_text(ss(tool->empty_text()));
            const size_t n = tool->can_save();
            ui->set_can_save_all(n > 0);
            ui->set_save_all_text(ss(n ? "Save all " + cm::format_count(n) + "..." : std::string("Save all...")));
        }
        if (c & Tool::Top) ui->invoke_to_top();
        if (c & Tool::Reveal) {
            if (tool->query().empty()) {   // the search left it out, so it is gone
                filter_timer.stop();
                only.clear();
                for (const auto& set : {&sui::SpokenWindow::set_words, &sui::SpokenWindow::set_who, &sui::SpokenWindow::set_only_of}) ((*ui).*set)({});
                ui->set_race(0);
                ui->set_sex(0);
                ui->set_plays_only(false);
                ui->set_text_only(false);
            }
            if (tool->picked() >= 0) ui->invoke_reveal(tool->picked());
        }
    }

    void search() {
        cm::SpokenQuery q;
        q.words = str(ui->get_words());
        q.who = str(ui->get_who());
        q.race = ui->get_race() - 1;
        q.sex = ui->get_sex() - 1;
        q.plays = ui->get_plays_only();
        q.text = ui->get_text_only();
        q.texts = only;
        q.texts_of = str(ui->get_only_of());
        tool->search(std::move(q));
    }
    void only_lines(const std::string& of, std::vector<uint32_t> texts) {
        std::sort(texts.begin(), texts.end());
        only = std::move(texts);
        ui->set_only_of(ss(only.empty() ? std::string() : of));
        search();
    }

    // A double click is one click: it does not stop the line it has just started.
    bool first_click(int row) {
        const DWORD now = GetTickCount();
        const bool first = row != last_row || now - last_click > GetDoubleClickTime();
        last_click = now;
        last_row = row;
        return first;
    }

    // The NPC catalogue, searched for the speaker. Its window may still have to open.
    void open_npc(const std::string& search) {
        open_npc_window(app.top);
        npc_timer.start(slint::TimerMode::Repeated, milliseconds(50), [this, search, tries = 0]() mutable {
            if (!npc_tool() && ++tries < 200) return;
            npc_timer.stop();
            if (!npc_tool()) return;
            npc_search_box(search);
            npc_tool()->set_named_only(false);   // the one asked for may have no name
            npc_tool()->set_filter(search);
        });
    }

    void save_one() {
        const std::string name = tool->save_name();
        const std::weak_ptr<bool> here = alive;
        if (name.empty()) return;
        const auto path = cm::pick_save_file(top, L"Save the sound", L"Sound (*.mp3)\0*.mp3\0All files\0*.*\0", L"mp3", to_wide(name));
        if (path && here.lock() && tool) tool->save_picked(*path);   // the window may have closed meanwhile
    }

    void save_all() {
        const std::weak_ptr<bool> here = alive;
        const std::wstring title = to_wide("Save " + cm::format_count(tool->can_save()) + " sounds into:");
        const auto folder = cm::pick_folder(top, title.c_str());
        if (folder && here.lock() && tool) tool->save_all(*folder);
    }

    void wire() {
        star.join(ui->global<sui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        ui->set_rows(rows);
        ui->on_filters_edited([this] {
            filter_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this] {
                if (tool) search();
            });
        });
        ui->on_filters_changed([this] { act([this](Tool&) { search(); }); });
        ui->on_show_any([this] { act([this](Tool&) { only_lines({}, {}); }); });
        ui->on_language_picked([this](int pick) { act([pick](Tool& t) { t.set_language(pick); }); });
        ui->on_row_picked([this](int row) { act([row](Tool& t) { t.pick(row); }); });
        ui->on_row_played([this](int row) {
            if (first_click(row)) act([row](Tool& t) { t.play(row); });
        });
        ui->on_play_all([this] { act([](Tool& t) { t.play_all(); }); });
        ui->on_copy_text([this] {
            act([this](Tool& t) {
                if (const Tool::Detail d = t.detail(); d.any && d.open) copy_text(top, to_wide(d.line));
            });
        });
        ui->on_copy_ids([this] {
            act([this](Tool& t) {
                if (t.detail().any) copy_text(top, to_wide(t.ids_line()));
            });
        });
        ui->on_open_file([this] { act([](Tool& t) { t.open_voice_file(); }); });
        ui->on_open_npc([this] {
            act([this](Tool& t) {
                if (const std::string npc = t.detail().npc; !npc.empty()) open_npc(npc);
            });
        });
        ui->on_save_one([this] { act([this](Tool&) { save_one(); }); });
        ui->on_save_all([this] { act([this](Tool&) { save_all(); }); });
        exports.start(ui, castlemist::ui::ExportOwner::Lines);
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_spoken_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_spoken_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        if (g_mute)
            host.play = [play = host.play](castlemist::snd::Pcm&& pcm) {
                std::fill(pcm.samples.begin(), pcm.samples.end(), 0);
                return play(std::move(pcm));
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
            if (g_place) place_spoken_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &filter_timer, &npc_timer}) t->stop();
        rows->tool = nullptr;
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<SpokenWin> g_spoken;

} // namespace

void install_spoken_window(App& app) { g_app_shell = &app; }

void open_spoken_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_spoken) {
        g_spoken = std::make_unique<SpokenWin>(*g_app_shell);
        if (g_place) place_spoken_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_spoken->open();
    } else if (g_spoken->top) {
        raise_tool_window(g_spoken->top);
    }
}

void close_spoken_window() {
    if (!g_spoken) return;
    g_spoken->close();
    g_spoken.reset();
}

HWND spoken_top() { return g_spoken ? g_spoken->top : nullptr; }
cm::SpokenTool* spoken_tool() { return g_spoken ? g_spoken->tool.get() : nullptr; }

void spoken_boxes(const cm::SpokenQuery& q) {
    if (!g_spoken) return;
    g_spoken->ui->set_words(ss(q.words));
    g_spoken->ui->set_who(ss(q.who));
    g_spoken->ui->set_race(q.race + 1);
    g_spoken->ui->set_sex(q.sex + 1);
    g_spoken->ui->set_plays_only(q.plays);
    g_spoken->ui->set_text_only(q.text);
    g_spoken->search();
}

void show_spoken_lines(const std::string& of, std::vector<uint32_t> texts) {
    open_spoken_window();
    if (!g_spoken) return;
    // Nothing else may hide them.
    spoken_boxes({});
    g_spoken->only_lines(of, std::move(texts));
}

void spoken_show_npc() {
    if (g_spoken) g_spoken->ui->invoke_open_npc();
}

void mute_spoken_window() { g_mute = true; }

void spoken_scroll(float part) {
    if (g_spoken) g_spoken->ui->invoke_scroll_to(part);
}

void place_spoken_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_spoken) return;
    g_spoken->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_spoken->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
