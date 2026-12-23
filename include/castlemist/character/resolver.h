#ifndef CASTLEMIST_CHARACTER_RESOLVER_H
#define CASTLEMIST_CHARACTER_RESOLVER_H

// Pure resolution of a character's equipment tab (API data) into a
// CharacterManifest, with the dat side reached through AssetLookup so tests
// can supply an in-memory content map.

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "castlemist/character/gw2_api.h"
#include "castlemist/character/manifest.h"
#include "castlemist/format/content_map.h"

namespace castlemist::composite {
struct Composite;
}

namespace castlemist::character {

class AssetLookup {
public:
    virtual ~AssetLookup() = default;
    virtual bool built() const = 0;
    /// The skin's content-map asset fileIds, model first. Empty = not found.
    virtual std::vector<uint32_t> skin_assets(uint32_t skin_id) const = 0;
    /// The item's own skin according to the dat (for items the API didn't return).
    virtual std::optional<uint32_t> item_skin(uint32_t item_id) const = 0;
    /// The skin's composite appearance token (armor), 0 when unknown.
    virtual uint64_t skin_token(uint32_t skin_id) const = 0;
    /// The dyes a back item wears by itself, one per channel that takes a dye:
    /// slot, colour, material and shift. Empty for anything else.
    virtual std::vector<ManifestDye> back_dyes(uint32_t /*skin_id*/) const { return {}; }
    /// The armor skins an outfit is made of, and the dyes each wears by itself (cmap::outfit_skins,
    /// cmap::outfit_dyes).
    virtual std::vector<uint32_t> outfit_skins(uint32_t /*outfit_id*/) const { return {}; }
    virtual std::vector<cmap::SkinDye> outfit_dyes(uint32_t /*skin_id*/) const { return {}; }
};

/// AssetLookup over the process-wide castlemist::cmap content map.
class CmapAssetLookup final : public AssetLookup {
public:
    bool built() const override;
    std::vector<uint32_t> skin_assets(uint32_t skin_id) const override;
    std::optional<uint32_t> item_skin(uint32_t item_id) const override;
    uint64_t skin_token(uint32_t skin_id) const override;
    std::vector<ManifestDye> back_dyes(uint32_t skin_id) const override;
    std::vector<uint32_t> outfit_skins(uint32_t outfit_id) const override;
    std::vector<cmap::SkinDye> outfit_dyes(uint32_t skin_id) const override;
};

/// What outfit @p outfit_id puts on a race ("CharrFemale"): its skins the race has a piece for, the
/// coat first, each in its slot ("Coat", "Helm", ...) with the dyes it wears by itself. file_ids is
/// the race's own mesh. Each piece is called @p name, "outfit_17" without one (the export's files are named
/// by it). Empty when the outfit is unknown or the race has no coat for it.
std::vector<ManifestPiece> outfit_pieces(uint32_t outfit_id, const composite::Composite& comp,
                                         const std::string& race_gender, const AssetLookup& assets,
                                         const std::string& name = {});

/// Dresses @p manifest in @p outfit (outfit_pieces()), as the game does: the armor worn is left out,
/// the weapons, the back item and the breather stay. Without @p helm the head stays bare.
void wear_outfit(CharacterManifest& manifest, const std::vector<ManifestPiece>& outfit, bool helm = true);

/// Gives a "Backpack" piece with no dyes the skin's own. For a manifest saved before
/// resolve_character() did it; any other piece stays as it is.
void add_back_dyes(ManifestPiece& piece, const AssetLookup& assets);
void add_back_dyes(CharacterManifest& manifest, const AssetLookup& assets);

/// Ids to batch-fetch for a tab; each sorted and de-duplicated.
std::vector<uint32_t> collect_item_ids(const EquipmentTab& tab);
/// Transmute skins, else the items' default skins, else the dat's item skin.
std::vector<uint32_t> collect_skin_ids(const EquipmentTab& tab, const std::map<uint32_t, ApiItem>& items,
                                       const AssetLookup& assets);
/// Equipment dyes plus every skin's default (and race/gender override) dye colors;
/// with @p assets, a back item's own dyes too (the API has none for backs).
std::vector<uint32_t> collect_color_ids(const EquipmentTab& tab, const std::map<uint32_t, ApiSkin>& skins,
                                        const AssetLookup* assets = nullptr);

/// Per entry, in tab order:
///  1. skin = transmute skin, else the item's default_skin, else assets.item_skin(), else none;
///  2. no skin -> NoSkin; content map not built -> NoContentMap; no assets -> Unresolved; else Ok;
///  3. dye slots = the skin's override for race+gender (e.g. "CharrFemale") if present,
///     else its defaults; each non-null slot gets the entry's dye or the slot default,
///     with rgb picked by the slot's material;
///  4. a back item: the API lists no dye slots, so they come from assets.back_dyes().
CharacterManifest resolve_character(const CharacterCore& core, const EquipmentTab& tab,
                                    const std::map<uint32_t, ApiItem>& items,
                                    const std::map<uint32_t, ApiSkin>& skins,
                                    const std::map<uint32_t, ApiColor>& colors, const AssetLookup& assets);

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_RESOLVER_H
