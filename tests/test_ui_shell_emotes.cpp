/// @file
/// @brief Tools > Emotes and finishers (castlemist/ui/shell_emotes.h): its lists, filters and search, who has which
///        move, and the window's model without an archive.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ui/shell_emotes.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
namespace fx = castlemist::skillfx;

bool pump_until(const std::function<bool()>& done) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(10)) return false;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(2);
    }
    return true;
}

constexpr uint64_t kRound = 8ull << 60;
uint64_t clip(const char* name) { return model::tokenizeBoneName(name); }

fx::BookEmote emote(uint32_t id, uint64_t what, uint32_t effect = 0) {
    fx::BookEmote e;
    e.id = id;
    e.clip = what;
    if (effect) {
        fx::EmoteEffect x;
        x.part.kind = 6;
        x.part.model = effect;
        e.effects.push_back(x);
    }
    return e;
}

/// "Waves" (1, and 4 again) on all bodies; "Drinks" (2) goes on, with an effect, on the human female; a roar (3) that
/// only a drake has; one nobody has (5); a wave with an effect (6); a finisher (9).
EmoteContent content() {
    EmoteContent c;
    c.book.emotes = {emote(1, clip("ueewave")), emote(2, clip("ueedrink"), 50), emote(3, clip("ughroar")), emote(4, clip("ueewave")),
                     emote(5, clip("ughlost")), emote(6, clip("ueewave"), 60)};
    c.texts.resize(6);
    c.texts[0] = {"\xE2\x80\xA6 waves.", "\xE2\x80\xA6 waves at %str1%.", "", true};
    c.texts[1] = {"\xE2\x80\xA6 drinks.", "", "/drink: Unlocked in the store.", true};
    c.texts[5] = {"\xE2\x80\xA6 waves a flag.", "", "", false};
    fx::BookFinisher f;
    f.id = 9;
    f.effects.push_back({c.book.emotes[1].effects[0].part, 0, false});
    c.book.finishers = {f};
    MountThing thing;
    thing.kind = MountKind::Finisher, thing.id = 9, thing.icon = 900;
    MountList things;
    things.list = {thing};
    c.finishers = std::make_shared<const MountList>(std::move(things));
    c.book.bodies = {{70, 700, 1}, {71, 700, 1}, {72, 720, 2}};
    for (auto& m : c.moves) m = {clip("ueewave")};
    c.moves[5] = {clip("ueewave"), clip("ueedrink") | kRound};
    std::ranges::sort(c.moves[5]);
    return c;
}
std::vector<uint64_t> creature_clips(uint32_t file) {
    return file == 700 ? std::vector<uint64_t>{clip("ughroar"), clip("ueewave")} : std::vector<uint64_t>{};
}
const EmoteEntry& entry(const EmoteList& l, uint32_t id) {
    return *std::ranges::find_if(l.emotes, [&](const EmoteEntry& e) { return std::ranges::find(e.ids, id) != e.ids.end(); });
}
std::string found(const EmoteList& l, EmoteFilter f, const char* typed = "") {
    std::vector<uint32_t> ids;
    for (const uint32_t i : find_emotes(l.emotes, f, typed)) ids.push_back(l.emotes[i].id);
    std::ranges::sort(ids);
    std::string s;
    for (const uint32_t id : ids) s += (s.empty() ? "" : " ") + std::to_string(id);
    return s;
}

struct Window {
    std::atomic<int> side{0};   ///< of the last picture
    std::unique_ptr<EmoteTool> tool;
    Window() {
        EmoteTool::Host h;
        h.dat_path = [] { return std::string("none"); };
        h.archive = [] { return uint64_t(1); };
        h.content = [] { return [](const std::function<bool()>&) { return std::make_shared<EmoteContent>(content()); }; };
        h.creatures = [] { return [](const fx::EmoteBook& b, const std::function<bool()>&) { return find_creature_moves(b, creature_clips); }; };
        h.prepare = [](HWND) {};
        h.picture = [this](Gw2Dat*, uint32_t, int s) {
            side = s;
            return EmoteTool::Icon{1, 1, {1, 2, 3, 255}};
        };
        h.map_ready = [] { return false; };   // nothing is loaded for the picture
        h.creature_name = [](uint32_t id) { return id == 71 ? std::string("Drake") : std::string(); };
        tool = std::make_unique<EmoteTool>(std::move(h));
        tool->start();
        for (int i = 0; i < 400 && (tool->reading() || tool->looking()); ++i) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
};
}  // namespace

CM_TEST(shell_emotes, the_same_move_with_the_same_effects_is_one_row) {
    const EmoteContent c = content();
    const EmoteList l = list_emotes(c, nullptr);
    CHECK_EQ(l.emotes.size(), size_t(5));
    CHECK_EQ(entry(l, 4).id, 1u);   // the one a player has gives the name
    CHECK_EQ(entry(l, 4).name, std::string("Waves"));
    CHECK_EQ(entry(l, 6).name, std::string("Waves a flag"));
    CHECK_EQ(entry(l, 4).about, std::string("All ten bodies"));
    CHECK_EQ(l.finishers.size(), size_t(1));
    CHECK_EQ(l.finishers.front().name, std::string("Finisher 9"));
}

CM_TEST(shell_emotes, a_name_from_the_clip_says_so) {
    const EmoteList l = list_emotes(content(), nullptr);
    CHECK(entry(l, 3).by_clip);
    CHECK_EQ(entry(l, 3).name, std::string("Roar"));
    CHECK(entry(l, 3).about.find("amed after its clip") != std::string::npos);
    CHECK(!entry(l, 1).by_clip);
    CHECK(l.emotes.back().by_clip);   // those come last
}

