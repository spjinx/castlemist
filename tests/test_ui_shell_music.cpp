/// @file
/// @brief Tools > Music player without its window: the own playlists' file and the queue
///        (castlemist/ui/music_lists.h), and the model (castlemist/ui/shell_music.h) over a
///        made-up library. The player runs on the silent clock.

#include "test_framework.h"

#include "castlemist/ui/shell_music.h"

#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <utility>

namespace {
namespace fs = std::filesystem;
using namespace castlemist;
using namespace castlemist::ui;
using shell::MusicTool;
using Files = std::vector<uint32_t>;
using PlaceKind = MusicTool::PlaceKind;
using Column = MusicTool::Column;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_ui_music_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) fs::remove(e.path(), ec);
        fs::remove(root, ec);
    }
    fs::path lists() const { return root / "music_lists.json"; }
};

std::string text_of(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

bool pump_until(const std::function<bool()>& done, int budget_ms = 15000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}
void pump(int ms) {
    const DWORD start = GetTickCount();
    pump_until([&] { return GetTickCount() - start >= static_cast<DWORD>(ms); });
}

// ------------------------------------------------------------- a made-up app --

// Map 500 has the lists meadow (day) and fight; 600 only fight; 700 nothing. "loose" is on none.
std::shared_ptr<music::Library> library(bool tied) {
    auto lib = std::make_shared<music::Library>();
    using K = music::Kind;
    lib->lists = {{"fight", K::Battle, 0, 0, {31, 32}}, {"loose", K::Boss, 0, 0, {41}}, {"meadow", K::Exploring, music::Day, 0, {11, 12, 13}}};
    if (tied) {
        lib->maps = {{500, {{2, music::Day, music::Proof::Script}, {0, music::AnyTime, music::Proof::Name}}},
                     {600, {{0, music::AnyTime, music::Proof::Place}}}};
        lib->maps[0].quiet_night = music::QuietNight::Likely;
        lib->tied = true;
    }
    lib->finish();
    return lib;
}

struct FakeApp {
    Scratch scratch;
    std::string path = "a.dat";
    uint64_t archive = 1, serial = 1;
    std::vector<MusicTool::Map> maps = {{500, "Queensdale", true, {"MeadowZone"}}, {600, "Ashford", true, {"Ash"}}, {700, "Quiet Hall", true, {}}, {800, "Dev", false, {"Dev"}}};
    bool maps_coming = false;
    int quieted = 0;
    std::function<void()> heard;
    std::map<std::string, std::string> settings;
    std::mutex m;               // guards the rest: the reading runs on other threads
    Files decoded;
    std::set<uint32_t> broken;
    double seconds = 60;
    std::map<std::string, uint32_t> saved;
    std::string error;

    FakeApp() { snd::MusicPlayer::set_silent(true, 1); }
    ~FakeApp() { snd::MusicPlayer::set_silent(false); }

    MusicTool::Host host() {
        MusicTool::Host h;
        h.dat_path = [this] { return path; };
        h.archive = [this] { return archive; };
        h.want_maps = [] {};
        h.maps = [this] { return maps; };
        h.maps_serial = [this] { return serial; };
        h.maps_status = [] { return std::string("No maps."); };
        h.maps_coming = [this] { return maps_coming; };
        h.open = [](const std::string&) { return std::make_shared<Gw2Dat>(); };
        h.read = [this](Gw2Dat&, const std::vector<music::MapFile>& files, std::function<bool()>, std::function<void(MusicTool::LibraryPtr)> ready,
                        std::string& why) -> MusicTool::LibraryPtr {
            std::lock_guard lock(m);
            why = error;
            if (!error.empty()) return nullptr;
            ready(library(false));
            return library(!files.empty());
        };
        h.lengths = [](Gw2Dat&, const Files& files, const std::atomic<bool>&) {
            MusicTool::Lengths out;
            for (const uint32_t f : files) out[f] = static_cast<float>(100 - f);
            return out;
        };
        h.decode = [this](Gw2Dat&, uint32_t file, std::string& why) -> std::shared_ptr<const snd::Pcm> {
            std::lock_guard lock(m);
            decoded.push_back(file);
            if (broken.contains(file)) return why = "no sound", nullptr;
            auto p = std::make_shared<snd::Pcm>();
            p->channels = 1, p->sampleRate = 1000;
            p->samples.assign(static_cast<size_t>(seconds * 1000), 1);
            return p;
        };
        h.save = [this](Gw2Dat&, uint32_t file, fs::path to, std::string& why) {
            std::lock_guard lock(m);
            if (broken.contains(file)) return why = "no sound", false;
            saved[to.filename().string()] = file;
            return true;
        };
        h.extension = [](Gw2Dat&, uint32_t) { return std::string(".ogg"); };
        h.lists_file = scratch.lists();
        h.setting = [this](const char* name) { return settings[name]; };
        h.keep_setting = [this](const char* name, const std::string& v) { settings[name] = v; };
        h.quiet_viewers = [this] { ++quieted; };
        h.on_viewer_sound = [this](std::function<void()> f) { heard = std::move(f); };
        return h;
    }
};

bool ready(MusicTool& t) {
    return pump_until([&] { return !t.busy() && t.pieces_line().find(", ") != std::string::npos; });
}
std::vector<std::string> names(const MusicTool& t) {
    std::vector<std::string> out;
    for (size_t i = 0; i < t.place_count(); ++i) out.push_back(t.place_row(i).name + (t.place_row(i).count.empty() ? "" : " " + t.place_row(i).count));
    return out;
}
Files files(const MusicTool& t) {
    Files out;
    for (size_t i = 0; i < t.piece_count(); ++i) out.push_back(t.piece_file(i));
    return out;
}
bool playing(MusicTool& t, const std::string& title) {
    return pump_until([&] { return t.now().playing && !t.now().loading && t.now().title.starts_with(title); });
}
} // namespace

