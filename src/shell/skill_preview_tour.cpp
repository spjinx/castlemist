/// @file
/// @brief CASTLEMIST_SHELL_SKILLS_TOUR=<dir>: the screenshot tour of Tools > Skill preview (tool_windows.h).
///
/// Opens the window over the open archive without a sound, waits for the list, then plays the skills of
/// <dir>/skills.txt: a line each, "skill [creature] name time time ..." (seconds, or "50%" of the whole; "yaw=" and
/// "pitch=" in degrees turn the camera, "zoom=" brings it nearer, "foe" is what an enemy sees, "nocircle" leaves
/// the aiming circle out, "shake" lets the camera shake, "crit" makes every hit a critical one, "race=Asura" is who does it). A line
/// "creature number name time ..." opens that creature's page and its fight instead ("show=hide", "show=appear" or
/// "show=<skill>" plays that, "rank=" and "stage=" pick from the page's boxes, "homerings" draws them). A line
/// "bar profession name time ..." opens the skill bar ("spec=", "main=", "off=", "state=", "second=", "form=", "boon=",
/// "pet=" and "water" set it, "skin=" and "offskin=" are the weapons', "press=0" to "press=14" plays a place, "five"
/// all weapon skills, "list=" opens the list of a place, or of 20 and 21 the skins, 22 the pets, 23 the traits;
/// "lines=70,1,1,1,0,0,0,0" are the trait lines, each its number and the traits picked in its columns,
/// "picks=0,403,0,0,0" the bars that heal, utilities and elite come from); "light" and "dark"
/// alone in a line change the theme of this run, "size 860 480" the window. Each time writes <name>-<n>.png; skills-tour.txt has the counts, the times and what each skill says is missing.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_skills.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <optional>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

struct Stop {
    uint32_t skill = 0, creature = 0, second = 0;
    std::string name;
    struct Time {
        double at = 0;
        bool share = false;
    };
    std::vector<Time> times;
    float yaw = 0, pitch = 0, zoom = 1;
    bool foe = false, circle = true, shake = false, critical = false;
    std::string race;
    bool page = false, home_rings = false;
    uint32_t show = cm::kFightShow;
    int rank = -1, stage = 0, theme = 0;   ///< theme 1 dark, 2 light
    int wide = 0, high = 0;                ///< not 0: the window gets this size
    std::optional<cm::SkillQuery> find;   ///< no skill: the list with this search
    std::optional<castlemist::skillfx::BarSetup> bar;
    int press = -1, list = -1;
    bool five = false;
    std::optional<uint32_t> skin, off_skin;
};

class SkillTour {
public:
    SkillTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "skills-tour.txt");
        std::ifstream in(dir / "skills.txt");
        for (std::string line; std::getline(in, line);) {
            std::istringstream s(line);
            Stop stop;
            if (line.starts_with("compare ")) {   // compare <first> <second> <filter>
                std::string word;
                s >> word >> stop.skill >> stop.second;
                std::getline(s >> std::ws, stop.name);
                stops.push_back(std::move(stop));
                continue;
            }
            if (line.starts_with("find ")) {   // find <0, a profession, 10 creatures> <weapon> <words>
                std::string word;
                cm::SkillQuery q;
                s >> word >> q.who >> q.weapon;
                std::getline(s >> std::ws, q.typed);
                stop.find = q;
                stops.push_back(std::move(stop));
                continue;
            }
            if (line == "dark" || line == "light") {
                stop.theme = line == "dark" ? 1 : 2;
                stops.push_back(std::move(stop));
                continue;
            }
            if (line.starts_with("size ")) {
                std::string word;
                s >> word >> stop.wide >> stop.high;
                stops.push_back(std::move(stop));
                continue;
            }
            if (line.starts_with("creature ")) {
                std::string word;
                s >> word >> stop.creature >> stop.name;
                stop.page = true;
            } else if (line.starts_with("bar ")) {
                std::string word;
                int profession = 1;
                s >> word >> profession >> stop.name;
                stop.bar.emplace();
                stop.bar->profession = static_cast<uint8_t>(std::clamp(profession, 1, 9));
            } else if (!(s >> stop.skill)) {
                continue;
            }
            for (std::string w; s >> w;) {
                if (w.starts_with("yaw=")) stop.yaw = std::stof(w.substr(4)) * 0.0174533f;
                else if (w.starts_with("pitch=")) stop.pitch = std::stof(w.substr(6)) * 0.0174533f;
                else if (w.starts_with("zoom=")) stop.zoom = std::stof(w.substr(5));
                else if (w == "foe") stop.foe = true;
                else if (w == "nocircle") stop.circle = false;
                else if (w == "shake") stop.shake = true;
                else if (w == "crit") stop.critical = true;
                else if (w.starts_with("race=")) stop.race = w.substr(5);
                else if (stop.bar && bar_word(stop, w)) continue;
                else if (w == "homerings") stop.home_rings = true;
                else if (w.starts_with("rank=")) stop.rank = std::stoi(w.substr(5));
                else if (w.starts_with("stage=")) stop.stage = std::stoi(w.substr(6));
                else if (w == "show=hide") stop.show = cm::kHideShow;
                else if (w == "show=appear") stop.show = cm::kAppearShow;
                else if (w.starts_with("show=")) stop.show = static_cast<uint32_t>(std::stoul(w.substr(5)));
                else if (stop.name.empty() && w.find_first_not_of("0123456789") == std::string::npos) stop.creature = static_cast<uint32_t>(std::stoul(w));
                else if (stop.name.empty()) stop.name = w;
                else stop.times.push_back({std::stod(w), w.back() == '%'});
            }
            stops.push_back(std::move(stop));
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { open(); }, 180000);
    }

