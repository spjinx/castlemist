/// @file
/// @brief CASTLEMIST_SHELL_DYES_TOUR=<dir>: the dye helper, step by step (dyes_window.h).
///
/// Does what <dir>/steps.txt says, a line a step, and writes dyes-tour.txt:
///
///     race SylvariFemale        opens Character Creation and builds it
///     wear Chest 131            a skin in a slot, an outfit's number in Outfit
///     emblem 2 40 473 673 71    a guild emblem: background, emblem and its three dyes; without numbers none
///     emblem-window a.png       the Guild emblem window for this character; its Put it on button is pressed after the picture
///     light / dark              the theme, of this run only
///     turn 180                  the character in the pane, in degrees
///     full / game               the pane's mode
///     size 1080 620             of Character Creation
///     open                      the dye helper, as its button does
///     box 0 1                   row and channel from 0; row 0 is the set
///     dye Midnight Ice          the dye of that name into the box
///     on / own / clear / undo   its buttons, and redo
///     ready 0                   a set that goes with the last dye
///     hex #A0522D
///     material 2                -1 the box's, 0 cloth, 1 leather, 2 metal
///     search blue
///     picture a.png             opens a picture of <dir>; main 0 and set use its main colours, point 0.5 0.2 clicks in it
///     drop                      the dropper, on a patch of a known colour at the edge of the screen
///     skins 2                   the page Skins, 0 all, 1 armor, 2 weapons, 3 back items; waits until all are read
///     dyes                      back to the page Dyes
///     wear-skin 0 / open-skin 0 a row of its list
///     char a.png / window a.png Character Creation, the dye helper
///     close
///
/// The characters are made up here: no account, no key and no saved look is read. Nor is the clipboard.

#include "dyes_window.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "tool_windows.h"

