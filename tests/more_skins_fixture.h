/// @file
/// @brief A small content database with one of each skin of format/more_skins.h, a raptor skin and a glider.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/collectibles.h"
#include "castlemist/format/more_skins.h"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::test {

/// Jade bot 2 (icon 100, model 200 out of an effect; item 80, and 81 that is younger), mail carrier 3
/// (a group of a sound, model 300 with the clip "launch" and model 301), magic door 4 (model 400, two
/// dyes), fishing rod 500 and axe 501 (models 401 and 402), an armor skin 502 that is none of these,
/// sickle 503 (model 301, out of its effects),
/// finisher 6 (model 500, named by its item alone), glider 7 (model 600 at the chest, clip "glider")
/// and raptor skin 1 (model 200, dye 7).
struct MoreContent {
    std::vector<PackFolder> folders{{u"Gw2", std::nullopt}};
    std::vector<uint32_t> files{0, 100, 200, 300, 301, 400, 401, 402, 500, 600, 700, 701};
    static PackObject object(uint32_t type, uint32_t id, std::vector<PackPointer> pointers = {}, std::vector<std::pair<uint32_t, uint32_t>> words = {},
                             std::vector<std::pair<uint32_t, uint32_t>> files_at = {}) {
        PackObject o;
        o.type = type, o.data_id = id;
        o.pointers = std::move(pointers), o.words = std::move(words), o.files_at = std::move(files_at);
        return o;
    }
    static uint32_t low(const char* name) { return static_cast<uint32_t>(model::tokenizeBoneName(name)); }
    static uint32_t high(const char* name) { return static_cast<uint32_t>(model::tokenizeBoneName(name) >> 32); }

    std::vector<uint8_t> root = pack(0).write(
        {
            object(38, 2, {{48, 0, 1}}, {{128, 11}, {132, 12}}, {{120, 1}}),
            object(183, 0, {}, {{40, 6}}, {{120, 2}}),
            object(44, 3, {{64, 0, 3}}, {{88, 21}, {92, 22}}, {{80, 1}}),
            object(183, 0, {{96, 0, 3, 200}, {200, 0, 4}, {208, 0, 5}, {216, 0, 6}, {224, 0, 3}}, {{40, 1}, {104, 4}}),   // it holds itself, too
            object(183, 0, {}, {{40, 3}}, {{120, 1}}),   // a sound: its file is no model
            object(183, 0, {}, {{40, 6}, {136, low("launch")}, {140, high("launch")}}, {{104, 10}, {120, 3}}),
            object(183, 0, {}, {{40, 6}}, {{120, 4}}),
            object(42, 4, {{80, 0, 8}, {96, 0, 9}}, {{44, 31}, {48, 32}, {112, 1}, {120, 2}, {124, 9}}, {{56, 1}, {64, 5}, {152, 11}}),
            object(9, 7),
            object(9, 8),
            object(66, 500, {{136, 0, 10, 300}}, {{128, 9}, {104, 41}, {300, 3}}, {{48, 6}, {88, 1}}),
            object(66, 501, {{136, 0, 11, 300}}, {{128, 9}, {104, 42}, {300, 1}}, {{48, 7}, {88, 1}}),
            object(66, 502, {{136, 0, 12, 300}}, {{128, 1}, {104, 43}, {300, 1}}, {{48, 7}}),
            object(55, 6, {{112, 0, 14}}, {}, {{56, 1}}),
            object(183, 0, {}, {{40, 6}}, {{120, 8}}),
            object(35, 81, {{264, 0, 0}}, {{128, 52}}),
            object(35, 80, {{248, 0, 0}}, {{128, 51}}),
            object(35, 90, {{248, 0, 13}}, {{128, 53}}),
            object(23, 7, {{64, 0, 19}}, {{44, 61}}, {{56, 1}}),
            object(183, 0, {}, {{40, 6}, {96, low("cholsterback")}, {100, high("cholsterback")}, {136, low("glider")}, {140, high("glider")}}, {{120, 9}}),
            object(302, 1, {{48, 0, 21}, {80, 0, 8}}, {{72, 71}}, {{56, 1}, {64, 2}}),
            object(298, 1, {{160, 0, 20}}),   // the raptor, known by its default skin
            object(66, 503, {{136, 0, 22, 300}, {324, 0, 22, 340}, {340, 0, 4}, {404, 0, 6}}, {{128, 9}, {104, 44}, {300, 0}, {332, 3}}, {{88, 1}}),
        },
        folders, 411, files);

    std::vector<uint8_t> read(uint32_t file_id) const { return file_id == cschema::CONTENT_ROOT_FILE_ID ? root : std::vector<uint8_t>{}; }
    collect::MoreSkins load() const {
        return collect::load_more_skins([this](uint32_t id) { return read(id); });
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
