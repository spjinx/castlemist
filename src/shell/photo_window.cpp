/// @file
/// @brief The photo mode window (photo_window.h): ui/photo.slint and the glue to PhotoTool.
///
/// Built as the other tool windows are (tool_windows.cpp): the picture is a native child laid
/// over a placeholder before every frame, and a callback that can close the window or run a
/// loop of its own waits for the next turn of the event loop.

#include "photo_window.h"

#include "pose_window.h"
#include "photo.h"  // generated from ui/photo.slint, in namespace cmphoto
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/theme.h"
#include "shell_swap.h"

#include <commctrl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace pv = castlemist::ui::preview;
using std::chrono::milliseconds;
using Tool = cm::PhotoTool;

constexpr UINT_PTR kSubclassId = 0x5048;  // 'PH'
constexpr UINT_PTR kSyncTimer = 0x5048;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}
std::string hex(uint32_t c) {
    char b[16];
    std::snprintf(b, sizeof b, "#%06X", static_cast<unsigned>(c & 0xffffff));
    return b;
}

LRESULT CALLBACK photo_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from the native picture
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, photo_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// The poses, made as the list asks for them.
class PoseRows : public slint::Model<cmphoto::PhotoPoseRow> {
public:
    std::function<const std::vector<cm::PhotoPose>*()> rows;
    size_t row_count() const override {
        const auto* r = rows ? rows() : nullptr;
        return r ? r->size() : 0;
    }
    std::optional<cmphoto::PhotoPoseRow> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const cm::PhotoPose& p = (*rows())[i];
        cmphoto::PhotoPoseRow r{};
        r.label = ss(p.label);
        r.emote = p.emote;
        if (p.clip >= 0) {
            char len[32];
            std::snprintf(len, sizeof len, "%.1f s", static_cast<double>(p.seconds));
            r.detail = ss(p.emote ? p.clip_name + "  " + len : std::string(len));
        }
        return r;
    }
    void reset() { notify_reset(); }
};

struct PhotoWin {
    slint::ComponentHandle<cmphoto::PhotoWindow> ui = cmphoto::PhotoWindow::create();
    HWND top = nullptr, owner = nullptr;
    std::unique_ptr<Tool> tool;
    cm::PhotoSource source;
    std::shared_ptr<PoseRows> poses = std::make_shared<PoseRows>();
    slint::Timer start, tick;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::function<void()> on_sync;
    cm::Palette palette{};

