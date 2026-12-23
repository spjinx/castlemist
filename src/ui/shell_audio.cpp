/// @file
/// @brief The audio viewers' reach into the classic preview pane
///        (castlemist/ui/shell_audio.h, "bridge"): which audio document is on show,
///        and the switch that lets the main preview open sound scripts light.

#include "castlemist/ui/shell_audio.h"

#include "detail/app_state.h"

#include "castlemist/core/packfile.h"
#include "castlemist/format/struct_template.h"

namespace castlemist::ui::shell {

int audio_doc_kind() {
    if (!g_app || !g_app->has_loaded_entry) return 0;
    const std::vector<uint8_t>& b = g_app->current_entry().decompressed;
    if (castlemist::core::is_packfile(b, "ABIX")) return 1;
    if (castlemist::core::is_packfile(b, "ABNK")) return 3;
    // A script is the viewer's only while the template is there to read it; without
    // one the classic preview's text says why it did not read.
    if (castlemist::core::is_packfile(b, "AMSP") && castlemist::extract::sound_script_viewer() &&
        castlemist::tpl::get_or_auto_load())
        return 2;
    return 0;
}

AudioDocEntry audio_doc_entry() {
    AudioDocEntry e;
    e.kind = audio_doc_kind();
    if (!e.kind) return e;
    e.base = g_app->current_mft_index + 1;
    e.bytes = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
    e.dat_path = g_app->data_gw2.file_info.file_path;
    return e;
}

void audio_viewer_enable(bool on) { castlemist::extract::set_sound_script_viewer(on); }

} // namespace castlemist::ui::shell
