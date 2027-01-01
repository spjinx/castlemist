/// @file
/// @brief CASTLEMIST_SHELL_BOOKS_TOUR=<dir>: the screenshot tour of Tools > Books (tool_windows.h).
///
/// Opens the window over the open archive, turns pages, searches a title, a word inside a book and
/// the link of an item, in dark and light. Each stop writes a PNG into <dir>; books-tour.txt has the
/// counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_books.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::BookTool;

// Slint's characters for the arrow keys, U+F700 on.
constexpr const char *kUp = "\xEF\x9C\x80", *kDown = "\xEF\x9C\x81", *kLeft = "\xEF\x9C\x82", *kRight = "\xEF\x9C\x83";

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class BooksTour {
public:
    BooksTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "books-tour.txt");
        steps = {
            [this] {
                mute_books_window();
                open();
            },
            [this] {
                wait_until([] { return tool()->row_count() > 0; }, [this] {
                    log << "the list after " << ms_since(opened) << " ms (reading took " << tool()->read_ms() << " ms): " << tool()->status() << "\n";
                    castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);   // of this run only: nothing is saved
                    shoot("first.png");
                });
            },
            [this] {
                wait_until([] { return !tool()->busy(); }, [this] {
                    log << "items after " << ms_since(opened) << " ms: " << tool()->status() << "\n";
                    next();
                });
            },
            [this] { key(kRight, "Right in the empty search box"); },
            [this] { search("research journal", "title.png"); },
            [this] { turn(1, "next-page.png"); },
            [this] { key(kDown, "Down"); },   // the first one leaves the search box
            [this] { key(kUp, "Up"); },
            [this] { key(kRight, "Right"); },
            [this] { key(kRight, "Right"); },
            [this] { key(kLeft, "Left"); },
            [this] { search("the uplift fragment", "picture.png"); },
            [this] { search("deldrimor", "in-the-text.png"); },
            [this] { search("great joko", "item.png"); },
            [this] { search(tool()->picked().link, "pasted.png"); },
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] { search("", nullptr); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
                search("the four djinn", "light.png");
            },
            [this] { turn(3, "light-page-4.png"); },
            [this] {
                place(820, 560);
                shoot("small.png");
            },
            [this] {
                see_through(app.top);
                SetWindowPos(app.top, HWND_BOTTOM, 40, 40, 1440, 900, SWP_NOACTIVATE);
                tool()->open_object();
                const auto until = Clock::now() + milliseconds(12000);
                wait_until([this, until] {
                    RedrawWindow(app.top, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                    return Clock::now() > until;
                }, [this] {
                    if (!save_window_png(app.top, (dir / "object-tree.png").string(), {})) log << "object-tree.png FAILED\n";
                    next();
                }, 60000, 50);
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
    slint::Timer timer;
    Clock::time_point opened;

    static Tool* tool() { return book_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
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

    void place(int w, int h) {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        place_books_window(work.left + 40, work.top + 40, w, h);
    }
    /// And, under every other window, drawn whole there and in nobody's way.
    static void see_through(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
    }
    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_books_window(right - 12, 40, 1100, 820);
        opened = Clock::now();
        open_books_window();
        wait_until([] { return tool() && books_top(); }, [this] {
            see_through(books_top());
            place(1100, 820);
            SetWindowPos(books_top(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void search(const std::string& text, const char* file) {
        const auto t = Clock::now();
        books_search_box(text);
        const Tool::Picked& p = tool()->picked();
        log << "search \"" << text << "\" in " << ms_since(t) << " ms: " << tool()->status() << "; " << p.title << ", " << p.line << ", page "
            << p.page + 1 << ", " << p.achievement << " " << p.item << " " << p.link << "\n";
        if (file) shoot(file);
        else next();
    }
    void turn(int by, const char* file) {
        const auto t = Clock::now();
        tool()->turn(by);
        log << "turned to page " << tool()->picked().page + 1 << " in " << ms_since(t) << " ms\n";
        shoot(file);
    }

    void key(const char* code, const char* name) {
        books_key(code);
        const auto until = Clock::now() + milliseconds(200);
        wait_until([until] { return Clock::now() > until; }, [this, name] {
            log << "key " << name << ": " << tool()->picked().title << ", page " << tool()->picked().page + 1 << "\n";
            next();
        });
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(books_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            if (!save_window_png(books_top(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<BooksTour> g_tour;

} // namespace

void start_books_tour(App& app, const std::string& dir) { g_tour = std::make_unique<BooksTour>(app, dir); }
void stop_books_tour() { g_tour.reset(); }

} // namespace castlemist::shell
