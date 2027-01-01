/// @file
/// @brief The programs inside a sound script (AMSP): every handler carries `byteCode`
///        for a small stack machine of the game. This file reads that code, prints it
///        as instructions or as plain lines, and runs it, so the viewer can tell which
///        sound a handler starts for a given ground, foot or character.
/// @ingroup extract
///
/// The machine, its 20 instructions and the table of its 143 functions were read from the
/// game's program file without running it (docs/research/gw2-sound-scripts.md, "The byte
/// code"). All 80,963 handlers of the archive of 2026-12 decode with it from the first
/// byte to the last.
///
/// Nothing here trusts the code: every read is inside the buffer, a run has limits on
/// steps, stack, nesting, queued cues and time, and a damaged program ends with an error
/// text, never with a hang or a crash.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace castlemist::extract {

struct SoundScriptView;

// ------------------------------------------------------------------ reading --

enum class SoundOp : uint8_t {
    End = 0x00,          ///< leave the handler
    Load = 0x01,         ///< push a local value
    Store = 0x02,        ///< copy the top of the stack into a local value (it stays on the stack)
    PushNumber = 0x03,
    PushWord = 0x04,
    Pop = 0x05,
    Add = 0x06,          ///< numbers add, words join
    Subtract = 0x07,
    Multiply = 0x08,
    Divide = 0x09,
    Less = 0x0a,
    Equal = 0x0b,
    NotEqual = 0x0c,
    And = 0x0d,
    Or = 0x0e,
    JumpIfNot = 0x0f,
    JumpIf = 0x10,
    Jump = 0x11,
    Call = 0x12,         ///< one of the game's functions (sound_builtin)
    Modulo = 0x13,
};
inline constexpr size_t kSoundOpCount = 20;

struct SoundCodeOp {
    uint32_t at = 0;        ///< its byte offset; jump targets are byte offsets too
    SoundOp op = SoundOp::End;
    uint16_t arg = 0;       ///< local number, jump target or function number
    uint8_t type = 0;       ///< of a constant: 1 a number, 2 a word
    float number = 0.0f;
    uint64_t word = 0;
};

struct SoundCode {
    bool ok = false;        ///< every instruction is known and the last one ends at the last byte
    std::string error;
    std::vector<SoundCodeOp> ops;   ///< what was read, also when not ok
};
/// Reads @p size bytes at @p data. Every jump target must be the start of an instruction.
SoundCode decode_sound_code(const uint8_t* data, size_t size);
inline SoundCode decode_sound_code(const std::vector<uint8_t>& code) { return decode_sound_code(code.data(), code.size()); }

/// One function a program can call, as the game's own table names it.
struct SoundBuiltin {
    const char* name;
    uint8_t args;
    uint8_t results;
};
const SoundBuiltin* sound_builtin(unsigned id);   ///< nullptr past the table
size_t sound_builtin_count();

/// Two words joined as the game does it: the letters of @p b after those of @p a (12 at
/// most), their numbers added (15 at most).
uint64_t join_sound_words(uint64_t a, uint64_t b);
/// @p word with @p add added to the number at its end, kept within 0 to 15.
uint64_t number_sound_word(uint64_t word, int add);

/// The instructions, one text each: "0012  call PlayMetaSound".
std::vector<std::string> sound_code_listing(const SoundCode& code);

struct SoundCodeLine {
    int depth = 0;
    std::string text;
};
struct SoundCodeText {
    std::vector<SoundCodeLine> lines;
    /// False when some jump fits no if / otherwise / repeat, and the text says "Go to".
    bool structured = true;
};
/// What the program does, in plain lines: "If terraintype is sand01:", "Play lfootlgsnd".
SoundCodeText sound_code_text(const SoundCode& code);

/// Every word the program holds or can build by joining: the names of sounds and handlers
/// it may ask for are among them, in the order the code has them. A word joined with a
/// value only the game knows is left out; a number that is not known counts as 0 to 15.
std::vector<uint64_t> sound_code_words(const SoundCode& code);

// ------------------------------------------------------------------ running --

/// A value given to a run: a word ("sand01") or a number.
struct SoundRunSetting {
    std::string name;
    std::string word;       ///< "" = `number` counts
    float number = 0.0f;
};

/// A script made ready to run.
struct SoundRunScript {
    uint32_t fileId = 0;
    std::string name;       ///< how the script above calls it; "" for the first
    std::unordered_map<uint64_t, int> sounds;      ///< name -> index in the script's sounds
    std::unordered_map<uint64_t, int> handlers;    ///< name -> index in `code`
    std::vector<SoundCode> code;
    struct Property {
        uint64_t name = 0, word = 0;
        float number = 0.0f;
    };
    std::vector<Property> properties;
    /// What the game starts when it starts the script: the handlers and the sounds with flag 1.
    std::vector<int> firstHandlers, firstSounds;
    std::vector<bool> endless;   ///< by sound: it loops (loopMode 1)
    std::vector<bool> music;     ///< by sound: it is of the kind `music`
    std::vector<int> children;   ///< the scripts it uses, in its order; indexes into SoundRunSet::scripts
};
/// A script and those it uses.
struct SoundRunSet {
    std::vector<SoundRunScript> scripts;   ///< the first is the one that was opened
};
/// @p others: every script @p own uses, straight or through another, by file id. One that
/// is not among them is left out.
SoundRunSet sound_run_set(const SoundScriptView& own, const std::vector<std::pair<uint32_t, const SoundScriptView*>>& others = {});

struct SoundRunOptions {
    std::vector<SoundRunSetting> properties;   ///< what the game would set: terraintype, chartype ...
    std::vector<SoundRunSetting> globals;
    int script = 0;             ///< where the cue is fired: an index into SoundRunSet::scripts
    uint32_t seed = 1;
    float modelScale = 1.0f;
    float maxSeconds = 30.0f;   ///< later cues are not run
};

