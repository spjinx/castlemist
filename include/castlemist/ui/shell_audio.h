/// @file
/// @brief The browser shell's audio viewers, below the Slint surface: the rows a voice
///        bank index (ABIX) and a sound script (AMSP) list, the session that reads
///        banks and sounds on a worker, and the bridge to the classic pane and the
///        player.
/// @ingroup ui
///
/// Three parts, in the order a selection passes through them:
///   - AudioSession takes the entry's bytes, reads them on its worker
///     (extract/audio_view.h) and publishes an AudioState on the UI thread: the index
///     or the script, the bank on show, what is known of the sound files a script
///     names, and the sound being played. A sound is read from the archive and
///     decoded on the worker; only starting the device happens on the UI thread.
///   - The row builders turn that state into what the lists draw. Pure, tested
///     headless (tests/test_ui_shell_audio.cpp).
///   - audio_doc_entry() says what the classic pane holds; the entry's own bytes stay
///     current there for Structure, Hex, Raw and the raw exports.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/echo_settings.h"
#include "castlemist/media/audio_player.h"

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- labels --

/// "164 B", "53.0 KiB", "3.10 MiB".
std::string audio_size_label(uint64_t bytes);
/// "6.34 s"; "" when the file does not say.
std::string audio_length_label(float seconds);
/// "0:01.4 / 0:06.3".
std::string audio_time_label(double position, double duration);
/// "38,130".
std::string audio_count_label(uint64_t n);
/// ".mp3" for "MP3", ".ogg" for "Ogg Vorbis", ...; ".bin" for a codec without a name.
std::string audio_extension(const std::string& codec);

// ------------------------------------------------------------ bank index --

/// A language the index has banks for: one tab.
struct BankLanguageTab {
    int language = 0;       ///< index into BankIndexView::languages (the slot)
    std::string label;      ///< "English"
    uint32_t banks = 0;     ///< bank files it names
    bool named = true;      ///< false: Castlemist has no name for the slot
};
/// The languages that name at least one bank, in slot order.
std::vector<BankLanguageTab> bank_language_tabs(const castlemist::extract::BankIndexView& view);

/// The bank numbers the list shows, ascending. An empty @p filter gives every bank
/// some language names. Digits give the banks whose number starts with them, and the
/// bank a language names that file id for; "#12" only bank 12. Anything else: none.
std::vector<uint32_t> bank_index_filter(const castlemist::extract::BankIndexView& view, const std::string& filter);
/// "38,130 banks", "12 of 38,130 banks".
std::string bank_index_count_label(size_t shown, size_t all);

/// Which bank files are in the archive: per language slot, one byte per bank number.
using BankPresence = std::vector<std::vector<uint8_t>>;
/// One dot per tab for bank @p bank: 0 the language names none, 1 it names a file that
/// is not in this archive, 2 the file is there, 3 it names a file and whether the
/// archive has it is not known: without @p presence (still being looked up, or the
/// lookup failed), never drawn as there.
std::vector<int> bank_presence_dots(const castlemist::extract::BankIndexView& view, const std::vector<BankLanguageTab>& tabs,
                                    const BankPresence* presence, uint32_t bank);
struct AudioState;
/// The note beside the bank count: "checking the archive…" while the lookup runs,
/// "archive not checked: <why>" when it failed, else empty.
std::string bank_presence_note(const AudioState& s);
/// The legend under the bank list, for the dots bank_presence_dots() gives now.
std::string bank_presence_legend(const AudioState& s);

/// The line a voice speaks, from the text pack (the classic bank preview's own lookup).
struct BankLine {
    uint32_t voiceId = 0;
    uint32_t textId = 0;
    std::string text;   ///< UTF-8; empty when the text does not resolve
};

/// One line of the bank's sound table.
struct BankSoundRow {
    int sound = -1;         ///< index into BankView::sounds
    std::string slot;       ///< "8"
    std::string voice;      ///< the voice id
    std::string format;     ///< "MP3"; "encrypted", "unsupported", "unreadable"
    std::string length;     ///< "6.34 s"
    std::string size;       ///< "53.0 KiB"
    std::string note;       ///< the spoken line, or why the sound does not play
    int state = 0;          ///< extract::BankSoundState
    bool playable = false;
    bool exportable = false;
};
enum class BankColumn { Slot, Voice, Format, Length, Size };
std::vector<BankSoundRow> bank_sound_rows(const castlemist::extract::BankView& bank, const std::vector<BankLine>& lines,
                                          bool hideEncrypted, BankColumn column = BankColumn::Slot,
                                          bool descending = false);
