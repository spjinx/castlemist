/// @file
/// @brief Which revision of a Gw2.dat an index was built from (N10).
///
/// The older DatFingerprint (data_status.h) is the archive size plus where the MFT
/// sits and how big it is. It is cheap to poll, but it is not proof of identity: two
/// archives can share all three numbers and still differ in an entry or in the file-id
/// table. The revision hashes the two inputs the index's routing depends on:
///
///  - every MFT row's (offset, size, compression flag, CRC), which is the same per-row
///    fingerprint the builder resumes by; and
///  - the canonical file-id mapping (fileId -> baseId) that load_dat_file leaves in
///    mft_file_id_data_list: pairs with no MFT row dropped, a repeated fileId mapped to
///    its highest baseId (gw2dat.h). That is the mapping native lookups, the index's
///    file_ids table and this hash all use.
///
/// The revision is a SHA-256 over those two inputs, in a fixed order, plus the row
/// count. It deliberately leaves out fields the index does not depend on (the MFT
/// rows' `counter`/`entry_flag`, the header's CRC and flag words). Hashing ~820k rows
/// and ~1.1M pairs is ~25 MB: well under a second, on top of the MFT load.
///
/// Scope (review R20 #5). The revision identifies the archive's MFT and file-id table,
/// which is what a retail patch rewrites: every patched entry gets a new offset, size
/// or CRC. It does NOT hash entry payloads (tens of GB), so it cannot see a same-size
/// in-place edit of payload bytes that leaves the MFT alone (a damaged sector, a tool
/// writing into the archive). Two cheaper guards cover part of that gap:
///  - every payload the builder reads is checked against the archive's own periodic
///    CRC32C framing (a mismatch fails the build), so damage is caught where a row is
///    (re)read; rows reused by fingerprint are not re-checked;
///  - the builder holds the archive open without delete sharing from its MFT read until
///    publication, so the archive cannot be replaced (renamed over) underneath a build,
///    and it re-reads the revision at the publication boundary.
///
/// No Win32, no UI.

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>

struct Gw2Dat;

namespace castlemist::db {

/// @brief A verified archive revision.
struct ArchiveIdentity {
    uint64_t entries = 0;   ///< MFT rows (baseIds 1..entries).
    uint64_t file_ids = 0;  ///< Pairs in the file-id table.
    std::string sha256;     ///< 64 lowercase hex digits.

