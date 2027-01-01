/// @file
/// @brief Tests for the programs of a sound script's handlers (castlemist/extract/sound_code.h):
///        reading them, printing them, running them, and what broken ones do.

#include "sound_code_fixture.h"
#include "test_framework.h"

#include <algorithm>
#include <chrono>
#include <random>

using namespace sound_code_fixture;

namespace {

/// The lines of @p c joined with '|', each with its depth in dots.
std::string text_of(const Code& c) {
    std::string out;
    for (const ex::SoundCodeLine& l : ex::sound_code_text(ex::decode_sound_code(c.bytes)).lines)
        out += (out.empty() ? "" : "|") + std::string(static_cast<size_t>(l.depth), '.') + l.text;
    return out;
}
/// What a run played: "footsnd footdrt@0.5".
std::string played(const ex::SoundRunResult& r) {
    std::string out;
    for (const ex::SoundRunPlay& p : r.plays) {
        out += (out.empty() ? "" : " ") + ex::script_token_label(p.name);
        if (p.delay > 0.0f) out += "@" + std::to_string(p.delay).substr(0, 3);
    }
    return out;
}
ex::SoundRunOptions with(const std::string& name, const std::string& word) {
    ex::SoundRunOptions o;
    o.properties = {{name, word, 0.0f}};
    return o;
}
std::vector<std::string> labels(const std::vector<uint64_t>& words) {
    std::vector<std::string> out;
    for (uint64_t w : words) out.push_back(ex::script_token_label(w));
    return out;
}
bool has(const std::vector<std::string>& in, const std::string& what) { return std::find(in.begin(), in.end(), what) != in.end(); }

} // namespace

// ----------------------------------------------------------------- reading --

CM_TEST(sound_code, every_instruction_has_its_size) {
    Code c;
    c.load(3).op(0x02).op(4).num(1.5f).word("snd").op(0x05);
    for (uint8_t o : {0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x13}) c.op(o);
    for (uint8_t o : {0x0f, 0x10, 0x11}) c.op(o).u16(0);
    c.call(PlayMetaSound).end();
    const ex::SoundCode code = ex::decode_sound_code(c.bytes);
    CHECK(code.ok);
    CHECK_EQ(code.error, std::string());
    CHECK_EQ(code.ops.size(), size_t(20));
    if (code.ops.size() != 20) return;
    CHECK_EQ(code.ops[1].at, 2u);
    CHECK_EQ(int(code.ops[1].arg), 4);
    CHECK(code.ops[2].number == 1.5f);
    CHECK(code.ops[3].word == tok("snd"));
    CHECK_EQ(code.ops[4].at, 20u);
    CHECK_EQ(code.ops[19].at + 1, uint32_t(c.bytes.size()));
    CHECK(ex::decode_sound_code(nullptr, 0).ok);   // a handler with no code does nothing
}

CM_TEST(sound_code, what_is_not_code_is_said_so) {
    const auto error = [](const std::vector<uint8_t>& b) {
        const ex::SoundCode c = ex::decode_sound_code(b);
        CHECK_FALSE(c.ok);
        return c.error;
    };
    CHECK_EQ(error({0x00, 0x14}), std::string("unknown instruction 14 at byte 1"));
    CHECK_EQ(error({0x04, 0x02, 1, 2}), std::string("the code ends inside the instruction at byte 0"));
    CHECK_EQ(error({0x12, 0xFF, 0x00}), std::string("unknown function 255 at byte 0"));
    CHECK_EQ(error({0x03, 0x02, 0, 0, 0, 0}), std::string("unknown kind of constant 02 at byte 0"));
    CHECK_EQ(error({0x11, 0x01, 0x00, 0x00}), std::string("the jump at byte 0 goes to no instruction"));
    CHECK_EQ(error({0x11, 0x00, 0xF0, 0x00}), std::string("the jump at byte 0 goes to no instruction"));
}

CM_TEST(sound_code, the_functions_are_the_games) {
    CHECK_EQ(ex::sound_builtin_count(), size_t(143));
    CHECK(ex::sound_builtin(143) == nullptr);
    const auto is = [](unsigned id, const char* name, int args, int results) {
        const ex::SoundBuiltin* f = ex::sound_builtin(id);
        CHECK(f != nullptr);
        if (!f) return;
        CHECK_EQ(std::string(f->name), std::string(name));
        CHECK_EQ(int(f->args), args);
        CHECK_EQ(int(f->results), results);
    };
    is(0, "PlayHandler", 1, 0);
    is(1, "PlayMetaSound", 1, 0);
    is(2, "SetCue", 2, 0);
    is(4, "GetScriptProperty", 1, 1);
    is(18, "PlayMetaSoundEx", 5, 0);
    is(142, "GetScriptTable", 0, 1);
}

