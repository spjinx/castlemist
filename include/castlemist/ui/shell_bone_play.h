/// @file
/// @brief A bone scale file on its model: the values the sliders change, the pose they
///        make, and which models the game puts the file on.
/// @ingroup ui
///
/// Which model. A bone scale file does not name one, but the game's content does: a
/// character (content type 67) and a mount skin (type 302) each name a model file and,
/// beside it, a bone scale file. PROVEN on the 2026-12 archive: all 65 bone scale files
/// are named by such an object, and every one of those names a model.
///
/// How the values apply.
///   - A bone's change is its record times min(max(region value, min), max). Rotation is
///     in degrees (x, then y, then z), scale is added to 1, the move is in the bone's own
///     frame. Flag bit 2 puts a left bone's change on its right twin too. The Composite's
///     presets have the same records (ripper/physique.h,
///     docs/research/gw2-armor-skins-and-dyes.md).
///   - Rotation and move carry to the child bones.
///   - Size reaches the child bones unless flag bit 1 is set. Settled by the files: the
///     bones of a chain (spine, hip, knee, shoulder) have the bit and each its own scale,
///     while `root`, `cog` and `head` do not have it, and a scale on `root` that did not
///     carry would do nothing.
///   - ASSUMED: the size of a bone with that bit does not move its child bones' places
///     either.
///   - ASSUMED: the region values stored in the file are the ones the game uses as they are.
///   - Morph weights are listed and not applied.
///
/// Everything here is pure and tested headless (tests/test_ui_shell_bone_play.cpp). The
/// body comes from the emote player's worker and cache (shell_emote_play.h, body_only).

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/anim_docs.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/ui/shell_emote_play.h"

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- values --

inline constexpr uint8_t kBoneScaleOwnOnly = 1;  ///< the scale does not reach the child bones
inline constexpr uint8_t kBoneScaleBothSides = 2;

/// One bone of the file, with what the sliders made of it.
struct BoneTweak {
    uint64_t token = 0;
    std::string name;     ///< "claviclel"
    int region = 0;
    uint8_t flags = 0;
    float min = -1, max = 1;
    float amount = 0;     ///< how much of `values` applies
    std::array<float, 9> values{};  ///< rotate x y z (degrees), scale x y z (added to 1), move x y z
    float file_amount = 0;
    std::array<float, 9> file_values{};
    bool changed() const { return amount != file_amount || values != file_values; }
};
struct BoneRegionTweak {
    std::string name;
    float value = 0, file_value = 0;
    std::vector<size_t> bones;  ///< indices into BoneScaleEdit::bones()
};

/// @brief The open file's values and the user's changes. Never written back.
class BoneScaleEdit {
public:
    BoneScaleEdit() = default;
    explicit BoneScaleEdit(const castlemist::extract::BoneScaleDoc& doc);

    const std::vector<BoneTweak>& bones() const { return bones_; }
    const std::vector<BoneRegionTweak>& regions() const { return regions_; }
    bool changed() const;

    /// A region's value: every bone of it takes its share again, its other values stay.
    void set_region(size_t region, float value);
    /// How much of the bone's change applies, kept in the bone's own min and max.
    void set_amount(size_t bone, float amount);
    /// One of the nine values, kept in value_limit().
    void set_value(size_t bone, int which, float value);
    void reset_bone(size_t bone);
    void reset_region(size_t region);
    void reset_all();

    /// The slider's ends for value @p which of @p bone: {lowest, highest}.
    std::pair<float, float> value_limit(size_t bone, int which) const;

private:
    std::vector<BoneTweak> bones_;
    std::vector<BoneRegionTweak> regions_;
};

/// The values as JSON, in the file's own terms (regions with a value, bones with flags, min,
/// max, rotate, scale, translate). A bone whose amount no longer is its region's share also
/// has "amount". @p base and @p file say which file they started from.
std::string bone_scale_json(const BoneScaleEdit& edit, uint32_t base, uint32_t file);

// ------------------------------------------------------------------ pose --

struct BonePose {
    std::shared_ptr<ModelPreview> carrier;  ///< one still clip with the scales in it, for ModelSurface::set_clips
    size_t moved = 0;                       ///< joints with a change of their own
};
/// @brief The pose the edit gives @p body: a clip of constant tracks, so that a slider only
///        replaces the clip and nothing is uploaded or read again.
BonePose bone_scale_pose(const ModelPreview& body, const BoneScaleEdit& edit);
/// Which bones of the edit the body has, one flag per bone.
std::vector<bool> bones_on_body(const ModelPreview& body, const BoneScaleEdit& edit);

// ---------------------------------------------------------------- models --

struct BoneScaleModels {
    enum State {
        Ready = 0,
        Building,  ///< the content list is being read (once per game version)
        NoIndex,   ///< it cannot be read: no archive or no index is open
    };
    State state = NoIndex;
    std::vector<uint32_t> files;  ///< model files, the one the most objects use first
    size_t objects = 0;           ///< how many characters and mount skins name the file
};
/// One content object that names the file: the asset files it names, in order.
using BoneScaleUser = std::vector<uint32_t>;
/// The first model of every user, by how many share it, then by file id.
std::vector<uint32_t> rank_bone_scale_models(const std::vector<BoneScaleUser>& users,
                                             const std::function<bool(uint32_t)>& is_model);
/// @brief The models the game puts the bone scale file @p base on, from the application's
///        content map. Starts the map's one-time build when there is none yet. UI thread.
BoneScaleModels bone_scale_models(uint32_t base);

/// Why no model shows, in one short line; "" when one does.
std::string bone_no_model_line(BoneScaleModels::State state, bool any_model, const EmotePlay* play);

} // namespace castlemist::ui::shell
