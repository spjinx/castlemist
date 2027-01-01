/// @file
/// @brief Tools > Spoken lines (castlemist/ui/shell_spoken.h, shell_spoken_list.h): the search, the
///        filters, the rows, the cache and the playing order, over made-up lines and a made-up player.

#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/shell_spoken.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>

namespace {
namespace fs = std::filesystem;
using namespace castlemist;
using namespace castlemist::ui::shell;
using Rows = std::vector<uint32_t>;

PackSpeaker creature(uint32_t id, uint32_t name, uint8_t race, uint8_t sex) {
    PackSpeaker s;
    s.type = 67;
    s.id = id;
    s.name_text = name;
    s.race = race;
    s.sex = sex;
    s.role = 40;
    return s;
}

SpokenScenes scenes() {
    SpokenScenes s;
    s.files = 3;
    s.lines[500] = {777, L"What a dragon fight"};
    return s;
}

/// Row 0 and 1: one text in two voices. 2: the player. 3: encrypted text and sound, only a voice told.
/// 4: nobody linked, no sound. 5: a named speaker whose name is encrypted. 6: a cutscene's line.
std::shared_ptr<SpokenFacts> facts() {
    auto f = std::make_shared<SpokenFacts>();
    f->speakers = {{}, creature(5, 900, 2, 1), {}, {}, creature(7, 901, 0, 0)};
    f->speakers[4].type = 176;   // a name in a script
    f->speakers[2].player = true;
    f->speakers[2].race = 4;
    f->speakers[2].sex = 1;
    f->speakers[3].type = 420;
    f->speakers[3].id = f->speakers[3].role = 41;
    f->speakers[3].race = 1;
    f->speakers[3].sex = 0;
    const PackSound locked{2003, 0, PackVoice::Locked}, none{0, 0, PackVoice::NoBank};
    f->rows = {{10, 100, 0, 1, 10, {2000, 2.4f, PackVoice::Play}},  {10, 101, 0, 2, 0, {2000, 62.0f, PackVoice::Play}},
               {11, 110, 0, 2, 0, {2001, 3.0f, PackVoice::Play}},  {12, 120, 0, 3, 0, locked},
               {13, 130, 0, 0, 0, none},                           {14, 140, 0, 4, 901, {2004, 0.2f, PackVoice::Play}},
               {0, 500, 777, 0, 0, {2005, 4.0f, PackVoice::Play}}};
    f->who = f->sounds = true;
    f->revision = "one";
    f->scenes = scenes();
    return f;
}

SpokenNames texts() {
    return {{10, {true, false, L"By the Six! The dragon is here."}},
            {11, {true, false, L"Caf\u00E9 is <c=@reminder>closed</c>,<br>the location\u2019s gone"}},
            {12, {true, true, {}}},
            {13, {true, false, L"Here is the dragon"}},
            {14, {true, false, L"\"By  the six,\" he said"}}};
}
SpokenNames names() { return {{900, {true, false, L"Queen Jennah"}}, {901, {true, true, {}}}}; }

SpokenList list(std::shared_ptr<const SpokenFacts> f = facts()) {
    auto t = make_spoken_texts(*f, texts(), scenes());
    return SpokenList(std::move(f), std::move(t), names());
}

Rows find(const std::string& words, const std::string& who = {}) {
    SpokenQuery q;
    q.words = words;
    q.who = who;
    Rows r = list().find(q);
    std::sort(r.begin(), r.end());
    return r;
}

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}

/// The application around the window: a player that plays until the test says it is over.
struct App {
    std::vector<uint32_t> asked;   ///< voices read, in order
    std::vector<uint32_t> opened;
    bool playing = false, device = true;
    int plays = 0, stops = 0;
    uint64_t player = 1, archive = 1;
    std::string dat;
    PackVoice state = PackVoice::Play;

    SpokenTool::Host host() {
        SpokenTool::Host h;
        h.dat_path = [this] { return dat; };
        h.revision = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.scenes = [] { return std::vector<uint32_t>(); };
        h.open_file = [this](uint32_t f) { opened.push_back(f); };
        h.sound = [this](uint32_t voice, snd::Pcm&) {   // the test's thread waits meanwhile
            asked.push_back(voice);
            return state;
        };
        h.play = [this](snd::Pcm&&) {
            ++plays;
            return playing = device;
        };
        h.playing = [this] { return playing; };
        h.stop = [this] {
            ++stops;
            playing = false;
        };
        h.player = [this] { return player; };
        return h;
    }
};
int place(const SpokenTool& t, uint32_t row) { return static_cast<int>(std::ranges::find(t.found(), row) - t.found().begin()); }
} // namespace

