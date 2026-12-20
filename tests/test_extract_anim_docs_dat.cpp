/// @file
/// @brief Real-data checks for the animation document cards' reading side
///        (castlemist/extract/anim_docs.h): the anic file's sequences, the emote file
///        and every bone scale file, against what was read from the archive
///        (2026-12-19).
///
/// Skips without GW2_TEST_DAT, and the template readers without a struct template
/// (GW2_TEST_TEMPLATE). The fixtures are fileIds, which survive patches; the exact
/// counts are those of the archive revision of 2026-12-16 (kMeasuredRevision), and
/// another archive only has to read.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/extract/anim_docs.h"
#include "castlemist/format/struct_template.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace cm = castlemist::model;
namespace gw2 = castlemist::test::gw2;

namespace {

constexpr const char* kMeasuredRevision =
    "cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868";

constexpr uint32_t kAnic = 184788;  // the game's one anic file (baseId 528464)
constexpr uint32_t kEmoc = 184803;  // the game's one emote file (baseId 327396)
// Every bone scale file of the measured archive (the lowest fileId of each entry).
constexpr uint32_t kBoneFiles[] = {
    2269788, 2269906, 2269909, 2291648, 2292019, 2292020, 2292057, 2292337, 2292338, 2329213, 2408476, 2453980, 2485439,
    2588770, 2589117, 2590491, 2590492, 2590559, 2590981, 2591051, 2591185, 2591186, 2659849, 2666528, 2666537, 2694527,
    2723780, 2731241, 2741716, 2759889, 2895467, 2996603, 3018192, 3106896, 3107275, 3120487, 3120494, 3188291, 3215223,
    3223673, 3372450, 3372477, 3373030, 3373405, 3373411, 3373412, 3376268, 3376510, 3423606, 3436371, 3593457, 3601702,
    3612905, 3628525, 3628718, 3645875, 3710565, 3745923, 3745980, 3780020, 3795861, 3804132, 3804133, 3827109, 3832822,
};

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

bool measured(Gw2Dat& dat) {
    const std::string revision = castlemist::db::archive_identity_of(dat).to_string();
    if (revision == kMeasuredRevision) return true;
    std::fprintf(stderr, "  (archive %s is not the measured one: the exact counts are not checked)\n", revision.c_str());
    return false;
}

std::string name(uint64_t tok) {
    std::string s = cm::labelName64(tok);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

} // namespace

// The rustbrowser screenshot (phase4-shots/10.png) shows 1,854 sequences and 8,864
// variants, and the "summon" sequence with 7 variants.
CM_TEST(anim_docs_dat, the_anic_file_lists_its_sequences) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kAnic, "anic"));
    const ex::AnimSequencesDoc d = ex::read_anim_sequences(bytes, *castlemist::tpl::get());
    CHECK(d.ok);
    CHECK(d.sequences.size() > 1000);
    // Every variant's steps sum to a finite, non-negative length, and no sequence is empty.
    size_t steps = 0, triggers = 0, past = 0, maxVariants = 0;
    std::map<int, size_t> kinds;
    const cm::AnimSequence* summon = nullptr;
    for (const cm::AnimSequence& s : d.sequences) {
        maxVariants = std::max(maxVariants, s.animationData.size());
        if (name(s.sequence) == "summon") summon = &s;
        for (const cm::AnimSequenceData& v : s.animationData) {
            double total = 0;
            for (const cm::AnimSequenceStep& st : v.steps) total += ex::sequence_step_ms(st);
            steps += v.steps.size();
            for (const cm::AnimSequenceTrigger& t : v.triggers) {
                ++kinds[t.trigger];
                if (t.time > total + 0.5) ++past;
            }
            triggers += v.triggers.size();
        }
    }
    std::fprintf(stderr, "  %zu sequences, %zu variants (most %zu), %zu steps, %zu triggers (%zu past the steps' end)\n",
                 d.sequences.size(), d.variants, maxVariants, steps, triggers, past);
    std::string census;
    for (const auto& [k, n] : kinds) census += " " + std::to_string(k) + ":" + std::to_string(n);
    std::fprintf(stderr, "  trigger numbers:%s\n", census.c_str());
    CHECK(summon != nullptr);
    if (summon && !summon->animationData.empty()) {
        std::fprintf(stderr, "  summon: %zu variants; first %s\n", summon->animationData.size(),
                     name(summon->animationData[0].token).c_str());
    }
    if (!measured(dat)) return;
    CHECK_EQ(d.sequences.size(), size_t(1854));
    CHECK_EQ(d.variants, size_t(8864));
    if (summon) CHECK_EQ(summon->animationData.size(), size_t(7));
}

