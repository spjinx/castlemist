/// @file
/// @brief The window of Map Window > Export a piece (piece_window.h).

#include "piece_window.h"

#include "map_piece.h"  // generated from ui/map_piece.slint, in namespace cmpiece
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_piece.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <utility>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
using std::chrono::milliseconds;
using Tool = cm::MapPieceTool;
using Pixels = slint::SharedPixelBuffer<slint::Rgba8Pixel>;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

struct PieceWin {
    slint::ComponentHandle<cmpiece::MapPieceWindow> ui = cmpiece::MapPieceWindow::create();
    HWND top = nullptr, owner = nullptr;
    std::unique_ptr<Tool> tool;
    slint::Timer start, tick;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    cm::Palette palette{};
    float camera[5] = {};
    bool panning = false;
    float last_x = 0, last_y = 0;
    float wheel = 0;

    void later(std::function<void()> fn) {
        slint::invoke_from_event_loop([weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock()) fn();
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<cmpiece::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    /// Where everything lies in the pane now.
    void lay() {
        const cm::PieceChooser& c = tool->chooser;
        if (const auto& v = tool->picture(); v && c.ready()) {
            ui->set_pic_x(static_cast<float>(c.px_x(v->at[0])));
            ui->set_pic_y(static_cast<float>(c.px_y(v->at[3])));
            ui->set_pic_w(static_cast<float>(c.px_x(v->at[2]) - c.px_x(v->at[0])));
            ui->set_pic_h(static_cast<float>(c.px_y(v->at[1]) - c.px_y(v->at[3])));
        }
        ui->set_has_rect(c.ready() && c.rect().has_value());
        if (c.ready() && c.rect()) {
            const auto& r = *c.rect();
            ui->set_rect_x(static_cast<float>(c.px_x(r[0])));
            ui->set_rect_y(static_cast<float>(c.px_y(r[3])));
            ui->set_rect_w(static_cast<float>(c.px_x(r[2]) - c.px_x(r[0])));
            ui->set_rect_h(static_cast<float>(c.px_y(r[1]) - c.px_y(r[3])));
            ui->set_size_text(ss(cm::piece_size_text(r)));
        }
        if (ui->get_camera() && c.ready()) {
            ui->set_camera_x(static_cast<float>(c.px_x(camera[0])));
            ui->set_camera_y(static_cast<float>(c.px_y(camera[1])));
        }
    }

    void words() {
        ui->set_map_name(ss(tool->title()));
        ui->set_reading(tool->reading());
        ui->set_ready(tool->ready());
        ui->set_has_game_picture(tool->has_picture());
        ui->set_drawing(tool->drawing());
        ui->set_holds(ss(tool->holds_text()));
        ui->set_disk(ss(tool->disk_text()));
        ui->set_cut(ss(tool->cut_text()));
        ui->set_status(ss(tool->status()));
        ui->set_warning(!tool->problem().empty() || (tool->counts() && tool->counts()->empty()));
        ui->set_can_export(tool->can_export());
    }

    void changed(unsigned what) {
        if (!tool) return;
        if (what & Tool::Picture) {
            if (const auto& v = tool->picture(); v && !v->rgba.empty()) {
                Pixels buf(static_cast<uint32_t>(v->w), static_cast<uint32_t>(v->h));
                std::memcpy(buf.begin(), v->rgba.data(), v->rgba.size());
                ui->set_picture(slint::Image(buf));
                ui->set_has_picture(true);
            }
        }
        lay();
        words();
    }

    void follow_camera() {
        uint32_t file = 0;
        float pos[3] = {}, ahead[3] = {};
        const bool on = cm::map_camera(file, pos, ahead) && file == tool->file();
        if (!on && !ui->get_camera()) return;
        ui->set_camera(on);
        if (!on || (camera[0] == pos[0] && camera[1] == pos[1] && camera[2] == ahead[0] && camera[3] == ahead[1])) return;
        camera[0] = pos[0], camera[1] = pos[1], camera[2] = ahead[0], camera[3] = ahead[1];
        ui->set_camera_turn(static_cast<float>(std::atan2(ahead[0], ahead[1]) * 180 / 3.14159265358979));   // clockwise from north
        lay();
    }

    void ready() {
        tool->on_change = [this](unsigned what) { changed(what); };
        tool->pixel_ratio = ui->window().scale_factor();
        tool->chooser.resize(ui->get_map_w(), ui->get_map_h());
        tool->start();
        words();
        tick.start(slint::TimerMode::Repeated, milliseconds(30), [this, n = 0]() mutable {
            if (!tool) return;
            tool->tick();
            if (++n % 8) return;
            if (cm::map_file_id() != tool->file())   // the Map Window went on to another map
                return (void)slint::invoke_from_event_loop([] { close_piece_window(); });
            follow_camera();
            words();   // an export that ends, a name that comes
            if (!same_palette(cm::palette(), palette)) colours();   // View > Theme
        });
    }

    void rect_moved() {
        tool->rect_changed();
        lay();
        words();
    }
    void view_moved() {
        tool->view_changed();
        lay();
    }
    void around() {
        const double m = std::atof(std::string(ui->get_size()).c_str());
        if (!(m > 0)) return ui->set_status("Type how large the piece is, in meters.");
        tool->around_camera(m);
        lay();
        words();
    }

    void wire() {
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_piece_window(); }); });
        ui->on_map_resized([this] {
            later([this] {
                tool->pixel_ratio = ui->window().scale_factor();
                tool->chooser.resize(ui->get_map_w(), ui->get_map_h());
                view_moved();
            });
        });
        ui->on_pointed([this](float x, float y) { ui->set_grip(static_cast<int>(tool->chooser.grip(x, y))); });
        ui->on_pressed([this](float x, float y, bool pan) {
            panning = pan;
            last_x = x, last_y = y;
            if (!pan) tool->chooser.press(x, y);
        });
        ui->on_dragged([this](float x, float y) {
            if (panning) {
                tool->chooser.pan(x - last_x, y - last_y);
                last_x = x, last_y = y;
                return view_moved();
            }
            if (!tool->chooser.held()) return;
            tool->chooser.move(x, y);
            rect_moved();
        });
        ui->on_released([this] {
            panning = false;
            tool->chooser.release();
            words();
        });
        ui->on_wheeled([this](float delta, float x, float y) {
            tool->chooser.zoom(delta / 60, x, y);   // Slint sends 60 for a notch
            view_moved();
        });
        ui->on_zoom_step([this](int by) {
            tool->chooser.zoom(by, ui->get_map_w() / 2, ui->get_map_h() / 2);
            view_moved();
        });
        ui->on_show_all([this] {
            tool->chooser.show_all();
            view_moved();
        });
        ui->on_show_rect([this] {
            tool->chooser.show_rect();
            view_moved();
        });
        ui->on_around([this] { later([this] { around(); }); });
        ui->on_drawing_picked([this](bool on) { later([this, on] { tool->set_drawing(on); }); });
        ui->on_export([this](bool unity) {
            later([this, unity] { tool->export_piece(ui->get_to_middle(), unity); });
        });
    }

    void open() {
        colours();
        (void)ui->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
        ui->show();
        start.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            start.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (owner && owner != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            set_window_icon(top);
            cm::apply_titlebar(top);
            ready();
        });
    }

    void close() {
        *alive = false;
        start.stop();
        tick.stop();
        ui->hide();
        tool.reset();   // waits for its worker, which stops at its next step
    }
};

