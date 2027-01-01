/// @file
/// @brief CASTLEMIST_SHELL_POSE_TOUR=<dir>: the pose maker, step by step (pose_window.h).
///
/// Does what <dir>/steps.txt says, a line a step, and writes pose-tour.txt:
///
///     model 123                 opens a base id in the model viewer
///     npc Rytlock               the first of that name with a body, from the NPC catalogue, in photo mode
///     moment Sit 0.8            a clip whose name has that word (- : the rest pose), and how far into it
///     pose                      opens the pane as the Pose button does
///     turn Left elbow|90|0|0    bend, side and turn of a joint
///     pull Left hand|0.1|0|0.2  moves it: parts of the model's height to its left, forward and up
///     pick Left hand
///     hand 0 1                  which hand (0 both, 1 left, 2 right), which shape
///     mirror 0                  0 left to right, 1 right to left, 2 swap
///     dots 1 1 0                body, fingers, more
///     save NAME / load NAME
///     camera 30 5 0.9           turn and tilt in degrees, zoom
///     view a.png / panel a.png  the 3D view, the pane
///     window a.png              photo mode, or the app without it
///     photo a.png               the same pose saved by photo mode
///     leave                     closes photo mode
///     print a.stl               the same pose made into a 3D print
///     close

#include "pose_window.h"

#include "photo_window.h"
#include "print_window.h"
#include "shell_app.h"
#include "shell_win32.h"
#include "tool_windows.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_print.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace r = castlemist::render;
namespace ex = castlemist::extract;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Then = std::function<void()>;

