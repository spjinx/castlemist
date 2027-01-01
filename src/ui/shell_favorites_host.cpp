/// @file
/// @brief What the favorites ask of the app (Favorites::Host, FavoritesTool::Host).

#include "castlemist/ui/shell_favorites.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"

#include "castlemist/ui/shell_bridge.h"

#include <algorithm>

namespace castlemist::ui::shell {

Favorites::Host Favorites::app_host() {
    Host h;
    h.archive = [] { return g_app && g_app->dat_loaded ? archive_generation() + 1 : uint64_t{0}; };
    h.base_of_file = [](uint32_t file) { return base_of_file_id(file); };
    h.files_of_base = [](uint32_t base) {
        std::vector<uint32_t> files = file_ids_of_base(base);
        std::ranges::sort(files);
        return files;
    };
    h.name_of_base = [](uint32_t base) {
        const RowName n = row_name(base, false);
        return n.guess || n.folder ? std::string() : n.text;
    };
    return h;
}

Favorites& favorites() {
    static Favorites one(character::default_favorites_file(), Favorites::app_host());
    return one;
}

FavoritesTool::Host FavoritesTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.picture = [](Gw2Dat* dat, uint32_t file, bool model, int side) {
        if (!dat) return Picture{};
        if (model) return draw_file_picture(*dat, file, true, side).picture;
        // The picture of a creature is its model: no image, so it is drawn.
        Picture icon = draw_file_icon(*dat, file, side);
        return icon.px.empty() ? draw_file_picture(*dat, file, true, side).picture : icon;
    };
    return h;
}

} // namespace castlemist::ui::shell
