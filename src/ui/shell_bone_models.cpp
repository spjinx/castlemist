/// @file
/// @brief Which models the game puts a bone scale file on, from the application's content
///        map (castlemist/ui/shell_bone_play.h, bone_scale_models).

#include "castlemist/ui/shell_bone_play.h"

#include "detail/app_state.h"

#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map.h"

namespace castlemist::ui::shell {
namespace {

/// A character: its model and its bone scales. A mount skin (cmap::CONTENT_TYPE_MOUNT_SKIN) has both too.
constexpr uint32_t kContentCharacter = 67;

} // namespace

BoneScaleModels bone_scale_models(uint32_t base) {
    BoneScaleModels out;
    if (!g_app || !g_app->dat_loaded || !base) return out;
    switch (ensure_content_map(nullptr)) {  // null: the caller asks again, nobody is told
    case CmapEnsure::Ready: break;
    case CmapEnsure::Started:
    case CmapEnsure::Building: out.state = BoneScaleModels::Building; return out;
    default: return out;
    }
    out.state = BoneScaleModels::Ready;
    std::vector<BoneScaleUser> users;
    for (uint32_t file : get_by_file_id(g_app->data_gw2, base))
        for (const castlemist::cmap::ContentRef& r : castlemist::cmap::users_of(file))
            if (r.type == kContentCharacter || r.type == castlemist::cmap::CONTENT_TYPE_MOUNT_SKIN)
                users.push_back(castlemist::cmap::resolve_all(r.type, r.id));
    out.objects = users.size();
    out.files = rank_bone_scale_models(users, [](uint32_t file) {
        const uint32_t b = get_by_base_id(g_app->data_gw2, file);
        return b && castlemist::db::lookup(b).container == "MODL";
    });
    return out;
}

} // namespace castlemist::ui::shell
