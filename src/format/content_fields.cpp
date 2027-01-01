/// @file
/// @brief See content_fields.h.

#include "castlemist/format/content_fields.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <unordered_map>

#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::cschema {
namespace {

using K = FieldKind;
using W = FieldWords;
using F = ContentField;

// Parts of an object, by layout number.
enum : uint16_t {
    kAbility = kFirstPart, kDetail, kTooltip, kNumbers, kBuff, kBuffDetail, kBuffTexts, kEffectUse, kIngredient, kAttributePart,
    kItemLook, kSkinRef,
};
constexpr uint16_t kArmor = static_cast<uint16_t>(ItemType::Armor);

constexpr F num(uint16_t at, const char* name, const char* unit = "") { return {at, K::Number, name, 0, unit}; }
constexpr F dec(uint16_t at, const char* name, const char* unit = "") { return {at, K::Decimal, name, 0, unit}; }
constexpr F wide(uint16_t at, const char* name) { return {at, K::LongTime, name}; }
constexpr F file(uint16_t at, const char* name) { return {at, K::File, name}; }
constexpr F time(uint16_t at, const char* name) { return {at, K::Time, name}; }
constexpr F date(uint16_t at, const char* name) { return {at, K::Date, name}; }
constexpr F text(uint16_t at, const char* name) { return {at, K::Text, name}; }
constexpr F token(uint16_t at, const char* name) { return {at, K::Token, name}; }
constexpr F word(uint16_t at, const char* name, W words) {
    F f{at, K::Word, name, static_cast<uint16_t>(words)};
    f.zero = true;
    return f;
}
constexpr F link(uint16_t at, const char* name, uint16_t type = 0) { return {at, K::Link, name, type}; }
constexpr F block(uint16_t at, uint16_t part) { return {at, K::Block, "", part}; }
constexpr F list(uint16_t at, const char* name, uint16_t part) { return {at, K::List, name, part}; }
constexpr F with(F f, uint16_t when, uint16_t is) { f.when = when; f.is = is; return f; }
constexpr F guess(F f) { f.proven = false; return f; }
constexpr F zero(F f) { f.zero = true; return f; }

// By object type.
constexpr F kF0[] = {text(104, "Name"), text(108, "Description")};
constexpr F kF1[] = {num(64, "Order"), text(68, "Name"), text(72, "Description")};
constexpr F kF3[] = {num(44, "Points needed"), link(48, "Item", 35), link(64, "Title", 73)};
constexpr F kF7[] = {file(48, "Cinematic")};
constexpr F kF8[] = {text(80, "Name")};
constexpr F kF9[] = {text(72, "Name")};
constexpr F kF10[] = {text(80, "Description")};
constexpr F kF11[] = {text(44, "Name")};
constexpr F kF12[] = {{44, K::Bits, "Crafted by", static_cast<uint16_t>(W::Discipline)}, link(64, "Makes", 35),
                      num(72, "Makes how many"), zero(num(76, "Crafting level")), time(84, "Crafting time"),
                      list(48, "Ingredients", kIngredient)};
constexpr F kF14[] = {text(64, "Name"), text(68, "Description"), num(84, "Order")};
constexpr F kF23[] = {text(44, "Name"), text(48, "Description")};
constexpr F kF24[] = {text(44, "Description"), text(48, "Name"), link(72, "Map", 45)};
constexpr F kF25[] = {text(56, "Name")};
constexpr F kF27[] = {text(48, "Name"), text(52, "Description"), time(56, "Build time"), num(116, "Guild level needed"),
                      num(152, "Experience")};
constexpr F kF29[] = {text(44, "Text"), text(48, "Name")};
constexpr F kF30[] = {link(48, "Gadget", 199), text(144, "Name"), text(148, "Description")};
constexpr F kF34[] = {link(48, "Map", 45), text(80, "Text")};
constexpr F kF35[] = {text(128, "Name"), word(44, "Item type", W::ItemType), word(96, "Rarity", W::ItemRarity), zero(num(116, "Level")),
                      text(132, "Description"), link(176, "Skin", 66), with(word(184, "Armor slot", W::ArmorSlot), 44, kArmor),
                      with(word(280, "Armor weight", W::ArmorWeight), 44, kArmor)};
constexpr F kF37[] = {text(44, "Name"), list(48, "Attributes", kAttributePart)};
constexpr F kF38[] = {text(128, "Name")};
constexpr F kF39[] = {text(44, "Name")};
constexpr F kF40[] = {link(48, "Item", 35)};
constexpr F kF42[] = {text(44, "Name")};
constexpr F kF43[] = {text(112, "Letter"), text(116, "From"), text(120, "Title")};
constexpr F kF44[] = {text(88, "Name")};
constexpr F kF45[] = {num(168, "Lowest level"), num(172, "Highest level"), text(360, "Name"), {392, K::Signed, "First floor"}};
constexpr F kF51[] = {text(60, "Name"), text(64, "Description")};
constexpr F kF52[] = {link(56, "Map", 45), text(64, "Name"), word(68, "Kind", W::MarkerKind)};
constexpr F kF54[] = {text(64, "Name")};
constexpr F kF55[] = {num(100, "Order"), text(104, "How to get it")};
constexpr F kF56[] = {text(56, "Name")};
constexpr F kF57[] = {text(44, "Name"), link(56, "Story", 68), num(80, "Level")};
constexpr F kF59[] = {text(60, "Name")};
constexpr F kF60[] = {text(96, "Name")};
constexpr F kF62[] = {text(44, "Name"), text(48, "Description"), num(72, "Acclaim"), link(120, "Time span", 406)};
constexpr F kF63[] = {text(48, "Name"), num(64, "Level")};
constexpr F kF64[] = {text(52, "Name"), word(88, "Kind", W::SkillKind), with(block(96, kAbility), 88, 0),
                      with(block(96, kBuff), 88, 1), list(64, "Effects", kEffectUse)};
constexpr F kF66[] = {text(104, "Name"), text(108, "Description"), word(128, "Skin type", W::ItemType),
                      with(block(136, kItemLook), 128, kArmor)};
constexpr F kF67[] = {link(48, "Affinity", 97), file(224, "Sound"), text(404, "Name")};
constexpr F kF68[] = {text(44, "Name"), text(48, "Description"), text(192, "When it takes place")};
constexpr F kF72[] = {text(48, "Task"), text(52, "Letter title"), text(56, "Letter"), text(60, "Letter from"), num(64, "Level")};
constexpr F kF73[] = {text(44, "Name")};
constexpr F kF74[] = {text(44, "Name"), text(48, "Description")};
constexpr F kF75[] = {text(80, "Name"), num(104, "Order"), text(108, "What it needs")};
constexpr F kF76[] = {link(48, "Mastery region", 74)};
constexpr F kF77[] = {text(100, "Name"), text(104, "Description"), num(112, "Tier")};
constexpr F kF81[] = {text(56, "Name"), text(60, "Description")};
constexpr F kF82[] = {text(64, "Name")};
constexpr F kF85[] = {text(40, "Name")};
constexpr F kF102[] = {text(92, "Text")};
constexpr F kF103[] = {file(40, "Picture")};
constexpr F kF106[] = {link(56, "Location", 257)};
constexpr F kF108[] = {file(40, "Sound")};
constexpr F kF131[] = {text(40, "Text"), text(44, "Title")};
constexpr F kF132[] = {link(40, "Skill", 64)};
constexpr F kF140[] = {link(40, "First line", 141), num(48, "Lines"), link(72, "Voice role", 420)};
constexpr F kF141[] = {text(16, "Text")};
constexpr F kF174[] = {link(72, "Player's speaker", 175), link(88, "Speaker", 176)};
constexpr F kF175[] = {link(40, "Chatter", 140)};
constexpr F kF176[] = {link(40, "Chatter", 140), text(72, "Name")};
constexpr F kF183[] = {file(104, "Sound"), file(112, "Second sound"), file(120, "Model"), file(248, "Material")};
constexpr F kF192[] = {text(40, "Name")};
constexpr F kF193[] = {text(40, "Name")};
constexpr F kF199[] = {file(112, "Sound"), text(240, "Name"), text(244, "What a player does")};
constexpr F kF200[] = {link(48, "Item", 35), text(72, "Name"), text(76, "Description")};
constexpr F kF202[] = {text(64, "Name"), text(68, "Description"), text(72, "Text")};
constexpr F kF204[] = {file(40, "Sound")};
constexpr F kF213[] = {text(40, "Text"), text(80, "Name")};
constexpr F kF215[] = {text(80, "Description"), text(84, "Name")};
constexpr F kF256[] = {file(48, "Model")};
constexpr F kF267[] = {text(120, "Text")};
constexpr F kF278[] = {link(40, "Point of interest", 52)};
constexpr F kF279[] = {link(40, "Area", 63)};
constexpr F kF293[] = {file(80, "Icon"), file(88, "Second icon"), text(112, "Name"), text(116, "Second line")};
constexpr F kF298[] = {link(64, "Creature", 67)};
constexpr F kF299[] = {text(80, "Name"), text(84, "What it does")};
constexpr F kF300[] = {file(48, "Picture"), file(56, "Second picture"), file(96, "Third picture"), text(44, "Kind"), text(64, "Title"), text(68, "Text")};
constexpr F kF302[] = {link(48, "Mount", 298), text(72, "How to get it"), text(76, "Name"), file(184, "Sound")};
constexpr F kF328[] = {text(56, "Name"), text(72, "Description")};
constexpr F kF330[] = {text(88, "Name")};
constexpr F kF331[] = {text(48, "Name")};
constexpr F kF336[] = {text(40, "Name"), text(44, "How it is earned")};
constexpr F kF338[] = {text(48, "Name")};
constexpr F kF340[] = {text(52, "Name")};
constexpr F kF341[] = {link(40, "Map", 45), text(64, "Text"), text(68, "Second text"), link(80, "First goal", 343), num(88, "Goals")};
constexpr F kF343[] = {num(20, "Number"), link(56, "Area", 63), text(72, "Text")};
constexpr F kF350[] = {text(184, "Description")};
constexpr F kF353[] = {text(44, "Name"), link(72, "Time span", 406), link(80, "Repeats", 407), text(120, "What it needs")};
constexpr F kF368[] = {text(40, "Name")};
constexpr F kF373[] = {text(44, "Name")};
constexpr F kF375[] = {text(40, "Name")};
constexpr F kF377[] = {text(40, "Label")};
constexpr F kF378[] = {list(40, "Skins", kSkinRef)};
constexpr F kF386[] = {text(44, "Name")};
constexpr F kF389[] = {text(44, "Name")};
constexpr F kF390[] = {link(48, "Creature", 67), link(64, "Data tag", 160)};
constexpr F kF401[] = {text(40, "Name"), link(48, "Affinity", 97)};
constexpr F kF406[] = {date(40, "Starts"), date(48, "Ends"), link(56, "Repeats", 407)};
constexpr F kF407[] = {wide(16, "Lasts"), wide(24, "Repeats every"), guess(wide(32, "Starts after"))};
constexpr F kF410[] = {text(44, "Name"), text(48, "Description"), text(140, "How to get it")};
constexpr F kF411[] = {text(56, "Name"), text(60, "Task"), text(64, "What it gives"), text(68, "What it needs")};
constexpr F kF413[] = {text(40, "Text")};
constexpr F kF414[] = {link(56, "Skill", 64)};
constexpr F kF419[] = {link(48, "Currency", 14), link(56, "Item", 35), text(96, "Name"), text(100, "Second name"), text(168, "What it needs")};

// Parts.
constexpr F kPIngredient[] = {link(0, "Item", 35), num(8, "Count")};
constexpr F kPAttribute[] = {word(0, "Attribute", W::Attribute), dec(4, "Share")};
constexpr F kPLook[] = {word(48, "Armor slot", W::ArmorSlot), word(52, "Armor weight", W::ArmorWeight)};
constexpr F kPSkin[] = {link(0, "Skin", 66)};
constexpr F kPEffectUse[] = {link(0, "Effect", 183), token(16, "At")};
constexpr F kPAbility[] = {
    token(0, "Animation"), guess(token(24, "Animation, second")), token(8, "Animation in water"),
    guess(token(16, "Second in water")), dec(164, "Range", "units"), guess(dec(160, "Lowest range", "units")),
    dec(88, "Radius", "units"), time(144, "Recharge"),
    num(76, "Cost"), num(232, "Upkeep"), num(240, "Ammunition"), time(248, "Ammunition recharge"), link(48, "Linked skill", 64), link(184, "Second linked skill", 64), link(192, "Skill bar", 65),
    link(384, "Data tag", 160), block(168, kDetail)};
constexpr F kPDetail[] = {block(0, kTooltip), block(8, kNumbers)};
constexpr F kPNumbers[] = {{8, K::Named, "Named values"}};
constexpr F kPTooltip[] = {text(52, "Description"), {32, K::Facts, "Tooltip"}};
constexpr F kPBuff[] = {num(8, "Most stacks"), zero(word(12, "Stacking", W::Stacking)), zero(word(24, "Group", W::BuffGroup)), time(112, "Longest time"), block(32, kBuffDetail)};
constexpr F kPBuffDetail[] = {block(0, kBuffTexts), block(8, kTooltip)};
constexpr F kPBuffTexts[] = {text(16, "Short text"), text(20, "Title")};

constexpr ContentLayout kLayouts[] = {
    {0, 0, kF0},
    {1, 0, kF1},
    {3, 0, kF3},
    {7, 0, kF7},
    {8, 0, kF8},
    {9, 0, kF9},
    {10, 0, kF10},
    {11, 0, kF11},
    {12, 0, kF12},
    {14, 0, kF14},
    {23, 0, kF23},
    {24, 0, kF24},
    {25, 0, kF25},
    {27, 0, kF27},
    {29, 0, kF29},
    {30, 0, kF30},
    {34, 0, kF34},
    {35, 0, kF35},
    {37, 0, kF37},
    {38, 0, kF38},
    {39, 0, kF39},
    {40, 0, kF40},
    {42, 0, kF42},
    {43, 0, kF43},
    {44, 0, kF44},
    {45, 0, kF45},
    {51, 0, kF51},
    {52, 0, kF52},
    {54, 0, kF54},
    {55, 0, kF55},
    {56, 0, kF56},
    {57, 0, kF57},
    {59, 0, kF59},
    {60, 0, kF60},
    {62, 0, kF62},
    {63, 0, kF63},
    {64, 0, kF64},
    {66, 0, kF66},
    {67, 0, kF67},
    {68, 0, kF68},
    {72, 0, kF72},
    {73, 0, kF73},
    {74, 0, kF74},
    {75, 0, kF75},
    {76, 0, kF76},
    {77, 0, kF77},
    {81, 0, kF81},
    {82, 0, kF82},
    {85, 0, kF85},
    {102, 0, kF102},
    {103, 0, kF103},
    {106, 0, kF106},
    {108, 0, kF108},
    {131, 0, kF131},
    {132, 0, kF132},
    {140, 0, kF140},
    {141, 0, kF141},
    {174, 0, kF174},
    {175, 0, kF175},
    {176, 0, kF176},
    {183, 0, kF183},
    {192, 0, kF192},
    {193, 0, kF193},
    {199, 0, kF199},
    {200, 0, kF200},
    {202, 0, kF202},
    {204, 0, kF204},
    {213, 0, kF213},
    {215, 0, kF215},
    {256, 0, kF256},
    {267, 0, kF267},
    {278, 0, kF278},
    {279, 0, kF279},
    {293, 0, kF293},
    {298, 0, kF298},
    {299, 0, kF299},
    {300, 0, kF300},
    {302, 0, kF302},
    {328, 0, kF328},
    {330, 0, kF330},
    {331, 0, kF331},
    {336, 0, kF336},
    {338, 0, kF338},
    {340, 0, kF340},
    {341, 0, kF341},
    {343, 0, kF343},
    {350, 0, kF350},
    {353, 0, kF353},
    {368, 0, kF368},
    {373, 0, kF373},
    {375, 0, kF375},
    {377, 0, kF377},
    {378, 0, kF378},
    {386, 0, kF386},
    {389, 0, kF389},
    {390, 0, kF390},
    {401, 0, kF401},
    {406, 0, kF406},
    {407, 0, kF407},
    {410, 0, kF410},
    {411, 0, kF411},
    {413, 0, kF413},
    {414, 0, kF414},
    {419, 0, kF419},
    {kAbility, 0, kPAbility},
    {kDetail, 0, kPDetail},
    {kTooltip, 0, kPTooltip},
    {kNumbers, 0, kPNumbers},
    {kBuff, 0, kPBuff},
    {kBuffDetail, 0, kPBuffDetail},
    {kBuffTexts, 0, kPBuffTexts},
    {kEffectUse, 32, kPEffectUse},
    {kIngredient, 16, kPIngredient},
    {kAttributePart, 8, kPAttribute},
    {kItemLook, 0, kPLook},
    {kSkinRef, 8, kPSkin},
};
static_assert(std::is_sorted(std::begin(kLayouts), std::end(kLayouts),
                             [](const ContentLayout& a, const ContentLayout& b) { return a.id < b.id; }));

template <size_t N> std::string word_of(const char* const (&words)[N], uint32_t v) { return v < N && words[v] ? words[v] : ""; }

/// "CraftingMaterial" reads "Crafting material".
std::string spaced(const char* s) {
    std::string out;
    for (const char* c = s; c && *c; ++c) {
        if (c != s && *c >= 'A' && *c <= 'Z') {
            out += ' ';
            out += static_cast<char>(*c - 'A' + 'a');
        } else {
            out += *c;
        }
    }
    return out;
}

// The value types of the game's named values (they are rows of its type table).
enum : uint32_t { kVSkill = 64, kVBuffArray = 133, kVInteger = 436, kVByLevel = 437, kVNumber = 439, kVTime = 446, kVNamed = 450 };

// The lines of a skill's tooltip.
constexpr uint32_t kFactBytes = 104, kFactTrait = 32, kFactLabel = 40, kFactValues = 64, kFactKind = 72;
constexpr uint32_t kNamedBytes = 64, kValueBytes = 48;
constexpr uint32_t kTooltipLabelType = 377, kTooltipLabelText = 40;
constexpr uint32_t kMostRows = 500;   // of one list

class Reader {
public:
    Reader(const cntc::Pack& p, const cntc::Object& o, const ContentResolver& there)
        : p_(p), o_(o), there_(there), size_(o.end - o.begin) {
        for (const cntc::Ref& r : o.refs) refs_[r.field] = &r;
        for (const auto& [at, s] : o.strings) strings_[at] = &s;
    }

