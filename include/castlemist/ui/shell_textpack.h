/// @file
/// @brief The TextPack browser behind the shell's text pack view (ui/textpack.slint):
///        the manifest (txtm), the voice table (txtv) and the variant table (txtV).
///
/// What the three files hold, checked against a live Gw2.dat (2026-12-21):
///   txtm  textId -> strs file, per language (textId / perFile picks the file).
///   txtv  {textId, voiceId}: one voice per spoken line.
///   txtV  {textId, voiceId[10]}: a line with one voice per race and sex. These
///         are voice ids (they sit in ABNK banks and never overlap txtv's), not
///         text ids.
/// A voice lives in bank voiceId / 10 of the bank index (ABIX), slot voiceId % 10.
///
/// Text that is encrypted is shown as encrypted, never guessed. A speaker is read
/// from the content packs (cntc) only where a record links the line to it; where
/// none does, the row says what the voice role tells (race and sex) or that nothing is linked.
/// "Known" is not "named": most known lines are the player's, and most linked names
/// are encrypted (see PackCounts::speaker).
///
/// A PackBrowser belongs to one worker thread: it owns its own archive handle and
/// caches. Only page-sized results and decoded audio go back to the UI thread.

#pragma once

#include "castlemist/extract/audio_view.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/text_voices.h"
#include "castlemist/media/audio_player.h"

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

/// The files a text pack view reads beside the one on show (file ids).
inline constexpr uint32_t kTextManifestFile = 110865;
inline constexpr uint32_t kVoiceBankIndexFile = 184691;
inline constexpr uint32_t kVoiceTableFile = 198300;     ///< txtv
inline constexpr uint32_t kVoiceVariantsFile = 198298;  ///< txtV
/// The most content packs walked for speakers, counted from the root pack.
inline constexpr uint32_t kMaxSpeakerPacks = 256;

/// Who says a line, as far as the content packs tell.
///
/// The links, each proven on the live archive (docs/research/gw2-voice-speakers.md):
///   67   a creature; its name's textId is at +404.
///   140  a line group; its lines (141) follow it; +72 leads to its voice role.
///   420  a voice role: a race number at +40 and a sex number at +44. It has no name.
///   175  the player's slot in a dialogue script: the same lines once per race and sex.
///   176  another speaker's slot in a script; +72 is the textId of the name, often 0.
/// A script pairs a line with its slot: a reference to the line (141) with a reference
/// to the slot 24 bytes after it.
struct PackSpeaker {
    /// race and sex when the voice role tells none.
    static constexpr uint8_t kNone = 255;
    uint32_t type = 0, id = 0;   ///< the content object: 67 creature, 199 object, 420 a voice role, else a line group
    uint32_t name_text = 0;      ///< textId of the speaker's name (a scene's, a slot's or a creature's); 0 = none
    uint32_t other_name = 0;     ///< a creature's line whose scripts give this other name textId; 0 = none
    uint32_t role = 0;           ///< id of the line's voice role; 0 = none, or its groups name different ones
    uint8_t race = kNone;        ///< the voice role's race number (0-4 are the playable races)
    uint8_t sex = kNone;         ///< the voice role's sex number (0 male, 1 female)
    std::string code;            ///< the object's code name
    bool player = false;         ///< the player's own character
    bool several = false;        ///< the scripts give the line to speakers with different names
    /// A creature, an object, the player or a named speaker. A voice role or a bare
    /// line group is not a speaker.
    bool known() const { return player || type == 67 || type == 199 || name_text != 0; }
    /// "human female" for a playable race with a sex; "" when the role tells less.
    std::string voice() const;
    /// "human female, voice 12", "voice 12", "human female" or "": all the role tells.
    std::string voice_note() const;
    /// "Queen Jennah (Creature 123)", "Object 45", "Player character (human female)",
    /// "Speaker not named (human female, voice 12)", "More than one speaker", "Not known" for a
    /// bare line group; "" when nothing at all is linked. @p name is the text of
    /// name_text when it reads.
    std::string label(const std::string& name = {}) const;
};

