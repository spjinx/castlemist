/// @file
/// @brief What Export a piece asks of the app (castlemist/ui/shell_map_piece.h).

#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_piece.h"
#include "castlemist/ui/shell_map_window.h"

#include "detail/app_state.h"
#include "detail/homestead_open.h"
#include "detail/map_window.h"

namespace castlemist::ui::shell {

MapPieceTool::Host MapPieceTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.words = [](uint32_t file) { return map_export_everything() ? std::string("all") : mapwin_state_words(file); };
    h.homestead = [](uint32_t file) { return homestead_on_map(file); };
    h.map_name = [](uint32_t file) { return map_names().file_name(file); };
    h.camera = [](uint32_t file, float pos[3]) {
        uint32_t open = 0;
        float ahead[3] = {};
        return map_camera(open, pos, ahead) && open == file;
    };
    h.exporting = [] { return world_export_running(); };
    h.start_export = [](uint32_t file, const world::PieceRect& r, bool to_middle, bool unity) {
        if (g_app) export_map_piece(g_app->hwnd_main, file, r, to_middle, unity);
    };
    return h;
}

void MapPieceTool::answer_folder(const std::filesystem::path& folder) {
    if (folder.empty()) return set_save_picker({});
    set_save_picker([folder]() -> std::optional<std::wstring> { return folder.wstring(); });
}

} // namespace castlemist::ui::shell
