/// @file
/// @brief What the dye helper's page Skins asks of the app (SkinFinder::Host).

#include "castlemist/ui/shell_skin_finder.h"

#include "detail/app_state.h"

#include <windows.h>

#include <stdexcept>

#include "castlemist/db/index_db.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/character_rig.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/shell_bridge.h"

namespace castlemist::ui::shell {

namespace {

const cmap::SkinFacts* facts_of(uint32_t skin) {
    if (!content_map_usable()) return nullptr;
    const auto it = cmap::skin_facts().find(skin);
    return it == cmap::skin_facts().end() ? nullptr : &it->second;
}

} // namespace

SkinFinder::Host SkinFinder::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return castlemist::db::bound_archive(); };
    h.kept = [] { return std::filesystem::path(cmap_cache_path()).replace_filename(L"skin_colors.bin"); };
    h.map = [] {
        if (!g_app || !g_app->dat_loaded) return Map::None;
        switch (ensure_content_map(core_window())) {
        case CmapEnsure::Ready: return Map::Ready;
        case CmapEnsure::NeedDat:
        case CmapEnsure::NeedIndex: return Map::None;
        default: return Map::Coming;
        }
    };
    h.hold_map = [] { acquire_content_map_reader(); };
    h.let_map_go = [] { release_content_map_reader(); };
    h.name = [](uint32_t skin) { return content_name_copy(cmap::CONTENT_TYPE_SKIN, skin).value_or(std::string()); };
    h.what = [](uint32_t skin) {
        const cmap::SkinFacts* f = facts_of(skin);
        if (!f) return std::string();
        char_editor::WardrobeRow row;
        row.facts = *f;
        std::string out = char_editor::wardrobe_detail(row, {});
        if (f->type != cmap::SkinFacts::kArmor) return out;
        const uint32_t slots = char_editor::wardrobe_slots(*f);
        for (int i = 0; i < render::character::kSlotCount; ++i)
            if (slots >> i & 1) out = std::string(render::character::slot_label(static_cast<render::character::Slot>(i))) + (out.empty() ? "" : ", ") + lower_text(out);
        return out;
    };
    h.kind = [](uint32_t skin) {
        const cmap::SkinFacts* f = facts_of(skin);
        return !f ? 0 : f->type == cmap::SkinFacts::kArmor ? 1 : f->type == cmap::SkinFacts::kWeapon ? 2 : 3;
    };
    h.open = [](uint32_t file) {
        if (const uint32_t base = base_of_file_id(file)) open_entry(base - 1);
    };
    h.list = [](Gw2Dat* dat) {
        std::string error;
        const auto comp = dat ? ripper::load_composite(*dat, &error) : std::nullopt;
        if (!comp) throw std::runtime_error(error.empty() ? "the archive could not be opened" : error);
        return ripper::skins_to_paint(*comp);
    };
    h.read = [words = std::make_shared<MaterialBlendWords>()](Gw2Dat* dat, const ripper::SkinPaint& skin) {
        return ripper::read_skin_colours(*dat, skin, *words);
    };
    return h;
}

} // namespace castlemist::ui::shell
