/// @file
/// @brief CASTLEMIST_SHELL_PHOTO_TOUR=<dir>: photo mode, start to finish (photo_window.h).
///
/// Opens the Character Ripper on a fixture account (as tools_tour.cpp does, and like it never
/// with a real key: CASTLEMIST_RIPPER_FIXTURE and CASTLEMIST_KEY_DIR must be set), opens photo
/// mode from its preview, picks poses, light and backgrounds, and saves photos through the
/// tool's own Save with the file window answered by the tour. photo-tour.txt says how long each
/// step took and whether the Ripper's preview is as it was afterwards.
///
/// With no fixture it photographs models from the model viewer: those of <dir>/models.txt, a line
/// each: "base id|file name|clip|moment 0..1|options", or "npc NAME|..." for one of the NPC window. The options, after spaces: hide=N (a part),
/// shape=NAME, clear, tall, big (3840 x 3840), turn=DEGREES, mode=1..3 (plain, wire, shader), game (Game 1:1),
/// portrait=N (that many presses of the Portrait button), shading=game|own (Drawn with),
/// zoom=FACTOR, up=PARTS (moves it), light=N (a ready-made one), soft=0..2 (soft light: the same
/// picture without it as <name>-plain.png and, afterwards, <name>-after.png, and how long it takes), floor (its shadow on the floor),
/// only: no other pictures than
/// these. day: a light window, for this run only.

