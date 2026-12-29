/// @file
/// @brief Which sound scripts a map plays, and where the map names each one.
///
/// Three sources: the map's ambience (the map object, content type 45), a
/// prop's sound (content type 108: a sound script and a prop guid) and a
/// weather token's sound (content type 266: a sound script and an env audio
/// token). read_map_content reads all three from the content packs in one
/// pass. See docs/research/gw2-map-audio.md.
/// @ingroup world
#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/world/world_scene.h"

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::world {

/// @brief What a sound script is for on the map.
enum class MapSoundKind {
    AmbientDaySurface,       ///< the map's bed above water, by day
    AmbientDayUnderwater,    ///< the map's bed below the water plane, by day
    AmbientNightSurface,
    AmbientNightUnderwater,
};

/// @brief The manifest key of an ambience kind: "daySurface", "dayUnderwater", "nightSurface", "nightUnderwater".
const char* map_sound_key(MapSoundKind);

/// @brief One sound script the map plays.
struct MapSoundUse {
    MapSoundKind kind = MapSoundKind::AmbientDaySurface;
    uint32_t script = 0;          ///< the sound script's file id
    std::string source;           ///< "audi" (the map file's audio chunk) | "contentObject" (the map object)
    uint32_t contentObject = 0;   ///< the map object's data id, when source is "contentObject"
    uint32_t field = 0;           ///< the map object's file slot: 56 (surface) or 64 (underwater)
};

/// @brief A map's ambience: at most one use per ambience kind.
struct MapAmbience {
    std::vector<MapSoundUse> uses;   ///< in MapSoundKind order; a kind with no script is left out
    bool fromAudi = false;           ///< the map file's own audio chunk names a script (no retail map does)
    uint32_t objectDataId = 0;       ///< the map object of the surface bed, else of the underwater bed (0 = none)
    bool objectsDisagree = false;    ///< the map's objects name different scripts; the first is used

    /// The use of @p kind, or null.
    const MapSoundUse* find(MapSoundKind kind) const;
};

/// @brief The map's ambience scripts. The map file's audio chunk (`audi`) wins where it names one;
///        it is empty on every retail map (289 of 289, 2026-12-22). Otherwise the map object
///        (content type 45) that lists the map file: slot 56 is the surface bed and slot 64 the
///        underwater bed, each used for day and for night (slot 56's scripts hold day and night
///        sounds together). The slots' meaning is likely, from what the scripts hold on all
///        1,560 map objects; the client's reader of them was not read.
///        Each bed comes from the first map object (lowest data id) that names one: on 16 maps the first
///        object has only an underwater script and a later one the surface bed. kPlaceholderAmbience is
///        no bed.
MapAmbience map_ambience(const WorldScene&);
/// The same with the map objects of @p def in place of the scene's own (a scene that is shared and not to be changed).
MapAmbience map_ambience(const WorldScene&, const MapDef& def);

/// The placeholder script 305 map objects put in every sound slot: its only sound is `stopall`.
inline constexpr uint32_t kPlaceholderAmbience = 2585298;

/// Content types read by read_map_content.
inline constexpr uint32_t kMapObjectType = 45, kPropSoundType = 108, kWeatherSoundType = 266;

/// @brief Reads, in one pass over @p packs, what the content packs say about map file @p scene.mapFileId:
///        the map objects that list it (MapDef::objects, sorted by data id), the prop sound objects whose
///        prop id is one of @p scene's props (MapDef::propSounds: one per prop and script, sorted by prop
///        id then script) and every weather sound object (MapDef::weatherSounds). Sets source to
///        "contentPacks" and soundsRead. Never throws; adds no warnings.
void read_map_content(const castlemist::cntc::PackSet& packs, const WorldScene& scene, MapDef& out);

/// @brief One placed sound of the map: a prop with a sound script, at the prop's origin.
struct PropSoundEmitter {
    uint32_t prop = 0;        ///< index into WorldScene::props
    uint32_t script = 0;      ///< the sound script's file id
};

/// @brief Every prop of @p scene that a prop sound names, in prop order then script order. A prop id that
///        several placed props share (a propInstanceArray's transforms have their base record's id) gives
///        one emitter per placed prop.
std::vector<PropSoundEmitter> prop_sound_emitters(const WorldScene& scene);
/// The same with the prop sounds of @p def in place of the scene's own.
std::vector<PropSoundEmitter> prop_sound_emitters(const WorldScene& scene, const MapDef& def);

/// @brief Which sounds of a sound script play by themselves at a placed prop, and why the others do not.
struct PropSoundPlan {
    /// How a played sound starts: "auto" (the script has no trigger keys, so nothing else can start its
    /// loops), "clip" (the trigger key named after the clip the prop plays, or `zeropose`, cues it) or
    /// "on" (the script's `on` trigger key cues it and the prop has no clip: a lamp that is lit; a guess).
    std::string by;
    std::vector<size_t> play;                                  ///< indices into SoundScript::sounds
    std::vector<std::pair<size_t, std::string>> leftOut;       ///< (sound index, why), every other sound
};

/// A script's handlers, as model::Extractor::ScriptLinks::handlerCode: (handler name, byteCode).
using HandlerCode = std::vector<std::pair<uint64_t, std::vector<uint8_t>>>;

/// @brief The sound a handler starts, when starting that one sound is all its byteCode does; else 0. Only
///        two exact shapes are known: `play S`, and `play S unless S already plays`. The meaning is read
///        from the data (hfire, hfrlpstart, hloopa; the *stop handlers have another code), not from the client.
uint64_t handler_started_sound(const std::vector<uint8_t>& byteCode);

/// @brief The sounds of @p script a prop plays when it stands still playing clip @p clipToken (0 = none).
///        Only sounds that keep going by themselves are played: loops (`loopMode` 1) and sounds with a
///        repeat time. Which of them start: with no trigger keys, all of them; else those a marker of
///        the prop's trigger key cues (the key named @p clipToken, else `zeropose`, else `on`); with
///        trigger keys but none of those three, the ones no trigger key cues. Key names are compared
///        without their number (the top 4 bits: `on` 4 and `on` 8 are both `on`), unless @p clipToken has
///        a number and the script has exactly that key. A cue that names no sound but one of @p handlers
///        stands for the sound that handler starts (handler_started_sound). A one-shot is left out
///        (the script's code or a clip the prop does not play starts it). The rule is castlemist's
///        reading of what the scripts hold (359 of the 402 prop scripts have a loop; 87 have nothing
///        but loops, no trigger key and no handler); the client's reader was not read.
PropSoundPlan prop_sound_plan(const castlemist::model::SoundScript& script, uint64_t clipToken,
                              const HandlerCode& handlers = {});

/// @brief The weather sound script of env audio token @p token, or 0 (two of the ten tokens the maps
///        use, `rnrklt` and `rnrkhd`, have no object).
uint32_t weather_sound_script(const MapDef& def, uint64_t token);

} // namespace castlemist::world
