/// @file
/// @brief The window of Tools > Stories (tool_windows.h): ui/stories.slint over the
///        model of castlemist/ui/shell_stories.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "stories.h"  // generated from ui/stories.slint, in namespace cmstories

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_stories.h"
#include "castlemist/ui/shell_npc.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace aui = cmstories;
using std::chrono::milliseconds;
using Tool = cm::StoryTool;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct StoriesWin {
    App& app;
    slint::ComponentHandle<aui::StoriesWindow> ui = aui::StoriesWindow::create();
    WikiHook<aui::Wiki> wiki;
    StarJoin<aui::Star> star;
    std::shared_ptr<slint::VectorModel<aui::StRow>> rows = std::make_shared<slint::VectorModel<aui::StRow>>();
    std::shared_ptr<slint::VectorModel<aui::StSide>> side = std::make_shared<slint::VectorModel<aui::StSide>>();
    std::vector<std::shared_ptr<slint::VectorModel<aui::StTile>>> tiles;   ///< by block; null for one of words
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, npc_timer, size_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit StoriesWin(App& a) : app(a) {}
    ~StoriesWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<aui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    const aui::Drawn& drawn() const { return ui->global<aui::Drawn>(); }
    /// 0 on its way, 1 there, 2 none.
    /// @p w x @p h: how large the window draws it, in points. It is read larger: what stands over is cut off.
    int picture_of(uint32_t file, float w, float h, slint::Image& image) {
        if (!file) return 2;
        const Tool::Picture* p = tool->picture(file, drawn_side(ui, 2 * std::max(w, h)));
        if (!p) return 0;
        if (p->px.empty()) return 2;
        image = covering_image(ui, w, h, p->w, p->h, p->px);
        return 1;
    }

    aui::StRow row(size_t at) {
        const Tool::Row r = tool->row(at);
        aui::StRow c{};
        c.at = static_cast<int>(at);
        c.head = r.head;
        c.number = ss(r.number);
        c.name = ss(r.name);
        c.about = ss(r.about);
        c.faint = r.faint;
        c.state = picture_of(r.file, drawn().get_row_w(), drawn().get_row_h(), c.picture);
        return c;
    }

    aui::StTile tile(const Tool::Tile& t, Tool::Block::Kind kind) {
        const bool line = kind == Tool::Block::Kind::Rows;
        aui::StTile c{};
        c.name = ss(t.name);
        c.sub = ss(t.sub);
        c.about = ss(t.about);
        c.faint = t.faint;
        c.can_click = t.go != Tool::Tile::Go::Nowhere;
        c.state = picture_of(t.file, line ? drawn().get_line_w() : ui->get_tile_w(), line ? drawn().get_line_h() : drawn().get_tile_h(), c.picture);
        return c;
    }

    size_t first() const { return static_cast<size_t>(std::max(0, ui->get_first())); }

    /// Fills the rows on show; the others do not exist.
    void fill_rows() {
        const size_t from = first();
        const size_t end = std::min(tool->row_count(), from + static_cast<size_t>(std::max(0, ui->get_shown())));
        const size_t n = end > from ? end - from : 0;
        while (rows->row_count() > n) rows->erase(rows->row_count() - 1);
        const size_t had = rows->row_count();
        // From the last to the first: the pictures asked for last are read first.
        std::vector<aui::StRow> made(n);
        for (size_t i = n; i-- > 0;) made[i] = row(from + i);
        for (size_t i = 0; i < n; ++i) {
            if (i < had) rows->set_row_data(i, made[i]);
            else rows->push_back(made[i]);
        }
    }

    void picture_here(uint32_t file) {
        for (size_t i = 0; i < rows->row_count(); ++i)
            if (tool->row(first() + i).file == file) rows->set_row_data(i, row(first() + i));
        const Tool::Picked& p = tool->picked();
        if (p.any && p.file == file) show_picked_picture();
        for (size_t b = 0; b < tiles.size() && b < p.blocks.size(); ++b)
            for (size_t t = 0; tiles[b] && t < p.blocks[b].tiles.size(); ++t)
                if (p.blocks[b].tiles[t].file == file) tiles[b]->set_row_data(t, tile(p.blocks[b].tiles[t], p.blocks[b].kind));
    }

    void show_side() {
        const std::vector<Tool::SideRow> lines = tool->side();
        while (side->row_count() > lines.size()) side->erase(side->row_count() - 1);
        for (size_t i = 0; i < lines.size(); ++i) {
            const Tool::SideRow& l = lines[i];
            aui::StSide s{};
            s.kind = static_cast<int>(l.kind);
            s.at = l.at;
            s.label = ss(l.label);
            s.count = ss(cm::format_count(l.count));
            s.current = l.current;
            s.inner = l.inner;
            s.opens = l.opens;
            s.open = l.open;
            s.empty = l.count == 0;
            if (i < side->row_count()) side->set_row_data(i, s);
            else side->push_back(s);
        }
    }

    void show_picked_picture() {
        slint::Image image;
        ui->set_picked_state(picture_of(tool->picked().file, drawn().get_picked_w(), drawn().get_picked_h(), image));
        ui->set_picked_picture(image);
    }

    void show_detail() {
        const Tool::Picked& p = tool->picked();
        ui->set_current(tool->picked_row());
        const bool other = str(ui->get_picked_line()) != p.line;
        ui->set_picked(p.any);
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        show_picked_picture();
        const auto blocks = std::make_shared<slint::VectorModel<aui::StBlock>>();
        tiles.assign(p.blocks.size(), nullptr);
        for (size_t b = 0; b < p.blocks.size(); ++b) {
            aui::StBlock block{};
            block.kind = static_cast<int>(p.blocks[b].kind);
            block.text = ss(p.blocks[b].text);
            if (!p.blocks[b].tiles.empty()) {
                std::vector<aui::StTile> made;
                for (const Tool::Tile& t : p.blocks[b].tiles) made.push_back(tile(t, p.blocks[b].kind));
                tiles[b] = std::make_shared<slint::VectorModel<aui::StTile>>(std::move(made));
                block.tiles = tiles[b];
            }
            blocks->push_back(block);
        }
        ui->set_blocks(blocks);
        ui->set_can_before(p.can_before);
        ui->set_can_after(p.can_after);
        wiki.pick(p.wiki);
        star.refresh();
        if (other) ui->invoke_details_to_top();
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Side) show_side();
        if (c & Tool::Rows) {
            ui->set_count(static_cast<int>(tool->row_count()));
            ui->set_race(tool->query().race + 1);
            ui->set_order(tool->query().order + 1);
        }
        if (c & Tool::Top) {
            if (tool->typed().empty() && !search_timer.running()) ui->set_search_text({});
            ui->invoke_to_top();
            ui->invoke_reveal(tool->picked_row());
        }
        if (c & (Tool::Rows | Tool::Top)) fill_rows();
        if (c & (Tool::Rows | Tool::Status)) ui->set_empty_text(ss(tool->empty_text()));
        if (c & (Tool::Rows | Tool::Detail)) show_detail();
        ui->set_status(ss(tool->status()));
        ui->set_busy(tool->busy());
        ui->set_progress(tool->progress());
    }

    // The NPC catalogue, searched for someone. Its window may still have to open.
    void open_npc(const std::string& search) {
        open_npc_window(app.top);
        npc_timer.start(slint::TimerMode::Repeated, milliseconds(50), [this, search, tries = 0]() mutable {
            if (!npc_tool() && ++tries < 200) return;
            npc_timer.stop();
            if (!npc_tool()) return;
            npc_search_box(search);
            npc_tool()->set_filter(search);
        });
    }

    void wire() {
        wiki.join(ui->global<aui::Wiki>());
        star.join(ui->global<aui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        ui->set_rows(rows);
        ui->set_side(side);
        ui->on_side_picked([this](int kind, int at) { act([kind, at](Tool& t) { t.pick_side(static_cast<Tool::SideRow::Kind>(kind), at); }); });
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this] {
                if (tool) tool->search(str(ui->get_search_text()));
            });
        });
        ui->on_players_picked([this](int race, int order) { act([race, order](Tool& t) { t.only_for(race - 1, order - 1); }); });
        ui->on_rows_moved([this] { act([this](Tool&) { fill_rows(); }); });
        ui->on_row_picked([this](int at) { act([at](Tool& t) { t.pick(at); }); });
        ui->on_stepped([this](int by) {
            act([this, by](Tool& t) {
                t.step(by);
                ui->invoke_reveal(t.picked_row());
            });
        });
        ui->on_tile_clicked([this](int block, int at) { act([block, at](Tool& t) { t.go(static_cast<size_t>(block), static_cast<size_t>(at)); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_object(); }); });
        // Also while the window is made wider: only when that is over.
        ui->global<aui::Theme>().on_rescaled([this] {
            size_timer.start(slint::TimerMode::SingleShot, milliseconds(100), [this] {
                if (tool) fill_rows(), show_detail();
            });
        });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_stories_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_stories_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.open_lines = [](const std::string& of, std::vector<uint32_t> texts) { show_spoken_lines(of, std::move(texts)); };
        host.open_person = [this](const std::string& name) { open_npc(name); };
        host.open_object = [this](const castlemist::cschema::ContentObjectId& id) {
            if (app.content_tree) app.content_tree->show_object(id);
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_picture = [this](uint32_t file) { picture_here(file); };
        colours();
        changed(~0u);
        (void)ui->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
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
            if (g_place) place_stories_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &npc_timer}) t->stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<StoriesWin> g_stories;

} // namespace

void install_stories_window(App& app) { g_app_shell = &app; }

void open_stories_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_stories) {
        g_stories = std::make_unique<StoriesWin>(*g_app_shell);
        if (g_place) place_stories_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_stories->open();
    } else if (g_stories->top) {
        raise_tool_window(g_stories->top);
    }
}

void close_stories_window() {
    if (!g_stories) return;
    const std::unique_ptr<StoriesWin> gone = std::move(g_stories);
    gone->close();
}

HWND stories_top() { return g_stories ? g_stories->top : nullptr; }
cm::StoryTool* story_tool() { return g_stories ? g_stories->tool.get() : nullptr; }

void place_stories_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_stories) return;
    g_stories->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_stories->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void stories_search_box(const std::string& text) {
    if (!g_stories) return;
    g_stories->ui->set_search_text(ss(text));
    g_stories->tool->search(text);
}

void scroll_story_details(int percent) {
    if (g_stories) g_stories->ui->invoke_details_to(static_cast<float>(percent) / 100.0f);
}

} // namespace castlemist::shell
