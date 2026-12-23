/// @file
/// @brief Tests for footsteps by ground (2026-12-22): the step sounds read off a
///        script's sound names, the names of the grounds, the terrain table read from a
///        handler's byte code by its fixed pattern (damaged code included), the handler
///        that plays a step, and the step picked for a ground.

#include "test_framework.h"

#include "sound_fields_fixture.h"

#include "castlemist/extract/audio_view.h"

#include <cstring>
#include <string>
#include <vector>

using namespace sound_fixture;
namespace ex = castlemist::extract;

namespace {

using Code = std::vector<uint8_t>;

void put(Code& c, std::initializer_list<int> bytes) {
    for (int b : bytes) c.push_back(static_cast<uint8_t>(b));
}
/// 04 02 <token>: push the word @p name ("" = the empty word).
void word(Code& c, const char* name) {
    put(c, {0x04, 0x02});
    const uint64_t t = *name ? tok(name) : 0;
    for (int i = 0; i < 8; ++i) c.push_back(static_cast<uint8_t>(t >> (8 * i)));
}
/// "terrain equals @p terrain": 01 01, the word, 0b.
void equals(Code& c, const char* terrain) {
    put(c, {0x01, 0x01});
    word(c, terrain);
    put(c, {0x0b});
}
/// "then ground is @p ground": 0f xx xx, the word, 02 01 05, and a jump to the end.
void then(Code& c, const char* ground) {
    put(c, {0x0f, 0x20, 0x00});
    word(c, ground);
    put(c, {0x02, 0x01, 0x05, 0x11, 0x39, 0x02});
}
/// The dispatcher as "hfootlg" holds it, cut down: no terrain or "none" is dirt, sand01
/// is sand, stn and stone01 are rock, coin is coins.
Code dispatcher() {
    Code c;
    put(c, {0x03, 0x01, 0, 0, 0, 0, 0x02, 0x00, 0x05});
    put(c, {0x01, 0x01, 0x03, 0x01, 0, 0, 0, 0, 0x0b});   // terrain equals the number 0
    equals(c, "");
    equals(c, "none");
    put(c, {0x0e, 0x0e});
    then(c, "drt");
    equals(c, "sand01");
    then(c, "snd");
    equals(c, "stn");
    then(c, "rck");
    equals(c, "stone01");
    then(c, "rck");
    equals(c, "coin");
    then(c, "con");
    // what follows the table: a compare that sets nothing, and the call
    equals(c, "wtr");
    equals(c, "wad");
    put(c, {0x0e, 0x0f, 0x87, 0x02});
    word(c, "footlg");
    word(c, "wad");
    put(c, {0x06, 0x12, 0x02, 0x00, 0x00});
    return c;
}
/// A ground handler as "footlgsnd" holds it: "l" + its name, then "n" + its name.
Code ground_handler(const char* name) {
    Code c;
    word(c, "l");
    word(c, name);
    put(c, {0x06, 0x01, 0x01, 0x06, 0x12, 0x0c, 0x00});
    word(c, "n");
    word(c, name);
    put(c, {0x06, 0x01, 0x01, 0x06, 0x12, 0x0c, 0x00, 0x00});
    return c;
}

const ex::ScriptStep* step_named(const ex::ScriptFootsteps& f, const std::vector<std::string>& names, const char* name) {
    for (const ex::ScriptStep& st : f.steps)
        if (names[static_cast<size_t>(st.sound)] == name) return &st;
    return nullptr;
}
std::string ground_of(const std::vector<ex::ScriptTerrain>& t, const char* terrain) {
    for (const ex::ScriptTerrain& l : t)
        if (l.terrain == terrain) return l.ground;
    return "(none)";
}

} // namespace

// ------------------------------------------------------------------- names --

CM_TEST(footsteps, a_creature_script_names_size_and_ground) {
    const std::vector<std::string> names = {"voxroar",    "lfootlg",    "nfootlg",    "lfootlgsnd", "nfootlgsnd", "lfootsmsnd",
                                            "nfootsmsnd", "lfootlgmud", "nfootlgmud", "lonlandcon", "lfootmdgrs", "lthumpfoot"};
    const ex::ScriptFootsteps f = ex::script_footsteps(names);
    CHECK_EQ(f.steps.size(), size_t(7));
    CHECK_EQ(f.grounds.size(), size_t(3));
    if (f.grounds.size() == 3) {
        CHECK_EQ(f.grounds[0], std::string("snd"));   // the script's order
        CHECK_EQ(f.grounds[1], std::string("mud"));
        CHECK_EQ(f.grounds[2], std::string("grs"));
    }
    CHECK_EQ(f.sizes.size(), size_t(3));
    const ex::ScriptStep* st = step_named(f, names, "nfootsmsnd");
    CHECK(st != nullptr);
    if (st) {
        CHECK_EQ(st->ground, std::string("snd"));
        CHECK_EQ(st->size, std::string("sm"));
        CHECK_EQ(st->who, 'n');
        CHECK(st->foot.empty());
    }
    // A step with no ground, a landing and another sound are no steps by ground.
    CHECK(step_named(f, names, "lfootlg") == nullptr);
    CHECK(step_named(f, names, "lonlandcon") == nullptr);
    CHECK(step_named(f, names, "lthumpfoot") == nullptr);
}