    ContentFieldValues take() {
        name_block();
        if (const ContentLayout* l = find_content_layout(o_.type)) read(*l, 0);
        return std::move(out_);
    }

private:
    using Row = ContentFieldValue;

    bool fits(uint32_t at, uint32_t bytes) const { return at <= size_ && bytes <= size_ - at; }
    uint32_t u32(uint32_t at) const { return p_.u32(o_, at); }
    float f32(uint32_t at) const {
        const uint32_t v = u32(at);
        float f;
        std::memcpy(&f, &v, 4);
        return std::isfinite(f) ? f : 0;
    }
    void known(uint32_t at, uint32_t bytes) { out_.known.emplace_back(at, bytes); }
    const cntc::Ref* ref(uint32_t at) const {
        const auto it = refs_.find(at);
        return it == refs_.end() ? nullptr : it->second;
    }
    /// The place in this object a pointer leads to.
    std::optional<uint32_t> inside(uint32_t at) const {
        const cntc::Ref* r = ref(at);
        if (!r || r->external || r->target_offset < o_.begin || r->target_offset >= o_.end) return std::nullopt;
        return r->target_offset - o_.begin;
    }
    /// Elements of a list at @p at, when all of them lie in the object.
    std::optional<std::pair<uint32_t, uint32_t>> elements(uint32_t at, uint32_t stride) const {
        const auto from = inside(at);
        const uint32_t n = u32(at + 8);
        if (!from || !fits(at, 12) || n == 0 || n > (size_ - *from) / stride) return std::nullopt;
        return std::pair{*from, n};
    }
    /// Whether the object a link leads to is of @p type. One that is not at hand is taken as is.
    bool leads_to(const cntc::Ref& r, uint32_t type) const {
        const cntc::Object* t = there_ ? there_(r).second : nullptr;
        return !t || t->type == type;
    }