std::unique_ptr<PieceWin> g_piece;
std::optional<POINT> g_place;   // where the next one opens

} // namespace

void open_piece_window(HWND owner, uint32_t map) {
    if (!map) return;
    if (g_piece && g_piece->tool->file() == map) {
        if (g_piece->top) SetForegroundWindow(g_piece->top);
        return;
    }
    close_piece_window();
    g_piece = std::make_unique<PieceWin>();
    g_piece->owner = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    g_piece->tool = std::make_unique<Tool>(map);
    g_piece->wire();
    g_piece->ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_piece_window(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    if (g_place) place_piece_window(g_place->x, g_place->y);
    g_piece->open();
}

void close_piece_window() {
    if (!g_piece) return;
    const std::unique_ptr<PieceWin> gone = std::move(g_piece);
    gone->close();
    if (gone->owner && IsWindow(gone->owner)) SetFocus(gone->owner);
}

const slint::Window* piece_ui() { return g_piece ? &g_piece->ui->window() : nullptr; }
HWND piece_top() { return g_piece ? g_piece->top : nullptr; }
cm::MapPieceTool* piece_tool() { return g_piece ? g_piece->tool.get() : nullptr; }

void place_piece_window(int x, int y) {
    g_place = POINT{x, y};
    if (g_piece) g_piece->ui->window().set_position(slint::PhysicalPosition({x, y}));
}

} // namespace castlemist::shell