CM_TEST(footsteps, the_shared_script_names_ground_foot_and_action) {
    const std::vector<std::string> names = {"sndhdwkhl", "mudhdwkhl", "sndpwrnto", "grspwrnto", "wadslide",
                                            "sndslide",  "conspray",  "icehfzz",   "drawsword", "sndhdjump", "snwhdjump",
                                            "mudbrwkto", "wdhbrscmeddn"};
    const ex::ScriptFootsteps f = ex::script_footsteps(names);
    CHECK_EQ(f.steps.size(), size_t(10));
    const ex::ScriptStep* st = step_named(f, names, "grspwrnto");
    CHECK(st != nullptr);
    if (st) {
        CHECK_EQ(st->ground, std::string("grs"));
        CHECK_EQ(st->foot, std::string("pw"));
        CHECK_EQ(st->action, std::string("rnto"));
        CHECK_EQ(st->who, char(0));
        CHECK(st->size.empty());
    }
    const ex::ScriptStep* slide = step_named(f, names, "wadslide");
    CHECK(slide != nullptr);
    if (slide) CHECK_EQ(slide->action, std::string("slide"));
    // One ground is enough when the action is a step's or a scuff.
    CHECK(step_named(f, names, "mudbrwkto") != nullptr);
    CHECK(step_named(f, names, "wdhbrscmeddn") != nullptr);
    // No action of a foot: a sound that just looks like a step.
    CHECK(step_named(f, names, "icehfzz") == nullptr);
    CHECK(step_named(f, names, "conspray") == nullptr);
    CHECK(step_named(f, names, "drawsword") == nullptr);
}

// Script 333638 is a hit table: a ground, a foot-like word and a size, on many grounds.
CM_TEST(footsteps, a_hit_table_is_no_step_table) {
    const std::vector<std::string> names = {"rockhdmd", "glassltlg", "wpnmetalhdsm", "mudhdmd",  "icehdmd",
                                            "mudhdlg",  "icehdlg",   "sndhdsm",      "snwhdsm", "sndsfimp", "mudsfimp"};
    CHECK(ex::script_footsteps(names).empty());
    // One slide may be anything; two grounds with one are steps.
    CHECK(ex::script_footsteps({"mudslide", "voxroar"}).empty());
    CHECK_EQ(ex::script_footsteps({"mudslide", "wadslide"}).steps.size(), size_t(2));
}

// The three spellings around the plain one: no l / n (1822758), an f / r after the size
// (base 484113), a two-digit number at the end (3018267).
CM_TEST(footsteps, the_other_spellings_of_a_creature_step) {
    const std::vector<std::string> names = {"footsmsnd", "lfootlgfwad", "nfootlgrwad", "lfootlgwad01", "footlgxwad", "footsmfl", "foot"};
    const ex::ScriptFootsteps f = ex::script_footsteps(names);
    CHECK_EQ(f.steps.size(), size_t(4));
    if (f.steps.size() != 4) return;
    CHECK_EQ(f.steps[0].who, char(0));
    CHECK_EQ(f.steps[0].ground, std::string("snd"));
    CHECK(f.steps[0].part.empty());
    CHECK_EQ(f.steps[1].part, std::string("f"));
    CHECK_EQ(f.steps[1].who, 'l');
    CHECK_EQ(f.steps[1].ground, std::string("wad"));
    CHECK_EQ(f.steps[2].part, std::string("r"));
    CHECK_EQ(f.steps[3].size, std::string("lg"));
    CHECK_EQ(f.steps[3].ground, std::string("wad"));
}

CM_TEST(footsteps, names_that_are_no_words_are_skipped) {
    const std::vector<std::string> names = {"", "lfootlg snd", "lfootlgs01", "LFOOTLGSND", "sndhd", "snd", "lfootxxsnd", "lfootlgzzz"};
    CHECK(ex::script_footsteps(names).empty());
    CHECK(ex::script_footsteps({}).empty());
}

