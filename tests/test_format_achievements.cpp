/// @file
/// @brief The achievements reader (castlemist/format/achievements.h) over a made-up content database.

#include "achievement_fixture.h"
#include "test_framework.h"

#include <atomic>
#include <stdexcept>

using namespace castlemist;
using namespace castlemist::achieve;
using Rows = std::vector<uint32_t>;

namespace {

const Achievements& all() {
    static const Achievements a = test::AchievementContent().load();
    return a;
}
const Achievement& one(uint32_t id) {
    static const Achievement none;
    const uint32_t at = all().find(id);
    return at == kNone ? none : all().list[at];
}
const Thing& thing(const Gift& g) { return all().things.at(g.thing); }

} // namespace

CM_TEST(achievements, texts_tiers_and_rewards) {
    CHECK(all().error.empty());
    CHECK_EQ(all().list.size(), 4u);
    const Achievement& a = one(10);
    CHECK_EQ(a.name_text, 101u);
    CHECK_EQ(a.about_text, 102u);
    CHECK_EQ(a.count_text, 103u);
    CHECK_EQ(a.task_text, 104u);
    CHECK_EQ(a.tiers.size(), 2u);
    CHECK_EQ(a.tiers[0].count, 5u);
    CHECK_EQ(a.tiers[0].points, 10u);
    CHECK(!a.tiers[0].gift);
    CHECK_EQ(a.tiers[1].gift.count, 3u);
    CHECK_EQ(thing(a.tiers[1].gift).id, 70u);
    CHECK_EQ(a.points(), 25u);
    CHECK_EQ(a.goal(), 25u);
    CHECK_EQ(a.gift.count, 2u);
    CHECK_EQ(thing(a.gift).icon, 300u);
    CHECK(a.title != kNone);
    CHECK_EQ(all().titles[a.title].id, 30u);
    CHECK(all().titles[a.title].givers == (Rows{0}));
    CHECK(a.point != kNone);
    CHECK_EQ(all().points[a.point].id, 50u);
    CHECK(all().points[a.point].givers == (Rows{0}));
    CHECK_EQ(a.link(), "[&DgoAAAA=]");
}

CM_TEST(achievements, steps_with_things_and_texts) {
    const Achievement& a = one(10);
    CHECK(a.kind == Achievement::Kind::Steps);
    CHECK_EQ(a.needed, 2u);
    CHECK_EQ(a.steps.size(), 3u);
    CHECK_EQ(a.steps[0].things.size(), 1u);
    CHECK(all().things[a.steps[0].things[0]].kind == Thing::Kind::Item);
    CHECK_EQ(a.steps[1].things.size(), 2u);
    const Thing& mini = all().things[a.steps[1].things[0]];
    CHECK(mini.kind == Thing::Kind::Mini);
    CHECK_EQ(mini.id, 90u);
    CHECK_EQ(mini.item, 70u);
    CHECK_EQ(mini.name_text, 151u);   // its item's
    CHECK_EQ(mini.icon, 500u);
    CHECK_EQ(mini.link(), all().things[a.steps[0].things[0]].link());
    const Thing& skin = all().things[a.steps[1].things[1]];
    CHECK(skin.kind == Thing::Kind::Skin);
    CHECK_EQ(skin.icon, 400u);
    CHECK_EQ(a.steps[2].things.size(), 1u);
    CHECK(all().things[a.steps[2].things[0]].kind == Thing::Kind::Achievement);
    CHECK_EQ(all().things[a.steps[2].things[0]].id, 13u);
    CHECK_EQ(a.steps[2].text, 111u);
    CHECK_EQ(a.steps[0].text, 0u);
}

CM_TEST(achievements, daily_ones_and_what_comes_first) {
    const Achievement& a = one(11);
    CHECK(a.kind == Achievement::Kind::Count);
    CHECK(a.steps.empty());   // 40 is its goal, not a list's length
    CHECK(a.daily());
    CHECK(a.repeats);
    CHECK_EQ(a.point_cap, 150u);
    CHECK_EQ(a.before, all().find(10));
    CHECK_EQ(one(12).coins, 5000u);
    CHECK_EQ(one(12).locked_text, 107u);
    CHECK_EQ(thing(one(12).daily_extra).id, 70u);
    CHECK(one(13).has(Achievement::Hidden));
}

CM_TEST(achievements, groups_and_categories_in_the_games_order) {
    const Achievements& a = all();
    CHECK_EQ(a.groups.size(), 2u);
    CHECK_EQ(a.groups[0].name_text, 133u);
    CHECK_EQ(a.groups[1].name_text, 131u);
    CHECK_EQ(a.categories.size(), 3u);
    CHECK_EQ(a.categories[0].id, 21u);   // its group comes first; it is a seasonal one
    CHECK_EQ(a.categories[1].id, 20u);
    CHECK_EQ(a.categories[2].id, 22u);
    CHECK_EQ(a.categories[2].group, kNone);
    CHECK(a.groups[0].categories == (Rows{0}));
    // One for the summary first, then by order; the same one twice counts once.
    CHECK(a.categories[1].members == (Rows{1, 2, 0}));
    CHECK(a.categories[0].members == (Rows{1, 2, 0}));   // of the day and of the pool
    CHECK(a.categories[2].members == (Rows{2}));
    CHECK(one(12).categories == (Rows{0, 1, 2}));
    CHECK(one(13).categories.empty());
    CHECK_EQ(a.icon_of(one(11)), 100u);
    CHECK_EQ(a.icon_of(one(10)), 200u);   // its category's
    CHECK_EQ(a.icon_of(one(13)), 0u);
}