// --------------------------------------------------------- the own playlists --

CM_TEST(music_lists, a_list_survives_the_file) {
    const Scratch s;
    MusicLists a, b;
    std::string why;
    CHECK(a.load(s.lists(), &why));   // no file: no lists
    const size_t one = a.add("Evening \xC3\xA4");
    CHECK_EQ(a.put(one, {5, 7, 5, 0, 9}), size_t(3));
    a.add("");
    CHECK(a.save(s.lists(), &why));
    CHECK(b.load(s.lists(), &why));
    CHECK(a.all() == b.all());
    CHECK(b.all()[0].files == (Files{5, 7, 9}));
    CHECK_EQ(b.all()[1].name, std::string("New playlist"));
}

CM_TEST(music_lists, a_damaged_file_says_so_and_changes_nothing) {
    const Scratch s;
    MusicLists a;
    a.add("mine");
    for (const char* bad : {"{", "[]", R"({"version":2,"lists":[]})", R"({"version":1,"lists":[{"name":"x","files":[-1]}]})",
                            R"({"version":1,"lists":[{"name":"x","files":["a"]}]})", R"({"version":1,"lists":[{"files":[1]}]})"}) {
        std::ofstream(s.lists(), std::ios::binary | std::ios::trunc) << bad;
        std::string why;
        CHECK_FALSE(a.load(s.lists(), &why));
        CHECK_FALSE(why.empty());
        CHECK_EQ(a.all().size(), size_t(1));
        CHECK_EQ(text_of(s.lists()), std::string(bad));
    }
}

CM_TEST(music_lists, names_stay_different) {
    MusicLists a;
    CHECK_EQ(a.add(" Walk "), size_t(0));
    CHECK_EQ(a.add("Walk"), size_t(1));
    CHECK_EQ(a.all()[0].name, std::string("Walk"));
    CHECK_EQ(a.all()[1].name, std::string("Walk 2"));
    CHECK_FALSE(a.rename(1, "Walk"));
    CHECK_FALSE(a.rename(1, "  "));
    CHECK(a.rename(1, "Walk 2"));
    CHECK(a.rename(1, "Run"));
    CHECK_FALSE(a.rename(9, "x"));
}

CM_TEST(music_lists, moving_keeps_the_picked_ones_together) {
    MusicLists a;
    a.put(a.add("x"), {1, 2, 3, 4, 5});
    CHECK(a.move(0, {3, 4}, true));
    CHECK(a.all()[0].files == (Files{1, 3, 4, 2, 5}));
    CHECK(a.move(0, {1, 3}, false));
    CHECK(a.all()[0].files == (Files{4, 1, 3, 2, 5}));
    CHECK_FALSE(a.move(0, {4}, true));
    CHECK_FALSE(a.move(0, {5}, false));
    a.reorder(0, {1, 2, 3});   // not the same files
    CHECK_EQ(a.all()[0].files.size(), size_t(5));
    a.take(0, {1, 5});
    CHECK(a.all()[0].files == (Files{4, 3, 2}));
}

