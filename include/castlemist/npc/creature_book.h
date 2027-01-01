/// @file
/// @brief What the content packs say of each creature beside the catalogue: rank, size, family,
///        skills, how it is used and the folder it is kept in.
/// @ingroup npc
///
/// Read pack by pack, so the packs never sit in memory together, and kept in a small file beside
/// the catalogue's cache. Texts are kept as numbers: the caller reads them in the language asked
/// for. Every field and how sure it is: docs/research/gw2-creature-book.md.

#pragma once

#include "castlemist/format/cntc_pack.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace castlemist::npc {

/// In the order the game itself counts them.
enum class Rank : uint8_t { Normal, Veteran, Elite, Champion, Legendary, Ambient };
inline constexpr int kRanks = 6;
/// The rank a creature's flags (+256) give, by the game's own rule: the first bit that is set wins.
Rank rank_of(uint32_t flags);
const char* rank_name(Rank rank);   ///< "Champion"

/// Where a creature has a skill from.
enum class SkillFrom : uint8_t {
    List,    ///< its behaviour's skill list
    Weapon,  ///< the skill bar of a weapon it carries
    Own,     ///< its entry names it: likely what it does when it dies
    Buff,    ///< its entry names it: an effect that is always on it
};

struct CreatureSkill {
    uint32_t skill = 0;       ///< the skill's data id
    SkillFrom from = SkillFrom::List;
    bool not_at_rank = false; ///< List: the entry leaves out the creature's own rank (likely)
    bool needs = false;       ///< List: `buff` must be there; else it must not (likely)
    uint32_t buff = 0;        ///< List: the buff the entry asks about; 0 = none
    float weight = 0;         ///< List: the higher, the sooner it is done
    bool operator==(const CreatureSkill&) const = default;
};

/// How else the game uses a creature.
enum CreatureUse : uint8_t { kUsedAsMini = 1, kUsedAsPet = 2, kUsedAsMount = 4, kUsedAsSummon = 8, kUsedAsForm = 16 };

struct Creature {
    uint32_t id = 0;
    Rank rank = Rank::Normal;
    uint8_t uses = 0;           ///< CreatureUse bits
    bool break_bar = false;
    float size = 1;             ///< its model is drawn this many times as big
    float walk = 0, run = 0;    ///< units a second
    int family = -1;            ///< a place in CreatureBook::families
    int folder = -1;            ///< a place in CreatureBook::folders
    uint32_t first_skill = 0, skills = 0;   ///< in CreatureBook::skills; the buffs stand last
    uint32_t buffs = 0;         ///< how many of them are buffs
    bool operator==(const Creature&) const = default;
};

struct CreatureFamily {
    uint32_t name_text = 0;     ///< the game's own word for it; 0 = none
    std::string code_name;      ///< its proven name in the data ("Undead Dragon"); "" = not known
    bool operator==(const CreatureFamily&) const = default;
};

struct SkillFacts {
    uint32_t id = 0, name_text = 0;
    uint32_t recharge = 0;              ///< ms
    float range = 0, shortest = 0;      ///< units
    bool operator==(const SkillFacts&) const = default;
};

struct CreatureBook {
    std::vector<Creature> creatures;    ///< by id, each once
    std::vector<CreatureSkill> skills;
    std::vector<SkillFacts> skill_facts;   ///< of every skill and buff named in `skills`, by id
    std::vector<CreatureFamily> families;
    std::vector<std::string> folders;   ///< dotted paths; a part whose name is not known is "~" and its code
    std::string revision;               ///< the archive's
    uint32_t unread = 0;                ///< packs that did not read

    const Creature* find(uint32_t id) const;
    const SkillFacts* skill(uint32_t id) const;
    std::span<const CreatureSkill> skills_of(const Creature& c) const;
    /// The texts of the families and the skills, sorted, each once.
    std::vector<uint32_t> texts() const;
};

/// The part of a folder's path a person can read: "Living World, Season 04, Episode 05". "" when there is none.
std::string folder_words(const std::string& path);

/// Gathers the book pack by pack: every content pack, by its number from the root.
class CreatureBookScan {
public:
    /// @p bytes: the decompressed pack @p pack was parsed from; the root pack's (number 0) holds the folders.
    void add_pack(uint32_t ordinal, const cntc::Pack& pack, std::span<const uint8_t> bytes = {});
    void failed() { ++unread_; }
    CreatureBook finish();

private:
    using Key = uint64_t;   ///< pack << 32 | place; 0 = none
    struct Entry {
        Key skill = 0, rule = 0, buff = 0;
        bool needs = false;
        uint32_t not_ranks = 0;
    };
    struct Raw {
        Creature c;
        uint32_t folder_row = 0;
        Key family = 0, brain = 0, own = 0, buff = 0;
        Key weapons[3] = {};
        Key at = 0;
    };
    struct Skill {
        SkillFacts facts;
        bool buff = false;
    };
    struct Family {
        uint32_t name_text = 0;
        std::string code;
    };
    std::vector<Raw> raw_;
    std::unordered_map<Key, Key> bar_of_;                      ///< weapon -> its skill bar
    std::unordered_map<Key, std::vector<Key>> bars_;           ///< bar -> skills
    std::unordered_map<Key, std::pair<Key, Key>> brains_;      ///< intelligence -> its skill lists
    std::unordered_map<Key, std::vector<Entry>> lists_;
    std::unordered_map<Key, float> weights_;
    std::unordered_map<Key, Skill> skills_;
    std::unordered_map<Key, Family> families_;
    std::unordered_map<Key, uint8_t> uses_;
    std::vector<uint8_t> root_;                                ///< the root pack, for its folders
    uint32_t unread_ = 0;
};

bool save_creature_book(const CreatureBook& book, const std::filesystem::path& file);
/// nullopt for a missing or damaged file, one of another game version, or one written with other name lists.
std::optional<CreatureBook> load_creature_book(const std::filesystem::path& file, const std::string& revision);

} // namespace castlemist::npc
