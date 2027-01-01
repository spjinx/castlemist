/// @file
/// @brief What the audio viewers show of a voice bank index (ABIX), of one voice bank
///        (ABNK), of one sound (ASND) and of a sound script (AMSP): everything read
///        by struct, nothing decoded to samples.
/// @ingroup extract
///
/// The readers underneath are the ones the rest of Castlemist uses: the bank index
/// and the bank walk of castlemist/native/gw2_audio.hpp (docs/research/gw2-audio-banks.md),
/// and the struct template's script reader (castlemist::model::Extractor::parseSoundScript,
/// parseScriptLinks, parseAudioSettings, parseScriptDetails). This file only gathers
/// what they find into one view per file, with names as the engine prints them.
///
/// What is PROVEN and what is not (2026-12-18):
///   - Names. A sound's name and category, a trigger key, a marker's cue, a handler's
///     name, a script reference's name and a property's name are token64 values in the
///     bone-name packing; castlemist::model::labelName64 prints them. On the test
///     script (file 13359) they read as words: death, damage, voicegut, subcombat,
///     armortype. A property's `tokenValue` reads the same way (flesh, buckle).
///   - A bank index's language slots are numbered as the game's languages
///     (castlemist::core::language_name: 0 English, 2 French, 3 German, 5 Chinese
///     hold banks in the archive of 2026-12; 1 Korean and 4 Spanish are empty). The
///     index of that archive has 8 slots; Castlemist has no name for 6 and 7, which
///     are empty.
///   - Bank number N holds voice ids 10 N to 10 N + 9 (gw2-audio-banks.md).
///   - A handler's `byteCode` is a small program; castlemist/extract/sound_code.h reads
///     and runs it. A handler is linked here to the sounds of its script whose names the
///     program holds or can build by joining words; which of them it plays depends on
///     the values it runs with.
///   - A marker of `type` 0 fires its cue when the clip reaches its time; one of type 1
///     starts it once and lets it run while the clip plays, whatever its time.
///     A sound's `flags` are shown as stored; those that are known: docs/research/gw2-proofs-sound.md.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace castlemist::extract {

// -------------------------------------------------------- bank index (ABIX) --

struct BankIndexLanguage {
    uint32_t slot = 0;             ///< its place in bankLanguage[]: the game's language number
    std::string name;              ///< "English"; "Language 6" where Castlemist has no name
    bool named = true;
    std::vector<uint32_t> banks;   ///< bank number -> the bank's fileId, 0 = none
    uint32_t filled = 0;           ///< how many of `banks` name a file
    std::string error;             ///< why its list did not read ("" = it read)
};

/// What read_bank_index() reads at most. Every language slot may point at the same
/// bank list, so the lists are counted together: the game's index has 8 slots and
/// 197,268 list entries (38,130 bank numbers in use).
constexpr uint32_t kBankIndexMaxLanguages = 32;
constexpr uint32_t kBankIndexMaxEntries = 1u << 20;

struct BankIndexView {
    bool ok = false;
    std::string error;
    std::string note;             ///< what was left out over the limits above; "" for nothing
    int pointerSize = 0;
    std::vector<BankIndexLanguage> languages;  ///< the slots read, in file order
    uint32_t bankSlots = 0;                    ///< the longest list
    std::vector<uint32_t> used;                ///< bank numbers some language names, ascending

    /// The fileId language slot @p language names for bank @p bank; 0 = none.
    uint32_t bank_file(uint32_t language, uint32_t bank) const;
};

BankIndexView read_bank_index(const uint8_t* data, size_t size);

// --------------------------------------------------------- voice bank (ABNK) --

enum class BankSoundState {
    Playable,     ///< a whole MPEG or Ogg Vorbis file
    ExportOnly,   ///< a whole WAV or FLAC: the player does not decode it
    Encrypted,    ///< likely encrypted (high-entropy bytes, no audio stream)
    Unsupported,  ///< not a whole audio file of a known kind
    Unreadable,   ///< the slot does not read
};