    Row& row(Row::Kind kind, uint32_t place, std::string label, std::string value = {}, bool proven = true) {
        Row r;
        r.kind = kind;
        r.place = place;
        r.label = std::move(label);
        r.value = std::move(value);
        r.proven = proven;
        out_.rows.push_back(std::move(r));
        return out_.rows.back();
    }
    Row& link_row(uint32_t place, std::string label, const cntc::Ref& r, bool proven = true) {
        Row& w = row(Row::Kind::Link, place, std::move(label), {}, proven);
        w.link = r;
        return w;
    }

    /// Every named object ends in 32 bytes its two name pointers lead to: layout, not a value.
    void name_block() {
        const auto a = inside(24), b = inside(32);
        if (!a || a != b || !fits(*a, 32)) return;
        known(24, 16);
        known(*a, 32);
    }

    /// A field that is a plain value: its text, "" when it has none. Marks its bytes.
    std::string plain(const ContentField& f, uint32_t at) {
        const uint32_t bytes = f.kind == K::Date || f.kind == K::Token || f.kind == K::LongTime ? 8 : 4;
        if (!fits(at, bytes) || ref(at)) return {};
        const uint32_t v = u32(at);
        if (bytes == 4 ? v == 0 && !f.zero : p_.u64(o_, at) == 0) {
            known(at, bytes);
            return {};
        }
        std::string s;
        switch (f.kind) {
        case K::Number: s = std::to_string(v); break;
        case K::Signed: s = std::to_string(static_cast<int32_t>(v)); break;
        case K::Decimal: s = field_decimal_text(f32(at)); break;
        case K::Time: s = field_time_text(v); break;
        case K::LongTime: s = field_time_text(p_.u64(o_, at)); break;
        case K::Date: s = date_text(p_.u64(o_, at)); break;
        case K::Token: s = castlemist::model::labelName64(p_.u64(o_, at)); break;
        case K::Word:
            s = field_word(static_cast<W>(f.of), v);
            s = s.empty() ? std::to_string(v) : s + " (" + std::to_string(v) + ")";
            break;
        case K::Bits:
            for (uint32_t bit = 0; bit < 32; ++bit)
                if (v >> bit & 1) {
                    const std::string w = field_word(static_cast<W>(f.of), bit);
                    s += (s.empty() ? "" : ", ") + (w.empty() ? "bit " + std::to_string(bit) : w);
                }
            break;
        default: break;
        }
        if (s.empty()) return {};
        known(at, bytes);
        if (*f.unit) s += std::string(" ") + f.unit;
        return s;
    }

