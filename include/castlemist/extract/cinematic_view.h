/// @file
/// @brief What the shell's cinematic viewer shows of a CINP: every sequence with its
///        track groups, tracks and keys (curve, flag and trigger), the dialogue lines
///        and the files the scene names. Everything read by struct, nothing played.
/// @ingroup extract
///
/// The layout is the packfile template's SceneDataV6 through SceneDataV36
/// (docs/research/gw2-cinematic-tracks.md), the same one parse_cscn_tracks() reads.
/// The older versions keep the same records with fields in another order, and lack
/// some: no voice id before v14, no file name list before v8, no scene-level group
/// before v21, no sequence flags before v23 (the table is in cinematic_view.cpp).
/// This reader also keeps what that one leaves out: the trigger keys, a group's flags
/// and properties, a sequence's length, scripts and map, and the scene's resources.
///
/// What is PROVEN and what is not (2026-12-19):
///   - Field names and order come from the template. The template's TrackGroupData and
///     TrackData of v30 and v31 name the same 40-byte TriggerKeyData and the same
///     PropertyData { value, pathVal, type } as v32 to v36 (TriggerKeyDataV30_1120,
///     PropertyDataV31_2C20), so every supported version reads its triggers and
///     properties the same way. The archive census (tests/test_extract_cinematic_view_dat.cpp)
///     checks every trigger time is finite.
///   - The group kinds are inferred (cscn_group_kind) and are UNPROVEN labels.
///   - A dialogue line is a trigger whose token1 is a text resource's name: the link
///     the subtitle reader already uses (parse_cscn_subtitles). That the trigger's time
///     is when the line is spoken is UNPROVEN: on movies the text shows later, when the
///     group's flag track turns on.
///   - On a dialogue trigger token2 names a subtitle style: across the archive it takes
///     only "banner sub", "normal large", "heading c" and "normal" (census in
///     test_extract_cinematic_view_dat.cpp). The flag bytes and the four values are
///     UNPROVEN and shown as stored.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/extract/cinematic.h"

namespace castlemist::extract {

/// TriggerKeyData: { float time; byte flags1..4; token64 token1, token2; float value1..4 }.
struct CinematicTrigger {
    float time = 0.0f;
    std::array<uint8_t, 4> flags{};
    uint64_t token1 = 0, token2 = 0;
    std::array<float, 4> value{};
};

struct CinematicTrackView {
    uint64_t name = 0;  ///< qword in the template
    uint8_t type = 0;
    std::vector<CinematicCurveKey> curveKey;
    std::vector<CinematicFlagKey> flagKey;
    std::vector<CinematicTrigger> triggerKey;
};

/// PropertyData: { qword value; filename pathVal; byte type }.
struct CinematicProperty {
    uint64_t value = 0;
    uint32_t fileId = 0;  ///< pathVal; 0 = none
    uint8_t type = 0;
};

struct CinematicGroupView {
    uint64_t name = 0;  ///< token64
    uint32_t flags = 0;
    uint8_t type = 0;
    CinematicGroupKind kind = CinematicGroupKind::Unknown;
    std::vector<CinematicProperty> prop;
    std::vector<CinematicTrackView> track;