/// "1 of 1 sounds playable"; "8 of 10 sounds playable, 2 likely encrypted".
std::string bank_playable_label(const castlemist::extract::BankView& bank);

// ---------------------------------------------------------- sound script --

enum class ScriptTab { Sounds, Triggers, Handlers, References, Properties, Playlists, Quieter, Mixes, Echo };

struct ScriptTabInfo {
    ScriptTab tab = ScriptTab::Sounds;
    std::string label;   ///< "Sounds"
    size_t count = 0;
};
/// The tabs of @p script with their counts; Quieter (what it turns down while it plays), and the audio settings'
/// Playlists, Mixes and Echo (places, grounds and mixing groups) only when it has some.
std::vector<ScriptTabInfo> script_tabs(const castlemist::extract::SoundScriptView& script);
/// "31 sounds, 147 files, 79 triggers, 33 handlers"
std::string script_summary(const castlemist::extract::SoundScriptView& script);
/// How a sound plays, in plain words, and only what is not normal: "Loops (guess)  ·
/// High priority (guess)  ·  At most 2 at once  ·  Fades out over 0.5 s". "" for a sound
/// that plays once, one at a time, at normal priority, with no fade over 0.05 s.
std::string script_sound_words(const castlemist::extract::ScriptSound& sound);
/// "volume 0.35 – 1", "pitch 1", "volume envelope 0.25 – 0.75"; @p what "": the value alone.
std::string script_param_label(const char* what, const castlemist::extract::ScriptParam& p);

enum class ScriptRowKind {
    Sound,      ///< a metaSound: name, category, files and bone, how it plays (script_sound_words)
    File,       ///< one sound file of a sound or a playlist
    Fields,     ///< "Fields": opens the stored fields of the sound above
    Field,      ///< one stored field, or the volume / pitch of an open sound: name and value
    Trigger,    ///< a trigger key
    Marker,     ///< one marker of a trigger: cue, time
    Handler,    ///< a handler: name, flags, size of its byte code
    Code,       ///< a line of what an open handler does
    Reference,  ///< a script reference: name and file
    Property,   ///< a property: name, token, number
    Heading,    ///< a heading inside the Properties tab
    Playlist,   ///< a music playlist of the global audio settings
    SharedScript, ///< a shared script this one uses; its sounds are the rows below it
    Mix,        ///< a mix of the global audio settings: what it does to each kind of sound is below it
};

/// One line of the script viewer's list.
struct ScriptRow {
    ScriptRowKind kind = ScriptRowKind::Heading;
    int depth = 0;
    int item = -1;          ///< index of the sound, trigger, handler, reference, property or playlist
    int sub = -1;           ///< the file or marker inside it
    uint64_t key = 0;       ///< stable id of an expandable row, for the expanded set
    std::string name;
    std::string chip;       ///< the category
    std::string a, b, c;    ///< the further columns
    std::string tip;
    bool expandable = false;
    bool expanded = false;
    bool playable = false;  ///< Play does something
    bool exportable = false;
    bool link = false;      ///< the row names a file that can be opened
    bool unproven = false;  ///< what it says is inferred, not read
    uint32_t fileId = 0;    ///< File, Reference: the file
    int sound = -1;         ///< the sound of this script Play plays (Sound, Marker, Handler)
};

/// What the session knows of one sound file a script names.
struct ScriptFileFacts {
    bool known = false;     ///< it was looked up
    bool present = false;   ///< the archive has the file
    /// The lookup itself failed (the archive threw), with why: not known absent. Play
    /// stays on, and describe_files() asks again the next time the file is asked for.
    std::string error;
    castlemist::extract::SoundFileInfo info;
    std::string extension;  ///< ".mp3": the file's own, for an export
};