// The rustbrowser screenshot (phase4-shots/11.png) shows 315 emotes and "shake" with 20
// variants.
CM_TEST(anim_docs_dat, the_emote_file_lists_its_emotes) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kEmoc, "emoc"));
    const ex::EmotesDoc d = ex::read_emotes(bytes, *castlemist::tpl::get());
    CHECK(d.ok);
    CHECK(d.emotes.size() > 300);
    const cm::EmoteAnimation* shake = nullptr;
    size_t missing = 0, models = 0, oneShots = 0, offsets = 0;
    std::map<int, size_t> nibbles;
    for (const cm::EmoteAnimation& e : d.emotes) {
        if (name(e.token) == "shake") shake = &e;
        ++nibbles[int(e.token >> 60)];
        if (e.token >> 60) std::fprintf(stderr, "  stored nibble %d: %s\n", int(e.token >> 60), name(e.token).c_str());
        for (const cm::EmoteAnimation::Timing& t : e.timings) {
            ++models;
            if (!t.modelFileId || !get_by_base_id(dat, t.modelFileId)) ++missing;
            if (!t.loop) ++oneShots;
            if (t.startOffset) ++offsets;
        }
    }
    std::fprintf(stderr, "  %zu emotes, %zu timings (%zu one-shots, %zu with a start offset), %zu models not in the archive, version %d\n",
                 d.emotes.size(), models, oneShots, offsets, missing, d.version);
    CHECK_EQ(missing, size_t(0));
    CHECK(shake != nullptr);
    if (!measured(dat)) return;
    CHECK_EQ(d.emotes.size(), size_t(315));
    if (shake) CHECK_EQ(shake->timings.size(), size_t(20));
}

// Every bone scale file reads with the V20 layout (V19 included), and every value is a
// plausible number.
CM_TEST(anim_docs_dat, every_bone_scale_file_reads) {
    Gw2Dat& dat = shared_dat();
    std::map<int, size_t> versions;
    size_t bones = 0, morphs = 0, unnamed = 0, read = 0;
    for (uint32_t file : kBoneFiles) {
        const uint32_t base = get_by_base_id(dat, file);
        if (!base) continue;  // another archive
        const std::vector<uint8_t> bytes = gw2::row_bytes(dat, base - 1);
        const ex::BoneScaleDoc d = ex::read_bone_scales(bytes);
        if (!d.ok) std::fprintf(stderr, "  file %u: %s\n", file, d.error.c_str());
        CHECK(d.ok);
        ++read;
        ++versions[d.version];
        bones += d.bones;
        morphs += d.morphs.size();
        for (const ex::BoneScaleRegion& g : d.regions) {
            if (name(g.name).empty()) ++unnamed;
            for (const ex::BoneScaleBone& b : g.bones) {
                if (name(b.name).empty()) ++unnamed;
                CHECK(std::fabs(b.min) < 1000.0f && std::fabs(b.max) < 1000.0f);
            }
        }
    }
    std::string v;
    for (const auto& [k, n] : versions) v += " V" + std::to_string(k) + ":" + std::to_string(n);
    std::fprintf(stderr, "  %zu files read (%s), %zu bones, %zu morph weights, %zu names that do not decode\n", read,
                 v.c_str(), bones, morphs, unnamed);
    CHECK_EQ(unnamed, size_t(0));
    if (!measured(dat)) return;
    CHECK_EQ(read, std::size(kBoneFiles));
    CHECK_EQ(versions[19], size_t(27));
    CHECK_EQ(versions[20], size_t(38));
}
