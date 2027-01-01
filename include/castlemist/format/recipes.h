/// @file
/// @brief The game's crafting recipes out of the content packs: what each makes, from what, who
///        can make it and how it is learned; the tree under a recipe, and all it takes in raw
///        materials.
///
/// docs/research/gw2-recipes.md says where each field was found and how it was checked.
/// Reads no window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/collectibles.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::recipes {

/// What a recipe makes or takes.
enum class Kind : uint8_t { Item, Currency, GuildUpgrade, Decoration };
uint32_t content_type(Kind kind);
/// "Item", "Currency", "Guild upgrade", "Decoration".
const char* kind_word(Kind kind);

/// One such thing: its kind and its number, the web API's too.
struct Key {
    Kind kind = Kind::Item;
    uint32_t id = 0;
    auto operator<=>(const Key&) const = default;
};
struct Amount {
    Key what;
    uint64_t count = 0;
    bool operator==(const Amount&) const = default;
};

/// What the lists show of a thing.
struct Thing {
    Key key;
    cschema::ContentObjectId place;
    uint32_t text = 0, about = 0;   ///< text numbers of its name and its description; 0: none
    uint32_t icon = 0;              ///< file; an item without one has that of its skin
    uint8_t type = 0xff;            ///< an item's cschema::ItemType, rarity and level
    uint8_t rarity = 0xff;
    uint8_t level = 0;
};

inline constexpr size_t kCrafts = 10;
/// "Armorsmith" ... "Homesteader", in the order of the bits of Recipe::crafts.
std::string craft_name(size_t craft);

struct Recipe {
    uint32_t id = 0;                 ///< the web API's id too
    cschema::ContentObjectId place;
    uint16_t crafts = 0;             ///< bit i: craft i can make it; 0: the data names none
    bool by_itself = false;          ///< learned without a sheet and without trying
    bool from_item = false;          ///< learned from an item: one of the sheets
    uint8_t expansion = 0;           ///< needs this one: expansion_name(); 0: none
    uint32_t sort = 0;               ///< the crafting station's own group: sort_name()
    Amount makes;                    ///< a decoration's recipe makes the decoration, not the item that stands in for it
    uint32_t item = 0;               ///< the item it names, also when it makes a decoration
    uint32_t upgrade = 0;            ///< the guild upgrade it gives too; 0: none
    uint32_t rating = 0;
    uint32_t ms = 0;                 ///< how long it takes to make
    uint32_t text = 0;               ///< a name of its own ("Boltcaster (Level 37)"); 0: none
    uint32_t progress = 0;           ///< a step in the game that has to be done first; 0: none
    std::vector<Amount> parts;       ///< items and currencies, then guild upgrades
    std::vector<uint32_t> sheets;    ///< the items that teach it, by id

    std::string link() const;
};
/// "Weaponsmith, Huntsman"; "No craft named".
std::string crafts_text(const Recipe& recipe);
/// "Learned by itself", "Learned from an item: Recipe: Iron Axe", "Found by trying things out".
/// @p name gives the name of a thing.
std::string learned_text(const Recipe& recipe, const std::function<std::string(Key)>& name);
/// What else it asks for: "Needs Path of Fire"; "" for nothing.
std::string needs_text(const Recipe& recipe);
/// "Path of Fire"; "" for 0, "expansion 9" for one not known here.
std::string expansion_name(uint32_t expansion);
/// "Refinement", "Greatsword"; "" for a group without a public name.
const char* sort_name(uint32_t sort);

/// All of them. Never changes once read, so any thread may use it.
class Recipes {
public:
    std::string error;               ///< why there are none
    bool stopped = false;

    const std::vector<Recipe>& list() const { return list_; }     ///< by id
    const std::vector<Thing>& things() const { return things_; }  ///< by key: everything the recipes name
    int find(uint32_t recipe) const;                              ///< its place in list(); -1: none
    const Thing* thing(Key key) const;                            ///< nullptr: the data has no such object
    /// The recipes (places in list()) that make it, and those it goes into.
    std::vector<uint32_t> making(Key key) const;
    std::vector<uint32_t> using_it(Key key) const;
    bool is_made(Key key) const;

private:
    friend struct RecipesBuilder;
    using Pairs = std::vector<std::pair<Key, uint32_t>>;
    std::vector<Recipe> list_;
    std::vector<Thing> things_;
    Pairs making_, using_;
};

/// Reads them all. @p read_pack is called on up to eight threads at once. @p progress gets the
/// number of packs done, on any of them; @p stop is asked before each pack.
Recipes load_recipes(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                     const std::function<bool()>& stop = {});

/// A name for each thing, in the order of things(): the one the program knows already (@p known, by
/// content type and id), else its own text.
std::vector<collect::Name> name_things(const std::vector<Thing>& things, const cmap::TextSource& texts,
                                       const std::function<std::string(uint32_t type, uint32_t id)>& known = {},
                                       const std::function<bool()>& stop = {});

/// Which recipe makes a thing that has several: its place in making().
using Choices = std::map<Key, uint32_t>;
/// The recipe that a tree makes @p key with: the one chosen, else the first that names what goes
/// in. -1: none does, so it is a raw material.
int recipe_for(const Recipes& recipes, Key key, const Choices& choices);

/// The tree under a recipe, for a list with rows that open.
class Tree {
public:
    static constexpr size_t kMostRows = 5000;   ///< open_all() stops there

    struct Row {
        Amount what;                 ///< how many are needed for this place in the tree
        int depth = 0;               ///< 0: what the recipe makes
        int recipe = -1;             ///< the one it is made with; -1: none
        uint32_t choices = 0;        ///< how many recipes make it
        uint32_t choice = 0;
        bool open = false;
        bool circle = false;         ///< it stands above itself: it is not opened again
        bool can_open() const { return depth > 0 && recipe >= 0 && !circle; }
    };

    Tree() = default;
    /// @p recipe: a place in list(). What it needs is open, and nothing below that.
    Tree(const Recipes& recipes, uint32_t recipe, const Choices& choices = {});

    const std::vector<Row>& rows() const { return rows_; }
    void toggle(size_t row);
    /// False when there are more than kMostRows: the rest stays closed.
    bool open_all();
    void close_all();

private:
    void insert(size_t row);
    void remove(size_t row);
    const Recipes* recipes_ = nullptr;
    Choices choices_;
    std::vector<Row> rows_;
};

/// All that a recipe takes, down to what no recipe makes.
struct RawMaterials {
    std::vector<Amount> list;        ///< by key
    uint64_t steps = 0;              ///< how often something is crafted, the recipe itself too
    uint64_t ms = 0;                 ///< and how long that takes
    bool circle = false;             ///< something needs itself: it is counted as raw there
};
/// What one step makes too much is used by the next, so this can be less than the tree's leaves.
RawMaterials raw_materials(const Recipes& recipes, uint32_t recipe, const Choices& choices = {});

} // namespace castlemist::recipes
