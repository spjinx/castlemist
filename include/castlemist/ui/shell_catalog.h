/// @file
/// @brief The browser shell's catalogue of the archive: one row per entry, its
///        category in the tree, Castlemist's type label and its size, plus the pure
///        sort and filter over all rows.
/// @ingroup ui
///
/// The tree groups entries the way the owner's reference browser does (phase 4,
/// package A): Textures by format then size, Texts by language and kind, Models split
/// into Animation and Meshes, Sounds by codec, and so on. An entry's Kind is decided
/// from the index alone: its type, container and magic, whether it has a GEOM chunk,
/// and the facts the index builder records (castlemist::db entry_facts, clue revision
/// 4, refined for models in revision 5). Older indexes still get the tree. Entries that need
/// a fact stay in their parent category until the index is updated.
///
/// The catalogue is built once per index (or archive, without one) on a worker
/// and never changes afterwards: sorting and filtering produce new row vectors,
/// so any thread may read it. build_catalog() is pure and tested headless;
/// load_catalog_from_index() feeds it from the open index (castlemist::db).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/db/entry_kind.h"
#include "castlemist/db/index_db.h"

namespace castlemist::ui::shell {

// The taxonomy lives in castlemist::db (entry_kind.h), where the command-line tools
// reach it too; the shell uses it under its own names.
using db::Tone;
using db::kOther;
using db::kModels;
using db::kTextures;
using db::kAudio;
using db::kMaps;
using db::kCinematics;
using db::kText;
using db::kMaterials;
using db::kShaders;
using db::Kind;
using db::CatalogInput;
using db::classify;
using db::is_mesh_kind;
using db::is_packed_sound;
using db::is_strings;
using db::is_text;
using db::kind_def;
using db::kind_label;
using db::kind_note;
using db::kind_path;
using db::type_label;

/// The names of the category icons (src/shell/ui/icons/<name>.svg), in the order
/// src/shell/ui/category_icons.slint lists them. The last one marks a picture size.
std::vector<const char*> category_icons();
/// The icon of the category at @p path ("Models / Animation"); the size icon for a
/// path the taxonomy does not have (a texture size's node).
uint8_t category_icon(const std::string& path);

/// A branch that is not filed by what the files are.
enum class NodeSpecial : uint8_t {
    None,
    Materials,    ///< the materials on models (ui/shell_material_list.h)
    GameShaders,  ///< the shaders in the game program, which have a window of their own
    Favorites,    ///< the files the user starred (ui/shell_favorites.h): the shell lists and counts them
};

/// One node of the category tree, in display order: a node is followed by its children.
/// Node 0 is "All entries".
struct Node {
    std::string label;
    int depth = 0;                 ///< 0 for All and the top categories
    int parent = -1;               ///< -1 at depth 0
    uint8_t tone = kOther;
    uint8_t icon = 0;              ///< its place in category_icons()
    bool has_children = false;
    std::vector<uint16_t> leaves;  ///< every leaf id under this node, its own included
    size_t count = 0;              ///< rows under this node; a special one's own, 0 when not known
    NodeSpecial special = NodeSpecial::None;
};

/// A name as the Name column shows it.
struct Name {
    std::string text;   ///< empty = no name
    bool guess = false; ///< a guess (drawn muted, "~")
    std::string path;   ///< the developer asset path it came from, when it did; a folder's whole name
    bool folder = false; ///< only a content folder: sorted last, and found by the classic name search alone
    bool operator==(const Name&) const = default;
};

/// An immutable index of the catalogue's sorted, distinct base ids. Most archives
/// number them from 1 without gaps. Sparse ids need no space for the holes.
class CatalogRows {
public:
    using Entry = std::pair<uint32_t, uint32_t>;
    using Iterator = std::vector<Entry>::const_iterator;
    void build(const std::vector<uint32_t>& bases);
    Iterator find(uint32_t base) const;
    Iterator end() const { return rows_.end(); }
    uint32_t at(uint32_t base) const;

private:
    std::vector<Entry> rows_;
};

struct Catalog {
    // Per row (row = position in base-id order).
    std::vector<uint32_t> base_id;
    std::vector<uint8_t> kind;    ///< Kind
    std::vector<uint16_t> leaf;   ///< category leaf id: the row's kind, and its size where the tree splits by size
    std::vector<uint16_t> label;  ///< index into labels
    std::vector<uint64_t> size;   ///< decompressed size

    std::vector<std::string> labels;     ///< type labels (db/type_names.cpp)
    std::vector<uint16_t> label_rank;    ///< label -> alphabetical rank
    std::vector<uint16_t> leaf_node;     ///< leaf id -> the node its rows are filed under
    std::vector<uint8_t> leaf_tone;      ///< leaf id -> tone
    std::vector<Node> nodes;
    CatalogRows row_of_base;  ///< base id -> row
    bool indexed = false;                ///< built from an index (false: the archive alone)

    /// Asset paths from the collision manifest (row -> name).
    std::unordered_map<uint32_t, Name> asset_names;

    /// Which models name which file as their skeleton: (the rig's file id, row), sorted.
    /// From the index's model links; empty without them.
    std::vector<std::pair<uint32_t, uint32_t>> rig_rows;

