/// @file
/// @brief The notes about every map, in a file beside the index (`<index>.mapnotes.db`): what stood on a map before a
///        game update, which the game itself does not keep.
///
/// A note is bytes here (world/map_notes.h makes and reads them). A map gets a new one only when its file changed, so
/// what a map was like at a game version is its newest note that is not newer than that version. The file is ours
/// alone: when it is damaged or gone, only what changed on the maps cannot be told, and it fills again.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace castlemist::db {

/// @brief A map's file, as the archive has it.
struct MapFile {
    uint32_t map = 0;          ///< the lowest file id of it, which an update does not change; 0: the markers of all maps
    uint32_t base_id = 0;
    uint64_t offset = 0;
    uint32_t stored = 0, crc = 0, unpacked = 0;
    /// Whether @p o holds the same bytes, wherever it is. A file of one block has the same crc as every other one
    /// (asset_age.h, kOneBlockCrc): it has to be at the same place.
    bool same_bytes(const MapFile& o) const;
};

/// @brief The maps of the complete index at @p index_db, by id. Empty and @p error when it cannot be read or is not of
///        revision @p expected_revision (when that is not empty).
std::vector<MapFile> maps_of_index(const std::filesystem::path& index_db, const std::string& expected_revision, std::string& error);

/// @brief The fingerprints of its models (extract/model_similar.h) by base id, for @p take. An index from before them has none.
bool model_shapes_of_index(const std::filesystem::path& index_db, const std::string& expected_revision,
                           const std::function<void(uint32_t base_id, std::span<const uint8_t>)>& take, std::string& error);

class MapNoteStore {
public:
    /// Opens or makes it; a damaged one is thrown away first. nullptr and @p error when that fails.
    static std::unique_ptr<MapNoteStore> open(const std::filesystem::path& path, std::string& error);
    /// Only when it is there and whole, and never written to.
    static std::unique_ptr<MapNoteStore> open_to_read(const std::filesystem::path& path, std::string& error);
    static std::filesystem::path default_path(const std::filesystem::path& index_db_path);
    virtual ~MapNoteStore() = default;

    struct Version {
        std::string revision;   ///< the archive's (archive_identity.h)
        int64_t seen_utc = 0;
        bool complete = false;  ///< all of its maps are noted
    };
    /// Oldest first.
    virtual std::vector<Version> versions(std::string& error) const = 0;
    /// The file each map's newest note of reader @p reader or a later one was made from; a map that went is left out.
    virtual std::vector<MapFile> newest(int reader, std::string& error) const = 0;

    /// Starts on a version, or goes on with it. False and @p error on failure, as in the others.
    virtual bool begin(const std::string& revision, int64_t seen_utc, std::string& error) = 0;
    virtual bool add(const std::string& revision, const MapFile& file, int reader, const std::vector<uint8_t>& note, std::string& error) = 0;
    /// The map is not in the game any more.
    virtual bool gone(const std::string& revision, uint32_t map, std::string& error) = 0;
    /// All maps are done. Then, while the notes take more than @p most bytes, the oldest go; each map keeps its newest two.
    virtual bool finish(const std::string& revision, uint64_t most, std::string& error) = 0;

    /// The note of @p map at that version. None: the version is not known or not complete, it has no such map, or
    /// an earlier reader made the note.
    virtual std::optional<std::vector<uint8_t>> note(const std::string& revision, uint32_t map, int reader, std::string& error) const = 0;
    /// The file that note was made from, by any reader.
    virtual std::optional<MapFile> file(const std::string& revision, uint32_t map, std::string& error) const = 0;
    virtual uint64_t bytes() const = 0;   ///< of all notes
};

} // namespace castlemist::db