struct BankSound {
    uint32_t slot = 0;
    uint32_t voiceId = 0;
    uint32_t flags = 0;
    BankSoundState state = BankSoundState::Unreadable;
    std::string codec;       ///< "MP3", "Ogg Vorbis", ...; empty without an audio file
    float length = 0.0f;     ///< seconds that play: the stored length less the stored offset
    size_t offset = 0;       ///< the audio file (or the span that is none) in the bank's bytes
    size_t size = 0;
    std::string status;      ///< "" when it plays, else why not (castlemist::audio::bankEntryStatus)
};

struct BankView {
    bool ok = false;
    std::string error;
    uint32_t version = 0;
    int pointerSize = 0;
    uint32_t slots = 0;          ///< every slot, the empty ones too
    uint32_t playable = 0;
    uint32_t encrypted = 0;
    std::vector<BankSound> sounds;   ///< the filled slots, in slot order
};

BankView read_bank(const uint8_t* data, size_t size);

/// The line a voice of a bank speaks: the text pack's textId for the voice id, and the
/// string where the string keys resolve it (the classic bank preview's own lookup).
struct BankVoiceLine {
    uint32_t voiceId = 0;
    uint32_t textId = 0;     ///< 0 = the text pack names none
    std::wstring text;       ///< empty when the string does not resolve
};
/// One line per voice of the bank at @p data that has a textId. Opens the archive at
/// @p datPath when the voice map or a string needs it; the first call of a session
/// builds the voice map (every txtv file), which takes a while.
std::vector<BankVoiceLine> bank_voice_lines(const uint8_t* data, size_t size, const std::string& datPath);

// --------------------------------------------------------------- sound (ASND) --

/// One sound file a script or a playlist names: an ASND entry, or a bare audio file.
struct SoundFileInfo {
    bool found = false;       ///< the bytes hold an audio file
    bool playable = false;    ///< ... in a codec the player decodes
    std::string codec;
    float length = 0.0f;      ///< seconds as stored (length less offset); 0 = the file does not say
    uint32_t channels = 0;    ///< as stored; 0 = the file does not say
    size_t size = 0;          ///< bytes of the audio file
    std::string status;       ///< "" when it plays, else why not
};
/// Reads @p data; when @p audio is given and an audio file was found, it receives that file.
SoundFileInfo read_sound_file(const uint8_t* data, size_t size, std::vector<uint8_t>* audio = nullptr);

// ------------------------------------------------------- sound script (AMSP) --

/// A stored number with the name Castlemist shows for it. `guess` true: the name is a
/// GUESS or there is none; false: what the value does was read in the game program, or
/// ArenaNet's audio tool shows the name next to it (script 84846). `text` is never empty:
/// a value with no name reads as its number.
struct ScriptEnum {
    int value = 0;
    std::string text;
    bool guess = true;
    bool named = false;   ///< `text` is a name, not just the number
};
/// @name The enum fields of a sound, by name
/// What the full scan of 21,201 scripts (2026-12-22) found, and what is proven, is in
/// docs/research/gw2-sound-scripts.md.
/// @{
ScriptEnum script_loop_mode(int v);          ///< 0 "No looping", 1 "Looping"
ScriptEnum script_position_mode(int v);      ///< 0 "World relative", 1 "Listener relative", 2 "Random spot around the listener"
ScriptEnum script_channel_priority(int v);   ///< 0 "Lowest priority" .. 4 "Highest priority"
ScriptEnum script_param_type(int v);         ///< 0 "Simple", 1 "Randomized", 2 "Envelope"
ScriptEnum script_envelope_input(int v);     ///< what a curve follows: 1 "Target distance", 2 "Angle to the camera" ...
ScriptEnum script_bias(int v);               ///< 0..4: where in the range most draws fall
/// @}

/// RangeData: Min, Max and the tool's "Bias" (the byte the template names `min` again).
struct ScriptRange {
    float lo = 0.0f, hi = 0.0f;
    int bias = 0;
    bool set() const { return lo != 0.0f || hi != 0.0f; }
};

/// An envelope: output over input, as stored.
struct ScriptEnvelope {
    int inputType = 0;
    std::string input;          ///< the named value that drives it ("timeofday"); "" = none
    float inputScale = 1.0f, inputOffset = 0.0f, outputScale = 1.0f, outputOffset = 0.0f;
    std::vector<std::pair<float, float>> points;   ///< (offset, value)
    bool legacy = false;        ///< read from the pre-version-30 fields (a guess that they mean the same)
};

