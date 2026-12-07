/// @file
/// @brief Model sounds (2026-10-25): a model's AMSP sound script (ModelFileData.soundScript) as a
///        `<stem>_sounds.json` sidecar beside its glb, with the MP3 / Ogg files it plays in
///        `sounds/`. The script's trigger keys are named after the model's clips; each marker
///        plays a metaSound (by its token) at a time into the clip.
/// @ingroup exportgltf
#pragma once

#include "castlemist/extract/model_types.h"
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
///        time, type}) and `handlers[]` (names; their bytecode is not decoded).
nlohmann::json sound_sidecar_json(const ModelPreview& model, const castlemist::model::SoundScript& script,
                                  uint32_t scriptId, const std::map<uint32_t, std::string>& audioPaths);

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
