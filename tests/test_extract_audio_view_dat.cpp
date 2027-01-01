/// @file
/// @brief Real-data checks for the audio viewers' reading side
///        (castlemist/extract/audio_view.h): the game's voice bank index and a sound
///        script, against what was read by hand from the archive (2026-12-18).
///
/// Skips without GW2_TEST_DAT, and the script check without a struct template
/// (GW2_TEST_TEMPLATE). The fixtures are fileIds, which survive patches; the exact
/// counts are those of the archive revision of 2026-12-16 (kMeasuredRevision), or of
/// the sound script scan of 2026-12-22 (kScanRevision), and another archive only has
/// to read.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/sound_code.h"
#include "castlemist/extract/sound_mixes.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

constexpr const char* kMeasuredRevision =
    "cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868";

/// The archive the sound script scan of 2026-12-22 read (docs/research/gw2-sound-scripts.md).
constexpr const char* kScanRevision =
    "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";

constexpr uint32_t kBankIndex = 184691;   // ABIX, the game's one bank index (baseId 520920)
constexpr uint32_t kBank = 1548614;      // ABNK, the bank of a reference picture (2026-12-21)
constexpr uint32_t kScript = 13359;       // AMSP v33, a creature's script (baseId 20394)
constexpr uint32_t kSailScript = 84846;   // AMSP v33, the "sails" / "fabric" script of ArenaNet's tool pictures
constexpr uint32_t kStepScript = 3018267;  // AMSP v33, a creature with its own steps by ground
constexpr uint32_t kSharedScript = 13820; // AMSP, the "rootanims" of kVoiceScript
constexpr uint32_t kSharingModel = 24625; // MODL (baseId 37902): own script 24622, which shares 24566
constexpr uint32_t kHitScript = 333638;    // AMSP, a hit table: ground, "hd", size ("mudhdmd"), no steps
constexpr uint32_t kVoiceScript = 29155;  // AMSP v33, a creature whose voice sounds sit on its mouth

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

/// Whether the archive is the one the exact counts were measured on; says so when not.
bool measured(Gw2Dat& dat) {
    const std::string revision = castlemist::db::archive_identity_of(dat).to_string();
    if (revision == kMeasuredRevision) return true;
    std::fprintf(stderr, "  (archive %s is not the measured one: the exact counts are not checked)\n", revision.c_str());
    return false;
}

/// As measured(), for the checks made on the archive of the 2026-12-22 scan.
bool scanned(Gw2Dat& dat) {
    const std::string revision = castlemist::db::archive_identity_of(dat).to_string();
    if (revision == kScanRevision) return true;
    std::fprintf(stderr, "  (archive %s is not the scanned one: the exact values are not checked)\n", revision.c_str());
    return false;
}

} // namespace

// The index names a bank file per language and bank number. Only the English files are
// in this archive (the others are fetched by the client for another language).
CM_TEST(audio_view_dat, the_game_bank_index_reads_with_its_languages) {
    Gw2Dat& dat = shared_dat();
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kBankIndex, "ABIX"));
    const ex::BankIndexView v = ex::read_bank_index(bytes.data(), bytes.size());
    CHECK(v.ok);
    CHECK_FALSE(v.languages.empty());
    if (!v.ok || v.languages.empty()) return;
    CHECK_EQ(v.languages[0].name, std::string("English"));
    CHECK(v.languages[0].filled > 0);
    // Every English bank file the index names is in the archive.
    uint32_t missing = 0;
    for (uint32_t file : v.languages[0].banks)
        if (file && !get_by_base_id(dat, file)) ++missing;
    CHECK_EQ(missing, 0u);
    // A bank reads as a bank.
    for (uint32_t file : v.languages[0].banks) {
        if (!file) continue;
        const std::vector<uint8_t> bank = gw2::row_bytes(dat, get_by_base_id(dat, file) - 1);
        const ex::BankView b = ex::read_bank(bank.data(), bank.size());
        CHECK(b.ok);
        CHECK_FALSE(b.sounds.empty());
        break;
    }
    if (!measured(dat)) return;
    CHECK_EQ(v.languages.size(), size_t(8));
    CHECK_EQ(v.used.size(), size_t(38130));
    CHECK_EQ(v.bankSlots, 49317u);
    if (v.languages.size() == 8) {
        CHECK_EQ(v.languages[0].filled, 37672u);
        CHECK_EQ(v.languages[2].name, std::string("French"));
        CHECK_EQ(v.languages[2].filled, 36816u);
        CHECK_EQ(v.languages[3].filled, 36559u);
        CHECK_EQ(v.languages[5].name, std::string("Chinese"));
        CHECK_EQ(v.languages[5].filled, 35903u);
        CHECK_EQ(v.languages[1].filled, 0u);
        CHECK_EQ(v.languages[4].filled, 0u);
    }
}

