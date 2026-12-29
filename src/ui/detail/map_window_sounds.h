/// @file
/// @brief What the Map window's Sounds button plays: the looping sounds of the props near the
///        camera and the map's ambience (world/map_sound_set.h), mixed by snd::LoopPlayer.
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
#include <optional>
#include <string>
#include <vector>

#include "castlemist/media/loop_mixer.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/map_sound_set.h"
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

/// @brief Where the listener is.
struct MapWinEar {
    float pos[3] = {0, 0, 0}, right[3] = {1, 0, 0};
    bool night = false;
    bool hidden = false;    ///< the window is minimised or not shown: silence
};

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
    /// Every frame: picks what is heard from @p ear at most ten times a second.
    void tick(const MapWinEar& ear);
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
    std::vector<uint32_t> near_;     ///< the spots given to the player last (sorted)
    size_t heard_ = 0;
    std::chrono::steady_clock::time_point lastPick_{}, lastAsk_{};
};

} // namespace castlemist::ui
