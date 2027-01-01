/// @file
/// @brief CASTLEMIST_SHELL_BENCH=frames: how many frames a second each 3D view shows.
///
/// With CASTLEMIST_SHELL_TOUR=<dir>. Plays the models of CASTLEMIST_SHELL_TOUR_MODEL (base
/// ids, comma separated) in each display mode, an animation file on its model
/// (CASTLEMIST_SHELL_TOUR_ANIM_CLIP, a base id), the map of CASTLEMIST_SHELL_TOUR_MAP (a file
/// id), a character in Character Creation, whose colour dialog it opens too, and a particle
/// effect. Writes frames.txt into <dir>, one line per view: frames a second, what a frame
/// costs, the longest pause, how long a message waited for the window, and the processor time.
/// Then closes the application. Its windows stay at the edge of the last screen, never in
/// front and never active.

#include "shell_app.h"

#include "shell_anim.h"
#include "tool_windows.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/frame_meter.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_particles.h"

#include <atomic>
#include <chrono>
#include <commctrl.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

namespace castlemist::shell {
namespace {

namespace ce = castlemist::ui::char_editor;
namespace ui = castlemist::ui;
using ui::MeteredView;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Then = std::function<void()>;

constexpr UINT_PTR kKeepSubclass = 0x7155;
constexpr int kStrip = 12;   // pixels that show: a window with none is not drawn
constexpr UINT kPing = WM_APP + 1;
constexpr int kWaiting = -1, kNever = -2;   // the colour dialog

int strip_x() { return GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - kStrip; }

LRESULT CALLBACK keep_proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (msg == WM_WINDOWPOSCHANGING) {
        auto* p = reinterpret_cast<WINDOWPOS*>(l);
        if (!IsIconic(h)) {
            p->x = strip_x();
            p->y = 40;
            p->flags &= ~SWP_NOMOVE;
        }
        p->hwndInsertAfter = HWND_BOTTOM;
        p->flags = (p->flags & ~SWP_NOZORDER) | SWP_NOACTIVATE;
        return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, keep_proc, kKeepSubclass);
    return DefSubclassProc(h, msg, w, l);
}

LRESULT CALLBACK keep_hook(int code, WPARAM w, LPARAM l) {
    if (code == HCBT_ACTIVATE) return 1;   // never the active window
    if (code == HCBT_CREATEWND) {
        const HWND h = reinterpret_cast<HWND>(w);
        CREATESTRUCTW* c = reinterpret_cast<CBT_CREATEWNDW*>(l)->lpcs;
        if (!(c->style & WS_CHILD) && c->hwndParent != HWND_MESSAGE) {
            c->x = strip_x();
            c->y = 40;
            SetWindowSubclass(h, keep_proc, kKeepSubclass, 0);
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

const char* env(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}

double cpu_ms() {
    FILETIME a, b, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &kernel, &user);
    const auto ticks = [](FILETIME f) { return static_cast<double>((uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime); };
    return (ticks(kernel) + ticks(user)) / 10000.0;
}

// How long the window takes to answer: a posted message, sent off 50 times a second by a thread.
struct Ping {
    HWND window = nullptr;
    std::atomic<bool> stop{false};
    double worst = 0, sum = 0;
    int count = 0, timers = 0;
    std::thread thread;

    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Ping*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (self && msg == kPing) {
            const double ms = std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count() - static_cast<double>(l) / 1000.0;
            self->worst = std::max(self->worst, ms);
            self->sum += ms;
            ++self->count;
            return 0;
        }
        if (self && msg == WM_TIMER) return ++self->timers, 0;   // the last in line: what is left for everything else
        return DefWindowProcW(h, msg, w, l);
    }
    void start() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"CmFramesBenchPing";
        RegisterClassW(&wc);
        window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        SetTimer(window, 1, 10, nullptr);
        stop = false;
        worst = sum = 0;
        count = timers = 0;
        thread = std::thread([this] {
            while (!stop) {
                const double us = std::chrono::duration<double, std::micro>(Clock::now().time_since_epoch()).count();
                PostMessageW(window, kPing, 0, static_cast<LPARAM>(us));
                Sleep(20);
            }
        });
    }
    void end() {
        stop = true;
        if (thread.joinable()) thread.join();
        if (window) DestroyWindow(window);
        window = nullptr;
    }
    ~Ping() { end(); }
};

class FramesBench {
public:
    FramesBench(App& a, std::filesystem::path d) : app(a) {
        std::error_code ec;
        std::filesystem::create_directories(d, ec);
        log.open(d / "frames.txt");
        log << "browser window: " << (app.gpu ? "GPU" : "software") << "\n"
            << "view | frames/s | ms a frame | worst ms | longest pause ms | answers after ms (worst) | idle ticks/s | processor % of one core | browser frames/s\n";
        build();
        until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { wait(8000, [this] { next(); }); }, 180000);
    }

private:
    App& app;
    std::ofstream log;
    std::vector<std::function<void(Then)>> steps;
    size_t at = 0;
    slint::Timer timer;
    Ping ping;

    void next() {
        log.flush();
        if (at >= steps.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const size_t i = at++;
        steps[i]([this] { wait(50, [this] { next(); }); });
    }
    void wait(int ms, Then then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void until(std::function<bool()> cond, Then then, int budget_ms) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(100), *poll);
        };
        (*poll)();
    }
    void measure(const std::string& name, MeteredView view, Then then, int seconds = 5) {
        wait(1200, [this, name, view, then, seconds] {
            ui::reset_frame_counts();
            ping.start();
            const double cpu = cpu_ms();
            const auto from = Clock::now();
            wait(seconds * 1000, [this, name, view, then, cpu, from] {
                const double ms = std::chrono::duration<double, std::milli>(Clock::now() - from).count();
                const double busy = 100.0 * (cpu_ms() - cpu) / ms;
                ping.end();
                const ui::FrameCount f = ui::frame_count(view), s = ui::frame_count(MeteredView::Shell);
                char line[400];
                std::snprintf(line, sizeof line, "%s | %.1f | %.2f | %.1f | %.1f | %.2f (%.1f) | %.0f | %.1f | %.1f of %.1f ms\n", name.c_str(),
                              static_cast<double>(f.frames) * 1000 / ms, f.frames ? f.draw_ms / static_cast<double>(f.frames) : 0.0,
                              f.worst_ms, f.worst_gap_ms, ping.count ? ping.sum / ping.count : 0.0, ping.worst, ping.timers * 1000 / ms, busy,
                              static_cast<double>(s.frames) * 1000 / ms, s.frames ? s.draw_ms / static_cast<double>(s.frames) : 0.0);
                log << line;
                // Both have to go on: they share the window's thread.
                if (view != MeteredView::Particles && cm::particles_running()) {
                    const ui::FrameCount p = ui::frame_count(MeteredView::Particles);
                    std::snprintf(line, sizeof line, "  the particle browser beside it: %.1f frames/s\n", static_cast<double>(p.frames) * 1000 / ms);
                    log << line;
                }
                log.flush();
                then();
            });
        });
    }

