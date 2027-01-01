/// @file
/// @brief The window of Tools > Guild emblem (tool_windows.h): ui/emblem.slint over
///        castlemist/ui/shell_emblem.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "emblem.h"  // generated from ui/emblem.slint, in namespace cmemblem

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_emblem.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace eui = cmemblem;
namespace rp = castlemist::ripper;
using std::chrono::milliseconds;
using Tool = cm::EmblemTool;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(int w, int h, const std::vector<uint8_t>& px) {
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    std::memcpy(buf.begin(), px.data(), std::min(px.size(), static_cast<size_t>(w) * static_cast<size_t>(h) * 4));
    return slint::Image(buf);
}

eui::EmDye dye_of(const Tool::DyeCell& d) {
    eui::EmDye out{};
    out.swatch = slint::Color::from_rgb_uint8(static_cast<uint8_t>(d.rgb >> 16), static_cast<uint8_t>(d.rgb >> 8), static_cast<uint8_t>(d.rgb));
    out.name = ss(d.name);
    return out;
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct EmblemWin {
    explicit EmblemWin(App& a) : app(a) {}
    App& app;
    slint::ComponentHandle<eui::EmblemWindow> ui = eui::EmblemWindow::create();
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;
    std::shared_ptr<slint::VectorModel<eui::EmTile>> tiles[2] = {std::make_shared<slint::VectorModel<eui::EmTile>>(),
                                                                std::make_shared<slint::VectorModel<eui::EmTile>>()};
    // A small picture on the screen, by the pixels it was made from.
    struct Shown {
        const void* from = nullptr;
        slint::Image image;
    };
    std::map<uint32_t, Shown> images[2];
    slint::Timer open_timer, theme_timer, place_timer;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    cm::Palette palette{};
    const void* owner = nullptr;   // whose character use() dresses
    std::function<std::string(const rp::Emblem&)> use;

    void use_for(const void* who, std::function<std::string(const rp::Emblem&)> fn) {
        owner = who;
        use = std::move(fn);
        ui->set_can_use(use != nullptr);
    }

    /// The tool is called after the event, never from inside a Slint callback.
    void later(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<eui::Theme>(), palette, icon_font_family());
        ui->set_checker(to_image(16, 16, cm::image_checker_tile(8, palette.dark)));
        if (top) cm::apply_titlebar(top);
    }

    eui::EmTile tile(bool foreground, uint32_t id) {
        eui::EmTile t{};
        t.id = static_cast<int>(id);
        t.name = ss(id == Tool::kNone ? std::string("None") : std::to_string(id));
        const cm::ImagePixels p = tool->thumb(foreground, id);
        t.ready = p.valid();
        if (t.ready) {
            const float side = ui->global<eui::Drawn>().get_tile();
            Shown& s = images[foreground][id];
            if (s.from != p.rgba.get()) s = {p.rgba.get(), fitted_image(ui, side, side, p.width, p.height, *p.rgba)};
            t.picture = s.image;
        }
        return t;
    }

    // @p again: other numbers. Else only the rows whose picture is new, so the list stays where it is.
    void show_tiles(bool foreground, bool again) {
        slint::VectorModel<eui::EmTile>& model = *tiles[foreground];
        const std::vector<uint32_t>& ids = tool->shown(foreground);
        if (again || model.row_count() != ids.size()) {
            std::vector<eui::EmTile> rows;
            for (const uint32_t id : ids) rows.push_back(tile(foreground, id));
            model.set_vector(std::move(rows));
        } else {
            for (size_t i = 0; i < ids.size(); ++i) {
                const cm::ImagePixels p = tool->thumb(foreground, ids[i]);
                if (p.valid() && images[foreground][ids[i]].from != p.rgba.get()) model.set_row_data(i, tile(foreground, ids[i]));
            }
        }
        const size_t all = tool->total(foreground);
        const std::string count = all == 0 ? std::string() : std::to_string(all);
        if (foreground) ui->set_emblem_count(ss(count));
        else ui->set_background_count(ss(count));
    }

    void changed(unsigned what) {
        if (!tool) return;
        if (what & (Tool::Lists | Tool::Thumbs))
            for (const bool foreground : {false, true}) show_tiles(foreground, (what & Tool::Lists) != 0);
        if (what & Tool::Picture) {
            const cm::ImagePixels& p = tool->picture();
            ui->set_picture(p.valid() ? to_image(p.width, p.height, *p.rgba) : slint::Image());
            ui->set_has_picture(p.valid());
        }
        if (what & Tool::Dyes) {
            const auto three = std::make_shared<slint::VectorModel<eui::EmDye>>();
            for (int c = 0; c < 3; ++c) three->push_back(dye_of(tool->color(c)));
            ui->set_colors(three);
            ui->set_channel(tool->channel());
            const auto all = std::make_shared<slint::VectorModel<eui::EmDye>>();
            for (const Tool::DyeCell& d : tool->dyes()) all->push_back(dye_of(d));
            ui->set_dyes(all);
            ui->set_dye_current(tool->dye_current());
            ui->set_every_dye(tool->every_dye());
        }
        if (what & Tool::State) {
            ui->set_ready(tool->ready());
            ui->set_background_id(tool->ready() ? static_cast<int>(tool->emblem().background) : -1);
            ui->set_emblem_id(tool->ready() ? static_cast<int>(tool->emblem().foreground) : -1);
            ui->set_flips(tool->emblem().flips);
            ui->set_solid(tool->solid());
            ui->set_under(static_cast<int>(tool->under()));
            ui->set_can_go_back(tool->can_go_back());
            ui->set_looking(tool->looking());
            ui->set_place(tool->shown_on());
            ui->set_model_ready(tool->model_ready());
            place_model();
        }
        if (what & Tool::Status) ui->set_status(ss(tool->status()));
    }

    /// The native 3D view over its place in the window.
    void place_model() {
        castlemist::ui::ModelSurface* s = tool ? tool->surface() : nullptr;
        if (!s || !top) return;
        const float k = ui->window().scale_factor();
        const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
        const RECT r{px(ui->get_host_x()) + 1, px(ui->get_host_y()) + 1, px(ui->get_host_x() + ui->get_host_w()) - 1,
                     px(ui->get_host_y() + ui->get_host_h()) - 1};
        if (IsIconic(top) || !tool->model_ready() || r.right - r.left < 8 || r.bottom - r.top < 8) return s->hide();
        s->place(r);
    }

    void wire() {
        const auto places = std::make_shared<slint::VectorModel<slint::SharedString>>();
        places->push_back("Picture");
        for (const rp::EmblemModel& m : rp::kEmblemModels) places->push_back(ss(m.name));
        ui->set_places(places);
        ui->on_place_picked([this](int i) { later([i](Tool& e) { e.show_on(i); }); });
        ui->set_backgrounds(tiles[0]);
        ui->set_emblems(tiles[1]);
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_emblem_window(); }); });
        ui->on_searched([this](bool foreground, slint::SharedString t) { later([foreground, t = str(t)](Tool& e) { e.set_search(foreground, t); }); });
        ui->on_picked([this](bool foreground, int id) { later([foreground, id](Tool& e) { e.pick(foreground, static_cast<uint32_t>(id)); }); });
        ui->on_flip([this](int bit) { later([bit](Tool& e) { e.flip(static_cast<rp::EmblemFlip>(bit)); }); });
        ui->on_channel_picked([this](int c) { later([c](Tool& e) { e.set_channel(c); }); });
        ui->on_dye_picked([this](int i) { later([i](Tool& e) { e.pick_dye(i); }); });
        ui->on_dye_searched([this](slint::SharedString t) { later([t = str(t)](Tool& e) { e.set_dye_search(t); }); });
        ui->on_every_dye_toggled([this] { later([](Tool& e) { e.set_every_dye(!e.every_dye()); }); });
        ui->on_solid_toggled([this] { later([](Tool& e) { e.set_solid(!e.solid()); }); });
        ui->on_under_picked([this](int i) { later([i](Tool& e) { e.set_under(static_cast<cm::EmblemUnder>(i)); }); });
        ui->on_random([this] { later([](Tool& e) { e.random(); }); });
        ui->on_back([this] { later([](Tool& e) { e.back(); }); });
        ui->on_save([this] { later([](Tool& e) { e.save(); }); });
        ui->on_copy([this] { later([](Tool& e) { e.copy(); }); });
        ui->on_use([this] {
            later([this](Tool& e) {
                if (use && e.ready()) ui->set_status(ss(use(e.emblem())));
            });
        });
        ui->on_look_up([this](slint::SharedString name) { later([name = str(name)](Tool& e) { e.look_up(name); }); });
        ui->global<eui::Theme>().on_rescaled([this] {
            later([this](Tool&) {
                for (auto& kept : images) kept.clear();
                changed(Tool::Lists);
            });
        });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_emblem_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        tool = std::make_unique<Tool>(nullptr, Tool::app_host());
        tool->on_change = [this](unsigned c) { changed(c); };
        colours();
        const auto error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            if (state == slint::RenderingState::BeforeRendering) place_model();
        });
        place_timer.start(slint::TimerMode::Repeated, milliseconds(error ? 16 : 100), [this] { place_model(); });
        ui->show();
        tool->start();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            tool->set_window(top);
            SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_emblem_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette, and File > Open the archive, under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
            if (tool) tool->tick();
        });
    }

    void close() {
        *alive = false;
        open_timer.stop();
        theme_timer.stop();
        place_timer.stop();
        tool.reset();   // its 3D view goes before its window
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<EmblemWin> g_emblem;

} // namespace

