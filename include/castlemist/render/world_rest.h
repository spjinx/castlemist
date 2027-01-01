/// @file
/// @brief What a placed model shows while nobody plays it a clip: the game runs its clip "zeropose" then, round and
///        round (docs/research/gw2-engine-gadgets.md section 1). Most of these clips change nothing.
/// @ingroup render
#pragma once

#include "castlemist/world/world_scene.h"

#include <cstdint>

struct ModelPreview;

namespace castlemist::render {

/// @brief What the rest clip of a model does to its picture.
struct WorldRest {
    uint64_t clip = 0;        ///< world::rest_clip_token(), or 0: none, or it changes nothing that is seen
    bool bones = false;       ///< a part that is drawn moves, or stands elsewhere than in the file
    bool materials = false;   ///< a material goes by it
    bool slides = false;      ///< one of them has a diffuse picture that slides: what the Materials look can show of it
    bool effects = false;     ///< particles, lightning or streaks go by it
    bool lights = false;      ///< a light it carries has another strength
    bool moves = false;       ///< one of these changes as the clip runs, so the picture never stands still
    bool operator==(const WorldRest&) const = default;
};

/// @brief The rest clip of @p m, whole or in parts, and what it changes. No Direct3D; safe on any thread.
WorldRest world_rest(const ModelPreview& m);

/// @brief What clip @p sequence of @p m (a map's animSequence), whole or in parts, does to its materials.
struct WorldClipLook {
    bool materials = false;   ///< a material goes by it
    bool slides = false;      ///< as WorldRest::slides
    bool operator==(const WorldClipLook&) const = default;
};
WorldClipLook world_clip_look(const ModelPreview& m, uint64_t sequence);

/// @brief Adds to @p by how far clip @p clip of @p m has slid the diffuse picture of material @p material at @p seconds.
void clip_slide(const ModelPreview& m, size_t clip, float seconds, uint32_t material, float by[2]);

/// @brief Whether the game plays @p p the rest clip of its model: it names no clip, and it is no one of a
///        "propInstanceArray", which never move.
inline bool plays_rest_clip(const castlemist::world::PropInstance& p) { return p.animSequence == 0 && p.group != "propInstanceArray"; }

} // namespace castlemist::render