    bool valid() const { return entries != 0 && sha256.size() == 64; }
    /// "cmrev1:<entries>:<file_ids>:<sha256>". What the index's meta stores.
    std::string to_string() const;
    static std::optional<ArchiveIdentity> parse(const std::string& s);
    bool operator==(const ArchiveIdentity&) const = default;
};

/// From an archive already loaded in memory (load_dat_file). Pure.
ArchiveIdentity archive_identity_of(const Gw2Dat& dat);

/// Re-reads the archive's header, MFT and file-id table from disk and hashes them.
/// Used to revalidate a revision immediately before an index is published. nullopt
/// (and @p err set) when the archive cannot be read.
/// @p dat_path is narrow, as load_dat_file takes it.
std::optional<ArchiveIdentity> read_archive_identity(const std::string& dat_path, std::string& err);

// ---- generation stamps in an index's meta table

/// meta keys written by the N10 builder (schema_version 2). Older keys (dat_path,
/// dat_size, mft_entries, dat_fingerprint) are still written for older readers.
inline constexpr const char* kMetaSchemaVersion = "schema_version";
inline constexpr const char* kMetaGenerationState = "generation_state";  ///< "working" | "complete"
inline constexpr const char* kMetaArchiveRevision = "archive_revision";  ///< ArchiveIdentity::to_string()
/// Provenance of the rows (review R20 #6). Rows are reused only from a generation whose
/// parser version matches; a different template only re-resolves struct variants.
inline constexpr const char* kMetaParserVersion = "parser_version";
inline constexpr const char* kMetaTemplateDigest = "template_digest";  ///< SHA-256 of the template file, or "none"
/// Random per build: deferred publication names the generation it built.
inline constexpr const char* kMetaGenerationId = "generation_id";
inline constexpr const char* kMetaBuildKind = "build_kind";  ///< "full" | "incremental"
inline constexpr const char* kIndexSchemaVersion = "2";
/// What process_entry() records for a payload. Bump when classification, chunk parsing
/// or the row columns change meaning: rows from another parser version are re-read --
/// all of them, except across the transitions row_reuse() names.
/// 3 (2026-12-16): sniff.h's newer types; a raw asnd's container is its codec.
/// 4 (2026-12-19): vertical tabs are also allowed in UTF-8 text.
/// 5 (2026-12-21): a whole MP3 in an ASND behind an ID3 tag is mp3 (it was binary).
inline constexpr const char* kParserVersion = "5";
/// Only entries parser 4 called binary can change from 4 to 5 (and from 3 to 5: both
/// steps move binary rows only).
inline constexpr const char* kTaggedAsndFrom = "4";
inline constexpr const char* kTaggedAsndTo = "5";
/// Only entries parser 3 called binary can change from 3 to 4.
inline constexpr const char* kVerticalTabParserFrom = "3";
inline constexpr const char* kVerticalTabParserTo = "4";
/// The first sniff-only upgrade: kSniffOnlyParserVersion's
/// rows differ from kSniffOnlyTargetVersion's only in what the sniffer (sniff.h) said
/// about a payload it then called binary, riff, exe or asnd. Upgrading 2 to 3 re-reads
/// just those rows (3,362 of 823,655 in the 2026-12-16 archive) and keeps the rest.
/// Both ends are fixed: a later kParserVersion upgrades from 2 by re-reading everything.
inline constexpr const char* kSniffOnlyParserVersion = "2";
inline constexpr const char* kSniffOnlyTargetVersion = "3";

/// @brief Which of an index's rows a build keeps (index_builder.cpp, adopt_working).
enum class RowReuse {
    Kept,       ///< The same parser version: all but rows that recorded a read error.
    Validated,  ///< Unstamped (a legacy index, or a build before provenance): all but rows
                ///< that fail validation, and rows the sniffer may now type differently.
    SniffOnly,  ///< A sniff-only upgrade: all but the rows the sniffer may now type differently.
    None,       ///< Any other parser version: none.
};

/// Pure. @p from is the index's stamped parser version (empty: unstamped), @p to the
/// version the build stamps.
RowReuse row_reuse(const std::string& from, const std::string& to);
/// template_digest when the build had no struct template.
inline constexpr const char* kNoTemplate = "none";
/// "1" in a complete stamp when the clue tables (clue_reads, model_textures, map_models,
/// manifest_models; index_builder.h) cover every MODL, mapc and cmaC entry for that clue
/// revision. Absent otherwise: an index built
/// before the tables existed, or without a clue reader or a struct template. Readers
/// use the tables only when it is "1" and kMetaClueProvenance is set beside it. A
/// separate key rather than a schema_version bump, so readers that require
/// schema_version 2 keep accepting both kinds of index.
inline constexpr const char* kMetaClueTables = "clue_tables";
/// The clue provenance every clue_reads row of a stamped index carries: the clue
/// reader's revision and the struct template's digest (review R25 H1). A clue_tables
/// stamp without it (written by a builder that did not check each row's provenance) does
/// not count.
inline constexpr const char* kMetaClueProvenance = "clue_provenance";
/// Current revision of extract::read_index_clues(). Bump it whenever the reader can
/// answer differently for the same bytes and template. Builders record it with the
/// template digest and re-read clues when either changes (review R25 H1).
/// 4 (2026-12-18): the catalogue facts (entry_facts, entry_links) and the entries they
/// add to the clue set (index_builder.h is_clue_entry()).
/// 5 (2026-12-19): non-zeropose clips, model rig links and revised text kinds.
/// 6 (2026-12-19): MODL material file references in permutation zero.
/// 7 (2026-12-23): the artist's own words for a MODL, behind its parts (EntryClues::kind).
/// 8 (2026-12-23): the models' fingerprints (model_shapes), for similar models.
/// 9 (2026-12-29): what each material on a model holds (materials, model_looks).
/// 10 (2026-12-30): what a model is, in numbers (model_facts), for the list's filters.
/// After a bump, look at extract::index_clue_kinds() too: what need not be read again.
inline constexpr const char* kIndexClueRevision = "10";
/// The first clue revision whose tables include model_facts.
inline constexpr int kModelFactClueRevision = 10;
/// The first clue revision whose tables include materials and model_looks.
inline constexpr int kModelLookClueRevision = 9;
/// The first clue revision whose tables include model_shapes.
inline constexpr int kModelShapeClueRevision = 8;
inline constexpr int kModelMaterialClueRevision = 6;
inline constexpr int kModelAnimationClueRevision = 5;
/// The first clue revision whose tables include entry_facts and entry_links.
inline constexpr int kFactsClueRevision = 4;
/// The revision a clue provenance ("r<revision>:<template digest>") names; 0 when it
/// does not start that way.
int clue_revision_of(const std::string& provenance);
/// The texture revision every texture_metadata row of a stamped index carries, written
/// in a complete stamp when texture_metadata and texture_mips (index_builder.h) cover
/// every texture entry for that revision. Absent otherwise: an index built before the
/// tables existed, or whose build did not finish them. Like kMetaClueTables, a separate
/// key rather than a schema_version or parser_version bump: the entry rows stay valid,
/// readers that require schema_version 2 keep accepting the index, and an incremental
/// build adds the tables by reading only the texture entries again.
inline constexpr const char* kMetaTextureTables = "texture_tables";
/// Current revision of the indexer's texture inspection (gw2atex::inflate and the
/// 67,108,864-pixel bound). Bump it whenever the recorded metadata can differ for the
/// same bytes: builders then decode the texture entries again, and nothing else.
inline constexpr const char* kIndexTextureRevision = "1";
/// PRAGMA application_id of every index file this builder writes ('CMIX'): how it
/// recognises its own working file before deleting anything at that name.
inline constexpr int32_t kIndexApplicationId = 0x434D4958;

/// @brief What an index's meta table says about it.
enum class IndexGeneration {
    Complete,  ///< A complete generation, bound to `revision`.
    Working,   ///< A working (partial) generation: never usable for lookups.
    Legacy,    ///< Written before generations existed: completeness and revision unverified.
};

struct GenerationInfo {
    IndexGeneration state = IndexGeneration::Legacy;
    std::optional<ArchiveIdentity> revision;
    std::string parser_version;   ///< empty: not stamped (legacy, or before R20)
    std::string template_digest;  ///< empty: not stamped
    std::string generation_id;    ///< empty: not stamped
    bool clue_tables = false;     ///< meta clue_tables == "1" with a clue_provenance (complete generations only)
    std::string clue_provenance;  ///< meta clue_provenance when clue_tables, else empty
    /// clue_tables of a revision that fills entry_facts and entry_links (kFactsClueRevision).
    bool fact_tables = false;
    std::string texture_tables;   ///< meta texture_tables (complete generations only), else empty
};

/// Pure. A "complete" stamp without a parseable revision counts as Working.
GenerationInfo classify_generation(const std::map<std::string, std::string>& meta);

/// SHA-256 of @p n bytes, lowercase hex. Exposed for the tests.
std::string sha256_hex(const void* data, size_t n);

} // namespace castlemist::db
