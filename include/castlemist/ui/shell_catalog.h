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
#include <vector>

#include "castlemist/db/index_db.h"

namespace castlemist::ui::shell {

/// Badge tone of a category (Theme.cat-color in src/shell/ui/theme.slint).
enum Tone : uint8_t { kOther = 0, kModels, kTextures, kAudio, kMaps, kCinematics, kText, kMaterials };

/// What an entry is, as the tree files it. The order is the tree's: kinds that share a
/// parent are together. A texture kind's entries are split further by size (the
/// catalogue's own leaves).
enum class Kind : uint8_t {
    Dll, Exe,
    Bink,
    Cinematic,
    Composite,
    FontTable, FontGlyphs, FontEot, FontTrueType, FontWoff,
    PortalManifest, CollisionManifest, TextPackManifest,
    Map, MapShadow, MapTiles, MapCollision, MapMetadata,
    Material,
    AnimSequences, AnimSets, Animations, BoneScales, Emotes, Skeletons,
    Meshes,  ///< a model with a GEOM chunk the index has no parts for yet
    MeshEmpty, MeshAnimated, MeshStatic, MeshMaterials,
    RawAsndMp3, RawAsndOgg, RawAsnd, AudioScripts, Mp3, Ogg,
    Packed,  ///< an ASND the index has no codec for yet, or whose data is not a whole file
    PackedMp3, PackedOgg, BankIndexes, Banks,
    StarField,
    Eula, GameContent,
    Strings,  ///< a string table the index has no language for
    StringsZh, StringsEn, StringsFr, StringsDe, StringsKo, StringsEs,
    Text,  ///< a text file the index has no kind for yet
    TextActionScript, TextCss, TextDocumentation, TextHtml, TextJavaScript, TextJson, TextLicense, TextPhp,
    TextPlain, TextXml,
    TextPackPasswords, TextPackVariants, TextPackVoices,
    TexAtec, TexAtet, TexAttx, TexCteu, TexCtex, TexDds, TexGeneric, TexJpeg, TexMap, TexOther, TexPng, TexUi,
    TexWebp,
    Flash, Icu, Pak, V8,
    Binary, Empty, Unknown,
    Count
};

/// A model with geometry: Meshes and the sorted kinds under it that have a GEOM part.
inline bool is_mesh_kind(Kind k) { return k == Kind::Meshes || k == Kind::MeshAnimated || k == Kind::MeshStatic; }
/// A packed sound (ASND), whatever its codec.
inline bool is_packed_sound(Kind k) { return k == Kind::Packed || k == Kind::PackedMp3 || k == Kind::PackedOgg; }
/// A string table, whatever its language.
inline bool is_strings(Kind k) { return k >= Kind::Strings && k <= Kind::StringsEs; }
/// A text file, whatever its kind.
inline bool is_text(Kind k) { return k >= Kind::Text && k <= Kind::TextXml; }

/// The last part of a kind's place in the tree ("Animation sequences").
const char* kind_label(Kind k);
/// A kind's whole place, "Models / Animation / Animation sequences".
std::string kind_path(Kind k);
/// What the preview says of an entry of this kind that its viewer cannot show ("" for
/// most): a model file without geometry is still a MODL.
const char* kind_note(Kind k);

/// One node of the category tree, in display order: a node is followed by its children.
/// Node 0 is "All entries".
struct Node {
    std::string label;
    int depth = 0;                 ///< 0 for All and the top categories
    int parent = -1;               ///< -1 at depth 0
    uint8_t tone = kOther;
    bool has_children = false;
    std::vector<uint16_t> leaves;  ///< every leaf id under this node, its own included
    size_t count = 0;              ///< rows under this node
};

/// A name as the Name column shows it.
struct Name {
    std::string text;   ///< empty = no name
    bool guess = false; ///< a guess (drawn muted, "~")
    std::string path;   ///< the developer asset path it came from, when it did
};

/// One entry as the catalogue is built from it.
struct CatalogInput {
    uint32_t base_id = 0;
    std::string type;       ///< entries.type ("packfile", "texture", ...); empty without an index
    std::string container;  ///< entries.container (packfiles; a raw asnd's codec)
    std::string magic;      ///< the stored first four bytes (textures and text)
    bool geom = false;      ///< a MODL with a GEOM chunk
    uint64_t size = 0;      ///< decompressed size, 0 when unknown
    std::string fact;       ///< entry_facts.kind (db::EntryClues::kind); empty when the index has none
    uint32_t width = 0, height = 0;  ///< a texture's or image's size; 0 when unknown
    bool glyphs = false;    ///< a file a bitmap font table references (entry_links)
    uint32_t rig_file_id = 0; ///< a model's external rig (entry_links)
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
    std::unordered_map<uint32_t, uint32_t> row_of_base;  ///< base id -> row
    bool indexed = false;                ///< built from an index (false: the archive alone)

    /// Asset paths from the collision manifest (row -> name).
    std::unordered_map<uint32_t, Name> asset_names;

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

/// The kind of an entry, from the index's own columns and facts.
Kind classify(const CatalogInput& e, bool rig_has_animation_set = false);
/// Castlemist's label for an entry's type, with the texture magic or the model's kind beside it.
std::string type_label(const CatalogInput& e, Kind k);

/// Builds a catalogue from @p rows (any order; sorted by base id here) and the
/// asset paths @p asset_paths (base id -> developer path; the leaf is the name).
/// With @p indexed false every row lands in "All entries" only.
std::shared_ptr<const Catalog> build_catalog(std::vector<CatalogInput> rows,
                                             const std::unordered_map<uint32_t, std::string>& asset_paths,
                                             bool indexed, int clue_revision = db::kModelAnimationClueRevision);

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
/// the catalogue was read from (its archive is the caller's to set).
std::shared_ptr<const Catalog> load_catalog_from_index(const std::function<void(const char*, float)>& step,
                                                       CatalogSource* source = nullptr);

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
///    of @p name_hits (sorted base ids the legacy name search found).
std::vector<uint32_t> filter_rows(const Catalog& c, const std::vector<uint32_t>& order, int node,
                                  const std::string& query, uint32_t file_id_base,
                                  const std::unordered_map<uint32_t, Name>& names,
                                  const std::vector<uint32_t>& allowed = {},
                                  const std::vector<uint32_t>& name_hits = {});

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
