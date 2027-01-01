/// @file
/// @brief The sounds of one map, ready to be heard: every looping prop sound with its place
///        and range, the ambience beds, the sound areas, and what of them reaches a listener. Which of
///        those play when there are too many is world/sound_choice.h, what walls do world/sound_walls.h.
///
/// What plays where follows world/map_sounds.h and the map export (exportgltf/map_sound_export.h);
/// this is the same data as plain numbers for a live view. No audio is decoded here.
/// @ingroup world
#pragma once

#include "castlemist/extract/echo_settings.h"
#include "castlemist/extract/sound_mixes.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/echo_scan.h"
#include "castlemist/world/map_sounds.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/piece_sounds.h"
#include "castlemist/world/sound_areas.h"
#include "castlemist/world/world_scene.h"

#include "nlohmann/json_fwd.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::world {

/// @brief When an ambience sound is heard, from the end of its name (...day, ...ngt, ...dsk, ...dwn).
enum class SoundTime { Always, Day, Night, Dusk, Dawn };

/// @brief One of a sound's curves: loudness (0 .. 1) at the points (x, loudness), straight lines between them,
///        the first and the last value held outside them. No points = no curve: always 1.
struct MapSoundCurve {
    std::vector<std::pair<float, float>> points;
    float at(float x) const;
};

/// @brief What a sound's curves go by at one moment.
struct MapSoundMoment {
    float metres = 0;               ///< the distance, divided by the size of its thing where the sound says so
    float angle = 0;                ///< MapSoundDef::byAngle
    float hour = 12;
    float size = 1;                 ///< how large its thing is placed
};

/// @brief A filter or a spread that changes with one thing.
struct MapSoundDriven {
    enum class By : uint8_t { Nothing, Metres, Angle, Hour, Size };
    MapSoundCurve curve;            ///< no points: always `usual`
    By by = By::Nothing;
    float usual = 0;
    float at(const MapSoundMoment& m) const;
};

/// @brief One sound of a script, as a player needs it.
struct MapSoundDef {
    struct File { uint32_t fileId = 0; float weight = 1, volume = 1; };
    uint32_t script = 0;            ///< its sound script's file id
    uint32_t index = 0;             ///< its place in the script
    std::string name;
    std::vector<File> files;        ///< all of them; which one is next is `order`'s
    int order = 0;                  ///< its iterate mode (snd::SoundDeck::next)
    bool loop = true;               ///< else it comes back after waitMin .. waitMax seconds
    float waitMin = 0, waitMax = 0;
    bool waitFromStart = false;     ///< the wait runs from the start of a play, else from its end
    float volume = 1;               ///< the script's volume times the top of the sound's own range; may pass 1
    float volumeLeast = 1;          ///< the low end of that range, as a part of its top: each play draws its own between the two
    int volumeBias = 0;             ///< how that is drawn (snd::draw_between)
    float pitchMin = 1, pitchMax = 1;
    int pitchBias = 0;
    float fadeIn = 0, fadeOut = 0;  ///< seconds: as it starts, and as it is stopped
    float waterGain = 1;            ///< its volume while the listener is under water, beside the usual one
    float waterDull = 0;            ///< ... and the game's low filter then (snd::LoopVoice::waterDull)
    /// The game multiplies what these give (docs/research/gw2-proofs-sound.md, chapter 2). Each is the
    /// sound's own or its category's, as the sound's flags say.
    MapSoundCurve byDistance;       ///< metres
    MapSoundCurve byAngle;          ///< 0 straight ahead of the camera, 90 beside it, 180 behind it (180 * (1 - cos) / 2)
    MapSoundCurve byHour;           ///< the hour of the day, 0 .. 24
    /// How much of it goes into the echo (map_sound_echo): the curve over the distance, and the level of its category.
    castlemist::extract::EchoCurve echo;
    float echoLevel = 0;
    bool bySize = false;            ///< the distance is divided by the size its thing has on the map (the sound's flag 0x10000)
    MapSoundDriven dull, thin;      ///< the low and the high filter: 0 clear .. 1 (snd::LoopVoice::dull and thin)
    MapSoundDriven around;          ///< how much of it is all around the listener, 0 = a point
    MapSoundDriven placed{{}, MapSoundDriven::By::Nothing, 1};   ///< how much of it comes from its place, 0 = both ears alike
    float reach = 1e9f;             ///< metres: from here on it is next to silent. It does not start past 1.1 times that
    uint32_t kind = 0;              ///< index into MapSoundSet::kinds
    uint8_t rank = 0;               ///< its own, 0 to 4
    uint32_t most = 32;             ///< how many places of it may sound at once
    bool passesWalls = false;       ///< no wall makes it dull (the sound's flag 0x8000)
    float joinMetres = 0;           ///< > 0: its places nearer than this are one sound that slides along (SoundScript::joinMetres)
};

/// @brief One of the game's kinds of sound ("propsmall").
struct MapSoundGroup {
    std::string name;
    uint8_t rank = 0;               ///< 0 to 4
    size_t most = 32;               ///< how many of the kind may sound at once
};

