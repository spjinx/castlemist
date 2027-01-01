/// @file
/// @brief A small content database with two seasons of stories and what hangs on their quests.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/stories.h"

#include <string>

namespace castlemist::test {

/// Season "Later" (order 2) has story 10 for humans, with two chapters: quest 100, then 101 or 102, then
/// 103, which leads back to 100; 105 is in no chain. 101 gives what 103 needs: to be of the Vigil.
/// Season "Sooner" (order 1) has story 11 with the one quest 104. Story 12 is in no season.
/// Quest 100 has two steps, a letter and the instance 1001 with a talk scene, a cutscene and three
/// spoken lines; its first step is on the open map 1000. Cutscene 601 is in the folder of an episode,
/// as quest 104 is. Map 1002 is of the quests 101 and 104.
struct StoryContent {
    using Words = std::vector<std::pair<uint32_t, uint32_t>>;
    static PackObject object(uint32_t type, uint32_t id, std::vector<PackPointer> pointers = {}, Words words = {}, Words files_at = {}) {
        PackObject o;
        o.type = type, o.data_id = id;
        o.pointers = std::move(pointers), o.words = std::move(words), o.files_at = std::move(files_at);
        return o;
    }
    static PackObject in(PackObject o, uint32_t row, uint32_t into) {
        o.within = {row, into};
        return o;
    }
    static PackObject at(PackObject o, uint32_t folder) {
        o.folder = folder;
        return o;
    }
    PackObject map(uint32_t id, uint32_t kind, uint32_t name, uint32_t picture, uint32_t folder = 0) const {
        PackObject o = object(45, id, {}, {{44, kind}, {360, name}}, {{104, 1}, {120, picture}});
        if (folder) {
            const auto code = folders[folder].code();
            o.texts_at = {{216, code}};
        }
        return o;
    }

