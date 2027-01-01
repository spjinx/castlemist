// audio_player.h -- decode a GW2 audio clip (MP3 via dr_mp3) and play it through
// the Windows waveOut API. Single-clip: starting a new clip stops the current one.
#ifndef GW2_AUDIO_PLAYER_H
#define GW2_AUDIO_PLAYER_H

#include <cstdint>
#include <cstddef>
#include <functional>
#include <vector>

namespace castlemist::snd {

/// @brief What a probe learned about a clip without playing it.
struct ClipInfo {
    bool          ok = false;
    unsigned      channels = 0;
    unsigned      sampleRate = 0;
    double        seconds = 0.0;
    const char*   codec = "unknown";
};

/// Decode just enough to report channels / sample rate / duration (no playback).
ClipInfo probe(const uint8_t* data, size_t size);

/// Decode `data` (an MP3/… audio file) and start playing it. Stops any current
/// playback first. Returns false if the audio could not be decoded.
bool play(const uint8_t* data, size_t size);

/// @brief A clip decoded to interleaved 16-bit PCM.
struct Pcm {
    std::vector<int16_t> samples;  ///< interleaved, `channels` per frame
    unsigned channels = 0;
    unsigned sampleRate = 0;
    double seconds() const {
        return channels && sampleRate ? static_cast<double>(samples.size() / channels) / sampleRate : 0.0;
    }
};

/// The most samples a decode keeps (512 MiB of 16-bit PCM, about 46 minutes of
/// 48 kHz stereo): a longer stream is cut there, not decoded whole into memory.
constexpr size_t kMaxDecodedSamples = size_t(1) << 28;

/// Decodes `data` as play() does, without touching the player: safe on any thread,
/// so a long clip can be decoded off the UI thread. Keeps at most `maxSamples`
/// (whole frames), and never more than kMaxDecodedSamples whatever is asked. False
/// if it could not be decoded.
bool decode(const uint8_t* data, size_t size, Pcm& out, size_t maxSamples = kMaxDecodedSamples);

namespace detail {
/// decode() under a ceiling of @p ceiling samples in place of kMaxDecodedSamples (never
/// above it): the tests' way to see the ceiling hold without a 512 MiB clip.
bool decode_with_ceiling(const uint8_t* data, size_t size, Pcm& out, size_t maxSamples, size_t ceiling);
} // namespace detail

/// Makes `pcm` fit for waveOut: drops a trailing partial frame; false when nothing is
/// left or its format is not one the device takes (1 to 8 channels, 1 Hz to 384 kHz,
/// at most kMaxDecodedSamples). play_decoded() asks it first.
bool fit_for_playback(Pcm& pcm);

/// Starts playing an already decoded clip (stops any current playback first), on
/// the thread that owns the player, as play() does. False if `pcm` is empty or the
/// device did not open.
bool play_decoded(Pcm&& pcm);

/// Stop playback and release the audio device. The decoded clip stays, so seek()
/// resumes it (the transport's Stop, then a scrub).
void stop();

/// stop(), and the decoded clip goes too: duration_seconds() is 0 and seek() fails
/// until the next play(). For when the clip's entry (or sound) is replaced, so a
/// scrub loads the new one rather than restarting the old.
void unload();

/// The player's playback generation. A caller that decodes a clip off the UI thread
/// reads it when the clip is asked for and starts the clip only if it is unchanged:
/// next_playback_generation() moves it on when the entry the clip was for is replaced,
/// so a decode still on its way then cannot put the old clip back. stop() and seek()
/// (a pause, a resume) leave it alone.
uint64_t playback_generation();
void next_playback_generation();

/// True while a clip is actively playing (auto-clears when it reaches the end).
bool is_playing();

/// Total duration of the clip decoded by the last play() call, in seconds (0 if
/// none). Available after play() even once playback has finished/stopped.
double duration_seconds();

/// Current playback head position in seconds (0 when idle). Clamped to duration.
double position_seconds();

/// Jump to `seconds` into the clip decoded by the last play() and resume playing
/// from there. Returns false if there is no decoded clip to seek. Used by the
/// preview seek bar (click/drag).
bool seek(double seconds);

/// The most voices play_voice() keeps at once.
constexpr size_t kMaxVoices = 8;

/// Starts @p pcm beside the clip above and the other voices: a short sound that plays once, on a
/// device of its own (Windows mixes them). Past kMaxVoices the oldest gives way. On the thread
/// that owns the player. False if @p pcm is not fit_for_playback() or the device did not open.
bool play_voice(Pcm&& pcm);

/// How many voices are still sounding.
size_t voices_playing();

/// Stops every voice. The clip of play() goes on.
void stop_voices();

/// @p heard is called when a clip or a video with sound starts in a viewer: the music player
/// pauses then. On the thread that starts it. {} takes it back.
void on_clip_start(std::function<void()> heard);
/// What play(), play_decoded(), seek() and the video player call.
void clip_starts();

/// Release the devices on shutdown.
void shutdown();

/// CASTLEMIST_SILENT=1: no sound device is opened. A clip then does not start; the Map window's sounds, a cutscene's
/// music and the music player run on against a clock.
bool silent();

} // namespace castlemist::snd

#endif // GW2_AUDIO_PLAYER_H