// ---------------------------------------------------------------- the queue --

CM_TEST(music_queue, it_goes_through_in_order) {
    PlayQueue q(1);
    CHECK_FALSE(q.next());
    CHECK_EQ(q.file(), 0u);
    q.set({10, 20, 30}, 1);
    CHECK_EQ(q.file(), 20u);
    CHECK(q.ended());
    CHECK_EQ(q.file(), 30u);
    CHECK_FALSE(q.ended());
    CHECK_FALSE(q.next());
    CHECK_EQ(q.file(), 30u);
    CHECK(q.previous());
    CHECK(q.previous());
    CHECK_FALSE(q.previous());
    q.repeat = MusicRepeat::All;
    CHECK(q.previous());
    CHECK_EQ(q.file(), 30u);
    CHECK(q.ended());
    CHECK_EQ(q.file(), 10u);
    q.repeat = MusicRepeat::One;
    CHECK(q.ended());
    CHECK_EQ(q.file(), 10u);
    CHECK(q.next());   // the user's Next goes on all the same
    CHECK_EQ(q.file(), 20u);
}

CM_TEST(music_queue, shuffle_plays_each_once) {
    PlayQueue q(7);
    Files all;
    for (uint32_t i = 1; i <= 50; ++i) all.push_back(i);
    q.set(all, 9);
    q.set_shuffle(true);
    CHECK_EQ(q.file(), 10u);   // the one on now stays
    Files heard{q.file()};
    while (q.ended()) heard.push_back(q.file());
    CHECK_EQ(heard.size(), size_t(50));
    CHECK_FALSE(heard == all);
    const uint32_t last = q.file();
    q.repeat = MusicRepeat::All;
    CHECK(q.ended());
    CHECK(q.file() != last);
    std::ranges::sort(heard);
    CHECK(heard == all);
    const uint32_t now = q.file();
    q.set_shuffle(false);
    CHECK_EQ(q.file(), now);
    CHECK(q.next());
    CHECK_EQ(q.file(), now % 50 + 1);
}

CM_TEST(music_queue, shuffled_a_lists_first_track_comes_before_its_others) {
    constexpr size_t no = PlayQueue::kAlone;
    int later_first = 0;
    for (uint32_t seed = 1; seed <= 200; ++seed) {
        PlayQueue q(seed);
        q.set({1, 2, 10, 11, 12, 13, 3}, 0, {no, no, 2, 2, 2, 2, no});
        q.set_shuffle(true);
        q.repeat = MusicRepeat::All;
        for (int round = 0; round < 2; ++round) {
            Files heard;
            for (int i = 0; i < 7; ++i) {
                heard.push_back(q.file());
                q.ended();
            }
            const auto first = std::ranges::find_if(heard, [](uint32_t f) { return f >= 10; });
            if (round == 0) CHECK_EQ(*first, 10u);
            else later_first += *first == 10;
            std::ranges::sort(heard);
            CHECK(heard == (Files{1, 2, 3, 10, 11, 12, 13}));
        }
    }
    CHECK(later_first > 20 && later_first < 90);   // only the first round; then as it comes
}

// ---------------------------------------------------------------- the model --

CM_TEST(music_tool, the_places_and_their_counts) {
    FakeApp app;
    MusicTool t(app.host());
    t.start();
    // At once: every named map, without counts.
    CHECK(names(t) == (std::vector<std::string>{"All music", "Maps", "Ashford", "Queensdale", "Quiet Hall"}));
    CHECK(t.busy());
    CHECK(ready(t));
    CHECK(names(t) == (std::vector<std::string>{"All music 6", "Not on a map 1", "Maps", "Ashford 2", "Queensdale 5"}));
    CHECK_EQ(t.status(), std::string("6 tracks: 5 on 2 maps, 1 on none."));
    CHECK_EQ(t.place_at(), 0);
    t.pick_place(2);   // a heading: nothing happens
    CHECK_EQ(t.place_at(), 0);
    t.filter_places("QUEEN");
    CHECK(names(t) == (std::vector<std::string>{"Maps", "Queensdale 5"}));
    CHECK_EQ(t.place_at(), -1);
    // A place of the found ones keeps the search; one it hides, picked elsewhere, ends it.
    t.pick_place({PlaceKind::Map, 500});
    CHECK_EQ(t.place_filter(), std::string("QUEEN"));
    CHECK_EQ(t.place_at(), 1);
    t.pick_place({PlaceKind::Map, 600});
    CHECK(t.place_filter().empty());
    CHECK_EQ(names(t).size(), size_t(5));
    CHECK_EQ(t.place_at(), 3);
}