#include "castlemist/render/character_rig.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_emblem.h"
#include "castlemist/ui/theme.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace castlemist::shell {
namespace {

namespace ce = castlemist::ui::char_editor;
namespace chr = castlemist::render::character;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Then = std::function<void()>;

class DyesTour {
public:
    DyesTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "dyes-tour.txt");
        edge = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12;   // only a strip shows
        place_dyes_window(edge, 60);
        std::ifstream in(dir / "steps.txt");
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] != '#') steps.push_back(line);
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::string> steps;
    size_t at = 0;
    int edge = 0;
    slint::Timer timer;

    void next() {
        log.flush();
        if (at >= steps.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const std::string line = steps[at++];
        const size_t gap = line.find(' ');
        log << line << "\n";
        step(line.substr(0, gap), gap == std::string::npos ? "" : line.substr(gap + 1), [this] { settle([this] { next(); }); });
    }
    void wait_ms(int ms, Then then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, Then then, int budget_ms) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(30), *poll);
        };
        (*poll)();
    }
    /// Until all that was asked for is on the character.
    void settle(Then then) {
        wait_ms(120, [this, then] {
            wait_until([] { return !char_tool() || !char_tool()->busy(); }, [this, then] { wait_ms(120, then); }, 120000);
        });
    }

    /// A window drawn anew, as what is past the screen's edge is not painted, with the .bmp @p view at @p where in it.
    static bool snapshot(const slint::Window* window, const std::filesystem::path& png, const std::filesystem::path& view = {}, POINT where = {}) {
        const auto px = window ? window->take_snapshot() : std::nullopt;
        if (!px) return false;
        const int w = static_cast<int>(px->width()), h = static_cast<int>(px->height());
        std::vector<uint8_t> rgba;
        for (const slint::Rgba8Pixel& p : *px) rgba.insert(rgba.end(), {p.r, p.g, p.b, 255});
        if (!view.empty()) {
            const HANDLE bmp = LoadImageW(nullptr, view.c_str(), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
            DIBSECTION s{};
            if (!bmp || GetObjectW(bmp, sizeof s, &s) != sizeof s || s.dsBm.bmBitsPixel < 24) return false;
            const int step = s.dsBm.bmBitsPixel / 8;
            int32_t rows = 0;   // the file's own word on it: below 0 it is stored from the top down
            std::ifstream(view, std::ios::binary).seekg(22).read(reinterpret_cast<char*>(&rows), 4);
            for (int y = 0; y < s.dsBm.bmHeight; ++y)
                for (int x = 0; x < s.dsBm.bmWidth; ++x) {
                    const int tx = where.x + x, ty = where.y + (rows < 0 ? y : s.dsBm.bmHeight - 1 - y);
                    if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
                    const auto* p = static_cast<const uint8_t*>(s.dsBm.bmBits) + static_cast<ptrdiff_t>(y) * s.dsBm.bmWidthBytes + static_cast<ptrdiff_t>(x) * step;
                    uint8_t* to = &rgba[(static_cast<size_t>(ty) * static_cast<size_t>(w) + static_cast<size_t>(tx)) * 4];
                    to[0] = p[2], to[1] = p[1], to[2] = p[0];
                }
            DeleteObject(bmp);
        }
        return save_png_rgba(png.string(), w, h, rgba);
    }

    void step(const std::string& what, const std::string& rest, Then then) {
        std::istringstream words(rest);
        ce::CharCreator* who = char_tool();
        cm::DyeHelper* helper = dyes_tool();
        if (what == "race") {
            if (!who) app.run_command("tools.character-editor");
            return wait_until([] { return char_tool() != nullptr; }, [this, rest, then] {
                ce::CharCreator* t = char_tool();
                if (!t) return then();
                place_tool_window(char_top(), edge, 60, 1360, 820);
                std::string error = "no such race";
                const auto& races = t->editor().races();
                for (size_t i = 0; i < races.size(); ++i)
                    if (races[i] == rest) t->build(static_cast<int>(i), error = {});
                wait_until([] { return !char_tool() || !char_tool()->building(); }, [this, error, then] {
                    log << (char_tool() && char_tool()->live() ? "  built\n" : "  FAILED: " + error + "\n");
                    then();
                }, 120000);
            }, 30000);
        }
        if (!who) {
            log << "  THERE IS NO CHARACTER\n";
            return then();
        }
        if (what == "wear") {
            std::string name, number;
            words >> name >> number;
            for (int i = 0; i < chr::kSlotCount; ++i)
                if (const auto slot = static_cast<chr::Slot>(i); name == chr::slot_label(slot)) {
                    ce::SlotRequest rq;
                    rq.kind = slot == chr::Slot::Outfit ? ce::SourceKind::Outfit : ce::SourceKind::Skin;
                    rq.text = number;
                    who->wear(slot, rq);
                }
        } else if (what == "emblem") {
            castlemist::character::GuildEmblem e;
            words >> e.background >> e.foreground >> e.colors[0] >> e.colors[1] >> e.colors[2];
            who->wear_emblem(e);
        } else if (what == "light" || what == "dark") {
            castlemist::ui::apply_theme(what == "light" ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);
        } else if (what == "emblem-window") {
            place_emblem_window(edge, 60, 1000, 760);
            char_emblem_window();
            return wait_until([] { return emblem_tool() && emblem_tool()->ready() && emblem_tool()->picture().valid(); }, [this, rest, then] {
                wait_ms(1500, [this, rest, then] {
                    log << (snapshot(emblem_ui(), dir / rest) ? "  saved\n" : "  FAILED\n");
                    emblem_put_on();
                    wait_ms(1500, [this, then] {
                        log << "  wears " << char_tool()->editor().emblem().foreground << "\n";
                        close_emblem_window();
                        then();
                    });
                });
            }, 60000);
        } else if (what == "turn") {
            const float rad = static_cast<float>(std::atof(rest.c_str())) * 3.14159265f / 180;
            who->set_camera(castlemist::ui::CharacterView::Camera::Free);   // the game's cameras place themselves
            if (who->mode() == ce::PaneMode::Game11) castlemist::gw2bgfxview::orbit(rad, 0);
            else if (who->model_view()) const_cast<castlemist::ui::ModelSurface*>(who->model_view())->turn(rad, 0);
        } else if (what == "full" || what == "game") {
            who->set_mode(what == "full" ? ce::PaneMode::Full : ce::PaneMode::Game11);
        } else if (what == "size") {
            int w = 0, h = 0;
            words >> w >> h;
            place_tool_window(char_top(), edge, 60, w, h);
        } else if (what == "char") {
            return wait_ms(700, [this, rest, then] {
                const std::filesystem::path view = dir / "view.bmp";
                RECT screen{};
                const bool drawn = char_tool()->save_frame(view.string(), screen);
                POINT where{screen.left, screen.top};
                ScreenToClient(char_top(), &where);
                log << (drawn && snapshot(char_ui(), dir / rest, view, where) ? "  saved\n" : "  FAILED\n");
                std::error_code ec;
                std::filesystem::remove(view, ec);
                then();
            });
        } else if (what == "open") {
            char_dye_helper();
            return wait_until([] { return dyes_tool() != nullptr; }, then, 30000);
        } else if (!helper) {
            log << "  THE DYE HELPER IS NOT OPEN\n";
        } else if (what == "box") {
            int row = 0, channel = 0;
            words >> row >> channel;
            helper->select(row, channel);
            log << "  " << helper->target_text() << "\n";
        } else if (what == "dye") {
            helper->search("");
            uint32_t id = 0;
            for (const auto& f : helper->found())
                if (f.name == rest) id = f.id;
            log << "  dye " << id << "\n";
            if (id) helper->pick(id);
        } else if (what == "on") {
            helper->put_on();
        } else if (what == "own") {
            helper->own_colour();
        } else if (what == "clear") {
            helper->clear_set();
        } else if (what == "undo") {
            helper->undo();
        } else if (what == "redo") {
            helper->redo();
        } else if (what == "ready") {
            helper->use_ready(std::atoi(rest.c_str()));
        } else if (what == "hex") {
            helper->want_text(rest);
        } else if (what == "material") {
            helper->set_material(std::atoi(rest.c_str()));
        } else if (what == "search") {
            helper->search(rest);
        } else if (what == "picture") {
            helper->open_picture((dir / rest).wstring());
            return wait_until([] { return !dyes_tool() || !dyes_tool()->reading(); }, [this, then] {
                if (dyes_tool())
                    for (const auto& m : dyes_tool()->picture().main) log << "  " << castlemist::colour::to_hex(m.rgb) << " " << m.share << "\n";
                then();
            }, 30000);
        } else if (what == "main") {
            helper->want_main(std::atoi(rest.c_str()));
        } else if (what == "set") {
            helper->set_from_picture();
        } else if (what == "point") {
            float x = 0, y = 0;
            words >> x >> y;
            helper->want_in_picture(x, y);
        } else if (what == "drop") {
            // Twelve pixels of a colour of their own at the edge of the screen, on a thread the shell's window hook is not on.
            constexpr COLORREF kPatch = RGB(0x3C, 0x78, 0xB4);
            std::atomic<bool> up{false}, over{false};
            std::thread patch([&] {
                const HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, edge, 60, 12, 12, nullptr, nullptr, nullptr, nullptr);
                ShowWindow(h, SW_SHOWNOACTIVATE);
                if (const HDC dc = GetDC(h)) {
                    const HBRUSH brush = CreateSolidBrush(kPatch);
                    const RECT all{0, 0, 12, 12};
                    FillRect(dc, &all, brush);
                    DeleteObject(brush);
                    ReleaseDC(h, dc);
                }
                GdiFlush();
                Sleep(150);
                up = true;
                while (!over) Sleep(5);
                DestroyWindow(h);
            });
            while (!up) Sleep(5);
            dyes_drop({edge + 6, 66});
            over = true;
            patch.join();
            log << "  picked " << (helper->wanted() ? castlemist::colour::to_hex(*helper->wanted()) : "nothing") << " of #3C78B4\n";
        } else if (what == "skins") {
            dyes_page(true);
            dyes_skins()->set_kind(std::atoi(rest.c_str()));
            const auto start = Clock::now();
            return wait_ms(200, [this, start, then] {
                wait_until([] { return !dyes_skins() || (dyes_skins()->progress() < 0 && (!dyes_skins()->found().empty() || dyes_skins()->empty_text().starts_with("No"))); }, [this, start, then] {
                    log << "  " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                    if (const cm::SkinFinder* f = dyes_skins()) {
                        log << "  " << f->found_in_all() << " skins " << f->empty_text() << "\n";
                        for (size_t i = 0; i < 12 && i < f->found().size(); ++i) log << "  " << f->found()[i].name << ", " << f->found()[i].what << ", " << f->found()[i].share << "\n";
                    }
                    then();
                }, 900000);
            });
        } else if (what == "dyes") {
            dyes_page(false);
        } else if (what == "wear-skin") {
            if (dyes_skins()) dyes_skins()->wear(static_cast<size_t>(std::atoi(rest.c_str()))), log << "  \"" << dyes_skins()->status() << "\"\n";
        } else if (what == "open-skin") {
            if (dyes_skins()) dyes_skins()->open(static_cast<size_t>(std::atoi(rest.c_str()))), log << "  \"" << dyes_skins()->status() << "\"\n";
        } else if (what == "window") {
            return wait_ms(300, [this, rest, then] {
                log << (snapshot(dyes_ui(), dir / rest) ? "  saved\n" : "  FAILED\n");
                then();
            });
        } else if (what == "close") {
            close_dyes_window();
        } else {
            log << "  THERE IS NO SUCH STEP\n";
        }
        if (cm::DyeHelper* now = dyes_tool(); now && !now->status().empty()) log << "  \"" << now->status() << "\"\n";
        if (cm::DyeHelper* now = dyes_tool(); now && what == "hex")
            for (size_t i = 0; i < 5 && i < now->found().size(); ++i) log << "  " << now->found()[i].name << ", " << now->found()[i].how_near << "\n";
        then();
    }
};

std::unique_ptr<DyesTour> g_tour;

} // namespace

void start_dyes_tour(App& app, const std::string& dir) { g_tour = std::make_unique<DyesTour>(app, dir); }
void stop_dyes_tour() { g_tour.reset(); }

} // namespace castlemist::shell
