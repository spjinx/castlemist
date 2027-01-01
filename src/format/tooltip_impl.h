/// @file
/// @brief Inside of the tooltip library (castlemist/format/tooltip.h): the reader at any place
///        of the content packs, and the state both parts share.
#pragma once

#include "castlemist/format/tooltip.h"

#include <map>
#include <optional>

namespace castlemist::tooltip {

namespace detail {

/// A place in a pack's content.
struct At {
    const cntc::Pack* pack = nullptr;
    size_t index = 0;    ///< the pack's place in the list
    uint32_t o = 0;
    explicit operator bool() const { return pack != nullptr; }
    At operator+(uint32_t by) const { return {pack, index, o + by}; }
    bool operator==(const At& b) const { return index == b.index && o == b.o; }

    bool fits(uint32_t at, uint32_t bytes) const {
        const size_t n = pack ? pack->content.size() : 0;
        return size_t{o} + at <= n && bytes <= n - o - at;
    }
    uint32_t u32(uint32_t at = 0) const;   ///< 0 past the end
    uint64_t u64(uint32_t at = 0) const;
    int32_t i32(uint32_t at = 0) const { return static_cast<int32_t>(u32(at)); }
    float f32(uint32_t at = 0) const;
    const cntc::Object* object() const;    ///< the object this place lies in
};

struct List {
    At first;
    uint32_t count = 0, stride = 0;
    At operator[](uint32_t i) const { return first + i * stride; }
};

/// A value of a line.
struct Value {
    uint32_t type = 0;
    double number = 0;
    int low = 0, high = 0;   ///< at level 0 and at level 80
    At link;
};

struct Packs {
    std::vector<std::shared_ptr<const cntc::Pack>> packs;
    size_t anchor = 0;

    At at(size_t pack, uint32_t begin) const {
        return pack < packs.size() && packs[pack] ? At{packs[pack].get(), pack, begin} : At{};
    }
    At follow(At from, uint32_t at) const;          ///< where a pointer leads; empty for none
    uint32_t file(At from, uint32_t at) const;      ///< a file id, 0 for none
    /// The list at @p at ({pointer, count}); empty when it does not fit.
    List list(At from, uint32_t at, uint32_t stride) const;
};

/// Our own words, where the game has none we know of. '%' is the hole.
enum class Own : uint8_t {
    OnlyFor, Needs, NotUnderWater, OnlyUnderWater, With, GiverHas, Cost, Upkeep, EachSecond, Each3Seconds, Each10Seconds,
    LongestTime, Or, WeaponSkill, Boon, Condition, LockedText, Count_
};
const char* own_word(Own w, uint32_t language);

/// An adjective in the form a name asks for: @p mark is the name's own, "F", "N", "P", "PM", "PF";
/// @p word has its forms behind it, as "poderoso[f:"poderosa"][pl:"poderosos"][pf:"poderosas"]".
std::string form_of(const std::string& word, const std::string& mark);

} // namespace detail

struct Tooltips::Impl {
    using At = detail::At;
    using List = detail::List;
    using Value = detail::Value;

    Impl(cmap::TextSource source, size_t files_kept) : language(source.language), texts(std::move(source), files_kept) {}

    detail::Packs packs;
    std::unordered_map<uint32_t, std::unordered_map<uint32_t, At>> objects;   ///< type, id
    std::unordered_map<uint32_t, At> definitions;                             ///< the labels of lines, by number
    At budgets;                    ///< the object that names the tables of an item's attribute points
    std::vector<double> budget;    ///< by level, once read
    uint32_t language = 0;
    cmap::GameTexts texts;
    Options options;   ///< of the tooltip being made
    mutable bool asked_numbers = false;   ///< it needed one of the reader's own numbers

    struct Detail {
        At skill, part, at, tip;
        bool buff = false, fixed = false, has_modes = false;
        std::unordered_map<uint32_t, Value> named, mode_named;   ///< by the label's hash
    };
    struct Change {
        std::string text, condition;
        double value = 0;
        uint32_t trait = 0, kind = 0, place = 0;
    };
    /// A place on a skill bar.
    struct Place {
        uint32_t kind = 0, weapon = 0, profession = 0, form = 0;
        At trait, specialization;
        uint32_t slot = 0;
    };
    /// What the lines of a tooltip add up to.
    struct Seen {
        double defiance = 0, defiance_set = 0;
        bool by_mode = false;
    };

    // words
    std::string stored(uint32_t text, bool* locked = nullptr);
    std::string fill(uint32_t pattern, const std::vector<std::string>& args, bool plural = false);
    std::string words(uint32_t text);   ///< plain, "" for none; "locked text 123"
    std::string whole(double v) const { return whole_text(v, language); }
    std::string quarter(double v) const { return quarter_text(v, language); }
    std::string seconds(double ms);
    std::string buff_label(const std::string& name, double ms);
    std::string joined(const std::string& label, const std::string& value);
    std::string attribute_name(uint32_t a);
    std::string name_of(At object);     ///< "Trait 1657" when it is locked or has none
    uint32_t buff_title(At skill);      ///< a buff's short title, else the skill's name

    // values
    Value value_at(At at);
    void read_named(std::unordered_map<uint32_t, Value>& to, At part, uint32_t at);
    std::optional<Detail> detail_of(At skill);
    std::vector<Value> values_of(const Detail& d, At line, uint32_t kind);

    // numbers
    double attribute(uint32_t a) const;
    /// @p share of an attribute.
    double part_of(uint32_t a, double share) const { return share == 0 ? 0 : share * attribute(a); }
    int level() const;
    double weapon_strength(At skill);
    double damage(const Detail& d, double flat, double factor, double hits);
    double change_value(At change) const;
    std::string change_text(uint32_t kind, double v, At first);
    std::vector<Change> changes(At buff, double stacks, double ms, bool all);
    std::string buff_text(At buff, double stacks, double ms, bool long_first = false);

    // lines
    void buff_line(Line& l, At buff, double stacks, double ms);
    void write(const Detail& d, Line l, At line, const std::vector<Value>& v, std::vector<Line>& out);
    At definition(At line);
    void take_lines(const Detail& d, const List& list, const std::string& section, std::vector<Line>& out, Seen& seen, At from = {});
    void skill_lines(At skill, Tooltip& t, bool whole, const std::string& title);

    // bars
    uint32_t profession_of(At skill);
    std::vector<Place> places_of(At skill);
    void skill_needs(At skill, Tooltip& t);

    void name_and_text(Tooltip& t, uint32_t name, uint32_t text);
    void skill(At o, Tooltip& t);
    At trait_effect(At trait);          ///< the buff that holds a trait's lines
    void trait(At o, Tooltip& t);
    // tooltip_items.cpp
    void item(At o, Tooltip& t);
    /// The name with the stat set in front and the upgrade behind it. @p locked, @p text: of the text it is made from.
    std::string item_name(At o, bool* locked = nullptr, uint32_t* text = nullptr);
    double attribute_budget(int level);
    Tooltip make_one(uint32_t type, At o);
    Tooltip make(uint32_t type, At o, const Options& asked);
};

} // namespace castlemist::tooltip