/// A script the one on show shares with others (extract::script_shared_refs), read.
struct SharedScript {
    std::string name;      ///< the reference's: "rootanims"
    uint32_t fileId = 0;
    std::shared_ptr<const castlemist::extract::SoundScriptView> view;   ///< never null, ok
};
/// Sound numbers: a sound of the script itself is its index; sound @p index of shared
/// script @p group is shared_sound_id(group, index), so one number names either.
constexpr int kSharedSoundStep = 1 << 20;
int shared_sound_id(size_t group, int index);
/// What a sound number names: the script that holds it and its index there; a null
/// script when there is no such sound. @p shared: the shared script, or null for an own sound.
struct ScriptSoundAt {
    const castlemist::extract::SoundScriptView* script = nullptr;
    int index = -1;
    const SharedScript* shared = nullptr;
    explicit operator bool() const { return script != nullptr; }
    const castlemist::extract::ScriptSound& sound() const { return script->sounds[static_cast<size_t>(index)]; }
};
ScriptSoundAt script_sound_at(const castlemist::extract::SoundScriptView* own, const std::vector<SharedScript>& shared, int sound);
/// "Also uses the shared script rootanims  ·  155 sounds"
std::string shared_script_label(const SharedScript& shared);

struct ScriptPrograms;   // sound_programs.h

struct ScriptRowOptions {
    ScriptTab tab = ScriptTab::Sounds;
    std::string filter;                 ///< name or category contains (case ignored)
    std::string ground;                 ///< Sounds tab: only the steps on this ground word ("" = every sound)
    std::set<uint64_t> expanded;        ///< keys of the open rows
    /// Sounds tab: the shared scripts, each a group after the script's own sounds (not
    /// while a ground is chosen). Their rows' `item` and `sound` are shared_sound_id's.
    std::vector<SharedScript> shared;
    /// Every script this one uses, the shared ones first, and their programs ready to run:
    /// a marker then says which sound its cue starts. Null = only what the names tell.
    std::vector<SharedScript> uses;
    std::shared_ptr<const ScriptPrograms> programs;
    /// What is known of a file; null function or null result = not looked up yet.
    std::function<const ScriptFileFacts*(uint32_t fileId)> facts;
    /// An archive name for a file ("" = none); null function = file ids only.
    std::function<std::string(uint32_t fileId)> file_name;
};
std::vector<ScriptRow> script_rows(const castlemist::extract::SoundScriptView& script, const ScriptRowOptions& options);
uint64_t script_row_key(ScriptRowKind kind, int item);

/// A ground the script has steps for, as the viewer's ground choice lists it.
struct ScriptGroundChoice {
    std::string word;    ///< "snd"; "" = every ground (the first choice)
    std::string label;   ///< "Sand"; the raw word where the name is not sure; "All"
    size_t count = 0;    ///< its step sounds; for "All" every sound of the script
};
/// The ground choices of @p script: "All" first, then its grounds in the script's
/// order. Empty when the script has no step sounds.
std::vector<ScriptGroundChoice> script_ground_choices(const castlemist::extract::SoundScriptView& script);
/// The sound Play plays for a step on @p ground (script_step_for), or -1.
int script_ground_sound(const castlemist::extract::SoundScriptView& script, const std::string& ground);
/// What a step sound's name says: "Step on Sand, large, your own character". "" for a
/// sound that is no step.
std::string script_step_label(const castlemist::extract::SoundScriptView& script, int sound);
/// The files Play on sound @p sound may play, in the script's order.
std::vector<uint32_t> script_sound_files(const castlemist::extract::SoundScriptView& script, int sound);

// --------------------------------------------------------- volume, pitch --
//
// A script sound's volume and pitch, as the script viewer's sliders show and apply
// them. The script's numbers are read as a linear gain and a playback-rate ratio
// (kTuneUnitsNote): UNPROVEN, no template field or research note says which.

/// How a sound is played: a gain on its samples and a playback rate (pitch and speed
/// together). {1, 1} plays the file as it is.
struct AudioTuning {
    float volume = 1.0f;   ///< linear gain, castlemist::snd::apply_gain
    float pitch = 1.0f;    ///< rate ratio, castlemist::snd::resample_pitch
    // The sound's shape in the preview (2026-12-22), from the script (sound_tuning):
    float start = 0.0f;    ///< seconds of the file skipped first: the start offset drawn for this play
    float fadeIn = 0.0f;   ///< seconds, at the start
    float fadeOut = 0.0f;  ///< seconds, at the end: only a loop gets one (kPreviewLoops)
    int plays = 1;         ///< how often the file plays in a row: a loop's repeats
    /// The echo it plays with (castlemist::snd::apply_reverb): how much of it goes there; 0 = none.
    float echoSend = 0.0f;
    castlemist::audio::ReverbNumbers echo;
    bool operator==(const AudioTuning&) const = default;
};

