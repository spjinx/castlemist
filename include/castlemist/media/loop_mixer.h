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
#include <optional>
#include <vector>

#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2_reverb.hpp"

namespace castlemist::snd {

/// The most voices one LoopMix keeps wanted at once; set() drops the rest of its list.
constexpr size_t kMaxLoopVoices = 160;
/// So many voices sound at once: with more, a sound that comes now and then leaves out its turn.
constexpr size_t kMaxSounding = 50;

/// @brief One of the clips a voice plays.
struct LoopTake {
    std::shared_ptr<const Pcm> pcm;   ///< null with an `id`: not read yet. It is waited for in silence, never replaced by another one
    float volume = 1;   ///< a linear gain of this clip alone
    float weight = 1;   ///< how likely it is picked beside the voice's other clips
    uint32_t id = 0;    ///< its file: what needs() asks for; 0 = no name
};

/// @brief One sound to keep playing. A voice is known by its key: the next set() with the same
///        key moves its volume and place without starting it again.
struct LoopVoice {
    uint64_t key = 0;
    std::vector<LoopTake> takes;        ///< all of its files: which one comes next is `order`'s
    int order = 0;                      ///< the iterate mode of SoundDeck::next
    bool loop = true;                   ///< the clips follow each other without a pause; else waitMin..waitMax between them
    float waitMin = 0, waitMax = 0;     ///< seconds, for a sound that comes back now and then
    bool waitFromStart = false;         ///< the wait runs from the start of a play, else from its end
    float pitchMin = 1, pitchMax = 1;   ///< the playback rate, drawn once per play
    int pitchBias = 0;                  ///< draw_between
    float volumeMin = 1, volumeMax = 1; ///< a gain drawn once per play, on top of `gain`
    int volumeBias = 0;
    float fadeIn = 0, fadeOut = 0;      ///< seconds: at the start of a play, and once the voice left the list. A very short one always is
    float waterGain = 1;                ///< under water (set_under_water): the volume there beside the one above
    float waterDull = 0;                ///< ... and how dull it gets: the game's low filter, 0 = clear, 0.6 cuts above 1.8 kHz
    float gain = 1;                     ///< 0 .. 1
    float pan = 0;                      ///< -1 left .. 1 right
    bool flat = false;                  ///< plays as recorded (a bed that is all around): pan is not used
    float send = 0;                     ///< how much of it goes into the echo, on top of `gain` (0 .. 1; set_reverb)
    float around = 0;                   ///< 0: a point at `pan` .. 1: as recorded, all around
    float dull = 0, thin = 0;           ///< the low and the high filter, 0 = clear. Under water its dullness joins the first
    uint32_t group = 0;                 ///< its kind: a play that comes now and then starts only while fewer than `groupMost` ...
    uint32_t groupMost = 0xFFFFFFFF;    ///< ... voices of the group sound. One that does not start is left out
    float begin = -1;                   ///< seconds into its clip where a new voice starts; < 0: a loop anywhere in it
    bool once = false;                  ///< one play, then silence for as long as it is wanted
};

/// The height a low filter of @p dull cuts at, in Hz (docs/research/gw2-engine-sound.md, chapter 3).
float dull_cutoff(float dull);
/// The height a high filter of @p thin cuts below, in Hz.
float thin_cutoff(float thin);
/// Two filters of one sound as one.
inline float join_filters(float a, float b) { return 1.0f - (1.0f - a) * (1.0f - b); }

/// @brief Mixes the wanted voices. Volume and place glide to what set() asks (no clicks); a new
///        voice fades in and one that left the list fades out, both by its own times. No file of a voice comes twice in
///        a row while it has another one, also when it went and came back. One thread at a time.
class LoopMix {
public:
    explicit LoopMix(unsigned sampleRate = 48000, uint32_t seed = 1);
    ~LoopMix();
    LoopMix(LoopMix&&) noexcept;
    LoopMix& operator=(LoopMix&&) noexcept;

    /// The voices that should sound from now on. Those with no usable clip are ignored.
    /// @param longest_fade seconds: no voice that left takes longer to fade out (a listener who went far away at once).
    void set(const std::vector<LoopVoice>& voices, float longest_fade = 3600);
    /// The files (LoopTake::id) that sound now or are due within the next seconds. The rest need not be in memory.
    std::vector<uint32_t> needs() const;
    /// The listener is under water: each voice goes to its `waterGain` and `waterDull` in @p seconds, and back.
    /// Before anything sounds it is so at once.
    void set_under_water(bool on, float seconds);
    /// The echo the voices' `send` goes into; none = off. Off, after its short fade, the samples are the
    /// same as if it had never been on. A changed echo is glided to (Reverb::set).
    void set_reverb(const std::optional<castlemist::audio::ReverbNumbers>& reverb);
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
    void set(std::vector<LoopVoice> voices, float longest_fade = 3600);
    /// LoopMix::needs, a moment ago. Empty while nothing plays.
    std::vector<uint32_t> needs() const;
    /// LoopMix::set_under_water. Kept over stop().
    void set_under_water(bool on, float seconds);
    /// The echo from now on (LoopMix::set_reverb). Kept over stop().
    void set_reverb(const std::optional<castlemist::audio::ReverbNumbers>& reverb);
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
