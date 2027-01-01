/// @file
/// @brief Everything the archive knows about one thing of the game, on one page: an item, a skin, a
///        skill, a creature, a quest, a map, a plain file.
/// @ingroup ui
///
/// Three steps, none of which needs a window:
///   - read_one_part() reads one part of what a page is made of (the recipes, the achievements, ...)
///     with the same readers the single windows use. A part never changes once it is read.
///   - make_one_page() puts a page together from the parts that are there. A section whose parts are
///     still on their way says so. It takes milliseconds, so the page is made again after each part.
///   - find_one_page() looks things up by name, number or chat link.
///
/// A row says no more than the files do. What is only likely has OneRow::guess set and shows with a "~";
/// what the game's server decides (drops, vendors, where a creature stands) is never made up.
#pragma once

#include "castlemist/character/favorites_store.h"
#include "castlemist/format/achievements.h"
#include "castlemist/format/chat_link_list.h"
#include "castlemist/format/collectibles.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/gadgets.h"
#include "castlemist/format/gem_store.h"
#include "castlemist/format/map_markers.h"
#include "castlemist/format/map_names.h"
#include "castlemist/format/more_skins.h"
#include "castlemist/format/recipes.h"
#include "castlemist/format/stories.h"
#include "castlemist/format/tooltip.h"
#include "castlemist/format/transformations.h"
#include "castlemist/npc/creature_book.h"
#include "castlemist/skillfx/skill_book.h"
#include "castlemist/ui/wiki_thing.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

// -------------------------------------------------------------- a thing --

/// Which thing a page is of: a favorite's kind and number (favorite_things.h), or one of these.
namespace page {
inline constexpr char kMap[] = "map";          ///< by the map's number
inline constexpr char kGadget[] = "object";    ///< something to use or break in the world, by its number
inline constexpr char kContent[] = "content";  ///< any other object: its content type << 32 | its number
} // namespace page

struct PageThing {
    std::string kind;
    int64_t id = 0;   ///< as a favorite's: favorite_id()
    explicit operator bool() const { return !kind.empty(); }
    bool operator==(const PageThing&) const = default;
};
/// The page of a favorite: things with one page and several kinds (an item, the shop's item, a raw
/// material) get the same. Nothing for a kind without a page (an armor set, a spoken line).
std::optional<PageThing> page_of(const character::FavoriteThing& thing);
/// The page of an object of the game's content; content types without a kind of their own get kContent.
PageThing page_of_content(uint32_t type, uint32_t id);
/// The content type and number of a page's object; {0, 0} with @p is false for a file.
struct PageObject {
    bool is = false;
    uint32_t type = 0, id = 0;
};
PageObject object_of(const PageThing& thing);
/// "Item", "Creature", "Object"; a content type's own word for kContent.
std::string page_word(const PageThing& thing);

// ------------------------------------------------------------ the parts --

/// The objects of the content packs and what points at what. Parts count as the object they are in.
class ObjectWeb {
public:
    static constexpr uint32_t kNone = cschema::ContentObjectStore::kNone;
    std::shared_ptr<const cschema::ContentObjectStore> store;
    cschema::GadgetTable gadgets;

    /// The number a page knows an object by: its own, and for the things of the world, which have none, the
    /// one the store counts them by.
    static std::optional<uint32_t> number(const cschema::ContentObjectStore& all, uint32_t object);
    /// The object with that type and number; kNone. With several, the first.
    uint32_t find(uint32_t type, uint32_t id) const;
    std::span<const uint32_t> names(uint32_t object) const;      ///< what it points at
    std::span<const uint32_t> named_by(uint32_t object) const;   ///< what points at it

    /// @p links: pairs from, to of top objects, in any order.
    void set_links(std::vector<std::pair<uint32_t, uint32_t>> links);
    void index();   ///< after `store` is set

private:
    std::vector<uint32_t> out_at_, out_, in_at_, in_;
    std::vector<std::pair<uint64_t, uint32_t>> by_id_;   ///< type << 32 | id -> object
};

/// What is read once for all pages. Each part stands alone; null until it is read.
enum class OnePart : uint8_t { Links, Packs, Recipes, Achievements, GemStore, Collectibles, MoreSkins, Stories, Forms, Markers, Web };
inline constexpr size_t kOneParts = 11;

struct OneFacts {
    std::shared_ptr<const chat::LinkList> links;
    std::shared_ptr<const recipes::Recipes> recipes;
    std::shared_ptr<const achieve::Achievements> achievements;
    std::shared_ptr<const gems::GemStore> gems;
    std::shared_ptr<const collect::Collectibles> collectibles;
    std::shared_ptr<const collect::MoreSkins> more;
    std::shared_ptr<const story::Stories> stories;
    std::shared_ptr<const transform::Transformations> forms;
    std::shared_ptr<const format::MapMarkers> markers;
    std::shared_ptr<const ObjectWeb> web;
    // Of OnePart::Packs:
    std::vector<std::shared_ptr<const cntc::Pack>> packs;
    std::shared_ptr<const skillfx::SkillBook> skills;
    std::shared_ptr<const npc::CreatureBook> creatures;
    std::shared_ptr<tooltip::Tooltips> tips;   ///< one thread at a time

    uint32_t read = 0;     ///< a bit for each OnePart that is done, also for one that failed
    std::vector<std::string> errors;
    bool has(OnePart p) const { return read >> static_cast<int>(p) & 1; }
    bool all() const { return read == (1u << kOneParts) - 1; }
};

/// The parts in the order @p thing needs them. Web comes after Packs, which it is made from.
std::vector<OnePart> part_order(const PageThing& thing);
/// How a part's text reads in the status line: "the recipes".
const char* part_word(OnePart part);

