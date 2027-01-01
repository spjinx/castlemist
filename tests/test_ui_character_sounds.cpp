/// @file
/// @brief Player characters make sounds: the ten bodies with their scripts, clothes and grounds
///        (castlemist/ui/model_sounds.h), and what the "Move" panel lets one hear. Nothing is played: the
///        sounds go to a counter.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/move_pad.h"
#include "castlemist/ripper/move_state.h"
#include "castlemist/ui/model_sounds.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ui = castlemist::ui;
namespace ex = castlemist::extract;
namespace snd = castlemist::snd;
namespace rp = castlemist::ripper;
namespace mdl = castlemist::model;

namespace {

uint64_t token(const std::string& name) { return mdl::tokenizeBoneName(name) & 0x0FFFFFFFFFFFFFFFull; }

/// A body that stands, runs, jumps, falls and lands.
rp::MoveSetup body() {
    const auto play = [](const char* clip, float blend) {
        mdl::AnimMachineAction a;
        a.kind = mdl::AnimMachineAction::PlayAnimation;
        a.sequence = token(clip);
        a.blendInTime = a.blendOutTime = blend;
        return a;
    };
    mdl::AnimMachine m;
    for (const auto& [name, clip] : {std::pair{"Ground Idle", "ugmidle"}, std::pair{"Ground Run Forward", "ugmrun    f"},
                                     std::pair{"Air Jump", "uamjump"}, std::pair{"Air Fall", "uamfall"}}) {
        mdl::AnimMachineState s;
        s.name = name;
        s.actions = {play(clip, 0.25f)};
        m.states.push_back(s);
    }
    rp::MoveSetup s;
    s.machine = std::make_shared<const mdl::AnimMachine>(m);
    for (const auto& [name, seconds, speed] : {std::tuple{"ugmidle", 3.0f, 0.0f}, std::tuple{"ugmrun    f", 0.7f, 210.0f},
                                               std::tuple{"uamjump", 0.4f, 0.0f}, std::tuple{"uamfall", 0.5f, 0.0f}}) {
        rp::MoveClip c;
        c.token = token(name);
        c.name = name;
        c.duration = seconds;
        c.speed = speed;
        s.clips.push_back(c);
    }
    return s;
}

struct Archive {
    Gw2Dat dat;
    std::string path;
};
Archive* archive() {
    static std::unique_ptr<Archive> a;
    static bool tried = false;
    if (tried) return a.get();
    tried = true;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path || !castlemist::test::gw2::ensure_template()) return nullptr;
    a = std::make_unique<Archive>();
    a->path = path;
    load_dat_file(a->dat, path);
    return a.get();
}

/// The sounds of one body, into a list.
struct Listener {
    std::vector<ui::ModelSounds::Env::Heard> heard;
    int plays = 0;
    std::unique_ptr<ui::ModelSounds> sounds;

    Listener(const std::string& dat, const ui::SoundWearer& who, const std::string& ground = "drt") {
        ui::ModelSounds::Env env;
        env.open = [dat] { return ui::shell::audio_dat_source(dat); };
        env.tpl = castlemist::tpl::get_or_auto_load();
        env.play = [this](snd::Pcm&&) { ++plays; };
        env.heard = [this](const ui::ModelSounds::Env::Heard& h) { heard.push_back(h); };
        sounds = std::make_unique<ui::ModelSounds>(std::move(env), who.body->script, std::vector<uint64_t>{}, who, ground);
        for (int i = 0; i < 6000 && sounds->state() == ui::ModelSounds::State::Reading; ++i) Sleep(5);
    }
    void read(uint64_t clip, float duration) {
        sounds->follow_token(clip, 0.0f, duration, false, 1.0f);
        for (int i = 0; i < 6000 && !sounds->clip_ready_of(clip); ++i) Sleep(5);
    }
    std::vector<ui::ModelSounds::Env::Heard> play(uint64_t clip, float duration, int loops) {
        read(clip, duration);
        sounds->follow_token(0, 0.0f, 0.0f, false, 1.0f);
        heard.clear();
        const int frames = static_cast<int>(duration * static_cast<float>(loops) * 60.0f);
        for (int f = 0; f < frames; ++f) sounds->follow_token(clip, std::fmod(static_cast<float>(f) / 60.0f, duration), duration, true, 1.0f);
        return heard;
    }
    bool has(const std::string& part) const {
        return std::any_of(heard.begin(), heard.end(), [&](const auto& h) { return h.sound.find(part) != std::string::npos; });
    }
};

