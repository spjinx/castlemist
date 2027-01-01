/// @file
/// @brief CASTLEMIST_SHELL_TOOLTIP_TOUR=<dir>: the screenshot tour of the "Tooltip" card
///        (tooltip_card.h).
///
/// Shows some skills, buffs, traits and items in Game content, dark and light, then a few in the
/// object tree and in All chat links. Each stop writes a PNG into <dir>; tooltip-tour.txt has the
/// times and the card's text.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_content.h"
#include "shell_content_tree.h"
#include "shell_win32.h"
#include "tooltip_card.h"

#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Card = castlemist::ui::shell::TooltipCard;

struct Stop {
    uint32_t type, id;
    tooltip::Mode mode;
    const char* file;
    float power = 1000, healing = 0, condition = 0;
};
constexpr Stop kStops[] = {
    {tooltip::kSkill, 5491, tooltip::Mode::PvE, "fireball"},
    {tooltip::kSkill, 5487, tooltip::Mode::WvW, "frozen-burst-wvw"},
    {tooltip::kSkill, 5503, tooltip::Mode::PvP, "heal-numbers-pvp", 2500, 1200, 800},
    {tooltip::kSkill, 725, tooltip::Mode::PvP, "buff-fury-pvp"},
    {tooltip::kSkill, 737, tooltip::Mode::PvE, "buff-burning-condition", 1000, 0, 1500},
    {tooltip::kTrait, 1657, tooltip::Mode::WvW, "trait-burst-mastery-wvw"},
    {tooltip::kTrait, 222, tooltip::Mode::PvE, "trait-electric-discharge"},
    {tooltip::kItem, 14684, tooltip::Mode::PvE, "item-weapon"},
    {tooltip::kItem, 24836, tooltip::Mode::PvE, "item-rune"},
    {tooltip::kItem, 12140, tooltip::Mode::PvE, "item-food"},
};

class TooltipTour {
public:
    TooltipTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tooltip-tour.txt");
        log << std::unitbuf;
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(slint::PhysicalPosition({20, 0}));   // what hangs off the screen is not in a picture
        app.ui->window().set_size(slint::PhysicalSize({1456u, 1000u}));
        for (const bool light : {false, true}) {
            steps.push_back([this, light] { theme(light); });
            for (const Stop& s : kStops) steps.push_back([this, &s, light] { content(s, light); });
        }
        steps.push_back([this] { theme(false); });
        steps.push_back([this] {
            app.run_command("view.content-tree");
            wait_until([this] { return app.content_tree->settled(); }, [this] { next(); }, 180000);
        });
        for (const size_t i : {size_t(0), size_t(7)}) steps.push_back([this, i] { tree(kStops[i]); });
        steps.push_back([this] { links(); });
        for (const auto& [link, file] : {std::pair{"[&BnMVAAA=]", "links-skill.png"}, std::pair{"[&B3kGAAA=]", "links-trait.png"}, std::pair{"[&AgFcOQAA]", "links-item.png"}})
            steps.push_back([this, link, file] { link_stop(link, file); });
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;

    void next() {
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::set_content_tree_view(false);
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(20), [this, cond, then, start, budget_ms] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    void shoot(std::function<HWND()> window, std::string file) {
        const auto until = Clock::now() + milliseconds(1200);
        wait_until([window, until] {
            RedrawWindow(window(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, window, file] {
            log << file << (save_window_png(window(), (dir / file).string(), {}) ? "" : " FAILED") << "\n";
            next();
        });
    }
    static void choose(const Stop& s) {
        cm::TooltipChoice c = cm::tooltip_choice();
        c.mode = s.mode;
        c.numbers.power = s.power;
        c.numbers.healing = s.healing;
        c.numbers.condition = s.condition;
        cm::set_tooltip_choice(c);
    }
    void put_numbers(const Stop& s) {
        const auto text = [](float v) { return slint::SharedString(std::to_string(static_cast<int>(v))); };
        const auto& v = app.ui->global<TipView>();
        v.set_power(text(s.power));
        v.set_healing(text(s.healing));
        v.set_condition(text(s.condition));
    }
    void when_there(const Stop& s, std::string file) {
        const auto start = Clock::now();
        wait_until([this, &s] {
            const Card& c = app.tooltip->card();
            return c.state() == Card::State::Error || (c.state() == Card::State::Ready && c.tip().type == s.type && c.tip().id == s.id);
        }, [this, start, file] {
            log << "== " << file << ", there after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n"
                << app.tooltip->card().text();
            shoot([this] { return app.top; }, file);
        });
    }

    void theme(bool light) {
        castlemist::ui::apply_theme(light ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);   // of this run only: nothing is saved
        next();
    }
    void tree(const Stop& s) {
        const cm::ContentTreeState* state = app.content_tree->state();
        const auto* store = state ? state->store.get() : nullptr;
        for (uint32_t i = 0; store && i < store->size(); ++i) {
            if (store->type(i) != s.type || store->data_id(i) != s.id) continue;
            choose(s);
            put_numbers(s);
            app.content_tree->show_object(store->id(i));
            return when_there(s, std::string("tree-") + s.file + ".png");
        }
        log << s.file << ": not in this archive\n";
        next();
    }
    void content(const Stop& s, bool light) {
        const bool first = app.view_kind != 65;
        if (first) {
            cm::set_content_tree_view(false);
            app.open_base(cm::content_root_base());
        }
        wait_until([this, first] { return app.view_kind == 65 && app.content->db() && app.content->db()->complete && (!first || app.content->settled()); }, [this, &s, light] {
            const cm::ContentDb& db = *app.content->db();
            for (size_t p = 0; p < db.packs.size(); ++p)
                if (db.packs[p])
                    for (const auto& o : db.packs[p]->objects)
                        if (o.type == s.type && o.data_id == s.id) {
                            choose(s);
                            put_numbers(s);
                            app.content->go_to({static_cast<int>(p), o.begin});
                            return when_there(s, std::string(s.file) + (light ? "-light.png" : "-dark.png"));
                        }
            log << s.file << ": not in Game content\n";
            next();
        }, 120000);
    }
    void links() {
        place_chat_links_window(40, 40, 1280, 860);
        open_chat_links_window();
        wait_until([] { return chat_links_tool() && chat_links_top() && !chat_links_tool()->busy(); }, [this] { next(); }, 120000);
    }
    void link_stop(const char* link, const char* file) {
        chat_links_search_box(link);
        chat_links_tool()->search(link);
        const auto until = Clock::now() + milliseconds(9000);   // the first one reads the packs
        wait_until([until] { return Clock::now() > until && !chat_links_tool()->busy(); }, [this, file] { shoot([] { return chat_links_top(); }, file); });
    }
};

std::unique_ptr<TooltipTour> g_tour;

} // namespace

void start_tooltip_tour(App& app, const std::string& dir) { g_tour = std::make_unique<TooltipTour>(app, dir); }
void stop_tooltip_tour() { g_tour.reset(); }

} // namespace castlemist::shell
