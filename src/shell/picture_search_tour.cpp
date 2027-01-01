/// @file
/// @brief CASTLEMIST_SHELL_PICTURE_TOUR=<dir>: the screenshot tour of Tools > Search by picture
///        (tool_windows.h).
///
/// Opens the window over the open archive and index. Without kept descriptions it takes the question,
/// the reading, a stop in the middle and the rest of it. Then a made-up screenshot, a grid of the game's
/// own icons over a colour: the whole of it, a box around one icon, a picture nothing is like, a texture
/// of the archive with its like, and the light theme. Each stop writes a PNG into <dir>;
/// picture-tour.txt has the answers and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_picture_search.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using castlemist::extract::PicturePixels;
using castlemist::extract::PicturePrints;
using Tool = cm::PictureSearchTool;

long long since(Clock::time_point t) { return std::chrono::duration_cast<milliseconds>(Clock::now() - t).count(); }

std::vector<uint8_t> bmp(const PicturePixels& p) {   // 32 bits, from the top down
    std::vector<uint8_t> out(54);
    const auto put = [&](size_t at, int32_t v) { std::memcpy(&out[at], &v, 4); };
    out[0] = 'B', out[1] = 'M';
    put(2, static_cast<int32_t>(54 + p.rgba.size()));
    put(10, 54), put(14, 40), put(18, p.width), put(22, -p.height), put(26, 1 | 32 << 16);
    out.insert(out.end(), p.rgba.begin(), p.rgba.end());
    for (size_t i = 54; i < out.size(); i += 4) std::swap(out[i], out[i + 2]);
    return out;
}

