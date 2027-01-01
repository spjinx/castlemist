/// @file
/// @brief A small content database with recipes: several for one item, a circle, a currency, a
///        guild upgrade, a decoration and the sheets that teach them.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/recipes.h"

namespace castlemist::test {

/// Pack 0, the recipes:
///   10  2 ore -> 1 ingot               Armorsmith, Weaponsmith; by itself; 1 s
///   11  8 ore, 1 coin -> 5 ingots      Weaponsmith; rating 75; found by trying
///   12  3 ingots, 1 hilt -> 1 sword    Weaponsmith; rating 400; from sheet 61 (it names it) or 6; expansion 2; 5 s
///   13  2 ingots, 5 ore -> 1 hilt      Weaponsmith; rating 200; from sheet 6
///   14  2 of B -> 1 A                  Chef
///   15  1 A, 1 ore -> 1 B              Chef
///   16  4 ore -> decoration 9          Homesteader; the item it names is 60
///   17  10 ingots, 3 of upgrade 70 -> item 8 and upgrade 7   Scribe; progress 500
///   18  nothing -> 1 ore               no craft
/// Pack 1, what they name.
struct RecipeContent {
    static constexpr uint32_t kIngot = 1, kOre = 2, kSword = 3, kA = 4, kB = 5, kSheet = 6, kHilt = 7;
    std::vector<PackFolder> folders{{u"Gw2", std::nullopt}};
    std::vector<uint32_t> files{0, 100, 200, 300};

    struct In {
        uint32_t row, count;
        bool currency = false;
    };
    /// @p makes: a row of pack 1.
    static PackObject recipe(uint32_t row, uint32_t id, uint32_t bits, uint32_t makes, uint32_t count, uint32_t rating, uint32_t ms, uint32_t sort,
                             const std::vector<In>& in, std::vector<PackPointer> more = {}, std::vector<std::pair<uint32_t, uint32_t>> words = {}) {
        PackObject o;
        o.type = 12, o.data_id = id;
        o.pointers = std::move(more), o.words = std::move(words);
        o.pointers.push_back({64, 1, makes});
        for (const auto& w : {std::pair{44u, bits}, {72u, count}, {76u, rating}, {84u, ms}, {88u, sort}}) o.words.push_back(w);
        if (!in.empty()) {
            o.pointers.push_back({48, 0, row, 200});
            o.words.push_back({56, static_cast<uint32_t>(in.size())});
        }
        for (uint32_t i = 0; i < in.size(); ++i) {
            const uint32_t at = 200 + 24 * i;
            o.words.push_back({at, in[i].count});
            o.words.push_back({at + 4, in[i].currency ? 1u : 0u});
            o.pointers.push_back({at + (in[i].currency ? 16 : 8), 1, in[i].row});
        }
        return o;
    }
    static PackObject thing(uint32_t type, uint32_t id, std::vector<std::pair<uint32_t, uint32_t>> words = {},
                            std::vector<std::pair<uint32_t, uint32_t>> files_at = {}, std::vector<PackPointer> pointers = {}) {
        PackObject o;
        o.type = type, o.data_id = id;
        o.words = std::move(words), o.files_at = std::move(files_at), o.pointers = std::move(pointers);
        return o;
    }
    std::vector<uint8_t> root = pack(0).write(
        {
            recipe(0, 10, 1 | 128 | 1024, 0, 1, 0, 1000, 23, {{1, 2}}),
            recipe(1, 11, 128, 0, 5, 75, 1000, 23, {{1, 8}, {9, 1, true}}),
            recipe(2, 12, 128 | 2048, 2, 1, 400, 5000, 47, {{0, 3}, {6, 1}}, {{136, 1, 8}, {144, 1, 16}}, {{80, 300}}),
            recipe(3, 13, 128 | 2048, 6, 1, 200, 1000, 6, {{0, 2}, {1, 5}}),
            recipe(4, 14, 2, 3, 1, 0, 1000, 29, {{4, 2}}),
            recipe(5, 15, 2, 4, 1, 0, 1000, 29, {{3, 1}, {1, 1}}),
            recipe(6, 16, 512 | 1024, 7, 1, 225, 1000, 57, {{1, 4}}, {{168, 1, 12}}),
            recipe(7, 17, 256 | 1024, 13, 1, 150, 1000, 52, {{0, 10}}, {{104, 1, 10}, {96, 1, 15}, {120, 0, 7, 320}, {328, 1, 11}}, {{80, 108}, {128, 1}, {320, 3}}),
            recipe(8, 18, 0, 1, 1, 0, 1000, 99, {}),
        },
        folders, 411, files);
    std::vector<uint8_t> second = pack(1).write(
        {
            thing(35, kIngot, {{128, 101}, {44, 6}, {96, 1}}, {{64, 1}}),
            thing(35, kOre, {{128, 102}, {44, 6}, {96, 1}}),
            thing(35, kSword, {{128, 103}, {132, 113}, {44, 24}, {96, 5}, {116, 80}}, {}, {{176, 1, 14}}),
            thing(35, kA, {{128, 104}}),
            thing(35, kB, {{128, 105}}),
            // A sheet: its first recipe, and a list with one more.
            thing(35, kSheet, {{128, 106}, {44, 4}, {252, 2}, {280, 1}}, {}, {{264, 0, 2}, {272, 1, 5, 300}, {300, 0, 3}}),
            thing(35, kHilt, {{128, 107}}),
            thing(35, 60, {{128, 160}}),
            thing(35, 61, {{128, 161}, {252, 2}}, {}, {{264, 0, 2}}),
            thing(14, 1, {{64, 201}}, {{72, 2}}),
            thing(27, 7, {{48, 202}}),
            thing(27, 70, {{48, 203}}),
            thing(30, 9, {{144, 204}}, {{64, 1}, {152, 3}}),   // a model, then the picture
            thing(35, 8),   // called what recipe 17 is called
            thing(66, 900, {}, {{48, 1}, {88, 3}}),   // a model, then the picture
            thing(53, 500),
            thing(152, 2),
            thing(35, 999, {{128, 199}}),   // no recipe names it
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    recipes::Recipes load() const {
        return recipes::load_recipes([this](uint32_t id) { return read(id); });
    }

private:
    static PackWriter pack(uint32_t at) {
        PackWriter w;
        w.object_bytes = 512;
        w.pack = at;
        return w;
    }
};

} // namespace castlemist::test