    static std::string date_text(uint64_t v) {
        const uint32_t y = v & 0xFFFF, mo = v >> 16 & 0xFF, d = v >> 24 & 0xFF, h = v >> 32 & 0xFF, mi = v >> 40 & 0xFF;
        if (y < 1900 || y > 2200 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59) return {};
        char b[40];
        std::snprintf(b, sizeof b, "%04u-%02u-%02u %02u:%02u UTC", y, mo, d, h, mi);
        return b;
    }

    void read(const ContentLayout& l, uint32_t base) {
        // A tooltip's numbers can be named values, which lie in a part after it.
        for (const ContentField& f : l.fields)
            if (f.kind == K::Block && f.of == kNumbers)
                if (const auto at = inside(base + f.offset)) collect_named(*at);
        for (const ContentField& f : l.fields) {
            if (f.when && (!fits(base + f.when, 4) || u32(base + f.when) != f.is)) continue;
            field(f, base + f.offset);
        }
    }

    void field(const ContentField& f, uint32_t at) {
        switch (f.kind) {
        case K::Block:
            if (const auto part = inside(at))
                if (const ContentLayout* l = find_content_layout(f.of)) {
                    known(at, 8);
                    read(*l, *part);
                }
            return;
        case K::List: {
            const ContentLayout* l = find_content_layout(f.of);
            const auto e = l && l->stride ? elements(at, l->stride) : std::nullopt;
            if (!e) return;
            known(at, 12);
            row(Row::Kind::Head, at, f.name);
            for (uint32_t i = 0; i < std::min(e->second, kMostRows); ++i) element(*l, e->first + i * l->stride);
            more(e->second);
            return;
        }
        case K::Named: named_rows(f, at); return;
        case K::Facts: facts(f, at); return;
        case K::File: return;   // the object's files are listed by themselves
        case K::Link:
            if (const cntc::Ref* r = ref(at); r && leads_to(*r, f.of)) {
                known(at, 8);
                link_row(at, f.name, *r, f.proven);
            }
            return;
        case K::Text:
            if (!fits(at, 4) || ref(at)) return;
            known(at, 4);
            if (const uint32_t t = u32(at)) row(Row::Kind::Text, at, f.name, {}, f.proven).text = t;
            return;
        default:
            if (std::string s = plain(f, at); !s.empty()) row(Row::Kind::Fact, at, f.name, std::move(s), f.proven);
        }
    }
    void more(uint32_t n) {
        if (n > kMostRows) row(Row::Kind::Fact, 0, "And more", std::to_string(n - kMostRows));
    }

