/// @file
/// @brief The browser shell's two list files as tables, below the Slint surface: the
///        map list (mMet) and the model collision manifest (cmaC).
/// @ingroup ui
///
/// Two parts:
///   - MapTable and CollisionTable: the rows of each file, searched and sorted. Pure,
///     tested headless (tests/test_ui_shell_tables.cpp). A table keeps every row and an
///     order over them, so a search or a sort moves no row and the list draws only the
///     rows on screen.
///   - The bridge: which of the two the classic pane holds, and its rows.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/format/collision_manifest.h"
#include "castlemist/format/map_metadata.h"
#include "castlemist/format/map_names.h"

namespace castlemist::ui::shell {

// ------------------------------------------------------------- the maps --

/// "Public" for a type with a known name, "Type 3" for one without.
std::string map_type_label(uint8_t type);

enum class MapColumn { Id, Name, Type, TypeName, File };

/// One map of the list, with what the content database says of it (map_names.h).
struct MapRow {
    uint32_t map_id = 0;
    uint8_t type = 0;
    std::string name;       ///< "Queensdale"; "" when the game has none
    std::string codename;   ///< "ValleyHill"
    uint32_t file_id = 0;   ///< its map file; 0 when not known
};

/// Why the row of @p m opens nothing: no map file is known for it, or the archive does not
/// have the file. @p files_known: the map names are read, so no file will come any more.
std::string map_row_tip(const MapRow& m, bool files_known);

struct MapTypeCount {
    int type = -1;          ///< the type number; -1: every map
    std::string label;      ///< "All"; "5 Public"; "Type 3"
    size_t count = 0;
};

class MapTable {
public:
    void set(const std::vector<castlemist::format::MapMetadataEntry>& maps);
    /// Gives the rows their names and files; show() again after it.
    void set_names(const castlemist::format::MapNames& names);
    /// The maps whose name, codename, id, file id or type name contains @p filter (case ignored) and whose type
    /// is @p type (below 0: any), sorted by @p column. Equal cells stay in id order.
    void show(const std::string& filter, int type, MapColumn column, bool descending);

    size_t total() const { return maps_.size(); }
    size_t size() const { return order_.size(); }
    /// Row @p row of what show() left.
    const MapRow& at(size_t row) const { return maps_[order_[row]]; }
    /// The row of map @p map_id, or -1 when it is not listed.
    int row_of(uint32_t map_id) const;
    /// "All" first, then every type the file uses, by number.
    const std::vector<MapTypeCount>& types() const { return types_; }
    /// "1,249 maps"; "104 of 1,249 maps".
    std::string summary() const;
    /// Maps with a name.
    size_t named() const { return named_; }

private:
    std::vector<MapRow> maps_;
    size_t named_ = 0;
    std::vector<uint32_t> order_;
    std::vector<MapTypeCount> types_;
};

// ------------------------------------------------- the collision manifest --

enum class CollisionColumn { Name, Path, Model, Type, Collision };

struct CollisionRow {
    std::string name;           ///< "Crab.amdl2": the path's last part
    std::string folder;         ///< "Creature\Animal\Crab\": the rest
    std::string model, collision;   ///< the file ids as text; "none" for a null one
    std::string type;           ///< what the model file is ("animated"); "" when not known
    uint32_t model_id = 0, collision_id = 0;
    uint32_t model_base = 0, collision_base = 0;   ///< the entry to open; 0: not in the archive
    size_t scales = 0;          ///< how many scale values the row carries
};

/// What the archive knows of a file id.
struct CollisionLookup {
    /// The base id @p file_id maps to, or 0; null: no file is in the archive.
    std::function<uint32_t(uint32_t file_id)> base_of;
    /// What the model file @p base is ("static", "animated", ...); null: not known.
    std::function<std::string(uint32_t base)> type_of;
};

class CollisionTable {
public:
    void set(const std::vector<castlemist::format::CollisionManifestEntry>& entries, const CollisionLookup& lookup);
    /// Looks the model types up again (the catalogue arrived after set()).
    void set_types(const std::function<std::string(uint32_t base)>& type_of);
    /// The rows whose path, type or either file id contains @p filter (case ignored),
    /// sorted by @p column. Equal cells stay in the file's order.
    void show(const std::string& filter, CollisionColumn column, bool descending);

    size_t total() const { return rows_.size(); }
    size_t size() const { return order_.size(); }
    const CollisionRow& at(size_t row) const { return rows_[order_[row]]; }
    /// "9,252 models with collision"; "12 of 9,252 models".
    std::string summary() const;
    /// Rows that name a model or collision file the archive does not have.
    size_t missing() const { return missing_; }
    /// Rows with scale values.
    size_t scaled() const { return scaled_; }

private:
    std::vector<CollisionRow> rows_;
    std::vector<std::string> search_;   ///< per row: the lower-case path
    std::vector<std::string> sort_name_;///< per row: the lower-case name
    std::vector<uint32_t> order_;
    size_t missing_ = 0, scaled_ = 0;
};

struct CollisionDoc {
    bool ok = false;
    std::string error;          ///< why it did not read, in plain words
    std::vector<castlemist::format::CollisionManifestEntry> entries;
    size_t dropped_paths = 0;   ///< rows whose path was not valid text (collision_manifest.h)
};
/// Reads a cmaC file with format's read_collision_manifest (the reader the command
/// line's collision-manifest uses). @p tpl null: the struct template is not loaded.
CollisionDoc read_collision_doc(const std::vector<uint8_t>& bytes, const nlohmann::json* tpl);

// ---------------------------------------------------------------- bridge --

/// Which table file the classic pane holds: 0 neither, 1 a map list (mMet), 2 a
/// collision manifest (cmaC).
int table_doc_kind();
/// The map list on show; `error` says so when the pane holds none.
castlemist::format::MapMetadata table_map_metadata();
/// The collision manifest on show, read with the loaded struct template.
CollisionDoc table_collision_doc();

} // namespace castlemist::ui::shell
