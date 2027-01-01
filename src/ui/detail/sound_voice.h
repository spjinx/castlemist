/// @file
/// @brief A sound of a sound script made ready to play: one of its files, tuned as the script says. For the sounds of a
///        model's clips and those of a skill.
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "castlemist/extract/sound_code.h"
#include "castlemist/extract/sound_pick.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_audio.h"

namespace castlemist::ui {

/// Sound files that were read, by file id; null: did not read.
using VoiceFiles = std::map<uint32_t, std::shared_ptr<const castlemist::snd::Pcm>>;

/// The files the play @p play may be.
std::vector<uint32_t> voice_files(const castlemist::extract::SoundRunPlay& play, const SoundScripts& scripts);
/// The files of @p sound the picking goes over, in the script's order: those for every language or English, and all of them
/// when there are none. @p gone: which ones did not read.
std::vector<const castlemist::extract::ScriptFile*> pickable_files(const castlemist::extract::ScriptSound& sound,
                                                                   const std::function<bool(uint32_t file)>& gone);
/// Reads and decodes one of them; null when it does not read.
/// @p seconds: it is cut there.
std::shared_ptr<const castlemist::snd::Pcm> read_voice_file(shell::AudioSource& source, uint32_t file, double seconds = 20.0);

struct Voice {
    castlemist::snd::Pcm pcm;
    uint32_t file = 0;
    float gain = 1.0f;   ///< without @p volume of voice_of()
};
/// The file the script's own rule picks (@p set tells the sounds of several script sets apart in @p picker), with the
/// script's volume, pitch and fades and what the handler adds; nullopt when none reads. A picked file that is not in
/// @p files yet is silent this time, and goes to @p unread.
std::optional<Voice> voice_of(const castlemist::extract::SoundRunPlay& play, const SoundScripts& scripts, const VoiceFiles& files,
                              castlemist::extract::SoundPicker& picker, int set, float volume, uint32_t* unread = nullptr);

} // namespace castlemist::ui