CM_TEST(sound_code, words_join_as_in_the_game) {
    const auto join = [](const char* a, const char* b) { return ex::script_token_label(ex::join_sound_words(tok(a), tok(b))); };
    CHECK_EQ(join("l", "footlgsnd"), std::string("lfootlgsnd"));
    CHECK_EQ(join("", "snd"), std::string("snd"));
    CHECK_EQ(join("abcdefgh", "ijklmnop"), std::string("abcdefghijkl"));   // 12 letters at most
    CHECK_EQ(join("foot01", "snd02"), std::string("footsnd03"));           // the numbers add
    CHECK_EQ(join("foot09", "snd09"), std::string("footsnd15"));
    CHECK_EQ(ex::script_token_label(ex::number_sound_word(tok("foot"), 7)), std::string("foot07"));
    CHECK_EQ(ex::script_token_label(ex::number_sound_word(tok("foot07"), -9)), std::string("foot"));
    CHECK_EQ(ex::script_token_label(ex::number_sound_word(tok("foot07"), 1000000)), std::string("foot15"));
}

// ---------------------------------------------------------------- printing --

CM_TEST(sound_code, a_choice_reads_as_if_and_otherwise) {
    CHECK_EQ(text_of(step_handler()), std::string("Look up terraintype|If terraintype is \"sand01\":|.terraintype = \"snd\"|Otherwise:|"
                                                  ".terraintype = \"drt\"|Play \"foot\" + terraintype"));
    // A chain stays on one level, and constants that join are one word.
    Code c;
    c.read("foottype", 1);
    c.load(1).word("hd").equal();
    size_t no = c.jump_if_not();
    c.word("l").word("boot").add().call(PlayMetaSound);
    size_t done = c.jump();
    c.to_here(no);
    c.load(1).word("").equal();
    no = c.jump_if_not();
    c.num(0.5f).word("late").call(SetCue);
    c.to_here(no);
    c.to_here(done);
    c.end();
    CHECK_EQ(text_of(c), std::string("Look up foottype|If foottype is \"hd\":|.Play lboot|Otherwise, if foottype is empty:|.Start late after 0.5 s"));
    CHECK(ex::sound_code_text(ex::decode_sound_code(c.bytes)).structured);
}

CM_TEST(sound_code, a_loop_reads_as_repeat) {
    Code c;
    c.word("crow").store(0);
    const uint16_t top = c.here();
    c.load(0).call(MetaSoundExists);
    const size_t out = c.jump_if_not();
    c.load(0).num(1).add().store(0);
    c.to(c.jump(), top);
    c.to_here(out);
    c.end();
    CHECK_EQ(text_of(c), std::string("value 1 = \"crow\"|Repeat while sound value 1 exists:|.value 1 = value 1 + 1"));
}

CM_TEST(sound_code, odd_jumps_read_as_go_to) {
    Code c;
    const uint16_t top = c.here();
    c.play("a");
    c.to(c.jump(), top);   // back with no condition
    c.play("b").end();
    const ex::SoundCodeText t = ex::sound_code_text(ex::decode_sound_code(c.bytes));
    CHECK_FALSE(t.structured);
    CHECK_EQ(t.lines.size(), size_t(3));
    if (t.lines.size() == 3) CHECK_EQ(t.lines[1].text, std::string("Go to byte 0"));
}

CM_TEST(sound_code, the_listing_has_a_line_for_each_instruction) {
    const std::vector<std::string> l = ex::sound_code_listing(ex::decode_sound_code(Code().num(2).word("snd").call(SetCue).end().bytes));
    CHECK_EQ(l.size(), size_t(4));
    if (l.size() != 4) return;
    CHECK_EQ(l[0], std::string("0000  push 2"));
    CHECK_EQ(l[1], std::string("0006  push \"snd\""));
    CHECK_EQ(l[2], std::string("0016  call SetCue"));
}