CM_TEST(achievements, masteries_and_their_points) {
    const Achievements& a = all();
    CHECK_EQ(a.regions.size(), 1u);
    CHECK_EQ(a.regions[0].name_text, 171u);
    CHECK_EQ(a.regions[0].icon, 600u);
    CHECK(a.regions[0].masteries == (Rows{0}));
    CHECK(a.regions[0].points == (Rows{0}));
    CHECK_EQ(a.masteries.size(), 1u);
    const Mastery& m = a.masteries[0];
    CHECK_EQ(m.need_text, 182u);
    CHECK_EQ(m.picture, 600u);
    CHECK_EQ(m.levels.size(), 2u);
    CHECK_EQ(m.levels[0].experience, 1000u);
    CHECK_EQ(m.levels[0].how_text, 185u);
    CHECK_EQ(m.levels[0].icon, 600u);
    CHECK_EQ(m.levels[1].points, 2u);   // 3 with the first
    CHECK_EQ(m.levels[1].experience, 2000u);
    CHECK_EQ(a.points.size(), 1u);
    const MasteryPoint& p = a.points[0];
    CHECK(p.on_map);
    CHECK_EQ(p.map, 1043u);
    CHECK_EQ(p.area_text, 191u);
    CHECK_EQ(p.pos[0], 10.5f);
    CHECK_EQ(p.pos[2], -300.0f);
}

CM_TEST(achievements, names_that_are_known_need_no_text) {
    const auto names = name_achievements(all(), {}, [](uint32_t type, uint32_t id) {
        return type == 0 && id == 10 ? std::string("Known") : type == 35 ? std::string("A sword") : std::string();
    });
    CHECK_EQ(names.list.size(), 4u);
    CHECK_EQ(names.list[0].text, "Known");
    CHECK(names.list[0].from == Name::From::Known);
    CHECK_EQ(shown_name(names.list[1]), "No name");
    CHECK_EQ(names.things.size(), all().things.size());
    for (size_t i = 0; i < names.things.size(); ++i)
        if (all().things[i].kind == Thing::Kind::Mini) CHECK_EQ(names.things[i].text, "A sword");   // its item's
    CHECK(name_achievements(all(), {}, {}, [] { return true; }).list.empty());
}

CM_TEST(achievements, numbers_go_where_the_game_fills_them_in) {
    CHECK_EQ(fill_goal("\xE2\x80\xA6/\xE2\x80\xA6 Games Played", 25, true), "0/25 Games Played");
    CHECK_EQ(fill_goal("\xE2\x80\xA6/3 Zones", 25, true), "0/3 Zones");
    CHECK_EQ(fill_goal("Play \xE2\x80\xA6 games.", 25, false), "Play 25 games.");
    CHECK_EQ(fill_goal("Play \xE2\x80\xA6 games.", 0, false), "Play \xE2\x80\xA6 games.");
    CHECK_EQ(fill_goal("Nothing", 25, true), "Nothing");
}

CM_TEST(achievements, says_why_there_are_none) {
    const auto none = load_achievements([](uint32_t) { return std::vector<uint8_t>(); });
    CHECK_EQ(none.error, "This archive has no content database.");
    const auto junk = load_achievements([](uint32_t) { return std::vector<uint8_t>(64, 7); });
    CHECK_EQ(junk.error, "The first content pack did not read.");
}

CM_TEST(achievements, stops_and_passes_errors_on) {
    const test::AchievementContent content;
    std::atomic<int> asked = 0;
    const auto got = load_achievements([&](uint32_t id) { return content.read(id); }, {}, [&] { return ++asked > 1; });
    CHECK(got.stopped);
    CHECK(got.list.empty());
    bool threw = false;
    try {
        load_achievements([&](uint32_t id) -> std::vector<uint8_t> {
            if (id != cschema::CONTENT_ROOT_FILE_ID) throw std::runtime_error("disk");
            return content.root;
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

CM_TEST(achievements, a_cut_pack_reads_without_harm) {
    // Every length of either pack: a list, or none, but no read past its end.
    const test::AchievementContent content;
    for (const uint32_t cut : {0u, 1u})
        for (size_t n = 0; n < (cut ? content.second : content.root).size(); n += 97) {
            const auto got = load_achievements([&](uint32_t id) {
                auto b = content.read(id);
                if (id == cschema::CONTENT_ROOT_FILE_ID + cut && b.size() > n) b.resize(n);
                return b;
            });
            for (const Category& c : got.categories)
                for (const uint32_t m : c.members) CHECK(m < got.list.size());
        }
}

CM_TEST(achievements, wild_counts_read_nothing) {
    test::AchievementContent content;
    // Every word of the content that is a small number becomes a huge one: no list is that long.
    for (const uint32_t wild : {0xFFFFFFFFu, 4097u, 4096u}) {
        auto root = content.root;
        for (size_t at = 0; at + 4 <= root.size(); at += 4) {
            uint32_t v = 0;
            std::memcpy(&v, root.data() + at, 4);
            if (at > 4096 && (v == 2 || v == 4)) std::memcpy(root.data() + at, &wild, 4);
        }
        const auto got = load_achievements([&](uint32_t id) { return id == cschema::CONTENT_ROOT_FILE_ID ? root : content.read(id); });
        for (const Achievement& a : got.list) CHECK(a.tiers.size() <= 4096);
    }
}
