/// @file
/// @brief Tests for the audio player's and video player's probe/reject paths.
///
/// Playback itself needs a sound device and a real clip, so what is checked
/// here is the half that runs on every entry the user clicks: deciding whether
/// a buffer is playable at all, and staying inert when it is not.

#include "test_framework.h"

#include "castlemist/media/audio_player.h"
#include "castlemist/media/audio_tune.h"
#include "castlemist/media/video_player.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

CM_TEST(audio, probing_garbage_reports_failure_rather_than_guessing) {
    std::vector<uint8_t> junk(4096, 0x5A);
    castlemist::snd::ClipInfo info = castlemist::snd::probe(junk.data(), junk.size());
    CHECK_FALSE(info.ok);
    CHECK_EQ(info.channels, 0u);
    CHECK_EQ(info.sampleRate, 0u);
}

CM_TEST(audio, probing_an_empty_buffer_is_safe) {
    castlemist::snd::ClipInfo info = castlemist::snd::probe(nullptr, 0);
    CHECK_FALSE(info.ok);

    std::vector<uint8_t> empty;
    CHECK_FALSE(castlemist::snd::probe(empty.data(), empty.size()).ok);
}

// An MP3 frame header alone is not a decodable clip; accepting it would leave
// the transport showing a duration for something that will never play.
CM_TEST(audio, a_bare_frame_sync_is_not_a_playable_clip) {
    std::vector<uint8_t> stub{0xFF, 0xFB, 0x90, 0x00};
    stub.resize(64, 0);
    CHECK_FALSE(castlemist::snd::probe(stub.data(), stub.size()).ok);
}

CM_TEST(audio, playing_garbage_fails_and_leaves_the_player_idle) {
    std::vector<uint8_t> junk(1024, 0x11);
    CHECK_FALSE(castlemist::snd::play(junk.data(), junk.size()));
    CHECK_FALSE(castlemist::snd::is_playing());
    CHECK_NEAR(castlemist::snd::position_seconds(), 0.0, 1e-9);
}

CM_TEST(audio, seeking_with_no_clip_loaded_fails) {
    castlemist::snd::stop();
    CHECK_FALSE(castlemist::snd::seek(1.0));
}

namespace {

/// MPEG-1 Layer III frames (128 kbit/s, 44.1 kHz, stereo) that hold silence: a clip
/// dr_mp3 decodes, 1152 frames each.
std::vector<uint8_t> silent_mp3(size_t frames) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
        out.insert(out.end(), hdr, hdr + 4);
        out.insert(out.end(), 413, uint8_t(0));
    }
    return out;
}

} // namespace

// A long stream is cut at the bound while it decodes, never decoded whole first.
CM_TEST(audio, a_decode_keeps_at_most_what_it_is_allowed) {
    const std::vector<uint8_t> clip = silent_mp3(40);
    castlemist::snd::Pcm whole;
    CHECK(castlemist::snd::decode(clip.data(), clip.size(), whole));
    CHECK_EQ(whole.channels, 2u);
    CHECK_EQ(whole.sampleRate, 44100u);
    CHECK(whole.samples.size() > 20000);
    castlemist::snd::Pcm cut;
    CHECK(castlemist::snd::decode(clip.data(), clip.size(), cut, 1001));
    CHECK(cut.samples.size() > 0 && cut.samples.size() <= 1001);
    CHECK_EQ(cut.samples.size() % 2, size_t(0));
    castlemist::snd::Pcm none;
    CHECK_FALSE(castlemist::snd::decode(clip.data(), clip.size(), none, 1));   // less than one frame
    CHECK(none.samples.empty());
}