    /// One row for an element: its first field, the plain others in the note.
    void element(const ContentLayout& l, uint32_t base) {
        const size_t first = out_.rows.size();
        field(l.fields.front(), base + l.fields.front().offset);
        for (const ContentField& f : l.fields.subspan(1)) {
            const std::string s = plain(f, base + f.offset);
            if (s.empty() || out_.rows.size() == first) continue;
            std::string& n = out_.rows.back().note;
            n += (n.empty() ? "" : " · ") + std::string(f.name) + " " + s;
        }
    }

    // -------------------------------------------------------- typed values --

    struct Value {
        uint32_t type = 0;
        double number = 0;
        double low = 0;   ///< kVByLevel: the number at level 0; `number` is the one at level 80
        const cntc::Ref* link = nullptr;
        bool ok() const { return type != 0; }
        bool is_number() const { return type == kVInteger || type == kVByLevel || type == kVNumber || type == kVTime; }
    };
    Value value_at(uint32_t at, bool follow = true) const {
        if (!fits(at, 16)) return {};
        Value v;
        v.type = u32(at);
        switch (v.type) {
        case kVInteger: case kVTime: v.number = static_cast<int32_t>(u32(at + 8)); break;
        case kVNumber: v.number = f32(at + 8); break;
        case kVByLevel:
            v.low = static_cast<int32_t>(u32(at + 8));
            v.number = static_cast<int32_t>(u32(at + 12));
            break;
        case kVNamed: {   // {label, hash}: one of the object's own named values
            const auto it = follow && fits(at, 24) ? named_.find(u32(at + 16)) : named_.end();
            return it == named_.end() ? Value{} : it->second;
        }
        default: v.link = ref(at + 8); break;
        }
        return v;
    }
    static std::string value_text(const Value& v) {
        if (v.type == kVTime) return field_time_text(static_cast<uint64_t>(std::max(0.0, v.number)));
        if (v.type == kVByLevel && v.low != v.number) return field_decimal_text(v.number) + " at level 80, " + field_decimal_text(v.low) + " at level 0";
        return field_decimal_text(v.number);
    }