CM_TEST(ui_shell_spoken, a_search_does_not_care_about_capitals_accents_or_marks) {
    CHECK(spoken_fold(L"  CAF\u00C9  \u201CStra\u00DFe\u201D\n\u00C6on ") == "cafe strasse aeon");
    CHECK(spoken_fold(L"It\u2019s") == "it's");
    CHECK(spoken_plain(L"a <c=@x>red</c> word<br>here") == L"a red word here");
    CHECK(find("cafe") == Rows{2});
    CHECK(find("CAF\xC3\x89") == Rows{2});
    CHECK(find("location's") == Rows{2});
    CHECK(find("closed, the") == Rows{2});
}

CM_TEST(ui_shell_spoken, words_match_in_any_order_and_quotes_ask_for_the_exact_phrase) {
    CHECK(find("dragon the") == (Rows{0, 1, 4}));
    CHECK(find("drag") == (Rows{0, 1, 4, 6}));   // a part of a word, while it is typed
    CHECK(find("\"the dragon\"") == (Rows{0, 1, 4}));
    CHECK(find("\"dragon the\"").empty());
    CHECK(find("\"the drag\"").empty());         // whole words only
    CHECK(find("cat") == Rows{2});
    CHECK(find("\"cat\"").empty());
    CHECK(find("\"by the six\"") == (Rows{0, 1, 5}));   // quotes and spaces in the text do not count
    CHECK(find("\"by the six") == (Rows{0, 1, 5}));   // not closed yet
    CHECK(find("\"the dragon\" six") == (Rows{0, 1}));
    CHECK(find("dragon nothing").empty());
}

CM_TEST(ui_shell_spoken, the_terms_of_a_search) {
    CHECK(spoken_terms("").empty());
    CHECK(spoken_terms("  \"\" ").empty());
    CHECK(spoken_terms("a A b") == (std::vector<SpokenTerm>{{"a", false, 0}, {"b", false, 0}}));
    CHECK(spoken_terms("12 \"12\"") == (std::vector<SpokenTerm>{{"12", false, 12}, {"12", true, 0}}));
    CHECK(spoken_terms("99999999999")[0].number == 0);
    std::string many;
    for (int i = 0; i < 200; ++i) many += "w" + std::to_string(i) + " ";
    CHECK(spoken_terms(many).size() == 64);
    CHECK(find(many).empty());
}

CM_TEST(ui_shell_spoken, a_number_finds_a_text_or_a_voice_by_its_id) {
    CHECK(find("12") == Rows{3});         // an encrypted line has no words, but its numbers
    CHECK(find("101") == Rows{1});
    CHECK(find("500") == Rows{6});
    CHECK(find("99").empty());
}

CM_TEST(ui_shell_spoken, the_filters) {
    CHECK(find("", "queen") == Rows{0});
    CHECK(find("", "jennah QUEEN") == Rows{0});
    CHECK(find("", "player") == (Rows{1, 2}));
    CHECK(find("", "voice 40") == (Rows{0, 5}));
    CHECK(find("", "voice 4").empty());
    CHECK(find("dragon", "player") == Rows{1});
    const auto with = [](auto set) {
        SpokenQuery q;
        set(q);
        Rows r = list().find(q);
        std::sort(r.begin(), r.end());
        return r;
    };
    CHECK(with([](SpokenQuery& q) { q.race = 4; }) == (Rows{1, 2}));
    CHECK(with([](SpokenQuery& q) { q.race = 5; }) == (Rows{4, 6}));
    CHECK(with([](SpokenQuery& q) { q.sex = 1; }) == (Rows{0, 1, 2}));
    CHECK(with([](SpokenQuery& q) { q.race = 1, q.sex = 0; }) == Rows{3});
    CHECK(with([](SpokenQuery& q) { q.race = 1, q.sex = 1; }).empty());
    CHECK(with([](SpokenQuery& q) { q.plays = true; }) == (Rows{0, 1, 2, 5, 6}));
    CHECK(with([](SpokenQuery& q) { q.text = true; }) == (Rows{0, 1, 2, 4, 5, 6}));
    CHECK(with([](SpokenQuery& q) { q.texts = {10, 13}; }) == (Rows{0, 1, 4}));   // those of one quest
    CHECK(with([](SpokenQuery& q) { q.texts = {10, 13}, q.plays = true; }) == (Rows{0, 1}));
    CHECK(with([](SpokenQuery& q) { q.texts = {99}; }).empty());
    CHECK(with([](SpokenQuery&) {}).size() == 7);
}