struct Clip {
    std::string name;
    uint64_t token = 0;
    float duration = 0.0f, move = 0.0f;
};
/// The model's own clip "<letters><gait> ... f" with a ground speed.
Clip gait(const ModelPreview& m, const std::string& name) {
    Clip best;
    for (size_t i = 0; i < m.animClips.size() && i < m.animClipTokens.size(); ++i) {
        const std::string& n = m.animClips[i].name;
        const float move = i < m.animClipMoveSpeed.size() ? m.animClipMoveSpeed[i] : 0.0f;
        const uint64_t want = m.animClipTokens[i] & 0x0FFFFFFFFFFFFFFFull;
        if (want == token("ugm" + name) || (!best.token && want == token("wgm" + name))) best = {n, m.animClipTokens[i], m.animClips[i].duration, move};
    }
    return best;
}

std::vector<std::string> bones_of(const ModelPreview& m) {
    std::vector<std::string> out;
    for (const auto& j : m.joints) out.push_back(j.name);
    return out;
}

} // namespace

CM_TEST(character_sounds, the_round_pad_is_heard_by_its_loudest_clip) {
    const std::vector<rp::MoveClip> clips = body().clips;
    rp::GroundTree tree;
    tree.places = {{"Ground Idle", 0, 0.0f, 0.0f}, {"Ground Run Forward", 1, 0.0f, 210.0f * 0.0254f}};
    rp::MovePad pad(tree, clips);
    ui::shell::MoveHearing hearing;
    ui::shell::MoveHearing::Heard h;
    const auto run = [&](float ahead) {
        pad.ask(0.0f, ahead);
        for (int i = 0; i < 90; ++i) {
            pad.step(1.0f / 60.0f);
            h = hearing.step(pad, clips, 1.0f / 60.0f);
            CHECK(h.cues.empty());
        }
    };
    run(0.0f);
    CHECK_EQ(h.clip, token("ugmidle"));
    CHECK_NEAR(h.smooth, 0.0f, 1e-4);
    run(5.0f);
    CHECK_EQ(h.clip, token("ugmrun    f"));
    CHECK_NEAR(h.duration, 0.7f, 1e-4);
    CHECK(h.speed > 0.0f);
    CHECK_NEAR(h.smooth, h.speed, 1e-3);
    run(0.0f);
    CHECK_EQ(h.clip, token("ugmidle"));
}

CM_TEST(character_sounds, the_move_panels_steps_and_landing) {
    rp::MoveRunner r(body());
    ui::shell::MoveHearing hearing;
    std::map<std::string, int> cues;
    float fall = 0.0f, smooth = 0.0f;
    std::vector<uint64_t> clips;
    const auto run = [&](float seconds) {
        for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
            r.step(1.0f / 60.0f);
            const auto h = hearing.step(r, 1.0f / 60.0f);
            for (const char* c : h.cues) ++cues[c];
            if (h.fall > 0.0f) fall = h.fall;
            smooth = h.smooth;
            if (h.clip && (clips.empty() || clips.back() != h.clip)) clips.push_back(h.clip);
        }
    };
    run(0.5f);
    CHECK(clips == std::vector<uint64_t>{token("ugmidle")});
    r.input.forward = true;
    r.input.speed = 294.0f;
    run(0.5f);
    CHECK(smooth > 0.4f && smooth < 0.6f);   // on its way to 1
    run(1.0f);
    CHECK_NEAR(smooth, 1.0f, 1e-4);
    // Each clip took over once: a blend does not go back and forth.
    CHECK(clips == (std::vector<uint64_t>{token("ugmidle"), token("ugmrun    f")}));
    CHECK(cues.empty());
    r.input.fall = 200.0f;
    r.jump();
    run(3.0f);
    CHECK(cues == (std::map<std::string, int>{{"onfall", 1}, {"onjump", 1}, {"onland", 1}}));
    CHECK(fall > 0.1f);
    const float low = fall;
    cues.clear();
    r.input.fall = 800.0f;
    r.drop();
    run(4.0f);
    CHECK(cues == (std::map<std::string, int>{{"onfall", 1}, {"onland", 1}}));
    CHECK(fall > low * 1.5f);
}

