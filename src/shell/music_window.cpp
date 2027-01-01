/// @file
/// @brief The window of Tools > Music player (tool_windows.h): ui/music.slint over the model of
///        castlemist/ui/shell_music.h.

#include "tool_windows.h"

#include "export_strip.h"
#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"

#include "music.h"  // generated from ui/music.slint, in namespace cmmusic

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_music.h"
#include "castlemist/ui/shell_tools.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace mui = cmmusic;
using std::chrono::milliseconds;
using Tool = cm::MusicTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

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
    // The same rows say something else. No reset: that would take the row under a double click away.
    void refresh() {
        for (size_t i = 0; i < row_count(); ++i) this->notify_row_changed(i);
    }
};

std::optional<RECT> g_place;           // where the tour wants it: left, top, width, height
std::filesystem::path g_own_folder;    // the tour keeps its settings to itself

struct MusicWin {
    App& app;
    slint::ComponentHandle<mui::MusicWindow> ui = mui::MusicWindow::create();
    std::shared_ptr<Rows<mui::MuPlace>> places = std::make_shared<Rows<mui::MuPlace>>();
    std::shared_ptr<Rows<mui::MuPiece>> pieces = std::make_shared<Rows<mui::MuPiece>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, place_timer, piece_timer;
    ExportStripFeed<mui::ExportJobRow> exports;
    cm::Palette palette{};
    HWND top = nullptr;
    StarJoin<mui::Star> star;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit MusicWin(App& a) : app(a) {}
    ~MusicWin() { *alive = false; }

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

    void show_playing() {
        const Tool::Now now = tool->now();
        ui->set_has_track(now.any);
        ui->set_playing(now.playing);
        ui->set_track_title(ss(now.title));
        ui->set_track_line(ss(now.line));
        ui->set_track_error(now.error);
        ui->set_position(static_cast<int>(now.position * 10));
        ui->set_duration(static_cast<int>(now.duration * 10));
        ui->set_position_text(ss(Tool::clock(now.position)));
        ui->set_duration_text(ss(now.duration > 0 ? Tool::clock(now.duration) : ""));
    }