CM_TEST(sound_code, the_words_a_program_can_build) {
    const std::vector<std::string> w = labels(ex::sound_code_words(ex::decode_sound_code(step_handler().bytes)));
    for (const char* want : {"terraintype", "sand01", "snd", "drt", "foot", "footsnd", "footdrt"}) CHECK(has(w, want));
    CHECK_FALSE(has(w, "sndfoot"));
    // A number that counts up gives every number a word can carry.
    Code c;
    c.num(0).store(1);
    c.load(1).num(1).add().store(1);
    c.word("crow").load(1).add().call(PlayMetaSound);
    const std::vector<std::string> n = labels(ex::sound_code_words(ex::decode_sound_code(c.bytes)));
    CHECK(has(n, "crow") && has(n, "crow01") && has(n, "crow15"));
}

// ----------------------------------------------------------------- running --

CM_TEST(sound_run, a_property_picks_the_sound) {
    const ex::SoundScriptView v = script({"footdrt", "footsnd"}, {{"step", step_handler()}});
    const ex::SoundRunSet set = ex::sound_run_set(v);
    CHECK_EQ(played(ex::run_sound_cue(set, "step", with("terraintype", "sand01"))), std::string("footsnd"));
    CHECK_EQ(played(ex::run_sound_cue(set, "step", with("terraintype", "ice"))), std::string("footdrt"));
    const ex::SoundRunResult r = ex::run_sound_cue(set, "step");   // not set
    CHECK_EQ(played(r), std::string("footdrt"));
    CHECK(r.found && r.error.empty() && !r.cut);
    CHECK_EQ(r.reads.size(), size_t(1));
    if (!r.reads.empty()) {
        CHECK_EQ(r.reads[0].name, std::string("terraintype"));
        CHECK(r.reads[0].words == std::vector<std::string>{"sand01"});
    }
}

// A number and a word share their bytes: not set equals the empty word, and a word that is
// set is not the number 0 (every script tests "== 0" that way).
CM_TEST(sound_run, not_set_equals_zero_and_the_empty_word) {
    const auto handler = [](bool word) {
        Code c;
        c.word("foottype").call(GetScriptProperty);
        if (word) c.word("");
        else c.num(0);
        c.equal();
        const size_t no = c.jump_if_not();
        c.play("none");
        const size_t done = c.jump();
        c.to_here(no);
        c.play("some");
        c.to_here(done);
        c.end();
        return c;
    };
    const ex::SoundRunSet set = ex::sound_run_set(script({"none", "some"}, {{"a", handler(true)}, {"b", handler(false)}}));
    for (const char* h : {"a", "b"}) {
        CHECK_EQ(played(ex::run_sound_cue(set, h)), std::string("none"));
        CHECK_EQ(played(ex::run_sound_cue(set, h, with("foottype", "hd"))), std::string("some"));
    }
}

CM_TEST(sound_run, a_cue_finds_a_handler_then_a_sound_then_the_scripts_it_uses) {
    Code own, deep;
    own.play("bark").num(0.5f).word("late").call(SetCue).word("shared").call(CallHandler).end();
    deep.num(0).num(0).num(-3).num(6).word("low").call(PlayMetaSoundEx).end();
    const ex::SoundScriptView a = script({"bark", "own"}, {{"bark", own}}, {{"sex", "male"}}, {{"rootanims", 7}, {"gone", 8}});
    const ex::SoundScriptView b = script({"late", "low", "own"}, {{"shared", deep}}, {{"sex", "female"}, {"race", "norn"}});
    const ex::SoundRunSet set = ex::sound_run_set(a, {{7, &b}});
    CHECK_EQ(set.scripts.size(), size_t(2));
    const ex::SoundRunResult r = ex::run_sound_cue(set, "bark");   // the handler, not the sound of that name
    CHECK_EQ(played(r), std::string("bark low late@0.5"));
    if (r.plays.size() == 3) {
        CHECK_EQ(r.plays[0].script, 0);
        CHECK_EQ(r.plays[1].script, 1);
        CHECK(r.plays[1].volumeDb == 6.0f && r.plays[1].pitch == -3.0f);
        CHECK_EQ(r.plays[1].sound, 1);
    }
    const ex::SoundRunResult s = ex::run_sound_cue(set, "own");    // both have it: the script's own
    CHECK(s.plays.size() == 1 && s.plays[0].script == 0);
    CHECK_EQ(played(ex::run_sound_cue(set, "late")), std::string("late"));
    CHECK_FALSE(ex::run_sound_cue(set, "nothing").found);
    // One table of properties: the script's own value wins.
    Code c;
    c.word("sex").call(GetScriptProperty).call(PlayMetaSound).word("race").call(GetScriptProperty).call(PlayMetaSound).end();
    const ex::SoundScriptView d = script({"male", "female", "norn"}, {{"who", c}}, {{"sex", "male"}}, {{"root", 7}});
    CHECK_EQ(played(ex::run_sound_cue(ex::sound_run_set(d, {{7, &b}}), "who")), std::string("male norn"));
}

