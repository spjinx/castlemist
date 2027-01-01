/// @file
/// @brief What Tools > Compare asks of the app (CompareTool::Host).

#include "castlemist/ui/shell_compare.h"

#include "detail/app_state.h"

#include "castlemist/format/chat_link_list.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_chat_links.h"

#include <algorithm>

namespace castlemist::ui::shell {

CompareTool::Host CompareTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.has = [](uint32_t base) { return g_app && g_app->dat_loaded && base && base <= g_app->data_gw2.mft_data_list.size() && g_app->data_gw2.mft_data_list[base - 1].size; };
    h.base_of_file = [](uint32_t file) { return base_of_file_id(file); };
    h.file_of_base = [](uint32_t base) {
        const std::vector<uint32_t> ids = file_ids_of_base(base);
        return ids.empty() ? 0 : *std::ranges::min_element(ids);
    };
    h.search = [](const std::string& text) { return name_search(text); };
    h.of_link = [](const std::string& link, std::string& why) {
        std::vector<uint32_t> out;
        const LinkSearch s = parse_link_search(link);
        if (s.by != LinkSearch::By::Link) {
            why = "This link shows no file.";
        } else if (content_map_building() || !content_map_current()) {
            why = "Still reading the game's content. Try again in a moment.";
        } else {
            for (const uint32_t file : cmap::resolve_all(chat::link_kinds()[static_cast<size_t>(s.kind)].type, s.id))
                if (const uint32_t base = base_of_file_id(file)) out.push_back(base);
        }
        return out;
    };
    h.name = [](uint32_t base) { return viewer_name(row_name(base, false)); };
    h.read = [](Gw2Dat* dat, uint32_t base, const std::function<bool()>& stop, std::string& error) -> File {
        if (!dat) {
            error = "The archive could not be read.";
            return nullptr;
        }
        castlemist::extract::CompareReadOptions o;
        o.for_view = true;
        o.stop = stop;
        return castlemist::extract::read_compare_side(*dat, base, o, error);
    };
    h.open = [](uint32_t base) { open_entry(base - 1); };
    return h;
}

} // namespace castlemist::ui::shell
