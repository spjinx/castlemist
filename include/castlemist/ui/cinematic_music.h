/// @file
/// @brief Plays a cutscene's music under its voices, for the cinematic viewer's 3D tab and for films.
/// @ingroup ui
///
/// What starts when is castlemist/extract/cinematic_music.h; how a list plays is the game's rule
/// (docs/research/gw2-engine-sound.md, chapter 8). Reading and decoding run on a thread of their own.
#pragma once

#include "castlemist/extract/cinematic_music.h"
#include "castlemist/extract/cinematic_view.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/media/loop_mixer.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::ui::shell {

/// A story line takes the music so many dB down, in so many seconds, and lets it back in so many.
inline constexpr float kLineDuckDb = -3.0f, kLineDuckIn = 0.25f, kLineDuckOut = 1.0f;
/// The game turns the music so many dB down while a film plays (the mix `cinematics`); the film itself stays.
inline constexpr float kFilmMusicDb = -3.0f;
/// @brief Moves @p duck, 0 .. 1 of the way down, by @p seconds, and gives the gain of the music.
float line_duck(float& duck, bool speaking, float seconds);

/// The music of one sequence, read and decoded.
struct CinematicScore {
    struct Piece {
        std::shared_ptr<const castlemist::snd::Pcm> pcm;   ///< null: it did not read, or it is not there yet
        float volume = 1, fade_in = 0, fade_out = 0;
        float first = 0, between = 0;    ///< seconds of silence before it, and between two plays
        bool once = false;               ///< it plays once, then the music below it comes back
        bool loops = false;              ///< again and again without a gap
    };
    std::vector<castlemist::extract::CinematicMusicCue> cues;
    std::vector<Piece> pieces;           ///< by cue
    /// What sounds at @p time, for a LoopMix. @p run: another number for each time it starts anew (a seek).
    std::optional<castlemist::snd::LoopVoice> voice_at(double time, float gain, uint32_t run) const;
};

/// @brief One for each stage. On the window's thread.
class CinematicMusic {
public:
    CinematicMusic();
    ~CinematicMusic();   ///< silence at once
    CinematicMusic(const CinematicMusic&) = delete;
    CinematicMusic& operator=(const CinematicMusic&) = delete;

    /// Starts to read the music of a sequence.
    void open(std::shared_ptr<const castlemist::extract::CinematicView> view, int sequence, const std::string& dat_path);
    /// Silence, and all is forgotten.
    void close();
    /// While it plays, every frame. @p speaking: a line is heard now. @p seconds since the last frame. @p volume: 0 = muted.
    void follow(double time, bool speaking, float seconds, float volume = 1);
    /// The time jumped: what sounds goes at once, and it starts anew at the new place.
    void jumped();
    /// It was paused: silent soon. @p ended: the scene is over, so it fades out by its own time.
    void pause(bool ended);
    /// Lets go of the sound device, once pause() is some seconds ago.
    void rest();

    // ---- for tests ----
    /// Music read elsewhere, in place of open().
    void give(std::shared_ptr<const CinematicScore> score);
    /// Told what the player is told: the voices, and the longest time those that left may fade.
    std::function<void(const std::vector<castlemist::snd::LoopVoice>&, float longest)> heard;

private:
    struct Shared;
    void tell(std::vector<castlemist::snd::LoopVoice> voices, float longest);
    std::shared_ptr<Shared> shared_;
    castlemist::snd::LoopPlayer player_;
    uint32_t run_ = 1;
    float duck_ = 0;          ///< 0 .. 1
    float cut_ = 0;           ///< seconds: what left goes at once for so long
    bool on_ = false;         ///< the player was started
    bool sounds_ = false;     ///< music is on: the music window was told to pause
};

/// @brief A film (a Bink video) inside the scene that plays it.
struct FilmScene {
    int sequence = -1;       ///< -1: the scene does not play it
    double from = 0;         ///< where in the sequence the film's first picture is
    std::vector<std::pair<double, double>> lines;   ///< when a line is on, in the sequence's time
    bool speaking(double time) const;
};
/// @brief Where @p view plays the film known by @p files, in sequence @p sequence (-1: the first that does).
FilmScene film_scene(const castlemist::extract::CinematicView& view, const std::vector<uint32_t>& files, int sequence = -1);

/// @brief The music a scene plays beside its film. The film's own sound holds voices and noises, not this music. On the window's thread.
class FilmMusic {
public:
    /// Starts to read the music of the scene that plays the film known by @p files.
    void open(std::shared_ptr<const castlemist::extract::CinematicView> view, const std::vector<uint32_t>& files, int sequence, const std::string& dat_path);
    void close();
    /// The film now.
    struct Now {
        bool playing = false;
        bool ended = false;     ///< it came to its end, and was not just paused
        double at = 0;          ///< seconds into the film
        float volume = 1;       ///< of the film's player: 0 = muted
    };
    /// Every few milliseconds while the film is open. @p clock: seconds that go on by themselves.
    void step(const Now& now, double clock);
    CinematicMusic& music() { return music_; }

private:
    CinematicMusic music_;
    FilmScene scene_;
    bool played_ = false;       ///< it did at the last step
    double last_ = 0;           ///< the clock then
    double ahead_ = 0;          ///< the film's time less the clock when this run began
    double rest_at_ = -1;       ///< when the sound device can go
};

} // namespace castlemist::ui::shell