/// How often the preview plays a looping sound whose loop count is 1 (the game's loop
/// has no end; the preview stops after these and fades out). A loop count above 1 is
/// played that often, at most kPreviewLoopsMax.
constexpr int kPreviewLoops = 3;
constexpr int kPreviewLoopsMax = 16;
/// A preview adds no further pass of a loop once it is this long.
constexpr double kPreviewLoopSeconds = 60.0;

/// What the viewer says of the units it reads the script's numbers in.
extern const char* const kTuneUnitsNote;

/// The volume slider: positions 0 .. kTuneVolumeMax are gains 0 .. 4 in steps of 0.01,
/// the gains castlemist::snd::apply_gain plays (kMaxGain): a louder script value shows
/// as it is in the note and plays at 4.
constexpr int kTuneVolumeMax = 400;
constexpr float kTuneVolumeTop = 4.0f;
/// The pitch slider: positions 0 .. kTunePitchMax are rates x0.25 .. x4 on a log scale,
/// 100 positions an octave, x1 in the middle.
constexpr int kTunePitchMax = 400;
int tune_volume_position(float volume);
float tune_volume_at(int position);
int tune_pitch_position(float pitch);
float tune_pitch_at(int position);
/// "0.80"; "x1.10".
std::string tune_volume_label(float volume);
std::string tune_pitch_label(float pitch);

/// Where a slider starts for one of a sound's parameters, and what the script says.
struct TuneStart {
    float value = 1.0f;   ///< the slider's start: the value the script sets
    std::string note;     ///< "script 0.6 – 1 (random): starts at 0.8, the middle"
};
/// @p pitch: the pitch parameter (a rate; one that is not positive starts at x1),
/// else the volume. A fixed value starts there; a random range or an envelope starts
/// in the middle of its range, and the note says so.
TuneStart tune_start(const castlemist::extract::ScriptParam& p, bool pitch);
/// Both sliders' start for sound @p sound of @p script, and its shape: the fade in, and
/// for a looping sound the repeats and the fade out; {1, 1} and no shape for no such sound.
/// A sound that does not loop gets no fade out: the script's fade out is taken to run
/// when the engine stops a sound, not at the file's own end (a GUESS).
AudioTuning sound_tuning(const castlemist::extract::SoundScriptView& script, int sound);
/// The start offset of one play of sound @p sound: @p draw (0 .. 1) placed in the
/// script's Min .. Max range, in seconds; 0 for no such sound or no range.
float sound_start_offset(const castlemist::extract::SoundScriptView& script, int sound, float draw);
/// "Looping"; "No looping (guess)": a ScriptEnum for a label, the guess said.
std::string script_enum_label(const castlemist::extract::ScriptEnum& e);
/// The gain file @p fileId of sound @p sound plays with at volume @p volume: times the
/// file's own volume in the sound and the script's volume (UNPROVEN that they multiply).
float tune_file_gain(const castlemist::extract::SoundScriptView& script, int sound, uint32_t fileId, float volume);

// ------------------------------------------------------------------ echo --

/// A place whose echo the viewer can play a sound with.
struct EchoChoice {
    uint64_t name = 0;      ///< its token in the audio settings
    std::string label;      ///< "Cave"; "Cave (from this script)" for the one the script turns on
    bool own = false;       ///< the script turns it on
};
/// The places of the audio settings, in their order; the one @p script turns on comes first.
std::vector<EchoChoice> echo_choices(const castlemist::extract::EchoSettings& settings, const castlemist::extract::SoundScriptView& script);
/// How much of @p sound the viewer sends into the echo: as heard from the middle of its
/// curve (extract::echo_listen_distance). 0 = the game plays it dry.
float echo_send(const castlemist::extract::EchoSettings& settings, const castlemist::extract::ScriptSound& sound);
/// The line beside the Echo switch: what the place @p place sounds like, or what the switch does.
/// @p send: echo_send.
std::string echo_note(const castlemist::extract::EchoSettings& settings, const castlemist::extract::SoundScriptView& script, uint64_t place,
                      float send, bool on);

// --------------------------------------------------------------- session --

/// How the session reads the archive. Opened and used on the session's worker only.
struct AudioSource {
    virtual ~AudioSource() = default;
    /// Decompressed bytes of the file; empty = missing.
    virtual std::vector<uint8_t> read_file(uint32_t fileId) = 0;
    /// One byte per file id: 1 when the archive has it.
    virtual std::vector<uint8_t> files_present(const std::vector<uint32_t>& fileIds) = 0;
    /// The lines the voices of the bank @p bank speak; empty where the text pack names
    /// none. The first call may take a while (extract::bank_voice_lines).
    virtual std::vector<BankLine> bank_lines(const std::vector<uint8_t>& bank) = 0;
};
/// The archive at @p datPath, opened on first use.
std::unique_ptr<AudioSource> audio_dat_source(const std::string& datPath);

