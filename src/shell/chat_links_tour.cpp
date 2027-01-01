/// @file
/// @brief CASTLEMIST_SHELL_CHAT_LINKS_TOUR=<dir>: the screenshot tour of Tools > All chat
///        links (tool_windows.h).
///
/// Opens the window over the open archive and index, then walks it: every kind, each mark,
/// searches by name, number and link, the item builder, the links without a list, the object tree, the scrolling with
/// every link in the list, and the light theme. Each stop writes a PNG into <dir>;
/// chat-links-tour.txt has the counts and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/theme.h"
#include "castlemist/format/chat_link.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::ChatLinkTool;

double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class ChatLinksTour {
public:
    ChatLinksTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "chat-links-tour.txt");
        namespace chat = castlemist::chat;
        steps = {
            [this] { open(); },
            [this] { counts(); },
            [this] { shoot("everything.png"); },
            [this] { measure(0); },
            [this] { scroll(0); },
            [this] { kind(chat::kSkinLinks, "skins.png"); },
            [this] { kind(chat::kMapPointLinks, "map-points.png"); },
            [this] { kind(chat::kRecipeLinks, "recipes.png"); },
            [this] {
                tool()->pick_kind(-1);
                tool()->pick_mark(static_cast<int>(chat::LinkMark::Test));
                settled([this] { pick("tests.png", 0); });
            },
            [this] {
                tool()->pick_mark(-1);
                search("dreamer", [this] { pick("search-name.png", 0); });
            },
            [this] { search("23029", [this] { pick("search-id.png", 0); }); },
            // Zojja's Claymore with a skin, a sigil and another: the wiki's own sample.
            [this] { search("[&AgGqtgDgfQ4AAP9fAAAnYAAA]", [this] { shoot("item-builder.png"); }); },
            [this] { search("[&AdsnAAA=]", [this] { shoot("coins.png"); }); },
            [this] { search("[&AwcBAAA=]", [this] { shoot("npc-text.png"); }); },
            [this] { search("[&DAYAAAAmAAAA]", [this] { shoot("wvw-objective.png"); }); },
            [this] { other(ranger_build(), "build.png", 14); },
            [this] { other(revenant_build(), "build-revenant.png", 1); },
            [this] { other(wardrobe_look(), "wardrobe.png", 5); },
            [this] { other(kTravel, "travel.png", 6); },
            [this] { small("item-small.png", kItem, -1); },
            [this] { small("build-small.png", ranger_build(), 14); },
            [this] { small("wardrobe-small.png", wardrobe_look(), 5); },
            [this] { small("travel-small.png", kTravel, 6); },
            [this] {
                place_chat_links_window(kLeft, kTop, 1280, 760);
                next();
            },
            [this] { search("[&AgGqtgAA]", [this] { object(); }); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                tool()->pick_kind(chat::kItemLinks);
                tool()->pick_mark(static_cast<int>(chat::LinkMark::Used));
                search("claymore", [this] { pick("light.png", 0); });
            },
            [this] { search(kItem, [this] { shoot("item-light.png"); }); },
            [this] { other(ranger_build(), "build-light.png", 14); },
            [this] { other(wardrobe_look(), "wardrobe-light.png", 5); },
            [this] { other(kTravel, "travel-light.png", 6); },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;

    static Tool* tool() { return chat_links_tool(); }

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
    void settled(std::function<void()> then) {
        wait_until([] { return !tool()->busy(); }, std::move(then));
    }
    static void paint() { RedrawWindow(chat_links_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW); }

    // The wiki's samples: an item with a skin and two sigils, and a travel template. A ranger's and a
    // revenant's build and a wardrobe template put together here from numbers the web API has.
    static constexpr const char* kItem = "[&AgGqtgDgfQ4AAP9fAAAnYAAA]";
    static constexpr const char* kTravel =
        "[&EH4AHQAdAPMETQECAAEAAQABAAEAYQA/BrsBpwY5BYEASwBDANwBVQaYAHsBZACFALwChwHcAS4GPQY7BhgDPwaUBlgCmwYlARkAaQYuBl0G5gI/BkoFSgVtBhEDPwZjAmAF9wSaAXgBAQABAAEAjQEYAAEAAQABAP8P]";
    static std::string ranger_build() {
        castlemist::chat::BuildLink b;
        b.profession = castlemist::chat::BuildLink::kRanger;
        b.specs = {{{8, {1, 2, 3}}, {30, {2, 1, 3}}, {55, {1, 1, 2}}}};
        b.skills = {120, 120, 154, 154, 182, 191, 194, 190, 192, 237};
        b.own = {59, 33, 21, 40};
        b.weapons = {50, 35, 5};
        return castlemist::chat::encode_build(b);
    }
    static std::string revenant_build() {
        castlemist::chat::BuildLink b;
        b.profession = castlemist::chat::BuildLink::kRevenant;
        b.specs = {{{3, {1, 2, 3}}, {15, {2, 1, 3}}, {52, {1, 1, 2}}}};
        b.skills = {4572, 4572, 4614, 4614, 4651, 4651, 4564, 4564, 4554, 4554};
        b.own = {1, 2, 3, 4};
        for (size_t i = 0; i < 6; ++i) b.set_inactive(i, std::array<uint16_t, 3>{4614, 4651, 4564}[i % 3]);
        b.weapons = {90, 89};
        return castlemist::chat::encode_build(b);
    }
    static std::string wardrobe_look() {
        castlemist::chat::LookLink l;
        l.header = castlemist::chat::kWardrobeLink;
        l.slots = {{0, {}}, {2351, {}}, {188, {2, 7, 6, 1}}, {198, {2, 7, 1, 1}}, {204, {2, 6, 1, 1}}, {214, {2, 7, 1, 1}}, {187, {2, 7, 6, 1}},
                   {195, {2, 7, 1, 1}}, {0, {}}, {4666, {}}, {4664, {}}, {4684, {}}, {4675, {}}, {4676, {}}, {0, {}}};
        for (auto& s : l.slots)
            for (uint16_t& dye : s.dyes) dye = std::max<uint16_t>(dye, castlemist::chat::LookLink::kNoDye);
        l.shown = 0x7fff & ~(1u << 5);   // all but the helm
        return castlemist::chat::encode_look(l);
    }

    // A link without a list, once its names and pictures are there, with one line picked.
    void other(const std::string& link, const char* file, int part) {
        search(link, [this, file, part] {
            tool()->pick_part(part);
            const auto until = Clock::now() + milliseconds(3000);
            wait_until([until] {
                paint();
                return Clock::now() > until;
            }, [this, file] {
                for (size_t i = 0; i < tool()->part_count(); ++i) {
                    const Tool::Part p = tool()->part(i);
                    log << "    " << p.label << ": " << p.value << (p.key ? " [picture]" : "");
                    for (const auto& d : p.dyes) log << " | " << d.name;
                    log << "\n";
                }
                shoot(file);
            });
        });
    }
    // The same in the smallest window.
    void small(const char* file, const std::string& link, int part) {
        place_chat_links_window(kLeft, kTop, 1060, 520);
        if (part < 0) return search(link, [this, file] { shoot(file); });
        other(link, file, part);
    }

    static constexpr int kLeft = 40, kTop = 40;   // on the main screen
    // See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void see_through(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_chat_links_window(right - 12, 40, 1280, 760);
        const auto started = Clock::now();
        open_chat_links_window();
        log << "the opener took " << since(started) << " ms of the window's thread\n";
        wait_until([] { return tool() && chat_links_top() && !tool()->busy(); }, [this, started] {
            const Tool::Times& t = tool()->times();
            log << "window with its links after " << since(started) << " ms (read " << t.read << ", names " << t.name << ", list " << t.list << ")\n"
                << tool()->status() << "\n";
            see_through(chat_links_top());
            place_chat_links_window(kLeft, kTop, 1280, 760);
            // The pictures and the maps' names come from the content map, a while later the first time.
            const auto until = Clock::now() + milliseconds(12000);
            wait_until([until] { return Clock::now() > until && !tool()->busy(); }, [this] { next(); }, 90000);
        }, 120000);
    }

    // What each kind has under each mark.
    void counts(int kind = -1) {
        if (kind == static_cast<int>(castlemist::chat::kLinkKinds)) {
            tool()->pick_kind(-1);
            return settled([this] { next(); });
        }
        tool()->pick_kind(kind);
        settled([this, kind] {
            log << "  " << tool()->kinds()[static_cast<size_t>(kind + 1)].label << ":";
            for (const Tool::Mark& m : tool()->marks()) log << " " << m.label << " " << m.count << ";";
            log << "\n";
            counts(kind + 1);
        });
    }

    // Each order and some searches over every link, three times.
    void measure(int run) {
        static const char* const names[] = {"sort Name", "sort Used by", "sort ID", "search oak", "search 12", "search sword of"};
        constexpr int count = static_cast<int>(std::size(names));
        if (run >= 3 * count) {
            tool()->search("");
            if (tool()->column() != cm::LinkColumn::Id || !tool()->ascending()) tool()->sort_by(cm::LinkColumn::Id);
            return settled([this] {
                if (!tool()->ascending()) tool()->sort_by(cm::LinkColumn::Id);
                settled([this] { next(); });
            });
        }
        const int what = run % count;
        tool()->search(what < 3 ? "" : what == 3 ? "oak" : what == 4 ? "12" : "sword of");
        if (what < 3) tool()->sort_by(what == 0 ? cm::LinkColumn::Name : what == 1 ? cm::LinkColumn::Users : cm::LinkColumn::Id);
        settled([this, run, what] {
            log << "  " << names[what] << ": " << tool()->times().list << " ms, " << tool()->row_count() << " rows\n";
            measure(run + 1);
        });
    }

    // Every link in the list: a few rows a frame, then a page a frame, then jumps from end to end.
    // To compare: the window painted without scrolling, and the main window's list a page a frame.
    // A frame's time is from one step to the next, with all the painting in between.
    std::vector<double> frames;
    Clock::time_point stepped;
    void scroll(int step) {
        constexpr int kSteps = 1000;
        if (step == 0) {
            frames.clear();
            stepped = Clock::now();
            tool()->pick(-1);
        }
        if (step == kSteps) {
            const auto part = [this](int from, const char* what) {
                std::vector<double> f(frames.begin() + from, frames.begin() + from + 200);
                std::ranges::sort(f);
                log << "  scrolling " << what << ": a frame takes " << f[100] << " ms, 95 % under " << f[190] << ", the longest " << f.back() << "\n";
            };
            log << tool()->row_count() << " rows\n";
            part(0, "3 rows a frame");
            part(200, "a page a frame");
            part(400, "to far places");
            part(600, "not at all, only painting");
            part(800, "the main list, a page a frame");
            chat_links_search_box("");
            app.ui->set_list_scroll_y(0);
            const size_t last = tool()->row_count() - 1;
            scroll_chat_links(last - 20);
            return shoot("scrolled.png", [] { scroll_chat_links(0); });
        }
        const size_t rows = tool()->row_count();
        const auto i = static_cast<size_t>(step);
        const size_t row = step < 200 ? 1000 + i * 3 : step < 400 || step >= 800 ? 50000 + (i % 200) * 20 : (i * 7919 * 31) % (rows - 30);
        if (step < 600) {
            scroll_chat_links(row);
        } else if (step < 800) {
            chat_links_search_box(std::to_string(step));
        } else {
            app.ui->set_list_scroll_y(-26.0f * static_cast<float>(row));
            RedrawWindow(app.top, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
        paint();
        timer.start(slint::TimerMode::SingleShot, milliseconds(1), [this, step] {
            frames.push_back(since(stepped));
            stepped = Clock::now();
            scroll(step + 1);
        });
    }

    void search(const std::string& text, std::function<void()> then) {
        chat_links_search_box(text);
        tool()->search(text);
        settled([this, text, then] {
            log << "search \"" << text << "\": " << tool()->status() << (tool()->row_count() ? "" : " | " + tool()->empty_text()) << "\n";
            then();
        });
    }
    void kind(int kind, const char* file) {
        tool()->pick_kind(kind);
        tool()->pick_mark(static_cast<int>(castlemist::chat::LinkMark::Used));
        settled([this, file] { pick(file, static_cast<int>(std::min<size_t>(3, tool()->row_count()))); });
    }
    void pick(const char* file, int row) {
        tool()->pick(row);
        wait_until([] { return tool()->picked().state != Tool::PictureState::Loading; }, [this, file] { shoot(file); });
    }

    // The picked object in the main window's tree.
    void object() {
        see_through(app.top);
        SetWindowPos(app.top, HWND_BOTTOM, kLeft, kTop, 1456, 939, SWP_NOACTIVATE);
        tool()->open_object();
        const auto until = Clock::now() + milliseconds(9000);
        wait_until([this, until] {
            RedrawWindow(app.top, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this] {
            const bool ok = save_window_png(app.top, (dir / "object-tree.png").string(), {});
            log << "object tree of " << tool()->picked().title << (ok ? "" : " (picture FAILED)") << "\n";
            next();
        });
    }

    void shoot(const char* file, std::function<void()> after = {}) {
        const auto until = Clock::now() + milliseconds(2500);
        wait_until([until] {
            paint();   // under other windows it is not asked to paint by itself
            return Clock::now() > until;
        }, [this, file, after] {
            const Tool::Picked& p = tool()->picked();
            const bool ok = save_window_png(chat_links_top(), (dir / file).string(), {});
            log << file << (ok ? "" : " FAILED") << " | " << tool()->status() << " | " << p.title << " | " << p.line << " | " << p.about << " | " << p.link
                << " | " << p.parts << p.wrong << " | " << p.meaning << (p.can_model ? " | model" : "") << (p.can_picture ? " | icon" : "")
                << (p.can_map ? " | map" : "") << "\n";
            if (after) after();
            next();
        });
    }
};

std::unique_ptr<ChatLinksTour> g_tour;

} // namespace

void start_chat_links_tour(App& app, const std::string& dir) { g_tour = std::make_unique<ChatLinksTour>(app, dir); }
void stop_chat_links_tour() { g_tour.reset(); }

} // namespace castlemist::shell