// The bank the rustbrowser screenshot shows (its ID 490176, file 1548614): ten MP3
// sounds, voices 236770 to 236779, with these lengths and sizes. The table's length is
// the bank's own figure, so the first two are also decoded and timed.
CM_TEST(audio_view_dat, a_soundbank_lists_every_sound_with_its_length_and_size) {
    Gw2Dat& dat = shared_dat();
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kBank, "ABNK"));
    const ex::BankView b = ex::read_bank(bytes.data(), bytes.size());
    CHECK(b.ok);
    CHECK_EQ(b.sounds.size(), size_t(10));
    CHECK_EQ(b.playable, 10u);
    CHECK_EQ(b.encrypted, 0u);
    if (!b.ok || b.sounds.size() != 10) return;
    const float seconds[10] = {53.37f, 67.14f, 5.17f, 7.83f, 6.07f, 6.04f, 7.71f, 6.21f, 3.71f, 6.71f};
    const double kib[10] = {441, 538, 45.8, 61.5, 48.5, 51.5, 58.1, 51.9, 31.8, 56.0};
    for (size_t i = 0; i < 10; ++i) {
        const ex::BankSound& s = b.sounds[i];
        CHECK_EQ(s.slot, uint32_t(i));
        CHECK_EQ(s.voiceId, uint32_t(236770 + i));
        CHECK_EQ(s.codec, std::string("MP3"));
        CHECK(s.state == ex::BankSoundState::Playable);
        CHECK(std::fabs(s.length - seconds[i]) < 0.006f);
        CHECK(std::fabs(double(s.size) / 1024.0 - kib[i]) < (kib[i] >= 100 ? 0.51 : 0.051));
        CHECK(s.offset <= bytes.size() && s.size <= bytes.size() - s.offset);
        if (i >= 2 || s.offset > bytes.size() || s.size > bytes.size() - s.offset) continue;
        castlemist::snd::Pcm pcm;
        CHECK(castlemist::snd::decode(bytes.data() + s.offset, s.size, pcm));
        // An MP3 decodes whole frames, so it runs a little past the stored length.
        CHECK(std::fabs(pcm.seconds() - s.length) < 0.15);
        std::printf("    voice %u: bank says %.2f s, decodes to %.2f s, %zu bytes\n", s.voiceId, s.length, pcm.seconds(),
                    s.size);
    }
}

