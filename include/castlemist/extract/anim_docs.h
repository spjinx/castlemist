/// @file
/// @brief The animation documents the shell shows as cards: the anic file's animation
///        sequences (chunk `seqn`), the emote file's per-model emote timings (emoc,
///        chunk `anim`) and the composite bone scale files (bone, chunk `scal`).
/// @ingroup extract
///
/// Each reader takes the decompressed entry and returns what the file itself says,
/// without opening any other file. The sequence and emote readers go through the
/// struct template (cm::Extractor::parseAnimGraphExtras / parseEmotes); the bone scale
/// reader reads its fixed layout itself, because the template has no entry for the
/// `scal` chunk.
///
/// What is PROVEN and what is not (2026-12-19):
///   - Sequences: the stored dwords read as milliseconds (anim_view.h states the
///     evidence: 264 of 487 sequences of the human female rig sum to their clip's
///     length within 50 ms). A trigger's number, a step's type byte and every flags
///     field are shown as stored: what they mean is UNPROVEN.
///   - Emotes: intro, loop and outro are milliseconds; a loop of 0 is a one-shot; the
///     emote's parts are three clips whose token carries variant nibble 4, 8 and 12
///     (docs/research/gw2-anim-blend-trees.md, "Emotes"). `StartOffset` is shown as
///     stored (UNPROVEN).
///   - Bone scales: a `bone` file carries its own type names
///     ("PackCompositeBoneScaleV20", "...RegionV20", "...ParamV20", "...MorphWeightV20")
///     and its payload matches the template's PackCompositeBoneScale* structs of that
///     version field for field (checked on all 65 files of the 2026-12 archive). The
///     region and bone names are token64 names. What `flags`, `min` and `max` do, and
///     whether rotate/scale/translate are the offsets at the slider's end, is UNPROVEN.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/native/gw2model.hpp"

namespace castlemist::extract {

// ------------------------------------------------------------- sequences --

/// @brief The anic file's sequences: every `PackAnimSequenceV0` with its variants.
struct AnimSequencesDoc {
    bool ok = false;      ///< a `seqn` chunk the template knows
    std::string error;    ///< why not, when not ok
    std::vector<castlemist::model::AnimSequence> sequences;
    size_t variants = 0;  ///< animationData entries over all sequences
};
AnimSequencesDoc read_anim_sequences(const std::vector<uint8_t>& anic, const nlohmann::json& tpl);

/// The time a sequence step lasts, in milliseconds as stored: its action's duration,
/// else its move's.
uint32_t sequence_step_ms(const castlemist::model::AnimSequenceStep& step);

// ---------------------------------------------------------------- emotes --

/// @brief The emote file: every emote token and its timings per model.
struct EmotesDoc {
    bool ok = false;      ///< an `anim` chunk the template knows
    std::string error;
    int version = -1;     ///< the chunk's version
    std::vector<castlemist::model::EmoteAnimation> emotes;
    size_t timings = 0;   ///< over all emotes
};
EmotesDoc read_emotes(const std::vector<uint8_t>& emoc, const nlohmann::json& tpl);

/// The three clips an emote plays: its token with variant nibble 4 (intro), 8 (loop)
/// and 12 (outro) in the top four bits (docs/research/gw2-anim-blend-trees.md).
struct EmoteClips {
    uint64_t intro = 0, loop = 0, outro = 0;
    /// Set instead of the three parts when the stored token already carries a part
    /// number (a few emotes name one clip, such as tired12): that clip, as stored.
    uint64_t single = 0;
};
EmoteClips emote_clips(uint64_t token);

// ----------------------------------------------------------- bone scales --

struct BoneScaleBone {
    uint64_t name = 0;  ///< token64
    uint8_t flags = 0;  ///< as stored (UNPROVEN)
    float max = 0, min = 0;  ///< as stored (UNPROVEN)
    std::array<float, 3> rotate{}, scale{}, translate{};
};
struct BoneScaleRegion {
    uint64_t name = 0;  ///< token64; 0 in version 11, which has no name
    float value = 0;    ///< as stored
    std::vector<BoneScaleBone> bones;
};
struct BoneScaleMorph {
    uint64_t name = 0;
    float value = 0;
};

/// @brief A `bone` file: its body regions with the bones each one moves, and its
///        morph weights.
struct BoneScaleDoc {
    bool ok = false;
    std::string error;
    int version = -1;  ///< the N of the "PackCompositeBoneScaleVN" its scal chunk names
    std::vector<BoneScaleRegion> regions;
    std::vector<BoneScaleMorph> morphs;
    size_t bones = 0;  ///< over all regions
};
BoneScaleDoc read_bone_scales(const std::vector<uint8_t>& bone);

} // namespace castlemist::extract