/// The sound the player holds or is about to hold.
struct AudioPlayback {
    uint64_t serial = 0;        ///< grows with every play request and every result
    bool loading = false;       ///< being read and decoded
    bool ready = false;         ///< decoded and handed to the player
    std::string label;          ///< "death  ·  file 13227"
    std::string error;
    std::string codec;
    double seconds = 0.0;
    unsigned channels = 0, sampleRate = 0;
    uint64_t bytes = 0;         ///< the encoded file's size
    uint32_t fileId = 0;        ///< script: the file; bank: the bank's file
    int bank_sound = -1;        ///< bank: index into the bank's sounds
    AudioTuning tuning;         ///< what it was played with
    int plays = 1;              ///< passes of the file in the clip: tuning.plays, or fewer for a long file
};

/// Who a script file plays for: the sound @p item (or the playlist, @p playlist) whose
/// row holds it, as that row's script_row_key. Never 0.
uint64_t script_file_owner(bool playlist, int item);
/// True when file @p fileId played for @p rowOwner is the clip on show in @p b, which
/// plays for @p playingOwner: the same file for the same sound or playlist. Play on its
/// row then pauses or goes on; another sound sharing the file starts with its own values.
bool script_file_on_show(const AudioPlayback& b, uint64_t playingOwner, uint64_t rowOwner, uint32_t fileId);

/// What the viewers show. Read on the UI thread; `serial` grows with every change.
struct AudioState {
    int kind = 0;               ///< 0 nothing, 1 a bank index, 2 a sound script, 3 a standalone bank
    uint64_t serial = 0;
    uint32_t base = 0;
    bool loading = false;       ///< the entry is being read
    std::string error;          ///< why it did not read

    // ---- kind 1 ----
    std::shared_ptr<const castlemist::extract::BankIndexView> index;
    std::shared_ptr<const BankPresence> presence;   ///< null until the archive was asked
    std::string presence_error;   ///< the presence lookup failed, why (presence stays null)
    uint64_t bank_serial = 0;   ///< grows when the bank on show changes
    int bank = -1;              ///< the bank number picked
    int language = -1;          ///< the language slot picked
    uint32_t bank_file = 0;     ///< the file that language names for the bank; 0 = none
    bool bank_loading = false;
    std::string bank_error;     ///< "not in this archive", or why it did not read
    std::shared_ptr<const castlemist::extract::BankView> bank_view;
    std::vector<BankLine> bank_lines;

    // ---- kind 2 ----
    std::shared_ptr<const castlemist::extract::SoundScriptView> script;
    std::vector<SharedScript> shared;   ///< the shared scripts it uses, once read; one that did not read is left out
    std::vector<SharedScript> uses;     ///< every script it uses, `shared` first
    std::shared_ptr<const ScriptPrograms> programs;   ///< its handlers and theirs, ready to run; null until read
    uint64_t shared_serial = 0; ///< grows when `shared`, `uses` and `programs` change
    uint64_t facts_serial = 0;  ///< grows when `facts` gains entries
    std::unordered_map<uint32_t, ScriptFileFacts> facts;
    /// The game's echoes, read once a script is open; null until then, or when they did not read.
    std::shared_ptr<const castlemist::extract::EchoSettings> echo;

    // ---- both ----
    AudioPlayback playback;
    std::string notice;         ///< the last export's outcome
    bool notice_is_error = false;
};

/// The player the session drives. The application's is castlemist::snd (one clip at a
/// time, on the UI thread); tests give one that plays nothing.
struct AudioPlayer {
    std::function<bool(castlemist::snd::Pcm&&)> start;
    std::function<void()> stop;
    std::function<bool(double)> seek;        ///< jumps there and plays on
    std::function<bool()> playing;
    std::function<double()> position;
    std::function<double()> duration;        ///< of the clip it holds
    /// The player's playback generation (snd::playback_generation), read when a sound
    /// is asked for: a decode that comes back under another is not started. Unset, no
    /// check.
    std::function<uint64_t()> generation;
};

