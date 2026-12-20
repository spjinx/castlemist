/// @file
/// @brief Real-data checks for the audio viewers' reading side
///        (castlemist/extract/audio_view.h): the game's voice bank index and a sound
///        script, against what was read by hand from the archive (2026-12-18).
///
/// Skips without GW2_TEST_DAT, and the script check without a struct template
/// (GW2_TEST_TEMPLATE). The fixtures are fileIds, which survive patches; the exact
/// counts are those of the archive revision of 2026-12-16 (kMeasuredRevision), and
/// another archive only has to read.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/format/struct_template.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

constexpr const char* kMeasuredRevision =
    "cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868";

constexpr uint32_t kBankIndex = 184691;   // ABIX, the game's one bank index (baseId 520920)
constexpr uint32_t kScript = 13359;       // AMSP v33, a creature's script (baseId 20394)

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