void install_emblem_window(App& app) { g_app_shell = &app; }

void open_emblem_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (g_emblem) {
        if (g_emblem->top) raise_tool_window(g_emblem->top);
        return;
    }
    g_emblem = std::make_unique<EmblemWin>(*g_app_shell);
    if (g_place) place_emblem_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
    g_emblem->open();
}

void open_emblem_window_for(const void* owner, const rp::Emblem& now, std::function<std::string(const rp::Emblem&)> use) {
    open_emblem_window();
    if (!g_emblem) return;
    g_emblem->use_for(owner, std::move(use));
    if (g_emblem->tool) g_emblem->tool->start_with(now);
}

const slint::Window* emblem_ui() { return g_emblem ? &g_emblem->ui->window() : nullptr; }

void emblem_put_on() {
    if (g_emblem) g_emblem->ui->invoke_use();
}

void forget_emblem_owner(const void* owner) {
    if (g_emblem && g_emblem->owner == owner) g_emblem->use_for(nullptr, nullptr);
}

slint::Image emblem_image(const std::shared_ptr<const std::vector<uint8_t>>& rgba, int side) {
    if (!rgba) return {};
    std::vector<uint8_t> px = *rgba;
    rp::solid_emblem(px);
    const auto fits = castlemist::ui::fit_picture(rp::kEmblemSize, rp::kEmblemSize, std::move(px), side, side);
    return to_image(fits.w, fits.h, fits.px);
}

void close_emblem_window() {
    if (!g_emblem) return;
    g_emblem->close();
    g_emblem.reset();
}

HWND emblem_top() { return g_emblem ? g_emblem->top : nullptr; }
cm::EmblemTool* emblem_tool() { return g_emblem ? g_emblem->tool.get() : nullptr; }

void place_emblem_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_emblem) return;
    g_emblem->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_emblem->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