CM_TEST(music_tool, the_pieces_of_a_map) {
    FakeApp app;
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    CHECK_EQ(files(t).size(), size_t(6));
    t.pick_place({PlaceKind::Elsewhere, 0});
    CHECK(files(t) == (Files{41}));
    t.pick_place({PlaceKind::Map, 500});
    CHECK(files(t) == (Files{11, 12, 13, 31, 32}));
    const MusicTool::PieceRow r = t.piece_row(1);
    CHECK_EQ(r.name, std::string("meadow \xC2\xB7 2 of 3"));
    CHECK_EQ(r.kind, std::string("Exploring"));
    CHECK_EQ(r.when, std::string("Day"));
    CHECK_EQ(r.length, std::string("1:28"));
    CHECK_FALSE(r.guess);
    CHECK(t.piece_row(3).guess);
    CHECK(t.status().find("~") != std::string::npos);
    CHECK(t.pieces_line().starts_with("5 tracks, 6:41"));
    t.sort_by(Column::Length);
    CHECK(files(t) == (Files{32, 31, 13, 12, 11}));
    t.sort_by(Column::Length);
    CHECK(files(t) == (Files{11, 12, 13, 31, 32}));
    t.filter_pieces("BATTLE");
    CHECK(files(t) == (Files{31, 32}));
    t.filter_pieces("12");
    CHECK(files(t) == (Files{12}));
    t.pick_place({PlaceKind::Map, 600});   // another place begins fresh
    CHECK(t.piece_filter().empty());
    CHECK(files(t) == (Files{31, 32}));
}

CM_TEST(music_tool, picking_rows) {
    FakeApp app;
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    unsigned seen = 0;
    t.on_change = [&](unsigned c) { seen |= c; };
    CHECK_EQ(t.chosen().size(), size_t(5));   // nothing picked: all
    t.pick(1);
    CHECK_FALSE((seen & MusicTool::Pieces) != 0);   // the rows stay, for the double click
    CHECK((seen & MusicTool::Marks) != 0);
    t.pick(3, false, true);
    CHECK(t.chosen() == (Files{12, 13, 31}));
    t.pick(2, true);
    CHECK(t.chosen() == (Files{12, 31}));
    t.pick(4);
    CHECK(t.chosen() == (Files{32}));
    t.pick_all();
    CHECK_EQ(t.picked_count(), size_t(5));
    t.pick(77);
    CHECK_EQ(t.picked_count(), size_t(5));
}

CM_TEST(music_tool, it_plays_the_rows_one_after_another) {
    FakeApp app;
    app.seconds = 0.4;
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    t.play_row(1);
    CHECK(t.now().loading);
    CHECK(playing(t, "meadow \xC2\xB7 2"));
    CHECK_EQ(t.now().line, std::string("Queensdale"));
    CHECK(t.piece_row(1).playing);
    CHECK(app.quieted > 0);   // the viewers' sound ends when this one starts
    t.pick_place({PlaceKind::Elsewhere, 0});   // looking elsewhere does not change what plays
    CHECK(playing(t, "meadow \xC2\xB7 3"));
    CHECK(playing(t, "fight \xC2\xB7 1"));
    CHECK(playing(t, "fight \xC2\xB7 2"));
    CHECK(pump_until([&] { return !t.now().playing; }));
    CHECK(t.now().any);
    t.toggle();   // the last one again
    CHECK(playing(t, "fight \xC2\xB7 2"));
}

namespace {
/// Lists as the game's have them: meadow is 3 dB down, opens with its first track and has pauses; fight comes at once.
std::shared_ptr<music::Library> game_like(bool tied) {
    auto lib = library(tied);
    for (music::List& l : lib->lists) {
        l.fade_out = 2;
        if (l.name != "meadow") continue;
        l.volume = 0.5f;
        l.order = 3;
        l.first_silence[0] = l.first_silence[1] = 20;
        l.silence[0] = 60, l.silence[1] = 180;
    }
    return lib;
}
} // namespace