    std::vector<PackFolder> folders{{u"Gw2", std::nullopt},
                                    {u"Gw2.Common", 0u},
                                    {u"Gw2.World", 0u},
                                    {u"Gw2.World.Test", 2u},
                                    {u"Gw2.World.Test.Talk", 3u},
                                    {u"Gw2.Common.Living World", 1u},
                                    {u"Gw2.Common.Living World.Season 03", 5u},
                                    {u"Gw2.Common.Living World.Season 03.Episode 01", 6u},
                                    {u"Gw2.Common.Cinematic", 1u},
                                    {u"Gw2.Common.Cinematic.Living World", 8u},
                                    {u"Gw2.Common.Cinematic.Living World.Season 03", 9u},
                                    {u"Gw2.Common.Cinematic.Living World.Season 03.Episode 01", 10u}};
    std::vector<uint32_t> files{0, 100, 200, 300, 400, 500, 600};
    std::vector<uint8_t> root = pack(0).write(
        {
            /* 0*/ object(389, 0, {}, {{44, 1}, {52, 2}}, {{56, 2}}),
            /* 1*/ object(389, 0, {}, {{44, 2}, {52, 1}}),
            /* 2*/ object(68, 10, {{56, 0, 0}, {88, 0, 5}, {112, 0, 4}}, {{44, 3}, {48, 4}, {52, 10}, {64, 2}, {120, 2}, {144, 5}, {192, 5}}),
            /* 3*/ object(68, 11, {{56, 0, 1}, {88, 0, 10}, {96, 0, 16}}, {{44, 6}, {64, 5}, {144, 1}}),
            /* 4*/ object(485, 0, {}, {{16, 7}}),
            // Behind its fields: two quests to go on with, 24 bytes each.
            /* 5*/ object(57, 100, {{56, 0, 2}, {64, 0, 4}, {120, 0, 5, 272}, {272, 0, 6}, {296, 0, 7}, {168, 0, 12}}, {{44, 9}, {80, 10}, {128, 2}, {176, 2}}, {{72, 3}}),
            /* 6*/ object(57, 101, {{56, 0, 2}, {64, 0, 4}, {120, 0, 6, 272}, {272, 0, 8}, {160, 0, 16}, {168, 0, 19}}, {{128, 1}, {176, 1}}),
            /* 7*/ object(57, 102, {{56, 0, 2}, {64, 0, 4}, {120, 0, 7, 272}, {272, 0, 8}}, {{44, 9}, {128, 1}}),
            /* 8*/ object(57, 103, {{56, 0, 2}, {64, 0, 4, 20}, {120, 0, 8, 272}, {272, 0, 5}, {152, 0, 16}}, {{44, 10}, {128, 1}}),
            /* 9*/ in(object(485, 0, {}, {{16, 8}}), 4, 20),
            /*10*/ at(object(57, 104, {{56, 0, 3}, {168, 0, 19}}, {{44, 9}, {176, 1}}), 7),
            /*11*/ object(57, 105, {{56, 0, 2}}),
            // Two steps, one behind the other, with a list of instances after them.
            /*12*/ object(341, 0, {{40, 1, 0}, {24, 0, 12, 256}, {80, 0, 14}, {256, 1, 2}}, {{32, 1}, {64, 11}, {68, 9}, {88, 2}}),
            /*13*/ in(object(341, 0, {{40, 1, 1}}, {{68, 12}}), 12, 112),
            /*14*/ object(343, 0, {}, {{20, 2}, {40, 17}, {72, 9}}),
            /*15*/ in(object(343, 0, {{56, 0, 18}}, {{20, 1}, {40, 4}, {72, 13}}), 14, 96),
            /*16*/ object(53, 671),
            /*17*/ object(43, 700, {{72, 0, 5}}, {{112, 14}, {116, 15}, {120, 16}}),
            /*18*/ object(63, 0, {}, {{48, 17}}),
            /*19*/ object(341, 0, {{40, 1, 11}}),
            /*20*/ object(68, 12, {}, {{64, 5}}),
        },
        folders, 490, files);
    std::vector<uint8_t> second = pack(1).write(
        {
            /* 0*/ map(1000, 5, 18, 4),
            /* 1*/ map(1001, 4, 19, 5, 3),
            /* 2*/ object(34, 0, {{48, 1, 1}, {64, 1, 0}}),
            // Behind its fields: two lines of 96 bytes, then the player and someone.
            /* 3*/ at(object(41, 500, {{56, 1, 3, 128}, {72, 1, 3, 320}, {408, 1, 4}},
                             {{64, 2}, {80, 2}, {144, 1}, {148, 20}, {240, 0}, {244, 21}, {320, 0}, {328, 5}, {332, 2}, {392, 1}, {400, 1}, {404, 1}}, {{48, 6}}), 4),
            /* 4*/ object(67, 900, {}, {{404, 22}}),
            /* 5*/ at(object(7, 600, {{64, 1, 5, 128}}, {{72, 2}, {128, 23}, {132, 9}}, {{48, 6}}), 3),
            /* 6*/ object(141, 0, {}, {{16, 24}}),
            /* 7*/ object(141, 0, {}, {{16, 25}}),
            // The player and a speaker, each with lines behind; the player's first is there twice.
            /* 8*/ at(object(175, 0, {{128, 1, 6}, {152, 1, 8}, {192, 1, 6}, {216, 1, 8}}), 4),
            /* 9*/ at(object(176, 0, {{128, 1, 7}, {152, 1, 9}, {200, 1, 2}, {224, 1, 9}}, {{72, 26}}), 4),
            /*10*/ at(object(7, 601, {}, {}, {{48, 5}}), 11),
            /*11*/ map(1002, 4, 27, 0),
            /*12*/ map(1003, 4, 27, 0),   // nobody's
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    story::Stories load() const {
        return story::load_stories([this](uint32_t id) { return read(id); });
    }

    /// All in one file; the numbers 9, 11 and 26 are locked.
    static cmap::TextSource texts() {
        cmap::TextSource s;
        s.manifest.per_file = 32;
        s.manifest.languages = {{70}};
        s.read = [](uint32_t) {
            static const std::vector<std::wstring> all = {
                L"zero", L"Later", L"Sooner", L"The Test", L"It is a test.", L"1325 AE", L"7. Only One", L"Part one", L"Part two", L"?", L"The Last Quest",
                L"?", L"I did it.", L"Go there", L"Dear friend,\ncome.", L"Anna", L"Come!", L"The Garden", L"Open Field", L"Small House: Night",
                L"Who are you?", L"Hello.", L"Anna", L"It ends.", L"Me first.", L"No, me.", L"?", L"Hall (Past)"};
            std::vector<uint8_t> b{'s', 't', 'r', 's'};
            for (size_t i = 0; i < all.size(); ++i) {
                const size_t len = 6 + all[i].size() * 2;
                const bool locked = i == 9 || i == 11 || i == 26;
                for (const uint8_t v : {uint8_t(len), uint8_t(len >> 8), uint8_t(0), uint8_t(0), uint8_t(locked ? 5 : 16), uint8_t(0)}) b.push_back(v);
                for (const wchar_t c : all[i]) b.push_back(uint8_t(c)), b.push_back(uint8_t(c >> 8));
            }
            return b;
        };
        return s;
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
