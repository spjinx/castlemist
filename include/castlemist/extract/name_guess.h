/// @file
/// @brief A guessed name for a model the game's API cannot name.
/// @ingroup extract
///
/// Most models in a Gw2.dat are not the asset of any item, skin or other object
/// the public API names, so the main list's Name column is blank for them. The
/// files still carry clues: artist-authored material and mesh labels, the rig a
/// piece binds to, its size. guess_model_name() turns those clues into a short
/// label and says what it was based on.
///
/// A guess is never a name. Callers mark it as one wherever it is shown (the list
/// prefixes "~" and greys it) and never store it with real names (the API name
/// cache, exports). The browser orders API names first, developer asset paths
/// from the collision manifest second, and guesses third.
///
/// Clue priority, strongest first (guess_model_name() takes the first that yields
/// something; a clue that yields only generic tokens yields nothing):
///   1. Artist labels: material and mesh names, minus generic tool tokens
///      (AmatShader12, polysurface, lod, pasted__, ...). A sibling (2) never replaces
///      a label: when one passes the N = kSiblingMaxModels cutoff the text shows both,
///      "bow (like: Verdant Bow)" (owner decision on review R25 M3). Each mesh and
///      material votes for its label (a surface such as "wood" counts half); a mesh
///      phrase ("bike sets") also counts the votes of the labels that are its first
///      words ("bike", "Bike"), and they count its votes unless they name a surface
///      ("ice" of "ice tail"); phrases that share first words
///      no label has ("ear fur", "ear tuffs") count together under them ("ear"). So
///      splitting a name into words never hands the guess to another label (review
///      R47 M1).
///   2. Sibling: another model, named by a skin or mount skin, that shares rarely
///      shared textures with this one ("like: Astralaria"). From the index's
///      model_textures table, one candidate per other model, ranked by how many of
///      the model's texture entries it shares and how rare they are (best_sibling).
///      Without a label it must pass kSiblingRule. Never skills, which share generic
///      effect textures; the cheap form (an API object listing the texture itself)
///      only ever found those.
///   3. Map usage: the maps that place this model ("prop from Lion's Arch", or "prop
///      in 4 maps"), from the index's map_models table. Map files of one API map
///      count once; when not every map file was looked at the count is of map
///      entries, and says so.
///   4. Shape: what the geometry and rig say ("worn piece (female body rig)",
///      "two-handed weapon", "rigged model (146 bones)", "large prop"). A weapon is
///      told by the attach points of its own skeleton. Only the bone count separates a
///      rigged model from a prop: whether a mesh counts as skinned differs between
///      the parse and the preview (the preview binds rigid meshes to bone 0).
/// A weapon trait also stands beside a label, sibling or map guess, which outrank
/// the shape: "greatsword blade (two-handed weapon)", "prop from Lion's Arch (bow)",
/// unless the text already holds the trait's key word ("Verdant Bow", "longbow").
/// The rig trait never does.
/// No clue that survives filtering means no guess: an empty text, never filler.
///
/// The file's own clues come from one producer, read_guess_clues(): a bounded reader
/// of the MODL metadata (mesh and material names, stored mesh bounds, the skeleton's
/// bone count and attach points, or its rig reference), never the full model extractor. The list's
/// background worker and the selected model both use it, so selecting a row never
/// changes its guess except to add the rig trait the preview has already loaded.
/// The sibling and map clues come from the index (the same reader fills its tables
/// at build time: read_index_clues()); guess_with_index_clues() ranks them against
/// the file's own guess.

#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/db/archive_identity.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::db {
struct EntryClues;
struct ClueKind;
struct ModelFactsClue;
}