CM_TEST(music_tool, pauses_as_in_the_game) {
    FakeApp app;
    app.seconds = 0.2;
    double clock = 1000;
    MusicTool::Host h = app.host();
    h.seconds = [&clock] { return clock; };
    h.read = [](Gw2Dat&, const auto& files, auto, auto, std::string&) { return game_like(!files.empty()); };
    MusicTool t(h);
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    CHECK_FALSE(t.pauses());   // as it always played
    t.play_row(0);
    CHECK(playing(t, "meadow \xC2\xB7 2"));
    t.set_pauses(true);
    CHECK_EQ(app.settings["MusicPauses"], std::string("1"));
    CHECK(pump_until([&] { return t.now().line.starts_with("Quiet as in the game: "); }));
    CHECK(t.now().title.starts_with("meadow \xC2\xB7 3"));   // the one that waits
    CHECK(t.now().playing);
    const auto read = [&app] { return std::scoped_lock(app.m), app.decoded.size(); };
    const size_t before = read();
    clock += 59;       // at least a minute
    pump(300);
    CHECK_EQ(read(), before);
    t.toggle();        // the wait stands still
    CHECK_FALSE(t.now().playing);
    clock += 1000;
    pump(300);
    CHECK_EQ(read(), before);
    t.toggle();
    clock += 122;      // three at most
    CHECK(pump_until([&] { return read() == before + 1; }));
    // The fight list has no silence of its own: it comes at once.
    CHECK(playing(t, "fight \xC2\xB7 1"));
    t.play_row(0);     // the user's own pick never waits
    CHECK(playing(t, "meadow \xC2\xB7 1"));
    CHECK(pump_until([&] { return t.now().line.starts_with("Quiet"); }));
    t.next();          // the one that waits, now
    CHECK(playing(t, "meadow \xC2\xB7 2"));
    CHECK(pump_until([&] { return t.now().line.starts_with("Quiet"); }));
    t.set_pauses(false);
    CHECK(playing(t, "meadow \xC2\xB7 3"));
}

CM_TEST(music_tool, from_one_list_to_another_the_old_one_stays_until_the_new_one_is_there) {
    FakeApp app;
    MusicTool::Host h = app.host();
    h.read = [](Gw2Dat&, const auto& files, auto, auto, std::string&) { return game_like(!files.empty()); };
    MusicTool t(h);
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    t.play_row(1);
    CHECK(playing(t, "meadow \xC2\xB7 2"));
    CHECK_FALSE(t.leaving());
    t.play_row(3);
    CHECK(t.sounds());                      // no hole while the new one loads
    CHECK(playing(t, "fight \xC2\xB7 1"));
    CHECK(t.leaving());
    t.toggle();
    CHECK_FALSE(t.leaving());               // Pause is quiet at once
    t.toggle();
    CHECK(playing(t, "fight \xC2\xB7 1"));
    t.play_row(4);                          // the same list: a plain change
    CHECK_FALSE(t.sounds());
    CHECK(playing(t, "fight \xC2\xB7 2"));
    CHECK_FALSE(t.leaving());
    t.play_row(0);
    CHECK(playing(t, "meadow \xC2\xB7 1"));
    CHECK(t.leaving());
    CHECK(pump_until([&] { return !t.leaving(); }));   // gone after its two seconds
    CHECK(t.now().playing);
}

CM_TEST(music_tool, quiet_at_night_is_marked) {
    FakeApp app;
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    for (size_t i = 0; i < t.place_count(); ++i) CHECK_EQ(t.place_row(i).quiet_night, t.place_row(i).name == "Queensdale");
    t.pick_place({PlaceKind::Map, 500});
    CHECK(t.pieces_line().find("Likely quiet at night") != std::string::npos);
    t.pick_place({PlaceKind::Map, 600});
    CHECK(t.pieces_line().find("quiet at night") == std::string::npos);
}