/// A parameter the engine may fix, draw at random or drive by an envelope.
struct ScriptParam {
    int type = 0;            ///< 0 a value, 1 random between lo and hi, 2 an envelope; as stored
    float lo = 0.0f, hi = 0.0f;
    int points = 0;          ///< envelope points
    float value = 0.0f;      ///< the stored `value` (type 0)
    int bias = 0;            ///< the random value range's Bias
    ScriptRange time;        ///< the random time range ("Time Min / Max", seconds) and its Bias
    bool random = false;     ///< the random block is stored (whatever `type` says)
    bool envelope = false;   ///< the envelope block is stored
    ScriptEnvelope env;
};

/// One curve of a sound's attenuation block, by its template name ("lowPass").
struct ScriptCurve {
    std::string name;
    ScriptParam param;
};

struct ScriptFile {
    uint32_t fileId = 0;
    float weight = 1.0f, volume = 1.0f;
    uint64_t language = 0, condition = 0;
    std::string languageLabel, conditionLabel;
};

/// A field as stored, with the name the template gives it.
struct ScriptField {
    std::string name;
    std::string kind;    ///< the template's kind, or "array", "ptr", "filename"
    std::string value;   ///< numbers as numbers; a qword also as the name it prints as, when it prints as one
};

struct ScriptSound {
    uint64_t name = 0, category = 0;
    std::string label, categoryLabel;
    std::vector<ScriptFile> files;
    ScriptParam volume, pitch;
    bool attenuation = false;
    float fadeIn = 0.0f, fadeOut = 0.0f;
    uint32_t loopCount = 1, flags = 0;
    int loopMode = 0, playbackMode = 0, fileIterateMode = 0;
    std::vector<ScriptField> fields;   ///< every scalar field of the MetaSoundData
    // ---- 2026-12-22: the fields skipped before, as stored ----
    uint64_t bone = 0;                 ///< offsetBone: a skeleton name, lower case; 0 = none
    std::string boneLabel;             ///< "mouth", "spine03"
    int positionMode = 0, channelPriority = 0, channelMode = 0;
    uint32_t channelMax = 0;
    float channelFadeIn = 0.0f, channelFadeOut = 0.0f;
    float positionOffset[3] = {0.0f, 0.0f, 0.0f};
    ScriptRange positionAngle, positionRange;   ///< "Offset Angle" (degrees), "Offset Range"
    ScriptRange startOffset;                    ///< seconds into the file
    ScriptRange playLength, replayDelay, initialDelay, repeatCount, repeatTime;
    int repeatTimeFrom = 0;
    ScriptParam pan;
    float doppler = 0.0f;
    std::vector<ScriptCurve> curves;   ///< the attenuation curves the file's version has; empty without attenuation
    std::string endCueLabel;
};

struct ScriptMarker {
    uint64_t cue = 0, end = 0;
    std::string label, endLabel;
    float time = 0.0f;
    int type = 0;
    int handler = -1;   ///< the handler of this script named as the cue, or -1
    int sound = -1;     ///< the sound of this script named as the cue, or -1
};
struct ScriptTrigger {
    uint64_t name = 0;
    std::string label;
    std::vector<ScriptMarker> markers;
};

struct ScriptHandler {
    uint64_t name = 0;
    std::string label;
    uint32_t flags = 0;
    std::vector<uint8_t> code;   ///< the byteCode (sound_code.h)
    /// Sounds of this script whose name `code` holds or can build ("l" + "footlgsnd"), in
    /// the order the code has them (sound_code_words).
    std::vector<int> sounds;
};

struct ScriptReference {
    uint64_t name = 0;
    std::string label;
    uint32_t fileId = 0;
};

struct ScriptProperty {
    uint64_t name = 0, tokenValue = 0;
    std::string label, tokenLabel;
    float floatValue = 0.0f;
};

/// A music playlist of the global audio settings (AudioSettingsData.musicPlaylist).
struct ScriptPlaylist {
    uint64_t name = 0, category = 0;
    std::string label, categoryLabel;
    std::vector<ScriptFile> files;
    float volume = 1.0f, fadeIn = 0.0f, fadeOut = 0.0f;
    uint32_t flags = 0;
    int iterateMode = 0;
};

