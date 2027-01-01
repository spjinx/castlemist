/// @file
/// @brief Model sounds (2026-10-25): a model's AMSP sound script (ModelFileData.soundScript) as a
///        `<stem>_sounds.json` sidecar beside its glb, with the MP3 / Ogg files it plays in
///        `sounds/`. The script's trigger keys are named after the model's clips; each marker
///        plays a metaSound (by its token) at a time into the clip.
/// @ingroup exportgltf
#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/sound_code.h"
#include "castlemist/native/gw2model.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace castlemist::exportgltf {

/// @brief The sidecar JSON of @p script (fileId @p scriptId) for @p model:
///        `sounds[]` (id = token64 as a decimal string, name = its decoded letters, files with
///        their written path from @p audioPaths or null, volume / pitch as {value, type,
///        random, envelope}, rolloff = attenuation volumeA's envelope or null, fades, ranges,
///        loop and playback modes as stored), `triggers[]` (id, name, clip = the model clip
///        whose token resolves to it (world::resolve_prop_clip) or null, markers {sound id,
///        time, type}) and `handlers[]` (names).
///
///        2026-12-22, added, nothing above changed:
///          - `more` on every sound: `channel` {priority, max, mode, fadeIn, fadeOut},
///            `startOffset`, `repeat` {count, time, from}, `position` {mode, offset, angle,
///            range}, `bias` {playLength, replayDelay, initialDelay}, `volume` / `pitch` /
///            `pan` whole (also `randomBias`, `randomTime`, the envelope's `inputParameter`)
///            and `curves` {doppler, lowPass, highPass, pan3D, reverb, spread3D, volumeA,
///            volumeB, lfe: the ones the file's version has} or null. A range is
///            [min, max, bias]. Numbers as stored; names for the modes are in
///            docs/research/gw2-sound-scripts.md.
///          - `boneWord` and `bone`, only on a sound that names an offset bone: the word
///            as stored ("mouth") and the name of the joint it matches
///            (sound_bone_joint: "actionpoint:Mouth"), or null when the skeleton has
///            none. A null adds a line to @p warnings; the sound then plays at the
///            model's origin, as every sound did before.
nlohmann::json sound_sidecar_json(const ModelPreview& model, const castlemist::model::SoundScript& script,
                                  uint32_t scriptId, const std::map<uint32_t, std::string>& audioPaths,
                                  std::vector<std::string>* warnings = nullptr);

/// The sounds each marker's cue starts through a handler, added to the sidecar @p j of the
/// script (`triggers` in its order): a marker whose cue runs a handler, or is a sound of
/// another script it uses, gets
///   `plays` [{sound, name, script, time, volume, pitch}]: the sounds it starts for another
///           character on plain ground (dirt), `time` with the marker's own added, `volume` in
///           decibels and `pitch` in semitones on top of the sound's own. `script` is only
///           there for a sound of another script. Empty: it starts nothing then.
/// A marker that names a sound of the script itself has no such key; nothing else changes.
void add_sound_plays(nlohmann::json& j, const castlemist::extract::SoundScriptView& script,
                     const castlemist::extract::SoundRunSet& programs);

/// The sidecar's `footsteps` block: the script's step sounds by ground, or null for a
/// script with none (the sidecar then has no such key).
///   `grounds` [{word, name}]: the ground words with a step ("snd", "Sand"); `name` is
///             null where the word's meaning is not sure;
///   `steps`   [{sound, name, ground, size, part, foot, action, who}]: `sound` is the id of a
///             sound of `sounds`; `who` is "own" (the player's own character), "others"
///             or ""; `part` is "f", "r" or "" as the name has it (front / rear: a guess);
///   `terrain` [{terrain, ground}]: the map terrain word that picks each ground, read
///             from @p handlerCode (the handlers' byte code).
/// See castlemist/extract/audio_view.h (ScriptFootsteps).
nlohmann::json sound_footsteps_json(const castlemist::model::SoundScript& script,
                                    const std::vector<std::vector<uint8_t>>& handlerCode);

/// @brief The joint of @p model a sound's offset bone names: the joint whose leaf name
///        ("bone:Spine03" -> spine03, "actionpoint:Mouth" -> mouth) packs to
///        @p boneToken (castlemist::model::tokenizeBoneName, as the engine keys bones).
/// @return An index into ModelPreview::joints, a `bone:` joint before an `actionpoint:`
///         one; -1 for no token or no such joint.
int sound_bone_joint(const ModelPreview& model, uint64_t boneToken);

/// @brief Reads @p model's sound script through @p readFile (decompressed dat bytes by fileId;
///        empty = missing), writes each sound file's MP3 / Ogg / WAV into `<folder>/sounds/
///        <fileId>.<ext>` and the sidecar `<folder>/<stem>_sounds.json`.
/// @return The sidecar's file name, or "" when the model has no script or it holds no sounds
///         (with a line in @p warnings for a script that did not read).
std::string write_model_sounds(const ModelPreview& model, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                               const nlohmann::json& tpl, const std::string& folderUtf8, const std::string& stem,
                               std::vector<std::string>& warnings);

/// @brief WP13: one decoded audio file (ASND / ABNK: the first MP3 / Ogg / WAV / FLAC clip) written as
///        `<folder>/<fileId>.<ext>`. @return the file name ("<fileId>.<ext>"), or "" (a line in @p warnings).
std::string write_audio_file(uint32_t fileId, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                             const std::string& folderUtf8, std::vector<std::string>& warnings);

/// @brief WP13: a map-level AMSP sound script written like a model's (write_model_sounds with no clips):
///        `<folder>/<scriptId>_sounds.json` + `sounds/`, plus the script fields the model sidecar does not
///        carry (musicCue, scriptRef[], handler names and byteCode).
struct ScriptSounds {
    bool read = false;                      ///< the AMSP read (present)
    std::string sidecar;                    ///< file name, "" when the script holds no sounds
    size_t sounds = 0;                      ///< metaSounds
    castlemist::model::Extractor::ScriptLinks links;
};
ScriptSounds write_script_sounds(uint32_t scriptId, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                                 const nlohmann::json& tpl, const std::string& folderUtf8, std::vector<std::string>& warnings);

/// @brief WP13: a lower-case name as a token64 (5 bits per letter a..z = 1..26, first letter lowest), the
///        inverse of model::detokenizeName64 for letters-only names of at most 12 letters.
uint64_t tokenize_name64(const std::string& name);

/// @brief WP13: which global playlists a map plays, in the plan's order: (1) a map script's musicCue equal to
///        a playlist name ("musicCue"), (2) a playlist name found as a token in a map script's handler byteCode
///        ("handlerToken", the amsp-token match: the low 56 bits and the low nibble of the eighth byte;
///        UNPROVEN), (3) a playlist named <stem>day / <stem>ngt whose stem (5+ letters) starts one of
///        @p names, lower-cased letters only ("namePair", UNPROVEN). The first rule that finds any wins.
///        Empty = none found.
struct MusicPick { size_t playlist = 0; std::string when, resolvedBy; };
std::vector<MusicPick> resolve_map_music(const castlemist::model::Extractor::AudioSettings& settings,
                                         const std::vector<castlemist::model::Extractor::ScriptLinks>& scripts,
                                         const std::vector<std::string>& names);

} // namespace castlemist::exportgltf
