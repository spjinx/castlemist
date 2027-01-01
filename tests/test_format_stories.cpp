/// @file
/// @brief The stories reader (castlemist/format/stories.h) over a made-up content database.

#include "story_fixture.h"
#include "test_framework.h"

#include <atomic>

using namespace castlemist;
using namespace castlemist::story;
using Rows = std::vector<uint32_t>;

namespace {

const Stories& all() {
    static const Stories s = test::StoryContent().load();
    return s;
}
const Quest& quest(uint32_t id) {
    static const Quest none;
    const uint32_t at = all().find_quest(id);
    return at == kNone ? none : all().quests[at];
}
Rows ids(const Rows& quests) {
    Rows out;
    for (const uint32_t q : quests) out.push_back(all().quests.at(q).id);
    return out;
}
const Map& map(uint32_t id) {
    static const Map none;
    const auto it = std::ranges::find(all().maps, id, &Map::id);
    return it == all().maps.end() ? none : *it;
}

} // namespace

CM_TEST(stories, seasons_and_stories_in_the_games_order) {
    const Stories& a = all();
    CHECK(a.error.empty());
    CHECK_EQ(a.seasons.size(), 2u);
    CHECK_EQ(a.seasons[0].name_text, 2u);   // it has the lower number
    CHECK_EQ(a.seasons[1].picture, 200u);
    CHECK_EQ(a.seasons[1].api_id, "00000000-0000-0000-0000-000000000000");
    CHECK_EQ(a.stories.size(), 3u);
    CHECK_EQ(a.stories[0].id, 11u);
    CHECK_EQ(a.stories[1].id, 10u);
    CHECK_EQ(a.stories[2].id, 12u);         // in no season: last
    CHECK_EQ(a.stories[2].season, kNone);
    CHECK(a.seasons[1].stories == (Rows{1}));
    const Story& s = a.stories[1];
    CHECK_EQ(s.level, 10u);
    CHECK_EQ(std::string(race_name(s.race)), "Human");
    CHECK_EQ(s.when_text, 5u);
    CHECK(!s.unlocks);
    CHECK(a.stories[0].unlocks);
    CHECK_EQ(std::string(race_name(a.stories[0].race)), "");
    CHECK_EQ(a.find_story(12), 2u);
    CHECK_EQ(a.find_story(13), kNone);
}

CM_TEST(stories, quests_in_the_order_one_plays_them) {
    const Story& s = all().stories[1];
    CHECK(ids(s.quests) == (Rows{100, 101, 102, 103, 105}));
    CHECK_EQ(s.in_chain, 4u);
    CHECK_EQ(quest(100).stage, 1u);
    CHECK_EQ(quest(101).stage, 2u);
    CHECK_EQ(quest(102).stage, 2u);   // one or the other
    CHECK_EQ(quest(103).stage, 3u);
    CHECK_EQ(quest(105).stage, 0u);
    CHECK(ids(quest(100).next) == (Rows{101, 102}));
    CHECK(ids(quest(103).before) == (Rows{101, 102}));
    CHECK(ids(quest(103).next) == (Rows{100}));   // a way back does not count for the order
    CHECK_EQ(s.acts.size(), 2u);
    CHECK_EQ(s.acts[1].name_text, 8u);
    CHECK(ids(s.acts[0].quests) == (Rows{100, 101, 102}));
    CHECK(ids(s.acts[1].quests) == (Rows{103}));
    CHECK_EQ(all().only_quest(all().stories[0]), all().find_quest(104));
    CHECK_EQ(all().only_quest(s), kNone);
}

CM_TEST(stories, choices_come_from_what_a_quest_gives_or_needs) {
    CHECK(quest(101).choice == Choice::Vigil);
    CHECK(quest(103).choice == Choice::Vigil);
    CHECK(ids(quest(103).unlocked_by) == (Rows{101}));
    CHECK(quest(102).choice == Choice::None);
    CHECK_EQ(std::string(choice_name(Choice::Priory)), "Durmand Priory");
    CHECK(is_order(Choice::Priory));
    CHECK(!is_order(Choice::Skritt));
}

