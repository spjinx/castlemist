/// @file
/// @brief What an archive entry is, as the browser's category tree files it: the kinds,
///        their place in the tree, and the one function that decides an entry's kind.
///
/// The browser's catalogue (castlemist/ui/shell_catalog.h) and the command-line tools
/// (castlemist/extract/entry_identity.h, `gw2dat_cli sniff`) both file entries with the
/// code here, so they cannot give two answers for one entry. An entry's Kind is decided
/// from what the index stores about it: its type, container and magic (sniff.h), whether
/// it has a GEOM chunk, and the facts the index builder records (entry_facts).

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/db/archive_identity.h"

namespace castlemist::db {

/// Badge tone of a category (Theme.cat-color in src/shell/ui/theme.slint).
enum Tone : uint8_t { kOther = 0, kModels, kTextures, kAudio, kMaps, kCinematics, kText, kShaders, kMaterials };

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
    AnimSequences, AnimSets, Animations, BoneScales, Emotes, Skeletons,
    Meshes,  ///< a model with a GEOM chunk the index has no parts for yet
    MeshEmpty, MeshAnimated, MeshStatic, MeshMaterials,
    Material,  ///< a shader file (AMAT); the materials on models are no files (ui/shell_material_list.h)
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

/// One kind's row of the taxonomy: its place in the tree (up to three labels), its tone,
/// whether its entries are split by size, and what the preview says of it.
struct KindDef {
    const char* path[3];
    Tone tone;
    bool by_size;
    const char* note;
};

/// The taxonomy row of @p k (Kind::Unknown's for a value out of range).
const KindDef& kind_def(Kind k);
/// How many labels a kind's place has: 1 to 3.
int kind_depth(Kind k);
/// The last part of a kind's place in the tree ("Animation sequences").
const char* kind_label(Kind k);
/// A kind's whole place, "Models / Animation / Animation sequences".
std::string kind_path(Kind k);
/// What the preview says of an entry of this kind that its viewer cannot show ("" for
/// most): a model file without geometry is still a MODL.
const char* kind_note(Kind k);

/// One entry as the catalogue is built from it.
struct CatalogInput {
    uint32_t base_id = 0;
    std::string type;       ///< entries.type ("packfile", "texture", ...); empty without an index
    std::string container;  ///< entries.container (packfiles; a raw asnd's codec)
    std::string magic;      ///< the stored first four bytes (textures, text, video and fonts)
    bool geom = false;      ///< a MODL with a GEOM chunk
    uint64_t size = 0;      ///< decompressed size, 0 when unknown
    std::string fact;       ///< entry_facts.kind (db::EntryClues::kind); empty when the index has none
    uint32_t width = 0, height = 0;  ///< a texture's or image's size; 0 when unknown
    bool glyphs = false;    ///< a file a bitmap font table references (entry_links)
    uint32_t rig_file_id = 0; ///< a model's external rig (entry_links)
};

/// The kind of an entry, from the index's own columns and facts.
Kind classify(const CatalogInput& e, bool rig_has_animation_set = false);
/// Castlemist's label for an entry's type, with the texture magic or the model's kind beside it.
std::string type_label(const CatalogInput& e, Kind k);

/// The kind of every row, as the catalogue files them together: a model that uses a rig
/// some animation set in @p rows also uses counts as animated. Facts an index of
/// @p clue_revision cannot be trusted for are cleared in @p rows first (models before
/// kModelAnimationClueRevision stay in their parent category).
/// @p rig_animated (optional) gets, per row, whether that rig rule applied to it.
std::vector<Kind> classify_rows(std::vector<CatalogInput>& rows, int clue_revision = kModelAnimationClueRevision,
                                std::vector<uint8_t>* rig_animated = nullptr);

/// The file extension an entry's bytes are saved with, dot included: ".bk2" / ".bik",
/// ".mp3", ".ogg", ".png", ".jpg", ".dds", ".js" / ".css" / ".html" / ".txt" (a text
/// file by its kind), ".atex" (a texture by its magic, lower case), ".modl" (a packfile
/// by its container, lower case), ".strs"; ".bin" for binary, empty and unknown types.
/// It names the bytes as they are stored, never a conversion: a packed sound is ".asnd".
std::string file_extension(const CatalogInput& e);

/// Reads the open index's entries as the catalogue classifies them, in base-id order:
/// entries, texture sizes, entry facts, model rigs, font glyph pages and string
/// languages. @p step (optional) is told each stage by name and fraction. Returns
/// nullptr when all of it read, else the name of the stage that failed ("entries",
/// "texture sizes", ...); @p rows is then incomplete.
const char* load_catalog_inputs(std::vector<CatalogInput>& rows,
                                const std::function<void(const char*, float)>& step = {});

} // namespace castlemist::db
