/// @file
/// @brief The Wiki button's lookup (castlemist/ui/wiki_pages.h), on answers written here.
///        Nothing in this file goes online or opens a browser.

#include "test_framework.h"

#include "castlemist/ui/wiki_pages.h"

#include <deque>
#include <string>
#include <vector>

using namespace castlemist::ui::shell;
using castlemist::character::HttpResponse;

namespace {

/// One page of an answer.
std::string page(const std::string& title, const std::string& context, const std::string& name, const std::string& ids = "",
                 const std::string& category = "", int space = 0, const std::string& exists = "1") {
    const auto text = [](const std::string& s) { return s.empty() ? std::string("[]") : "[\"" + s + "\"]"; };
    return "{\"" + title + "\":{\"printouts\":{\"c\":" + text(context) + ",\"n\":" + text(name) + ",\"i\":[" + ids + "],\"k\":" +
           (category.empty() ? "[]" : "[{\"fulltext\":\"Category:" + category + "\"}]") + "},\"fulltext\":\"" + title +
           "\",\"fullurl\":\"https://example.com/not-this\",\"namespace\":" + std::to_string(space) + ",\"exists\":\"" + exists + "\"}}";
}
HttpResponse answer(const std::vector<std::string>& pages) {
    std::string all;
    for (const std::string& p : pages) all += (all.empty() ? "" : ",") + p;
    return {200, "{\"query\":{\"results\":[" + all + "]}}", ""};
}
std::string by_number(const WikiThing& t, const std::vector<std::string>& pages) {
    return read_wiki_answer(answer(pages), t, {t.other ? t.other : t.number, {}}).page;
}
std::string by_name(const WikiThing& t, const std::vector<std::string>& pages) {
    return read_wiki_answer(answer(pages), t, {0, wiki_questions(t).back().name}).page;
}

/// A clock, a wiki and a browser that are none.
struct World {
    uint64_t ms = 1'000'000;
    int64_t day = 20'000;
    bool on = true, may = true, wrote = false;
    std::deque<std::function<void()>> work;
    std::vector<std::string> asked, opened, saved;
    std::string kept;
    HttpResponse reply = answer({page("Sunrise", "Item", "Sunrise", "30703")});

    WikiHost host() {
        WikiHost h;
        h.ticks = [this] { return ms; };
        h.now = [this] { return day * WikiMemory::kDay; };
        h.read_on = [this] { return on; };
        h.write_on = [this](bool v) { on = v, wrote = true; };
        h.may_ask = [this] { return may; };
        h.ask = [this](const std::string& url) { return asked.push_back(url), reply; };
        h.run = [this](std::function<void()> w) { return work.push_back(std::move(w)), true; };
        h.load = [this] { return kept; };
        h.save = [this](const std::string& text) { saved.push_back(text); };
        h.open = [this](const std::string& url) { opened.push_back(url); };
        return h;
    }
    void run() {
        while (!work.empty()) {
            const auto w = std::move(work.front());
            work.pop_front();
            w();
        }
    }
    /// Until nothing is left to do.
    void settle(WikiPages& p) {
        for (int i = 0; i < 20 && p.busy(); ++i) ms += WikiPages::kWaitMs, p.tick(), run();
        p.tick();
    }
};

const WikiThing kSunrise{WikiKind::Item, 30703, "Sunrise"};
const WikiThing kBook{WikiKind::Book, 391, "Research Journal"};

} // namespace

// ---------------------------------------------------------------- questions --

CM_TEST(wiki_pages, asks_by_number_then_by_name) {
    CHECK((wiki_questions(kSunrise) == std::vector<WikiQuestion>{{30703, {}}, {0, "Sunrise"}}));
    // The item of a mini, its own number is none of the wiki's.
    CHECK((wiki_questions({WikiKind::Mini, 125, "Mini Goedulf", 39104}) == std::vector<WikiQuestion>{{39104, {}}, {0, "Mini Goedulf"}}));
    CHECK((wiki_questions({WikiKind::Mini, 125, "Mini Goedulf"}) == std::vector<WikiQuestion>{{0, "Mini Goedulf"}}));
    // The book before the item with its name.
    CHECK((wiki_questions({WikiKind::Book, 391, "Research Journal", 95000}) == std::vector<WikiQuestion>{{0, "Research Journal"}, {95000, {}}}));
    // Without a name in English only the number is left.
    CHECK((wiki_questions({WikiKind::Item, 30703, ""}) == std::vector<WikiQuestion>{{30703, {}}}));
    CHECK(wiki_questions({WikiKind::Map, 15, ""}).empty());
    CHECK(wiki_questions({}).empty());
}

