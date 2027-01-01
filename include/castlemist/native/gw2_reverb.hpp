/// @file
/// @brief The numbers of one echo of the game (ReverbData* in the audio settings script)
///        and the limits the game holds them to.
///
/// They are the FMOD Ex reverb properties, which are the I3DL2 set: the client copies them
/// field for field into System::setReverbProperties (docs/research/gw2-sound-echo.md).
/// Levels are in mB (hundredths of a decibel), times in seconds, references in Hz.
#pragma once

#include <algorithm>
#include <cmath>

namespace castlemist::audio {

struct ReverbNumbers {
    float room = -1000;             ///< level of all of the echo
    float roomHF = -100;            ///< ... of its high part, at referenceHF, on top of `room`
    float roomLF = 0;               ///< ... of its low part, at referenceLF
    float decayTime = 1.49f;        ///< seconds until it is 60 dB quieter
    float decayHFRatio = 0.83f;     ///< the high part's decay time as a share of decayTime
    float reflections = -2602;      ///< level of the first reflections, on top of `room`
    float reflectionsDelay = 0.007f;///< seconds until the first of them
    float reverb = 200;             ///< level of the late echo, on top of `room`
    float reverbDelay = 0.011f;     ///< seconds from the first reflection to the late echo
    float referenceHF = 5000, referenceLF = 250;
    float diffusion = 100, density = 100;   ///< percent
    /// A repeating echo, stored beside the rest. Not part of the FMOD set; no code that
    /// plays it was found in the client.
    float echoDelay = 0, echoDecayRatio = 0, echoWetMix = 0, echoDryMix = 1;
    bool operator==(const ReverbNumbers&) const = default;
};

/// @p r held to the client's own limits. A number that is none becomes the default's.
inline ReverbNumbers clamp_reverb(ReverbNumbers r) {
    const ReverbNumbers d;
    const auto hold = [](float& v, float lo, float hi, float bad) { v = std::isfinite(v) ? std::clamp(v, lo, hi) : bad; };
    hold(r.room, -10000, 0, d.room);
    hold(r.roomHF, -10000, 0, d.roomHF);
    hold(r.roomLF, -10000, 0, d.roomLF);
    hold(r.decayTime, 0.1f, 20.1f, d.decayTime);
    hold(r.decayHFRatio, 0.1f, 2.0f, d.decayHFRatio);
    hold(r.reflections, -10000, 1000, d.reflections);
    hold(r.reflectionsDelay, 0, 0.3f, d.reflectionsDelay);
    hold(r.reverb, -10000, 2000, d.reverb);
    hold(r.reverbDelay, 0, 0.1f, d.reverbDelay);
    hold(r.referenceHF, 1000, 20000, d.referenceHF);
    hold(r.referenceLF, 20, 1000, d.referenceLF);
    hold(r.diffusion, 0, 100, d.diffusion);
    hold(r.density, 0, 100, d.density);
    hold(r.echoDelay, 0, 1, 0);
    hold(r.echoDecayRatio, 0, 0.9f, 0);
    hold(r.echoWetMix, 0, 1, 0);
    hold(r.echoDryMix, 0, 1, 1);
    return r;
}

/// A level in mB as a linear gain; -10000 (the least) is silence.
inline float mb_gain(float mb) { return mb > -10000.0f ? std::pow(10.0f, mb / 2000.0f) : 0.0f; }
/// A linear gain as a level in mB, never below -10000.
inline float gain_mb(float gain) { return gain > 1e-5f ? 2000.0f * std::log10(gain) : -10000.0f; }

} // namespace castlemist::audio
