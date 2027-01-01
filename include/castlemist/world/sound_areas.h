/// @file
/// @brief The game's sound areas (content type 106): the shapes on a map that decide what is heard
///        where. A region gives the background sound of a place, a source is a sound with a shape
///        (a river, a waterfall, a crowd). docs/research/gw2-sound-areas.md says how each field was found.
///
/// All of it is plain data and pure functions; what a map plays with it is in world/map_sound_set.h.
/// @ingroup world
#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2model.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace castlemist::world {

/// The content object type of a sound area, and of the place it names.
inline constexpr uint32_t kSoundAreaType = 106, kLocationType = 257;

/// @brief The shape of a sound area, in map space (up is -Z).
struct SoundAreaShape {
    enum class Kind : uint8_t { Cylinder, Point, Prism, Sphere, Tube };
    Kind kind = Kind::Point;
    bool closed = false;            ///< Tube: its last point joins its first
    float pos[3] = {0, 0, 0};       ///< Cylinder, Point, Sphere
    float radius = 0, height = 0;   ///< Cylinder (both), Sphere (radius)
    float low = 0, high = 0;        ///< Prism: its two z values; low is the top
    std::vector<float> points;      ///< Prism: x, y of each corner; Tube: x, y, z, radius of each point
};

/// @brief One more sound script of a region, as loud as its outside script.
struct SoundAreaExtra { uint32_t script = 0; float volume = 1; };

/// @brief One sound area.
struct SoundArea {
    uint32_t dataId = 0;
    std::string name;               ///< "" = not known (the archive holds only a hash of it)
    bool region = false;            ///< a background sound; else a source
    bool underwater = false;        ///< heard with the ear under water too
    bool offAtStart = false;        ///< an event of the game turns it on
    bool switched = false;          ///< a state of the map can turn it on or off (map_states.h)
    float volume = 1;               ///< from the stored decibels
    uint32_t script = 0;            ///< a source's script; a region's outside script. 0 = none
    // ---- a region ----
    uint32_t inside = 0;            ///< the second script: it stays when the outside sound goes down indoors
    std::vector<SoundAreaExtra> extras;
    float indoors = 0;              ///< what is left of the outside sound indoors, when there is an inside script
    float fade = 0;                 ///< map units outside the shape until it is silent
    float tall = 1;                 ///< a height difference counts as this many times less
    int priority = 0;               ///< of two that cover, the higher one is served first
    bool covers = false;            ///< takes its share from the areas after it and from the map's own sound
    SoundAreaShape shape;
};

/// @brief A sound area as a content pack holds it: its scripts are places in the root pack's file
///        list plus one (0 = none), and its folder is a row of the root pack's folder list.
struct FoundSoundArea { uint32_t folder = 0; SoundArea area; };

/// @brief The sound areas of @p pack. One that does not read (a pointer or a count that leaves the pack, a
///        number that is none) is left out and counted in @p lost.
std::vector<FoundSoundArea> find_sound_areas(const castlemist::cntc::Pack& pack, size_t* lost = nullptr);

/// @brief The sound areas of every map, by the code of the map's folder.
struct SoundAreaTable {
    std::map<std::string, std::vector<SoundArea>> maps;   ///< each list by data id
    size_t lost = 0;                                      ///< areas that did not read
};

/// @brief Puts @p found under the folder of its map, with the file ids of @p files and the names that are known.
SoundAreaTable join_sound_areas(std::vector<FoundSoundArea> found, const std::vector<uint32_t>& files,
                                std::span<const castlemist::cschema::ContentNamespace> folders);

/// @brief The areas of the map file @p mapFile, or null. A map file can serve several maps (the open one and
///        those of a story); the open one is taken, the lowest map id first, else the one with the most areas.
const std::vector<SoundArea>* sound_areas_of(const SoundAreaTable& table, const castlemist::cntc::PackSet& packs, uint32_t mapFile);

// ---- where the ear is (pure) ----

/// @brief The point a source is heard from: @p ear itself inside its shape, else the shape's nearest point.
void nearest_of_source(const SoundAreaShape& shape, const float ear[3], float out[3]);

/// @brief How much of region @p a is heard at @p ear: 1 inside, down to 0 at SoundArea::fade outside it.
float sound_area_share(const SoundArea& a, const float ear[3]);

/// @brief The room @p p is in: the first of the map's area shapes that count as inside and hold it; -1 = outside.
int room_at(const std::vector<castlemist::model::Extractor::MapAreas::Area>& areas, const float p[3]);

/// @brief Whether @p ear is indoors: in one of the map's area shapes (the `area` chunk) that count as inside.
bool ear_indoors(const std::vector<castlemist::model::Extractor::MapAreas::Area>& areas, const float ear[3]);

/// @brief What the regions of a map come to at one place.
struct SoundAreaMix {
    struct Level { uint32_t area = 0; float outside = 0, inside = 0; };   ///< index into the areas; 0 .. 1 each
    std::vector<Level> levels;      ///< the regions that are heard
    float map = 1;                  ///< what is left for the map's own sound
    int in = -1;                    ///< the area the ear is in: the one heard most, -1 = none
};

/// @brief The game's rule: a region that covers gets its share of what the ones before it left over, the highest
///        priority first; the map's own sound gets the rest. One that does not cover is simply added. Indoors, the
///        first with an inside script turns every outside sound down.
SoundAreaMix mix_sound_areas(std::span<const SoundArea> areas, const float ear[3], bool indoors, bool underwater);

/// @brief A level on its way to another one, as the game does it: it takes about half a second, without a jump.
struct SoundGlide {
    float at = 0, speed = 0;
    void step(float seconds, float target);
};

} // namespace castlemist::world