CM_TEST(wiki_pages, asks_for_stories_without_the_games_count) {
    CHECK_EQ(wiki_questions({WikiKind::Story, 23, "12. The Way In"}).back().name, std::string("The Way In"));
    CHECK_EQ(wiki_questions({WikiKind::Item, 1, "12. The Way In"}).back().name, std::string("12. The Way In"));
}

CM_TEST(wiki_pages, never_asks_for_a_name_with_a_meaning_in_a_question) {
    for (const char* name : {"A|B", "A]]B", "{{A}}", "<b>A</b>", "A::B", "~A", "!A", ":A", "A\nB", "  "})
        CHECK(wiki_questions({WikiKind::Map, 1, name}).empty());
    CHECK(wiki_questions({WikiKind::Map, 1, std::string(300, 'a')}).empty());
}

CM_TEST(wiki_pages, question_holds_the_number_or_the_name_only) {
    const std::string number = wiki_question_url({30703, {}});
    CHECK(number.starts_with("https://wiki.guildwars2.com/api.php?action=ask&"));
    CHECK(number.find("30703") != number.npos);
    const std::string name = wiki_question_url({0, "Salt & Pepper? #1 100% \"\xC3\x89\""});
    CHECK(name.find("Salt%20%26%20Pepper%3F%20%231%20100%25%20%22%C3%89%22") != name.npos);
    CHECK_EQ(name.find_first_of(" \"#[]|"), std::string::npos);
    for (const std::string& url : {number, name}) CHECK_EQ(url.find("astlemist"), std::string::npos);
}

// ------------------------------------------------------------------ answers --

CM_TEST(wiki_pages, number_counts_for_its_own_kind_only) {
    const std::vector<std::string> one = {
        page("Chainmail Leggings (skin)", "Skin", "Chainmail Leggings", "1"), page("Dueling", "Specialization", "Dueling", "1"),
        page("Slayer", "Achievement category", "Slayer", "1"), page("Slayer#achievement1", "Achievement", "Centaur Slayer", "1")};
    CHECK_EQ(by_number({WikiKind::Skin, 1, ""}, one), std::string("Chainmail Leggings (skin)"));
    CHECK_EQ(by_number({WikiKind::Achievement, 1, ""}, one), std::string("Slayer#achievement1"));
    CHECK_EQ(by_number({WikiKind::Item, 1, ""}, one), std::string());
    CHECK_EQ(by_number({WikiKind::Trait, 1, ""}, one), std::string());
    // An effect is a skill in the game's files.
    CHECK_EQ(by_number({WikiKind::Skill, 5590, ""}, {page("Signet of Air (effect)", "Effect", "Signet of Air", "5590,5796")}), std::string("Signet of Air (effect)"));
}

CM_TEST(wiki_pages, number_on_parts_of_a_page_is_that_page) {
    CHECK_EQ(by_number({WikiKind::Skill, 5491, "Fireball"},
                       {page("Fireball", "Skill", "Fireball", "5491"), page("Fireball#WvW,PvP", "Skill", "Fireball", "5491")}),
             std::string("Fireball"));
}

CM_TEST(wiki_pages, number_on_two_pages_needs_the_name_too) {
    const std::vector<std::string> two = {page("Old Hat", "Item", "Old Hat", "7"), page("Red Hat", "Item", "Red Hat", "7")};
    CHECK_EQ(by_number({WikiKind::Item, 7, "Red Hat"}, two), std::string("Red Hat"));
    CHECK_EQ(by_number({WikiKind::Item, 7, ""}, two), std::string());
}

