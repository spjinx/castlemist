/// @file
/// @brief CASTLEMIST_SHELL_STARS_TOUR=<dir>: the screenshot tour of the stars in the list windows, of a
///        chat link in the main search field and of the Wiki button of a map file (tool_windows.h).
///
/// It opens every list window, stars a thing there, opens each again out of the Favorites window and
/// checks that it is the one picked. It runs only with a favorites file of its own: CASTLEMIST_KEY_DIR
/// must point to a scratch folder. Each stop writes PNGs into <dir>, at the usual and at the smallest
/// size of the window; stars-tour.txt says what was picked.

#include "tool_windows.h"

#include "open_thing.h"
#include "search_link.h"
#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/shell_achievements.h"
#include "castlemist/ui/shell_armor.h"
#include "castlemist/ui/shell_books.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_favorites.h"
#include "castlemist/ui/shell_gem_store.h"
#include "castlemist/ui/shell_music.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_recipes.h"
#include "castlemist/ui/shell_skills.h"
#include "castlemist/ui/shell_spoken.h"
#include "castlemist/ui/shell_stories.h"
#include "castlemist/ui/shell_talks.h"
#include "castlemist/ui/shell_transformations.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using castlemist::character::kFavoritesList;
using Thing = std::optional<cm::FavoriteThing>;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

/// A list window: how it opens, when its list is there, what to pick and what is picked.
struct Window {
    const char* name;
    void (*open)();
    HWND (*top)();
    std::function<bool()> ready;
    std::function<void()> pick;
    std::function<Thing()> picked;
    int least_width, least_height;   // as its .slint file says
};

App* g_app_of_tour = nullptr;

const std::vector<Window>& windows() {
    static const std::vector<Window> all = {
        {"gem-store", open_gem_store_window, gem_store_top, [] { return gem_store_tool() && !gem_store_tool()->busy() && gem_store_tool()->row_count(); },
         [] { gem_store_tool()->pick(4); }, [] { return gem_store_tool()->picked_thing(); }, 1000, 560},
        {"armor-sets", [] { open_armor_window(g_app_of_tour->top); }, armor_top, [] { return armor_tool() && armor_tool()->set_count() > 0; },
         [] { armor_tool()->select_set(3, true); }, [] { return armor_tool()->picked_thing(); }, 1080, 640},
        {"npcs", [] { open_npc_window(g_app_of_tour->top); }, npc_top,
         [] { return npc_tool() && !npc_tool()->busy() && !npc_tool()->reading() && npc_tool()->npc_count() > 0; },
         [] {
             npc_tool()->set_filter("moa");
             npc_tool()->select_npc(0, true);
         },
         [] { return npc_tool()->picked_thing(); }, 960, 560},
        {"achievements", open_achievements_window, achievements_top, [] { return achievement_tool() && !achievement_tool()->busy() && achievement_tool()->row_count(); },
         [] { achievement_tool()->pick(2); }, [] { return achievement_tool()->picked_thing(); }, 1000, 560},
        {"books", open_books_window, books_top, [] { return book_tool() && !book_tool()->busy() && book_tool()->row_count(); },
         [] { book_tool()->pick(12); }, [] { return book_tool()->picked_thing(); }, 820, 560},
        {"dialogs", open_talks_window, talks_top, [] { return talk_tool() && !talk_tool()->busy() && talk_tool()->row_count(); },
         [] { talk_tool()->pick(3); }, [] { return talk_tool()->picked_thing(); }, 900, 480},
        {"recipes", open_recipes_window, recipes_top, [] { return recipe_tool() && !recipe_tool()->busy() && recipe_tool()->row_count(); },
         [] { recipe_tool()->pick(5); }, [] { return recipe_tool()->picked_thing(); }, 1040, 560},
        {"stories", open_stories_window, stories_top, [] { return story_tool() && !story_tool()->busy() && story_tool()->row_count(); },
         [] { story_tool()->pick(3); }, [] { return story_tool()->picked_thing(); }, 1120, 560},
        {"transformations", open_transformations_window, transformations_top,
         [] { return transformation_tool() && transformation_tool()->named() && transformation_tool()->row_count(); },
         [] { transformation_tool()->pick(3); }, [] { return transformation_tool()->picked_thing(); }, 1000, 600},
        {"skill-preview", open_skill_preview_window, skill_preview_top, [] { return skill_preview_tool() && !skill_preview_tool()->reading() && skill_preview_tool()->row_count(); },
         [] { skill_preview_tool()->pick(2); }, [] { return skill_preview_tool()->picked_thing(); }, 1100, 480},
        {"chat-links", open_chat_links_window, chat_links_top, [] { return chat_links_tool() && !chat_links_tool()->busy() && chat_links_tool()->row_count(); },
         [] { chat_links_tool()->pick(6); }, [] { return chat_links_tool()->picked_thing(); }, 1060, 520},
        {"music", open_music_window, music_top, [] { return music_tool() && !music_tool()->busy() && music_tool()->piece_count(); },
         [] { music_tool()->pick(4); }, [] { return music_tool()->picked_thing(); }, 900, 460},
        {"spoken-lines", open_spoken_window, spoken_top, [] { return spoken_tool() && spoken_tool()->count() > 0; },
         [] { spoken_tool()->pick(5); }, [] { return spoken_tool()->picked_thing(); }, 960, 480},
    };
    return all;
}

