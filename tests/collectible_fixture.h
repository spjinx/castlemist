/// @file
/// @brief A small content database with one of each collectible and what they hang on.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/collectibles.h"

namespace castlemist::test {

/// Pack 0: raptor skin 1 (files 100 icon, 200 model; dyes 7 metal and 8), its mount and creature,
/// skin 900 of a mount that is not known (no icon, no model), skin 901 of a chair, item 70 that gives skin 1.
/// Pack 1: mini 5 of a creature with a body (file 300), mini 6 of one that is dressed, novelty 20
/// (a tonic with a group of a sound and two models), novelty 21 (a chair without an effect),
/// glider 30, outfit 40 with skins 50 and 51.
struct CollectibleContent {
    static constexpr uint32_t kFolder = 0;
    std::vector<PackFolder> folders{{u"Gw2", std::nullopt}};
    std::vector<uint32_t> files{0, 100, 200, 300, 400, 401, 500, 600};
    static PackObject object(uint32_t type, uint32_t id, std::vector<PackPointer> pointers = {}, std::vector<std::pair<uint32_t, uint32_t>> words = {},
                             std::vector<std::pair<uint32_t, uint32_t>> files_at = {}) {
        PackObject o;
        o.type = type, o.data_id = id;
        o.pointers = std::move(pointers), o.words = std::move(words), o.files_at = std::move(files_at);
        return o;
    }
    std::vector<uint8_t> root = pack(0).write(
        {
            object(302, 1, {{48, 0, 2}, {80, 0, 4}, {96, 0, 5}}, {{72, 11}, {76, 12}, {116, 2}, {124, 3}}, {{56, 1}, {64, 2}}),
            object(302, 900, {{48, 0, 3}}, {{76, 13}}),
            object(298, 0, {{160, 0, 0}}),
            object(298, 0, {{160, 0, 1}}),
            object(9, 7),
            object(9, 8),
            object(35, 71, {{264, 0, 0}}, {{128, 21}}),
            object(35, 70, {{264, 0, 0}}, {{128, 20}}),
            object(302, 901, {{48, 0, 9}}, {{76, 14}}),
            object(298, 0, {{160, 0, 8}}, {{72, 0x81F0}, {96, 10}}),
        },
        folders, 411, files);
    std::vector<uint8_t> second = pack(1).write(
        {
            object(48, 5, {{48, 1, 1}, {72, 1, 4}}, {}, {{64, 1}}),
            object(67, 1005, {}, {{404, 31}}, {{240, 3}}),
            object(48, 6, {{48, 1, 3}}),
            object(67, 1006, {}, {{404, 32}}),
            object(35, 80, {}, {{128, 22}}),
            // The novelty's lists lie behind its fields: two items, then one effect of 24 bytes.
            object(410, 20, {{88, 1, 5, 200}, {200, 1, 4}, {208, 0, 7}, {112, 1, 5, 232}, {232, 1, 7}},
                   {{44, 41}, {48, 42}, {72, 4}, {96, 2}, {120, 1}}, {{56, 1}}),
            object(410, 21, {}, {{44, 43}, {72, 0}}),
            object(183, 0, {{96, 1, 7, 200}, {200, 1, 8}, {208, 1, 9}, {216, 1, 10}, {224, 1, 7}}, {{40, 1}, {104, 4}}),
            object(183, 0, {}, {{40, 3}}, {{120, 1}}),   // a sound: its file is no model
            object(183, 0, {}, {{40, 6}}, {{120, 4}}),
            object(183, 0, {}, {{40, 6}}, {{120, 5}}),
            object(23, 30, {{64, 1, 9}, {72, 1, 8}, {120, 0, 5}}, {{44, 51}, {48, 52}}, {{56, 6}}),
            object(51, 40, {{72, 1, 12, 200}, {200, 1, 13}, {208, 1, 14}}, {{60, 61}, {64, 62}, {80, 2}}, {{48, 7}}),
            object(66, 50),
            object(66, 51),
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    collect::Collectibles load() const {
        return collect::load_collectibles([this](uint32_t id) { return read(id); });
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