CM_TEST(wiki_pages, name_counts_for_the_right_kind_only) {
    const std::vector<std::string> spark = {
        page("Spark", "", "", "", "Disambiguation articles"), page("Spark (Zephyrite)", "NPC", "Spark"), page("Spark (elemental)", "NPC", "Spark"),
        page("Spark (skin)", "Skin", "Spark", "6259"), page("Spark (weapon)", "Item", "Spark", "29167"), page("Spark (weapon)#recipe1", "Recipe", "Spark")};
    CHECK_EQ(by_name({WikiKind::Recipe, 9, "Spark"}, spark), std::string("Spark (weapon)"));
    CHECK_EQ(by_name({WikiKind::Creature, 9, "Spark"}, spark), std::string());   // which of the two?
    CHECK_EQ(by_name({WikiKind::Book, 9, "Spark"}, spark), std::string());
    CHECK_EQ(by_name({WikiKind::Map, 9, "Spark"}, spark), std::string());
}

CM_TEST(wiki_pages, name_of_several_is_the_page_called_just_that) {
    const std::vector<std::string> zojja = {page("Zojja", "NPC", "Zojja"), page("Zojja (phantasm)", "NPC", "Zojja")};
    CHECK_EQ(by_name({WikiKind::Creature, 9, "Zojja"}, zojja), std::string("Zojja"));
}

CM_TEST(wiki_pages, book_needs_a_page_about_a_book) {
    CHECK_EQ(by_name(kBook, {page("Research Journal", "Object", "Research Journal", "", "Books")}), std::string("Research Journal"));
    CHECK_EQ(by_name({WikiKind::Book, 5, "Return"}, {page("Return", "Skill", "Return", "9", "Bundle skills")}), std::string());
    CHECK_EQ(by_name({WikiKind::Book, 5, "Spark"}, {page("Spark (object)", "Object", "Spark", "", "Objects")}), std::string());
}

CM_TEST(wiki_pages, name_with_another_number_is_another_thing) {
    // Two skills are called Signet of Air; the wiki has the other one.
    CHECK_EQ(by_name({WikiKind::Skill, 3878, "Signet of Air"}, {page("Signet of Air", "Skill", "Signet of Air", "5572")}), std::string());
    // A page without a number says nothing against it.
    CHECK_EQ(by_name({WikiKind::Trait, 1013, "Malicious Training"}, {page("Malicious Training", "Trait", "Malicious Training")}), std::string("Malicious Training"));
    // The number on a part of the page counts, too.
    CHECK_EQ(by_name({WikiKind::Item, 8, "Sword"}, {page("Sword", "Item", "Sword"), page("Sword#item1", "Item", "Sword", "7")}), std::string());
    // An outfit's own number is not its item's.
    CHECK_EQ(by_name({WikiKind::Outfit, 119, "Butler Outfit"}, {page("Butler Outfit", "Item", "Butler Outfit", "99043")}), std::string("Butler Outfit"));
}

CM_TEST(wiki_pages, follows_a_name_that_is_sent_on) {
    CHECK_EQ(by_name({WikiKind::Outfit, 30, "Lyssa's Regalia"}, {page("Lyssa's Regalia Outfit", "Item", "Lyssa's Regalia Outfit", "75129")}),
             std::string("Lyssa's Regalia Outfit"));
    // Sent on to a book with quite another name: maybe that one, maybe not.
    CHECK_EQ(by_name({WikiKind::Book, 1, "Incident Report"}, {page("Confidential Document", "Object", "Confidential Document", "", "Books")}), std::string());
    CHECK_EQ(by_name({WikiKind::Creature, 1, "Al"}, {page("Alvar", "NPC", "Alvar")}), std::string());
    CHECK_EQ(by_name({WikiKind::Creature, 1, "Al the Tall"}, {page("Legendary Al the Tall", "NPC", "Legendary Al the Tall")}), std::string("Legendary Al the Tall"));
    CHECK_EQ(by_name({WikiKind::Creature, 1, "Al the Tall"}, {page("Shadow of Al the Tall", "NPC", "Shadow of Al the Tall")}), std::string());
    // A part of a long page: opened by its own name, the browser gets to that part.
    CHECK_EQ(by_name({WikiKind::Mastery, 1, "Exalted Lore"}, {page("Heart of Thorns mastery tracks", "", "", "", "Mastery tracks")}), std::string("Exalted Lore"));
    CHECK_EQ(by_name({WikiKind::Title, 7, "True Dragon"}, {page("PvP Conqueror", "Achievement category", "PvP Conqueror", "3", "Achievement categories"),
                                                           page("PvP Conqueror#achievement7883", "Achievement", "True Dragon", "7883")}),
             std::string("PvP Conqueror#achievement7883"));
    CHECK_EQ(by_name({WikiKind::Title, 1, "Traveler"}, {page("Traveler", "NPC", "Traveler")}), std::string());
}