    void collect_named(uint32_t part) {
        const auto e = elements(part + 8, kNamedBytes);
        if (!e) return;
        for (uint32_t i = 0; i < e->second; ++i) {
            const uint32_t at = e->first + i * kNamedBytes;
            named_[u32(at + 8)] = value_at(at + 16, false);
        }
    }
    void named_rows(const ContentField& f, uint32_t at) {
        const auto e = elements(at, kNamedBytes);
        if (!e) return;
        known(at, 12);
        row(Row::Kind::Head, at, f.name);
        for (uint32_t i = 0; i < std::min(e->second, kMostRows); ++i) {
            const uint32_t one = e->first + i * kNamedBytes;
            const auto label = strings_.find(one);
            const Value v = value_at(one + 16, false);
            if (label == strings_.end() || !v.ok() || (!v.is_number() && !v.link)) continue;
            known(one, 32);
            if (v.link) link_row(one, *label->second, *v.link);
            else row(Row::Kind::Fact, one, *label->second, value_text(v));
        }
        more(e->second);
    }

    // ------------------------------------------------------------- tooltip --

    void facts(const ContentField& f, uint32_t at) {
        const auto e = elements(at, kFactBytes);
        if (!e) return;
        known(at, 12);
        row(Row::Kind::Head, at, f.name);
        for (uint32_t i = 0; i < std::min(e->second, kMostRows); ++i) fact(e->first + i * kFactBytes);
        more(e->second);
    }