// tests/data/audio/sine_440_stereo.ogg: one second of a 440 Hz sine, 48 kHz stereo,
// made with ffmpeg's libvorbis (synthetic; no game data).
CM_TEST(audio, a_vorbis_decode_stops_at_its_bound_on_a_whole_frame) {
    std::ifstream in(std::string(CM_TEST_DATA_DIR) + "/audio/sine_440_stereo.ogg", std::ios::binary);
    const std::vector<uint8_t> clip((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(clip.size() > 1000);
    castlemist::snd::Pcm whole;
    CHECK(castlemist::snd::decode(clip.data(), clip.size(), whole));
    CHECK_EQ(whole.channels, 2u);
    CHECK_EQ(whole.sampleRate, 48000u);
    CHECK(whole.samples.size() / 2 > 40000 && whole.samples.size() / 2 <= 49000);
    // Inside the first 4096-frame block, and inside a later one: exactly the whole
    // frames below the bound, and the same samples as the whole decode.
    for (const size_t cap : {size_t(1001), size_t(2 * 4096 * 2 + 77)}) {
        castlemist::snd::Pcm cut;
        CHECK(castlemist::snd::decode(clip.data(), clip.size(), cut, cap));
        CHECK_EQ(cut.samples.size(), cap - cap % 2);
        CHECK(cut.samples.size() <= whole.samples.size() &&
              std::equal(cut.samples.begin(), cut.samples.end(), whole.samples.begin()));
    }
    // A bound past the ceiling is the ceiling: what is kept never passes it.
    castlemist::snd::Pcm big;
    CHECK(castlemist::snd::decode(clip.data(), clip.size(), big, ~size_t(0)));
    CHECK_EQ(big.samples.size(), whole.samples.size());
}

namespace {

std::vector<uint8_t> sine_ogg() {
    std::ifstream in(std::string(CM_TEST_DATA_DIR) + "/audio/sine_440_stereo.ogg", std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

} // namespace

// The ceiling holds whatever a caller asks for: under a ceiling smaller than the clip,
// a decode asked for everything stops at the ceiling (whole frames), and the buffer it
// grew never asked for more than that (libstdc++'s reserve(n) holds exactly n, so a
// doubling past the bound would show as capacity above it).
CM_TEST(audio, a_decode_stops_at_the_ceiling_whatever_is_asked) {
    const std::vector<uint8_t> ogg = sine_ogg();
    const std::vector<uint8_t> mp3 = silent_mp3(40);
    castlemist::snd::Pcm wholeOgg, wholeMp3;
    CHECK(castlemist::snd::decode(ogg.data(), ogg.size(), wholeOgg));
    CHECK(castlemist::snd::decode(mp3.data(), mp3.size(), wholeMp3));
    for (const std::vector<uint8_t>* clip : {&ogg, &mp3}) {
        const size_t whole = clip == &ogg ? wholeOgg.samples.size() : wholeMp3.samples.size();
        for (const size_t ceiling : {size_t(1001), size_t(16461)}) {
            CHECK(ceiling < whole);
            castlemist::snd::Pcm cut;
            CHECK(castlemist::snd::detail::decode_with_ceiling(clip->data(), clip->size(), cut, ~size_t(0), ceiling));
            CHECK_EQ(cut.samples.size(), ceiling - ceiling % 2);
            CHECK(cut.samples.capacity() <= ceiling);
            // A smaller ask than the ceiling still wins.
            castlemist::snd::Pcm less;
            CHECK(castlemist::snd::detail::decode_with_ceiling(clip->data(), clip->size(), less, 500, ceiling));
            CHECK_EQ(less.samples.size(), size_t(500));
        }
        // A ceiling above the clip keeps it whole.
        castlemist::snd::Pcm all;
        CHECK(castlemist::snd::detail::decode_with_ceiling(clip->data(), clip->size(), all, ~size_t(0), whole + 1000));
        CHECK_EQ(all.samples.size(), whole);
    }
}

CM_TEST(audio, a_clip_for_the_device_is_whole_frames_of_a_format_it_takes) {
    castlemist::snd::Pcm p;
    p.channels = 2;
    p.sampleRate = 44100;
    p.samples.assign(7, 0);
    CHECK(castlemist::snd::fit_for_playback(p));
    CHECK_EQ(p.samples.size(), size_t(6));
    castlemist::snd::Pcm half = p;
    half.samples.assign(1, 0);
    CHECK_FALSE(castlemist::snd::fit_for_playback(half));
    castlemist::snd::Pcm many = p;
    many.channels = 9;
    CHECK_FALSE(castlemist::snd::fit_for_playback(many));
    castlemist::snd::Pcm still = p;
    still.sampleRate = 0;
    CHECK_FALSE(castlemist::snd::fit_for_playback(still));
    castlemist::snd::Pcm fast = p;
    fast.sampleRate = 400000;
    CHECK_FALSE(castlemist::snd::fit_for_playback(fast));
}

// ------------------------------------------------------------ volume, pitch --

namespace {
castlemist::snd::Pcm ramp(unsigned channels, size_t frames) {
    castlemist::snd::Pcm p;
    p.channels = channels;
    p.sampleRate = 48000;
    for (size_t f = 0; f < frames; ++f)
        for (unsigned c = 0; c < channels; ++c) p.samples.push_back(static_cast<int16_t>(f * 10 + c));
    return p;
}
} // namespace

CM_TEST(audio, a_gain_scales_and_saturates) {
    castlemist::snd::Pcm p;
    p.channels = 1;
    p.sampleRate = 48000;
    p.samples = {1000, -1000, 30000, -30000, 0};
    castlemist::snd::Pcm half = p;
    castlemist::snd::apply_gain(half, 0.5f);
    CHECK(half.samples == std::vector<int16_t>({500, -500, 15000, -15000, 0}));
    castlemist::snd::Pcm loud = p;
    castlemist::snd::apply_gain(loud, 2.0f);
    CHECK(loud.samples == std::vector<int16_t>({2000, -2000, 32767, -32768, 0}));
    castlemist::snd::Pcm same = p;
    castlemist::snd::apply_gain(same, 1.0f);
    CHECK(same.samples == p.samples);
    // Below zero, NaN: silence. Past kMaxGain: kMaxGain.
    castlemist::snd::Pcm neg = p;
    castlemist::snd::apply_gain(neg, -1.0f);
    CHECK(neg.samples == std::vector<int16_t>(5, 0));
    castlemist::snd::Pcm nan = p;
    castlemist::snd::apply_gain(nan, std::nanf(""));
    CHECK(nan.samples == std::vector<int16_t>(5, 0));
    castlemist::snd::Pcm big = p;
    castlemist::snd::apply_gain(big, 100.0f);
    CHECK_EQ(big.samples[0], int16_t(4000));
}

CM_TEST(audio, a_pitch_changes_the_length_by_the_rate) {
    CHECK_EQ(castlemist::snd::pitched_frames(1000, 1.0), size_t(1000));
    CHECK_EQ(castlemist::snd::pitched_frames(1000, 2.0), size_t(500));
    CHECK_EQ(castlemist::snd::pitched_frames(1000, 0.5), size_t(2000));
    CHECK_EQ(castlemist::snd::pitched_frames(999, 2.0), size_t(500));   // ceil
    CHECK_EQ(castlemist::snd::pitched_frames(1, 4.0), size_t(1));       // a frame stays a frame
    CHECK_EQ(castlemist::snd::pitched_frames(1000, 100.0), size_t(250)); // clamped to kMaxPitch
    CHECK_EQ(castlemist::snd::pitched_frames(1000, 0.01), size_t(4000)); // clamped to kMinPitch
    CHECK_EQ(castlemist::snd::pitched_frames(1000, 0.0), size_t(1000));  // not a rate: the file's
    CHECK_EQ(castlemist::snd::pitched_frames(0, 2.0), size_t(0));

    for (unsigned ch : {1u, 2u}) {
        for (double r : {0.5, 0.8, 1.25, 2.0}) {
            castlemist::snd::Pcm p = ramp(ch, 1000);
            CHECK(castlemist::snd::resample_pitch(p, r));
            CHECK_EQ(p.samples.size(), castlemist::snd::pitched_frames(1000, r) * ch);
            CHECK_EQ(p.channels, ch);
            CHECK_EQ(p.sampleRate, 48000u);
            // The ramp stays a ramp at the new rate: frame j reads input j * r.
            CHECK_EQ(p.samples[0], int16_t(0));
            CHECK_EQ(p.samples[10 * ch], static_cast<int16_t>(std::lround(10 * r * 10)));
            if (ch == 2) CHECK_EQ(p.samples[10 * ch + 1], static_cast<int16_t>(std::lround(10 * r * 10) + 1));
            // Never past the last input sample.
            CHECK(*std::max_element(p.samples.begin(), p.samples.end()) <= int16_t(999 * 10 + ch - 1));
        }
    }
    castlemist::snd::Pcm same = ramp(2, 100);
    const std::vector<int16_t> before = same.samples;
    CHECK(castlemist::snd::resample_pitch(same, 1.0));
    CHECK(same.samples == before);
}

CM_TEST(audio, a_pitch_keeps_to_the_ceiling) {
    // Slower makes it longer; the result is cut at the ceiling, on a whole frame.
    castlemist::snd::Pcm p = ramp(2, 1000);
    CHECK(castlemist::snd::resample_pitch(p, 0.5, 1001));
    CHECK_EQ(p.samples.size(), size_t(1000));
    castlemist::snd::Pcm same = ramp(2, 1000);
    CHECK(castlemist::snd::resample_pitch(same, 1.0, 600));
    CHECK_EQ(same.samples.size(), size_t(600));
    // The decode before a pitch keeps what fits once resampled.
    CHECK_EQ(castlemist::snd::samples_before_pitch(1000, 0.5), size_t(500));
    CHECK_EQ(castlemist::snd::samples_before_pitch(1000, 2.0), size_t(1000));
    CHECK_EQ(castlemist::snd::samples_before_pitch(castlemist::snd::kMaxDecodedSamples, 0.25),
             castlemist::snd::kMaxDecodedSamples / 4);
    castlemist::snd::Pcm fits = ramp(1, castlemist::snd::samples_before_pitch(4000, 0.25));
    CHECK(castlemist::snd::resample_pitch(fits, 0.25, 4000));
    CHECK(fits.samples.size() <= size_t(4000));
    // Nothing whole to resample.
    castlemist::snd::Pcm none;
    none.channels = 2;
    none.samples = {1};
    CHECK_FALSE(castlemist::snd::resample_pitch(none, 2.0));
    castlemist::snd::Pcm zero = ramp(2, 10);
    zero.channels = 0;
    CHECK_FALSE(castlemist::snd::resample_pitch(zero, 2.0));
}

CM_TEST(audio, stop_and_shutdown_are_safe_when_idle) {
    castlemist::snd::stop();
    castlemist::snd::stop();
    CHECK_FALSE(castlemist::snd::is_playing());
    castlemist::snd::shutdown();
    castlemist::snd::shutdown();
    CHECK_FALSE(castlemist::snd::is_playing());
}

CM_TEST(video, recognises_bink_signatures) {
    for (const char* magic : {"KB2i", "KB2j", "BIKi"}) {
        std::vector<uint8_t> b(magic, magic + 4);
        b.resize(64, 0);
        CHECK(castlemist::vid::is_video(b.data(), b.size()));
    }
}

CM_TEST(video, rejects_non_video_buffers) {
    std::vector<uint8_t> pf{'P', 'F', 0, 0};
    pf.resize(64, 0);
    CHECK_FALSE(castlemist::vid::is_video(pf.data(), pf.size()));

    std::vector<uint8_t> tiny{'K', 'B'};
    CHECK_FALSE(castlemist::vid::is_video(tiny.data(), tiny.size()));
    CHECK_FALSE(castlemist::vid::is_video(nullptr, 0));
}

// Stop keeps the decoded clip (the transport resumes it from a scrub); unload lets it
// go, so a seek has nothing to restart until the next play. Whether the device opens
// does not matter: the clip is kept either way.
CM_TEST(audio, unload_drops_the_clip_that_stop_keeps) {
    const std::vector<uint8_t> clip = silent_mp3(20);
    castlemist::snd::play(clip.data(), clip.size());
    const double seconds = castlemist::snd::duration_seconds();
    CHECK(seconds > 0);
    castlemist::snd::stop();
    CHECK_NEAR(castlemist::snd::duration_seconds(), seconds, 1e-9);
    castlemist::snd::unload();
    CHECK_NEAR(castlemist::snd::duration_seconds(), 0.0, 1e-9);
    CHECK_NEAR(castlemist::snd::position_seconds(), 0.0, 1e-9);
    CHECK_FALSE(castlemist::snd::seek(0.0));
    CHECK_FALSE(castlemist::snd::is_playing());
}

// ---- 2026-12-22: the shape of a script sound in the preview ----

namespace {
castlemist::snd::Pcm count_up(size_t frames, unsigned channels = 1, unsigned rate = 100) {
    castlemist::snd::Pcm p;
    p.channels = channels;
    p.sampleRate = rate;
    for (size_t f = 0; f < frames; ++f)
        for (unsigned c = 0; c < channels; ++c) p.samples.push_back(static_cast<int16_t>(f + 1));
    return p;
}
} // namespace

CM_TEST(audio, a_start_offset_drops_the_head_of_the_clip) {
    castlemist::snd::Pcm p = count_up(100, 2);
    castlemist::snd::trim_start(p, 0.25);   // 25 frames of 100 Hz
    CHECK_EQ(p.samples.size(), size_t(150));
    CHECK_EQ(p.samples[0], int16_t(26));
    CHECK_EQ(p.samples[1], int16_t(26));
    // Nothing, a negative or a NaN offset: the clip as it is.
    for (double s : {0.0, -1.0, std::nan("")}) {
        castlemist::snd::Pcm q = count_up(100);
        castlemist::snd::trim_start(q, s);
        CHECK_EQ(q.samples.size(), size_t(100));
    }
}

// A loop's start offset may be any place in it; one past the end goes around.
CM_TEST(audio, a_start_offset_past_the_end_wraps_and_never_empties_the_clip) {
    castlemist::snd::Pcm p = count_up(100);
    castlemist::snd::trim_start(p, 1.3);   // 130 frames into a clip of 100: frame 30
    CHECK_EQ(p.samples.size(), size_t(70));
    CHECK_EQ(p.samples[0], int16_t(31));
    castlemist::snd::Pcm whole = count_up(100);
    castlemist::snd::trim_start(whole, 1.0);   // exactly its length: from the top
    CHECK_EQ(whole.samples.size(), size_t(100));
    castlemist::snd::Pcm huge = count_up(100);
    castlemist::snd::trim_start(huge, 1e300);
    CHECK(!huge.samples.empty());
    castlemist::snd::Pcm one = count_up(1);
    castlemist::snd::trim_start(one, 5.0);
    CHECK_EQ(one.samples.size(), size_t(1));
    castlemist::snd::Pcm none;
    castlemist::snd::trim_start(none, 1.0);   // no format: left alone
    CHECK(none.samples.empty());
}

CM_TEST(audio, a_loop_repeats_the_clip_within_the_ceiling) {
    castlemist::snd::Pcm p = count_up(10, 2);
    CHECK_EQ(castlemist::snd::repeat(p, 3), 3u);
    CHECK_EQ(p.samples.size(), size_t(60));
    CHECK_EQ(p.samples[20], int16_t(1));    // the second pass starts with the first frame
    CHECK_EQ(p.samples[59], int16_t(10));
    castlemist::snd::Pcm once = count_up(10);
    CHECK_EQ(castlemist::snd::repeat(once, 1), 1u);
    CHECK_EQ(castlemist::snd::repeat(once, 0), 1u);
    CHECK_EQ(once.samples.size(), size_t(10));
    // Four passes asked, room for two and a half: two whole ones.
    castlemist::snd::Pcm tight = count_up(10);
    CHECK_EQ(castlemist::snd::repeat(tight, 4, 25), 2u);
    CHECK_EQ(tight.samples.size(), size_t(20));
    // A ceiling below one pass still leaves the clip.
    castlemist::snd::Pcm small = count_up(10);
    CHECK_EQ(castlemist::snd::repeat(small, 4, 3), 1u);
    CHECK_EQ(small.samples.size(), size_t(10));
    castlemist::snd::Pcm none;
    CHECK_EQ(castlemist::snd::repeat(none, 4), 0u);
}

CM_TEST(audio, fades_ramp_the_ends_and_leave_the_middle) {
    castlemist::snd::Pcm p;
    p.channels = 1;
    p.sampleRate = 100;
    p.samples.assign(100, 1000);
    castlemist::snd::apply_fades(p, 0.1, 0.2);   // 10 frames in, 20 out
    CHECK_EQ(p.samples[0], int16_t(0));
    CHECK_EQ(p.samples[5], int16_t(500));
    CHECK_EQ(p.samples[10], int16_t(1000));
    CHECK_EQ(p.samples[50], int16_t(1000));
    CHECK_EQ(p.samples[79], int16_t(1000));
    CHECK_EQ(p.samples[89], int16_t(500));
    CHECK_EQ(p.samples[99], int16_t(0));
    // No fade asked: untouched.
    castlemist::snd::Pcm same;
    same.channels = 1;
    same.sampleRate = 100;
    same.samples.assign(100, 1000);
    castlemist::snd::apply_fades(same, 0.0, std::nan(""));
    CHECK(std::all_of(same.samples.begin(), same.samples.end(), [](int16_t v) { return v == 1000; }));
}

// Fades longer than the clip are held to half of it each, so they never cross.
CM_TEST(audio, fades_longer_than_the_clip_meet_in_the_middle) {
    castlemist::snd::Pcm p;
    p.channels = 2;
    p.sampleRate = 100;
    p.samples.assign(40, 1000);   // 20 frames
    castlemist::snd::apply_fades(p, 60.0, 1e300);
    CHECK_EQ(p.samples[0], int16_t(0));
    CHECK_EQ(p.samples[39], int16_t(0));
    CHECK(p.samples[18] > 0 && p.samples[18] < 1000);
    CHECK_EQ(p.samples.size(), size_t(40));
}

// Voices sound beside each other, at most kMaxVoices of them, and leave the player's clip alone.
CM_TEST(audio_voices, play_side_by_side_and_stop) {
    namespace s = castlemist::snd;
    const auto silence = [] {
        s::Pcm p;
        p.channels = 1;
        p.sampleRate = 44100;
        p.samples.assign(44100, 0);   // a second
        return p;
    };
    CHECK(!s::play_voice(s::Pcm{}));
    CHECK_EQ(s::voices_playing(), size_t{0});
    if (!s::play_voice(silence())) return;   // no sound device here
    CHECK(s::play_voice(silence()));
    CHECK_EQ(s::voices_playing(), size_t{2});
    CHECK(!s::is_playing());
    for (int i = 0; i < 12; ++i) CHECK(s::play_voice(silence()));
    CHECK_EQ(s::voices_playing(), s::kMaxVoices);
    s::stop_voices();
    CHECK_EQ(s::voices_playing(), size_t{0});
}
