/// @file
/// @brief The shell's screenshot tour (shell_app.h, make_tour).
///
/// CASTLEMIST_SHELL_TOUR=<dir>: once the archive and its index are open, opens a
/// model, a texture and a map entry in the shell, then the shell's Map window on
/// that map (in In-game shading) and its Particle viewer with an effect playing
/// (two frames; shell_tools.h, CASTLEMIST_SHELL_TOUR_FX names the model), writes a
/// PNG of each into <dir> together with tour.txt (what was opened and whether each
/// step happened), and closes the application. Driven step by step from timers, never by blocking the event loop.
///
/// The entries are picked from the catalogue unless named:
/// CASTLEMIST_SHELL_TOUR_MODEL, _TEXTURE and _MAP take a base id each.
///
/// CASTLEMIST_SHELL_BENCH=1 adds two timed runs to tour.txt, with the model open:
/// the list scrolled by one row step per turn of the event loop, and the model
/// orbited by mouse moves sent to its surface (the classic orbit code, then a
/// D3D11 render). Each turn's length is what a user sees as the frame time.
/// CASTLEMIST_SHELL_BENCH=list times the list alone, in place of the shots: the start
/// (process start to the first rows, and to the category tree), then picking
/// categories, searching and sorting. Each line gives the time to the new rows, the
/// longest the window stood still, and the rows' count and checksum, so two builds can
/// be compared for speed and for the same rows. Then it opens entries of 50 kinds and
/// logs the memory in use.
///
/// CASTLEMIST_SHELL_STREAM=1 runs the list-stability check instead of the shots: it
/// picks an entry while the list is still filling (the archive's plain list, before
/// the index's tree arrives), holds it at a screen offset, and logs to tour.txt every
/// change of the selected entry, its row, its screen position and the top entry,
/// through the cold start, an index refresh, a refresh after the user scrolled away
/// from the selection, and a sort by Name while names resolve.

#include "shell_app.h"
#include "shell_similar.h"

#include "photo_window.h"
#include "shell_riders.h"
#include "shell_gadget_states.h"
#include "shell_tools.h"
#include "shell_variants.h"
#include "shell_win32.h"

#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <windowsx.h>
#include <psapi.h>

