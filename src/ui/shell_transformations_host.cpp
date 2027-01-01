/// @file
/// @brief What Tools > Transformations asks of the app (TransformationTool::Host).

#include "detail/app_state.h"
#include "detail/entry_picture.h"
#include "detail/transformation_model.h"

#include "castlemist/ripper/thumbnail.h"

namespace castlemist::ui::shell {

TransformationTool::Host TransformationTool::app_host() {
    CollectibleTool::Host like = CollectibleTool::app_host();   // the archive and the names are asked for the same way
    Host h;
    h.dat_path = std::move(like.dat_path);
    h.archive = std::move(like.archive);
    h.source = std::move(like.source);
    h.prepare = std::move(like.prepare);
    h.map_ready = std::move(like.map_ready);
    h.names_epoch = std::move(like.names_epoch);
    h.known_name = std::move(like.known_name);
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? draw_file_icon(*dat, file, side) : Picture{}; };
    h.drawn = [](Gw2Dat* dat, uint32_t body, int side) { return dat ? draw_file_picture(*dat, body, true, side, ripper::ListHead::None).picture : Picture{}; };
    h.model = [models = std::make_shared<TransformationModels>()](Gw2Dat* dat, const Ask& ask) {
        if (!dat) return Answer{nullptr, "The archive could not be opened."};
        return models->load(*dat, ask);
    };
    // Its own, as it runs beside the one above.
    h.dressed = [models = std::make_shared<TransformationModels>()](Gw2Dat* dat, const Ask& ask, int side) {
        const Answer got = dat ? models->load(*dat, ask) : Answer{};
        return got.model ? ripper::render_list_picture(*got.model, side, ripper::ListHead::None) : Picture{};
    };
    h.hold_map = std::move(like.hold_map);
    h.open_file = std::move(like.open_file);
    h.open_made = std::move(like.open_made);
    return h;
}

} // namespace castlemist::ui::shell
