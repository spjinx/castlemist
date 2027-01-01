/// @file
/// @brief Plays one long piece at a time on a stream of its own: the music player's output.
/// @ingroup media
///
/// Separate from the viewers' clip player (audio_player.h), which stops its clip whenever
/// another entry is picked. Volume, place and pause change while it plays. The samples are
/// shared, never copied. Whoever owns it sees to it that the two do not sound together
/// (snd::on_clip_start).

#ifndef GW2_MUSIC_PLAYER_H
#define GW2_MUSIC_PLAYER_H

#include <cstddef>
#include <cstdint>
#include <memory>

#include "castlemist/media/audio_player.h"

namespace castlemist::snd {

/// @brief Hands out a piece block by block at a volume that glides: no clicks. No device.
class MusicFeed {
public:
    explicit MusicFeed(std::shared_ptr<const Pcm> pcm, size_t frame = 0, float volume = 1);
    /// The next @p frames frames into @p out, silence after the end. How many were the piece's.
    size_t render(int16_t* out, size_t frames);
    void set_volume(float volume);   ///< 0 .. 1; reached at the end of the next block
    /// From silence to full over @p seconds, or from where it is down to silence.
    void fade_in(double seconds);
    void fade_out(double seconds);
    bool faded_out() const { return fade_step_ < 0 && fade_ <= 0; }
    void seek(size_t frame);
    size_t frame() const { return frame_; }
    size_t frames() const;

private:
    std::shared_ptr<const Pcm> pcm_;
    size_t frame_ = 0;
    float volume_ = 1, target_ = 1;
    float fade_ = 1, fade_step_ = 0;   // on top of the volume; the step is for one frame
};

/// @brief The player. Used from one thread; the sound runs on another.
class MusicPlayer {
public:
    enum class State { Empty, Playing, Paused, Ended, NoDevice };

    MusicPlayer();
    ~MusicPlayer();
    MusicPlayer(const MusicPlayer&) = delete;
    MusicPlayer& operator=(const MusicPlayer&) = delete;

    /// Starts @p pcm at @p from seconds in place of what plays, over @p fade_in seconds. False when there is
    /// nothing to play.
    bool play(std::shared_ptr<const Pcm> pcm, double from = 0, double fade_in = 0);
    /// Goes down to silence in @p seconds and has then Ended. At once when it is not playing.
    void fade_out(double seconds);
    void pause();
    /// Plays on; after the end from the start, after NoDevice it tries the device again.
    void resume();
    /// Goes to a place, playing or paused as before; after the end it plays from there.
    void seek(double seconds);
    /// Silence, and the piece is let go of.
    void stop();
    void set_volume(float volume);   ///< 0 .. 1

    State state() const;
    double position() const;   ///< seconds, of what is heard now
    double duration() const;

    /// Every player from now on keeps time and state but opens no sound device: for tests and
    /// the screenshot tour. @p speed: how much faster than a clock it runs.
    static void set_silent(bool on, double speed = 1);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace castlemist::snd

#endif // GW2_MUSIC_PLAYER_H
