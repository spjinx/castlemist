/// @file
/// @brief What Tools > Gem Store asks of the app (GemStoreTool::Host).

#include "castlemist/ui/shell_gem_store.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_tools.h"

namespace castlemist::ui::shell {

GemStoreTool::Host GemStoreTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.source = [] { return content_tree_dat_source(); };
    h.prepare = [](HWND notify) { ensure_content_map(notify); };
    // The end of a download of all names counts too: the names came one by one, unseen.
    h.names_epoch = [was = false, ended = uint64_t(0)]() mutable {
        const bool now = names_download_active();
        ended += was && !now;
        was = now;
        return ui::names_epoch() << 16 | ended;
    };
    h.known_name = [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); };
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? draw_file_icon(*dat, file, side) : Picture{}; };
    h.drawn = [](Gw2Dat* dat, uint32_t model, int side) { return dat ? draw_file_picture(*dat, model, true, side, ripper::ListHead::None).picture : Picture{}; };
    h.read_texts = [](Gw2Dat* dat, const std::vector<uint32_t>& texts) {
        std::vector<cmap::GameText> out;
        if (!dat) return out;
        cmap::GameTexts reader(cmap::text_source_of(*dat));
        for (const uint32_t t : texts) out.push_back(reader.read_lines(t));
        return out;
    };
    h.open_file = [](uint32_t file) {
        if (const uint32_t base = base_of_file_id(file)) open_entry(base - 1);
    };
    h.open_look = [](const chat::LookLink& link) {
        const ToolOpeners& o = tool_openers();
        if (o.char_editor && o.char_editor_wardrobe && open_character_editor(core_window())) o.char_editor_wardrobe(link);
    };
    return h;
}

} // namespace castlemist::ui::shell
