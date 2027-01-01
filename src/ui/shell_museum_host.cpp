/// @file
/// @brief What Tools > Museum asks of the app (MuseumTool::Host).

#include "castlemist/ui/shell_museum.h"

#include "detail/app_state.h"
#include "detail/collectible_model.h"
#include "detail/entry_picture.h"
#include "detail/map_window.h"

#include "castlemist/ripper/map_picture.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui::shell {

MuseumTool::Host MuseumTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.there = [](Gw2Dat* dat, const museum::Piece& piece) { return dat ? museum::files_there(*dat, piece) : std::vector<uint32_t>{}; };
    h.picture = [](Gw2Dat* dat, museum::Kind kind, uint32_t file, int side, std::string& note) {
        if (!dat) return Picture{};
        if (kind == museum::Kind::Picture) return draw_file_icon(*dat, file, side);
        if (kind == museum::Kind::Model) return draw_file_picture(*dat, file, true, side, ripper::ListHead::None, true).picture;
        const auto tpl = castlemist::tpl::get_or_auto_load();
        if (!tpl) {
            note = "Maps are drawn once Castlemist is set up: " + menu_place("tools.setup") + ".";
            return Picture{};
        }
        return ripper::render_map_picture(*dat, file, *tpl, side);
    };
    h.model = [models = std::make_shared<CollectibleModels>()](Gw2Dat* dat, uint32_t file) {
        if (!dat) return Answer{nullptr, "The archive could not be opened."};
        CollectibleTool::Ask ask;
        ask.file = file;
        return models->load(*dat, ask);
    };
    h.open_file = [](uint32_t file) {
        if (const uint32_t base = base_of_file_id(file)) open_entry(base - 1);
    };
    h.open_map = [](uint32_t file) { open_map_window(core_window(), file); };
    return h;
}

} // namespace castlemist::ui::shell