CM_TEST(shell_emotes, who_has_the_move) {
    const EmoteContent c = content();
    const CreatureMoves who = find_creature_moves(c.book, creature_clips);
    CHECK_EQ(who.models, size_t(2));   // two creatures share a model
    const EmoteList l = list_emotes(c, &who);
    CHECK_EQ(entry(l, 1).bodies, uint16_t(0x3FF));
    CHECK_EQ(entry(l, 2).bodies, uint16_t(1 << 5));
    CHECK(entry(l, 2).goes_on);
    CHECK(!entry(l, 1).goes_on);
    CHECK_EQ(entry(l, 3).creatures, size_t(1));
    CHECK_EQ(entry(l, 3).bodies, uint16_t(0));
    CHECK_EQ(entry(l, 5).creatures, size_t(0));
    CHECK(how_much_shown(c, entry(l, 5), false) == EmoteShown::NoBody);
    CHECK(how_much_shown(c, entry(l, 2), false) == EmoteShown::Whole);
    CHECK(how_much_shown(c, l.finishers.front(), true) == EmoteShown::Whole);
}

CM_TEST(shell_emotes, filters_and_search) {
    const EmoteContent c = content();
    const CreatureMoves who = find_creature_moves(c.book, creature_clips);
    const EmoteList l = list_emotes(c, &who);
    CHECK_EQ(found(l, EmoteFilter::All), std::string("1 2 3 5 6"));
    CHECK_EQ(found(l, EmoteFilter::Players), std::string("1 2"));
    CHECK_EQ(found(l, EmoteFilter::Bodies), std::string("1 2 6"));
    CHECK_EQ(found(l, EmoteFilter::Creatures), std::string("3"));
    CHECK_EQ(found(l, EmoteFilter::Nobody), std::string("5"));
    CHECK_EQ(found(l, EmoteFilter::Effects), std::string("2 6"));
    CHECK_EQ(found(l, EmoteFilter::GoesOn), std::string("2"));
    CHECK_EQ(found(l, EmoteFilter::All, "WAVES flag"), std::string("6"));
    CHECK_EQ(found(l, EmoteFilter::All, "/drink"), std::string("2"));
    CHECK_EQ(found(l, EmoteFilter::All, "4"), std::string("1"));   // a number of the row's others
    for (size_t i = 0; i < kEmoteFilters; ++i) CHECK(*emote_filter_name(static_cast<EmoteFilter>(i)) != 0);
}

CM_TEST(shell_emotes, the_sounds_of_the_body_start_with_each_clip) {
    fx::ActShow act;
    act.loops = true;
    act.rounds = 3;
    act.clips = {{fx::ActClip::Start, 1, 1.0}, {fx::ActClip::Round, 2, 2.0}, {fx::ActClip::End, 3, 0.5}};
    const auto clips = act_body_clips(act);
    CHECK_EQ(clips.size(), size_t(5));
    CHECK_EQ(clips[3].at, 5.0);
    CHECK_EQ(clips[4].at, 7.0);
    // And those of an effect's model, from its own script.
    act.effect_clips = {{1.5, 7, 0.8, 2.0, 339}};
    const auto both = act_body_clips(act);
    CHECK_EQ(both.size(), size_t(6));
    CHECK(both.back() == (BodyClip{1.5, 7, 0.8, 339, 2.0}));
    act = {};
    act.clips = {{fx::ActClip::Lies, 1, 0.4}, {fx::ActClip::Dies, 2, 2.0}};
    CHECK_EQ(act_body_clips(act).size(), size_t(1));
    CHECK_EQ(act_body_clips(act).front().at, fx::kLiesBefore);
}

CM_TEST(shell_emotes, the_window_finds_and_picks) {
    Window w;
    EmoteTool& t = *w.tool;
    CHECK(!t.reading() && !t.looking());
    CHECK_EQ(t.row_count(), size_t(5));
    CHECK_EQ(t.count(true), size_t(1));
    CHECK_EQ(t.count_of(EmoteFilter::Creatures), size_t(1));
    // What the search leaves out is shown all the same when it is asked for by number.
    t.search("drink");
    CHECK_EQ(t.row_count(), size_t(1));
    t.show(false, 4);
    CHECK_EQ(t.typed(), std::string());
    CHECK(t.picked_row() >= 0);
    CHECK_EQ(t.detail().name, std::string("Waves"));
    CHECK(t.detail().numbers.find("1, 4") != std::string::npos);
    CHECK(t.detail().wiki.kind == WikiKind::Emote);
    CHECK_EQ(t.picked_thing()->kind, std::string(favorite::kEmote));
    CHECK_EQ(t.who_names().size(), kEmoteBodies);
    t.show(true, 9);
    CHECK(t.finishers());
    CHECK(t.detail().finisher);
    CHECK_EQ(t.picked_thing()->kind, std::string(favorite::kFinisher));
    // Its picture is read as large as it is drawn, again on a screen of another scale.
    for (const int side : {32, 48}) {
        const auto row = static_cast<size_t>(t.picked_row());
        CHECK(!t.icon(row, side));
        CHECK(pump_until([&] { return t.icon(row, side) != nullptr; }));
        CHECK_EQ(w.side.load(), side);
    }
    CHECK(t.detail().notes.size() >= 2);   // what is our choice is said
    t.show(false, 999);
    CHECK(t.status().find("999") != std::string::npos);
    t.show_favorite(favorite::kEmote, 3);
    CHECK(!t.finishers());
    CHECK_EQ(t.detail().name, std::string("Roar"));
    CHECK(t.detail().bodies.find("1 kind of creature") != std::string::npos);
}
