/// @file
/// @brief What a rig's own file says about how it is moved: its `PRPS` chunk, a list of
///        {name, type, merge number, time, value, text}
///        (docs/research/gw2-engine-legs-and-collision.md, 2.2, 2.5 and 2.6).
/// @ingroup extract

#pragma once

#include <cstdint>
#include <map>
#include <vector>

struct Gw2Dat;

namespace castlemist::extract {

/// Names and words are token64 (castlemist::model::tokenizeBoneName).
struct RigProps {
    bool found = false;           ///< there is such a list
    bool foot_ik = false;         ///< `footik`: the two feet are put on the ground
    uint64_t feet[4] = {};        ///< `footikee1..4`: the ankles; 0: `anklel` and `ankler`
    uint64_t hinges[4] = {};      ///< `footikax1..4`: a word for the way that knee hinges, `zplus` and so on; 0: `zplus`
    uint64_t chain_group = 0;     ///< `ikchaingroup`: the group of leg chains (aim_ik.h); 0: none
    bool chains = true;           ///< `ikenabled`
    std::map<uint64_t, bool> clip_chains;   ///< the clips (token64) that turn the chains on or off
    /// `torient`: the body tilts with the ground, at most so many degrees. Read, not used yet.
    bool tilts = false;
    float tilt_ahead = 10, tilt_back = 10, tilt_side = 10;
    float master_scale = 1;       ///< `masterscale`. Read, not used yet.
};

/// Reads the list of @p modl (either pointer size). Each table is checked against its chunk; a list
/// that does not fit counts as none.
RigProps read_rig_props(const std::vector<uint8_t>& modl);
/// The same of the archive's file @p file_id.
RigProps read_rig_props(Gw2Dat& dat, uint32_t file_id);

} // namespace castlemist::extract