class PictureTour {
public:
    PictureTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "picture-tour.txt");
        steps = {
            [this] { open(); },
            [this] { read_all(); },
            [this] { shoot("empty.png"); },
            [this] {
                make_screenshot();
                tool()->open_bytes(bmp(screen));
                settled([this] { shoot("screenshot.png"); });
            },
            [this] { box(1, "icon.png"); },
            [this] { box(8, "icon-2.png"); },
            [this] {
                PicturePixels board{256, 256, std::vector<uint8_t>(256 * 256 * 4, 255)};
                for (int i = 0; i < 256 * 256; ++i)
                    if ((i % 256 / 32 + i / 256 / 32) % 2) std::memset(&board.rgba[static_cast<size_t>(i) * 4], 20, 3);
                tool()->open_bytes(bmp(board));
                settled([this] { shoot("nothing.png"); });
            },
            [this] {
                tool()->like(icons.size() > 8 ? icons[8] : 0);
                settled([this] { shoot("like-this.png"); });
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                tool()->open_bytes(bmp(screen));
                settled([this] { box(1, "light.png"); });
            },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    static constexpr int kSlot = 84, kIcon = 64, kColumns = 5, kRows = 3;

    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    PicturePixels screen;
    std::vector<uint32_t> icons;   // in the screenshot

    static Tool* tool() { return picture_search_tool(); }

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
            const bool late = since(start) > budget_ms;
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    static bool quiet() { return !tool()->reading_picture() && !tool()->searching(); }
    void settled(std::function<void()> then) {
        const auto started = Clock::now();
        wait_until([] { return quiet(); }, [this, started, then = std::move(then)] {
            log << "answer after " << since(started) << " ms: " << tool()->answer_line() << " (" << tool()->count() << " results, " << tool()->same_count()
                << " the same)\n";
            then();
        });
    }

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_picture_search_window(right - 12, 40, 1240, 760);
        const auto started = Clock::now();
        open_picture_search_window();
        wait_until([] { return tool() && picture_search_top() && tool()->state() != Tool::State::Reading; }, [this, started] {
            log << "window after " << since(started) << " ms\n";
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = picture_search_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_picture_search_window(work.left + 40, work.top + 40, 1240, 760);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void read_all() {
        if (tool()->state() != Tool::State::Ask) return next();
        shoot("ask.png", [this] {
            tool()->scan();
            wait_until([] { return tool()->progress() > 0.12f; }, [this] {
                shoot("reading.png", [this] {
                    const auto stopped = Clock::now();
                    tool()->stop();
                    wait_until([] { return tool()->state() != Tool::State::Scanning; }, [this, stopped] {
                        log << "stopped after " << since(stopped) << " ms, " << tool()->missing() << " left\n";
                        shoot("stopped.png", [this] {
                            const auto started = Clock::now();
                            tool()->scan();
                            wait_until([] { return tool()->state() != Tool::State::Scanning; }, [this, started] {
                                log << "the rest: " << since(started) << " ms, " << tool()->missing() << " left. " << tool()->prints_line() << "\n";
                                next();
                            }, 3600000, 200);
                        });
                    });
                });
            }, 600000);
        });
    }

    // The game's own icons that have a name, in slots over a colour, with a frame on each.
    void make_screenshot() {
        const auto& prints = *tool()->prints();
        size_t left = 0;
        for (size_t i = 0; i < prints.rows.size(); ++i) {
            const PicturePrints::Row& r = prints.rows[i];
            if (r.state != castlemist::extract::PrintState::Ready) continue;
            if (icons.size() >= kColumns * kRows || r.width != 64 || r.height != 64 || r.empty_at != PicturePrints::kNone) continue;
            if (left) {
                --left;
                continue;
            }
            const cm::RowName n = cm::row_name(r.base, false);
            if (n.text.empty() || n.guess || n.folder) continue;
            icons.push_back(r.base);
            left = 500;
        }
        screen = {kColumns * kSlot + 40, kRows * kSlot + 60, {}};
        for (int y = 0; y < screen.height; ++y)
            for (int x = 0; x < screen.width; ++x) screen.rgba.insert(screen.rgba.end(), {static_cast<uint8_t>(40 + x / 24), static_cast<uint8_t>(36 + y / 20), 34, 255});
        const auto decode = cm::picture_decoder();
        const auto host = Tool::app_host();
        const std::string dat = host.dat_path();
        const SharedList<MftData> entries = host.entries();
        for (size_t i = 0; i < icons.size(); ++i) {
            const PicturePixels icon = cm::read_texture(dat, entries[icons[i] - 1], decode);
            if (icon.width != kIcon || icon.height != kIcon) continue;
            const RECT s = slot(i);
            for (int y = 0; y < kIcon; ++y)
                for (int x = 0; x < kIcon; ++x) {
                    uint8_t* to = &screen.rgba[(static_cast<size_t>(s.top + y) * static_cast<size_t>(screen.width) + static_cast<size_t>(s.left + x)) * 4];
                    const uint8_t* from = &icon.rgba[(static_cast<size_t>(y) * kIcon + static_cast<size_t>(x)) * 4];
                    const bool frame = x < 2 || y < 2 || x >= kIcon - 2 || y >= kIcon - 2;
                    const uint8_t gold[3] = {206, 162, 48};
                    for (int c = 0; c < 3; ++c) to[c] = frame ? gold[c] : from[c];
                }
        }
    }
    static RECT slot(size_t i) {
        const LONG x = 20 + static_cast<LONG>(i % kColumns) * kSlot + 10, y = 40 + static_cast<LONG>(i / kColumns) * kSlot;
        return {x, y, x + kIcon, y + kIcon};
    }

    void box(size_t i, const char* file) {
        const RECT s = slot(i);
        const double w = screen.width, h = screen.height;
        tool()->set_crop({s.left / w, s.top / h, s.right / w, s.bottom / h});
        // The search begins a moment after the box.
        const auto started = Clock::now();
        wait_until([started] { return since(started) > 400 && quiet(); }, [this, i, file] {
            log << file << ": looked for " << (i < icons.size() ? cm::row_name(icons[i], false).text : "?") << ": " << tool()->answer_line() << "\n";
            shoot(file);
        });
    }

    void shoot(const char* file, std::function<void()> then = {}) {
        const auto started = Clock::now();
        wait_until([started] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(picture_search_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return since(started) > 3000;   // the small pictures come one after another
        }, [this, file, then] {
            const Tool::Picked& p = tool()->picked();
            const bool ok = save_window_png(picture_search_top(), (dir / file).string(), {});
            log << file << (ok ? "" : " FAILED") << " | " << tool()->status() << " | " << p.title << " | " << p.line;
            for (const std::string& b : p.belongs) log << " | " << b;
            log << "\n";
            if (then) then();
            else next();
        });
    }
};

std::unique_ptr<PictureTour> g_tour;

} // namespace

void start_picture_search_tour(App& app, const std::string& dir) { g_tour = std::make_unique<PictureTour>(app, dir); }
void stop_picture_search_tour() { g_tour.reset(); }

} // namespace castlemist::shell
