/// @file
/// @brief The game's transformations out of the content packs: what a character turns into, the
///        skills it gets, what it wears, and what starts it.
///
/// docs/research/gw2-transformations.md says where each field was found and how it was checked.
/// Reads no window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/format/content_text_names.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::transform {

/// The content type of a transformation.
inline constexpr uint32_t kType = 414;

/// What starts it.
enum class Kind : uint8_t {
    Item,        ///< a novelty, a tonic or another item
    Skill,
    Mount,       ///< a mount, a mount skin or gliding
    Creature,    ///< a creature that takes this form itself
    Story,       ///< a map, an event or the story; only the folder says so
    Unknown,
};
inline constexpr size_t kKinds = 6;
const char* kind_name(Kind kind);

/// Something that has an icon and a name.
struct Named {
    uint32_t type = 0;      ///< content type; 0: none
    uint32_t id = 0;        ///< the web API's id too, where it has the type
    uint32_t text = 0;      ///< the text number of its name; 0: none
    uint32_t icon = 0;      ///< file
    explicit operator bool() const { return type != 0; }
    bool operator==(const Named&) const = default;
};

/// A skill on its bar.
struct BarSkill {
    Named skill;
    uint8_t key = 0;        ///< 1 to 10 for the keys 1 to 0; 0: a place without a key of its own
    bool other = false;     ///< the key has more skills, and this is not the one shown first
};

/// What points at a transformation.
struct Cause {
    Kind kind = Kind::Unknown;
    Named what;
    Named item;             ///< a novelty's item
    std::string rule;       ///< the game's own settings: what they are for ("Gliding Transform")
    uint32_t skill = 0;     ///< the skill it goes through; 0: it names the transformation itself
};

struct WornItem {
    Named item;
    uint32_t skin = 0;
};

struct Transformation {
    uint32_t number = 0;               ///< its own, 0 and up
    cschema::ContentObjectId place;    ///< the object
    std::string folder;                ///< "Gw2.Common.Transformation.Quest"
    std::string given;                 ///< the name the object has in the files; "" when not known

    Named creature;                    ///< what the character turns into
    uint32_t body = 0;                 ///< its model file
    std::vector<uint8_t> look;         ///< a creature without a body model: its bytes (npc::character_looks)
    float size = 1;                    ///< how big it stands
    bool own_size = false;             ///< the size is the transformation's, not the creature's
    std::vector<WornItem> worn;        ///< armor the character wears instead of its own
    std::vector<BarSkill> skills;      ///< by key; those without a key last
    std::vector<Named> weapons;        ///< what it holds: main hand, off hand

    Named buff;                        ///< the skill that stands for it among the effects
    uint32_t buff_shared = 0;          ///< how many transformations have the same buff
    bool buff_common = false;          ///< much else names the buff: its name says nothing here
    bool camera = false, stats = false;   ///< it moves the camera; it changes the core stats

    std::vector<Cause> causes;         ///< proven: these name the transformation
    std::vector<Named> hints;          ///< skills that only name its buff
    uint8_t kinds = 0;                 ///< bits by Kind, of the causes
    uint8_t folder_kinds = 0;          ///< bits by Kind, of the words in its folder

    bool has(Kind kind) const { return ((kinds | folder_kinds) >> static_cast<int>(kind) & 1) != 0; }
    /// It can be shown in 3D: a creature, or armor on a body.
    bool has_model() const { return body || !look.empty() || !worn.empty(); }
    /// Nothing is known of it: no model, no skills but those to leave it, and nothing that starts it.
    bool empty() const;
};

struct Transformations {
    std::vector<Transformation> list;  ///< by number
    std::string error;                 ///< why the list is empty
    bool stopped = false;
};

/// Reads them all. @p read_pack is called on up to eight threads at once. @p progress gets the
/// number of packs done, on any of them; @p stop is asked before each pack. The name tables are
/// the shipped ones unless given (tests).
Transformations load_transformations(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                                     const std::function<bool()>& stop = {},
                                     std::string_view object_table = cschema::known_object_table(),
                                     std::string_view namespace_table = cschema::known_namespace_table());

/// The kinds that the words of a folder path tell of, as bits.
uint8_t kinds_of_folder(std::string_view folder);

/// What a list calls something.
struct Name {
    std::string text;        ///< "" when no name is open
    uint32_t locked = 0;     ///< the text that has the name, when the game has not given its key
    bool operator==(const Name&) const = default;
};
/// The name, "Locked (text 12)" or "No name".
std::string shown_name(const Name& name);

/// Every name the list needs, by content type and id.
class Names {
public:
    Name of(const Named& what) const;
    /// The transformation itself: its buff's name, its creature's, what starts it, or the name in
    /// the files. A name that many share ("Transformation", an unseen creature) comes last.
    Name of(const Transformation& t) const;
    /// The buff's name where it says something of this one, else "".
    std::string of_buff(const Transformation& t) const;
    size_t size() const { return names_.size(); }

private:
    friend Names read_names(const std::vector<Transformation>&, const cmap::TextSource&,
                            const std::function<std::string(uint32_t, uint32_t)>&, const std::function<bool()>&);
    std::vector<std::pair<uint64_t, Name>> names_;   ///< sorted by type and id
    std::vector<std::string> common_buffs_, common_creatures_;   ///< names of many, sorted
};

/// Reads them: first what the program knows already (@p known, by content type and id), then the
/// game's texts.
Names read_names(const std::vector<Transformation>& list, const cmap::TextSource& texts,
                 const std::function<std::string(uint32_t type, uint32_t id)>& known = {}, const std::function<bool()>& stop = {});

} // namespace castlemist::transform