/// The dialogue links of the content packs. External references count packs from
/// the root, so a pack that does not read must still take its ordinal. Packs may be
/// added in any order: a link across packs is followed when a line is looked up.
class SpeakerIndex {
public:
    /// @p keep_creatures: creature_lines() is wanted too (it takes some memory).
    explicit SpeakerIndex(bool keep_creatures = false) : keep_creatures_(keep_creatures) {}
    void add(uint32_t ordinal, const cntc::Pack& pack);
    PackSpeaker find(uint32_t text) const;
    size_t lines() const { return lines_.size(); }
    /// One line of one creature (type 67, by its dataId): a line group the creature points at
    /// holds it, or a scene's cast gives it to the creature. Several creatures can have one
    /// line; find() names none of them then, this lists them all.
    struct CreatureLine {
        uint32_t creature = 0, text = 0;
        auto operator<=>(const CreatureLine&) const = default;
    };
    /// Sorted, each pair once. Empty unless keep_creatures was asked for.
    std::vector<CreatureLine> creature_lines() const;
    /// The textIds that are the name of a creature, sorted, each once.
    std::vector<uint32_t> creature_names() const;

private:
    struct Link {
        std::vector<uint64_t> groups;    ///< every line group that holds the text
        std::vector<uint64_t> records;   ///< every line record (type 141) with the text
        uint64_t character = 0;
        uint32_t name = 0;
        bool player = false;
    };
    struct Slot {
        uint64_t group = 0;
        uint32_t name = 0;      ///< textId of the speaker's name; 0 = none
        bool player = false;    ///< type 175
    };
    struct Role {
        uint32_t id = 0, race = 0, sex = 0;
    };
    std::unordered_map<uint32_t, Link> lines_;
    std::unordered_map<uint64_t, PackSpeaker> objects_;
    std::unordered_map<uint64_t, uint64_t> owners_, voices_;
    std::unordered_map<uint64_t, Slot> slots_;
    std::unordered_map<uint64_t, Role> roles_;
    std::unordered_multimap<uint64_t, uint64_t> said_;   ///< line record -> the slot a script gives it
    bool keep_creatures_;
    std::vector<std::pair<uint64_t, uint64_t>> creature_refs_;   ///< {what it points at, creature}
};

/// What a name's textId reads as, for pack_who().
struct PackName {
    bool found = false;    ///< a text file holds the id
    bool locked = false;   ///< the text is encrypted
    std::wstring text;
};
using PackNameLookup = std::function<PackName(uint32_t)>;

/// What a row says of a speaker.
struct PackWho {
    std::string label;
    bool known = false;   ///< a speaker is linked (PackSpeaker::known(), less the cases below)
    bool dim = true;      ///< the row does not show who it is: not known, or the name is encrypted
    bool name_reads = false;   ///< the label holds a name that reads
    bool name_locked = false;  ///< a name is linked, and it is encrypted
};
/// The label of @p s with its names read through @p name:
///   - game markup is taken out of a name ("[s]", "[pl:\"...\"]"); "[null]" is no name;
///   - a name that is encrypted says so, with the voice the role tells:
///     "Name is encrypted (charr male, voice 41)", dimmed;
///   - a creature's line whose script slots give another name id is "More than one
///     speaker", unless both names read as the same words (two textIds often hold
///     one name). A name that does not read cannot be shown to be the same.
PackWho pack_who(const PackSpeaker& s, const PackNameLookup& name);
/// A name without the game's markup; "" for "[null]".
std::wstring pack_clean_name(const std::wstring& text);
/// "voice 40" (any case, spaces around): true, and the role's number in @p role.
/// Such a search matches the role of a line as a whole number, never part of one.
bool pack_voice_query(const std::wstring& search, uint32_t& role);
/// What a row says when nothing links its line: "Loading..." before the speakers
/// are read; "Not known" when they could not all be read (no pack, or one that failed);
/// else "No speaker link in the game data".
const char* pack_unlinked(bool ready, bool failed, uint32_t packs_read, uint32_t packs_failed);

/// What a voice id leads to.
enum class PackVoice {
    None,        ///< the line has no voice id
    Play,        ///< a sound the player decodes
    Locked,      ///< the sound is there but encrypted
    NoBank,      ///< the bank index names no bank file, or the file is not in the archive
    NotInBank,   ///< the bank has no sound for this voice
    Unplayable,  ///< a sound of a kind the player does not decode
};
/// A voice's sound, as its bank tells it.
struct PackSound {
    uint32_t file = 0;      ///< the bank's file id; 0 = none
    float seconds = 0.0f;   ///< as stored; 0 = not told
    PackVoice state = PackVoice::None;
    bool operator==(const PackSound&) const = default;
};
/// The button's word ("Play", "Locked", "No sound") and the plain reason.
const char* pack_voice_action(PackVoice v);
const char* pack_voice_reason(PackVoice v);

