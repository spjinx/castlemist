/// @file
/// @brief CASTLEMIST_SHELL_EMOTES_TOUR=<dir>: the screenshot tour of Tools > Emotes and finishers (tool_windows.h).
///
/// Opens the window over the open archive without a sound, waits until every creature is looked through, then does
/// the lines of <dir>/emotes.txt: "emote number name time ..." or "finisher number name time ..." (seconds of the bar,
/// or "50%" of the whole; "yaw=" and "pitch=" in degrees turn the camera, "zoom=" brings it nearer, "who=" is a place
/// in the box of who does it, "stop" lets it play as a person does, presses Stop after two rounds and writes one more picture at the
/// end, "save" writes <name>.glb); "list name filter=3 search=dance" the list alone; "light", "dark" and "size 1150 480" change
/// the window. Without the file it does a few by itself. Each time writes <name>-<n>.png; emotes-tour.txt has the
/// counts, the times and what each one says of itself.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_emotes.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::EmoteTool;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

constexpr const char* kByItself = "list list\n"
                                  "list creatures filter=3\n"
                                  "emote 41 emote 30% 70%\n"
                                  "finisher 1 finisher 1.5 50%\n"
                                  "light\n"
                                  "finisher 1 finisher-light 50%\n";

struct Stop {
    enum Kind { Play, List, Theme, Size } kind = Play;
    bool finisher = false, press_stop = false, save = false, light = false;
    uint32_t id = 0;
    std::string name, search;
    int filter = 0, who = -1, wide = 0, high = 0;
    float yaw = 0, pitch = 0, zoom = 1;
    std::vector<std::pair<double, bool>> times;   ///< and whether it is a share
};

Stop read_stop(const std::string& line) {
    Stop out;
    std::istringstream s(line);
    std::string word;
    s >> word;
    if (word == "light" || word == "dark") {
        out.kind = Stop::Theme, out.light = word == "light";
        return out;
    }
    if (word == "size") {
        out.kind = Stop::Size;
        s >> out.wide >> out.high;
        return out;
    }
    if (word == "list") {
        out.kind = Stop::List;
        s >> out.name;
    } else {
        out.finisher = word == "finisher";
        s >> out.id >> out.name;
    }
    while (s >> word) {
        const size_t eq = word.find('=');
        const std::string key = word.substr(0, eq), value = eq == std::string::npos ? "" : word.substr(eq + 1);
        if (key == "yaw") out.yaw = std::stof(value) * 0.0174533f;
        else if (key == "pitch") out.pitch = std::stof(value) * 0.0174533f;
        else if (key == "zoom") out.zoom = std::stof(value);
        else if (key == "who") out.who = std::stoi(value);
        else if (key == "filter") out.filter = std::stoi(value);
        else if (key == "search") out.search = value;
        else if (key == "stop") out.press_stop = true;
        else if (key == "save") out.save = true;
        else if (key == "finishers") out.finisher = true;
        else out.times.push_back({std::stod(word), word.back() == '%'});
    }
    return out;
}