CM_TEST(wiki_pages, mount_skin_is_not_the_mount) {
    const std::vector<std::string> raptor = {page("Raptor", "", "", "", "Mounts"), page("Raptor (item)", "Item", "Raptor", "84096", "Service items"),
                                             page("Raptor (mount skin)", "Item", "Raptor", "", "Raptor skins")};
    CHECK_EQ(by_name({WikiKind::MountSkin, 1, "Raptor"}, raptor), std::string("Raptor (mount skin)"));
}

CM_TEST(wiki_pages, none_and_no_answer_are_different) {
    const WikiQuestion q{30703, {}};
    const WikiAnswer none = read_wiki_answer(answer({}), kSunrise, q);
    CHECK(none.read && none.page.empty());
    const std::string good = answer({page("Sunrise", "Item", "Sunrise", "30703")}).body;
    CHECK(!read_wiki_answer({0, "", "no internet"}, kSunrise, q).read);
    CHECK(!read_wiki_answer({503, good, ""}, kSunrise, q).read);
    CHECK(!read_wiki_answer({200, "<html>sorry</html>", ""}, kSunrise, q).read);
    CHECK(!read_wiki_answer({200, good.substr(0, good.size() / 2), ""}, kSunrise, q).read);
    CHECK(!read_wiki_answer({200, R"({"error":{"code":"x"}})", ""}, kSunrise, q).read);
    CHECK(!read_wiki_answer({200, R"({"query":{"results":[7]}})", ""}, kSunrise, q).read);
    CHECK(!read_wiki_answer({200, R"({"query":{"results":[{"A":{"fulltext":3}}]}})", ""}, kSunrise, q).read);
    CHECK(!read_wiki_answer({200, good + std::string(kLongestWikiAnswer, ' '), ""}, kSunrise, q).read);
    // A page of a user, and one that is not there.
    CHECK_EQ(by_number(kSunrise, {page("User:Someone/Sunrise", "Item", "Sunrise", "30703", "", 2)}), std::string());
    CHECK_EQ(by_number(kSunrise, {page("Sunrise", "Item", "Sunrise", "30703", "", 0, "")}), std::string());
}

// ---------------------------------------------------------------- addresses --

CM_TEST(wiki_pages, page_address_is_made_here) {
    const std::string wiki = "https://wiki.guildwars2.com/wiki/";
    CHECK_EQ(wiki_page_url("Glob of Ectoplasm"), wiki + "Glob_of_Ectoplasm");
    CHECK_EQ(wiki_page_url("Slayer#achievement1"), wiki + "Slayer#achievement1");
    CHECK_EQ(wiki_page_url("Chasing Tales: A/B"), wiki + "Chasing_Tales:_A/B");
    CHECK_EQ(wiki_page_url("Salt & Pepper? 100% \"X\" #1"), wiki + "Salt_%26_Pepper%3F_100%25_%22X%22_%231");
    CHECK_EQ(wiki_page_url("\xE9\xBE\x8D \xC3\xA9"), wiki + "%E9%BE%8D_%C3%A9");
    CHECK_EQ(wiki_page_url("https://example.com/x"), wiki + "https://example.com/x");   // a name like any other
    for (const char* bad : {"", "..", "../w/index.php", "A/../B", "A/.", "/A", ":A", "A|B", "<A>", "A\r\nB", "Slayer#achievement", "Slayer#achievement1x"})
        CHECK_EQ(wiki_page_url(bad), std::string());
    CHECK_EQ(wiki_page_name("Slayer#achievement1"), std::string("Slayer"));
}

// ------------------------------------------------------------------- memory --

