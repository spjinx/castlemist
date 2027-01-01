/// @file
/// @brief The game's achievements out of the content packs: each with its steps, tiers and
///        rewards, the groups and categories they are in, titles, masteries and mastery points.
///
/// docs/research/gw2-achievements.md says where each field was found and how it was checked.
/// Reads no window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/collectibles.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::achieve {

/// No place in a list.
inline constexpr uint32_t kNone = 0xFFFFFFFF;

/// What an achievement gives or asks for.
struct Thing {
    enum class Kind : uint8_t { Item, Skin, Mini, Achievement, Area };
    Kind kind = Kind::Item;
    uint32_t id = 0;            ///< the web API's id too
    uint32_t name_text = 0;     ///< text numbers; 0: none. A mini's is that of its item
    uint32_t item = 0;          ///< a mini: the item that gives it
    uint32_t icon = 0;          ///< file
    /// The chat link: its own, a mini's item's; "" for none.
    std::string link() const;
};
const char* thing_word(Thing::Kind kind);
/// The content type of a kind's objects.
uint32_t content_type(Thing::Kind kind);

/// So many of a thing.
struct Gift {
    uint32_t thing = kNone;     ///< in Achievements::things
    uint32_t count = 0;
    explicit operator bool() const { return thing != kNone; }
};

struct Tier {
    uint32_t count = 0;         ///< what must be done to reach it
    uint32_t points = 0;
    Gift gift;                  ///< an item this tier alone gives
};

struct Step {
    uint32_t text = 0;              ///< a text number; 0: none
    std::vector<uint32_t> things;   ///< in Achievements::things; any one of them will do
};

struct Achievement {
    /// What the game counts.
    enum class Kind : uint8_t { Once, Steps, Count, Other };
    /// The bits of `flags` that are understood.
    enum Flag : uint32_t { PlayerVsPlayer = 1, Hidden = 2, InSummary = 4, OnTop = 8, NotNearlyDone = 16, ChecksAtLogin = 32 };

    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t name_text = 0;
    uint32_t about_text = 0;        ///< words around it
    uint32_t count_text = 0;        ///< the line that counts: "0/25 Games Played"
    uint32_t task_text = 0;         ///< what to do
    uint32_t locked_text = 0;       ///< what the game shows until it is unlocked
    uint32_t icon = 0;              ///< file; few have one of their own
    uint32_t flags = 0;
    int32_t order = 0;              ///< the higher, the nearer to the top of its category
    Kind kind = Kind::Once;
    uint32_t period = 0;            ///< as stored: 256 for good, 32 daily, 64 weekly
    bool repeats = false;
    uint32_t point_cap = 0;         ///< of one that repeats; 0: none
    uint32_t needed = 0;            ///< Steps: how many of them must be done
    uint32_t before = kNone;        ///< the achievement that must be done first
    std::vector<Tier> tiers;
    std::vector<Step> steps;
    Gift gift, daily_extra;         ///< daily_extra: from the game's daily bonus list
    uint32_t coins = 0;             ///< in copper
    uint32_t title = kNone;         ///< in Achievements::titles
    uint32_t point = kNone;         ///< in Achievements::points
    std::vector<uint32_t> categories;   ///< those it is in

    bool has(Flag f) const { return (flags & f) != 0; }
    bool daily() const { return period == 32; }
    bool weekly() const { return period == 64; }
    uint32_t points() const;        ///< of all its tiers
    uint32_t goal() const { return tiers.empty() ? 0 : tiers.back().count; }
    std::string link() const;
};

struct Category {
    /// How its achievements are stored: a plain list, days and pools they rotate through, or seasons.
    enum class Kind : uint8_t { List, Rotation, Seasons };
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t name_text = 0, about_text = 0, icon = 0, order = 0;
    Kind kind = Kind::List;
    uint32_t group = kNone;             ///< in Achievements::groups
    std::vector<uint32_t> members;      ///< each once, in the order the game lists them when none is done
};

struct Group {
    cschema::ContentObjectId place;
    uint32_t name_text = 0, about_text = 0, order = 0;
    uint32_t kind = 0;                  ///< as stored: 0 for those the web API has, 2 for "Historical"
    std::vector<uint32_t> categories;   ///< in the game's order
};

struct Title {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t name_text = 0;
    std::vector<uint32_t> givers;       ///< the achievements that give it
};

struct MasteryLevel {
    uint32_t points = 0, experience = 0;   ///< what this one costs after the one before
    uint32_t name_text = 0, about_text = 0, how_text = 0;
    uint32_t icon = 0;
};
struct Mastery {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t name_text = 0, need_text = 0;
    uint32_t order = 0, picture = 0;
    uint32_t region = kNone;            ///< in Achievements::regions
    std::vector<MasteryLevel> levels;
};
struct MasteryRegion {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t name_text = 0, order = 0, icon = 0;   ///< the icon is that of its mastery points
    std::vector<uint32_t> masteries, points;
};
/// One point to spend on masteries.
struct MasteryPoint {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t region = kNone;
    std::vector<uint32_t> givers;       ///< the achievements that give it
    bool on_map = false;                ///< it has a place in the world
    uint32_t map = 0;                   ///< that map's id; 0: not known
    uint32_t area_text = 0;             ///< the name of the area it is in
    std::array<float, 3> pos{};         ///< in the map's own space, up is -Z
};

struct Achievements {
    std::vector<Achievement> list;      ///< by id, as titles, masteries and points are
    std::vector<Category> categories;   ///< by group, then as the game orders them; those without a group last
    std::vector<Group> groups;          ///< in the game's order
    std::vector<Title> titles;
    std::vector<MasteryRegion> regions; ///< in the game's order
    std::vector<Mastery> masteries;
    std::vector<MasteryPoint> points;
    std::vector<Thing> things;
    std::string error;                  ///< why the list is empty
    bool stopped = false;
    /// The place of an achievement in the list; kNone for no such number.
    uint32_t find(uint32_t id) const;
    /// Its own icon, else that of the first category it is in; 0: none.
    uint32_t icon_of(const Achievement& a) const;
};

/// Reads them all. @p read_pack is called on up to eight threads at once. @p progress gets the
/// number of packs done, on any of them; @p stop is asked before each pack.
Achievements load_achievements(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                               const std::function<bool()>& stop = {});

using collect::Name;
using collect::shown_name;
/// The names of all of it, each in the order of its list. A point's is that of its area.
struct Names {
    std::vector<Name> list, categories, groups, titles, regions, masteries, points, things;
};
/// The name the program knows already (@p known, by content type and id), else the game's own text.
Names name_achievements(const Achievements& all, const cmap::TextSource& texts,
                        const std::function<std::string(uint32_t type, uint32_t id)>& known = {}, const std::function<bool()>& stop = {});

/// Puts numbers where the game fills in what is done and what is to do ("…"): nothing is done yet
/// and @p goal is what the last tier asks for. @p counts: the text is the line that counts.
std::string fill_goal(std::string text, uint32_t goal, bool counts);

} // namespace castlemist::achieve