class PoseTour {
public:
    PoseTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "pose-tour.txt");
        edge = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12;   // only a strip shows
        place_pose_window(edge, 60);
        place_print_window(edge, 60);
        std::ifstream in(dir / "steps.txt");
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] != '#') steps.push_back(line);
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }
    ~PoseTour() {
        cm::PhotoTool::ask = photo_ask;
        cm::PrintTool::ask = print_ask;
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::string> steps;
    size_t at = 0;
    int edge = 0;
    slint::Timer timer;
    decltype(cm::PhotoTool::ask) photo_ask = cm::PhotoTool::ask;
    decltype(cm::PrintTool::ask) print_ask = cm::PrintTool::ask;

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
        step(line.substr(0, gap), gap == std::string::npos ? "" : line.substr(gap + 1), [this] { wait_ms(120, [this] { next(); }); });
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

    /// The joint called @p label, or -1.
    static int joint(const std::string& label) {
        const ex::PoseEditor* pose = r::hand_pose();
        if (!pose) return -1;
        for (size_t i = 0; i < pose->rig().joints.size(); ++i)
            if (const ex::PoseJoint& j = pose->rig().joints[i]; j.handle && (j.label == label || j.name == label)) return static_cast<int>(i);
        return -1;
    }
    /// The view the steps are for: photo mode's while that is open, else the model viewer.
    static void in_view(const std::function<void()>& what, bool edits = true) {
        if (cm::PhotoTool* p = photo_tool()) p->pose_view().run(what, edits);
        else cm::viewer_pose().run(what, edits);
    }

    struct Picture {
        int w = 0, h = 0;
        std::vector<uint8_t> rgba;
        bool save(const std::filesystem::path& png) const { return w > 0 && save_png_rgba(png.string(), w, h, rgba); }
    };
    static Picture picture_of(const slint::Window& window) {
        Picture out;
        const auto px = window.take_snapshot();
        if (!px) return out;
        out.w = static_cast<int>(px->width()), out.h = static_cast<int>(px->height());
        for (const slint::Rgba8Pixel& p : *px) out.rgba.insert(out.rgba.end(), {p.r, p.g, p.b, 255});
        return out;
    }

    /// The main 3D view and its place on the screen: r::save_screenshot writes a .bmp.
    bool take_view(Picture& out, RECT& where) {
        const std::filesystem::path bmp = dir / "view.bmp";
        if (cm::PhotoTool* p = photo_tool()) {
            if (!p->surface()->save_frame(bmp.string(), where)) return false;
        } else if (!cm::save_model_view(bmp.string(), where)) {
            return false;
        }
        std::vector<uint8_t> file;
        {
            std::ifstream f(bmp, std::ios::binary);
            file.assign(std::istreambuf_iterator<char>(f), {});
        }
        std::error_code ec;
        std::filesystem::remove(bmp, ec);
        if (file.size() < 54) return false;
        const auto number = [&](size_t o) {
            int32_t v = 0;
            std::memcpy(&v, &file[o], 4);
            return v;
        };
        const int w = number(18), h = std::abs(number(22)), row = (w * 3 + 3) / 4 * 4;
        const bool up = number(22) > 0;
        const auto from = static_cast<size_t>(number(10));
        if (w <= 0 || h <= 0 || file.size() < from + static_cast<size_t>(row) * static_cast<size_t>(h)) return false;
        out.w = w, out.h = h;
        std::vector<uint8_t>& rgba = out.rgba;
        rgba.reserve(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = &file[from + static_cast<size_t>(up ? h - 1 - y : y) * static_cast<size_t>(row) + static_cast<size_t>(x) * 3];
                rgba.insert(rgba.end(), {p[2], p[1], p[0], 255});
            }
        return true;
    }

    /// Photo mode, or the app without it. Drawn anew: what is past the screen's edge is not painted.
    bool save_window(const std::filesystem::path& png) {
        Picture all = picture_of(photo_ui() ? *photo_ui() : app.ui->window()), view;
        RECT where{};
        if (all.w <= 0 || !take_view(view, where)) return false;
        POINT at{where.left, where.top};
        ScreenToClient(photo_ui() ? photo_top() : app.top, &at);
        for (int y = 0; y < view.h; ++y)
            for (int x = 0; x < view.w; ++x) {
                const int tx = at.x + x, ty = at.y + y;
                if (tx < 0 || ty < 0 || tx >= all.w || ty >= all.h) continue;
                std::memcpy(&all.rgba[(static_cast<size_t>(ty) * static_cast<size_t>(all.w) + static_cast<size_t>(tx)) * 4],
                            &view.rgba[(static_cast<size_t>(y) * static_cast<size_t>(view.w) + static_cast<size_t>(x)) * 4], 4);
            }
        return all.save(png);
    }

    /// NPC @p row of the filtered list, or the next one when that has no body, in photo mode.
    void pick_npc(int row, Then then) {
        cm::NpcTool* t = npc_tool();
        if (!t || row >= 12 || static_cast<size_t>(row) >= t->npc_count()) {
            log << "  NO SUCH NPC\n";
            return then();
        }
        t->select_npc(row, true);
        wait_until([] { return !npc_tool() || (!npc_tool()->preview_busy() && npc_tool()->preview_id()); }, [this, row, then] {
            cm::NpcTool* now = npc_tool();
            if (!now) return then();
            if (!now->surface() || !now->surface()->has_model() || now->surface()->model()->joints.size() < 40) return pick_npc(row + 1, then);
            log << "  " << now->npc_row(row).name << ": " << now->preview_note() << "\n";
            cm::PhotoSource source;
            source.name = now->npc_row(row).name;
            source.follow([]() -> castlemist::ui::ModelSurface* { return npc_tool() ? npc_tool()->surface() : nullptr; });
            open_photo_window(npc_top(), std::move(source));
            place_photo_window(edge, 60, 1200, 860);
            wait_until([] { return photo_tool() && photo_tool()->surface() && photo_tool()->surface()->has_model(); }, [this, then] {
                log << "  " << photo_tool()->poses().size() << " poses\n";
                wait_ms(500, then);
            }, 30000);
        }, 60000);
    }

    void step(const std::string& what, const std::string& rest, Then then) {
        std::vector<std::string> f;
        std::istringstream bars(rest);
        for (std::string x; std::getline(bars, x, '|');) f.push_back(x);
        f.resize(4);
        const auto number = [&](size_t i) { return static_cast<float>(std::atof(f[i].c_str())); };
        std::istringstream words(rest);
        cm::PoseTool* tool = pose_tool();
        if (what == "model") {
            const auto base = static_cast<uint32_t>(std::atoi(rest.c_str()));
            app.open_base(base);
            return wait_until([this, base] { return app.applied_base == base && cm::viewer_photo_ok(); }, [this, then] { wait_ms(1500, then); }, 120000);
        }
        if (what == "npc") {
            open_npc_window(app.top);
            return wait_until([] { return npc_tool() && !npc_tool()->busy() && !npc_tool()->reading() && !npc_tool()->groups().empty(); }, [this, rest, then] {
                place_tool_window(npc_top(), edge, 60, 1200, 860);
                npc_tool()->set_filter(rest);
                pick_npc(0, then);
            }, 900000);
        }
        if (what == "leave") {
            close_photo_window();
            return then();
        }
        if (what == "moment") {
            std::string word;
            float part = 0;
            words >> word >> part;
            in_view([&] {
                int clip = -1;
                for (int i = 0; word != "-" && i < r::animation_count() && clip < 0; ++i)
                    if (std::string(r::animation_name(i)).find(word) != std::string::npos) clip = i;
                r::set_playing(false);
                r::set_animation(clip);
                if (clip >= 0) r::set_anim_time(part * r::animation_duration(clip));
                log << "  clip " << clip << " " << r::animation_name(clip) << "\n";
            });
        } else if (what == "pose") {
            if (photo_tool()) open_pose_window(photo_top(), photo_tool()->pose_view());
            else app.run_command("tools.pose");
            return wait_until([] { return pose_tool() != nullptr; }, [this, then] {
                log << "  " << (pose_tool() && pose_tool()->state().posing ? "posing" : "NOT POSING") << "\n";
                then();
            }, 10000);
        } else if (what == "turn" || what == "pull" || what == "pick") {
            in_view([&] {
                const int j = joint(f[0]);
                ex::PoseEditor* pose = r::hand_pose();
                if (j < 0 || !pose) {
                    log << "  THERE IS NO SUCH JOINT\n";
                } else if (what == "pick") {
                    r::pick_joint(j);
                } else {
                    pose->begin_step();
                    if (what == "turn") {
                        pose->set_turn(j, {number(1), number(2), number(3)});
                    } else {
                        const float* p = pose->world()[static_cast<size_t>(j)].pos;
                        const float tall = pose->rig().height;
                        pose->pull(j, {p[0] + number(1) * tall, p[1] - number(2) * tall, p[2] - number(3) * tall});
                    }
                    const ex::PoseTurn t = pose->turn(j);
                    log << "  now " << t.bend << " " << t.side << " " << t.turn << "\n";
                }
                r::hand_pose_changed();
            });
        } else if (what == "camera") {
            float yaw = 0, pitch = 0, zoom = 1;
            words >> yaw >> pitch >> zoom;
            in_view([&] {
                r::orbit(-yaw * 3.14159265f / 180, -pitch * 3.14159265f / 180);
                r::zoom(zoom);
            });
        } else if (what == "view") {
            return wait_ms(400, [this, rest, then] {
                Picture view;
                RECT where{};
                log << (take_view(view, where) && view.save(dir / rest) ? "  ok\n" : "  FAILED\n");
                then();
            });
        } else if (what == "window") {
            return wait_ms(700, [this, rest, then] {
                log << (save_window(dir / rest) ? "  ok\n" : "  FAILED\n");
                then();
            });
        } else if (what == "panel") {
            return wait_ms(500, [this, rest, then] {
                log << (pose_ui() && picture_of(*pose_ui()).save(dir / rest) ? "  ok\n" : "  FAILED\n");
                then();
            });
        } else if (what == "photo") {
            cm::PhotoTool::ask = [path = (dir / rest).wstring()](HWND, const std::wstring&) -> std::optional<std::wstring> { return path; };
            const bool stay = photo_tool() != nullptr;
            if (!stay) {
                open_photo_window(app.top, cm::viewer_photo());
                place_photo_window(edge, 60, 1200, 860);
            }
            return wait_until([] { return photo_tool() && photo_tool()->surface() && photo_tool()->surface()->has_model(); }, [this, stay, then] {
                photo_tool()->set_size(1080, 1350);
                photo_tool()->pick_light(2);
                photo_tool()->save();
                wait_until([] { return !photo_tool() || photo_tool()->busy() == cm::PhotoTool::Busy::No; }, [this, stay, then] {
                    if (photo_tool()) log << "  " << photo_tool()->pose_name() << ": " << photo_tool()->status() << "\n";
                    if (!stay) close_photo_window();
                    then();
                }, 120000);
            }, 30000);
        } else if (what == "print") {
            cm::PrintTool::ask = [path = (dir / rest).wstring()](HWND, const std::wstring&) -> std::optional<std::wstring> { return path; };
            if (photo_tool()) {
                if (auto source = cm::print_source_of(photo_tool()->surface(), "Figure")) open_print_window(app.top, std::move(*source));
            } else {
                app.run_command("export.print3d");
            }
            const auto idle = [] { return print_tool() && print_tool()->busy() == cm::PrintTool::Busy::No; };
            return wait_until(idle, [this, idle, then] {
                if (!print_tool()) return then();
                print_tool()->make();
                wait_until(idle, [this, idle, then] {
                    log << "  " << print_tool()->result_text() << "\n  " << print_tool()->status() << "\n";
                    print_tool()->save();
                    wait_until(idle, [this, then] {
                        log << "  " << print_tool()->status() << "\n";
                        close_print_window();
                        then();
                    }, 120000);
                }, 600000);
            }, 60000);
        } else if (!tool) {
            log << "  THE PANE IS NOT OPEN\n";
        } else if (what == "hand") {
            int which = 0, shape = 0;
            words >> which >> shape;
            tool->set_hand(static_cast<cm::PoseTool::Hands>(which), static_cast<ex::HandShape>(shape));
        } else if (what == "mirror") {
            tool->mirror(static_cast<cm::PoseTool::Mirror>(std::atoi(rest.c_str())));
        } else if (what == "dots") {
            r::PoseDots d;
            words >> d.body >> d.fingers >> d.more;
            tool->set_dots(d);
        } else if (what == "save") {
            tool->save(rest, true);
            log << "  " << tool->status() << "\n";
        } else if (what == "load") {
            int row = -1;
            for (size_t i = 0; i < tool->saved().size(); ++i)
                if (tool->saved()[i].name == rest) row = static_cast<int>(i);
            tool->load(row);
            log << "  " << tool->status() << "\n";
        } else if (what == "close") {
            close_pose_window();
        } else {
            log << "  THERE IS NO SUCH STEP\n";
        }
        then();
    }
};

std::unique_ptr<PoseTour> g_tour;

} // namespace

void start_pose_tour(App& app, const std::string& dir) { g_tour = std::make_unique<PoseTour>(app, dir); }
void stop_pose_tour() { g_tour.reset(); }

} // namespace castlemist::shell
