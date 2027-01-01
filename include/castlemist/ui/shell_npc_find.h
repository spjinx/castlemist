/// @file
/// @brief The NPC window's search: every NPC with what it is called, and what it is found by.
/// @ingroup ui
///
/// An NpcFinder never changes once built, so a worker can build one and the window swap it in.
/// Its rows stand in the list's order: the named ones by name, then the rest by number.
/// The one search box takes a name, a number or words the NPC says (find()).

#pragma once

#include "castlemist/npc/catalogue.h"
#include "castlemist/npc/creature_book.h"
#include "castlemist/ui/shell_npc_facts.h"
#include "castlemist/ui/shell_npc_words.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::ui::shell {

/// Where a row's name comes from.
enum class NpcNamed : uint8_t {
    No,      ///< it has none
    Game,    ///< the game's own text
    Online,  ///< the minipet's, from the web API
    Mini,    ///< a minipet's number: its name was not fetched
    Locked,  ///< the game has one, and its text is encrypted
};

/// What the window asks for: every part must hold.
struct NpcQuery {
    std::string text;           ///< the search box
    bool named_only = false;
    bool has_skills = false;    ///< more than effects that are always on
    bool has_model = false;     ///< a body of its own, or a race body with a look
    int rank = -1;              ///< an npc::Rank; -1: any
};

class NpcFinder {
public:
    struct Source {
        std::shared_ptr<const npc::Catalogue> catalogue;
        std::shared_ptr<const NpcFacts> facts;                      ///< null: not read yet
        std::shared_ptr<const NpcWords> words;                      ///< null: not read yet
        std::shared_ptr<const npc::CreatureBook> book;              ///< null: not read yet
        std::function<std::string(uint32_t npc)> game_name;         ///< used until the words are there; may be empty
        std::function<std::string(uint32_t skill)> skill_name;      ///< may be empty
        std::function<std::string(uint32_t model)> looks_like;      ///< the artist's words for a model; may be empty
        std::function<std::vector<uint32_t>(uint32_t npc)> files;   ///< the NPC's own files; may be empty
    };
    /// Calls the functions of @p source here and never again.
    explicit NpcFinder(const Source& source);

    struct Row {
        const npc::NpcRecord* npc = nullptr;   ///< in the catalogue this holds
        const NpcFact* fact = nullptr;         ///< null: none, or not read yet
        std::string name;                      ///< what the list shows: "Locked (text 12)" for a locked one
        std::string looks;                     ///< "skeleton": a guess, never a name
        const npc::Creature* creature = nullptr;   ///< its page in the book; null: none, or not read yet
        std::string family;                    ///< "Undead Minions"; "" when the game has no word for it
        NpcNamed named = NpcNamed::No;
        bool has_name() const { return named == NpcNamed::Game || named == NpcNamed::Online; }
        bool has_model() const { return npc && (npc->model || !npc->looks.empty()); }
        /// Its skills; without the book those the catalogue has.
        uint32_t skills() const { return creature ? creature->skills - creature->buffs : npc ? static_cast<uint32_t>(npc->skills.size()) : 0; }
    };
    const std::vector<Row>& rows() const { return rows_; }
    size_t named() const { return named_; }
    size_t locked() const { return locked_; }

    /// The rows @p query finds (places in rows(), in order): text in a name, a code name, a race,
    /// a family, a skill, the model's words, its description, a line it says or a scene it is in; a number in
    /// its number or its model's, or a whole file or text number; or the chat link of a text. Any
    /// case. "" finds all.
    /// An NPC whose own number the query is comes first.
    std::vector<uint32_t> find(const NpcQuery& query) const;
    std::vector<uint32_t> find(const std::string& text, bool named_only) const { return find(NpcQuery{text, named_only}); }
    /// Whether text @p text (a line or a description) has the words of @p query.
    bool says(uint32_t text, const std::string& query) const;
    /// Whether row @p row is found by its names or its own number, not only by what it says.
    bool named_by(uint32_t row, const std::string& query) const;

private:
    std::shared_ptr<const npc::Catalogue> catalogue_;
    std::shared_ptr<const NpcFacts> facts_;
    std::shared_ptr<const npc::CreatureBook> book_;
    std::vector<Row> rows_;
    size_t named_ = 0, locked_ = 0;
    std::string find_;                   // every row's words, lower case, each ended by '\n'
    std::vector<uint32_t> find_end_;     // by row: where its words end in find_
    std::string said_;                   // every open text and scene once, the same way
    std::vector<uint32_t> said_end_;     // by text
    std::vector<uint64_t> said_text_;    // by text: its number, or a scene's file | kScene; sorted
    std::vector<std::pair<uint32_t, uint32_t>> says_;      // {line's place, row}, sorted
    std::vector<std::pair<uint32_t, uint32_t>> numbers_;   // {file or text number, row}, sorted
};

/// What the game calls a family: its word in the language of @p words, else the family's own name in the
/// data; "" when it has neither.
std::string npc_family_name(const npc::CreatureFamily& family, const NpcWords* words);
/// What a skill of the book is called: its word, "Locked (text 12)", else "". @p named: it is a name.
std::string npc_skill_name(const npc::CreatureBook& book, uint32_t skill, const NpcWords* words, bool& named);

/// Lower case in any alphabet, for searching.
std::string npc_fold(std::string_view utf8);
/// Whether @p words (a wide text) have @p query in them, any case. "" is in none.
bool npc_has(const std::wstring& words, const std::string& query);
std::string npc_utf8(const std::wstring& w);

} // namespace castlemist::ui::shell
