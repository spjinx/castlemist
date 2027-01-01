/// @file
/// @brief What comes and goes on a map: festivals, versions of a building, things and lamps that are on
///        or off. A map file holds all of it at once; the game shows one state
///        (docs/research/gw2-engine-map-drawing.md, chapters 1 and 2).
///
/// The `laye` chunk puts tags on props and lamp groups. An effect (content type 272) shows or hides what
/// has a tag, or plays a clip on it; a switch (type 273) is a list of effects of which one is on.
/// Nothing here knows a window or a renderer.
/// @ingroup world
#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/world_scene.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::world {

/// @brief A tag as a layer lists it: the first 16 bytes of its content object (type 160).
using MapTag = std::array<uint32_t, 4>;

// ---- the effects and switches of the game, for every map ----

/// @brief One thing an effect does.
struct MapAct {
    enum class Kind : uint8_t { Show, Hide, Clip, Blend };
    Kind kind = Kind::Show;
    MapTag tag{};
    uint64_t clip = 0;                      ///< Clip: the clip's token64
    bool operator==(const MapAct&) const = default;
};

/// @brief One effect (content type 272).
struct MapEffect {
    uint32_t id = 0;
    std::string code;
    bool keepsCollision = false;            ///< +0x48 bit 0: what it hides still stops you
    std::vector<MapAct> acts;               ///< in stored order
    std::vector<std::pair<uint32_t, bool>> sounds;   ///< sound areas (SoundArea::dataId) it turns on or off
};

/// @brief One switch (content type 273): exactly one of its effects is on.
struct MapSwitch {
    uint32_t id = 0;
    std::string code;
    std::vector<uint32_t> effects;          ///< places in MapStateTable::effects; UINT32_MAX = not found
};

/// @brief All of them.
struct MapStateTable {
    std::vector<MapEffect> effects;         ///< by id
    std::vector<MapSwitch> switches;        ///< by id
};

/// @brief What one content pack has of the table; its links count packs from the root pack.
struct MapStatePack {
    struct Link { uint32_t pack = 0, at = 0; bool other = false; };
    struct Effect { uint32_t at = 0; MapEffect effect; std::vector<Link> tags, soundTags; };   ///< one tag link per act / sound
    struct Switch { MapSwitch row; std::vector<Link> effects; };
    struct Area { uint32_t dataId = 0; std::vector<Link> tags; };
    std::map<uint32_t, MapTag> tags;        ///< by the place of their object
    std::vector<Effect> effects;
    std::vector<Switch> switches;
    std::vector<Area> areas;                ///< the sound areas that have a tag
};

/// @brief The effects, switches and tags of @p pack.
MapStatePack map_state_part(const castlemist::cntc::Pack& pack);

/// @brief Puts the parts together; @p parts in the order of the packs' file ids, the root pack first.
MapStateTable link_map_states(const std::vector<MapStatePack>& parts);

/// @brief The table of an archive. Reads and unpacks all content packs on @p threads threads the first time
///        and keeps the table for that archive; call it on a worker. Null when @p stop said so.
std::shared_ptr<const MapStateTable> read_map_states(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop = {});

// ---- the choices of one map ----

/// @brief One row of the list "What is on the map": things of which one state is on.
struct MapChoice {
    enum class Kind : uint8_t { Festival, Version, OnOff, Light, Clip };
    struct State {
        std::string name;                   ///< "On", "Version 2", "Half built"
        uint32_t effect = UINT32_MAX;       ///< place in MapStateTable::effects
    };
    Kind kind = Kind::Version;
    std::string code;                       ///< the switch's (or its first effect's) code: the key of a pick
    uint32_t id = 0;                        ///< the switch's number; 0 = effects without a switch
    std::string name;                       ///< "Halloween", "Building 2"
    std::string hint;                       ///< for the tooltip: the code, and "(likely)" where the name is only that
    std::vector<State> states;
    int start = 0;                          ///< the state of a normal day
    size_t props = 0, lamps = 0;            ///< how many it can touch
    std::vector<uint32_t> tags;             ///< places in MapChoices::tags
    std::vector<uint32_t> members;          ///< not empty: this row sets these rows together
};

/// @brief What a tag stands on.
struct MapTagged {
    MapTag tag{};
    std::vector<uint32_t> props;            ///< indices into WorldScene::props
    std::vector<uint32_t> lamps;            ///< indices into Environment::lights.groups
};

