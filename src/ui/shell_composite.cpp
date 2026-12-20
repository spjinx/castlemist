/// @file
/// @brief The composite data viewer's reach into the classic preview pane
///        (castlemist/ui/shell_composite.h, "bridge"): whether the Composite is on
///        show, and a copy of its bytes for the viewer's worker.

#include "castlemist/ui/shell_composite.h"

#include "detail/app_state.h"

#include "castlemist/core/packfile.h"

namespace castlemist::ui::shell {

bool composite_doc_open() {
    if (!g_app || !g_app->has_loaded_entry) return false;
    return castlemist::core::is_packfile(g_app->current_entry().decompressed, "cmpc");
}

CompositeDocEntry composite_doc_entry() {
    CompositeDocEntry e;
    e.open = composite_doc_open();
    if (!e.open) return e;
    e.base = g_app->current_mft_index + 1;
    e.bytes = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
    e.dat_path = g_app->data_gw2.file_info.file_path;
    return e;
}

} // namespace castlemist::ui::shell
