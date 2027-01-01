/// @file
/// @brief What Tools > All about it asks of the app (OnePageTool::Host).

#include "castlemist/ui/shell_one_page.h"

#include "detail/app_state.h"
#include "detail/collectible_model.h"
#include "detail/entry_picture.h"
#include "detail/map_window.h"

#include "castlemist/ripper/map_picture.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/world/map_markers.h"

namespace castlemist::ui::shell {

OnePageTool::Host OnePageTool::app_host() {
    const CollectibleTool::Host like = CollectibleTool::app_host();
    Host h;
    h.dat_path = like.dat_path;
    h.archive = like.archive;
    h.source = like.source;
    h.prepare = [](HWND notify) {
        want_map_names();
        ensure_content_map(notify);
    };
    h.map_ready = like.map_ready;
    h.hold_map = like.hold_map;
    h.names_epoch = [names = like.names_epoch] { return names() ^ map_names_serial() << 48; };
    h.known_name = like.known_name;
    h.maps = [serial = ~uint64_t{0}, kept = std::shared_ptr<const format::MapNames>()]() mutable {
        if (!kept || serial != map_names_serial()) {
            serial = map_names_serial();
            kept = std::make_shared<const format::MapNames>(std::vector<format::MapName>(map_names().maps()));   // a copy for the workers
        }
        return kept;
    };
    h.markers = [](Gw2Dat& dat, const std::function<bool()>& stop) { return world::read_map_markers(dat, 4, stop); };
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? draw_file_icon(*dat, file, side) : Picture{}; };
    h.map_picture = [](Gw2Dat* dat, uint32_t file, int side) {
        const auto tpl = castlemist::tpl::get_or_auto_load();
        return dat && tpl ? ripper::render_map_picture(*dat, file, *tpl, side) : Picture{};
    };
    h.model = [models = std::make_shared<CollectibleModels>()](Gw2Dat* dat, const CollectibleTool::Ask& ask) {
        if (!dat) return Answer{nullptr, "The archive could not be opened."};
        return models->load(*dat, ask);
    };
    h.open_file = like.open_file;
    h.open_map = [](uint32_t file, const Place& at) {
        if (at) map_open_at(file, at->data(), 400);
        else open_map_window(core_window(), file);
    };
    return h;
}

} // namespace castlemist::ui::shell