    void model(uint32_t base) {
        const std::string name = "model " + std::to_string(base);
        steps.push_back([this, base, name](Then then) {
            app.open_base(base);
            until([this, base] { return app.applied_base == base; }, [this, name, then] {
                wait(4000, [this, name, then] {
                    namespace r = castlemist::render;
                    if (r::current_animation() < 0 || !r::animation_has_motion(r::current_animation()))
                        cm::control_set(cm::Control::AnimClip, r::first_motion_animation(r::animation_count()) + 1, true);
                    if (!r::is_playing()) cm::control_click(cm::Control::AnimPlay);
                    const int clip = r::current_animation();
                    log << name << ": clip " << clip << " \"" << r::animation_name(clip) << "\" " << r::animation_duration(clip) << " s, playing "
                        << (r::is_playing() ? "yes" : "NO") << "\n";
                    then();
                });
            }, 120000);
        });
        const std::pair<cm::Control, const char*> modes[] = {
            {cm::Control::ModeFull, "Materials"}, {cm::Control::ModeShader, "Shader"}, {cm::Control::ModeGame, "Game 1:1"}};
        for (const auto& [mode, label] : modes)
            steps.push_back([this, name, mode = mode, label = label](Then then) {
                cm::control_click(mode);
                wait(3000, [this, name, mode, label, then] {
                    measure(name + ", " + label, mode == cm::Control::ModeGame ? MeteredView::Game11 : MeteredView::Model, then);
                });
            });
        steps.push_back([this, name](Then then) {
            cm::control_click(cm::Control::ModeFull);
            cm::control_click(cm::Control::AnimPlay);
            if (cm::control_state(cm::Control::Effects).checked) cm::control_click(cm::Control::Effects);
            measure(name + ", at rest", MeteredView::Model, [then] {
                if (!cm::control_state(cm::Control::Effects).checked) cm::control_click(cm::Control::Effects);
                then();
            }, 10);
        });
    }
    void animation(uint32_t base) {
        steps.push_back([this, base](Then then) {
            app.open_base(base);
            const auto settled = [this] {
                const cm::AnimState* s = app.anim ? app.anim->state() : nullptr;
                return s && !s->host_candidates.empty();
            };
            until(settled, [this, then] {
                const cm::AnimState* s = app.anim ? app.anim->state() : nullptr;
                if (!s || s->host_candidates.empty()) return then();
                app.anim->pick_host(s->host_candidates.front(), false);
                wait(6000, [this, then] {
                    const auto& rows = app.anim->clip_rows();
                    for (size_t i = 0; i < rows.size(); ++i)
                        if (rows[i].clip >= 0) {
                            app.anim->click_clip(static_cast<int>(i));
                            break;
                        }
                    wait(6000, [this, then] { measure("animation file on its model", MeteredView::Model, then); });
                });
            }, 120000);
        });
    }
    static HWND map_surface() {
        HWND found = nullptr;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND top, LPARAM out) -> BOOL {
            EnumChildWindows(top, [](HWND h, LPARAM o) -> BOOL {
                wchar_t name[64] = L"";
                GetClassNameW(h, name, 64);
                if (std::wstring_view(name) != L"Gw2MapWindowSurface") return TRUE;
                *reinterpret_cast<HWND*>(o) = h;
                return FALSE;
            }, out);
            return *reinterpret_cast<HWND*>(out) == nullptr;
        }, reinterpret_cast<LPARAM>(&found));
        return found;
    }
    void map(uint32_t file) {
        steps.push_back([this, file](Then then) {
            cm::map_open(file);
            until([] { const cm::MapStatus s = cm::map_status(); return s.open && !s.loading; }, [this, then] { wait(15000, then); }, 240000);
        });
        const std::pair<cm::MapControl, const char*> looks[] = {{cm::MapControl::ShadeMaterials, "Materials"}, {cm::MapControl::ShadeInGame, "In-game"}};
        for (const auto& [look, label] : looks) {
            steps.push_back([this, look = look, label = label](Then then) {
                cm::map_control_click(look);
                wait(12000, [this, label, then] { measure(std::string("map, ") + label + ", standing", MeteredView::Map, then); });
            });
            steps.push_back([this, label = label](Then then) {
                const HWND s = map_surface();
                PostMessageW(s, WM_KEYDOWN, 'W', 1);
                measure(std::string("map, ") + label + ", flying", MeteredView::Map, [this, s, then] {
                    PostMessageW(s, WM_KEYUP, 'W', 1);
                    PostMessageW(s, WM_KEYDOWN, 'F', 1);
                    PostMessageW(s, WM_KEYUP, 'F', 1);
                    then();
                });
            });
        }
        steps.push_back([this](Then then) {
            if (cm::map_control_state(cm::MapControl::Motion).checked) cm::map_control_click(cm::MapControl::Motion);
            measure("map, Motion off", MeteredView::Map, [then] {
                cm::map_control_click(cm::MapControl::Motion);
                cm::map_close();
                then();
            });
        });
    }
    void character() {
        steps.push_back([this](Then then) {
            app.run_command("tools.character-editor");
            until([] { return char_tool() != nullptr; }, [this, then] {
                std::string error;
                const auto& races = char_tool()->editor().races();
                for (size_t i = 0; i < races.size(); ++i)
                    if (races[i] == "CharrMale") char_tool()->build(static_cast<int>(i), error);
                until([] { return !char_tool()->busy() && char_tool()->live(); }, [this, then] {
                    ce::CharCreator* t = char_tool();
                    std::vector<std::string> names;
                    for (int i = 0; i < t->editor().clip_count(); ++i) names.push_back(t->editor().clip_name(i));
                    t->play_clip(std::max(0, ui::preview::idle_clip(names)));
                    then();
                }, 120000);
            }, 30000);
        });
        const std::pair<ce::PaneMode, const char*> modes[] = {
            {ce::PaneMode::Game11, "Game 1:1"}, {ce::PaneMode::Full, "Materials"}, {ce::PaneMode::Shader, "Shader"}};
        for (const auto& [mode, label] : modes)
            steps.push_back([this, mode = mode, label = label](Then then) {
                char_tool()->set_mode(mode);
                until([] { return !char_tool()->busy(); }, [this, mode, label, then] {
                    measure(std::string("character, ") + label, mode == ce::PaneMode::Game11 ? MeteredView::ToolGame11 : MeteredView::Surface, then);
                }, 120000);
            });
        // The colour dialog over the moving character: when does it show?
        steps.push_back([this](Then then) {
            const DWORD ui_thread = GetCurrentThreadId();
            auto shown = std::make_shared<std::atomic<int>>(kWaiting);
            std::thread([ui_thread, shown] {
                int ms = kNever;
                const auto from = Clock::now();
                HWND dialog = nullptr;
                while (Clock::now() - from < std::chrono::seconds(8)) {
                    dialog = nullptr;
                    EnumThreadWindows(ui_thread, [](HWND h, LPARAM out) -> BOOL {
                        wchar_t name[16] = L"";
                        GetClassNameW(h, name, 16);
                        if (std::wstring_view(name) != L"#32770") return TRUE;
                        *reinterpret_cast<HWND*>(out) = h;
                        return FALSE;
                    }, reinterpret_cast<LPARAM>(&dialog));
                    if (dialog && IsWindowVisible(dialog)) {
                        ms = static_cast<int>(std::chrono::duration_cast<milliseconds>(Clock::now() - from).count());
                        break;
                    }
                    Sleep(5);
                }
                if (dialog) PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
                *shown = ms;
            }).detach();
            char_pick_skin_tone();
            until([shown] { return *shown != kWaiting; }, [this, shown, then] {   // the timers stand still while the dialog is open
                log << "colour dialog over the character: "
                    << (*shown < 0 ? std::string("NOT shown in 8 s") : "shown after " + std::to_string(*shown) + " ms") << "\n";
                PostMessageW(char_top(), WM_CLOSE, 0, 0);   // not from here: Slint still runs the timers of this pass, the window's own too
                then();
            }, 20000);
        });
    }
    void particles(uint32_t file) {
        steps.push_back([this, file](Then then) {
            app.run_command("view.particle-browser");
            until([] { return cm::particles_running(); }, [this, file, then] {
                wait(1500, [this, file, then] {
                    cm::particles_select_model(file);
                    until([file] { const cm::ParticleScene& s = cm::particles_scene(); return s.file_id == file && !s.loading; },
                          [this, then] {
                              measure("particle browser", MeteredView::Particles, [this, then] {
                                  log << "  " << cm::particles_transport().cost << "\n";
                                  then();
                              });
                          }, 60000);
                });
            }, 30000);
        });
    }

    void build() {
        const std::string only = env("CASTLEMIST_SHELL_TOUR_ONLY");
        const auto wanted = [&](const char* what) { return only.empty() || only.find(what) != std::string::npos; };
        if (wanted("model"))
            for (const char* p = env("CASTLEMIST_SHELL_TOUR_MODEL"); *p;) {
                char* end = nullptr;
                const unsigned long id = std::strtoul(p, &end, 10);
                if (end == p) break;
                model(static_cast<uint32_t>(id));
                p = *end ? end + 1 : end;
            }
        if (const unsigned long id = std::strtoul(env("CASTLEMIST_SHELL_TOUR_ANIM_CLIP"), nullptr, 10); id && wanted("anim")) animation(static_cast<uint32_t>(id));
        if (wanted("char")) character();
        if (wanted("fx")) particles(81603);
        if (const unsigned long id = std::strtoul(env("CASTLEMIST_SHELL_TOUR_MAP"), nullptr, 10); id && wanted("map")) map(static_cast<uint32_t>(id));
    }
};

} // namespace

bool frames_bench_asked() { return std::string_view(env("CASTLEMIST_SHELL_BENCH")) == "frames" && *env("CASTLEMIST_SHELL_TOUR"); }

void keep_windows_away() { SetWindowsHookExW(WH_CBT, keep_hook, nullptr, GetCurrentThreadId()); }

std::shared_ptr<void> make_frames_bench(App& app, const std::string& dir) { return std::make_shared<FramesBench>(app, dir); }

} // namespace castlemist::shell
