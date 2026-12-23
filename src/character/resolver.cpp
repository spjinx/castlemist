#include "castlemist/character/resolver.h"

#include <algorithm>

#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"

namespace castlemist::character {

const char* to_string(PieceStatus s) {
    switch (s) {
    case PieceStatus::Ok: return "ok";
    case PieceStatus::NoSkin: return "no_skin";
    case PieceStatus::Unresolved: return "unresolved";
    case PieceStatus::NoContentMap: return "no_content_map";
    }
    return "no_skin";
}

std::optional<PieceStatus> piece_status_from_string(std::string_view s) {
    for (PieceStatus p : {PieceStatus::Ok, PieceStatus::NoSkin, PieceStatus::Unresolved, PieceStatus::NoContentMap})
        if (s == to_string(p)) return p;
    return std::nullopt;
}

bool CmapAssetLookup::built() const { return cmap::built(); }

std::vector<uint32_t> CmapAssetLookup::skin_assets(uint32_t skin_id) const {
    return cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, skin_id);
}

std::optional<uint32_t> CmapAssetLookup::item_skin(uint32_t item_id) const {
    for (const cmap::ContentLink& l : cmap::item_links(item_id))
        if (l.type == cmap::CONTENT_TYPE_SKIN && l.via_item == 0) return l.id;
    return std::nullopt;
}

uint64_t CmapAssetLookup::skin_token(uint32_t skin_id) const { return cmap::skin_token(skin_id); }

