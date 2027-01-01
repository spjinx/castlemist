/// @file
/// @brief The window of Tools > Recipes (tool_windows.h): ui/recipes.slint over the model of
///        castlemist/ui/shell_recipes.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "recipes.h"  // generated from ui/recipes.slint, in namespace cmrecipes

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_recipes.h"

#include <chrono>
#include <cstring>
#include <memory>
#include <optional>
#include <set>

namespace castlemist::shell {
namespace {

namespace rui = cmrecipes;
using std::chrono::milliseconds;
using Tool = cm::RecipeTool;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

/// Rows made when Slint asks for them: it asks only for those on show.
template <class T>
class Rows : public slint::Model<T> {
public:
    std::function<size_t()> count;
    std::function<T(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<T> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() {
        waiting.clear();
        this->notify_reset();
    }
    /// The rows whose picture was still being read are made again.
    void pictures_came() {
        for (const size_t i : std::exchange(waiting, {}))
            if (i < row_count()) this->notify_row_changed(i);
    }
    std::set<size_t> waiting;
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct RecipesWin {
    App& app;
    slint::ComponentHandle<rui::RecipesWindow> ui = rui::RecipesWindow::create();
    WikiHook<rui::Wiki> wiki;
    StarJoin<rui::Star> star;
    std::shared_ptr<Rows<rui::RcRow>> rows = std::make_shared<Rows<rui::RcRow>>();
    std::shared_ptr<Rows<rui::RcLine>> lines = std::make_shared<Rows<rui::RcLine>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, rating_timer, copied_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    castlemist::ui::char_editor::RecentCache<slint::Image, uint64_t> images{512};   ///< by file and size
    std::pair<int, int> shown{-2, -2};   ///< the thing and the tab the lines are of
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit RecipesWin(App& a) : app(a) {}
    ~RecipesWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<rui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    const rui::Drawn& drawn() const { return ui->global<rui::Drawn>(); }
    /// @p points: how large the window draws it. @p later: told when the picture is still being read.
    slint::Image picture(uint32_t file, float points, bool& later) {
        const int side = drawn_side(ui, points);
        const uint64_t key = castlemist::ui::sized_key(file, side);
        if (const slint::Image* there = images.find(key)) return *there;
        const Tool::Picture* p = tool->picture(file, side);
        later = !p;
        if (!p) return {};
        slint::Image made = to_image(*p);
        images.put(key, made);
        return made;
    }

    rui::RcRow make_row(size_t i) {
        const Tool::Row t = tool->row(i);
        rui::RcRow r{};
        r.name = ss(t.name);
        r.line = ss(t.line);
        r.rating = ss(t.rating);
        r.tag = ss(t.tag);
        r.locked = t.locked;
        bool later = false;
        r.icon = picture(t.icon, drawn().get_row(), later);
        if (later) rows->waiting.insert(i);
        return r;
    }

    rui::RcLine make_line(size_t i) {
        const Tool::Line t = tool->line(i);
        const bool uses = tool->tab() == Tool::Tab::Uses;
        rui::RcLine r{};
        r.name = ss(t.name);
        r.count = ss(uses ? "" : t.count + " x");
        r.note = ss(uses ? t.note + ", " + t.count : t.note);
        r.depth = uses || tool->raw() ? 0 : t.depth;
        r.can_open = t.can_open;
        r.open = t.open;
        r.locked = t.locked;
        if (t.choices > 1) r.choice = ss("Recipe " + std::to_string(t.choice + 1) + " of " + std::to_string(t.choices));
        bool later = false;
        r.icon = picture(t.icon, drawn().get_line(), later);
        if (later) lines->waiting.insert(i);
        return r;
    }

    void show_side() {
        auto side = std::make_shared<slint::VectorModel<rui::RcSide>>();
        for (const Tool::SideRow& s : tool->side()) {
            rui::RcSide m{};
            m.label = ss(s.label);
            m.count = ss(cm::format_count(s.count));
            m.current = s.current;
            side->push_back(m);
        }
        ui->set_side(side);
    }

    void show_picked() {
        const Tool::Picked& p = tool->picked();
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_picked_facts(ss(p.facts));
        ui->set_picked_about(ss(p.about));
        ui->set_picked_learned(ss(p.learned));
        ui->set_picked_needs(ss(p.needs));
        ui->set_picked_also(ss(p.also));
        ui->set_picked_link(ss(p.link));
        ui->set_picked_recipe(ss(p.recipes > 1 ? "Recipe " + std::to_string(p.recipe_at + 1) + " of " + std::to_string(p.recipes) : ""));
        ui->set_can_model(p.can_model);
        ui->set_can_back(tool->can_back());
        ui->set_current(tool->picked_row());
        ui->set_made(p.made);
        ui->set_uses(static_cast<int>(p.uses));
        wiki.pick(p.wiki);
        ui->set_picked_extra(ss(p.extra));
        star.refresh();
        ui->set_picked(p.any);
        show_picture();
    }
    void show_picture() {
        bool later = false;
        ui->set_picked_icon(tool->picked().any ? picture(tool->picked().icon, drawn().get_picked(), later) : slint::Image());
    }

    void changed(unsigned c) {
        if (c & Tool::Side) show_side();
        if (c & Tool::Rows) {
            if (!tool->row_count() && tool->busy()) images = decltype(images){images.limit()};   // perhaps of another archive
            rows->reset();
        }
        if (c & (Tool::Rows | Tool::Detail)) show_picked();
        if (c & (Tool::Lines | Tool::Detail)) {
            ui->set_uses_tab(tool->tab() == Tool::Tab::Uses);
            ui->set_raw(tool->raw());
            ui->set_lines_note(ss(tool->lines_note()));
        }
        if (c & Tool::Lines) lines->reset();
        if (c & (Tool::Rows | Tool::Status)) {
            ui->set_empty_text(ss(tool->empty_text()));
            ui->set_status(ss(tool->status()));
            ui->set_progress(tool->progress());
            ui->set_busy(tool->busy());
            ui->set_marks_extra(tool->marks_extra());
        }
        if (c & Tool::Top) {
            if (tool->typed().empty() && !search_timer.running()) ui->set_search_text({});
            rating_timer.stop();
            ui->set_rating_from({});
            ui->set_rating_to({});
            if (tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
            ui->invoke_lines_to_top();
        }
    }

    /// As act(), for what shows another thing at the right: from its first line on.
    void turn(std::function<void(Tool&)> fn) {
        act([this, fn = std::move(fn)](Tool& t) {
            fn(t);
            ui->invoke_lines_to_top();
        });
    }

    void copy() {
        const std::string& link = tool->picked().link;
        if (link.empty() || !copy_text(top, std::wstring(link.begin(), link.end()))) return;   // a link is ASCII
        ui->set_copied(true);
        copied_timer.start(slint::TimerMode::SingleShot, milliseconds(1500), [this] { ui->set_copied(false); });
    }

    void wire() {
        wiki.join(ui->global<rui::Wiki>());
        star.join(ui->global<rui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        rows->count = [this] { return tool ? tool->row_count() : size_t(0); };
        rows->make = [this](size_t i) { return make_row(i); };
        ui->set_rows(rows);
        lines->count = [this] { return tool ? tool->line_count() : size_t(0); };
        lines->make = [this](size_t i) { return make_line(i); };
        ui->set_lines(lines);
        ui->on_side_picked([this](int row) {
            act([this, row](Tool& t) {
                t.pick_side(row + cm::RecipeQuery::kEvery);
                ui->invoke_to_top();
            });
        });
        // Not on every key: the list is made again.
        ui->on_search_edited([this](slint::SharedString text) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this, text] {
                if (!tool) return;
                tool->search(str(text));
                ui->invoke_to_top();
            });
        });
        ui->on_ratings_edited([this] {
            rating_timer.start(slint::TimerMode::SingleShot, milliseconds(300), [this] {
                if (!tool) return;
                tool->set_ratings(str(ui->get_rating_from()), str(ui->get_rating_to()));
                ui->invoke_to_top();
            });
        });
        ui->on_extra_toggled([this] { act([](Tool& t) { t.mark_extra(!t.marks_extra()); }); });
        ui->on_row_picked([this](int row) { turn([row](Tool& t) { t.pick(row); }); });
        ui->on_go_back([this] { turn([](Tool& t) { t.back(); }); });
        ui->on_recipe_stepped([this](int by) { turn([by](Tool& t) { t.step_recipe(by); }); });
        ui->on_tab_picked([this](bool uses) { turn([uses](Tool& t) { t.set_tab(uses ? Tool::Tab::Uses : Tool::Tab::Tree); }); });
        ui->on_raw_toggled([this] { turn([](Tool& t) { t.set_raw(!t.raw()); }); });
        ui->on_open_all([this] { act([](Tool& t) { t.open_all(); }); });
        ui->on_close_all([this] { turn([](Tool& t) { t.close_all(); }); });
        ui->on_line_picked([this](int row) { turn([row](Tool& t) { t.pick_line(static_cast<size_t>(row)); }); });
        ui->on_line_toggled([this](int row) { act([row](Tool& t) { t.toggle(static_cast<size_t>(row)); }); });
        ui->on_line_stepped([this](int row, int by) { act([row, by](Tool& t) { t.step_choice(static_cast<size_t>(row), by); }); });
        ui->on_copy_link([this] { act([this](Tool&) { copy(); }); });
        ui->on_show_model([this] { act([](Tool& t) { t.open_model(); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_object(); }); });
        ui->global<rui::Theme>().on_rescaled([this] { act([this](Tool&) { rows->reset(), lines->reset(), show_picture(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_recipes_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_recipes_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.is_model = [this](uint32_t file) {
            const uint32_t base = cm::base_of_file_id(file);
            if (!base || !app.cat) return false;
            const auto row = app.cat->row_of_base.find(base);
            return row != app.cat->row_of_base.end() && cm::is_mesh_kind(app.cat->kind_of_row(row->second));
        };
        host.open_object = [this](const castlemist::cschema::ContentObjectId& id) {
            if (app.content_tree) app.content_tree->show_object(id);
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_pictures = [this] {
            rows->pictures_came();
            lines->pictures_came();
            show_picture();
        };
        colours();
        changed(~0u);
        ui->show();
        tool->start();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_recipes_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &rating_timer, &copied_timer}) t->stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<RecipesWin> g_recipes;

} // namespace

void install_recipes_window(App& app) { g_app_shell = &app; }

void open_recipes_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_recipes) {
        g_recipes = std::make_unique<RecipesWin>(*g_app_shell);
        if (g_place) place_recipes_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_recipes->open();
    } else if (g_recipes->top) {
        raise_tool_window(g_recipes->top);
    }
}

void close_recipes_window() {
    if (!g_recipes) return;
    g_recipes->close();
    g_recipes.reset();
}

void point_at_recipes_window(float x, float y) {
    if (g_recipes) g_recipes->ui->window().dispatch_pointer_move_event(slint::LogicalPosition({x, y}));
}
HWND recipes_top() { return g_recipes ? g_recipes->top : nullptr; }
cm::RecipeTool* recipe_tool() { return g_recipes ? g_recipes->tool.get() : nullptr; }

void place_recipes_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_recipes) return;
    g_recipes->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_recipes->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void recipes_search_box(const std::string& text) {
    if (!g_recipes) return;
    g_recipes->ui->set_search_text(ss(text));
    g_recipes->tool->search(text);
    g_recipes->ui->invoke_to_top();
}

} // namespace castlemist::shell
