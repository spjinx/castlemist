/// @file
/// @brief What a skeleton's nodes are: bones, attach points, or helpers.
/// @ingroup extract
///
/// The file keeps the tags its rigs were exported with. Measured on the 895 rig files the
/// models of the 2026-12 archive name: every one starts with a node "ArenaExport", and the
/// others are "bone:<Name>" (116,356 nodes) or "actionpoint:<Name>" (21,066), at times
/// behind a namespace ("Rig10:bone:chain01"). One greatsword (3584469) has "actionpoint1:".
/// 30 of the 895 also have nodes without a tag ("braidL01", "scaleControl", "group").
#pragma once

#include "castlemist/extract/model_types.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace castlemist::extract {

enum class RigNodeKind : uint8_t {
    Bone,    ///< "bone:", or a node without a tag that a mesh hangs on
    Attach,  ///< "actionpoint:": where things are held, worn or looked at
    Helper,  ///< no tag: the export's root and groups. What the game does with one is not known.
};

/// The kind the name @p name says, by its tag alone.
RigNodeKind rig_node_kind(std::string_view name);

/// @brief The kind of each of @p m's joints: by its tag, and a node without a tag is a bone
///        when a vertex of a mesh follows it (730655's "EarL01"), an effect hangs on it, or a
///        bone or an attach point is below it. The root stays a helper. In a rig without one tag
///        every node is a bone.
std::vector<RigNodeKind> rig_node_kinds(const ModelPreview& m);

/// How many of each kind are in @p kinds.
struct RigNodeCounts {
    int bones = 0, attach = 0, helpers = 0;
};
RigNodeCounts rig_node_counts(const std::vector<RigNodeKind>& kinds);

/// @brief A sphere (centre and radius) the camera can frame a rig without a mesh by: around
///        its bones, or around every node when it has no bone. Attach points stay out: those a
///        camera aims from stand up to 230 units off a 72-unit body ("actionpoint:BodyCam").
/// @return false for no nodes.
bool rig_frame(const std::vector<RigNodeKind>& kinds, const std::vector<const float*>& positions, float center[3], float& radius);

} // namespace castlemist::extract