CM_TEST(footsteps, grounds_have_plain_names_only_where_sure) {
    CHECK_EQ(ex::script_ground("snd").name, std::string("Sand"));
    CHECK(ex::script_ground("snd").sure);
    CHECK_EQ(ex::script_ground("snw").name, std::string("Snow"));
    CHECK_EQ(ex::script_ground("wdh").name, std::string("Hollow wood"));
    CHECK_EQ(ex::script_ground("con").name, std::string("Coins"));
    CHECK_EQ(ex::script_ground("sand01").name, std::string("Sand"));
    // Not sure: the raw word.
    for (const char* w : {"crm", "brd", "wdt", "mtg", "gla", "wed", "clo", "zzz"}) {
        CHECK_EQ(ex::script_ground(w).name, std::string(w));
        CHECK_FALSE(ex::script_ground(w).sure);
    }
    CHECK_EQ(ex::script_step_size("lg").name, std::string("Large"));
    CHECK_EQ(ex::script_step_action("wkhl").name, std::string("Walk, heel"));
    CHECK_FALSE(ex::script_step_action("scmeddn").sure);
}

// ----------------------------------------------------------- terrain table --

CM_TEST(footsteps, the_terrain_table_reads_from_the_dispatcher) {
    std::vector<ex::ScriptTerrain> t;
    ex::script_terrain_lines(dispatcher(), t);
    CHECK_EQ(t.size(), size_t(6));
    CHECK_EQ(ground_of(t, ""), std::string("drt"));
    CHECK_EQ(ground_of(t, "none"), std::string("drt"));
    CHECK_EQ(ground_of(t, "sand01"), std::string("snd"));
    CHECK_EQ(ground_of(t, "stn"), std::string("rck"));
    CHECK_EQ(ground_of(t, "stone01"), std::string("rck"));
    CHECK_EQ(ground_of(t, "coin"), std::string("con"));
    // The compare that sets no ground adds nothing.
    CHECK_EQ(ground_of(t, "wtr"), std::string("(none)"));
    // A second handler with the same table adds nothing twice.
    ex::script_terrain_lines(dispatcher(), t);
    CHECK_EQ(t.size(), size_t(6));
}

CM_TEST(footsteps, code_cut_anywhere_reads_safely) {
    const Code whole = dispatcher();
    for (size_t n = 0; n <= whole.size(); ++n) {
        // An exact-size buffer, so a read past the cut is a read past the allocation.
        const Code cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        std::vector<ex::ScriptTerrain> t;
        ex::script_terrain_lines(cut, t);
        CHECK(t.size() <= 6);
        for (const ex::ScriptTerrain& l : t) CHECK_FALSE(l.ground.empty());
    }
}

CM_TEST(footsteps, code_that_is_not_the_pattern_adds_nothing) {
    std::vector<ex::ScriptTerrain> t;
    ex::script_terrain_lines({}, t);
    ex::script_terrain_lines(Code(4096, 0x01), t);
    ex::script_terrain_lines(Code(4096, 0x04), t);
    ex::script_terrain_lines(Code(4096, 0xFF), t);
    ex::script_terrain_lines(ground_handler("footlgsnd"), t);
    CHECK(t.empty());
    // A "ground" that is no ground word, and one that is no word at all.
    Code c;
    equals(c, "sand01");
    then(c, "zzz");
    equals(c, "mud01");
    put(c, {0x0f, 0x20, 0x00, 0x04, 0x02, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x01, 0x05});
    ex::script_terrain_lines(c, t);
    CHECK(t.empty());
}

CM_TEST(footsteps, the_terrain_table_is_capped) {
    // 200 terrain words in one chain, then 200 chains: never more than 64 lines.
    Code c;
    for (int i = 0; i < 200; ++i) {
        const std::string w = std::string("t") + static_cast<char>('a' + i % 26) + static_cast<char>('a' + i / 26);
        equals(c, w.c_str());
        if (i % 2) then(c, "snd");
    }
    std::vector<ex::ScriptTerrain> t;
    ex::script_terrain_lines(c, t);
    CHECK(t.size() <= 64);
    CHECK_FALSE(t.empty());
}

// --------------------------------------------------------- the whole script --

namespace {

/// A creature's script: six step sounds on two grounds, their handlers, the dispatcher
/// and the properties that pick a step.
ex::SoundScriptView creature() {
    const char* names[] = {"voxroar", "lfootlgsnd", "nfootlgsnd", "lfootsmsnd", "nfootsmsnd", "lfootlgmud", "nfootlgmud"};
    Script s(33, 7);
    for (uint32_t i = 0; i < 7; ++i) {
        s.token(i, "name", names[i]);
        s.files(i, {100 + i});
    }
    s.handlers({{"hfootlg", dispatcher()},
                {"footlgsnd", ground_handler("footlgsnd")},
                {"footsmsnd", ground_handler("footsmsnd")},
                {"footlgmud", ground_handler("footlgmud")},
                {"hvoxroar", {}}});
    s.properties({{"foottype", "pw", 0.0f}, {"sizetype", "l", 0.0f}, {"armortype", "leather", 0.0f}, {"surfacetype", "s", 0.0f}});
    const auto tpl = soundTemplate(33);
    return ex::read_sound_script(s.finish(), tpl);
}

} // namespace

