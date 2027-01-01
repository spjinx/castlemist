/// @file
/// @brief What the add-ons' controller (castlemist/ui/shell_addons.h) needs of the app: the file on show.

#include "castlemist/ui/shell_addons.h"

#include "detail/app_state.h"

namespace castlemist::ui::shell {

std::shared_ptr<const std::vector<uint8_t>> bytes_on_show() {
    if (!g_app || !g_app->has_loaded_entry || g_app->preview_request.in_flight || g_app->current_entry().decompressed.empty()) return nullptr;
    // It keeps the entry: another one that is opened gets a place of its own.
    return {g_app->current_entry_owner, &g_app->current_entry().decompressed};
}

} // namespace castlemist::ui::shell
