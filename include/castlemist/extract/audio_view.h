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
///   - A handler's `byteCode` is NOT decoded. Its bytes hold token literals after the
///     byte pair 04 02 (on file 13359 the handler "hsick" holds the token "sick", the
///     name of a sound of the script, at such a place). A handler is linked to the
///     sounds of its script whose name occurs that way, and the link is UNPROVEN:
///     what the code does with the name was not read from the client.
///   - What a marker's `type`, a sound's `flags` and the mode bytes mean is UNPROVEN;
///     they are shown as stored.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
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

/// A parameter the engine may fix, draw at random or drive by an envelope.
struct ScriptParam {
    int type = 0;            ///< 0 a value, 1 random between lo and hi, 2 an envelope; as stored
    float lo = 0.0f, hi = 0.0f;
    int points = 0;          ///< envelope points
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
    std::vector<uint8_t> code;   ///< the byteCode, not decoded
    /// Sounds of this script whose name occurs in `code` as a token literal. UNPROVEN.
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
    std::vector<ScriptField> fields;       ///< the script's own fields (ScriptFileData)
    bool audioSettings = false;            ///< it carries the global audio settings
    std::vector<ScriptField> settings;     ///< their own fields (AudioSettingsData)
    std::vector<ScriptPlaylist> playlists;
    size_t fileCount = 0;                  ///< sound files named, over every sound
    size_t markerCount = 0;
    /// Some nested list was left out: the script names shared lists more often than the
    /// reader's budget lets it copy them (castlemist::model::Extractor::spend).
    bool truncated = false;
};

/// Reads the AMSP chunk of @p bytes with struct template @p tpl. `ok` false with
/// `error` when it is no sound script or the template has no layout for its version.
SoundScriptView read_sound_script(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl);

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