// ---------------------------------------------------------- shared scripts --

struct SoundScriptView;
/// True for the name a script gives the script it shares with others of its kind:
/// "rootanims", "rootanim", "root", "catroot": the word "root" first or last. 1,431 of
/// 21,201 scripts have such a reference, and every one names a sound script
/// (docs/research/gw2-sound-scripts.md, "Shared scripts").
bool script_shared_name(const std::string& refName);
/// The references of @p script to shared scripts, in its order, each file once.
std::vector<ScriptReference> script_shared_refs(const SoundScriptView& script);

// --------------------------------------------------------------- footsteps --
//
// A script picks its step sound by the ground. Two ways of naming are in the archive
// (docs/research/gw2-sound-scripts.md, "Footsteps"):
//
//   - a creature's own script: handlers `foot<size><ground>` ("footlgsnd"), each playing
//     the sound `l` + its name for the player's own character and `n` + its name for
//     everyone else;
//     (the `l` / `n` can be missing, an `f` / `r` can follow the size, and a two-digit
//     number can end the name: "footsmsnd", "lfootlgfwad", "lfootlgwad01");
//   - the shared footstep script (file 13211): sounds `<ground><foot><action>`
//     ("sndhdwkhl": sand, foot type "hd", walk, heel) and `<ground>slide`.
//
// The model below is read off the sounds' names. The names of the grounds are plain
// where the word is sure and the raw word where it is not.

/// A word of a step name with what it means. `sure` false: `name` is the raw word.
struct ScriptWord {
    std::string word;   ///< "snd"
    std::string name;   ///< "Sand"; the word itself when not sure
    bool sure = false;
};
/// A ground word ("snd", "wdh") or a terrain word ("sand01") by name.
ScriptWord script_ground(const std::string& word);
/// A step size: "sm" Small, "md" Medium, "lg" Large.
ScriptWord script_step_size(const std::string& word);
/// A step action: "wkhl" Walk, heel; "rnto" Run, toe; "jump", "land", "slide".
ScriptWord script_step_action(const std::string& word);

/// One step sound: a sound of the script and what its name says of it.
struct ScriptStep {
    int sound = -1;        ///< index into the script's sounds
    std::string ground;    ///< "snd"
    std::string size;      ///< "sm", "md", "lg"; "" when the name has none
    std::string part;      ///< "f" or "r" after the size ("lfootlgfwad"), raw: front / rear is a guess; "" when none
    std::string foot;      ///< the foot type word, "hd", "pw"; "" when the name has none
    std::string action;    ///< "wkhl", "slide"; "" when the name has none
    char who = 0;          ///< 'l' the player's own character, 'n' everyone else, 0 not said
    int handler = -1;      ///< the `foot<size><ground>` handler of this script, or -1
};
/// A line of a handler's terrain table: the map's terrain word and the ground it picks.
struct ScriptTerrain {
    std::string terrain;   ///< "sand01", "stn"; "" = no terrain
    std::string ground;    ///< "snd"
};
struct ScriptFootsteps {
    std::vector<std::string> grounds;   ///< the ground words that have a step, in the script's order
    std::vector<std::string> sizes, feet, actions;
    std::vector<ScriptStep> steps;      ///< in the script's order
    /// Terrain word to ground, read from the handlers' byte code.
    std::vector<ScriptTerrain> terrain;
    /// The script's own properties that pick a step: "" when it has none.
    std::string footType, surfaceType, armorType, sizeType, materialType, blingType;
    bool empty() const { return steps.empty(); }
};
/// The step sounds among @p soundNames (a script's sound names, by index).
ScriptFootsteps script_footsteps(const std::vector<std::string>& soundNames);
/// Adds the terrain lines of a handler's byte code to @p out (none twice, at most 64).
/// Reads only instructions of the form "if the value is this word, it becomes that ground
/// word"; any other code adds nothing. Never reads outside @p code.
void script_terrain_lines(const std::vector<uint8_t>& code, std::vector<ScriptTerrain>& out);
/// The step to play on @p ground: index into `steps`, or -1. Of the steps on that
/// ground it takes the one that fits best: @p size / @p foot / @p action when given
/// ("" = any), else the script's own foot type, the player's own sound before the
/// others', a walk before the rest.
int script_step_for(const ScriptFootsteps& steps, const std::string& ground, const std::string& size = std::string(),
                    const std::string& foot = std::string(), const std::string& action = std::string());

