/// @file
/// @brief The game's own tooltip of a skill, a buff, a trait or an item, worked out from the
///        archive alone: name, text, every line with its number, and what differs by game mode.
/// @ingroup format
///
/// One call does it:
///
///     tooltip::Tooltips tips(packs, anchor, cmap::text_source_of(dat));
///     tooltip::Tooltip t = tips.make(tooltip::kSkill, 5491);        // Fireball
///     tooltip::Tooltip t = tips.make(tooltip::kSkill, 5491, {tooltip::Mode::WvW});
///
/// A buff is a skill too (content type 64). The words are the game's, in the language of the
/// text source; a text the archive keeps locked is shown as its number and never guessed.
/// The rules (how a line is written, damage, healing, buffs, items) are in
/// docs/research/gw2-engine-skill-numbers.md.
#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_text_names.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace castlemist::tooltip {

inline constexpr uint32_t kSkill = 64, kTrait = 77, kItem = 35;   ///< content types

/// Any: the lines of all modes with the values common to them, as the web API lists them.
enum class Mode : uint8_t { PvE, PvP, WvW, Any };
const char* mode_name(Mode m);   ///< "PvE"

/// The reader's own numbers. The start values are a level 80 character without equipment.
struct Numbers {
    float power = 1000, healing = 0, condition = 0;
    int level = 80;
    bool operator==(const Numbers&) const = default;
};

struct Options {
    Mode mode = Mode::PvE;
    Numbers numbers;
    /// The evade time of an animation in milliseconds ({sequence, clip} tokens), 0 for none.
    std::function<int(uint64_t sequence, uint64_t clip)> evade;
};

/// What wrote a line: 0..21 are the game's own kinds; the rest are the lines it adds itself.
enum LineKind : int {
    kAttribute = 0, kGain = 1, kBuff = 2, kBuffList = 3, kRemoves = 4, kDistance = 5, kHeal = 6, kNumber = 7, kPercent = 8,
    kDamage = 13, kTime = 14, kComboField = 15, kComboFinisher = 16, kConversion = 17, kNote = 18, kBuffFrom = 19, kRechargeOf = 20,
    kEvade = 100, kStunBreak, kField, kFinisher, kDefiance, kRange, kUnblockable,
    kChange = 120,      ///< what a buff does
    kStrength = 140, kDefense, kItemAttribute, kBonus, kUse,
};

struct Line {
    int kind = 0;
    uint32_t icon = 0;            ///< a picture file, 0 for none
    int stacks = 0;               ///< the number on the icon, when above 1
    std::string label, value;     ///< "Damage", "372"
    std::string text;             ///< as the game writes it: "Damage: 372"
    std::string section;          ///< the title the line stands under, "" for none
    uint32_t trait = 0;           ///< only with this trait
    std::string trait_name;       ///< its name, or "Trait 1657" when that is locked
    std::string condition;        ///< "with Weaver", "with Chill": when the line holds, else ""
    uint32_t link_type = 0, link_id = 0;   ///< the buff or skill the line names
    uint8_t modes = 0;            ///< 0: all; else 2 PvE, 4 PvP, 8 WvW
    bool differs = false;         ///< not the same in PvE
    std::string pve;              ///< then the line in PvE, "" when PvE has none
    std::vector<double> numbers;  ///< the values as stored
    uint32_t attribute = 0, attribute_to = 0;   ///< 1 Power .. 9 Expertise
    std::optional<double> amount;  ///< the displayed total, after scaling and hits
    int buff_group = -1;          ///< on an applied buff: 0 boon, 2 condition
    uint32_t place = 0;           ///< tells the lines of one tooltip apart
};

/// Cost, recharge and the like: what stands in the top right corner.
struct Corner {
    enum class What : uint8_t { Cost, Endurance, Health, Upkeep, Ammo, AmmoRecharge, Recharge } what = What::Recharge;
    double number = 0;            ///< seconds for the two recharges
    std::string label, value;     ///< "Recharge Time", "12 seconds"
    bool differs = false;
    std::string pve;
};

struct SkillPlace {
    std::string profession, weapon;
    uint32_t kind = 0, slot = 0;
};

struct Tooltip {
    bool found = false;
    uint32_t type = 0, id = 0;
    bool buff = false;            ///< a skill that is a buff
    std::string name;             ///< "" when there is none or it is locked
    bool name_locked = false;
    uint32_t name_text = 0;       ///< the name's text number
    uint32_t icon = 0;
    std::vector<std::string> about;   ///< "Exotic", "Axe"; "Boon"
    std::string text;
    bool text_locked = false;
    uint32_t text_number = 0;
    std::vector<Corner> corner;
    std::vector<Line> lines;
    std::string mode_note;        ///< "This skill is unique per game mode."
    std::vector<std::string> needs;   ///< "Only for: Elementalist", "Needs: Staff"
    std::vector<std::string> notes;   ///< what is left to say, one line each
    std::vector<SkillPlace> places;
    uint64_t sequence = 0, clip = 0;
    bool instant = false;
    bool your_numbers = false;        ///< a line follows Power, Healing Power or Condition Damage

    /// "Fireball", or "Skill 5491 (name locked)".
    std::string title() const;
};
/// The whole tooltip as plain text, for Copy and the command line.
std::string plain_text(const Tooltip& t);

/// The content packs of an archive, in file id order; the first one (the anchor, 0) holds the
/// file table. @p read gives a file's decompressed bytes, empty when there is none.
std::vector<std::shared_ptr<const cntc::Pack>> read_packs(const std::function<std::vector<uint8_t>(uint32_t file_id)>& read);

class Tooltips {
public:
    /// @p packs in file id order; a slot can be empty (null). @p anchor: the pack that holds the
    /// file table. @p texts names the language.
    /// @p text_files_kept: GameTexts::kKeepAll for who asks for thousands of tooltips.
    Tooltips(std::vector<std::shared_ptr<const cntc::Pack>> packs, size_t anchor, cmap::TextSource texts,
             size_t text_files_kept = cmap::GameTexts::kFilesKept);
    ~Tooltips();
    Tooltips(const Tooltips&) = delete;
    Tooltips& operator=(const Tooltips&) = delete;

    /// The tooltip of a skill, buff, trait or item by its id. One thread at a time.
    Tooltip make(uint32_t type, uint32_t id, const Options& options = {});
    /// The same for an object by its place: many buffs share an id.
    Tooltip make_at(size_t pack, uint32_t begin, const Options& options = {});
    /// The same with the pack named by its file id.
    Tooltip make_in(uint32_t pack_file, uint32_t begin, const Options& options = {});

    /// The ids there are, ascending. For kSkill the buffs are left out unless @p buffs.
    std::vector<uint32_t> ids(uint32_t type, bool buffs = false) const;

    static bool has_tooltip(uint32_t type) { return type == kSkill || type == kTrait || type == kItem; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// A stored text with its holes filled: %str1%.. and after them %num1%.. from @p args, plural and gender
/// marks worked out, colors left out, "<br>" as a line break.
std::string fill_text(const std::string& stored, const std::vector<std::string>& args = {}, bool plural = false);
/// A number as the game writes it: whole or in quarters ("3½"), thousands apart as @p language does.
std::string quarter_text(double v, uint32_t language = 0);
std::string whole_text(double v, uint32_t language = 0);

}  // namespace castlemist::tooltip