/// One sound a run starts.
struct SoundRunPlay {
    int script = 0;          ///< index into SoundRunSet::scripts
    int sound = -1;          ///< index into that script's sounds
    uint64_t name = 0;
    float delay = 0.0f;      ///< seconds after the cue
    float volumeDb = 0.0f;   ///< on top of the sound's own
    float pitch = 0.0f;      ///< semitones, on top of the sound's own
    float lowPass = 0.0f;    ///< 0 to 1
    float start = 0.0f;      ///< seconds into the sound; 0 = the sound's own start
};

/// A property the run read before it set it, and what it was compared with.
struct SoundRunRead {
    std::string name;
    bool global = false;
    std::vector<std::string> words;
    std::vector<float> numbers;
};

/// A program told the game to make a kind of sound quieter (SetCategoryDistanceDuck): by @p near_db up to
/// @p near metres from the script, by @p far_db from @p far metres on, a straight line in between.
struct SoundRunDuck {
    uint64_t kind = 0;
    float near_m = 0, far_m = 0, near_db = 0, far_db = 0;
};
/// ... and how fast that comes and goes (SetCategoryDistanceDuckEaseTime), in seconds.
struct SoundRunEase {
    uint64_t kind = 0;
    float in = 0, out = 0;
};

/// A program told the game to start one of its music lists (PlayMusic) or to stop it (StopMusic, StopAllMusic).
struct SoundRunMusic {
    uint64_t list = 0;       ///< the list's name; 0 = stop
    int rank = 0;            ///< the highest one that is on is heard
    bool all = false;        ///< a stop for the music of every script, not of this one alone
    float delay = 0.0f;      ///< seconds after the cue
};
struct SoundRunResult {
    bool found = false;      ///< the cue names a handler or a sound
    std::string error;       ///< the first program that stopped with an error, "" = none
    bool cut = false;        ///< a limit ended the run: more would have come
    std::vector<SoundRunPlay> plays;           ///< by time
    std::vector<std::string> missing;          ///< asked for and in none of the scripts
    std::vector<std::string> needsGame;        ///< functions whose answer only the running game has
    std::vector<SoundRunRead> reads;
    std::vector<SoundRunDuck> ducks;           ///< in the order they were set
    std::vector<SoundRunEase> eases;
    std::vector<SoundRunMusic> music;          ///< in the order it was asked for
};

/// A draw between @p lo and @p hi as the game bends it: @p spread 0 even, 1 mostly low, 2 near the middle, 3
/// mostly high, 4 near the ends (GetRandom's third argument, and the Bias of a stored range). @p next gives
/// even numbers from 0 to 1.
float sound_draw(float lo, float hi, int spread, const std::function<float()>& next);

/// Fires @p cue at a script (the first, or SoundRunOptions::script), as an animation marker does: its handler of that
/// name, else its sound of that name, else the same in the scripts it uses.
SoundRunResult run_sound_cue(const SoundRunSet& set, uint64_t cue, const SoundRunOptions& options = {});
SoundRunResult run_sound_cue(const SoundRunSet& set, const std::string& cue, const SoundRunOptions& options = {});
/// Starts the first script, as the game does when a place or a thing begins to sound: the scripts it uses
/// first, then its handlers with flag 1, then its sounds with flag 1; then what they put off, up to
/// SoundRunOptions::maxSeconds. Here a sound that loops counts as playing until something stops it: it is
/// listed once, and not at all when it was stopped.
SoundRunResult run_sound_script(const SoundRunSet& set, const SoundRunOptions& options = {});
/// What the game's own script (file 980005) says of @p hour (0 to 24), for SoundRunOptions::globals: `timeofday`,
/// `periodofday` (dwn from 5, mrn from 6, aft from 12, dsk from 20, ngt from 21), `isdaylight` (5:30 to 20:30),
/// `isday`, `isnight`, `isdawn`, `isdusk`.
std::vector<SoundRunSetting> sound_run_hour(float hour);
/// Runs handler @p handler of the first script itself.
SoundRunResult run_sound_handler(const SoundRunSet& set, int handler, const SoundRunOptions& options = {});

/// The settings a run starts from: a character of your own on plain ground. A property the
/// scripts store themselves is left alone.
std::vector<SoundRunSetting> sound_run_defaults(const SoundRunSet& set);

/// What the scripts of decorations ask of the piece they are on: how large it was placed, by which their first
/// handler picks the small, the middle or the large sound (they store the two limits), and whether it stands
/// outdoors. Empty for a script that has no such limits.
std::vector<SoundRunSetting> sound_run_piece(const SoundRunSet& set, float scale);

/// A property that changes what a handler plays, and the values worth trying.
struct SoundChoice {
    std::string name;                     ///< "terraintype"
    std::string label;                    ///< "Ground"
    struct Value {
        SoundRunSetting set;
        std::string label;                ///< "Sand"
    };
    std::vector<Value> values;
    int picked = 0;
};
/// The choices of handler @p handler of the first script: every property it reads whose
/// values lead to at least two different sounds, with one value per outcome. @p picked
/// holds what was chosen so far and decides the rest. At most @p most of them.
std::vector<SoundChoice> sound_choices(const SoundRunSet& set, int handler, const std::vector<SoundRunSetting>& picked = {},
                                       size_t most = 4);
/// @p base with @p over laid on top, by name.
std::vector<SoundRunSetting> merge_sound_settings(std::vector<SoundRunSetting> base, const std::vector<SoundRunSetting>& over);

} // namespace castlemist::extract