class EmoteTour {
public:
    EmoteTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "emotes-tour.txt");
        std::ifstream file(dir / "emotes.txt");
        std::istringstream own(kByItself);
        std::istream& in = file ? static_cast<std::istream&>(file) : own;
        for (std::string line; std::getline(in, line);)
            if (line.size() > 3) stops.push_back(read_stop(line));
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { open(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<Stop> stops;
    slint::Timer timer;
    Clock::time_point begun;
    int heard = 0;

    static Tool* tool() { return emote_tool(); }

    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 5) {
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
    void pause(int ms, std::function<void()> then) {
        const auto until = Clock::now() + milliseconds(ms);
        wait_until([until] { return Clock::now() > until; }, std::move(then));
    }

    void open() {
        mute_emotes();
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_emotes_window(right - 12, 40, 1240, 760);
        begun = Clock::now();
        open_emotes_window();
        wait_until([] { return tool() && emotes_top(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = emotes_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_emotes_window(work.left + 40, work.top + 40, 1240, 760);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            wait_until([] { return !tool()->reading() && !tool()->looking(); }, [this] {
                log << "the lists after " << tool()->read_ms() << " ms, the creatures after " << tool()->look_ms() << " more: " << tool()->count(false) << " emotes, "
                    << tool()->count(true) << " finishers " << tool()->status() << "\n";
                for (size_t f = 0; f < cm::kEmoteFilters; ++f)
                    log << "    " << cm::emote_filter_name(static_cast<cm::EmoteFilter>(f)) << ": " << tool()->count_of(static_cast<cm::EmoteFilter>(f)) << "\n";
                next(0);
            }, 400000);
        });
    }

    void next(size_t i) {
        log.flush();
        if (i >= stops.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const Stop& s = stops[i];
        const auto after = [this, i] { next(i + 1); };
        begun = Clock::now();
        switch (s.kind) {
            case Stop::Theme:   // of this run only: nothing is saved
                castlemist::ui::apply_theme(s.light ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);
                return pause(800, after);
            case Stop::Size: place_emotes_window(40, 40, s.wide, s.high); return pause(800, after);
            case Stop::List:
                tool()->set_finishers(s.finisher);
                tool()->set_filter(static_cast<cm::EmoteFilter>(s.filter));
                tool()->search(s.search);
                log << "list " << s.name << ": " << tool()->row_count() << " rows\n";
                for (size_t r = 0; r < std::min<size_t>(tool()->row_count(), 40); ++r) log << "    " << tool()->row(r).name << " | " << tool()->row(r).about << "\n";
                return shoot(s.name, after);
            case Stop::Play: break;
        }
        tool()->show(s.finisher, s.id);
        if (s.who >= 0) tool()->set_who(s.who);
        const cm::EmoteEntry* e = tool()->entry();
        const bool nobody = e && !s.finisher && !e->bodies && !e->creatures;
        wait_until([nobody] { return nobody || tool()->stage().ready || !tool()->stage().error.empty(); }, [this, i] { playing(i); }, 240000);
    }

    void playing(size_t i) {
        const Stop& s = stops[i];
        const Tool::Info& d = tool()->detail();
        log << (s.finisher ? "finisher " : "emote ") << s.id << " " << d.name << " (" << d.about << ") after " << ms_since(begun) << " ms: " << tool()->bar_total() << " s"
            << (tool()->act() && tool()->act()->loops ? ", goes on" : "") << " " << tool()->stage().error << "\n    who: " << tool()->who_names()[static_cast<size_t>(tool()->who())]
            << "\n    " << d.bodies << "\n    " << d.numbers << "\n";
        for (const std::string& n : d.notes) log << "    - " << n << "\n";
        for (const auto& p : d.parts) log << "    " << p.time << " " << p.what << " " << p.file << (p.shown ? "" : " (not shown)") << "\n";
        log << tool()->stage().inside;
        tool()->play(false);
        tool()->reset_camera();
        tool()->turn(s.yaw, s.pitch);
        tool()->zoom(1.0f / std::max(0.05f, s.zoom));
        time(i, 0);
    }

    void time(size_t i, size_t n) {
        const Stop& s = stops[i];
        if (!tool()->stage().ready) return shoot(s.name, [this, i] { next(i + 1); });
        if (n < s.times.size()) {
            tool()->seek(s.times[n].second ? s.times[n].first / 100 * tool()->bar_total() : s.times[n].first);
            return shoot(s.name + "-" + std::to_string(n + 1), [this, i, n] { time(i, n + 1); });
        }
        wait_until([] { return tool()->sounds() && tool()->sounds()->ready(); }, [this, i] {
            log << "    sounds read " << ms_since(begun) << " ms after it was asked for: " << tool()->sounds()->found() << "\n";
            if (stops[i].press_stop) press(i);
            else saved(i);
        }, 60000);
    }

    /// As a person does it: it goes round, Stop, and the end part plays.
    void press(size_t i) {
        heard = emote_sounds();
        tool()->again();
        if (!tool()->act()->loops)
            return wait_until([] { return !tool()->clock().playing; }, [this, i] {
                log << "    played once, sounds: " << emote_sounds() - heard << "\n";
                saved(i);
            });
        const double wait = tool()->act()->round_begin + 2.4 * tool()->act()->round;
        pause(static_cast<int>(wait * 1000), [this, i] {
            log << "    sounds: " << emote_sounds() - heard << "\n    after a while in round " << tool()->act()->round_at(tool()->clock().at) << (tool()->can_stop() ? "" : ", Stop is not there") << "\n";
            tool()->stop();
            const auto pressed = Clock::now();
            wait_until([] { return !tool()->clock().playing; }, [this, i, pressed] {
                log << "    it ended " << ms_since(pressed) << " ms after Stop, at " << tool()->bar_at() << " of " << tool()->bar_total() << " s\n";
                shoot(stops[i].name + "-end", [this, i] { saved(i); });
            });
        });
    }

    void saved(size_t i) {
        const Stop& s = stops[i];
        if (!s.save) return next(i + 1);
        if (!tool()->can_save()) log << "    it cannot be saved\n";
        begun = Clock::now();
        tool()->save(false, (dir / (s.name + ".glb")).string());
        wait_until([] { return !tool()->working(); }, [this, i] {
            log << "    " << tool()->status() << " (" << ms_since(begun) << " ms)\n";
            next(i + 1);
        }, 240000);
    }

    void shoot(const std::string& name, std::function<void()> then) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(emotes_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, name, then = std::move(then)] {
            if (!save_window_png(emotes_top(), (dir / (name + ".png")).string(), {})) log << name << ".png FAILED\n";
            then();
        }, 60000, 20);
    }
};

std::unique_ptr<EmoteTour> g_tour;

} // namespace

void start_emotes_tour(App& app, const std::string& dir) { g_tour = std::make_unique<EmoteTour>(app, dir); }
void stop_emotes_tour() { g_tour.reset(); }

} // namespace castlemist::shell