/// @brief Reads what the audio viewers show, one worker thread behind the UI.
///
/// Every call is made on the UI thread and returns at once; the worker's results
/// arrive through `post` (the UI thread's queue) and `changed` is called after each.
/// A newer open_*() or close() drops whatever the worker still owes the old entry.
class AudioSession {
public:
    struct Env {
        std::function<std::unique_ptr<AudioSource>()> open;          ///< called on the worker
        std::function<void(std::function<void()>)> post;             ///< runs the call on the UI thread
        std::function<std::shared_ptr<const nlohmann::json>()> tpl;  ///< the struct template (worker)
        std::function<void()> changed;                               ///< UI thread: the state changed
        /// Decodes an audio file to at most the given samples, on the worker
        /// (castlemist::snd::decode).
        std::function<bool(const uint8_t*, size_t, castlemist::snd::Pcm&, size_t maxSamples)> decode;
        AudioPlayer player;                                          ///< used on the UI thread only
    };
    explicit AudioSession(Env env);
    ~AudioSession();
    AudioSession(const AudioSession&) = delete;
    AudioSession& operator=(const AudioSession&) = delete;

    const AudioState& state() const;

    void open_bank(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes);
    void open_index(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes);
    void open_script(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes);
    /// Lets go of the entry, and stops a sound this session started.
    void close();

    /// Kind 1: show bank @p bank as language slot @p language names it.
    void select_bank(int bank, int language);
    /// Kind 2: look up the sound files @p fileIds (those not known yet).
    void describe_files(const std::vector<uint32_t>& fileIds);

    /// Plays sound @p index of the bank on show / sound file @p fileId. Read and
    /// decoded on the worker; `playback` says when it is in the player.
    /// @p tuning: the gain and rate the file plays with (a script sound's volume and
    /// pitch); the decode keeps what fits castlemist::snd::kMaxDecodedSamples once
    /// resampled. @p from: seconds into the tuned clip it starts at.
    /// @p label is taken by value: the playback's own label may be passed.
    void play_bank_sound(int index, std::string label);
    void play_file(uint32_t fileId, std::string label, AudioTuning tuning = {}, double from = 0.0);
    /// The file on show (play_file) plays with @p tuning from here on: a request still
    /// decoding is replaced by one with the new values, a clip playing or paused plays
    /// again from the same place in it (its length follows the rate). A clip that ran
    /// to its end is left as it is: toggle_pause() with the tuning starts it afresh.
    /// Nothing for a bank sound, or for the tuning it already has.
    void retune(AudioTuning tuning);
    /// Writes the encoded file to @p path, on the worker; `notice` says how it went.
    void export_bank_sound(int index, const std::wstring& path);
    void export_file(uint32_t fileId, const std::wstring& path);

    // ---- the transport: the player is the application's one (castlemist::snd) ----
    /// Stops the sound and lets go of it (`playback.ready` false).
    void stop();
    /// Pause keeps the place; a second call goes on from there. A clip that ran to its
    /// end starts again; with @p want other than what that file was loaded with, it is
    /// decoded again with @p want, so Play never repeats the old values.
    void toggle_pause(const AudioTuning* want = nullptr);
    void seek(double seconds);
    bool playing() const;
    bool paused() const;
    double position() const;
    double duration() const;
    /// Decoded samples are silenced before they reach the device: the transport runs,
    /// nothing is heard (the screenshot tour).
    void set_muted(bool muted);

    /// Waits until the worker has nothing left to do (tests).
    void drain();
    /// Whether the worker has nothing in hand and nothing queued. Results it posted
    /// may still be on their way to the UI thread.
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/// The session's surroundings for the archive at @p datPath: `open`, `tpl`, `decode`
/// and `player` are filled (the struct template and the player are the application's
/// own), `post` and `changed` are the caller's.
AudioSession::Env audio_session_env(const std::string& datPath);

// ---------------------------------------------------------------- bridge --

/// What kind of audio document the classic pane holds: 0 none, 1 a voice bank index
/// (ABIX), 2 a sound script (AMSP) while the struct template is loaded, 3 a bank (ABNK).
int audio_doc_kind();

struct AudioDocEntry {
    int kind = 0;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;  ///< a copy of the decompressed entry
    std::string dat_path;
};
AudioDocEntry audio_doc_entry();

/// Tells the extractor the script viewer is there (extract::set_sound_script_viewer):
/// the main preview then opens a sound script without loading every sound it names.
void audio_viewer_enable(bool on);

} // namespace castlemist::ui::shell