// The script the rustbrowser screenshot shows: 31 sounds, 79 triggers, 33 handlers,
// 2 script references, 9 properties.
CM_TEST(audio_view_dat, a_sound_script_lists_what_it_holds) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kScript, "AMSP"));
    const ex::SoundScriptView v = ex::read_sound_script(bytes, *castlemist::tpl::get());
    CHECK(v.ok);
    if (!v.ok) return;
    CHECK_EQ(v.version, 33);
    CHECK_FALSE(v.sounds.empty());
    // Every sound has a name that prints as one, and its files are in the archive.
    for (const ex::ScriptSound& s : v.sounds) {
        CHECK(ex::script_token_is_name(s.name));
        for (const ex::ScriptFile& f : s.files) CHECK(get_by_base_id(dat, f.fileId) != 0);
    }
    if (!measured(dat)) return;
    CHECK_EQ(v.sounds.size(), size_t(31));
    CHECK_EQ(v.triggers.size(), size_t(79));
    CHECK_EQ(v.handlers.size(), size_t(33));
    CHECK_EQ(v.references.size(), size_t(2));
    CHECK_EQ(v.properties.size(), size_t(9));
    if (v.references.size() == 2) {
        CHECK_EQ(v.references[0].label, std::string("subcombat"));
        CHECK_EQ(v.references[0].fileId, 9235u);
        CHECK_EQ(v.references[1].label, std::string("subfootstep"));
        CHECK_EQ(v.references[1].fileId, 13211u);
    }
    // A sound file of the script plays.
    bool played = false;
    for (const ex::ScriptSound& s : v.sounds) {
        for (const ex::ScriptFile& f : s.files) {
            const std::vector<uint8_t> file = gw2::row_bytes(dat, get_by_base_id(dat, f.fileId) - 1);
            const ex::SoundFileInfo info = ex::read_sound_file(file.data(), file.size());
            if (info.playable) played = true;
            break;
        }
        if (played) break;
    }
    CHECK(played);
}

// The script of the audio tool's screenshots: what the
// tool shows for "fabric" is what the reader finds, which is what proves the enum names.
CM_TEST(audio_view_dat, the_sail_script_reads_as_the_tool_shows_it) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kSailScript, "AMSP"));
    const ex::SoundScriptView v = ex::read_sound_script(bytes, *castlemist::tpl::get());
    CHECK(v.ok);
    if (!v.ok || !scanned(dat)) return;
    CHECK_EQ(v.sounds.size(), size_t(2));
    if (v.sounds.size() != 2) return;
    const ex::ScriptSound& sails = v.sounds[0];
    const ex::ScriptSound& fabric = v.sounds[1];
    CHECK_EQ(sails.label, std::string("sails"));
    CHECK_EQ(fabric.label, std::string("fabric"));
    CHECK_EQ(fabric.boneLabel, std::string("ropes"));
    CHECK_EQ(sails.boneLabel, std::string("ropes"));
    CHECK_EQ(fabric.files.size(), size_t(10));
    // "World Relative", "Normal Priority", one channel. The tool says "No Looping" here
    // and "Looping" for "sails"; both store 0. The game does not loop a 0.
    CHECK_EQ(fabric.loopMode, 0);
    CHECK_EQ(sails.loopMode, 0);
    CHECK_EQ(ex::script_loop_mode(sails.loopMode).text, std::string("No looping"));
    CHECK_EQ(fabric.positionMode, 0);
    CHECK_EQ(fabric.channelPriority, 2);
    CHECK_EQ(fabric.channelMax, 1u);
    CHECK_FALSE(ex::script_position_mode(fabric.positionMode).guess);
    CHECK_FALSE(ex::script_channel_priority(fabric.channelPriority).guess);
    // Pitch "Randomized" 0.60 .. 0.75; volume 0.4467 .. 0.7079.
    CHECK_EQ(fabric.pitch.type, 1);
    CHECK(std::fabs(fabric.pitch.lo - 0.60f) < 1e-4f);
    CHECK(std::fabs(fabric.pitch.hi - 0.75f) < 1e-4f);
    CHECK(std::fabs(fabric.volume.lo - 0.4467f) < 1e-4f);
    CHECK(std::fabs(fabric.volume.hi - 0.7079f) < 1e-4f);
    // Repeats every 5 .. 12 seconds, Bias 2; fades 0.1 in, 0.5 out.
    CHECK(std::fabs(fabric.repeatTime.lo - 5.0f) < 1e-4f);
    CHECK(std::fabs(fabric.repeatTime.hi - 12.0f) < 1e-4f);
    CHECK_EQ(fabric.repeatTime.bias, 2);
    CHECK(std::fabs(fabric.fadeIn - 0.1f) < 1e-4f);
    CHECK(std::fabs(fabric.fadeOut - 0.5f) < 1e-4f);
    // The volume falls off over "Target Distance", scale 125, three points.
    const ex::ScriptCurve* volumeA = nullptr;
    for (const ex::ScriptCurve& c : fabric.curves)
        if (c.name == "volumeA") volumeA = &c;
    CHECK(volumeA != nullptr);
    if (volumeA) {
        CHECK_EQ(volumeA->param.type, 2);
        CHECK_EQ(volumeA->param.env.inputType, 1);
        CHECK(std::fabs(volumeA->param.env.inputScale - 125.0f) < 1e-3f);
        CHECK_EQ(volumeA->param.env.points.size(), size_t(3));
    }
    // "sails" differs by its low pass (0.33).
    const ex::ScriptCurve* low = nullptr;
    for (const ex::ScriptCurve& c : sails.curves)
        if (c.name == "lowPass") low = &c;
    CHECK(low != nullptr);
    if (low) CHECK(std::fabs(low->param.value - 0.33f) < 1e-4f);
}