struct PackRow {
    uint32_t id = 0;      ///< textId
    uint32_t voice = 0;   ///< voice id (txtv, txtV)
    uint32_t file = 0;    ///< strs file id (txtm)
    uint32_t base = 0;    ///< that file's base id; 0 when the archive lacks it
    std::wstring line;    ///< the text, or "Encrypted", "(empty)", "No text file"
    std::string speaker;  ///< "" for the manifest
    std::string action;   ///< the button's word
    std::string reason;   ///< why the button is off; "" when it is on
    bool dim = false;          ///< `line` is not real text
    bool speaker_dim = false;  ///< the speaker is not known
    bool enabled = false;
};

struct PackPage {
    std::vector<PackRow> rows;
    std::vector<std::wstring> languages;
    int language = 0;
    size_t start = 0, total = 0;   ///< first row's place among `total` lines (after the search)
    size_t all = 0;                ///< lines before the search
    size_t known = 0;              ///< lines whose row shows who speaks; counted once the speakers are read
    bool known_counted = false;
    bool known_only = false;       ///< only those lines are listed
    bool manifest = false, variants = false;
    bool searched = false;
    bool jumped = false;           ///< the request's target was found: it is the first row
    std::string note;
};

struct PackRequest {
    int language = 0;      ///< position among the languages that have files
    std::wstring search;   ///< text or speaker; "" for every line
    std::string target;    ///< a decimal textId to go to; "" for none
    size_t start = 0;
    bool known_only = false;   ///< only lines whose row shows who speaks
};

inline constexpr size_t kPackPage = 100;
/// Limits on what a file may ask the viewer to hold.
inline constexpr uint64_t kMaxPackTextIds = 8000000;
inline constexpr size_t kMaxPackLines = 4000000;
inline constexpr uint32_t kMaxPackVariants = 64;
using PackCancel = std::function<bool()>;

/// "Lines 1 to 100 of 256,169", "No lines match", ...
std::string pack_summary(const PackPage& page);

/// The switch's words: "Known speakers only (83,375)"; no count before it is known.
std::string pack_known_label(const PackPage& page);

/// Counts over a whole voice or variant table (for tests and reports).
struct PackCounts {
    size_t lines = 0;      ///< rows of the view (a variant line has one per distinct voice)
    size_t texts = 0;      ///< distinct textIds
    /// Lines with a speaker linked. "Known" is mostly not "named": in the archive of
    /// 2026-12-21 with the string keys of that day, the voice table's 89,864 are 73,828
    /// the player's, 1,507 with a name that reads, 6,489 with a name that is encrypted
    /// and 8,040 with only a creature's number. With no keys, 53 names read.
    size_t speaker = 0;
    size_t name_reads = 0;   ///< of `speaker`: the row shows a name
    size_t name_locked = 0;  ///< of `speaker`: a name is linked, and it is encrypted
    size_t number_only = 0;  ///< of `speaker`: a creature or an object by its number alone
    size_t shown = 0;        ///< of `speaker`: rows that show who speaks (the "known only" list)
    size_t creature = 0;   ///< of those: a creature, an object, or the player
    size_t player = 0, object = 0;   ///< of `creature`: the player, an object
    size_t grouped = 0;    ///< not known, but in a line group
    size_t voice = 0;      ///< of `grouped`: the voice role is told
    size_t described = 0;  ///< of `voice`: with a playable race and a sex
    size_t several = 0;    ///< of `grouped`: speakers with different names
    size_t voiced = 0;     ///< lines with a voice id
    size_t banked = 0;     ///< lines whose voice has a bank file in the archive
    size_t checked = 0;    ///< lines whose bank was read (every `stride`-th)
    size_t playable = 0, locked = 0, absent = 0;   ///< of `checked`
    size_t no_bank = 0, not_in_bank = 0;           ///< of `absent`: no sound file; a file without this voice
};