    void changed(unsigned c) {
        if (c & Tool::Places) {
            places->reset();
            // The search went, as a place it hid was picked. Not while something is being typed.
            if (tool->place_filter().empty() && !place_timer.running()) ui->set_place_filter("");
            ui->set_place_at(tool->place_at());
            auto names = std::make_shared<slint::VectorModel<slint::SharedString>>();
            for (const castlemist::ui::MusicList& l : tool->lists()) names->push_back(ss(l.name));
            ui->set_own_lists(names);
        }
        if (c & Tool::Pieces) pieces->reset();
        else if (c & Tool::Marks) pieces->refresh();
        if (c & (Tool::Places | Tool::Pieces | Tool::Marks)) {
            ui->set_place_name(ss(tool->place_name()));
            ui->set_own(tool->place().kind == Tool::PlaceKind::Own);
            ui->set_pieces_line(ss(tool->pieces_line()));
            ui->set_pieces_empty(ss(tool->empty_text()));
            ui->set_piece_at(tool->current());
            ui->set_picked_count(static_cast<int>(tool->picked_count()));
            ui->set_column(static_cast<int>(tool->column()));
            ui->set_ascending(tool->ascending());
            star.refresh();
        }
        if (c & (Tool::Playing | Tool::Time | Tool::Marks)) show_playing();
        if (c & Tool::Playing) {
            ui->set_volume(tool->volume());
            ui->set_shuffle(tool->shuffle());
            ui->set_repeat(static_cast<int>(tool->repeat()));
            ui->set_pauses(tool->pauses());
        }
        if (c & (Tool::Status | Tool::Places | Tool::Pieces)) {
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy());
            ui->set_saving(tool->saving());
        }
    }

    // What is picked, or every row: one goes to a file the user names, more go into a folder.
    void save() {
        const Tool::Files files = tool->chosen();
        const std::weak_ptr<bool> here = alive;   // the window may close under the system's dialog
        if (files.empty()) return;
        if (files.size() == 1) {
            const std::filesystem::path name(to_wide(tool->file_name(files[0])));
            const std::wstring ext = name.extension().wstring();
            const auto path = cm::pick_save_file(top, L"Save the track", L"Sound files\0*.mp3;*.ogg\0All files\0*.*\0",
                                                 ext.empty() ? L"mp3" : ext.c_str() + 1, name.wstring());
            if (path && here.lock() && tool) tool->save_one(files[0], *path);
        } else {
            const auto folder = cm::pick_folder(top, L"The folder for the sound files");
            if (folder && here.lock() && tool) tool->save_all(files, *folder);
        }
    }

    void wire() {
        star.join(ui->global<mui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        places->count = [this] { return tool ? tool->place_count() : size_t(0); };
        places->make = [this](size_t i) {
            const Tool::PlaceRow p = tool->place_row(i);
            mui::MuPlace r{};
            r.name = ss(p.name);
            r.count = ss(p.count);
            r.heading = p.heading;
            r.dim = p.dim;
            r.quiet_night = p.quiet_night;
            return r;
        };
        pieces->count = [this] { return tool ? tool->piece_count() : size_t(0); };
        pieces->make = [this](size_t i) {
            const Tool::PieceRow p = tool->piece_row(i);
            mui::MuPiece r{};
            r.name = ss(p.name);
            r.kind = ss(p.kind);
            r.when = ss(p.when);
            r.length = ss(p.length);
            r.file_id = ss(p.file_id);
            r.picked = p.picked;
            r.playing = p.playing;
            r.guess = p.guess;
            r.missing = p.missing;
            return r;
        };
        ui->set_places(places);
        ui->set_pieces(pieces);
        ui->on_place_picked([this](int row) {
            act([this, row](Tool& t) {
                t.pick_place(row);
                show_place();
            });
        });
        ui->on_place_filter_edited([this](slint::SharedString text) {
            place_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this, text] {
                if (!tool) return;
                tool->filter_places(str(text));
                ui->invoke_places_to_top();
            });
        });
        ui->on_piece_filter_edited([this](slint::SharedString text) {
            piece_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this, text] {
                if (!tool) return;
                tool->filter_pieces(str(text));
                ui->invoke_pieces_to_top();
            });
        });
        ui->on_piece_sorted([this](int column) {
            act([this, column](Tool& t) {
                t.sort_by(static_cast<Tool::Column>(column));
                ui->invoke_pieces_to_top();
            });
        });
        ui->on_piece_picked([this](int row, bool ctrl, bool shift) { act([=](Tool& t) { t.pick(row, ctrl, shift); }); });
        ui->on_pieces_all_picked([this] { act([](Tool& t) { t.pick_all(); }); });
        ui->on_piece_played([this](int row) { act([row](Tool& t) { t.play_row(row); }); });
        ui->on_play_all([this] { act([](Tool& t) { t.play_all(); }); });
        ui->on_play_toggled([this] { act([](Tool& t) { t.toggle(); }); });
        ui->on_next_track([this] { act([](Tool& t) { t.next(); }); });
        ui->on_previous_track([this] { act([](Tool& t) { t.previous(); }); });
        ui->on_seeked([this](int tenths) { act([tenths](Tool& t) { t.seek(tenths / 10.0); }); });
        ui->on_volume_changed([this](int percent, bool done) { act([=](Tool& t) { t.set_volume(percent, done); }); });
        ui->on_shuffle_toggled([this] { act([](Tool& t) { t.set_shuffle(!t.shuffle()); }); });
        ui->on_pauses_toggled([this] { act([](Tool& t) { t.set_pauses(!t.pauses()); }); });
        ui->on_repeat_changed([this] { act([](Tool& t) { t.next_repeat(); }); });
        ui->on_list_made([this](slint::SharedString name, bool with_tracks) {
            act([this, name = str(name), with_tracks](Tool& t) {
                const size_t at = t.new_list(name, with_tracks);
                if (with_tracks) return;   // the tracks came from here: more may follow
                t.pick_place(Tool::Place{Tool::PlaceKind::Own, static_cast<uint32_t>(at)});
                show_place();
            });
        });
        ui->on_list_renamed([this](slint::SharedString name) {
            act([name = str(name)](Tool& t) {
                if (t.place().kind == Tool::PlaceKind::Own) t.rename_list(t.place().id, name);
            });
        });
        ui->on_list_deleted([this] {
            act([](Tool& t) {
                if (t.place().kind == Tool::PlaceKind::Own) t.remove_list(t.place().id);
            });
        });
        ui->on_added_to([this](int list) { act([list](Tool& t) { t.put_chosen(static_cast<size_t>(list)); }); });
        ui->on_taken_out([this] { act([](Tool& t) { t.take_picked(); }); });
        ui->on_moved([this](bool up) { act([up](Tool& t) { t.move_picked(up); }); });
        ui->on_save_asked([this] { act([this](Tool&) { save(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_music_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    // After another place was picked.
    void show_place() {
        piece_timer.stop();
        ui->set_piece_filter(ss(tool->piece_filter()));
        ui->invoke_pieces_to_top();
        if (tool->place_at() >= 0) ui->invoke_reveal_place(tool->place_at());
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        if (!g_own_folder.empty()) {
            host.lists_file = g_own_folder / "music_lists.json";
            host.setting = [](const char*) { return std::string(); };
            host.keep_setting = [](const char*, const std::string&) {};
        }
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_shown = [this](int row) {
            show_place();
            ui->invoke_reveal_piece(row);
        };
        colours();
        changed(~0u);
        exports.start(ui, castlemist::ui::ExportOwner::Music);
        ui->show();
        tool->start();
        // The native window exists once the event loop has made it. The main window does not own
        // it: it may lie behind that one, or be a button of the taskbar, while its music plays.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            dress_tool_window(top, app.top);
            if (g_place) place_music_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &place_timer, &piece_timer}) t->stop();
        tool.reset();   // the music ends here
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<MusicWin> g_music;

} // namespace

void install_music_window(App& app) { g_app_shell = &app; }

void open_music_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (g_music) return raise_tool_window(g_music->top);
    g_music = std::make_unique<MusicWin>(*g_app_shell);
    if (g_place) place_music_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
    g_music->open();
}

void close_music_window() {
    if (!g_music) return;
    g_music->close();
    g_music.reset();
}

HWND music_top() { return g_music ? g_music->top : nullptr; }
cm::MusicTool* music_tool() { return g_music ? g_music->tool.get() : nullptr; }
void music_own_folder(const std::filesystem::path& dir) { g_own_folder = dir; }
void music_show_place() {
    if (g_music) g_music->show_place();
}

void place_music_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_music) return;
    g_music->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_music->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
