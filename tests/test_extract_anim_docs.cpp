/// @file
/// @brief The animation documents the shell shows as cards
///        (castlemist/extract/anim_docs.h): anic sequences, emotes and bone scales.
///
/// Every fixture is hand-built (anim_view_fixture.h, anim_docs_fixture.h).

#include "test_framework.h"

#include "anim_docs_fixture.h"

#include "castlemist/extract/anim_docs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace anim_docs_fixture;

CM_TEST(extract_anim_docs, sequences_read_every_variant) {
    const ex::AnimSequencesDoc d = ex::read_anim_sequences(anic_file(), animTemplate());
    CHECK(d.ok);
    CHECK(d.error.empty());
    CHECK_EQ(d.sequences.size(), size_t(1));
    CHECK_EQ(d.variants, size_t(2));
    if (d.sequences.size() != 1 || d.sequences[0].animationData.size() != 2) return;
    const cm::AnimSequenceData& v = d.sequences[0].animationData[0];
    CHECK_EQ(d.sequences[0].sequence, tok("bow"));
    CHECK_EQ(v.steps.size(), size_t(2));
    if (v.steps.size() == 2) {
        CHECK_EQ(ex::sequence_step_ms(v.steps[0]), 500u);   // the action's duration
        CHECK_EQ(ex::sequence_step_ms(v.steps[1]), 1500u);  // a move without an action lasts the move
    }
    // An anic without seqn, and something else entirely, say why.
    const ex::AnimSequencesDoc none = ex::read_anim_sequences(make_packfile("anic", {{"fall", 0, fall_payload()}}), animTemplate());
    CHECK_FALSE(none.ok);
    CHECK(none.error.find("seqn") != std::string::npos);
    CHECK_FALSE(ex::read_anim_sequences(emote_file(), animTemplate()).ok);
    // A template that does not know the chunk.
    const ex::AnimSequencesDoc unknown = ex::read_anim_sequences(anic_file(), emoteTemplate());
    CHECK_FALSE(unknown.ok);
    CHECK_FALSE(unknown.error.empty());
}

CM_TEST(extract_anim_docs, emotes_read_their_timings_per_model) {
    const ex::EmotesDoc d = ex::read_emotes(emote_file(), emoteTemplate());
    CHECK(d.ok);
    CHECK_EQ(d.version, 3);
    CHECK_EQ(d.emotes.size(), size_t(2));
    CHECK_EQ(d.timings, size_t(2));
    if (d.emotes.size() != 2 || d.emotes[0].timings.size() != 2) return;
    CHECK_EQ(d.emotes[0].token, tok("shake"));
    const cm::EmoteAnimation::Timing& t = d.emotes[0].timings[0];
    CHECK_EQ(t.modelFileId, kHumanRig);
    CHECK(std::fabs(t.blendIn - 0.25f) < 1e-6f);
    CHECK(std::fabs(t.blendOut - 0.5f) < 1e-6f);
    CHECK_EQ(t.intro, 1000u);
    CHECK_EQ(t.loop, 3000u);
    CHECK_EQ(t.outro, 2000u);
    CHECK_EQ(t.startOffset, 7u);
    CHECK_EQ(d.emotes[0].timings[1].modelFileId, kCharrRig);
    CHECK_EQ(d.emotes[0].timings[1].loop, 0u);
    CHECK(d.emotes[1].timings.empty());

    CHECK_FALSE(ex::read_emotes(anic_file(), emoteTemplate()).ok);
    const ex::EmotesDoc unknown = ex::read_emotes(emote_file(), animTemplate());
    CHECK_FALSE(unknown.ok);
    CHECK(unknown.error.find("version 3") != std::string::npos);
}

CM_TEST(extract_anim_docs, emote_clips_carry_the_part_nibble) {
    const uint64_t t = tok("sit");
    const ex::EmoteClips c = ex::emote_clips(t);
    CHECK_EQ(c.intro, t | (4ull << 60));
    CHECK_EQ(c.loop, t | (8ull << 60));
    CHECK_EQ(c.outro, t | (12ull << 60));
    CHECK_EQ(c.single, uint64_t(0));
    // A token stored with a part number names that one clip (the archive has tired12).
    const ex::EmoteClips one = ex::emote_clips(t | (12ull << 60));
    CHECK_EQ(one.single, t | (12ull << 60));
    CHECK_EQ(one.intro, uint64_t(0));
}

CM_TEST(extract_anim_docs, bone_scales_read_regions_bones_and_morphs) {
    for (int version : {14, 19, 20}) {
        const ex::BoneScaleDoc d = ex::read_bone_scales(bone_file(version));
        CHECK(d.ok);
        CHECK_EQ(d.version, version);
        CHECK_EQ(d.regions.size(), size_t(2));
        CHECK_EQ(d.bones, size_t(4));
        CHECK_EQ(d.morphs.size(), size_t(1));
        if (d.regions.size() != 2 || d.regions[1].bones.size() != 2 || d.morphs.size() != 1) continue;
        CHECK_EQ(d.regions[0].name, tok("torso"));
        CHECK_EQ(d.regions[1].name, tok("legs"));
        CHECK(std::fabs(d.regions[1].value - 2.0f) < 1e-6f);
        const ex::BoneScaleBone& b = d.regions[1].bones[1];
        CHECK_EQ(b.name, tok("hip"));
        CHECK_EQ(b.flags, uint8_t(1));
        CHECK(std::fabs(b.max - 1.0f) < 1e-6f);
        CHECK(std::fabs(b.min + 1.0f) < 1e-6f);
        CHECK(std::fabs(b.rotate[0] - 0.5f) < 1e-6f);
        CHECK(std::fabs(b.scale[1] - 1.25f) < 1e-6f);
        CHECK(std::fabs(b.translate[0] + 0.45f) < 1e-6f);
        CHECK_EQ(d.morphs[0].name, tok("belly"));
        CHECK(std::fabs(d.morphs[0].value - 0.75f) < 1e-6f);
    }
}