CM_TEST(ui_shell_spoken, the_list_starts_with_the_lines_that_read_and_counts_honestly) {
    const SpokenList l = list();
    const Rows all = l.find({});
    CHECK(all.back() == 3);
    for (size_t i = 0; i < all.size(); ++i) CHECK(l.place(all[i]) == i);
    const SpokenCounts c = l.count();
    CHECK(c.lines == 7);
    CHECK(c.text == 6);
    CHECK(c.plays == 5);
    CHECK(c.locked == 1);
    CHECK(c.silent == 1);
    CHECK(c.who == 3);   // the queen and the player twice: an encrypted name does not say who it is
    CHECK(l.count({0, 3}) == (SpokenCounts{2, 1, 1, 1, 0, 1}));
}

CM_TEST(ui_shell_spoken, a_row_says_what_is_known_and_what_is_not) {
    App app;
    SpokenTool t(app.host());
    t.show(list(), {"English"});
    const SpokenTool::Row queen = t.row(place(t, 0)), locked = t.row(place(t, 3)), nobody = t.row(place(t, 4)), hidden = t.row(place(t, 5));
    CHECK(queen.line == "By the Six! The dragon is here." && queen.open);
    CHECK(queen.who.starts_with("Queen Jennah") && queen.known);
    CHECK(queen.voice == "Human female" && queen.length == "0:02" && queen.state == PackVoice::Play);
    CHECK(t.row(place(t, 1)).length == "1:02");
    CHECK(t.row(place(t, 1)).who == "Player character");
    CHECK(locked.line == "Text is encrypted" && !locked.open);
    CHECK(locked.who == "Not named" && !locked.known && locked.voice == "Charr male" && locked.length == "Encrypted");
    CHECK(nobody.who == "Not known" && nobody.voice.empty() && nobody.length == "No sound");
    CHECK(hidden.who.starts_with("Name is encrypted") && !hidden.known);
    CHECK(t.row(-1).line.empty() && t.row(7).line.empty());

    t.pick(place(t, 0));
    CHECK(t.detail().plays && t.detail().npc == castlemist::chat::encode_id(3, 10));
    CHECK(t.ids_line() == "text 10, voice 100, voice file 2000, NPC 5");
    t.open_voice_file();
    CHECK(app.opened == Rows{2000});
    CHECK(t.save_name().find("Queen Jennah") == 0 && t.save_name().ends_with("[voice 100].mp3"));
    t.pick(place(t, 3));
    CHECK(!t.detail().plays && t.detail().sound.starts_with("Can't be played."));
    CHECK(t.detail().npc.empty() && t.save_name().empty());
    t.pick(place(t, 5));
    CHECK(t.detail().npc == castlemist::chat::encode_id(3, 901));   // every NPC with that name
    t.pick(place(t, 6));
    CHECK(t.detail().who_note.find("cutscene") != std::string::npos);
    CHECK(t.ids_line() == "voice 500, voice file 2005, cutscene file 777");
}

CM_TEST(ui_shell_spoken, before_all_is_read_a_row_claims_nothing) {
    auto f = facts();
    f->who = f->sounds = false;
    for (auto& r : f->rows) r.who = 0, r.sound = {};
    App app;
    SpokenTool t(app.host());
    t.show(list(f), {});
    const SpokenTool::Row r = t.row(0);
    CHECK(!r.checked && r.length.empty() && r.who.empty());
    CHECK(t.counts().find("play") == std::string::npos && t.counts().find("speaker") == std::string::npos);
    SpokenQuery q;
    q.plays = true;
    t.search(q);
    CHECK(t.count() == 0 && t.empty_text().starts_with("Checking which lines play"));
}

CM_TEST(ui_shell_spoken, an_empty_result_says_why) {
    App app;
    SpokenTool t(app.host());
    t.show(list(), {});
    t.pick(0);
    SpokenQuery q;
    q.words = "zebra";
    t.search(q);
    CHECK(t.count() == 0 && t.picked() == -1 && !t.detail().any);
    CHECK(t.empty_text().find("6 of 7 lines") != std::string::npos);
    CHECK(t.counts().starts_with("0 of 7 lines"));
    t.play(0);
    t.play_all();
    CHECK(!t.playing_all() && app.asked.empty());
    q = {};
    q.who = "nobody at all";
    t.search(q);
    CHECK(t.empty_text() == "No line found.");
    t.search({});
    CHECK(t.count() == 7 && t.picked() == 0);   // the line picked before is there again
}