CM_TEST(music_tool, the_buttons) {
    FakeApp app;
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    t.toggle();   // nothing on: the first row
    CHECK(playing(t, "meadow \xC2\xB7 1"));
    CHECK_NEAR(t.now().duration, 60.0, 1e-6);
    t.seek(30);
    CHECK(pump_until([&] { return t.now().position > 30.05; }));
    t.toggle();
    CHECK_FALSE(t.now().playing);
    t.toggle();
    CHECK(t.now().playing);
    t.previous();   // well into it: back to its start
    CHECK(t.now().position < 2);
    CHECK(t.now().title.starts_with("meadow \xC2\xB7 1"));
    t.next();
    CHECK(playing(t, "meadow \xC2\xB7 2"));
    t.previous();
    CHECK(playing(t, "meadow \xC2\xB7 1"));
    t.stop();
    CHECK_FALSE(t.now().any);
}

CM_TEST(music_tool, a_sound_in_a_viewer_pauses_the_music) {
    FakeApp app;
    {
        MusicTool t(app.host());
        t.start();
        CHECK(ready(t));
        t.play_row(0);
        CHECK(playing(t, "fight"));
        app.heard();
        CHECK_FALSE(t.now().playing);
        CHECK(t.now().any);
        t.toggle();
        CHECK(t.now().playing);
        t.next();
        app.heard();   // while the next one loads: it must not start over the viewer
        pump(150);
        CHECK_FALSE(t.now().playing);
        t.toggle();
        CHECK(pump_until([&] { return t.now().playing && !t.now().loading; }));
    }
    CHECK_FALSE(bool(app.heard));   // taken back when the window closes
}

CM_TEST(music_tool, a_track_that_does_not_play_is_passed_over) {
    FakeApp app;
    app.seconds = 0.2;
    app.broken = {12};
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    t.play_row(0);
    CHECK(playing(t, "meadow \xC2\xB7 3"));
    t.play_row(1);   // the user's own click stays there and says why
    CHECK(pump_until([&] { return t.now().error; }));
    CHECK(t.now().line.find("no sound") != std::string::npos);
    CHECK_FALSE(t.now().playing);
}

CM_TEST(music_tool, volume_shuffle_and_repeat_are_kept) {
    FakeApp app;
    app.settings["MusicVolume"] = "30";
    {
        MusicTool t(app.host());
        t.start();
        CHECK_EQ(t.volume(), 30);
        t.set_volume(45, false);   // while it is dragged
        CHECK_EQ(app.settings["MusicVolume"], std::string("30"));
        t.set_volume(145);
        t.set_shuffle(true);
        t.next_repeat();
    }
    MusicTool t(app.host());
    t.start();
    CHECK_EQ(t.volume(), 100);
    CHECK(t.shuffle());
    CHECK(t.repeat() == MusicRepeat::All);
    t.next_repeat();
    CHECK(t.repeat() == MusicRepeat::One);
    t.next_repeat();
    CHECK(t.repeat() == MusicRepeat::Off);
}

CM_TEST(music_tool, own_playlists) {
    FakeApp app;
    {
        MusicTool t(app.host());
        t.start();
        CHECK(ready(t));
        t.pick(0);
        t.pick(3, true);
        const size_t list = t.new_list("Walk", true);
        t.put_chosen(list);
        CHECK(t.status().find("already") != std::string::npos);
        t.pick_place({PlaceKind::Elsewhere, 0});
        t.put_chosen(list);
        CHECK_EQ(names(t)[2], std::string("My playlists"));
        CHECK_EQ(names(t)[3], std::string("Walk 3"));
        t.pick_place(3);
        CHECK_EQ(files(t).size(), size_t(3));
        t.sort_by(Column::FileId);
        const Files sorted = files(t);
        CHECK(std::ranges::is_sorted(sorted));
        t.pick(2);
        t.move_picked(true);
        CHECK(files(t) == (Files{sorted[0], sorted[2], sorted[1]}));
        t.rename_list(list, "Evening");
        CHECK_EQ(t.place_name(), std::string("Evening"));
        t.take_picked();
        CHECK(files(t) == (Files{sorted[0], sorted[1]}));
    }
    // The next time, and with an archive that lacks one of them.
    {
        std::ofstream(app.scratch.lists(), std::ios::binary | std::ios::trunc) << R"({"version":1,"lists":[{"name":"Evening","files":[999,13,11]}]})";
        MusicTool t(app.host());
        t.start();
        CHECK(ready(t));
        t.pick_place({PlaceKind::Own, 0});
        CHECK(files(t) == (Files{999, 13, 11}));
        CHECK(t.piece_row(0).missing);
        CHECK_EQ(t.piece_row(0).name, std::string("File 999"));
        t.sort_by(Column::Name);
        CHECK(files(t) == (Files{11, 13, 999}));   // it stays in the list
        t.remove_list(0);
        CHECK_EQ(t.place_name(), std::string("All music"));
        CHECK(t.lists().empty());
    }
    MusicLists left;
    CHECK(left.load(app.scratch.lists(), nullptr));
    CHECK(left.all().empty());
}