/// @brief All the choices of a map.
struct MapChoices {
    std::shared_ptr<const MapStateTable> table;
    std::vector<MapTagged> tags;
    std::vector<MapChoice> rows;            ///< festivals, versions, on / off, lamps, clips; each by its props
    std::vector<uint8_t> animated;          ///< per prop: one that can be given a clip
    bool empty() const { return rows.empty(); }
};

/// @brief The rows of @p scene: a map as load_world gives it.
MapChoices map_choices(const WorldScene& scene, std::shared_ptr<const MapStateTable> table);

/// @brief The festival a switch's code stands for, "" = none that is known.
std::string festival_name(const std::string& code);

/// @brief What is on the map now.
struct MapShown {
    std::vector<uint8_t> prop;              ///< per prop: it is there
    std::vector<uint8_t> solid;             ///< per prop: it stops you
    std::vector<uint64_t> clip;             ///< per prop: the clip it was told to play, 0 = its own
    std::vector<uint8_t> lamp;              ///< per lamp group: it is on
    std::map<uint32_t, bool> areas;         ///< the sound areas that were turned on or off
    std::vector<int> picked;                ///< per row: its state, -1 = none was picked (all of it is there)
    bool shows(size_t p) const { return p >= prop.size() || prop[p]; }
    bool stops(size_t p) const { return p >= solid.size() || solid[p]; }
    bool lit(size_t g) const { return g >= lamp.size() || lamp[g]; }
    uint64_t clip_of(size_t p) const { return p < clip.size() ? clip[p] : 0; }
    bool operator==(const MapShown&) const = default;
};

/// @brief All a map file holds, as if no state was ever set.
MapShown show_everything(const WorldScene& scene, const MapChoices& choices);

/// @brief A normal day: every row on its start state, set from the last row to the first.
MapShown show_normal_day(const WorldScene& scene, const MapChoices& choices);

/// @brief Sets row @p row to @p state, as the game does: only that state's own list, nothing is undone first.
void pick_state(const MapChoices& choices, size_t row, int state, MapShown& shown);

/// @brief Puts prop @p prop on the map if it is not there, by the first row and state that do; the rest of @p shown
///        stays as far as that row lets it. The row, -1 when nothing had to change or no row brings it.
int bring_prop(const MapChoices& choices, uint32_t prop, MapShown& shown);

/// @brief Reads a choice in words: "normal", "all", or names on top of a normal day, with commas between:
///        "halloween", "G2iza.sO5Pp=off", "building 1=2". A name is a row's name or code, a state its name or
///        its number from 1 (none: "on"). False with @p why when a word fits nothing.
bool shown_by_words(const WorldScene& scene, const MapChoices& choices, const std::string& words, MapShown& out, std::string& why);

/// @brief The words of @p shown that shown_by_words reads back.
std::string words_of(const MapChoices& choices, const MapShown& shown);

/// @brief Where the most things of row @p row stand together, and how far most of these reach from there. Of those
///        that are there now, or of all of them when none is. False without any.
bool choice_place(const WorldScene& scene, const MapChoices& choices, size_t row, const MapShown& shown, float middle[3], float& reach);

/// @brief By model of @p scene: the clips some state can tell its props to play. Who loads models keeps them.
std::map<uint32_t, std::vector<uint64_t>> state_clips(const WorldScene& scene, const MapChoices& choices);

// ---- on the scene ----

/// @brief Per collision instance of @p scene: 1 = its prop does not stop you now.
std::vector<uint8_t> open_collision(const WorldScene& scene, const MapShown& shown);

/// @brief Takes out of @p scene what is not there: props, their collision and decals, lamps. A prop that
///        stays gets the clip it was told to play. What is left keeps its order.
void keep_shown(WorldScene& scene, const MapShown& shown);

/// @brief For everything that takes a whole map (exports, pictures): keeps what @p words says
///        (shown_by_words). "all" reads nothing and leaves @p scene as it is. False with @p why when the
///        words fit nothing on this map.
bool keep_state(WorldScene& scene, Gw2Dat& dat, const std::string& words, std::string& why, unsigned threads = 8,
                const std::function<bool()>& stop = {});

} // namespace castlemist::world
