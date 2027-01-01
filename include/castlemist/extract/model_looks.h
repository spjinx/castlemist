/// @file
/// @brief The looks one model file holds: sets of parts its own clips show, and sets of materials.
///
/// The game keeps no list of looks. It has two ways to put several into one file:
///   * **parts**: a mesh names a bone, and a clip hides that bone from its start to its end. A pistol with
///     four colours is four pistols in one file, and the clips "drawna" to "drawnd" each show one;
///   * **materials**: a MODL has one or more named sets of materials (`permutations`): "winter", "gold". A
///     mesh whose material is not in the set is not drawn, so a set can change the parts too.
///
/// A look is told from a passing moment in an animation by three rules: the clip shows the same parts from
/// start to end; the game can stay in it (it is a loop, a still pose, or ends as it began); and its name is
/// no act ("drawing", "hit") and no helper of the map tools ("navmesh"). docs/research/gw2-model-looks.md
/// has the counts.
///
/// That a clip can swap whole sets of meshes and deserves a list of its own is an idea from upstream's
/// Variant box (Ridwan Hidayatullah, MIT); the rules and the names here are Castlemist's.
/// @ingroup extract
#pragma once

#include "castlemist/extract/model_types.h"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::extract {

/// @brief One set of parts that a clip of the model's own shows from its start to its end.
struct PartLook {
    std::string name;         ///< in plain words where we know them: "Stowed", "Red"
    std::string detail;       ///< the file's own name of the clip: "stoweda08"
    int clip = -1;            ///< the clip that shows it best (ModelPreview::animClips)
    std::vector<int> clips;   ///< every clip that shows just these parts all the time, acts too
};

/// @brief What part_looks() finds.
struct PartLooks {
    std::vector<PartLook> looks;   ///< without what the model shows at rest; empty: it has one look
    std::vector<int> rest;         ///< the clips that show what it shows at rest
};

/// @brief The looks @p model has by its clips. Far copies, and meshes without a material, do not count.
PartLooks part_looks(const ModelPreview& model);

/// @brief How much of a model a clip shows, from its start to its end.
enum class ClipShows : uint8_t {
    Nothing,   ///< at some moment no part at all
    Some,      ///< not all that the model shows at rest; or it is an act ("hit") or a clip of the map tools
    Whole,     ///< it can stand for the model when a view plays a clip by itself
};

/// @brief What each clip of @p model shows. The hit of a sword leaves only its glowing blade, "demolish" only
///        rubble: Some. A model whose rest hides everything, or that has none, only asks that the clip always
///        shows something. Empty: no part of it follows a clip, so all show it whole. Far copies, and meshes
///        without a material, do not count.
std::vector<ClipShows> what_clips_show(const ModelPreview& model);

/// @brief Whether mesh @p mesh has no material in the set @p model wears: a part of another look, or a helper
///        of the map tools. The game does not draw it. False for all when no mesh has one.
bool mesh_without_material(const ModelPreview& model, const ModelMeshCPU& mesh);

/// @brief A named set of materials that makes the model look other than its first set.
struct MaterialSet {
    uint64_t token = 0;       ///< ModelLoadOptions::permutation; never 0
    std::string name;         ///< in plain words where we know them: "Winter", "In combat"
    std::string detail;       ///< the file's own name: "winter"
    bool other_parts = false; ///< it also shows other meshes than the first set
    bool operator==(const MaterialSet&) const = default;
};

/// @brief The other sets of materials of the MODL @p modl (decompressed): those whose textures or values for
///        what is drawn differ from the first set's and from the sets before them. Empty for nearly every model, and
///        then quick. Never throws.
std::vector<MaterialSet> material_sets(const std::vector<uint8_t>& modl, const nlohmann::json& tpl);

/// @brief The model of the MODL @p modl with its set of materials @p token (0: the first), loaded as the model
///        viewer loads one opened by itself. Null when it does not load or @p stop said so.
std::shared_ptr<ModelPreview> load_with_materials(const std::vector<uint8_t>& modl, const std::string& dat_path, uint64_t token,
                                                  const std::function<bool()>& stop = {});

/// @brief A clip's or a set's name in words: "damageclose" is "Damaged, closed". "" when a part of it is no
///        word we know. @p letter: takes a last single letter that tells variants apart ("drawnb": 'b').
std::string look_words(const std::string& name, char* letter = nullptr);

} // namespace castlemist::extract