private:
    // A word of a "bar" line: true when it was one.
    static bool bar_word(Stop& stop, const std::string& w) {
        const size_t eq = w.find('=');
        if (w == "water") return stop.bar->in_water = true;
        if (w == "five") return stop.five = true;
        if (eq == std::string::npos) return false;
        const std::string key = w.substr(0, eq);
        if (key == "lines" || key == "picks") {
            const auto setup = cm::bar_from_text("profession=1 " + w).setup;
            if (key == "lines") stop.bar->lines = setup.lines;
            else stop.bar->picks = setup.picks;
            return true;
        }
        const auto v = static_cast<uint32_t>(std::stoul(w.substr(eq + 1)));
        const auto small = static_cast<uint8_t>(v);
        if (key == "spec") stop.bar->spec = small;
        else if (key == "main") stop.bar->main = small;
        else if (key == "off") stop.bar->off = small;
        else if (key == "state") stop.bar->state = small;
        else if (key == "second") stop.bar->second = small;
        else if (key == "form") stop.bar->form = v;
        else if (key == "boon") stop.bar->buffs.push_back(v);
        else if (key == "pet") stop.bar->pet = v;
        else if (key == "press") stop.press = static_cast<int>(v);
        else if (key == "list") stop.list = static_cast<int>(v);
        else if (key == "skin") stop.skin = v;
        else if (key == "offskin") stop.off_skin = v;
        else return false;
        return true;
    }

    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    bool again = false;
    std::vector<Stop> stops;
    slint::Timer timer;
    Clock::time_point begun;

    static cm::SkillTool* tool() { return skill_preview_tool(); }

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

    void open() {
        mute_skill_preview();
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_skill_preview_window(right - 12, 40, 1240, 760);
        begun = Clock::now();
        open_skill_preview_window();
        wait_until([] { return tool() && skill_preview_top(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = skill_preview_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_skill_preview_window(work.left + 40, work.top + 40, 1240, 760);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            wait_until([] { return tool()->all_count() > 0; }, [this] {
                log << "the first rows after " << ms_since(begun) << " ms\n";
                wait_list();
            }, 400000);
        });
    }

    void wait_list() {
        wait_until([] { return tool()->all_count() > 0 && !tool()->scanning() && tool()->status().empty() && !tool()->counts().empty(); }, [this] {
            log << "the list after " << ms_since(begun) << " ms: " << tool()->all_count() << " skills\n";
            if (again) return shoot("list", [this] { play(0); });
            again = true;   // the second opening finds what the first one read
            log << "opened again:\n";
            close_skill_preview_window();
            wait_until([] { return !skill_preview_top(); }, [this] { open(); });
        }, 400000);
    }

    void play(size_t i) {
        log.flush();
        if (i >= stops.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const Stop& s = stops[i];
        begun = Clock::now();
        if (s.theme || s.wide) {
            if (s.theme) castlemist::ui::apply_theme(s.theme == 1 ? castlemist::ui::ThemeMode::Dark : castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
            else place_skill_preview_window(40, 40, s.wide, s.high);
            const auto until = Clock::now() + milliseconds(800);
            return wait_until([until] { return Clock::now() > until; }, [this, i] { play(i + 1); });
        }
        if (s.second) {
            cm::SkillQuery q;
            if (!s.name.empty()) q.filters.push_back(s.name);
            tool()->search(q);
            tool()->pick_skill(s.skill);
            tool()->compare(true);
            tool()->pick_skill(s.second);
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);
            return shoot("compare-dark", [this, i] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
                shoot("compare-light", [this, i] {
                    tool()->compare(false);
                    tool()->search({});
                    play(i + 1);
                });
            });
        }
        if (s.find) {
            tool()->search(*s.find);
            return shoot("find-" + std::to_string(i), [this, i] {
                const cm::SkillQuery& q = *stops[i].find;
                log << "find " << q.who << " " << q.weapon << " " << q.typed << ": " << tool()->row_count() << "\n";
                for (size_t n = 0; n < std::min<size_t>(tool()->row_count(), 60); ++n) {
                    const auto r = tool()->row(n);
                    log << "    " << r.skill << " " << r.creature << " " << r.name << " (" << r.about << ")\n";
                }
                tool()->search({});
                play(i + 1);
            });
        }
        tool()->set_foe(s.foe);
        tool()->set_critical(s.critical);
        tool()->set_rings(s.circle);
        tool()->set_shake(s.shake);
        tool()->set_plain_race(s.race);
        if (s.page) {
            tool()->set_home_rings(false);
            tool()->open_creature(s.creature);
            if (s.rank >= 0) tool()->set_fight_rank(s.rank);
            tool()->set_fight_stage(s.stage);
            tool()->pick_skill(s.show, s.creature);
            const cm::CreaturePage& p = tool()->page();
            log << "page " << p.creature << " " << p.name << ": " << p.skills.size() << " skills, " << p.stages.size() << " stages, " << p.ranks.size() << " ranks\n";
            for (const auto& r : p.skills) log << "    " << r.skill << " " << r.name << ": " << r.about << (r.playable ? "" : " (nothing to play)") << "\n";
            for (const auto& a : p.acts) log << "    " << a << "\n";
        } else if (s.bar) {
            tool()->open_bar();
            return wait_until([] { return tool()->bar_ready(); }, [this, i] { show_bar(i); });
        } else {
            tool()->close_creature();
            if (tool()->bar_open()) tool()->close_bar();
            tool()->pick_skill(s.skill, s.creature);
        }
        wait_stage(i);
    }

    void show_bar(size_t i) {
        const Stop& s = stops[i];
        const auto t0 = Clock::now();
        tool()->set_bar_setup(*s.bar);
        const double took = ms_since(t0);
        if (s.skin) tool()->choose_skin(false, *s.skin);
        if (s.off_skin) tool()->choose_skin(true, *s.off_skin);
        const cm::BarPage& p = tool()->bar();
        log << "bar " << s.name << " (" << took << " ms)\n";
        for (int n = 0; n < cm::kBarPlaces; ++n)
            if (const auto& b = p.buttons[static_cast<size_t>(n)]; b.skill) log << "    " << cm::bar_key(n) << " " << b.skill << " " << b.name << (b.playable ? "" : " (nothing to play)") << (b.on ? " (on)" : "") << "\n";
        for (const auto* box : {&p.specs, &p.main, &p.off, &p.states, &p.seconds, &p.forms}) {
            if (box->rows.empty()) continue;
            log << "    -";
            for (const auto& r : box->rows) log << " " << (r.on ? "[" : "") << r.name << (r.on ? "]" : "") << ",";
            log << "\n";
        }
        for (const auto& b : p.boons) log << "    boon " << b.id << " " << b.name << (b.on ? " (on)" : "") << "\n";
        choose_in_skill_bar(s.list);
        if (s.five) tool()->play_five();
        else if (s.press >= 0) tool()->press_bar(s.press);
        else if (s.times.empty()) return shoot(s.name, [this, i] { play(i + 1); });   // with times: what a kit or form shows by itself
        wait_stage(i);
    }

    void wait_stage(size_t i) {
        // A skill that did not start is asked for once the clothes are read.
        wait_until([page = stops[i].page || (stops[i].bar && stops[i].bar->form)] { return tool()->stage().ready || !tool()->stage().error.empty() || (!page && !tool()->detail().notes.empty()); }, [this, i] {
            const Stop& stop = stops[i];
            const cm::SkillTool::Info& d = tool()->detail();
            log << stop.skill << " " << d.name << " (" << d.about << ") after " << ms_since(begun) << " ms: " << tool()->clock().total << " s, "
                << d.parts.size() << " parts " << tool()->stage().error << "\n";
            for (const std::string& n : d.notes) log << "    " << n << "\n";
            for (const auto& p : d.parts) log << "    " << p.time << " " << p.what << " " << p.model << (p.shown ? "" : " (not shown)") << "\n";
            log << tool()->stage().inside;
            tool()->play(false);
            tool()->reset_camera();
            if (stop.home_rings) tool()->set_home_rings(true);
            tool()->turn(stop.yaw, stop.pitch);
            tool()->zoom(1.0f / std::max(0.05f, stop.zoom));
            time(i, 0);
        }, 240000);
    }

    void time(size_t i, size_t n) {
        const Stop& s = stops[i];
        if (n >= s.times.size() || !tool()->stage().ready) return play(i + 1);
        tool()->seek(s.times[n].share ? s.times[n].at / 100 * tool()->clock().total : s.times[n].at);
        shoot(s.name + "-" + std::to_string(n + 1), [this, i, n] { time(i, n + 1); });
    }

    void shoot(const std::string& name, std::function<void()> then) {
        const auto until = Clock::now() + milliseconds(700);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(skill_preview_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, name, then] {
            if (!save_window_png(skill_preview_top(), (dir / (name + ".png")).string(), {})) log << name << " FAILED\n";
            then();
        }, 60000, 20);
    }
};

std::unique_ptr<SkillTour> g_tour;

} // namespace

void start_skill_preview_tour(App& app, const std::string& dir) { g_tour = std::make_unique<SkillTour>(app, dir); }
void stop_skill_preview_tour() { g_tour.reset(); }

} // namespace castlemist::shell
