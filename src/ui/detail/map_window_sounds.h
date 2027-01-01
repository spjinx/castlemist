/// @file
/// @brief What the Map window's Sounds button plays: the looping sounds of the props near the
///        camera, the sound areas around it and the map's ambience (world/map_sound_set.h), mixed by snd::LoopPlayer.
///
/// All reading and decoding runs on one worker thread of the window (its generation stops it, as
/// every worker of map_window_loader.h); the window only picks what is near, ten times a second.
/// Every function here runs on the UI thread.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/media/loop_mixer.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/world/echo_scan.h"
#include "castlemist/world/map_sound_set.h"
#include "castlemist/world/sound_choice.h"
#include "castlemist/world/sound_walls.h"
#include "castlemist/world/water_body.h"
#include "castlemist/world/world_scene.h"

namespace castlemist::ui {

/// What is known about a map's sounds.
enum class MapWinSoundState {
    Unasked,    ///< nothing was read yet
    NoIndex,    ///< the file list is not there yet, so the content packs cannot be found
    Reading,
    None,       ///< the map has no sound of its own
    Failed,     ///< none was found, and some of what names them could not be read
    Ready,
};

/// @brief The Sounds button's tooltip for @p state.
std::wstring mapwin_sound_tip(MapWinSoundState state);
/// @brief Whether the Sounds button can be pressed: greyed only once it is known to be of no use.
bool mapwin_sound_enabled(MapWinSoundState state);
/// @brief What reading a map's sounds came to. @p failed: something they are found with could not be read.
MapWinSoundState mapwin_sound_result(const castlemist::world::MapSoundSet& set, bool failed);
/// @brief The Sounds toggle a new window starts with from the saved MapWindowSounds preference: off when
///        unset, so nothing plays that was not asked for.
bool mapwin_sounds_from_pref(std::optional<unsigned long> stored);
/// @brief The Echo switch's tooltip. @p sounds: the Sounds switch is on.
std::wstring mapwin_echo_tip(bool sounds);
/// @brief The Walls switch's tooltip. @p sounds: the Sounds switch is on.
std::wstring mapwin_walls_tip(bool sounds);
/// @brief The Walls toggle a new window starts with from the saved MapWindowWalls preference: on when unset, as in the game.
bool mapwin_walls_from_pref(std::optional<unsigned long> stored);
/// @brief What the status line says of the echo now: ", echo: Cave", ", echo rings 1.8 s", ", no echo here".
///        @p room: the named echo that is on, "" = the place's own.
std::wstring mapwin_echo_status(const std::string& room, const std::optional<castlemist::audio::ReverbNumbers>& echo);

/// @brief What the status line says of the sound area the camera is in: ", area Waterfall Wall 01", by its number when
///        its name is not known.
std::wstring mapwin_area_status(const castlemist::world::SoundArea& area);

/// @brief Where the listener is.
struct MapWinEar {
    float pos[3] = {0, 0, 0}, right[3] = {1, 0, 0};
    float ahead[3] = {0, 1, 0};   ///< where the camera looks
    bool night = false;
    bool hidden = false;    ///< the window is minimised or not shown: silence
};

/// @brief A decoration the user switched, for its sounds: the state it is in, and the clip it plays now.
struct MapWinSwitched {
    uint32_t prop = 0;      ///< index into WorldScene::props
    uint64_t state = 0;     ///< WorldPropState::token
    uint64_t clip = 0;      ///< the clip's token; 0: none
    float seconds = 0, duration = 0;
};

/// @brief One sound the listener hears, from any of the lists of a map.
struct MapWinVoice {
    uint64_t key = 0;               ///< its upper half says of which list it is, or that it stands for a row of places
    uint32_t sound = 0;             ///< index into MapSoundSet::sounds
    uint32_t prop = UINT32_MAX;     ///< the thing it comes from
    bool flat = false;              ///< all around: no place, no walls
    castlemist::world::HeardSpot at;
};
/// @brief All that reaches the listener: the things near them, the sources, and the beds.
std::vector<MapWinVoice> mapwin_voices(const castlemist::world::MapSoundSet& set, const std::vector<castlemist::world::HeardSpot>& spots,
                                       const std::vector<castlemist::world::HeardSpot>& sources, const std::vector<castlemist::world::HeardBed>& beds,
                                       const std::vector<castlemist::world::HeardBed>& areaBeds, float hour);
/// @brief @p v for the mixer, without its files. @p dull: what walls and water do to it. @p woke: SoundChoice::woke.
castlemist::snd::LoopVoice mapwin_loop_voice(const castlemist::world::MapSoundSet& set, const MapWinVoice& v, float dull, bool woke);

/// @brief The rays to the sounds, on a thread of their own: a map with much collision must not hold up the window.
class MapWinWalls {
public:
    MapWinWalls();
    ~MapWinWalls();
    MapWinWalls(const MapWinWalls&) = delete;
    MapWinWalls& operator=(const MapWinWalls&) = delete;
    struct Ask {
        std::shared_ptr<const castlemist::world::WorldScene> scene;
        std::shared_ptr<const castlemist::world::MapSoundSet> set;
        std::shared_ptr<const castlemist::world::CollisionIndex> place;   ///< null while it is built
        const castlemist::world::WaterBody* water = nullptr;              ///< lives as long as this
        float ear[3] = {0, 0, 0};
        std::vector<castlemist::world::WallTarget> targets;
    };
    /// One more step, once the last one is done. The first call starts the thread.
    void ask(Ask ask);
    std::map<uint64_t, float> dull() const;   ///< SoundWalls::dull of the last step
    /// Forgets everything.
    void clear();
    /// No ray is on its way while this is held: for a change of the collision.
    std::unique_lock<std::mutex> hold();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// @brief How loud a switched decoration's single sounds are @p metres away: the game's range for a sound without one.
float mapwin_piece_gain(float metres);

/// @brief The most seconds a sound that is left behind takes to fade out, for a listener who went @p metres in @p seconds:
///        its own time while they walk, next to none after a jump to another place.
float mapwin_longest_fade(float metres, float seconds);

class MapWinSounds {
public:
    MapWinSounds(uint64_t gen, uint64_t archive);
    ~MapWinSounds();   ///< silence at once
    MapWinSounds(const MapWinSounds&) = delete;
    MapWinSounds& operator=(const MapWinSounds&) = delete;