CM_TEST(sound_run, a_handler_hands_values_to_another) {
    Code top, helper;
    top.word("snd").call(PushValue).word("helper").call(PlayHandler).end();
    helper.call(PopValue).store(0).word("foot").load(0).add().call(PlayMetaSound).end();
    const ex::SoundRunSet set = ex::sound_run_set(script({"footsnd"}, {{"top", top}, {"helper", helper}}));
    CHECK_EQ(played(ex::run_sound_cue(set, "top")), std::string("footsnd"));
    const ex::SoundRunResult r = ex::run_sound_cue(set, "helper");   // alone it has no value
    CHECK(r.plays.empty());
    CHECK_FALSE(r.error.empty());
}

CM_TEST(sound_run, arrays_and_numbers) {
    Code c;
    c.word("lowest").word("list").call(GArray).call(ArrayAdd);
    c.word("next").word("list").call(GArray).call(ArrayAdd);
    c.num(1).word("list").call(GArray).call(ArrayGet).call(PlayMetaSound);
    c.word("many").word("list").call(GArray).call(ArrayCount).add().call(PlayMetaSound);
    c.word("max").num(2).num(5).call(MathMax).add().call(PlayMetaSound);
    c.num(4).num(0).num(9).call(MathClamp).store(3);
    c.word("clamp").load(3).add().call(PlayMetaSound).end();
    const ex::SoundRunSet set = ex::sound_run_set(script({"lowest", "next", "many02", "max05", "clamp04"}, {{"go", c}}));
    CHECK_EQ(played(ex::run_sound_cue(set, "go")), std::string("next many02 max05 clamp04"));
}

CM_TEST(sound_run, a_random_draw_stays_in_its_range_and_repeats) {
    for (int spread = 0; spread < 6; ++spread) {
        Code c;
        c.num(static_cast<float>(spread)).num(6).num(2).call(GetRandom).store(0);
        c.num(0).num(0).num(0).load(0).word("a").call(PlayMetaSoundEx).end();
        const ex::SoundRunSet set = ex::sound_run_set(script({"a"}, {{"go", c}}));
        for (uint32_t seed = 1; seed < 40; ++seed) {
            ex::SoundRunOptions o;
            o.seed = seed;
            const ex::SoundRunResult r = ex::run_sound_cue(set, "go", o), again = ex::run_sound_cue(set, "go", o);
            CHECK(r.plays.size() == 1 && again.plays.size() == 1);
            if (r.plays.size() != 1 || again.plays.size() != 1) return;
            CHECK(r.plays[0].volumeDb >= 2.0f && r.plays[0].volumeDb <= 6.0f);
            CHECK(r.plays[0].volumeDb == again.plays[0].volumeDb);
        }
    }
}

// ------------------------------------------------------- broken and endless --

CM_TEST(sound_run, endless_programs_end) {
    Code loop, self, cue, grow, wide;
    loop.to(loop.jump(), 0);
    self.word("self").call(PlayHandler).end();
    cue.play("a").num(0).word("cue").call(SetCue).end();   // starts itself at once, for ever
    grow.num(1);
    grow.to(grow.jump(), 0);
    wide.num(1).op(0x02).op(255).op(0x05).word("wide").call(PlayHandler).end();
    ex::SoundScriptView v = script({"a"}, {{"loop", loop}, {"self", self}, {"cue", cue}, {"grow", grow}, {"wide", wide}});
    // Two scripts that use each other, and one that uses itself.
    v.references = script({}, {}, {}, {{"root", 7}}).references;
    const ex::SoundScriptView w = script({}, {}, {}, {{"root", 7}, {"other", 9}});
    const ex::SoundScriptView x = script({}, {}, {}, {{"root", 7}});
    const ex::SoundRunSet set = ex::sound_run_set(v, {{7, &w}, {9, &x}});
    const auto t0 = std::chrono::steady_clock::now();
    for (const char* h : {"loop", "self", "grow", "wide"}) {
        const ex::SoundRunResult r = ex::run_sound_cue(set, h);
        CHECK(r.found);
        CHECK_FALSE(r.error.empty());
        CHECK(r.plays.empty());
    }
    const ex::SoundRunResult r = ex::run_sound_cue(set, "cue");
    CHECK(r.cut);
    CHECK_EQ(r.plays.size(), size_t(64));
    ex::run_sound_cue(set, "nowhere");
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 2.0);
}