// A creature's voice: the sounds that sit on its mouth say so.
CM_TEST(audio_view_dat, a_voice_script_names_the_mouth) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kVoiceScript, "AMSP"));
    const ex::SoundScriptView v = ex::read_sound_script(bytes, *castlemist::tpl::get());
    CHECK(v.ok);
    if (!v.ok) return;
    size_t mouth = 0;
    for (const ex::ScriptSound& s : v.sounds) {
        if (s.bone) CHECK_FALSE(s.boneLabel.empty());
        if (s.boneLabel == "mouth") ++mouth;
    }
    CHECK(mouth > 0);
    if (!scanned(dat)) return;
    CHECK_EQ(v.sounds.size(), size_t(142));
    const ex::ScriptSound* burp = nullptr;
    for (const ex::ScriptSound& s : v.sounds)
        if (s.label == "burp" && !burp) burp = &s;
    CHECK(burp != nullptr);
    if (burp) {
        CHECK_EQ(burp->boneLabel, std::string("mouth"));
        CHECK_EQ(burp->files.size(), size_t(20));
    }
}

// The shared script of a creature: its script names it, and it is a script with sounds.
CM_TEST(audio_view_dat, a_script_names_the_script_it_shares) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const auto read = [&](uint32_t file) {
        return ex::read_sound_script(gw2::row_bytes(dat, FIXTURE_ROW(dat, file, "AMSP")), *castlemist::tpl::get());
    };
    const std::vector<ex::ScriptReference> refs = ex::script_shared_refs(read(kVoiceScript));
    CHECK_EQ(refs.size(), size_t(1));
    if (refs.size() != 1) return;
    CHECK_EQ(refs[0].label, std::string("rootanims"));
    CHECK_EQ(refs[0].fileId, kSharedScript);
    const ex::SoundScriptView sh = read(kSharedScript);
    CHECK(sh.ok);
    if (scanned(dat)) CHECK_EQ(sh.sounds.size(), size_t(155));
    // The sail script's one reference is no shared script.
    CHECK(ex::script_shared_refs(read(kSailScript)).empty());
}

// A model's preview carries its own sounds first, then the shared script's.
CM_TEST(audio_view_dat, a_model_lists_its_own_and_its_shared_sounds) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const ExtractedEntry e = extract_entry(dat, FIXTURE_ROW(dat, kSharingModel, "MODL"));
    CHECK(e.model != nullptr);
    if (!e.model || !scanned(dat)) return;
    CHECK_EQ(e.model->soundGroups.size(), size_t(2));
    if (e.model->soundGroups.size() != 2) return;
    CHECK_EQ(e.model->soundGroups[0].fileId, 24622u);
    CHECK_EQ(e.model->soundGroups[0].sounds.size(), size_t(12));
    CHECK_EQ(e.model->soundGroups[1].name, std::string("rootanims"));
    CHECK_EQ(e.model->soundGroups[1].fileId, 24566u);
    CHECK_EQ(e.model->soundGroups[1].sounds.size(), size_t(13));
}

