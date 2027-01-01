/// @file
/// @brief A small content database with a Gem Store: an offer of every form and what is in it.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/gem_store.h"

namespace castlemist::test {

/// Pack 0, the items: 70 unlocks helm skin 80, 71 has one 70 and five 72 in it, 72 is a trophy,
/// 73 is a choice of mini 74 or 70, 74 a mini, 75 a licence for mount skin 91, 76 an emote,
/// 77 unlocks a recipe, 78 has a table with 79 in it, 79 unlocks outfit 92, 60 is not sold.
/// Pack 1: what they unlock, then the shop: 70 in both shops, 79 in the other one only, story 5 in
/// both, one account upgrade, and a package of 70 and two 72 in both, one more in the first.
struct GemStoreContent {
    static constexpr uint32_t kPackageRow = 20;
    std::vector<PackFolder> folders{{u"Gw2", std::nullopt}, {u"Gw2.Common", 0u}, {u"Gw2.Common.Emote", 1u}};
    std::vector<uint32_t> files{0, 100, 200, 300, 400, 500, 600};
    using Words = std::vector<std::pair<uint32_t, uint32_t>>;
    static PackObject object(uint32_t type, uint32_t id, std::vector<PackPointer> pointers = {}, Words words = {}, Words files_at = {}) {
        PackObject o;
        o.type = type, o.data_id = id;
        o.pointers = std::move(pointers), o.words = std::move(words), o.files_at = std::move(files_at);
        return o;
    }
    /// A shop's item: its GUID starts with @p guid, its item is on @p row of pack 0.
    static PackObject sold(uint32_t guid, uint32_t section, uint32_t row, uint32_t shop, Words more = {}) {
        more.insert(more.end(), {{0, guid}, {4, 9}, {80, shop}});
        return object(200, section, {{48, 0, row}}, std::move(more));
    }
    static PackObject in_folder(PackObject o, uint32_t folder) {
        o.folder = folder;
        return o;
    }
    /// So many of the shop's objects by their GUIDs, at +128 of the package on @p row.
    static PackObject package(uint32_t row, uint32_t name, uint32_t shop, const Words& parts) {
        Words words{{64, name}, {68, name + 1}, {72, name + 2}, {76, shop}, {96, static_cast<uint32_t>(parts.size())}};
        for (uint32_t i = 0; i < parts.size(); ++i) {
            const uint32_t at = 128 + 40 * i;
            words.insert(words.end(), {{at, 1000 + i}, {at + 16, parts[i].first}, {at + 20, 9}, {at + 32, parts[i].second}});
        }
        return object(202, 7, {{88, 1, row, 128}}, std::move(words));
    }

    std::vector<uint8_t> root = pack(0).write(
        {
            object(35, 70, {{264, 1, 0}}, {{44, 4}, {176, 9}, {96, 4}, {128, 101}, {132, 102}}, {{64, 1}}),
            object(35, 71, {{184, 0, 1, 320}, {328, 0, 0}, {344, 0, 2}}, {{44, 5}, {128, 103}, {192, 2}, {320, 1}, {336, 5}}, {{64, 2}}),
            object(35, 72, {}, {{44, 22}, {128, 104}}),
            // Two lists of one each, with their titles.
            object(35, 73, {{272, 0, 3, 320}, {344, 0, 3, 368}, {376, 0, 3, 416}, {400, 0, 3, 432}, {416, 0, 4}, {432, 0, 4}},
                   {{44, 5}, {128, 105}, {320, 301}, {352, 2}, {368, 302}, {384, 1}, {392, 303}, {408, 1}, {424, 1}, {440, 3}}),
            object(35, 74, {}, {{44, 15}, {128, 106}}, {{64, 3}}),
            object(35, 75, {{216, 0, 5, 320}, {328, 0, 5, 352}, {360, 0, 5, 384}, {384, 1, 2}}, {{44, 4}, {176, 15}, {128, 107}, {336, 1}, {352, 304}, {368, 1}}),
            in_folder(object(35, 76, {}, {{44, 4}, {176, 4}, {128, 108}}), 2),
            object(35, 77, {{248, 1, 3}}, {{44, 4}, {176, 10}, {128, 109}}),
            object(35, 78, {{248, 1, 4}}, {{44, 5}, {128, 110}}),
            object(35, 79, {{248, 1, 5}}, {{44, 4}, {176, 10}, {128, 111}}),
            object(35, 60, {{264, 1, 0}}, {{44, 4}, {128, 112}}),
        },
        folders, 411, files);
    std::vector<uint8_t> second = pack(1).write(
        {
            object(66, 80, {{136, 1, 0, 320}}, {{104, 161}, {128, 0}, {368, 3}, {372, 1}}, {{48, 4}, {88, 5}}),
            object(48, 90, {{72, 0, 4}}),
            object(302, 91, {}, {{76, 162}}, {{56, 6}, {64, 2}}),
            object(12, 93),
            object(240, 0, {{40, 1, 4, 320}, {328, 0, 9}}, {{48, 1}, {320, 2}}),
            object(51, 92, {}, {{60, 163}}, {{48, 6}}),
            object(68, 5, {}, {{44, 171}, {48, 172}}),
            sold(11, 6, 0, 1, {{72, 401}, {76, 402}, {84, 403}}),   // the other shop's lies first
            sold(12, 6, 0, 0, {{72, 404}}),
            sold(13, 7, 1, 0),
            sold(14, 7, 2, 0),
            sold(15, 11, 3, 0),
            sold(16, 9, 5, 0),
            sold(17, 11, 6, 0),
            sold(18, 9, 7, 0),
            sold(19, 9, 8, 0),
            sold(20, 6, 9, 1),
            object(201, 9, {{64, 1, 6}}, {{0, 21}, {4, 9}, {84, 405}}),
            object(201, 9, {{64, 1, 6}}, {{0, 22}, {4, 9}, {80, 1}}),
            object(22, 181, {}, {{0, 23}, {4, 9}, {48, 182}}),   // its name lies where others have an id
            package(kPackageRow, 501, 0, {{12, 1}, {14, 2}}),
            package(21, 511, 1, {{14, 2}, {11, 1}}),   // the same, with the other shop's entry
            package(22, 521, 0, {{12, 1}, {77, 1}, {23, 1}}),   // 77 is nothing
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    gems::GemStore load() const {
        return gems::load_gem_store([this](uint32_t id) { return read(id); });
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