CM_TEST(music_tool, a_damaged_playlist_file_is_never_written_over) {
    FakeApp app;
    std::ofstream(app.scratch.lists(), std::ios::binary) << "{ broken";
    MusicTool t(app.host());
    t.start();
    CHECK(t.status().find("did not load") != std::string::npos);
    CHECK(ready(t));
    t.new_list("Walk", true);
    CHECK(t.status().find("not saved") != std::string::npos);
    CHECK_EQ(text_of(app.scratch.lists()), std::string("{ broken"));
}

CM_TEST(music_tool, saving_tracks) {
    FakeApp app;
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    CHECK_EQ(t.file_name(12), std::string("meadow 2 (12).ogg"));
    t.save_one(12, app.scratch.root / "one.ogg");
    CHECK(t.saving());
    CHECK(pump_until([&] { return !t.saving(); }));
    CHECK_EQ(app.saved["one.ogg"], 12u);
    app.saved.clear();
    app.broken = {31};
    t.save_all(t.chosen(), app.scratch.root);
    CHECK(pump_until([&] { return !t.saving(); }));
    CHECK_EQ(app.saved.size(), size_t(4));
    CHECK_EQ(app.saved["01 meadow 1 (11)"], 11u);
    CHECK_EQ(app.saved["05 fight 2 (32)"], 32u);
    CHECK_EQ(t.status(), std::string("1 of 5 tracks not saved: no sound"));
}

CM_TEST(music_tool, another_archive_stops_the_music_and_is_read) {
    FakeApp app;
    MusicTool t(app.host());
    t.start();
    CHECK(ready(t));
    t.pick_place({PlaceKind::Map, 500});
    t.play_row(0);
    CHECK(playing(t, "meadow"));
    app.archive = 2;
    CHECK(pump_until([&] { return !t.now().any; }));
    CHECK_EQ(t.place_name(), std::string("All music"));
    CHECK(ready(t));
    app.path.clear();   // closed
    CHECK(pump_until([&] { return t.library() == nullptr; }));
    CHECK_EQ(t.piece_count(), size_t(0));
    CHECK(t.empty_text().find("Gw2.dat") != std::string::npos);
}

CM_TEST(music_tool, it_waits_for_the_maps_names) {
    FakeApp app;
    const auto maps = std::exchange(app.maps, {});
    app.maps_coming = true;
    MusicTool t(app.host());
    t.start();
    pump(500);
    CHECK(t.busy());
    app.maps = maps;
    app.maps_coming = false;
    CHECK(ready(t));
    CHECK(t.library()->tied);
}

CM_TEST(music_tool, an_archive_that_does_not_read_says_why) {
    FakeApp app;
    app.error = "This archive's list of music did not read.";
    MusicTool t(app.host());
    t.start();
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK_EQ(t.empty_text(), app.error);
    t.play_all();
    CHECK_FALSE(t.now().any);
}

CM_TEST(music_tool, a_star_brings_its_track_back) {
    FakeApp app;
    MusicTool t(app.host());
    int shown = -1;
    t.on_shown = [&](int row) { shown = row; };
    t.show_favorite("music", 41);   // asked for before the list is there
    t.start();
    CHECK(ready(t));
    CHECK(pump_until([&] { return shown >= 0; }));
    CHECK_EQ(t.piece_file(static_cast<size_t>(shown)), 41u);
    const auto loose = t.picked_thing();
    CHECK(loose && loose->kind == "music" && loose->id == 41);
    t.pick_place({PlaceKind::Map, 600});
    CHECK(!t.picked_thing());
    t.show_favorite("music", 12);
    CHECK_EQ(t.picked_thing()->id, int64_t(12));
    CHECK_FALSE(app.decoded.size() > 0);   // it only shows it
    t.show_favorite("music", 99);
    CHECK_EQ(t.status(), std::string("Music track 99 is not in your game files any more."));
}