CM_TEST(character_sounds, the_switches_and_the_ground) {
    CHECK_EQ(ui::shell::sound_switches().ground, std::string("drt"));
    CHECK_EQ(ui::shell::sound_ground_labels().size(), size_t{19});
    CHECK(ui::shell::sound_ground_row("drt") >= 0 && ui::shell::sound_ground_row("nowhere") == -1);
    ui::shell::set_model_sound_ground("snw");
    ui::shell::set_model_sound_ground("nowhere");
    CHECK_EQ(ui::shell::sound_switches().ground, std::string("snw"));
    ui::shell::set_model_sound_ground("drt");
    // Off, a window's character starts nothing.
    ui::CharacterSounds c;
    c.follow({.body = ex::character_body("charr", "male")}, {}, 5, 0.0f, 1.0f, true, 1.0f, 0.0f);
    CHECK(!c.wanted() && c.note().empty());
}

// The archive says the same ten as the table: the race models of the character's Composite file, and the
// scripts of the one object of type 148.
CM_TEST(character_sounds, the_archive_names_the_same_ten) {
    Archive* a = archive();
    if (!a) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT) or no struct template");
    std::set<uint32_t> found;
    namespace cntc = castlemist::cntc;
    cntc::PackSet set;
    for (uint32_t f = castlemist::cschema::CONTENT_ROOT_FILE_ID;; ++f) {
        const uint32_t base = get_by_base_id(a->dat, f);
        if (!base || base > a->dat.mft_data_list.size()) break;
        const MftData& e = a->dat.mft_data_list[base - 1];
        auto p = cntc::parse_pack(cntc::decompress_cntc(read_entry_bytes(a->path, e), e.compression_flag != 0), base, f);
        if (!p) break;
        set.packs.push_back(std::move(*p));
    }
    set.finish();
    const std::vector<uint32_t>& refs = set.shared_file_refs();
    for (const cntc::Pack& p : set.packs)
        for (const cntc::Object& o : p.objects)
            if (o.type == 148)
                for (const auto& [field, at] : o.files)
                    if (at < refs.size()) found.insert(refs[at]);
    std::printf("  the object names %zu scripts\n", found.size());   // more rows than bodies: some have one more condition
    for (const ex::CharacterBody& b : ex::character_bodies()) CHECK(found.count(b.script) == 1);
    const auto comp = castlemist::ripper::load_composite(a->dat, nullptr);
    CHECK(comp.has_value());
    std::set<uint32_t> skeletons;
    if (comp)
        for (const auto& race : comp->races) skeletons.insert(race.skeleton_file);
    for (const ex::CharacterBody& b : ex::character_bodies()) CHECK(skeletons.count(b.model) == 1);
}

// Every body has a script that reads, and its walk and run give steps on the ground it is on.
CM_TEST(character_sounds, every_body_steps) {
    Archive* a = archive();
    if (!a) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT) or no struct template");
    for (const ex::CharacterBody& b : ex::character_bodies()) {
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(a->dat, b.model, false);
        CHECK(m != nullptr);
        if (!m) continue;
        CHECK_EQ(m->soundScript, 0u);   // the reason for the table
        std::printf("  %s %s: bones 0x%llx\n", b.race, b.sex, static_cast<unsigned long long>(ex::bones_mark(bones_of(*m))));
        CHECK_EQ(ex::bones_mark(bones_of(*m)), b.bones);
        const bool shared = b.race == std::string("asura") || b.race == std::string("charr");
        CHECK(ex::character_body_of_bones(bones_of(*m)) == (shared ? nullptr : &b));
        Listener on_dirt(a->path, {.body = &b});
        CHECK(on_dirt.sounds->state() == ui::ModelSounds::State::Ready);
        const std::string foot = on_dirt.sounds->feet().foot;
        CHECK_EQ(foot, std::string(b.race == std::string("charr") ? "pw" : "br"));
        for (const char* name : {"run    f", "walk   f"}) {
            const Clip c = gait(*m, name);
            std::printf("  %s %s: %s %.2f s, %.0f inches/s:", b.race, b.sex, c.name.c_str(), static_cast<double>(c.duration), static_cast<double>(c.move));
            CHECK(c.token != 0);
            if (!c.token) {
                std::printf(" none\n");
                continue;
            }
            const float speed = ex::sound_speed(c.move);
            on_dirt.sounds->set_speed(speed, speed);
            const auto heard = on_dirt.play(c.token, c.duration, 1);
            for (const auto& h : heard) std::printf(" %s", h.sound.c_str());
            std::printf("\n");
            CHECK(heard.size() >= 2);
            CHECK(on_dirt.has("drt"));
        }
    }
}