CM_TEST(wiki_pages, memory_forgets_a_no_before_a_page) {
    WikiMemory m;
    const int64_t now = 20'000 * WikiMemory::kDay;
    m.put(kSunrise, "Sunrise", now);
    m.put(kBook, "", now);
    WikiMemory again;
    again.load(m.save());
    CHECK(again.find(kSunrise, now) == "Sunrise");
    CHECK(again.find(kBook, now) == "");
    CHECK(!again.find({WikiKind::Item, 1, "Sunrise"}, now));
    CHECK(again.find(kBook, now + 20 * WikiMemory::kDay));
    CHECK(!again.find(kBook, now + 22 * WikiMemory::kDay));
    CHECK(again.find(kSunrise, now + 100 * WikiMemory::kDay));
    CHECK(!again.find(kSunrise, now + 200 * WikiMemory::kDay));
    CHECK(!again.find(kSunrise, now - 2 * WikiMemory::kDay));   // the clock was wrong
}

CM_TEST(wiki_pages, memory_has_a_limit_and_drops_the_oldest) {
    WikiMemory m;
    for (uint32_t i = 1; i <= WikiMemory::kMost + 1; ++i) m.put({WikiKind::Item, i, ""}, "Page", i);
    CHECK(m.size() <= WikiMemory::kMost);
    CHECK(m.size() >= WikiMemory::kMost / 2);
    CHECK(!m.find({WikiKind::Item, 1, ""}, WikiMemory::kMost));
    CHECK(m.find({WikiKind::Item, WikiMemory::kMost + 1, ""}, WikiMemory::kMost));
}

CM_TEST(wiki_pages, memory_leaves_out_what_is_odd) {
    WikiMemory m;
    m.load("not a file of ours");
    m.load(R"({"version":2,"pages":[["a","b",1]]})");
    m.load(R"({"version":1,"pages":[["1|1|0|","../x",1],["1|2|0|","Good",1],["1|3|0|","Good"],7]})");
    CHECK_EQ(m.size(), size_t{1});
    CHECK(m.find({WikiKind::Item, 2, ""}, 1) == "Good");
}

// ------------------------------------------------------------------- lookup --

CM_TEST(wiki_pages, waits_for_the_last_pick) {
    World w;
    WikiPages p(w.host());
    int changes = 0;
    const int window = p.join([&] { ++changes; });
    for (uint32_t i = 1; i <= 10; ++i) {   // through a list with the arrow key
        p.pick(window, {WikiKind::Item, i, ""});
        w.ms += 100;
        p.tick();
    }
    CHECK(w.work.empty());
    p.pick(window, kSunrise);
    w.ms += WikiPages::kWaitMs - 1;
    p.tick();
    CHECK(w.work.empty());
    w.ms += 1;
    p.tick();
    CHECK_EQ(w.work.size(), size_t{1});
    CHECK_EQ(p.page(window), std::string());
    w.run();
    p.tick();
    CHECK_EQ(p.page(window), std::string("Sunrise"));
    CHECK_EQ(changes, 1);
    CHECK_EQ(w.asked.size(), size_t{1});
    CHECK(w.asked[0].find("30703") != std::string::npos);
    p.open(window);
    CHECK((w.opened == std::vector<std::string>{"https://wiki.guildwars2.com/wiki/Sunrise"}));
}

CM_TEST(wiki_pages, asks_one_thing_at_a_time) {
    World w;
    WikiPages p(w.host());
    const int a = p.join({}), b = p.join({});
    p.pick(a, kSunrise);
    p.pick(b, {WikiKind::Item, 5, ""});
    w.ms += WikiPages::kWaitMs;
    p.tick(), p.tick(), p.tick();
    CHECK_EQ(w.work.size(), size_t{1});
    w.settle(p);
    CHECK_EQ(w.asked.size(), size_t{2});
    CHECK_EQ(p.page(a), std::string("Sunrise"));
    CHECK_EQ(p.page(b), std::string());
    CHECK(!p.busy());
}

CM_TEST(wiki_pages, answer_for_an_earlier_pick_shows_nothing) {
    World w;
    WikiPages p(w.host());
    const int window = p.join({});
    p.pick(window, kSunrise);
    w.ms += WikiPages::kWaitMs;
    p.tick();
    p.pick(window, {WikiKind::Item, 5, ""});
    w.run();
    p.tick();
    CHECK_EQ(p.page(window), std::string());
    p.pick(window, kSunrise);   // but it is known now
    CHECK_EQ(p.page(window), std::string("Sunrise"));
}

