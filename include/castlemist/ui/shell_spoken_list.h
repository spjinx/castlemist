/// @file
/// @brief The lists behind Tools > Spoken lines: every voiced line of the game, what is known of
///        it, and the search. No window and no archive here (castlemist/ui/shell_spoken.h has them).
/// @ingroup ui
///
/// The lines come from three places: the voice table and the variant table of the text pack, and the
/// cutscenes, whose files hold words of their own that nothing encrypts.
///
/// Two halves:
///   - SpokenFacts: what the game version alone decides (which text has which voice, who the
///     content packs link it to, whether its sound plays). Slow to gather, so it is kept in a file
///     beside the content map's cache: numbers, and the plain words of the cutscenes.
///   - SpokenList: those facts with the words of one language, ready to search and to show. It
///     never changes once built: a worker builds one and the window swaps it in.
///
/// A line whose text is encrypted is shown as encrypted. A search for words never finds it.

#pragma once

#include "castlemist/ui/shell_npc_words.h"
#include "castlemist/ui/shell_textpack.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace castlemist::ui::shell {

/// What a cutscene's voice says there, by voice id.
struct SpokenScenes {
    struct Line {
        uint32_t scene = 0;   ///< the first cutscene with it
        std::wstring text;
    };
    std::unordered_map<uint32_t, Line> lines;
    uint32_t files = 0;       ///< how many cutscenes were asked for
    uint32_t language = 0;    ///< asked for (PackBrowser::language_number)
};

struct SpokenFacts {
    struct Row {
        uint32_t text = 0, voice = 0;   ///< textId, voice id
        uint32_t scene = 0;             ///< a cutscene's own line: its file, and `text` is 0
        uint32_t who = 0;               ///< place in `speakers`
        /// The textId that finds the speaker in the NPC catalogue: the line's, where an NPC says it, or
        /// that of a name NPCs have. 0: no NPC.
        uint32_t npc = 0;
        PackSound sound;                ///< told once `sounds` is set
        bool operator==(const Row&) const = default;
    };
    std::vector<Row> rows;               ///< by textId, so the lines of one talk stand together; then the cutscenes'
    std::vector<PackSpeaker> speakers;   ///< each once; the first is "nobody linked"
    std::string revision;                ///< the archive's
    uint32_t language = 0;               ///< of the voices (PackBrowser::sound_language)
    SpokenScenes scenes;                 ///< what the rows of the cutscenes came from
    uint32_t unread = 0;                 ///< content packs that did not read
    bool who = false;                    ///< the speakers are in
    bool sounds = false;                 ///< the sounds are in
};

/// The lines with a voice and words of the cutscenes @p files, in the language @p pack shows, else in
/// English (npc_scene_lines). Cut short when cancelled.
SpokenScenes read_spoken_scenes(PackBrowser& pack, const std::vector<uint32_t>& files, const PackCancel& cancel);

/// The rows of @p pack's lines (PackBrowser::open_all_voices) and of @p scenes, nothing else told yet.
SpokenFacts spoken_rows(const PackBrowser& pack, const SpokenScenes& scenes = {});
/// Fills in who says each line, once the pack's speakers are read. A cutscene does not say who speaks:
/// its line has the speaker of the text the voice table gives that voice.
void add_speakers(SpokenFacts& facts, const PackBrowser& pack);

/// The cache of finished facts: a file of its own, with a version number and a checksum.
bool save_spoken_facts(const SpokenFacts& facts, const std::filesystem::path& file);
/// nullopt for a missing or damaged file, or one of another game version, language or number of cutscenes.
std::optional<SpokenFacts> load_spoken_facts(const std::filesystem::path& file, const std::string& revision, uint32_t language,
                                             uint32_t scenes);

using SpokenNames = std::unordered_map<uint32_t, PackName>;   ///< by textId
/// The names of the speakers, in the language @p pack shows.
SpokenNames read_spoken_names(PackBrowser& pack, const SpokenFacts& facts, const PackCancel& cancel);

/// The words of every row in one language, ready to search. Built on a worker; never changes.
struct SpokenTexts {
    std::vector<uint32_t> line_of;      ///< by row: its text's place in the lists below
    std::vector<std::string> lines;     ///< what is shown; "" where it does not read
    std::vector<uint8_t> why;           ///< why not: 0 it reads, 1 encrypted, 2 no text file, 3 empty
    std::string folded;                 ///< every text that reads, folded, each between two '\n'
    std::vector<uint32_t> folded_end;   ///< where each ends in `folded`
    std::vector<uint32_t> order;        ///< the rows as the list has them: those whose text reads first
    std::vector<uint32_t> place;        ///< by row: its place in `order`
};
/// @p texts: the PackName of each row's text, by textId.
std::shared_ptr<const SpokenTexts> make_spoken_texts(const SpokenFacts& facts, const SpokenNames& texts, const SpokenScenes& scenes);
/// Reads every row's text in the language @p pack shows, on @p threads threads.
std::shared_ptr<const SpokenTexts> read_spoken_texts(PackBrowser& pack, const SpokenFacts& facts, const SpokenScenes& scenes,
                                                     const PackCancel& cancel, unsigned threads);

