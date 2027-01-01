/// @file
/// @brief What the parts of the game's content objects mean: the one table of known fields,
///        and the reader that turns an object into named, readable values. For the Game
///        content viewer and gw2dat_cli.
/// @ingroup format
///
/// How each field was checked: docs/research/gw2-content-objects.md.

#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/format/cntc_pack.h"

namespace castlemist::cschema {

enum class FieldKind : uint8_t {
    Number,    ///< u32
    Signed,    ///< i32
    Decimal,   ///< float
    Time,      ///< u32, milliseconds
    LongTime,  ///< u64, milliseconds
    Date,      ///< u16 year, u8 month, day, hour, minute (UTC)
    Text,      ///< u32: the number of one of the game's texts
    Token,     ///< u64: up to 12 letters (token64)
    Word,      ///< u32: one of a word list; of = FieldWords
    Bits,      ///< u32: bits, each one of a word list
    File,      ///< pointer to a file: only its name is here (content_file_field)
    Link,      ///< pointer to another object; of = its type, 0 for any
    Block,     ///< pointer to a part of this object; of = its layout
    List,      ///< pointer to parts of this object, u32 count after it; of = their layout
    Named,     ///< list of {label, hash, typed value}: the numbers a skill's tooltip names
    Facts,     ///< list of the lines of a skill's tooltip
};

enum class FieldWords : uint16_t {
    None, ItemType, ItemRarity, ArmorSlot, ArmorWeight, SkillKind, Stacking, BuffGroup, Attribute, MarkerKind, ComboField, ComboFinisher, Discipline,
};
/// "Crafting material", or "" for a number the list does not have.
std::string field_word(FieldWords words, uint32_t value);

struct ContentField {
    uint16_t offset;           ///< from the object's (or its part's) first byte
    FieldKind kind;
    const char* name;
    uint16_t of = 0;           ///< see FieldKind
    const char* unit = "";     ///< "%" or a word: after the value
    bool proven = true;
    bool zero = false;         ///< 0 is a value here; elsewhere it means "none" and is not shown
    uint16_t when = 0;         ///< a u32 at this offset ...
    uint16_t is = 0;           ///< ... must be this, else the field is not there. when 0: always
};

/// An object of a type (id: the type), or a part of one (id from kFirstPart up).
struct ContentLayout {
    uint16_t id;
    uint16_t stride;           ///< bytes of one element, for a List
    std::span<const ContentField> fields;
};
constexpr uint16_t kFirstPart = 1000;
std::span<const ContentLayout> content_layouts();
/// The layout, else null.
const ContentLayout* find_content_layout(uint32_t id);

struct ContentFieldValue {
    enum class Kind : uint8_t { Head, Fact, Text, Link } kind = Kind::Fact;
    uint32_t place = 0;        ///< of the field, from the object's first byte
    std::string label;
    std::string value;         ///< Head, Text, Link: ""
    std::string note;
    bool proven = true;
    uint32_t text = 0;         ///< Text: its number
    uint32_t label_text = 0;   ///< the label is this text of the game; `label` until it is read
    cntc::Ref link;            ///< Link
};
struct ContentFieldValues {
    std::vector<ContentFieldValue> rows;
    /// {place, bytes} of everything the rows were read from, and of parts that are layout only.
    std::vector<std::pair<uint32_t, uint32_t>> known;
};
/// The object a pointer leads to, {null, null} when it is not at hand.
using ContentResolver = std::function<std::pair<const cntc::Pack*, const cntc::Object*>(const cntc::Ref&)>;

/// The known fields of @p o that have a value. A pointer or list that does not fit the
/// object is left out, so what is damaged or has moved shows as not understood.
ContentFieldValues read_content_fields(const cntc::Pack& p, const cntc::Object& o, const ContentResolver& there = {});

/// What the file at @p offset of an object of @p type is for ("Sound"), else null.
const char* content_file_field(uint32_t type, uint32_t offset);

/// "0.75 s", "2 min", "7 days"
std::string field_time_text(uint64_t ms);
/// "1.5", "240"
std::string field_decimal_text(double v);

} // namespace castlemist::cschema
