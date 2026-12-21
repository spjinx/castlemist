/// @file
/// @brief The material viewer's reach into the classic preview pane
///        (castlemist/ui/shell_material.h, "bridge"): whether an AMAT is on show.

#include "castlemist/ui/shell_material.h"

#include "detail/app_state.h"

#include "castlemist/core/packfile.h"
#include "castlemist/format/struct_template.h"

namespace castlemist::ui::shell {

int material_doc_kind() {
    if (!g_app || !g_app->has_loaded_entry) return 0;
    const std::vector<uint8_t>& b = g_app->current_entry().decompressed;
    // The viewer's only while a template is there to read it; without one the
    // classic preview shows the bytes. available() only looks for the file: the
    // multi-megabyte parse happens on the session's worker (MaterialSession::Env::tpl).
    if (castlemist::core::is_packfile(b, "AMAT") && castlemist::tpl::available()) return 1;
    return 0;
}

std::string material_index_error() {
    return g_app ? g_app->rejected_index_reason : std::string{};
}

MaterialDocEntry material_doc_entry() {
    MaterialDocEntry e;
    e.kind = material_doc_kind();
    if (!e.kind) return e;
    e.dat_path = g_app->data_gw2.file_info.file_path;
    e.bytes = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
    return e;
}

} // namespace castlemist::ui::shell
