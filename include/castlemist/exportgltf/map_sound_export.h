/// @file
/// @brief A map's prop sounds and weather sounds in a world export: `audio/map_sounds.json`
///        and the sound files it names, each written once into `audio/map_sounds/`.
///
/// Prop sounds: the content packs bind a sound script to a placed prop (content type 108,
/// world/map_sounds.h). Weather sounds: an env block's audio token names a sound script (content
/// type 266). For both, only the sounds that keep going by themselves are written (loops and sounds
/// with a repeat time, world::prop_sound_plan); the rest is listed with the reason it was left out.
/// @ingroup exportgltf
#pragma once

#include "castlemist/world/world_scene.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace castlemist::exportgltf {

/// The file's path in the export folder, and the folder of its sound files.
inline constexpr const char* kMapSoundsFile = "audio/map_sounds.json";
inline constexpr const char* kMapSoundsFolder = "audio/map_sounds";

/// @brief What write_map_sounds did.
struct MapSoundsReport {
    bool written = false;        ///< audio/map_sounds.json exists
    size_t bindings = 0;         ///< (prop id, script) pairs the content packs name for the exported props
    size_t outside = 0;          ///< placed sounds left out: their prop is not in this export (a region)
    size_t repeated = 0;         ///< sounds left out: another sound of the same prop plays the same files
    size_t emitters = 0;         ///< placed props that play at least one sound
    size_t silentEmitters = 0;   ///< placed props whose script plays nothing by itself
    size_t scripts = 0;          ///< prop scripts with at least one played sound
    size_t weather = 0;          ///< env blocks' weather sounds written
    size_t weatherUnknown = 0;   ///< env audio tokens with no weather sound object
    size_t files = 0;            ///< sound files written
    size_t filesMissing = 0;     ///< sound files that did not read or decode
    size_t soundsLeftOut = 0;    ///< sounds of the used scripts that are not played
    uint64_t bytes = 0;          ///< bytes of the sound files written
    nlohmann::json manifest;     ///< the manifest's `audio.mapSounds` block (null when nothing was read)
    std::vector<std::string> log;        ///< plain lines for export.log: what was written, what was left out and why
};

/// @brief The document of audio/map_sounds.json for @p scene, without touching the disk: @p pathOf gives
///        the written path of a sound file (relative to the export folder) or "" when it did not write.
///        Positions: `map` is the prop's origin in map units; `unity` is the same point in metres with
///        Unity's axes (x, -z, y) x 0.0254, the frame the importers place the cells in. Ranges are
///        metres as stored (the audio settings' distanceScale is 39.37 units per metre).
///        Two sounds of one prop that play the same files the same way (flags bound to two scripts with one
///        file) give one: the first.
/// @param keptProps the props of this export (indices into scene.props); null: all. The others' scripts are
///        not even read.
/// @param modelScripts each prop model's own sound script (model file id -> script), so an emitter
///        whose model already carries the same script says so (`alsoModelScript`).
nlohmann::json map_sounds_json(const castlemist::world::WorldScene& scene,
                               const std::function<std::vector<uint8_t>(uint32_t)>& readFile, const nlohmann::json& tpl,
                               const std::map<uint32_t, uint32_t>& modelScripts,
                               const std::function<std::string(uint32_t)>& pathOf, MapSoundsReport& rep,
                               const std::set<uint32_t>* keptProps = nullptr);

/// @brief Writes `<dir>/audio/map_sounds.json` and each played sound's file once into
///        `<dir>/audio/map_sounds/<fileId>.<ext>`. Writes nothing when the map has no prop sound and no
///        weather sound (rep.written stays false). Never throws.
MapSoundsReport write_map_sounds(const castlemist::world::WorldScene& scene,
                                 const std::function<std::vector<uint8_t>(uint32_t)>& readFile, const nlohmann::json& tpl,
                                 const std::string& dirUtf8, const std::map<uint32_t, uint32_t>& modelScripts,
                                 const std::set<uint32_t>* keptProps = nullptr);

} // namespace castlemist::exportgltf