namespace castlemist::extract {


/// What a guess was based on.
enum class GuessSource { None, Sibling, ArtistLabel, MapUsage, Shape, LabelAndSibling };

/// Another model that shares texture entries with this one, and the API name of the
/// object that names it: one per other model (review R25 M3 -- two models that share
/// one texture each are two candidates, never one "two-texture" match).
struct GuessSibling {
    std::string name;      ///< The object's API name (UTF-8); empty entries are ignored.
    std::string kind;      ///< "Skin", "Mount skin", ... for the reason text.
    uint32_t model = 0;    ///< The other model's baseId (the tie-break; 0 = not given).
    /// Per distinct texture entry the two models share: how many models use it in all
    /// (both included, so >= 2). Entries used by more than the cutoff are left out.
    std::vector<uint32_t> users;
    uint32_t texture_file_id = 0;  ///< The rarest shared texture, for the reason (0 = not given).
    uint32_t name_order = 0;       ///< Last tie-break: the caller's order of the names.
};

/// The sibling tier's N: a texture counts only when at most this many models use it
/// (the model included). Chosen on the retail index by leave-one-out over the models a
/// skin already names.
inline constexpr uint32_t kSiblingMaxModels = 10;

/// When a sibling may name a model that has no artist label (review R25 M3).
enum class SiblingRule : uint8_t {
    /// One shared texture entry at most kSiblingMaxModels models use.
    AnyRare,
    /// Two or more shared texture entries (each used by <= kSiblingMaxModels) of which
    /// one is used by <= 3 models; or one texture entry only the two models use.
    Strict,
};

/// The rule for models without a label, chosen on the held-out analysis
/// (index_clues_dat.sibling_tier_analysis, retail archive 2026-12-06, all 200,398
/// models, N = 10): of the 4,324 models a skin or mount skin names that have no label,
/// AnyRare guessed 2,448 (56.6%) and named the model's own object in 43.7% of them;
/// Strict guessed 1,083 (25.0%) at 31.1%. Of the 126,650 unnamed models without a
/// label, AnyRare reaches 1.3% and Strict 0.1%. Strict is both less precise and far
/// narrower, so AnyRare it is. With a label, a sibling only has to pass AnyRare to be
/// shown beside it.
inline constexpr SiblingRule kSiblingRule = SiblingRule::AnyRare;

/// Whether @p s passes @p rule.
bool sibling_passes(const GuessSibling& s, SiblingRule rule);

/// The strongest sibling that passes @p rule, or nullptr: the most shared texture
/// entries, then the rarest one, then the fewest uses in all, then the lowest model
/// baseId, then name_order. Deterministic for any input order. Siblings without a
/// usable name are skipped.
const GuessSibling* best_sibling(const std::vector<GuessSibling>& siblings, SiblingRule rule);

/// A map that places the model.
struct GuessMap {
    std::string name;       ///< The map's API name, or a stand-in ("map file 12345").
    bool named = false;     ///< `name` is the map's API name, not a stand-in.
    uint32_t placements = 1;  ///< How many times the map places the model.
    /// The map's API id when named: map files of one map count as one map (review R25
    /// L1). 0 = not known.
    uint32_t map_id = 0;
    uint32_t entry = 0;     ///< The map file's baseId: an unnamed one counts on its own.
};

/// What the geometry and rig say about a model.
struct ModelShape {
    bool known = false;            ///< False when nothing below was measured.
    uint32_t meshes = 0;           ///< Submeshes.
    uint32_t inline_bones = 0;     ///< Bones of the model's own skeleton.
    uint32_t external_rig = 0;     ///< fileId of the rig it binds to (0 = none).
    /// Bounding-box extent in model units (~inches), from the meshes' stored bounds.
    float size[3] = {0, 0, 0};
    /// What the external rig's bones show, when it was read: "female body",
    /// "male body", "tail"; empty when unknown.
    std::string rig_trait;
    /// What the model's own skeleton's attach points show (weapon_trait_from_points):
    /// "shield", "bow", "two-handed weapon", "one-handed weapon", "back item"; empty
    /// when none. Only read with inline_bones.
    std::string weapon_trait;
};

/// Everything guess_model_name() looks at. Strings are as the file or API gave
/// them; the rules clean and filter them.
struct NameClues {
    std::vector<GuessSibling> siblings;
    std::vector<std::string> material_names;  ///< ModelMeshDataV66.materialName per mesh.
    std::vector<std::string> mesh_names;      ///< ModelMeshDataV66.meshName per mesh (labelName64).
    std::vector<GuessMap> maps;               ///< Map files that place the model (some of them).
    uint32_t map_total = 0;                   ///< Map files that place it in all (0 = maps.size()).
    bool map_total_capped = false;            ///< map_total is a lower bound.
    ModelShape shape;
};

/// A guess: the label to show (without any marker) and why.
struct NameGuess {
    GuessSource source = GuessSource::None;
    std::string text;    ///< Empty = no guess.
    std::string reason;  ///< e.g. "material name 'KiteCityBoat_02:PlankGreen'".
    /// The model's weapon trait (ModelShape::weapon_trait), on every guess of a model
    /// that has one, so guess_with_index_clues() can stand it beside a sibling or map
    /// guess as guess_model_name() does.
    std::string weapon_trait;
    /// The rules added the trait to the end of the text (" (two-handed weapon)") and of
    /// the reason; guess_with_index_clues() takes those off before ranking around it.
    bool trait_in_text = false;
    bool trait_in_reason = false;
    bool empty() const { return text.empty(); }
};

/// The rules (see the file comment). Pure: no I/O, no globals.
NameGuess guess_model_name(const NameClues& clues);

/// The guess once the index's clues are known: @p file_guess is guess_model_name() of
/// the file's own clues (labels, shape), and the siblings and maps rank around it as
/// in guess_model_name(): a label (with a sibling beside it when one passes AnyRare),
/// else a sibling that passes kSiblingRule, else a map, else the shape; the file
/// guess's weapon_trait stands beside any but the shape. Equal to guess_model_name()
/// of all the clues together.
NameGuess guess_with_index_clues(const NameGuess& file_guess, const std::vector<GuessSibling>& siblings,
                                 const std::vector<GuessMap>& maps, uint32_t map_total = 0,
                                 bool map_total_capped = false);

/// Content types whose API name may name a sibling: skins and mount skins, the objects
/// that name one model's look. Items and outfits (which list many models), skills
/// (which share generic effect textures), maps and achievements may not. In the retail
/// leave-one-out the models a sibling could be checked against were all named by
/// these two kinds.
bool sibling_kind_allowed(uint32_t content_type);

/// One material name as a readable label ("KiteCityBoat_02:PlankGreen" ->
/// "Kite City Boat"), or empty when it is only generic tool output, empty,
/// non-ASCII or otherwise not text.
///
/// Input contract (both label functions): @p raw is the bytes the file stores. An
/// embedded NUL ends it (the file stores C strings), and only the first 256 bytes
/// are read: a longer input is judged by its first 256 bytes, not rejected. Maya
/// and tool defaults (pCube1, polySurface12, lambert3, blinn1, phong2,
/// initialShadingGroup, ...) yield nothing in any letter case or digit suffix.
std::string material_label(std::string_view raw);

/// One mesh name, as castlemist::model::labelName64 prints it, as a label
/// ("ballooncrate"; "shield door"), or empty when every word is generic
/// ("polysurface", "lod", "clothstaticw", ...) or the name is not lowercase
/// letters and spaces. The name is split into words at its spaces (each a
/// character the token could not hold) and its two-digit suffix is dropped;
/// each word is judged alone, and the words kept are joined with one space,
/// each once ("rig  shield01" -> "rig shield", "mesh polysur" -> ""). A name
/// of one word keeps the rules it had before the split ("file", "low").
/// Beside other words:
///   - tool and slot words go ("hair mesh01" -> "hair"); a qualifier ("old",
///     "new", "high", "low", "double", ...) stays only before a word that is
///     kept ("old gate"; "choya    low10" -> "choya");
///   - an exporter or Maya mark after the first word goes ("wings file h",
///     "saddle  dupe", "bow dup" -> "wings", "saddle", "bow");
///   - a last word that ends at the token's twelfth letter may be cut short:
///     beside a kept word it goes ("astral manti" -> "astral"); when nothing
///     else is kept it stays ("mesh lantern" -> "lantern"), unless it could be
///     the start of a tool word ("mesh polysur") or has under six letters.
///     guess_model_name() counts such a label as a half vote, and only when no
///     label of whole words is left.
/// Same input contract as material_label().
std::string mesh_label(std::string_view raw);

/// mesh_label()'s label, and whether it rests on a last word that may be cut short.
struct MeshLabel {
    std::string text;        ///< mesh_label(raw); empty = no label.
    /// The label is the cut-word fallback: a last word that fills the token's twelve
    /// letters, kept because nothing else names the mesh ("mesh lantern" -> "lantern").
    /// Never set when text is empty.
    bool tentative = false;
};

/// mesh_label() with its fallback flag, for a display that marks such labels (the
/// model viewer's submesh list). One decode: mesh_label() is its text.
MeshLabel mesh_label_info(std::string_view raw);

/// What a rig's bone names show: "female body" (a Breasts bone), "male body" (a
/// Beard bone), "tail", or empty. Names may carry the "bone:" prefix.
std::string rig_trait_from_bones(const std::vector<std::string>& bone_names);

/// What a model's own attach points show: "shield", "bow", "two-handed weapon",
/// "one-handed weapon", "back item", or empty. Names are matched in any letter case,
/// after an optional "actionpoint:" ("actionpoint1:" also occurs) or "bone:" prefix
/// and one optional L, R or C side letter; the stows below need the side letter they
/// name (a StowBack, StowHip or CStowHip counts as no stow, and so cannot make a shield
/// a bundle). Measured on the retail weapons the collision
/// manifest names (docs/research/gw2-armor-skins-and-dyes.md, 2026-12-17), the first
/// rule that applies:
///   - any Holster point (CHolsterBack, RHolsterHip, ...): the wearer's skeleton, where
///     weapons go: empty, whatever else it carries;
///   - ShieldGrip: a shield, unless an L/R stow point sits beside it (bundles, the
///     environment weapons, carry every point and fit no one slot: empty);
///   - BowStringTop/Mid/Bot: a bow (bows also carry RStowBack);
///   - LStowBack or RStowBack: a two-handed weapon. CStowBack is not one: back items
///     carry it alone, shields beside ShieldGrip;
///   - LStowHip or RStowHip: a one-handed weapon;
///   - CStowBack, with none of the points above: a back item.
std::string weapon_trait_from_points(const std::vector<std::string>& point_names);

// ---- the bounded MODL reader (the only clue producer)

/// Limits of the guess reader. The size caps hold before anything is allocated.
/// Measured on the 200,398 MODL entries of a retail Gw2.dat index (2026-12-05):
/// stored size median 15 KB, p99 0.93 MB, p99.99 9.5 MB, largest 21.2 MB;
/// decompressed median 32 KB, p99 1.7 MB, p99.95 7.7 MB, largest 37.2 MB. 8 MiB for
/// both keeps all but the 83 largest entries (0.04%), whose rows get no guess; their
/// own selection still gets one from the bytes the preview already holds. The cap
/// also bounds a read in flight, which closing the window waits for (decompression
/// cannot be interrupted): read and decompress take about 0.2 s at 4.2 MB, 0.6 s at
/// 8.3 MB and 1.1-1.2 s at 15.2 MB (release build, 2026-12-05), and peak memory is
/// about three times the cap (stored, CRC-stripped and decompressed copies).
struct GuessReadLimits {
    uint64_t max_raw_bytes = 8ull << 20;           ///< Stored entry size (MftData::size).
    uint64_t max_decompressed_bytes = 8ull << 20;  ///< Size the stream header declares.
    uint32_t max_chunks = 64;     ///< Retail MODLs carry at most 8 chunks.
    uint32_t max_meshes = 4096;   ///< GEOM meshes walked (count above: rejected).
    uint32_t max_bones = 4096;    ///< Bones walked (as the extractor: more are not read).
    uint64_t max_work = 200000;   ///< Checked reads in all; past it the read stops.
    uint32_t max_placements = 1000000;  ///< Elements of one map prop array (index clues).
    /// Distinct rows one clue read may gather: texture fileIds of a model, models of a
    /// map. Checked as they accumulate (review R25 M4), so an entry over it stops early
    /// (OverBudget) instead of building the whole set first.
    uint32_t max_clue_textures = UINT32_MAX;
    uint32_t max_clue_models = UINT32_MAX;
};

/// What a guess read came to.
enum class GuessRead {
    Ok,          ///< Clues read.
    NotModel,    ///< Not a PF packfile of type MODL.
    NoMeshes,    ///< A MODL without GEOM meshes (an animation bank, ...): nothing to guess from.
    TooLarge,    ///< A size over GuessReadLimits, refused before allocating.
    Malformed,   ///< A span, pointer, count or chunk that runs past the data.
    OverBudget,  ///< More meshes or reads than GuessReadLimits allows.
    Unsupported, ///< The struct template lacks a type the reader needs.
    ReadFailed,  ///< The archive read or the decompression failed.
    Cancelled,   ///< Stopped by the caller's cancel flag.
};

/// A short word for a GuessRead ("ok", "too large", ...), for logs and tests.
const char* guess_read_name(GuessRead r);

/// The clues of one decompressed MODL: mesh and material names per mesh, the
/// union of the meshes' stored bounds (meshes with vertices only), and the
/// skeleton's bone count and weapon trait (weapon_trait_from_points of its bone
/// names; names that run past the data or the work budget give no trait and change
/// nothing else, and so do names not all read whole: a count over max_bones, or a name
/// with no NUL before the end of the data or within the 256 bytes the extractor reads)
/// or external rig. No vertex, index, cloth, animation,
/// effect or material data is read; every read is bounds-checked; the walk stops at
/// @p limits. @p tpl is the struct template (castlemist::tpl). Pure: no I/O.
GuessRead read_guess_clues(std::span<const uint8_t> modl, const nlohmann::json& tpl, NameClues& out,
                           const GuessReadLimits& limits = {});

/// The rig trait (rig_trait_from_bones) of one decompressed rig MODL, read like
/// read_guess_clues(): only the bone names (64 bytes of each).
GuessRead read_guess_rig_trait(std::span<const uint8_t> modl, const nlohmann::json& tpl, std::string& trait,
                               const GuessReadLimits& limits = {});

// ---- the index's clue reader (db::ClueReader): textures, map props and collision manifests

using db::kIndexClueRevision;

/// The kinds of entry read_index_clues() has read the same way since an older revision
/// (db::BuildOptions::clue_kinds): an update keeps their rows. Only the big kinds are worth a
/// line, the others are read again in no time. Whoever changes kIndexClueRevision looks at the
/// list and then sets kClueKindsSeen; until then nothing is kept, which is slow but right.
inline constexpr std::string_view kClueKindsSeen = "10";
std::vector<db::ClueKind> index_clue_kinds();

/// The texture fileIds (distinct, ascending) the materials of a decompressed MODL list:
/// permutation 0's materials' textures, as the model extractor reads them. Same reader
/// and checks as read_guess_clues(); a MODL without materials is Ok with none.
///
/// A template that names the chunk but not a struct a nonempty array needs is
/// Unsupported (not Ok with none); a nonempty array whose pointer is null, or a root
/// field past the end of its own chunk, is Malformed (review R25 L2). An absent field
/// or an empty array is Ok with none.
GuessRead read_model_textures(std::span<const uint8_t> modl, const nlohmann::json& tpl, std::vector<uint32_t>& out,
                              const GuessReadLimits& limits = {});

/// The models a decompressed mapc's props place, as (model fileId, placements) ascending
/// by fileId: prp2's propArray, propAnimArray and propMetaArray (one each) and
/// propInstanceArray (one plus its extra transforms), as Extractor::parseMapProps reads
/// them. A map without a prp2 chunk is Ok with none. Missing structs, null arrays and
/// root fields past the chunk as read_model_textures().
GuessRead read_map_models(std::span<const uint8_t> mapc, const nlohmann::json& tpl,
                          std::vector<std::pair<uint32_t, uint32_t>>& out, const GuessReadLimits& limits = {});

/// The limits the index build reads clues with: no size caps (it holds the decompressed
/// entry already), a larger work budget for big maps, and the builder's per-entry row
/// caps (db::kMaxClueTextures, db::kMaxCluePlacements) enforced while reading.
GuessReadLimits index_clue_limits();

/// Which parts a MODL has, for the browser's category tree (db::EntryClues::kind).
struct ModelParts {
    bool meshes = false;      ///< GEOM lists at least one mesh.
    bool bound = false;       ///< A mesh binds more than one bone (ModelMeshDataV66.boneBindings).
    bool animations = false;  ///< ANIM's bank lists an animation, a compound animation or an import.
    bool own_clip = false;    ///< ANIM's bank lists a clip other than zeropose.
    bool imports_only = false; ///< ANIM's bank has imports, with no local or compound clips.
    bool fallbacks = false;   ///< ANIM's bank lists fallback tokens.
    bool granny = false;      ///< ANIM's own Granny animation data (anim.animation) is not empty.
    bool skeleton = false;    ///< SKEL holds bones of its own.
    uint32_t rig_file_id = 0; ///< SKEL's external rig file, if any.
    bool materials = false;   ///< MODL permutation 0 lists a material.
    /// "gbacifrsxm" less the absent parts (g meshes, b a mesh bound to several bones, a
    /// animations, c a non-zeropose clip, i an imports-only bank, f fallbacks, r Granny data, s bones,
    /// x an external rig instead of bones, m materials);
    /// "-" for none.
    std::string kind() const;
};

/// The parts of a decompressed MODL, each read from its own chunk's root struct. A
/// chunk that is absent, or whose array is empty, is a part the model does not have.
/// A part whose bytes are malformed counts as absent too (the model extractor shows
/// nothing for it either); a template that cannot name a chunk the file carries is
/// Unsupported, as read_model_textures().
GuessRead read_model_parts(std::span<const uint8_t> modl, const nlohmann::json& tpl, ModelParts& out,
                           const GuessReadLimits& limits = {});

/// True for a texture slot that makes a part glow: its name says glow or emissive, not a mask, noise
/// or movement for one, and it names a picture that is not the shared black one.
bool is_glow_picture(uint64_t token, uint32_t file_id);

/// What a decompressed MODL is, in numbers (db/index_builder.h ModelFactsClue): of the meshes the
/// model view draws at first. What could not be read whole is ModelFactsClue::kUnread.
GuessRead read_model_facts(std::span<const uint8_t> modl, const nlohmann::json& tpl, castlemist::db::ModelFactsClue& out,
                           const GuessReadLimits& limits = {});

/// The fileIds a bitmap font table (a decompressed AFNT packfile) references, distinct
/// and ascending: the glyph files its fonts' slots name, read by the table's own layout
/// (castlemist/format/font_files.h read_afnt(); docs/research/gw2-fonts.md). In the
/// 2026-12 archive they are 346 headerless glyph files the sniffer calls binary.
///
/// A table that reader does not take (another version or layout) is scanned instead:
/// every 16-bit-aligned filename reference in its chunks ({low word, high word, 0}, both
/// words at least 0x100, as a packfile "filename" field points to). The scan also finds
/// values that only look like a reference; the limits below are the scan's.
///
/// Only each chunk's own data is scanned (a chunk that runs past the payload, up to its
/// end). Chunk data of more than kMaxFontScanWords whole 16-bit words (counted before the
/// scan, from each chunk's first even offset), more than kMaxFontChunks chunks, or more
/// than @p max_links distinct references, sets @p failed and returns nothing, as does a
/// payload that is not an AFNT.
std::vector<uint32_t> read_font_links(std::span<const uint8_t> afnt, size_t max_links, bool* failed = nullptr);
/// The 16-bit words of chunk data read_font_links() takes at most: 8 MiB, many times
/// the font table of the 2026-12 archive.
inline constexpr size_t kMaxFontScanWords = size_t(1) << 22;
/// The chunks read_font_links() walks at most (core::chunks()' own cap).
inline constexpr size_t kMaxFontChunks = 4096;

/// Slot-preserving form for global text id lookup. A missing file leaves a zero
/// in its own language and block, so later blocks never shift down.
struct TextManifest {
    uint32_t per_file = 0;
    std::vector<std::vector<uint32_t>> files;
    uint32_t file(uint32_t language, uint32_t id) const {
        if (!per_file || language >= files.size()) return 0;
        const auto& lang = files[language];
        return id / per_file < lang.size() ? lang[id / per_file] : 0;
    }
};

/// The string tables a text-pack manifest (a decompressed "txtm" packfile) lists, as
/// (fileId, language) pairs: TextPackManifest.languages[i].filenames, where i is the
/// GameLanguage (core/packfile.h language_name()), as `gw2dat_cli text-base` reads it.
/// Every array and the reference each filename points to lies inside the txtm chunk;
/// a null or outside filename is skipped. Fails (@p failed set, nothing returned) when
/// the chunk does not open, an array is malformed (a count with a null pointer, a span
/// leaving the chunk), there are more than kMaxTextPackLanguages languages, or the
/// filename slots walked, counted across every language (two may share one array),
/// exceed @p max_files.
std::vector<std::pair<uint32_t, uint32_t>> read_text_manifest_files(const std::vector<uint8_t>& txtm,
                                                                     size_t max_files, bool* failed = nullptr,
                                                                     TextManifest* manifest = nullptr);
/// The languages read_text_manifest_files() accepts: GameLanguage has six.
inline constexpr uint32_t kMaxTextPackLanguages = 16;

/// The clue reader the index builder runs (castlemist::db::ClueReader): textures and
/// parts of a "MODL", placements of a "mapc", paths and links from a "cmaC", the codec
/// of an "ASND", the files of an "AFNT", and what the catalogue's byte readers
/// (db/catalog_facts.h) say of a strs, text or image entry. The result is Ok,
/// Unsupported (the template lacks the layout), or Failed (the bytes are invalid).
void read_index_clues(const std::string& type, const std::string& container, const std::vector<uint8_t>& bytes,
                      const nlohmann::json& tpl, castlemist::db::EntryClues& out);

/// An archive entry's stored bytes -> its decompressed bytes, refusing a declared
/// size over @p limits before allocating it. @p compressed is the entry's
/// compression flag. Pure: no I/O.
GuessRead decompress_for_guess(std::span<const uint8_t> raw, bool compressed, std::vector<uint8_t>& out,
                               const GuessReadLimits& limits = {});

/// Read and decompress one entry for a guess: refuses a stored size over the cap
/// before reading, then decompress_for_guess(). Opens its own file handle, so it is
/// safe on any thread. @p cancel, when given, is checked between the steps.
GuessRead read_entry_for_guess(const std::string& dat_path, const MftData& entry, std::vector<uint8_t>& out,
                               const GuessReadLimits& limits = {}, const std::atomic<bool>* cancel = nullptr);

/// Existing mesh and material label vocabulary, also usable as offline candidate words.
std::vector<std::string_view> name_guess_vocabulary();

} // namespace castlemist::extract