CM_TEST(wiki_pages, answer_is_kept_for_the_next_run) {
    World w;
    {
        WikiPages p(w.host());
        p.pick(p.join({}), kSunrise);
        w.settle(p);
    }
    CHECK_EQ(w.saved.size(), size_t{1});
    w.kept = w.saved.back();
    WikiPages p(w.host());
    const int window = p.join({});
    p.pick(window, kSunrise);
    CHECK_EQ(p.page(window), std::string("Sunrise"));
    CHECK(!p.busy());
    CHECK_EQ(w.asked.size(), size_t{1});
}

CM_TEST(wiki_pages, goes_quiet_without_an_answer) {
    World w;
    w.reply = {0, "", "no internet"};
    WikiPages p(w.host());
    const int window = p.join([] { CHECK(false); });
    p.pick(window, kSunrise);
    w.settle(p);
    CHECK_EQ(w.asked.size(), size_t{1});   // not by name as well
    CHECK(!p.busy());
    CHECK(w.saved.empty());
    for (uint32_t i = 1; i < 20; ++i) {   // more picks in the next minute ask nothing
        p.pick(window, {WikiKind::Item, i, ""});
        w.ms += 2000;
        p.tick(), w.run();
        CHECK(!p.busy());
    }
    CHECK_EQ(w.asked.size(), size_t{1});
    w.ms += WikiPages::kPauseMs;
    p.pick(window, {WikiKind::Item, 5, ""});
    w.settle(p);
    CHECK_EQ(w.asked.size(), size_t{2});
    // The second pause is longer.
    w.ms += WikiPages::kPauseMs;
    p.pick(window, {WikiKind::Item, 6, ""});
    w.ms += WikiPages::kWaitMs;
    p.tick(), w.run();
    CHECK_EQ(w.asked.size(), size_t{2});
}

CM_TEST(wiki_pages, switch_stops_all_of_it) {
    World w;
    WikiPages p(w.host());
    const int window = p.join({});
    p.pick(window, kSunrise);
    w.settle(p);
    CHECK_EQ(p.page(window), std::string("Sunrise"));
    p.set_on(false);
    CHECK(w.wrote && !w.on);
    CHECK_EQ(p.page(window), std::string());
    p.pick(window, {WikiKind::Item, 5, ""});
    p.pick(window, kSunrise);
    CHECK(!p.busy());
    w.settle(p);
    CHECK_EQ(p.page(window), std::string());
    CHECK_EQ(w.asked.size(), size_t{1});
    p.open(window);
    CHECK(w.opened.empty());
    p.set_on(true);
    CHECK_EQ(p.page(window), std::string("Sunrise"));
}

CM_TEST(wiki_pages, switched_off_while_a_request_is_out) {
    World w;
    WikiPages p(w.host());
    const int window = p.join({});
    p.pick(window, kSunrise);
    w.ms += WikiPages::kWaitMs;
    p.tick();
    p.set_on(false);
    w.run();   // it had not begun: nothing is sent
    p.tick();
    CHECK(w.asked.empty());
    CHECK_EQ(p.page(window), std::string());
}

CM_TEST(wiki_pages, asks_nothing_in_a_test_run) {
    World w;
    w.may = false;
    WikiPages p(w.host());
    p.pick(p.join({}), kSunrise);
    w.settle(p);
    CHECK(w.asked.empty() && w.work.empty());
    CHECK(!app_wiki_host().may_ask());   // this program has no window of the app
}

CM_TEST(wiki_pages, window_may_close_while_it_is_asked) {
    World w;
    WikiPages p(w.host());
    const int window = p.join([] { CHECK(false); });
    p.pick(window, kSunrise);
    w.ms += WikiPages::kWaitMs;
    p.tick();
    p.leave(window);
    w.run();
    p.tick();
    CHECK_EQ(p.page(window), std::string());
}

CM_TEST(wiki_pages, request_goes_to_the_wiki_only) {
    CHECK_EQ(ask_wiki("https://example.com/api.php?action=ask").status, 0);
    CHECK_EQ(ask_wiki("http://wiki.guildwars2.com/api.php?action=ask").status, 0);
}
