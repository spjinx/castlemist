/// @file
/// @brief The spoken dialogs out of the content packs (castlemist/format/talks.h), on made-up packs
///        and texts.

#include "talk_fixture.h"
#include "test_framework.h"

#include <algorithm>

namespace {
using namespace castlemist;
using namespace castlemist::talk;

const Talks& talks() {
    static const Talks got = test::TalkContent().load();
    return got;
}
const Words& words() {
    static const Words got = read_words(talks(), test::TalkContent::texts());
    return got;
}
const Talk& one(uint32_t id) { return *std::ranges::find(talks().list, id, &Talk::id); }

} // namespace

CM_TEST(talks, have_their_turns_and_lines_in_order) {
    CHECK(talks().error.empty());
    CHECK_EQ(talks().list.size(), size_t{3});
    const Talk& story = one(7);
    CHECK(story.kind == Kind::Story);
    CHECK_EQ(story.turns.size(), size_t{3});
    CHECK_EQ(story.turns[0].size(), size_t{1});
    CHECK_EQ(story.turns[0][0].text, 10u);   // the line is in the other pack
    CHECK_EQ(story.turns[1].size(), size_t{2});
    CHECK_EQ(story.turns[2].size(), size_t{10});
    CHECK_EQ(story.turns[2][9].text, 29u);
    CHECK(one(9).turns.empty());
    CHECK(one(9).kind == Kind::Other);
}

CM_TEST(talks, know_who_speaks) {
    const auto who = [](uint32_t id, size_t turn) -> const Speaker& { return talks().speakers[one(id).turns[turn][0].speaker]; };
    CHECK_EQ(speaker_words(who(7, 0), words()), std::string("Taimi"));
    CHECK_EQ(who(7, 1).creature, 500u);   // no name of its own; the voice is one creature's
    CHECK_EQ(speaker_words(who(7, 1), words()), std::string("Rox"));
    CHECK_EQ(speaker_words(who(7, 2), words()), std::string("Your character"));
    CHECK_EQ(speaker_words(who(3, 0), words()), std::string("Name is locked (asura female)"));
    CHECK_EQ(who(3, 0).creature, 0u);     // two creatures have this voice
    CHECK_FALSE(speaker_known(who(3, 0), words()));
    CHECK_EQ(speaker_words(who(3, 1), words()), std::string("Not named"));
}

CM_TEST(talks, read_like_a_script) {
    const auto says = script(talks(), one(7), words());
    CHECK_EQ(says.size(), size_t{4});
    CHECK_EQ(says[0].words, std::string("Hello, \xE2\x80\xA6! Look at that."));
    CHECK_EQ(says[0].note, std::string());
    CHECK_EQ(says[1].note, std::string("One of 2 is said"));
    CHECK(says[1].first);
    CHECK_EQ(says[2].why, std::string("Locked (text 12)"));
    CHECK_FALSE(says[2].first);
    CHECK_EQ(says[3].words, std::string("Yes."));   // ten voices, one line
    CHECK_EQ(says[3].note, std::string());
    CHECK(says[3].player);
    CHECK_EQ(script_text(says), std::string("Taimi: Hello, \xE2\x80\xA6! Look at that.\nRox: A big one.\nRox: [Locked (text 12)]\nYour character: Yes.\n"));
}

CM_TEST(talks, put_the_locked_lines_of_a_turn_together) {
    const auto says = script(talks(), one(3), words());
    CHECK_EQ(says.size(), size_t{2});
    CHECK_EQ(says[0].why, std::string("Locked (text 12 and 2 more)"));
    CHECK_EQ(says[0].note, std::string("One of 3 is said"));
    CHECK_EQ(says[1].why, std::string("No text"));
    CHECK(script(talks(), one(9), words()).empty());
}

CM_TEST(talks, say_how_a_line_of_the_player_is_chosen) {
    Talks t;
    t.speakers = {{}, {.player = true}};
    Words w;
    for (uint32_t i = 1; i <= 20; ++i) w.list.push_back({.text = i, .words = "line " + std::to_string(i % 2)});
    const auto note = [&](uint32_t lines) {
        Turn turn;
        for (uint32_t i = 1; i <= lines; ++i) turn.push_back({i, 1});
        return script(t, {.turns = {turn}}, w).front().note;
    };
    CHECK_EQ(note(20), std::string("One of 2 is said"));
    CHECK_EQ(note(10), std::string("Not the same for every race and sex"));
    for (uint32_t i = 0; i < 20; ++i) w.list[i].words = "line " + std::to_string(i);
    CHECK_EQ(note(20), std::string("One is said, by race and sex"));
}

CM_TEST(talks, count_what_can_be_read) {
    const Facts story = facts_of(talks(), one(7), words());
    CHECK_EQ(story.lines, size_t{13});
    CHECK_EQ(story.open, size_t{12});
    CHECK_EQ(story.locked, size_t{1});
    CHECK(story.named);
    const Facts battle = facts_of(talks(), one(3), words());
    CHECK_EQ(battle.lines, size_t{4});
    CHECK_EQ(battle.open, size_t{0});
    CHECK_FALSE(battle.named);
}

CM_TEST(talks, say_where_they_belong_as_far_as_the_name_is_known) {
    CHECK_EQ(place_of("Gw2.World.Tyria.Jade.City._Dialog"), std::string("Jade"));
    CHECK_EQ(shown_folder("Gw2.World.Tyria.Jade.City._Dialog"), std::string("Jade > City"));
    CHECK_EQ(shown_folder("Gw2.World.Tyria.Jade.~Zz9+/.City"), std::string("Jade"));
    CHECK_EQ(place_of("Gw2.World.Tyria.~weocd"), std::string());
    CHECK_EQ(place_of(""), std::string());
    CHECK(one(3).folder.ends_with("~weocd"));
}

CM_TEST(talks, say_when_they_can_play_again) {
    CHECK_EQ(again_words(one(7)), std::string("after 5 minutes to 6 minutes"));
    CHECK_EQ(again_words(one(3)), std::string("at once"));
    CHECK_EQ(again_words({.again_min = 30, .again_max = 30}), std::string("after 30 seconds"));
    CHECK_EQ(again_words({.again_min = 0, .again_max = 90}), std::string("after up to 1 minute 30 seconds"));
    CHECK_EQ(again_words({.again_min = 1, .again_max = 60}), std::string("after 1 second to 1 minute"));
}

CM_TEST(talks, kinds_are_found_by_name) {
    for (size_t i = 0; i < kKinds; ++i) CHECK(kind_of(kind_name(static_cast<Kind>(i))) == static_cast<Kind>(i));
    CHECK(kind_of("meta EVENT") == Kind::MetaEvent);
    CHECK_FALSE(kind_of("shop").has_value());
}

CM_TEST(talks, without_packs_say_why) {
    const Talks none = load_talks([](uint32_t) { return std::vector<uint8_t>{}; });
    CHECK(none.list.empty());
    CHECK_FALSE(none.error.empty());
    CHECK(read_words(talks(), test::TalkContent::texts(), [] { return true; }).list.empty());
}