    void later(std::function<void()> fn) {
        slint::invoke_from_event_loop([weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock()) fn();
        });
    }

    void apply_theme() {
        const auto& t = ui->global<cmphoto::Theme>();
        t.set_dark(palette.dark);
        t.set_bg(rgb(palette.bg));
        t.set_panel(rgb(palette.panel));
        t.set_raised(rgb(palette.card));
        t.set_hairline(rgb(palette.border));
        t.set_text(rgb(palette.text));
        t.set_muted(rgb(palette.subtle));
        t.set_accent(rgb(palette.accent));
        t.set_icons(ss(icon_font_family()));
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Name) ui->set_subject(ss(tool->name()));
        if (c & Tool::Poses) {
            poses->reset();
            ui->set_poses_loading(tool->loading_poses());
        }
        if (c & (Tool::Pose | Tool::Poses)) {
            ui->set_pose(tool->pose_row());
            ui->set_pose_name(ss(tool->pose_name()));
            ui->set_has_clip(tool->has_clip());
            ui->set_playing(tool->playing());
            ui->set_frame_count(tool->frame_count());
            ui->set_frame(tool->frame());
            ui->set_by_hand(tool->by_hand());
            ui->set_pose_ok(tool->pose_ok());
        }
        if (c & Tool::Background) {
            ui->set_background_kind(static_cast<int>(tool->background()));
            ui->set_top_colour(rgb(tool->colour(0)));
            ui->set_bottom_colour(rgb(tool->colour(1)));
            ui->set_top_hex(ss(hex(tool->colour(0))));
            ui->set_bottom_hex(ss(hex(tool->colour(1))));
        }
        if (c & Tool::Light) {
            const pv::Light& l = tool->light();
            ui->set_light_preset(tool->light_preset());
            ui->set_light_turn(static_cast<int>(std::lround(l.turn)) + 180);
            ui->set_light_height(static_cast<int>(std::lround(l.height * 100)));
            ui->set_light_bright(static_cast<int>(std::lround(l.brightness * 100)));
            ui->set_light_ambient(static_cast<int>(std::lround(l.ambient * 100)));
        }
        if (c & (Tool::Look | Tool::Poses)) {
            ui->set_look_ok(tool->in_game_look_available());
            ui->set_in_game_look(tool->in_game_look());
            ui->set_at_camera_ok(tool->at_camera_available());
            ui->set_at_camera(tool->at_camera());
        }
        if (c & Tool::Size) {
            ui->set_size(tool->size_row());
            ui->set_photo_width(ss(std::to_string(tool->width())));
            ui->set_photo_height(ss(std::to_string(tool->height())));
            sync();
        }
        if (c & Tool::Soft) {
            ui->set_soft(tool->soft());
            ui->set_floor_shadow(tool->floor_shadow());
            ui->set_soft_quality(tool->soft_quality());
            ui->set_soft_status(ss(tool->soft_status()));
            ui->set_soft_progress(tool->soft_progress());
        }
        if (c & Tool::Status) {
            ui->set_status(ss(tool->status()));
            ui->set_busy(tool->busy() != Tool::Busy::No);
            ui->set_progress(tool->progress());
        }
    }

    void sync() {
        castlemist::ui::ModelSurface* s = tool ? tool->surface() : nullptr;
        if (!s || !top) return;
        const float k = ui->window().scale_factor();
        const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
        const RECT host{px(ui->get_host_x()), px(ui->get_host_y()), px(ui->get_host_x() + ui->get_host_w()),
                        px(ui->get_host_y() + ui->get_host_h())};
        if (IsIconic(top) || host.right - host.left < 8 || host.bottom - host.top < 8) return s->hide();
        s->place(tool->frame_in(host));
    }

    void ready() {
        tool = std::make_unique<Tool>(top, std::move(source));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_leave = [] { slint::invoke_from_event_loop([] { close_photo_window(); }); };
        changed(~0u);
        sync();   // its size first: the model is framed for it
        tool->start();
        tick.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
            if (tool) tool->poll();
            const cm::Palette p = cm::palette();   // View > Theme
            if (p.bg == palette.bg && p.text == palette.text && p.accent == palette.accent && p.dark == palette.dark) return;
            palette = p;
            apply_theme();
            cm::apply_titlebar(top);
        });
    }

    void wire() {
        poses->rows = [this] { return tool ? &tool->poses() : nullptr; };
        ui->set_poses(poses);
        const auto names = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const cm::PhotoLight& l : cm::photo_lights()) names->push_back(l.label);
        ui->set_light_names(names);
        const auto sizes = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const cm::PhotoSize& s : cm::photo_sizes())
            sizes->push_back(ss(std::string(s.label) + "  " + std::to_string(s.width) + " x " + std::to_string(s.height)));
        ui->set_size_names(sizes);
        const auto softs = std::make_shared<slint::VectorModel<slint::SharedString>>();
        const auto hints = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const cm::PhotoSoft& q : cm::photo_soft()) {
            softs->push_back(q.label);
            hints->push_back(q.hint);
        }
        ui->set_soft_names(softs);
        ui->set_soft_hints(hints);

        const auto act = [this](std::function<void(Tool&)> fn) {
            later([this, fn = std::move(fn)] {
                if (tool) fn(*tool);
            });
        };
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_photo_window(); }); });
        ui->on_filter_edited([act](slint::SharedString t) { act([text = str(t)](Tool& p) { p.set_filter(text); }); });
        ui->on_pose_picked([act](int row) { act([row](Tool& p) { p.pick_pose(row); }); });
        ui->on_play_toggled([act] { act([](Tool& p) { p.toggle_playing(); }); });
        ui->on_pose_open([this, act] { act([this](Tool& p) { open_pose_window(top, p.pose_view()); }); });
        ui->on_frame_moved([this](int f) {
            if (tool) tool->set_frame(f);
        });
        ui->on_turned([this](float yaw, float pitch) {
            if (tool) tool->turn(yaw, pitch);
        });
        ui->on_zoomed([this](float f) {
            if (tool) tool->zoom(f);
        });
        ui->on_view_moved([this](float x, float y) {
            if (tool) tool->move(x, y);
        });
        ui->on_view_reset([this] {
            if (tool) tool->reset_view();
        });
        ui->on_background_picked([act](int kind) { act([kind](Tool& p) { p.set_background(static_cast<Tool::Backing>(kind)); }); });
        ui->on_colour_picked([this](int which, slint::Color c) {
            if (tool) tool->set_colour(which, uint32_t(c.red()) << 16 | uint32_t(c.green()) << 8 | c.blue());
        });
        ui->on_colour_typed([this](int which, slint::SharedString t) {
            const auto c = cm::parse_colour(str(t));   // half a colour is still being typed
            if (tool && c && *c != tool->colour(which)) tool->set_colour(which, *c);
        });
        ui->on_light_picked([act](int i) { act([i](Tool& p) { p.pick_light(i); }); });
        ui->on_light_moved([this](int which, int v) {
            if (!tool) return;
            pv::Light l = tool->light();
            switch (which) {
            case 0: pv::set_turn(l, static_cast<float>(v - 180)); break;
            case 1: pv::set_height(l, static_cast<float>(v) / 100.0f); break;
            case 2: l.brightness = static_cast<float>(v) / 100.0f; break;
            default: l.ambient = static_cast<float>(v) / 100.0f; break;
            }
            tool->set_light(l);
        });
        ui->on_look_toggled([act] { act([](Tool& p) { p.set_in_game_look(!p.in_game_look()); }); });
        ui->on_at_camera_toggled([act] { act([](Tool& p) { p.set_at_camera(!p.at_camera()); }); });
        ui->on_soft_toggled([act] { act([](Tool& p) { p.set_soft(!p.soft()); }); });
        ui->on_floor_shadow_toggled([act] { act([](Tool& p) { p.set_floor_shadow(!p.floor_shadow()); }); });
        ui->on_soft_quality_picked([act](int i) { act([i](Tool& p) { p.set_soft_quality(i); }); });
        ui->on_size_picked([act](int i) {
            act([i](Tool& p) {
                const auto& all = cm::photo_sizes();
                if (i >= 0 && static_cast<size_t>(i) < all.size()) p.set_size(all[static_cast<size_t>(i)].width, all[static_cast<size_t>(i)].height);
            });
        });
        ui->on_size_typed([this](slint::SharedString w, slint::SharedString h) {
            if (!tool) return;
            const int nw = std::atoi(str(w).c_str()), nh = std::atoi(str(h).c_str());
            // What is not a size goes back to the size there is.
            tool->set_size(nw > 0 ? nw : tool->width(), nh > 0 ? nh : tool->height());
        });
        ui->on_save([act] { act([](Tool& p) { p.save(); }); });
    }

    void open() {
        palette = cm::palette();
        apply_theme();
        on_sync = [this] { sync(); };
        const auto error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            if (state == slint::RenderingState::BeforeRendering) sync();
        });
        const bool notifier = !error.has_value();
        ui->show();
        start.start(slint::TimerMode::Repeated, milliseconds(10), [this, notifier] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            start.stop();
            top = h;
            SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (owner && owner != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            set_window_icon(top);
            cm::apply_titlebar(top);
            SetWindowSubclass(top, photo_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
            SetTimer(top, kSyncTimer, notifier ? 100 : 16, nullptr);
            ready();
        });
    }

    void close() {
        *alive = false;
        start.stop();
        tick.stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            SetWindowSubclass(top, photo_proc, kSubclassId, 0);
        }
        close_pose_of(top);
        tool.reset();   // the native picture goes before its window
        ui->hide();
    }
};

std::unique_ptr<PhotoWin> g_photo;

} // namespace

void open_photo_window(HWND owner, cm::PhotoSource source) {
    close_photo_window();
    g_photo = std::make_unique<PhotoWin>();
    g_photo->owner = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    g_photo->source = std::move(source);
    g_photo->wire();
    g_photo->ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_photo_window(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    g_photo->open();
}

void close_photo_window() {
    if (!g_photo) return;
    const std::unique_ptr<PhotoWin> gone = std::move(g_photo);
    gone->close();
    if (gone->owner && IsWindow(gone->owner)) SetFocus(gone->owner);
}

void close_photo_of(HWND owner) {
    if (g_photo && owner && g_photo->owner == owner) close_photo_window();
}

HWND photo_top() { return g_photo ? g_photo->top : nullptr; }
const slint::Window* photo_ui() { return g_photo ? &g_photo->ui->window() : nullptr; }
cm::PhotoTool* photo_tool() { return g_photo ? g_photo->tool.get() : nullptr; }

void place_photo_window(int x, int y, int w, int h) {
    if (!g_photo) return;
    g_photo->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_photo->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
