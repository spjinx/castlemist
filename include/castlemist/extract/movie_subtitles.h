/// @file
/// @brief The subtitles of a Bink movie: which cinematic plays it, when each line is on
///        screen, and what its text is (readable, locked, or not there at all).
/// @ingroup extract
///
/// A movie carries no text of its own. The CINP that plays it does: the sequence that
/// names the movie holds a text group whose triggers load a line and whose flag track
/// shows and hides it (docs/research/gw2-bink-video.md). A line's words are either in
/// the CINP itself or in the string tables, reached through the line's voice id. A
/// string-table record can be encrypted; without its key the line is Locked, and this
/// reader says so and never returns text for it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/extract/cinematic_view.h"
#include "castlemist/extract/media_types.h"

namespace castlemist::extract {

/// One stretch of a sequence during which a text resource is on screen.
struct MovieCue {
    double from = 0.0, to = 0.0;  ///< seconds into the sequence, to > from
    int text = -1;                ///< index into CinematicView::text
};

/// When sequence @p sequence of @p view shows its lines, in time order.
///
/// A trigger loads a line; the group's flag keys (a 0/1 step curve) show it. While the
/// flag is on, the line shown is the last one loaded. Most movies switch the flag on once
/// and never off, so a line then has a start and no end of its own: it lasts until the
/// next line, for subtitle_hold() seconds at most. The hold is Castlemist's choice (the
/// file does not say): it is longer than all but one of the ends the scenes do store.
std::vector<MovieCue> movie_cues(const CinematicView& view, int sequence);
/// The longest a line of @p chars characters stays up when nothing ends it.
double subtitle_hold(size_t chars);

/// Where a sequence plays a movie: from when the movie's group is switched on (0 with no
/// flag) until it is switched off. The movie's own time 0 is @ref from.
struct MovieUse {
    int sequence = -1;
    double from = 0.0, to = 0.0;
};
/// The sequences of @p view that play one of @p fileIds, each once.
std::vector<MovieUse> movie_uses(const CinematicView& view, const std::vector<uint32_t>& fileIds);

/// What a line's words are.
struct SubtitleText {
    enum class State {
        Readable,
        Locked,   ///< the string is in the archive, encrypted, and its key is not loaded
        Missing,  ///< no text in the scene and no string found for it
    };
    State state = State::Missing;
    std::wstring text;  ///< Readable only
};

struct MovieSubtitles {
    uint32_t cinp = 0;                ///< base id of the cinematic that plays the movie; 0 = none found
    std::vector<SubtitleLine> lines;  ///< the readable lines, in time order
    size_t locked = 0;                ///< lines whose text is encrypted
    size_t missing = 0;               ///< lines with no text to be found
    bool complete = true;             ///< false when the search was stopped or the archive did not open
};

/// The lines shown while @p view plays the movie as @p use says, timed from the movie's
/// first frame. Each text is asked of @p text once.
MovieSubtitles movie_subtitles(const CinematicView& view, const MovieUse& use,
                               const std::function<SubtitleText(const CinematicText&)>& text);

/// Finds the cinematic among @p cinpBases (base ids) that plays the movie known by
/// @p fileIds, and reads its lines. When several places play it, the one with the most
/// readable lines is taken, then the one with the most locked ones. The
/// words come from the string tables loaded now where they resolve (the
/// app's text language), else from the cinematic. Reads the archive: run it on a worker.
/// @p stop is asked between files; true ends the search with `complete` false.
MovieSubtitles find_movie_subtitles(const std::string& datPath, const std::vector<uint32_t>& cinpBases,
                                    const std::vector<uint32_t>& fileIds, const std::function<bool()>& stop = {});
/// The same when the scene is already at hand: @p cinp is a CINP's bytes, @p sequence the
/// one that plays the movie (-1: whichever does).
MovieSubtitles scene_movie_subtitles(const std::string& datPath, const std::vector<uint8_t>& cinp,
                                     const std::vector<uint32_t>& fileIds, int sequence = -1);

/// The line on screen at @p seconds, or -1. Lines may overlap: the last to start wins.
int subtitle_at(const std::vector<SubtitleLine>& lines, double seconds);

} // namespace castlemist::extract
