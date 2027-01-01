/// @file
/// @brief Who sits where on a mount or a chair, and which clips they play: read from the archive.
/// @ingroup ripper
///
/// A mount, a chair and a vehicle are one content type (298) with a list of seats; a skin (302)
/// names its mount and its model. docs/research/gw2-engine-riding-and-gear.md, sections 1 to 5.
/// Slow (every content pack is read once): for a worker thread. Nothing here writes.

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/ripper/assemble.h"

namespace castlemist::ripper {

/// Races as the game numbers them (0 asura, 1 charr, 2 human, 3 norn, 4 sylvari); sex 0 = male.
inline constexpr int kRiderRaces = 5;
const char* rider_race_name(int race);
const char* rider_sex_name(int sex);
/// "Norn", "Female" -> 3, 1. -1 for a name that is none of the five.
int rider_race(const std::string& name);
int rider_sex(const std::string& name);

/// A seat's extra offset and turn for one body.
struct SeatForBody {
    uint32_t race = 0, sex = 0;
    float offset[3] = {0, 0, 0}, turn[3] = {0, 0, 0};
};
inline constexpr uint32_t kSeatByName = 8;   ///< RiderSeat::flags: the rider follows the mount's clips by name
struct RiderSeat {
    uint64_t rider_bone = 0, host_bone = 0;
    uint32_t flags = 0;
    float offset[3] = {0, 0, 0}, turn[3] = {0, 0, 0};
    std::vector<SeatForBody> bodies;
    uint64_t clip = 0;        ///< the first clip of the rider's tree for getting on
    uint64_t host_clip = 0;   ///< the same of the mount's
    /// The rider plays the mount's clips by name (their names start with "umm"); else `clip` alone.
    bool with_mount() const;
};

inline constexpr uint32_t kNotAMount = 10;   ///< RiderMount::type of chairs and all else
inline constexpr uint32_t kUsualMount = 8;   ///< RiderMount::flags: the usual one of its type
struct RiderMount {
    uint32_t type = kNotAMount;   ///< 0 jackal ... 9 siege turtle
    uint32_t flags = 0;
    std::vector<RiderSeat> seats;
    /// The rider's clip files, by race and sex.
    std::array<std::array<std::vector<uint32_t>, 2>, kRiderRaces> files;
    /// The seats a person sits on: not the boat's cargo and rudder.
    std::vector<size_t> people() const;
    /// The seat's numbers for one body.
    castlemist::extract::SeatPose pose(size_t seat, int race, int sex) const;
};

struct RiderLibrary {
    /// By a skin's model file.
    std::unordered_map<uint32_t, std::shared_ptr<const RiderMount>> by_model;
    const RiderMount* of(uint32_t model_file) const;
};
/// @p stop is asked before each pack; null when it said so or the archive has no content.
std::shared_ptr<const RiderLibrary> read_rider_library(const castlemist::extract::AnimReadFile& read,
                                                       const std::function<bool()>& stop = {});

/// Whether a model can have a seat at all: one of its bones is called MountA. Costs nothing, and
/// all ten mounts and 225 of the 226 chair models have it.
bool may_have_seat(const std::vector<std::string>& bones);

/// @brief The clips of @p files, each name once, the first file first. Only these files and what they
///        stream are read.
std::vector<castlemist::model::AnimClip> read_rider_clips(const std::vector<uint32_t>& files, const nlohmann::json& tpl,
                                                          const castlemist::extract::AnimReadFile& read,
                                                          const std::function<bool()>& stop = {});

/// Who sits down: a body and how it is dressed, as ripper/assemble.h takes them.
struct RiderWish {
    int race = 2, sex = 0;
    castlemist::character::CharacterManifest manifest;
    AssemblyOptions look;
};
/// A bare body of a race in its first colours, with the first hair that is not a bald head.
RiderWish plain_rider(Gw2Dat& dat, int race, int sex);

/// @brief The body with the clips it needs on @p mount and its places on @p seats (numbers in
///        RiderMount::seats), ready to show. Weapons stay off.
/// @param host_names  extract::host_clip_names() of the mount's model
/// @return null with @p error set when the body could not be put together.
std::shared_ptr<const castlemist::extract::RiderScene> make_rider_scene(const RiderMount& mount, const std::vector<size_t>& seats,
                                                                        const RiderWish& wish, const std::string& dat_path,
                                                                        std::string& error,
                                                                        const std::atomic<bool>* cancel = nullptr,
                                                                        std::vector<castlemist::extract::HostClipName> host_names = {});

}  // namespace castlemist::ripper