CM_TEST(sound_run, a_started_script_runs_what_is_marked) {
    // "tick" is marked: by day it wants the loop "wind", checks every second, and calls a bird every 10 s.
    Code tick;
    tick.word("isdaylight").call(GetGlobalProperty);
    const size_t no = tick.jump_if_not();
    tick.word("wind").call(IsMetaSoundPlaying);
    const size_t on = tick.jump_if();
    tick.word("wind").call(PlayMetaSound);
    tick.to_here(on);
    tick.to_here(no);
    tick.num(1).word("tick").call(SetCue);
    tick.end();
    Code bird;
    bird.num(10).word("bird").call(SetCue).word("crow").call(PlayMetaSound).end();
    Code quiet;
    quiet.word("rain").call(StopMetaSound).end();
    ex::SoundRunScript s;
    s.sounds = {{tok("wind"), 0}, {tok("crow"), 1}, {tok("rain"), 2}, {tok("fire"), 3}, {tok("never"), 4}};
    s.endless = {true, false, true, true, true};
    s.handlers = {{tok("tick"), 0}, {tok("bird"), 1}, {tok("quiet"), 2}};
    for (const Code* c : {&tick, &bird, &quiet}) s.code.push_back(ex::decode_sound_code(c->bytes));
    s.firstHandlers = {0, 1};
    s.firstSounds = {3};
    ex::SoundRunSet set;
    set.scripts = {s};
    ex::SoundRunOptions o;
    o.maxSeconds = 25;
    o.globals = ex::sound_run_hour(12);
    CHECK_EQ(played(ex::run_sound_script(set, o)), std::string("wind crow fire crow@10. crow@20."));
    o.globals = ex::sound_run_hour(23);
    CHECK_EQ(played(ex::run_sound_script(set, o)), std::string("crow fire crow@10. crow@20."));
    // A script it uses starts first; a loop that is stopped again is not listed.
    ex::SoundRunScript child = s;
    child.firstHandlers = {};
    child.firstSounds = {2};
    set.scripts[0].firstHandlers = {2};
    set.scripts[0].sounds.erase(tok("rain"));
    set.scripts.push_back(child);
    set.scripts[0].children = {1};
    CHECK_EQ(played(ex::run_sound_script(set, o)), std::string("fire"));
    set.scripts[1].children = {0};                        // each other: no endless start
    CHECK(ex::run_sound_script(set, o).found);
    CHECK_FALSE(ex::run_sound_script({}, o).found);
}

CM_TEST(sound_run, the_parts_of_the_day) {
    const auto at = [](float h) {
        std::string out;
        for (const ex::SoundRunSetting& s : ex::sound_run_hour(h))
            if (s.name == "periodofday") out = s.word + out;
            else if (s.name == "isdaylight") out += s.number != 0 ? " light" : " dark";
        return out;
    };
    CHECK_EQ(at(0), std::string("ngt dark"));
    CHECK_EQ(at(5), std::string("dwn dark"));
    CHECK_EQ(at(5.5f), std::string("dwn light"));
    CHECK_EQ(at(6), std::string("mrn light"));
    CHECK_EQ(at(12), std::string("aft light"));
    CHECK_EQ(at(20.4f), std::string("dsk light"));
    CHECK_EQ(at(20.5f), std::string("dsk dark"));
    CHECK_EQ(at(21), std::string("ngt dark"));
}

CM_TEST(sound_run, a_damaged_handler_says_so) {
    Code c = step_handler();
    c.bytes.resize(c.bytes.size() - 6);
    const ex::SoundRunSet set = ex::sound_run_set(script({"footsnd"}, {{"step", c}}));
    CHECK_EQ(ex::run_sound_cue(set, "step").error, std::string("its code is damaged"));
    CHECK_FALSE(ex::run_sound_handler(set, 5).found);
    CHECK_FALSE(ex::run_sound_handler(set, -1).found);
    CHECK_FALSE(ex::run_sound_cue(ex::SoundRunSet{}, "step").found);
}