class StarsTour {
public:
    StarsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        g_app_of_tour = &app;
        mute_books_window();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "stars-tour.txt");
        const char* own = std::getenv("CASTLEMIST_KEY_DIR");
        if (!own || !*own) {
            log << "CASTLEMIST_KEY_DIR is not set: this tour does not touch your own favorites\n";
        } else {
            steps.push_back([this] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark), next(); });   // of this run only
            for (const Window& w : windows()) steps.push_back([this, &w] { star(w); });
            // The tips of the switches, at the usual size again.
            steps.push_back([this] {
                shoot(books_top(), "books-tip.png", {}, [] { point_at_books_window(1130, 700 - 117); });
            });
            steps.push_back([this] {
                shoot(recipes_top(), "recipes-tip.png", {}, [] { point_at_recipes_window(28, 700 - 80); });
            });
            steps.push_back([this] { open_again(0); });
            steps.push_back([this] { favorites_window("favorites.png"); });
            steps.push_back([this] { link("link.png", castlemist::chat::encode_id(castlemist::chat::link_kinds()[castlemist::chat::kRecipeLinks].header, 6074), 1280); });
            steps.push_back([this] { link("link-small.png", castlemist::chat::encode_id(castlemist::chat::link_kinds()[castlemist::chat::kItemLinks].header, 19684), 0); });
            steps.push_back([this] { link("link-coins.png", "[&AQAAAAA=]", 0); });
            steps.push_back([this] { enter(); });
            steps.push_back([this] { map_file(); });
            steps.push_back([this] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light), next(); });
            steps.push_back([this] { favorites_window("favorites-light.png"); });
            steps.push_back([this] { link("link-light.png", castlemist::chat::encode_id(0x06, 5491), 1280); });
            steps.push_back([this] {
                ShowWindow(recipes_top(), SW_SHOWNA);
                shoot(recipes_top(), "recipes-light.png");
            });
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    std::vector<std::string> keys;   // by window

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 10) {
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
    void shoot(HWND w, const std::string& file, std::function<void()> then = {}, std::function<void()> also = {}) {
        const auto until = Clock::now() + milliseconds(1500);
        wait_until([until, w, also] {
            if (also) also();
            // What lies under another window is not drawn.
            SetWindowPos(w, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file, w, then] {
            if (!save_window_png(w, (dir / file).string(), {})) log << file << " FAILED\n";
            if (then) then();
            else next();
        }, 60000, 20);
    }
    /// To this size inside, in the units of the .slint files, at the corner of the screen.
    static void size(HWND w, int width, int height) {
        RECT all{}, in{};
        GetWindowRect(w, &all);
        GetClientRect(w, &in);
        const int dpi = static_cast<int>(GetDpiForWindow(w));
        SetWindowPos(w, HWND_TOP, 0, 0, MulDiv(width, dpi, 96) + (all.right - all.left) - in.right, MulDiv(height, dpi, 96) + (all.bottom - all.top) - in.bottom, SWP_NOACTIVATE);
    }

    void star(const Window& w) {
        const auto t = Clock::now();
        w.open();
        wait_until([&w] { return w.top() && w.ready(); }, [this, &w, t] {
            log << w.name << ": list after " << ms_since(t) << " ms\n";
            w.pick();
            const Thing thing = w.picked();
            log << "  " << (thing ? thing->key() + " \"" + thing->name + "\", picture " + std::to_string(thing->picture) : "NOTHING PICKED") << "\n";
            std::string error;
            if (thing && !cm::favorites().change([&](cm::FavoritesStore& s, std::string& e) { return s.put(kFavoritesList, *thing, e); }, error)) log << "  NOT KEPT: " << error << "\n";
            keys.push_back(thing ? thing->key() : std::string());
            const std::string file = w.name;
            shoot(w.top(), file + ".png", [this, &w, file] {
                size(w.top(), w.least_width, w.least_height);
                shoot(w.top(), file + "-small.png", [this, &w] {
                    size(w.top(), 1200, 700);
                    next();
                });
            });
        }, 300000);
    }

    /// Everything starred, opened as the Favorites window does it, after another one was picked.
    void open_again(size_t i) {
        if (i == windows().size()) return next();
        const Window& w = windows()[i];
        const auto* thing = cm::favorites().store().thing(keys[i]);
        if (!thing) {
            log << w.name << ": NOT IN THE STORE\n";
            return open_again(i + 1);
        }
        std::string why;
        if (!open_thing(app, *thing, 0, why)) log << w.name << ": DOES NOT OPEN: " << why << "\n";
        wait_until([&w, key = keys[i]] {
            const Thing now = w.picked();
            return now && now->key() == key;
        }, [this, &w, i] {
            const Thing now = w.picked();
            log << w.name << ": " << (now && now->key() == keys[i] ? "opens again" : "IS NOT THE ONE PICKED") << "\n";
            open_again(i + 1);
        }, 20000);
    }

    void favorites_window(const std::string& file) {
        open_favorites_window();
        wait_until([] { return favorites_tool() && favorites_top(); }, [this, file] {
            ShowWindow(favorites_top(), SW_SHOWNA);
            favorites_tool()->pick_list(kFavoritesList);
            const auto until = Clock::now() + milliseconds(4000);
            wait_until([until] { return Clock::now() > until; }, [this, file] {
                for (size_t i = 0; i < favorites_tool()->row_count(); ++i) log << "  " << favorites_tool()->row(i).name << " - " << favorites_tool()->row(i).about << "\n";
                size(favorites_top(), 1000, 700);
                shoot(favorites_top(), file);
            });
        });
    }

    /// The windows it opened lie over the main window always, and hide it.
    void only_main() {
        for (const Window& w : windows())
            if (w.top()) ShowWindow(w.top(), SW_HIDE);
        if (favorites_top()) ShowWindow(favorites_top(), SW_HIDE);
    }

    void link(const std::string& file, const std::string& typed, int width) {
        only_main();
        size(app.top, width ? width : 1000, width ? 700 : 560);   // or its smallest
        app.ui->set_search_text(slint::SharedString(std::string_view(typed)));
        const auto t = Clock::now();
        app.search_link->on_search(typed);
        wait_until([this, t] { return ms_since(t) > 6000 || std::string_view(app.ui->global<LinkHint>().get_text()).find("\xC2\xB7") != std::string_view::npos; }, [this, file] {
            log << file << ": " << std::string_view(app.ui->global<LinkHint>().get_text()) << "\n";
            shoot(app.top, file);
        });
    }
    /// Enter opens the link that stands there.
    void enter() {
        app.search_link->on_search(castlemist::chat::encode_id(castlemist::chat::link_kinds()[castlemist::chat::kRecipeLinks].header, 6074));
        app.ui->global<LinkHint>().invoke_enter();
        wait_until([] { return recipe_tool()->picked_thing() && recipe_tool()->picked_thing()->id == 6074; }, [this] {
            log << "Enter opens " << recipe_tool()->picked().title << "\n";
            app.search_link->on_search("");
            app.ui->set_search_text("");
            next();
        }, 10000);
    }

    /// A map file with a name, at the smallest size of the main window too.
    void map_file() {
        const auto& c = *app.cat;
        uint32_t base = 0;
        for (uint32_t r = 0; r < c.rows() && !base; ++r)
            if (c.kind_of_row(r) == cm::Kind::Map && cm::row_name(c.base_id[r], false).text.starts_with("Queensdale")) base = c.base_id[r];
        log << "map base " << base << "\n";
        if (!base) return next();
        only_main();
        size(app.top, 1240, 700);
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base; }, [this] {
            const auto until = Clock::now() + milliseconds(5000);   // the wiki is asked
            wait_until([until] { return Clock::now() > until; }, [this] {
                shoot(app.top, "map-wiki.png", [this] {
                    size(app.top, 1000, 560);
                    shoot(app.top, "map-wiki-small.png");
                });
            });
        });
    }
};

std::unique_ptr<StarsTour> g_tour;

} // namespace

void start_stars_tour(App& app, const std::string& dir) { g_tour = std::make_unique<StarsTour>(app, dir); }
void stop_stars_tour() { g_tour.reset(); }

} // namespace castlemist::shell