CM_TEST(stories, steps_goals_and_maps) {
    const Quest& q = quest(100);
    CHECK_EQ(q.level, 10u);
    CHECK_EQ(q.picture, 300u);
    CHECK_EQ(q.steps.size(), 2u);
    CHECK_EQ(q.steps[0].active_text, 11u);
    CHECK_EQ(all().maps.at(q.steps[0].map).id, 1000u);
    CHECK_EQ(q.steps[0].inside.size(), 1u);
    CHECK_EQ(q.steps[0].goals.size(), 2u);
    CHECK_EQ(q.steps[0].goals[0].number, 1u);   // by their numbers
    CHECK_EQ(q.steps[0].goals[0].area_text, 17u);
    CHECK_EQ(q.steps[0].goals[1].text, 9u);
    CHECK_EQ(q.steps[1].done_text, 12u);
    CHECK_EQ(q.own_maps.size(), 1u);            // both steps have the same one
    CHECK_EQ(all().maps[q.own_maps[0]].id, 1001u);
    CHECK_EQ(all().main_map(q), q.own_maps[0]);
    CHECK_EQ(all().picture_of(quest(101)), 0u);
    CHECK_EQ(all().maps.size(), 3u);            // 1003 is nobody's
    CHECK(ids(map(1002).quests) == (Rows{101, 104}));
    CHECK(map(1000).quests.empty());
    CHECK_EQ(map(1000).picture, 400u);
    CHECK_EQ(q.letters.size(), 1u);
    CHECK_EQ(q.letters[0].from_text, 15u);
}

CM_TEST(stories, what_lies_in_the_folder_of_a_map) {
    const Map& m = map(1001);
    CHECK(m.instance);
    CHECK_EQ(m.scenes.size(), 1u);
    const Scene& s = all().scenes.at(m.scenes.at(0));
    CHECK_EQ(s.file, 600u);
    CHECK_EQ(s.lines.size(), 2u);
    CHECK(!s.cast.at(s.lines[0].who).player);
    CHECK_EQ(s.cast[1].creature, 900u);
    CHECK_EQ(s.cast[1].name_text, 0u);
    CHECK_EQ(s.cast[1].creature_text, 22u);
    CHECK(s.cast.at(s.lines[1].who).player);
    CHECK_EQ(m.cutscenes.size(), 1u);
    CHECK(all().cutscenes.at(m.cutscenes.at(0)).lines == (Rows{23, 9}));
    CHECK_EQ(m.spoken.size(), 2u);              // one text twice, and one pointer to no line
    CHECK(m.spoken[0].player);
    CHECK_EQ(m.spoken[1].text, 25u);
    CHECK_EQ(m.spoken[1].name_text, 26u);
    CHECK(map(1002).scenes.empty());
    // By the name of an episode alone, and not once more for one that a map has.
    CHECK_EQ(all().episode_cutscenes.size(), 3u);
    CHECK_EQ(all().episode_cutscenes[0].size(), 1u);
    CHECK_EQ(all().cutscenes.at(all().episode_cutscenes[0].at(0)).id, 601u);
    CHECK(all().episode_cutscenes[1].empty());
}

CM_TEST(stories, names_and_where_they_come_from) {
    const Texts t = read_texts(all(), test::StoryContent::texts());
    const auto name = [&](uint32_t id) { return t.quests.at(all().find_quest(id)); };
    CHECK(name(100) == (QuestName{"Small House", QuestName::From::Map, 9}));
    CHECK_EQ(shown_name(name(101)), "No name");    // its map is another quest's too
    CHECK_EQ(shown_name(name(102)), "Locked (text 9)");
    CHECK(name(103) == (QuestName{"The Last Quest", QuestName::From::Own, 0}));
    CHECK(name(104) == (QuestName{"Only One", QuestName::From::Story, 9}));
    CHECK_EQ(t.text(14), "Dear friend,\ncome.");
    CHECK_EQ(t.name(all().scenes.at(0).cast.at(1)), "Anna");
    CHECK_EQ(t.name(all().scenes.at(0).cast.at(0)), "");
    CHECK_EQ(t.text(9), "");
    CHECK(t.locked(9));
    CHECK(!t.locked(3));
    CHECK_EQ(t.text(0), "");
    CHECK(read_texts(all(), test::StoryContent::texts(), [] { return true; }).quests.empty());
}