    /// Unique, nonempty 7/8/9 light curves at matching times, in channel order.
    using LightCurves = std::array<std::span<const CinematicCurveKey>, 3>;
    std::optional<LightCurves> lightCurves() const;
};

struct CinematicSequenceView {
    uint64_t name = 0, playScript = 0, updateScript = 0;  ///< token64
    uint32_t environmentMap = 0;                            ///< fileId; 0 = none
    std::wstring map, clientMap;
    float length = 0.0f;                                    ///< seconds
    uint32_t flags = 0;
    std::vector<CinematicGroupView> trackGroup;
};

/// TextResourceData: { qword name; dword index; dword voiceId; TextEntryData textEntry[] }.
struct CinematicText {
    struct Entry {
        uint8_t language = 0;
        std::wstring text;
    };
    uint64_t name = 0;
    uint32_t index = 0;
    uint32_t voiceId = 0;
    std::vector<Entry> entries;
};

/// FileNameRefData: { qword name; filename fileName }.
struct CinematicFileName {
    uint64_t name = 0;
    uint32_t fileId = 0;
};

/// ScriptData: { qword name; byte byteCode[] }. The byte code is not decoded.
struct CinematicScript {
    uint64_t name = 0;
    uint32_t bytes = 0;
};

/// SpeciesResourceData (v34 on): { byte16 speciesId; token64 name, modelId, modelVariant }.
struct CinematicSpecies {
    std::array<uint8_t, 16> id{};
    uint64_t name = 0, modelId = 0, modelVariant = 0;
};

/// AmbientLightData: four ColorDefData { float intensity; byte3 color } and a name.
struct CinematicAmbient {
    uint64_t name = 0;
    std::array<float, 4> intensity{};
    std::array<uint32_t, 4> rgb{};  ///< 0xRRGGBB as stored (byte order b, g, r UNPROVEN)
};

struct CinematicView {
    bool ok = false;
    std::string error;          ///< why it did not read ("" when ok)
    int version = 0;            ///< the CSCN chunk version; 0 = no CSCN chunk
    int pointerSize = 0;
    uint64_t startingSequence = 0;
    int startIndex = -1;        ///< the sequence named startingSequence; -1 = none matches
    std::vector<CinematicSequenceView> sequence;
    std::optional<CinematicGroupView> trackGroup;  ///< SceneData.trackGroup when not in a sequence
    std::vector<CinematicText> text;
    std::vector<CinematicFileName> fileName;
    std::vector<CinematicScript> script;
    std::vector<CinematicSpecies> species;
    std::vector<CinematicAmbient> ambient;
    /// A resource list that did not read, by name ("textResource: bad span"). The
    /// timeline still shows; only that list is empty.
    std::vector<std::string> resourceErrors;
    /// How much of the chunk the layout accounts for, both counted from the scene record:
    /// where the records stop (the chunk's pointer table starts there) and the furthest
    /// byte a record, key, string or file reference of this reading ends at. The same,
    /// or up to three padding bytes apart, when the layout fits the file.
    size_t dataBytes = 0, readBytes = 0;
    /// The pointers the chunk's table lists and the ones this reading followed (a text
    /// cut short by a limit is not a difference). Equal when no record was left out.
    /// The archive census checks both pairs on every file.
    size_t pointersListed = 0, pointersRead = 0;

