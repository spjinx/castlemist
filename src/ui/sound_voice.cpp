/// @file
/// @brief A sound of a sound script made ready to play (detail/sound_voice.h).

#include "detail/sound_voice.h"

#include <algorithm>

#include "castlemist/extract/audio_view.h"
#include "castlemist/media/audio_tune.h"
#include "castlemist/ui/sound_programs.h"

namespace castlemist::ui {

namespace ex = castlemist::extract;
namespace snd = castlemist::snd;

namespace {

const ex::ScriptSound& sound_of(const ex::SoundRunPlay& play, const SoundScripts& scripts) {
    return scripts[static_cast<size_t>(play.script)]->sounds[static_cast<size_t>(play.sound)];
}
} // namespace

std::vector<uint32_t> voice_files(const ex::SoundRunPlay& play, const SoundScripts& scripts) {
    std::vector<uint32_t> out;
    for (const ex::ScriptFile& f : sound_of(play, scripts).files)
        if (f.fileId && std::find(out.begin(), out.end(), f.fileId) == out.end()) out.push_back(f.fileId);
    return out;
}

std::vector<const ex::ScriptFile*> pickable_files(const ex::ScriptSound& sound, const std::function<bool(uint32_t)>& gone) {
    std::vector<const ex::ScriptFile*> out;
    for (const bool any : {false, true}) {
        for (const ex::ScriptFile& f : sound.files)
            if (f.fileId && !gone(f.fileId) && (any || f.language == 0 || f.languageLabel.rfind("en", 0) == 0)) out.push_back(&f);
        if (!out.empty()) break;
    }
    return out;
}

std::shared_ptr<const snd::Pcm> read_voice_file(shell::AudioSource& source, uint32_t file, double seconds) {
    std::vector<uint8_t> audio;
    const std::vector<uint8_t> bytes = source.read_file(file);
    if (bytes.empty() || !ex::read_sound_file(bytes.data(), bytes.size(), &audio).found) return nullptr;
    auto pcm = std::make_shared<snd::Pcm>();
    // Stereo at 48 kHz is the most the game stores; a longer sound is cut.
    if (!snd::decode(audio.data(), audio.size(), *pcm, static_cast<size_t>(seconds * 48000 * 2))) return nullptr;
    return pcm;
}

std::optional<Voice> voice_of(const ex::SoundRunPlay& play, const SoundScripts& scripts, const VoiceFiles& read, ex::SoundPicker& picker,
                              int set, float volume, uint32_t* unread) {
    const ex::SoundScriptView& script = *scripts[static_cast<size_t>(play.script)];
    const ex::ScriptSound& sound = sound_of(play, scripts);
    std::vector<uint32_t> files;
    std::vector<double> weights;
    for (const ex::ScriptFile* f : pickable_files(sound, [&](uint32_t file) {
             const auto it = read.find(file);
             return it != read.end() && !it->second;
         })) {
        files.push_back(f->fileId);
        weights.push_back(f->weight);
    }
    const uint64_t key = static_cast<uint64_t>(set) << 48 | static_cast<uint64_t>(play.script) << 32 | static_cast<uint32_t>(play.sound);
    const int pick = picker.next(key, weights, sound.fileIterateMode);
    if (pick < 0) return std::nullopt;
    Voice out;
    out.file = files[static_cast<size_t>(pick)];
    const auto at = read.find(out.file);
    if (at == read.end()) {
        if (unread) *unread = out.file;
        return std::nullopt;
    }
    out.pcm = *at->second;
    // A random range is drawn anew for each play, as the script asks.
    shell::AudioTuning tuning = shell::sound_tuning(script, play.sound);
    tuning.volume = picker.draw(sound.volume, tuning.volume) * shell::db_factor(play.volumeDb);
    tuning.pitch = picker.draw(sound.pitch, tuning.pitch) * shell::semitone_rate(play.pitch);
    if (play.start > 0.0f) {
        const size_t skip = static_cast<size_t>(play.start * static_cast<float>(out.pcm.sampleRate)) * out.pcm.channels;
        if (skip >= out.pcm.samples.size()) return std::nullopt;
        out.pcm.samples.erase(out.pcm.samples.begin(), out.pcm.samples.begin() + static_cast<ptrdiff_t>(skip));
    }
    if (tuning.pitch != 1.0f && !snd::resample_pitch(out.pcm, tuning.pitch)) return std::nullopt;
    snd::apply_fades(out.pcm, tuning.fadeIn, 0.0);
    out.gain = shell::tune_file_gain(script, play.sound, out.file, tuning.volume);
    snd::apply_gain(out.pcm, out.gain * volume);
    return out;
}

} // namespace castlemist::ui