    size_t rows() const { return base_id.size(); }
    Kind kind_of_row(uint32_t row) const { return static_cast<Kind>(kind[row]); }
    /// The tree path of @p row, "Models / Meshes / Only materials".
    std::string path_of_row(uint32_t row) const;
    /// The tree path of node @p node, "Textures / DDS / 512x512".
    std::string path_of_node(int node) const;
    /// The node a kind's rows are filed under (a size's node is below it); 0 when the
    /// catalogue has no row of that kind.
    int node_of_kind(Kind k) const;
    /// The first row of kind @p k, in base-id order; rows() when there is none.
    uint32_t first_row_of_kind(Kind k) const;
};

/// @brief The base ids of the entries that name one of the files @p rig_files as their skeleton,
///        without @p except: models with geometry first, then the files with only animations,
///        each in base-id order.
std::vector<uint32_t> models_of_rig(const Catalog& c, const std::vector<uint32_t>& rig_files, uint32_t except);


/// The first list, from the archive alone. No index columns or facts to read. @p favorites: as build_catalog().
std::shared_ptr<const Catalog> plain_catalog(std::vector<uint32_t> bases, bool favorites = false);

/// Builds a catalogue from @p rows (any order; sorted by base id here) and the
/// asset paths @p asset_paths (base id -> developer path; the leaf is the name).
/// With @p indexed false every row lands in "All entries" only. @p materials: how many
/// materials the index has, below 0 when it cannot say. With @p favorites the tree has a
/// branch for the starred files, below "All entries"; it holds no rows of its own.
std::shared_ptr<const Catalog> build_catalog(std::vector<CatalogInput> rows,
                                             const std::unordered_map<uint32_t, std::string>& asset_paths,
                                             bool indexed, int clue_revision = db::kModelAnimationClueRevision,
                                             int64_t materials = -1, bool favorites = false);

/// Where a catalogue came from, kept beside it until the window publishes it.
struct CatalogSource {
    uint64_t archive = 0;             ///< shell::archive_generation() its rows were read for
    bool indexed = false;             ///< read from an index: the two below apply
    db::ConnectionState connection;   ///< that index's connection, sampled before the read
    db::ChangeToken token;            ///< its change token then (current)
};

/// Whether a catalogue from @p source may be published, given the archive generation,
/// the index connection and its change token as they are now: the same archive and, for
/// one read from an index, the same connection with a token that is current on both
/// sides and unchanged. Two equal tokens that are not current do not pass.
bool catalog_source_holds(const CatalogSource& source, uint64_t archive_now, const db::ConnectionState& connection_now,
                          const db::ChangeToken& token_now);
/// catalog_source_holds() against the open index, sampled here (any thread).
bool catalog_source_current(const CatalogSource& source, uint64_t archive_now);

/// The index changed (another connection, or a commit to it) while a catalogue was read
/// from it: the catalogue is not built, and a new read may succeed.
struct IndexChangedWhileRead : std::runtime_error {
    IndexChangedWhileRead() : std::runtime_error("the index changed while it was read") {}
};

/// Reads the open index (castlemist::db, thread-safe) into a catalogue. @p step is
/// told each stage by name and fraction, from the calling thread. Throws
/// IndexChangedWhileRead when the connection or its change token moved between the
/// first read and the built tree; @p source (optional) gets the connection and token
/// the catalogue was read from (its archive is the caller's to set). @p favorites: as build_catalog().
std::shared_ptr<const Catalog> load_catalog_from_index(const std::function<void(const char*, float)>& step,
                                                       CatalogSource* source = nullptr, bool favorites = false);

/// Sort columns, as the list's headers number them.
enum class SortColumn : int { Name = 0, BaseId = 1, Type = 2, Size = 3 };

/// All rows in the order of @p col. One key per row, computed once (UI2 F1).
/// @p names: row -> name, read only for SortColumn::Name.
std::vector<uint32_t> sort_rows(const Catalog& c, SortColumn col, bool ascending,
                                const std::unordered_map<uint32_t, Name>& names);

/// What the list shows, in @p order: rows whose leaf is under @p node, that are in
/// @p allowed (sorted base ids; empty = no restriction), and that match @p query:
///  - digits: a base id starting with them, or the base id @p file_id_base the
///    archive maps them to as a file id;
///  - text: a case-insensitive part of the name or asset path in @p names, or one
///    of @p name_hits (sorted base ids the legacy name search found). A row found only
///    by its guessed name, or one of @p guess_hits, comes after all of those.
std::vector<uint32_t> filter_rows(const Catalog& c, const std::vector<uint32_t>& order, int node,
                                  const std::string& query, uint32_t file_id_base,
                                  const std::unordered_map<uint32_t, Name>& names,
                                  const std::vector<uint32_t>& allowed = {},
                                  const std::vector<uint32_t>& name_hits = {},
                                  const std::vector<uint32_t>& guess_hits = {});

/// The rows of @p order that are the entries @p bases (any order), in the order of @p order.
std::vector<uint32_t> pick_rows(const Catalog& c, const std::vector<uint32_t>& order, const std::vector<uint32_t>& bases);

/// True when @p query is a number (the id search) rather than text.
bool is_id_query(const std::string& query);

/// "1.2 MB", "834.0 KB", "512 B".
std::string format_size(uint64_t bytes);
/// "823,655".
std::string format_count(size_t n);

/// The node of @p now that is @p node of @p before: the same labels from the top
/// category down (an index refresh rebuilds the tree, and its numbers may change).
/// When the node itself is gone, its nearest ancestor that is still there; 0 (All)
/// when none is.
int matching_node(const Catalog& before, int node, const Catalog& now);

/// The node of @p c whose path_of_node() is @p path; -1 when there is none.
int node_by_path(const Catalog& c, const std::string& path);

/// The tree as the shell lists it: the nodes whose ancestors are all in @p expanded
/// (paths, as path_of_node()), in display order.
std::vector<int> visible_nodes(const Catalog& c, const std::function<bool(int node)>& expanded);

} // namespace castlemist::ui::shell