/// The range of a sound whose category the audio settings do not have: the Unity importer's.
inline constexpr float kDefaultSoundMin = 3.0f, kDefaultSoundMax = 25.0f;

/// @brief One placed sound.
struct MapSoundSpot {
    uint32_t sound = 0;             ///< index into MapSoundSet::sounds
    uint32_t prop = 0;              ///< index into WorldScene::props
    float pos[3] = {0, 0, 0};       ///< map space
    float size = 1;                 ///< how large the prop is placed (MapSoundDef::bySize)
    bool away = false;              ///< its prop is not on the map now (shown_sounds)
    bool piece = false;             ///< a decoration's (MapSoundSet::pieces): heard only while it plays @ref clip
    uint64_t clip = 0;              ///< an entry of PieceSounds::byClip; 0: any that is not one
};

/// @brief One sound of an ambience bed.
struct MapBedSound {
    uint32_t sound = 0;             ///< index into MapSoundSet::sounds
    SoundTime when = SoundTime::Always;
    bool underwater = false;        ///< heard below the water plane only; else above it only
    int room = -1;                  ///< the echo its script turns on while it plays: index into MapSoundSet::rooms; -1 none
};

/// @brief One sound of a region (a sound area that gives a place its background sound).
struct MapAreaBed {
    enum class Part : uint8_t { Outside, Inside };
    MapBedSound bed;                ///< underwater is not used: the area says where it is heard
    uint32_t area = 0;              ///< index into MapSoundSet::areas
    Part part = Part::Outside;      ///< which of the area's two levels it follows
    float volume = 1;               ///< the area's own, or its extra script's
};

/// @brief One sound of a source (a sound area that sounds from the nearest point of its shape).
struct MapAreaSource {
    uint32_t sound = 0;             ///< index into MapSoundSet::sounds
    uint32_t area = 0;              ///< index into MapSoundSet::areas
    SoundTime when = SoundTime::Always;
};

/// @brief Everything a map plays by itself.
struct MapSoundSet {
    std::vector<MapSoundDef> sounds;
    std::vector<MapSoundGroup> kinds{{}};                ///< the first is that of a sound whose kind is not known
    std::vector<MapSoundSpot> spots;
    /// A layout's decorations that sound: what their scripts do with the clips they play, and the clip each was placed with.
    struct Piece {
        std::shared_ptr<const PieceSounds> sounds;
        uint32_t script = 0;
        uint64_t clip = 0;
    };
    std::map<uint32_t, Piece> pieces;   ///< by index into WorldScene::props
    std::vector<MapBedSound> beds;
    // ---- sound areas ----
    std::vector<SoundArea> areas;                       ///< all of the map's: a silent one can cover another
    std::vector<int> areaRooms;                         ///< by area: the echo its scripts turn on, an index into rooms; -1 none
    std::vector<MapAreaBed> areaBeds;
    std::vector<MapAreaSource> sources;
    std::vector<castlemist::model::Extractor::MapAreas::Area> indoors;   ///< the shapes that say what is indoors
    size_t unread = 0;              ///< scripts the map names that could not be read
    // ---- echo ----
    std::vector<castlemist::extract::EchoRoom> rooms;   ///< the game's named echoes; empty = the settings did not read
    std::vector<EchoSurface> surfaces;                  ///< what each surface of the map swallows, by its number (RayHit::surface)
    EchoSurface ground;                                 ///< the terrain: taken as dirt (a guess)
    float waterIn = 1.5f, waterOut = 1.5f;              ///< seconds: how long the change under water and back takes
    bool empty() const { return spots.empty() && beds.empty() && areaBeds.empty() && sources.empty(); }
};

/// @brief Reads the scripts @p def names for @p scene (prop sounds and ambience).
/// @param areas the map's sound areas (sound_areas_of), null = none. One that is off at the start plays nothing.
/// @param readFile a file's bytes, empty when the archive has none; may throw std::exception.
/// @param audioSettings the global audio settings script (0 = no category ranges).
/// @param stop asked between scripts: true gives up and returns what there is.
MapSoundSet build_map_sound_set(const WorldScene& scene, const MapDef& def,
                                const std::function<std::vector<uint8_t>(uint32_t)>& readFile, const nlohmann::json& tpl,
                                uint32_t audioSettings, const std::function<bool()>& stop = {},
                                const std::vector<SoundArea>* areas = nullptr);

/// @brief @p all as it is with @p shown on the map: a prop that is not there is silent, and the sound areas a state
///        turned on or off are so. The numbers of everything stay.
MapSoundSet shown_sounds(const MapSoundSet& all, const MapShown& shown);

/// @brief What the game's mix for "under water" does to a sound of the kind @p category, beside the normal mix.
void set_under_water(MapSoundDef& sound, const castlemist::extract::SoundMixes& mixes, uint64_t category);

/// The global audio settings script of the retail archive (`--audio-settings`).
inline constexpr uint32_t kAudioSettingsScript = 184774;