    void fact(uint32_t at) {
        // "Radius", "Number of Targets": a text of the object the line points to.
        uint32_t label_text = 0;
        if (const cntc::Ref* r = ref(at + kFactLabel); r && there_) {
            const auto [pack, o] = there_(*r);
            if (o && o->type == kTooltipLabelType) label_text = pack->u32(*o, kTooltipLabelText);
        }
        const uint32_t kind = u32(at + kFactKind);
        const auto values = inside(at + kFactValues);
        const auto v = [&](uint32_t i) { return values ? value_at(*values + i * kValueBytes) : Value{}; };
        const auto word = [&](uint32_t place) { return values && fits(*values + place, 4) ? u32(*values + place) : 0; };
        const Value a = v(0);
        std::string label, value, note;
        const cntc::Ref* link = nullptr;
        bool proven = true;
        const auto say = [&note](const std::string& s) { note += (note.empty() ? "" : " · ") + s; };
        const auto hits = [&](const Value& h) {
            if (h.is_number() && h.number > 1) say(value_text(h) + " hits");
        };
        switch (kind) {
        case 0: {   // {base, attribute, factor, power of the level, factor of the level, hits}
            const Value c = v(2), e = v(3), g = v(4);
            label = "Attribute";
            value = field_word(W::Attribute, word(kValueBytes + 8));
            if (a.is_number() && a.number != 0) say("Base " + value_text(a));
            if (c.is_number()) say("factor " + value_text(c));
            if (e.is_number() && g.is_number() && g.number != 0) say("level " + value_text(g) + " x level ^ " + value_text(e));
            hits(v(5));
            break;
        }
        case 1:   // {amount, attribute}
            label = "Gain";
            value = field_word(W::Attribute, word(kValueBytes + 8));
            if (a.is_number()) say(value_text(a));
            break;
        case 6: {   // {base, attribute, factor, hits}
            const Value c = v(2);
            label = "Attribute";
            value = field_word(W::Attribute, word(kValueBytes + 8));
            if (a.is_number() && a.number != 0) say("Base " + value_text(a));
            if (c.is_number()) say("factor " + value_text(c));
            hits(v(3));
            break;
        }
        case 2: case 19: {   // {stacks, buff, time}; 19 has the skill it comes from before the time
            const Value b = v(1), c = v(kind == 19 ? 3 : 2);
            label = "Buff";
            if (b.type == kVSkill) link = b.link;
            if (a.is_number() && a.number > 0) note = value_text(a) + (a.number == 1 ? " stack" : " stacks");
            if (c.type == kVTime && c.number > 0) note += (note.empty() ? "" : " · ") + value_text(c);
            break;
        }
        case 3: label = "Buffs"; link = a.link; break;
        case 4: label = "Skill"; link = a.link; break;
        case 5: label = "Distance"; if (a.is_number()) value = value_text(a) + " units"; break;
        case 7: label = "Number"; if (a.is_number()) value = value_text(a); break;
        case 8: case 9: case 10: case 11: case 12: label = "Percent"; if (a.is_number()) value = value_text(a) + " %"; break;
        case 13: {   // {added to the weapon's strength, factor, hits, hand}
            const Value m = v(1);
            label = "Damage";
            if (m.is_number()) { value = value_text(m); note = "Damage multiplier"; }
            if (a.is_number() && a.number != 0) say(value_text(a) + " added to the weapon strength");
            hits(v(2));
            break;
        }
        case 14: label = "Time"; if (a.type == kVTime) value = value_text(a); break;
        case 15: label = "Combo field"; value = field_word(W::ComboField, word(0)); break;
        case 16:
            label = "Combo finisher";
            value = field_word(W::ComboFinisher, word(kValueBytes));
            if (a.is_number()) note = "Chance " + value_text(a) + " %";
            break;
        case 17: {   // {from, to, percent}
            const Value share = v(2);
            label = "Conversion";
            value = field_word(W::Attribute, word(8)) + " to " + field_word(W::Attribute, word(kValueBytes + 8));
            if (share.is_number()) say(value_text(share) + " %");
            break;
        }
        case 18: label = "Note"; value = "Yes"; break;
        case 20: label = "Recharge of"; link = a.link; break;
        default: label = "Line of kind " + std::to_string(kind); if (a.is_number()) value = value_text(a); proven = false; break;
        }
        Row& r = link ? link_row(at, label, *link, proven) : row(Row::Kind::Fact, at, label, value, proven);
        r.label_text = label_text;
        r.note = note;
        if (!link && value.empty()) {   // not read: what is there stays visible
            r.value = "Not understood";
            r.proven = false;
        } else {
            known(at + kFactLabel, 8);
            known(at + kFactValues, 12);
            // Shown already: the link of this line, and the label of a named value. A line
            // reads up to six values.
            static constexpr uint8_t kValues[] = {6, 2, 3, 1, 1, 1, 4, 1, 1, 1, 1, 2, 2, 4, 1, 1, 2, 3, 0, 4, 2};
            for (uint32_t i = 0; values && kind < std::size(kValues) && i < kValues[kind]; ++i) {
                const uint32_t one = *values + i * kValueBytes;
                if (!fits(one, 24)) break;
                if (link && ref(one + 8) == link) known(one + 8, 8);
                else if (u32(one) == kVNamed && value_at(one).ok()) known(one, 24);
            }
        }
        if (const cntc::Ref* trait = ref(at + kFactTrait); trait && leads_to(*trait, 77)) {
            known(at + kFactTrait, 8);
            link_row(at + kFactTrait, "Only with trait", *trait);
        }
    }

