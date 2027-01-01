/// @file
/// @brief What stands on a map, in few words: the state two versions of a map are compared by (map_changes.h).
///
/// It is read from the map's own file and packs into a small note, so that the state of a map outlives the
/// file: the game keeps no old files. Of the props only the model, the place, the turn and the size are
/// kept, of the ground its height in squares, of the rest its numbers. Everything is in map space, up = -Z.
/// @ingroup world
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

struct Gw2Dat;

namespace castlemist::format { struct MapMarkers; }

namespace castlemist::world {

struct NotedProp {
    static constexpr uint32_t kNoNumber = UINT32_MAX;
    uint32_t file_id = 0;                ///< the lowest id of its model's file, which an update does not change
    std::array<float, 3> pos{};
    std::array<float, 3> turn{};         ///< radians, as stored
    float size = 1;
    float reach = 0;                     ///< how far it goes from its place, about; 0: not known
    uint32_t shape = 0;                  ///< a number for the shape of its model; 0: not known
    uint32_t prop = kNoNumber;           ///< its place in the map's prop list; a packed note does not have it
};

/// The mean height of the ground, in squares: row 0 is north, column 0 west.
struct NotedGround {
    static constexpr float kNone = 1e9f; ///< no ground there
    int nx = 0, ny = 0;
    float side = 0;                      ///< of a square
    float west = 0, north = 0;           ///< the corner of the first square
    std::vector<float> z;                ///< nx * ny
    bool empty() const { return z.empty(); }
    float at(int x, int y) const { return x < 0 || y < 0 || x >= nx || y >= ny ? kNone : z[static_cast<size_t>(y) * static_cast<size_t>(nx) + static_cast<size_t>(x)]; }
};

/// A thing that is known by its numbers alone: a zone, a field of plants, a piece of water.
struct NotedPart {
    enum class Kind : uint8_t { Area, Plants, Sea, Lake, River, Pool, DryRoom };
    Kind kind = Kind::Area;
    uint64_t key = 0;                    ///< which one it is, the same before and after
    uint64_t shape = 0;                  ///< another number when anything of it is another
    std::array<float, 3> pos{};          ///< its middle; the sea: only the height counts
    float reach = 0;
    std::string name;
};
/// "Zone", "Plants", "Sea", ...
const char* noted_part_name(NotedPart::Kind k);

/// A marker of the world map (format/map_markers.h).
struct NotedMarker {
    uint8_t kind = 0;                    ///< format::MarkerKind
    uint32_t id = 0;                     ///< 0: it has none
    uint32_t name_text = 0;
    std::array<float, 3> pos{};
    uint64_t shape = 0;                  ///< of its outline
    std::string name;
};

struct MapNote {
    std::vector<NotedProp> props;        ///< a packed note has them in another order
    NotedGround ground;
    std::vector<NotedPart> parts;
    std::vector<NotedMarker> markers;
    bool markers_known = false;          ///< they are not in the map's file: note_markers() adds them
};

/// The squares along a side of a ground chunk that a note keeps, and the most there can be.
inline constexpr int kNoteSquares = 8;
inline constexpr int kFineSquares = 16;

/// What a note knows about a model.
struct NotedModel {
    uint32_t file_id = 0;                ///< the id it goes by (lowest_file_id)
    float reach = 0;                     ///< half of its longest line, at size 1; 0: not known
    uint32_t shape = 0;
};

/// @brief The lowest id of the file @p file_id leads to; @p file_id itself when the archive has no such file.
uint32_t lowest_file_id(Gw2Dat& dat, uint32_t file_id);

/// @brief The state of the map in @p bytes, a map file unpacked. @p model: about the model with that
///        file id. Throws std::runtime_error when it is not a map.
MapNote read_map_note(const std::vector<uint8_t>& bytes, const nlohmann::json& struct_template,
                      const std::function<NotedModel(uint32_t)>& model, int squares = kNoteSquares);

/// @brief Adds what the world map marks on map file @p map_file.
void note_markers(MapNote& note, const castlemist::format::MapMarkers& markers, uint32_t map_file);

/// @brief The note as bytes, rounded: places to an inch, turns to a third of a degree, sizes to a hundredth.
std::vector<uint8_t> pack_note(const MapNote& note);
/// @brief None when @p bytes are damaged or another version's.
std::optional<MapNote> unpack_note(std::span<const uint8_t> bytes);
/// Another number when notes of before cannot be read or compared any more.
inline constexpr int kNoteVersion = 1;

/// The markers of all maps in one: they come from the game's content, not from map files.
std::vector<uint8_t> pack_marker_notes(const std::vector<std::pair<uint32_t, std::vector<NotedMarker>>>& by_map_file);
std::optional<std::vector<std::pair<uint32_t, std::vector<NotedMarker>>>> unpack_marker_notes(std::span<const uint8_t> bytes);
/// The same from the markers read just now, by map file.
std::vector<std::pair<uint32_t, std::vector<NotedMarker>>> marker_notes(const castlemist::format::MapMarkers& markers);

} // namespace castlemist::world
