/// @file
/// @brief The sounds of one map, ready to be heard: every looping prop sound with its place
///        and range, the ambience beds, and the rule that picks which of them a listener hears.
///
/// What plays where follows world/map_sounds.h and the map export (exportgltf/map_sound_export.h);
/// this is the same data as plain numbers for a live view. No audio is decoded here.
/// @ingroup world
#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/map_sounds.h"
#include "castlemist/world/world_scene.h"

#include "nlohmann/json_fwd.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::world {

/// @brief When an ambience sound is heard, from the end of its name (...day, ...ngt, ...dsk, ...dwn).
enum class SoundTime { Always, Day, Night, Dusk, Dawn };

/// @brief One sound of a script, as a player needs it.
struct MapSoundDef {
    struct File { uint32_t fileId = 0; float weight = 1, volume = 1; };
    uint32_t script = 0;            ///< its sound script's file id
    uint32_t index = 0;             ///< its place in the script
    std::string name;
    std::vector<File> files;        ///< one is picked at random each time
    bool loop = true;               ///< else it comes back after waitMin .. waitMax seconds
    float waitMin = 0, waitMax = 0;
    float volume = 1;               ///< the script's volume times the middle of the sound's own range (0 .. 1)
    float pitchMin = 1, pitchMax = 1;
    /// Heard from minRange (full) to maxRange (silent), in metres; `rolloff` is the stored curve
    /// between the two (0 .. 1, volume), empty = a straight line.
    float minRange = 0, maxRange = 0;
    std::vector<std::pair<float, float>> rolloff;
};

/// The range of a sound that stores none and whose category has none: the Unity importer's.
inline constexpr float kDefaultSoundMin = 3.0f, kDefaultSoundMax = 25.0f;

/// @brief One placed sound.
struct MapSoundSpot {
    uint32_t sound = 0;             ///< index into MapSoundSet::sounds
    uint32_t prop = 0;              ///< index into WorldScene::props
    float pos[3] = {0, 0, 0};       ///< map space
};

/// @brief One sound of an ambience bed.
struct MapBedSound {
    uint32_t sound = 0;             ///< index into MapSoundSet::sounds
    SoundTime when = SoundTime::Always;
    bool underwater = false;        ///< heard below the water plane only; else above it only
};

/// @brief Everything a map plays by itself.
struct MapSoundSet {
    std::vector<MapSoundDef> sounds;
    std::vector<MapSoundSpot> spots;
    std::vector<MapBedSound> beds;
    size_t unread = 0;              ///< scripts the map names that could not be read
    bool empty() const { return spots.empty() && beds.empty(); }
};

/// @brief Reads the scripts @p def names for @p scene (prop sounds and ambience).
/// @param readFile a file's bytes, empty when the archive has none; may throw std::exception.
/// @param audioSettings the global audio settings script (0 = no category ranges).
/// @param stop asked between scripts: true gives up and returns what there is.
MapSoundSet build_map_sound_set(const WorldScene& scene, const MapDef& def,
                                const std::function<std::vector<uint8_t>(uint32_t)>& readFile, const nlohmann::json& tpl,
                                uint32_t audioSettings, const std::function<bool()>& stop = {});

/// The global audio settings script of the retail archive (`--audio-settings`).
inline constexpr uint32_t kAudioSettingsScript = 184774;

/// @brief Reads the content packs @p packBaseIds of @p dat, keeping only the objects read_map_content
///        looks at (map objects, prop sounds, weather sounds) and the bytes they need: a few MB, good
///        for every map of the archive. @p dat is only read. Uses @p threads threads, at low priority.
/// @param stop true gives up: the result is then empty.
castlemist::cntc::PackSet read_map_sound_packs(Gw2Dat& dat, const std::vector<uint32_t>& packBaseIds, unsigned threads,
                                               const std::function<bool()>& stop = {});

// ---- what a listener hears (pure) ----

/// @brief The volume (0 .. 1) of @p sound at @p metres: the stored curve between its min and max range, held
///        before the first point; 0 from maxRange on.
float map_sound_falloff(const MapSoundDef& sound, float metres);

/// @brief A spot that is heard.
struct HeardSpot {
    uint32_t spot = 0;       ///< index into MapSoundSet::spots
    float metres = 0;
    float gain = 0;          ///< falloff times the sound's volume
    float pan = 0;           ///< -1 left .. 1 right
};

/// @brief How many sounds may play.
struct HeardLimits {
    size_t voices = 12;      ///< prop sounds at once: the nearest ones
    size_t perSound = 4;     ///< of these, places of one and the same sound (a street of lamps)
};

/// @brief The nearest spots in range of @p ear, nearest first, within @p limits. A spot of @p playing (sorted)
///        counts as a tenth nearer than it is, so two equally far sounds do not swap at every step.
/// @param right the camera's right, unit length: gives the side.
std::vector<HeardSpot> pick_heard_spots(const MapSoundSet& set, const float ear[3], const float right[3],
                                        const std::vector<uint32_t>& playing, const HeardLimits& limits = {});

/// @brief The bed sounds heard now, as indices into MapSoundSet::beds: those of the ear's side of the water, by
///        night the night ones, else the day ones (dusk and dawn never), loops first, at most @p most.
std::vector<uint32_t> pick_heard_beds(const MapSoundSet& set, bool night, bool underwater, size_t most = 6);

/// @brief Which sounds of an ambience script are used and when: names[i] with loops[i] and files[i] (a key of the
///        files it plays). Of the letter sets a, b, c one is kept (a, else the first there is), and a loop that
///        plays the same files at the same time of day as an earlier one is dropped. The Unity importer's rule
///        (tools/unity, Ambience.PickSounds).
std::vector<std::pair<size_t, SoundTime>> pick_bed_sounds(const std::vector<std::string>& names, const std::vector<bool>& loops,
                                                          const std::vector<std::string>& files);

} // namespace castlemist::world