    const cntc::Pack& p_;
    const cntc::Object& o_;
    const ContentResolver& there_;
    const uint32_t size_;
    std::unordered_map<uint32_t, const cntc::Ref*> refs_;
    std::unordered_map<uint32_t, const std::string*> strings_;
    std::unordered_map<uint32_t, Value> named_;   // by the label's hash
    ContentFieldValues out_;
};

} // namespace

std::string field_word(FieldWords words, uint32_t v) {
    static constexpr const char* kStacking[] = {nullptr, "Adds time", nullptr, nullptr, "Adds stacks"};
    static constexpr const char* kGroups[] = {"Boon", nullptr, "Condition"};
    static constexpr const char* kAttributes[] = {nullptr, "Power", "Precision", "Toughness", "Vitality", "Ferocity", "Healing Power",
                                                  "Condition Damage", "Concentration", "Expertise"};
    static constexpr const char* kMarkers[] = {"Landmark", "Waypoint", "Special place", "Vista"};
    static constexpr const char* kFields[] = {"Air", "Dark", "Fire", "Ice", "Light", "Lightning", "Poison", "Smoke", "Ethereal", "Water"};
    static constexpr const char* kFinishers[] = {"Blast", "Blast", "Leap", "Projectile", "Blast", "Projectile (20 % chance)", "Whirl"};
    static constexpr const char* kCrafts[] = {"Armorsmith", "Chef", "Artificer", "Huntsman", "Jeweler", "Leatherworker", "Tailor",
                                              "Weaponsmith", "Scribe", "Homesteader", "known from the start", "learned from an item"};
    static constexpr const char* kSkillKinds[] = {"Ability", "Buff"};
    switch (words) {
    case W::ItemType: return spaced(to_string(static_cast<ItemType>(v)));
    case W::ItemRarity: return spaced(to_string(static_cast<ItemRarity>(v)));
    case W::ArmorSlot: return spaced(to_string(static_cast<ArmorSlot>(v)));
    case W::ArmorWeight: return spaced(to_string(static_cast<ArmorWeightClass>(v)));
    case W::SkillKind: return word_of(kSkillKinds, v);
    case W::Stacking: return word_of(kStacking, v);
    case W::BuffGroup: return word_of(kGroups, v);
    case W::Attribute: return word_of(kAttributes, v);
    case W::MarkerKind: return word_of(kMarkers, v);
    case W::ComboField: return word_of(kFields, v);
    case W::ComboFinisher: return word_of(kFinishers, v);
    case W::Discipline: return word_of(kCrafts, v);
    case W::None: break;
    }
    return {};
}

std::span<const ContentLayout> content_layouts() { return kLayouts; }

const ContentLayout* find_content_layout(uint32_t id) {
    const auto it = std::lower_bound(std::begin(kLayouts), std::end(kLayouts), id,
                                     [](const ContentLayout& l, uint32_t v) { return l.id < v; });
    return it == std::end(kLayouts) || it->id != id ? nullptr : &*it;
}

const char* content_file_field(uint32_t type, uint32_t offset) {
    if (const ContentLayout* l = find_content_layout(type))
        for (const ContentField& f : l->fields)
            if (f.kind == K::File && f.offset == offset) return f.name;
    return nullptr;
}

std::string field_decimal_text(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.4f", v);
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

std::string field_time_text(uint64_t ms) {
    const auto whole = [ms](uint64_t unit, const char* one, const char* many) {
        const uint64_t n = ms / unit;
        return std::to_string(n) + " " + (n == 1 ? one : many);
    };
    constexpr uint64_t kMinute = 60'000, kHour = 60 * kMinute, kDay = 24 * kHour;
    if (ms >= kDay && ms % kDay == 0) return whole(kDay, "day", "days");
    if (ms >= kHour && ms % kHour == 0) return whole(kHour, "hour", "hours");
    if (ms >= 2 * kMinute && ms % kMinute == 0) return whole(kMinute, "minute", "minutes");
    return field_decimal_text(static_cast<double>(ms) / 1000) + " s";
}

ContentFieldValues read_content_fields(const cntc::Pack& p, const cntc::Object& o, const ContentResolver& there) {
    return Reader(p, o, there).take();
}

} // namespace castlemist::cschema
