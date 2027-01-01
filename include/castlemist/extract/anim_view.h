/// @file
/// @brief What the animation viewer shows of an animation file and of the animation
///        graph (anic): every clip with its facts and keyed events, the graph's
///        sequences, and the loading of one clip at a time.
/// @ingroup extract
///
/// Three file shapes hold clips (docs/research/gw2-animation-banks.md):
///   - an animation-only MODL: one Granny clip inline, no token, no bank;
///   - a bank file: ModelFileAnimationBank with named clips, most of them streamed
///     from an animation-only file (`animLod.fileFull`), plus imports of more banks;
///   - a skeleton or model file: a rig with such a bank.
/// read_anim_file() lists what one file holds and declares without opening any other
/// file; fetch_anim_clip() then loads exactly one clip, following the references.
///
/// What is PROVEN and what is not (2026-12-18, census over 1 in 16 archive rows:
/// 5775 banks, 9414 clips; gw2dat_cli animevents --scan):
///   - `triggerTimes` and `triggerTokens` always have the same length (168 of 168
///     clips that have any), and the tokens read as names in the bone-name packing:
///     bowdraw, bowrelease, lfootdown, lfootup, rfootdown, rfootup, blur,
///     illshatter. Shown as named triggers at their stored time (seconds).
///   - `properties` ids are names too, and the game's program lists them with what they
///     do (feet reaching for the ground, tilting with it, the aiming setup: aimikpreset =
///     "idle" is a name the anic file's cnfg chunk lists, docs/research/gw2-aim-ik.md). It also
///     names the value types: 0 bool, 1 float, 2 token64, 3 int, 4 string.
///     An id outside that list is marked unproven.
///   - A `seqn` sequence is a skill's animation. Step durations and trigger times are
///     milliseconds; while a step runs the clip plays at the step's speed, so an event's
///     place on the clip is its time multiplied by the speeds up to it. On the human female
///     rig (file 29193), of 1540 variants with a speed other than 1, that gives the
///     clip's length for 772 and the plain time for 103. Step flags 16 and 32 start and end
///     the part that repeats; trigger 0 ends the cast. The other step flags and trigger
///     numbers are shown as stored, marked unproven.
///     Evidence for all of it: docs/research/gw2-proofs-movement.md.
///   - Sounds come from the host model's AMSP sound script: a trigger key named as
///     the clip plays its markers' cues at their times (gw2model.hpp SoundScript).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::extract {

/// Decompressed bytes of the file with this fileId; empty = missing.
using AnimReadFile = std::function<std::vector<uint8_t>(uint32_t fileId)>;

enum class AnimEventKind : uint8_t {
    Trigger,          ///< a banked clip's named trigger
    Property,         ///< a banked clip's property
    Visibility,       ///< a bone visibility key
    Sound,            ///< a sound script marker
    Step,             ///< a sequence step (starts at `time`, lasts `length`)
    SequenceTrigger,  ///< a sequence's numbered trigger
    ChargeStage,      ///< a sequence's charge stage (starts at `time`, lasts `length`)
};

/// @brief One thing keyed on a time of a clip or sequence.
struct AnimEvent {
    AnimEventKind kind = AnimEventKind::Trigger;
    float time = 0.0f;      ///< seconds from the start
    float length = 0.0f;    ///< seconds it lasts (steps and charge stages), else 0
    uint64_t token = 0;     ///< its name token, 0 = none
    std::string name;       ///< short label for the marker and the list
    std::string payload;    ///< what it carries, as text
    uint32_t fileId = 0;    ///< a file it names (a sound file, a property's strVal); 0 = none
    bool proven = true;     ///< false = shown as stored, the meaning is UNPROVEN
};

/// @brief One clip a file holds or declares.
struct AnimClipInfo {
    uint64_t token = 0;       ///< 0 for an animation-only file's clip
    std::string name;         ///< the token as the engine prints it, else the Granny name
    std::string grannyName;   ///< the name in the blob, when one was decoded
    int ownIndex = -1;        ///< index among the file's own bank clips; -1 = declared by an import
    uint32_t bankFileId = 0;  ///< the import that declares it; 0 = this file's own bank
    uint32_t fullFileId = 0;  ///< `animLod.fileFull`: the file the full clip streams from
    bool decoded = false;     ///< duration, timeStep, frames, tracks come from a blob in this file
    bool reduced = false;     ///< ... and that blob is the reduced (LOD) stand-in
    bool malformed = false;   ///< the blob did not decode (`error` says why)
    std::string error;
    float duration = 0.0f;    ///< seconds; an import-declared clip has the import's figure
    float timeStep = 0.0f;    ///< seconds per sample, 0 when not decoded
    int frames = 0;           ///< duration / timeStep, rounded (derived); 0 when not decoded
    int tracks = 0;           ///< bone tracks; 0 when not decoded
    float moveSpeed = 0.0f;
    bool additive = false;    ///< `isAdditive` is set
    uint32_t variantCount = 0;
    std::vector<std::string> bones;  ///< the bone each track drives, when decoded
    std::vector<AnimEvent> events;   ///< triggers, properties and visibility keys, by time
};