CM_TEST(footsteps, a_script_gives_its_grounds_sizes_and_steps) {
    const ex::SoundScriptView v = creature();
    CHECK(v.ok);
    const ex::ScriptFootsteps& f = v.footsteps;
    CHECK_EQ(f.steps.size(), size_t(6));
    CHECK_EQ(f.grounds.size(), size_t(2));
    CHECK_EQ(f.sizes.size(), size_t(2));
    CHECK_EQ(f.footType, std::string("pw"));
    CHECK_EQ(f.sizeType, std::string("l"));
    CHECK_EQ(f.armorType, std::string("leather"));
    CHECK_EQ(f.surfaceType, std::string("s"));
    CHECK(f.materialType.empty());
    CHECK_EQ(ground_of(f.terrain, "sand01"), std::string("snd"));
    // Each step knows the handler that plays it.
    for (const ex::ScriptStep& st : f.steps) {
        CHECK(st.handler >= 0);
        if (st.handler < 0) continue;
        CHECK_EQ(v.handlers[static_cast<size_t>(st.handler)].label, "foot" + st.size + st.ground);
    }
}

CM_TEST(footsteps, a_handler_links_the_sounds_it_joins_from_two_words) {
    const ex::SoundScriptView v = creature();
    CHECK(v.ok);
    if (v.handlers.size() < 5) {
        CHECK(false);
        return;
    }
    // "footlgsnd" pushes "l" and "footlgsnd" and joins them: the sounds 1 and 2.
    const ex::ScriptHandler& h = v.handlers[1];
    CHECK_EQ(h.label, std::string("footlgsnd"));
    CHECK_EQ(h.sounds.size(), size_t(2));
    if (h.sounds.size() == 2) {
        CHECK_EQ(v.sounds[static_cast<size_t>(h.sounds[0])].label, std::string("lfootlgsnd"));
        CHECK_EQ(v.sounds[static_cast<size_t>(h.sounds[1])].label, std::string("nfootlgsnd"));
    }
    CHECK(v.handlers[4].sounds.empty());
}

CM_TEST(footsteps, a_script_without_steps_has_none) {
    const auto tpl = soundTemplate(33);
    const ex::SoundScriptView v = ex::read_sound_script(full_script(33), tpl);
    CHECK(v.ok);
    CHECK(v.footsteps.empty());
    CHECK(v.footsteps.terrain.empty());
}

CM_TEST(footsteps, the_step_for_a_ground_is_the_best_fit) {
    const ex::SoundScriptView v = creature();
    const ex::ScriptFootsteps& f = v.footsteps;
    // No wish: the player's own large step.
    int i = ex::script_step_for(f, "snd");
    CHECK(i >= 0);
    if (i >= 0) CHECK_EQ(v.sounds[static_cast<size_t>(f.steps[static_cast<size_t>(i)].sound)].label, std::string("lfootlgsnd"));
    i = ex::script_step_for(f, "snd", "sm");
    CHECK(i >= 0);
    if (i >= 0) CHECK_EQ(v.sounds[static_cast<size_t>(f.steps[static_cast<size_t>(i)].sound)].label, std::string("lfootsmsnd"));
    // A ground or a size the script has no step for.
    CHECK_EQ(ex::script_step_for(f, "snw"), -1);
    CHECK_EQ(ex::script_step_for(f, "mud", "sm"), -1);
    CHECK_EQ(ex::script_step_for(f, ""), -1);

    // The shared script: the script's own foot type wins, a walk before a run.
    const std::vector<std::string> names = {"sndhdrnto", "mudhdrnto", "sndhdwkhl", "mudhdwkhl", "sndpwwkhl", "mudpwwkhl"};
    ex::ScriptFootsteps shared = ex::script_footsteps(names);
    i = ex::script_step_for(shared, "snd");
    CHECK(i >= 0);
    if (i >= 0) CHECK_EQ(names[static_cast<size_t>(shared.steps[static_cast<size_t>(i)].sound)], std::string("sndhdwkhl"));
    shared.footType = "pw";
    i = ex::script_step_for(shared, "snd");
    CHECK(i >= 0);
    if (i >= 0) CHECK_EQ(names[static_cast<size_t>(shared.steps[static_cast<size_t>(i)].sound)], std::string("sndpwwkhl"));
    i = ex::script_step_for(shared, "mud", "", "hd", "rnto");
    CHECK(i >= 0);
    if (i >= 0) CHECK_EQ(names[static_cast<size_t>(shared.steps[static_cast<size_t>(i)].sound)], std::string("mudhdrnto"));
}
