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
#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_player.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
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
    // and "Looping" for "sails"; both store 0, so the name of 0 stays a guess.
    CHECK_EQ(fabric.loopMode, 0);
    CHECK_EQ(sails.loopMode, 0);
    CHECK(ex::script_loop_mode(sails.loopMode).guess);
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