/// A text as the search compares it: small letters, no accents, straight apostrophes, and any run
/// of spaces, line ends and quotation marks as one space.
std::string spoken_fold(std::wstring_view text);
/// A text on one line, without the game's colour tags (<c=...> </c>).
std::wstring spoken_plain(std::wstring_view text);

/// What the window asks for. Everything given must hold.
struct SpokenQuery {
    std::string words;     ///< UTF-8: each word anywhere in the line, in any order; "..." is an exact phrase
    std::string who;       ///< words of the speaker as the list shows it, or "voice 40"
    int race = -1;         ///< 0-4: that race's voices (as PackSpeaker::race); 5: not told; -1: any
    int sex = -1;          ///< 0 male, 1 female; -1: any
    bool plays = false;    ///< only lines with a sound that plays
    bool text = false;     ///< only lines whose text reads
    std::vector<uint32_t> texts = {};   ///< only lines with these texts, sorted; empty: any
    std::string texts_of = {};          ///< what those are the lines of, for people
    bool operator==(const SpokenQuery&) const = default;
    bool empty() const { return *this == SpokenQuery{}; }
};
/// One part of a search: a word, a phrase in quotes (whole words), or a number.
struct SpokenTerm {
    std::string text;      ///< folded
    bool phrase = false;
    uint32_t number = 0;   ///< a word of digits alone: also a text's or a voice's number
    bool operator==(const SpokenTerm&) const = default;
};
/// At most 64 parts: more words than that are left out.
std::vector<SpokenTerm> spoken_terms(const std::string& utf8);
/// Whether folded @p text has @p term in it (its number is not looked at).
bool spoken_has(std::string_view text, const SpokenTerm& term);

struct SpokenCounts {
    size_t lines = 0;     ///< every row: one voice saying one text
    size_t text = 0;      ///< with a text that reads
    size_t plays = 0;     ///< with a sound that plays
    size_t locked = 0;    ///< with an encrypted sound
    size_t silent = 0;    ///< with no sound, or one that can't be played
    size_t who = 0;       ///< whose speaker is known and shown
    bool operator==(const SpokenCounts&) const = default;
};

/// The rows with everything known of them. A row is named by its place in SpokenFacts::rows, which
/// stays the same while the archive does; find() gives them in the order the list shows.
class SpokenList {
public:
    SpokenList() = default;
    SpokenList(std::shared_ptr<const SpokenFacts> facts, std::shared_ptr<const SpokenTexts> texts, const SpokenNames& names);

    size_t size() const { return facts_ ? facts_->rows.size() : 0; }
    const SpokenFacts& facts() const { return *facts_; }
    const SpokenFacts::Row& fact(uint32_t row) const { return facts_->rows[row]; }
    bool has_who() const { return facts_ && facts_->who; }
    bool has_sounds() const { return facts_ && facts_->sounds; }

    /// Whether the row's text reads and is not empty.
    bool open(uint32_t row) const { return !texts_->why[texts_->line_of[row]]; }
    /// The text; "Text is encrypted", "No text" or "Empty text" where there is none.
    const std::string& line(uint32_t row) const;
    /// Who says it: "Player character", a name, "Creature 123", "Name is encrypted (text 12)",
    /// "Not named", "Not known"; "" before the speakers are read. The voice's race and sex stand in voice().
    const std::string& who(uint32_t row) const { return whos_[facts_->rows[row].who].label; }
    bool who_known(uint32_t row) const { return whos_[facts_->rows[row].who].known; }
    /// "Human female", "Voice 41", or "" when nothing is told.
    const std::string& voice(uint32_t row) const { return whos_[facts_->rows[row].who].voice; }
    const PackSpeaker& speaker(uint32_t row) const { return facts_->speakers[facts_->rows[row].who]; }
    /// Where the row stands among all rows; what find() gives is sorted by it.
    uint32_t place(uint32_t row) const { return texts_->place[row]; }

    /// The rows @p query finds, in the list's order.
    std::vector<uint32_t> find(const SpokenQuery& query) const;
    SpokenCounts count() const;
    SpokenCounts count(const std::vector<uint32_t>& rows) const;

private:
    struct Who {
        std::string label, voice, folded;
        bool known = false;
    };
    std::shared_ptr<const SpokenFacts> facts_;
    std::shared_ptr<const SpokenTexts> texts_;
    std::vector<Who> whos_;   // by place in SpokenFacts::speakers
};

/// "0:04", "1:02"; "" for no length.
std::string spoken_time(float seconds);
/// The file name a line's sound is saved under, without its extension: who, the first words and the
/// voice's number, which tells two recordings of one line apart.
std::string spoken_file_name(const SpokenList& list, uint32_t row);

} // namespace castlemist::ui::shell