// A hit table's names start like the shared script's steps: none of them is one.
CM_TEST(audio_view_dat, a_hit_table_gives_no_steps) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kHitScript, "AMSP"));
    const ex::SoundScriptView v = ex::read_sound_script(bytes, *castlemist::tpl::get());
    CHECK(v.ok);
    CHECK(v.sounds.size() > 0);
    CHECK(v.footsteps.empty());
}

// A creature with its own step sounds: 13 grounds, two sizes, and the terrain table of
// its dispatcher handlers.
CM_TEST(audio_view_dat, a_creature_script_gives_its_steps_by_ground) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kStepScript, "AMSP"));
    const ex::SoundScriptView v = ex::read_sound_script(bytes, *castlemist::tpl::get());
    CHECK(v.ok);
    if (!v.ok) return;
    const ex::ScriptFootsteps& f = v.footsteps;
    CHECK_FALSE(f.empty());
    for (const ex::ScriptStep& st : f.steps) {
        CHECK(st.sound >= 0 && static_cast<size_t>(st.sound) < v.sounds.size());
        CHECK_FALSE(st.ground.empty());
    }
    if (!scanned(dat)) return;
    CHECK_EQ(f.grounds.size(), size_t(13));
    CHECK_EQ(f.steps.size(), size_t(56));   // 13 grounds x 2 sizes x l / n, and "lfootlgwad01" and its three
    CHECK_EQ(f.sizes.size(), size_t(2));
    CHECK_EQ(f.footType, std::string("pw"));
    CHECK_EQ(f.sizeType, std::string("l"));
    CHECK_EQ(f.armorType, std::string("leather"));
    // The terrain table: the map's words for sand, grass and coins.
    auto ground_of = [&](const char* terrain) {
        for (const ex::ScriptTerrain& t : f.terrain)
            if (t.terrain == terrain) return t.ground;
        return std::string("(none)");
    };
    CHECK_EQ(ground_of("sand01"), std::string("snd"));
    CHECK_EQ(ground_of("grass01"), std::string("grs"));
    CHECK_EQ(ground_of("coin01"), std::string("con"));
    CHECK_EQ(ground_of(""), std::string("drt"));
    // The handler of a ground plays the two sounds it joins from "l" / "n" and its name.
    for (const ex::ScriptHandler& h : v.handlers) {
        if (h.label != "footlgsnd") continue;
        CHECK_EQ(h.sounds.size(), size_t(2));
        for (int s : h.sounds) CHECK(v.sounds[static_cast<size_t>(s)].label.find("footlgsnd") == 1);
    }
    const int step = ex::script_step_for(f, "snd");
    CHECK(step >= 0);
    if (step >= 0) CHECK_EQ(v.sounds[static_cast<size_t>(f.steps[static_cast<size_t>(step)].sound)].label, std::string("lfootlgsnd"));
}

// ------------------------------------------------------- the handlers' code --

namespace {

/// The sounds the first reading of the code found, by two fixed byte patterns: a word that is
/// pushed, and two words pushed and joined at once.
std::vector<int> sounds_by_pattern(const std::vector<uint8_t>& c, const std::map<uint64_t, int>& sounds) {
    std::vector<int> out;
    const auto word = [&](size_t at) {
        uint64_t t = 0;
        for (int b = 0; b < 8; ++b) t |= uint64_t(c[at + b]) << (8 * b);
        return t;
    };
    const auto pushes = [&](size_t at) { return at + 10 <= c.size() && c[at] == 0x04 && c[at + 1] == 0x02; };
    const auto found = [&](uint64_t t) {
        if (const auto it = sounds.find(t); it != sounds.end()) out.push_back(it->second);
    };
    for (size_t p = 0; p < c.size(); ++p) {
        if (!pushes(p)) continue;
        found(word(p + 2));
        if (!pushes(p + 10) || p + 21 > c.size() || c[p + 20] != 0x06) continue;
        const uint64_t a = word(p + 2), b = word(p + 12);
        const std::string joined = ex::script_token_label(a) + ex::script_token_label(b);
        if (a && b && joined.size() <= 12 && joined.find_first_not_of("abcdefghijklmnopqrstuvwxyz") == std::string::npos)
            found(castlemist::model::tokenizeBoneName(joined));
    }
    return out;
}

} // namespace