struct OneSource {
    cschema::ReadContentPack read_pack;   ///< asked on several threads at once
    cmap::TextSource texts;
    std::function<format::MapMarkers(const std::function<bool()>& stop)> markers;   ///< world::read_map_markers
};
/// Reads @p part into @p facts. False when @p stop said so. A part that does not read counts as read and
/// leaves its reason in facts.errors.
bool read_one_part(OnePart part, const OneSource& source, OneFacts& facts, const std::function<bool()>& stop = {});

// ------------------------------------------------------------- the page --

enum class FileSort : uint8_t { Gone, Picture, Model, Sound, Shader, Map, Other };
struct FileWord {
    FileSort sort = FileSort::Gone;
    std::string word;    ///< "Model", "Sound script"
};

struct OneRow {
    /// What the button at the row's end opens, and a click on a row without a page.
    enum class Opens : uint8_t { Nothing, Window, File, Map, Object };

    std::string label;                ///< "Icon", "Recipe"
    std::string text;                 ///< the name
    std::string note;                 ///< the rest: "5 of them", "Weaponsmith, rating 400"
    bool guess = false;               ///< likely, not proven
    uint32_t icon = 0;                ///< a picture file
    std::optional<uint32_t> color;    ///< a dye's, 0xRRGGBB
    PageThing page;                   ///< the page a click goes to
    Opens opens = Opens::Nothing;
    PageThing window;                 ///< Window: the thing that window picks
    uint32_t file = 0;                ///< File: the file; Map: the map's file
    std::optional<std::array<float, 3>> at;   ///< Map: the place
    cschema::ContentObjectId object;  ///< Object
};

struct OneSection {
    enum class Kind : uint8_t { About, Looks, Sounds, Skills, From, For, World, Files, Object };
    Kind kind = Kind::About;
    std::string title;
    std::string note;           ///< a sentence under the title; "" for none
    std::vector<OneRow> rows;
    size_t more = 0;            ///< rows left out
    bool waits = false;         ///< a part it needs is still read
};
inline constexpr size_t kSections = 9;
const char* section_title(OneSection::Kind kind);
const char* section_key(OneSection::Kind kind);   ///< for the command line: "looks"

struct OnePage {
    PageThing thing;
    bool there = false;         ///< the archive has it, or it is not known yet that it has not
    bool sure = false;          ///< all that could say so is read
    std::string name;           ///< "" when it has none that can be read
    bool locked = false;        ///< it has a name, and the game keeps it locked
    std::string title;          ///< the name, or "Item 123"
    std::string line;           ///< "Exotic greatsword, level 80"
    std::string number;         ///< "Item 46762"
    std::string link;           ///< the chat link; "" for none
    std::string home;           ///< the window that shows it: "Recipes"; "" for none
    WikiThing wiki;
    std::optional<character::FavoriteThing> star;
    uint32_t picture = 0;       ///< the file of its large picture; 0: none
    uint32_t model = 0;         ///< the file of its model
    uint32_t map = 0;           ///< the file of its map
    std::optional<collect::Collectible> made;   ///< without a model file: what is dressed, an outfit or a character
    std::vector<OneSection> sections;   ///< those with something in them, or that wait
    std::vector<std::string> notes;     ///< said once at the end: what the server decides

    const OneSection* section(OneSection::Kind kind) const;
    bool waits() const;
};

/// What a page needs beside the parts. Every function may be asked on a worker.
struct OneAsk {
    std::function<std::string(uint32_t type, uint32_t id)> name;     ///< "" for none
    std::function<cmap::GameText(uint32_t text)> text;
    std::function<FileWord(uint32_t file)> file;
    std::function<std::string(uint32_t file)> file_name;             ///< "" for none; "~..." for a guess
    std::function<std::optional<uint32_t>(uint32_t dye)> dye;        ///< 0xRRGGBB
    /// The maps that place a model, most often first: the map's file and how many times. @p all gets how many there are.
    std::function<std::vector<std::pair<uint32_t, uint32_t>>(uint32_t file, size_t& all)> placed;
    std::function<std::vector<uint32_t>(uint32_t file)> names_files;  ///< the files a file names
    const format::MapNames* maps = nullptr;
    bool content_map = false;   ///< the content map (content_map.h) may be asked
};

OnePage make_one_page(const PageThing& thing, const OneFacts& facts, const OneAsk& ask);

/// The page as plain lines, for Copy and the tests.
std::string one_page_text(const OnePage& page);

/// Answers OneAsk out of an open archive, its index and the content map. What one file or text gave is kept.
/// One thread at a time.
class OneArchive {
public:
    /// @p known: names from elsewhere, asked before the game's own; any thread. @p maps may be null.
    OneArchive(cmap::TextSource texts, std::function<std::string(uint32_t type, uint32_t id)> known, std::shared_ptr<const format::MapNames> maps);
    ~OneArchive();
    /// Good while this and @p dat are. @p content_map: the caller holds it.
    OneAsk ask(Gw2Dat& dat, bool content_map);
    /// The archive has the file.
    static bool has_file(Gw2Dat& dat, uint32_t file);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ----------------------------------------------------------- the search --

struct OneFound {
    PageThing thing;
    std::string name;   ///< "" for a number that nothing names
    std::string note;   ///< "Item 46762"
};
/// What was typed names: a chat link's thing, every kind with that number, or the names that have all
/// words, whole names and beginnings first. At most @p most.
/// @p known: names from elsewhere (the web API) come through @p name for numbers only.
std::vector<OneFound> find_one_page(const std::string& typed, const cmap::ContentTextNames& names, const format::MapNames* maps,
                                    const std::function<bool(uint32_t file)>& is_file, const std::function<std::string(uint32_t type, uint32_t id)>& name = {},
                                    size_t most = 60);

} // namespace castlemist::ui::shell
