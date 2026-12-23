/// @file
/// @brief Volume and pitch for a decoded clip: a gain on the samples and a resample
///        that changes pitch and speed together, as a playback rate does.
/// @ingroup media
///
/// Pure sample work on a castlemist::snd::Pcm: no device, safe on any thread. The
/// sound script viewer applies a sound's volume and pitch with these before the clip
/// reaches the player. What the script's numbers mean (a linear gain, a rate ratio)
/// is the caller's reading; these functions take a gain and a ratio.

#ifndef GW2_AUDIO_TUNE_H
#define GW2_AUDIO_TUNE_H

#include <cstddef>

#include "castlemist/media/audio_player.h"

namespace castlemist::snd {

/// The playback rates resample_pitch() takes: two octaves down to two octaves up.
constexpr double kMinPitch = 0.25;
constexpr double kMaxPitch = 4.0;
/// The largest gain apply_gain() takes (louder than the file clips at the sample limits).
constexpr float kMaxGain = 4.0f;

/// Multiplies every sample by @p gain (clamped to 0 .. kMaxGain), saturating at the
/// 16-bit limits. A gain of 1 leaves the samples as they are.
void apply_gain(Pcm& pcm, float gain);

/// The frames a clip of @p frames has played at rate @p ratio (clamped to
/// kMinPitch .. kMaxPitch): ceil(frames / ratio), at least 1 for a clip that has any.
size_t pitched_frames(size_t frames, double ratio);

/// The input samples a decode may keep so that a resample at @p ratio stays within
/// @p ceiling samples (whole frames are the decoder's business): a slower rate makes
/// the clip longer, so it decodes less. Never above @p ceiling.
size_t samples_before_pitch(size_t ceiling, double ratio);

/// Plays @p pcm at rate @p ratio (clamped to kMinPitch .. kMaxPitch) by linear
/// interpolation: above 1 higher and shorter, below 1 lower and longer; the sample
/// rate stays. The result keeps at most @p ceiling samples (whole frames) and never
/// more than kMaxDecodedSamples; a longer one is cut there. A ratio of 1 leaves the
/// clip as it is. False when @p pcm holds no whole frame.
bool resample_pitch(Pcm& pcm, double ratio, size_t ceiling = kMaxDecodedSamples);

/// Drops the first @p seconds of @p pcm (a start offset). An offset at or past the end
/// wraps around the clip's length, so something always plays; a negative or NaN one
/// leaves the clip as it is.
void trim_start(Pcm& pcm, double seconds);

/// Plays @p pcm @p times in a row (a loop the preview can show): the result keeps at
/// most @p ceiling samples (whole frames, never more than kMaxDecodedSamples) and holds
/// fewer repeats when they do not fit. @p times below 2 leaves the clip as it is.
/// @return how many times the clip is in the result.
unsigned repeat(Pcm& pcm, unsigned times, size_t ceiling = kMaxDecodedSamples);

/// A linear fade in over the first @p inSeconds and a linear fade out over the last
/// @p outSeconds. Each is held to half the clip, so the two never overlap. Zero,
/// negative or NaN: no fade on that side.
void apply_fades(Pcm& pcm, double inSeconds, double outSeconds);

} // namespace castlemist::snd

#endif // GW2_AUDIO_TUNE_H
