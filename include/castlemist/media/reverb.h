/// @file
/// @brief Echo for decoded sound, from the game's own numbers (native/gw2_reverb.hpp).
/// @ingroup media
///
/// The game hands these numbers to FMOD's reverb, whose inside is not known. This is a
/// plain reverb of our own that keeps what the numbers say: how loud the echo is, how long
/// it rings, how fast its high part dies, when the first reflections and the late echo come.
/// So it comes near the game's sound and is not the same.
///
/// Not used: density, and the four numbers of the repeating echo (no code that plays it was
/// found in the client; docs/research/gw2-sound-echo.md).
///
/// Pure sample work: no device, safe on any thread, one thread at a time per object.

#ifndef GW2_REVERB_H
#define GW2_REVERB_H

#include <cstddef>
#include <memory>

#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2_reverb.hpp"

namespace castlemist::snd {

/// @brief A reverb that runs along with a live mix: one channel in, two out.
class Reverb {
public:
    explicit Reverb(unsigned sampleRate);
    ~Reverb();
    Reverb(Reverb&&) noexcept;
    Reverb& operator=(Reverb&&) noexcept;

    /// The echo from now on, held to the game's limits. The first call sets it at once; a later
    /// one glides there in about a quarter of a second, so walking from room to room does not click.
    void set(const castlemist::audio::ReverbNumbers& numbers);
    /// Adds the echo of @p mono to @p stereo (interleaved, @p frames frames), times @p gain.
    void process(const float* mono, float* stereo, size_t frames, float gain = 1.0f);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// The longest echo apply_reverb() lets ring after a clip.
constexpr double kMaxReverbTail = 10.0;

/// How long the echo of @p numbers rings after a clip ends, in seconds (at most kMaxReverbTail).
double reverb_tail(const castlemist::audio::ReverbNumbers& numbers);

/// @brief Adds the echo to a whole clip: it becomes stereo and longer by reverb_tail().
/// @param send how much of the sound goes into the echo (a linear gain). 0 or less leaves the clip as it is.
/// @param ceiling the most samples the result keeps; the tail is cut to fit.
/// @return whether the clip was changed.
bool apply_reverb(Pcm& pcm, const castlemist::audio::ReverbNumbers& numbers, float send, size_t ceiling = kMaxDecodedSamples);

} // namespace castlemist::snd

#endif // GW2_REVERB_H
