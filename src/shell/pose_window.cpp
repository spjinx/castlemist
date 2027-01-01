/// @file
/// @brief The pose maker's panel (pose_window.h): ui/pose.slint and the glue to PoseTool.

#include "pose_window.h"

#include "pose.h"  // generated from ui/pose.slint, in namespace cmpose
#include "shell_swap.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/theme.h"

#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace r = castlemist::render;
using std::chrono::milliseconds;
using Tool = cm::PoseTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}

template <typename T>
void put(const std::shared_ptr<slint::VectorModel<T>>& model, size_t row, T value) {
    if (model->row_data(row) != std::optional<T>(value)) model->set_row_data(row, value);
}

std::optional<POINT> g_place;   // where the next one opens

struct PoseWin {
    slint::ComponentHandle<cmpose::PoseWindow> ui = cmpose::PoseWindow::create();
    HWND top = nullptr, owner = nullptr;
    std::unique_ptr<Tool> tool;
    cm::PoseView view;
    std::vector<Tool::Saved> listed;
    std::string asked;       // the name there is a pose of already
    slint::Timer wait, tick;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    cm::Palette palette{};
    std::shared_ptr<slint::VectorModel<bool>> on = std::make_shared<slint::VectorModel<bool>>(std::vector<bool>{false, false, false});
    std::shared_ptr<slint::VectorModel<int>> value = std::make_shared<slint::VectorModel<int>>(std::vector<int>{0, 0, 0});
    std::shared_ptr<slint::VectorModel<int>> low = std::make_shared<slint::VectorModel<int>>(std::vector<int>{0, 0, 0});
    std::shared_ptr<slint::VectorModel<int>> high = std::make_shared<slint::VectorModel<int>>(std::vector<int>{0, 0, 0});