class PackBrowser {
public:
    PackBrowser();
    ~PackBrowser();
    /// Reads @p bytes (a txtm, txtv or txtV packfile) and what it needs from the
    /// archive at @p dat_path. Throws std::runtime_error with a plain reason.
    /// Speakers are not read here: until load_speakers() a page says "Loading..." for them.
    void open(const std::vector<uint8_t>& bytes, const std::string& dat_path, const PackCancel& cancel);
    /// Opens the voice table (kVoiceTableFile) of the archive at @p dat_path.
    void open_voice_table(const std::string& dat_path, const PackCancel& cancel);
    /// The same with the lines of the variant table (kVoiceVariantsFile) after the voice table's.
    /// Its speakers also know which creatures share a line (speaker_index().creature_lines()).
    void open_all_voices(const std::string& dat_path, const PackCancel& cancel);
    /// The lines of the open table: {textId, voice id}, one per voice, in the file's order.
    const std::vector<txtv::TextVoice>& lines() const;
    /// Who says each line, as far as load_speakers() came.
    const SpeakerIndex& speaker_index() const;
    /// Content packs that are there and did not read.
    uint32_t packs_failed() const;
    /// Walks the content packs for who says each line (slow: every pack is read).
    /// Nothing to do for a manifest. Cancelled, it stops between two packs and the
    /// next call goes on from there; until one finishes the speakers count as unread.
    /// Another thread may read voices of the same browser meanwhile (voice_state, decode).
    void load_speakers(const PackCancel& cancel);
    bool speakers_ready() const;
    /// The content packs failed to read: every speaker counts as not known, and pages say why.
    void give_up_speakers();
    /// One page. An empty page with no languages means the job was cancelled.
    PackPage page(const PackRequest& request, const PackCancel& cancel);
    /// The speakers from packs the caller holds (tests): counts as read, from @p packs packs.
    void use_speakers(SpeakerIndex index, uint32_t packs = 1, uint32_t failed = 0);
    /// The languages that have text files, by name; the ones set_language() picks from.
    std::vector<std::wstring> languages() const;
    /// What page() does for PackRequest::language. False when there is no such language.
    bool set_language(int pick);
    /// The game's own number for the language on show (0 English, 2 French, 3 German, 4 Spanish).
    uint32_t language_number() const;
    /// The texts of @p ids in the language on show, in the order asked for. Reads each text
    /// file once. Cut short when cancelled. @p threads: how many read the files side by side
    /// (@p cancel is then called on each).
    std::vector<PackName> texts(const std::vector<uint32_t>& ids, const PackCancel& cancel, unsigned threads = 1);
    /// The text file that holds @p id in the language on show (file id); 0 = none.
    uint32_t text_file(uint32_t id) const;
    /// A file of the archive, decompressed; empty when it is not there or does not read.
    std::vector<uint8_t> read_file(uint32_t file_id);
    PackVoice voice_state(uint32_t voice);
    bool decode(uint32_t voice, snd::Pcm& pcm);
    /// The language whose voices play in the language on show: that one when the archive has a
    /// bank file of it, else English (0).
    uint32_t sound_language() const;
    /// What each of @p voices leads to, in the order of @p voices. Reads every bank they are in, on
    /// @p threads threads, so it takes a while: another thread may use this browser meanwhile, but
    /// not open another file in it. @p cancel and @p progress(banks read, of how many) are called on
    /// those threads. Empty when cancelled.
    std::vector<PackSound> sounds(const std::vector<uint32_t>& voices, uint32_t language, unsigned threads, const PackCancel& cancel,
                                  const std::function<void(size_t, size_t)>& progress = {}) const;
    /// The same walk on the caller's thread, for the sound files themselves: @p take(place in @p voices,
    /// the file as the bank holds it, its codec: "MP3") for each voice that plays, bank by bank.
    void each_sound(const std::vector<uint32_t>& voices, uint32_t language, const PackCancel& cancel,
                    const std::function<void(size_t, std::span<const uint8_t>, const std::string&)>& take) const;
    /// Walks every line; reads the bank of every @p stride-th (0: none).
    /// Lines are checked in voice order, so each bank is read once.
    PackCounts count(size_t stride, const PackCancel& cancel);

private:
    struct Data;
    /// @p opened: the archive, already loaded (taken over); null: @p dat_path is loaded.
    void open(const std::vector<uint8_t>& bytes, const std::string& dat_path, const PackCancel& cancel, Gw2Dat* opened);
    std::unique_ptr<Data> data_;
};

const extract::BankSound* pack_sound(const extract::BankView& bank, uint32_t voice);
bool pack_matches(const std::wstring& text, const std::wstring& search);

} // namespace castlemist::ui::shell