#include "photo_window.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "tool_windows.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_model_info.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <sstream>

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
            build();
        } else {
            steps.push_back([this](Then then) {
                hide(app.top);
                wait_ms(500, then);
            });
            build_models();
        }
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

    /// Where a window opens: at the screens' right edge, but for a strip.
    static int edge() { return GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12; }
    /// See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void hide(HWND w) {
        if (!w) return;
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        SetWindowPos(w, HWND_BOTTOM, work.left + 40, work.top + 40, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    }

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

    struct Subject {
        uint32_t base = 0;
        std::string npc;   ///< in place of base: what to look for in the NPC window
        std::string name, clip;
        float moment = 0;
        std::vector<std::string> options;
        std::string option(const std::string& key) const {
            for (const std::string& o : options)
                if (o.rfind(key + "=", 0) == 0) return o.substr(key.size() + 1);
            return {};
        }
        bool has(const char* word) const { return std::find(options.begin(), options.end(), word) != options.end(); }
    };

    /// The app's window with the model view in it.
    void main_shot(const std::string& name, Then then) {
        wait_ms(700, [this, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
            log << "window " << name << (save_window_png(app.top, (dir / name).string(), overlays) ? " ok" : " FAILED") << "\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }

    void open_model(uint32_t base, Then then) {
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base; }, [this, then] { wait_ms(1500, then); }, 60000);
    }

    void prepare(const Subject& s) {
        namespace r = castlemist::render;
        const auto parts = cm::model_parts();
        log << "\n" << s.name << ": base " << s.base << ", " << parts.size() << " parts, " << r::animation_count() << " clips\n";
        if (const std::string n = s.option("hide"); !n.empty()) cm::show_model_part(std::atoi(n.c_str()), false);
        if (const std::string n = s.option("shape"); !n.empty()) cm::set_blend_shape(n, 1.0f);
        cm::control_click(s.has("game") ? cm::Control::ModeGame : cm::Control::ModeFull);
        if (const int mode = std::atoi(s.option("mode").c_str()); mode > 0)
            cm::control_click(mode == 1 ? cm::Control::ModePlain : mode == 2 ? cm::Control::ModeWire : cm::Control::ModeShader);
        for (int n = std::atoi(s.option("portrait").c_str()); n > 0; --n) app.ui->global<ModelPortraitView>().invoke_pressed();
        if (cm::portrait_state().shown) log << "portrait button there, " << (cm::portrait_state().on ? "on" : "off") << "\n";
    }

    void photograph(const Subject& s, Then then) {
        namespace r = castlemist::render;
        const auto look = std::make_shared<r::ModelLook>(r::model_look());
        const auto camera = std::make_shared<r::Camera>(r::camera());
        const auto start = Clock::now();
        const auto& button = app.ui->global<ModelPhotoView>();
        if (!button.get_ok()) {
            log << "THE PHOTO BUTTON IS GREY\n";
            return then();
        }
        button.invoke_open();
        pictures(s, start, [=, this] {
            const r::Camera now = r::camera();
            log << "Esc closed it: " << (photo_top() ? "NO" : "yes") << " | the viewer as it was: "
                << (r::model_look() == *look && std::memcmp(&now, camera.get(), sizeof now) == 0 ? "yes" : "NO") << "\n";
            then();
        });
    }

    /// NPC @p row of those found, or the next one when that has no body, in photo mode.
    void photograph_npc(const Subject& s, int row, Then then) {
        cm::NpcTool* t = npc_tool();
        if (!t || row >= 12 || static_cast<size_t>(row) >= t->npc_count()) {
            log << s.npc << ": NO SUCH NPC\n";
            return then();
        }
        t->select_npc(row, true);
        wait_until([] { return !npc_tool() || (!npc_tool()->preview_busy() && npc_tool()->preview_id()); }, [=, this] {
            cm::NpcTool* now = npc_tool();
            if (!now) return then();
            if (!now->surface() || !now->surface()->has_model()) return photograph_npc(s, row + 1, then);
            log << "\n" << now->npc_row(row).name << ": " << now->preview_note() << "\n";
            cm::PhotoSource source;
            source.name = now->npc_row(row).name;
            source.follow([]() -> ModelSurface* { return npc_tool() ? npc_tool()->surface() : nullptr; });
            open_photo_window(npc_top(), std::move(source));
            pictures(s, Clock::now(), then);
        }, 60000);
    }

    void npc(const Subject& s, Then then) {
        if (!npc_tool()) open_npc_window(app.top);
        wait_until([] { return npc_tool() && !npc_tool()->busy() && !npc_tool()->reading() && !npc_tool()->groups().empty(); }, [=, this] {
            place_tool_window(npc_top(), edge(), 60, 1200, 860);
            hide(npc_top());
            npc_tool()->set_filter(s.npc);
            wait_ms(1500, [=, this] { photograph_npc(s, 0, then); });
        }, 180000);
    }

    /// Photo mode is open, and photographs @p s as its options say. Then it is closed.
    void pictures(const Subject& s, Clock::time_point start, Then then) {
        castlemist::ui::apply_theme(s.has("day") ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);   // nothing is saved
        using Backing = cm::PhotoTool::Backing;
        place_photo_window(edge(), 60, 1360, 900);
        wait_until([] { return photo_tool() && photo_tool()->surface() && photo_tool()->surface()->has_model(); }, [=, this] {
            log << "photo mode shows " << photo_tool()->name() << " after " << ms_since(start) << " ms, " << photo_tool()->poses().size() << " poses\n";
            place_photo_window(edge(), 60, 1360, 900);
            hide(photo_top());
            save(s.name + "-as-opened.png", [=, this] {
                if (!s.clip.empty()) pose(s.clip, s.moment);
                if (const std::string t = s.option("turn"); !t.empty()) photo_tool()->turn(static_cast<float>(std::atof(t.c_str())), 5);
                if (s.has("clear")) photo_tool()->set_background(Backing::Clear);
                if (s.has("tall")) photo_tool()->set_size(1080, 1920);
                if (s.has("big")) photo_tool()->set_size(3840, 3840);
                if (const std::string t = s.option("shading"); !t.empty()) photo_tool()->set_in_game_look(t == "game");
                if (const std::string t = s.option("zoom"); !t.empty()) photo_tool()->zoom(static_cast<float>(std::atof(t.c_str())));
                if (const std::string t = s.option("up"); !t.empty()) photo_tool()->move(0, static_cast<float>(std::atof(t.c_str())));
                if (const std::string t = s.option("light"); !t.empty()) photo_tool()->pick_light(std::atoi(t.c_str()));
                if (const std::string t = s.option("soft"); !t.empty()) return soft(s, std::atoi(t.c_str()), then);
                shot(photo_top(), photo_tool()->surface(), s.name + "-window.png", [=, this] {
                    save(s.name + ".png", [=, this] {
                        photo_tool()->key(VK_ESCAPE, false);
                        wait_ms(400, then);
                    });
                });
            });
        }, 30000);
    }

    /// The photo without soft light and with it, first after a few seconds and then when it is done.
    void soft(const Subject& s, int quality, Then then) {
        save(s.name + "-plain.png", [=, this] {
            cm::PhotoTool* p = photo_tool();
            p->set_floor_shadow(s.has("floor"));
            p->set_soft_quality(quality);
            const auto start = Clock::now();
            p->set_soft(true);
            wait_until([] { return photo_tool()->surface()->has_still() || !photo_tool()->soft_failed().empty(); }, [=, this] {
                log << "soft light: the first picture after " << ms_since(start) << " ms " << photo_tool()->soft_failed() << "\n";
                shot(photo_top(), photo_tool()->surface(), s.name + "-window.png", [=, this] {
                    slowest = 0;
                    beat = Clock::now();
                    heart.start(slint::TimerMode::Repeated, milliseconds(5), [this] {
                        slowest = std::max(slowest, ms_since(beat));
                        beat = Clock::now();
                    });
                    wait_until([] { return photo_tool()->soft_progress() < 0; }, [=, this] {
                        heart.stop();
                        log << "soft light: done after " << ms_since(start) << " ms, the window waited " << slowest << " ms at most | "
                            << photo_tool()->soft_note() << "\n";
                        save(s.name + "-soft.png", [=, this] {
                            photo_tool()->set_soft(false);
                            save(s.name + "-after.png", [=, this] {
                                photo_tool()->key(VK_ESCAPE, false);
                                wait_ms(400, then);
                            });
                        });
                    }, 600000);
                });
            }, 60000);
        });
    }

    void build_models() {
        std::vector<Subject> all;
        std::ifstream in(dir / "models.txt");
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> f;
            std::istringstream fields(line);
            for (std::string x; std::getline(fields, x, '|');) f.push_back(x);
            f.resize(5);
            Subject s;
            if (f[0].rfind("npc ", 0) == 0) s.npc = f[0].substr(4);
            else s.base = static_cast<uint32_t>(std::strtoul(f[0].c_str(), nullptr, 10));
            s.name = f[1];
            s.clip = f[2];
            s.moment = static_cast<float>(std::atof(f[3].c_str()));
            std::istringstream words(f[4]);
            for (std::string w; words >> w;) s.options.push_back(w);
            if (s.base || !s.npc.empty()) all.push_back(std::move(s));
        }
        if (all.empty()) all.push_back({123745, {}, "door", "Open", 0.5f, {}});
        for (const Subject& s : all)
            steps.push_back([this, s](Then then) {
                if (!s.npc.empty()) return npc(s, then);
                open_model(s.base, [=, this] {
                    prepare(s);
                    main_shot(s.name + "-viewer.png", [=, this] { photograph(s, then); });
                });
            });
        if (std::any_of(all.begin(), all.end(), [](const Subject& s) { return !s.option("soft").empty() || s.has("only"); })) return;
        // The toolbar in wide and narrow windows.
        for (const int width : {1600, 1400, 1100}) steps.push_back([this, width](Then then) { narrow(width, then); });
        // Without the inspector: the names beside the glyphs, as soon as they fit.
        steps.push_back([this](Then then) {
            app.ui->set_inspector_open(false);
            narrow(1425, then);
        });
        for (const int width : {1390, 1360}) steps.push_back([this, width](Then then) { narrow(width, then); });
        // Left open: it goes over to the next model, and leaves with the archive.
        const uint32_t first = all.back().base, last = all.front().base;
        steps.push_back([this, first, last](Then then) {
            open_model(first, [=, this] {
                app.ui->global<ModelPhotoView>().invoke_open();
                place_photo_window(edge(), 60, 1360, 900);
                wait_until([] { return photo_tool() && photo_tool()->surface()->has_model(); }, [=, this] {
                    place_photo_window(edge(), 60, 1360, 900);
                    hide(photo_top());
                    log << "\nopen on " << photo_tool()->name() << "\n";
                    photo_tool()->pick_light(2);
                    open_model(last, [=, this] {
                        log << "another model: " << (photo_tool() ? photo_tool()->name() + ", light " + std::to_string(photo_tool()->light_preset()) : "CLOSED") << "\n";
                        shot(photo_top(), photo_tool() ? photo_tool()->surface() : nullptr, "followed.png", [=, this] {
                            const auto start = Clock::now();
                            log << "the archive opened again: " << (cm::open_archive(cm::archive_path()) ? "yes" : "NO") << "\n";
                            wait_until([] { return photo_top() == nullptr; }, [=, this] {
                                log << "photo mode " << (photo_top() ? "IS STILL THERE" : "left") << " after " << ms_since(start) << " ms\n";
                                then();
                            }, 60000);
                        });
                    });
                }, 30000);
            });
        });
    }

    void narrow(int width, Then then) {
        SetWindowPos(app.top, nullptr, 0, 0, width, 700, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        main_shot("toolbar-" + std::to_string(width) + ".png", then);
    }

    void build() {
        using Backing = cm::PhotoTool::Backing;
        steps.push_back([this](Then then) {
            const auto start = Clock::now();
            open_photo_window(ripper_top(), ripper_tool()->photo());
            wait_until([] { return photo_tool() && photo_tool()->surface() && photo_tool()->surface()->has_model(); }, [this, then, start] {
                log << "photo mode shows the character after " << ms_since(start) << " ms\n";
                place_photo_window(edge(), 60, 1360, 900);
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
            place_photo_window(edge(), 60, 860, 560);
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
                        place_photo_window(edge(), 60, 1360, 900);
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
