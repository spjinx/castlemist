/// @file
/// @brief What makes a player character sound (castlemist/extract/character_sound.h) and which file of a
///        sound comes next (sound_pick.h). The step handler here is a small one of our own that does what
///        docs/research/gw2-engine-character-effects.md, part 1, tells.

#include "sound_code_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/sound_pick.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
using namespace sound_code_fixture;

namespace {

void put(std::vector<uint8_t>& out, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

// A model with 8-byte pointers and one chunk: the words of its properties, and one number among them.
std::vector<uint8_t> model_with(const std::vector<std::pair<std::string, std::string>>& words) {
    std::vector<uint8_t> chunk;
    put(chunk, 0, 12);                              // no fixedOffsetData
    put(chunk, words.size() + 1, 4);
    put(chunk, 8, 8);                               // the list follows its pointer
    const auto row = [&](const std::string& name, uint32_t type, uint64_t value) {
        put(chunk, tok(name), 8);
        put(chunk, type, 4);
        put(chunk, 0, 8);                           // mergeIndex, time
        put(chunk, value, 8);
        put(chunk, 0, 8);
    };
    row("size", 1, 0x3f800000);
    for (const auto& [name, word] : words) row(name, 2, tok(word));
    std::vector<uint8_t> out = {'P', 'F', 5, 0, 0, 0, 12, 0, 'M', 'O', 'D', 'L', 'P', 'R', 'P', 'S'};
    put(out, chunk.size() + 8, 4);
    put(out, 0, 2);
    put(out, 16, 2);
    put(out, 0, 4);
    out.insert(out.end(), chunk.begin(), chunk.end());
    return out;
}

// "hruntoe": the paw or shoe, a paw on the ground, and what is worn a moment later.
ex::SoundScriptView steps() {
    Code c;
    c.read("foottype", 0).read("terraintype", 1).read("armortype", 2);
    c.load(0).word("pw").equal();
    const size_t shoe = c.jump_if_not();
    c.play("pwrnmvmt").load(1).word("pwrnto").add().call(PlayMetaSound);
    const size_t clothes = c.jump();
    c.to_here(shoe);
    c.load(1).load(0).add().word("rnto").add().call(PlayMetaSound);
    c.to_here(clothes);
    for (const auto& [armor, sound] : {std::pair{"pmaillt", "mpmailltsh"}, std::pair{"cloth", "mclothsh"}}) {
        c.load(2).word(armor).equal();
        const size_t no = c.jump_if_not();
        c.num(0.1f).word(sound).call(SetCue);
        c.to_here(no);
    }
    c.end();
    return script({"pwrnmvmt", "drtpwrnto", "rckpwrnto", "drtbrrnto", "drthdrnto", "mpmailltsh", "mclothsh"}, {{"hruntoe", c}});
}

std::vector<std::string> heard(const char* race, const char* sex, const ex::CharacterFeet& feet, const char* ground, float* last = nullptr) {
    const ex::CharacterBody* body = ex::character_body(race, sex);
    CHECK(body != nullptr);
    if (!body) return {};
    const ex::SoundScriptView v = steps();
    const ex::SoundRunSet set = ex::sound_run_set(v);
    ex::SoundRunOptions o;
    o.properties = ex::merge_sound_settings(ex::character_sound_settings(*body, feet, "", ""), {{"terraintype", ground}});
    std::vector<std::string> out;
    for (const ex::SoundRunPlay& p : ex::run_sound_cue(set, "hruntoe", o).plays) {
        out.push_back(v.sounds[static_cast<size_t>(p.sound)].label);
        if (last) *last = p.delay;
    }
    return out;
}
using Names = std::vector<std::string>;

} // namespace

CM_TEST(character_sound, ten_bodies_each_with_a_script) {
    CHECK_EQ(ex::character_bodies().size(), size_t{10});
    std::set<uint32_t> models, scripts;
    for (const ex::CharacterBody& b : ex::character_bodies()) {
        models.insert(b.model);
        scripts.insert(b.script);
        CHECK(ex::character_body(b.model) == &b);
        CHECK(ex::character_body(b.race, b.sex) == &b);
    }
    CHECK(models.size() == 10 && scripts.size() == 10);
    CHECK(ex::character_body("Charr", "Male") == ex::character_body(28835u));
    CHECK(ex::character_body("tengu", "male") == nullptr && ex::character_body(1u) == nullptr);
}

CM_TEST(character_sound, a_models_words_are_read) {
    const std::vector<uint8_t> model = model_with({{"armortype", "pmaillt"}, {"blingtype", "none"}});
    const auto words = ex::read_model_words(model);
    CHECK_EQ(words.size(), size_t{2});
    CHECK(words == (std::vector<ex::ModelWord>{{"armortype", "pmaillt"}, {"blingtype", "none"}}));
    // Cut anywhere, it reads what is there and nothing past the end.
    for (size_t n = 0; n < model.size(); ++n) CHECK(ex::read_model_words(std::span(model).first(n)).size() <= 2);
    CHECK(ex::read_model_words({}).empty());
}

CM_TEST(character_sound, the_clothes_give_the_values) {
    using W = std::vector<ex::ModelWord>;
    const W plate = {{"armortype", "pmaillt"}, {"blingtype", "buckles"}}, cloth = {{"armortype", "cloth"}};
    const auto boots = [](const char* w) { return W{{"footweartype", w}}; };
    CHECK(ex::character_feet("human", {}, {}, {}) == ex::CharacterFeet{});
    CHECK_EQ(ex::character_feet("human", {}, {}, boots("boot")).foot, std::string("hd"));
    CHECK_EQ(ex::character_feet("human", {}, {}, boots("pd")).foot, std::string("sf"));
    CHECK_EQ(ex::character_feet("charr", {}, {}, boots("boot")).foot, std::string("pw"));   // always paws
    // The chest's words count, and the note tells when the legs say another.
    ex::CharacterFeet f = ex::character_feet("human", plate, cloth, {});
    CHECK(f.armor == "pmaillt" && f.bling == "buckles" && f.legs == "cloth");
    CHECK(ex::character_feet_note(f).find("we chose the chest") != std::string::npos);
    f = ex::character_feet("human", {}, cloth, {});   // a bare chest: the legs
    CHECK(f.armor == "cloth" && f.legs.empty());
    CHECK_EQ(ex::character_feet_note(ex::character_feet("charr", plate, plate, {})), std::string("Paws, light plate armor"));
}

CM_TEST(character_sound, a_charr_in_plate_steps_with_paws_and_plates) {
    const ex::CharacterFeet plate{.armor = "pmaillt", .foot = "pw"};
    float at = 0.0f;
    CHECK(heard("charr", "male", plate, "drt", &at) == Names({"pwrnmvmt", "drtpwrnto", "mpmailltsh"}));
    CHECK(std::fabs(at - 0.1f) < 1e-4f);
    CHECK(heard("charr", "male", plate, "rck") == Names({"pwrnmvmt", "rckpwrnto", "mpmailltsh"}));
}

CM_TEST(character_sound, cloth_and_bare_feet_sound_otherwise) {
    CHECK(heard("human", "female", {.armor = "cloth", .foot = "hd"}, "drt") == Names({"drthdrnto", "mclothsh"}));
    CHECK(heard("asura", "male", {}, "drt") == Names({"drtbrrnto"}));
}

CM_TEST(character_sound, weapons_speed_and_grounds) {
    CHECK_EQ(std::string(ex::weapon_sound_word(6)), std::string("grtsword"));
    CHECK(std::string(ex::weapon_sound_word(-1)).empty() && std::string(ex::weapon_sound_word(999)).empty());
    CHECK_EQ(ex::sound_speed(294.0f), 1.0f);
    CHECK_EQ(ex::sound_speed(210.0f, true), 1.0f);
    CHECK_EQ(ex::sound_speed(-5.0f), 0.0f);
    CHECK(ex::sound_speed(147.0f) > 0.49f && ex::sound_speed(147.0f) < 0.51f);
    CHECK_EQ(ex::character_grounds().size(), size_t{19});
    std::set<std::string> names;
    for (const auto& [word, name] : ex::character_grounds()) {
        names.insert(name);
        CHECK_EQ(ex::ground_name(word), std::string(name));
    }
    CHECK_EQ(names.size(), size_t{19});
    CHECK_EQ(std::string(ex::foot_name("pw")), std::string("Paws"));
}

CM_TEST(sound_pick, no_file_twice_in_a_row) {
    for (const int mode : {0, 1, 2, 3}) {
        ex::SoundPicker p(77);
        int last = -1;
        std::vector<int> seen(4, 0);
        for (int i = 0; i < 400; ++i) {
            const int at = p.next(5, {1.0, 1.0, 1.0, 1.0}, mode);
            CHECK(at >= 0 && at < 4 && at != last);
            if (i == 0 && (mode == 1 || mode == 3)) CHECK_EQ(at, 0);
            if (mode == 1 && last >= 0) CHECK_EQ(at, (last + 1) % 4);
            last = at;
            ++seen[static_cast<size_t>(at)];
        }
        CHECK(*std::min_element(seen.begin(), seen.end()) > 40);
    }
}

CM_TEST(sound_pick, a_deck_plays_every_file_once_a_round) {
    ex::SoundPicker p(3);
    for (int round = 0; round < 50; ++round) {
        std::set<int> all;
        for (int i = 0; i < 5; ++i) all.insert(p.next(1, std::vector<double>(5, 1.0), 2));
        CHECK_EQ(all.size(), size_t{5});
    }
    // The first file once, then only the others.
    CHECK_EQ(p.next(2, {1.0, 1.0, 1.0}, 4), 0);
    for (int i = 0; i < 40; ++i) CHECK(p.next(2, {1.0, 1.0, 1.0}, 4) > 0);
    // One file, none, and other files under the same name.
    CHECK_EQ(p.next(9, {1.0}, 0), 0);
    CHECK_EQ(p.next(9, {1.0}, 0), 0);
    CHECK_EQ(p.next(9, {}, 0), -1);
    CHECK(p.next(9, {0.0, 0.0}, 0) >= 0);
}

CM_TEST(sound_pick, the_heavier_file_comes_more_often) {
    ex::SoundPicker p(11);
    int heavy = 0;
    for (int i = 0; i < 600; ++i) heavy += p.next(1, {8.0, 1.0, 1.0}, 0) == 0;
    CHECK(heavy > 240 && heavy <= 300);   // at most every other time
}

CM_TEST(sound_pick, a_range_is_drawn_anew) {
    ex::SoundPicker p(5);
    ex::ScriptParam range;
    range.type = 1;
    range.lo = 0.5f;
    range.hi = 0.8f;
    std::set<float> values;
    for (int i = 0; i < 50; ++i) {
        const float v = p.draw(range, 9.0f);
        CHECK(v >= 0.5f && v <= 0.8f);
        values.insert(v);
    }
    CHECK(values.size() > 40);
    range.type = 0;
    CHECK_EQ(p.draw(range, 9.0f), 9.0f);
}