CM_TEST(extract_anim_docs, bone_scales_follow_the_older_layouts) {
    // 12 and 13: a morph weight is {value, name}.
    const ex::BoneScaleDoc v13 = ex::read_bone_scales(bone_file(13));
    CHECK(v13.ok);
    CHECK_EQ(v13.morphs.size(), size_t(1));
    if (!v13.morphs.empty()) {
        CHECK_EQ(v13.morphs[0].name, tok("belly"));
        CHECK(std::fabs(v13.morphs[0].value - 0.75f) < 1e-6f);
    }
    // 11: regions without names, no morph weights.
    const ex::BoneScaleDoc v11 = ex::read_bone_scales(bone_file(11));
    CHECK(v11.ok);
    CHECK_EQ(v11.regions.size(), size_t(2));
    CHECK_EQ(v11.bones, size_t(4));
    CHECK(v11.morphs.empty());
    if (!v11.regions.empty()) CHECK_EQ(v11.regions[0].name, uint64_t(0));
}

CM_TEST(extract_anim_docs, bone_scales_refuse_what_does_not_fit) {
    // Not a bone file; no scal chunk; no type name; an unknown version.
    CHECK_FALSE(ex::read_bone_scales(emote_file()).ok);
    std::vector<uint8_t> nameless = bone_file(20);
    const std::string name = "PackCompositeBoneScaleV20";
    const auto at = std::search(nameless.begin(), nameless.end(), name.begin(), name.end());
    CHECK(at != nameless.end());
    if (at != nameless.end()) *at = 'X';
    const ex::BoneScaleDoc d0 = ex::read_bone_scales(nameless);
    CHECK_FALSE(d0.ok);
    CHECK(d0.error.find("does not name") != std::string::npos);
    const ex::BoneScaleDoc d21 = ex::read_bone_scales(bone_file(21));
    CHECK_FALSE(d21.ok);
    CHECK(d21.error.find("21") != std::string::npos);
    // A region table longer than the file.
    std::vector<uint8_t> big = bone_file(20);
    big[28] = 0xff;  // the region count (root at 12 + 16)
    big[29] = 0xff;
    const ex::BoneScaleDoc dbig = ex::read_bone_scales(big);
    CHECK_FALSE(dbig.ok);
    CHECK(dbig.error.find("past the end") != std::string::npos);
    // A value that is not a number: the layout does not fit.
    std::vector<uint8_t> nan = bone_file(20, 1, 1, 0);
    const float q = std::numeric_limits<float>::quiet_NaN();
    // The one bone sits right after the root (24) and the one region (24): its max at +9.
    std::memcpy(&nan[28 + 24 + 24 + 9], &q, 4);
    const ex::BoneScaleDoc dnan = ex::read_bone_scales(nan);
    CHECK_FALSE(dnan.ok);
    CHECK(dnan.error.find("not a number") != std::string::npos);
    // Empty tables read as empty.
    const ex::BoneScaleDoc empty = ex::read_bone_scales(bone_file(20, 0, 0, 0));
    CHECK(empty.ok);
    CHECK(empty.regions.empty());
}

// The version comes from the scal chunk's own descriptor area, and every table must lie
// in the chunk's payload: bytes past the chunk (or its type names) are never shown.
CM_TEST(extract_anim_docs, bone_scales_stay_inside_the_scal_chunk) {
    // The type name after the chunk, not in its descriptor area: not the file's name.
    const ex::BoneScaleDoc outside = ex::read_bone_scales(bone_file(20, 2, 2, 1, true));
    CHECK_FALSE(outside.ok);
    CHECK(outside.error.find("does not name") != std::string::npos);
    // A second chunk naming another version does not change the scal chunk's.
    std::vector<uint8_t> two = bone_file(20);
    const std::string other = "PackCompositeBoneScaleV11";
    two.insert(two.end(), {'x', 't', 'r', 'a'});
    const uint32_t extra = uint32_t(8 + other.size() + 1);
    for (int i = 0; i < 4; ++i) two.push_back(uint8_t(extra >> (8 * i)));
    two.insert(two.end(), 8, 0);
    two.insert(two.end(), other.begin(), other.end());
    two.push_back(0);
    const ex::BoneScaleDoc d2 = ex::read_bone_scales(two);
    CHECK(d2.ok);
    CHECK_EQ(d2.version, 20);
    // A region table that ends in the type names (inside the file, past the payload).
    std::vector<uint8_t> into = bone_file(20, 1, 0, 0);
    // payload: root 24 + one 24-byte region; the names start right after it.
    into[28] = 2;  // two regions: the second would read the type name as a region
    const ex::BoneScaleDoc dinto = ex::read_bone_scales(into);
    CHECK_FALSE(dinto.ok);
    CHECK(dinto.error.find("past the end of the scal chunk") != std::string::npos);
    // A root cut short by the descriptor offset.
    std::vector<uint8_t> shortRoot = bone_file(20, 0, 0, 0);
    shortRoot[24] = 8;  // descriptorOffset (+24): an 8-byte payload, for a 24-byte root
    shortRoot[25] = 0;
    const ex::BoneScaleDoc ds = ex::read_bone_scales(shortRoot);
    CHECK_FALSE(ds.ok);
}