namespace castlemist::shell {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

class Tour {
public:
    Tour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        if (!list_bench_asked()) fit_on_screen();
        build();
        stream = std::getenv("CASTLEMIST_SHELL_STREAM") != nullptr;
        if (list_bench_asked()) {
            log << "start: the tour began " << ms_since_process_start() << " ms after the process\n";
            wait_until([this] { return app.cat && !app.list_busy && !app.rows->view->empty(); }, [this] {
                log << "start: first rows after " << ms_since_process_start() << " ms (indexed "
                    << (app.cat && app.cat->indexed ? "yes" : "no") << ")\n";
                wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] {
                    log << "start: category tree after " << ms_since_process_start() << " ms\n";
                    log_memory("index loaded");
                    // Release dating and the names go on in the background: let them end.
                    wait_ms(15000, [this] {
                        log_memory("settled");
                        next();
                    });
                }, 120000);
            }, 120000);
            return;
        }
        if (stream) {
            // As early as there are rows to pick from: the list is still filling.
            wait_until([this] { return app.cat && !app.list_busy && !app.rows->view->empty(); },
                       [this] {
                           log << "stream check starts: catalogue " << app.cat->rows() << " rows, indexed "
                               << (app.cat->indexed ? "yes" : "no") << ", loading " << (app.catalog_loading ? "yes" : "no") << "\n";
                           next();
                       },
                       120000);
            return;
        }
        // Start once the index's category tree is on show (or after two minutes
        // without one: the tour then says so and goes on with the plain list).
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
    uint32_t model_base = 0, texture_base = 0, map_base = 0, audio_base = 0;

    // ---- the list-stability check (CASTLEMIST_SHELL_STREAM) ----
    bool stream = false;
    slint::Timer sampler;
    Clock::time_point sample_start;
    uint32_t want_base = 0;   ///< the entry the "user" picked
    std::string last_sample;
    int shifts = 0, samples = 0;
    float held_px = -1;       ///< its screen offset when picked

    /// The selected entry's row and screen offset, the top entry, and what changed.
    void sample(const char* phase) {
        if (!app.cat) return;
        const int cur = app.ui->get_current_row();
        const auto& v = *app.rows->view;
        const uint32_t at_cur = cur >= 0 && static_cast<size_t>(cur) < v.size() && app.rows->cat
                                    ? app.rows->cat->base_id[v[cur]] : 0;
        const float scroll = -app.ui->get_list_scroll_y();
        const int top_row = static_cast<int>(scroll / kRowHeight);
        const uint32_t top = top_row >= 0 && static_cast<size_t>(top_row) < v.size() && app.rows->cat
                                 ? app.rows->cat->base_id[v[top_row]] : 0;
        const float sel_px = cur >= 0 ? cur * kRowHeight - scroll : -1;
        char line[400];
        std::snprintf(line, sizeof line,
                      "rows %zu%s, node %d, selected row %d = base %u%s, selected_base %u, scroll %.0f, on screen at %.0f px, top base %u",
                      v.size(), app.rows->cat && app.rows->cat->indexed ? " (indexed)" : "", app.node, cur, at_cur,
                      at_cur == want_base ? "" : " (NOT the picked entry)", app.selected_base, scroll, sel_px, top);
        ++samples;
        if (last_sample != line) {
            const bool moved = held_px >= 0 && (at_cur != want_base || std::abs(sel_px - held_px) > 0.5f);
            if (moved) ++shifts;
            log << "  [" << phase << " +" << std::chrono::duration_cast<milliseconds>(Clock::now() - sample_start).count()
                << " ms]" << (moved ? " SHIFT " : " ") << line << "\n";
            last_sample = line;
        }
    }
    void start_sampling(const char* phase) {
        sample_start = Clock::now();
        shifts = samples = 0;
        last_sample.clear();
        sampler.start(slint::TimerMode::Repeated, milliseconds(30), [this, phase] { sample(phase); });
    }
    void stop_sampling(const char* phase) {
        sampler.stop();
        sample(phase);
        log << "  " << phase << ": " << shifts << " shifts in " << samples << " samples (stale list clamps undone so far: " << app.scroll_reapplied << ")\n";
        log.flush();
    }
    /// Picks the entry at @p row of the view, opens it as a click does, and scrolls so it
    /// sits @p offset_rows rows below the top of the list.
    void pick_row(int row, int offset_rows) {
        const auto& v = *app.rows->view;
        if (v.empty()) return;
        row = std::min<int>(row, static_cast<int>(v.size()) - 1);
        sample_start = Clock::now();
        want_base = app.rows->cat->base_id[v[row]];
        app.ui->set_current_row(row);
        app.activate(row, true);
        app.set_list_scroll(std::max(0.0f, (row - offset_rows) * kRowHeight), v.size());
        held_px = std::min(row, offset_rows) * kRowHeight;
        log << "  picked base " << want_base << " at row " << row << ", " << offset_rows << " rows from the top\n";
    }
    int node_labelled(const char* label) const {
        if (!app.cat) return 0;
        for (size_t i = 0; i < app.cat->nodes.size(); ++i)
            if (app.cat->nodes[i].label == label) return static_cast<int>(i);
        return 0;
    }
    void build_stream() {
        // 1. Cold start: pick while the plain list shows, then let the index's tree arrive.
        steps.push_back([this](auto done) {
            log << "cold start:\n";
            pick_row(2000, 6);
            // So early the list may not take a scroll offset yet (not laid out): ask
            // until it holds, and say how long that took.
            const auto asked = Clock::now();
            wait_until([this] {
                const float want = -(2000 - 6) * kRowHeight;
                if (app.ui->get_list_scroll_y() != want) app.ui->set_list_scroll_y(want);
                return app.ui->get_list_scroll_y() == want;
            }, [this, done, asked] {
                log << "  the list held the offset after "
                    << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count() << " ms; indexed "
                    << (app.cat->indexed ? "yes" : "no") << "\n";
                held_px = -1;
                sample("cold");
                const float px = app.ui->get_current_row() * kRowHeight + app.ui->get_list_scroll_y();
                held_px = px;
                start_sampling("cold");
                wait_until([this] { return app.cat && app.cat->indexed && !app.catalog_loading && !app.list_busy; },
                           [this, done] { wait_ms(2500, [this, done] { stop_sampling("cold"); done(); }); }, 120000);
            }, 10000);
        });
        // 2. An index refresh (what IndexChanged does) with the selection on screen.
        steps.push_back([this](auto done) {
            log << "index refresh, selection on screen:\n";
            app.select_node(node_labelled("Meshes"));
            wait_until([this] { return !app.list_busy; }, [this, done] {
                pick_row(300, 8);
                wait_ms(1500, [this, done] {
                    held_px = app.ui->get_current_row() * kRowHeight + app.ui->get_list_scroll_y();
                    start_sampling("refresh");
                    app.rebuild_catalog();
                    wait_until([this] { return !app.catalog_loading && !app.list_busy; },
                               [this, done] { wait_ms(2500, [this, done] { stop_sampling("refresh"); done(); }); }, 120000);
                });
            });
        });
        // 3. The same, after the user scrolled away from the selection: the view must
        //    stay where the user put it (top entry anchored), not jump back.
        steps.push_back([this](auto done) {
            log << "index refresh, user scrolled away:\n";
            const float away = -app.ui->get_list_scroll_y() + 120 * kRowHeight;
            app.ui->invoke_scroll_list_to(away);
            wait_ms(300, [this, done] {
                const int top_row = static_cast<int>(-app.ui->get_list_scroll_y() / kRowHeight);
                const uint32_t top = app.rows->cat->base_id[(*app.rows->view)[top_row]];
                log << "  user scrolled to row " << top_row << " (top base " << top << ")\n";
                held_px = -1;
                start_sampling("away");
                app.rebuild_catalog();
                wait_until([this] { return !app.catalog_loading && !app.list_busy; }, [this, done, top] {
                    wait_ms(2500, [this, done, top] {
                        stop_sampling("away");
                        const int now_row = static_cast<int>(-app.ui->get_list_scroll_y() / kRowHeight);
                        const uint32_t now_top = now_row >= 0 && static_cast<size_t>(now_row) < app.rows->view->size()
                                                     ? app.rows->cat->base_id[(*app.rows->view)[now_row]] : 0;
                        log << "  top base after: " << now_top << (now_top == top ? " (kept)" : " (MOVED)") << "\n";
                        done();
                    });
                }, 120000);
            });
        });
        // 4. Sort by Name while names resolve, the selection on screen.
        steps.push_back([this](auto done) {
            log << "sort by Name:\n";
            pick_row(app.ui->get_current_row() >= 0 ? app.ui->get_current_row() : 300, 8);
            wait_ms(800, [this, done] {
                held_px = app.ui->get_current_row() * kRowHeight + app.ui->get_list_scroll_y();
                start_sampling("name sort");
                app.ui->invoke_sort_by(0);
                wait_until([this] { return !app.list_busy; },
                           [this, done] { wait_ms(2500, [this, done] { stop_sampling("name sort"); done(); }); }, 60000);
            });
        });
    }

    /// The whole window on the screen (inside the work area), so every capture is
    /// whole: a window taller than the work area is clipped by Windows, and the part
    /// past the screen edge came out white.
    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1440, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(900, static_cast<int>(work.bottom - work.top) - 40);
        // Through Slint, which keeps its own idea of the window's state and size.
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "window " << w << " x " << h << " in a work area of " << (work.right - work.left) << " x "
            << (work.bottom - work.top) << ", renderer " << (app.gpu ? "GPU" : "software")
            << ", opaque " << (app.opaque ? "yes" : "NO") << "\n";
    }

    // ---- bench (CASTLEMIST_SHELL_BENCH) ----
    std::vector<double> turns, renders, paints;
    Clock::time_point last_turn, frame_begin;
    int bench_i = 0;
    HWND bench_view = nullptr;
    POINT bench_at{};

    static bool list_bench_asked() {
        const char* v = std::getenv("CASTLEMIST_SHELL_BENCH");
        return v && std::string_view(v) == "list";
    }
    static long long ms_since_process_start() {
        FILETIME made{}, a{}, b{}, c{}, now{};
        GetProcessTimes(GetCurrentProcess(), &made, &a, &b, &c);
        GetSystemTimePreciseAsFileTime(&now);
        const auto ticks = [](const FILETIME& f) { return (static_cast<long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
        return (ticks(now) - ticks(made)) / 10000;
    }
    void log_memory(const char* when) {
        PROCESS_MEMORY_COUNTERS_EX m{};
        m.cb = sizeof m;
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
        log << "memory, " << when << ": " << (m.PrivateUsage >> 20) << " MB in use, " << (m.PeakPagefileUsage >> 20) << " MB at most\n";
        log.flush();
    }
    /// Runs @p act, waits for the list it asks for, and logs how long that took, the
    /// longest turn of the event loop meanwhile, and the rows (count, FNV-1a of the ids).
    void timed_list(std::string what, std::function<void()> act, std::function<void()> done) {
        const auto began = Clock::now();
        act();
        const double call = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
        auto last = std::make_shared<Clock::time_point>(Clock::now());
        auto longest = std::make_shared<double>(call);
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, what, began, call, last, longest, poll, done] {
            const auto now = Clock::now();
            *longest = std::max(*longest, std::chrono::duration<double, std::milli>(now - *last).count());
            *last = now;
            if (app.list_busy) return timer.start(slint::TimerMode::SingleShot, milliseconds(1), *poll);
            uint64_t sum = 1469598103934665603ull;
            for (uint32_t r : *app.rows->view) sum = (sum ^ app.rows->cat->base_id[r]) * 1099511628211ull;
            char line[200];
            std::snprintf(line, sizeof line, "%-26s %7.1f ms, window still %7.1f ms (call %6.1f), %zu rows, sum %016llx\n", what.c_str(),
                          std::chrono::duration<double, std::milli>(now - began).count(), *longest, call, app.rows->view->size(),
                          static_cast<unsigned long long>(sum));
            log << line;
            log.flush();
            done();
        };
        timer.start(slint::TimerMode::SingleShot, milliseconds(1), *poll);
    }
    void build_list_bench() {
        const auto step = [this](std::string what, std::function<void()> act) {
            steps.push_back([this, what, act](auto done) { timed_list(what, act, [this, done] { wait_ms(400, done); }); });
        };
        const auto search = [this](const char* text) {
            app.query = text;
            app.request_list();
        };
        for (const int round : {1, 2, 3}) {
            const std::string n = " #" + std::to_string(round);
            for (const char* label : {"Textures", "Meshes", "Sounds", "All entries"})
                step(std::string("category ") + label + n, [this, label] { app.select_node(node_labelled(label)); });
            for (const char* text : {"d", "dr", "dragon", "skin.armor", "1234", ""})
                step(std::string("search \"") + text + "\"" + n, [search, text] { search(text); });
            step("sort by Name" + n, [this] { app.ui->invoke_sort_by(0); });
            step("Name, Z to A" + n, [this] { app.ui->invoke_sort_by(0); });
            step("sort by Type" + n, [this] { app.ui->invoke_sort_by(2); });
            step("sort by Size" + n, [this] { app.ui->invoke_sort_by(3); });
            step("sort by Base ID" + n, [this] { app.ui->invoke_sort_by(1); });
        }
        steps.push_back([this](auto done) {
            // A Name sort asks only named_bases(): every row with a name must be among them.
            const std::vector<uint32_t> named = cm::named_bases();
            size_t with_name = 0, missed = 0;
            for (uint32_t base : app.cat->base_id)
                if (!cm::row_name(base, false).text.empty()) {
                    ++with_name;
                    missed += !std::binary_search(named.begin(), named.end(), base);
                }
            log << "names: " << with_name << " rows have one, " << named.size() << " were asked, " << missed << " missed\n";
            log_memory("after the list runs");
            timed_run("list scroll", 180, [this](int i) { app.ui->invoke_scroll_list_to(1000.0f + i * kRowHeight / 2); }, done, 16);
        });
        steps.push_back([this](auto done) {
            // One entry of each kind there is, in the taxonomy's order, 50 at most.
            auto bases = std::make_shared<std::vector<uint32_t>>();
            for (int k = 0; k < static_cast<int>(cm::Kind::Count) && bases->size() < 50; ++k)
                if (const uint32_t row = app.cat->first_row_of_kind(static_cast<cm::Kind>(k)); row < app.cat->rows())
                    bases->push_back(app.cat->base_id[row]);
            open_all(bases, 0, done);
        });
    }
    void open_all(std::shared_ptr<std::vector<uint32_t>> bases, size_t i, std::function<void()> done) {
        if (i >= bases->size()) {
            log_memory(("after opening " + std::to_string(i) + " kinds").c_str());
            return done();
        }
        app.open_base((*bases)[i]);
        wait_until([this, bases, i] { return app.applied_base == (*bases)[i]; },
                   [this, bases, i, done] { wait_ms(300, [this, bases, i, done] { open_all(bases, i + 1, done); }); }, 15000);
    }

    void report(const char* what, std::vector<double> v) {
        if (v.empty()) {
            log << what << ": no samples\n";
            return;
        }
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (double x : v) sum += x;
        char line[256];
        std::snprintf(line, sizeof line, "%s: n=%zu mean=%.2f ms median=%.2f ms p95=%.2f ms max=%.2f ms\n", what, v.size(),
                      sum / v.size(), v[v.size() / 2], v[std::min(v.size() - 1, v.size() * 95 / 100)], v.back());
        log << line;
    }
    void bench_hooks(bool on) {
        if (!on) {
            app.on_before_frame = nullptr;
            app.on_after_frame = nullptr;
            app.on_paint = nullptr;
            return;
        }
        app.on_paint = [this](double ms) { paints.push_back(ms); };
        app.on_before_frame = [this] { frame_begin = Clock::now(); };
        app.on_after_frame = [this] {
            renders.push_back(std::chrono::duration<double, std::milli>(Clock::now() - frame_begin).count());
        };
    }
    /// Runs @p step once per turn of the event loop (a 1 ms timer) @p count times and
    /// logs the turn lengths (and, on a GPU renderer, Slint's own render times).
    void timed_run(const char* what, int count, std::function<void(int)> step, std::function<void()> done, int every_ms = 1) {
        turns.clear();
        renders.clear();
        paints.clear();
        const auto began = Clock::now();
        bench_i = 0;
        bench_hooks(true);
        last_turn = Clock::now();
        auto tick = std::make_shared<std::function<void()>>();
        *tick = [this, what, count, step, done, tick, every_ms, began] {
            const auto now = Clock::now();
            if (bench_i > 0) turns.push_back(std::chrono::duration<double, std::milli>(now - last_turn).count());
            last_turn = now;
            if (bench_i >= count) {
                bench_hooks(false);
                const double secs = std::chrono::duration<double>(now - began).count();
                report((std::string(what) + ", event-loop turn").c_str(), turns);
                report((std::string(what) + ", Slint frame (WM_PAINT: render + present)").c_str(), paints);
                char line[160];
                std::snprintf(line, sizeof line, "%s: %zu Slint frames in %.2f s (%.1f per second)\n", what, paints.size(), secs,
                              paints.size() / secs);
                log << line;
                if (app.gpu) report((std::string(what) + ", Slint render (GPU, notifier)").c_str(), renders);
                log.flush();
                return done();
            }
            step(bench_i++);
            timer.start(slint::TimerMode::SingleShot, milliseconds(every_ms), *tick);
        };
        (*tick)();
    }
    void bench(std::function<void()> done) {
        log << "bench (" << (app.gpu ? "GPU renderer" : "software renderer") << ")\n";
        // Half a row every 16 ms for about 3 s, as a smooth wheel scroll does: every
        // step moves the list and needs a new frame.
        timed_run("list scroll", 180, [this](int i) { app.ui->invoke_scroll_list_to(1000.0f + i * kRowHeight / 2); },
                  [this, done] {
            bench_view = cm::model_view_window();
            if (!bench_view) {
                log << "model orbit: the model view is not on show\n";
                return done();
            }
            RECT rc;
            GetClientRect(bench_view, &rc);
            // Away from the gizmo at the centre, so the press orbits.
            bench_at = POINT{rc.right / 5, rc.bottom * 4 / 5};
            SendMessageW(bench_view, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(bench_at.x, bench_at.y));
            std::vector<double>* paint = new std::vector<double>();
            timed_run("model orbit", 300, [this, paint](int i) {
                const int x = bench_at.x + ((i / 60) % 2 ? 60 - i % 60 : i % 60) * 4;
                const auto t0 = Clock::now();
                SendMessageW(bench_view, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x, bench_at.y));
                UpdateWindow(bench_view);  // the WM_PAINT the move asked for: one D3D11 frame
                paint->push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            }, [this, paint, done] {
                SendMessageW(bench_view, WM_LBUTTONUP, 0, MAKELPARAM(bench_at.x, bench_at.y));
                report("model orbit, mouse move + D3D11 frame", *paint);
                delete paint;
                done();
            });
        }, 16);
    }

    void next() {
        if (at >= steps.size()) return finish();
        auto& s = steps[at++];
        s([this] { wait_ms(50, [this] { next(); }); });
    }
    void wait_ms(int ms, std::function<void()> then) {
        timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then));
    }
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
    /// The list rows on screen and how their Name cells stand (pending: "...").
    struct NameStats {
        size_t rows = 0, pending = 0, guess = 0, named = 0;
    };
    NameStats name_stats() const {
        NameStats st;
        if (!app.cat) return st;
        const float y = -app.ui->get_list_scroll_y();
        const size_t first = y > 0 ? static_cast<size_t>(y / kRowHeight) : 0;
        const size_t count = static_cast<size_t>(std::max(0.0f, app.ui->get_list_visible_height()) / kRowHeight) + 1;
        const size_t end = std::min(app.rows->view->size(), first + count);
        for (size_t pos = first; pos < end; ++pos) {
            const cm::RowName n = cm::row_name(app.cat->base_id[(*app.rows->view)[pos]], false);
            ++st.rows;
            if (n.pending) ++st.pending;
            else if (n.guess) ++st.guess;
            else if (!n.text.empty()) ++st.named;
        }
        return st;
    }
    /// Waits until no row on screen has its name pending (or @p budget_ms passes,
    /// which is logged), so a shot shows the names the list will show.
    void wait_names(int budget_ms, std::function<void()> then) {
        const auto start = Clock::now();
        wait_until([this] { return app.cat && name_stats().pending == 0; },
                   [this, start, then] {
                       const NameStats st = name_stats();
                       log << "  names on screen after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count()
                           << " ms: " << st.rows << " rows, " << st.named << " named, " << st.guess << " guessed, " << st.pending
                           << " pending" << (st.pending ? " (TIMED OUT)" : "") << "; Name column "
                           << app.ui->get_list_name_width() << " px\n";
                       then();
                   },
                   budget_ms);
    }
    /// Lets @p window draw, writes it to a PNG, then calls @p then.
    void shot(HWND window, std::string name, std::function<void()> then) {
        if (!window) {
            log << "shot " << name << " FAILED (no window)\n";
            return then();
        }
        wait_ms(600, [this, window, name, then] {
            // The 3D views as their renderers last drew them, pasted over the capture.
            std::vector<Overlay> overlays;
            Overlay o;
            // The shell's own model view, or the Map Window's world view (each only on its window).
            o.bmp_path = (dir / "view.bmp").string();
            if (window == app.top ? cm::save_model_view(o.bmp_path, o.screen) : cm::save_map_view(o.bmp_path, o.screen))
                overlays.push_back(o);
            const bool ok = save_window_png(window, (dir / name).string(), overlays);
            RECT wr{};
            GetWindowRect(window, &wr);
            log << "shot " << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x " << (wr.bottom - wr.top)
                << (IsZoomed(window) ? ", maximized" : "") << ")\n";
            log.flush();
            then();
        });
    }
    int node_of_base(uint32_t base) const {
        auto it = app.cat->row_of_base.find(base);
        if (it == app.cat->row_of_base.end()) return 0;
        return app.cat->leaf_node[app.cat->leaf[it->second]];
    }
    static uint32_t env_base(const char* name) {
        const char* v = std::getenv(name);
        return v && *v ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0;
    }
    void pick() {
        const cm::Catalog& c = *app.cat;
        model_base = env_base("CASTLEMIST_SHELL_TOUR_MODEL");
        texture_base = env_base("CASTLEMIST_SHELL_TOUR_TEXTURE");
        map_base = env_base("CASTLEMIST_SHELL_TOUR_MAP");
        // A mid-sized creature mesh with an asset path (so the Name column shows
        // something real), a mid-sized texture and a mid-sized map.
        for (uint32_t r = 0; r < c.rows() && !model_base; ++r) {
            if (!cm::is_mesh_kind(c.kind_of_row(r)) || c.size[r] < 400000 || c.size[r] > 3000000) continue;
            auto an = c.asset_names.find(r);
            if (an != c.asset_names.end() && an->second.path.find("Creature") != std::string::npos) model_base = c.base_id[r];
        }
        for (uint32_t r = 0; r < c.rows() && !model_base; ++r)
            if (cm::is_mesh_kind(c.kind_of_row(r)) && c.size[r] > 400000) model_base = c.base_id[r];
        // An ATEX first (the index has its mip table), else any big texture.
        for (uint32_t r = 0; r < c.rows() && !texture_base; ++r)
            if (c.kind_of_row(r) == cm::Kind::TexGeneric && c.size[r] > 300000 && c.size[r] < 6000000)
                texture_base = c.base_id[r];
        for (uint32_t r = 0; r < c.rows() && !texture_base; ++r)
            if (c.leaf_tone[c.leaf[r]] == cm::kTextures && c.size[r] > 600000 && c.size[r] < 6000000) texture_base = c.base_id[r];
        for (uint32_t r = 0; r < c.rows() && !map_base; ++r)
            if (c.kind_of_row(r) == cm::Kind::Map && c.size[r] > 3000000 && c.size[r] < 12000000)
                map_base = c.base_id[r];
        for (uint32_t r = 0; r < c.rows() && !audio_base; ++r)
            if (cm::is_packed_sound(c.kind_of_row(r)) && c.size[r] > 60000 && c.size[r] < 2000000)
                audio_base = c.base_id[r];
        log << "model " << model_base << "\ntexture " << texture_base << "\nmap " << map_base << "\naudio " << audio_base << "\n";
    }
    /// Picks @p base's category in the tree, opens it from the list, waits for its
    /// preview (and @p settle_ms more, for the surface to draw), then shoots.
    void open_and_shoot(uint32_t base, int settle_ms, const char* name, std::function<void()> done) {
        if (!base) {
            log << name << ": no entry to open\n";
            return done();
        }
        app.select_node(node_of_base(base));
        wait_until([this] { return !app.list_busy; }, [this, base, settle_ms, name, done] {
            // Through the list, as a click does: the row's position in the view.
            int pos = -1;
            auto it = app.cat->row_of_base.find(base);
            if (it != app.cat->row_of_base.end()) {
                const auto& v = *app.rows->view;
                auto f = std::find(v.begin(), v.end(), it->second);
                if (f != v.end()) pos = static_cast<int>(f - v.begin());
            }
            log << name << ": base " << base << " at list row " << pos << " of " << app.rows->view->size() << "\n";
            if (pos >= 0) {
                app.ui->set_current_row(pos);
                app.ui->invoke_ensure_row_visible(pos);
                app.activate(pos, true);
            } else {
                app.open_base(base);
            }
            wait_until([this, base] { return app.applied_base == base; }, [this, settle_ms, name, done] {
                wait_ms(settle_ms, [this, name, done] {
                    log << "  viewer " << app.viewer_id << "\n";
                    wait_names(30000, [this, name, done] {
                        shot(app.top, name, done);
                    });
                });
            });
        });
    }
    /// What the viewer chrome shows for the entry on show: the kind, whether the classic
    /// window is bare, which shell controls apply, and the inspector's sections.
    void chrome_report(const char* what) {
        log << what << " chrome: kind " << app.view_kind << (cm::bare() ? ", bare" : ", NOT bare") << ", applies:";
        for (size_t i = 0; i < app.controls->row_count(); ++i) {
            const ControlItem c = *app.controls->row_data(i);
            if (c.applies) log << " " << std::string(c.label.data(), c.label.size()) << (c.checked ? "*" : "");
        }
        log << "\n  inspector:";
        for (size_t i = 0; i < app.info_sections->row_count(); ++i) {
            const InfoSection s = *app.info_sections->row_data(i);
            log << " " << std::string(s.title.data(), s.title.size()) << "(" << s.rows->row_count() << ")";
        }
        const std::string mips(app.ui->get_image_mips().data(), app.ui->get_image_mips().size());
        if (!mips.empty()) log << "\n  mips: " << mips;
        if (app.view_kind == 5) log << "\n  map tiles: " << app.map_tiles->row_count();
        log << "\n";
        log.flush();
    }

    /// Drives a few model controls the way the shell's own controls do (shell_controls.h)
    /// and logs what the classic window then reports, putting each back afterwards.
    void drive_model(std::function<void()> done) {
        using C = cm::Control;
        auto state = [](C c) { return cm::control_state(c); };
        auto line = [this](const char* what, bool ok) { log << "  drive " << what << (ok ? " ok" : " FAILED") << "\n"; };
        log << "model drive:\n";
        cm::control_click(C::ModeWire);
        line("Wireframe", state(C::ModeWire).checked && !state(C::ModeFull).checked);
        cm::control_click(C::ModeFull);
        line("Full again", state(C::ModeFull).checked && !state(C::ModeWire).checked);
        const bool grid = state(C::Grid).checked;
        cm::control_click(C::Grid);
        line("Grid toggles", state(C::Grid).checked != grid);
        cm::control_click(C::Grid);
        line("Grid back", state(C::Grid).checked == grid);
        const cm::ControlState light = state(C::LightIntensity);
        const int to = light.value > light.max / 2 ? light.value - light.max / 4 : light.value + light.max / 4;
        cm::control_set(C::LightIntensity, to, false);
        cm::control_set(C::LightIntensity, to, true);
        line("Light intensity moves", state(C::LightIntensity).value == to);
        cm::control_set(C::LightIntensity, light.value, true);
        const cm::ControlState lod = cm::control_state(C::Lod, true);
        log << "  LOD items " << lod.items.size() << ", selected " << lod.value << "\n";
        if (lod.items.size() > 1) {
            cm::control_set(C::Lod, 1, true);
            line("LOD 1", state(C::Lod).value == 1);
            cm::control_set(C::Lod, lod.value, true);
        }
        log.flush();
        app.refresh_controls();
        wait_ms(400, done);
    }

    /// CASTLEMIST_SHELL_TOUR_RIDER: that rider on the model, in both views and both themes (never saved).
    void build_rider() {
        const auto look = [this](cm::Control mode, const char* name) {
            steps.push_back([this, mode, name](auto done) {
                cm::control_click(mode);
                app.refresh_controls();
                wait_ms(3000, [this, name, done] { wait_until([this] { return app.model_rider->settled(); }, [this, name, done] { shot(app.top, name, done); }); });
            });
        };
        steps.push_back([this](auto done) {
            app.ui->set_inspector_tab(0);
            app.model_rider->pick(static_cast<int>(env_base("CASTLEMIST_SHELL_TOUR_RIDER")));
            wait_until([this] { return app.model_rider->settled(); }, [this, done] { wait_ms(1500, done); });
        });
        look(cm::Control::ModeFull, "20-rider-full.png");
        look(cm::Control::ModeGame, "21-rider-game.png");
        steps.push_back([](auto done) {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
            done();
        });
        steps.push_back([this](auto done) {
            app.apply_palette();
            done();
        });
        look(cm::Control::ModeFull, "22-rider-light.png");
        steps.push_back([this](auto done) {   // photo mode takes the rider along
            open_photo_window(app.top, cm::viewer_photo());
            wait_until([] { return photo_tool() && photo_tool()->surface() && photo_tool()->surface()->has_model(); }, [this, done] {
                wait_ms(2500, [this, done] {
                    std::vector<Overlay> overlays;
                    Overlay o;
                    o.bmp_path = (dir / "view.bmp").string();
                    if (photo_tool()->surface()->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
                    log << "photo " << (save_window_png(photo_top(), (dir / "23-rider-photo.png").string(), overlays) ? "ok" : "FAILED") << "\n";
                    close_photo_window();
                    done();
                });
            });
        });
    }

    /// CASTLEMIST_SHELL_TOUR_LOOKS: rows of the Variants list on the model, each in every view, then back.
    void build_looks() {
        steps.push_back([this](auto done) {
            app.ui->set_inspector_tab(0);
            // A gadget's list waits for the gadgets to be read.
            wait_until([this] { return !app.gadget_states->gadget().asking(); }, [this, done] {
                for (const auto& r : app.variants->looks().rows()) log << "variant " << (r.chosen ? "* " : "  ") << r.name << " | " << r.detail << "\n";
                wait_ms(500, [this, done] { shot(app.top, "00-as-it-is.png", done); });
            });
        });
        std::istringstream rows(std::getenv("CASTLEMIST_SHELL_TOUR_LOOKS"));
        for (std::string part; std::getline(rows, part, ',');) {
            const int row = std::atoi(part.c_str());
            const std::string head = (row < 10 ? "0" : "") + std::to_string(row) + "-";
            steps.push_back([this, row](auto done) {
                if (row > 0) app.variants->pick(row);
                wait_until([this] { return !app.variants->looks().busy(); }, [this, row, done] {
                    app.variants->refresh();
                    const auto& all = app.variants->looks().rows();
                    const bool on = static_cast<size_t>(row) < all.size() && all[static_cast<size_t>(row)].chosen;
                    log << "row " << row << (on ? " ok" : " NOT ON") << " " << app.variants->looks().trouble() << "\n";
                    done();
                });
            });
            const std::pair<cm::Control, const char*> views[] = {{cm::Control::ModeFull, "full"}, {cm::Control::ModePlain, "plain"},
                {cm::Control::ModeWire, "wire"}, {cm::Control::ModeShader, "shader"}, {cm::Control::ModeGame, "game"}};
            for (const auto& [mode, name] : views)
                steps.push_back([this, mode = mode, file = head + name + ".png"](auto done) {
                    cm::control_click(mode);
                    app.refresh_controls();
                    wait_ms(1500, [this, file, done] { shot(app.top, file, done); });
                });
            steps.push_back([this, file = head + "photo.png"](auto done) {
                cm::control_click(cm::Control::ModeFull);
                open_photo_window(app.top, cm::viewer_photo());
                wait_until([] { return photo_tool() && photo_tool()->surface() && photo_tool()->surface()->has_model(); }, [this, file, done] {
                    wait_ms(1500, [this, file, done] {
                        std::vector<Overlay> overlays;
                        Overlay o;
                        o.bmp_path = (dir / "view.bmp").string();
                        if (photo_tool()->surface()->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
                        log << "photo " << (save_window_png(photo_top(), (dir / file).string(), overlays) ? "ok" : "FAILED") << "\n";
                        close_photo_window();
                        done();
                    });
                });
            });
        }
        steps.push_back([this](auto done) {
            app.variants->pick(0);
            wait_until([this] { return !app.variants->looks().busy(); }, [this, done] {
                wait_ms(1000, [this, done] { shot(app.top, "99-back.png", done); });
            });
        });
    }

    void build() {
        if (list_bench_asked()) return build_list_bench();
        if (std::getenv("CASTLEMIST_SHELL_STREAM")) return build_stream();
        steps.push_back([this](auto done) {
            pick();
            wait_ms(1500, done);  // names for the first screen of rows
        });
        steps.push_back([this](auto done) { open_and_shoot(model_base, 2500, "01-shell-model.png", done); });
        if (env_base("CASTLEMIST_SHELL_TOUR_RIDER")) return build_rider();
        if (std::getenv("CASTLEMIST_SHELL_TOUR_LOOKS")) return build_looks();
        steps.push_back([this](auto done) { chrome_report("model"); done(); });
        steps.push_back([this](auto done) { drive_model(done); });
        steps.push_back([this](auto done) {  // the model's info inspector (the side panel's Details tab)
            app.ui->set_inspector_tab(1);
            wait_ms(500, [this, done] {
                shot(app.top, "08-shell-info.png", [this, done] {
                    app.ui->set_inspector_tab(0);
                    done();
                });
            });
        });
        steps.push_back([this](auto done) {  // the models like it, in the side panel
            app.similar->show(model_base);
            wait_ms(6000, [this, done] { shot(app.top, "08-shell-similar.png", done); });
        });
        if (std::getenv("CASTLEMIST_SHELL_BENCH")) steps.push_back([this](auto done) { bench(done); });
        steps.push_back([this](auto done) { open_and_shoot(texture_base, 1200, "02-shell-texture.png", done); });
        steps.push_back([this](auto done) { chrome_report("texture"); done(); });
        steps.push_back([this](auto done) { open_and_shoot(map_base, 8000, "03-shell-map.png", done); });
        steps.push_back([this](auto done) { chrome_report("map"); done(); });
        steps.push_back([this](auto done) {  // the shell's Map window, from the map entry's header button
            tour_map_window(app, dir, log, done);
        });
        steps.push_back([this](auto done) {  // the shell's Particle viewer, from the View menu's command
            tour_particle_viewer(app, dir, log, done);
        });
        steps.push_back([this](auto done) { open_and_shoot(audio_base, 1500, "09-shell-audio.png", done); });
        steps.push_back([this](auto done) { chrome_report("audio"); done(); });
        steps.push_back([this](auto done) {  // the command palette (the classic pane hides under it)
            app.open_palette();
            wait_ms(700, [this, done] {
                shot(app.top, "06-shell-palette.png", [this, done] {
                    app.ui->set_palette_open(false);
                    done();
                });
            });
        });
        steps.push_back([this](auto done) {  // a search, with the tree on All entries
            app.select_node(0);
            app.ui->set_search_text("dragon");
            app.query = "dragon";
            app.request_list();
            wait_until([this] { return !app.list_busy; }, [this, done] {
                log << "search dragon: " << app.rows->view->size() << " rows\n";
                wait_ms(1500, [this, done] { shot(app.top, "07-shell-search.png", done); });
            });
        });
    }

    void finish() {
        log << "done\n";
        log.flush();
        cm::request_close();
    }
};

std::shared_ptr<Tour> make_tour(App& app, const std::string& dir) { return std::make_shared<Tour>(app, dir); }

} // namespace castlemist::shell