/// @brief An animation file, as far as its own bytes say.
struct AnimFileView {
    bool isModel = false;      ///< a MODL packfile that parsed
    bool hasAnim = false;      ///< it has an ANIM chunk
    bool hasBank = false;      ///< ... with a bank (named clips), not one inline clip
    bool hasSkeleton = false;  ///< it carries a rig of its own
    bool hasGeometry = false;
    int version = -1;          ///< ANIM chunk version
    std::string type;          ///< the resolved ModelFileAnimation* type
    uint32_t externalSkeleton = 0;  ///< the rig it names by fileId; 0 = none
    uint32_t modelReference = 0;    ///< BankV19..V21: the model this bank animates
    uint32_t soundScript = 0;       ///< its AMSP sound script
    size_t ownClips = 0;            ///< clips[0 .. ownClips) are in this file's bank
    std::vector<AnimClipInfo> clips; ///< own clips, then the ones its imports declare
    std::vector<castlemist::model::AnimCompound> compounds;
    std::vector<uint64_t> fallbacks;
    std::vector<uint32_t> imports;   ///< the import banks' fileIds
    std::vector<std::string> joints; ///< its own rig's bone names
};

/// @brief Lists @p modl's clips. @p decode false skips the Granny decode (no
///        duration, frames, tracks or bones for own clips) and the geometry parse:
///        the clip directory of a model, for resolving a name to a clip.
AnimFileView read_anim_file(const std::vector<uint8_t>& modl, const nlohmann::json& tpl, bool decode = true);

/// Which clip to load: the file's own clip @p ownIndex, else the clip named @p token
/// (own bank first, then the imports, @p bankFileId first when given).
struct AnimClipRequest {
    uint64_t token = 0;
    int ownIndex = -1;
    uint32_t bankFileId = 0;
    bool parts = false;  ///< a name that plays three clips in a row (AnimCompound) loads them all
};

/// A clip ready to decode, with the events its bank entry keys.
struct AnimClipLoad {
    castlemist::model::AnimClip clip;
    std::vector<AnimEvent> events;  ///< as AnimClipInfo::events, read from the bank that holds the clip
    int part = -1;                  ///< of a clip in parts: 0 its start, 1 the loop, 2 the end
    std::vector<AnimClipLoad> next; ///< the parts that play after this one, in order
};

/// @brief One clip of @p modl with its full curves: the bank entry, then
///        `animLod.fileFull` when the entry holds no blob or the reduced one.
/// @return nullopt with @p error set when nothing playable was found.
std::optional<AnimClipLoad> fetch_anim_clip(const std::vector<uint8_t>& modl, const nlohmann::json& tpl,
                                            const AnimReadFile& read, const AnimClipRequest& what,
                                            std::string* error = nullptr);

/// Many clips of one file, full curves (fetch_anim_clip for each, but every bank is read once).
struct AnimClipBatch {
    std::vector<castlemist::model::AnimClip> clips;   ///< the ones found, in the order asked for
    std::vector<char> additive;                       ///< by clip: its bank says `isAdditive`
    /// The names asked for that are three clips in a row; those clips are among `clips`.
    std::vector<castlemist::model::AnimCompound> compounds;
};
/// @p stop is asked before each bank and clip; true ends it with what is there.
AnimClipBatch fetch_anim_clips(const std::vector<uint8_t>& modl, const nlohmann::json& tpl, const AnimReadFile& read,
                               const std::vector<uint64_t>& tokens, const std::function<bool()>& stop = {});

/// @brief Reads files of @p dat by fileId (decompressed; empty when missing). The
///        reader keeps a reference to @p dat.
AnimReadFile anim_file_reader(Gw2Dat& dat);
/// The entry with base id @p baseId, decompressed; empty when missing or unreadable.
std::vector<uint8_t> anim_read_base(Gw2Dat& dat, uint32_t baseId);

