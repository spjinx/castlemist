#include "castlemist/character/fetch.h"
#include "castlemist/character/guild_emblem.h"

#include <algorithm>
#include <iterator>

namespace castlemist::character {

std::vector<uint32_t> worn_infusions(const EquipmentTab& tab) {
    static const char* const kNotOnShow[] = {"HelmAquatic", "WeaponAquaticA", "WeaponAquaticB", "WeaponB1", "WeaponB2"};
    std::vector<uint32_t> out;
    for (const EquipmentEntry& e : tab.equipment) {
        if (std::find(std::begin(kNotOnShow), std::end(kNotOnShow), e.slot) != std::end(kNotOnShow)) continue;
        for (const uint32_t id : e.infusions)
            if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    }
    return out;
}

FetchResult fetch_character(Gw2Api& api, const std::string& name, std::optional<int> tab,
                            const AssetLookup& assets, bool guild_emblem) {
    CharacterCore core = api.character_core(name);
    std::vector<EquipmentTab> tabs = api.equipment_tabs(name);

    FetchResult r;
    const EquipmentTab* chosen = nullptr;
    for (const EquipmentTab& t : tabs) {
        r.tabs.push_back({t.tab, t.name, t.is_active});
        if (tab ? t.tab == *tab : t.is_active) chosen = &t;
    }
    if (!chosen && !tab && !tabs.empty()) chosen = &tabs.front();
    if (!chosen) {
        throw ApiError(0, tab ? "Character has no equipment tab " + std::to_string(*tab)
                              : std::string("Character has no equipment tabs"));
    }

    auto items = api.items(collect_item_ids(*chosen));
    auto skins = api.skins(collect_skin_ids(*chosen, items, assets));
    auto colors = api.colors(collect_color_ids(*chosen, skins, &assets));
    r.manifest = resolve_character(core, *chosen, items, skins, colors, assets);
    r.infusions = worn_infusions(*chosen);
    if (guild_emblem && !core.guild_id.empty() && shows_guild_emblem(r.manifest))
        r.manifest.emblem = api.guild_emblem(core.guild_id).value_or(GuildEmblem{});
    return r;
}

} // namespace castlemist::character