CM_TEST(ui_shell_spoken, a_click_plays_and_a_second_one_stops) {
    App app;
    SpokenTool t(app.host());
    t.show(list(), {});
    const int queen = place(t, 0);
    t.play(queen);
    CHECK(t.playing_at() == queen && t.row(queen).playing && t.picked() == queen);
    CHECK(pump_until([&] { return app.playing; }));
    CHECK(app.asked == Rows{100});
    t.play(queen);
    CHECK(!app.playing && t.playing_at() == -1);
    // Another line instead of the one that plays.
    t.play(queen);
    CHECK(pump_until([&] { return app.playing; }));
    t.play(place(t, 2));
    CHECK(pump_until([&] { return app.asked.size() == 3 && app.playing; }));
    CHECK(app.asked.back() == 110 && t.playing_at() == place(t, 2));
    // It ends by itself.
    app.playing = false;
    CHECK(pump_until([&] { return t.playing_at() == -1; }));
    CHECK(app.asked.size() == 3);
}

CM_TEST(ui_shell_spoken, a_line_that_cannot_play_says_so_and_plays_nothing) {
    App app;
    SpokenTool t(app.host());
    t.show(list(), {});
    t.play(place(t, 3));
    CHECK(t.playing_at() == -1 && t.picked() == place(t, 3));
    CHECK(t.status().find("can't be played") != std::string::npos && t.status().find("ncrypted") != std::string::npos);
    CHECK(app.asked.empty());
    // One whose sound turns out locked, and a player that does not open.
    app.state = PackVoice::Locked;
    t.play(place(t, 0));
    CHECK(pump_until([&] { return t.playing_at() == -1; }));
    CHECK(app.plays == 0 && t.status().find("ncrypted") != std::string::npos);
    app.state = PackVoice::Play;
    app.device = false;
    t.play(place(t, 0));
    CHECK(pump_until([&] { return t.playing_at() == -1; }));
    CHECK(t.status() == "The sound device did not open.");
}

CM_TEST(ui_shell_spoken, all_lines_on_show_play_one_after_another) {
    App app;
    SpokenTool t(app.host());
    t.show(list(), {});
    Rows want;
    for (const uint32_t row : t.found())
        if (t.list().fact(row).sound.state == PackVoice::Play) want.push_back(t.list().fact(row).voice);
    t.play_all();
    CHECK(t.playing_all());
    for (size_t i = 0; i < want.size(); ++i) {
        CHECK(pump_until([&] { return app.playing; }));
        CHECK(app.asked.size() == i + 1);
        CHECK(t.picked() == t.playing_at());   // the list goes along
        app.playing = false;
        CHECK(pump_until([&] { return app.playing || app.asked.size() > i + 1 || !t.playing_all(); }));
    }
    CHECK(pump_until([&] { return !t.playing_all(); }));
    CHECK(app.asked == want);
    // From the picked line on; the button stops it.
    app.asked.clear();
    t.pick(place(t, 5));
    t.play_all();
    CHECK(pump_until([&] { return app.playing; }));
    CHECK(app.asked == Rows{140});
    t.play_all();
    CHECK(!app.playing && !t.playing_all());
    // A search that drops the line lets it end, and nothing follows.
    t.pick(place(t, 0));
    t.play_all();
    CHECK(pump_until([&] { return app.playing; }));
    SpokenQuery q;
    q.words = "cafe";
    t.search(q);
    const size_t so_far = app.asked.size();
    app.playing = false;
    CHECK(pump_until([&] { return !t.playing_all(); }));
    CHECK(app.asked.size() == so_far);
}

CM_TEST(ui_shell_spoken, another_view_that_takes_the_player_ends_it) {
    App app;
    SpokenTool t(app.host());
    t.show(list(), {});
    t.play_all();
    CHECK(pump_until([&] { return app.playing; }));
    ++app.player;
    CHECK(pump_until([&] { return !t.playing_all(); }));
    CHECK(app.stops == 0 && app.playing);   // the other view's sound goes on
}