CM_TEST(stories, a_quests_name_out_of_a_maps) {
    CHECK_EQ(quest_name_of_map("Hallowed Ground: Kodash Bazaar"), "Hallowed Ground");
    CHECK_EQ(quest_name_of_map("One Path Ends\xE2\x80\x94The Ruins"), "One Path Ends");
    CHECK_EQ(quest_name_of_map("Operation: Bulwark"), "Operation: Bulwark");
    CHECK_EQ(quest_name_of_map("Lion's Arch (Past)"), "");
    CHECK_EQ(quest_name_of_map("???"), "");
    CHECK_EQ(quest_name_of_map(""), "");
    CHECK_EQ(quest_name_of_story("12. The Way In"), "The Way In");
    CHECK_EQ(quest_name_of_story("Prologue: Bound by Blood"), "Prologue: Bound by Blood");
    CHECK_EQ(quest_name_of_story("100"), "100");
}

CM_TEST(stories, says_why_there_are_none) {
    CHECK_EQ(load_stories([](uint32_t) { return std::vector<uint8_t>(); }).error, "This archive has no content database.");
    CHECK_EQ(load_stories([](uint32_t) { return std::vector<uint8_t>(64, 7); }).error, "The first content pack did not read.");
    const test::StoryContent content;
    std::atomic<int> asked = 0;
    CHECK(load_stories([&](uint32_t id) { return content.read(id); }, {}, [&] { return ++asked > 1; }).stopped);
}

CM_TEST(stories, a_cut_or_wild_pack_reads_without_harm) {
    const test::StoryContent content;
    const auto check = [](const Stories& s) {
        for (const Story& x : s.stories)
            for (const uint32_t q : x.quests) CHECK(q < s.quests.size());
        for (const Quest& q : s.quests) {
            for (const uint32_t m : q.own_maps) CHECK(m < s.maps.size());
            if (q.act != kNone) CHECK(q.act < s.stories.at(q.story).acts.size());
        }
        (void)read_texts(s, test::StoryContent::texts());
    };
    for (const uint32_t cut : {0u, 1u})
        for (size_t n = 0; n < (cut ? content.second : content.root).size(); n += 97)
            check(load_stories([&](uint32_t id) {
                auto b = content.read(id);
                if (id == cschema::CONTENT_ROOT_FILE_ID + cut && b.size() > n) b.resize(n);
                return b;
            }));
    // Every small number of the content becomes a huge one: no list is that long.
    for (const uint32_t wild : {0xFFFFFFFFu, 4097u, 4096u}) {
        auto root = content.root, second = content.second;
        for (auto* b : {&root, &second})
            for (size_t at = 4096; at + 4 <= b->size(); at += 4) {
                uint32_t v = 0;
                std::memcpy(&v, b->data() + at, 4);
                if (v == 1 || v == 2) std::memcpy(b->data() + at, &wild, 4);
            }
        check(load_stories([&](uint32_t id) { return id == cschema::CONTENT_ROOT_FILE_ID ? root : id == cschema::CONTENT_ROOT_FILE_ID + 1 ? second : std::vector<uint8_t>(); }));
    }
}

CM_TEST(stories, names_from_elsewhere_fill_the_locked_ones) {
    Texts t = read_texts(all(), test::StoryContent::texts());
    std::string asked;
    add_known_names(all(), t, [&](Named what, uint32_t id, const std::string&) -> std::string {
        if (what != Named::Quest) return {};
        asked += std::to_string(id) + " ";
        return id == 101 ? "" : "Quest " + std::to_string(id);
    });
    const auto name = [&](uint32_t id) { return t.quests.at(all().find_quest(id)); };
    CHECK(name(100) == (QuestName{"Quest 100", QuestName::From::Known, 0}));   // better than its map's
    CHECK_EQ(shown_name(name(101)), "No name");
    CHECK_EQ(name(103).text, "The Last Quest");   // the files' own stays
    CHECK_EQ(name(104).text, "Only One");
    CHECK(asked.find("103") == std::string::npos);
}
