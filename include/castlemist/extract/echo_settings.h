/// @file
/// @brief The echo part of the game's audio settings (the AMSP script kAudioSettingsFile): its places,
///        what each ground swallows, its mixing groups, and how much of a sound goes into the echo.
/// @ingroup extract
///
/// How the numbers were read, and what is proven, is in docs/research/gw2-sound-echo.md.
#pragma once

#include "castlemist/extract/audio_view.h"
#include "castlemist/native/gw2_reverb.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace castlemist::model {
struct SoundParam;
}

namespace castlemist::extract {

/// The one script of the archive that carries the audio settings (file id).
inline constexpr uint32_t kAudioSettingsFile = 184774;

/// One echo by name: what a script's `reverbOverride` turns on.
struct EchoRoom {
    uint64_t name = 0;
    std::string label;   ///< "cavea", as stored
    std::string title;   ///< "Cave"
    castlemist::audio::ReverbNumbers numbers;
};

/// How much of a sound a ground swallows, 0 .. 1.
struct EchoMaterial {
    uint64_t name = 0;
    std::string label;   ///< "stn"
    std::string title;   ///< "Stone"; the label where the word is not sure
    float low = 0, middle = 0, high = 0;
    float occlusion = 0;
};

/// A mixing group. It has a compressor and an automatic volume, and no echo of its own.
struct EchoBuss {
    std::string label, output;   ///< "combat" runs into "world"; output "" = straight out
    float threshold = 0, attack = 0, release = 0, makeup = 0;   ///< compressor: dB, ms, ms, dB
    float levelTo = 0;           ///< the automatic volume's threshold; 0 = none
};

/// How much of a sound goes into the echo, by its distance.
struct EchoCurve {
    float value = 0;             ///< without an envelope: the same everywhere
    bool envelope = false;
    float offset = 0, scale = 1; ///< metres
    float outOffset = 0, outScale = 1;
    std::vector<std::pair<float, float>> points;
    float at(float metres) const;
    bool any() const;            ///< it is above nothing somewhere
};
EchoCurve echo_curve(const ScriptParam& p);
EchoCurve echo_curve(const castlemist::model::SoundParam& p);

/// What a sound category gives the echo.
struct EchoCategory {
    uint64_t name = 0;
    std::string label;
    float room = 0;              ///< mB, from the settings' normal snapshot; -10000 = plays dry
    EchoCurve curve;
};

struct EchoSettings {
    bool ok = false;
    std::vector<EchoRoom> rooms;
    std::vector<EchoMaterial> materials;
    std::vector<EchoBuss> busses;
    std::vector<EchoCategory> categories;

    const EchoRoom* room(uint64_t name) const;
    const EchoMaterial* material(uint64_t name) const;
    const EchoCategory* category(uint64_t name) const;
    /// How much of a sound of @p category goes into the echo at @p metres: a linear gain on top of its own volume.
    /// @p own is the sound's own curve, used when it has one. 0 = the game plays it dry.
    float send(uint64_t category, const EchoCurve& own, float metres) const;
};

/// Reads them from the settings script's bytes. ok false when it carries none. Never throws.
EchoSettings read_echo_settings(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl);

/// "Cave" for "cavea"; the label itself for a name with no plain word.
std::string echo_room_title(const std::string& label);
/// An echo in plain words: "rings for 2.5 s, loud, soft, first echo after 0.1 s".
std::string echo_words(const castlemist::audio::ReverbNumbers& numbers);
/// A sound's own echo curve; an empty one when the script stores none.
EchoCurve sound_echo_curve(const ScriptSound& sound);
/// The distance the sound script viewer plays a sound's echo from: the middle of its curve, in metres.
float echo_listen_distance(const EchoSettings& settings, const ScriptSound& sound);

} // namespace castlemist::extract