    /// Finds out which sounds the map has, on the worker (once; asked again while the file list is missing).
    void read(std::shared_ptr<const castlemist::world::WorldScene> scene, std::shared_ptr<Gw2Dat> dat);
    void set_on(bool on);
    bool on() const { return on_; }
    /// What is on the map now: a prop that is not there is silent, and some states turn sound areas on or off.
    void set_shown(const castlemist::world::MapShown& shown);
    /// The Echo switch: off, every sound is as without it. @p place: what the rays go against, null while it is built.
    void set_echo(bool on, std::shared_ptr<const castlemist::world::CollisionIndex> place);
    /// The Walls switch: off, no wall and no water makes a sound dull.
    void set_walls(bool on);
    /// Held while the collision given to set_echo changes.
    std::unique_lock<std::mutex> hold_place() { return walls_.hold(); }
    /// Every frame: picks what is heard from @p ear at most ten times a second. @p switched: the decorations not as they
    /// were placed, the last one first: a lamp hums only while it is on, and clicks as it goes on.
    void tick(const MapWinEar& ear, const std::vector<MapWinSwitched>& switched = {});
    MapWinSoundState state() const;
    /// For the status line, "" when off: "12 sounds near", "reading sounds...", "no sound device".
    std::wstring status() const;

    struct Shared;
private:
    std::shared_ptr<Shared> shared_;
    castlemist::snd::LoopPlayer player_;
    uint64_t archive_;
    bool on_ = false, started_ = false;
    std::shared_ptr<const castlemist::world::WorldScene> scene_;
    std::string path_;               ///< of the archive
    std::map<uint32_t, std::unique_ptr<ModelSounds>> pieces_;   ///< the switched decorations' single sounds, by prop
    void hear_pieces(const MapWinEar& ear, const std::vector<MapWinSwitched>& switched);
    castlemist::world::SoundChoice choice_;
    castlemist::world::AreaListener areas_;
    castlemist::world::WaterBody water_;
    bool wallsOn_ = true;
    MapWinWalls walls_;              ///< after water_: it goes first
    bool under_water(const float p[3]) const;
    float last_[3] = {0, 0, 0};      ///< where the listener was at the last pick
    std::wstring areaText_;
    size_t heard_ = 0;
    std::optional<castlemist::world::MapShown> shown_;
    std::shared_ptr<const castlemist::world::MapSoundSet> all_, there_;   ///< what was read, and that with shown_ applied
    // The echo.
    bool echoOn_ = false;
    std::shared_ptr<const castlemist::world::CollisionIndex> place_;
    std::optional<castlemist::world::EchoScan> scan_;
    std::wstring echoText_;
    void hear_echo(const castlemist::world::MapSoundSet& set, const MapWinEar& ear, const std::vector<castlemist::world::HeardBed>& beds);
    std::chrono::steady_clock::time_point lastPick_{}, lastAsk_{};
};

} // namespace castlemist::ui
