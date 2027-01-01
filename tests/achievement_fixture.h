/// @file
/// @brief A small content database with achievements of every form and what they hang on.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/achievements.h"

#include <bit>

namespace castlemist::test {

/// Pack 0: achievements 10 (steps, two tiers, every reward), 11 (daily, repeats, needs 10 first),
/// 12 (coins and the daily bonus) and 13 (in no category); category 20 with 10, 11 and 12 in
/// group "second", 21 that rotates in group "first", 22 with seasons and no group; title 30, item 70.
/// Pack 1: what 10 and 11 count, skin 80, mini 90 (of item 70), region 2 with mastery 40 and
/// point 50, which lies on map 1043.
struct AchievementContent {
    std::vector<PackFolder> folders{{u"Gw2", std::nullopt}};
    std::vector<uint32_t> files{0, 100, 200, 300, 400, 500, 600};
    static uint32_t f32(float v) { return std::bit_cast<uint32_t>(v); }
    static PackObject object(uint32_t type, uint32_t id, std::vector<PackPointer> pointers = {}, std::vector<std::pair<uint32_t, uint32_t>> words = {},
                             std::vector<std::pair<uint32_t, uint32_t>> files_at = {}) {
        PackObject o;
        o.type = type, o.data_id = id;
        o.pointers = std::move(pointers), o.words = std::move(words), o.files_at = std::move(files_at);
        return o;
    }
    std::vector<uint8_t> root = pack(0).write(
        {
            // Behind its fields: two tiers of 32 bytes, then the steps' texts.
            object(0, 10, {{72, 1, 0}, {96, 0, 10}, {120, 0, 0, 272}, {320, 0, 10}, {136, 0, 9}, {208, 1, 6}, {224, 0, 0, 336}, {336, 0, 0, 352}},
                   {{104, 101}, {108, 102}, {112, 103}, {116, 104}, {184, 2}, {128, 2}, {272, 5}, {276, 10}, {304, 25}, {308, 15}, {328, 3},
                    {344, 2}, {352, 111}, {356, 2}, {360, 112}, {364, 9}}),   // the text of step 9 has no step
            object(0, 11, {{64, 0, 0}, {72, 1, 1}, {80, 1, 1}}, {{60, 4}, {88, 150}, {104, 105}}, {{48, 1}}),
            object(0, 12, {{192, 0, 10}}, {{104, 106}, {216, 107}, {232, 5000}, {248, 5}}),
            object(0, 13, {}, {{104, 108}, {60, 2}}),
            object(1, 20, {{80, 0, 7}, {152, 0, 4, 272}, {272, 0, 0}, {280, 0, 1}, {288, 0, 2}, {296, 0, 2}}, {{64, 2}, {68, 121}, {72, 122}, {160, 4}},
                   {{48, 2}}),
            // One day with two achievements, one pool with one of them again and a new one.
            object(1, 21, {{120, 0, 8}, {152, 0, 5, 272}, {272, 0, 5, 304}, {304, 0, 1}, {336, 0, 0}, {200, 0, 5, 368}, {368, 0, 5, 384}, {384, 0, 1}, {416, 0, 2}},
                   {{64, 1}, {68, 123}, {88, 1}, {160, 1}, {280, 2}, {208, 1}, {376, 2}}),
            object(1, 22, {{152, 0, 6, 272}, {280, 0, 6, 304}, {304, 0, 2}}, {{68, 124}, {88, 2}, {160, 1}, {288, 1}}),
            object(2, 0, {}, {{68, 1}, {72, 131}, {76, 132}}),
            object(2, 0, {}, {{68, 0}, {72, 133}}),
            object(73, 30, {}, {{44, 141}}),
            object(35, 70, {}, {{128, 151}}, {{64, 3}}),
        },
        folders, 411, files);
    std::vector<uint8_t> second = pack(1).write(
        {
            // Three steps of 80 bytes; the second is a mini or a skin, the third is achievement 13.
            object(53, 0, {{120, 1, 0, 128}, {160, 1, 0, 368}, {392, 0, 10}, {240, 1, 2, 256}, {320, 1, 2, 384}}, {{44, 1}, {64, 256}, {112, 2}, {128, 3}, {168, 1}, {248, 2}, {328, 1}}),
            object(53, 0, {}, {{44, 2}, {64, 32}, {128, 40}}),
            // The skin; behind it what the last two steps want.
            object(66, 80, {{280, 1, 3}, {344, 1, 2}, {408, 0, 3}}, {{104, 161}}, {{88, 4}}),
            object(48, 90, {{72, 0, 10}}, {}, {{64, 5}}),
            object(74, 2, {}, {{44, 171}, {176, 3}}, {{64, 6}}),
            object(75, 40, {{56, 1, 4}, {64, 1, 5, 128}},
                   {{72, 2}, {80, 181}, {104, 1}, {108, 182}, {168, 1}, {172, 1000}, {184, 183}, {188, 184}, {192, 185}, {296, 3}, {300, 3000}, {312, 186}}, {{96, 6}, {200, 6}}),
            object(76, 50, {{48, 1, 4}}),
            object(292, 0, {{40, 1, 11}, {48, 1, 6}}, {{56, f32(10.5f)}, {60, f32(-20)}, {64, f32(-300)}}),
            object(283, 0, {{40, 1, 9}, {208, 1, 8, 272}, {272, 1, 7}}, {{216, 1}}),
            object(277, 0, {{72, 1, 10}}),
            object(45, 1043),
            object(63, 0, {}, {{48, 191}}),
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    achieve::Achievements load() const {
        return achieve::load_achievements([this](uint32_t id) { return read(id); });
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
