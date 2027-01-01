/// @file
/// @brief CASTLEMIST_SHELL_MUSIC_TOUR=<dir>: the screenshot tour of Tools > Music player
///        (tool_windows.h).
///
/// Opens the window over the open archive and walks it: all music, the music on no map, some
/// maps, a search, playing with every button, the main window at work meanwhile, an own playlist,
/// saving, the light theme, and closing. It never makes a sound: the player runs on a clock, not
/// on a device. Playlists and settings stay in <dir>. Each stop writes a PNG into <dir>;
/// music-tour.txt has the counts, the times and what the player did.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_music.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::MusicTool;
using Place = Tool::Place;
using Kind = Tool::PlaceKind;

double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class MusicTour {
public:
    MusicTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        std::filesystem::remove(dir / "music_lists.json", ec);
        log.open(dir / "music-tour.txt");
        castlemist::snd::MusicPlayer::set_silent(true);
        music_own_folder(dir);
        steps = {
            [this] { open(); },
            [this] { place({Kind::All, 0}, "all.png"); },
            [this] { place({Kind::Elsewhere, 0}, "not-on-a-map.png"); },
            [this] { map("Lion's Arch", "lions-arch.png"); },
            [this] { map("Lowland Shore", "lowland-shore.png"); },
            [this] { map("Queensdale", "queensdale.png"); },
            [this] { play(); },
            [this] { controls(); },
            [this] { pauses(); },
            [this] { main_window(); },
            [this] {
                tool()->pick_place(Place{});
                tool()->filter_pieces("boss");
                music_show_place();
                shoot("search.png");
            },
            [this] { own_list(); },
            [this] { save(); },
            [this] {
                log << "before the light theme: " << size() << "\n";
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                tool()->set_pauses(false);
                map(quiet_map, "light.png");
            },
            [this] {
                log << "closing while it plays: " << state() << "\n";
                close_music_window();
                log << "after closing: the window is " << (music_top() ? "still there" : "gone") << "\n";
                again();
            },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    std::string quiet_map;
    slint::Timer timer;

    static Tool* tool() { return music_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 20) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(every_ms), [this, cond, then, start, budget_ms] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    void wait(int ms, std::function<void()> then) {
        const auto until = Clock::now() + milliseconds(ms);
        wait_until([until] { return Clock::now() > until; }, std::move(then), ms + 60000);
    }

    // See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void see_through(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    static std::string state() {
        const Tool::Now n = tool()->now();
        std::string s = !n.any ? "nothing" : n.loading ? "loading" : n.playing ? "playing" : "paused";
        if (!n.any) return s;
        return s + " | " + n.title + " | " + n.line + " | " + std::to_string(n.position) + " of " + std::to_string(n.duration) + " s";
    }

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_music_window(right - 12, 40, 1200, 760);
        const auto started = Clock::now();
        open_music_window();
        log << "the opener took " << since(started) << " ms of the window's thread\n";
        wait_until([] { return tool() && music_top() && tool()->place_count() > 3; }, [this, started] {
            log << "maps by name after " << since(started) << " ms, " << tool()->place_count() << " rows\n";
            see_through(music_top());
            place_music_window(40, 40, 1200, 760);
            wait_until([] { return tool()->library() != nullptr; }, [this, started] {
                log << "playlists after " << since(started) << " ms, " << tool()->library()->all().size() << " tracks\n";
                wait_until([] { return !tool()->busy(); }, [this, started] {
                    log << "maps with their music after " << since(started) << " ms: " << tool()->status() << "\n";
                    wait_until([] { return tool()->pieces_line().find(", ") != std::string::npos; }, [this, started] {
                        log << "every length after " << since(started) << " ms: " << tool()->pieces_line() << "\n";
                        next();
                    }, 120000);
                }, 180000);
            }, 120000);
        }, 120000);
    }

    // Opened once more: the app then quits with the music on.
    void again() {
        open_music_window();
        wait_until([] { return tool() && music_top() && tool()->library(); }, [this] {
            see_through(music_top());
            log << "opened again with " << tool()->lists().size() << " own playlist\n";
            tool()->play_all();
            wait(1000, [this] {
                log << "quitting while it plays: " << state() << "\n";
                next();
            });
        });
    }

    void place(const Place& p, const char* file) {
        tool()->pick_place(p);
        music_show_place();
        shoot(file);
    }
    void map(const std::string& name, const char* file) {
        for (size_t i = 0; i < tool()->place_count(); ++i)
            if (tool()->place_row(i).name == name) {
                tool()->pick_place(static_cast<int>(i));
                music_show_place();
                return shoot(file);
            }
        log << name << ": it has no music\n";
        next();
    }

    void play() {
        tool()->play_row(1);
        log << "play the second row: " << state() << "\n";
        wait_until([] { return !tool()->now().loading; }, [this] {
            wait(2500, [this] {
                log << "2.5 s later: " << state() << "\n";
                shoot("playing.png");
            });
        });
    }

    void controls() {
        const auto say = [this](const char* what) { log << "  " << what << ": " << state() << "\n"; };
        tool()->toggle();
        say("pause");
        const double held = tool()->now().position;
        wait(1000, [this, say, held] {
            log << "  a second later it moved by " << tool()->now().position - held << " s\n";
            tool()->toggle();
            say("play");
            tool()->seek(tool()->now().duration - 1.5);
            say("to its last seconds");
            const std::string was = tool()->now().title;
            wait_until([was] { return tool()->now().title != was && !tool()->now().loading; }, [this, say] {
                say("it ended by itself");
                tool()->next();
                wait_until([] { return !tool()->now().loading; }, [this, say] {
                    say("next");
                    tool()->previous();
                    wait_until([] { return !tool()->now().loading; }, [this, say] {
                        say("previous");
                        tool()->set_shuffle(true);
                        tool()->next_repeat();
                        tool()->set_volume(35);
                        shoot("shuffle-repeat.png");
                    });
                });
            }, 20000);
        });
    }

    // A calm map that is quiet at night, in the silence after a track.
    void pauses() {
        tool()->set_shuffle(false);
        size_t quiet = 0;
        std::string& name = quiet_map;
        for (size_t i = 0; i < tool()->place_count(); ++i)
            if (const auto r = tool()->place_row(i); r.quiet_night) {
                ++quiet;
                if (name.empty()) name = r.name;
            }
        log << quiet << " maps are quiet at night, the first is " << name << "\n";
        const std::string was = tool()->now().title;
        for (size_t i = 0; i < tool()->place_count(); ++i)
            if (tool()->place_row(i).name == name) tool()->pick_place(static_cast<int>(i));
        tool()->set_pauses(true);
        tool()->play_row(0);
        wait_until([] { return !tool()->now().loading; }, [this, was] {
            log << "from " << was << ": " << state() << (tool()->leaving() ? ", the old one fades out" : "") << "\n";
            tool()->seek(tool()->now().duration - 1);
            wait_until([] { return tool()->now().line.starts_with("Quiet"); }, [this] {
                music_show_place();
                shoot("quiet-between.png");
            }, 20000);
        });
    }

    // The main window shows a texture; the music goes on.
    void main_window() {
        size_t row = app.cat->rows() / 3;
        while (row + 1 < app.cat->rows() && app.cat->kind_of_row(static_cast<uint32_t>(row)) != cm::Kind::TexDds) ++row;
        const double before = tool()->now().position;
        see_through(app.top);
        cm::open_entry(app.cat->base_id[row] - 1);
        wait(3000, [this, before] {
            log << "the main window opened a texture meanwhile; the music moved by " << tool()->now().position - before << " s: " << state() << "\n";
            next();
        });
    }

    void own_list() {
        tool()->pick_place(Place{});
        tool()->sort_by(Tool::Column::Length);
        tool()->sort_by(Tool::Column::Length);
        for (int row : {0, 2, 4, 5, 7, 11}) tool()->pick(row, row != 0);
        const size_t list = tool()->new_list("Evening walk", true);
        log << tool()->status() << "\n";
        tool()->pick_place(Place{Kind::Own, static_cast<uint32_t>(list)});
        tool()->pick(4);
        tool()->move_picked(true);
        tool()->play_all();
        music_show_place();
        shoot("own-playlist.png");
    }

    void save() {
        const std::filesystem::path out = dir / "saved";
        std::error_code ec;
        std::filesystem::create_directories(out, ec);
        Tool::Files files;
        for (size_t i = 0; i < tool()->piece_count(); ++i) files.push_back(tool()->piece_file(i));
        const auto started = Clock::now();
        tool()->save_all(files, out);
        const auto sizes = std::make_shared<std::string>(size());   // the strip of the export must not move the window
        wait_until([this, sizes] {
            if (!sizes->ends_with(size())) *sizes += " then " + size();
            return !tool()->saving();
        }, [this, out, started, sizes] {
            log << "the window while it saves: " << *sizes << "\n";
            log << "after " << since(started) << " ms: " << tool()->status() << "\n";
            std::error_code e;
            for (const auto& f : std::filesystem::directory_iterator(out, e)) {
                std::ifstream in(f.path(), std::ios::binary);
                char head[4]{};
                in.read(head, 4);
                log << "  " << f.path().filename().string() << ", " << f.file_size() << " bytes, begins with "
                    << (std::string_view(head, 4) == "OggS" ? "OggS" : std::string_view(head, 3) == "ID3" || static_cast<uint8_t>(head[0]) == 0xFF ? "an MP3 frame" : "something else") << "\n";
            }
            next();
        });
    }

    static std::string size() {
        RECT at{};
        GetWindowRect(music_top(), &at);
        return std::to_string(at.right - at.left) + " x " + std::to_string(at.bottom - at.top);
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(1200);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(music_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            const bool ok = save_window_png(music_top(), (dir / file).string(), {});
            log << file << (ok ? "" : " FAILED") << " | " << size() << " | " << tool()->place_name() << " | " << tool()->pieces_line() << " | " << tool()->status() << " | " << state() << "\n";
            next();
        });
    }
};

std::unique_ptr<MusicTour> g_tour;

} // namespace

void start_music_tour(App& app, const std::string& dir) { g_tour = std::make_unique<MusicTour>(app, dir); }
void stop_music_tour() { g_tour.reset(); }

} // namespace castlemist::shell