CM_TEST(ui_shell_spoken, closing_the_window_stops_the_sound_and_drops_what_is_read) {
    App app;
    {
        SpokenTool t(app.host());
        t.show(list(), {});
        t.play(0);
        CHECK(pump_until([&] { return app.playing; }));
    }
    CHECK(!app.playing && app.stops == 1);
    {
        SpokenTool t(app.host());
        t.show(list(), {});
        t.play(0);   // closed while the sound is still being read
    }
    pump_until([] { return false; }, 100);
    CHECK(!app.playing && app.plays == 1);
}

CM_TEST(ui_shell_spoken, without_an_archive_it_says_so) {
    App app;
    SpokenTool t(app.host());
    t.start();
    CHECK(t.failed() && t.count() == 0 && t.empty_text().starts_with("Open Gw2.dat first"));
    app.dat = "cm_no_such_archive.dat";
    ++app.archive;
    CHECK(pump_until([&] { return t.reading(); }));   // it sees that another archive is open
    CHECK(pump_until([&] { return !t.reading(); }));
    CHECK(t.failed() && !t.empty_text().empty());
}

CM_TEST(ui_shell_spoken, the_cache_comes_back_the_same_or_not_at_all) {
    const fs::path file = fs::current_path() / ("cm_ui_spoken_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    const auto f = facts();
    CHECK(save_spoken_facts(*f, file));
    const auto back = load_spoken_facts(file, "one", 0, 3);
    CHECK(back && back->rows == f->rows && back->who && back->sounds && back->scenes.lines.at(500).text == L"What a dragon fight" && back->speakers.size() == f->speakers.size());
    if (back) CHECK(list(std::make_shared<SpokenFacts>(*back)).count() == list().count());
    CHECK(!load_spoken_facts(file, "two", 0, 3));   // after a game update
    CHECK(!load_spoken_facts(file, "one", 1, 3));   // another language's voices
    CHECK(!load_spoken_facts(file, "one", 0, 0));   // read without the cutscenes
    std::string bytes;
    {
        std::ifstream in(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), {});
    }
    const auto with = [&](const std::string& b) {
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(b.data(), static_cast<std::streamsize>(b.size()));
        return load_spoken_facts(file, "one", 0, 3).has_value();
    };
    CHECK(with(bytes));
    for (const size_t n : {size_t(0), size_t(5), bytes.size() / 2, bytes.size() - 1}) CHECK(!with(bytes.substr(0, n)));
    for (size_t i = 0; i < bytes.size(); i += 3) {
        std::string bad = bytes;
        bad[i] = static_cast<char>(bad[i] ^ 0x41);
        CHECK(!with(bad));
    }
    std::error_code ec;
    fs::remove(file, ec);
    CHECK(!load_spoken_facts(file, "one", 0, 3));
}

CM_TEST(ui_shell_spoken, file_names_people_can_read) {
    auto f = facts();
    const SpokenList l = list(f);
    CHECK(spoken_file_name(l, 0).ends_with(" - By the Six! The dragon is here [voice 100]"));
    CHECK(spoken_file_name(l, 1).starts_with("Player character (Sylvari female) - "));
    CHECK(spoken_file_name(l, 3) == "Charr male [voice 120]");
    CHECK(spoken_file_name(l, 4).starts_with("Unknown speaker - "));
    CHECK(spoken_file_name(l, 0) != spoken_file_name(l, 1));
    for (uint32_t i = 0; i < l.size(); ++i) CHECK(spoken_file_name(l, i).find_first_of("<>:\"/\\|?*") == std::string::npos);
    CHECK(spoken_time(0) == "" && spoken_time(0.2f) == "0:01" && spoken_time(62) == "1:02");
}

CM_TEST(ui_shell_spoken, a_star_brings_its_line_back) {
    App app;
    SpokenTool t(app.host());
    CHECK(!t.picked_thing());
    t.show(list(), {});
    t.pick(place(t, 0));
    const auto queen = t.picked_thing();
    CHECK(queen && queen->kind == "spoken-line" && !queen->name.empty());
    t.search({.words = "no such words"});
    t.show_favorite(queen->kind, queen->id);
    CHECK(t.picked_thing() && t.picked_thing()->key() == queen->key());
    CHECK(t.picked() >= 0);
    CHECK(app.asked.empty());   // it only shows it
    t.show_favorite("spoken-line", 987654);
    CHECK_EQ(t.status(), std::string("Spoken line 987654 is not in your game files any more."));
}