    void apply_theme() {
        const auto& t = ui->global<cmpose::Theme>();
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

    void changed() {
        if (!tool) return;
        const Tool::State& s = tool->state();
        ui->set_ok(s.ok);
        ui->set_posing(s.posing);
        ui->set_can_bring_back(s.can_bring_back);
        ui->set_can_undo(s.can_undo);
        ui->set_can_redo(s.can_redo);
        ui->set_pose_changed(s.changed);
        ui->set_limits(s.limits);
        ui->set_feet_stay(s.feet_stay);
        if (s.posing) {   // the sections stay as they were while no pose is on show
            ui->set_has_sides(s.sides);
            ui->set_has_fingers(s.fingers);
            ui->set_has_more(s.more);
            ui->set_has_feet(s.feet);
        }
        ui->set_dots_body(s.dots.body);
        ui->set_dots_fingers(s.dots.fingers);
        ui->set_dots_more(s.dots.more);
        ui->set_joint(ss(s.joint));
        for (size_t i = 0; i < 3; ++i) {
            put(low, i, s.sliders[i].low);
            put(high, i, s.sliders[i].high);
            put(value, i, s.sliders[i].value);
            put(on, i, s.sliders[i].on);
        }
        ui->set_status(ss(tool->status()));
        ui->set_asking(!asked.empty());
        if (tool->saved() != listed) {
            listed = tool->saved();
            std::vector<cmpose::SavedPoseRow> rows;
            for (const Tool::Saved& one : listed) {
                cmpose::SavedPoseRow row{};
                row.label = ss(one.name);
                row.detail = ss(one.model);
                rows.push_back(row);
            }
            ui->set_saved(std::make_shared<slint::VectorModel<cmpose::SavedPoseRow>>(rows));
            ui->set_saved_count(static_cast<int>(listed.size()));
        }
    }

    void save(const std::string& name, bool replace) {
        asked.clear();
        if (tool->save(name, replace) == Tool::Kept::Ask) asked = name;
        changed();
    }

    void ready() {
        tool = std::make_unique<Tool>(view, cm::poses_folder());
        tool->on_change = [this] { changed(); };
        if (view.name) ui->set_subject(ss(view.name()));
        // A pose that made room for a clip is offered first; else this moment is the one to bend.
        if (!tool->state().posing && !tool->state().can_bring_back) tool->start();
        changed();
        tick.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
            if (owner && !IsWindow(owner)) return slint::invoke_from_event_loop([] { close_pose_window(); });
            tool->poll();
            const cm::Palette p = cm::palette();   // View > Theme
            if (p.bg == palette.bg && p.text == palette.text && p.accent == palette.accent && p.dark == palette.dark) return;
            palette = p;
            apply_theme();
            cm::apply_titlebar(top);
        });
    }

    void wire() {
        ui->set_axis_on(on);
        ui->set_axis_value(value);
        ui->set_axis_low(low);
        ui->set_axis_high(high);
        const auto act = [this](std::function<void(Tool&)> fn) {
            slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
                if (!weak.lock() || !tool) return;
                asked.clear();
                fn(*tool);
            });
        };
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_pose_window(); }); });
        ui->on_start([act] { act([](Tool& t) { t.start(); }); });
        ui->on_bring_back([act] { act([](Tool& t) { t.bring_back(); }); });
        ui->on_undo([act] { act([](Tool& t) { t.undo(); }); });
        ui->on_redo([act] { act([](Tool& t) { t.redo(); }); });
        ui->on_axis_moved([this](int axis, int degrees) {
            if (tool) tool->set_slider(axis, degrees);
        });
        ui->on_reset_joint([act] { act([](Tool& t) { t.reset_joint(); }); });
        ui->on_reset_all([act] { act([](Tool& t) { t.reset_all(); }); });
        ui->on_mirror([act](int how) { act([how](Tool& t) { t.mirror(static_cast<Tool::Mirror>(how)); }); });
        ui->on_limits_toggled([act] { act([](Tool& t) { t.set_limits(!t.state().limits); }); });
        ui->on_feet_toggled([act] { act([](Tool& t) { t.set_feet_stay(!t.state().feet_stay); }); });
        ui->on_dots_toggled([act](int which) {
            act([which](Tool& t) {
                r::PoseDots d = t.state().dots;
                bool& one = which == 0 ? d.body : which == 1 ? d.fingers : d.more;
                one = !one;
                t.set_dots(d);
            });
        });
        ui->on_hand_picked([act](int which, int shape) {
            act([which, shape](Tool& t) { t.set_hand(static_cast<Tool::Hands>(which), static_cast<castlemist::extract::HandShape>(shape)); });
        });
        ui->on_load([act](int row) { act([row](Tool& t) { t.load(row); }); });
        ui->on_save([this, act](slint::SharedString name) { act([this, name = str(name)](Tool&) { save(name, false); }); });
        ui->on_replace([this, weak = std::weak_ptr<bool>(alive)](bool yes) {
            slint::invoke_from_event_loop([this, weak, yes] {
                if (!weak.lock() || !tool) return;
                if (yes && !asked.empty()) return save(std::string(asked), true);
                asked.clear();
                changed();
                ui->set_status("");
            });
        });
        ui->on_open_folder([act] {
            act([](Tool& t) {
                std::error_code ec;
                std::filesystem::create_directories(t.folder(), ec);
                ShellExecuteW(nullptr, L"open", t.folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            });
        });
    }

    // Beside its owner where the screen has room, else over its left edge. `size` gets no higher than the screen.
    POINT place(SIZE& size) const {
        MONITORINFO m{};
        m.cbSize = sizeof m;
        GetMonitorInfoW(MonitorFromWindow(owner ? owner : top, MONITOR_DEFAULTTONEAREST), &m);
        const RECT& w = m.rcWork;
        size.cy = std::min(size.cy, w.bottom - w.top);
        RECT o{};
        if (!owner || !GetWindowRect(owner, &o)) return {80, w.top};
        LONG x = o.right;
        if (x + size.cx > w.right) x = o.left - size.cx >= w.left ? o.left - size.cx : std::max(o.left, w.left) + 12;
        return {x, std::clamp(o.top + 60, w.top, std::max(w.top, w.bottom - size.cy))};
    }

    void open() {
        palette = cm::palette();
        apply_theme();
        ui->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
        ui->show();
        wait.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            wait.stop();
            top = h;
            make_window_opaque(top);
            if (owner && owner != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
            set_window_icon(top);
            cm::apply_titlebar(top);
            if (!g_place) {
                RECT now{};
                GetWindowRect(top, &now);
                SIZE size{now.right - now.left, now.bottom - now.top};
                const POINT at = place(size);
                SetWindowPos(top, nullptr, at.x, at.y, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            ready();
        });
    }

    void close() {
        *alive = false;
        wait.stop();
        tick.stop();
        tool.reset();   // the dots go
        ui->hide();
    }
};

std::unique_ptr<PoseWin> g_pose;

} // namespace

void open_pose_window(HWND owner, cm::PoseView view) {
    close_pose_window();
    g_pose = std::make_unique<PoseWin>();
    g_pose->owner = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    g_pose->view = std::move(view);
    g_pose->wire();
    g_pose->ui->window().on_close_requested([] {
        slint::invoke_from_event_loop([] { close_pose_window(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    });
    if (g_place) place_pose_window(g_place->x, g_place->y);
    g_pose->open();
}

void close_pose_window() {
    if (!g_pose) return;
    const std::unique_ptr<PoseWin> gone = std::move(g_pose);
    gone->close();
    if (gone->owner && IsWindow(gone->owner)) SetFocus(gone->owner);
}

void close_pose_of(HWND owner) {
    if (g_pose && owner && g_pose->owner == owner) close_pose_window();
}

HWND pose_top() { return g_pose ? g_pose->top : nullptr; }
const slint::Window* pose_ui() { return g_pose ? &g_pose->ui->window() : nullptr; }
cm::PoseTool* pose_tool() { return g_pose ? g_pose->tool.get() : nullptr; }

void place_pose_window(int x, int y) {
    g_place = POINT{x, y};
    if (g_pose) g_pose->ui->window().set_position(slint::PhysicalPosition({x, y}));
}

} // namespace castlemist::shell
