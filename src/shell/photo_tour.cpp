/// @file
/// @brief CASTLEMIST_SHELL_PHOTO_TOUR=<dir>: photo mode, start to finish (photo_window.h).
///
/// Opens the Character Ripper on a fixture account (as tools_tour.cpp does, and like it never
/// with a real key: CASTLEMIST_RIPPER_FIXTURE and CASTLEMIST_KEY_DIR must be set), opens photo
/// mode from its preview, picks poses, light and backgrounds, and saves photos through the
/// tool's own Save with the file window answered by the tour. photo-tour.txt says how long each
/// step took and whether the Ripper's preview is as it was afterwards. With no fixture it uses
/// Character Creation's first made-up character.

#include "photo_window.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "tool_windows.h"

#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/shell_character.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using castlemist::ui::ModelSurface;
using Then = std::function<void()>;

long long ms_since(Clock::time_point t) { return std::chrono::duration_cast<milliseconds>(Clock::now() - t).count(); }

class PhotoTour {
public:
    PhotoTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "photo-tour.txt");
        const char* fixture = std::getenv("CASTLEMIST_RIPPER_FIXTURE");
        const char* keys = std::getenv("CASTLEMIST_KEY_DIR");
        if (fixture && *fixture && keys && *keys) {
            cm::use_ripper_fixture(fixture);
            steps.push_back([this](Then t) { open_character(t); });
        } else {
            log << "no fixture account: nothing to photograph\n";
        }
        if (!steps.empty()) build();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }
    ~PhotoTour() { cm::PhotoTool::ask = old_ask; }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(Then)>> steps;
    size_t at = 0;
    slint::Timer timer, heart;
    Clock::time_point beat = Clock::now();
    long long slowest = 0;   ///< the longest the event loop stood still, ms
    ModelSurface::Snapshot before;
    std::function<std::optional<std::wstring>(HWND, const std::wstring&)> old_ask = cm::PhotoTool::ask;

    void next() {
        log.flush();
        if (at >= steps.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const size_t i = at++;
        steps[i]([this] { next(); });
    }
    void wait_ms(int ms, Then then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, Then then, int budget_ms) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = ms_since(start) > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(30), *poll);
        };
        (*poll)();
    }
    void shot(HWND top, ModelSurface* s, const std::string& name, Then then) {
        wait_ms(700, [this, top, s, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (s && s->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
            log << "window " << name << (top && save_window_png(top, (dir / name).string(), overlays) ? " ok" : " FAILED") << "\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }

    void open_character(Then then) {
        open_ripper_window(app.top);
        wait_until([] { return ripper_tool() != nullptr; }, [this, then] {
            place_tool_window(ripper_top(), 40, 40, 1400, 860);
            open_keys_window(ripper_top(), [] {
                if (cm::RipperTool* t = ripper_tool()) t->reload_keys();
            });
            wait_until([] { return keys_tool() != nullptr; }, [this, then] {
                keys_tool()->set_name("Fixture account");
                keys_tool()->set_field_text(L"00000000-FIXTURE-NOT-A-REAL-KEY-000000000000");
                keys_tool()->save();
                close_tool_window(keys_top());
                ripper_tool()->fetch_characters();
                wait_until([] { return !ripper_tool()->busy(); }, [this, then] {
                    cm::RipperTool* t = ripper_tool();
                    int pick = 0;
                    for (size_t i = 0; i < t->characters().size(); ++i)
                        if (t->characters()[i] == "Test Character") pick = static_cast<int>(i);
                    t->select_character(pick);
                    wait_until([] {
                        cm::RipperTool* t = ripper_tool();
                        return !t->busy() && t->has_character() && !t->preview_busy() && t->previews_done() > 0;
                    }, [this, then] {
                        ripper_show_page(4);
                        // A light and a turn of its own: photo mode starts from them and leaves them alone.
                        castlemist::ui::preview::Light l;
                        castlemist::ui::preview::set_turn(l, 25);
                        ripper_tool()->set_light(l);
                        ripper_tool()->surface()->set_mode(ModelSurface::Mode::Shader);
                        before = ripper_tool()->surface()->snapshot();
                        shot(ripper_top(), ripper_tool()->surface(), "ripper-before.png", then);
                    }, 600000);
                }, 60000);
            }, 20000);
        }, 20000);
    }

    void save(const std::string& name, Then then) {
        cm::PhotoTool::ask = [path = (dir / name).wstring()](HWND, const std::wstring&) -> std::optional<std::wstring> { return path; };
        slowest = 0;
        beat = Clock::now();
        heart.start(slint::TimerMode::Repeated, milliseconds(5), [this] {
            slowest = std::max(slowest, ms_since(beat));
            beat = Clock::now();
        });
        const auto start = Clock::now();
        photo_tool()->save();
        wait_until([] { return photo_tool()->busy() == cm::PhotoTool::Busy::No; }, [this, name, start, then] {
            heart.stop();
            log << "photo " << name << ": " << photo_tool()->status() << " | " << ms_since(start) << " ms, the window waited "
                << slowest << " ms at most\n";
            then();
        }, 120000);
    }

    /// A visible dialog of this process, not @p other.
    static HWND dialog(HWND other = nullptr) {
        struct Find {
            HWND other, found;
        } find{other, nullptr};
        EnumWindows([](HWND w, LPARAM p) -> BOOL {
            auto& f = *reinterpret_cast<Find*>(p);
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            wchar_t name[16] = L"";
            GetClassNameW(w, name, 16);
            if (pid != GetCurrentProcessId() || w == f.other || !IsWindowVisible(w) || std::wcscmp(name, L"#32770") != 0) return TRUE;
            f.found = w;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&find));
        return find.found;
    }

    /// The real file window: the app goes on under it, it asks about a file that is there, and
    /// leaving photo mode takes it along. Nothing is saved, so nothing lands in Recent.
    void file_window(Then then) {
        cm::PhotoTool::ask = old_ask;
        photo_tool()->save();
        wait_until([] { return dialog() != nullptr; }, [this, then] {
            const HWND file = dialog();
            slowest = 0;
            beat = Clock::now();
            heart.start(slint::TimerMode::Repeated, milliseconds(5), [this] {
                slowest = std::max(slowest, ms_since(beat));
                beat = Clock::now();
            });
            wait_ms(1500, [this, then, file] {
                heart.stop();
                log << "file window: " << (file ? "open" : "NOT THERE") << ", the app waited " << slowest << " ms at most under it\n";
                std::error_code ec;
                const auto there = dir / "photo-0-as-opened.png";
                const auto written = std::filesystem::last_write_time(there, ec);
                HWND edit = nullptr;
                EnumChildWindows(file, [](HWND w, LPARAM p) -> BOOL {
                    wchar_t name[8] = L"";
                    GetClassNameW(w, name, 8);
                    if (std::wcscmp(name, L"Edit") != 0 || !IsWindowVisible(w)) return TRUE;
                    *reinterpret_cast<HWND*>(p) = w;
                    return FALSE;
                }, reinterpret_cast<LPARAM>(&edit));
                SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(there.wstring().c_str()));
                PostMessageW(file, WM_COMMAND, IDOK, 0);
                wait_until([file] { return dialog(file) != nullptr; }, [this, then, file, there, written] {
                    const HWND asks = dialog(file);
                    log << "a file that is there: " << (asks ? "asked about" : "NOT ASKED ABOUT") << "\n";
                    if (asks) PostMessageW(asks, WM_CLOSE, 0, 0);
                    wait_ms(1000, [this, then, there, written] {
                        std::error_code ec;
                        log << "that file " << (std::filesystem::last_write_time(there, ec) == written ? "is untouched" : "WAS WRITTEN") << "\n";
                        const auto start = Clock::now();
                        close_photo_window();
                        log << "photo mode closed under the file window in " << ms_since(start) << " ms, the file window "
                            << (dialog() ? "IS STILL THERE" : "went too") << "\n";
                        then();
                    });
                }, 5000);
            });
        }, 20000);
    }

    bool pose(const std::string& label, float part) {
        cm::PhotoTool* p = photo_tool();
        for (size_t i = 0; i < p->poses().size(); ++i)
            if (p->poses()[i].label == label) {
                p->pick_pose(static_cast<int>(i));
                p->set_frame(static_cast<int>(part * static_cast<float>(p->frame_count() - 1)));
                log << "pose " << label << " (" << p->poses()[i].clip_name << "), frame " << p->frame() + 1 << " of " << p->frame_count() << "\n";
                return true;
            }
        log << "pose " << label << " is not there\n";
        return false;
    }

    void build() {
        using Backing = cm::PhotoTool::Backing;
        steps.push_back([this](Then then) {
            const auto start = Clock::now();
            open_photo_window(ripper_top(), ripper_tool()->photo());
            wait_until([] { return photo_tool() && photo_tool()->surface() && photo_tool()->surface()->has_model(); }, [this, then, start] {
                log << "photo mode shows the character after " << ms_since(start) << " ms\n";
                place_photo_window(60, 60, 1360, 900);
                wait_until([] { return !photo_tool()->loading_poses(); }, [this, then, start] {
                    log << "its " << photo_tool()->poses().size() << " poses after " << ms_since(start) << " ms | " << photo_tool()->status() << "\n";
                    shot(photo_top(), photo_tool()->surface(), "photo-open.png", then);
                }, 600000);
            }, 60000);
        });
        steps.push_back([this](Then then) { save("photo-0-as-opened.png", then); });
        steps.push_back([this](Then then) {
            pose("Salute", 0.5f);
            photo_tool()->pick_light(2);
            photo_tool()->set_size(3840, 2160);
            shot(photo_top(), photo_tool()->surface(), "photo-gradient.png", [this, then] { save("photo-1-gradient-4k.png", then); });
        });
        steps.push_back([this](Then then) {
            pose("Dance", 0.3f);
            photo_tool()->pick_light(1);
            photo_tool()->set_background(Backing::Clear);
            photo_tool()->set_size(2160, 3840);
            shot(photo_top(), photo_tool()->surface(), "photo-clear.png", [this, then] { save("photo-2-clear-tall-4k.png", then); });
        });
        steps.push_back([this](Then then) {
            pose("Sit", 0.9f);
            photo_tool()->pick_light(5);
            photo_tool()->set_background(Backing::Colour);
            photo_tool()->set_colour(0, 0x3f6b52);
            photo_tool()->set_size(2160, 2700);
            photo_tool()->turn(-25, 8);
            photo_tool()->move(0, 0.22f);
            photo_tool()->zoom(0.6f);
            shot(photo_top(), photo_tool()->surface(), "photo-colour.png", [this, then] { save("photo-3-colour-portrait.png", then); });
        });
        // A folder that is not there, then the window at its smallest.
        steps.push_back([this](Then then) { save("no-such-folder/x.png", then); });
        steps.push_back([this](Then then) {
            place_photo_window(60, 60, 860, 560);
            shot(photo_top(), photo_tool()->surface(), "photo-small.png", then);
        });
        steps.push_back([this](Then then) {
            photo_tool()->key(VK_ESCAPE, false);
            wait_ms(500, [this, then] {
                const ModelSurface::Snapshot now = ripper_tool()->surface()->snapshot();
                log << "Esc closed it: " << (photo_top() ? "NO" : "yes") << " | the Ripper's preview as it was: "
                    << (now.model == before.model && now.light == before.light && now.mode == before.mode && now.clip == before.clip &&
                                std::memcmp(&now.camera, &before.camera, sizeof now.camera) == 0
                            ? "yes" : "NO")
                    << "\n";
                shot(ripper_top(), ripper_tool()->surface(), "ripper-after.png", then);
            });
        });
        // The same from Character Creation, in Game 1:1 and before it was ever composed.
        steps.push_back([this](Then then) {
            app.run_command("tools.character-editor");
            wait_until([] { return char_tool() != nullptr; }, [this, then] {
                std::string error;
                if (!char_tool() || !char_tool()->build(0, error)) {
                    log << "Character Creation: " << error << "\n";
                    return then();
                }
                wait_until([] { return char_tool()->live() && !char_tool()->busy(); }, [this, then] {
                    const auto start = Clock::now();
                    open_photo_window(char_top(), char_tool()->photo());
                    wait_until([] { return photo_tool() && photo_tool()->surface()->has_model() && !photo_tool()->loading_poses(); }, [this, then, start] {
                        log << "from Character Creation after " << ms_since(start) << " ms, " << photo_tool()->poses().size() << " poses\n";
                        place_photo_window(60, 60, 1360, 900);
                        shot(photo_top(), photo_tool()->surface(), "photo-creation.png", [this, then] {
                            photo_tool()->set_background(Backing::Clear);
                            photo_tool()->pick_light(2);
                            save("light-left.png", [this, then] {
                                photo_tool()->pick_light(3);
                                save("light-right.png", [this, then] { file_window(then); });
                            });
                        });
                    }, 300000);
                }, 180000);
            }, 60000);
        });
    }
};

std::unique_ptr<PhotoTour> g_tour;

} // namespace

void start_photo_tour(App& app, const std::string& dir) { g_tour = std::make_unique<PhotoTour>(app, dir); }
void stop_photo_tour() { g_tour.reset(); }

} // namespace castlemist::shell