// The same body in plate, in cloth, and on stone; and no file twice in a row.
CM_TEST(character_sounds, clothes_and_ground_change_the_steps) {
    Archive* a = archive();
    if (!a) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT) or no struct template");
    const ex::CharacterBody& b = *ex::character_body("charr", "male");
    const std::shared_ptr<ModelPreview> m = load_model_by_fileid(a->dat, b.model, false);
    CHECK(m != nullptr);
    if (!m) return;
    const Clip c = gait(*m, "run    f");
    Listener l(a->path, {.body = &b});
    l.sounds->set_speed(1.0f, 1.0f);
    l.play(c.token, c.duration, 1);
    CHECK(l.has("drt") && !l.has("rck") && !l.has("mpmail"));
    l.sounds->set_ground("stn");
    l.play(c.token, c.duration, 1);
    std::printf("  on stone:");
    for (const auto& h : l.heard) std::printf(" %s", h.sound.c_str());
    std::printf("\n");
    CHECK(l.has("rckpwrnto") && !l.has("drt"));
    l.sounds->set_ground("drt");
    const auto many = l.play(c.token, c.duration, 30);
    std::map<std::string, uint32_t> last;   // of each sound its last file
    std::map<std::string, std::set<uint32_t>> files;
    std::map<std::string, std::set<float>> gains;
    int twice = 0;
    for (const auto& h : many) {
        const auto it = last.find(h.sound);
        if (h.sound != "pwrnmvmt" && it != last.end() && it->second == h.file) ++twice;   // that one has a single file
        last[h.sound] = h.file;
        files[h.sound].insert(h.file);
        gains[h.sound].insert(h.gain);
    }
    size_t most = 0, loud = 0;
    for (const auto& [name, f] : files) {
        std::printf("  %s: %zu files, %zu volumes\n", name.c_str(), f.size(), gains[name].size());
        most = std::max(most, f.size());
        loud = std::max(loud, gains[name].size());
    }
    CHECK_EQ(twice, 0);
    CHECK(most > 1 && loud > 5);
    CHECK_EQ(static_cast<int>(l.plays), static_cast<int>(l.sounds->played()));

    // The Perfected Envoy breastplate and leggings: the paws stay, and the armor is heard with them.
    l.sounds->set_wearer({.body = &b, .chest = 1673755, .legs = 1673864});
    for (int i = 0; i < 200 && l.sounds->feet().armor == "flesh"; ++i) Sleep(20);
    CHECK_EQ(l.sounds->feet().armor, std::string("metal"));
    CHECK_EQ(l.sounds->feet().legs, std::string("bone"));
    l.play(c.token, c.duration, 2);
    std::printf("  in plate:");
    for (const auto& h : l.heard) std::printf(" %s", h.sound.c_str());
    std::printf("\n");
    CHECK(l.has("drt") && l.has("mpmail"));
    l.sounds->set_wearer({.body = &b});
    for (int i = 0; i < 200 && l.sounds->feet().armor != "flesh"; ++i) Sleep(20);

    // Landing: a long fall is more than a hop.
    l.sounds->follow_mix(c.token, 0.0f, c.duration, 0.0f);
    Sleep(1500);
    const auto land = [&](float seconds) {
        l.heard.clear();
        l.sounds->cue("onland", {{"falltime", "", seconds}});
        for (int i = 0; i < 90; ++i) l.sounds->follow_mix(0, 0.0f, 0.0f, 1.0f / 60.0f);
        std::printf("  landing after %.1f s:", static_cast<double>(seconds));
        for (const auto& h : l.heard) std::printf(" %s", h.sound.c_str());
        std::printf("\n");
        return l.heard.size();
    };
    const size_t hop = land(0.2f), high = land(1.6f);
    CHECK(high > 0 && high >= hop);
}

// A dressed human is a model of its own: it names no script and has a human's bones.
CM_TEST(character_sounds, a_model_with_a_humans_bones_has_its_sounds) {
    Archive* a = archive();
    if (!a) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT) or no struct template");
    for (const auto& [file, race] : {std::pair{16010u, "human"}, std::pair{1673755u, ""}}) {
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(a->dat, file, false);
        CHECK(m != nullptr);
        if (!m) continue;
        CHECK_EQ(m->soundScript, 0u);
        const ex::CharacterBody* b = ex::character_body_of_bones(bones_of(*m));
        CHECK_EQ(std::string(b ? b->race : ""), std::string(race));
        CHECK_EQ(std::string(b ? b->sex : ""), std::string(b ? "female" : ""));
    }
}
