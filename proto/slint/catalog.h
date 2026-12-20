/// @file
/// @brief The prototype's in-memory catalogue of the index: one row per entry,
///        its category (UI1-browser-redesign-study.md §3.2), Castlemist's type
///        label and its size, plus the pure sort and filter over all rows.
///
/// Everything here is read once from the index through castlemist::db on a
/// worker, then never changes; sorting and filtering produce new row vectors
/// and never touch the catalogue, so any thread may read it.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace cmproto {

/// Badge tone of a category (Theme.cat-color in ui/theme.slint).
enum Tone : uint8_t { kOther = 0, kModels, kTextures, kAudio, kMaps, kCinematics, kText, kMaterials };

/// One node of the category tree. Node 0 is "All entries"; group nodes are
/// followed by their leaves.
struct Node {
    std::string label;
    int depth = 0;           ///< 0 group (or All), 1 leaf
    int parent = -1;         ///< group node of a leaf
    uint8_t tone = kOther;
    std::vector<uint16_t> leaves;  ///< leaf ids under this node (one for a leaf; all for All)
    size_t count = 0;
};

/// A name as the Name column shows it.
struct Name {
    std::string text;        ///< empty = no name
    bool guess = false;      ///< a guess (drawn muted, "~")
    std::string path;        ///< the developer asset path it came from, when it did
};

struct Catalog {
    // Per row (row = position in base-id order).
    std::vector<uint32_t> base_id;
    std::vector<uint16_t> leaf;      ///< category leaf id
    std::vector<uint16_t> label;     ///< index into labels
    std::vector<uint64_t> size;      ///< decompressed size (index size_final)

    std::vector<std::string> labels;          ///< Castlemist type labels (db/type_names.cpp)
    std::vector<uint16_t> label_rank;         ///< label -> alphabetical rank
    std::vector<uint16_t> leaf_node;          ///< leaf id -> its node index
    std::vector<uint8_t> leaf_tone;           ///< leaf id -> tone
    std::vector<Node> nodes;
    uint16_t mesh_leaf = 0;                   ///< "Models > Meshes": the rows a name guess is tried on
    std::unordered_map<uint32_t, uint32_t> row_of_base;  ///< base id -> row

    /// Asset paths from the collision manifest (row -> name), loaded with the rows.
    std::unordered_map<uint32_t, Name> asset_names;

    /// Load timings (ms), for the report.
    double ms_meta = 0, ms_magics = 0, ms_geom = 0, ms_sizes = 0, ms_paths = 0, ms_build = 0;

    size_t rows() const { return base_id.size(); }
};

/// Reads the open index (castlemist::db) into a catalogue. @p step is told each
/// stage by name and fraction, from the calling thread.
std::shared_ptr<const Catalog> load_catalog(const std::function<void(const char*, float)>& step);

/// Sort columns, as the list's headers number them.
enum class SortColumn : int { Name = 0, BaseId = 1, Type = 2, Size = 3 };

/// All rows in the order of @p col, ascending or descending. @p names: the Name
/// column's text per row (only read for SortColumn::Name).
std::vector<uint32_t> sort_rows(const Catalog& c, SortColumn col, bool ascending,
                                const std::unordered_map<uint32_t, Name>& names);

/// What the list shows: the rows of @p order whose leaf is under @p node and
/// that match @p query (a number: base id prefix or exact file id, given as
/// @p file_id_base when the archive maps it; text: a case-insensitive part of
/// the name).
std::vector<uint32_t> filter_rows(const Catalog& c, const std::vector<uint32_t>& order, int node,
                                  const std::string& query, uint32_t file_id_base,
                                  const std::unordered_map<uint32_t, Name>& names);

/// "1.2 MB", "834 KB", "512 B".
std::string format_size(uint64_t bytes);
/// "823,655".
std::string format_count(size_t n);

} // namespace cmproto
