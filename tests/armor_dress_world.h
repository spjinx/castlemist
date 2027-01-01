/// @file
/// @brief Made-up skins, an outfit and a race for the tests of what a character wears.
#pragma once

#include "castlemist/armor/dress.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace dress_world {

namespace ar = castlemist::armor;
namespace ch = castlemist::character;
namespace cmap = castlemist::cmap;
namespace composite = castlemist::composite;

struct Assets final : ch::AssetLookup {
    bool built() const override { return true; }
    std::vector<uint32_t> skin_assets(uint32_t) const override { return {1}; }
    std::optional<uint32_t> item_skin(uint32_t) const override { return std::nullopt; }
    uint64_t skin_token(uint32_t skin) const override { return skin; }
    std::vector<ch::ManifestDye> back_dyes(uint32_t skin) const override {
        ch::ManifestDye d;
        d.slot = 1, d.color_id = 70, d.material = "metal";
        return skin == 300 ? std::vector<ch::ManifestDye>{d} : std::vector<ch::ManifestDye>{};
    }
    std::vector<uint32_t> outfit_skins(uint32_t id) const override { return id == 17 ? std::vector<uint32_t>{900, 901} : std::vector<uint32_t>{}; }
    std::vector<cmap::SkinDye> outfit_dyes(uint32_t) const override {
        cmap::SkinDye d{};
        d.slot = 0, d.color_id = 60;
        return {d};
    }
};

// Skins 100.. are coats and helms with tokens of their own number, 200.. weapons, 300 a back item.
struct World {
    composite::Composite comp;
    Assets assets;
    std::map<uint32_t, ar::DressSkin> skins;
    ar::DressSource source;

    void piece(uint64_t token, unsigned type, bool dye) {
        composite::CompositeFileData fd{};
        fd.token = token, fd.type = static_cast<decltype(fd.type)>(type), fd.mesh_base = 5000 + static_cast<uint32_t>(token);
        if (dye) fd.mask_dye = {11, 12, 0, 0}, fd.dye_flags = 2u << 2;   // channel 0 cloth, channel 1 metal
        comp.races[0].file_data[token] = fd;
    }
    World() {
        comp.races.resize(1);
        comp.races[0].name = "HumanFemale";
        const auto add = [&](uint32_t id, uint8_t type, uint8_t part, uint8_t weight) {
            ar::DressSkin s;
            s.name = "Skin " + std::to_string(id);
            s.facts = {type, part, weight};
            s.token = id;
            s.files = {id * 10, id * 10 + 1};
            s.default_dyes = {50, 0, 0, 0};
            skins[id] = s;
        };
        using F = cmap::SkinFacts;
        add(100, F::kArmor, 0, 3), add(101, F::kArmor, 0, 1), add(102, F::kArmor, 0, 2);   // coats
        add(110, F::kArmor, 3, 2);                                                           // a helm
        add(200, F::kWeapon, 0, 0), add(201, F::kWeapon, 6, 0), add(202, F::kWeapon, 16, 0); // sword, greatsword, shield
        add(203, F::kWeapon, 21, 0);                                                         // a trident
        add(300, F::kBack, 0, 0);
        piece(100, 9, true), piece(101, 9, true), piece(110, 11, false), piece(900, 9, true), piece(901, 11, true);
        source.comp = &comp;
        source.assets = &assets;
        source.skin = [this](uint32_t id) { return skins.count(id) ? std::optional(skins[id]) : std::nullopt; };
        source.dye = [](uint32_t color, int channel, int material) -> std::optional<ch::ManifestDye> {
            if (color >= 1000) return std::nullopt;
            ch::ManifestDye d;
            d.slot = channel, d.color_id = color, d.material = material == 2 ? "metal" : "cloth", d.known = true;
            return d;
        };
    }
};

}  // namespace dress_world
