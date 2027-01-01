/// @file
/// @brief The game's collectibles out of the content packs: mount skins, minis, novelties,
///        gliders and outfits, each with its icon, its models, its default dyes and the item
///        that gives it.
///
/// docs/research/gw2-collectibles.md says where each field was found and how it was checked.
/// Reads no window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::collect {

enum class Kind : uint8_t { Mount, Mini, Novelty, Glider, Outfit };
inline constexpr size_t kKinds = 5;
/// The content type of a kind's objects.
uint32_t content_type(Kind kind);
/// "Mount skins", "Minis", ...
const char* kind_name(Kind kind);
/// "Mount skin", "Mini", ...
const char* kind_word(Kind kind);

/// The mounts players know, in the order the game brought them out. Chair: something to sit on, which
/// the game makes as a mount that cannot move. Other: every other one.
enum class Mount : uint8_t { Raptor, Springer, Skimmer, Jackal, Griffon, RollerBeetle, Skyscale, Warclaw, SiegeTurtle, Skiff, Chair, Other };
inline constexpr size_t kMounts = 12;
const char* mount_name(Mount mount);

/// A novelty's slot, as the game stores it.
enum class Slot : uint8_t { Chair, Music, HeldItem, Miscellaneous, Tonic };
inline constexpr size_t kSlots = 5;
const char* slot_name(Slot slot);

/// Why there is no model file.
enum class NoModel : uint8_t {
    HasOne,
    NotNamed,       ///< the object names no model
    Dressed,        ///< a mini of a character without a body of its own; it is dressed from its look
    NoEffect,       ///< a novelty or glider without an effect
    EmptyEffect,    ///< its effects have no model
    Worn,           ///< an outfit: it is worn by a character
};
const char* no_model_text(NoModel why);

struct Dye {
    uint32_t color = 0;     ///< a dye id; 0: none
    uint32_t material = 0;  ///< index into ripper::kDyeMaterials
    bool operator==(const Dye&) const = default;
};

struct Collectible {
    Kind kind = Kind::Mount;
    uint8_t group = 0;                 ///< a Mount or a Slot; 0 for the other kinds
    uint32_t id = 0;                   ///< the web API's id too
    cschema::ContentObjectId place;    ///< the object
    uint32_t name_text = 0;            ///< text numbers; 0: none
    uint32_t about_text = 0;
    uint32_t item = 0;                 ///< the item that gives it; 0: none
    uint32_t item_text = 0;            ///< that item's name
    uint32_t creature = 0;             ///< a mini's character
    uint32_t creature_text = 0;
    uint32_t icon = 0;                 ///< file
    uint32_t sound = 0;                ///< a mount skin's own sound script; 0: none
    std::vector<uint32_t> models;      ///< files, the main one first
    NoModel no_model = NoModel::HasOne;
    std::array<Dye, 4> dyes{};         ///< what it wears by itself
    std::vector<uint8_t> look;         ///< Dressed: the character's bytes (npc::character_looks)
    std::vector<uint32_t> skins;       ///< an outfit's

    uint32_t model() const { return models.empty() ? 0 : models.front(); }
    /// It can be shown in 3D, from a model file or dressed.
    bool has_model() const { return !models.empty() || no_model == NoModel::Dressed || no_model == NoModel::Worn; }
    /// The chat link: an outfit's own, else that of the item that gives it; "" for none.
    std::string link() const;
    Mount mount() const { return static_cast<Mount>(group); }
    Slot slot() const { return static_cast<Slot>(group); }
};

struct Collectibles {
    std::vector<Collectible> list;     ///< by kind, then by id
    std::string error;                 ///< why the list is empty
    bool stopped = false;
};

/// Reads them all. @p read_pack is called on up to eight threads at once. @p progress gets the
/// number of packs done, on any of them; @p stop is asked before each pack.
Collectibles load_collectibles(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                               const std::function<bool()>& stop = {});

/// What a list calls a collectible.
struct Name {
    enum class From : uint8_t { None, Known, Own, Item, Creature };
    std::string text;        ///< "" when no name is open
    From from = From::None;
    uint32_t locked = 0;     ///< the text that has the name, when the game has not given its key
    bool operator==(const Name&) const = default;
};
/// The name, "Locked (text 12)" or "No name".
std::string shown_name(const Name& name);

/// A name for each, in the list's order: the one the program knows already (@p known, by content
/// type and id), else its own text, its item's, or its character's.
std::vector<Name> name_collectibles(const std::vector<Collectible>& list, const cmap::TextSource& texts,
                                    const std::function<std::string(uint32_t type, uint32_t id)>& known = {},
                                    const std::function<bool()>& stop = {});

/// The web API's list a kind is in: "minis". Mount skins are in two: skiffs have their own.
std::vector<const char*> public_lists(Kind kind);

} // namespace castlemist::collect
