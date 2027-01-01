/// @file
/// @brief Tests for what the sound script viewer says of a handler (castlemist/ui/sound_programs.h):
///        its line, the sound it plays, the step of a ground, and the rows of the lists.

#include "sound_code_fixture.h"
#include "test_framework.h"

#include "castlemist/ui/sound_programs.h"

#include <cmath>
#include <memory>

using namespace sound_code_fixture;
namespace shell = castlemist::ui::shell;

namespace {

shell::SharedScript shared(const std::string& name, uint32_t file, const ex::SoundScriptView& v) {
    return {name, file, std::make_shared<ex::SoundScriptView>(v)};
}

} // namespace

CM_TEST(sound_programs, a_handlers_line_says_what_it_plays) {
    Code both, quiet;
    both.play("bark").num(0).num(0).num(12).num(-6).word("growl").call(PlayMetaSoundEx).num(0.3f).word("bark").call(SetCue).end();
    quiet.play("missing").end();
    const ex::SoundScriptView own = script({"bark"}, {{"hbark", both}, {"hquiet", quiet}, {"hnone", Code().end()}}, {}, {{"root", 9}});
    const std::vector<shell::SharedScript> uses = {shared("root", 9, script({"other", "growl"}, {}))};
    const shell::ScriptPrograms p = shell::script_programs(own, uses);
    CHECK(p.first == (std::vector<int>{0, -1, -1}));
    const auto line = [&](int h) { return shell::run_script_handler(p, own, uses, h, {}); };
    CHECK_EQ(line(0).line, std::string("hbark plays bark, growl and bark after 0.3 s"));
    CHECK_EQ(line(0).sound, 0);
    CHECK_EQ(line(1).line, std::string("hquiet asks for missing, which none of its scripts has."));
    CHECK_EQ(line(1).sound, -1);
    CHECK_EQ(line(2).line, std::string("hnone plays nothing with these values."));
    CHECK(line(7).line.empty());
    CHECK(std::fabs(shell::db_factor(-6.0f) - 0.501f) < 0.001f);
    CHECK(std::fabs(shell::semitone_rate(12.0f) - 2.0f) < 0.001f);
}

CM_TEST(sound_programs, a_sound_of_a_used_script_has_its_shared_number) {
    Code c;
    c.num(0).num(0).num(12).num(-6).word("growl").call(PlayMetaSoundEx).end();
    const ex::SoundScriptView own = script({"bark"}, {{"hgrowl", c}}, {}, {{"root", 9}});
    const std::vector<shell::SharedScript> uses = {shared("root", 9, script({"other", "growl"}, {}))};
    const shell::ScriptPrograms p = shell::script_programs(own, uses);
    const shell::HandlerRun r = shell::run_script_handler(p, own, uses, 0, {});
    CHECK_EQ(r.sound, shell::shared_sound_id(0, 1));
    const shell::ScriptSoundAt at = shell::script_sound_at(&own, uses, r.sound);
    CHECK(bool(at));
    if (at) CHECK_EQ(at.sound().label, std::string("growl"));
    CHECK(std::fabs(r.volume - 0.501f) < 0.001f);
    CHECK(std::fabs(r.pitch - 2.0f) < 0.001f);
}

// The step of a ground is the one the script's own handler picks; a script without such a
// handler still gets the step whose name fits.
CM_TEST(sound_programs, a_ground_plays_the_step_its_handler_picks) {
    Code step;
    step.read("terraintype", 0);
    step.word("nfootlg").load(0).add().call(PlayMetaSound).end();
    ex::SoundScriptView v = script({"lfootlgsnd", "nfootlgsnd", "lfootlgdrt", "nfootlgdrt"}, {{"hfootlg", step}});
    v.footsteps = ex::script_footsteps({"lfootlgsnd", "nfootlgsnd", "lfootlgdrt", "nfootlgdrt"});
    CHECK_EQ(v.footsteps.steps.size(), size_t(4));
    const shell::ScriptPrograms p = shell::script_programs(v, {});
    CHECK_EQ(shell::script_ground_step(v, &p, "snd"), 1);
    CHECK_EQ(shell::script_ground_step(v, &p, "drt"), 3);
    CHECK_EQ(shell::script_ground_step(v, nullptr, "snd"), 0);
    v.handlers.clear();
    const shell::ScriptPrograms none = shell::script_programs(v, {});
    CHECK_EQ(shell::script_ground_step(v, &none, "snd"), 0);
}

CM_TEST(sound_programs, the_lists_show_what_a_cue_and_a_handler_do) {
    ex::SoundScriptView own = script({"footdrt", "footsnd"}, {{"hstep", step_handler()}}, {}, {{"root", 9}});
    ex::ScriptTrigger t;
    t.label = "walk";
    for (const char* cue : {"hstep", "growl", "nowhere"}) {
        ex::ScriptMarker m;
        m.cue = tok(cue);
        m.label = cue;
        if (std::string(cue) == "hstep") m.handler = 0;
        t.markers.push_back(m);
    }
    own.triggers.push_back(t);
    shell::ScriptRowOptions o;
    o.uses = {shared("root", 9, script({"growl"}, {}))};
    o.programs = std::make_shared<shell::ScriptPrograms>(shell::script_programs(own, o.uses));
    o.tab = shell::ScriptTab::Triggers;
    o.expanded = {shell::script_row_key(shell::ScriptRowKind::Trigger, 0), shell::script_row_key(shell::ScriptRowKind::Handler, 0)};
    std::vector<shell::ScriptRow> rows = shell::script_rows(own, o);
    CHECK_EQ(rows.size(), size_t(4));
    if (rows.size() == 4) {
        CHECK_EQ(rows[1].sound, 0);   // the step on dirt
        CHECK(rows[1].b.find("handler hstep") != std::string::npos && rows[1].b.find("sound footdrt") != std::string::npos);
        CHECK_EQ(rows[2].sound, shell::shared_sound_id(0, 0));
        CHECK(rows[2].b.find("growl (root)") != std::string::npos);
        CHECK(rows[2].playable);
        CHECK_EQ(rows[3].sound, -1);
        CHECK_FALSE(rows[3].playable);
    }
    o.tab = shell::ScriptTab::Handlers;
    rows = shell::script_rows(own, o);
    CHECK_EQ(rows.size(), size_t(7));   // the handler and its six lines
    if (rows.size() == 7) {
        CHECK(rows[0].playable);
        CHECK_EQ(rows[2].name, std::string("If terraintype is \"sand01\":"));
        CHECK_EQ(rows[2].depth, 1);
        CHECK_EQ(rows[3].depth, 2);
        CHECK(rows[3].kind == shell::ScriptRowKind::Code);
    }
}
