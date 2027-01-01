/// @file
/// @brief The outfit closet's file, and a look as a file of its own (closet_store.h).

#include "test_framework.h"

#include "castlemist/character/closet_store.h"
#include "castlemist/core/write_atomic.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace castlemist::character;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

struct Folder {
    fs::path dir;
    explicit Folder(const char* test) : dir(fs::temp_directory_path() / (std::string("cm_test_closet_") + test)) {
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    fs::path file() const { return dir / "closet.json"; }
};

void put(const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; }
std::string get(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

// One of everything the closet keeps.
ClosetLook full() {
    ClosetLook l;
    l.name = "Night watch";
    l.race = "Sylvari";
    l.gender = "Female";
    l.saved = 1767094800;
    ManifestDye d;
    d.slot = 2;
    d.color_id = 473;
    d.material = "leather";
    d.rgb = {1, 2, 255};
    d.known = true;
    d.shift = DyeShift{-15.5f, 1.25f, 210, 0.5f, 1.1f};
    ClosetPiece coat{"Coat", 6533, 900001, 0xFFFFFFFFFFFFFFF1ull, {d}, false, 0, "", "", true};
    ClosetPiece sword{"WeaponA1", 0, 2596928, 0, {}, true, 1, "actionpoint:RightHand", "actionpoint:RGripHand", false};
    ClosetPiece shield{"Shield", 4012, 5, 0, {}, false, 0, "", "", true};
    l.pieces = {coat, sword, shield};
    l.outfit = 17;
    l.outfit_helm = false;
    l.outfit_hidden = true;
    l.outfit_dyes["Coat"] = {d};
    l.infusion = 81761;
    l.emblem = {2, 40, {473, 673, 71}, 9};
    l.face = {3, 77};
    l.hair = {12, 78};
    l.ears = {1, 79};
    l.beard = {-1, 0};
    l.face_variant = 4;
    l.skin_style = -1;
    l.physique = 2;
    l.npc_build = 4;
    l.pattern = 5;
    l.skin_tint = l.hair_tint = l.hair_tint2 = l.eye_tint = l.pattern_tint = d.shift;
    l.beard_tints = {d.shift, d.shift};
    l.glow = ClosetRgb{9, 8, 7};
    l.glow_swatch = ClosetRgb{1, 1, 1};
    l.glow_intensity = 1.5f;
    l.sliders = {{"Jaw Width", 0.25f}, {"Nose", 1.0f}};
    l.face_as_made = l.painted_skin = true;
    l.back_parts = {0xFFFFFFFFFFFFFFFFull};
    l.colors["Hair"] = {10, 20, 30};
    l.skin_tone = ClosetRgb{4, 5, 6};
    l.other_head["Hair"] = 123;
    l.gone = {"Leggings"};
    l.hidden_meshes = {{100, 55, 2}};
    l.shown_meshes = {{8, 56, 0}};
    return l;
}

ClosetLook small(const std::string& name, int64_t saved) {
    ClosetLook l;
    l.name = name;
    l.race = "Human";
    l.gender = "Male";
    l.saved = saved;
    return l;
}

std::string without_id(ClosetLook l) {
    l.id.clear();
    return closet_look_to_json(l).dump();
}

std::string one_look_file(const json& look) { return json{{"castlemist_look", 1}, {"look", look}}.dump(); }

} // namespace

CM_TEST(closet, a_look_comes_back_as_saved) {
    const Folder at("round");
    ClosetStore s(at.file());
    std::string err;
    CHECK(s.load(err));   // no file yet
    CHECK(s.looks().empty());
    ClosetLook l = full();
    CHECK(s.add(l, err));
    CHECK(!l.id.empty());
    ClosetStore back(at.file());
    CHECK(back.load(err));
    CHECK_EQ(back.looks().size(), size_t(1));
    CHECK_EQ(closet_look_to_json(back.looks()[0]).dump(), closet_look_to_json(l).dump());
    CHECK_EQ(without_id(back.looks()[0]), without_id(full()));
    CHECK_EQ(back.looks()[0].pieces[0].token, 0xFFFFFFFFFFFFFFF1ull);
}

CM_TEST(closet, a_weapons_version_is_saved_when_one_is_chosen) {
    ClosetLook l = full(), read;
    std::string err;
    CHECK(closet_look_to_json(l).dump().find("\"version\"") == std::string::npos);   // a look from before it could be chosen
    CHECK(read_closet_look(closet_look_to_json(l), read, err));
    CHECK_EQ(read.pieces[1].version, 0);
    l.pieces[1].version = 'c';
    json j = closet_look_to_json(l);
    CHECK(read_closet_look(j, read, err));
    CHECK_EQ(read.pieces[1].version, 'c');
    CHECK_EQ(read.pieces[0].version, 0);
    for (const json& bad : {json("C"), json("cc"), json(3)}) {
        j["pieces"][1]["version"] = bad;
        CHECK_FALSE(read_closet_look(j, read, err));
    }
}

CM_TEST(closet, every_race_of_the_game_and_no_other) {
    for (const char* race : {"Human", "Norn", "Charr", "Asura", "Sylvari", "Quaggan", ""})
        for (const char* gender : {"Female", "Male", "None"}) {
            ClosetLook l, back;
            l.race = race;
            l.gender = gender;
            std::string why;
            const bool of_the_game = l.race != "Quaggan" && !l.race.empty() && l.gender != "None";
            CHECK_EQ(read_closet_look(closet_look_to_json(l), back, why), of_the_game);
            if (of_the_game) CHECK_EQ(back.race_key(), l.race_key());
        }
}

CM_TEST(closet, the_newest_first_and_a_new_name) {
    const Folder at("order");
    ClosetStore s(at.file());
    std::string err;
    ClosetLook a = small("Old", 100), b = small("New", 300), c = small("Middle", 200), d = small("New too", 300);
    for (ClosetLook* l : {&a, &b, &c, &d}) CHECK(s.add(*l, err));
    CHECK_EQ(s.looks()[0].name, std::string("New too"));
    CHECK_EQ(s.looks()[1].name, std::string("New"));
    CHECK_EQ(s.looks()[3].name, std::string("Old"));
    CHECK(s.rename(a.id, "  Very\n old ", err));
    CHECK_EQ(s.find(a.id)->name, std::string("Very old"));
    CHECK(!s.rename(a.id, " \t", err));
    CHECK(!s.rename("nobody", "x", err));
    CHECK(!s.remove("nobody", err));
}

CM_TEST(closet, two_windows_do_not_undo_each_other) {
    const Folder at("two");
    ClosetStore one(at.file()), two(at.file());
    std::string err;
    CHECK(one.load(err));
    CHECK(two.load(err));
    ClosetLook a = small("A", 1), b = small("B", 2);
    CHECK(one.add(a, err));
    CHECK(two.add(b, err));   // it had read the file before A was there
    CHECK_EQ(two.looks().size(), size_t(2));
    CHECK(one.remove(b.id, err));
    CHECK_EQ(one.looks().size(), size_t(1));
}

CM_TEST(closet, one_bad_look_does_not_lose_the_others) {
    const Folder at("bad");
    ClosetStore s(at.file());
    std::string err;
    ClosetLook a = small("A", 1), b = small("B", 2);
    CHECK(s.add(a, err));
    CHECK(s.add(b, err));
    json j = json::parse(get(at.file()));
    json bad = j["looks"][0];
    bad["race"] = "Dragon";   // and the id of a good one
    bad["mine"] = "keep me";
    j["looks"].insert(j["looks"].begin(), bad);
    j["looks"].push_back("no look at all");
    put(at.file(), j.dump());
    CHECK(s.load(err));
    CHECK_EQ(s.looks().size(), size_t(2));
    CHECK_EQ(s.unreadable(), size_t(2));
    CHECK(s.rename(a.id, "A2", err));
    CHECK(s.remove(b.id, err));
    j = json::parse(get(at.file()));
    CHECK_EQ(j["looks"].size(), size_t(3));
    CHECK(j["looks"][0] == bad);   // as it was
    CHECK_EQ(j["looks"][1]["name"].get<std::string>(), std::string("A2"));
}

CM_TEST(closet, what_this_version_does_not_know_stays) {
    const Folder at("unknown");
    json look = closet_look_to_json(small("A", 5));
    look["id"] = "abc";
    look["mood"] = {{"happy", true}};
    look["pieces"] = json::array({{{"slot", "Coat"}, {"skin", 7}, {"sparkle", 3}}});
    put(at.file(), json{{"version", 1}, {"theme", "red"}, {"looks", {look}}}.dump());
    ClosetStore s(at.file());
    std::string err;
    CHECK(s.load(err));
    CHECK(s.rename("abc", "B", err));
    ClosetLook other = small("C", 6);
    CHECK(s.add(other, err));
    const json j = json::parse(get(at.file()));
    CHECK_EQ(j["theme"].get<std::string>(), std::string("red"));
    look["name"] = "B";
    CHECK(j["looks"][0] == look);
    // And in the look's own file, on both ends.
    const std::string text = s.file_text("abc");
    CHECK(text.find("sparkle") != std::string::npos);
    std::string id;
    CHECK(s.add_file_text(text, id, err));
    CHECK(json::parse(get(at.file()))["looks"][2]["mood"]["happy"].get<bool>());
}

CM_TEST(closet, ids_that_cannot_be_a_file_name_are_replaced) {
    const Folder at("ids");
    json looks = json::array();
    for (const char* id : {"../../evil", "C:\\x", "", "CON.", "same", "same", "abcdefghijabcdefghijabcdefghijabcdefghij"}) {
        json l = closet_look_to_json(small("A", 5));
        l["id"] = id;
        looks.push_back(l);
    }
    put(at.file(), json{{"version", 1}, {"looks", looks}}.dump());
    ClosetStore s(at.file()), again(at.file());
    std::string err;
    CHECK(s.load(err));
    CHECK(again.load(err));
    CHECK_EQ(s.looks().size(), looks.size());
    for (size_t i = 0; i < s.looks().size(); ++i) {
        const std::string& id = s.looks()[i].id;
        CHECK(!id.empty() && id.size() <= 32 && id.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz") == std::string::npos);
        CHECK_EQ(again.looks()[i].id, id);   // the same the next time
        CHECK(s.find(id) == &s.looks()[i]);
        CHECK(s.picture(id).parent_path() == at.dir / "closet_pictures");
    }
    CHECK(s.picture("../x").empty());
}

CM_TEST(closet, a_broken_file_is_moved_aside_never_written_over) {
    const std::string deep = "{\"version\":1,\"looks\":[" + std::string(200000, '[') + std::string(200000, ']') + "]}";
    int n = 0;
    for (const std::string& text : {std::string("{\"version\": 1, \"looks\": [{\"na"), std::string("[]"), std::string(), std::string("{\"looks\": []}"),
                                    std::string("{\"version\": 1, \"looks\": 5}"), std::string("\xFF\xFE\0x", 4), deep}) {
        const Folder at(("broken" + std::to_string(n++)).c_str());
        put(at.file(), text);
        ClosetStore s(at.file());
        std::string err;
        CHECK(!s.load(err));
        CHECK(!err.empty());
        CHECK_EQ(get(at.file()), text);
        ClosetLook l = small("A", 1);
        CHECK(s.add(l, err));
        CHECK(s.load(err));
        CHECK_EQ(s.looks().size(), size_t(1));
        CHECK_EQ(get(at.dir / "closet.broken-1.json"), text);
    }
}

CM_TEST(closet, a_newer_file_is_shown_and_not_written) {
    const Folder at("newer");
    const std::string text = json{{"version", 9}, {"looks", {closet_look_to_json(small("A", 5))}}}.dump();
    put(at.file(), text);
    ClosetStore s(at.file());
    std::string err;
    CHECK(!s.load(err));
    CHECK_EQ(s.looks().size(), size_t(1));
    ClosetLook l = small("B", 1);
    CHECK(!s.add(l, err));
    CHECK(!s.remove(s.looks()[0].id, err));
    CHECK_EQ(get(at.file()), text);
}

CM_TEST(closet, a_failed_write_changes_nothing) {
    const Folder at("fail");
    ClosetStore s(at.file());
    std::string err;
    ClosetLook a = small("A", 1), b = small("B", 2);
    CHECK(s.add(a, err));
    const std::string before = get(at.file());
    castlemist::core::set_write_atomic_fault_hook([](castlemist::core::AtomicStep step, const std::string&) -> unsigned long {
        return step == castlemist::core::AtomicStep::Write ? 112 : 0;   // the disk is full
    });
    const bool added = s.add(b, err);
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(!added);
    CHECK(!err.empty());
    CHECK_EQ(get(at.file()), before);
    CHECK_EQ(s.looks().size(), size_t(1));
}

CM_TEST(closet, a_look_goes_to_a_friend) {
    const Folder at("give"), there("take");
    ClosetStore mine(at.file()), theirs(there.file());
    std::string err, id;
    ClosetLook l = full();
    CHECK(mine.add(l, err));
    const std::string text = mine.file_text(l.id);
    CHECK(text.find(l.id) == std::string::npos);
    put(at.dir / "gift.json", text);
    CHECK_EQ(ClosetStore::read_look_file(at.dir / "gift.json", err), text);
    CHECK(theirs.add_file_text(text, id, err));
    CHECK(id != l.id);
    ClosetLook got = *theirs.find(id);
    got.saved = l.saved;
    CHECK_EQ(without_id(got), without_id(l));
}

CM_TEST(closet, a_bad_look_file_is_refused) {
    const Folder at("refuse");
    ClosetStore s(at.file());
    std::string err, id;
    const json good = closet_look_to_json(full());
    CHECK(s.add_file_text(one_look_file(good), id, err));
    std::vector<std::string> bad = {"", "{", "[]", "{\"look\":{}}", "{\"castlemist_look\":2,\"look\":{}}", "{\"castlemist_look\":1}",
                                    "{\"castlemist_look\":1,\"look\":[]}", std::string(300 * 1024, ' '),
                                    "{\"castlemist_look\":1,\"look\":" + std::string(100000, '[') + std::string(100000, ']') + "}"};
    const auto with = [&](const char* path, const json& v) {
        json j = good;
        j[json::json_pointer(path)] = v;
        bad.push_back(one_look_file(j));
    };
    with("/race", "Dragon");
    with("/race", 5);
    with("/pieces", json::array_t(40, good["pieces"][0]));
    with("/pieces/0/slot", "../x");
    with("/pieces/1/slot", "Coat");   // two in one slot
    with("/pieces/0/skin", -1);
    with("/pieces/0/skin", 1e300);
    with("/pieces/0/skin", 0xFFFFFFFFFFFFFFFFull);
    with("/pieces/0/token", -4);
    with("/pieces/0/dyes/0/channel", 4);
    with("/pieces/0/dyes/0/shift/2", 1e30);
    with("/pieces/0/dyes/0/shift", json::array({1, 2}));
    with("/pieces/0/dyes/0/material", "gold");
    with("/pieces/0/dyes/0/rgb/0", 256);
    with("/pieces/1/wield", 2);
    with("/pieces/1/socket", std::string(500, 'a'));
    with("/pieces/1/socket", "a\nb");
    with("/outfit/id", 0);
    with("/outfit/dyes", {{"Tail", json::array()}});
    with("/face/index", -1);
    with("/face/index", 1 << 20);
    with("/face", 3);
    with("/face_variant", 16);
    with("/physique", -2);
    with("/glow_intensity", 5);
    with("/sliders/Jaw Width", 1.5);
    with("/sliders/Jaw Width", "x");
    with("/gone", json::array({"Tail"}));
    with("/hidden_meshes", json::array({json::array({1, 2})}));
    with("/hidden_meshes", json::array_t(5000, json::array({1, 2, 3})));
    with("/other_head", {{"Coat", 1}});
    with("/colors", {{"Coat", json::array({1, 2, 300})}});
    with("/saved", -1);
    for (const std::string& text : bad) {
        err.clear();
        CHECK(!s.add_file_text(text, id, err));
        CHECK(!err.empty());
    }
    CHECK_EQ(s.looks().size(), size_t(1));
    CHECK(ClosetStore::read_look_file(at.dir, err).empty());
    CHECK(ClosetStore::read_look_file(at.dir / "none.json", err).empty());
}

CM_TEST(closet, names_are_one_short_line) {
    CHECK_EQ(closet_name("  a \r\n\t b  "), std::string("a b"));
    CHECK_EQ(closet_name("B\xC3\xB6la \xE2\x80\xAE" "evil"), std::string("B\xC3\xB6la evil"));   // no turned line
    CHECK_EQ(closet_name("\x01\x7F"), std::string());
    CHECK_EQ(closet_name("ab\xC3"), std::string("ab"));   // half a letter
    std::string umlauts;
    for (int i = 0; i < 200; ++i) umlauts += "\xC3\xB6";
    CHECK_EQ(closet_name(umlauts).size(), size_t(160));
}

CM_TEST(closet, a_look_goes_with_its_picture) {
    const Folder at("picture");
    ClosetStore s(at.file());
    std::string err;
    ClosetLook a = small("A", 1);
    CHECK(s.add(a, err));
    fs::create_directories(s.picture(a.id).parent_path());
    put(s.picture(a.id), "png");
    CHECK(s.remove(a.id, err));
    CHECK(!fs::exists(s.picture(a.id)));
}

CM_TEST(closet, a_guild_emblem_is_kept_and_a_look_without_one_is_written_as_before) {
    CHECK(closet_look_to_json(small("Plain", 1)).dump().find("guild_emblem") == std::string::npos);
    const Folder at("emblem");
    ClosetStore s(at.file());
    std::string err, id;
    json look = closet_look_to_json(full());
    CHECK(s.add_file_text(one_look_file(look), id, err));
    CHECK(s.find(id) && (s.find(id)->emblem == GuildEmblem{2, 40, {473, 673, 71}, 9}));
    look.erase("guild_emblem");
    CHECK(s.add_file_text(one_look_file(look), id, err));   // as an older Castlemist wrote it
    CHECK(s.find(id) && !s.find(id)->emblem.any());
}