// Every handler of a part of the archive with many scripts: its code decodes from the first byte
// to the last, reads as lines, names at least the sounds the two byte patterns found, and runs
// to an end.
CM_TEST(audio_view_dat, the_handlers_code_decodes_and_runs) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    size_t scripts = 0, handlers = 0, plays = 0, before = 0, after = 0, odd = 0;
    for (uint32_t row = 793000; row < 797000 && row < dat.mft_data_list.size(); ++row) {
        std::vector<uint8_t> bytes;
        try {
            bytes = gw2::row_bytes(dat, row);
        } catch (const std::exception&) {
            continue;
        }
        if (bytes.size() < 12 || std::string(bytes.begin() + 8, bytes.begin() + 12) != "AMSP") continue;
        const ex::SoundScriptView v = ex::read_sound_script(bytes, *castlemist::tpl::get());
        if (!v.ok) continue;
        ++scripts;
        std::map<uint64_t, int> names;
        for (size_t i = 0; i < v.sounds.size(); ++i)
            if (v.sounds[i].name) names.emplace(v.sounds[i].name, int(i));
        const ex::SoundRunSet set = ex::sound_run_set(v);
        for (size_t i = 0; i < v.handlers.size(); ++i) {
            const ex::ScriptHandler& h = v.handlers[i];
            ++handlers;
            const ex::SoundCode code = ex::decode_sound_code(h.code);
            CHECK(code.ok);
            odd += !ex::sound_code_text(code).structured;
            const std::vector<int> old = sounds_by_pattern(h.code, names);
            for (int s : old) CHECK(std::find(h.sounds.begin(), h.sounds.end(), s) != h.sounds.end());
            before += std::set<int>(old.begin(), old.end()).size();
            after += h.sounds.size();
            const ex::SoundRunResult r = ex::run_sound_handler(set, int(i));
            CHECK(r.found);
            for (const ex::SoundRunPlay& p : r.plays) CHECK(p.sound >= 0 && size_t(p.sound) < v.sounds.size());
            plays += !r.plays.empty();
        }
    }
    std::printf("    %zu scripts, %zu handlers: %zu links by the patterns, %zu now; %zu play a sound; %zu with a jump in the text\n",
                scripts, handlers, before, after, plays, odd);
    CHECK(scripts > 0 && handlers > 0);
    CHECK(after >= before);
}

// The shared footstep script: its handler "hwalkheel" picks the step by the ground and the foot.
CM_TEST(audio_view_dat, the_footstep_script_picks_the_step_of_a_ground) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const ex::SoundScriptView v = ex::read_sound_script(gw2::row_bytes(dat, FIXTURE_ROW(dat, 13211, "AMSP")), *castlemist::tpl::get());
    CHECK(v.ok);
    const ex::SoundRunSet set = ex::sound_run_set(v);
    const auto step = [&](const char* ground, const char* foot) {
        ex::SoundRunOptions o;
        o.properties = {{"chartype", "localplayer", 0.0f}, {"terraintype", ground, 0.0f}, {"foottype", foot, 0.0f}, {"race", "human", 0.0f}};
        const ex::SoundRunResult r = ex::run_sound_cue(set, std::string("hwalkheel"), o);
        CHECK_EQ(r.error, std::string());
        return r.plays.empty() ? std::string() : ex::script_token_label(r.plays.front().name);
    };
    CHECK_EQ(step("drt", "sf"), std::string("drtsfwkhl"));
    CHECK_EQ(step("snd", "hd"), std::string("sndhdwkhl"));
    CHECK_EQ(step("sand01", "hd"), std::string("sndhdwkhl"));   // the map's own word for sand
    CHECK_EQ(step("stone01", "hd"), std::string("rckhdwkhl"));
    int handler = -1;
    for (size_t i = 0; i < v.handlers.size(); ++i)
        if (v.handlers[i].label == "hwalkheel") handler = int(i);
    const std::vector<ex::SoundChoice> c = ex::sound_choices(set, handler);
    CHECK_FALSE(c.empty());
    if (!c.empty()) {
        CHECK_EQ(c[0].label, std::string("Ground"));
        CHECK(c[0].values.size() >= 8);
    }
}