std::vector<ManifestDye> CmapAssetLookup::back_dyes(uint32_t skin_id) const {
    static const char* const kMaterials[] = {"cloth", "cloth", "leather", "metal", "fur"};
    std::vector<ManifestDye> out;
    for (const cmap::BackDye& d : cmap::back_dyes(skin_id)) {
        ManifestDye m;
        m.slot = static_cast<int>(d.slot);
        m.color_id = d.color_id;
        m.material = kMaterials[d.material < 5 ? d.material : 0];
        m.shift = DyeShift{d.shift.brightness, d.shift.contrast, d.shift.hue, d.shift.saturation, d.shift.lightness};
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<uint32_t> CmapAssetLookup::outfit_skins(uint32_t outfit_id) const { return cmap::outfit_skins(outfit_id); }

std::vector<cmap::SkinDye> CmapAssetLookup::outfit_dyes(uint32_t skin_id) const { return cmap::outfit_dyes(skin_id); }

std::vector<ManifestPiece> outfit_pieces(uint32_t outfit_id, const composite::Composite& comp,
                                         const std::string& race_gender, const AssetLookup& assets,
                                         const std::string& name) {
    static const char* const kMaterials[] = {"cloth", "leather", "metal", "fur"};
    std::vector<ManifestPiece> out;
    const composite::CompositeRace* race = comp.race(race_gender);
    if (!race) return out;
    for (uint32_t skin : assets.outfit_skins(outfit_id)) {
        const uint64_t token = assets.skin_token(skin);
        const composite::CompositeFileData* fd = token ? comp.piece(*race, token) : nullptr;
        if (!fd || !fd->mesh_base) continue;   // two outfits name leggings no race has: their coats cover the legs
        ManifestPiece p;
        switch (fd->type) {
        case 8: p.slot = "Boots"; break;
        case 9: p.slot = "Coat"; break;
        case 10: p.slot = "Gloves"; break;
        case 11:
        case 13: p.slot = "Helm"; break;   // 13: a crown or a mask that leaves the hair
        case 12: p.slot = "Leggings"; break;
        case 14: p.slot = "Shoulders"; break;
        default: continue;
        }
        p.skin_id = skin;
        p.skin_name = name.empty() ? "outfit_" + std::to_string(outfit_id) : name;
        p.skin_type = "Armor";
        p.skin_token = token;
        p.file_ids = {fd->mesh_base};
        p.status = PieceStatus::Ok;
        for (const cmap::SkinDye& d : assets.outfit_dyes(skin)) {
            if (d.slot >= 4 || !fd->mask_dye[d.slot]) continue;
            const uint32_t material = (fd->dye_flags >> (2 * d.slot)) & 3u;
            const cmap::ColorShift& s = d.shifts[material];
            ManifestDye m;
            m.slot = static_cast<int>(d.slot);
            m.color_id = d.color_id;
            m.material = kMaterials[material];
            m.shift = DyeShift{s.brightness, s.contrast, s.hue, s.saturation, s.lightness};
            p.dyes.push_back(std::move(m));
        }
        out.push_back(std::move(p));
    }
    std::stable_partition(out.begin(), out.end(), [](const ManifestPiece& p) { return p.slot == "Coat"; });
    if (!out.empty() && out.front().slot != "Coat") out.clear();
    return out;
}

void wear_outfit(CharacterManifest& manifest, const std::vector<ManifestPiece>& outfit, bool helm) {
    if (outfit.empty()) return;
    static const std::string_view kUnder[] = {"Coat", "Helm", "Shoulders", "Gloves", "Leggings", "Boots"};
    std::erase_if(manifest.pieces, [](const ManifestPiece& p) {
        return std::find(std::begin(kUnder), std::end(kUnder), p.slot) != std::end(kUnder);
    });
    for (const ManifestPiece& p : outfit)
        if (helm || p.slot != "Helm") manifest.pieces.push_back(p);
}

void add_back_dyes(ManifestPiece& piece, const AssetLookup& assets) {
    if (piece.slot == "Backpack" && piece.skin_id && piece.dyes.empty()) piece.dyes = assets.back_dyes(piece.skin_id);
}

void add_back_dyes(CharacterManifest& manifest, const AssetLookup& assets) {
    for (ManifestPiece& p : manifest.pieces) add_back_dyes(p, assets);
}

namespace {

std::vector<uint32_t> sorted_unique(std::vector<uint32_t> v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

uint32_t skin_for(const EquipmentEntry& e, const std::map<uint32_t, ApiItem>& items, const AssetLookup& assets) {
    if (e.skin) return *e.skin;
    auto it = items.find(e.item_id);
    if (it != items.end() && it->second.default_skin) return *it->second.default_skin;
    return assets.item_skin(e.item_id).value_or(0);
}

const DyeSlots& dye_slots_for(const ApiSkin& s, const std::string& race_gender) {
    auto it = s.dye_overrides.find(race_gender);
    return it != s.dye_overrides.end() ? it->second : s.dye_default;
}

} // namespace

std::vector<uint32_t> collect_item_ids(const EquipmentTab& tab) {
    std::vector<uint32_t> ids;
    for (const EquipmentEntry& e : tab.equipment) ids.push_back(e.item_id);
    return sorted_unique(std::move(ids));
}

std::vector<uint32_t> collect_skin_ids(const EquipmentTab& tab, const std::map<uint32_t, ApiItem>& items,
                                       const AssetLookup& assets) {
    std::vector<uint32_t> ids;
    for (const EquipmentEntry& e : tab.equipment)
        if (uint32_t s = skin_for(e, items, assets)) ids.push_back(s);
    return sorted_unique(std::move(ids));
}

std::vector<uint32_t> collect_color_ids(const EquipmentTab& tab, const std::map<uint32_t, ApiSkin>& skins,
                                        const AssetLookup* assets) {
    std::vector<uint32_t> ids;
    for (const EquipmentEntry& e : tab.equipment)
        for (const auto& d : e.dyes) if (d) ids.push_back(*d);
    auto add_slots = [&](const DyeSlots& slots) {
        for (const auto& s : slots) if (s) ids.push_back(s->color_id);
    };
    for (const auto& [id, s] : skins) {
        add_slots(s.dye_default);
        for (const auto& [k, slots] : s.dye_overrides) add_slots(slots);
        if (assets)
            for (const ManifestDye& d : assets->back_dyes(id)) ids.push_back(d.color_id);
    }
    return sorted_unique(std::move(ids));
}

CharacterManifest resolve_character(const CharacterCore& core, const EquipmentTab& tab,
                                    const std::map<uint32_t, ApiItem>& items,
                                    const std::map<uint32_t, ApiSkin>& skins,
                                    const std::map<uint32_t, ApiColor>& colors, const AssetLookup& assets) {
    CharacterManifest m;
    m.name = core.name;
    m.race = core.race;
    m.gender = core.gender;
    m.profession = core.profession;
    m.level = core.level;
    m.tab_id = tab.tab;
    m.tab_name = tab.name;
    const std::string race_gender = core.race + core.gender;

    for (const EquipmentEntry& e : tab.equipment) {
        ManifestPiece p;
        p.slot = e.slot;
        p.item_id = e.item_id;
        if (auto it = items.find(e.item_id); it != items.end()) p.item_name = it->second.name;
        p.skin_id = skin_for(e, items, assets);
        if (p.skin_id == 0) {
            p.status = PieceStatus::NoSkin;
            m.pieces.push_back(std::move(p));
            continue;
        }
        p.skin_token = assets.skin_token(p.skin_id);
        if (!assets.built()) {
            p.status = PieceStatus::NoContentMap;
        } else {
            p.file_ids = assets.skin_assets(p.skin_id);
            p.status = p.file_ids.empty() ? PieceStatus::Unresolved : PieceStatus::Ok;
        }
        std::vector<ManifestDye> dyes;
        if (auto sit = skins.find(p.skin_id); sit != skins.end()) {
            const ApiSkin& s = sit->second;
            p.skin_name = s.name;
            p.weight_class = s.weight_class;
            p.skin_type = s.type;
            const DyeSlots& slots = dye_slots_for(s, race_gender);
            for (size_t i = 0; i < slots.size(); ++i) {
                if (!slots[i]) continue;
                ManifestDye d;
                d.slot = static_cast<int>(i);
                d.color_id = slots[i]->color_id;
                d.material = slots[i]->material;
                dyes.push_back(std::move(d));
            }
        }
        // The API lists no dye slots for backs, and not every skin; the dat has them.
        if (dyes.empty() && e.slot == "Backpack") dyes = assets.back_dyes(p.skin_id);
        for (ManifestDye& d : dyes) {
            const size_t i = static_cast<size_t>(d.slot);
            if (i < e.dyes.size() && e.dyes[i] && *e.dyes[i] != d.color_id) {
                d.color_id = *e.dyes[i];
                d.shift.reset();   // the default colour's
            }
            if (auto cit = colors.find(d.color_id); cit != colors.end()) {
                d.color_name = cit->second.name;
                if (auto shit = cit->second.shift.find(d.material); shit != cit->second.shift.end())
                    d.shift = shit->second;
                if (auto rit = cit->second.rgb.find(d.material); rit != cit->second.rgb.end()) {
                    d.rgb = rit->second;
                    d.known = true;
                }
            }
            p.dyes.push_back(std::move(d));
        }
        m.pieces.push_back(std::move(p));
    }
    return m;
}

} // namespace castlemist::character
