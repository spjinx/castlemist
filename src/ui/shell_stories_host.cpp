/// @file
/// @brief What Tools > Stories asks of the app (StoryTool::Host).

#include "castlemist/ui/shell_stories.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"
#include "detail/text_names.h"

#include "castlemist/ui/shell_map_window.h"

namespace castlemist::ui::shell {

StoryTool::Host StoryTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.source = [] { return content_tree_dat_source(); };
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? draw_file_icon(*dat, file, side) : Picture{}; };
    h.known_name = [](story::Named what, uint32_t id, const std::string& api_id) {
        const auto [type, number] = what == story::Named::Season ? std::pair{kSeasonNames, api_list_number(api_id)}
                                                                 : std::pair{what == story::Named::Story ? kStoryNames : kQuestNames, id};
        return content_name_copy(type, number).value_or(std::string());
    };
    // The names come one by one while a download runs, and the list is made again at its end.
    h.names_epoch = [was = false, ended = uint64_t(0)]() mutable {
        const bool now = names_download_active();
        ended += was && !now;
        was = now;
        return ended;
    };
    h.open_map = [](uint32_t file) { map_open(file); };
    h.open_file = [](uint32_t file) { navigate_to_file_id(file); };
    return h;
}

} // namespace castlemist::ui::shell
