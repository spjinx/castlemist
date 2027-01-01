/// @file
/// @brief The game's aim and leg settings: how a character turns its spine, neck and head
///        toward something, and which leg bones reach for the ground (docs/research/gw2-aim-ik.md).
/// @ingroup extract
///
/// Both lie in the `cnfg` chunk of the one `anic` file. They are shared by all rigs: a
/// setting fits a rig that has every bone it names (aim_fit()).

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Gw2Dat;
struct ModelPreview;

namespace castlemist::extract {

/// One bone that turns, in the order the client goes through them. Angles are radians.
struct AimBone {
    uint64_t bone = 0;       ///< token64
    float clamp = 0;         ///< the most it turns
    float weight = 0;        ///< its share of the whole turn
    float smoothing = 0;     ///< stored; the client does not read it
};

/// `PackAnimAimIKConfigV0`.
struct AimConfig {
    uint64_t name = 0;       ///< token64: idle, melee, ranged, caninehead, ... A clip asks for one by it.
    uint64_t eye = 0;        ///< the line eye -> sight is where the clip looks
    uint64_t sight = 0;
    uint64_t end = 0;        ///< the target is seen from this bone
    float frustum_h = 0, frustum_v = 0, frustum_length = 0, target_velocity = 0;   ///< stored; the client does not read them
    std::vector<AimBone> bones;
    std::vector<uint64_t> targets;   ///< what to look at on the other character: head, aura
    uint8_t flags = 0;
};

/// `PackAnimIKChainV0`: one leg, from the foot up (used by foot_pose.h).
struct IkChain {
    uint64_t name = 0;
    float smooth[3] = {0, 0, 0};
    float hyper_start = 0, hyper_scale = 0;
    std::vector<uint64_t> bones;
    bool ray = false;                 ///< it looks for its target along `ray_direction`
    uint32_t ray_flags = 0;
    float ray_direction[3] = {0, 0, 0};
    uint8_t target_mode = 0, type = 0;
};

/// `PackAnimIKChainGroupV0`: the legs of one kind of creature.
struct IkChainGroup {
    uint64_t name = 0;
    std::vector<IkChain> chains;
};

struct AimIkDoc {
    bool ok = false;
    std::string error;       ///< why not
    std::vector<AimConfig> aims;
    std::vector<IkChainGroup> groups;

    const AimConfig* find(uint64_t name) const;
};

/// Reads the `cnfg` chunk of @p anic. Every table is checked against the chunk, and a value
/// that is no number, an angle or a weight out of range makes the whole file "not read".
AimIkDoc read_aim_ik(const std::vector<uint8_t>& anic);

/// The archive's one anic file, unpacked; empty when there is none. 9 MB: not for the UI thread.
std::vector<uint8_t> read_anic(Gw2Dat& dat);

/// The settings of the archive @p dat is, read once and kept for the next model. Never null.
std::shared_ptr<const AimIkDoc> shared_aim_ik(Gw2Dat& dat);
/// Fills ModelPreview::aimSettings of a model whose rig has the eyes every setting looks along, or names a
/// group of leg chains.
void read_aim_settings(ModelPreview& model, Gw2Dat& dat);

/// The bones of @p config as places in @p joints (token64 of each joint; 0 is no name).
struct AimFit {
    int eye = -1, sight = -1, end = -1;
    std::vector<int> bones;          ///< one a config bone
    std::vector<uint64_t> missing;   ///< the bones the rig does not have
    bool ok() const { return missing.empty() && !bones.empty(); }
};
AimFit aim_fit(const AimConfig& config, const std::vector<uint64_t>& joints);

} // namespace castlemist::extract
