/// @file
/// @brief What the World map asks of the app (castlemist/ui/shell_world_map.h).

#include "castlemist/ui/shell_map_flight.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_world_map.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"

namespace castlemist::ui::shell {

WorldMapTool::Host WorldMapTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.picture = [](Gw2Dat& dat, uint32_t file, int side) { return draw_file_icon(dat, file, side); };
    h.open_map = [](uint32_t file, const float pos[3], bool guess) { map_open_at(file, pos, 400, guess); };
    h.fly = [](uint32_t file, const float pos[3], uint32_t vista) {
        map_open_at(file, pos, 400);
        map_flight_ask(file, vista);
    };
    h.camera = []() -> std::optional<Camera> {
        Camera c;
        float ahead[3] = {};
        if (!map_camera(c.map_file, c.pos, ahead)) return std::nullopt;
        c.ahead[0] = ahead[0];
        c.ahead[1] = ahead[1];
        return c;
    };
    return h;
}

} // namespace castlemist::ui::shell
