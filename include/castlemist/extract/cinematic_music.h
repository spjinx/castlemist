/// @file
/// @brief The music of a cutscene: what its audio track starts, and which of it is on at a time.
/// @ingroup extract
///
/// A trigger of an `audio` group names a program of the sound script the group brings, and that program calls
/// PlayMusic(list, rank) or StopMusic (docs/research/gw2-cinematic-tracks.md, "Music"). Or it names a plain sound of
/// the kind `music`.
#pragma once

#include "castlemist/extract/cinematic_view.h"
#include "castlemist/extract/sound_code.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace castlemist::extract {

/// One start or stop of music.
struct CinematicMusicCue {
    double at = 0;           ///< seconds into the sequence
    uint64_t list = 0;       ///< the music list's name in the sound settings; 0 = stop
    int rank = 0;
    int from = 0;            ///< the group it is of: a new list takes the place of the same group's last one
    bool all = false;        ///< a stop for every group
    uint32_t script = 0;     ///< not a list but a sound: the script that has it, ...
    int sound = -1;          ///< ... its place there, and
    float volume = 1;        ///< what the program turned it down or up to
};

/// @brief The cues of sequence @p sequence, by time.
/// @param script a sound script's programs by its file id; null when the file is none.
std::vector<CinematicMusicCue> cinematic_music(const CinematicView& view, int sequence, const std::function<const SoundRunSet*(uint32_t)>& script);

/// @brief The cue that is heard at @p time, -1 = none: the highest rank, and of equal ones the newest.
/// @param over whether a cue's list has come to its end by then; may be empty.
int cinematic_music_at(const std::vector<CinematicMusicCue>& cues, double time, const std::function<bool(size_t cue)>& over = {});

} // namespace castlemist::extract
