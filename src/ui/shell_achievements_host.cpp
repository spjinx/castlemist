/// @file
/// @brief What Tools > Achievements asks of the app (AchievementTool::Host).

#include "castlemist/ui/shell_achievements.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"

namespace castlemist::ui::shell {

AchievementTool::Host AchievementTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.source = [] { return content_tree_dat_source(); };
    h.prepare = [](HWND notify) {
        ensure_content_map(notify);
        want_map_names();
    };
    // The end of a download of all names counts too: the names came one by one, unseen.
    h.names_epoch = [was = false, ended = uint64_t(0)]() mutable {
        const bool now = names_download_active();
        ended += was && !now;
        was = now;
        return ui::names_epoch() << 16 | ended;
    };
    h.known_name = [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); };
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? draw_file_icon(*dat, file, side) : Picture{}; };
    h.read_texts = [](Gw2Dat* dat, const std::vector<uint32_t>& texts) {
        std::vector<cmap::GameText> out;
        if (!dat) return out;
        cmap::GameTexts reader(cmap::text_source_of(*dat));
        for (const uint32_t t : texts) out.push_back(reader.read(t));
        return out;
    };
    h.map_name = [](uint32_t map) {
        const auto* m = map_names().by_id(map);
        return m ? m->name : std::string();
    };
    h.maps_serial = [] { return map_names_serial(); };
    h.open_map = [](uint32_t map, const std::array<float, 3>& pos) {
        const auto* m = map_names().by_id(map);
        if (!m || !m->file_id) return false;
        map_open_at(m->file_id, pos.data(), 400.0f);
        return true;
    };
    return h;
}

} // namespace castlemist::ui::shell
