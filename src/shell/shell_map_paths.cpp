/// @file
/// @brief "Paths" of the Map window's Tools (shell_map_paths.h).

#include "shell_map_paths.h"
#include "shell_tools.h"
#include "shown_text.h"
#include "tool_windows.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_paths.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_npc.h"

#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

cm::MapPathWho file_who(uint32_t file) {
    cm::MapPathWho who;
    if (file == who.file) return who;
    who.file = file;
    who.name = cm::viewer_name_of_file(file);
    if (who.name.empty()) who.name = "File " + std::to_string(file);
    return who;
}

} // namespace

struct MapPathsTab::Impl {
    slint::ComponentHandle<mui::MapWindow> win;
    std::function<HWND()> hwnd;
    std::shared_ptr<slint::VectorModel<mui::PathRow>> rows = std::make_shared<slint::VectorModel<mui::PathRow>>();
    std::vector<cm::MapPathRow> rows_seen;
    uint64_t seen = 0;
    std::string said;   ///< why the number typed last is none

    explicit Impl(slint::ComponentHandle<mui::MapWindow> w) : win(std::move(w)) {}
    const mui::MapPathsUi& ui() const { return win->global<mui::MapPathsUi>(); }

    /// The wolf, the model open in the main window, and the creature picked in the NPC Catalogue.
    void pick_who(float x, float y) {
        const HWND h = hwnd ? hwnd() : nullptr;
        if (!h || !cm::map_is_open()) return;
        std::vector<cm::MapPathWho> who{cm::MapPathWho{}};
        std::vector<MenuSwitch> items{{"Wolf", false, true}};
        if (const auto files = cm::has_current_entry() ? cm::file_ids_of_base(cm::current_entry_index() + 1) : std::vector<uint32_t>{}; !files.empty()) {
            who.push_back(file_who(files.front()));
            items.push_back({"Open in the main window: " + who.back().name, false, true});
        } else {
            who.emplace_back();
            items.push_back({"The model open in the main window (none now)", false, false});
        }
        const cm::NpcTool* tool = npc_tool();
        if (const npc::NpcRecord* npc = tool ? tool->current() : nullptr) {
            cm::MapPathWho one;
            one.file = npc->model;
            one.npc = std::make_shared<npc::NpcRecord>(*npc);
            one.name = !npc->name.empty() ? npc->name : npc->codename.empty() ? "NPC " + std::to_string(npc->id) : npc->codename;
            if (const npc::Creature* page = tool->current_creature()) one.walk = page->walk, one.run = page->run, one.size = page->size;
            items.push_back({"Picked in the NPC Catalogue: " + one.name, false, true});
            who.push_back(std::move(one));
        } else {
            who.emplace_back();
            items.push_back({"The creature picked in the NPC Catalogue (none now)", false, false});
        }
        const int pick = pick_from_menu(h, items, tool_to_screen(h, win->window().scale_factor(), x, y));
        // The menu ran its own message loop: the view may be gone.
        if (pick >= 0) {
            cm::map_path_who(who[static_cast<size_t>(pick)]);
            said.clear();
            fresh();
        }
        cm::map_focus_view();
    }

    void type_file() {
        const std::string text(std::string_view(ui().get_file_text()));
        char* end = nullptr;
        const unsigned long file = std::strtoul(text.c_str(), &end, 10);
        if (end == text.c_str() || *end || !file || !cm::base_of_file_id(static_cast<uint32_t>(file))) {
            said = "There is no file with that number.";
        } else {
            said.clear();
            cm::map_path_who(file_who(static_cast<uint32_t>(file)));
            ui().set_file_text("");
            cm::map_focus_view();
        }
        fresh();
    }

    void fresh() {
        seen = 0;
        tick();
    }

    void tick() {
        const uint64_t now = cm::map_paths_stamp();
        if (now == seen) return;
        seen = now;
        const cm::MapPathsView v = cm::map_paths_view();
        ui().set_ready(v.ready);
        ui().set_who(ss(v.who));
        ui().set_drawing(v.drawing);
        ui().set_can_take_back(v.points > 0);
        ui().set_full(v.full);
        ui().set_words(ss(!said.empty()    ? said
                          : !v.ready       ? "The map is still loading."
                          : v.drawing && !v.points ? "Click on the ground where it starts."
                          : v.drawing      ? "Click for each next point. Esc ends the path."
                          : v.full         ? "Twenty paths is the most. Take one away to make another."
                          : v.rows.empty() ? "Press New path, then click on the ground. The creature walks through your points."
                                           : "Click a path to fly to it. The paths go away when you close the map."));
        ui().set_chosen(v.chosen);
        ui().set_run(v.run);
        ui().set_round(v.round);
        if (v.rows == rows_seen) return;
        rows_seen = v.rows;
        std::vector<mui::PathRow> out;
        for (const cm::MapPathRow& row : rows_seen) {
            mui::PathRow r{};
            r.name = ss(row.name);
            r.words = ss(row.words);
            r.trouble = row.trouble;
            out.push_back(r);
        }
        rows->set_vector(std::move(out));
    }

    /// Runs @p what, and the keys are the view's again.
    template <class F>
    auto then_view(F what) {
        return [this, what](auto... args) {
            what(args...);
            said.clear();
            fresh();
            cm::map_focus_view();
        };
    }
};

MapPathsTab::MapPathsTab(slint::ComponentHandle<mui::MapWindow> win) : i_(std::make_unique<Impl>(std::move(win))) {}
MapPathsTab::~MapPathsTab() = default;

void MapPathsTab::wire(std::function<HWND()> hwnd) {
    Impl* const i = i_.get();
    i->hwnd = std::move(hwnd);
    const mui::MapPathsUi& ui = i->ui();
    ui.set_rows(i->rows);
    ui.on_pick_who([i](float x, float y) { i->pick_who(x, y); });
    ui.on_type_file([i] { i->type_file(); });
    ui.on_leave([] { cm::map_focus_view(); });
    ui.on_draw(i->then_view([](bool on) { cm::map_path_draw(on); }));
    ui.on_take_back(i->then_view([] { cm::map_path_take_back(); }));
    ui.on_clear(i->then_view([] { cm::map_paths_clear(); }));
    ui.on_go(i->then_view([](int row) { cm::map_path_go(row); }));
    ui.on_pick_run(i->then_view([](bool on) { cm::map_path_run(on); }));
    ui.on_pick_round(i->then_view([](bool on) { cm::map_path_round(on); }));
    ui.on_remove(i->then_view([] { cm::map_path_remove(); }));
}

void MapPathsTab::tick(bool on) {
    cm::map_paths_show(on);
    if (on) return i_->tick();
    i_->seen = 0;
    if (i_->ui().get_drawing()) i_->ui().set_drawing(false);   // it ended with the tab
}

void MapPathsTab::forget() {
    i_->seen = 0;
    i_->said.clear();
    i_->rows_seen.clear();
    i_->rows->set_vector({});
}

} // namespace castlemist::shell