/// @brief A model to play clips on, from its MODL bytes: rig, meshes and textures
///        as a model load builds them, its animation imports not opened and no clip
///        (set_preview_clips() adds them). Null when the file has no mesh and no rig.
std::shared_ptr<ModelPreview> build_anim_host(const std::vector<uint8_t>& modl, Gw2Dat& dat, const nlohmann::json& tpl);
/// @brief The same file as a full model load builds it: every imported bank opened
///        and every clip decoded (what the entry showed before the animation viewer).
std::shared_ptr<ModelPreview> build_anim_model_full(const std::vector<uint8_t>& modl, Gw2Dat& dat, const nlohmann::json& tpl);

/// @brief Light opening of animation entries, for a host that has the animation
///        viewer (the browser shell turns it on; off by default, so the classic window
///        and every other caller of extract_entry are unchanged). When on:
///        - a MODL without geometry opens with its own clips only, its imported banks
///          listed and not opened (a race skeleton file imports 78 banks, 2000 clips);
///        - the anic graph opens as its text summary, without loading a bound model.
void set_animation_entries_light(bool on);
bool animation_entries_light();

/// @brief Replaces @p model's clips by @p clips, decoded as a model load decodes
///        them, and binds their effect tracks to the model's joints.
void set_preview_clips(ModelPreview& model, const std::vector<castlemist::model::AnimClip>& clips);

/// How many of a clip's bone tracks name a joint of a rig.
struct AnimFit {
    int matched = 0;
    int tracks = 0;
};
AnimFit clip_fit(const std::vector<std::string>& trackBones, const std::vector<std::string>& jointNames);

/// @brief The sounds @p script plays into the clip named @p clipToken: one event per
///        marker of the trigger key with that token, the cue's metaSound in the payload.
std::vector<AnimEvent> sound_events(const castlemist::model::SoundScript& script, uint64_t clipToken);

/// @brief The anic file: its machines and what its other chunks hold.
struct AnimGraphView {
    bool ok = false;  ///< a `mach` chunk the template knows
    castlemist::model::AnimMachineSet set;
    castlemist::model::AnimGraphExtras extras;
    /// sequence id -> index in extras.sequences
    std::unordered_map<uint64_t, size_t> sequenceIndex;
};
AnimGraphView read_anim_graph(const std::vector<uint8_t>& anic, const nlohmann::json& tpl);

/// @brief A sequence variant's steps, charge stages and triggers as events. The times are
///        places on the clip, in seconds: the stored milliseconds, each multiplied by the
///        speed the clip plays at then (see the file comment). The payload has the stored ones.
std::vector<AnimEvent> sequence_events(const castlemist::model::AnimSequenceData& data);
/// The same, on the file's own time: a step's milliseconds, not the clip's time.
std::vector<AnimEvent> sequence_events_plain(const castlemist::model::AnimSequenceData& data);
/// Where the clip is, in seconds, @p ms milliseconds after the variant starts.
double sequence_clip_time(const castlemist::model::AnimSequenceData& data, double ms);
/// What a step's flags say ("the repeat starts here", ...); empty for the ones not known.
std::string sequence_flags_text(uint32_t flags);
/// True when every flag set on a step is one sequence_flags_text() knows.
bool sequence_flags_known(uint32_t flags);
/// What a trigger number does ("the cast ends"); empty for the ones not known.
std::string sequence_trigger_text(uint32_t number);
/// What the game does with a clip property of this id; empty for one its list does not have.
std::string clip_property_text(uint64_t id);
/// The sum of the variant's step durations, in seconds.
float sequence_length(const castlemist::model::AnimSequenceData& data);

/// @brief Which models use an animation file: bank file or clip file -> the models
///        (fileIds) whose imports reach it. Built from the models the anic file binds.
struct AnimHostMap {
    std::unordered_map<uint32_t, std::vector<uint32_t>> hosts;  ///< at most 8 per file
    /// Model -> the clip tokens it lists, its own and those its imports declare (as
    /// read_anim_file lists them), sorted: which model has a clip, without reading it.
    std::unordered_map<uint32_t, std::vector<uint64_t>> tokens;
    size_t models = 0, banks = 0, clips = 0;  ///< what was read to build it
    bool complete = false;                    ///< false = cancelled part way
};
AnimHostMap build_anim_host_map(const std::vector<uint32_t>& modelFileIds, const nlohmann::json& tpl,
                                const AnimReadFile& read, const std::function<bool()>& cancelled = {});

} // namespace castlemist::extract