// The mixes of the settings script, and the scripts of docs/research/gw2-engine-sound.md that turn others down.
CM_TEST(audio_view_dat, the_games_mixes_and_who_makes_others_quieter) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const auto tpl = castlemist::tpl::get_or_auto_load();
    const auto read = [&](uint32_t id) {
        const uint32_t base = get_by_base_id(dat, id);
        return base ? read_entry(dat.file_info.file_path, dat.mft_data_list[base - 1], SIZE_MAX) : std::vector<uint8_t>();
    };
    const auto token = [](const char* word) { return castlemist::model::tokenizeBoneName(word); };
    const auto db = [](float v) { return 20 * std::log10(v); };
    const ex::SoundScriptView settings = ex::read_sound_script(read(184774), *tpl);
    CHECK(settings.mixes != nullptr);
    if (!settings.mixes) return;
    const ex::SoundMixes& m = *settings.mixes;
    CHECK(m.mixes.size() >= 70);
    CHECK_EQ(std::count_if(m.mixes.begin(), m.mixes.end(), [](const ex::SoundMix& x) { return x.game; }), 12);
    CHECK_EQ(m.mixes.front().label, std::string("default"));
    CHECK_NEAR(db(m.of("default", token("propmed")).volume), -3, 0.05);
    CHECK_NEAR(db(m.of("underwtr", token("propmed")).volume), -5, 0.05);
    CHECK_NEAR(m.of("underwtr", token("propmed")).low, 0.6, 1e-4);
    CHECK_NEAR(db(m.of("underwtr", token("ambient")).volume), -6, 0.05);
    CHECK_EQ(m.of("underwtr", token("ambient")).low, 0.0f);
    CHECK_NEAR(db(m.of("underwtr", token("music")).volume), -7, 0.05);   // the same as always
    CHECK_EQ(m.of("plyrdowned", token("music")).volume, 0.0f);

    const auto row = [&](uint32_t id, const char* kind) {
        const ex::SoundDucks d = ex::sound_ducks(ex::read_sound_script(read(id), *tpl));
        std::printf("  %u: %zu rows\n", id, d.rows.size());
        CHECK(d.any);
        for (const ex::SoundDuck& x : d.rows)
            if (!*kind || x.kind == token(kind)) {
                std::printf("    %s: %g dB up to %g m, %g dB from %g m, in %g s, out %g s\n", ex::script_token_label(x.kind).c_str(), x.near_db, x.near_m, x.far_db, x.far_m, x.in, x.out);
                return x;
            }
        CHECK(false);
        return ex::SoundDuck{};
    };
    const ex::SoundDuck voice = row(184692, "music");      // a spoken story line
    CHECK(voice.near_db == -3 && voice.near_m == 15 && voice.far_m == 25 && voice.in == 0.25f && voice.out == 1);
    const ex::SoundDuck boss = row(2270958, "music");
    CHECK(boss.near_db == -3 && boss.near_m == 150 && boss.far_m == 350);
    CHECK_EQ(row(2270958, "ambient").near_db, -8.0f);
    CHECK(row(565022, "").near_db < 0);
}
