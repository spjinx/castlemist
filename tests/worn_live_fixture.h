#pragma once
/// @file
/// @brief What the real-data tests of the armor that lives share: the content map from the game's packs, and a character
///        in given armor skins.

#include "test_framework.h"

#include "castlemist/character/manifest.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"

#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

namespace castlemist::test_worn {

/// The content map from the cntc packs by fileId, cleared at the end when it was built here.
struct ContentMap {
    bool own = !cmap::built();
    explicit ContentMap(Gw2Dat& dat) {
        if (!own) return;
        std::vector<MftData> packs;
        std::vector<uint32_t> file_ids;
        for (uint32_t fid = 1282861; fid >= 1282830; --fid) {
            const uint32_t base = get_by_base_id(dat, fid);
            if (!base || base > dat.mft_data_list.size()) SKIP_NO_DATA("cntc fileId " + std::to_string(fid) + " is not in this Gw2.dat");
            packs.push_back(dat.mft_data_list[base - 1]);
            file_ids.push_back(fid);
        }
        cmap::build(dat.file_info.file_path, packs, file_ids, nullptr);
    }
    ~ContentMap() {
        if (own) cmap::clear();
    }
};

/// An armor skin as a character wears it.
inline character::ManifestPiece worn(uint32_t skin) {
    static const char* const kSlots[] = {"Coat", "Leggings", "Gloves", "Helm", "HelmAquatic", "Boots", "Shoulders"};
    static const char* const kWeights[] = {"Clothing", "Light", "Medium", "Heavy"};
    const cmap::ArmorSkinFacts* f = cmap::armor_skin(skin);
    if (!f || f->slot >= 7 || f->weight >= 4 || !f->token) ::castlemist::test::fail(__FILE__, __LINE__, "no armor skin " + std::to_string(skin));
    character::ManifestPiece p;
    p.slot = kSlots[f->slot];
    p.skin_id = skin;
    p.skin_name = "skin " + std::to_string(skin);
    p.skin_type = "Armor";
    p.weight_class = kWeights[f->weight];
    p.skin_token = f->token;
    p.status = character::PieceStatus::Ok;
    return p;
}

/// The first armor skins whose pieces have these names, one each.
inline std::vector<uint32_t> skins_named(const std::vector<std::string>& names) {
    std::vector<uint32_t> out;
    for (const std::string& n : names) {
        uint32_t found = 0;
        for (const cmap::ArmorSkinFacts& s : cmap::armor_skins())
            if (!found && s.slot < 7 && s.weight < 4 && model::detokenizeName64(s.token) == n) found = s.skin_id;
        std::printf("    %s: skin %u\n", n.c_str(), found);
        if (found) out.push_back(found);
    }
    return out;
}

inline character::CharacterManifest somebody(const char* race, const char* gender, std::initializer_list<uint32_t> skins) {
    character::CharacterManifest m;
    m.name = "Somebody";
    m.race = race;
    m.gender = gender;
    for (const uint32_t s : skins) m.pieces.push_back(worn(s));
    return m;
}

}  // namespace castlemist::test_worn