struct EchoSettings;   // extract/echo_settings.h
struct SoundMixes;     // extract/sound_mixes.h
struct SoundScriptView {
    bool ok = false;
    std::string error;
    int version = 0;              ///< the AMSP chunk's version
    int pointerSize = 0;
    std::string rootType;         ///< "ScriptFileDataV33"
    float volume = 1.0f;
    std::vector<ScriptSound> sounds;
    std::vector<ScriptTrigger> triggers;
    std::vector<ScriptHandler> handlers;
    std::vector<ScriptReference> references;
    std::vector<ScriptProperty> properties;
    ScriptFootsteps footsteps;             ///< its step sounds by ground; empty() when it has none
    std::vector<ScriptField> fields;       ///< the script's own fields (ScriptFileData)
    bool audioSettings = false;            ///< it carries the global audio settings
    std::vector<ScriptField> settings;     ///< their own fields (AudioSettingsData)
    std::vector<ScriptPlaylist> playlists;
    /// The echo the script turns on while it plays, by its name in the audio settings; 0 = none.
    uint64_t reverbOverride = 0;
    std::shared_ptr<const EchoSettings> echo;   ///< the settings' own echo part; null without audioSettings
    std::shared_ptr<const SoundMixes> mixes;    ///< ... and their mixes; null without
    size_t fileCount = 0;                  ///< sound files named, over every sound
    size_t markerCount = 0;
    /// Some nested list was left out: the script names shared lists more often than the
    /// reader's budget lets it copy them (castlemist::model::Extractor::spend).
    bool truncated = false;
};

/// Reads the AMSP chunk of @p bytes with struct template @p tpl. `ok` false with
/// `error` when it is no sound script or the template has no layout for its version.
SoundScriptView read_sound_script(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl);

/// A shared script a script gets to, read.
struct SharedSoundScript {
    ScriptReference from;          ///< the reference that names it: label and file
    std::vector<uint8_t> bytes;
    SoundScriptView view;          ///< ok
};
/// @brief The shared scripts of @p own (@p ownBytes): those it names, then those they name
///        (110 scripts have a chain of two or three), each file once and never @p own itself.
/// @param read decompressed bytes by fileId; empty or a throw = left out.
/// @param all  every script it uses, not only the shared ones ("subprop", "subfootstep"):
///             what a handler can reach. At most kUsedScriptsMost files are read then.
std::vector<SharedSoundScript> read_shared_scripts(const SoundScriptView& own, const std::vector<uint8_t>& ownBytes,
                                                   const std::function<std::vector<uint8_t>(uint32_t)>& read, const nlohmann::json& tpl,
                                                   bool all = false);
inline constexpr size_t kUsedScriptsMost = 48;

/// A token64 as the engine prints it (castlemist::model::labelName64), "" for 0.
std::string script_token_label(uint64_t token);
/// Whether @p token prints as a name: only letters, single gaps and the two digits.
bool script_token_is_name(uint64_t token);

// ----------------------------------------------- the script viewer's opening --

/// @name Light opening of sound scripts
/// @brief The classic preview of an AMSP loads every sound it names (up to 512 ASND
///        entries) before it shows anything. The shell's script viewer lists the
///        script at once and loads a sound when it is played, so the main preview's
///        extraction can stop at the script's bytes.
///
/// set_sound_script_viewer() says the viewer is there. An extraction then opens a
/// script light only inside a LightSoundScripts scope on its own thread, which the
/// main preview's worker holds; every other caller (the content browser's asset
/// preview, the command line) keeps loading the sounds, as before.
/// @{
void set_sound_script_viewer(bool on);
bool sound_script_viewer();
struct LightSoundScripts {
    LightSoundScripts();
    ~LightSoundScripts();
    LightSoundScripts(const LightSoundScripts&) = delete;
    LightSoundScripts& operator=(const LightSoundScripts&) = delete;
};
/// What entry_extractor asks: the viewer is on and this thread is inside a scope.
bool sound_scripts_light();
/// @}

} // namespace castlemist::extract