/// @brief Reads the content packs @p packBaseIds of @p dat, keeping only the objects read_map_content
///        looks at (map objects, prop sounds, weather sounds) and the bytes they need: a few MB, good
///        for every map of the archive. @p dat is only read. Uses @p threads threads, at low priority.
/// @param stop true gives up: the result is then empty.
/// @param areas gets the sound areas of every map (roughly 10 MB), when given.
castlemist::cntc::PackSet read_map_sound_packs(Gw2Dat& dat, const std::vector<uint32_t>& packBaseIds, unsigned threads,
                                               const std::function<bool()>& stop = {}, SoundAreaTable* areas = nullptr);

// ---- what a listener hears (pure) ----

/// @brief How much of @p sound goes into the echo at @p metres, on top of its volume there (0 .. 1).
float map_sound_echo(const MapSoundDef& sound, float metres);

/// @brief A spot that is heard.
struct HeardSpot {
    uint32_t spot = 0;       ///< index into MapSoundSet::spots, or ::sources; of joined places the nearest one
    bool joined = false;     ///< it stands for all places of its sound
    float metres = 0;        ///< what its curves go by: the distance, divided by the size of its thing where the sound says so
    float gain = 0;          ///< the sound's volume times its curves, 0 .. 1
    float pan = 0;           ///< -1 left .. 1 right
    float around = 0;        ///< 0 a point .. 1 all around
    float dull = 0, thin = 0;   ///< the two filters
    float pos[3] = {0, 0, 0};   ///< where it sounds from
    float away = 0;          ///< metres from the ear to there
};

/// @brief Every spot that reaches @p ear, the nearest first.
/// @param right the camera's right, unit length: gives the side.
/// @param ahead where the camera looks, unit length: many sounds are quieter beside and behind it.
/// @param hour the hour of the day, for the sounds that follow it.
/// @param states the decorations that were switched, by prop: the name of the state each is in.
std::vector<HeardSpot> hear_spots(const MapSoundSet& set, const float ear[3], const float right[3], const float ahead[3], float hour,
                                  const std::map<uint32_t, uint64_t>& states = {});

/// @brief The same for the sources: each from the nearest point of its shape, right here inside it. Under water only
///        those that sound there.
std::vector<HeardSpot> hear_sources(const MapSoundSet& set, const float ear[3], const float right[3], const float ahead[3], float hour,
                                    bool underwater);

/// @brief The point one sound for a row of places comes from: on the line between the two nearest of them, as near to
///        @p ear as that line gets.
void joined_place(const float ear[3], const float nearest[3], const float second[3], float out[3]);

/// @brief A bed sound that is heard.
struct HeardBed {
    uint32_t bed = 0;        ///< index into MapSoundSet::beds
    float gain = 0;          ///< 0 .. 1
};

/// @brief The named echo the heard beds turn on, as an index into MapSoundSet::rooms, or -1. The first of them wins.
int heard_room(const MapSoundSet& set, const std::vector<HeardBed>& beds);

/// The hours the two sky times of a map stand for: the day sounds are full from 6 to 20, the night ones from 21 to 4.
inline constexpr float kSoundDayHour = 12.0f, kSoundNightHour = 0.0f;

/// @brief The bed sounds heard now: those of the ear's side of the water, loops first, at most @p most. A sound that
///        follows the hour is as loud as its curve says at @p hour. One that does not goes by its name: a night one from
///        21 to 5, a day one in the other hours, dusk and dawn never.
std::vector<HeardBed> pick_heard_beds(const MapSoundSet& set, float hour, bool underwater, size_t most = 6);

/// @brief Follows the regions from tick to tick: their levels glide, so a border is crossed without a jump.
class AreaListener {
public:
    /// @p seconds since the last call. The first call starts at the levels of the place.
    void step(const MapSoundSet& set, const float ear[3], bool underwater, float seconds);
    /// The sounds of the regions that are heard, loops first and the loudest first (HeardBed::bed is an index into
    /// MapSoundSet::areaBeds).
    std::vector<HeardBed> beds(const MapSoundSet& set, float hour, size_t most = 24) const;
    /// The echo of the regions, as heard_room: that of the one heard most. A region can turn one on and play nothing.
    int room(const MapSoundSet& set) const;
    float map() const { return map_.at; }   ///< how much of the map's own beds is left
    int in() const { return in_; }          ///< the area the ear is in: index into MapSoundSet::areas, -1 = none
    void reset() { *this = {}; }
private:
    struct Now { SoundGlide outside, inside; };
    std::map<uint32_t, Now> now_;
    SoundGlide map_{1, 0};
    int in_ = -1;
    bool started_ = false;
};

/// @brief Which sounds of an ambience script are used and when: names[i] with loops[i] and files[i] (a key of the
///        files it plays). Of the letter sets a, b, c one is kept (a, else the first there is), and a loop that
///        plays the same files at the same time of day as an earlier one is dropped. The Unity importer's rule
///        (tools/unity, Ambience.PickSounds).
std::vector<std::pair<size_t, SoundTime>> pick_bed_sounds(const std::vector<std::string>& names, const std::vector<bool>& loops,
                                                          const std::vector<std::string>& files);

} // namespace castlemist::world
