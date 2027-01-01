/// @file
/// @brief A small content database with transformations of every sort and what they hang on.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/transformations.h"

#include <bit>

namespace castlemist::test {

/// Transformation 0: twice the size of creature 1000 (file 300), a bar of its own and a weapon's,
/// from novelty 20. 1: only a locked skill and a way out, so nothing is known. 2: armor, from
/// skill 904 and from item 73 that has that skill; "Armored" in the files. 3: creature 1001 without
/// a body model, twice its own size, from a mount with skin 5. 4: from the settings of gliding, and
/// the form of creature 1002.
struct TransformationContent {
    static uint32_t f(float v) { return std::bit_cast<uint32_t>(v); }
    static PackObject object(uint32_t type, uint32_t id, std::vector<PackPointer> pointers = {}, std::vector<std::pair<uint32_t, uint32_t>> words = {},
                             std::vector<std::pair<uint32_t, uint32_t>> files_at = {}) {
        PackObject o;
        o.type = type, o.data_id = id;
        o.pointers = std::move(pointers), o.words = std::move(words), o.files_at = std::move(files_at);
        return o;
    }
    static PackObject form(uint32_t number, uint32_t folder, std::vector<PackPointer> pointers, std::vector<std::pair<uint32_t, uint32_t>> words = {}) {
        PackObject o = object(414, 0, std::move(pointers), std::move(words));
        o.uid = number, o.folder = folder;
        return o;
    }

    std::vector<PackFolder> folders{{u"Gw2", std::nullopt},
                                    {u"Gw2.Common", 0u},
                                    {u"Gw2.Common.Transformation", 1u},
                                    {u"Gw2.Common.Transformation.Quest", 2u},
                                    {u"Gw2.Common.Configuration", 1u},
                                    {u"Gw2.Common.Configuration.Gliding", 4u}};
    std::vector<uint32_t> files{0, 100, 200, 300, 400};
    std::vector<uint8_t> root = pack(0).write(
        {
            // The look (speed, size, creature) at 216, the gear at 240, the camera at 200.
            form(0, 3, {{56, 0, 1}, {64, 0, 0, 200}, {88, 0, 0, 216}, {224, 1, 0}, {104, 0, 0, 240}, {240, 1, 1}, {256, 0, 2}}, {{220, f(2)}}),
            object(64, 900, {}, {{52, 10}}),
            // Key 1 has a skill that asks for a buff and one that does not; key 0 and a place without a key.
            object(65, 500, {{48, 0, 2, 128}, {136, 0, 2, 256}, {160, 0, 2, 368}, {184, 0, 2, 368}, {256, 0, 3}, {264, 0, 1}, {368, 0, 4}},
                   {{56, 3}, {132, 3}, {144, 2}, {156, 22}, {168, 1}, {180, 12}, {192, 1}, {292, 23}, {296, 23}, {404, 23}, {408, 23}}),
            object(64, 901, {}, {{52, 11}}, {{80, 1}}),
            object(64, 902, {}, {{52, 12}}, {{80, 2}}),
            object(64, 10586, {}, {{52, 13}}),
            form(1, 2, {{56, 0, 7}, {104, 0, 6, 240}, {256, 0, 8}}),
            object(64, 903),
            object(65, 502, {{48, 0, 8, 128}, {136, 0, 8, 256}, {160, 0, 8, 368}, {256, 0, 5}, {368, 0, 12}},
                   {{56, 2}, {132, 3}, {144, 1}, {156, 4}, {168, 1}, {292, 23}, {296, 23}, {404, 23}, {408, 23}}),
            object(64, 904, {{300, 0, 11}}, {{52, 14}}, {{80, 2}}),
            object(64, 905, {{300, 0, 7}}, {{52, 15}}),
            armored(),
            object(64, 15732, {}, {{52, 16}}),
            form(3, 2, {{56, 0, 1}, {88, 0, 13, 216}, {224, 1, 2}}, {{220, f(2)}, {72, 0x8000}}),
            form(4, 2, {{56, 0, 1}}),
        },
        folders, 415, files);
    std::vector<uint8_t> second = pack(1).write(
        {
            object(67, 1000, {}, {{404, 20}, {356, f(1.5f)}}, {{240, 3}}),
            object(35, 70, {{264, 1, 3}}, {{128, 21}}),
            object(67, 1001, {}, {{404, 22}, {356, f(1.5f)}}),
            object(65, 501, {{48, 1, 3, 128}, {136, 1, 3, 256}, {160, 1, 3, 368}, {256, 0, 4}, {368, 0, 3}},
                   {{56, 2}, {132, 3}, {144, 1}, {156, 4}, {168, 1}, {292, 23}, {296, 23}, {404, 23}, {408, 23}}),
            object(35, 71, {{176, 1, 5}}, {{128, 23}}, {{64, 4}}),
            object(66, 300),
            object(410, 20, {{80, 0, 0}, {88, 1, 6, 200}, {200, 1, 7}}, {{44, 24}, {96, 1}}, {{56, 1}}),
            object(35, 72, {}, {{128, 25}}, {{64, 4}}),
            object(298, 0, {{160, 1, 9}, {200, 0, 13}}),
            object(302, 5, {}, {{76, 26}}, {{56, 2}}),
            object(236, 0, {{100, 0, 14}}),
            object(235, 0, {{80, 1, 10}}),
            object(67, 1002, {{424, 1, 11}}, {{404, 27}}, {{240, 3}}),
            settings(),
            object(35, 73, {{300, 0, 9}}, {{128, 28}}),
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    /// "Armored" is a name for the tests; the folders' names and "Gliding Transform" are the shipped ones.
    static std::string object_names() {
        return "@" + code_text(u"Gw2.Common.Transformation") + "\nArmored\n@" + code_text(u"Gw2.Common.Configuration.Gliding") + "\nGliding Transform\n";
    }
    transform::Transformations load() const {
        return transform::load_transformations([this](uint32_t id) { return read(id); }, {}, {}, object_names());
    }

private:
    static PackWriter pack(uint32_t at) {
        PackWriter w;
        w.object_bytes = 512;
        w.pack = at;
        return w;
    }
    static PackObject armored() {
        PackObject o = form(2, 2, {{40, 0, 11, 128}, {128, 0, 11, 144}, {144, 1, 4}, {152, 1, 7}, {56, 0, 1}}, {{136, 2}});
        o.name = u"Armored";
        return o;
    }
    static PackObject settings() {
        PackObject o = object(150, 0, {{100, 0, 14}});
        o.name = u"Gliding Transform", o.folder = 5, o.uid = 9;
        return o;
    }
};

} // namespace castlemist::test