// Made-up code: known instructions with any operands, and plain noise. It must read, print
// and run to an end whatever it holds.
CM_TEST(sound_run, noise_neither_hangs_nor_crashes) {
    std::mt19937 rng(20261229u);
    const auto pick = [&](uint32_t n) { return static_cast<uint32_t>(rng() % n); };
    const char* words[] = {"a", "b01", "", "terraintype", "h0", "h1", "abcdefghijkl"};
    const auto t0 = std::chrono::steady_clock::now();
    size_t ran = 0;
    for (int round = 0; round < 3000; ++round) {
        Code c;
        std::vector<uint16_t> starts;
        std::vector<size_t> jumps;
        const uint32_t n = 1 + pick(60);
        for (uint32_t i = 0; i < n; ++i) {
            starts.push_back(c.here());
            const uint32_t o = pick(100);
            if (o < 25) c.word(words[pick(7)]);
            else if (o < 45) c.num(static_cast<float>(pick(40)) - 8.0f);
            else if (o < 55) c.load(static_cast<uint8_t>(pick(256)));
            else if (o < 62) c.op(0x02).op(static_cast<uint8_t>(pick(256)));
            else if (o < 80) c.call(static_cast<uint16_t>(pick(143)));
            else if (o < 88) jumps.push_back(c.jump(static_cast<uint8_t>(0x0f + pick(3))));
            else c.op(static_cast<uint8_t>(5 + pick(10)));
        }
        for (size_t j : jumps) c.to(j, starts[pick(static_cast<uint32_t>(starts.size()))]);
        if (round % 10 == 0)
            for (int k = 0; k < 4; ++k) c.bytes[pick(static_cast<uint32_t>(c.bytes.size()))] = static_cast<uint8_t>(rng());
        // An exact-size copy, so that a read past the end is a read past the allocation.
        const std::vector<uint8_t> bytes(c.bytes.begin(), c.bytes.end());
        const ex::SoundCode code = ex::decode_sound_code(bytes);
        ex::sound_code_text(code);
        ex::sound_code_listing(code);
        ex::sound_code_words(code);
        Code same;
        same.bytes = bytes;
        const ex::SoundRunSet set = ex::sound_run_set(script({"a", "b01"}, {{"h0", same}, {"h1", step_handler()}}));
        ex::SoundRunOptions o;
        o.seed = static_cast<uint32_t>(round);
        const ex::SoundRunResult r = ex::run_sound_handler(set, 0, o);
        CHECK(r.plays.size() <= 64);
        ran += code.ok;
    }
    CHECK(ran > 2500);
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 60.0);
}

// ----------------------------------------------------------------- choices --

CM_TEST(sound_choices, a_property_that_changes_the_sound_is_a_choice) {
    Code c = step_handler();
    c.bytes.pop_back();
    c.word("chartype").call(GetScriptProperty).word("localplayer").equal();   // looked at, changes nothing
    const size_t no = c.jump_if_not();
    c.to_here(no);
    c.end();
    const ex::SoundRunSet set = ex::sound_run_set(script({"footdrt", "footsnd"}, {{"step", c}}));
    std::vector<ex::SoundChoice> choices = ex::sound_choices(set, 0);
    CHECK_EQ(choices.size(), size_t(1));
    if (choices.size() != 1) return;
    CHECK_EQ(choices[0].name, std::string("terraintype"));
    CHECK_EQ(choices[0].label, std::string("Ground"));
    CHECK_EQ(choices[0].values.size(), size_t(2));   // one for each sound, not one for each word
    if (choices[0].values.size() != 2) return;
    CHECK_EQ(choices[0].values[0].label, std::string("Dirt"));
    CHECK_EQ(choices[0].values[1].label, std::string("Sand"));
    CHECK_EQ(choices[0].picked, 0);
    choices = ex::sound_choices(set, 0, {choices[0].values[1].set});
    CHECK(choices.size() == 1 && choices[0].picked == 1);
    CHECK(ex::sound_choices(set, 9).empty());
}

CM_TEST(sound_choices, the_scripts_own_value_is_where_it_starts) {
    const ex::SoundRunSet set = ex::sound_run_set(script({"footdrt", "footsnd"}, {{"step", step_handler()}}, {{"terraintype", "sand01"}}));
    for (const ex::SoundRunSetting& s : ex::sound_run_defaults(set)) CHECK(s.name != "terraintype");
    const std::vector<ex::SoundChoice> c = ex::sound_choices(set, 0);
    CHECK_EQ(c.size(), size_t(1));
    if (c.size() == 1) CHECK_EQ(c[0].values[static_cast<size_t>(c[0].picked)].set.word, std::string("sand01"));
}
