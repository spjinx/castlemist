/// @file
/// @brief The web browser viewers' screenshot tour (shell_web.h, make_web_tour).
///
/// CASTLEMIST_SHELL_TOUR_WEB=<dir>: once the archive and its index are open, opens the
/// archive's ICU data and picks en.res; opens the resource pack that holds a font and
/// picks a PNG, a script and the font; opens a V8 snapshot and a Flash movie. Writes a
/// PNG of each view into <dir> with tour.txt (what was opened and what the viewer
/// showed), and closes the application. Driven from timers, as the other tours, never
/// by blocking the event loop.

#include "shell_web.h"

#include "shell_app.h"
#include "shell_pane_viewers.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

class WebTour {
public:
    WebTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        fit_on_screen();
        // The card as wide as the window lets it be, as the reference shots show it.
        inspector_was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        build();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows, indexed "
                           << (app.cat && app.cat->indexed ? "yes" : "NO") << "\n";
                       next();
                   },
                   120000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;
    std::vector<uint32_t> paks;   ///< the resource packs, largest first
    size_t pak_at = 0;
    bool inspector_was = true;

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1440, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(900, static_cast<int>(work.bottom - work.top) - 40);
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "window " << w << " x " << h << ", renderer " << (app.gpu ? "GPU" : "software") << "\n";
    }
    void next() {
        if (at >= steps.size()) {
            log << "done\n";
            log.flush();
            app.ui->set_inspector_open(inspector_was);
            cm::request_close();
            return;
        }
        auto& s = steps[at++];
        s([this] { wait_ms(50, [this] { next(); }); });
    }
    void wait_ms(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(40), *poll);
        };
        (*poll)();
    }
    bool quiet() const { return app.web->settled() && (!app.pane_viewers || app.pane_viewers->settled()); }
    void wait_settled(std::function<void()> then, int budget_ms = 120000) {
        const auto start = Clock::now();
        wait_until([this] { return quiet(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                if (!quiet()) return wait_settled(then);
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        }, budget_ms);
    }
    void shot(const char* name, std::function<void()> then) {
        wait_ms(700, [this, name, then] {
            const bool ok = save_window_png(app.top, (dir / name).string(), {});
            log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
            log.flush();
            then();
        });
    }
    /// The entries of @p kind, largest first.
    std::vector<uint32_t> all_of(cm::Kind kind) {
        std::vector<std::pair<uint64_t, uint32_t>> found;
        if (app.cat)
            for (uint32_t r = 0; r < app.cat->rows(); ++r)
                if (app.cat->kind_of_row(r) == kind) found.emplace_back(app.cat->size[r], app.cat->base_id[r]);
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<uint32_t> out;
        for (const auto& f : found) out.push_back(f.second);
        return out;
    }
    void open(uint32_t base, std::function<void()> then) {
        if (!base) {
            log << "  no entry to open\n";
            return then();
        }
        const auto asked = Clock::now();
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base; }, [this, then, asked] {
            log << "  entry applied after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                << " ms, viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
            wait_settled(then);
        });
    }
    void report_doc() {
        const WebView& v = app.ui->global<WebView>();
        log << "  kind " << v.get_kind() << ", \"" << str(v.get_title()) << "\" [" << str(v.get_tag()) << "]\n";
        if (!str(v.get_error()).empty()) log << "  ERROR \"" << str(v.get_error()) << "\"\n";
        log << "  summary: " << str(v.get_summary()) << "\n";
        if (!str(v.get_detail()).empty()) log << "  detail: " << str(v.get_detail()) << "\n";
        if (!str(v.get_count_label()).empty()) log << "  list: " << str(v.get_count_label()) << "\n";
        const auto chips = v.get_chips();
        for (size_t i = 0; i < chips->row_count(); ++i) {
            const WebChipItem c = *chips->row_data(i);
            log << "    chip " << str(c.label) << " (" << str(c.count) << ")\n";
        }
        const auto facts = v.get_facts();
        for (size_t i = 0; i < facts->row_count(); ++i) {
            const WebFactItem f = *facts->row_data(i);
            log << "    " << str(f.label) << ": " << str(f.value) << (f.unproven ? "  [UNPROVEN]" : "") << "\n";
        }
        const auto sections = v.get_sections();
        for (size_t i = 0; i < sections->row_count(); ++i) {
            const WebSectionItem s = *sections->row_data(i);
            log << "    section " << str(s.name) << " at " << str(s.offset) << ", " << str(s.size) << "\n";
        }
        if (!str(v.get_explain()).empty()) log << "  explain: " << str(v.get_explain()) << "\n";
    }
    void report_item() {
        const WebView& v = app.ui->global<WebView>();
        log << "  item \"" << str(v.get_item_title()) << "\" " << str(v.get_item_facts()) << ", view " << v.get_view();
        if (!str(v.get_item_message()).empty()) log << ", message \"" << str(v.get_item_message()) << "\"";
        log << "\n";
    }
    /// Picks the first row @p pred takes, reports it and shoots it.
    void pick_and_shoot(const char* what, std::function<bool(const cm::WebRow&)> pred, const char* name, std::function<void()> done) {
        const int row = app.web->find_row(pred);
        log << what << ": row " << row << "\n";
        if (row < 0) return done();
        app.web->show_row(row);
        wait_ms(100, [this, name, done] {
            wait_settled([this, name, done] {
                report_item();
                shot(name, done);
            });
        });
    }
    static bool kind_is(const cm::WebRow& r, const char* k) { return r.kind == k; }

    void build() {
        // ---- 1. ICU data, en.res ----
        steps.push_back([this](auto done) {
            const auto icu = all_of(cm::Kind::Icu);
            log << "ICU data " << (icu.empty() ? 0 : icu.front()) << " (" << icu.size() << " in the archive)\n";
            open(icu.empty() ? 0 : icu.front(), done);
        });
        steps.push_back([this](auto done) {
            report_doc();
            pick_and_shoot("en.res", [](const cm::WebRow& r) { return r.name == "en.res"; }, "01-icu.png", done);
        });
        steps.push_back([this](auto done) {
            app.web->select_chip(1);
            app.web->set_filter("pool");
            wait_settled([this, done] {
                log << "chip 1 and filter \"pool\": " << app.web->row_count() << " rows\n";
                app.web->set_filter("");
                app.web->select_chip(0);
                wait_settled([this, done] {
                    pick_and_shoot("a break iterator (binary)", [](const cm::WebRow& r) {
                        return r.name.rfind("brkitr/", 0) == 0 && r.name.find(".brk") != std::string::npos;
                    }, "01b-icu-binary.png", done);
                });
            });
        });

        // ---- 2. the resource pack holding a font: a PNG, a script, the font, a hex view ----
        steps.push_back([this](auto done) {
            paks = all_of(cm::Kind::Pak);
            log << paks.size() << " resource packs\n";
            done();
        });
        auto open_pak = [this](auto done) {
            // The packs from the largest down, until one holds a font (the tour's case).
            auto again = std::make_shared<std::function<void()>>();
            *again = [this, done, again] {
                if (pak_at >= paks.size()) return done();
                const uint32_t base = paks[pak_at++];
                log << "resource pack " << base << "\n";
                open(base, [this, done, again] {
                    const bool font = app.web->find_row([](const cm::WebRow& r) { return r.kind == "font"; }) >= 0;
                    if (font || pak_at >= paks.size()) {
                        report_doc();
                        return done();
                    }
                    log << "  no font; the next pack\n";
                    (*again)();
                });
            };
            (*again)();
        };
        steps.push_back(open_pak);
        steps.push_back([this](auto done) {
            // Resource 12168, as the reference shot; else the first PNG.
            const bool has = app.web->find_row([](const cm::WebRow& r) { return r.name == "12168" && kind_is(r, "png"); }) >= 0;
            pick_and_shoot("a png", [has](const cm::WebRow& r) { return has ? r.name == "12168" : kind_is(r, "png"); }, "02-pak-image.png", done);
        });
        steps.push_back([this](auto done) {
            pick_and_shoot("a script", [](const cm::WebRow& r) { return kind_is(r, "javascript") && r.note.find("brotli") != std::string::npos; },
                           "02b-pak-script.png", done);
        });
        steps.push_back([this](auto done) { pick_and_shoot("a font", [](const cm::WebRow& r) { return kind_is(r, "font"); }, "02c-pak-font.png", done); });
        steps.push_back([this](auto done) {
            pick_and_shoot("a binary", [](const cm::WebRow& r) { return kind_is(r, "binary"); }, "02d-pak-binary.png", done);
        });
        steps.push_back([this](auto done) {
            // The id filter: a prefix of digits.
            app.web->set_filter("121");
            wait_settled([this, done] {
                log << "filter \"121\": " << app.web->row_count() << " rows, list " <<
                    str(app.ui->global<WebView>().get_count_label()) << "\n";
                app.web->set_filter("");
                wait_settled(done);
            });
        });

        // ---- 3. a V8 snapshot ----
        steps.push_back([this](auto done) {
            const auto v8 = all_of(cm::Kind::V8);
            log << "V8 snapshot " << (v8.empty() ? 0 : v8.front()) << " (" << v8.size() << " in the archive)\n";
            open(v8.empty() ? 0 : v8.front(), [this, done] {
                report_doc();
                shot("03-v8.png", done);
            });
        });

        // ---- 4. a Flash movie ----
        steps.push_back([this](auto done) {
            const auto swf = all_of(cm::Kind::Flash);
            log << "Flash movie " << (swf.empty() ? 0 : swf.back()) << " (" << swf.size() << " in the archive)\n";
            open(swf.empty() ? 0 : swf.back(), [this, done] {
                report_doc();
                shot("04-flash.png", done);
            });
        });
    }
};

} // namespace

std::shared_ptr<void> make_web_tour(App& app, const std::string& dir) { return std::make_shared<WebTour>(app, dir); }

} // namespace castlemist::shell