    size_t groupCount() const;
    size_t trackCount() const;
    size_t curveKeyCount() const;
    size_t flagKeyCount() const;
    size_t triggerKeyCount() const;
};

/// The CSCN versions read_cinematic() has a layout for. v0 to v5 are not in the archive.
inline constexpr int kCinematicFirstVersion = 6, kCinematicLastVersion = 36;

/// Reads the CSCN chunk of @p blob (a CINP). `ok` false with `error` when there is
/// no CSCN chunk, its version has no layout here (v6 to v36 do), or the timeline is
/// malformed: no partial timeline then, as parse_cscn_tracks(). The resource lists
/// read one by one; a bad one is named in `resourceErrors` and left empty.
CinematicView read_cinematic(const std::vector<uint8_t>& blob);

/// The CSCN chunk version of @p blob, 0 without one: says why read_cinematic declined.
int cinematic_chunk_version(const std::vector<uint8_t>& blob);

// ------------------------------------------------------------- dialogue --

/// One line of dialogue: a trigger that loads a text resource.
struct CinematicLine {
    int sequence = -1;
    int group = -1;            ///< in the sequence's trackGroup
    int track = -1;
    int trigger = -1;
    float time = 0.0f;         ///< the trigger's time
    /// When the group's flag track shows it (0 to 1 edge at or after the trigger, up to
    /// the next 1 to 0 edge); both < 0 when the group has no flag track that does.
    float shownFrom = -1.0f, shownTo = -1.0f;
    int text = -1;             ///< index into CinematicView::text
    uint32_t voiceId = 0;
    std::wstring inlineText;   ///< language 0 if the pack carries it, else the first entry
    uint64_t style = 0;        ///< token2 of the trigger: the subtitle style ("banner sub", "normal", ...)
};

/// Who says a line, when the line's own text says so: "Zojja: Stop right there!" gives
/// "Zojja" and leaves "Stop right there!" in @p line. A name is one to five words that
/// each start with a capital letter (small joining words aside: "Eye of Zhaitan"),
/// or several such names with commas between them ("Canach, Kasmeer"). Anything else
/// before a colon is part of the sentence ("But let's be honest: you knew."): "" then,
/// and @p line is the whole text. A one-word sentence opener ("Listen: ...") would
/// pass as a name; the archive of 2026-12 has none among its 1,852 lines. Scripts
/// without capitals (Chinese, Korean) never name a speaker here.
std::wstring cinematic_speaker(const std::wstring& text, std::wstring* line = nullptr);

/// Every dialogue line of every sequence, sequence by sequence, in the
/// order they are shown (the trigger time where that is not known). A text resource
/// no trigger loads is not a line (dialogue_unplaced() counts them).
std::vector<CinematicLine> cinematic_dialogue(const CinematicView& view);
/// The text resources no trigger of the scene loads.
std::vector<int> cinematic_unplaced_texts(const CinematicView& view);

// ------------------------------------------------------------- resources --

/// Where the scene names a file.
enum class CinematicRefSource {
    FileName,        ///< ResourceData.fileNameRef
    Property,        ///< a track group's PropertyData.pathVal
    EnvironmentMap,  ///< SequenceData.environmentMap
};

struct CinematicResource {
    uint32_t fileId = 0;
    CinematicRefSource source = CinematicRefSource::FileName;
    uint64_t name = 0;       ///< the fileNameRef's name, or the group's name
    int sequence = -1;       ///< Property, EnvironmentMap
    int group = -1;          ///< Property
    CinematicGroupKind kind = CinematicGroupKind::Unknown;  ///< Property: the group's kind
    int uses = 1;            ///< how many places name this file (the first is described)
};

/// Every file the scene names, once each, in the order it first names them: the
/// fileNameRef list, then each sequence's environment map and its groups' properties.
std::vector<CinematicResource> cinematic_resources(const CinematicView& view);

/// What a referenced file is, from its first decompressed bytes: "model" (MODL),
/// "image" (ATEX and its kin, DDS, PNG, JPEG, WebP), "sound" (ASND, ABNK, MP3, Ogg),
/// "sound script" (AMSP), "movie" (Bink), "material" (AMAT), "map" (mapc),
/// "cinematic" (CINP), "strings" (strs), "packfile XXXX" for another packfile, else "file".
std::string cinematic_file_kind(const uint8_t* head, size_t size);

// ---------------------------------------------------------------- lookups --

/// The spoken line of a voice: the text pack's textId and the string where the string
/// keys resolve it (the voice bank viewer's own lookup, bank_voice_lines()).
struct CinematicVoiceText {
    uint32_t voiceId = 0;
    uint32_t textId = 0;     ///< 0 = the text pack names none (or no index is open)
    std::wstring text;       ///< empty when the string does not resolve
};

/// What the viewer asks the archive once a scene has read.
struct CinematicLookup {
    std::vector<CinematicVoiceText> voices;  ///< one per asked voice id, in that order
    std::vector<std::string> kinds;          ///< one per asked file: cinematic_file_kind(), "" when not in the archive
    std::string error;                       ///< the archive did not open ("" when it did)
};

/// Opens the archive at @p datPath once, reads the first bytes of each of @p fileIds and
/// looks up each of @p voiceIds. Slow the first time a session asks for a voice (the
/// voice map reads the text packs); run it on a worker.
CinematicLookup cinematic_lookup(const std::vector<uint32_t>& voiceIds, const std::vector<uint32_t>& fileIds,
                                 const std::string& datPath);

/// The text of a token64 name as the engine prints it (script_token_label); "" for 0.
std::string cinematic_name(uint64_t token);

} // namespace castlemist::extract
