/// @file
/// @brief A small mixer: many looping sounds at once on one output, each with its own
///        volume, left/right place and pitch. What the Map window's Sounds button plays with.
/// @ingroup media
///
/// LoopMix is the sample work alone: no device, so tests can listen to its numbers.
/// LoopPlayer runs a LoopMix on a thread of its own into one waveOut stream. It is
/// separate from the clip player (audio_player.h): both may sound together.

#ifndef GW2_LOOP_MIXER_H
#define GW2_LOOP_MIXER_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "castlemist/media/audio_player.h"

namespace castlemist::snd {

/// The most voices one LoopMix keeps wanted at once; set() drops the rest of its list.
constexpr size_t kMaxLoopVoices = 24;

/// @brief One of the clips a voice plays.
struct LoopTake {
    std::shared_ptr<const Pcm> pcm;
    float volume = 1;   ///< a linear gain of this clip alone
    float weight = 1;   ///< how likely it is picked beside the voice's other clips
};

/// @brief One sound to keep playing. A voice is known by its key: the next set() with the same
///        key moves its volume and place without starting it again.
struct LoopVoice {
    uint64_t key = 0;
    std::vector<LoopTake> takes;        ///< picked at random each time one ends (one take: always that)
    bool loop = true;                   ///< the clips follow each other without a pause; else waitMin..waitMax between them
    float waitMin = 0, waitMax = 0;     ///< seconds, for a sound that comes back now and then
    float pitchMin = 1, pitchMax = 1;   ///< the playback rate, picked once per clip start
    float gain = 1;                     ///< 0 .. 1
    float pan = 0;                      ///< -1 left .. 1 right
    bool flat = false;                  ///< plays as recorded (a bed that is all around): pan is not used
};

/// @brief Mixes the wanted voices. Volume and place glide to what set() asks (no clicks); a new
///        voice fades in, one that left the list fades out and is then forgotten. One thread at a time.
class LoopMix {
public:
    explicit LoopMix(unsigned sampleRate = 48000, uint32_t seed = 1);
    ~LoopMix();
    LoopMix(LoopMix&&) noexcept;
    LoopMix& operator=(LoopMix&&) noexcept;

    /// The voices that should sound from now on. Those with no usable clip are ignored.
    void set(const std::vector<LoopVoice>& voices);
    /// The next @p frames frames, interleaved left / right. Never louder than full scale.
    void render(int16_t* stereo, size_t frames);
    /// Voices still held: the wanted ones and those fading out.
    size_t voices() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// @brief Plays a LoopMix. Used from one thread (the window's); the mixing runs on its own.
class LoopPlayer {
public:
    enum class State { Stopped, Opening, Playing, NoDevice };

    LoopPlayer();
    ~LoopPlayer();   ///< stop()
    LoopPlayer(const LoopPlayer&) = delete;
    LoopPlayer& operator=(const LoopPlayer&) = delete;

    /// Starts the thread, which opens the sound device; nothing sounds until set(). Does nothing when started.
    void start();
    /// What should sound from now on (LoopMix::set). Kept for later when not started.
    void set(std::vector<LoopVoice> voices);
    /// Silence at once: the queued sound is thrown away, the device closed, the thread gone.
    void stop();
    /// NoDevice: no sound output could be opened, or it went away; it is tried again every two seconds.
    State state() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace castlemist::snd

#endif // GW2_LOOP_MIXER_H
